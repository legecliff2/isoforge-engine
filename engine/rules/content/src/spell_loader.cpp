#include "rules5e_content/spell_loader.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <map>

#include "assets/content_migrations.hpp"
#include "rules5e/dice.hpp"
#include "spell_keys_zg.hpp"
#include "spell_keys_zh.hpp"
#include "spell_keys_zi.hpp"
#include "spell_keys_zj.hpp"

namespace rules5e_content {

using eng::assets::Json;
using namespace rules5e;

namespace {

template <class E>
bool lookup(const std::map<std::string, E>& m, const Json& v, E& out) {
    if (!v.is_string()) return false;
    auto it = m.find(v.get<std::string>());
    if (it == m.end()) return false;
    out = it->second;
    return true;
}

const std::map<std::string, Ability> kAbility{{"str", Ability::Str}, {"dex", Ability::Dex}, {"con", Ability::Con},
                                              {"int", Ability::Int}, {"wis", Ability::Wis}, {"cha", Ability::Cha}};
const std::map<std::string, DamageType> kDamage{
    {"acid", DamageType::Acid}, {"bludgeoning", DamageType::Bludgeoning}, {"cold", DamageType::Cold},
    {"fire", DamageType::Fire}, {"force", DamageType::Force}, {"lightning", DamageType::Lightning},
    {"necrotic", DamageType::Necrotic}, {"piercing", DamageType::Piercing}, {"poison", DamageType::Poison},
    {"psychic", DamageType::Psychic}, {"radiant", DamageType::Radiant}, {"slashing", DamageType::Slashing},
    {"thunder", DamageType::Thunder}};
const std::map<std::string, Condition> kCondition{
    {"blinded", Condition::Blinded}, {"charmed", Condition::Charmed}, {"deafened", Condition::Deafened},
    {"frightened", Condition::Frightened}, {"grappled", Condition::Grappled}, {"incapacitated", Condition::Incapacitated},
    {"invisible", Condition::Invisible}, {"paralyzed", Condition::Paralyzed}, {"petrified", Condition::Petrified},
    {"poisoned", Condition::Poisoned}, {"prone", Condition::Prone}, {"restrained", Condition::Restrained},
    {"stunned", Condition::Stunned}, {"unconscious", Condition::Unconscious}, {"exhaustion", Condition::Exhaustion}};

const std::map<std::string, CreatureType> kCreatureType{
    {"aberration", CreatureType::Aberration}, {"beast", CreatureType::Beast}, {"celestial", CreatureType::Celestial},
    {"construct", CreatureType::Construct}, {"dragon", CreatureType::Dragon}, {"elemental", CreatureType::Elemental},
    {"fey", CreatureType::Fey}, {"fiend", CreatureType::Fiend}, {"giant", CreatureType::Giant},
    {"humanoid", CreatureType::Humanoid}, {"monstrosity", CreatureType::Monstrosity}, {"ooze", CreatureType::Ooze},
    {"plant", CreatureType::Plant}, {"undead", CreatureType::Undead}};

SpellLoad err(std::string m) { return {std::nullopt, std::move(m)}; }

bool small_int(const Json& v, int lo, int hi, int& out) {
    if (!v.is_number_integer()) return false;
    auto x = v.get<int64_t>();
    if (x < lo || x > hi) return false;
    out = int(x);
    return true;
}

bool read_damage(const Json& d, SpellDef& s) {
    if (!d.is_object() || !d.contains("dice") || !d.contains("type") || !d["dice"].is_string()) return false;
    auto e = parse_dice(d["dice"].get<std::string>());
    if (!e) return false;
    s.dice = *e;
    return lookup(kDamage, d["type"], s.damage_type);
}

// ---- R-G11 zones (docs/CONTENT_CONVENTIONS.md section 4; schemas/spell/v1.schema.json $defs zone / zone_trigger /
// zone_effect; tools/validate check_spell_zone) ----
bool only_keys(const Json& o, std::initializer_list<const char*> keys, std::string& bad) {
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (std::none_of(keys.begin(), keys.end(), [&](const char* k) { return it.key() == k; })) { bad = it.key(); return false; }
    }
    return true;
}
bool feet_5(const Json& v, int& out) { return small_int(v, 5, 65530, out) && out % 5 == 0; }
// 7.2zh Heat Metal: the only accepted held_object shape (either disadvantage order).
bool held_object_shape(const Json& ho) {
    std::string bad;
    if (!ho.is_object() || !only_keys(ho, {"save", "on_fail", "while_held"}, bad)) return false;
    if (ho.value("save", "") != "con" || ho.value("on_fail", "") != "drop") return false;
    const Json wh = ho.value("while_held", Json());
    if (!wh.is_object() || !only_keys(wh, {"disadvantage", "until"}, bad)) return false;
    if (wh.value("until", "") != "start_of_caster_next_turn") return false;
    const Json d = wh.value("disadvantage", Json());
    if (!d.is_array() || d.size() != 2 || !d[0].is_string() || !d[1].is_string()) return false;
    const std::string a = d[0].get<std::string>(), b = d[1].get<std::string>();
    return (a == "attack_rolls" && b == "ability_checks") || (a == "ability_checks" && b == "attack_rolls");
}
constexpr const char* kHeldObjectShape =
    "effect held_object must be {save: con, on_fail: drop, while_held: {disadvantage: [attack_rolls, ability_checks], until: start_of_caster_next_turn}}";
bool bool_key(const Json& o, const char* k, bool& out) {
    if (!o.contains(k)) return true;
    if (!o[k].is_boolean()) return false;
    out = o[k].get<bool>();
    return true;
}

// One trigger row's effect: save / damage (no save) / apply_condition (4.3).
std::string parse_zone_effect(const Json& e, const std::string& where, SpellEffect& fx) {
    if (!e.is_object() || !e.contains("kind") || !e["kind"].is_string()) return where + ".effect.kind missing";
    const std::string k = e["kind"].get<std::string>();
    if (k != "save" && k != "damage" && k != "apply_condition")
        return where + ".effect.kind '" + k + "' is not a zone trigger effect (save, damage, apply_condition)";
    std::string bad;
    if (k == "save" && !only_keys(e, {"kind", "ability", "damage", "on_success", "condition", "forced_move", "description"}, bad))
        return where + ".effect: unknown key '" + bad + "'";
    if (k == "damage" && !only_keys(e, {"kind", "damage", "condition", "description"}, bad))
        return where + ".effect: unknown key '" + bad + "'";
    if (k == "apply_condition" && !only_keys(e, {"kind", "condition", "description"}, bad))
        return where + ".effect: unknown key '" + bad + "'";
    SpellDef scratch;   // read_damage writes a SpellDef
    if (e.contains("damage")) {
        if (!read_damage(e["damage"], scratch)) return where + ".effect damage invalid";
        fx.dice = scratch.dice; fx.damage_type = scratch.damage_type;
    }
    if (e.contains("condition")) {
        if (!lookup(kCondition, e["condition"], fx.condition)) return where + ".effect condition invalid";
        fx.applies_condition = true;
    }
    if (k == "save") {
        fx.kind = SpellEffectKind::Save;
        if (!e.contains("ability") || !lookup(kAbility, e["ability"], fx.save_ability)) return where + ".effect ability invalid";
        if (e.contains("damage") != e.contains("on_success"))
            return where + (e.contains("damage") ? ".effect: 'on_success' is a dependency of 'damage'" : ".effect: 'damage' is a dependency of 'on_success'");
        if (e.contains("on_success")) {
            const std::string os = e.value("on_success", "");
            if (os != "half" && os != "none") return where + ".effect on_success must be half or none";
            fx.on_save = os == "half" ? OnSave::Half : OnSave::None;
        }
        if (e.contains("forced_move")) {   // §87 Gust of Wind: a failed save pushes along the line
            const Json& fm = e["forced_move"];
            if (!fm.is_object() || !only_keys(fm, {"mode", "feet"}, bad)) return where + ".effect.forced_move must be {mode, feet}";
            if (fm.value("mode", "") != "line") return where + ".effect.forced_move mode must be line";
            int ft = 0;
            if (!fm.contains("feet") || !feet_5(fm["feet"], ft)) return where + ".effect.forced_move feet must be a positive multiple of 5";
            fx.forced.mode = 3;
            fx.forced.feet = uint16_t(ft);
        }
        if (!e.contains("damage") && !fx.applies_condition && fx.forced.feet == 0)
            return where + ".effect: save needs damage or condition";
    } else {   // no save: rules applies the damage and the condition outright (any non-Save kind)
        fx.kind = SpellEffectKind::ApplyCondition;
        if (k == "damage" && !e.contains("damage")) return where + ".effect damage invalid";
        if (k == "apply_condition" && !e.contains("condition")) return where + ".effect condition invalid";
    }
    return "";
}

// The `zone` object of a kind-zone effect (4.1, 4.2) into s.zone. Cross-field rules that need the rest of the document are
// checked by the caller.
std::string parse_zone(const Json& z, SpellDef& s) {
    if (!z.is_object()) return "zone missing (kind zone needs a zone object)";
    std::string bad;
    if (!only_keys(z, {"shape", "size_ft", "height_ft", "anchor", "flags", "move", "chooses_excluded", "needs_conscious_owner",
                       "triggers", "length_ft", "width_ft", "upcast_size_ft", "ring_size_ft", "sided", "side_ft", "aura_modifier",
                       "aura_bonus_ability", "aura_immunity", "aura_allies_only", "unoccupied", "redirect"}, bad))
        return "zone: unknown key '" + bad + "'";
    static const std::map<std::string, AreaShape> kZoneShape{{"sphere", AreaShape::Sphere}, {"cylinder", AreaShape::Cylinder},
                                                             {"cube", AreaShape::Cube}, {"line", AreaShape::Line}};
    ZoneSpec& zs = s.zone;
    if (!lookup(kZoneShape, z.value("shape", Json()), zs.shape)) return "zone.shape must be sphere, cylinder, cube or line";
    const bool line = zs.shape == AreaShape::Line;
    int v = 0;
    if (line) {
        if (z.contains("size_ft")) return "zone.size_ft not allowed on a line (length_ft / height_ft give a wall's geometry)";
    } else {
        if (!z.contains("size_ft") || !feet_5(z["size_ft"], v)) return "zone.size_ft invalid (5..65530, a multiple of 5)";
        zs.size_ft = uint16_t(v);
    }
    if (line != z.contains("length_ft")) return "zone.length_ft is required for (and only for) lines";
    if (line) {
        if (!feet_5(z["length_ft"], v)) return "zone.length_ft invalid (5..65530, a multiple of 5)";
        zs.length_ft = uint16_t(v);
    }
    const bool blast = line && z.contains("width_ft");
    if (z.contains("width_ft")) {
        if (!line) return "zone.width_ft is only for a creature-anchored line";
        if (!feet_5(z["width_ft"], v)) return "zone.width_ft invalid (5..65530, a multiple of 5)";
        zs.width_ft = uint16_t(v);
    }
    if (blast) {
        if (z.contains("height_ft")) return "zone.height_ft not allowed on a blast line";
    } else if ((zs.shape == AreaShape::Cylinder || line) != z.contains("height_ft"))
        return "zone.height_ft is required for (and only for) cylinders and lines";
    if (z.contains("height_ft")) {
        if (!feet_5(z["height_ft"], v)) return "zone.height_ft invalid (5..65530, a multiple of 5)";
        zs.height_ft = uint16_t(v);
    }
    static const std::map<std::string, ZoneAnchor> kAnchor{{"point", ZoneAnchor::Point}, {"creature", ZoneAnchor::Creature}};
    if (!lookup(kAnchor, z.value("anchor", Json()), zs.anchor)) return "zone.anchor must be point or creature";
    if (zs.width_ft != 0 && zs.anchor != ZoneAnchor::Creature) return "zone.width_ft is only for a creature-anchored line";
    if (z.contains("unoccupied")) {   // Phase 2.3 Flaming Sphere: "in an unoccupied space of your choice"
        if (z["unoccupied"] != Json(true)) return "zone.unoccupied must be true";
        if (zs.anchor != ZoneAnchor::Point) return "zone: unoccupied needs anchor point";
        zs.unoccupied = true;
    }
    if (z.contains("flags")) {
        static const std::map<std::string, uint8_t> kFlag{{"difficult", kZoneDifficult}, {"light_obscured", kZoneLightObscured},
            {"heavy_obscured", kZoneHeavyObscured}, {"magical_darkness", kZoneMagicalDarkness}, {"silence", kZoneSilence},
            {"halve_speed", kZoneHalveSpeed}, {"opaque", kZoneOpaque}, {"daylight", kZoneDaylight}};
        const Json& f = z["flags"];
        if (!f.is_array() || f.empty()) return "zone.flags must be a non-empty array of flag names";
        for (const Json& x : f) {
            uint8_t b = 0;
            if (!lookup(kFlag, x, b)) return "zone.flags: unknown flag";
            if (zs.flags & b) return "zone.flags: duplicate flag";
            zs.flags = uint8_t(zs.flags | b);
        }
    }
    if (z.contains("move")) {
        const Json& m = z["move"];
        if (!m.is_object() || !only_keys(m, {"cost", "feet"}, bad)) return "zone.move must be {cost, feet}";
        const std::string cost = m.value("cost", "");
        if (cost != "action" && cost != "bonus_action") return "zone.move.cost must be action or bonus_action";
        zs.move_cost = cost == "action" ? 1 : 2;
        if (!m.contains("feet") || !feet_5(m["feet"], v)) return "zone.move.feet invalid (5..65530, a multiple of 5)";
        zs.move_ft = uint16_t(v);
    }
    if (z.contains("upcast_size_ft")) {
        if (!feet_5(z["upcast_size_ft"], v)) return "zone.upcast_size_ft invalid (5..65530, a multiple of 5)";
        if (line) return "zone: upcast_size_ft not allowed on a line";
        zs.upcast_size_ft = uint16_t(v);
    }
    if (z.contains("ring_size_ft")) {
        if (!feet_5(z["ring_size_ft"], v)) return "zone.ring_size_ft invalid (5..65530, a multiple of 5)";
        if (!line) return "zone: ring_size_ft needs shape line";
        zs.ring_size_ft = uint16_t(v);
    }
    if (!bool_key(z, "sided", zs.sided)) return "zone.sided must be a boolean";
    if (zs.sided && !line) return "zone: sided needs shape line";
    if (zs.sided != z.contains("side_ft")) return "zone: side_ft is required for (and only for) sided zones";
    if (z.contains("side_ft")) {
        if (!feet_5(z["side_ft"], v)) return "zone.side_ft invalid (5..65530, a multiple of 5)";
        zs.side_ft = uint16_t(v);
    }
    if (z.contains("aura_modifier")) {
        // A passive aura has no duration of its own (it lasts while the creature is in the zone): a closed {stat, bonus, ability}.
        const Json& am = z["aura_modifier"];
        if (!am.is_object() || !only_keys(am, {"stat", "bonus", "ability"}, bad))
            return "zone.aura_modifier must be {stat, bonus, ability}";
        if (am.value("stat", Json()) != "save") return "zone.aura_modifier stat must be save";
        zs.aura_modifier.stat = ModStat::Save;
        if (am.contains("bonus")) {
            if (!small_int(am["bonus"], -30, 30, v)) return "zone.aura_modifier bonus invalid (-30..30)";
            zs.aura_modifier.bonus = int16_t(v);
        }
        if (am.contains("ability")) {
            if (!lookup(kAbility, am["ability"], zs.aura_modifier.ability)) return "zone.aura_modifier ability invalid";
            zs.aura_modifier.has_ability = true;
        }
        zs.aura_modifier.id = spell_id_of(s.content_id + "#aura");
    }
    if (z.contains("aura_bonus_ability")) {
        if (!lookup(kAbility, z["aura_bonus_ability"], zs.aura_bonus_ability)) return "zone.aura_bonus_ability invalid";
        if (!z.contains("aura_modifier")) return "zone: aura_bonus_ability needs aura_modifier";
        zs.has_aura_bonus_ability = true;
    }
    if (z.contains("aura_immunity")) {
        const Json& ai = z["aura_immunity"];
        if (!ai.is_array() || ai.empty()) return "zone.aura_immunity must be a non-empty array of unique conditions";
        for (const Json& x : ai) {
            Condition c{};
            if (!lookup(kCondition, x, c) || (zs.aura_immunity & bit(c))) return "zone.aura_immunity must be a non-empty array of unique conditions";
            zs.aura_immunity |= bit(c);
        }
    }
    if (!bool_key(z, "aura_allies_only", zs.aura_allies_only)) return "zone.aura_allies_only must be a boolean";
    if ((z.contains("aura_modifier") || z.contains("aura_immunity") || zs.aura_allies_only) && zs.anchor != ZoneAnchor::Creature)
        return "zone: aura fields need anchor creature";
    if (!bool_key(z, "chooses_excluded", zs.chooses_excluded)) return "zone.chooses_excluded must be a boolean";
    if (!bool_key(z, "needs_conscious_owner", zs.needs_conscious_owner)) return "zone.needs_conscious_owner must be a boolean";
    if (z.contains("redirect")) {
        const Json& rd = z["redirect"];
        if (!rd.is_object() || !only_keys(rd, {"cost"}, bad)) return "zone.redirect must be {cost}";
        if (rd.value("cost", "") != "bonus_action") return "zone.redirect.cost must be bonus_action";
        zs.redirect_cost = 2;
    }
    if (z.contains("triggers")) {
        static const std::map<std::string, ZoneTrigger> kOn{{"zone_appear", ZoneTrigger::Appear}, {"zone_enter", ZoneTrigger::Enter},
            {"zone_start_turn", ZoneTrigger::StartTurn}, {"zone_end_turn", ZoneTrigger::EndTurn},
            {"zone_move_within", ZoneTrigger::MoveWithin}};
        const Json& ts = z["triggers"];
        if (!ts.is_array() || ts.empty()) return "zone.triggers must be a non-empty array";
        for (std::size_t i = 0; i < ts.size(); ++i) {
            const std::string where = "zone.triggers[" + std::to_string(i) + "]";
            const Json& t = ts[i];
            if (!t.is_object()) return where + " must be an object";
            if (!only_keys(t, {"on", "group", "own_turn_only", "completely_within", "counts_aura_move_as_enter", "while_in_zone",
                               "effect", "region", "loses_action", "auto_success_damage", "auto_success_conditions",
                               "auto_success_no_breath", "shapechanger_disadvantage", "evil_damage_type"}, bad))
                return where + ": unknown key '" + bad + "'";
            ZoneTriggerRow r;
            if (!lookup(kOn, t.value("on", Json()), r.on))
                return where + ".on must be zone_appear, zone_enter, zone_start_turn, zone_end_turn or zone_move_within";
            if (t.contains("group")) {
                if (!small_int(t["group"], 0, 255, v)) return where + ".group invalid (0..255)";
                r.group = uint8_t(v);
            }
            if (!bool_key(t, "own_turn_only", r.own_turn_only) || !bool_key(t, "completely_within", r.completely_within) ||
                !bool_key(t, "counts_aura_move_as_enter", r.counts_aura_move_as_enter) || !bool_key(t, "while_in_zone", r.while_in_zone) ||
                !bool_key(t, "loses_action", r.loses_action) || !bool_key(t, "auto_success_no_breath", r.auto_success_no_breath) ||
                !bool_key(t, "shapechanger_disadvantage", r.shapechanger_disadvantage))
                return where + ": flags must be booleans";
            if (!t.contains("effect")) return where + ".effect missing";
            if (auto m = parse_zone_effect(t["effect"], where, r.effect); !m.empty()) return m;
            if (t.contains("region")) {
                const Json& rg = t["region"];
                if (!rg.is_string() || (rg != "zone" && rg != "zone_or_side")) return where + ".region must be zone or zone_or_side";
                r.region = rg == "zone_or_side" ? 1 : 0;
                if (r.region == 1 && !zs.sided) return where + ": region zone_or_side needs a sided zone";
                if (r.region == 1 && r.on != ZoneTrigger::Appear && r.on != ZoneTrigger::StartTurn && r.on != ZoneTrigger::EndTurn)
                    return where + ": region zone_or_side is only for zone_appear / zone_start_turn / zone_end_turn";
            }
            if (t.contains("auto_success_damage")) {
                const Json& a = t["auto_success_damage"];
                const std::string em = where + ".auto_success_damage must be a non-empty array of unique damage types";
                if (!a.is_array() || a.empty()) return em;
                for (const Json& x : a) {
                    DamageType d{};
                    if (!lookup(kDamage, x, d)) return em;
                    const uint32_t b = bit(d);
                    if (r.auto_success_damage & b) return em;
                    r.auto_success_damage |= b;
                }
            }
            if (t.contains("auto_success_conditions")) {
                const Json& a = t["auto_success_conditions"];
                const std::string em = where + ".auto_success_conditions must be a non-empty array of unique conditions";
                if (!a.is_array() || a.empty()) return em;
                for (const Json& x : a) {
                    Condition c{};
                    if (!lookup(kCondition, x, c) || (r.auto_success_conditions & bit(c))) return em;
                    r.auto_success_conditions |= bit(c);
                }
            }
            if ((r.auto_success_damage || r.auto_success_conditions || r.auto_success_no_breath || r.shapechanger_disadvantage) &&
                r.effect.kind != SpellEffectKind::Save)
                return where + ": auto_success / shapechanger_disadvantage need effect kind save";
            if (t.contains("evil_damage_type")) {
                if (!lookup(kDamage, t["evil_damage_type"], r.evil_damage_type)) return where + ".evil_damage_type invalid";
                if (r.effect.dice.count == 0) return where + ": evil_damage_type needs effect damage";
                r.has_evil_damage_type = true;
            }
            zs.triggers.push_back(r);
        }
    }
    return "";
}

// The cross-field rules of check_spell_zone (4.4), in the validator's order.
std::string check_zone(const Json& j, const SpellDef& s) {
    const ZoneSpec& z = s.zone;
    if (j.contains("area")) return "zone: area not allowed (zone.shape / size_ft give the zone's geometry)";
    if (s.duration == SpellDuration::Instantaneous) return "zone: needs a lasting duration (not instantaneous)";
    if (z.anchor == ZoneAnchor::Creature && s.range_ft != 0) return "zone: anchor creature (an aura on the caster) needs range self";
    if (z.move_cost != 0 && z.anchor != ZoneAnchor::Point) return "zone: move needs anchor point";
    if (zone_blast_line(z) && z.anchor != ZoneAnchor::Creature) return "zone: a blast line needs anchor creature";
    if (z.width_ft != 0 && !zone_blast_line(z)) return "zone: width_ft needs a creature-anchored line";
    if (z.redirect_cost != 0 && !zone_blast_line(z)) return "zone: redirect needs a blast line";
    if (zone_blast_line(z) && s.range_ft != 0) return "zone: a blast line needs range self";
    if ((z.flags & kZoneLightObscured) && (z.flags & kZoneHeavyObscured)) return "zone: flags light_obscured and heavy_obscured are exclusive";
    if (z.flags == 0 && z.triggers.empty() && z.aura_modifier.id == 0 && z.aura_immunity == 0) return "zone: needs triggers or flags (it would do nothing)";
    for (std::size_t i = 0; i < z.triggers.size(); ++i) {
        const ZoneTriggerRow& r = z.triggers[i];
        const std::string where = "zone.triggers[" + std::to_string(i) + "]";
        if (r.own_turn_only && r.on != ZoneTrigger::Enter && r.on != ZoneTrigger::MoveWithin)
            return where + ": own_turn_only is only for zone_enter / zone_move_within";
        if (r.counts_aura_move_as_enter && r.on != ZoneTrigger::Enter) return where + ": counts_aura_move_as_enter is only for zone_enter";
        if (r.while_in_zone && !r.effect.applies_condition) return where + ": while_in_zone needs an effect condition";
        if (r.counts_aura_move_as_enter && z.anchor == ZoneAnchor::Point && z.move_cost == 0)
            return where + ": counts_aura_move_as_enter on a zone that never moves";
    }
    return "";
}

} // namespace

std::string parse_predicate(const Json& p, Predicate& out) {
    if (!p.is_object() || !p.contains("kind") || !p["kind"].is_string()) return "bad predicate";
    const std::string k = p["kind"].get<std::string>();
    using PK = PredicateKind;
    out = Predicate{};
    auto types_mask = [&](const char* key, bool creature) -> std::optional<uint32_t> {
        auto it = p.find(key);
        if (it == p.end() || !it->is_array() || it->empty()) return std::nullopt;
        uint32_t m = 0;
        for (const Json& t : *it) {
            if (creature) { CreatureType c; if (!lookup(kCreatureType, t, c)) return std::nullopt; m |= bit(c); }
            else { DamageType d; if (!lookup(kDamage, t, d)) return std::nullopt; m |= bit(d); }
        }
        return m;
    };
    auto geti = [&](const char* key, int def) {
        auto it = p.find(key);
        return (it != p.end() && it->is_number_integer()) ? it->get<int>() : def;
    };
    if (k == "weapon") {
        const std::string is = p.value("is", "");
        out.kind = PK::Weapon;
        if (is == "melee") out.a = int16_t(WeaponIs::Melee);
        else if (is == "ranged") out.a = int16_t(WeaponIs::Ranged);
        else if (is == "finesse") out.a = int16_t(WeaponIs::Finesse);
        else if (is == "finesse_or_ranged") out.a = int16_t(WeaponIs::FinesseOrRanged);
        else return "bad weapon predicate";
    } else if (k == "advantage_or_ally_adjacent") out.kind = PK::AdvantageOrAllyAdjacent;
    else if (k == "target_creature_type" || k == "not_creature_type") {
        auto m = types_mask("creature_types", true);
        if (!m) return "bad creature_types";
        out.kind = k == "target_creature_type" ? PK::TargetCreatureType : PK::NotCreatureType;
        out.mask = *m;
    } else if (k == "damage_type_is" || k == "damage_type_not") {
        auto m = types_mask("types", false);
        if (!m) return "bad damage types";
        out.kind = k == "damage_type_is" ? PK::DamageTypeIs : PK::DamageTypeNot;
        out.mask = *m;
    } else if (k == "not_crit") out.kind = PK::NotCrit;
    else if (k == "moved_at_least_ft") {
        const int ft = geti("ft", 0);
        if (ft < 5 || ft > 32767) return "bad ft";
        out.kind = PK::MovedAtLeastFt;
        out.a = int16_t(ft);
    } else if (k == "charged_straight") {   // C-CHG §74: the straight final stretch toward the creature hit (ft required)
        const int ft = geti("ft", 0);
        if (ft < 5 || ft > 32767 || ft % 5 != 0) return "bad ft";
        out.kind = PK::ChargedStraight;
        out.a = int16_t(ft);
    } else if (k == "self_hp_below") {
        const int n = geti("num", 0), d = geti("den", 0);
        if (n < 1 || d < 1 || n > 32767 || d > 32767) return "bad self_hp_below";
        out.kind = PK::SelfHpBelow;
        out.a = int16_t(n);
        out.b = int16_t(d);
    } else if (k == "save") {   // the owner rolls: a = ability, b = DC (or the base with dc_from_damage), mask bit 0 = dc_from_damage
        Ability ab;
        const bool from_dmg = p.value("dc_from_damage", false);
        if (!lookup(kAbility, p.value("ability", Json()), ab) || p.contains("dc") == from_dmg) return "bad save predicate";
        const int dc = from_dmg ? geti("base", 0) : geti("dc", 0);
        if (dc < 0 || dc > 30) return "bad save DC";
        out.kind = PK::Save;
        out.a = int16_t(int(ab));
        out.b = int16_t(dc);
        out.mask = from_dmg ? 1u : 0u;
    } else if (k == "target_surprised") out.kind = PK::TargetSurprised;   // EC monster predicates (flagged; schema arm pending, T&C)
    else if (k == "ally_near_target") out.kind = PK::AllyNearTarget;
    else if (k == "weapon_attack") out.kind = PK::WeaponAttack;
    else if (k == "subject_is_caster") out.kind = PK::SubjectIsCaster;   // 7.2u
    else if (k == "subject_hostile") out.kind = PK::SubjectHostile;     // EC loader temp HP (flagged)
    else if (k == "target_below_max_hp") out.kind = PK::TargetBelowMaxHp;   // 7.2y Colossus Slayer
    else if (k == "attack_from_feature") {   // 7.2zb Open Hand: sim resolves `feature` to its compiled bonus attack id
        const std::string f = p.value("feature", "");
        if (f.empty()) return "bad attack_from_feature feature";
        out.kind = PK::AttackFromFeature;
        out.mask = spell_id_of(f);
    }
    else if (k == "owner_creature_type") {                               // 7.2u
        auto m = types_mask("creature_types", true);
        if (!m) return "bad creature_types";
        out.kind = PK::OwnerCreatureType;
        out.mask = *m;
    }
    else if (k == "target_tag" || k == "not_target_tag") {   // EC deferred monsters (flagged; schema arm pending, T&C): ghoul
        const std::string tag = p.value("tag", "");
        if (tag.empty()) return "bad tag";
        out.kind = k == "target_tag" ? PK::TargetTag : PK::NotTargetTag;
        out.mask = spell_id_of(tag);
    }   // Director #158 (flagged; schema arm pending, T&C)
    else if (k == "damage_at_most") {
        const int n = geti("amount", 0);
        if (n < 1 || n > 32767) return "bad damage_at_most amount";
        out.kind = PK::DamageAtMost;
        out.a = int16_t(n);
    } else return "unknown predicate '" + k + "'";
    return "";
}

// spell@1 `ends_on` (7.2zc / 7.2zd; 7.2zg adds damage and shake_awake): unique, non-empty -> kEndsOn* bits.
std::string read_ends_on(const Json& eo, uint8_t& out) {
    constexpr const char* kBad = "effect ends_on must be a non-empty list of attack, cast, harmful_cast, damage, shake_awake";
    if (!eo.is_array() || eo.empty()) return kBad;
    for (const Json& v : eo) {
        const std::string w = v.is_string() ? v.get<std::string>() : "";
        const uint8_t b = w == "attack" ? kEndsOnAttack : w == "cast" ? kEndsOnCast : w == "harmful_cast" ? kEndsOnHarmfulCast
                        : w == "damage" ? kEndsOnDamage : w == zg::kShakeAwake ? kEndsOnShakeAwake : uint8_t(0);
        if (b == 0) return kBad;
        if (out & b) return "effect ends_on items must be unique";
        out = uint8_t(out | b);
    }
    return "";
}

// 7.2zg `exempt_senses` (Blur, Mirror Image share the key and the list): distinct sense names -> kSense* bits.
bool read_exempt_senses(const Json& e, uint8_t& out) {
    static const std::map<std::string, uint8_t> kSenses{{"blindsight", kSenseBlindsight}, {"tremorsense", kSenseTremorsense},
                                                        {"truesight", kSenseTruesight}};
    const Json& v = e[zg::kExemptSenses];
    if (!v.is_array() || v.empty()) return false;
    uint8_t m = 0;
    for (const Json& x : v) {
        uint8_t b = 0;
        if (!lookup(kSenses, x, b) || (m & b)) return false;
        m = uint8_t(m | b);
    }
    out = m;
    return true;
}
constexpr const char* kExemptSensesError = "effect exempt_senses must be distinct senses (blindsight, tremorsense, truesight), at least one";

std::string parse_modifier(const Json& m, ModifierSpec& out, const Json** table) {
    if (!m.is_object()) return "modifier must be an object";
    static const std::map<std::string, ModStat> kStat{{"attack_roll", ModStat::AttackRoll}, {"save", ModStat::Save},
        {"ability_check", ModStat::AbilityCheck}, {"ac", ModStat::Ac}, {"speed", ModStat::Speed}, {"damage", ModStat::Damage},
        {"temp_hp", ModStat::TempHp}, {"resistance", ModStat::Resistance}, {"attacks_against", ModStat::AttacksAgainst},
        {"no_reactions", ModStat::NoReactions}, {"no_healing", ModStat::NoHealing},   // 7.2u markers
        {zg::kOutlined, ModStat::Outlined},   // 7.2zg Faerie Fire (a state)
        {zi::kBonusDash, ModStat::BonusDash}, {zi::kHalveWeaponDamage, ModStat::HalveWeaponDamage},
        {zi::kShareDamage, ModStat::ShareDamage}};   // 7.2zi
    out = ModifierSpec{};
    if (!lookup(kStat, m.value("stat", Json()), out.stat)) return "modifier stat invalid";
    if (m.contains("bonus")) { int b = 0; if (!small_int(m["bonus"], -32767, 32767, b)) return "modifier bonus invalid"; out.bonus = int16_t(b); }
    if (m.contains("bonus_table")) {
        if (!table) return "modifier bonus_table is not allowed here";
        if (m.contains("bonus")) return "modifier bonus and bonus_table together";
        *table = &m["bonus_table"];
    }
    if (m.contains("die")) {
        if (!m["die"].is_string()) return "modifier die invalid";
        std::string d = m["die"].get<std::string>();
        if (!d.empty() && d[0] == '-') { out.die_mult = -1; d.erase(0, 1); }
        auto pd = parse_dice(d);
        if (!pd) return "modifier die invalid";
        out.die = *pd;
    }
    if (m.contains("sign")) {   // 7.2ze Bless (plus) / Bane (minus); default plus
        const std::string sg = m["sign"].is_string() ? m["sign"].get<std::string>() : "";
        if (sg != "plus" && sg != "minus") return "modifier sign must be plus or minus";
        if (!m.contains("die")) return "modifier sign needs die";
        if (out.die_mult < 0) return "modifier sign and a negative die together";
        if (sg == "minus") out.die_mult = -1;
    }
    if (m.contains("mode")) {
        const std::string md = m["mode"].is_string() ? m["mode"].get<std::string>() : "";
        if (md == "advantage") out.mode = RollMode::Advantage;
        else if (md == "disadvantage") out.mode = RollMode::Disadvantage;
        else return "modifier mode invalid";
    }
    if (m.contains("speed_scale")) {
        const Json& sc = m["speed_scale"];
        int n = 1, d = 1;
        if (sc.is_string() && sc.get<std::string>() == "half") { n = 1; d = 2; }
        else if (sc.is_string() && sc.get<std::string>() == "double") { n = 2; d = 1; }
        else if (!sc.is_object() || !sc.contains("num") || !sc.contains("den") || !small_int(sc["num"], 1, 255, n) || !small_int(sc["den"], 1, 255, d))
            return "modifier speed_scale invalid";
        out.speed_num = uint8_t(n);
        out.speed_den = uint8_t(d);
    } else if (out.stat == ModStat::Speed) return "speed modifier needs speed_scale";
    if (m.contains(zi::kAllDamage)) {   // 7.2zi Warding Bond: every damage type
        if (out.stat != ModStat::Resistance || !m[zi::kAllDamage].is_boolean() || !m[zi::kAllDamage].get<bool>())
            return "modifier all_damage must be true on a resistance modifier";
        if (m.contains("damage_type")) return "modifier all_damage and damage_type together";
        out.resist_all = 1;
    } else if (m.contains("damage_type")) {
        if (!lookup(kDamage, m["damage_type"], out.damage_type)) return "modifier damage_type invalid";
        out.has_damage_type = true;
    } else if (out.stat == ModStat::Resistance) return "resistance modifier needs damage_type";
    if (m.contains("ability")) {
        if (m["ability"].is_string() && m["ability"].get<std::string>() == "chosen") {   // 7.2zc: the caster's cast-time choice
            if (out.stat != ModStat::AbilityCheck && out.stat != ModStat::Save)   // Phase 3: saving throws made with the chosen ability
                return "modifier ability chosen: ability_check and save modifiers only";
            out.chosen_ability = true;
        } else {
            if (!lookup(kAbility, m["ability"], out.ability)) return "modifier ability invalid";
            out.has_ability = true;
        }
    }
    if (out.stat == ModStat::HalveWeaponDamage) {   // 7.2zi: Strength weapon attacks only; scope_ability 1, not a save scope
        if (!out.has_ability || out.ability != Ability::Str) return "halve_weapon_damage needs ability str";
        out.scope_ability = 1;
        out.has_ability = false;
    }
    static const std::map<std::string, ModAppliesTo> kApplies{{"self", ModAppliesTo::Self}, {"target", ModAppliesTo::Target},
                                                              {"allies_within_30", ModAppliesTo::AlliesWithin30},
                                                              {"attackers", ModAppliesTo::Attackers}};   // 7.2zd
    out.applies_to = ModAppliesTo::Target;
    if (m.contains("applies_to") && m["applies_to"].is_array()) {   // 7.2ze: the rolls a target's row applies to (Bless / Bane)
        uint8_t rolls = 0;
        const Json& rl = m["applies_to"];
        if (rl.empty()) return "modifier applies_to rolls must be a non-empty list of attack, save";
        for (const Json& r : rl) {
            const std::string rk = r.is_string() ? r.get<std::string>() : "";
            const uint8_t b = rk == "attack" ? kRollAttack : rk == "save" ? kRollSave : uint8_t(0);
            if (b == 0) return "modifier applies_to rolls must be a non-empty list of attack, save";
            if (rolls & b) return "modifier applies_to rolls items must be unique";
            rolls = uint8_t(rolls | b);
        }
        if (out.stat != ModStat::AttackRoll && out.stat != ModStat::Save) return "modifier applies_to rolls: attack_roll or save modifiers only";
        const uint8_t own = out.stat == ModStat::AttackRoll ? kRollAttack : kRollSave;
        if (!(rolls & own)) return "modifier applies_to rolls must include the modifier's own stat";
        if (out.die.count == 0) return "modifier applies_to rolls needs die";
        out.also_rolls = uint8_t(rolls & ~own);
    } else if (m.contains("applies_to") && !lookup(kApplies, m["applies_to"], out.applies_to)) return "modifier applies_to invalid";
    if (out.applies_to == ModAppliesTo::Attackers && out.stat != ModStat::AttackRoll)
        return "modifier applies_to attackers: attack_roll modifiers only";
    const std::string st = m.value("stacks", "replace");
    if (st != "replace" && st != "stack") return "modifier stacks invalid";
    out.stack = st == "stack";
    if (!m.contains("duration") || !m["duration"].is_object()) return "modifier duration required";
    const Json& du = m["duration"];
    const std::string dk = du.value("kind", "");
    if (dk == "rounds") {
        int n = 0;
        if (!du.contains("n") || !small_int(du["n"], 1, 65535, n)) return "modifier duration n invalid";
        out.expiry = 1;
        out.rounds = uint16_t(n);
    } else if (dk == "until_start_of_caster_turn") out.until_caster_turn = true;
    else if (dk == "until_end_of_target_turn") out.expiry = 2;
    else if (dk == "until_end_of_caster_next_turn") out.expiry = 3;   // 7.2u (Guiding Bolt, Chill Touch)
    else if (dk == "until_start_of_target_turn") out.expiry = 4;      // 7.2u (Shocking Grasp)
    else if (dk == "concentration") out.concentration = true;
    else if (dk != "until_rest") return "modifier duration kind invalid";
    if (m.contains("consume")) {   // next_attack | next_attack_against | until_damaged
        const std::string cn = m["consume"].is_string() ? m["consume"].get<std::string>() : "";
        if (cn == "next_attack") out.consume = 1;
        else if (cn == "next_attack_against") out.consume = 2;
        else if (cn == "until_damaged") out.consume = 3;
        else return "modifier consume invalid";
    }
    if (m.contains("speed_sub")) {
        int v = 0;
        if (out.stat != ModStat::Speed || !small_int(m["speed_sub"], 1, 255, v)) return "modifier speed_sub invalid";
        out.speed_sub = uint8_t(v);
    }
    if (m.contains("ac_floor")) {
        int v = 0;
        if (out.stat != ModStat::Ac || !small_int(m["ac_floor"], 1, 40, v)) return "modifier ac_floor invalid";
        out.ac_floor = int16_t(v);
        out.ac_floor_dex = m.value("ac_floor_dex", false);
    } else if (m.contains("ac_floor_dex")) return "modifier ac_floor_dex needs ac_floor";
    if (m.contains("per_turn")) {
        if (out.stat != ModStat::TempHp || !m["per_turn"].is_boolean()) return "modifier per_turn invalid";
        out.per_turn = m["per_turn"].get<bool>();
    }
    if (m.contains("when")) {
        if (!m["when"].is_array()) return "modifier when invalid";
        if (out.stat == ModStat::Save || out.stat == ModStat::AbilityCheck || out.stat == ModStat::Speed ||
            out.stat == ModStat::Resistance || out.stat == ModStat::TempHp)
            return "modifier when is not available on this stat";
        for (const Json& p : m["when"]) {
            Predicate pr;
            if (auto e = parse_predicate(p, pr); !e.empty()) return "modifier when: " + e;
            out.when.push_back(pr);
        }
    }
    const bool has_bonus = m.contains("bonus") || m.contains("bonus_table");
    switch (out.stat) {
        case ModStat::Ac: if (!has_bonus && out.ac_floor == 0) return "modifier needs bonus or ac_floor"; break;
        case ModStat::TempHp: if (!has_bonus) return "modifier needs bonus"; break;
        case ModStat::AttacksAgainst: if (out.mode == RollMode::Normal) return "attacks_against needs mode"; break;
        case ModStat::AttackRoll: case ModStat::Save: case ModStat::AbilityCheck:
            if (!has_bonus && out.die.count == 0 && out.mode == RollMode::Normal) return "modifier needs bonus, die or mode";
            break;
        case ModStat::Damage: if (!has_bonus && out.die.count == 0) return "damage modifier needs bonus, bonus_table or die"; break;
        default: break;
    }
    return "";
}

SpellLoad spell_from_json(const Json& j) {
    // Mirrors schemas/spell/v1.schema.json plus tools/validate check_spell (same rules, same wording).
    if (!j.is_object() || j.value("$schema", "") != "spell@1") return err("not a spell@1 document");
    SpellDef s;
    std::vector<std::pair<std::string, std::string>> refs;
    if (!j.contains("id") || !j["id"].is_string()) return err("id missing");
    s.content_id = j["id"].get<std::string>();
    if (s.content_id.find(".spell.") == std::string::npos) return err("id must be '<ns>.spell.<name>'");
    s.id = spell_id_of(s.content_id);
    int lvl = 0;
    if (!j.contains("level") || !small_int(j["level"], 0, 9, lvl)) return err("level must be 0..9");
    s.level = uint8_t(lvl);
    s.ritual = j.value("ritual", false);
    s.evocation = j.value("school", "") == "evocation";   // R-G14 Sculpt Spells (rules #109 hand-off a); spell@1 requires school

    const Json ct = j.value("casting_time", Json::object());
    const std::string ck = ct.value("kind", "");
    const bool has_trigger = ct.contains("trigger");
    if (ck == "action") s.casting_time = CastingTime::Action;
    else if (ck == "bonus_action") s.casting_time = CastingTime::BonusAction;
    else if (ck == "reaction") s.casting_time = CastingTime::Reaction;
    else if (ck == "minute" || ck == "hour") {
        s.casting_time = ck == "minute" ? CastingTime::Minute : CastingTime::Hour;
        int a = 0;
        if (!ct.contains("amount") || !small_int(ct["amount"], 1, 255, a)) return err("casting_time.amount required for minute/hour");
        s.casting_amount = uint8_t(a);
    } else return err("casting_time.kind invalid");
    if ((s.casting_time == CastingTime::Reaction) != has_trigger) return err("casting_time.trigger is required for (and only for) reactions");
    if (has_trigger) {
        const Json& tr = ct["trigger"];
        const std::string tk = tr.value("kind", "");
        if (tk == "being_hit") s.reaction_trigger = ReactionTrigger::BeingHit;
        else if (tk == "spell_cast") s.reaction_trigger = ReactionTrigger::SpellCast;
        else if (tk == zg::kTriggerDamaged) s.reaction_trigger = ReactionTrigger::Damaged;   // 7.2zg Hellish Rebuke
        else return err("casting_time.trigger.kind must be being_hit, spell_cast or damaged");
        if (tr.contains("or_targeted_by")) {
            if (tk != "being_hit") return err("casting_time.trigger.or_targeted_by is only for being_hit");
            for (const Json& r : tr["or_targeted_by"]) {
                if (!r.is_string() || r.get<std::string>().find(".spell.") == std::string::npos)
                    return err("casting_time.trigger.or_targeted_by entries must be spell ids");
                s.or_targeted_by.push_back(spell_id_of(r.get<std::string>()));
                refs.emplace_back("casting_time.trigger.or_targeted_by", r.get<std::string>());
            }
        }
        s.requires_sight = tr.value("requires_sight", false);
    }

    // range: self = 0 ft, touch = 5 ft (adjacent; sim checks reach), ranged = feet (>= 5).
    const Json rg = j.value("range", Json::object());
    const std::string rk = rg.value("kind", "");
    int ft = 0;
    if (rk == "self" && !rg.contains("feet")) s.range_ft = 0;
    else if (rk == "touch" && !rg.contains("feet")) s.range_ft = 5;
    else if (rk == "ranged" && rg.contains("feet") && small_int(rg["feet"], 5, 65535, ft) && ft % 5 == 0) s.range_ft = uint16_t(ft);
    else return err("range invalid (ranged needs feet >= 5, a multiple of 5)");

    if (j.contains("area")) {
        const Json& a = j["area"];
        static const std::map<std::string, AreaShape> kShape{{"cone", AreaShape::Cone}, {"cube", AreaShape::Cube},
            {"cylinder", AreaShape::Cylinder}, {"line", AreaShape::Line}, {"sphere", AreaShape::Sphere}};
        if (!lookup(kShape, a.value("shape", Json()), s.area)) return err("area.shape invalid");
        int v = 0;
        if (!a.contains("size_ft") || !small_int(a["size_ft"], 5, 65535, v)) return err("area.size_ft invalid");
        s.area_size_ft = uint16_t(v);
        if ((s.area == AreaShape::Line) != a.contains("width_ft")) return err("area.width_ft is required for (and only for) lines");
        if ((s.area == AreaShape::Cylinder) != a.contains("height_ft")) return err("area.height_ft is required for (and only for) cylinders");
        if (a.contains("width_ft")) { if (!small_int(a["width_ft"], 5, 65535, v)) return err("area.width_ft invalid"); s.area_width_ft = uint16_t(v); }
        if (a.contains("height_ft")) { if (!small_int(a["height_ft"], 5, 65535, v)) return err("area.height_ft invalid"); s.area_height_ft = uint16_t(v); }
    }

    const Json c = j.value("components", Json::object());
    if (c.value("v", false)) s.components |= kComponentV;
    if (c.value("s", false)) s.components |= kComponentS;
    if (c.contains("m")) {
        const Json& m = c["m"];
        if (!m.is_object() || !m.contains("text")) return err("components.m needs text");
        s.components |= kComponentM;
        int cost = 0;
        if (m.contains("cost_cp")) { if (!small_int(m["cost_cp"], 1, 2147483647, cost)) return err("components.m.cost_cp invalid"); s.material_cost_cp = uint32_t(cost); }
        s.material_consumed = m.value("consumed", false);
        if (m.contains("item")) {
            if (!m["item"].is_string() || m["item"].get<std::string>().empty()) return err("components.m.item invalid");
            s.material_item = m["item"].get<std::string>();
        }
        // consumed without cost_cp loads (Protection from Evil and Good); it has no effect: the sim consumes a material only
        // when material_cost_cp > 0 (combat.cpp), so nothing is checked or removed.
    }
    if (s.components == 0) return err("components: at least one of v, s, m");
    if (j.contains("ignores_cover")) {   // 7.2t: no benefit from half / three-quarters cover (Sacred Flame)
        if (!j["ignores_cover"].is_boolean()) return err("ignores_cover invalid");
        s.ignores_cover = j["ignores_cover"].get<bool>();
    }

    const Json du = j.value("duration", Json::object());
    static const std::map<std::string, SpellDuration> kDur{{"instantaneous", SpellDuration::Instantaneous},
        {"rounds", SpellDuration::Rounds}, {"minutes", SpellDuration::Minutes}, {"hours", SpellDuration::Hours},
        {"until_start_of_caster_turn", SpellDuration::UntilStartOfCasterTurn},
        {"until_dispelled", SpellDuration::UntilDispelled}, {"special", SpellDuration::Special}};
    if (!lookup(kDur, du.value("kind", Json()), s.duration)) return err("duration.kind invalid");
    const bool timed = s.duration == SpellDuration::Rounds || s.duration == SpellDuration::Minutes || s.duration == SpellDuration::Hours;
    int amt = 0;
    if (timed != du.contains("amount")) return err("duration.amount is required for (and only for) rounds/minutes/hours");
    if (timed) { if (!small_int(du["amount"], 1, 65535, amt)) return err("duration.amount invalid"); s.duration_amount = uint16_t(amt); }
    s.concentration = du.value("concentration", false);
    if (du.contains("concentration") && (s.duration == SpellDuration::Instantaneous || s.duration == SpellDuration::UntilStartOfCasterTurn))
        return err("duration.concentration needs a lasting duration");

    // targets: omitted = one creature (Save/Heal), or per dart/beam, or self.
    const bool has_targets = j.contains("targets");
    if (has_targets) {
        const Json& t = j["targets"];
        int n = 0;
        if (!t.contains("count") || !small_int(t["count"], 1, 255, n)) return err("targets.count invalid");
        s.targets = uint8_t(n);
        if (t.contains("creature_type")) {
            for (const Json& ty : t["creature_type"]) {
                CreatureType ct2;
                if (!lookup(kCreatureType, ty, ct2)) return err("targets.creature_type invalid");
                s.target_types |= bit(ct2);
            }
        }
        if (t.contains("max_spread_ft")) {
            int v = 0;
            if (!small_int(t["max_spread_ft"], 5, 65535, v)) return err("targets.max_spread_ft invalid");
            s.max_spread_ft = uint16_t(v);
        }
    }

    if (!j.contains("effects") || !j["effects"].is_array() || j["effects"].empty()) return err("effects missing");
    // The spellcasting ability check of counter and dispel: {ability: spellcasting, dc_base, plus: spell_level}, required,
    // dc_base 1..99 (DC = dc_base + the target spell's level). False on any other shape.
    auto read_spell_check = [](const Json& fx, uint8_t& dc_base_out) -> bool {
        const Json chk = fx.value("check", Json::object());
        int base = 0;
        if (chk.value("ability", "") != "spellcasting" || chk.value("plus", "") != "spell_level" ||
            !chk.contains("dc_base") || !small_int(chk["dc_base"], 1, 99, base))
            return false;
        dc_base_out = uint8_t(base);
        return true;
    };
    // One effect object -> the per-effect fields of `t` (kind, damage, save, condition, ...). Returns "" or an error.
    auto parse_effect = [&](const Json& e, SpellDef& s, std::string& kind) -> std::string {
        kind = e.is_object() ? e.value("kind", "") : "";
        if (kind == "spell_attack") {
            s.kind = SpellEffectKind::SpellAttack;
            const std::string atk = e.value("attack", "");
            if (atk != "melee" && atk != "ranged") return ("effect attack: '" + atk + "' is not one of ['melee', 'ranged']");
            s.melee = atk == "melee";
            if (e.contains("heal_caster")) {   // Phase 2.3 Vampiric Touch: half the damage dealt heals the caster
                if (e["heal_caster"] != Json("half_damage")) return ("effect heal_caster must be half_damage");
                s.heal_caster_half = true;
            }
            if (e.contains(zi::kHitOnly)) {   // 7.2zi Ray of Enfeeblement: the attack deals no hit points
                if (!e[zi::kHitOnly].is_boolean() || !e[zi::kHitOnly].get<bool>()) return ("effect hit_only must be true");
                if (e.contains("damage")) return ("effect hit_only and damage together");
                s.hit_only = true;
            } else if (!e.contains("damage") || !read_damage(e["damage"], s)) return ("effect damage invalid");
            int b = 1;
            if (e.contains("beams") && !small_int(e["beams"], 1, 255, b)) return ("effect beams invalid");
            s.beams = uint8_t(b);
            if (e.contains(zg::kOnMiss)) {   // 7.2zg Acid Arrow
                if (e[zg::kOnMiss] != Json("half")) return ("effect on_miss must be half");
                s.miss_half = true;
            }
        } else if (kind == "save") {
            s.kind = SpellEffectKind::Save;
            if (!e.contains("ability") || !lookup(kAbility, e["ability"], s.save_ability)) return ("effect ability invalid");
            if (e.contains("ends_on")) {   // 7.2zg Hypnotic Pattern: the condition ends on damage / a shake awake
                if (!e.contains("condition")) return ("effect ends_on on a save effect needs a condition");
                if (auto m = read_ends_on(e["ends_on"], s.ends_on); !m.empty()) return m;
            }
            if (e.contains("damage") != e.contains("on_success"))
                return (e.contains("damage") ? "'on_success' is a dependency of 'damage'" : "effect on_success needs damage ('damage' is a dependency of 'on_success')");
            if (e.contains("damage") && !read_damage(e["damage"], s)) return ("effect damage invalid");
            if (e.contains("on_success")) {
                const std::string os = e.value("on_success", "");
                if (os != "half" && os != "none") return ("effect on_success must be half or none");
                s.on_save = os == "half" ? OnSave::Half : OnSave::None;
            }
            const bool chosen = e.contains("condition") && e["condition"] == Json("chosen");
            if (chosen != e.contains("choices"))   // 7.2ze Blindness/Deafness: the caster picks at cast (ActionRequest::condition_choice)
                return (chosen ? "effect condition chosen needs choices" : "effect choices needs condition chosen");
            if (chosen) {
                const Json& ch = e["choices"];
                if (!ch.is_array() || ch.size() < 2 || ch.size() > 4) return ("effect choices must be a list of 2..4 conditions");
                uint32_t seen = 0;
                for (const Json& c : ch) {
                    Condition cd;
                    if (!lookup(kCondition, c, cd)) return ("effect choices must be a list of 2..4 conditions");
                    if (seen & bit(cd)) return ("effect choices items must be unique");
                    seen |= bit(cd);
                    s.condition_choices.push_back(cd);
                }
                s.condition = s.condition_choices[0];
                s.applies_condition = true;
            } else if (e.contains("condition")) {
                if (!lookup(kCondition, e["condition"], s.condition)) return ("effect condition invalid");
                s.applies_condition = true;
            }
            if (e.contains("repeat_save")) {
                if (!s.applies_condition) return ("effect repeat_save needs condition ('condition' is a dependency of 'repeat_save')");
                static const std::map<std::string, RepeatSave> kRep{{"start_of_turn", RepeatSave::StartOfTurn},
                    {"end_of_turn", RepeatSave::EndOfTurn}, {"on_damage", RepeatSave::OnDamage},
                    {"end_of_turn_unseen", RepeatSave::EndOfTurnUnseen},                  // 7.2v Fear
                    {"end_of_turn_or_damage_advantage", RepeatSave::EndOfTurnOrDamageAdv}};   // 7.2v Hideous Laughter
                if (!lookup(kRep, e["repeat_save"], s.repeat_save)) return ("effect repeat_save invalid");
            }
            if (e.contains("control")) {   // 7.2v control conditions
                static const std::map<std::string, ControlKind> kCtl{{"turned", ControlKind::Turned}, {"fear", ControlKind::Fear},
                    {"laughter", ControlKind::Laughter}, {"command", ControlKind::Command}};
                if (!lookup(kCtl, e["control"], s.control)) return ("effect control invalid");
                if (e.contains("control_excludes_creature_types")) {
                    const Json& a = e["control_excludes_creature_types"];
                    if (!a.is_array() || a.empty()) return ("effect control_excludes_creature_types invalid");
                    for (const Json& ty : a) {
                        CreatureType ct2;
                        if (!lookup(kCreatureType, ty, ct2)) return ("effect control_excludes_creature_types invalid");
                        s.control_excluded |= bit(ct2);
                    }
                }
                if (e.contains("control_min_int")) {
                    int n = 0;
                    if (!small_int(e["control_min_int"], 1, 30, n)) return ("effect control_min_int invalid");
                    s.control_min_int = uint8_t(n);
                }
                if (e.contains("destroy_undead_max_cr8")) {
                    int n = 0;
                    if (!small_int(e["destroy_undead_max_cr8"], 4, 32, n) || (n != 4 && n != 8 && n != 16 && n != 24 && n != 32))
                        return ("effect destroy_undead_max_cr8 invalid (4, 8, 16, 24 or 32)");
                    s.destroy_cr8_max = uint16_t(n);
                }
            } else if (e.contains("control_excludes_creature_types") || e.contains("control_min_int") || e.contains("destroy_undead_max_cr8")) {
                return ("effect control_* needs control ('control' is a dependency)");
            }
            if (e.contains(zj::kAlsoDamage)) {   // 7.2zj Ice Storm: a second packet, not scaled by upcast
                if (!e.contains("damage")) return ("effect also_damage needs damage");
                SpellDef scratch;
                if (!read_damage(e[zj::kAlsoDamage], scratch)) return ("effect also_damage invalid");
                s.has_also_damage = true;
                s.also_dice = scratch.dice;
                s.also_damage_type = scratch.damage_type;
            }
            if (e.contains(zj::kDifficultTerrain)) {
                const Json& dt = e[zj::kDifficultTerrain];
                if (!dt.is_object() || dt.size() != 1 || !dt.contains("until") || dt["until"] != Json(zj::kUntilEndOfCasterNextTurn))
                    return ("effect difficult_terrain must be {until: until_end_of_caster_next_turn}");
                s.difficult_until = 1;
            }
            if (e.contains(zj::kSuppressConditions)) {
                if (s.applies_condition) return ("effect suppress_conditions and condition together");
                const Json& list = e[zj::kSuppressConditions];
                if (!list.is_array() || list.empty())
                    return ("effect suppress_conditions must be a non-empty list of charmed or frightened");
                for (const Json& c : list) {
                    Condition cd;
                    if (!lookup(kCondition, c, cd) || (cd != Condition::Charmed && cd != Condition::Frightened))
                        return ("effect suppress_conditions must be a non-empty list of charmed or frightened");
                    if (s.suppress_conditions & bit(cd)) return ("effect suppress_conditions items must be unique");
                    s.suppress_conditions |= bit(cd);
                }
            }
            auto zj_true = [&](const char* key, const char* msg) -> std::string {
                if (!e.contains(key)) return "";
                if (!e[key].is_boolean() || !e[key].get<bool>()) return msg;
                return "";
            };
            if (auto m = zj_true(zj::kHostileSaveAdvantage, "effect hostile_save_advantage must be true"); !m.empty()) return m;
            if (e.contains(zj::kHostileSaveAdvantage)) s.hostile_save_advantage = true;
            if (auto m = zj_true(zj::kEndsOnAllyHarm, "effect ends_on_ally_harm must be true"); !m.empty()) return m;
            if (e.contains(zj::kEndsOnAllyHarm)) s.ends_on_ally_harm = true;
            if (auto m = zj_true(zj::kCasterSeesTarget, "effect caster_sees_target must be true"); !m.empty()) return m;
            if (e.contains(zj::kCasterSeesTarget)) s.caster_sees_target = true;
            if (auto m = zj_true(zj::kRequiresHearing, "effect requires_hearing must be true"); !m.empty()) return m;
            if (e.contains(zj::kRequiresHearing)) s.requires_hearing = true;
            if (e.contains(zj::kCharmImmune)) {
                if (!e[zj::kCharmImmune].is_boolean() || !e[zj::kCharmImmune].get<bool>()) return ("effect charm_immune must be true");
                if (!s.applies_condition || s.condition != Condition::Charmed) return ("effect charm_immune needs condition charmed");
                s.charm_immune = true;
            }
            if (e.contains(zj::kEndsOnRestoration)) {
                if (!e[zj::kEndsOnRestoration].is_boolean() || !e[zj::kEndsOnRestoration].get<bool>())
                    return ("effect ends_on_restoration must be true");
                if (!s.applies_condition || s.condition != Condition::Charmed) return ("effect ends_on_restoration needs condition charmed");
                s.ends_on_restoration = true;
            }
            if (!e.contains("damage") && !s.applies_condition && s.control == ControlKind::None && s.suppress_conditions == 0)
                return ("save effect needs damage, condition or control");
        } else if (kind == "heal") {
            s.kind = SpellEffectKind::Heal;
            auto d = e.contains("dice") && e["dice"].is_string() ? parse_dice(e["dice"].get<std::string>()) : std::nullopt;
            if (!d) return ("effect dice invalid");
            s.dice = *d;
            s.add_spellcasting_modifier = e.value("add_spellcasting_modifier", false);
            if (e.contains("excludes_creature_type")) {
                for (const Json& ty : e["excludes_creature_type"]) {
                    CreatureType ct2;
                    if (!lookup(kCreatureType, ty, ct2)) return ("effect excludes_creature_type invalid");
                    s.excluded_types |= bit(ct2);
                }
            }
        } else if (kind == "auto_hit") {
            s.kind = SpellEffectKind::AutoHit;
            int darts = 0;
            if (!e.contains("darts") || !small_int(e["darts"], 1, 255, darts)) return ("effect darts invalid");
            s.darts = uint8_t(darts);
            if (!e.contains("damage") || !read_damage(e["damage"], s)) return ("effect damage invalid");
            static const std::map<std::string, DartDistribution> kDist{{"any", DartDistribution::Any},
                {"single", DartDistribution::Single}, {"distinct", DartDistribution::Distinct}};
            if (!lookup(kDist, e.value("distribution", Json()), s.distribution)) return ("effect distribution must be any, single or distinct");
            if (!e.contains("simultaneous") || !e["simultaneous"].is_boolean()) return ("effect simultaneous required");
            s.simultaneous = e["simultaneous"].get<bool>();
            s.targets = 0;   // per dart (distribution), not a creature count
        } else if (kind == "ac_bonus") {
            s.kind = SpellEffectKind::AcBonus;
            int b = 0;
            if (!e.contains("bonus") || !small_int(e["bonus"], 1, 20, b)) return ("effect bonus invalid");
            s.ac_bonus = int8_t(b);
            if (e.contains("blocks_spell")) {
                if (!e["blocks_spell"].is_string() || e["blocks_spell"].get<std::string>().find(".spell.") == std::string::npos)
                    return ("effect blocks_spell must be a spell id");
                s.blocks_spell = spell_id_of(e["blocks_spell"].get<std::string>());
                refs.emplace_back("effect blocks_spell", e["blocks_spell"].get<std::string>());
            }
        } else if (kind == "counter") {
            s.kind = SpellEffectKind::Counter;
            if (e.value("auto_max_level", "") != "slot") return ("effect auto_max_level must be slot");
            if (!read_spell_check(e, s.counter_dc_base)) return ("effect check must be {ability: spellcasting, dc_base, plus: spell_level}");
        } else if (kind == "apply_modifier") {   // row 12: a timed modifier; primary effect only, no bonus_table (no class level)
            s.kind = SpellEffectKind::ApplyModifier;
            if (!e.contains("modifier")) return ("effect modifier required");
            if (auto m = parse_modifier(e["modifier"], s.modifier); !m.empty()) return ("effect " + m);
            s.modifier.id = spell_id_of(s.content_id + "#modifier");
            if (e.contains(zg::kExemptSenses)) {   // 7.2zg Blur
                if (s.modifier.stat != ModStat::AttacksAgainst) return ("effect exempt_senses needs an attacks_against modifier");
                if (!read_exempt_senses(e, s.modifier.exempt_senses)) return (kExemptSensesError);
            }
            if (e.contains(zg::kDamageTypeChoices)) {   // 7.2zg Protection from Energy: ActionRequest::damage_choice picks the type
                if (s.modifier.stat != ModStat::Resistance) return ("effect damage_type_choices needs a resistance modifier");
                const Json& dc = e[zg::kDamageTypeChoices];
                bool ok = dc.is_array() && dc.size() >= 2 && dc.size() <= 13, listed = false;
                for (std::size_t k = 0; ok && k < dc.size(); ++k) {
                    DamageType t{};
                    ok = lookup(kDamage, dc[k], t) && std::find(s.damage_choices.begin(), s.damage_choices.end(), t) == s.damage_choices.end();
                    if (ok) { s.damage_choices.push_back(t); listed = listed || t == s.modifier.damage_type; }
                }
                if (!ok) return ("effect damage_type_choices must be 2..13 distinct damage types");
                if (!listed) return ("effect damage_type_choices must include the modifier damage_type");
            }
            if (e.contains("save")) {   // 7.2ze Bane: {ability, dc: caster}
                const Json& sv = e["save"];
                bool ok = sv.is_object() && sv.size() == 2 && sv.contains("ability") && sv.value("dc", Json()) == Json("caster");
                if (ok) ok = lookup(kAbility, sv["ability"], s.modifier_save);
                if (!ok) return ("effect save must be {ability: <ability>, dc: caster}");
                if (s.modifier.applies_to != ModAppliesTo::Target) return ("effect save needs a modifier on the targets (applies_to target or rolls)");
                s.has_modifier_save = true;
            }
            if (e.contains("scope")) {   // 7.2zc generic mark {target: marked}; 7.2zd {from_types: [...]}: one closed object
                const Json& sc = e["scope"];
                bool ok = sc.is_object() && !sc.empty();
                if (ok) for (auto it = sc.begin(); it != sc.end(); ++it) ok = ok && (it.key() == "target" || it.key() == "from_types");
                if (ok && sc.contains("target"))
                    ok = sc["target"].is_string() && sc["target"].get<std::string>() == "marked";
                if (!ok) return ("effect scope must be {target: marked} and/or {from_types: [creature types]}");
                if (sc.contains("target")) s.modifier.mark_scope = 1;
                if (sc.contains("from_types")) {
                    const Json& ft = sc["from_types"];
                    if (!ft.is_array() || ft.empty()) return ("effect scope from_types must be a non-empty list of creature types");
                    for (const Json& ty : ft) {
                        CreatureType ct2;
                        if (!lookup(kCreatureType, ty, ct2)) return ("effect scope from_types must be a non-empty list of creature types");
                        if (s.modifier.from_types & bit(ct2)) return ("effect scope from_types items must be unique");
                        s.modifier.from_types |= bit(ct2);
                    }
                    if (s.modifier.applies_to != ModAppliesTo::Attackers) return ("effect scope from_types needs applies_to attackers");
                }
            }
            // Phase 2.3: "chosen needs scope target marked" moved to the cross-field block (only a marked spell needs it).
            if (e.contains("chosen_fall_guard")) {   // Phase 2.3 Enhance Ability (Cat's Grace)
                const Json& fg = e["chosen_fall_guard"];
                int ft = 0;
                if (!fg.is_object() || fg.size() != 2 || !fg.contains("ability") || !fg.contains("max_ft") ||
                    !lookup(kAbility, fg["ability"], s.modifier.fall_guard_ability) || !small_int(fg["max_ft"], 5, 255, ft) || ft % 5 != 0)
                    return ("effect chosen_fall_guard must be {ability, max_ft (5..255, a multiple of 5)}");
                if (!s.modifier.chosen_ability) return ("effect chosen_fall_guard needs modifier ability chosen");
                s.modifier.fall_guard_ft = uint8_t(ft);
            }
            if (e.contains(zi::kOnNextTurn)) {   // 7.2zi True Strike
                if (!e[zi::kOnNextTurn].is_boolean() || !e[zi::kOnNextTurn].get<bool>()) return ("effect on_next_turn must be true");
                if (s.modifier.stat != ModStat::AttackRoll) return ("effect on_next_turn needs an attack_roll modifier");
                s.modifier.on_next_turn = 1;
            }
            if (e.contains(zi::kDashOnCast)) {   // 7.2zi Expeditious Retreat: the cast takes the Dash action
                if (!e[zi::kDashOnCast].is_boolean() || !e[zi::kDashOnCast].get<bool>()) return ("effect dash_on_cast must be true");
                if (s.modifier.stat != ModStat::BonusDash || s.modifier.applies_to != ModAppliesTo::Self)
                    return ("effect dash_on_cast needs a bonus_dash modifier on self");
                s.dash_on_cast = true;
            }
            if (e.contains(zi::kSaveVsConditions)) {   // 7.2zi Protection from Poison
                if (s.modifier.stat != ModStat::Save || s.modifier.mode == RollMode::Normal)
                    return ("effect save_vs_conditions needs a save modifier with a mode");
                const Json& cv = e[zi::kSaveVsConditions];
                if (!cv.is_array() || cv.empty()) return ("effect save_vs_conditions must be a non-empty list of conditions");
                for (const Json& cj : cv) {
                    Condition cd;
                    if (!lookup(kCondition, cj, cd)) return ("effect save_vs_conditions must be a non-empty list of conditions");
                    if (s.modifier.save_vs_conditions & bit(cd)) return ("effect save_vs_conditions items must be unique");
                    s.modifier.save_vs_conditions |= bit(cd);
                }
            }
            if (e.contains(zi::kDeathSaves)) {
                if (!e[zi::kDeathSaves].is_boolean() || !e[zi::kDeathSaves].get<bool>()) return ("effect death_saves must be true");
                s.modifier.death_save_adv = 1;
            }
            if (e.contains(zi::kHealMaximum)) {
                if (!e[zi::kHealMaximum].is_boolean() || !e[zi::kHealMaximum].get<bool>()) return ("effect heal_maximum must be true");
                s.modifier.heal_maximum = 1;
            }
            if (e.contains(zi::kEndBeyondFt)) {
                int ft = 0;
                if (!feet_5(e[zi::kEndBeyondFt], ft) || ft > 65535) return ("effect end_beyond_ft must be a positive multiple of 5");
                s.modifier.end_beyond_ft = uint16_t(ft);
            }
            if (e.contains(zi::kEndAtZero)) {
                if (!e[zi::kEndAtZero].is_string() || e[zi::kEndAtZero].get<std::string>() != zi::kCaster)
                    return ("effect end_at_zero must be caster");
                s.modifier.end_caster_at_zero = 1;
            }
            if (e.contains("repeat_save")) {   // 7.2zi: object on apply_modifier (end of the target's turn). Save effects keep the string.
                const Json& rs = e["repeat_save"];
                Ability ab;
                std::string bad;
                if (!rs.is_object() || !only_keys(rs, {"ability"}, bad) || !rs.contains("ability") || !lookup(kAbility, rs["ability"], ab))
                    return ("effect repeat_save must be {ability: <ability>}");
                s.modifier.repeat_save = 1;
                s.modifier.repeat_ability = ab;
            }
            if (s.modifier.mark_scope != 0) {
                const bool strike = s.modifier.stat == ModStat::AttackRoll && s.modifier.on_next_turn &&
                                    s.modifier.applies_to == ModAppliesTo::Self;
                if (s.modifier.stat != ModStat::Damage && s.modifier.stat != ModStat::AbilityCheck && !strike)
                    return ("effect scope target marked: damage or ability_check modifiers only");
                if (s.modifier.stat == ModStat::Damage && s.modifier.applies_to != ModAppliesTo::Self)
                    return ("effect scope target marked: a damage modifier needs applies_to self");
                if (s.modifier.applies_to == ModAppliesTo::AlliesWithin30)
                    return ("effect scope target marked: applies_to self or target");
            }
        } else if (kind == "apply_condition") {
            s.kind = SpellEffectKind::ApplyCondition;
            const bool warded = e.contains("condition") && e["condition"].is_string() && e["condition"].get<std::string>() == "warded";
            if (warded) s.condition = Condition::Warded;   // 7.2zd Sanctuary (spell@1 apply_condition only)
            else if (!e.contains("condition") || !lookup(kCondition, e["condition"], s.condition)) return ("effect condition invalid");
            s.applies_condition = true;
            if (e.contains("ward")) {   // 7.2zd: {save: <ability>, on_fail: retarget_or_lose}
                if (!warded) return ("effect ward needs condition warded");
                const Json& w = e["ward"];
                const bool ok = w.is_object() && w.size() == 2 && w.contains("save") && lookup(kAbility, w["save"], s.ward_save) &&
                                w.contains("on_fail") && w["on_fail"].is_string() && w["on_fail"].get<std::string>() == "retarget_or_lose";
                if (!ok) return ("effect ward must be {save: <ability>, on_fail: retarget_or_lose}");
                s.has_ward = true; s.ward_on_fail = 1;
            } else if (warded) {
                return ("effect condition warded needs ward");
            }
            if (e.contains("ends_on"))   // 7.2zc Invisibility: [attack, cast]; 7.2zd Sanctuary: harmful_cast; 7.2zg: damage, shake_awake
                if (auto m = read_ends_on(e["ends_on"], s.ends_on); !m.empty()) return m;
        } else if (kind == "hp_pool") {   // R-G15 (VERSION_BUMP_BATCH 7.2f): Sleep, Color Spray; timer from the spell's duration
            s.kind = SpellEffectKind::HpPool;
            auto d = e.contains("dice") && e["dice"].is_string() ? parse_dice(e["dice"].get<std::string>()) : std::nullopt;
            if (!d || d->count == 0) return ("effect dice invalid");
            s.dice = *d;
            if (!e.contains("condition") || !lookup(kCondition, e["condition"], s.condition)) return ("effect condition invalid");
            if (e.contains("ends_on_damage")) {
                if (!e["ends_on_damage"].is_boolean()) return ("effect ends_on_damage must be a boolean");
                s.ends_on_damage = e["ends_on_damage"].get<bool>();
            }
            if (e.contains("excludes_creature_type")) {   // same key and meaning as heal's (SpellDef::excluded_types)
                if (!e["excludes_creature_type"].is_array() || e["excludes_creature_type"].empty()) return ("effect excludes_creature_type invalid");
                for (const Json& ty : e["excludes_creature_type"]) {
                    CreatureType ct2;
                    if (!lookup(kCreatureType, ty, ct2)) return ("effect excludes_creature_type invalid");
                    s.excluded_types |= bit(ct2);
                }
            }
        } else if (kind == "forced_move") {   // R-G9 (7.2k): push / pull the targets (Thunderwave, Repelling Blast)
            s.kind = SpellEffectKind::ForcedMove;
            const std::string mode = e.value("mode", "push");
            if (mode == "push") s.forced.mode = 1;
            else if (mode == "pull") s.forced.mode = 2;
            else return ("effect mode must be push or pull");   // line (Gust of Wind) is data only in R-G9
            int ft = 0;
            if (!e.contains("feet") || !feet_5(e["feet"], ft)) return ("effect feet must be a positive multiple of 5");
            s.forced.feet = uint16_t(ft);
            s.forced.up_to = e.value("up_to", false);
            if (e.contains("max_size")) {
                static const std::map<std::string, Size> kSizes = {{"tiny", Size::Tiny}, {"small", Size::Small}, {"medium", Size::Medium},
                                                                   {"large", Size::Large}, {"huge", Size::Huge}, {"gargantuan", Size::Gargantuan}};
                Size sz;
                if (!lookup(kSizes, e["max_size"], sz)) return ("effect max_size invalid");
                s.forced.max_size = int8_t(sz);
            }
            if (e.value("provokes_oa", false)) return ("effect provokes_oa: true is not supported (R-G9: forced moves never provoke)");
        } else if (kind == "condition_immunity_from") {   // 7.2zd Protection from Evil and Good
            s.kind = SpellEffectKind::ConditionImmunityFrom;
            const Json cs = e.value("conditions", Json());
            if (!cs.is_array() || cs.empty()) return ("effect conditions must be a non-empty list of charmed, frightened");
            for (const Json& v : cs) {
                const std::string w = v.is_string() ? v.get<std::string>() : "";
                const uint32_t b = w == "charmed" ? bit(Condition::Charmed) : w == "frightened" ? bit(Condition::Frightened) : 0u;
                if (b == 0) return ("effect conditions must be a non-empty list of charmed, frightened");
                if (s.immune_conditions & b) return ("effect conditions items must be unique");
                s.immune_conditions |= b;
            }
            const Json ts = e.value("types", Json());
            if (!ts.is_array() || ts.empty()) return ("effect types must be a non-empty list of creature types");
            for (const Json& ty : ts) {
                CreatureType ct2;
                if (!lookup(kCreatureType, ty, ct2)) return ("effect types must be a non-empty list of creature types");
                if (s.immune_from_types & bit(ct2)) return ("effect types items must be unique");
                s.immune_from_types |= bit(ct2);
            }
            if (e.contains("possession")) {
                if (!e["possession"].is_boolean() || !e["possession"].get<bool>()) return ("effect possession must be true");
                s.blocks_possession = true;
            }
        } else if (kind == "max_hp_bonus") {   // 7.2zd Aid
            s.kind = SpellEffectKind::MaxHpBonus;
            int f = 0, p = 0;
            if (!e.contains("flat") || !small_int(e["flat"], 0, 50, f)) return ("effect flat must be an integer 0..50");
            if (e.contains("per_slot_above") && !small_int(e["per_slot_above"], 0, 50, p)) return ("effect per_slot_above must be an integer 0..50");
            if (f == 0 && p == 0) return ("effect max_hp_bonus needs flat or per_slot_above above 0");
            s.hp_bonus_flat = int16_t(f); s.hp_bonus_per_slot = int16_t(p);
        } else if (kind == "weapon_imbue") {   // 7.2zf Shillelagh, Magic Weapon
            s.kind = SpellEffectKind::WeaponImbue;
            WeaponImbueSpec& w = s.imbue;
            if (e.contains("weapons")) {
                if (!e["weapons"].is_array() || e["weapons"].empty()) return ("effect weapons must be a non-empty list of item ids");
                for (const Json& x : e["weapons"]) {
                    if (!x.is_string()) return ("effect weapons must be a non-empty list of item ids");
                    w.weapons.push_back(x.get<std::string>());
                }
            }
            if (e.contains("ability")) {
                if (e["ability"] != Json("spellcasting")) return ("effect ability must be spellcasting");
                w.spellcasting_ability = true;
            }
            if (e.contains("die")) {
                int d = 0;
                if (!small_int(e["die"], 4, 12, d) || d % 2 != 0) return ("effect die must be one of 4, 6, 8, 10, 12");
                w.die = uint8_t(d);
            }
            w.magical = e.value("magical", false);
            if (e.contains("magic_bonus")) {
                const Json& mb = e["magic_bonus"];
                int b = 0;
                if (!mb.is_object() || !mb.contains("base") || !small_int(mb["base"], 1, 3, b)) return ("effect magic_bonus base must be an integer 1..3");
                w.bonus_base = int8_t(b);
                if (mb.contains("at_slot")) {
                    int last = 0;
                    for (const Json& p2 : mb["at_slot"]) {
                        int sl = 0, bb = 0;
                        if (!p2.is_array() || p2.size() != 2 || !small_int(p2[0], 1, 9, sl) || !small_int(p2[1], 1, 3, bb))
                            return ("effect magic_bonus at_slot entries must be [slot 1..9, bonus 1..3]");
                        if (sl <= last) return ("effect weapon_imbue at_slot slot levels must ascend");
                        last = sl;
                        w.bonus_at_slot.push_back({uint8_t(sl), int8_t(bb)});
                    }
                }
            }
            w.requires_nonmagical = e.value("requires_nonmagical", false);
            w.ends_on_release = e.value("ends_on_release", false);
            if (!w.spellcasting_ability && w.die == 0 && !w.magical && w.bonus_base == 0)
                return ("effect weapon_imbue needs ability, die, magical or magic_bonus");
        } else if (kind == "duplicates") {   // 7.2zf Mirror Image
            s.kind = SpellEffectKind::Duplicates;
            DuplicatesSpec& d = s.duplicates;
            int c = 0;
            if (!e.contains("count") || !small_int(e["count"], 1, 3, c)) return ("effect count must be an integer 1..3");
            d.count = uint8_t(c);
            const Json th = e.value("thresholds", Json());
            if (!th.is_array() || th.size() != 3) return ("effect thresholds must be exactly 3 integers 2..20");
            for (std::size_t k = 0; k < 3; ++k) {
                int t = 0;
                if (!small_int(th[k], 2, 20, t)) return ("effect thresholds must be exactly 3 integers 2..20");
                d.thresholds[k] = uint8_t(t);
            }
            if (d.thresholds[1] > d.thresholds[0] || d.thresholds[2] > d.thresholds[1])
                return ("effect duplicates thresholds must not increase with the remaining count");
            const Json ac = e.value("ac", Json());
            int base = 0;
            if (!ac.is_object() || !ac.contains("base") || !small_int(ac["base"], 0, 30, base) || !ac.contains("ability") ||
                !lookup(kAbility, ac["ability"], d.ac_ability))
                return ("effect ac must be {base 0..30, ability}");
            d.ac_base = int8_t(base);
            if (e.contains(zg::kExemptSenses) && !read_exempt_senses(e, d.exempt_senses)) return (kExemptSensesError);   // 7.2zg
        } else if (kind == zg::kSummonWeapon) {   // 7.2zg Spiritual Weapon: a token, not a creature (R-G12 PR 3 rules side)
            s.kind = SpellEffectKind::SummonWeapon;
            s.melee = true;
            if (!e.contains("damage") || !read_damage(e["damage"], s)) return ("effect damage invalid");
            s.add_spellcasting_modifier = e.value("add_spellcasting_modifier", false);
            int v = 2;
            if (e.contains("upcast_every") && !small_int(e["upcast_every"], 1, 9, v)) return ("effect upcast_every must be an integer 1..9");
            s.summon_weapon.upcast_every = uint8_t(v);
            v = 5;
            if (e.contains("reach_ft") && (!feet_5(e["reach_ft"], v) || v > 255)) return ("effect reach_ft must be a positive multiple of 5");
            s.summon_weapon.reach_ft = uint8_t(v);
            if (e.contains(zh::kHeld) && !e[zh::kHeld].is_boolean()) return ("effect summon_weapon held must be a boolean");
            s.summon_weapon.held = e.value(zh::kHeld, false);
            if (s.summon_weapon.held) {   // 7.2zh Flame Blade: no move, no spellcasting modifier
                if (e.contains("move_ft")) return ("summon_weapon: held needs no move_ft");
                if (s.add_spellcasting_modifier) return ("summon_weapon: held takes no add_spellcasting_modifier");
                s.summon_weapon.move_ft = 0;
            } else {
                v = 20;
                if (e.contains("move_ft") && !feet_5(e["move_ft"], v)) return ("effect move_ft must be a positive multiple of 5");
                s.summon_weapon.move_ft = uint16_t(v);
            }
            if (e.contains(zh::kLight)) {
                const Json& L = e[zh::kLight];
                int b = 0, d = 0;
                std::string bad;
                if (!L.is_object() || !only_keys(L, {zh::kBrightFt, zh::kDimFt}, bad) || !L.contains(zh::kBrightFt) ||
                    !L.contains(zh::kDimFt) || !feet_5(L[zh::kBrightFt], b) || !feet_5(L[zh::kDimFt], d))
                    return ("effect summon_weapon light.bright_ft and dim_ft must be positive multiples of 5");
                s.summon_weapon.light_bright_ft = uint16_t(b);
                s.summon_weapon.light_dim_ft = uint16_t(d);
            }
        } else if (kind == zh::kWeaponSmite) {   // 7.2zh Branding Smite
            s.kind = SpellEffectKind::WeaponSmite;
            if (!e.contains("damage") || !read_damage(e["damage"], s)) return ("effect damage invalid");
            if (e.contains(zh::kRevealInvisible)) {
                if (!e[zh::kRevealInvisible].is_boolean()) return ("effect reveal_invisible must be a boolean");
                s.weapon_smite.reveal_invisible = e[zh::kRevealInvisible].get<bool>();
            }
            if (e.contains(zh::kLight)) {
                const Json& L = e[zh::kLight];
                int d = 0;
                std::string bad;
                if (!L.is_object() || !only_keys(L, {zh::kDimFt}, bad) || !L.contains(zh::kDimFt) || !feet_5(L[zh::kDimFt], d))
                    return ("effect weapon_smite light.dim_ft must be a positive multiple of 5");
                s.weapon_smite.dim_ft = uint16_t(d);
            }
        } else if (kind == zg::kTempHp) {   // 7.2zg False Life (dice + per_slot_above), Heroism (ability + per_turn + immunity)
            s.kind = SpellEffectKind::TempHp;
            TempHpSpec& th = s.temp_hp;
            const bool has_dice = e.contains(zg::kDice), has_ab = e.contains(zg::kAbility);
            if (has_dice == has_ab) return ("effect temp_hp needs exactly one of dice or ability");
            if (has_dice) {
                auto d = e[zg::kDice].is_string() ? parse_dice(e[zg::kDice].get<std::string>()) : std::nullopt;
                if (!d || (d->count == 0 && d->bonus <= 0)) return ("effect dice invalid");
                th.dice = *d;
            } else {
                if (e[zg::kAbility] != Json("spellcasting")) return ("effect ability must be spellcasting");
                th.ability = true;
            }
            if (e.contains(zg::kPerSlotAbove)) {
                int v = 0;
                if (!small_int(e[zg::kPerSlotAbove], 1, 50, v)) return ("effect per_slot_above must be an integer 1..50");
                th.per_slot_above = int16_t(v);
            }
            if (e.contains(zg::kPerTurn)) {
                if (!e[zg::kPerTurn].is_boolean()) return ("effect per_turn must be a boolean");
                th.per_turn = e[zg::kPerTurn].get<bool>();
            }
            if (e.contains("if_chosen_ability")) {   // Phase 2.3 Enhance Ability (Bear's Endurance)
                if (!lookup(kAbility, e["if_chosen_ability"], th.chosen)) return ("effect if_chosen_ability invalid");
                th.only_if_chosen = true;
            }
            if (e.contains("lost_on_end")) {   // Phase 2.3: "which are lost when the spell ends"
                if (e["lost_on_end"] != Json(true)) return ("effect lost_on_end must be true");
                if (!s.concentration) return ("effect lost_on_end needs a concentration spell");
                th.lost_on_end = true;
            }
            if (e.contains(zg::kConditionImmunity)) {
                const Json& ci = e[zg::kConditionImmunity];
                if (!ci.is_array() || ci.empty()) return ("effect condition_immunity must be a non-empty list of conditions");
                for (const Json& x : ci) {
                    Condition c;
                    if (!lookup(kCondition, x, c)) return ("effect condition_immunity must be a non-empty list of conditions");
                    if (th.immune_conditions & bit(c)) return ("effect condition_immunity items must be unique");
                    th.immune_conditions |= bit(c);
                }
            }
        } else if (kind == zg::kHaste || kind == zg::kSlow) {   // 7.2zg: dedicated kinds, expanded into marker + number rows
            const bool haste = kind == zg::kHaste;
            if (!s.concentration) return ("effect " + kind + " needs concentration");
            Ability save_ab = Ability::Wis;
            if (!haste) {
                if (!e.contains("ability") || !lookup(kAbility, e["ability"], save_ab)) return ("effect slow needs ability");
            } else if (e.contains("ability")) return ("effect haste takes no ability");
            auto row = [&](ModStat st, const char* tag) {
                ModifierSpec m; m.stat = st; m.applies_to = ModAppliesTo::Target; m.concentration = true;
                m.id = spell_id_of(s.content_id + "#" + kind + "_" + tag);
                return m;
            };
            s.kind = SpellEffectKind::ApplyModifier;
            s.modifier = row(haste ? ModStat::Haste : ModStat::Slow, "marker");   // Haste: extra action + lethargy; Slow: limits
            if (!haste) {   // Slow: the target's Wis save resists; repeats at the end of each of its turns (rules fill the DC)
                s.has_modifier_save = true; s.modifier_save = save_ab;
                s.modifier.repeat_save = 1; s.modifier.repeat_ability = save_ab;
            }
            ModifierSpec ac = row(ModStat::Ac, "ac"); ac.bonus = int16_t(haste ? 2 : -2);
            ModifierSpec sv = row(ModStat::Save, "dex_save"); sv.ability = Ability::Dex; sv.has_ability = true;
            if (haste) sv.mode = RollMode::Advantage; else sv.bonus = -2;
            ModifierSpec sp = row(ModStat::Speed, "speed"); sp.speed_num = uint8_t(haste ? 2 : 1); sp.speed_den = uint8_t(haste ? 1 : 2);
            for (const ModifierSpec& m : {ac, sv, sp}) {
                SpellEffect fx; fx.kind = SpellEffectKind::ApplyModifier; fx.modifier = m; fx.affected_only = true;
                s.extra_effects.push_back(fx);
            }
        } else if (kind == "teleport") {   // R-G9 (7.2k): self-teleport (Misty Step); the destination is the caller's (sim)
            s.kind = SpellEffectKind::Teleport;
            int ft = 0;
            if (!e.contains("max_feet") || !feet_5(e["max_feet"], ft)) return ("effect max_feet must be a positive multiple of 5");
            s.teleport.max_feet = uint16_t(ft);
            s.teleport.needs_sight = e.value("needs_sight", true);
        } else if (kind == "dispel") {   // R-G15 (7.2f): Dispel Magic; spells above the slot end on the check (DC dc_base + level)
            s.kind = SpellEffectKind::Dispel;
            if (!read_spell_check(e, s.dispel_dc_base)) return ("effect check must be {ability: spellcasting, dc_base, plus: spell_level}");
        } else if (kind == "revive") {   // R-G15 (7.2f): Revivify; dead for at most within_rounds rounds
            s.kind = SpellEffectKind::Revive;
            if (e.contains("within_rounds")) {
                int n = 0;
                if (!small_int(e["within_rounds"], 1, 255, n)) return ("effect within_rounds invalid");
                s.revive_within_rounds = uint8_t(n);
            }
        } else if (kind == "end_condition") {   // R-G15 (7.2g): Lesser Restoration; ends the lowest listed condition present
            s.kind = SpellEffectKind::EndCondition;
            if (!e.contains("conditions") || !e["conditions"].is_array() || e["conditions"].empty()) return ("effect conditions invalid");
            for (const Json& cj : e["conditions"]) {
                Condition cd;
                if (!lookup(kCondition, cj, cd)) return ("effect conditions invalid");
                s.ends_conditions |= bit(cd);
                if (std::find(s.ends_condition_list.begin(), s.ends_condition_list.end(), cd) == s.ends_condition_list.end())
                    s.ends_condition_list.push_back(cd);   // JSON order: the cast-time condition_choice indexes it
            }
        } else if (kind == "delayed_damage" || kind == "sustained_damage") {   // R-G15 (7.2g): Acid Arrow's later hit, Heat Metal
            const bool delayed = kind == "delayed_damage";
            s.kind = delayed ? SpellEffectKind::DelayedDamage : SpellEffectKind::SustainedDamage;
            if (!e.contains("damage") || !read_damage(e["damage"], s)) return ("effect damage invalid");
            if (delayed) {   // its own timer: {kind: rounds, n} or {kind: until_end_of_target_next_turn} (the common@2 duration words)
                const Json ex = e.value("expiry", Json());
                const std::string xk = ex.is_object() ? ex.value("kind", "") : "";
                if (xk == "until_end_of_target_next_turn") s.expiry = 2;   // rules5e::Expiry::EndOfTargetNextTurn
                else if (xk == "rounds") {
                    int n = 0;
                    if (!ex.contains("n") || !small_int(ex["n"], 1, 65535, n)) return ("effect expiry n invalid");
                    s.expiry = 1;   // rules5e::Expiry::Rounds
                    s.duration_rounds = uint16_t(n);
                } else return ("effect expiry must be {kind: rounds, n} or {kind: until_end_of_target_next_turn}");
            } else if (e.contains("expiry")) return ("effect expiry is only for delayed_damage (sustained_damage lasts the spell's duration)");
            if (e.contains(zh::kHeldObject)) {   // 7.2zh Heat Metal
                if (delayed) return ("effect held_object is only for sustained_damage");
                if (!held_object_shape(e[zh::kHeldObject])) return (kHeldObjectShape);
                s.held_object = true;
            }
        } else if (kind == "zone") {   // R-G11 (CONTENT_CONVENTIONS.md section 4): a persistent zone / aura
            s.kind = SpellEffectKind::Zone;
            std::string bad;
            if (!only_keys(e, {"kind", "zone", "description"}, bad)) return ("zone effect: unknown key '" + bad + "'");
            if (!e.contains("zone")) return ("zone missing (kind zone needs a zone object)");
            if (auto m = parse_zone(e["zone"], s); !m.empty()) return m;
        } else if (kind == "polymorph") {   // R-G12 (CONTENT_CONVENTIONS.md section 9): Polymorph; forms resolve in the validator
            s.kind = SpellEffectKind::Polymorph;
            std::string bad;
            if (!only_keys(e, {"kind", "forms", "max_cr", "save"}, bad)) return ("polymorph effect: unknown key '" + bad + "'");
            if (!e.contains("forms") || !e["forms"].is_array() || e["forms"].empty() || e["forms"].size() > 255)
                return ("polymorph: forms must list 1..255 monster ids");
            for (const Json& f : e["forms"]) {
                if (!f.is_string() || f.get<std::string>().empty()) return ("polymorph: forms must list 1..255 monster ids");
                const std::string id = f.get<std::string>();
                if (std::find(s.polymorph_forms.begin(), s.polymorph_forms.end(), id) != s.polymorph_forms.end())
                    return ("polymorph: duplicate form '" + id + "'");
                s.polymorph_forms.push_back(id);
            }
            if (e.contains("max_cr")) {
                const Json& m = e["max_cr"];
                if (!m.is_string()) return ("polymorph: max_cr must be target_level or a CR string");
                const std::string v = m.get<std::string>();
                if (v == "target_level") s.polymorph_max_cr8 = 0xFFFF;
                else if (v == "1/8") s.polymorph_max_cr8 = 1;
                else if (v == "1/4") s.polymorph_max_cr8 = 2;
                else if (v == "1/2") s.polymorph_max_cr8 = 4;
                else {
                    int n = -1;
                    if (!v.empty() && v.size() <= 2 && std::all_of(v.begin(), v.end(), [](char ch) { return ch >= '0' && ch <= '9'; }) &&
                        (v.size() == 1 || v[0] != '0'))
                        n = std::stoi(v);
                    if (n < 0 || n > 30) return ("polymorph: max_cr must be target_level or a CR string");
                    s.polymorph_max_cr8 = uint16_t(n * 8);
                }
            }
            if (e.contains("save")) {
                const Json& sv = e["save"];
                if (!sv.is_object() || !only_keys(sv, {"ability"}, bad) || !sv.contains("ability") ||
                    !lookup(kAbility, sv["ability"], s.polymorph_save))
                    return ("polymorph: save must be {ability}");
            }
        } else if (kind == zi::kStabilize) {   // 7.2zi Spare the Dying
            s.kind = SpellEffectKind::Stabilize;
            if (e.contains("excludes_creature_type")) {
                if (!e["excludes_creature_type"].is_array() || e["excludes_creature_type"].empty())
                    return ("effect excludes_creature_type invalid");
                for (const Json& ty : e["excludes_creature_type"]) {
                    CreatureType ct2;
                    if (!lookup(kCreatureType, ty, ct2)) return ("effect excludes_creature_type invalid");
                    s.excluded_types |= bit(ct2);
                }
            }
        } else if (kind == "descriptive") {   // text-only: no other keys, and (checked by the caller) the spell's only effect
            s.kind = SpellEffectKind::Descriptive;
            std::string bad;
            if (!only_keys(e, {"kind"}, bad)) return ("descriptive effect: unknown key '" + bad + "'");
        } else if (kind == zj::kGrantFly) {   // 7.2zj Fly
            s.kind = SpellEffectKind::GrantFly;
            int ft = 0;
            if (!e.contains(zj::kFlyFt) || !small_int(e[zj::kFlyFt], 5, 255, ft) || ft % 5 != 0)
                return ("effect fly_ft must be a positive multiple of 5");
            s.fly_ft = uint8_t(ft);
        } else if (kind == zj::kRestore) {   // 7.2zj Greater Restoration
            s.kind = SpellEffectKind::Restore;
            if (!e.contains(zj::kOptions) || !e[zj::kOptions].is_array() || e[zj::kOptions].empty())
                return ("effect options must be a non-empty list of restoration options");
            static const std::map<std::string, RestoreOption> kOpt{
                {"exhaustion", RestoreOption::Exhaustion}, {"charmed", RestoreOption::Charmed},
                {"petrified", RestoreOption::Petrified}, {"ability_str", RestoreOption::AbilityStr},
                {"ability_dex", RestoreOption::AbilityDex}, {"ability_con", RestoreOption::AbilityCon},
                {"ability_int", RestoreOption::AbilityInt}, {"ability_wis", RestoreOption::AbilityWis},
                {"ability_cha", RestoreOption::AbilityCha}, {"hit_point_maximum", RestoreOption::HitPointMaximum}};
            uint16_t seen = 0;
            for (const Json& o : e[zj::kOptions]) {
                RestoreOption opt;
                if (!lookup(kOpt, o, opt)) return ("effect options invalid");
                const uint16_t bitv = uint16_t(1u << int(opt));
                if (seen & bitv) return ("effect options items must be unique");
                seen = uint16_t(seen | bitv);
                s.restore_options.push_back(opt);
            }
        } else if (kind == "summon") {   // CONTENT_CONVENTIONS §90: Find Familiar, Conjure Animals
            s.kind = SpellEffectKind::Summon;
            std::string bad;
            if (!only_keys(e, {"kind", "max_count", "initiative", "control", "vanishes_at_zero_hp", "table", "max_slot",
                               "requires_sight", "options", "archetypes", "description"}, bad))
                return ("summon effect: unknown key '" + bad + "'");
            int mc = 1;
            if (e.contains("max_count") && !small_int(e["max_count"], 1, 255, mc))
                return ("summon: max_count must be an integer 1..255");
            const std::string table_for_cap = e.value("table", "");
            if (!e.contains("max_count")) {
                // SRD 5.1: Find Familiar is one familiar. Conjure Animals is the chosen option's count;
                // absent cr_band uses the largest option count the allowed slots permit.
                if (table_for_cap == "cr_band") {
                    int hi = 9;
                    if (e.contains("max_slot") && e["max_slot"].is_number_integer()) hi = e["max_slot"].get<int>();
                    const int mult = hi >= 9 ? 4 : hi >= 7 ? 3 : hi >= 5 ? 2 : 1;
                    mc = 8 * mult;
                } else {
                    mc = 1;
                }
            }
            s.summon.max_count = uint8_t(mc);
            const std::string ini = e.value("initiative", "");
            if (ini == "own") s.summon.initiative = SummonInitiative::Own;
            else if (ini == "group") s.summon.initiative = SummonInitiative::Group;
            else return ("summon: initiative must be own or group");
            const std::string ctl = e.value("control", "");
            if (ctl == "none") s.summon.control = SummonControl::None;
            else if (ctl == "verbal") s.summon.control = SummonControl::Verbal;
            else if (ctl == "bonus_action") s.summon.control = SummonControl::BonusAction;
            else if (ctl == "telepathic") s.summon.control = SummonControl::Telepathic;
            else return ("summon: control must be none, verbal, bonus_action or telepathic");
            if (e.contains("vanishes_at_zero_hp") && !e["vanishes_at_zero_hp"].is_boolean())
                return ("summon: vanishes_at_zero_hp must be a boolean");
            s.summon.vanishes_at_zero_hp = e.value("vanishes_at_zero_hp", true);
            const std::string table = e.value("table", "");
            if (table != "any" && table != "cr_band") return ("summon: table must be any or cr_band");
            if (e.contains("max_slot")) {
                int ms = 0;
                if (!small_int(e["max_slot"], 1, 9, ms)) return ("summon: max_slot must be an integer 1..9");
            }
            if (e.contains("requires_sight") && !e["requires_sight"].is_boolean())
                return ("summon: requires_sight must be a boolean");
            if (!e.contains("archetypes") || !e["archetypes"].is_array() || e["archetypes"].empty() ||
                e["archetypes"].size() > 255)
                return ("summon: archetypes must list 1..255 monster ids");
            std::vector<std::string> seen;
            for (const Json& a : e["archetypes"]) {
                if (!a.is_string() || a.get<std::string>().empty())
                    return ("summon: archetypes must list 1..255 monster ids");
                const std::string id = a.get<std::string>();
                if (std::find(seen.begin(), seen.end(), id) != seen.end())
                    return ("summon: duplicate archetype '" + id + "'");
                seen.push_back(id);
            }
            if (table == "cr_band") {
                if (!e.contains("options") || !e["options"].is_array() || e["options"].empty())
                    return ("summon: cr_band needs options with a beast for each supplied count");
                std::vector<int> seen_count;
                for (const Json& opt : e["options"]) {
                    std::string obad;
                    if (!opt.is_object() || !only_keys(opt, {"count", "beast"}, obad))
                        return ("summon: option must be {count, beast}");
                    int count = 0;
                    if (!opt.contains("count") || !small_int(opt["count"], 1, 8, count) ||
                        (count != 1 && count != 2 && count != 4 && count != 8))
                        return ("summon: option count must be 1, 2, 4 or 8");
                    if (std::find(seen_count.begin(), seen_count.end(), count) != seen_count.end())
                        return ("summon: duplicate option count");
                    seen_count.push_back(count);
                    if (!opt.contains("beast") || !opt["beast"].is_string() || opt["beast"].get<std::string>().empty())
                        return ("summon: option beast required");
                    const std::string beast = opt["beast"].get<std::string>();
                    if (std::find(seen.begin(), seen.end(), beast) == seen.end())
                        return ("summon: option beast must be listed in archetypes");
                }
            } else if (e.contains("options")) {
                return ("summon: options are only for cr_band");
            }
        } else return ("effect kind invalid");
        return "";
    };
    if (!j["effects"].is_array()) return err("effects missing");
    std::string kind;
    if (auto m = parse_effect(j["effects"][0], s, kind); !m.empty()) return err(m);
    // Effects 2..n: parsed into a scratch SpellDef, then copied into SpellEffect. Reaction kinds stand alone.
    // A descriptive effect is the whole spell: empty effects stay "effects missing" (minItems 1), and mixing either
    // order with another effect is refused before the extra effect is parsed.
    const std::size_t n_effects = j["effects"].size();
    if (s.kind == SpellEffectKind::Descriptive && n_effects != 1)
        return err("descriptive effect must be the spell's only effect");
    for (std::size_t i = 1; i < n_effects; ++i) {
        const Json& xe = j["effects"][i];
        if (xe.is_object() && xe.value("kind", "") == "descriptive")
            return err("descriptive effect must be the spell's only effect");
        if (xe.is_object() && xe.value("kind", "") == "polymorph") return err("polymorph: primary effect only");
        if (xe.is_object() && xe.value("kind", "") == "summon")
            return err("effects[" + std::to_string(i) + "]: summon is only allowed as the first effect");
        if (xe.is_object() && xe.value("kind", "") == "zone")   // the cast refuses an extra effect of kind Zone
            return err("zone must be the primary effect (effects[" + std::to_string(i) + "] is a zone)");
        if (xe.is_object() && (xe.value("kind", "") == zg::kHaste || xe.value("kind", "") == zg::kSlow ||
                               xe.value("kind", "") == zg::kSummonWeapon || xe.value("kind", "") == zg::kTempHp ||
                               xe.value("kind", "") == zh::kWeaponSmite || xe.value("kind", "") == zi::kStabilize ||
                               xe.value("kind", "") == zj::kGrantFly || xe.value("kind", "") == zj::kRestore))   // 7.2zg, 7.2zh, 7.2zi, 7.2zj
            return err("effects[" + std::to_string(i) + "]: " + xe.value("kind", "") + " is only allowed as the first effect");
        if (xe.is_object() && xe.contains("heal_caster"))   // Phase 2.3: the heal reads the primary attack's damage
            return err("effects[" + std::to_string(i) + "]: heal_caster is only allowed on the first effect");
        SpellDef x;
        std::string xk;
        if (auto m = parse_effect(j["effects"][i], x, xk); !m.empty()) return err("effects[" + std::to_string(i) + "]: " + m);
        if (x.kind == SpellEffectKind::AcBonus || x.kind == SpellEffectKind::Counter)
            return err("effects: ac_bonus and counter reactions cannot be combined with other effects");
        // R-G15: of the new kinds only delayed_damage rides another effect (Acid Arrow); the others read spell-level fields
        // (pool, dispel DC, revive window, condition mask, sustain) that an extra effect does not carry.
        if (x.kind == SpellEffectKind::HpPool || x.kind == SpellEffectKind::Dispel || x.kind == SpellEffectKind::Revive ||
            x.kind == SpellEffectKind::EndCondition || x.kind == SpellEffectKind::SustainedDamage || x.kind == SpellEffectKind::Teleport ||
            x.kind == SpellEffectKind::WeaponImbue || x.kind == SpellEffectKind::Duplicates)
            return err("effects[" + std::to_string(i) + "]: " + xk + " is only allowed as the first effect");
        if (x.control != ControlKind::None) return err("effects[" + std::to_string(i) + "]: control is only allowed on the first effect");
        if (!x.condition_choices.empty()) return err("effects[" + std::to_string(i) + "]: choices is only allowed on the first effect");
        if (!x.damage_choices.empty())
            return err("effects[" + std::to_string(i) + "]: damage_type_choices is only allowed on the first effect");   // 7.2zg
        if (x.miss_half) return err("effects[" + std::to_string(i) + "]: on_miss is only allowed on the first effect");   // 7.2zg
        if (x.hostile_save_advantage || x.ends_on_ally_harm || x.suppress_conditions != 0 || x.has_also_damage ||
            x.difficult_until != 0 || x.ends_on_restoration || x.charm_immune || x.caster_sees_target || x.requires_hearing ||
            x.fly_ft != 0 || !x.restore_options.empty())
            return err("effects[" + std::to_string(i) + "]: monster-combat keys are only allowed on the first effect");
        if (x.has_modifier_save) return err("effects[" + std::to_string(i) + "]: an apply_modifier save is only allowed on the first effect");
        SpellEffect fx;
        fx.kind = x.kind; fx.melee = x.melee; fx.beams = x.beams; fx.dice = x.dice; fx.damage_type = x.damage_type;
        fx.add_spellcasting_modifier = x.add_spellcasting_modifier; fx.excluded_types = x.excluded_types;
        fx.save_ability = x.save_ability; fx.on_save = x.on_save; fx.applies_condition = x.applies_condition;
        fx.condition = x.condition; fx.repeat_save = x.repeat_save; fx.darts = x.darts;
        fx.distribution = x.distribution; fx.simultaneous = x.simultaneous;
        fx.forced = x.forced; fx.teleport = x.teleport;   // R-G9
        fx.expiry = x.expiry; fx.duration_rounds = x.duration_rounds;   // delayed_damage's timer (0 for every other spell@1 kind)
        if (x.kind == SpellEffectKind::ApplyModifier) {   // rider (Guiding Bolt): its own modifier id
            fx.modifier = x.modifier;
            fx.modifier.id = spell_id_of(s.content_id + "#modifier" + std::to_string(i));
        }
        fx.hit_only = x.hit_only;   // 7.2zi
        fx.dash_on_cast = x.dash_on_cast;   // 7.2zi Expeditious Retreat
        fx.ends_on = x.ends_on;   // 7.2zc
        fx.has_ward = x.has_ward; fx.ward_save = x.ward_save; fx.ward_on_fail = x.ward_on_fail;   // 7.2zd
        fx.immune_conditions = x.immune_conditions; fx.immune_from_types = x.immune_from_types;
        fx.blocks_possession = x.blocks_possession;
        fx.hp_bonus_flat = x.hp_bonus_flat; fx.hp_bonus_per_slot = x.hp_bonus_per_slot;
        fx.affected_only = j["effects"][i].value("applies_to", "all") == "affected";
        s.extra_effects.push_back(fx);
    }
    if (n_effects > 1 && (s.kind == SpellEffectKind::AcBonus || s.kind == SpellEffectKind::Counter))
        return err("effects: ac_bonus and counter reactions cannot be combined with other effects");
    if (j["effects"][0].value("applies_to", "all") != "all")
        return err("effects[0].applies_to needs a previous effect");
    {   // 7.2zc: ends_on needs a lasting spell; move_mark needs concentration and a marked row (tools/validate, same wording)
        bool ends = s.ends_on != 0, marked = s.kind == SpellEffectKind::ApplyModifier && s.modifier.mark_scope != 0;
        for (const SpellEffect& x : s.extra_effects) {
            ends = ends || x.ends_on != 0;
            marked = marked || (x.kind == SpellEffectKind::ApplyModifier && x.modifier.mark_scope != 0);
        }
        // Phase 2.3 (Enhance Ability): an unmarked spell's chosen ability is the cast's own choice; in a marked spell the
        // chosen row must follow the mark too.
        bool chosen_any = s.kind == SpellEffectKind::ApplyModifier && s.modifier.chosen_ability;
        if (marked && chosen_any && s.modifier.mark_scope == 0) return err("effect modifier ability chosen needs scope target marked");
        for (std::size_t k = 0; k < s.extra_effects.size(); ++k) {
            const SpellEffect& x = s.extra_effects[k];
            if (x.kind != SpellEffectKind::ApplyModifier || !x.modifier.chosen_ability) continue;
            chosen_any = true;
            if (marked && x.modifier.mark_scope == 0)
                return err("effects[" + std::to_string(k + 1) + "]: effect modifier ability chosen needs scope target marked");
        }
        if (s.kind == SpellEffectKind::TempHp && s.temp_hp.only_if_chosen && !chosen_any)
            return err("effect if_chosen_ability needs an apply_modifier with modifier ability chosen");
        const bool lasting = s.concentration || s.duration == SpellDuration::Rounds || s.duration == SpellDuration::Minutes ||
                             s.duration == SpellDuration::Hours;
        if (ends && !lasting) return err("effect ends_on needs concentration or a rounds, minutes or hours duration");
        const bool zj_last = s.ends_on_ally_harm || s.suppress_conditions != 0 || s.kind == SpellEffectKind::GrantFly ||
                             s.ends_on_restoration;
        if (zj_last && !lasting) {
            if (s.kind == SpellEffectKind::GrantFly)
                return err("effect grant_fly needs concentration or a rounds, minutes or hours duration");
            if (s.suppress_conditions != 0)
                return err("effect suppress_conditions needs concentration or a rounds, minutes or hours duration");
            if (s.ends_on_restoration)
                return err("effect ends_on_restoration needs concentration or a rounds, minutes or hours duration");
            return err("effect ends_on_ally_harm needs concentration or a rounds, minutes or hours duration");
        }
        if (zj_last) {   // only these spells: a global duration cap would move every concentration spell's digest
            int rounds = 0;
            if (s.duration == SpellDuration::Rounds) rounds = int(s.duration_amount);
            else if (s.duration == SpellDuration::Minutes) rounds = int(s.duration_amount) * 10;
            else if (s.duration == SpellDuration::Hours) rounds = int(s.duration_amount) * 600;
            if (rounds >= 1 && rounds <= 32767) { s.expiry = 1; s.duration_rounds = uint16_t(rounds); }
        }
        if (s.difficult_until == 1) {   // 7.2zj Ice Storm: sim reads SpellDef::zone.flags, not ActiveZone
            if (s.area == AreaShape::None) return err("effect difficult_terrain needs an area");
            s.zone.flags = uint8_t(s.zone.flags | kZoneDifficult);
            s.zone.shape = s.area;
            s.zone.size_ft = s.area_size_ft;
            s.zone.height_ft = s.area_height_ft;
            s.zone.anchor = ZoneAnchor::Point;
        }
        bool ward = s.has_ward, immunity = s.kind == SpellEffectKind::ConditionImmunityFrom, hp_bonus = s.kind == SpellEffectKind::MaxHpBonus;
        for (const SpellEffect& x : s.extra_effects) {   // 7.2zd: these last with the spell too
            ward = ward || x.has_ward;
            immunity = immunity || x.kind == SpellEffectKind::ConditionImmunityFrom;
            hp_bonus = hp_bonus || x.kind == SpellEffectKind::MaxHpBonus;
        }
        if (ward && !lasting) return err("effect ward needs concentration or a rounds, minutes or hours duration");
        if (immunity && !lasting) return err("effect condition_immunity_from needs concentration or a rounds, minutes or hours duration");
        if (hp_bonus && !lasting) return err("effect max_hp_bonus needs concentration or a rounds, minutes or hours duration");
        if (s.kind == SpellEffectKind::WeaponImbue && !lasting)
            return err("effect weapon_imbue needs concentration or a rounds, minutes or hours duration");
        if (s.kind == SpellEffectKind::TempHp && (s.temp_hp.per_turn || s.temp_hp.immune_conditions != 0) && !lasting)
            return err("effect temp_hp per_turn or condition_immunity needs concentration or a rounds, minutes or hours duration");
        if (s.kind == SpellEffectKind::SummonWeapon && !lasting)   // 7.2zg Spiritual Weapon: 1 minute
            return err("effect summon_weapon needs concentration or a rounds, minutes or hours duration");
        if (s.kind == SpellEffectKind::WeaponSmite && !lasting)   // 7.2zh Branding Smite
            return err("weapon_smite: needs concentration or a rounds, minutes or hours duration");
        if (s.kind == SpellEffectKind::Duplicates) {   // 7.2zf Mirror Image: a timed duration (not concentration), self
            if (s.duration != SpellDuration::Rounds && s.duration != SpellDuration::Minutes && s.duration != SpellDuration::Hours)
                return err("effect duplicates needs a rounds, minutes or hours duration");
            if (s.range_ft != 0) return err("effect duplicates is self only");
        }
        if (j.contains("move_mark")) {
            const Json& mm = j["move_mark"];
            if (!mm.is_object() || mm.size() != 1 || !mm.contains("action") || !mm["action"].is_string() ||
                mm["action"].get<std::string>() != "bonus_action")
                return err("move_mark must be {action: bonus_action}");
            if (!s.concentration) return err("move_mark needs a concentration spell");
            if (!marked) return err("move_mark needs an apply_modifier with scope target marked");
            s.move_mark = 1;
        }
        if (j.contains("repeat")) {   // Phase 2.3 Vampiric Touch: "you can make the attack again on each of your turns as an action"
            const Json& rp = j["repeat"];
            if (!rp.is_object() || rp.size() != 1 || !rp.contains("action") || rp["action"] != Json("action"))
                return err("repeat must be {action: action}");
            if (!s.concentration) return err("repeat needs a concentration spell");
            if (s.kind != SpellEffectKind::SpellAttack) return err("repeat needs a spell_attack as the first effect");
            s.repeat_action = true;
        }
        if (j.contains("curse_options")) {   // Phase 3 Bestow Curse: the caster chooses the nature of the curse at cast
            if (j["curse_options"] != Json(true)) return err("curse_options must be true");
            if (!s.concentration) return err("curse_options needs a concentration spell");
            if (s.kind != SpellEffectKind::ApplyModifier) return err("curse_options needs an apply_modifier as the first effect");
            if (!s.has_modifier_save || s.modifier_save != Ability::Wis) return err("curse_options needs save {ability: wis, dc: caster}");
            s.curse_options = true;
            int rounds = 0;   // "for the duration of the spell": the spell's duration ends it
            if (s.duration == SpellDuration::Rounds) rounds = int(s.duration_amount);
            else if (s.duration == SpellDuration::Minutes) rounds = int(s.duration_amount) * 10;
            else if (s.duration == SpellDuration::Hours) rounds = int(s.duration_amount) * 600;
            if (rounds >= 1 && rounds <= 32767) { s.expiry = 1; s.duration_rounds = uint16_t(rounds); }
        }
        // Phase 2.3: range self with a melee spell attack "against a creature within your reach" reaches like touch (5 ft).
        if (s.kind == SpellEffectKind::SpellAttack && s.melee && s.range_ft == 0) s.range_ft = 5;
    }
    // 7.2zg Hellish Rebuke: a `damaged` reaction is a save effect against the damager, who must be seen and within range.
    const bool damaged_trigger = s.casting_time == CastingTime::Reaction && s.reaction_trigger == ReactionTrigger::Damaged;
    if (damaged_trigger) {
        if (s.kind != SpellEffectKind::Save) return err("casting_time.trigger.kind damaged needs a save effect");
        if (!s.requires_sight) return err("casting_time.trigger.kind damaged needs requires_sight");
        if (s.range_ft < 10) return err("casting_time.trigger.kind damaged needs a ranged range");
    }
    const bool reaction_kind = s.kind == SpellEffectKind::AcBonus || s.kind == SpellEffectKind::Counter || damaged_trigger;
    if (reaction_kind != (s.casting_time == CastingTime::Reaction))
        return err("effect kind " + kind + " and casting_time.kind " + ck + " disagree (ac_bonus/counter are reactions, and only they)");
    if (reaction_kind && !damaged_trigger && s.reaction_trigger != (s.kind == SpellEffectKind::AcBonus ? ReactionTrigger::BeingHit : ReactionTrigger::SpellCast))
        return err("effect kind " + kind + " needs casting_time.trigger.kind " + (s.kind == SpellEffectKind::AcBonus ? "being_hit" : "spell_cast"));
    if ((s.kind == SpellEffectKind::AcBonus) != (s.duration == SpellDuration::UntilStartOfCasterTurn))
        return err("ac_bonus effects last until_start_of_caster_turn (and only they use it)");
    if (s.kind == SpellEffectKind::Polymorph) {   // R-G12: one creature, a concentration spell (CONTENT_CONVENTIONS.md section 9)
        if ((has_targets && s.targets != 1) || j.contains("area")) return err("polymorph: one target");
        if (!s.concentration) return err("polymorph: needs concentration");
    }
    if (has_targets && s.kind != SpellEffectKind::Save && s.kind != SpellEffectKind::Polymorph && s.kind != SpellEffectKind::Heal && s.kind != SpellEffectKind::ApplyCondition &&
        s.kind != SpellEffectKind::MaxHpBonus && s.kind != SpellEffectKind::ApplyModifier &&
        s.kind != SpellEffectKind::GrantFly)   // 7.2zd Aid; 7.2ze Bless / Bane; 7.2zj Fly
        return err("targets not allowed on a " + kind + " effect (one target, per dart/beam, or self)");
    // R-G15: an HP pool's condition and a sustained effect last the spell's duration (Sleep 1 minute = 10 rounds; Color Spray
    // 1 round, the proposal's approximation of "until the end of your next turn"; Heat Metal 1 minute, and also ends with
    // concentration).
    if (s.kind == SpellEffectKind::Zone) {   // R-G11: cross-field rules; the spell's duration is the zone's lifetime
        if (auto m = check_zone(j, s); !m.empty()) return err(m);
        int rounds = 0;
        if (s.duration == SpellDuration::Rounds) rounds = s.duration_amount;
        else if (s.duration == SpellDuration::Minutes) rounds = s.duration_amount * 10;
        else if (s.duration == SpellDuration::Hours) rounds = s.duration_amount * 600;
        if (rounds > 0) { s.expiry = 1; s.duration_rounds = uint16_t(std::min(rounds, 65535)); }   // rules5e::Expiry::Rounds
    }
    if (s.kind == SpellEffectKind::HpPool || s.kind == SpellEffectKind::SustainedDamage) {
        int rounds = 0;
        if (s.duration == SpellDuration::Rounds) rounds = s.duration_amount;
        else if (s.duration == SpellDuration::Minutes) rounds = s.duration_amount * 10;
        else if (s.duration == SpellDuration::Hours) rounds = s.duration_amount * 600;
        else return err(kind + " needs a rounds, minutes or hours duration");
        s.expiry = 1;   // rules5e::Expiry::Rounds
        s.duration_rounds = uint16_t(std::min(rounds, 65535));
    }
    if (s.kind == SpellEffectKind::WeaponSmite) {   // 7.2zh: the charge expires with the spell's duration (concentration may end it sooner)
        int rounds = 0;
        if (s.duration == SpellDuration::Rounds) rounds = s.duration_amount;
        else if (s.duration == SpellDuration::Minutes) rounds = s.duration_amount * 10;
        else if (s.duration == SpellDuration::Hours) rounds = s.duration_amount * 600;
        if (rounds > 0) { s.expiry = 1; s.duration_rounds = uint16_t(std::min(rounds, 65535)); }
    }

    const Json sc = j.value("scaling", Json::object());
    if (sc.contains("cantrip")) {
        if (s.level != 0) return err("scaling.cantrip is only for cantrips (level 0)");
        const Json lv = sc["cantrip"].value("levels", Json::array());
        if (!lv.is_array() || lv.empty() || lv.size() > 3) return err("scaling.cantrip.levels invalid");
        s.cantrip_tiers = {0, 0, 0};
        for (std::size_t i = 0; i < lv.size(); ++i) {
            int t = 0;
            if (!small_int(lv[i], 2, 20, t)) return err("scaling.cantrip.levels invalid");
            if (i > 0 && t <= s.cantrip_tiers[i - 1]) return err("scaling.cantrip.levels must be ascending");
            s.cantrip_tiers[i] = uint8_t(t);
        }
        const std::string adds = sc["cantrip"].value("adds", "");
        if (adds != "dice" && adds != "beams") return err("scaling.cantrip.adds must be dice or beams");
        if (adds == "beams" && s.kind != SpellEffectKind::SpellAttack) return err("scaling.cantrip.adds beams needs a spell_attack effect");
        s.cantrip_adds_beams = adds == "beams";
        s.cantrip_scales = true;
    }
    if (sc.contains("upcast")) {
        if (s.level == 0) return err("scaling.upcast is only for leveled spells");
        const Json& u = sc["upcast"];
        auto allowed = [&](const char* key) {
            const std::string k = key;
            if (k == "dice") return s.kind == SpellEffectKind::SpellAttack || s.kind == SpellEffectKind::Save ||
                                    s.kind == SpellEffectKind::Heal || s.kind == SpellEffectKind::AutoHit ||
                                    s.kind == SpellEffectKind::HpPool || s.kind == SpellEffectKind::DelayedDamage ||
                                    s.kind == SpellEffectKind::SustainedDamage || s.kind == SpellEffectKind::Zone ||
                                    s.kind == SpellEffectKind::SummonWeapon || s.kind == SpellEffectKind::WeaponSmite;   // 7.2zg, 7.2zh
            if (k == "darts") return s.kind == SpellEffectKind::AutoHit;
            if (k == "beams") return s.kind == SpellEffectKind::SpellAttack;
            return s.kind == SpellEffectKind::Save || s.kind == SpellEffectKind::Heal || s.kind == SpellEffectKind::ApplyCondition ||
                   s.kind == SpellEffectKind::ApplyModifier || s.kind == SpellEffectKind::TempHp ||
                   s.kind == SpellEffectKind::GrantFly;   // targets (7.2ze; 7.2zg Heroism; 7.2zj Fly)
        };
        for (const char* key : {"beams", "darts", "dice", "targets"}) {   // sorted, like the validator
            if (!u.contains(key)) continue;
            if (!allowed(key)) return err(std::string("scaling.upcast.") + key + " not allowed on a " + kind + " effect");
            int v = 0;
            if (!small_int(u[key], 1, 255, v)) return err(std::string("scaling.upcast.") + key + " invalid");
            const std::string k = key;
            if (k == "dice") {
                const bool zone_dice = s.kind == SpellEffectKind::Zone &&   // R-G11: a trigger row with damage
                    std::any_of(s.zone.triggers.begin(), s.zone.triggers.end(), [](const ZoneTriggerRow& r) { return r.effect.dice.count > 0; });
                if (s.dice.count == 0 && !zone_dice) return err("scaling.upcast.dice needs effect dice or damage");
                s.upcast_dice = uint8_t(v);
            } else if (k == "darts") s.upcast_darts = uint8_t(v);
            else if (k == "beams") s.upcast_beams = uint8_t(v);
            else s.upcast_targets = uint8_t(v);
        }
    }
    // #120 follow-up: Acid Arrow's later damage also gains scaling.upcast.dice per slot level (SRD: both increase by 1d4).
    for (auto& x : s.extra_effects)
        if (x.kind == SpellEffectKind::DelayedDamage && x.dice.count > 0) x.upcast_dice = s.upcast_dice;
    // §87: a zone is gas or vapor only when this spell's own description says so. The name is not consulted.
    // Gust of Wind's own sentence names gas and vapor as what the wind disperses. The blast line is not itself a gas zone.
    if (s.kind == SpellEffectKind::Zone && !zone_blast_line(s.zone) && j.contains("description") && j["description"].is_string()) {
        std::string text = j["description"].get<std::string>();
        for (char& ch : text) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        auto word = [&](const char* w) {
            const std::string key = w;
            for (std::size_t i = 0; (i = text.find(key, i)) != std::string::npos; i += key.size()) {
                const bool left = i == 0 || !std::isalpha(static_cast<unsigned char>(text[i - 1]));
                const bool right = i + key.size() == text.size() || !std::isalpha(static_cast<unsigned char>(text[i + key.size()]));
                if (left && right) return true;
            }
            return false;
        };
        s.zone.gas_or_vapor = word("gas") || word("vapor") || word("vapour") || word("fog");
        s.zone.strong_wind_after_round = s.zone.gas_or_vapor && text.find("strong wind") != std::string::npos &&
                                         text.find("after 1 round") != std::string::npos;
    }
    return {std::move(s), {}, std::move(refs)};
}

std::string collision_error(const SpellBook& book, const SpellDef& d) {
    const SpellDef* other = book.find(d.id);
    char hex[11];
    std::snprintf(hex, sizeof hex, "0x%08x", unsigned(d.id));
    return "spell id collision: '" + d.content_id + "' and '" + (other ? other->content_id : std::string("?")) +
           "' both hash to " + hex + " (rename one)";
}

bool add_spell(SpellBook& book, SpellDef d, std::string& error) {
    if (const SpellDef* other = book.find(d.id)) {
        error = other->content_id == d.content_id ? "duplicate spell id '" + d.content_id + "'" : collision_error(book, d);
        return false;
    }
    book.add(std::move(d));
    return true;
}

SpellBookLoad load_spellbook(const std::filesystem::path& dir) {
    SpellBookLoad out;
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(dir, ec); !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
        if (it->is_regular_file() && it->path().extension() == ".json") files.push_back(it->path());
    if (ec) { out.errors.push_back(dir.string() + ": " + ec.message()); return out; }
    std::sort(files.begin(), files.end());
    eng::assets::SchemaRegistry reg;
    eng::assets::register_content_schemas(reg);
    auto book = std::make_shared<SpellBook>();
    std::vector<std::pair<std::filesystem::path, std::pair<std::string, std::string>>> refs;
    for (const auto& f : files) {
        auto doc = reg.load_file(f);   // same pipeline as packs: $schema tag, floats rejected, migrations
        if (!doc.ok) {
            if (doc.declared.type == "spell") out.errors.push_back(f.string() + ": " + doc.error);
            continue;
        }
        if (doc.current.type != "spell") continue;
        auto r = spell_from_json(doc.data);
        if (!r.def) { out.errors.push_back(f.string() + ": " + r.error); continue; }
        for (auto& ref : r.refs) refs.emplace_back(f, std::move(ref));
        std::string e;
        if (!add_spell(*book, std::move(*r.def), e)) out.errors.push_back(f.string() + ": " + e);
    }
    // References must resolve to a loaded spell (same rule as the validator).
    for (const auto& [f, ref] : refs) {
        const SpellDef* d = book->find(spell_id_of(ref.second));
        if (!d || d->content_id != ref.second)
            out.errors.push_back(f.string() + ": " + ref.first + " '" + ref.second + "' is not a spell@1 in this pack or its depends");
    }
    if (out.errors.empty()) out.book = std::move(book);   // any error (including a collision) is fatal
    return out;
}

} // namespace rules5e_content
