#include <bit>
#include "sim/content.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>

#include "rules5e/abilities.hpp"
#include "rules5e/encounter.hpp"
#include "rules5e/weapon.hpp"
#include "assets/content_migrations.hpp"
#include "rules5e_content/spell_loader.hpp"

namespace eng::sim {

using assets::Json;

std::optional<rules5e::DiceExpr> parse_dice(std::string_view s) {
    auto num = [](std::string_view v, int& out) {
        auto [p, ec] = std::from_chars(v.data(), v.data() + v.size(), out);
        return ec == std::errc{} && p == v.data() + v.size() && !v.empty();
    };
    const auto d = s.find('d');
    if (d == std::string_view::npos) return std::nullopt;
    const auto sign = s.find_first_of("+-", d);
    int count = 0, sides = 0, bonus = 0;
    if (!num(s.substr(0, d), count)) return std::nullopt;
    if (!num(s.substr(d + 1, sign == std::string_view::npos ? std::string_view::npos : sign - d - 1), sides)) return std::nullopt;
    if (sign != std::string_view::npos) {
        if (!num(s.substr(sign + 1), bonus)) return std::nullopt;
        if (s[sign] == '-') bonus = -bonus;
    }
    if (count < 1 || count > 255 || sides < 1 || sides > 255) return std::nullopt;
    return rules5e::DiceExpr{uint8_t(count), uint8_t(sides), int16_t(bonus)};
}

namespace {

// monster@5 action damage component (CONTENT_CONVENTIONS 19): `{flat N, type}` (exactly one of dice / flat, schema oneOf)
// maps to DiceExpr{0, 0, N}: no dice, so no rng draw and nothing for a critical hit to double (SRD 5.1). `flat` is refused
// below monster@5 (allow_flat false), together with dice, with bonus_vs, and outside 1..255. Absent: parse_dice as before.
std::optional<rules5e::DiceExpr> action_damage_dice(const Json& dmg, bool allow_flat) {
    if (auto f = dmg.find("flat"); f != dmg.end()) {
        if (!allow_flat || dmg.contains("dice") || dmg.contains("bonus_vs") || !f->is_number_integer()) return std::nullopt;
        const int64_t v = f->get<int64_t>();
        if (v < 1 || v > 255) return std::nullopt;
        return rules5e::DiceExpr{0, 0, int16_t(v)};
    }
    return parse_dice(dmg.value("dice", ""));
}
std::optional<rules5e::DamageType> damage_type(const std::string& s) {
    static const char* names[] = {"acid", "bludgeoning", "cold", "fire", "force", "lightning", "necrotic",
                                  "piercing", "poison", "psychic", "radiant", "slashing", "thunder"};
    for (int i = 0; i < 13; ++i)
        if (s == names[i]) return rules5e::DamageType(i);
    return std::nullopt;
}
std::optional<rules5e::Condition> condition_of(const std::string& s) {
    static const char* names[] = {"blinded", "charmed", "deafened", "frightened", "grappled", "incapacitated",
                                  "invisible", "paralyzed", "petrified", "poisoned", "prone", "restrained",
                                  "stunned", "unconscious", "exhaustion"};
    for (int i = 0; i < 15; ++i)
        if (s == names[i]) return rules5e::Condition(i);
    return std::nullopt;
}
// Conditions a save_condition rider (on_hit[] or on_event) may apply with NO duration and no repeat save: they end by their
// own rules, not by a timer or a save, so the rules apply them untimed (rules5e SpellDef / SpellEffect::condition_untracked:
// no ActiveSpellEffect entry), the way Shove applies prone. Prone ends when the creature stands up (half its speed, rules5e
// ActionKind::StandUp). Keep this list explicit; every other condition without a duration stays unsupported.
constexpr rules5e::Condition kEndsByOwnRules[] = {rules5e::Condition::Prone};
bool ends_by_own_rules(rules5e::Condition c) {
    for (rules5e::Condition x : kEndsByOwnRules) if (x == c) return true;
    return false;
}
// Batch 3 (Lich ruling, death dog): duration {kind: until_cured} = no timer and no repeat save; the condition ends only through
// an explicit cure. Only conditions an existing cure ends are allowed: Lesser Restoration (SRD 5.1: "The condition can be
// blinded, deafened, paralyzed, or poisoned"). Applied untracked (rules5e condition_untracked, no ActiveSpellEffect entry), so
// rules5e EndCondition removes the bare bit. Conditions with a natural SRD end (prone: stand up; grappled: escape) are refused.
constexpr rules5e::Condition kCuredOnly[] = {rules5e::Condition::Blinded, rules5e::Condition::Deafened,
                                             rules5e::Condition::Paralyzed, rules5e::Condition::Poisoned};
bool cured_only_ok(rules5e::Condition c) {
    for (rules5e::Condition x : kCuredOnly) if (x == c) return true;
    return false;
}
std::optional<rules5e::CreatureType> creature_type_of(const std::string& s) {
    static const char* names[] = {"aberration", "beast", "celestial", "construct", "dragon", "elemental", "fey",
                                  "fiend", "giant", "humanoid", "monstrosity", "ooze", "plant", "undead"};
    for (int i = 0; i < 14; ++i)
        if (s == names[i]) return rules5e::CreatureType(i);
    return std::nullopt;
}

// 7.2y `bonus_vs: {creature_types: [..], dice}` on a damage entry (closed; T&C keys). Absent = nothing. Error string or empty.
std::string read_bonus_vs(const Json& dmg, uint32_t& types, rules5e::DiceExpr& dice) {
    types = 0; dice = {0, 0, 0};
    auto bv = dmg.is_object() ? dmg.find("bonus_vs") : dmg.end();
    if (!dmg.is_object() || bv == dmg.end()) return {};
    if (!bv->is_object()) return "bad bonus_vs";
    for (auto it = bv->begin(); it != bv->end(); ++it)
        if (it.key() != "creature_types" && it.key() != "dice") return "bonus_vs: unknown key '" + it.key() + "'";
    const auto ct = bv->find("creature_types");
    if (ct == bv->end() || !ct->is_array() || ct->empty()) return "bonus_vs needs creature_types[]";
    for (const Json& t : *ct) {
        auto c = creature_type_of(t.is_string() ? t.get<std::string>() : "");
        if (!c) return "bonus_vs: bad creature type";
        types |= rules5e::bit(*c);
    }
    auto d = bv->contains("dice") && (*bv)["dice"].is_string() ? parse_dice((*bv)["dice"].get<std::string>()) : std::nullopt;
    if (!d || d->count == 0) return "bonus_vs needs dice";
    dice = *d;
    return {};
}
int geti(const Json& j, const char* k, int def = 0) {
    auto it = j.find(k);
    return (it != j.end() && it->is_number_integer()) ? it->get<int>() : def;
}

std::optional<rules5e::Ability> ability_of(const std::string& s) {
    static const char* names[] = {"str", "dex", "con", "int", "wis", "cha"};
    for (int i = 0; i < 6; ++i) if (s == names[i]) return rules5e::Ability(i);
    return std::nullopt;
}

// Compiles a monster@4 / character@4 `save_effect` action into a synthetic SpellDef (VERSION_BUMP_BATCH 2.3).
// Returns an error message (load error), or nullopt. `unsupported` is set (and nothing compiled) for shapes
// the engine cannot run yet (pool usage: needs resource pools, row 13).
// ---- Triggers (row 9a sim side): on_event effects and on_hit[] riders -> rules5e::Trigger ----
// Owner level for `scale.per_levels`: the named class's level (character `classes[]`), else the character `level`, else 1
// (monsters have no level: no scaling). Extra dice = (level - 1) / every, so "every 2, add 1d6" on a level-1 base of 1d6 gives
// 2d6 at level 3 and 3d6 at level 5 (Sneak Attack). The added dice must have the base's sides.
int owner_level(const Json& doc, const Json& per_levels) {
    if (per_levels.contains("class") && per_levels["class"].is_string())
        if (auto cl = doc.find("classes"); cl != doc.end() && cl->is_array())
            for (const Json& c : *cl)
                if (c.is_object() && c.value("class", "") == per_levels["class"].get<std::string>()) return std::max(1, geti(c, "level", 1));
    return std::max(1, geti(doc, "level", 1));
}

// `untimed_ok`: an apply[] entry with no duration and no repeat save is accepted for the conditions that end by their own
// rules (kEndsByOwnRules), applied untracked; only save_condition riders pass true.
std::optional<std::string> compile_save_action(const std::string& arch_id, const Json& act, rules5e::SpellDef& d,
                                               Archetype::SaveAction& sa, const Json& doc, bool& unsupported,
                                               bool untimed_ok = false, const char* kind_label = "save_effect",
                                               bool untimed_prone_ok = false, uint32_t declared = 0);

// What a rider needs beyond its own JSON: the owner's attacks (bonus_attack resolves attack_id) and the list the
// synthetic Save SpellDefs of area_save riders go to (registered in the SpellBook by ContentLibrary::add).
struct RiderCtx {
    const std::string& arch;
    const std::vector<const Json*>& attacks;
    std::vector<rules5e::SpellDef>& synth;
};

std::optional<std::string> compile_rider(const std::string& where, const Json& r, const Json& doc, const RiderCtx& rc,
                                         std::vector<rules5e::RiderEffect>& out) {
    if (!r.is_object() || !r.contains("kind") || !r["kind"].is_string()) return where + ": bad rider";
    const std::string k = r["kind"].get<std::string>();
    using RK = rules5e::RiderKind;
    rules5e::RiderEffect e;
    if (k == "extra_damage") {
        auto dm = r.find("damage");
        if (dm == r.end() || !dm->is_array() || dm->empty()) return where + ": extra_damage needs damage[]";
        int extra = 0;
        std::optional<rules5e::DiceExpr> add;
        if (auto sc = r.find("scale"); sc != r.end() && sc->is_object())
            if (auto pl = sc->find("per_levels"); pl != sc->end() && pl->is_object()) {
                add = parse_dice(pl->value("add_dice", ""));
                const int every = geti(*pl, "every");
                if (!add || every < 1) return where + ": bad scale.per_levels";
                extra = (owner_level(doc, *pl) - 1) / every;
            }
        std::optional<rules5e::DiceExpr> slot_add;
        uint8_t slot_base = 0;
        if (auto sc = r.find("scale"); sc != r.end() && sc->is_object())
            if (auto ps = sc->find("per_slot_level"); ps != sc->end() && ps->is_object()) {
                slot_add = parse_dice(ps->value("add_dice", ""));
                const int base = geti(*ps, "base_level");
                if (!slot_add || base < 1 || base > 9) return where + ": bad scale.per_slot_level";
                slot_base = uint8_t(base);
            }
        bool first = true;
        for (const Json& d : *dm) {
            auto dice = d.is_object() && d["dice"].is_string() ? parse_dice(d["dice"].get<std::string>()) : std::nullopt;
            const std::string ty = d.is_object() && d["type"].is_string() ? d["type"].get<std::string>() : "";
            if (!dice || ty.empty()) return where + ": bad rider damage";
            rules5e::RiderEffect x;
            x.kind = RK::ExtraDamage;
            x.dice = *dice;
            if (ty == "same_as_weapon") x.same_as_weapon = true;
            else if (auto t = damage_type(ty)) x.type = *t;
            else return where + ": bad rider damage type";
            if (auto er = read_bonus_vs(d, x.vs_types, x.vs_dice); !er.empty()) return where + ": " + er;   // 7.2y
            if (first && slot_add) { x.slot_dice = *slot_add; x.slot_base = slot_base; }
            if (first && add && extra > 0) {   // scaling rides the first damage entry
                if (add->sides != x.dice.sides) return where + ": scale add_dice sides differ from the base dice";
                const int cnt = int(x.dice.count) + extra * int(add->count);
                if (cnt > 255) return where + ": scaled dice too large";
                x.dice.count = uint8_t(cnt);
                x.dice.bonus = int16_t(x.dice.bonus + extra * add->bonus);
            }
            first = false;
            out.push_back(x);
        }
        return std::nullopt;
    }
    if (k == "bonus_attack") {   // Rampage: value = index into the owner's attacks, resolved from attack_id
        for (auto it = r.begin(); it != r.end(); ++it)
            if (it.key() != "kind" && it.key() != "attack_id" && it.key() != "when" && it.key() != "if_target_prone")
                return where + ": bonus_attack: unknown key '" + it.key() + "'";
        if (auto ip = r.find("if_target_prone"); ip != r.end()) {   // C-PG: hit-position grant, const true
            if (!ip->is_boolean() || !ip->get<bool>()) return where + ": if_target_prone must be true";
            e.if_target_prone = true;
        }
        const std::string aid = r.contains("attack_id") && r["attack_id"].is_string() ? r["attack_id"].get<std::string>() : "";
        for (std::size_t i = 0; i < rc.attacks.size(); ++i)
            if (rc.attacks[i]->value("id", "") == aid && !aid.empty()) {
                e.kind = RK::BonusAttack;
                e.value = int16_t(i);
                out.push_back(e);
                return std::nullopt;
            }
        return where + ": bonus_attack names unknown attack_id '" + aid + "'";
    }
    if (k == "area_save") {   // Death Burst: a synthetic Save SpellDef (fixed DC, is_spell false) the rules resolve over the hook's targets
        Json act = r;
        act["kind"] = "save_effect";
        act["id"] = "area_save." + std::to_string(rc.synth.size());
        act.erase("origin");
        rules5e::SpellDef d;
        Archetype::SaveAction sa;
        bool unsupported = false;
        if (auto er = compile_save_action(rc.arch, act, d, sa, doc, unsupported)) return er;
        if (unsupported) return where + ": area_save uses an unsupported usage or condition duration";
        if (!sa.area) return where + ": area_save needs an area";
        d.content_id = rc.arch + "#" + act["id"].get<std::string>();
        e.kind = RK::AreaSave;
        e.spell_id = d.id;
        rc.synth.push_back(std::move(d));
        out.push_back(e);
        return std::nullopt;
    }
    if (k == "spend") {   // pool + cost -> slot 0, pool id, value = cost; slot N -> N; "any" -> 10
        e.kind = RK::Spend;
        if (auto sl = r.find("slot"); sl != r.end()) {
            if (sl->is_string() && sl->get<std::string>() == "any") e.slot = 10;
            else if (sl->is_number_integer() && sl->get<int>() >= 1 && sl->get<int>() <= 9) e.slot = uint8_t(sl->get<int>());
            else return where + ": bad spend slot";
        } else {
            if (!r.contains("pool") || !r["pool"].is_string()) return where + ": spend needs pool or slot";
            const int cost = geti(r, "cost", 1);
            if (cost < 1 || cost > 255) return where + ": bad spend cost";
            e.pool = rules5e::spell_id_of(r["pool"].get<std::string>());
            e.value = int16_t(cost);
        }
        out.push_back(e);
        return std::nullopt;
    }
    if (k == "forced_move") {   // 7.2zb Open Hand: a synthetic SpellDef: [Save (fixed DC) ->] ForcedMove push (forced-movement path)
        for (auto it = r.begin(); it != r.end(); ++it)
            if (it.key() != "kind" && it.key() != "save" && it.key() != "mode" && it.key() != "feet" && it.key() != "when" &&
                it.key() != "up_to" && it.key() != "then_prone")   // C-CHG §74: up_to / then_prone (minotaur Charge)
                return where + ": forced_move: unknown key '" + it.key() + "'";
        if (r.value("mode", "") != "push") return where + ": forced_move: mode must be push";
        const int ft = geti(r, "feet");
        if (ft < 5 || ft > 60 || ft % 5 != 0) return where + ": forced_move: feet must be 5..60, a multiple of 5";
        for (const char* b : {"up_to", "then_prone"})
            if (auto bv = r.find(b); bv != r.end() && !bv->is_boolean()) return where + ": forced_move: " + b + " must be a boolean";
        const bool then_prone = r.value("then_prone", false);
        if (then_prone && !r.contains("save")) return where + ": forced_move: then_prone needs a save";
        rules5e::SpellDef d;
        d.content_id = rc.arch + "#forced_move." + std::to_string(rc.synth.size());
        d.id = rules5e::spell_id_of(d.content_id);
        d.level = 0; d.casting_time = rules5e::CastingTime::Action; d.is_spell = false; d.magical = false; d.targets = 1;
        rules5e::ForcedMoveSpec fm{}; fm.mode = 1; fm.feet = uint16_t(ft);
        fm.up_to = r.value("up_to", false); fm.then_prone = then_prone;
        if (auto sv = r.find("save"); sv != r.end()) {
            const auto ab = sv->is_object() ? ability_of(sv->value("ability", "")) : std::nullopt;
            const int dc = sv->is_object() ? geti(*sv, "dc") : 0;
            if (!ab || dc < 1 || dc > 30) return where + ": forced_move: bad save";
            d.kind = rules5e::SpellEffectKind::Save; d.save_ability = *ab; d.fixed_dc = int8_t(dc); d.on_save = rules5e::OnSave::None;
            rules5e::SpellEffect x; x.kind = rules5e::SpellEffectKind::ForcedMove; x.forced = fm; x.affected_only = true;   // failed savers
            d.extra_effects.push_back(x);
        } else { d.kind = rules5e::SpellEffectKind::ForcedMove; d.forced = fm; }
        e.kind = RK::Effect; e.spell_id = d.id;
        rc.synth.push_back(std::move(d));
        out.push_back(e);
        return std::nullopt;
    }
    if (k == "apply_modifier") {   // 7.2zb Open Hand: a synthetic ApplyModifier SpellDef on the creature hit (no_reactions)
        for (auto it = r.begin(); it != r.end(); ++it)
            if (it.key() != "kind" && it.key() != "modifier" && it.key() != "when")
                return where + ": apply_modifier: unknown key '" + it.key() + "'";
        const auto m = r.find("modifier");
        if (m == r.end()) return where + ": apply_modifier needs modifier";
        rules5e::SpellDef d;
        d.content_id = rc.arch + "#apply_modifier." + std::to_string(rc.synth.size());
        d.id = rules5e::spell_id_of(d.content_id);
        d.level = 0; d.casting_time = rules5e::CastingTime::Action; d.is_spell = false; d.magical = false; d.targets = 1;
        d.kind = rules5e::SpellEffectKind::ApplyModifier;
        if (auto er = rules5e_content::parse_modifier(*m, d.modifier); !er.empty()) return where + ": apply_modifier: " + er;
        if (d.modifier.applies_to == rules5e::ModAppliesTo::Self) return where + ": apply_modifier: applies to the creature hit, not self";
        d.modifier.id = rules5e::spell_id_of(d.content_id + "#modifier");
        e.kind = RK::Effect; e.spell_id = d.id;
        rc.synth.push_back(std::move(d));
        out.push_back(e);
        return std::nullopt;
    }
    if (k == "save_condition") {   // a synthetic Save SpellDef (fixed DC, damage, condition); same_as_weapon is a load error (bad damage type)
        if (r.contains("disease") && (where.size() < 7 || where.compare(where.size() - 7, 7, " on_hit") != 0))
            return where + ": disease is an on_hit save_condition";
        Json act = r;
        act["kind"] = "save_effect";
        act["id"] = "save_condition." + std::to_string(rc.synth.size());
        rules5e::SpellDef d;
        Archetype::SaveAction sa;
        bool unsupported = false;
        if (auto er = compile_save_action(rc.arch, act, d, sa, doc, unsupported, true)) return er;
        if (unsupported) return where + ": save_condition uses an unsupported duration";
        e.kind = RK::SaveCondition;
        e.spell_id = d.id;
        rc.synth.push_back(std::move(d));
        out.push_back(e);
        return std::nullopt;
    }
    if (k == "swallow") {   // C-T T3: on-hit rider of a melee weapon attack. Bite damage, then this contain, then the grapple ends.
        for (auto it = r.begin(); it != r.end(); ++it) {
            const std::string key = it.key();
            if (key != "kind" && key != "damage" && key != "capacity" && key != "regurgitate" && key != "exit_ft")
                return where + ": swallow rider: unknown key '" + key + "'";
        }
        const auto schema = assets::parse_schema_ref(doc.value("$schema", ""));
        const bool monster5 = schema && schema->type == "monster" && schema->version >= 5;
        if (!monster5) return where + ": swallow rider needs a monster@5 file";
        bool melee = false;
        if (where.size() >= 7 && where.compare(where.size() - 7, 7, " on_hit") == 0) {
            const std::string head = where.substr(0, where.size() - 7);
            const auto pos = head.rfind(": ");
            const std::string aid = pos == std::string::npos ? head : head.substr(pos + 2);
            for (const Json* act : rc.attacks)
                if (act && act->value("id", "") == aid && act->value("kind", "") == "melee_weapon_attack") melee = true;
        }
        if (!melee) return where + ": swallow rider needs a melee weapon attack";
        if (!r.contains("capacity") || !r["capacity"].is_string() ||
            (r["capacity"].get<std::string>() != "one" && r["capacity"].get<std::string>() != "unlimited"))
            return where + ": swallow rider: capacity is required";
        const auto dm = r.find("damage");
        if (dm == r.end() || !dm->is_object()) return where + ": swallow rider needs damage {dice, type}";
        for (auto it = dm->begin(); it != dm->end(); ++it)
            if (it.key() != "dice" && it.key() != "type") return where + ": swallow rider needs damage {dice, type}";
        auto dice = dm->contains("dice") && (*dm)["dice"].is_string() ? parse_dice((*dm)["dice"].get<std::string>()) : std::nullopt;
        auto ty = dm->contains("type") && (*dm)["type"].is_string() ? damage_type((*dm)["type"].get<std::string>()) : std::nullopt;
        if (!dice || !ty) return where + ": bad contain damage";
        int dc = 0, rdmg = 30;
        bool all = false;
        if (auto rg = r.find("regurgitate"); rg != r.end()) {
            if (!rg->is_object()) return where + ": regurgitate is a swallow option {dc, damage}";
            for (auto it = rg->begin(); it != rg->end(); ++it)
                if (it.key() != "dc" && it.key() != "damage" && it.key() != "all")
                    return where + ": regurgitate: unknown key '" + it.key() + "'";
            dc = geti(*rg, "dc");
            rdmg = geti(*rg, "damage", 30);
            if (dc < 1 || dc > 30 || rdmg < 1 || rdmg > 255) return where + ": bad regurgitate (dc 1..30, damage 1..255)";
            if (rg->contains("all")) {
                if (!(*rg)["all"].is_boolean()) return where + ": regurgitate.all must be a boolean";
                all = (*rg)["all"].get<bool>();
            }
        }
        uint16_t exit_ft = 0;
        if (r.contains("exit_ft")) {
            const Json& x = r["exit_ft"];
            if (!x.is_number_integer() || x.get<int64_t>() < 1 || x.get<int64_t>() > 65535) return where + ": bad exit_ft";
            exit_ft = uint16_t(x.get<int64_t>());
        }
        rules5e::SpellDef d;
        d.content_id = rc.arch + "#swallow." + std::to_string(rc.synth.size());
        d.id = rules5e::spell_id_of(d.content_id);
        d.level = 0;
        d.casting_time = rules5e::CastingTime::Action;
        d.kind = rules5e::SpellEffectKind::ApplyCondition;
        d.is_spell = false;
        d.magical = false;
        d.targets = 1;
        d.applies_condition = true;
        d.condition = rules5e::Condition::Restrained;
        d.contain = 2;
        d.contain_dice = *dice;
        d.contain_damage_type = *ty;
        d.contain_unlimited = r["capacity"].get<std::string>() == "unlimited";
        d.regurgitate_dc = int8_t(dc);
        d.regurgitate_damage = uint8_t(rdmg);
        d.regurgitate_all = all;
        d.contain_exit_ft = exit_ft;
        d.contain_ends_grapple = true;
        e.kind = RK::ApplyCondition;
        e.spell_id = d.id;
        rc.synth.push_back(std::move(d));
        out.push_back(e);
        return std::nullopt;
    }
    if (k == "apply_condition") {   // a synthetic ApplyCondition SpellDef: condition, expiry, duration_rounds
        const auto ap = r.find("apply");
        if (ap == r.end() || !ap->is_array() || ap->size() != 1 || !(*ap)[0].is_object()) return where + ": apply_condition needs exactly one apply[] entry";
        const Json& x = (*ap)[0];
        auto cond = condition_of(x.value("condition", ""));
        if (!cond) return where + ": bad condition";
        if (x.contains("repeat_save")) return where + ": apply_condition does not take repeat_save";
        rules5e::SpellDef d;
        d.content_id = rc.arch + "#apply_condition." + std::to_string(rc.synth.size());
        d.id = rules5e::spell_id_of(d.content_id);
        d.level = 0;
        d.casting_time = rules5e::CastingTime::Action;
        d.kind = rules5e::SpellEffectKind::ApplyCondition;
        d.is_spell = false;
        d.magical = false;
        d.applies_condition = true;
        d.condition = *cond;
        if (!x.contains("duration")) return where + ": apply_condition needs a duration";
        const Json& du = x["duration"];
        const std::string dk = du.is_object() && du.contains("kind") && du["kind"].is_string() ? du["kind"].get<std::string>() : "";
        if (dk == "rounds") {
            const int n = geti(du, "n");
            if (n < 1 || n > 65535) return where + ": bad duration rounds";
            d.expiry = uint8_t(rules5e::Expiry::Rounds);
            d.duration_rounds = uint16_t(n);
        } else if (dk == "until_end_of_target_next_turn") d.expiry = uint8_t(rules5e::Expiry::EndOfTargetNextTurn);
        else if (dk == "until_end_of_caster_next_turn") d.expiry = uint8_t(rules5e::Expiry::EndOfCasterNextTurn);   // #183 expiry
        else if (dk == "until_start_of_target_turn") d.expiry = uint8_t(rules5e::Expiry::StartOfTargetNextTurn);    // #183 expiry
        else return where + ": unsupported apply_condition duration";
        e.kind = RK::ApplyCondition;
        e.spell_id = d.id;
        rc.synth.push_back(std::move(d));
        out.push_back(e);
        return std::nullopt;
    }
    // heal_self / temp_hp / set_hp: fired by rules5e run_event_triggers on the event triggers effect_applies allows
    // (heal_self / temp_hp: every event but hit / crit; set_hp: drop_to_zero); temp HP keeps the larger pool (SRD: no stacking).
    static const std::pair<const char*, RK> kinds[] = {{"heal_self", RK::HealSelf}, {"temp_hp", RK::TempHp}, {"set_hp", RK::SetHp}};
    for (const auto& [name, kind] : kinds)
        if (k == name) {
            e.kind = kind;
            e.value = int16_t(geti(r, "value", geti(r, "amount")));
            // common@2 additive `amount_from` {ability, class, min} (Dark One's Blessing): ability modifier + that class's level
            // (owner_level rules, like scale.per_levels), at least `min` (default 1); computed at load, integer math.
            if (auto af = r.find("amount_from"); af != r.end()) {
                if (kind == RK::SetHp || !af->is_object()) return where + ": amount_from needs heal_self / temp_hp and an object";
                const auto ab = ability_of(af->value("ability", ""));
                if (!ab) return where + ": bad amount_from ability";
                static const char* abn[] = {"str", "dex", "con", "int", "wis", "cha"};
                const auto abil = doc.find("abilities");
                const int score = abil != doc.end() && abil->is_object() ? geti(*abil, abn[int(*ab)], 10) : 10;
                const int mod = (score >= 10 ? score - 10 : score - 11) / 2;   // floor((score - 10) / 2)
                const int mn = geti(*af, "min", 1);
                if (mn < 0 || mn > 32767) return where + ": bad amount_from min";
                const int lvl = af->contains("class") ? owner_level(doc, *af) : 0;
                e.value = int16_t(std::min(32767, std::max(mn, mod + lvl)));
            }
            if (auto d = r.find("dice"); d != r.end() && d->is_string())
                if (auto pd = parse_dice(d->get<std::string>())) e.dice = *pd;
            if (kind == RK::Spend && r.contains("pool") && r["pool"].is_string()) e.pool = rules5e::spell_id_of(r["pool"].get<std::string>());
            out.push_back(e);
            return std::nullopt;
        }
    return where + ": unknown rider kind '" + k + "'";
}

std::optional<std::string> compile_predicate(const std::string& where, const Json& p, rules5e::Predicate& out) {
    if (auto e = rules5e_content::parse_predicate(p, out); !e.empty()) return where + ": " + e;
    return std::nullopt;
}

// R-G6 bonus-action attack options (declared >= 4 / undeclared only), compiled from existing content fields (no schema change):
//   * two-weapon fighting: a character with >= 2 melee weapon actions whose `properties` list "light" gets one off-hand option per
//     light weapon (requires one of the light weapons used by the Attack action, a different one); the off-hand rolls the dice
//     without the ability modifier unless a feature with id "two_weapon_fighting" (the style) is present;
//   * features by local id: "martial_arts" (an unarmed strike: an action whose properties list "unarmed"), "flurry_of_blows"
//     (2 unarmed strikes, spends 1 from the "ki" pool; the document must declare a resource "ki"), "frenzy" (needs a "rage"
//     feature; any melee attack while the Rage modifier, `<archetype>#rage#m0`, is in force).
// Martial Arts / Flurry require the Attack action to have used an "unarmed" or "monk" action.
std::optional<std::string> compile_bonus_attacks(const std::string& aid, const std::vector<FeatureDecl>& feats,
                                                 const std::vector<const Json*>& acts, bool is_character, const Json& doc,
                                                 rules5e::Combatant& c) {
    auto has_feature = [&](const char* id) {
        for (const auto& f : feats) if (f.id == id) return true;
        return false;
    };
    auto has_prop = [](const Json& act, const char* p) {
        auto it = act.find("properties");
        if (it == act.end() || !it->is_array()) return false;
        for (const Json& x : *it) if (x.is_string() && x.get<std::string>() == p) return true;
        return false;
    };
    uint32_t light = 0, unarmed_set = 0;
    int first_unarmed = -1;
    for (std::size_t i = 0; i < acts.size() && i < 32; ++i) {
        const Json& act = *acts[i];
        if (act.value("kind", "") != "melee_weapon_attack") continue;
        if (has_prop(act, "light")) light |= 1u << i;
        if (has_prop(act, "unarmed") || has_prop(act, "monk")) unarmed_set |= 1u << i;
        if (has_prop(act, "unarmed") && first_unarmed < 0) first_unarmed = int(i);
    }
    auto add = [&](const std::string& name, rules5e::BonusAttack b) {
        b.id = rules5e::spell_id_of(aid + "#bonus#" + name);
        c.bonus_attacks.push_back(b);
    };
    if (is_character && std::popcount(light) >= 2) {
        const bool style = has_feature("two_weapon_fighting");
        for (std::size_t i = 0; i < acts.size() && i < 32; ++i) {
            if (!(light & (1u << i))) continue;
            rules5e::BonusAttack b;
            b.attack_index = uint8_t(i);
            b.requires_attacks = light;
            b.different_weapon = true;
            if (!style) {
                b.has_damage = true;
                b.damage = c.attacks[i].damage;
                b.damage.bonus = 0;
            }
            add("offhand#" + acts[i]->value("id", "?"), b);
        }
    }
    const bool martial = has_feature("martial_arts"), flurry = has_feature("flurry_of_blows");
    if ((martial || flurry) && first_unarmed < 0) return aid + ": martial_arts / flurry_of_blows need an action with the 'unarmed' property";
    if (martial) {
        rules5e::BonusAttack b;
        b.attack_index = uint8_t(first_unarmed);
        b.requires_attacks = unarmed_set;
        add("martial_arts", b);
    }
    if (flurry) {
        bool ki = false;
        if (auto rs = doc.find("resources"); rs != doc.end() && rs->is_array())
            for (const Json& r : *rs) ki = ki || (r.is_object() && r.value("id", "") == "ki");
        if (!ki) return aid + ": flurry_of_blows needs a declared 'ki' resource";
        rules5e::BonusAttack b;
        b.attack_index = uint8_t(first_unarmed);
        b.count = 2;
        b.requires_attacks = unarmed_set;
        b.pool = rules5e::spell_id_of("ki");
        b.pool_cost = 1;
        add("flurry_of_blows", b);
    }
    bool effect_frenzy = false;   // 7.2z: {kind: bonus_attack, requires_effect: "<feature id>"} (a melee weapon attack)
    for (const auto& f : feats) {
        if (f.kind != "bonus_attack") continue;
        for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
            if (it.key() != "kind" && it.key() != "requires_effect") return aid + ": " + f.id + ": bonus_attack: unknown key '" + it.key() + "'";
        const std::string req = f.effect.value("requires_effect", "");
        bool found = false;
        for (const auto& g : feats) found = found || (g.id == req && g.kind == "apply_modifier" && !g.effect.contains("passive"));
        if (!found) return aid + ": " + f.id + ": requires_effect '" + req + "' is not an apply_modifier feature of this character";
        rules5e::BonusAttack b;
        b.any_melee = true;
        b.requires_modifier = rules5e::spell_id_of(aid + "#" + req + "#m0");
        add(f.id, b);
        effect_frenzy = effect_frenzy || f.id == "frenzy";
    }
    if (has_feature("frenzy") && !effect_frenzy) {
        if (!has_feature("rage")) return aid + ": frenzy needs a 'rage' feature";
        rules5e::BonusAttack b;
        b.any_melee = true;
        b.requires_modifier = rules5e::spell_id_of(aid + "#rage#m0");
        add("frenzy", b);
    }
    if (c.bonus_attacks.size() > 255) return aid + ": too many bonus attack options";
    return std::nullopt;
}

// Adds a trigger to the archetype's base combatant. `ids` maps numeric ids to their strings (duplicate = load error).
std::optional<std::string> add_trigger(const std::string& arch, const std::string& owner, std::size_t index, rules5e::Trigger t,
                                       std::map<uint32_t, std::string>& ids, rules5e::Combatant& c) {
    const std::string name = arch + "#" + owner + "#" + std::to_string(index);
    t.id = rules5e::spell_id_of(name);
    t.owner_id = rules5e::spell_id_of(owner);   // Shapechange B2/B3: forms filter triggers by this owner
    if (auto [it, fresh] = ids.emplace(t.id, name); !fresh)
        return arch + ": trigger id collision between '" + it->second + "' and '" + name + "'";
    if (c.triggers.size() >= 32) return arch + ": too many triggers (max 32)";
    c.triggers.push_back(std::move(t));
    return std::nullopt;
}

// C-PG: a bonus_attack on a hit trigger requires if_target_prone. The key is refused everywhere else.
// A bonus_attack on crit is refused. Rampage (reduce_to_zero / damage_dealt) stays without the key.
std::optional<std::string> check_hit_bonus_attack(const std::string& where, rules5e::TriggerOn on, const Json& effects) {
    if (!effects.is_array()) return std::nullopt;
    const bool hit = on == rules5e::TriggerOn::Hit;
    for (const Json& r : effects) {
        if (!r.is_object()) continue;
        const bool bonus = r.value("kind", "") == "bonus_attack";
        const bool flag = r.contains("if_target_prone");
        if (flag && !bonus) return where + ": if_target_prone is a bonus_attack key";
        if (flag && !hit) return where + ": if_target_prone is a hit-trigger key";
        if (bonus && on == rules5e::TriggerOn::Crit) return where + ": bonus_attack on a crit trigger is refused";
        const bool flag_true = flag && r["if_target_prone"].is_boolean() && r["if_target_prone"].get<bool>();
        if (bonus && hit && !flag_true) return where + ": bonus_attack on a hit trigger needs if_target_prone";
    }
    return std::nullopt;
}

// `effect` is an on_event effect object. Returns an error, or sets `unsupported` (listed, not compiled).
std::optional<std::string> compile_on_event(const std::string& arch, const std::string& owner, const Json& effect, const Json& doc, const RiderCtx& rc,
                                            std::map<uint32_t, std::string>& ids, rules5e::Combatant& c, bool& unsupported,
                                            std::vector<Archetype::Resource>& usage_pools) {
    const std::string where = arch + ": " + owner + " on_event";
    static const std::pair<const char*, rules5e::TriggerOn> ons[] = {{"hit", rules5e::TriggerOn::Hit}, {"crit", rules5e::TriggerOn::Crit},
        {"damage_dealt", rules5e::TriggerOn::DamageDealt}, {"reduce_to_zero", rules5e::TriggerOn::ReduceToZero},
        {"drop_to_zero", rules5e::TriggerOn::DropToZero}, {"death", rules5e::TriggerOn::Death},
        {"turn_start", rules5e::TriggerOn::TurnStart}, {"turn_end", rules5e::TriggerOn::TurnEnd}};
    rules5e::Trigger t;
    const std::string on = effect.contains("on") && effect["on"].is_string() ? effect["on"].get<std::string>() : "";
    bool found = false;
    for (const auto& [n, v] : ons) if (on == n) { t.on = v; found = true; }
    if (!found) return where + ": bad 'on'";
    const std::string lim = effect.contains("limit") && effect["limit"].is_string() ? effect["limit"].get<std::string>() : "none";
    if (lim == "none") t.limit = rules5e::TriggerLimit::None;
    else if (lim == "once_per_turn") t.limit = rules5e::TriggerLimit::OncePerTurn;
    else if (lim == "once_per_round") t.limit = rules5e::TriggerLimit::OncePerRound;
    else if (lim == "once_per_attack") t.limit = rules5e::TriggerLimit::OncePerAttack;
    else return where + ": bad limit";
    const std::string ch = effect.contains("choice") && effect["choice"].is_string() ? effect["choice"].get<std::string>() : "auto";
    t.choice = ch == "auto" ? 0 : ch == "ask" ? 1 : ch == "never" ? 2 : 255;
    if (t.choice == 255) return where + ": bad choice";
    if (auto po = effect.find("pick_one"); po != effect.end()) {   // 7.2zb Open Hand: the attacker applies one of effects[]
        if (!po->is_boolean()) return where + ": pick_one must be a boolean";
        t.pick_one = po->get<bool>();
        if (t.pick_one && (t.choice != 1 || (t.on != rules5e::TriggerOn::Hit && t.on != rules5e::TriggerOn::Crit)))
            return where + ": pick_one needs choice ask on a hit or crit trigger";
    }
    // usage (common@2 $defs/usage): at_will = none; per_day / per_rest {uses, rest} = a trigger-owned pool
    // "<owner>#usage" (registered by Combat::create like resources[], recharged by rests, folded with the pools, 0xA3) paid by a
    // Spend rider; pool {pool, cost} = Spend from a declared resources[] pool. recharge stays unsupported (listed, not compiled).
    std::optional<rules5e::RiderEffect> usage_spend;
    if (auto u = effect.find("usage"); u != effect.end()) {
        if (!u->is_object()) return where + ": bad usage";
        const std::string k = u->value("kind", "");
        if (k == "per_day" || k == "per_rest") {
            const int uses = geti(*u, "uses");
            if (uses < 1 || uses > 255) return where + ": bad uses";
            const std::string rest = u->value("rest", "long");
            if (k == "per_rest" && rest != "short" && rest != "long") return where + ": bad rest";
            Archetype::Resource r;
            r.id = owner + "#usage";
            r.pool_id = rules5e::spell_id_of(arch + "#" + r.id);
            r.max = r.start = uint16_t(uses);
            r.recharge = uint8_t(k == "per_rest" && rest == "short" ? rules5e::FeatureRecharge::ShortRest : rules5e::FeatureRecharge::LongRest);
            rules5e::RiderEffect sp;
            sp.kind = rules5e::RiderKind::Spend;
            sp.pool = r.pool_id;
            sp.value = 1;
            usage_spend = sp;
            usage_pools.push_back(std::move(r));
        } else if (k == "pool") {
            const std::string pid = u->value("pool", "");
            const int cost = geti(*u, "cost", 1);
            if (pid.empty() || cost < 1 || cost > 255) return where + ": bad usage pool";
            bool declared_pool = false;
            for (const auto& r : usage_pools) declared_pool = declared_pool || r.id == pid;
            if (!declared_pool) return where + ": usage pool '" + pid + "' is not a declared resource";
            rules5e::RiderEffect sp;
            sp.kind = rules5e::RiderKind::Spend;
            sp.pool = rules5e::spell_id_of(pid);
            sp.value = int16_t(cost);
            usage_spend = sp;
        } else if (k == "recharge") {   // EC deferred monsters: an ActionUse row keyed (owner, trigger id), Combat::create
            const int mn = geti(*u, "min");
            if (mn < 2 || mn > 6) return where + ": bad recharge min";
            t.recharge_min = uint8_t(mn);
        } else if (k != "at_will") { unsupported = true; return std::nullopt; }
    }
    if (auto w = effect.find("when"); w != effect.end()) {
        if (!w->is_array()) return where + ": bad when";
        for (const Json& p : *w) {
            rules5e::Predicate pr;
            if (auto e = compile_predicate(where, p, pr)) return e;
            if (pr.kind == rules5e::PredicateKind::AttackFromFeature) {   // 7.2zb: the compiled bonus attack of that feature
                const std::string fid = p.value("feature", "");
                bool feature_found = false, is_bonus = false;   // the validator's check_monk_warlock_hooks uses the same strings
                for (const char* key : {"traits", "features"})
                    if (auto fs = doc.find(key); fs != doc.end() && fs->is_array())
                        for (const Json& f : *fs) {
                            if (!f.is_object() || f.value("id", "") != fid) continue;
                            feature_found = true;
                            const auto ef = f.find("effect");
                            is_bonus = is_bonus || fid == "martial_arts" || fid == "flurry_of_blows" || fid == "frenzy" ||
                                       (ef != f.end() && ef->is_object() && ef->value("kind", "") == "bonus_attack" && !ef->value("inert", false));
                        }
                if (!feature_found) return where + ": attack_from_feature names unknown feature '" + fid + "'";
                if (!is_bonus) return where + ": attack_from_feature '" + fid + "' is not a bonus-attack feature of this document";
                pr.mask = rules5e::spell_id_of(arch + "#bonus#" + fid);
            }
            t.when.push_back(pr);
        }
    }
    auto ef = effect.find("effects");
    if (ef == effect.end() || !ef->is_array() || ef->empty()) return where + ": needs effects[]";
    if (auto e = check_hit_bonus_attack(where, t.on, *ef)) return e;   // C-PG
    for (const Json& r : *ef) if (auto e = compile_rider(where, r, doc, rc, t.effects)) return e;
    if (usage_spend) t.effects.push_back(*usage_spend);
    if (t.pick_one)
        for (const auto& e : t.effects) if (e.kind == rules5e::RiderKind::Spend && e.slot != 0) return where + ": pick_one cannot spend a spell slot";
    return add_trigger(arch, owner, 0, std::move(t), ids, c);
}

// Petrifying Gaze (VERSION_BUMP_BATCH 7.2p): a monster@4 / character@4 `gaze` feature
// { range_ft, save: {ability, dc}, condition, repeat_save, escalates, escalate_to, escalate_margin } compiles to a synthetic
// Save SpellDef (SpellBook only, not spells_known: it never is an action) and a Combatant::Gaze{spell_id, range_ft}. Sim fills
// ActionRequest::gaze_seen from range_ft at the target's turn start (Combat::gaze_seen).
std::optional<std::string> compile_gaze(const std::string& arch_id, const std::string& fid, const Json& g, rules5e::SpellDef& d,
                                        rules5e::Combatant::Gaze& out) {
    const std::string where = arch_id + ": gaze '" + fid + "'";
    if (fid.empty() || fid.find('#') != std::string::npos || arch_id.find('#') != std::string::npos)
        return where + ": id must be non-empty and contain no '#'";
    const int range = geti(g, "range_ft");
    if (range < 5 || range > 65530 || range % 5 != 0) return where + ": bad range_ft";
    const auto sv = g.find("save");
    if (sv == g.end() || !sv->is_object()) return where + ": missing save";
    const auto ab = ability_of(sv->value("ability", ""));
    const int dc = geti(*sv, "dc");
    if (!ab || dc < 1 || dc > 30) return where + ": bad save";
    const auto cond = condition_of(g.value("condition", "restrained"));
    if (!cond) return where + ": bad condition";
    const std::string rs = g.value("repeat_save", "end_of_turn");
    const rules5e::RepeatSave rep = rs == "end_of_turn" ? rules5e::RepeatSave::EndOfTurn
                                  : rs == "start_of_turn" ? rules5e::RepeatSave::StartOfTurn : rules5e::RepeatSave::None;
    if (rep == rules5e::RepeatSave::None && rs != "none") return where + ": bad repeat_save";
    const bool esc = g.value("escalates", false);
    const auto to = condition_of(g.value("escalate_to", "petrified"));
    if (!to) return where + ": bad escalate_to";
    const int margin = geti(g, "escalate_margin", 0);
    if (margin < 0 || margin > 30) return where + ": bad escalate_margin";
    d = rules5e::SpellDef{};
    d.content_id = arch_id + "#" + fid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::Save;
    d.is_spell = false;   // not a spell: no SpellCast window, no components, not Counterspellable
    d.targets = 1;
    d.range_ft = uint16_t(range);
    d.save_ability = *ab;
    d.fixed_dc = int8_t(dc);
    d.applies_condition = true;
    d.condition = *cond;
    d.repeat_save = rep;
    d.escalates = esc;
    d.escalate_to = *to;
    d.escalate_margin = uint8_t(margin);
    out = rules5e::Combatant::Gaze{d.id, uint16_t(range)};
    return std::nullopt;
}

// Action usage (save_effect, attack_effect): at_will, recharge N-6 (ActionUse rows, rolled at the creature's turn start), per
// day / rest (FeatureUses), pool. Pools need resource rows: such actions are listed (unsupported), not compiled.
std::optional<std::string> compile_action_usage(const std::string& where, const Json& act, const Json& doc, rules5e::SpellDef& d,
                                                Archetype::SaveAction& sa, bool& unsupported) {
    if (auto u = act.find("usage"); u != act.end() && u->is_object()) {
        const std::string k = u->value("kind", "");
        if (k == "at_will") d.usage_kind = 0;
        else if (k == "recharge") {
            const int mn = geti(*u, "min");
            if (mn < 2 || mn > 6) return where + ": bad recharge min";
            d.usage_kind = 1;
            d.recharge_min = uint8_t(mn);
        } else if (k == "per_day" || k == "per_rest") {
            const int uses = geti(*u, "uses");
            if (uses < 1 || uses > 255) return where + ": bad uses";
            d.usage_kind = 2;
            sa.uses = uint8_t(uses);
            sa.recharge = k == "per_day" || u->value("rest", "long") == "long" ? Recharge::LongRest : Recharge::ShortRest;
        } else if (k == "pool") {
            // The pool comes from the document's resources[]; integer max only until class pools (row 13).
            const std::string pid = u->value("pool", "");
            const Json* res = nullptr;
            if (auto rs = doc.find("resources"); rs != doc.end() && rs->is_array())
                for (const Json& r : *rs) if (r.is_object() && r.value("id", "") == pid) res = &r;
            if (!res || !(*res)["max"].is_number_integer()) { unsupported = true; return std::nullopt; }
            const int mx = (*res)["max"].get<int>(), cost = geti(*u, "cost", 1);
            const int start = geti(*res, "start", mx);
            if (mx < 1 || mx > 65535 || cost < 1 || cost > 255 || start < 0 || start > mx) return where + ": bad pool";
            const std::string rc = res->value("recharge", "never");
            d.usage_kind = 3;
            d.pool_id = rules5e::spell_id_of(pid);
            d.pool_cost = uint8_t(cost);
            sa.pool_id = d.pool_id;
            sa.pool_cost = d.pool_cost;
            sa.pool_max = uint16_t(mx);
            sa.pool_start = uint16_t(start);
            sa.pool_recharge = rc == "short_rest" ? Recharge::ShortRest : rc == "long_rest" ? Recharge::LongRest : Recharge::None;
        } else return where + ": bad usage kind";
    }
    sa.usage_kind = d.usage_kind;
    return std::nullopt;
}

// Batch 3 (Lich ruling): monster@5 action {kind: "teleport", feet, usage?, with_attack?}. SRD 5.1 blink dog: "Teleport (Recharge
// 4–6). The dog magically teleports, along with any equipment it is wearing or carrying, up to 40 ft. to an unoccupied space it can
// see. Before or after teleporting, the dog can make one bite attack." A synthetic Teleport SpellDef (is_spell false, magical,
// self, sim destination checks); with_attack arms a follow-up AttackSequence (after_action) once the teleport is used, so the
// bite comes after the teleport. "Before" (bite, then teleport in the same action) is deferred: it needs a pending-teleport flag.
std::optional<std::string> compile_teleport_action(const std::string& arch, const Json& act, uint32_t declared,
                                                   const std::vector<const Json*>& attack_actions, rules5e::SpellDef& d,
                                                   Archetype::SaveAction& sa, rules5e::Combatant& c,
                                                   std::deque<std::string>& strings, const Json& doc) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": action " + aid;
    if (declared != 0 && declared < 5) return where + ": teleport needs a monster@5 file";
    for (auto it = act.begin(); it != act.end(); ++it)
        if (it.key() != "id" && it.key() != "name" && it.key() != "kind" && it.key() != "description" && it.key() != "feet" &&
            it.key() != "usage" && it.key() != "with_attack")
            return where + ": teleport: unknown key '" + it.key() + "'";
    const int ft = act.contains("feet") && act["feet"].is_number_integer() ? act["feet"].get<int>() : 0;
    if (ft < 5 || ft > 500 || ft % 5 != 0) return where + ": teleport: feet must be 5..500, a multiple of 5";
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0; d.casting_time = rules5e::CastingTime::Action; d.is_spell = false; d.magical = true; d.targets = 1;
    d.kind = rules5e::SpellEffectKind::Teleport;
    d.teleport.max_feet = uint16_t(ft);
    d.teleport.needs_sight = true;   // "to an unoccupied space it can see"
    bool unsupported = false;
    if (auto e = compile_action_usage(where, act, doc, d, sa, unsupported)) return e;
    if (unsupported) return where + ": teleport: pool usage is not supported";
    sa.id = aid;
    sa.spell_id = d.id;
    sa.teleport = true;
    if (auto w = act.find("with_attack"); w != act.end()) {
        const std::string wid = w->is_string() ? w->get<std::string>() : "";
        int idx = -1;
        for (std::size_t i = 0; i < attack_actions.size() && idx < 0; ++i)
            if (!wid.empty() && attack_actions[i]->value("id", "") == wid) idx = int(i);
        if (idx < 0) return where + ": teleport: with_attack names unknown attack action '" + wid + "'";
        strings.push_back(aid + ".with_attack");
        rules5e::AttackSequence seq{strings.back(), {uint8_t(idx)}};
        seq.after_action = d.id;
        c.multiattacks.push_back(std::move(seq));
    }
    return std::nullopt;
}

// B19 Etherealness (CONTENT_CONVENTIONS §51). An action. No target, no roll. Toggles Combatant::plane
// between Material and the Border Ethereal. The built-in AI does not pick it.
std::optional<std::string> compile_etherealness(const std::string& arch, const Json& act, uint32_t declared,
                                                const std::string& schema_type, rules5e::SpellDef& d,
                                                Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": etherealness '" + aid + "'";
    if (schema_type != "monster") return where + ": etherealness: only valid on monsters";
    if (declared != 0 && declared < 5) return where + ": etherealness needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description")
            return where + ": etherealness: unknown key '" + k + "'";
    }
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::ApplyCondition;
    d.is_spell = false;
    d.magical = false;
    d.components = 0;
    d.targets = 1;
    d.range_ft = 0;
    d.applies_condition = false;
    d.ethereal_toggle = true;
    d.casting_time = rules5e::CastingTime::Action;
    sa.id = aid;
    sa.spell_id = d.id;
    sa.range_ft = 0;
    sa.ethereal = true;
    return std::nullopt;
}

// Visible figure (CONTENT_CONVENTIONS §52). An action starts it. A bonus action ends it.
// fixed_dc is the inspect DC. The built-in AI does not pick it. Not a form.
std::optional<std::string> compile_illusory_appearance(const std::string& arch, const Json& act, uint32_t declared,
                                                       const std::string& schema_type, rules5e::SpellDef& d,
                                                       Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": illusory appearance '" + aid + "'";
    if (schema_type != "monster") return where + ": illusory appearance: only valid on monsters";
    if (declared != 0 && declared < 5) return where + ": illusory appearance needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description" && k != "dc")
            return where + ": illusory appearance: unknown key '" + k + "'";
    }
    const bool dc_ok = act.contains("dc") && act["dc"].is_number_integer();
    const int dc = dc_ok ? act["dc"].get<int>() : 0;
    if (!dc_ok || dc < 1 || dc > 30) return where + ": illusory appearance: dc must be 1..30";
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::ApplyCondition;
    d.is_spell = false;
    d.magical = false;
    d.components = 0;
    d.targets = 1;
    d.range_ft = 0;
    d.applies_condition = false;
    d.fixed_dc = int8_t(dc);
    d.illusory_appearance = true;
    d.casting_time = rules5e::CastingTime::Action;
    sa.id = aid;
    sa.spell_id = d.id;
    sa.range_ft = 0;
    sa.illusory = true;
    return std::nullopt;
}

// Invisible Passage (CONTENT_CONVENTIONS §53). An action. Not a spell, not innate_invisibility.
// No extra keys. The built-in AI does not use it.
std::optional<std::string> compile_invisible_passage(const std::string& arch, const Json& act, uint32_t declared,
                                                     const std::string& schema_type, rules5e::SpellDef& d,
                                                     Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": invisible passage '" + aid + "'";
    if (schema_type != "monster") return where + ": invisible passage: only valid on monsters";
    if (declared != 0 && declared < 5) return where + ": invisible passage needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description")
            return where + ": invisible passage: unknown key '" + k + "'";
    }
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::ApplyCondition;
    d.is_spell = false;
    d.magical = false;
    d.components = 0;
    d.targets = 1;
    d.range_ft = 0;
    d.applies_condition = false;
    d.concentration = true;
    d.condition = rules5e::Condition::Invisible;
    d.ends_on = uint8_t(rules5e::kEndsOnAttack | rules5e::kEndsOnCast);
    d.invisible_passage = true;
    d.casting_time = rules5e::CastingTime::Action;
    sa.id = aid;
    sa.spell_id = d.id;
    sa.range_ft = 0;
    sa.passage = true;
    return std::nullopt;
}

// Healing Touch (CONTENT_CONVENTIONS §56). An action. Another creature, touch, 2d8+2, 3/day.
// The numbers are the sentence. No dice key and no usage key. The built-in AI does not use it.
std::optional<std::string> compile_healing_touch(const std::string& arch, const Json& act, uint32_t declared,
                                                 const std::string& schema_type, rules5e::SpellDef& d,
                                                 Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": healing touch '" + aid + "'";
    if (schema_type != "monster") return where + ": healing touch: only valid on monsters";
    if (declared != 0 && declared < 5) return where + ": healing touch needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description")
            return where + ": healing touch: unknown key '" + k + "'";
    }
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::Heal;
    d.is_spell = false;
    d.magical = true;
    d.components = 0;
    d.targets = 1;
    d.range_ft = 5;
    d.dice = {2, 8, 2};
    d.healing_touch = true;
    d.usage_kind = 2;
    d.casting_time = rules5e::CastingTime::Action;
    sa.id = aid;
    sa.spell_id = d.id;
    sa.range_ft = 5;
    sa.usage_kind = 2;
    sa.uses = 3;
    sa.recharge = Recharge::LongRest;
    sa.healing_touch = true;
    return std::nullopt;
}

// create_zone (CONTENT_CONVENTIONS §86). A synthetic Zone spell (is_spell false). Not Counterspellable.
// anchor point stays where it was released. footprint_fixed snapshots the footprint (Engine Core seam).
// anchor self moves with the creature. The built-in AI does not choose it.
std::optional<std::string> compile_create_zone(const std::string& arch, const Json& act, uint32_t declared,
                                               const std::string& schema_type, const Json& doc, rules5e::SpellDef& d,
                                               Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": create_zone '" + aid + "'";
    if (schema_type != "monster") return where + ": create_zone: only valid on monsters";
    if (declared != 0 && declared < 5) return where + ": create_zone needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description" && k != "zone" && k != "duration_rounds" &&
            k != "concentration" && k != "usage" && k != "requires_water" && k != "then_bonus_dash")
            return where + ": create_zone: unknown key '" + k + "'";
    }
    const bool has_rounds = act.contains("duration_rounds");
    const bool has_conc = act.contains("concentration");
    if (has_rounds == has_conc) return where + ": create_zone: duration_rounds or concentration, not both";
    int rounds = 0;
    bool concentrating = false;
    if (has_rounds) {
        if (!act["duration_rounds"].is_number_integer()) return where + ": create_zone: bad duration_rounds";
        rounds = act["duration_rounds"].get<int>();
    } else {
        const Json& c = act["concentration"];
        if (!c.is_object()) return where + ": create_zone: concentration must be an object";
        for (auto it = c.begin(); it != c.end(); ++it)
            if (it.key() != "max_rounds") return where + ": create_zone: unknown concentration key '" + it.key() + "'";
        if (!c.contains("max_rounds") || !c["max_rounds"].is_number_integer())
            return where + ": create_zone: bad concentration max_rounds";
        rounds = c["max_rounds"].get<int>();
        concentrating = true;
    }
    if (rounds < 1 || rounds > 65535) return where + ": create_zone: duration must be 1..65535 rounds";
    const auto zn = act.find("zone");
    if (zn == act.end() || !zn->is_object()) return where + ": create_zone: missing zone";
    for (auto it = zn->begin(); it != zn->end(); ++it) {
        const std::string k = it.key();
        if (k != "shape" && k != "size_ft" && k != "anchor" && k != "flags" && k != "footprint_fixed")
            return where + ": create_zone: unknown zone key '" + k + "'";
    }
    static const std::map<std::string, rules5e::AreaShape> kShape{
        {"sphere", rules5e::AreaShape::Sphere}, {"cylinder", rules5e::AreaShape::Cylinder},
        {"cube", rules5e::AreaShape::Cube}, {"line", rules5e::AreaShape::Line}};
    const auto sh = kShape.find(zn->value("shape", ""));
    if (sh == kShape.end() || sh->second == rules5e::AreaShape::Line)
        return where + ": create_zone: shape must be sphere, cylinder or cube";
    if (!(*zn).contains("size_ft") || !(*zn)["size_ft"].is_number_integer())
        return where + ": create_zone: bad size_ft";
    const int size = (*zn)["size_ft"].get<int>();
    if (size < 5 || size > 65530 || size % 5 != 0) return where + ": create_zone: size_ft must be 5..65530, a multiple of 5";
    const std::string anchor = zn->value("anchor", "");
    if (anchor != "point" && anchor != "self") return where + ": create_zone: anchor must be point or self";
    bool footprint = false;
    if (zn->contains("footprint_fixed")) {
        if (!(*zn)["footprint_fixed"].is_boolean()) return where + ": create_zone: footprint_fixed must be a boolean";
        footprint = (*zn)["footprint_fixed"].get<bool>();
    }
    if (footprint && (anchor != "point" || (sh->second != rules5e::AreaShape::Sphere && sh->second != rules5e::AreaShape::Cylinder)))
        return where + ": create_zone: footprint_fixed needs a point sphere or cylinder";
    static const std::map<std::string, uint8_t> kFlag{
        {"difficult", rules5e::kZoneDifficult}, {"light_obscured", rules5e::kZoneLightObscured},
        {"heavy_obscured", rules5e::kZoneHeavyObscured}, {"magical_darkness", rules5e::kZoneMagicalDarkness},
        {"silence", rules5e::kZoneSilence}, {"halve_speed", rules5e::kZoneHalveSpeed}, {"opaque", rules5e::kZoneOpaque}};
    const auto fl = zn->find("flags");
    if (fl == zn->end() || !fl->is_array() || fl->empty()) return where + ": create_zone: flags must be a non-empty array";
    uint8_t flags = 0;
    for (const Json& x : *fl) {
        if (!x.is_string()) return where + ": create_zone: bad flag";
        const auto bit = kFlag.find(x.get<std::string>());
        if (bit == kFlag.end()) return where + ": create_zone: unknown flag";
        if (flags & bit->second) return where + ": create_zone: duplicate flag";
        flags = uint8_t(flags | bit->second);
    }
    if ((flags & rules5e::kZoneLightObscured) && (flags & rules5e::kZoneHeavyObscured))
        return where + ": create_zone: flags light_obscured and heavy_obscured are exclusive";
    auto flag_bool = [&](const char* key, bool& out) -> std::optional<std::string> {
        if (!act.contains(key)) return std::nullopt;
        if (!act[key].is_boolean()) return where + ": create_zone: " + key + " must be a boolean";
        out = act[key].get<bool>();
        return std::nullopt;
    };
    bool needs_water = false, bonus_dash = false;
    if (auto e = flag_bool("requires_water", needs_water)) return e;
    if (auto e = flag_bool("then_bonus_dash", bonus_dash)) return e;
    if (!act.contains("usage") || !act["usage"].is_object()) return where + ": create_zone: missing usage";
    d = rules5e::SpellDef{};
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.kind = rules5e::SpellEffectKind::Zone;
    d.is_spell = false;
    d.magical = false;
    d.components = 0;
    d.targets = 1;
    d.range_ft = 0;
    d.zone.shape = sh->second;
    d.zone.size_ft = uint16_t(size);
    d.zone.anchor = anchor == "self" ? rules5e::ZoneAnchor::Creature : rules5e::ZoneAnchor::Point;
    d.zone.flags = flags;
    d.zone.footprint_fixed = footprint;
    d.concentration = concentrating;
    d.expiry = uint8_t(rules5e::Expiry::Rounds);
    d.duration_rounds = uint16_t(rounds);
    d.requires_water = needs_water;
    d.then_bonus_dash = bonus_dash;
    bool unsupported = false;
    if (auto e = compile_action_usage(where, act, doc, d, sa, unsupported)) return e;
    if (unsupported) return where + ": create_zone: pool usage is not supported";
    if (d.usage_kind == 0 && act.contains("usage") && act["usage"].value("kind", "") != "at_will")
        return where + ": create_zone: bad usage";
    sa.id = aid;
    sa.spell_id = d.id;
    sa.range_ft = 0;
    sa.create_zone = true;
    return std::nullopt;
}

// B8 Deadly Leap (CONTENT_CONVENTIONS §38). Its own action. Not a multiattack rider.
// {kind: deadly_leap, jump_ft, save: {ability, dc}, save_alt, damage: [two], push_ft}.
// One save, the higher of the two abilities (tie: save.ability). Fail: both damages and prone.
// Success: half of each, then a push of push_ft. A push that cannot move knocks prone. The jump gate is jump_ft.
std::optional<std::string> compile_deadly_leap(const std::string& arch, const Json& act, uint32_t declared,
                                               const std::string& schema_type, rules5e::SpellDef& d,
                                               Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": deadly_leap '" + aid + "'";
    if (schema_type != "monster" || (declared != 0 && declared < 5))
        return where + ": deadly_leap needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description" && k != "jump_ft" && k != "save" &&
            k != "save_alt" && k != "damage" && k != "push_ft")
            return where + ": deadly_leap: unknown key '" + k + "'";
    }
    const int jump = act.contains("jump_ft") && act["jump_ft"].is_number_integer() ? act["jump_ft"].get<int>() : 0;
    if (jump < 5 || jump > 60 || jump % 5 != 0) return where + ": deadly_leap: jump_ft must be 5..60, a multiple of 5";
    const auto sv = act.find("save");
    if (sv == act.end() || !sv->is_object()) return where + ": deadly_leap: missing save";
    auto ab = ability_of(sv->value("ability", ""));
    const int dc = geti(*sv, "dc");
    if (!ab || dc < 1 || dc > 30) return where + ": deadly_leap: bad save";
    auto alt = ability_of(act.value("save_alt", ""));
    if (!alt || *alt == *ab) return where + ": deadly_leap: save_alt must be a different ability";
    const auto dm = act.find("damage");
    if (dm == act.end() || !dm->is_array() || dm->size() != 2) return where + ": deadly_leap: damage needs two components";
    if (!(*dm)[0].is_object() || !(*dm)[1].is_object()) return where + ": deadly_leap: bad damage";
    auto d0 = parse_dice((*dm)[0].value("dice", ""));
    auto t0 = damage_type((*dm)[0].value("type", ""));
    auto d1 = parse_dice((*dm)[1].value("dice", ""));
    auto t1 = damage_type((*dm)[1].value("type", ""));
    if (!d0 || !t0 || !d1 || !t1) return where + ": deadly_leap: bad damage";
    const int push = act.contains("push_ft") && act["push_ft"].is_number_integer() ? act["push_ft"].get<int>() : 0;
    if (push < 5 || push > 30 || push % 5 != 0) return where + ": deadly_leap: push_ft must be 5..30, a multiple of 5";
    d = rules5e::SpellDef{};
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.kind = rules5e::SpellEffectKind::Save;
    d.is_spell = false;
    d.magical = false;
    d.targets = 8;   // the existing multi-target save cap. The caller names the creatures in the space.
    d.range_ft = 0;
    d.save_ability = *ab;
    d.has_save_choice = true;
    d.save_alt = *alt;
    d.fixed_dc = int8_t(dc);
    d.dice = *d0;
    d.damage_type = *t0;
    d.on_save = rules5e::OnSave::Half;
    d.has_also_damage = true;
    d.also_dice = *d1;
    d.also_damage_type = *t1;
    d.applies_condition = true;
    d.condition = rules5e::Condition::Prone;
    d.condition_untracked = true;
    d.requires_jumped_ft = uint16_t(jump);
    d.leap_push_ft = uint16_t(push);
    sa = {};
    sa.id = aid;
    sa.spell_id = d.id;
    sa.leap = true;
    return std::nullopt;
}

// B10 Whirlwind (CONTENT_CONVENTIONS §40). Its own action. Not a multiattack rider.
// {kind: whirlwind, save: {ability, dc}, damage: {dice, type}, fling_ft, impact: {dice, per_ft, type},
//  impact_save: {ability, dc}, usage: {kind: recharge, min}}.
// Each named creature in the user's space saves. Fail: the damage, prone, and a fling of up to fling_ft.
// Success: half that damage (integer division), no fling, no prone. The Dexterity impact save is not half. Recharge is the sentence.
std::optional<std::string> compile_whirlwind(const std::string& arch, const Json& act, uint32_t declared,
                                             const std::string& schema_type, const Json& doc, rules5e::SpellDef& d,
                                             Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": whirlwind '" + aid + "'";
    if (schema_type != "monster" || (declared != 0 && declared < 5))
        return where + ": whirlwind needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description" && k != "save" && k != "damage" &&
            k != "fling_ft" && k != "impact" && k != "impact_save" && k != "usage")
            return where + ": whirlwind: unknown key '" + k + "'";
    }
    const auto sv = act.find("save");
    if (sv == act.end() || !sv->is_object()) return where + ": whirlwind: missing save";
    auto ab = ability_of(sv->value("ability", ""));
    const int dc = geti(*sv, "dc");
    if (!ab || dc < 1 || dc > 30) return where + ": whirlwind: bad save";
    const auto dm = act.find("damage");
    if (dm == act.end() || !dm->is_array() || dm->size() != 1 || !(*dm)[0].is_object())
        return where + ": whirlwind: damage needs one component";
    auto dice = action_damage_dice((*dm)[0], true);
    auto ty = damage_type((*dm)[0].value("type", ""));
    if (!dice || !ty) return where + ": whirlwind: bad damage";
    const int fling = act.contains("fling_ft") && act["fling_ft"].is_number_integer() ? act["fling_ft"].get<int>() : 0;
    if (fling < 5 || fling > 60 || fling % 5 != 0) return where + ": whirlwind: fling_ft must be 5..60, a multiple of 5";
    const auto im = act.find("impact");
    if (im == act.end() || !im->is_object()) return where + ": whirlwind: missing impact";
    for (auto it = im->begin(); it != im->end(); ++it) {
        const std::string k = it.key();
        if (k != "dice" && k != "flat" && k != "per_ft" && k != "type")
            return where + ": whirlwind: unknown impact key '" + k + "'";
    }
    auto idice = action_damage_dice(*im, true);
    auto ity = damage_type(im->value("type", ""));
    const int per = im->contains("per_ft") && (*im)["per_ft"].is_number_integer() ? (*im)["per_ft"].get<int>() : 0;
    if (!idice || !ity || per < 5 || per > 30 || per % 5 != 0)
        return where + ": whirlwind: bad impact";
    const auto isv = act.find("impact_save");
    if (isv == act.end() || !isv->is_object()) return where + ": whirlwind: missing impact_save";
    auto iab = ability_of(isv->value("ability", ""));
    const int idc = geti(*isv, "dc");
    if (!iab || idc < 1 || idc > 30) return where + ": whirlwind: bad impact_save";
    d = rules5e::SpellDef{};
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.kind = rules5e::SpellEffectKind::Save;
    d.is_spell = false;
    d.magical = false;
    d.targets = 8;   // the existing multi-target save cap. The caller names the creatures in the space.
    d.range_ft = 0;
    d.save_ability = *ab;
    d.fixed_dc = int8_t(dc);
    d.dice = *dice;
    d.damage_type = *ty;
    d.on_save = rules5e::OnSave::Half;   // "If the saving throw is successful, the target takes half the bludgeoning damage"
    d.applies_condition = true;
    d.condition = rules5e::Condition::Prone;
    d.condition_untracked = true;
    d.whirl_ft = uint16_t(fling);
    d.impact_per_ft = uint8_t(per);
    d.impact_die = *idice;
    d.impact_type = *ity;
    d.impact_save = *iab;
    d.impact_dc = int8_t(idc);
    sa = {};
    sa.id = aid;
    sa.spell_id = d.id;
    sa.whirl = true;
    bool unsupported = false;
    if (!act.contains("usage")) return where + ": whirlwind: recharge is the sentence";
    if (auto e = compile_action_usage(where, act, doc, d, sa, unsupported)) return e;
    if (unsupported) return where + ": whirlwind: pool usage is not supported";
    if (d.usage_kind != 1) return where + ": whirlwind: recharge is the sentence";
    sa.whirl = true;
    return std::nullopt;
}

// B11 Whelm (CONTENT_CONVENTIONS §41). Its own action. Not a multiattack rider.
// {kind: whelm, save: {ability, dc}, damage: [{dice|flat, type}], grapple: {escape_dc, max_size},
//  crush: {dice|flat, type}, usage: {kind: recharge, min}}.
// Each named creature in the user's space saves. Fail: the damage, and (Large or smaller, while the cap
// has room) a restraining grapple. Success: no damage, pushed out of the space. on_save is None.
// dnd5eapi success_type is none. Recharge is the sentence.
std::optional<std::string> compile_whelm(const std::string& arch, const Json& act, uint32_t declared,
                                         const std::string& schema_type, const Json& doc, rules5e::SpellDef& d,
                                         Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": whelm '" + aid + "'";
    if (schema_type != "monster" || (declared != 0 && declared < 5))
        return where + ": whelm needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description" && k != "save" && k != "damage" &&
            k != "grapple" && k != "crush" && k != "usage")
            return where + ": whelm: unknown key '" + k + "'";
    }
    const auto sv = act.find("save");
    if (sv == act.end() || !sv->is_object()) return where + ": whelm: missing save";
    auto ab = ability_of(sv->value("ability", ""));
    const int dc = geti(*sv, "dc");
    if (!ab || dc < 1 || dc > 30) return where + ": whelm: bad save";
    const auto dm = act.find("damage");
    if (dm == act.end() || !dm->is_array() || dm->size() != 1 || !(*dm)[0].is_object())
        return where + ": whelm: damage needs one component";
    auto dice = action_damage_dice((*dm)[0], true);
    auto ty = damage_type((*dm)[0].value("type", ""));
    if (!dice || !ty) return where + ": whelm: bad damage";
    const auto gr = act.find("grapple");
    if (gr == act.end() || !gr->is_object()) return where + ": whelm: missing grapple";
    for (auto it = gr->begin(); it != gr->end(); ++it) {
        const std::string k = it.key();
        if (k != "escape_dc" && k != "max_size") return where + ": whelm: unknown grapple key '" + k + "'";
    }
    const int edc = gr->contains("escape_dc") && (*gr)["escape_dc"].is_number_integer() ? (*gr)["escape_dc"].get<int>() : 0;
    static const char* kSizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
    int msz = -1;
    if (auto ms = gr->find("max_size"); ms != gr->end() && ms->is_string())
        for (int i = 0; i < 6; ++i) if (ms->get<std::string>() == kSizes[i]) msz = i;
    if (edc < 1 || edc > 30 || msz < 0) return where + ": whelm: bad grapple";
    const auto cr = act.find("crush");
    if (cr == act.end() || !cr->is_object()) return where + ": whelm: missing crush";
    for (auto it = cr->begin(); it != cr->end(); ++it) {
        const std::string k = it.key();
        if (k != "dice" && k != "flat" && k != "type") return where + ": whelm: unknown crush key '" + k + "'";
    }
    auto cdice = action_damage_dice(*cr, true);
    auto cty = damage_type(cr->value("type", ""));
    if (!cdice || !cty) return where + ": whelm: bad crush";
    d = rules5e::SpellDef{};
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.kind = rules5e::SpellEffectKind::Save;
    d.is_spell = false;
    d.magical = false;
    d.targets = 8;
    d.range_ft = 0;
    d.save_ability = *ab;
    d.fixed_dc = int8_t(dc);
    d.dice = *dice;
    d.damage_type = *ty;
    d.on_save = rules5e::OnSave::None;   // success_type none: pushed out, not half the bludgeoning damage
    d.whelm = true;
    d.whelm_escape_dc = int16_t(edc);
    d.whelm_max_size = int8_t(msz);
    d.whelm_crush = *cdice;
    d.whelm_crush_type = *cty;
    sa = {};
    sa.id = aid;
    sa.spell_id = d.id;
    sa.whelm = true;
    bool unsupported = false;
    if (!act.contains("usage")) return where + ": whelm: recharge is the sentence";
    if (auto e = compile_action_usage(where, act, doc, d, sa, unsupported)) return e;
    if (unsupported) return where + ": whelm: pool usage is not supported";
    if (d.usage_kind != 1) return where + ": whelm: recharge is the sentence";
    sa.whelm = true;
    return std::nullopt;
}

// B5 Reel: monster@5 action {kind: "pull", feet, targets?, target_requires_any: ["grappled_by_self"]}.
// "The roper pulls each creature grappled by it up to 25 feet straight toward it." A synthetic ForcedMove SpellDef
// (mode pull, up_to). The caller names the creatures (1..8). Each must be grappled by the user; one that is not refuses
// the cast before the action is spent. The engine does not add a grappled creature the caller left out (the same gate
// as Tentacle Slam). Omitting forced_feet pulls the full distance; a multiple of 5 up to feet pulls that far (0xB4
// only when set). No save, no damage, no second range: spell_in_reach skips this kind. Not a free_rider. A free_rider
// runs after every attack in the option, and Reel in a Multiattack sits between the tendril attacks and the bite.
std::optional<std::string> compile_pull_action(const std::string& arch, const Json& act, uint32_t declared,
                                               const std::string& schema_type, rules5e::SpellDef& d,
                                               Archetype::SaveAction& sa) {
    const std::string aid = act.value("id", "");
    const std::string where = arch + ": pull '" + aid + "'";
    if (schema_type != "monster" || (declared != 0 && declared < 5))
        return where + ": pull needs a monster@5 file";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    for (auto it = act.begin(); it != act.end(); ++it)
        if (it.key() != "id" && it.key() != "name" && it.key() != "kind" && it.key() != "description" &&
            it.key() != "feet" && it.key() != "targets" && it.key() != "target_requires_any")
            return where + ": pull: unknown key '" + it.key() + "'";
    const int ft = act.contains("feet") && act["feet"].is_number_integer() ? act["feet"].get<int>() : 0;
    if (ft < 5 || ft > 60 || ft % 5 != 0) return where + ": pull: feet must be 5..60, a multiple of 5";
    const auto tg = act.find("target_requires_any");
    if (tg == act.end() || !tg->is_array() || tg->size() != 1 || !(*tg)[0].is_string() ||
        (*tg)[0].get<std::string>() != "grappled_by_self")
        return where + ": pull: target_requires_any is grappled_by_self only";
    int n = 1;
    if (act.contains("targets")) {
        if (!act["targets"].is_number_integer()) return where + ": pull: targets must be an integer 1..8";
        n = act["targets"].get<int>();
        if (n < 1 || n > 8) return where + ": pull: targets must be an integer 1..8";
    }
    d = rules5e::SpellDef{};
    d.content_id = arch + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.is_spell = false;
    d.magical = false;
    d.targets = uint8_t(n);
    d.kind = rules5e::SpellEffectKind::ForcedMove;
    d.forced.mode = 2;
    d.forced.feet = uint16_t(ft);
    d.forced.up_to = true;
    d.target_requires_any = rules5e::kTargetGateGrappledBySelf;
    d.range_ft = 0;
    sa = {};
    sa.id = aid;
    sa.spell_id = d.id;
    return std::nullopt;
}

// EC deferred monsters (giant spider Web): a monster@4 / character@4 `attack_effect` action, an attack roll that only applies
// conditions: { id, attack: "ranged" | "melee", to_hit, range_ft, apply: [{ condition, escape: { ability: "str", dc } }],
// usage }. Compiles to a synthetic SpellAttack SpellDef (is_spell false, not magical, fixed_attack, no damage) whose
// ApplyCondition riders resolve on a hit; `escape` = rules5e escape_dc (an action, a Strength check: special 4). Every apply[]
// entry needs `escape` (no other duration yet). New content keys (T&C schema pending).
// 7.2w grab and contain: an apply[] entry's optional `contain` {kind engulf | swallow, damage {dice, type}} and `max_size`
// (tiny .. gargantuan: the condition skips a larger target). Filled into the effect-shaped fields of `T` (SpellDef or SpellEffect).
std::optional<int8_t> named_size(const Json& v) {
    static const char* kSizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
    if (!v.is_string()) return std::nullopt;
    const std::string s = v.get<std::string>();
    for (int i = 0; i < 6; ++i) if (s == kSizes[i]) return int8_t(i);
    return std::nullopt;
}

template <class T>
std::optional<std::string> read_contain(const Json& x, const std::string& where, T& e) {
    if (auto ms = x.find("max_size"); ms != x.end()) {
        static const char* kSizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
        int k = -1;
        for (int i = 0; i < 6; ++i) if (ms->is_string() && ms->get<std::string>() == kSizes[i]) k = i;
        if (k < 0) return where + ": bad max_size in apply[]";
        e.condition_max_size = int8_t(k);
    }
    if (auto ct = x.find("contain"); ct != x.end()) {
        if (!ct->is_object()) return where + ": bad contain";
        const std::string k = ct->value("kind", "");
        if (k != "engulf" && k != "swallow") return where + ": contain kind must be engulf or swallow";
        e.contain = k == "engulf" ? 1 : 2;
        const auto dm = ct->find("damage");
        if (dm == ct->end() || !dm->is_object()) return where + ": contain needs damage {dice, type}";
        auto dice = parse_dice(dm->value("dice", ""));
        auto ty = damage_type(dm->value("type", ""));
        if (!dice || !ty) return where + ": bad contain damage";
        e.contain_dice = *dice; e.contain_damage_type = *ty;
        if (auto rg = ct->find("regurgitate"); rg != ct->end()) {   // behir / purple worm: {dc, damage (default 30)}
            if (k != "swallow" || !rg->is_object()) return where + ": regurgitate is a swallow option {dc, damage}";
            const int dc = geti(*rg, "dc"), dm2 = geti(*rg, "damage", 30);
            if (dc < 1 || dc > 30 || dm2 < 1 || dm2 > 255) return where + ": bad regurgitate (dc 1..30, damage 1..255)";
            e.regurgitate_dc = int8_t(dc); e.regurgitate_damage = uint8_t(dm2);
        }
    }
    if (auto ef = x.find("excludes_formless"); ef != x.end()) {   // the Net: no effect on a formless creature
        if (!ef->is_boolean()) return where + ": bad excludes_formless";
        e.excludes_formless = ef->get<bool>();
    }
    return std::nullopt;
}

std::optional<std::string> compile_attack_effect(const std::string& arch_id, const Json& act, rules5e::SpellDef& d,
                                                 Archetype::SaveAction& sa, const Json& doc, bool& unsupported) {
    const std::string aid = act.value("id", "");
    const std::string where = arch_id + ": attack_effect '" + aid + "'";
    if (aid.empty() || aid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
    d = rules5e::SpellDef{};
    d.content_id = arch_id + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.kind = rules5e::SpellEffectKind::SpellAttack;
    d.is_spell = false;
    d.magical = false;
    d.targets = 1;
    const std::string mode = act.value("attack", "ranged");
    if (mode != "ranged" && mode != "melee") return where + ": bad attack";
    d.melee = mode == "melee";
    const int hit = geti(act, "to_hit", -100);
    if (hit < -20 || hit > 30 || hit == 0) return where + ": bad to_hit (non-zero, -20..30)";
    d.fixed_attack = int8_t(hit);
    const int range = geti(act, "range_ft", 5);
    if (range < 5 || range > 65535) return where + ": bad range_ft";
    d.range_ft = uint16_t(range);
    // EC spider follow-up: long range (ranged only): legal out to long_range_ft, at disadvantage beyond range_ft
    if (act.contains("long_range_ft")) {
        const int lr = geti(act, "long_range_ft");
        if (d.melee || lr <= range || lr > 65535) return where + ": bad long_range_ft (ranged, > range_ft)";
        d.long_range_ft = uint16_t(lr);
    }
    sa = {};
    sa.id = aid;
    sa.spell_id = d.id;
    sa.range_ft = d.range_ft;
    const auto ap = act.find("apply");
    if (ap == act.end() || !ap->is_array() || ap->empty()) return where + ": needs apply[]";
    for (const Json& x : *ap) {
        auto cond = condition_of(x.is_object() ? x.value("condition", "") : "");
        if (!cond) return where + ": bad condition in apply[]";
        const auto es = x.find("escape");
        const bool swallow = x.contains("contain") && x["contain"].is_object() && x["contain"].value("kind", "") == "swallow";
        if (rules5e::SpellEffect probe; x.contains("contain") || x.contains("max_size"))   // 7.2w: bad keys are errors first
            if (auto m = read_contain(x, where, probe)) return m;
        if ((es == x.end() || !es->is_object()) && !swallow) { unsupported = true; return std::nullopt; }
        int dc = 0;
        if (es != x.end()) {
            if (!es->is_object() || es->value("ability", "") != "str") return where + ": escape ability must be str";
            dc = geti(*es, "dc");
            if (dc < 1 || dc > 30) return where + ": bad escape dc";
        }
        rules5e::SpellEffect e;
        if (auto m = read_contain(x, where, e)) return m;   // 7.2w: Swallow (no escape: freed when the swallower dies), Net max_size
        e.kind = rules5e::SpellEffectKind::ApplyCondition;
        e.applies_condition = true;
        e.condition = *cond;
        e.affected_only = true;   // only a creature the attack hit
        e.escape_dc = int8_t(dc);
        // EC spider follow-up: object {ac, hp, vulnerable[], immune[]}: the restraint is a destructible object (special 6)
        if (const auto ob = x.find("object"); ob != x.end()) {
            if (!ob->is_object()) return where + ": bad object";
            const int oac = geti(*ob, "ac"), ohp = geti(*ob, "hp");
            if (oac < 1 || oac > 30 || ohp < 1 || ohp > 1000) return where + ": bad object ac / hp";
            e.object_ac = int8_t(oac);
            e.object_hp = int16_t(ohp);
            for (const char* key : {"vulnerable", "immune"}) {
                uint32_t& m = key[0] == 'v' ? e.object_vulnerable : e.object_immune;
                if (auto ls = ob->find(key); ls != ob->end()) {
                    if (!ls->is_array()) return where + ": bad object " + key;
                    for (const Json& n : *ls) {
                        auto ty = damage_type(n.is_string() ? n.get<std::string>() : "");
                        if (!ty) return where + ": bad damage type in object " + key;
                        m |= 1u << unsigned(*ty);
                    }
                }
            }
        }
        d.extra_effects.push_back(e);
    }
    return compile_action_usage(where, act, doc, d, sa, unsupported);
}

std::optional<std::string> compile_save_action(const std::string& arch_id, const Json& act, rules5e::SpellDef& d,
                                               Archetype::SaveAction& sa, const Json& doc, bool& unsupported,
                                               bool untimed_ok, const char* kind_label, bool untimed_prone_ok,
                                               uint32_t declared) {
    const std::string aid = act.value("id", "");
    const std::string where = arch_id + ": " + kind_label + " '" + aid + "'";
    // Pack load migrates monster@5 to the current schema (monster@6) before this runs. The keys were introduced at
    // monster@5; the error text keeps that wording. A direct lib.add of a monster@5 file still matches.
    auto monster_since_5 = [&] {
        const auto ref = assets::parse_schema_ref(doc.value("$schema", ""));
        return ref && ref->type == "monster" && ref->version >= 5;
    };
    if (aid.empty() || aid.find('#') != std::string::npos || arch_id.find('#') != std::string::npos)
        return where + ": id must be non-empty and contain no '#'";
    d = rules5e::SpellDef{};
    d.content_id = arch_id + "#" + aid;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.casting_time = rules5e::CastingTime::Action;
    d.kind = rules5e::SpellEffectKind::Save;
    d.is_spell = false;   // not a spell: no SpellCast window, no components, not Counterspellable
    d.magical = act.value("magical", false);
    d.targets = 1;
    sa = {};
    sa.id = aid;
    sa.spell_id = d.id;
    const auto sv = act.find("save");
    if (sv == act.end() || !sv->is_object()) return where + ": missing save";
    auto ab = ability_of(sv->value("ability", ""));
    const int dc = geti(*sv, "dc");
    if (!ab || dc < 1 || dc > 30) return where + ": bad save";
    d.save_ability = *ab;
    d.fixed_dc = int8_t(dc);
    // Area template (validated and kept for the area row; UI hint until then) and origin / range.
    const bool has_area = act.contains("area") && act["area"].is_object();
    const std::string origin = act.value("origin", "self");
    if (origin != "self" && origin != "point") return where + ": bad origin";
    if (has_area) {
        const Json& ar = act["area"];
        const std::string shape = ar.value("shape", "");
        d.area = shape == "cone" ? rules5e::AreaShape::Cone : shape == "cube" ? rules5e::AreaShape::Cube
               : shape == "cylinder" ? rules5e::AreaShape::Cylinder : shape == "line" ? rules5e::AreaShape::Line
               : shape == "sphere" ? rules5e::AreaShape::Sphere : rules5e::AreaShape::None;
        if (d.area == rules5e::AreaShape::None) return where + ": bad area shape";
        const int size = geti(ar, "size_ft"), width = geti(ar, "width_ft"), height = geti(ar, "height_ft");
        if (size < 5 || size > 65535 || width < 0 || width > 65535 || height < 0 || height > 65535) return where + ": bad area size";
        d.area_size_ft = uint16_t(size);
        d.area_width_ft = uint16_t(width);
        d.area_height_ft = uint16_t(height);
        sa.area = true;
    }
    const int range = geti(act, "range_ft", origin == "self" && has_area ? 0 : 5);
    if (range < 0 || range > 65535 || (origin == "point" && range < 5)) return where + ": bad range_ft";
    d.range_ft = uint16_t(origin == "self" && has_area ? 0 : range);
    sa.range_ft = d.range_ft;
    // Damage (one component; the save is rolled once per target) and applied conditions.
    if (auto dm = act.find("damage"); dm != act.end() && dm->is_array() && !dm->empty()) {
        const auto on_save = act.value("on_success", "") == "half" ? rules5e::OnSave::Half : rules5e::OnSave::None;
        for (std::size_t i = 0; i < dm->size(); ++i) {
            auto dice = parse_dice((*dm)[i].value("dice", ""));
            auto type = damage_type((*dm)[i].value("type", ""));
            if (!dice || !type) return where + ": bad damage";
            if (i == 0) {
                d.dice = *dice;
                d.damage_type = *type;
                d.on_save = on_save;
            } else {   // further damage components: further Save effects over the same targets, on_save copied
                rules5e::SpellEffect e;
                e.kind = rules5e::SpellEffectKind::Save;
                e.dice = *dice;
                e.damage_type = *type;
                e.save_ability = d.save_ability;
                e.on_save = on_save;
                d.extra_effects.push_back(e);
            }
        }
    }
    // EC spider follow-up: zero_hp {condition, while, duration {kind rounds, n}}: when the (first) damage drops the target to
    // 0 HP it is stable and gains `condition` for n rounds (600 = 1 hour) and `while` for as long as that lasts.
    if (auto zh = act.find("zero_hp"); zh != act.end()) {
        if (!zh->is_object() || (d.dice.count == 0 && d.dice.bonus == 0)) return where + ": zero_hp needs damage";
        auto c1 = condition_of(zh->value("condition", "")), c2 = condition_of(zh->value("while", ""));
        if (!c1 || !c2 || *c1 == *c2) return where + ": bad zero_hp condition / while";
        const auto du = zh->find("duration");
        const int n = du != zh->end() && du->is_object() && du->value("kind", "") == "rounds" ? geti(*du, "n") : 0;
        if (n < 1 || n > 65535) return where + ": bad zero_hp duration (rounds 1..65535)";
        d.zero_hp_rounds = uint16_t(n);
        d.zero_hp_condition = *c1;
        d.zero_hp_while = *c2;
    }
    if (auto ap = act.find("apply"); ap != act.end() && ap->is_array()) {
        auto repeat_of = [](const std::string& r) {
            return r == "start_of_turn" ? rules5e::RepeatSave::StartOfTurn : r == "end_of_turn" ? rules5e::RepeatSave::EndOfTurn
                 : r == "on_damage" ? rules5e::RepeatSave::OnDamage : rules5e::RepeatSave::None;
        };
        bool first = true;
        for (const Json& x : *ap) {
            auto cond = condition_of(x.is_object() ? x.value("condition", "") : "");
            if (!cond) return where + ": bad condition in apply[]";
            // Durations (rules5e timed effects, #76): rounds n -> expiry Rounds + duration_rounds; until_end_of_target_next_turn
            // -> expiry EndOfTargetNextTurn; until_save -> a repeat save (end_of_turn unless one is named), no expiry. A
            // repeat_save may accompany a timed duration. No duration and no repeat save lasts until the combat ends,
            // which the engine does not model for conditions yet: listed, not compiled. Exception (`untimed_ok`, save_condition
            // riders): a condition that ends by its own rules (kEndsByOwnRules: prone) is applied untracked, with no timer.
            const std::string rs = x.value("repeat_save", "");
            const bool has_dur = x.contains("duration");
            // untimed_prone_ok (C-D D5): a top-level save_effect or a legendary save_effect body may apply prone
            // with no duration. untimed_ok stays false there; it also marks a save_condition rider.
            const bool untracked = ((untimed_ok || untimed_prone_ok) && !has_dur && rs.empty() && ends_by_own_rules(*cond)) ||
                                   (has_dur && x["duration"].is_object() && x["duration"].value("kind", "") == "until_cured");
            // 7.2w: an escape {ability str, dc} (Engulf) lasts until the creature escapes: no duration needed
            int esc = 0;
            if (auto es = x.find("escape"); es != x.end()) {
                if (!es->is_object() || es->value("ability", "") != "str") return where + ": escape ability must be str";
                esc = geti(*es, "dc");
                if (esc < 1 || esc > 30) return where + ": bad escape dc";
            }
            if (has_dur && !x["duration"].is_object()) return where + ": bad duration in apply[]";
            const Json dur = has_dur ? x["duration"] : Json::object();
            const std::string dk = dur.is_object() && dur.contains("kind") && dur["kind"].is_string() ? dur["kind"].get<std::string>() : "";
            uint8_t expiry = 0;
            uint16_t rounds = 0;
            const bool until_cured = dk == "until_cured";
            if (until_cured) {
                if (!cured_only_ok(*cond))
                    return where + ": until_cured needs blinded, deafened, paralyzed or poisoned (a condition Lesser Restoration ends)";
                if (!rs.empty()) return where + ": until_cured takes no repeat_save";
                if (esc > 0) return where + ": until_cured takes no escape";
            }
            if (until_cured) {
                // no expiry, no repeat save: untracked below
            } else if (dk == "rounds") {
                const int n = geti(dur, "n");
                if (n < 1 || n > 65535) return where + ": bad duration rounds";
                expiry = uint8_t(rules5e::Expiry::Rounds);
                rounds = uint16_t(n);
            } else if (dk == "until_end_of_target_next_turn") {
                expiry = uint8_t(rules5e::Expiry::EndOfTargetNextTurn);
            } else if (dk == "until_end_of_caster_next_turn") {   // common@2 modifier_duration; rules5e Expiry since #183
                expiry = uint8_t(rules5e::Expiry::EndOfCasterNextTurn);
            } else if (dk == "until_start_of_target_turn") {      // likewise (ends as the target's next turn starts)
                expiry = uint8_t(rules5e::Expiry::StartOfTargetNextTurn);
            } else if (dk != "until_save" && (has_dur || rs.empty()) && !untracked && !(esc > 0 && !has_dur)) {
                unsupported = true;   // an unknown duration kind (or none at all, without a repeat save)
                return std::nullopt;
            }
            const rules5e::RepeatSave rep = !rs.empty() ? repeat_of(rs)
                                          : dk == "until_save" ? rules5e::RepeatSave::EndOfTurn : rules5e::RepeatSave::None;
            if (first) {   // the first condition rides the primary Save effect
                d.applies_condition = true;
                d.condition = *cond;
                d.repeat_save = rep;
                d.expiry = expiry;
                d.duration_rounds = rounds;
                d.condition_untracked = untracked;
                d.escape_dc = int8_t(esc);
                // Druid/Gladiator size gate: a save_condition rider (untimed_ok) may name max_size without contain (SRD
                // Gladiator Shield Bash: "If the target is a Medium or smaller creature, it must succeed on a DC 15 Strength
                // saving throw or be knocked prone"): a larger target makes no save and gets no condition; the hit's damage stands.
                if (!untimed_ok && x.contains("max_size") && !x.contains("contain"))
                    return where + ": max_size on a " + std::string(kind_label) + " needs contain (only a containing condition skips a larger target)";
                if (auto m = read_contain(x, where, d)) return m;
                if (x.contains("while")) {   // B3b: paralyzed while poisoned, on the primary entry only
                    if (!monster_since_5()) return where + ": while on apply needs a monster@5 file";
                    if (has_area) return where + ": while takes no area";
                    if (untracked) return where + ": while needs a tracked primary condition";
                    auto wcond = condition_of(x.value("while", ""));
                    if (!wcond || *wcond == *cond) return where + ": while must be a different condition from the primary";
                    d.has_while = true;
                    d.while_condition = *wcond;
                }
                first = false;
            } else {       // further conditions: ApplyCondition on the creatures that failed the save
                rules5e::SpellEffect e;
                e.kind = rules5e::SpellEffectKind::ApplyCondition;
                e.applies_condition = true;
                e.condition = *cond;
                e.repeat_save = rep;
                e.expiry = expiry;
                e.duration_rounds = rounds;
                e.condition_untracked = untracked;
                e.affected_only = true;
                e.escape_dc = int8_t(esc);
                if (x.contains("while")) return where + ": while goes on the first apply[] entry";
                if (x.contains("max_size") && !x.contains("contain"))   // the size gate is the whole save's: first entry only
                    return where + (untimed_ok ? std::string(": max_size on a save_condition rider goes on the first apply[] entry")
                                               : ": max_size on a " + std::string(kind_label) + " needs contain (only a containing condition skips a larger target)");
                if (auto m = read_contain(x, where, e)) return m;
                d.extra_effects.push_back(e);
            }
        }
    }
    // B6 (otyugh / death dog bite): disease on a save_condition on_hit. One failed Constitution save applies until_cured
    // poisoned and schedules the same save every 24 hours. A failed repeat reduces hit point maximum by hp_max. A success
    // cures that disease. Not mummy rot (no repeat save, not cured on a success) and not Life Drain.
    if (auto dz = act.find("disease"); dz != act.end()) {
        if (!untimed_ok) return where + ": disease is a save_condition on_hit rider, not a " + std::string(kind_label);
        if (!monster_since_5()) return where + ": disease needs a monster@5 file";
        if (!dz->is_object()) return where + ": disease must be an object";
        for (auto it = dz->begin(); it != dz->end(); ++it)
            if (it.key() != "every_hours" && it.key() != "hp_max")
                return where + ": disease: unknown key '" + it.key() + "'";
        const auto hours = dz->find("every_hours");
        if (hours == dz->end() || !hours->is_number_integer() || hours->get<int64_t>() != 24)
            return where + ": disease.every_hours must be 24";
        const auto hp = dz->find("hp_max");
        auto dice = hp != dz->end() && hp->is_string() ? parse_dice(hp->get<std::string>()) : std::nullopt;
        if (!dice || dice->count < 1) return where + ": disease.hp_max must be dice";
        if (d.save_ability != rules5e::Ability::Con) return where + ": disease needs a Constitution save";
        if (!d.applies_condition || !d.condition_untracked || d.condition != rules5e::Condition::Poisoned || !d.extra_effects.empty())
            return where + ": disease needs exactly one until_cured poisoned apply";
        if (d.dice.count != 0 || d.dice.bonus != 0) return where + ": disease takes no damage";
        if (has_area) return where + ": disease takes no area";
        d.disease = true;
        d.disease_hours = 24;
        d.disease_dice = *dice;
    }
    // B4 (Gorgon Petrifying Breath): the gaze keys escalates / escalate_to / escalate_margin on a save_effect,
    // including one with an area. A failed save applies the primary condition; a failed repeat save replaces it
    // with escalate_to (SpellDef fields the save resolver already reads). escalate_margin > 0 petrifies at once,
    // as medusa. No new hash: ActiveSpellEffect::escalates is already folded. Not a save_condition rider.
    if (act.contains("escalates") || act.contains("escalate_to") || act.contains("escalate_margin")) {
        if (untimed_ok) return where + ": escalates is a save_effect action, not a rider";
        if (!monster_since_5()) return where + ": escalates / escalate_to / escalate_margin need a monster@5 file";
        if (!act.contains("escalates")) return where + ": escalate_to / escalate_margin need escalates";
        if (!act["escalates"].is_boolean()) return where + ": escalates must be a boolean";
        const bool esc = act["escalates"].get<bool>();
        if (!esc) {
            // Explicit false and no siblings is the gaze default. Do not return: usage still compiles.
            if (act.contains("escalate_to") || act.contains("escalate_margin"))
                return where + ": escalate_to / escalate_margin need escalates";
        } else {
            std::string to_name = "petrified";
            if (act.contains("escalate_to")) {
                if (!act["escalate_to"].is_string()) return where + ": bad escalate_to";
                to_name = act["escalate_to"].get<std::string>();
            }
            auto to = condition_of(to_name);
            if (!to) return where + ": bad escalate_to";
            if (act.contains("escalate_margin") && !act["escalate_margin"].is_number_integer())
                return where + ": bad escalate_margin";
            const int margin = geti(act, "escalate_margin", 0);
            if (margin < 0 || margin > 30) return where + ": bad escalate_margin";
            if (!d.applies_condition || d.condition_untracked)
                return where + ": escalates needs a tracked primary condition in apply[]";
            if (*to == d.condition) return where + ": escalate_to must differ from the primary condition";
            if (d.repeat_save == rules5e::RepeatSave::None)
                return where + ": escalates needs a repeat save on the primary condition";
            if (d.has_while) return where + ": escalates takes no while";
            if (act.contains("control")) return where + ": escalates takes no control";
            for (const auto& ex : d.extra_effects)
                if (ex.applies_condition) return where + ": escalates applies to the primary condition only";
            d.escalates = true;
            d.escalate_to = *to;
            d.escalate_margin = uint8_t(margin);
        }
    }
    // Tier-A §26 (mummy Dreadful Glare): also_on_fail_by {margin, condition}, immune_on_success {hours, scope},
    // target_must_see_source. monster@5 only.
    if (act.contains("also_on_fail_by") || act.contains("immune_on_success") || act.contains("target_must_see_source")) {
        // Introduced at monster@5. The migrated tag is the current schema (monster@6+), so the gate is
        // the version, not the literal "monster@5". The error text stays the loader's original wording.
        {
            const auto ref = assets::parse_schema_ref(doc.value("$schema", ""));
            if (!ref || ref->type != "monster" || ref->version < 5)
                return where + ": also_on_fail_by / immune_on_success / target_must_see_source need a monster@5 file";
        }
        // also_on_fail_by still takes no area (a second condition on one entry). immune_on_success and
        // target_must_see_source may ride an area save (B17 Horrifying Visage, CONTENT_CONVENTIONS §49).
        if (has_area && act.contains("also_on_fail_by")) return where + ": also_on_fail_by takes no area";
        if (auto af = act.find("also_on_fail_by"); af != act.end()) {
            if (!af->is_object()) return where + ": bad also_on_fail_by";
            const int m = geti(*af, "margin", 0);
            auto c = condition_of(af->value("condition", ""));
            if (m < 1 || m > 30) return where + ": bad also_on_fail_by margin (1..30)";
            if (!c) return where + ": bad also_on_fail_by condition";
            if (!d.applies_condition || d.condition_untracked) return where + ": also_on_fail_by needs a tracked primary condition in apply[]";
            if (*c == d.condition) return where + ": also_on_fail_by condition must differ from the primary condition";
            if (d.escalates || act.contains("control")) return where + ": also_on_fail_by takes no escalates / control";
            d.also_margin = uint8_t(m);
            d.also_condition = *c;
        }
        if (auto im = act.find("immune_on_success"); im != act.end()) {
            if (!im->is_object()) return where + ": bad immune_on_success";
            const int h = geti(*im, "hours", 0);
            const std::string sc = im->value("scope", "");
            if (h < 1 || h > 8760) return where + ": bad immune_on_success hours (1..8760)";
            if (sc != "same_action" && sc != "same_source") return where + ": bad immune_on_success scope";
            d.success_immunity_hours = uint16_t(h);
            d.success_immunity_scope = sc == "same_source" ? 1 : 0;
        }
        if (auto ts = act.find("target_must_see_source"); ts != act.end()) {
            if (!ts->is_boolean()) return where + ": bad target_must_see_source";
            d.target_sees_source = ts->get<bool>();
        }
    }
    // Chuul Tentacles / Otyugh Tentacle Slam: grappled_by_self. B16 Draining Kiss: charmed_by_self and willing.
    // monster@5 save_effect only. incapacitated and restrained stay weapon-attack-only. No area: the caller names
    // the creatures. `targets` (1..8, default 1) is how many one cast may name.
    if (auto tg = act.find("target_requires_any"); tg != act.end()) {
        if (!monster_since_5()) return where + ": target_requires_any on a save_effect needs a monster@5 file";
        if (has_area) return where + ": target_requires_any takes no area";
        if (!tg->is_array() || tg->empty())
            return where + ": target_requires_any on a save_effect is grappled_by_self, charmed_by_self, or willing";
        uint8_t gates = 0;
        for (const Json& item : *tg) {
            const std::string k = item.is_string() ? item.get<std::string>() : "";
            const uint8_t b = k == "grappled_by_self" ? rules5e::kTargetGateGrappledBySelf
                            : k == "charmed_by_self" ? rules5e::kTargetGateCharmedBySelf
                            : k == "willing" ? rules5e::kTargetGateWilling : 0;
            if (b == 0 || (gates & b) != 0)
                return where + ": target_requires_any on a save_effect is grappled_by_self, charmed_by_self, or willing";
            gates = uint8_t(gates | b);
        }
        d.target_requires_any = gates;
        if (act.contains("targets")) {
            const int n = geti(act, "targets", 0);
            if (n < 1 || n > 8) return where + ": targets must be an integer 1..8";
            d.targets = uint8_t(n);
        }
    }
    // B3b: Tentacles is only the multiattack free rider, not an action of its own.
    if (act.contains("rider_only")) {
        if (untimed_ok) return where + ": rider_only is a save_effect action, not a rider";
        if (!monster_since_5()) return where + ": rider_only needs a monster@5 file";
        if (has_area) return where + ": rider_only takes no area";
        const Json& ro = act["rider_only"];
        if (!ro.is_boolean() || !ro.get<bool>()) return where + ": rider_only must be true";
        d.rider_only = true;
        sa.rider_only = true;
    }
    // 7.2y class feature hooks (T&C): the spell@1 control keys, target_creature_types and a control duration.
    if (auto tt = act.find("target_creature_types"); tt != act.end()) {
        if (!tt->is_array() || tt->empty()) return where + ": bad target_creature_types";
        for (const Json& t : *tt) {
            auto c = creature_type_of(t.is_string() ? t.get<std::string>() : "");
            if (!c) return where + ": bad target_creature_types";
            d.target_types |= rules5e::bit(*c);
        }
    }
    if (auto ck = act.find("control"); ck != act.end()) {
        const std::string k = ck->is_string() ? ck->get<std::string>() : "";
        d.control = k == "turned" ? rules5e::ControlKind::Turned : k == "fear" ? rules5e::ControlKind::Fear
                  : k == "laughter" ? rules5e::ControlKind::Laughter : k == "command" ? rules5e::ControlKind::Command
                  : rules5e::ControlKind::None;
        if (d.control == rules5e::ControlKind::None) return where + ": bad control";
        if (d.control == rules5e::ControlKind::Command &&
            !(act.contains("charm_command") && act["charm_command"].is_boolean() && act["charm_command"].get<bool>()))
            return where + ": control command needs a spell (the word is a cast choice)";
        if (auto ex = act.find("control_excludes_creature_types"); ex != act.end()) {
            if (!ex->is_array() || ex->empty()) return where + ": bad control_excludes_creature_types";
            for (const Json& t : *ex) {
                auto c = creature_type_of(t.is_string() ? t.get<std::string>() : "");
                if (!c) return where + ": bad control_excludes_creature_types";
                d.control_excluded |= rules5e::bit(*c);
            }
        }
        if (auto du = act.find("destroy_undead_max_cr8"); du != act.end()) {
            const int n = du->is_number_integer() ? du->get<int>() : 0;
            if (n != 4 && n != 8 && n != 16 && n != 24 && n != 32) return where + ": destroy_undead_max_cr8 must be 4, 8, 16, 24 or 32";
            d.destroy_cr8_max = uint16_t(n);
        }
        if (auto du = act.find("duration"); du != act.end()) {   // the control effect's duration: rounds n (Turn Undead: 10)
            const int n = du->is_object() && du->value("kind", "") == "rounds" ? geti(*du, "n") : 0;
            if (n < 1 || n > 65535) return where + ": bad control duration (rounds 1..65535)";
            d.expiry = uint8_t(rules5e::Expiry::Rounds);
            d.duration_rounds = uint16_t(n);
        }
    } else if (act.contains("control_excludes_creature_types") || act.contains("destroy_undead_max_cr8") || act.contains("duration")) {
        return where + ": control_excludes_creature_types / destroy_undead_max_cr8 / duration need control";
    }
    if (d.has_while && (d.also_margin > 0 || d.control != rules5e::ControlKind::None))
        return where + ": while takes no also_on_fail_by / control";
    // B15 Death Glare. drop_to_zero is the failed-save outcome (not damage). target_has_condition is frightened only.
    // caster_sees_target is the existing cast gate (the hag can see the target).
    if (act.contains("drop_to_zero") || act.contains("target_has_condition") || act.contains("caster_sees_target")) {
        if (!monster_since_5())
            return where + ": drop_to_zero / target_has_condition / caster_sees_target need a monster@5 file";
        if (has_area) return where + ": drop_to_zero / target_has_condition / caster_sees_target take no area";
        if (auto dz = act.find("drop_to_zero"); dz != act.end()) {
            if (!dz->is_boolean() || !dz->get<bool>()) return where + ": drop_to_zero must be true";
            if (d.dice.count != 0 || d.dice.bonus != 0 || d.applies_condition || d.control != rules5e::ControlKind::None)
                return where + ": drop_to_zero takes no damage, apply or control";
            d.drop_to_zero = true;
        }
        if (auto tc = act.find("target_has_condition"); tc != act.end()) {
            if (!tc->is_string() || tc->get<std::string>() != "frightened")
                return where + ": target_has_condition must be frightened";
            d.has_target_condition = true;
            d.target_condition = rules5e::Condition::Frightened;
        }
        if (auto cs = act.find("caster_sees_target"); cs != act.end()) {
            if (!cs->is_boolean() || !cs->get<bool>()) return where + ": caster_sees_target must be true";
            d.caster_sees_target = true;
        }
    }
    // B16 Charm (CONTENT_CONVENTIONS §47). control command is allowed only with this key. One target, and ending
    // the effect grants the immune_on_success immunity. The word is not chosen at the cast.
    if (act.contains("charm_command")) {
        if (!monster_since_5()) return where + ": charm_command needs a monster@5 file";
        if (has_area) return where + ": charm_command takes no area";
        const Json& cc = act["charm_command"];
        if (!cc.is_boolean() || !cc.get<bool>()) return where + ": charm_command must be true";
        if (d.control != rules5e::ControlKind::Command) return where + ": charm_command needs control command";
        if (!d.magical) return where + ": charm_command needs magical: true";
        if (!d.caster_sees_target) return where + ": charm_command needs caster_sees_target";
        if (!d.applies_condition || d.condition != rules5e::Condition::Charmed || d.condition_untracked)
            return where + ": charm_command needs a tracked charmed apply";
        if (d.repeat_save != rules5e::RepeatSave::OnDamage) return where + ": charm_command needs repeat_save on_damage";
        if (d.expiry != uint8_t(rules5e::Expiry::Rounds) || d.duration_rounds == 0)
            return where + ": charm_command needs a rounds duration";
        if (d.success_immunity_hours == 0) return where + ": charm_command needs immune_on_success";
        if (d.target_types == 0) return where + ": charm_command needs target_creature_types";
        if (d.drop_to_zero) return where + ": charm_command takes no drop_to_zero";
        d.charm_command = true;
    }
    if (act.contains("possess")) {
        if (!monster_since_5()) return where + ": possess needs a monster@5 file";
        if (has_area) return where + ": possess takes no area";
        const Json& p = act["possess"];
        if (!p.is_boolean() || !p.get<bool>()) return where + ": possess must be true";
        if (!d.caster_sees_target) return where + ": possess needs caster_sees_target";
        if (d.target_types != rules5e::bit(rules5e::CreatureType::Humanoid))
            return where + ": possess needs target_creature_types [humanoid]";
        if (d.targets != 1) return where + ": possess needs targets 1";
        if (d.success_immunity_hours == 0 || d.success_immunity_scope != 1)
            return where + ": possess needs immune_on_success same_source";
        if (d.dice.count != 0 || d.dice.bonus != 0 || d.applies_condition || d.control != rules5e::ControlKind::None)
            return where + ": possess takes no damage, apply, or control";
        if (d.magical) return where + ": possess is not magical";
        d.possess = true;
    }
    // B16 Draining Kiss (CONTENT_CONVENTIONS §48). The same save's damage, full or half, reduces the maximum.
    // Not the weapon-attack drain object (that one can roll a second Constitution save).
    if (act.contains("drain_max_hp")) {
        if (!monster_since_5()) return where + ": drain_max_hp needs a monster@5 file";
        if (has_area) return where + ": drain_max_hp takes no area";
        const Json& dm = act["drain_max_hp"];
        if (!dm.is_boolean() || !dm.get<bool>()) return where + ": drain_max_hp must be true";
        if (d.dice.count == 0 && d.dice.bonus == 0) return where + ": drain_max_hp needs damage";
        if (d.charm_command || d.drop_to_zero) return where + ": drain_max_hp takes no charm_command or drop_to_zero";
        d.save_drain_max_hp = true;
    }
    // B17 Horrifying Visage (CONTENT_CONVENTIONS §49). exclude_creature_types skips those types (an area save does not
    // refuse the cast). immune_on_end stamps the applied condition so ending it grants immune_on_success. age_on_fail_by
    // is the fail-by margin (the also_on_fail_by comparison) as years, not a second condition.
    if (act.contains("exclude_creature_types") || act.contains("immune_on_end") || act.contains("age_on_fail_by")) {
        if (!monster_since_5())
            return where + ": age_on_fail_by / immune_on_end / exclude_creature_types need a monster@5 file";
        if (auto ex = act.find("exclude_creature_types"); ex != act.end()) {
            if (!ex->is_array() || ex->empty()) return where + ": bad exclude_creature_types";
            for (const Json& t : *ex) {
                auto c = creature_type_of(t.is_string() ? t.get<std::string>() : "");
                if (!c) return where + ": bad exclude_creature_types";
                d.excluded_types |= rules5e::bit(*c);
            }
        }
        if (auto ie = act.find("immune_on_end"); ie != act.end()) {
            if (!ie->is_boolean() || !ie->get<bool>()) return where + ": immune_on_end must be true";
            if (d.success_immunity_hours == 0) return where + ": immune_on_end needs immune_on_success";
            if (!d.applies_condition || d.condition_untracked)
                return where + ": immune_on_end needs a tracked primary condition";
            d.immune_on_effect_end = true;
        }
        if (auto ag = act.find("age_on_fail_by"); ag != act.end()) {
            if (!ag->is_object()) return where + ": bad age_on_fail_by";
            const int m = geti(*ag, "margin", 0);
            auto dice = ag->contains("dice") && (*ag)["dice"].is_string() ? parse_dice((*ag)["dice"].get<std::string>()) : std::nullopt;
            const int per = geti(*ag, "years_per", 0);
            if (m < 1 || m > 30) return where + ": bad age_on_fail_by margin (1..30)";
            if (!dice || dice->count == 0) return where + ": bad age_on_fail_by dice";
            if (per < 1 || per > 255) return where + ": bad age_on_fail_by years_per (1..255)";
            if (!has_area || d.area != rules5e::AreaShape::Sphere) return where + ": age_on_fail_by needs a sphere area";
            if (d.range_ft != 0) return where + ": age_on_fail_by needs origin self";
            if (!d.target_sees_source) return where + ": age_on_fail_by needs target_must_see_source";
            if (d.excluded_types == 0) return where + ": age_on_fail_by needs exclude_creature_types";
            if (d.success_immunity_hours == 0) return where + ": age_on_fail_by needs immune_on_success";
            if (!d.immune_on_effect_end) return where + ": age_on_fail_by needs immune_on_end";
            if (!d.applies_condition || d.condition_untracked || d.repeat_save != rules5e::RepeatSave::EndOfTurn)
                return where + ": age_on_fail_by needs a tracked primary condition with an end-of-turn repeat";
            if (d.expiry != uint8_t(rules5e::Expiry::Rounds) || d.duration_rounds == 0)
                return where + ": age_on_fail_by needs a rounds duration";
            if (d.also_margin > 0 || d.escalates || d.control != rules5e::ControlKind::None || d.has_while)
                return where + ": age_on_fail_by takes no also_on_fail_by / control / escalates / while";
            if (d.drop_to_zero || d.charm_command || d.save_drain_max_hp)
                return where + ": age_on_fail_by takes no drop_to_zero / charm_command / drain_max_hp";
            d.age_margin = uint8_t(m);
            d.age_dice = *dice;
            d.age_years_per = uint8_t(per);
        }
    }
    // C-D D1a–D4. Static SpellDef fields. Not hashed.
    if (act.contains("within_ft") || act.contains("total_cover") || act.contains("chooses_targets") ||
        act.contains("aware_only") || act.contains("repeat_disadvantage_in_sight")) {
        if (auto wf = act.find("within_ft"); wf != act.end()) {
            if (has_area) return where + ": within_ft takes no area";
            if (origin != "self") return where + ": within_ft needs origin self";
            if (!wf->is_number_integer()) return where + ": bad within_ft";
            const int n = wf->get<int>();
            if (n < 5 || n > 65535 || n % 5 != 0) return where + ": bad within_ft";
            d.within_ft = uint16_t(n);
            d.range_ft = 0;   // membership is within_ft, not a touch range
            sa.range_ft = 0;
        }
        if (auto tc = act.find("total_cover"); tc != act.end()) {
            if (d.within_ft == 0) return where + ": total_cover needs within_ft";
            const std::string v = tc->is_string() ? tc->get<std::string>() : "";
            if (v != "skip" && v != "no_skip") return where + ": bad total_cover";
            d.total_cover_saves = v == "no_skip";
        }
        if (auto ch = act.find("chooses_targets"); ch != act.end()) {
            if (!ch->is_boolean() || !ch->get<bool>()) return where + ": chooses_targets must be true";
            if (d.within_ft == 0) return where + ": chooses_targets needs within_ft";
            d.chooses_targets = true;
        }
        if (auto aw = act.find("aware_only"); aw != act.end()) {
            if (!aw->is_boolean() || !aw->get<bool>()) return where + ": aware_only must be true";
            d.aware_only = true;
        }
        if (auto rd = act.find("repeat_disadvantage_in_sight"); rd != act.end()) {
            if (!rd->is_boolean() || !rd->get<bool>()) return where + ": repeat_disadvantage_in_sight must be true";
            if (!d.applies_condition || d.condition_untracked || d.repeat_save != rules5e::RepeatSave::EndOfTurn)
                return where + ": repeat_disadvantage_in_sight needs a tracked primary condition with an end-of-turn repeat";
            d.repeat_los_disadvantage = true;
        }
    }
    // Sleep Breath: the effect ends when the target takes damage (kEndsOnDamage). Wake is the existing
    // special-5 action, which already ends ends_on_damage effects. Absent leaves every other save unchanged.
    // monster@7 only, the same gate as shares_recharge_with: a monster@4/5/6 file is rejected. `declared` is the
    // file's own version (pack load keeps it after the body is migrated). 0 means read the document tag.
    if (auto ed = act.find("ends_on_damage"); ed != act.end()) {
        const auto ref = assets::parse_schema_ref(doc.value("$schema", ""));
        const uint32_t ver = declared != 0 ? declared : (ref ? ref->version : 0);
        const bool is_monster = !ref || ref->type == "monster";
        if (!(is_monster && (ver == 0 || ver >= 7)))
            return where + ": ends_on_damage needs a monster@7 file";
        if (!ed->is_boolean() || !ed->get<bool>()) return where + ": ends_on_damage must be true";
        if (!d.applies_condition || d.condition_untracked)
            return where + ": ends_on_damage needs a tracked primary condition in apply[]";
        d.ends_on = uint8_t(d.ends_on | rules5e::kEndsOnDamage);
    }
    // Repulsion Breath: a failed save pushes, and a success does nothing. No damage and no condition.
    // SpellEffectKind::ForcedMove, affected_only, mode push, not up_to. Feet use the on-hit rider cap
    // (5..60, a multiple of 5). The walk is the existing forced-movement convention (docs/proposals/FORCED_MOVEMENT.md).
    // monster@7 only, the same gate as ends_on_damage. `declared` is the file's own version.
    if (auto fm = act.find("forced_move"); fm != act.end()) {
        const auto ref = assets::parse_schema_ref(doc.value("$schema", ""));
        const uint32_t ver = declared != 0 ? declared : (ref ? ref->version : 0);
        const bool is_monster = !ref || ref->type == "monster";
        if (!(is_monster && (ver == 0 || ver >= 7)))
            return where + ": forced_move needs a monster@7 file";
        if (!fm->is_object()) return where + ": forced_move must be an object";
        for (auto it = fm->begin(); it != fm->end(); ++it)
            if (it.key() != "feet") return where + ": forced_move: unknown key '" + it.key() + "'";
        if (!fm->contains("feet") || !(*fm)["feet"].is_number_integer())
            return where + ": forced_move: feet must be 5..60, a multiple of 5";
        const int ft = (*fm)["feet"].get<int>();
        if (ft < 5 || ft > 60 || ft % 5 != 0)
            return where + ": forced_move: feet must be 5..60, a multiple of 5";
        rules5e::SpellEffect x;
        x.kind = rules5e::SpellEffectKind::ForcedMove;
        x.forced.mode = 1;
        x.forced.feet = uint16_t(ft);
        x.affected_only = true;
        d.extra_effects.push_back(x);
    }
    // Slowing Breath and Weakening Breath. monster@7 only, the same gate as forced_move. A failed save applies
    // existing modifier rows (affected_only, so a success applies none). No new ModStat, EventKind, or hash byte.
    // `slow` is the Slow marker (no reactions, action or bonus action, one attack) plus speed 1/2. It is not the
    // Slow spell: no AC penalty, no Dexterity-save penalty, and the spell-delay d20 stays on a spell source.
    // `weaken` is disadvantage on Strength attack rolls (scope_ability 1), Strength checks, and Strength saves
    // (has_ability; scope_ability does not filter those rolls). Duration is 1 minute (10 rounds). The repeat save
    // is the action's save, at the end of each of the target's turns; a success ends every modifier of this source.
    auto monster_at_7 = [&] {
        const auto ref = assets::parse_schema_ref(doc.value("$schema", ""));
        const uint32_t ver = declared != 0 ? declared : (ref ? ref->version : 0);
        const bool is_monster = !ref || ref->type == "monster";
        return is_monster && (ver == 0 || ver >= 7);
    };
    auto push_mod = [&](rules5e::ModifierSpec m) {
        m.applies_to = rules5e::ModAppliesTo::Target;
        m.expiry = uint8_t(rules5e::Expiry::Rounds);
        m.rounds = 10;
        rules5e::SpellEffect x;
        x.kind = rules5e::SpellEffectKind::ApplyModifier;
        x.modifier = m;
        x.affected_only = true;
        d.extra_effects.push_back(x);
    };
    if (act.contains("slow") || act.contains("weaken")) {
        if (act.contains("slow") && act.contains("weaken"))
            return where + ": slow and weaken are different breaths";
        const bool slow = act.contains("slow");
        const char* key = slow ? "slow" : "weaken";
        if (!monster_at_7()) return where + ": " + std::string(key) + " needs a monster@7 file";
        const Json& flag = act[key];
        if (!flag.is_boolean() || !flag.get<bool>()) return where + ": " + std::string(key) + " must be true";
        if (act.contains("damage") || act.contains("apply") || act.contains("forced_move") || act.contains("control"))
            return where + ": " + std::string(key) + " takes no damage, apply, forced_move or control";
        if (slow) {
            rules5e::ModifierSpec marker;
            marker.stat = rules5e::ModStat::Slow;
            marker.id = rules5e::spell_id_of(d.content_id + "#slow_marker");
            marker.repeat_save = 1;
            marker.repeat_ability = d.save_ability;
            push_mod(marker);
            rules5e::ModifierSpec speed;
            speed.stat = rules5e::ModStat::Speed;
            speed.id = rules5e::spell_id_of(d.content_id + "#slow_speed");
            speed.speed_num = 1;
            speed.speed_den = 2;
            push_mod(speed);
        } else {
            rules5e::ModifierSpec atk;
            atk.stat = rules5e::ModStat::AttackRoll;
            atk.mode = rules5e::RollMode::Disadvantage;
            atk.scope_ability = 1;   // Strength. The attack path gates on this; a Dexterity attack is not covered.
            atk.id = rules5e::spell_id_of(d.content_id + "#str_attack");
            atk.repeat_save = 1;
            atk.repeat_ability = d.save_ability;
            push_mod(atk);
            rules5e::ModifierSpec chk;
            chk.stat = rules5e::ModStat::AbilityCheck;
            chk.mode = rules5e::RollMode::Disadvantage;
            chk.has_ability = true;
            chk.ability = rules5e::Ability::Str;
            chk.id = rules5e::spell_id_of(d.content_id + "#str_check");
            push_mod(chk);
            rules5e::ModifierSpec sav;
            sav.stat = rules5e::ModStat::Save;
            sav.mode = rules5e::RollMode::Disadvantage;
            sav.has_ability = true;
            sav.ability = rules5e::Ability::Str;
            sav.id = rules5e::spell_id_of(d.content_id + "#str_save");
            push_mod(sav);
        }
    }
    bool pushes = false;
    bool on_fail_mods = false;
    for (const auto& ex : d.extra_effects) {
        if (ex.kind == rules5e::SpellEffectKind::ForcedMove) pushes = true;
        if (ex.kind == rules5e::SpellEffectKind::ApplyModifier) on_fail_mods = true;
    }
    if (d.dice.count == 0 && d.dice.bonus == 0 && !d.applies_condition && d.control == rules5e::ControlKind::None &&
        !d.drop_to_zero && !d.possess && !pushes && !on_fail_mods)
        return where + ": needs damage[], apply[] or control";
    if (auto e = compile_action_usage(where, act, doc, d, sa, unsupported); e || unsupported) return e;
    sa.usage_kind = d.usage_kind;
    return std::nullopt;
}

// Monster area action (docs/proposals/AOE_MONSTER_ABILITIES.md, PR 2). monster@5 `area_effect` compiles to the same
// synthetic Save SpellDef a save_effect with an area already does, so targets come from Combat::area_targets, half
// damage is OnSave::Half, and recharge / per-day uses are the existing ActionUse / FeatureUses rows. One action is
// one SpellDef and one use. Two shapes that share a recharge are not a second meaning of this kind:
// monster@7 shares_recharge_with points the follower at the leader's ActionUse row.
std::optional<std::string> compile_area_action(const std::string& arch_id, const Json& act, rules5e::SpellDef& d,
                                               Archetype::SaveAction& sa, const Json& doc, bool& unsupported,
                                               const std::string& schema_type, uint32_t declared) {
    const std::string aid = act.value("id", "");
    const std::string where = arch_id + ": area_effect '" + aid + "'";
    if (schema_type != "monster" || (declared != 0 && declared < 5))
        return where + ": area_effect needs a monster@5 file";
    for (auto it = act.begin(); it != act.end(); ++it) {
        const std::string k = it.key();
        if (k != "id" && k != "name" && k != "kind" && k != "description" && k != "save" && k != "area" &&
            k != "origin" && k != "range_ft" && k != "on_success" && k != "damage" && k != "apply" &&
            k != "usage" && k != "magical" && k != "shares_recharge_with")
            return where + ": unknown key '" + k + "'";
    }
    const auto ar = act.find("area");
    if (ar == act.end() || !ar->is_object()) return where + ": needs an area";
    for (auto it = ar->begin(); it != ar->end(); ++it)
        if (it.key() != "shape" && it.key() != "size_ft" && it.key() != "width_ft" && it.key() != "height_ft")
            return where + ": area: unknown key '" + it.key() + "'";
    const std::string shape = ar->value("shape", "");
    if (shape != "cone" && shape != "cube" && shape != "line" && shape != "sphere" && shape != "cylinder")
        return where + ": bad area shape";
    if (!ar->contains("size_ft") || !(*ar)["size_ft"].is_number_integer()) return where + ": bad area size";
    const int size = (*ar)["size_ft"].get<int>();
    if (size < 5 || size > 65535 || size % 5 != 0) return where + ": bad area size";
    const bool line = shape == "line", cyl = shape == "cylinder";
    if (ar->contains("width_ft") != line) return where + (line ? ": line needs width_ft" : ": width_ft is line only");
    if (line) {
        if (!(*ar)["width_ft"].is_number_integer()) return where + ": bad area size";
        const int w = (*ar)["width_ft"].get<int>();
        if (w < 5 || w > 65535 || w % 5 != 0) return where + ": bad area size";
    }
    if (ar->contains("height_ft") != cyl) return where + (cyl ? ": cylinder needs height_ft" : ": height_ft is cylinder only");
    if (cyl) {
        if (!(*ar)["height_ft"].is_number_integer()) return where + ": bad area size";
        const int h = (*ar)["height_ft"].get<int>();
        if (h < 5 || h > 65535 || h % 5 != 0) return where + ": bad area size";
        // area_height_ft is stored and ignored by area_targets (the cylinder-height gap). This loader does not use it.
    }
    const std::string origin = act.value("origin", "self");
    if (origin != "self" && origin != "point") return where + ": bad origin";
    if (origin == "self" && act.contains("range_ft"))
        return where + ": range_ft is forbidden when origin is self and area is present";
    if (origin == "point" && !act.contains("range_ft")) return where + ": point origin needs range_ft";
    if (act.contains("damage") && (!act["damage"].is_array() || act["damage"].empty())) return where + ": bad damage";
    const bool has_dmg = act.contains("damage") && act["damage"].is_array() && !act["damage"].empty();
    const bool has_apply = act.contains("apply") && act["apply"].is_array() && !act["apply"].empty();
    if (has_dmg) {
        const std::string os = act.value("on_success", "");
        if (os != "half" && os != "none") return where + ": damage needs on_success half or none";
    } else if (act.contains("on_success")) {
        return where + ": on_success needs damage[]";
    }
    if (!has_dmg && !has_apply) return where + ": needs damage[] or apply[]";
    if (auto e = compile_save_action(arch_id, act, d, sa, doc, unsupported, false, "area_effect", false, declared)) return e;
    if (unsupported) return std::nullopt;
    if (!sa.area) return where + ": needs an area";
    return std::nullopt;
}

// ---- Reactions (row 11 sim side): reactions[] entries -> rules5e::Reaction rows on the base combatant ----
// Compiled: window damaged / ally_attacked with reduce_damage (fraction half | dice), impose_disadvantage, retaliate
// (synthetic Save or AutoHit SpellDef) and attack (attack_id -> attack index); window roll_attack (R-G7, AttackRolled) with
// subtract_roll {dice} and an optional `usage: {kind: pool, pool, cost}` (Cutting Words). Shield Guardian Shield
// (CONTENT_CONVENTIONS §54): ally_attacked + ac_bonus 2 on a monster@5 creature that has the bound trait, compiled as
// WearerAc. Parry (CONTENT_CONVENTIONS §80): being_hit + ac_bonus with melee_only and requires_sight compiles as
// SelfAc (this attack only). A being_hit ac_bonus without both of those stays uncompiled. Listed in
// unsupported_features and not compiled: every other window (spell_cast / leaving_reach: the opportunity-attack
// path stays with the existing hooks and features; a leaving_reach `attack` is never a second OA), effect kinds
// cast / ac_bonus on any window other than Shield and that Parry shape, any other `usage`,
// `source: ally_within_5ft` and `visible: false`.
std::optional<std::string> compile_reactions(Archetype& a, const Json& doc, const RiderCtx& rc, rules5e::Combatant& c,
                                            uint32_t declared) {
    auto rs = doc.find("reactions");
    if (rs == doc.end() || !rs->is_array()) return std::nullopt;
    using RE = rules5e::ReactionEffectKind;
    std::map<uint32_t, std::string> ids;
    for (const Json& r : *rs) {
        if (!r.is_object() || r.value("inert", false)) continue;
        const std::string rid = r.value("id", "");
        const std::string where = a.id + ": reaction '" + rid + "'";
        if (rid.empty() || rid.find('#') != std::string::npos) return where + ": id must be non-empty and contain no '#'";
        const Json* w = r.contains("window") && r["window"].is_object() ? &r["window"] : nullptr;
        const Json* ef = r.contains("effect") && r["effect"].is_object() ? &r["effect"] : nullptr;
        if (!w || !ef) return where + ": needs window and effect";
        const std::string wk = w->value("kind", ""), ek = ef->value("kind", "");
        rules5e::Reaction x;
        if (wk == "damaged") x.window = rules5e::ReactionTrigger::Damaged;
        else if (wk == "ally_attacked") x.window = rules5e::ReactionTrigger::AllyAttacked;
        else if (wk == "roll_attack") x.window = rules5e::ReactionTrigger::AttackRolled;   // R-G7 (Cutting Words)
        else if (wk == "being_hit" && ek == "ac_bonus" && w->value("melee_only", false) && w->value("requires_sight", false))
            x.window = rules5e::ReactionTrigger::BeingHit;   // §80 Parry. Any other being_hit stays uncompiled.
        else { a.unsupported_features.push_back(rid + " (reaction window " + wk + ")"); continue; }
        const bool attack_rolled = x.window == rules5e::ReactionTrigger::AttackRolled;
        // R-G7: a subtract_roll reaction may spend from a resources[] pool (Cutting Words: bardic inspiration). Combat::create
        // registers resources[] pools with rules5e::register_pool; an unlimited pool gates nothing.
        if (attack_rolled && ek == "subtract_roll" && r.contains("usage")) {
            const Json& u = r["usage"];
            if (!u.is_object() || u.value("kind", "") != "pool") {
                a.unsupported_features.push_back(rid + " (reaction: unsupported usage / source / visible)");
                continue;
            }
            const std::string pid = u.value("pool", "");
            const int cost = u.contains("cost") ? (u["cost"].is_number_integer() ? u["cost"].get<int>() : 0) : 1;
            if (cost < 1 || cost > 65535) return where + ": bad usage cost";
            bool found = false, unlimited = false;
            for (const auto& res : a.resources) found = found || res.id == pid;
            for (const auto& res : a.unlimited_resources) unlimited = unlimited || res == pid;
            if (!found && !unlimited) return where + ": usage names unknown pool '" + pid + "'";
            if (found) { x.pool = rules5e::spell_id_of(pid); x.pool_cost = uint16_t(cost); }
        } else if (r.contains("usage")) {
            a.unsupported_features.push_back(rid + " (reaction: unsupported usage / source / visible)");
            continue;
        }
        if (w->value("source", "self") != "self" || !w->value("visible", true)) {
            a.unsupported_features.push_back(rid + " (reaction: unsupported usage / source / visible)");
            continue;
        }
        x.requires_sight = w->value("requires_sight", false);   // 7.2y Uncanny Dodge: an attacker the reactor can see
        x.melee_only = w->value("melee_only", false);
        x.ranged_only = w->value("ranged_only", false);
        if (x.melee_only && x.ranged_only) return where + ": melee_only and ranged_only together";
        const bool damaged = x.window == rules5e::ReactionTrigger::Damaged;
        if (ek == "reduce_damage") {
            if (!damaged) return where + ": reduce_damage needs the damaged window";
            x.kind = RE::ReduceDamage;
            if (ef->contains("fraction")) x.half = true;
            else if (auto d = parse_dice(ef->contains("dice") && (*ef)["dice"].is_string() ? (*ef)["dice"].get<std::string>() : "")) x.dice = *d;
            else return where + ": reduce_damage needs fraction or dice";
            if (auto at = ef->find("applies_to_attack"); at != ef->end()) {   // 7.2zb Deflect Missiles
                if (!at->is_array() || at->empty()) return where + ": applies_to_attack must be a non-empty list";
                for (const Json& v : *at) {
                    const std::string n = v.is_string() ? v.get<std::string>() : "";
                    const uint8_t b = n == "melee_weapon" ? rules5e::kAttackKindMeleeWeapon : n == "ranged_weapon" ? rules5e::kAttackKindRangedWeapon
                                    : n == "melee_spell" ? rules5e::kAttackKindMeleeSpell : n == "ranged_spell" ? rules5e::kAttackKindRangedSpell : 0;
                    if (b == 0 || (x.attack_kinds & b)) return where + ": applies_to_attack: bad or repeated '" + n + "'";
                    x.attack_kinds = uint8_t(x.attack_kinds | b);
                }
            }
        } else if (ek == "subtract_roll") {   // R-G7 Cutting Words: subtract `dice` (the bardic die) from an enemy's attack roll
            if (!attack_rolled) return where + ": subtract_roll needs the roll_attack window";
            x.kind = RE::SubtractRoll;
            auto d = parse_dice(ef->contains("dice") && (*ef)["dice"].is_string() ? (*ef)["dice"].get<std::string>() : "");
            if (!d || d->count == 0) return where + ": subtract_roll needs dice";
            x.dice = *d;
            if (auto ap = ef->find("applies_to"); ap != ef->end()) {   // 7.2za: attack | save | check | damage (unique); absent = attack
                static const char* const kinds[] = {"attack", "save", "check", "damage"};
                bool ok = ap->is_array() && !ap->empty();
                if (ok) for (const Json& v : *ap) {
                    uint8_t hit = 0;
                    for (int i = 0; i < 4; ++i) if (v.is_string() && v.get<std::string>() == kinds[i]) hit = uint8_t(1u << i);
                    if (hit == 0 || (x.applies & hit)) { ok = false; break; }
                    x.applies = uint8_t(x.applies | hit);
                }
                if (!ok) return where + ": subtract_roll: bad applies_to";
            }
        } else if (attack_rolled) {
            return where + ": the roll_attack window only takes subtract_roll";
        } else if (ek == "impose_disadvantage") {
            if (damaged) return where + ": impose_disadvantage needs the ally_attacked window";
            x.kind = RE::ImposeDisadvantage;
        } else if (ek == "retaliate") {
            if (!damaged) return where + ": retaliate needs the damaged window";
            x.kind = RE::Retaliate;
            const auto dm = ef->find("damage");
            if (dm == ef->end() || !dm->is_array() || dm->empty()) return where + ": retaliate needs damage[]";
            rules5e::SpellDef d;
            if (ef->contains("save")) {   // Save kind: fixed DC, dice, damage type, on_save
                Json act = *ef;
                act["kind"] = "save_effect";
                act["id"] = "reaction." + rid;
                Archetype::SaveAction sa;
                bool unsupported = false;
                if (auto er = compile_save_action(rc.arch, act, d, sa, doc, unsupported)) return er;
            } else {                      // no save: an auto-hit def (one damage entry)
                if (dm->size() != 1) return where + ": retaliate without a save takes one damage entry";
                auto dice = parse_dice((*dm)[0].value("dice", ""));
                auto type = damage_type((*dm)[0].value("type", ""));
                if (!dice || !type) return where + ": bad damage";
                d.content_id = rc.arch + "#reaction." + rid;
                d.id = rules5e::spell_id_of(d.content_id);
                d.level = 0;
                d.casting_time = rules5e::CastingTime::Reaction;
                d.kind = rules5e::SpellEffectKind::AutoHit;
                d.is_spell = false;
                d.magical = false;
                d.targets = 1;
                d.darts = 1;
                d.dice = *dice;
                d.damage_type = *type;
            }
            x.spell_id = d.id;
            rc.synth.push_back(std::move(d));
        } else if (ek == "attack") {
            if (!damaged) return where + ": attack needs the damaged window";
            x.kind = RE::Attack;
            const std::string at = ef->value("attack_id", "");
            bool found = false;
            for (std::size_t i = 0; i < rc.attacks.size() && !found; ++i)
                if (!at.empty() && rc.attacks[i]->value("id", "") == at) { x.attack_index = uint8_t(i); found = true; }
            if (!found) return where + ": attack names unknown attack_id '" + at + "'";
        } else if (ek == "ac_bonus" && wk == "ally_attacked") {   // §54 Shield: this attack only, bound wearer, 5 feet
            if (a.schema_type != "monster") return where + ": shield: only valid on monsters";
            if (declared != 0 && declared < 5) return where + ": shield reaction needs a monster@5 file";
            if (c.bound.radius_ft == 0) return where + ": shield: needs the bound trait";
            const auto bonus = ef->find("bonus");
            if (bonus == ef->end() || !bonus->is_number_integer() || bonus->get<int>() != 2)
                return where + ": shield: bonus must be 2";
            for (const auto& prev : c.reactions)
                if (prev.kind == RE::WearerAc) return where + ": shield: a creature has one shield";
            x.kind = RE::WearerAc;
            x.ac_bonus = 2;
        } else if (ek == "ac_bonus" && wk == "being_hit") {   // §80 Parry: this melee attack only
            if (a.schema_type != "monster") return where + ": parry: only valid on monsters";
            const auto bonus = ef->find("bonus");
            if (bonus == ef->end() || !bonus->is_number_integer() || bonus->get<int>() < 1 || bonus->get<int>() > 30)
                return where + ": parry: bonus must be an integer 1..30";
            x.kind = RE::SelfAc;
            x.ac_bonus = int8_t(bonus->get<int>());
            // The built-in BeingHit Auto rule spends the reaction only when the bonus would turn the hit into a miss.
            c.reaction_policy[std::size_t(rules5e::ReactionTrigger::BeingHit)] = rules5e::ReactionPolicy::Auto;
        } else { a.unsupported_features.push_back(rid + " (reaction effect " + ek + ")"); continue; }
        x.id = rules5e::spell_id_of(a.id + "#" + rid);
        if (auto [it, fresh] = ids.emplace(x.id, rid); !fresh) return where + ": id collides with reaction '" + it->second + "'";
        c.reactions.push_back(x);
    }
    return std::nullopt;
}

// ---- resources[] (row 13): integer | per_level / plus_ability | table -> pool rows ----
// `max` resolves against the owner's level in `class` (else the total level) and ability modifier at load time; a
// table is a step function (last entry with level <= L, 0 below the first); an `unlimited` entry registers no pool.
int level_in(const Json& doc, const std::string& cls) {
    int level = 0;
    if (!cls.empty()) {
        for (const Json& c : doc.value("classes", Json::array()))
            if (c.is_object() && c.value("class", "") == cls) level += geti(c, "level");
        return level;
    }
    return std::max(1, geti(doc, "level", 1));
}

std::optional<std::string> compile_resources(Archetype& a, const Json& doc, bool is_character, rules5e::Combatant& c) {
    auto rs = doc.find("resources");
    if (rs == doc.end() || !rs->is_array()) return std::nullopt;
    for (const Json& r : *rs) {
        if (!r.is_object()) return a.id + ": bad resource";
        const std::string rid = r.value("id", "");
        const std::string where = a.id + ": resource '" + rid + "'";
        if (rid.empty()) return where + ": needs an id";
        for (const auto& o : a.resources) if (o.id == rid) return where + ": duplicate id";
        for (const auto& o : a.unlimited_resources) if (o == rid) return where + ": duplicate id";
        const auto mx = r.find("max");
        if (mx == r.end()) return where + ": needs max";
        long max = 0;
        bool unlimited = false;
        if (mx->is_number_integer()) max = mx->get<long>();
        else if (mx->is_object() && mx->contains("table")) {
            if (!is_character) return where + ": a monster pool must use an integer max";
            const Json& t = (*mx)["table"];
            const auto bl = t.is_object() ? t.find("by_level") : t.end();
            if (!t.is_object() || bl == t.end() || !bl->is_array() || bl->empty()) return where + ": bad table";
            const int lvl = level_in(doc, t.value("class", ""));
            int best = 0;
            for (const Json& e : *bl) {
                if (!e.is_object()) return where + ": bad table entry";
                const int el = geti(e, "level");
                if (el < 1 || el > 20) return where + ": bad table level";
                if (el <= lvl && el >= best) { best = el; unlimited = e.value("unlimited", false); max = geti(e, "value"); }
            }
            if (best == 0) { max = 0; unlimited = false; }
        } else if (mx->is_object()) {
            if (!is_character) return where + ": a monster pool must use an integer max";
            if (!mx->contains("per_level") && !mx->contains("plus_ability")) return where + ": max needs per_level or plus_ability";
            const int lvl = level_in(doc, mx->value("class", ""));
            max = long(geti(*mx, "per_level")) * lvl;
            if (mx->contains("plus_ability")) {
                auto ab = ability_of((*mx)["plus_ability"].is_string() ? (*mx)["plus_ability"].get<std::string>() : "");
                if (!ab) return where + ": bad plus_ability";
                const int score = c.abilities.score[std::size_t(int(*ab))];
                max += (score - 10) >= 0 ? (score - 10) / 2 : -((11 - score) / 2);
            }
            max = std::max<long>(max, geti(*mx, "min", 1));
        } else return where + ": bad max";
        if (max < 0 || max > 65535) return where + ": max out of range";
        if (unlimited) { a.unlimited_resources.push_back(rid); continue; }
        const std::string rc = r.value("recharge", "never");
        if (rc != "short_rest" && rc != "long_rest" && rc != "dawn" && rc != "never") return where + ": bad recharge";
        Archetype::Resource res;
        res.id = rid;
        res.pool_id = rules5e::spell_id_of(rid);
        res.max = uint16_t(max);
        res.start = uint16_t(max);
        if (r.contains("start")) {
            const int st = geti(r, "start", -1);
            if (st < 0 || st > max) return where + ": bad start";
            res.start = uint16_t(st);
        }
        res.recharge = uint8_t(rc == "short_rest" ? rules5e::FeatureRecharge::ShortRest
                               : rc == "long_rest" || rc == "dawn" ? rules5e::FeatureRecharge::LongRest : rules5e::FeatureRecharge::None);
        if (rid == "legendary_resistance") c.legendary_pool = res.pool_id;   // Legendary Resistance: rules auto-spend on a failed save
        a.resources.push_back(res);
    }
    return std::nullopt;
}
// R-G7 wield model: equipment[] names a shield, or armor_class.note mentions one. An entry is a string, {"id": ...} or the
// character@4 form {"item": "srd51.item.shield"}; it is a shield when the id is "shield" or a namespaced id whose last
// '.'-segment is "shield" (sim does not load item@1 defs, so the item's category is not reachable here).
bool carries_shield(const Json& doc) {
    auto is_shield_id = [](const std::string& id) {
        const std::size_t dot = id.rfind('.');
        return (dot == std::string::npos ? id : id.substr(dot + 1)) == "shield";
    };
    if (auto eq = doc.find("equipment"); eq != doc.end() && eq->is_array())
        for (const Json& e : *eq) {
            if (is_shield_id(equipment_entry_id(e))) return true;
        }
    if (auto ac = doc.find("armor_class"); ac != doc.end() && ac->is_object()) {
        std::string note = ac->value("note", "");
        for (char& ch : note) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        if (note.find("shield") != std::string::npos) return true;
    }
    return false;
}

std::optional<std::string> check_art_root(std::string_view root, std::string_view pack_dir) {
    if (root.empty() || root.front() == '/' || root.find('\\') != std::string_view::npos || root.find("..") != std::string_view::npos)
        return "visual.art_root must be a pack-relative path under art/ with no '..'";
    if (root.size() < 5 || root.substr(0, 4) != "art/") return "visual.art_root must start with art/";
    for (char ch : root) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!(std::isalnum(c) || c == '_' || c == '.' || c == '/' || c == '-'))
            return "visual.art_root has an invalid character";
    }
    if (!pack_dir.empty()) {
        const std::filesystem::path dir = std::filesystem::path(std::string(pack_dir)) / std::string(root);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) return "visual.art_root '" + std::string(root) + "' does not exist";
    }
    return std::nullopt;
}

// Defaults when `visual` is absent: humanoid -> paperdoll; otherwise a stand-in bin from size.
// Gargantuan resolves to standin.gargantuan. Unbinned (empty kit) is only when no size maps.
// size_short is stored and not applied (kSizeShortRuntime is false).
// Kit id: visual.kit, else presentation.sprite, else paperdoll / standin.<standin_bin>.
std::optional<std::string> read_creature_visual(const Json& doc, CreatureSize size, std::string_view pack_dir, CreatureVisual& out) {
    CreatureVisual v;
    if (auto pres = doc.find("presentation"); pres != doc.end() && pres->is_object()) {
        if (auto sp = pres->find("sprite"); sp != pres->end()) {
            if (!sp->is_string() || sp->get<std::string>().empty()) return "presentation.sprite must be a non-empty string";
            v.sprite = sp->get<std::string>();
        }
    }
    bool kind_set = false, bin_set = false;
    std::string kind_s, bin_s, authored_kit;
    if (auto vis = doc.find("visual"); vis != doc.end()) {
        if (!vis->is_object()) return "visual must be an object";
        for (auto it = vis->begin(); it != vis->end(); ++it)
            if (it.key() != "kind" && it.key() != "kit" && it.key() != "standin_bin" && it.key() != "art_root" && it.key() != "size_short")
                return "visual: unknown key '" + it.key() + "'";
        if (auto k = vis->find("kind"); k != vis->end()) {
            if (!k->is_string()) return "visual.kind must be paperdoll or standin";
            kind_s = k->get<std::string>();
            if (kind_s != "paperdoll" && kind_s != "standin") return "visual.kind must be paperdoll or standin";
            kind_set = true;
        }
        if (auto kit = vis->find("kit"); kit != vis->end()) {
            if (!kit->is_string() || kit->get<std::string>().empty()) return "visual.kit must be a non-empty string";
            authored_kit = kit->get<std::string>();
        }
        if (auto b = vis->find("standin_bin"); b != vis->end()) {
            if (!b->is_string()) return "visual.standin_bin must be tiny, small, medium, large, huge, or gargantuan";
            bin_s = b->get<std::string>();
            if (bin_s != "tiny" && bin_s != "small" && bin_s != "medium" && bin_s != "large" && bin_s != "huge" &&
                bin_s != "gargantuan")
                return "visual.standin_bin must be tiny, small, medium, large, huge, or gargantuan";
            bin_set = true;
        }
        if (auto a = vis->find("art_root"); a != vis->end()) {
            if (!a->is_string()) return "visual.art_root must be a string";
            if (auto e = check_art_root(a->get<std::string>(), pack_dir)) return e;
            v.art_root = a->get<std::string>();
        }
        if (auto s = vis->find("size_short"); s != vis->end()) {
            if (!s->is_boolean()) return "visual.size_short must be a boolean";
            v.size_short = s->get<bool>();
            (void)kSizeShortRuntime;   // M1 applies plates / scale; M0 only stores the flag
        }
    }
    const bool humanoid = doc.value("type", "") == "humanoid";
    auto bin_of = [](CreatureSize s) -> const char* {
        switch (s) {
        case CreatureSize::Tiny: return "tiny";
        case CreatureSize::Small: return "small";
        case CreatureSize::Medium: return "medium";
        case CreatureSize::Large: return "large";
        case CreatureSize::Huge: return "huge";
        case CreatureSize::Gargantuan: return "gargantuan";
        default: return nullptr;
        }
    };
    if (kind_set && kind_s == "paperdoll") {
        v.kind = VisualKind::Paperdoll;
    } else if ((kind_set && kind_s == "standin") || bin_set) {
        if (bin_set) {
            v.kind = VisualKind::Standin;
            v.standin_bin = std::move(bin_s);
        } else if (const char* b = bin_of(size)) {
            v.kind = VisualKind::Standin;
            v.standin_bin = b;
        } else {
            v.kind = VisualKind::Unbinned;
        }
    } else if (humanoid) {
        v.kind = VisualKind::Paperdoll;
    } else if (const char* b = bin_of(size)) {
        v.kind = VisualKind::Standin;
        v.standin_bin = b;
    } else {
        v.kind = VisualKind::Unbinned;
    }
    if (!authored_kit.empty()) v.kit = std::move(authored_kit);
    else if (!v.sprite.empty()) v.kit = v.sprite;
    else if (v.kind == VisualKind::Paperdoll) v.kit = "paperdoll";
    else if (v.kind == VisualKind::Standin) v.kit = "standin." + v.standin_bin;
    out = std::move(v);
    return std::nullopt;
}

} // namespace

std::optional<rules5e::DamageType> damage_type_from_name(const std::string& s) { return damage_type(s); }
std::optional<rules5e::CreatureType> creature_type_from_name(const std::string& s) { return creature_type_of(s); }

std::optional<int> cr_x8_of(const Json& r) {
    if (r.is_number_integer()) {
        const int64_t v = r.get<int64_t>();
        if (v < 0 || v > 30) return std::nullopt;
        return int(v) * 8;
    }
    if (!r.is_string()) return std::nullopt;
    const std::string t = r.get<std::string>();
    if (t == "0") return 0;
    if (t == "1/8") return 1;
    if (t == "1/4") return 2;
    if (t == "1/2") return 4;
    if (t.empty() || t.size() > 2 || t.find_first_not_of("0123456789") != std::string::npos) return std::nullopt;
    const int v = std::stoi(t);
    if (v > 30) return std::nullopt;
    return v * 8;
}

// Proficiency-granting race traits. They are not class features, but they grant a proficiency the
// ghost does not keep (CONTENT_CONVENTIONS §59). The ids are the SRD trait ids; a renamed trait is
// not on this list and is not blocked.
constexpr const char* kProficiencyRaceTraits[] = {"dwarven_combat_training", "elf_weapon_training", "stonecunning"};

namespace {
bool feature_is_class(const FeatureDecl& f, const std::string& schema_type) {
    if (schema_type != "character" || f.origin_invalid) return false;
    const std::string origin = f.origin.empty() ? "class" : f.origin;
    return origin == "class";
}

bool feature_live(const FeatureDecl& f, uint32_t declared) {
    if (f.effect.is_object() && f.effect.value("inert", false)) return false;
    if (declared != 0 && declared < 4 &&
        (f.kind == "extra_attack" || f.kind == "half_proficiency" || f.kind == "bonus_action_grant"))
        return false;
    return true;
}

// Record the body's statistics with class-origin baked numbers removed. A split that is not exact
// sets possession_unsupported; the file still loads, and begin_possession refuses that host.
void note_possession_class_base(rules5e::Combatant& c, const std::vector<FeatureDecl>& feats, const Json& doc,
                                const std::string& schema_type, uint32_t declared, const FeatureRegistry& reg,
                                const std::vector<const Json*>& attack_actions) {
    if (schema_type != "character") return;
    rules5e::Combatant::PossessionClassBase base;
    base.attacks_per_action = c.attacks_per_action;
    base.half_proficiency = c.half_proficiency;
    base.bonus_action_grants = c.bonus_action_grants;
    base.save_advantages = c.save_advantages;
    base.triggers = c.triggers;
    base.bonus_attacks = c.bonus_attacks;
    base.bonus_action_costs = c.bonus_action_costs;
    base.attacks = c.attacks;
    base.reactions = c.reactions;
    base.spell_mods = c.spell_mods;
    base.thieves_tools = false;
    base.evasion = c.evasion;
    base.reckless_attack = c.reckless_attack;
    base.great_weapon_fighting = c.great_weapon_fighting;
    base.sculpt_spells = c.sculpt_spells;
    base.has_heal_bonus = c.has_heal_bonus;
    base.heal_bonus_per_level = c.heal_bonus_per_level;
    base.ac = c.ac;
    base.attack_bonus_melee = c.attack_bonus_melee;
    base.attack_bonus_ranged = c.attack_bonus_ranged;
    base.crit_min = c.crit_min;
    base.heal_bonus_flat = c.heal_bonus_flat;
    base.speed_ft = c.speed_ft;
    base.climb_ft = c.climb_ft;
    base.metamagic_known = c.metamagic_known;
    bool any = false;
    auto refuse = [&](const char* feature = "class feature") {
        c.possession_unsupported = true;
        c.possession_refuse = std::string("possessed: unsupported host: ") + feature;
    };

    uint8_t from_class = 1, from_other = 1;
    bool saw_extra = false;
    for (const auto& f : feats) {
        if (f.kind != "extra_attack" || !feature_live(f, declared)) continue;
        const auto n = f.effect.find("attacks_per_action");
        if (n == f.effect.end() || !n->is_number_integer()) { refuse(); return; }
        const int v = int(n->get<int64_t>());
        saw_extra = true;
        if (feature_is_class(f, schema_type)) from_class = std::max<uint8_t>(from_class, uint8_t(v));
        else from_other = std::max<uint8_t>(from_other, uint8_t(v));
    }
    if (saw_extra) {
        const uint8_t expect = std::max(from_class, from_other);
        if (c.attacks_per_action != expect) { refuse(); return; }
        if (from_class > from_other) { base.attacks_per_action = from_other; any = true; }
    }

    uint8_t class_half = 0, other_half = 0;
    for (const auto& f : feats) {
        if (f.kind != "half_proficiency" || !feature_live(f, declared)) continue;
        uint32_t on = 0;
        const auto o = f.effect.find("on");
        if (o == f.effect.end() || !o->is_array()) { refuse(); return; }
        for (const Json& x : *o) {
            const std::string s = x.is_string() ? x.get<std::string>() : "";
            if (s == "checks") on |= 1u;
            else if (s == "initiative") on |= 2u;
            else { refuse(); return; }
        }
        if (feature_is_class(f, schema_type)) class_half = uint8_t(class_half | on);
        else other_half = uint8_t(other_half | on);
    }
    if (class_half != 0) {
        if ((c.half_proficiency & class_half) != class_half) { refuse(); return; }
        base.half_proficiency = uint8_t((c.half_proficiency & ~class_half) | other_half);
        any = true;
    }

    uint32_t class_grants = 0, other_grants = 0;
    for (const auto& f : feats) {
        if (f.kind != "bonus_action_grant" || !feature_live(f, declared)) continue;
        const auto acts = f.effect.find("actions");
        if (acts == f.effect.end() || !acts->is_array()) { refuse(); return; }
        uint32_t bits = 0;
        for (const Json& v : *acts) {
            const std::string s = v.is_string() ? v.get<std::string>() : "";
            rules5e::ActionKind k;
            if (s == "dash") k = rules5e::ActionKind::Dash;
            else if (s == "disengage") k = rules5e::ActionKind::Disengage;
            else if (s == "hide") k = rules5e::ActionKind::Hide;
            else if (s == "dodge") k = rules5e::ActionKind::Dodge;
            else if (s == "use_object") k = rules5e::ActionKind::UseObject;
            else { refuse(); return; }
            bits |= rules5e::bit(k);
        }
        if (feature_is_class(f, schema_type)) class_grants |= bits;
        else other_grants |= bits;
    }
    if (class_grants != 0) {
        if ((c.bonus_action_grants & class_grants) != class_grants) { refuse(); return; }
        base.bonus_action_grants = (c.bonus_action_grants & ~class_grants) | other_grants;
        std::erase_if(base.bonus_action_costs, [&](const rules5e::BonusActionCost& cost) {
            return (class_grants & rules5e::bit(cost.kind)) != 0 && (other_grants & rules5e::bit(cost.kind)) == 0;
        });
        any = true;
    }

    std::vector<rules5e::SaveAdvantage> drop;
    for (const auto& f : feats) {
        if (!feature_is_class(f, schema_type) || f.kind != "apply_modifier" || !feature_live(f, declared)) continue;
        if (!f.effect.value("passive", false)) continue;
        const auto ao = f.effect.find("advantage_on");
        const auto w = f.effect.find("when");
        if (ao == f.effect.end() || w == f.effect.end() || !w->is_object()) { refuse(); return; }
        static const char* abs[] = {"str", "dex", "con", "int", "wis", "cha"};
        static const char* conds[] = {"blinded", "charmed", "deafened", "frightened", "grappled", "incapacitated",
                                      "invisible", "paralyzed", "petrified", "poisoned", "prone", "restrained",
                                      "stunned", "unconscious", "exhaustion"};
        const std::string save = w->value("save", "");
        int which = -1;
        for (int i = 0; i < 6; ++i) if (save == abs[i]) which = i;
        if (which < 0) { refuse(); return; }
        rules5e::SaveAdvantage sa;
        sa.ability = rules5e::Ability(which);
        if (auto ss = w->find("source_seen"); ss != w->end() && ss->is_boolean()) sa.source_seen = ss->get<bool>();
        if (auto nc = w->find("not_conditions"); nc != w->end() && nc->is_array()) {
            for (const Json& x : *nc) {
                const std::string s = x.is_string() ? x.get<std::string>() : "";
                int k = -1;
                for (int i = 0; i < 15; ++i) if (s == conds[i]) k = i;
                if (k < 0) { refuse(); return; }
                sa.not_conditions |= rules5e::bit(rules5e::Condition(k));
            }
        }
        drop.push_back(sa);
    }
    for (const auto& sa : drop) {
        auto it = std::find_if(base.save_advantages.begin(), base.save_advantages.end(), [&](const rules5e::SaveAdvantage& o) {
            return o.ability == sa.ability && o.source_seen == sa.source_seen && o.not_conditions == sa.not_conditions;
        });
        if (it == base.save_advantages.end()) { refuse(); return; }
        base.save_advantages.erase(it);
        any = true;
    }

    std::vector<uint32_t> class_owners;
    for (const auto& f : feats)
        if (feature_is_class(f, schema_type) && f.kind == "on_event" && feature_live(f, declared))
            class_owners.push_back(rules5e::spell_id_of(f.id));
    if (!class_owners.empty()) {
        const auto before = base.triggers.size();
        std::erase_if(base.triggers, [&](const rules5e::Trigger& t) {
            return std::find(class_owners.begin(), class_owners.end(), t.owner_id) != class_owners.end();
        });
        if (base.triggers.size() == before) { refuse(); return; }
        any = true;
    }

    auto class_feature = [&](const char* id) {
        for (const auto& f : feats)
            if (f.id == id && feature_is_class(f, schema_type) && feature_live(f, declared)) return true;
        return false;
    };
    {
        std::vector<std::string> drop_names;
        if (class_feature("martial_arts")) drop_names.push_back("martial_arts");
        if (class_feature("flurry_of_blows")) drop_names.push_back("flurry_of_blows");
        if (class_feature("frenzy")) drop_names.push_back("frenzy");
        for (const auto& f : feats)
            if (feature_is_class(f, schema_type) && f.kind == "bonus_attack" && feature_live(f, declared))
                drop_names.push_back(f.id);
        if (!drop_names.empty()) {
            const std::string aid = doc.value("id", "");
            const auto before = base.bonus_attacks.size();
            std::erase_if(base.bonus_attacks, [&](const rules5e::BonusAttack& b) {
                for (const auto& name : drop_names)
                    if (b.id == rules5e::spell_id_of(aid + "#bonus#" + name)) return true;
                return false;
            });
            if (base.bonus_attacks.size() == before) { refuse(); return; }
            any = true;
        }
    }
    if (class_feature("two_weapon_fighting")) {
        for (auto& b : base.bonus_attacks) {
            if (!b.different_weapon || b.has_damage) continue;
            if (b.attack_index >= c.attacks.size()) { refuse(); return; }
            b.has_damage = true;
            b.damage = c.attacks[b.attack_index].damage;
            b.damage.bonus = 0;
            any = true;
        }
    }

    for (const auto& f : feats) {
        if (!feature_is_class(f, schema_type) || f.kind != "damage_bonus" || !feature_live(f, declared)) continue;
        const auto amount = f.effect.find("amount");
        if (amount == f.effect.end() || !amount->is_number_integer()) { refuse(); return; }
        const int add = int(amount->get<int64_t>());
        const std::string cond = f.effect.value("condition", "");
        const ActionPredicate* pred = cond.empty() ? nullptr : reg.condition(cond);
        if (!cond.empty() && !pred) { refuse(); return; }
        bool hit = false;
        for (std::size_t i = 0; i < base.attacks.size() && i < attack_actions.size(); ++i) {
            if (pred && !(*pred)(doc, *attack_actions[i])) continue;
            if (int(base.attacks[i].damage.bonus) < add) { refuse(); return; }
            base.attacks[i].damage.bonus = int16_t(int(base.attacks[i].damage.bonus) - add);
            hit = true;
        }
        if (!hit) { refuse(); return; }
        any = true;
    }

    if (c.thieves_tools) { base.thieves_tools = false; any = true; }

    auto class_level = [&](const char* name) {
        int lvl = 0;
        for (const Json& k : doc.value("classes", Json::array()))
            if (k.is_object() && k.value("class", "") == name) lvl += k.value("level", 0);
        return lvl;
    };
    const int dex = rules5e::modifier(c.abilities, rules5e::Ability::Dex);
    const int str = rules5e::modifier(c.abilities, rules5e::Ability::Str);
    const int con = rules5e::modifier(c.abilities, rules5e::Ability::Con);
    const int wis = rules5e::modifier(c.abilities, rules5e::Ability::Wis);
    if (class_feature("unarmored_defense") && c.worn_armor == 0) {
        const bool barb = class_level("barbarian") > 0;
        const bool monk = class_level("monk") > 0 && !c.worn_shield;
        if (barb) {
            const int shield = c.worn_shield ? 2 : 0;
            if (int(c.ac) != 10 + dex + con + shield) { refuse(); return; }
            base.ac = int8_t(10 + dex + shield);
            any = true;
        } else if (monk) {
            if (int(c.ac) != 10 + dex + wis) { refuse(); return; }
            base.ac = int8_t(10 + dex);
            any = true;
        } else { refuse(); return; }
    }
    int speed_bonus = 0;
    if (class_feature("fast_movement") && c.worn_armor != 4) speed_bonus += 10;
    if (class_feature("unarmored_movement") && c.worn_armor == 0 && !c.worn_shield) {
        const int lvl = class_level("monk");
        if (lvl >= 18) speed_bonus += 30;
        else if (lvl >= 14) speed_bonus += 25;
        else if (lvl >= 10) speed_bonus += 20;
        else if (lvl >= 6) speed_bonus += 15;
        else if (lvl >= 2) speed_bonus += 10;
    }
    if (speed_bonus != 0) {
        if (int(c.speed_ft) < speed_bonus || (int(c.speed_ft) - speed_bonus) % 5 != 0) { refuse(); return; }
        base.speed_ft = uint8_t(int(c.speed_ft) - speed_bonus);
        any = true;
    }
    if (class_feature("martial_arts")) {
        const int lvl = std::max(1, class_level("monk"));
        const int die = lvl >= 17 ? 10 : lvl >= 11 ? 8 : lvl >= 5 ? 6 : 4;
        bool hit = false;
        for (std::size_t i = 0; i < base.attacks.size() && i < attack_actions.size(); ++i) {
            const Json& act = *attack_actions[i];
            bool unarmed = false;
            if (auto p = act.find("properties"); p != act.end() && p->is_array())
                for (const Json& x : *p) unarmed = unarmed || (x.is_string() && x.get<std::string>() == "unarmed");
            if (!unarmed) continue;
            auto& at = base.attacks[i];
            if (int(at.damage.count) != 1 || int(at.damage.sides) != die) { refuse(); return; }
            const int pb = int(c.proficiency_bonus);
            const int used = std::max(str, dex);
            if (int(at.damage.bonus) != used || (int(at.to_hit) != used + pb && int(at.to_hit) != used)) { refuse(); return; }
            at.damage.count = 0;
            at.damage.sides = 0;
            at.damage.bonus = int16_t(1 + str);
            at.to_hit = int8_t(str + (int(at.to_hit) == used + pb ? pb : 0));
            at.ability_used = int8_t(rules5e::Ability::Str);
            if (int(at.to_hit) == str + pb) at.pb_in_to_hit = int8_t(pb);
            else if (int(at.to_hit) == str) at.pb_in_to_hit = 0;
            hit = true;
        }
        if (!hit) { refuse(); return; }
        any = true;
    }
    auto clear_flag = [&](const char* kind, bool live, bool& slot) {
        bool klass = false, other = false;
        for (const auto& f : feats) {
            if (f.kind != kind || !feature_live(f, declared)) continue;
            if (feature_is_class(f, schema_type)) klass = true;
            else other = true;
        }
        if (!klass) return;
        if (other || !live) { refuse(kind); return; }
        slot = false;
        any = true;
    };
    clear_flag("evasion", c.evasion, base.evasion);
    clear_flag("reckless_attack", c.reckless_attack, base.reckless_attack);
    clear_flag("great_weapon_fighting", c.great_weapon_fighting, base.great_weapon_fighting);
    clear_flag("sculpt_spells", c.sculpt_spells, base.sculpt_spells);
    if (c.possession_unsupported) return;
    int melee_class = 0, ranged_class = 0, melee_other = 0, ranged_other = 0;
    for (const auto& f : feats) {
        if (f.kind != "attack_bonus" || !feature_live(f, declared)) continue;
        const auto amt = f.effect.find("amount");
        const std::string which = f.effect.value("attacks", "");
        if (amt == f.effect.end() || !amt->is_number_integer() || (which != "melee" && which != "ranged")) {
            refuse("attack_bonus"); return;
        }
        int& slot = feature_is_class(f, schema_type) ? (which == "ranged" ? ranged_class : melee_class)
                                                     : (which == "ranged" ? ranged_other : melee_other);
        slot += int(amt->get<int64_t>());
    }
    if (melee_class || ranged_class) {
        if (int(c.attack_bonus_melee) != melee_class + melee_other || int(c.attack_bonus_ranged) != ranged_class + ranged_other) {
            refuse("attack_bonus"); return;
        }
        base.attack_bonus_melee = int8_t(melee_other);
        base.attack_bonus_ranged = int8_t(ranged_other);
        any = true;
    }
    int crit_class = 20, crit_other = 20;
    bool saw_crit = false;
    for (const auto& f : feats) {
        if (f.kind != "crit_range" || !feature_live(f, declared)) continue;
        const int m = f.effect.value("min", 0);
        if (m < 2 || m > 20) { refuse("crit_range"); return; }
        saw_crit = true;
        if (feature_is_class(f, schema_type)) crit_class = std::min(crit_class, m);
        else crit_other = std::min(crit_other, m);
    }
    if (saw_crit) {
        const int expect = std::min(crit_class, crit_other);
        if (int(c.crit_min) != expect) { refuse("crit_range"); return; }
        if (crit_class < 20) { base.crit_min = int8_t(crit_other); any = true; }
    }
    if (class_feature("metamagic")) {
        if (c.metamagic_known == 0) { refuse("metamagic"); return; }
        base.metamagic_known = 0;
        any = true;
    }
    int heal_class = 0, heal_other = 0;
    bool heal_class_per = false, heal_other_per = false, saw_heal = false;
    for (const auto& f : feats) {
        if (f.kind != "heal_bonus" || !feature_live(f, declared)) continue;
        const auto pl = f.effect.find("per_spell_level");
        if (pl == f.effect.end() || !pl->is_boolean()) { refuse("heal_bonus"); return; }
        int flat = 0;
        if (auto fl = f.effect.find("flat"); fl != f.effect.end()) {
            if (!fl->is_number_integer()) { refuse("heal_bonus"); return; }
            flat = int(fl->get<int64_t>());
        }
        if (feature_is_class(f, schema_type)) { heal_class += flat; heal_class_per = heal_class_per || pl->get<bool>(); saw_heal = true; }
        else { heal_other += flat; heal_other_per = heal_other_per || pl->get<bool>(); }
    }
    if (saw_heal) {
        if (int(c.heal_bonus_flat) != heal_class + heal_other || c.heal_bonus_per_level != (heal_class_per || heal_other_per)) {
            refuse("heal_bonus"); return;
        }
        base.heal_bonus_flat = int8_t(heal_other);
        base.heal_bonus_per_level = heal_other_per;
        base.has_heal_bonus = heal_other != 0 || heal_other_per;
        any = true;
    }
    for (const auto& f : feats) {
        if (!feature_is_class(f, schema_type) || f.kind != "spell_mod" || !feature_live(f, declared)) continue;
        const auto sp = f.effect.find("spell");
        if (sp == f.effect.end() || !sp->is_string()) { refuse("spell_mod"); return; }
        rules5e::SpellMod want;
        want.spell_id = rules5e::spell_id_of(sp->get<std::string>());
        if (auto ab = f.effect.find("damage_bonus_ability"); ab != f.effect.end() && ab->is_string()) {
            static const char* names[] = {"str", "dex", "con", "int", "wis", "cha"};
            const std::string s = ab->get<std::string>();
            for (uint8_t i = 0; i < 6; ++i) if (s == names[i]) want.damage_ability = i;
        }
        if (auto push = f.effect.find("on_hit_push_ft"); push != f.effect.end() && push->is_number_integer())
            want.push_ft = uint16_t(push->get<int>());
        auto it = std::find_if(base.spell_mods.begin(), base.spell_mods.end(), [&](const rules5e::SpellMod& m) {
            return m.spell_id == want.spell_id && m.damage_ability == want.damage_ability && m.push_ft == want.push_ft;
        });
        if (it == base.spell_mods.end()) { refuse(f.id.c_str()); return; }
        base.spell_mods.erase(it);
        any = true;
    }
    if (auto rs = doc.find("reactions"); rs != doc.end() && rs->is_array() && !rs->empty()) {
        const std::string aid = doc.value("id", "");
        std::vector<uint32_t> reaction_ids;
        for (const Json& r : *rs) {
            if (!r.is_object() || !r.contains("id") || !r["id"].is_string()) { refuse("reaction"); return; }
            reaction_ids.push_back(rules5e::spell_id_of(aid + "#" + r["id"].get<std::string>()));
        }
        const auto before = base.reactions.size();
        std::erase_if(base.reactions, [&](const rules5e::Reaction& r) {
            return std::find(reaction_ids.begin(), reaction_ids.end(), r.id) != reaction_ids.end();
        });
        if (base.reactions.size() == before) { refuse("reaction"); return; }
        any = true;
    }
    if (class_feature("second_story_work")) {
        if (c.climb_ft == 0 || c.climb_ft != c.speed_ft) { refuse("second_story_work"); return; }
        base.climb_ft = 0;
        any = true;
    }
    if (class_feature("draconic_resilience")) {
        if (c.worn_armor == 0) {
            if (int(c.ac) != 13 + dex) { refuse("draconic_resilience"); return; }
            base.ac = int8_t(10 + dex);
            any = true;
        }
        const int sorc = class_level("sorcerer");
        if (sorc >= 1) { c.possession_hp_bonus = int16_t(sorc); any = true; }
    }
    if (c.possession_unsupported) return;
    base.ac_delta = int8_t(std::clamp(int(c.ac) - int(base.ac), -128, 127));
    base.speed_delta = int8_t(std::clamp(int(c.speed_ft) - int(base.speed_ft), -128, 127));
    const auto natk = std::min(c.attacks.size(), base.attacks.size());
    base.attack_hit_delta.assign(natk, 0);
    base.attack_dmg_delta.assign(natk, 0);
    for (std::size_t i = 0; i < natk; ++i) {
        base.attack_hit_delta[i] = int8_t(std::clamp(int(c.attacks[i].to_hit) - int(base.attacks[i].to_hit), -128, 127));
        base.attack_dmg_delta[i] = int16_t(std::clamp(int(c.attacks[i].damage.bonus) - int(base.attacks[i].damage.bonus), -32768, 32767));
    }
    if (any) c.possession_class_base = std::move(base);
}

// D4(f) usage kinds. per_rest and per_day are the limited-use pools. recharge is the ActionUse row.
// pool names a resources[] pool. All four are registered for the slot's own archetype only.
bool change_shape_limited_usage(const Json& node) {
    if (node.is_object()) {
        if (auto u = node.find("usage"); u != node.end() && u->is_object()) {
            const std::string uk = u->value("kind", "");
            if (uk == "per_rest" || uk == "per_day" || uk == "recharge" || uk == "pool") return true;
        }
        for (auto it = node.begin(); it != node.end(); ++it)
            if (change_shape_limited_usage(it.value())) return true;
    } else if (node.is_array()) {
        for (const Json& x : node)
            if (change_shape_limited_usage(x)) return true;
    }
    return false;
}

void note_change_shape_pool_facts(Archetype& a, const Json& doc) {
    if (!a.spell_ids.empty() || !a.innate_spell_ids.empty()) a.pool_spellcasting = true;
    for (const auto& f : a.features) {
        if (f.id == "spellcasting" || f.id == "innate_spellcasting") a.pool_spellcasting = true;
        // D4(f), the same reason as the Parry exclusion: a printed capability MERGE would drop or over-grant.
        // bonus_action_grant, aggressive, and reckless_attack live outside FormStats, so the form loses them.
        if (f.kind == "bonus_action_grant" || f.kind == "aggressive" || f.kind == "reckless_attack")
            a.pool_uncarried = true;
    }
    // Every usage object on the document: traits, actions, reactions, and nested effects. A recharge
    // row, a per-rest / per-day use, or a usage that names a pool is registered only for the slot's
    // own archetype. MERGE does not register it, so the use would be unlimited or lost. A resources[]
    // pool is the same row even when no usage names it yet. A category, not a list of ids.
    if (change_shape_limited_usage(doc)) a.pool_uncarried = true;
    if (auto rs = doc.find("resources"); rs != doc.end() && rs->is_array() && !rs->empty()) a.pool_uncarried = true;
    auto bite_text = [](std::string s) {
        for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return s.find("bite") != std::string::npos;
    };
    auto nonempty = [&](const char* key) {
        auto it = doc.find(key);
        return it != doc.end() && it->is_array() && !it->empty();
    };
    if (nonempty("reactions") || nonempty("bonus_actions")) a.pool_nonattack = true;
    if (auto acts = doc.find("actions"); acts != doc.end() && acts->is_array())
        for (const Json& act : *acts) {
            if (!act.is_object()) { a.pool_nonattack = true; continue; }
            const std::string k = act.value("kind", "");
            if (k != "melee_weapon_attack" && k != "ranged_weapon_attack" && k != "multiattack") a.pool_nonattack = true;
            if (bite_text(act.value("id", "")) || bite_text(act.value("name", ""))) a.pool_bite = true;
        }
}

bool change_shape_type_ok(rules5e::CreatureType t, const std::vector<std::string>& types) {
    const char* name = t == rules5e::CreatureType::Humanoid ? "humanoid" : t == rules5e::CreatureType::Beast ? "beast" : nullptr;
    return name && std::find(types.begin(), types.end(), name) != types.end();
}

bool change_shape_excluded(const Archetype& o) {
    return o.pool_spellcasting || o.pool_shapechanger || o.swarm || o.pool_nonattack || o.pool_bite || o.pool_uncarried;
}

// Dragon REPLACE pool. Not the couatl filter: bite, reactions, bonus actions, and legendary
// actions of the form stay eligible. Drop only what REPLACE cannot run honestly: spellcasting
// (FormStats carries no slots), a nested form feature, the swarm tag (occupancy reads the slot
// archetype), a save_effect or attack_effect the slot does not register for a form, and a
// compiled trait FormStats does not copy (relentless and the other pool_uncarried rows).
bool dragon_change_shape_excluded(const Archetype& o) {
    if (o.pool_spellcasting || o.pool_shapechanger || o.swarm) return true;
    if (!o.save_actions.empty()) return true;
    if (o.pool_uncarried) return true;
    return false;
}

// `all` is id byte order of the monsters loaded into this library (std::map order, the Polymorph
// precedent). A different loaded set is a different order, and a later id's index can move.
std::vector<std::string> change_shape_pool_ids(const Archetype& owner, const std::vector<const Archetype*>& all,
                                              const Archetype::FormFeature& ff) {
    std::vector<std::string> ids;
    for (const Archetype* o : all) {
        if (o->schema_type != "monster" || o->cr_x8 < 0 || o->cr_x8 > owner.cr_x8) continue;
        if (!change_shape_type_ok(o->base.creature_type, ff.select_types)) continue;
        if (ff.sub_kind == Archetype::FormSubKind::ChangeShapeReplace) {
            if (dragon_change_shape_excluded(*o)) continue;
        } else if (change_shape_excluded(*o)) {
            continue;
        }
        ids.push_back(o->id);
    }
    return ids;
}

std::vector<const Archetype*> library_plus(const std::map<std::string, Archetype>& by_id, const Archetype* extra) {
    std::vector<const Archetype*> all;
    bool replaced = false;
    for (const auto& [id, arch] : by_id) {
        if (extra && id == extra->id) { all.push_back(extra); replaced = true; }
        else all.push_back(&arch);
    }
    if (extra && !replaced) {
        auto it = std::lower_bound(all.begin(), all.end(), extra,
                                   [](const Archetype* x, const Archetype* y) { return x->id < y->id; });
        all.insert(it, extra);
    }
    return all;
}
}  // namespace

std::optional<std::string> ContentLibrary::change_shape_pool_error(const Archetype& candidate) const {
    const auto all = library_plus(by_id_, &candidate);
    auto over = [&](const Archetype& owner) -> std::optional<std::string> {
        for (const auto& [fid, ff] : owner.form_features) {
            (void)fid;
            if (!ff.select_pool || (ff.sub_kind != Archetype::FormSubKind::ChangeShapeMerge &&
                                    ff.sub_kind != Archetype::FormSubKind::ChangeShapeReplace))
                continue;
            if (change_shape_pool_ids(owner, all, ff).size() > 255) {
                // `candidate` is the document this add() refuses. `owner` is the selector whose pool
                // overflowed (the same id when the selector itself is the 256th).
                return candidate.id + ": change_shape: " + owner.id + " would have more than 255 forms";
            }
        }
        return std::nullopt;
    };
    if (auto e = over(candidate)) return e;
    for (const Archetype* o : all)
        if (o != &candidate)
            if (auto e = over(*o)) return e;
    return std::nullopt;
}

void ContentLibrary::commit_change_shape_pools() {
    std::vector<const Archetype*> all;
    for (const auto& [id, arch] : by_id_) { (void)id; all.push_back(&arch); }
    for (auto& [id, owner] : by_id_) {
        (void)id;
        for (auto& [fid, ff] : owner.form_features) {
            if (!ff.select_pool || (ff.sub_kind != Archetype::FormSubKind::ChangeShapeMerge &&
                                    ff.sub_kind != Archetype::FormSubKind::ChangeShapeReplace))
                continue;
            ff.forms = change_shape_pool_ids(owner, all, ff);
            if (auto spec = owner.feature_specs.find(fid); spec != owner.feature_specs.end())
                spec->second.form_choices = static_cast<uint8_t>(ff.forms.size());
        }
    }
}

// monster@7 shares_recharge_with: the follower's usage_key is the leader SpellDef id. The follower
// registers no ActionUse row. The leader must be another action of this creature, with the same
// recharge min, and must not itself be a follower. 0 usage_key stays "own id".
std::optional<std::string> link_shared_recharge(const std::string& arch, const Json& doc, const std::string& schema_type,
                                                uint32_t declared, Archetype& a, std::vector<rules5e::SpellDef>& synth) {
    if (!doc.contains("actions") || !doc["actions"].is_array()) return std::nullopt;
    const bool at7 = schema_type == "monster" && (declared == 0 || declared >= 7);
    struct Link { std::string follower; std::string leader; };
    std::vector<Link> links;
    std::map<std::string, int> index;
    const Json& actions = doc["actions"];
    for (std::size_t i = 0; i < actions.size(); ++i) {
        const Json& act = actions[i];
        if (!act.is_object()) continue;
        const std::string id = act.value("id", "");
        if (!id.empty() && !index.count(id)) index.emplace(id, int(i));
        if (!act.contains("shares_recharge_with")) continue;
        if (!at7) return arch + ": action '" + id + "': shares_recharge_with needs a monster@7 file";
        const Json& raw = act["shares_recharge_with"];
        if (!raw.is_string() || raw.get<std::string>().empty())
            return arch + ": action '" + id + "': shares_recharge_with must name an action";
        links.push_back({id, raw.get<std::string>()});
    }
    if (links.empty()) return std::nullopt;
    std::set<std::string> followers;
    for (const auto& ln : links) followers.insert(ln.follower);
    auto recharge_min = [](const Json& act) -> int {
        const auto u = act.find("usage");
        if (u == act.end() || !u->is_object() || u->value("kind", "") != "recharge") return -1;
        if (!u->contains("min") || !(*u)["min"].is_number_integer()) return -1;
        return (*u)["min"].get<int>();
    };
    for (const auto& ln : links) {
        const auto lit = index.find(ln.leader);
        if (lit == index.end())
            return arch + ": action '" + ln.follower + "': shares_recharge_with '" + ln.leader + "' is not an action of this creature";
        if (followers.count(ln.leader))
            return arch + ": action '" + ln.follower + "': shares_recharge_with '" + ln.leader + "' is itself a follower";
        const auto fit = index.find(ln.follower);
        if (fit == index.end()) continue;
        const int sm = recharge_min(actions[std::size_t(fit->second)]);
        const int lm = recharge_min(actions[std::size_t(lit->second)]);
        if (sm < 2 || sm != lm)
            return arch + ": action '" + ln.follower + "': shares_recharge_with '" + ln.leader + "' must have the same recharge";
        Archetype::SaveAction* sa = nullptr;
        const Archetype::SaveAction* leader = nullptr;
        for (auto& sact : a.save_actions) {
            if (sact.id == ln.follower) sa = &sact;
            if (sact.id == ln.leader) leader = &sact;
        }
        if (!sa || !leader || sa->usage_kind != 1 || leader->usage_kind != 1)
            return arch + ": action '" + ln.follower + "': shares_recharge_with '" + ln.leader + "' must have the same recharge";
        rules5e::SpellDef* fd = nullptr;
        const rules5e::SpellDef* ld = nullptr;
        for (auto& d : synth) {
            if (d.id == sa->spell_id) fd = &d;
            if (d.id == leader->spell_id) ld = &d;
        }
        if (!fd || !ld || fd->usage_kind != 1 || ld->usage_kind != 1 || fd->recharge_min != ld->recharge_min)
            return arch + ": action '" + ln.follower + "': shares_recharge_with '" + ln.leader + "' must have the same recharge";
        sa->usage_key = leader->spell_id;
        sa->recharge_follower = true;
        fd->usage_key = leader->spell_id;
        fd->repeat_save_follows_magical = true;   // the effect path copies magical; other spells stay default
    }
    return std::nullopt;
}

std::optional<std::string> ContentLibrary::add(const Json& doc, const std::string& schema_type, const std::string& pack_id,
                                                 uint32_t declared_version, std::string_view pack_dir) {
    Archetype a;
    a.id = doc.value("id", "");
    if (a.id.empty()) return "stat block without id";
    a.schema_type = schema_type;
    a.pack_id = pack_id;
    rules5e::Combatant& c = a.base;
    static const char* ab[] = {"str", "dex", "con", "int", "wis", "cha"};
    const Json& abil = doc.at("abilities");
    for (int i = 0; i < 6; ++i) c.abilities.score[std::size_t(i)] = int8_t(geti(abil, ab[i], 10));
    c.ac = int8_t(geti(doc.at("armor_class"), "value"));
    c.hp = c.hp_max = int16_t(geti(doc.at("hit_points"), "average"));
    c.speed_ft = uint8_t(geti(doc.at("speed"), "walk"));
    // R-G12 (7.2q): facts build_form checks (CR, fly / swim speeds, character level). Data only: nothing reads them unless a
    // transform is requested.
    a.fly_ft = uint16_t(std::max(0, geti(doc.at("speed"), "fly", 0)));
    a.swim_ft = uint16_t(std::max(0, geti(doc.at("speed"), "swim", 0)));
    // feat/move-modes: the rules' movement modes (fly / swim / climb speeds, hover).
    // speed.burrow is the same feet field on the combatant (0 = none, clamped like climb). Data only: not a move mode.
    c.fly_ft = uint8_t(std::min<int>(255, a.fly_ft));
    c.swim_ft = uint8_t(std::min<int>(255, a.swim_ft));
    c.climb_ft = uint8_t(std::clamp(geti(doc.at("speed"), "climb", 0), 0, 255));
    c.burrow_ft = uint8_t(std::clamp(geti(doc.at("speed"), "burrow", 0), 0, 255));
    if (auto hv = doc.at("speed").find("hover"); hv != doc.at("speed").end() && hv->is_boolean()) c.hover = hv->get<bool>();
    // altitude PR3: SRD Flyby is a descriptive monster trait (traits[].id == "flyby", no effect object needed).
    // B9: Air Form / Water Form are the same shape. Either id sets enter_hostile_space (CONTENT_CONVENTIONS §39).
    if (auto ts = doc.find("traits"); ts != doc.end() && ts->is_array())
        for (const Json& t : *ts)
            if (t.is_object()) {
                const std::string id = t.value("id", "");
                if (id == "flyby") c.flyby = true;
                if (id == "air_form" || id == "water_form") c.enter_hostile_space = true;
                // Phase 2: optional leap on the trait, the then_fly pattern (no schema bump). Older files omit it.
                if (auto lp = t.find("leap"); lp != t.end()) {
                    if (!lp->is_object()) return a.id + ": leap must be an object";
                    if (c.leap.long_ft != 0 || c.leap.high_ft != 0) return a.id + ": leap: one trait";
                    auto feet = [&](const char* key) -> std::optional<int> {
                        if (!lp->contains(key)) return 0;
                        if (!(*lp)[key].is_number_integer()) return std::nullopt;
                        return (*lp)[key].get<int>();
                    };
                    const auto lo = feet("long_ft");
                    const auto hi = feet("high_ft");
                    if (!lo || !hi) return a.id + ": leap distances must be integers";
                    auto ok_ft = [](int v) { return v >= 0 && v <= 120 && v % 5 == 0; };
                    if (!ok_ft(*lo) || !ok_ft(*hi)) return a.id + ": leap distances must be 0..120, a multiple of 5";
                    if (*lo == 0 && *hi == 0) return a.id + ": leap needs long_ft or high_ft";
                    if (lp->contains("needs_run") && !(*lp)["needs_run"].is_boolean())
                        return a.id + ": leap needs_run must be a boolean";
                    c.leap.long_ft = uint8_t(*lo);
                    c.leap.high_ft = uint8_t(*hi);
                    c.leap.needs_run = lp->value("needs_run", false);
                }
            }
    if (auto ch = doc.find("challenge"); ch != doc.end() && ch->is_object())
        if (auto rt = ch->find("rating"); rt != ch->end())
            if (auto x = cr_x8_of(*rt)) a.cr_x8 = int16_t(*x);
    a.base.cr8 = a.cr_x8;   // 7.2v Destroy Undead reads Combatant::cr8 (-1 = no challenge rating)
    if (schema_type == "character") {
        int lv = 0;
        for (const Json& k : doc.value("classes", Json::array()))
            if (k.is_object()) lv += std::max(0, geti(k, "level"));
        if (lv == 0) lv = geti(doc, "level", 0);
        a.char_level = uint8_t(std::clamp(lv, 0, 20));
    }
    c.proficiency_bonus = int8_t(geti(doc, "proficiency_bonus", 2));
    // R-G11 rules PR 2 creature facts (CONTENT_CONVENTIONS 4.6; schema keys from #142): Stinking Cloud's no_breath automatic
    // success, Moonbeam's shapechanger disadvantage, Spirit Guardians' evil damage type. Default false.
    c.no_breath = doc.value("no_breath", false);
    c.shapechanger = doc.value("shapechanger", false);
    c.evil = doc.value("evil", false);
    if (auto st = doc.find("saving_throws"); st != doc.end())
        for (int i = 0; i < 6; ++i)
            if (st->contains(ab[i])) c.save_proficiencies |= rules5e::bit(rules5e::Ability(i));
    // monster@3 / character@3 defenses. Pre-@3 files' copies are inert (migration marker).
    std::set<std::string> inert;
    if (auto m = doc.find("inert_mechanics"); m != doc.end() && m->is_array())
        for (const Json& x : *m) if (x.is_string()) inert.insert(x.get<std::string>());
    a.inert_mechanics.assign(inert.begin(), inert.end());
    // @4 forward_compat flags (descriptive, ignored by sim; listed with the inert mechanics).
    if (auto fc = doc.find("forward_compat"); fc != doc.end() && fc->is_array())
        for (const Json& x : *fc) if (x.is_string()) a.forward_compat.push_back(x.get<std::string>());
    auto damage_mask = [&](const char* key, uint32_t& mask) -> std::optional<std::string> {
        auto it = doc.find(key);
        if (it == doc.end() || inert.count(key)) return std::nullopt;
        for (const Json& n : *it) {
            auto t = damage_type(n.is_string() ? n.get<std::string>() : "");
            if (!t) return a.id + ": bad damage type in " + key;
            mask |= rules5e::bit(*t);
        }
        return std::nullopt;
    };
    if (auto e = damage_mask("damage_resistances", c.resistances)) return e;
    if (auto e = damage_mask("damage_immunities", c.immunities)) return e;
    if (auto e = damage_mask("damage_vulnerabilities", c.vulnerabilities)) return e;
    if (auto it = doc.find("condition_immunities"); it != doc.end() && !inert.count("condition_immunities"))
        for (const Json& n : *it) {
            auto k = condition_of(n.is_string() ? n.get<std::string>() : "");
            if (!k) return a.id + ": bad condition in condition_immunities";
            c.condition_immunities |= rules5e::bit(*k);
        }
    const bool multi_damage = !inert.count("damage[1..]");
    // Size: stored for every version; the footprint (Large+ = 2x2..4x4) is monster@3 / character@3 only. Creature type and spellcasting: monster@3 / character@3.
    {
        static const char* sizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
        const std::string sz = doc.value("size", "medium");
        for (int i = 0; i < 6; ++i) if (sz == sizes[i]) a.size = CreatureSize(i);
        a.footprint = inert.count("size") ? uint8_t(1) : footprint_of(a.size);
        // R-G12 sim: the creature itself carries its size (Heavy weapons, forms); an inert size stays Medium, matching footprint 1.
        if (!inert.count("size")) c.size = rules5e::Size(uint8_t(a.size));
    }
    // Presentation visual (character@6 / monster@6, optional on every earlier file the loader accepts).
    // Inert: not copied onto the combatant and not hashed. size_short is stored and not applied (M0).
    if (auto e = read_creature_visual(doc, a.size, pack_dir, a.visual)) return a.id + ": " + *e;
    if (!inert.count("creature_type") && doc.contains("type")) {
        auto ct = creature_type_of(doc.value("type", ""));
        if (!ct) return a.id + ": bad creature type";
        c.creature_type = *ct;
    }
    // EC deferred monsters: content tags for TargetTag / NotTargetTag (monster tags[], a character's race; elf races add "elf",
    // half_elf does not). Strings are case-folded.
    {
        auto add_tag = [&](std::string t) {
            for (auto& ch : t) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            const uint32_t id = rules5e::spell_id_of(t);
            if (std::find(c.tags.begin(), c.tags.end(), id) == c.tags.end()) c.tags.push_back(id);
        };
        if (auto tg = doc.find("tags"); tg != doc.end() && tg->is_array())
            for (const Json& t : *tg) if (t.is_string()) add_tag(t.get<std::string>());
        if (auto rc = doc.find("race"); rc != doc.end() && rc->is_string()) {
            const std::string r = rc->get<std::string>();
            add_tag(r);
            if (r != "half_elf" && r.size() >= 3 && r.compare(r.size() - 3, 3, "elf") == 0) add_tag("elf");
        }
        // EC swarm: the "swarm" tag turns on the SRD Swarm trait
        if (std::find(c.tags.begin(), c.tags.end(), rules5e::spell_id_of("swarm")) != c.tags.end()) a.swarm = c.no_regain_hp = true;
        // 7.2w: the "formless" tag (SRD: the Net has no effect on it)
        if (std::find(c.tags.begin(), c.tags.end(), rules5e::spell_id_of("formless")) != c.tags.end()) c.formless = true;
    }
    // R-G13 phase 2: senses (static content, not folded into any hash; 0 = none). The schema's range_ft is a non-negative
    // multiple of 5; values above 65535 are refused.
    if (auto se = doc.find("senses"); se != doc.end() && se->is_object()) {
        struct SenseKey { const char* key; uint16_t rules5e::Combatant::*field; };
        static const SenseKey keys[] = {{"darkvision", &rules5e::Combatant::darkvision_ft},
                                        {"blindsight", &rules5e::Combatant::blindsight_ft},
                                        {"tremorsense", &rules5e::Combatant::tremorsense_ft},
                                        {"truesight", &rules5e::Combatant::truesight_ft}};
        for (const SenseKey& k : keys) {
            auto it = se->find(k.key);
            if (it == se->end()) continue;
            if (!it->is_number_integer() || it->get<int64_t>() < 0 || it->get<int64_t>() > 65535)
                return a.id + ": bad senses." + k.key;
            c.*k.field = static_cast<uint16_t>(it->get<int64_t>());
        }
    }
    // 0 = parse the document's own $schema tag (never "latest"); a missing, unparsable or other-type tag means no refusal.
    uint32_t declared = declared_version;
    if (declared == 0)
        if (auto s = doc.find("$schema"); s != doc.end() && s->is_string())
            if (auto ref = assets::parse_schema_ref(s->get<std::string>()); ref && ref->type == schema_type) declared = ref->version;   // another type's tag is not this document's version
    // Tier-A §25 (Lich ruling): a monster@5 with passive_perception_reason "srd_printed" (top level, beside
    // proficiency_bonus_reason) keeps the SRD printed senses.passive_perception, which wins over 10 + Perception
    // (Combatant::passive_perception_override; static, never hashed). Without the reason a mismatch is a validator error and
    // nothing is stored (derived).
    if (auto r = doc.find("passive_perception_reason"); r != doc.end()) {
        if (!r->is_string() || r->get<std::string>() != "srd_printed") return a.id + ": bad passive_perception_reason";
        if (schema_type != "monster" || (declared != 0 && declared < 5))
            return a.id + ": passive_perception_reason needs a monster@5 file";
        const auto se = doc.find("senses");
        const Json* pp = se != doc.end() && se->is_object() && se->contains("passive_perception") ? &(*se)["passive_perception"] : nullptr;
        if (!pp || !pp->is_number_integer() || pp->get<int64_t>() < 0 || pp->get<int64_t>() > 60)
            return a.id + ": bad senses.passive_perception";
        c.passive_perception_override = int8_t(pp->get<int64_t>());
    }
    if (auto sc = doc.find("spellcasting"); sc != doc.end() && !inert.count("spellcasting")) {
        static const char* sc_abil[] = {"str", "dex", "con", "int", "wis", "cha"};
        const std::string sc_ab = sc->value("ability", "");
        bool ok = false;
        for (int i = 0; i < 6; ++i) if (sc_ab == sc_abil[i]) { c.spellcasting_ability = rules5e::Ability(i); ok = true; }
        if (!ok) return a.id + ": bad spellcasting ability";
        // Innate-only: innate present, no slots, no pact, and no prepared / known `spells`.
        // SRD 5.1 Innate Spellcasting: "If a monster has a cantrip where its level matters and no
        // level is given, use the monster's challenge rating." Omitted caster_level on that shape
        // resolves from CR, rounded down (cr_x8 / 8). The omitted level is non-zero when CR is
        // known and at least 1. CR 0 through 1/2 floors to 0. Authored caster_level stays 1..20.
        // CONTENT_CONVENTIONS §94.
        // The CR fallback is a monster@4 / character@4 rule. A pre-@4 document cannot omit caster_level.
        const bool v4 = declared == 0 || declared >= 4;
        const bool has_caster_level = sc->contains("caster_level");
        if (has_caster_level) {
            if (!(*sc)["caster_level"].is_number_integer()) return a.id + ": bad caster_level";
            const int lvl = (*sc)["caster_level"].get<int>();
            if (lvl < 1 || lvl > 20) return a.id + ": bad caster_level";
            c.caster_level = uint8_t(lvl);
        } else {
            bool prepared = false;
            if (auto sp = sc->find("spells"); sp != sc->end() && sp->is_array() && !sp->empty()) prepared = true;
            const bool innate_only = v4 && sc->contains("innate") && !sc->contains("slots") && !sc->contains("pact") && !prepared;
            if (!innate_only) return a.id + ": bad caster_level";
            if (schema_type != "monster" || a.cr_x8 < 0) return a.id + ": bad caster_level";
            c.caster_level = uint8_t(a.cr_x8 / 8);   // floor; fractional CR stays below 1
        }
        if (auto sl = sc->find("slots"); sl != sc->end())
            for (auto it = sl->begin(); it != sl->end(); ++it) {
                const int level = std::atoi(it.key().c_str());
                if (level < 1 || level > 9 || !it.value().is_number_integer() || it.value().get<int>() < 1 || it.value().get<int>() > 9)
                    return a.id + ": bad spellcasting slots";
                c.spell_slots[std::size_t(level)] = c.spell_slots_max[std::size_t(level)] = uint8_t(it.value().get<int>());
            }
        if (auto pc = sc->find("pact"); pc != sc->end()) {
            c.pact_slot_level = uint8_t(geti(*pc, "level"));
            c.pact_slots = c.pact_slots_max = uint8_t(geti(*pc, "slots"));
            if (c.pact_slot_level < 1 || c.pact_slot_level > 5 || c.pact_slots < 1) return a.id + ": bad pact slots";
        }
        // monster@4 / character@4 `spellcasting` (VERSION_BUMP_BATCH row 8): `spells` is optional (an innate-only caster),
        // `dc` / `attack_bonus` override the derived values, `innate` lists spells cast without slots. A file that
        // declared < 4 cannot carry them (its schema refuses them); they are ignored, never half-applied.
        if (auto sp = sc->find("spells"); sp != sc->end()) {
            if (!sp->is_array()) return a.id + ": bad spell id";
            for (const Json& e : *sp) {
                if (!e.is_string()) return a.id + ": bad spell id";
                a.spell_ids.push_back(e.get<std::string>());
                c.spells_known.push_back(rules5e::spell_id_of(a.spell_ids.back()));
            }
        } else if (!v4) {
            return a.id + ": bad spell id";   // @3 requires `spells`
        }
        if (v4) {
            for (const char* k : {"dc", "attack_bonus"})
                if (auto it = sc->find(k); it != sc->end() && (!it->is_number_integer() || it->get<int>() < 0 || it->get<int>() > 100))
                    return a.id + ": bad spellcasting " + k;
            c.spell_dc_override = int16_t(geti(*sc, "dc"));
            c.spell_attack_override = int16_t(geti(*sc, "attack_bonus"));
            if (auto in = sc->find("innate"); in != sc->end()) {
                if (!in->is_object()) return a.id + ": bad innate block";
                const bool as_listed = in->value("components", std::string("none")) == "as_listed";
                bool has_ab = false;
                rules5e::Ability innate_ab = rules5e::Ability::Cha;
                if (auto it = in->find("ability"); it != in->end()) {
                    const auto o = it->is_string() ? ability_of(it->get<std::string>()) : std::nullopt;
                    if (!o) return a.id + ": bad innate ability";
                    has_ab = true;
                    innate_ab = *o;
                }
                auto add_spell = [&](const Json& id, uint8_t uses_max, uint8_t uses_left, uint8_t recharge) -> std::optional<std::string> {
                    if (!id.is_string()) return a.id + ": bad innate spell id";
                    rules5e::InnateSpell is;
                    is.spell_id = rules5e::spell_id_of(id.get<std::string>());
                    is.uses_max = uses_max;
                    is.uses_left = uses_left;
                    is.recharge_min = recharge;
                    is.has_ability = has_ab;
                    is.ability = innate_ab;
                    is.as_listed = as_listed;
                    for (const auto& o : c.innate)
                        if (o.spell_id == is.spell_id) return a.id + ": innate spell '" + id.get<std::string>() + "' listed twice";
                    c.innate.push_back(is);
                    a.innate_spell_ids.push_back(id.get<std::string>());
                    return std::nullopt;
                };
                if (auto it = in->find("at_will"); it != in->end()) {
                    if (!it->is_array()) return a.id + ": bad innate at_will";
                    for (const Json& e : *it) if (auto er = add_spell(e, 0, 0, 0)) return *er;
                }
                if (auto it = in->find("per_day"); it != in->end()) {
                    if (!it->is_object()) return a.id + ": bad innate per_day";
                    for (auto pd = it->begin(); pd != it->end(); ++pd) {
                        const int n = std::atoi(pd.key().c_str());
                        if (n < 1 || n > 9 || !pd.value().is_array()) return a.id + ": bad innate per_day";
                        for (const Json& e : pd.value()) if (auto er = add_spell(e, uint8_t(n), uint8_t(n), 0)) return *er;
                    }
                }
                if (auto it = in->find("recharge"); it != in->end()) {
                    if (!it->is_array()) return a.id + ": bad innate recharge";
                    for (const Json& e : *it) {
                        const int min = e.is_object() ? geti(e, "min") : 0;
                        if (min < 2 || min > 6 || !e.contains("spell")) return a.id + ": bad innate recharge";
                        if (auto er = add_spell(e["spell"], 1, 1, uint8_t(min))) return *er;
                    }
                }
            }
        }
    }
    c.is_pc = c.uses_death_saves = (schema_type == "character");
    // R-G16 Hit Dice (VERSION_BUMP_BATCH 7.2h hand-off (a)): character classes[].hit_die ("d6".."d12") and hit_dice_max = the
    // summed class levels, all dice unspent. rules5e models one die size, so a multiclass character uses classes[0]'s die.
    // Not part of Combat::hash (rests run outside the encounter), so no digest moves.
    if (c.is_pc)
        if (auto cl = doc.find("classes"); cl != doc.end() && cl->is_array() && !cl->empty()) {
            int total = 0;
            for (const Json& k : *cl)
                if (k.is_object()) total += std::max(0, geti(k, "level"));
            const Json& first = cl->front();
            const std::string hd = first.is_object() ? first.value("hit_die", "") : std::string();
            const int sides = hd.size() >= 2 && hd[0] == 'd' ? std::atoi(hd.c_str() + 1) : 0;
            if (sides == 6 || sides == 8 || sides == 10 || sides == 12) {
                c.hit_die = uint8_t(sides);
                c.hit_dice = c.hit_dice_max = uint8_t(std::clamp(total, 0, 255));
            }
        }
    {   // 7.2y: thieves' tools proficiency (UseObject 3): a rogue (SRD class proficiency) carrying thieves_tools
        bool rogue = false, tools = false;
        for (const Json& cl : doc.value("classes", Json::array())) rogue = rogue || (cl.is_object() && cl.value("class", "").find("rogue") != std::string::npos);
        if (auto eq = doc.find("equipment"); eq != doc.end() && eq->is_array())
            for (const Json& e : *eq) tools = tools || (e.is_string() && e.get<std::string>() == "thieves_tools") ||
                                             (e.is_object() && e.value("item", "").find("thieves_tools") != std::string::npos);
        c.thieves_tools = rogue && tools;
    }
    std::vector<const Json*> attack_actions;   // content action per c.attacks[i]
    std::vector<std::string> attack_variant_of;   // parallel to c.attacks; empty unless this row is variant_of
    std::vector<uint8_t> attack_is_variant;
    for (const Json& act : doc.at("actions")) {
        const std::string kind = act.value("kind", "");
        const bool melee = kind == "melee_weapon_attack", ranged = kind == "ranged_weapon_attack";
        if (!melee && !ranged) continue;
        if (act.contains("variant_of")) {   // C-T T1: copy to_hit, reach, natural and damage. Not the source on_hit.
            const std::string aid = act.value("id", "?");
            if (schema_type != "monster" || (declared != 0 && declared < 5))
                return a.id + ": action " + aid + ": variant_of needs a monster@5 file";
            if (!act["variant_of"].is_string() || act["variant_of"].get<std::string>().empty())
                return a.id + ": action " + aid + ": variant_of names no attack of this creature";
            const std::string src = act["variant_of"].get<std::string>();
            static const char* kOwn[] = {"id", "name", "kind", "description", "variant_of", "target_requires_any",
                                         "target_max_size", "on_hit"};
            static const char* kCopied[] = {"to_hit", "reach", "range", "natural", "damage"};
            for (auto it = act.begin(); it != act.end(); ++it) {
                const std::string key = it.key();
                bool own = false;
                for (const char* k : kOwn) own = own || key == k;
                if (own) continue;
                bool copied = false;
                for (const char* k : kCopied) copied = copied || key == k;
                if (copied) return a.id + ": action " + aid + ": variant_of copies " + key + " from " + src;
                return a.id + ": action " + aid + ": variant_of: unknown key '" + key + "'";
            }
            strings_.push_back(act.value("id", ""));
            rules5e::Attack at{};
            at.id = strings_.back();
            c.attacks.push_back(at);
            a.normal_range_ft.push_back(0);
            a.long_range_ft.push_back(0);
            attack_actions.push_back(&act);
            attack_variant_of.push_back(src);
            attack_is_variant.push_back(1);
            continue;
        }
        // B5: the last grapple rider's no_damage. 1 = this attack lists no damage. -1 = a bad bool.
        int no_dmg = 0;
        if (auto oh = act.find("on_hit"); oh != act.end() && oh->is_array())
            for (const Json& g : *oh) {
                if (!g.is_object() || !g.contains("kind") || !g["kind"].is_string() || g["kind"].get<std::string>() != "grapple") continue;
                if (!g.contains("no_damage")) { no_dmg = 0; continue; }
                if (!g["no_damage"].is_boolean()) { no_dmg = -1; break; }
                no_dmg = g["no_damage"].get<bool>() ? 1 : 0;
            }
        if (no_dmg < 0) return a.id + ": " + act.value("id", "?") + " on_hit: bad grapple no_damage";
        const bool damageless = no_dmg == 1;
        if (damageless) {
            if (schema_type != "monster" || (declared != 0 && declared < 5))
                return a.id + ": " + act.value("id", "?") + " on_hit: grapple no_damage needs a monster@5 file";
            if (act.contains("damage"))
                return a.id + ": " + act.value("id", "?") + " on_hit: grapple no_damage can't list damage";
            if (act.contains("half_hp_damage"))
                return a.id + ": " + act.value("id", "?") + " on_hit: grapple no_damage can't list half_hp_damage";
        }
        const bool allow_flat = schema_type == "monster" && (declared == 0 || declared >= 5);
        rules5e::DiceExpr dicev{0, 0, 0};
        rules5e::DamageType dtype = rules5e::DamageType::Bludgeoning;
        const Json* dmg = nullptr;
        if (!damageless) {
            if (!act.contains("damage") || !act["damage"].is_array() || act["damage"].empty())
                return a.id + ": bad damage in action " + act.value("id", "?");
            dmg = &act.at("damage").at(0);
            auto dice = action_damage_dice(*dmg, allow_flat);
            auto type = damage_type(dmg->value("type", ""));
            if (!dice || !type) return a.id + ": bad damage in action " + act.value("id", "?");
            dicev = *dice;
            dtype = *type;
        }
        strings_.push_back(act.value("id", ""));
        rules5e::Attack at{};
        at.id = strings_.back();
        at.to_hit = int8_t(geti(act, "to_hit"));
        at.damage = dicev;
        at.type = dtype;
        if (!damageless)
            if (auto er = read_bonus_vs(*dmg, at.vs_types, at.vs_dice); !er.empty()) return a.id + ": action " + act.value("id", "?") + ": " + er;
        at.ranged = ranged;
        at.finesse = false;
        // EC swarm: "half_hp_damage": "1d6" replaces component 1's dice while the attacker has half its HP or fewer
        if (auto hh = act.find("half_hp_damage"); hh != act.end()) {
            auto hd = hh->is_string() ? parse_dice(hh->get<std::string>()) : std::nullopt;
            if (!hd || hd->count == 0) return a.id + ": bad half_hp_damage in action " + act.value("id", "?");
            at.half_hp_damage = *hd;
        }
        // Batch 3 (Lich ruling): monster@5 `drain` {max_hp: true, save?: {ability: con, dc}}: SRD 5.1 Life Drain (wight, specter):
        // "its hit point maximum is reduced by an amount equal to the damage taken" (rules5e life_drain; long rest restores,
        // a maximum of 0 kills). No save = no saving throw. Static attack data: no hash tag (the reduction is already hashed).
        if (auto dr = act.find("drain"); dr != act.end()) {
            const std::string aid = act.value("id", "?");
            if (declared != 0 && declared < 5) return a.id + ": action " + aid + ": drain needs a monster@5 file";
            if (!dr->is_object()) return a.id + ": action " + aid + ": drain must be an object";
            for (auto it = dr->begin(); it != dr->end(); ++it)
                if (it.key() != "max_hp" && it.key() != "save" && it.key() != "damage_type" && it.key() != "heal_self")
                    return a.id + ": action " + aid + ": drain: unknown key '" + it.key() + "'";
            const auto mh = dr->find("max_hp");
            if (mh == dr->end() || !mh->is_boolean() || !mh->get<bool>()) return a.id + ": action " + aid + ": drain needs max_hp: true";
            at.drain_max_hp = true;
            if (auto sv = dr->find("save"); sv != dr->end()) {
                if (!sv->is_object() || sv->value("ability", "") != "con" || sv->size() != 2 || !sv->contains("dc") ||
                    !(*sv)["dc"].is_number_integer() || (*sv)["dc"].get<int64_t>() < 1 || (*sv)["dc"].get<int64_t>() > 30)
                    return a.id + ": action " + aid + ": drain.save must be {ability: con, dc: 1..30}";
                at.drain_save_dc = int8_t((*sv)["dc"].get<int64_t>());
            }
            // batch 3 vampire spawn Bite: "reduced by an amount equal to the necrotic damage taken, and the vampire regains hit
            // points equal to that amount"
            if (auto dt = dr->find("damage_type"); dt != dr->end()) {
                const auto ty = dt->is_string() ? damage_type(dt->get<std::string>()) : std::nullopt;
                if (!ty) return a.id + ": action " + aid + ": drain.damage_type must be a damage type";
                bool present = false;
                if (auto dm = act.find("damage"); dm != act.end() && dm->is_array())
                    for (const Json& p : *dm) present = present || (p.is_object() && p.value("type", "") == dt->get<std::string>());
                if (!present) return a.id + ": action " + aid + ": drain.damage_type is not one of the action's damage types";
                at.drain_damage_type = int8_t(*ty);
            }
            if (auto hs = dr->find("heal_self"); hs != dr->end()) {
                if (!hs->is_boolean()) return a.id + ": action " + aid + ": drain.heal_self must be a boolean";
                at.drain_heal_self = hs->get<bool>();
            }
        }
        // batch 3 vampire spawn Bite: target_requires_any (at least one): willing, grappled_by_self, incapacitated, restrained
        if (auto tg = act.find("target_requires_any"); tg != act.end()) {
            const std::string aid = act.value("id", "?");
            if (declared != 0 && declared < 5) return a.id + ": action " + aid + ": target_requires_any needs a monster@5 file";
            if (!tg->is_array() || tg->empty()) return a.id + ": action " + aid + ": target_requires_any must be a non-empty array";
            uint8_t g = 0;
            for (const Json& v : *tg) {
                const std::string k = v.is_string() ? v.get<std::string>() : "";
                const uint8_t b = k == "willing" ? rules5e::kTargetGateWilling : k == "grappled_by_self" ? rules5e::kTargetGateGrappledBySelf
                                : k == "incapacitated" ? rules5e::kTargetGateIncapacitated : k == "restrained" ? rules5e::kTargetGateRestrained
                                : k == "prone" ? rules5e::kTargetGateProne : 0;
                if (b == 0) return a.id + ": action " + aid + ": target_requires_any: unknown gate '" + k + "'";
                if (g & b) return a.id + ": action " + aid + ": target_requires_any: duplicate gate '" + k + "'";
                g |= b;
            }
            at.target_requires_any = g;
        }
        // C-T T2: largest Size this attack may name. Static. Not hashed. -1 stays "any".
        if (auto ms = act.find("target_max_size"); ms != act.end()) {
            const std::string aid = act.value("id", "?");
            if (schema_type != "monster" || (declared != 0 && declared < 5))
                return a.id + ": action " + aid + ": target_max_size needs a monster@5 file";
            const auto sz = named_size(*ms);
            if (!sz) return a.id + ": action " + aid + ": bad target_max_size";
            at.target_max_size = *sz;
        }
        // Batch 3 (Lich ruling): monster@5 `curse` {no_regain_hp: true, save: {ability: con, dc}}: SRD 5.1 mummy Rotting Fist
        // ("must succeed on a DC 12 Constitution saving throw or be cursed with mummy rot. The cursed target can't regain hit
        // points"). Deferred: the 3d6 maximum loss per 24 hours, dust on 0, Remove Curse (no day clock; spell code untouched).
        if (auto cu = act.find("curse"); cu != act.end()) {
            const std::string aid = act.value("id", "?");
            if (declared != 0 && declared < 5) return a.id + ": action " + aid + ": curse needs a monster@5 file";
            if (!cu->is_object()) return a.id + ": action " + aid + ": curse must be an object";
            for (auto it = cu->begin(); it != cu->end(); ++it)
                if (it.key() != "no_regain_hp" && it.key() != "save") return a.id + ": action " + aid + ": curse: unknown key '" + it.key() + "'";
            const auto nr = cu->find("no_regain_hp");
            if (nr == cu->end() || !nr->is_boolean() || !nr->get<bool>()) return a.id + ": action " + aid + ": curse needs no_regain_hp: true";
            const auto sv = cu->find("save");
            if (sv == cu->end() || !sv->is_object() || sv->value("ability", "") != "con" || sv->size() != 2 || !sv->contains("dc") ||
                !(*sv)["dc"].is_number_integer() || (*sv)["dc"].get<int64_t>() < 1 || (*sv)["dc"].get<int64_t>() > 30)
                return a.id + ": action " + aid + ": curse.save must be {ability: con, dc: 1..30}";
            at.curse_no_regain_dc = int8_t((*sv)["dc"].get<int64_t>());
        }
        // Batch 3: monster@5 `ability_drain` {ability: str, dice}: SRD 5.1 shadow Strength Drain ("the target's Strength score is
        // reduced by 1d4. The target dies if this reduces its Strength to 0. Otherwise, the reduction lasts until the target
        // finishes a short or long rest."). Only Strength (the one SRD 5.1 attack that reduces a score on a hit). Deferred: the
        // new shadow rising from a non-evil humanoid 1d4 hours later (no hour clock or spawn-on-death).
        if (auto ad = act.find("ability_drain"); ad != act.end()) {
            const std::string aid = act.value("id", "?");
            if (declared != 0 && declared < 5) return a.id + ": action " + aid + ": ability_drain needs a monster@5 file";
            if (!ad->is_object() || ad->size() != 2 || ad->value("ability", "") != "str" || !ad->contains("dice") || !(*ad)["dice"].is_string())
                return a.id + ": action " + aid + ": ability_drain must be {ability: str, dice}";
            const auto d = parse_dice((*ad)["dice"].get<std::string>());
            if (!d || d->count < 1) return a.id + ": action " + aid + ": ability_drain: bad dice";
            at.strength_drain = *d;
        }
        // Strength Drain (Lich ruling): the ability the authored to_hit / damage use, read when the attack is used while a score is
        // reduced (rules5e attack_drain_delta; no effect otherwise). monster@5 action `ability` (str|dex|none) when given; else a
        // ranged weapon attack that is not thrown is Dex; a finesse weapon (action `properties`, or the item / weapons[] entry
        // `weapon` names) is the better of Str / Dex; else the
        // ability whose modifier + proficiency bonus is the printed to_hit (Str on a tie, with a warning), none when neither is.
        {
            auto has_prop_j = [](const Json* j, const char* name) {
                if (!j) return false;
                if (auto ps = j->find("properties"); ps != j->end() && ps->is_array())
                    for (const Json& pn : *ps) if (pn.is_string() && pn.get<std::string>() == name) return true;
                return false;
            };
            bool fin = has_prop_j(&act, "finesse"), thrown = has_prop_j(&act, "thrown");
            if (auto wr = act.find("weapon"); wr != act.end() && wr->is_string()) {
                const std::string wid = wr->get<std::string>();
                if (!wid.empty() && wid[0] == '#') {
                    for (const Json& w : doc.value("weapons", Json::array()))
                        if (w.is_object() && "#" + w.value("id", "") == wid) {
                            fin = fin || has_prop_j(&w, "finesse");
                            thrown = thrown || has_prop_j(&w, "thrown");
                        }
                } else if (const auto* item = items_ ? items_->find(wid) : nullptr; item && rules5e::is_weapon(*item)) {
                    fin = fin || (item->weapon.properties & rules5e::kWeaponFinesse) != 0;
                    thrown = thrown || (item->weapon.properties & rules5e::kWeaponThrown) != 0;
                }
            }
            const bool ranged_not_thrown = act.value("kind", "") == "ranged_weapon_attack" && !thrown;
            auto code_of = [](const std::string& n) -> int8_t {
                return n == "str" ? int8_t(rules5e::Ability::Str) : n == "dex" ? int8_t(rules5e::Ability::Dex)
                     : n == "none" ? rules5e::kAttackAbilityNone : int8_t(-1);
            };
            if (auto ex = act.find("ability"); ex != act.end()) {   // explicit (CONTENT_CONVENTIONS "Attack ability"): wins
                if (declared != 0 && declared < 5) return a.id + ": action " + act.value("id", "?") + ": ability needs a monster@5 file";
                const int8_t code = ex->is_string() ? code_of(ex->get<std::string>()) : int8_t(-1);
                if (code < 0) return a.id + ": action " + act.value("id", "?") + ": ability must be str, dex or none";
                at.ability_used = code;
            } else if (ranged_not_thrown) {   // fallback 1: a ranged weapon attack that is not thrown uses Dex
                at.ability_used = int8_t(rules5e::Ability::Dex);
            } else if (fin) {                 // fallback 2: finesse, the better of Str / Dex
                at.ability_used = rules5e::kAttackAbilityFinesse;
            } else {                          // fallback 3: inferred from to_hit (tie -> Str, warned)
                const int pb = c.proficiency_bonus;
                const int ms = rules5e::modifier(c.abilities, rules5e::Ability::Str), md = rules5e::modifier(c.abilities, rules5e::Ability::Dex);
                const bool s = at.to_hit == ms + pb;
                const bool d = at.to_hit == md + pb;
                at.ability_used = s ? int8_t(rules5e::Ability::Str) : d ? int8_t(rules5e::Ability::Dex) : rules5e::kAttackAbilityNone;
                if (s && d)
                    warnings_.push_back(a.id + ": action " + act.value("id", "?") + ": to_hit matches both Str and Dex; inferred str "
                                        "(set \"ability\" to disambiguate, CONTENT_CONVENTIONS \"Attack ability\")");
            }
            if (at.ability_used < 0) at.ability_used = rules5e::kAttackAbilityNone;
        }
        // R-G7: only the grip bits Great Weapon Fighting reads (two_handed, versatile) are carried; other properties (loading,
        // heavy, finesse, ...) stay off so existing behaviour and goldens do not move.
        if (auto ps = act.find("properties"); ps != act.end() && ps->is_array())
            for (const Json& pn : *ps)
                if (auto bitv = rules5e::weapon_property_from_string(pn.is_string() ? pn.get<std::string>() : std::string()))
                    at.properties = uint16_t(at.properties | (*bitv & (rules5e::kWeaponTwoHanded | rules5e::kWeaponVersatile)));
        // Weapon data qualifiers (magical / silvered / adamantine): monster@3 / character@3 only.
        if (!inert.count("attack_qualifiers"))
            if (auto qs = act.find("qualifiers"); qs != act.end() && qs->is_array())
                for (const Json& n : *qs) {
                    const std::string qn = n.is_string() ? n.get<std::string>() : "";
                    if (qn == "magical") at.qualifiers |= rules5e::kAttackMagical;
                    else if (qn == "silvered") at.qualifiers |= rules5e::kAttackSilvered;
                    else if (qn == "adamantine") at.qualifiers |= rules5e::kAttackAdamantine;
                    else return a.id + ": bad qualifier '" + qn + "' in action " + act.value("id", "?");
                }
        if (multi_damage && !damageless)   // components 2..n (monster@3 / character@3)
            for (std::size_t i = 1; i < act.at("damage").size(); ++i) {
                const Json& extra = act.at("damage").at(i);
                auto xd = action_damage_dice(extra, allow_flat);
                auto xt = damage_type(extra.value("type", ""));
                if (!xd || !xt) return a.id + ": bad damage in action " + act.value("id", "?");
                rules5e::DamagePart part{*xd, *xt};
                if (auto er = read_bonus_vs(extra, part.vs_types, part.vs_dice); !er.empty()) return a.id + ": action " + act.value("id", "?") + ": " + er;
                at.extra_damage.push_back(part);
            }
        int normal = 0, lng = 0;
        if (ranged) {
            const Json& rg = act.at("range");
            normal = rg.at(0).get<int>();
            lng = rg.size() > 1 ? rg.at(1).get<int>() : normal;
            if (normal <= 0 || lng < normal || lng > 65535) return a.id + ": bad range in action " + act.value("id", "?");
        }
        at.reach_or_range_ft = uint8_t(melee ? geti(act, "reach", 5) : std::min(normal, 255));
        if (ranged) { at.range_ft = uint16_t(normal); at.long_range_ft = uint16_t(lng); }
        // Shapechange B5: a weapon attack (not a natural attack) remembers the die count before
        // weapon_dice_multiplier, so a form can replace that multiplier. A count that is not a
        // multiple of the monster's multiplier is left at 0 and is not rescaled.
        if (schema_type == "monster" && act.contains("weapon") && !act.contains("natural") && at.damage.count > 0) {
            int mult = 1;
            if (auto wm = doc.find("weapon_dice_multiplier"); wm != doc.end() && wm->is_number_integer() && wm->get<int>() >= 1)
                mult = wm->get<int>();
            if (int(at.damage.count) % mult == 0)
                at.weapon_dice_base = static_cast<uint8_t>(int(at.damage.count) / mult);
        }
        // Possession B4. Only a derive:true attack with a weapon or natural source and no attack_bonus
        // has an exact proficiency split. Goblin and fighter_1 (no derive) stay -1 and are refused.
        at.pb_in_to_hit = -1;
        if (doc.value("derive", false) && !act.contains("attack_bonus") &&
            (act.contains("weapon") || act.contains("natural")) && at.ability_used >= 0 &&
            at.ability_used != rules5e::kAttackAbilityNone) {
            int mod = 0;
            if (at.ability_used == rules5e::kAttackAbilityFinesse)
                mod = std::max(rules5e::modifier(c.abilities, rules5e::Ability::Str),
                               rules5e::modifier(c.abilities, rules5e::Ability::Dex));
            else
                mod = rules5e::modifier(c.abilities, rules5e::Ability(at.ability_used));
            if (int(at.to_hit) == mod + int(c.proficiency_bonus)) at.pb_in_to_hit = c.proficiency_bonus;
            else if (int(at.to_hit) == mod) at.pb_in_to_hit = 0;
        }
        c.attacks.push_back(at);
        a.normal_range_ft.push_back(uint16_t(normal));
        a.long_range_ft.push_back(uint16_t(lng));
        attack_actions.push_back(&act);
        attack_variant_of.emplace_back();
        attack_is_variant.push_back(0);
    }
    // C-T T1: fill variant rows from the named attack of this creature. The source is never itself a variant.
    for (std::size_t i = 0; i < c.attacks.size(); ++i) {
        if (!attack_is_variant[i]) continue;
        const std::string src = attack_variant_of[i];
        const std::string aid(c.attacks[i].id);
        int found = -1;
        bool names_variant = c.attacks[i].id == src;
        for (std::size_t k = 0; k < c.attacks.size(); ++k) {
            if (c.attacks[k].id != src) continue;
            if (attack_is_variant[k]) names_variant = true;
            else found = int(k);
        }
        if (names_variant) return a.id + ": action " + aid + ": variant_of can't name a variant";
        if (found < 0) return a.id + ": action " + aid + ": variant_of names no attack of this creature";
        const rules5e::Attack& from = c.attacks[std::size_t(found)];
        const bool want_ranged = attack_actions[i]->value("kind", "") == "ranged_weapon_attack";
        if (from.ranged != want_ranged)
            return a.id + ": action " + aid + ": variant_of copies kind from " + src;
        rules5e::Attack at = from;
        at.id = c.attacks[i].id;
        at.drain_max_hp = false; at.drain_save_dc = 0; at.drain_damage_type = -1; at.drain_heal_self = false;
        at.curse_no_regain_dc = 0; at.strength_drain = {};
        at.target_requires_any = 0; at.grapple_instead_ok = false; at.grapple_no_damage = false;
        at.target_max_size = -1;
        const Json& act = *attack_actions[i];
        if (auto tg = act.find("target_requires_any"); tg != act.end()) {
            if (!tg->is_array() || tg->empty()) return a.id + ": action " + aid + ": target_requires_any must be a non-empty array";
            uint8_t g = 0;
            for (const Json& v : *tg) {
                const std::string key = v.is_string() ? v.get<std::string>() : "";
                const uint8_t b = key == "willing" ? rules5e::kTargetGateWilling : key == "grappled_by_self" ? rules5e::kTargetGateGrappledBySelf
                                : key == "incapacitated" ? rules5e::kTargetGateIncapacitated : key == "restrained" ? rules5e::kTargetGateRestrained
                                : key == "prone" ? rules5e::kTargetGateProne : 0;
                if (b == 0) return a.id + ": action " + aid + ": target_requires_any: unknown gate '" + key + "'";
                if (g & b) return a.id + ": action " + aid + ": target_requires_any: duplicate gate '" + key + "'";
                g |= b;
            }
            at.target_requires_any = g;
        }
        if (auto ms = act.find("target_max_size"); ms != act.end()) {
            const auto sz = named_size(*ms);
            if (!sz) return a.id + ": action " + aid + ": bad target_max_size";
            at.target_max_size = *sz;
        }
        c.attacks[i] = at;
        a.normal_range_ft[i] = a.normal_range_ft[std::size_t(found)];
        a.long_range_ft[i] = a.long_range_ft[std::size_t(found)];
    }
    if (declared == 0 || declared >= 4)
        if (auto e = compile_resources(a, doc, schema_type == "character", c)) return *e;
    // emits_light (CONTENT_CONVENTIONS §84). Optional on monster@5 and later. Absent means no always-on light.
    // dim_ft is the extra ring past bright_ft. Azer and giant fire beetle already author this; reading it is approved.
    if (auto el = doc.find("emits_light"); el != doc.end()) {
        if (schema_type != "monster") return a.id + ": emits_light: only valid on monsters";
        if (declared != 0 && declared < 5) return a.id + ": emits_light needs a monster@5 file";
        if (!el->is_object()) return a.id + ": emits_light must be an object";
        for (auto it = el->begin(); it != el->end(); ++it)
            if (it.key() != "bright_ft" && it.key() != "dim_ft")
                return a.id + ": emits_light: unknown key '" + it.key() + "'";
        auto feet = [&](const char* key, uint16_t& out) -> std::optional<std::string> {
            auto it = el->find(key);
            if (it == el->end() || !it->is_number_integer())
                return a.id + ": emits_light: " + std::string(key) + " must be a multiple of 5 in 0..120";
            const int n = it->get<int>();
            if (n < 0 || n > 120 || n % 5 != 0)
                return a.id + ": emits_light: " + std::string(key) + " must be a multiple of 5 in 0..120";
            out = uint16_t(n);
            return std::nullopt;
        };
        uint16_t bright = 0, dim = 0;
        if (auto e = feet("bright_ft", bright)) return *e;
        if (auto e = feet("dim_ft", dim)) return *e;
        if (int(bright) + int(dim) > 120)
            return a.id + ": emits_light: bright_ft + dim_ft " + std::to_string(int(bright) + int(dim)) +
                   " exceeds 120 (dim is additional)";
        a.creature_light.always_on = true;
        a.creature_light.bright_ft = bright;
        a.creature_light.dim_ft = dim;
        a.creature_light.preset = creature_light_preset(a.id);
    }
    // Feature hooks (data-driven by effect.kind; see features.hpp).
    a.features = declared_features(doc);
    if (auto ap = doc.find("armor_proficiencies"); ap != doc.end() && ap->is_array()) {
        uint8_t mask = 0;
        for (const Json& e : *ap) {
            const std::string k = e.is_string() ? e.get<std::string>() : "";
            if (k == "light") mask = uint8_t(mask | 1);
            else if (k == "medium") mask = uint8_t(mask | 2);
            else if (k == "heavy") mask = uint8_t(mask | 4);
            else if (k == "shields") mask = uint8_t(mask | 8);
        }
        c.armor_proficiency = mask;
    }
    if (auto eq = doc.find("equipment"); eq != doc.end() && eq->is_array()) {
        for (const Json& e : *eq) {
            if (!e.is_object() || e.value("equipped", false) != true) continue;
            const std::string id = e.value("item", e.value("id", ""));
            const rules5e::ItemDef* d = id.empty() ? nullptr : items_->find(id);
            if (!d) continue;
            if (d->kind == rules5e::ItemKind::Armor) {
                c.worn_armor = d->armor.category == rules5e::ArmorCategory::Heavy ? 4
                             : d->armor.category == rules5e::ArmorCategory::Medium ? 2 : 1;
            } else if (d->kind == rules5e::ItemKind::Shield) {
                c.worn_shield = true;
            }
        }
    }
    if (c.worn_armor == 0 && !c.worn_shield) {
        // Monsters often name the armor only in armor_class.note ("chain shirt, shield", "splint").
        // "natural armor" names no worn piece.
        std::string note;
        if (auto ac = doc.find("armor_class"); ac != doc.end() && ac->is_object())
            note = ac->value("note", "");
        for (char& ch : note) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        auto has = [&](const char* w) { return note.find(w) != std::string::npos; };
        if (has("half plate") || has("half-plate")) c.worn_armor = 2;
        else if (has("chain mail") || has("chainmail")) c.worn_armor = 4;
        else if (has("chain shirt")) c.worn_armor = 2;
        else if (has("studded leather") || has("studded")) c.worn_armor = 1;
        else if (has("scale mail") || has("scale")) c.worn_armor = 2;
        else if (has("ring mail")) c.worn_armor = 4;
        else if (has("breastplate")) c.worn_armor = 2;
        else if (has("splint")) c.worn_armor = 4;
        else if (has("hide")) c.worn_armor = 2;
        else if (has("padded")) c.worn_armor = 1;
        else if (has("leather")) c.worn_armor = 1;
        else if (has("plate")) c.worn_armor = 4;
        if (has("shield")) c.worn_shield = true;
    }
    std::vector<rules5e::SpellDef> synth;   // synthetic SpellDefs: area_save riders first, then save_effect actions
    const RiderCtx rider_ctx{a.id, attack_actions, synth};
    std::map<uint32_t, std::string> trigger_ids;   // numeric trigger id -> its string (duplicates are load errors)
    const FeatureBuildCtx fctx{*features_, doc, declared, attack_actions};
    for (std::size_t i = 0; i < a.features.size(); ++i) {
        const FeatureDecl& f = a.features[i];
        if (f.origin_invalid) return a.id + ": " + f.id + ": origin must be a string";
        if (!f.origin.empty() && (schema_type != "character" || declared < 5))
            return a.id + ": " + f.id + ": origin is character@5 only";
        if (schema_type == "character") {
            const std::string origin = f.origin.empty() ? "class" : f.origin;
            if (origin != "class" && origin != "race" && origin != "background")
                return a.id + ": " + f.id + ": origin must be class, race, or background";
            bool proficiency_race = false;
            for (const char* id : kProficiencyRaceTraits) proficiency_race = proficiency_race || f.id == id;
            if (origin == "class" || origin == "background" || (origin == "race" && proficiency_race))
                c.possession_blocked_features.push_back(uint32_t(i + 1));
        }
        // Schema-version gate (docs/CONTENT_COMPAT.md): effects from pre-character@3 files are
        // marked inert by the 2 -> 3 migration; their numbers are already baked in.
        if (!f.kind.empty() && f.effect.value("inert", false)) {
            a.inert_features.push_back(f.id + " (" + f.kind + ")");
            continue;
        }
        const FeatureHook* h = f.kind.empty() ? nullptr : features_->hook(f.kind);
        // Defence in depth for the migration marker: a file that declared a version older than the one that
        // made this kind mechanical is listed inert (hook or not), never an error.
        if (!f.kind.empty() && declared != 0 && declared < features_->min_schema_version(f.kind)) {
            a.inert_features.push_back(f.id + " (" + f.kind + ")");
            continue;
        }
        if (f.kind == "on_event") {   // event triggers (rules5e::Trigger): compiled here, the registry reserves the kind only
            bool unsupported = false;
            if (auto e = compile_on_event(a.id, f.id, f.effect, doc, rider_ctx, trigger_ids, c, unsupported, a.resources)) return *e;
            if (unsupported) a.unsupported_features.push_back(f.id + " (on_event: unsupported usage)");
            continue;
        }
        if (f.kind == "gaze") {   // Petrifying Gaze (7.2p): compiled here. Not a registry kind (the 3 -> 4 migration's list is
                                  // frozen), so the @4 gate is explicit: a file that declared < 4 lists it inert.
            if (declared != 0 && declared < 4) {
                a.inert_features.push_back(f.id + " (gaze)");
                continue;
            }
            rules5e::SpellDef d;
            rules5e::Combatant::Gaze gz;
            if (auto e = compile_gaze(a.id, f.id, f.effect, d, gz)) return *e;
            for (const auto& prev : synth)
                if (prev.id == d.id) return a.id + ": gaze ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
            c.gazes.push_back(gz);
            synth.push_back(std::move(d));   // before n_trigger_spells: registered like area_save riders (SpellBook only)
            continue;
        }
        if (!h) {
            a.unsupported_features.push_back(f.id + " (" + (f.kind.empty() ? "no effect" : f.kind) + ")");
            continue;
        }
        if (auto e = h->apply(a, f, uint32_t(i + 1), fctx)) return a.id + ": " + *e;
    }
    // on_hit[] riders on weapon attacks (monster@4 / character@4): one trigger per rider, bound to its attack by an AttackIs
    // predicate so it fires only on that attack's hits. Owner = the action id, index = position in on_hit[].
    if (declared == 0 || declared >= 4)
        for (std::size_t ai = 0; ai < attack_actions.size(); ++ai) {
            const Json& act = *attack_actions[ai];
            auto oh = act.find("on_hit");
            if (oh == act.end()) continue;
            if (!oh->is_array()) return a.id + ": bad on_hit";
            if (auto e = check_hit_bonus_attack(a.id + ": " + act.value("id", "?") + " on_hit", rules5e::TriggerOn::Hit, *oh)) return *e;
            for (std::size_t ri = 0; ri < oh->size(); ++ri) {
                if ((*oh)[ri].is_object() && (*oh)[ri].value("kind", "") == "grapple") {   // R-G8: sim applies it on the hit
                    const Json& g = (*oh)[ri];
                    const int dc = g.contains("escape_dc") ? (g["escape_dc"].is_number_integer() ? g["escape_dc"].get<int>() : -1) : 0;
                    if (dc < 0 || dc > 30) return a.id + ": " + act.value("id", "?") + " on_hit: bad grapple escape_dc";
                    rules5e::GrappleRider gr;
                    gr.escape_dc = int16_t(dc);
                    for (const char* k : {"restrains", "exclusive", "instead_of_damage", "no_damage"})
                        if (g.contains(k) && !g[k].is_boolean()) return a.id + ": " + act.value("id", "?") + " on_hit: bad grapple " + k;
                    gr.restrains = g.value("restrains", false);
                    gr.exclusive = g.value("exclusive", false);
                    gr.instead_of_damage = g.value("instead_of_damage", false);   // Tier-A §27
                    gr.no_damage = g.value("no_damage", false);   // B5: always, not a choice
                    if (gr.no_damage && (schema_type != "monster" || (declared != 0 && declared < 5)))
                        return a.id + ": " + act.value("id", "?") + " on_hit: grapple no_damage needs a monster@5 file";
                    if (gr.instead_of_damage && gr.restrains)
                        return a.id + ": " + act.value("id", "?") + " on_hit: grapple instead_of_damage can't be combined with restrains";
                    if (gr.no_damage && gr.instead_of_damage)
                        return a.id + ": " + act.value("id", "?") + " on_hit: grapple no_damage can't be combined with instead_of_damage";
                    if (g.contains("max_grapples")) {
                        const Json& m = g["max_grapples"];
                        if (!m.is_number_integer() || m.get<int>() < 1 || m.get<int>() > 8)
                            return a.id + ": " + act.value("id", "?") + " on_hit: bad grapple max_grapples";
                        gr.max_grapples = uint8_t(m.get<int>());
                    }
                    if (g.contains("max_size")) {   // Chuul pincer Large / Otyugh tentacle Medium: monster@5 only
                        if (schema_type != "monster" || (declared != 0 && declared < 5))
                            return a.id + ": " + act.value("id", "?") + " on_hit: grapple max_size needs a monster@5 file";
                        static const char* kSizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
                        int k = -1;
                        const Json& ms = g["max_size"];
                        for (int i = 0; i < 6; ++i) if (ms.is_string() && ms.get<std::string>() == kSizes[i]) k = i;
                        if (k < 0) return a.id + ": " + act.value("id", "?") + " on_hit: bad grapple max_size";
                        gr.max_size = int8_t(k);
                    }
                    a.grapple_on_hit[uint8_t(ai)] = gr;
                    if (gr.instead_of_damage && ai < c.attacks.size()) c.attacks[ai].grapple_instead_ok = true;
                    if (gr.no_damage && ai < c.attacks.size()) c.attacks[ai].grapple_no_damage = true;
                    continue;
                }
                rules5e::Trigger t;
                t.on = rules5e::TriggerOn::Hit;
                rules5e::Predicate pr;
                pr.kind = rules5e::PredicateKind::AttackIs;
                pr.a = int16_t(ai);
                t.when.push_back(pr);
                Json rider = (*oh)[ri];
                if (auto rw = rider.find("when"); rw != rider.end()) {   // EC deferred monsters: rider-level predicates (ghoul claws)
                    if (!rw->is_array()) return a.id + ": " + act.value("id", "?") + " on_hit: bad when";
                    for (const Json& p : *rw) {
                        rules5e::Predicate rp;
                        if (auto e = compile_predicate(a.id + ": " + act.value("id", "?") + " on_hit", p, rp)) return *e;
                        t.when.push_back(rp);
                    }
                    rider.erase("when");
                }
                if (auto e = compile_rider(a.id + ": " + act.value("id", "?") + " on_hit", rider, doc, rider_ctx, t.effects)) return *e;
                if (auto e = add_trigger(a.id, act.value("id", "?"), ri, std::move(t), trigger_ids, c)) return *e;
            }
        }
    // reactions[] (monster@4 / character@4; older files carry them stamped inert)
    if (declared == 0 || declared >= 4)
        if (auto e = compile_reactions(a, doc, rider_ctx, c, declared)) return *e;
    if (declared == 0 || declared >= 4)
        if (auto e = compile_bonus_attacks(a.id, a.features, attack_actions, schema_type == "character", doc, c)) return *e;
    // multiattack options -> rules5e::AttackSequence (ids owned by the library, stable addresses).
    for (const auto& m : a.multiattack_decls) {
        strings_.push_back(m.id);
        c.multiattacks.push_back({strings_.back(), m.attacks, m.count_dice});
        // C-T T10: instead {bite: swallow}. The alternate must be a variant_of the slot attack.
        for (const auto& p : m.instead) {
            bool in_option = false;
            uint8_t slot = 0;
            for (uint8_t ix : m.attacks)
                if (ix < c.attacks.size() && c.attacks[ix].id == p.slot) { in_option = true; slot = ix; }
            if (!in_option)
                return a.id + ": multiattack option '" + m.id + "': instead names no attack of this option";
            int alt = -1;
            for (std::size_t i = 0; i < c.attacks.size(); ++i)
                if (c.attacks[i].id == p.alternate) alt = int(i);
            if (alt < 0 || std::size_t(alt) >= attack_variant_of.size() || attack_variant_of[std::size_t(alt)] != p.slot)
                return a.id + ": multiattack option '" + m.id + "': instead: the alternate must be a variant_of that attack";
            c.multiattacks.back().alternates.push_back({slot, uint8_t(alt)});
        }
        // Phase 2.2 (SRD 5.1 Multiattack conditions, CONTENT_CONVENTIONS section 81). Static; the rules check them per attack.
        auto& sq = c.multiattacks.back();
        sq.distinct_targets = m.distinct_targets;
        for (const auto& aid : m.after_hit_same_target)
            for (std::size_t p = 1; p < m.attacks.size(); ++p) {
                if (m.attacks[p] >= c.attacks.size() || c.attacks[m.attacks[p]].id != aid) continue;
                if (p >= 32) return a.id + ": multiattack option '" + m.id + "': after_hit_same_target past the 32nd attack";
                sq.hit_gate |= uint32_t(1) << p;
            }
        if (!m.in_place_of_one.empty()) {
            int alt = -1;
            for (std::size_t i = 0; i < c.attacks.size(); ++i)
                if (c.attacks[i].id == m.in_place_of_one) alt = int(i);
            if (alt < 0 || alt > 255) return a.id + ": multiattack option '" + m.id + "': in_place_of_one names no attack";
            for (std::size_t p = 0; p < m.attacks.size(); ++p) {
                bool seen = false;
                for (std::size_t q = 0; q < p; ++q) seen = seen || m.attacks[q] == m.attacks[p];
                if (!seen) sq.alternates.push_back({m.attacks[p], uint8_t(alt), true});
            }
            sq.one_alternate = true;
        }
    }
    a.ai = assets::behavior_ai_script(doc);   // monster@2 / character@2
    // monster@7 ends_on_damage, forced_move, slow and weaken, matching shares_recharge_with: monster@4/5/6 are rejected.
    // A non-save_effect kind cannot carry any of them (the save_effect compile loop below never sees it).
    // declared 0 (no schema tag) is allowed, as for shares_recharge_with.
    if (doc.contains("actions") && doc["actions"].is_array()) {
        const bool at7 = schema_type == "monster" && (declared == 0 || declared >= 7);
        for (const Json& act : doc["actions"]) {
            if (!act.is_object()) continue;
            const std::string id = act.value("id", "");
            const std::string ak = act.value("kind", "");
            if (act.contains("ends_on_damage")) {
                if (!at7) return a.id + ": action '" + id + "': ends_on_damage needs a monster@7 file";
                if (ak != "save_effect")
                    return a.id + ": action '" + id + "': ends_on_damage is a save_effect key";
            }
            if (act.contains("forced_move")) {
                if (!at7) return a.id + ": action '" + id + "': forced_move needs a monster@7 file";
                if (ak != "save_effect")
                    return a.id + ": action '" + id + "': forced_move is a save_effect key";
            }
            for (const char* key : {"slow", "weaken"}) {
                if (!act.contains(key)) continue;
                if (!at7) return a.id + ": action '" + id + "': " + key + " needs a monster@7 file";
                if (ak != "save_effect")
                    return a.id + ": action '" + id + "': " + std::string(key) + " is a save_effect key";
            }
        }
    }
    const std::size_t n_trigger_spells = synth.size();   // the area_save riders' defs come first
    for (std::size_t i = 0; i < n_trigger_spells; ++i) a.trigger_spell_ids.push_back(synth[i].id);
    // monster@4 / character@4 save_effect actions -> synthetic SpellDefs (never for a file that declared < 4).
    if (declared == 0 || declared >= 4)
        for (const Json& act : doc.at("actions")) {
            const std::string ak = act.value("kind", "");
            if (ak != "save_effect" && ak != "attack_effect" && ak != "teleport" && ak != "area_effect" && ak != "pull" &&
                ak != "deadly_leap" && ak != "whirlwind" && ak != "whelm" && ak != "etherealness" &&
                ak != "illusory_appearance" && ak != "invisible_passage" && ak != "healing_touch" &&
                ak != "create_zone") continue;
            rules5e::SpellDef d;
            Archetype::SaveAction sa;
            bool unsupported = false;
            if (ak == "etherealness") {   // B19: toggle Material ↔ Border Ethereal. No target.
                if (auto e = compile_etherealness(a.id, act, declared, schema_type, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": etherealness ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "illusory_appearance") {
                if (auto e = compile_illusory_appearance(a.id, act, declared, schema_type, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": illusory appearance ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "invisible_passage") {
                if (auto e = compile_invisible_passage(a.id, act, declared, schema_type, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": invisible passage ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "create_zone") {
                if (auto e = compile_create_zone(a.id, act, declared, schema_type, doc, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": create_zone ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "healing_touch") {
                if (auto e = compile_healing_touch(a.id, act, declared, schema_type, d, sa)) return e;
                for (const auto& prev : a.save_actions)
                    if (prev.healing_touch) return a.id + ": healing touch: a creature has one";
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": healing touch ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "deadly_leap") {   // B8: jump, then land on the creatures in this space
                if (auto e = compile_deadly_leap(a.id, act, declared, schema_type, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": deadly_leap ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "whirlwind") {   // B10: each creature in this space, then a fling
                if (auto e = compile_whirlwind(a.id, act, declared, schema_type, doc, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": whirlwind ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "whelm") {   // B11: each creature in this space, then a grapple or a push
                if (auto e = compile_whelm(a.id, act, declared, schema_type, doc, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": whelm ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "pull") {   // B5 Reel: pull creatures grappled by the user
                if (auto e = compile_pull_action(a.id, act, declared, schema_type, d, sa)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": pull ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "teleport") {   // batch 3 (Lich ruling, blink dog): synthetic Teleport SpellDef + optional follow-up attack
                if (auto e = compile_teleport_action(a.id, act, declared, attack_actions, d, sa, c, strings_, doc)) return e;
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": teleport ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "attack_effect") {   // EC deferred monsters: giant spider Web
                if (auto e = compile_attack_effect(a.id, act, d, sa, doc, unsupported)) return e;
                if (unsupported) { a.unsupported_features.push_back(act.value("id", "?") + " (attack_effect: unsupported usage or condition duration)"); continue; }
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": attack_effect ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (ak == "area_effect") {   // monster area ability: synthetic Save SpellDef on the spell area path
                if (auto e = compile_area_action(a.id, act, d, sa, doc, unsupported, schema_type, declared)) return e;
                if (unsupported) { a.unsupported_features.push_back(act.value("id", "?") + " (area_effect: unsupported usage or condition duration)"); continue; }
                for (const auto& prev : synth)
                    if (prev.id == d.id) return a.id + ": area_effect ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
                c.spells_known.push_back(d.id);
                a.save_actions.push_back(sa);
                synth.push_back(std::move(d));
                continue;
            }
            if (auto e = compile_save_action(a.id, act, d, sa, doc, unsupported, false, "save_effect", true, declared)) return e;
            if (unsupported) { a.unsupported_features.push_back(act.value("id", "?") + " (save_effect: unsupported usage or condition duration)"); continue; }
            for (const auto& prev : synth)
                if (prev.id == d.id) return a.id + ": save_effect ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
            c.spells_known.push_back(d.id);
            a.save_actions.push_back(sa);
            synth.push_back(std::move(d));
        }
    if (auto e = link_shared_recharge(a.id, doc, schema_type, declared, a, synth)) return e;
    // A character save action whose content id is a blocked class, background, or proficiency-race
    // feature is that feature (Turn Undead, Turn the Unholy). CastSpell names the synthetic spell id,
    // not the UseFeature index, so the spell id is recorded on the same list. An id that matches no
    // feature fails the load: a renamed class-feature save action would otherwise stay unblocked.
    // Monsters stay empty.
    if (schema_type == "character") {
        for (const auto& sa : a.save_actions) {
            std::size_t matched = a.features.size();
            for (std::size_t i = 0; i < a.features.size(); ++i) {
                if (a.features[i].id != sa.id) continue;
                matched = i;
                break;
            }
            if (matched == a.features.size())
                return a.id + ": save action '" + sa.id + "' does not match a feature id";
            const uint32_t fid = uint32_t(matched + 1);
            if (std::find(c.possession_blocked_features.begin(), c.possession_blocked_features.end(), fid) ==
                c.possession_blocked_features.end())
                continue;
            if (std::find(c.possession_blocked_features.begin(), c.possession_blocked_features.end(), sa.spell_id) ==
                c.possession_blocked_features.end())
                c.possession_blocked_features.push_back(sa.spell_id);
        }
    }
    // C-D D6: a lead_action cannot share the option with a free rider, a rolled count, or engulf.
    // Checked before free_rider resolution so that combination is this error, not the free_rider one.
    for (const auto& m : a.multiattack_decls)
        if (!m.lead_action.empty() && (!m.free_rider.empty() || m.count_dice.count > 0 || m.engulf_both_hits))
            return a.id + ": lead_action takes no free_rider, count_dice or engulf_both";
    // B3b: a multiattack option's free_rider names a rider_only save_effect of this creature. Sequences for the decls were
    // pushed before this loop, in the same order; teleport follow-ups are appended during it and are not decls.
    {
        std::map<std::string, uint32_t> riders;
        for (const auto& sa : a.save_actions)
            if (sa.rider_only) riders.emplace(sa.id, sa.spell_id);
        std::map<std::string, int> used;
        for (std::size_t i = 0; i < a.multiattack_decls.size(); ++i) {
            const auto& m = a.multiattack_decls[i];
            if (m.free_rider.empty()) continue;
            const auto it = riders.find(m.free_rider);
            if (it == riders.end())
                return a.id + ": multiattack option '" + m.id + "': free_rider '" + m.free_rider + "' must name a rider_only save_effect";
            if (i >= c.multiattacks.size()) return a.id + ": multiattack option '" + m.id + "': free_rider has no sequence";
            c.multiattacks[i].free_rider = it->second;
            ++used[m.free_rider];
        }
        for (const auto& kv : riders)
            if (!used.count(kv.first))
                return a.id + ": rider_only save_effect '" + kv.first + "' must be a multiattack free_rider";
    }
    // C-D D6: keep the authored option (the attacks, no Frightful Presence) and append a second sequence
    // whose after_action is that save. Arming takes the first match, so one save may lead only one option.
    {
        std::map<std::string, int> used_lead;
        for (std::size_t i = 0; i < a.multiattack_decls.size(); ++i) {
            const auto& m = a.multiattack_decls[i];
            if (m.lead_action.empty()) continue;
            if (schema_type != "monster" || (declared != 0 && declared < 5))
                return a.id + ": lead_action needs a monster@5 file";
            if (!m.free_rider.empty() || m.count_dice.count > 0 || m.engulf_both_hits)
                return a.id + ": lead_action takes no free_rider, count_dice or engulf_both";
            if (i >= c.multiattacks.size()) return a.id + ": lead_action has no sequence";
            const Archetype::SaveAction* sa = nullptr;
            for (const auto& sact : a.save_actions) if (sact.id == m.lead_action) sa = &sact;
            bool save_effect = false;
            if (doc.contains("actions") && doc.at("actions").is_array())
                for (const Json& act : doc.at("actions"))
                    if (act.value("id", "") == m.lead_action && act.value("kind", "") == "save_effect") save_effect = true;
            if (!sa || !save_effect) return a.id + ": lead_action names no save_effect of this creature";
            if (++used_lead[m.lead_action] > 1) return a.id + ": lead_action: one option per action";
            strings_.push_back(m.id + ".lead_action");
            rules5e::AttackSequence seq;
            seq.id = strings_.back();
            seq.attacks = c.multiattacks[i].attacks;
            seq.alternates = c.multiattacks[i].alternates;   // C-T T10: the FP-led copy keeps instead
            seq.distinct_targets = c.multiattacks[i].distinct_targets;   // Phase 2.2: the copy keeps the conditions
            seq.hit_gate = c.multiattacks[i].hit_gate;
            seq.one_alternate = c.multiattacks[i].one_alternate;
            if (!m.lead_in_place_of.empty()) {   // Phase 2.2 (chimera): the save takes the place of one of the two attacks
                int first = -1, second = -1;
                for (std::size_t p = 0; p < seq.attacks.size(); ++p) {
                    const uint8_t ix = seq.attacks[p];
                    if (ix < c.attacks.size() && c.attacks[ix].id == m.lead_in_place_of[0]) first = int(p);
                    if (ix < c.attacks.size() && c.attacks[ix].id == m.lead_in_place_of[1]) second = int(p);
                }
                if (first < 0 || second < 0) return a.id + ": multiattack option '" + m.id + "': lead_in_place_of names no attack of this option";
                const uint8_t gone = seq.attacks[std::size_t(first)], kept = seq.attacks[std::size_t(second)];
                seq.attacks.erase(seq.attacks.begin() + first);
                seq.alternates.push_back({kept, gone, false});
            }
            if (m.lead_required) c.multiattacks[i].lead_required = sa->spell_id;   // Phase 2.2 (nalfeshnee): "if it can"
            seq.after_action = sa->spell_id;
            c.multiattacks.push_back(std::move(seq));
        }
    }
    // B7: both-hits Engulf. A synthetic ApplyCondition (gelatinous-cube contain, blinded while restrained). Not in
    // spells_known and not a save_action: the multiattack applies it. No Constitution save (the cube's automatic
    // turn-start damage). One creature at a time (contain_one).
    for (std::size_t i = 0; i < a.multiattack_decls.size(); ++i) {
        const auto& m = a.multiattack_decls[i];
        if (!m.engulf_both_hits) continue;
        if (i >= c.multiattacks.size()) return a.id + ": multiattack option '" + m.id + "': engulf_both_hits has no sequence";
        const auto& spec = *m.engulf_both_hits;
        rules5e::SpellDef d;
        d.content_id = a.id + "#" + m.id + "#engulf";
        d.id = rules5e::spell_id_of(d.content_id);
        d.level = 0;
        d.kind = rules5e::SpellEffectKind::ApplyCondition;
        d.is_spell = false;
        d.magical = false;
        d.components = 0;
        d.targets = 1;
        d.applies_condition = true;
        d.condition = rules5e::Condition::Restrained;
        d.escape_dc = spec.escape_dc;
        d.contain = 1;
        d.contain_dice = spec.damage;
        d.contain_damage_type = spec.damage_type;
        d.condition_max_size = spec.max_size;
        d.contain_one = true;
        d.has_while = true;
        d.while_condition = rules5e::Condition::Blinded;
        for (const auto& prev : synth)
            if (prev.id == d.id) return a.id + ": engulf ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
        c.multiattacks[i].engulf_both = d.id;
        synth.push_back(std::move(d));
    }
    // batch 3 ghast Stench: aura traits (built by the "aura" hook) -> synthetic Zone SpellDefs, attached at Combat::create.
    for (auto& d : a.aura_defs) {
        for (const auto& prev : synth)
            if (prev.id == d.id) return a.id + ": aura ids '" + prev.content_id + "' and '" + d.content_id + "' collide";
        a.aura_spell_ids.push_back(d.id);
        synth.push_back(d);
    }
    a.aura_defs.clear();
    // monster@7 legendary actions. @1 through @6 (and anything migrated from them) keep a descriptive list: entries
    // with neither use nor effect are ignored. Mechanical entries require the file to have declared @7.
    if (schema_type == "monster") {
        const auto la = doc.find("legendary_actions");
        const bool at7 = declared == 0 || declared >= 7;
        if (la != doc.end() && la->is_array()) {
            int per = -1;
            if (auto pr = doc.find("legendary_actions_per_round"); pr != doc.end()) {
                if (!at7) return a.id + ": legendary_actions_per_round needs a monster@7 file";
                if (!pr->is_number_integer() || pr->get<int64_t>() < 1 || pr->get<int64_t>() > 5)
                    return a.id + ": legendary_actions_per_round must be 1..5";
                per = int(pr->get<int64_t>());
            }
            std::vector<std::string> seen_ids;
            bool any = false;
            for (const Json& opt : *la) {
                if (!opt.is_object()) return a.id + ": legendary action must be an object";
                const bool mech = opt.contains("use") || opt.contains("effect");
                if (!mech) {
                    if (at7) return a.id + ": legendary action '" + opt.value("id", "?") + "' needs use or effect";
                    continue;   // descriptive list on an older file
                }
                if (!at7) return a.id + ": legendary actions need a monster@7 file";
                any = true;
                const std::string oid = opt.value("id", "");
                if (oid.empty()) return a.id + ": legendary action needs an id";
                if (std::find(seen_ids.begin(), seen_ids.end(), oid) != seen_ids.end())
                    return a.id + ": duplicate legendary action id '" + oid + "'";
                seen_ids.push_back(oid);
                if (opt.contains("use") && opt.contains("effect"))
                    return a.id + ": legendary action '" + oid + "' has both use and effect";
                int cost = 1;
                if (opt.contains("cost")) {
                    if (!opt["cost"].is_number_integer() || opt["cost"].get<int64_t>() < 1 || opt["cost"].get<int64_t>() > 3)
                        return a.id + ": legendary action '" + oid + "' cost must be 1..3";
                    cost = int(opt["cost"].get<int64_t>());
                }
                if (per >= 0 && cost > per) return a.id + ": legendary action '" + oid + "' costs more than the pool";
                rules5e::LegendaryOption lo;
                lo.cost = uint8_t(cost);
                if (opt.contains("effect")) {
                    if (!opt["effect"].is_object()) return a.id + ": legendary action '" + oid + "' effect must be an object";
                    Json body = opt["effect"];
                    if (!body.contains("id")) body["id"] = oid;
                    if (!body.contains("name")) body["name"] = opt.value("name", oid);
                    if (body.contains("shares_recharge_with"))
                        return a.id + ": legendary action '" + oid + "': shares_recharge_with is an action key";
                    const std::string ak = body.value("kind", "");
                    rules5e::SpellDef d;
                    Archetype::SaveAction sa;
                    bool unsupported = false;
                    std::optional<std::string> err;
                    if (ak == "save_effect") err = compile_save_action(a.id, body, d, sa, doc, unsupported, false, "save_effect", true, declared);
                    else if (ak == "attack_effect") err = compile_attack_effect(a.id, body, d, sa, doc, unsupported);
                    else if (ak == "area_effect") err = compile_area_action(a.id, body, d, sa, doc, unsupported, schema_type, declared);
                    else if (ak == "healing_touch") err = compile_healing_touch(a.id, body, declared, schema_type, d, sa);
                    else return a.id + ": legendary action '" + oid + "' effect kind '" + ak + "' is not a compiled action";
                    if (err) return *err;
                    if (unsupported) return a.id + ": legendary action '" + oid + "' effect is not usable";
                    lo.use = rules5e::LegendaryUse::Effect;
                    lo.ref_id = d.id;
                    if (auto tf = opt.find("then_fly"); tf != opt.end()) {   // Phase 1.2b: Wing Attack's optional flight
                        if (!tf->is_string() || tf->get<std::string>() != "half_fly_speed")
                            return a.id + ": legendary action '" + oid + "' then_fly must be half_fly_speed";
                        if (c.fly_ft == 0) return a.id + ": legendary action '" + oid + "' then_fly needs a fly speed";
                        lo.then_fly_half = true;
                    }
                    for (const auto& prev : synth)
                        if (prev.id == d.id) return a.id + ": legendary effect id collides with '" + prev.content_id + "'";
                    a.legendary_effect_ids.push_back(d.id);
                    synth.push_back(std::move(d));
                } else {
                    if (opt.contains("then_fly")) return a.id + ": legendary action '" + oid + "' then_fly needs an effect";
                    const Json& use = opt["use"];
                    if (!use.is_object()) return a.id + ": legendary action '" + oid + "' use must be an object";
                    const int keys = int(use.size());
                    if (use.contains("attack")) {
                        if (keys != 1 || !use["attack"].is_string()) return a.id + ": legendary use.attack must be the only key";
                        const std::string aid = use["attack"].get<std::string>();
                        int found = -1;
                        for (std::size_t i = 0; i < c.attacks.size(); ++i)
                            if (c.attacks[i].id == aid) found = int(i);
                        if (found < 0) return a.id + ": legendary action '" + oid + "' attack '" + aid + "' is not an attack of this creature";
                        lo.use = rules5e::LegendaryUse::Attack;
                        lo.attack_index = uint8_t(found);
                    } else if (use.contains("action")) {
                        if (keys != 1 || !use["action"].is_string()) return a.id + ": legendary use.action must be the only key";
                        const std::string aid = use["action"].get<std::string>();
                        const Archetype::SaveAction* sa = nullptr;
                        for (const auto& sact : a.save_actions) if (sact.id == aid) sa = &sact;
                        if (!sa) return a.id + ": legendary action '" + oid + "' action '" + aid + "' is not an action of this creature";
                        lo.use = rules5e::LegendaryUse::Action;
                        lo.ref_id = sa->spell_id;
                    } else if (use.contains("check")) {
                        if (keys != 1 || !use["check"].is_string() || use["check"].get<std::string>() != "perception")
                            return a.id + ": legendary use.check must be perception";
                        lo.use = rules5e::LegendaryUse::Check;
                    } else if (use.contains("move")) {
                        if (!use["move"].is_string()) return a.id + ": legendary use.move must be half_speed or speed";
                        const std::string mv = use["move"].get<std::string>();
                        if (mv != "half_speed" && mv != "speed") return a.id + ": legendary use.move must be half_speed or speed";
                        lo.use = rules5e::LegendaryUse::Move;
                        lo.half_speed = mv == "half_speed";
                        if (use.contains("no_opportunity_attacks")) {
                            if (!use["no_opportunity_attacks"].is_boolean())
                                return a.id + ": legendary use.move no_opportunity_attacks must be a boolean";
                            lo.no_opportunity_attacks = use["no_opportunity_attacks"].get<bool>();
                        }
                        for (auto it = use.begin(); it != use.end(); ++it)
                            if (it.key() != "move" && it.key() != "no_opportunity_attacks")
                                return a.id + ": legendary use.move: unknown key '" + it.key() + "'";
                    } else if (use.contains("spell")) {
                        if (keys != 1 || !use["spell"].is_string() || use["spell"].get<std::string>().empty())
                            return a.id + ": legendary use.spell must be the only key";
                        const std::string sid = use["spell"].get<std::string>();
                        bool known = false;
                        for (const auto& s : a.spell_ids) known = known || s == sid;
                        for (const auto& s : a.innate_spell_ids) known = known || s == sid;
                        if (!known) return a.id + ": legendary action '" + oid + "' spell '" + sid + "' is not one this creature knows";
                        const auto* def = spells_->find(rules5e::spell_id_of(sid));
                        if (!def) return a.id + ": legendary action '" + oid + "' spell '" + sid + "' is not loaded";
                        if (!def->is_spell || def->casting_time != rules5e::CastingTime::Action)
                            return a.id + ": legendary spell '" + sid + "' needs a casting time of 1 action";
                        lo.use = rules5e::LegendaryUse::Spell;
                        lo.ref_id = def->id;
                    } else {
                        return a.id + ": legendary action '" + oid + "' use needs attack, action, check, move, or spell";
                    }
                }
                c.legendary.push_back(lo);
            }
            if (any) {
                if (per < 0) return a.id + ": legendary_actions_per_round is required";
                c.la_max = c.la_cur = uint8_t(per);
            }
        } else if (doc.contains("legendary_actions_per_round")) {
            return a.id + ": legendary_actions_per_round needs legendary_actions";
        }
    }
    note_change_shape_pool_facts(a, doc);
    // D17: the candidate counts even though it is not inserted yet. A failure here is before the
    // SpellBook swap, so a refused Change Shape creature leaves the library as it was.
    if (auto e = change_shape_pool_error(a)) return e;
    // Register in the shared SpellBook, replacing an overridden archetype's entries; all-or-nothing.
    if (!synth.empty() || by_id_.count(a.id)) {
        std::vector<rules5e::SpellDef> old;
        if (auto prev = by_id_.find(a.id); prev != by_id_.end()) {
            for (const auto& sa : prev->second.save_actions)
                if (const auto* d = spells_->find(sa.spell_id)) old.push_back(*d);
            for (uint32_t id : prev->second.trigger_spell_ids)
                if (const auto* d = spells_->find(id)) old.push_back(*d);
            for (uint32_t id : prev->second.aura_spell_ids)
                if (const auto* d = spells_->find(id)) old.push_back(*d);
            for (uint32_t id : prev->second.legendary_effect_ids)
                if (const auto* d = spells_->find(id)) old.push_back(*d);
            for (const auto& m : prev->second.base.multiattacks)   // B7: both-hits Engulf defs live only in the book
                if (m.engulf_both != 0)
                    if (const auto* d = spells_->find(m.engulf_both)) old.push_back(*d);
        }
        for (const auto& d : old) spells_->erase(d.id);
        std::vector<uint32_t> added;
        for (const auto& d : synth) {
            if (const auto* clash = spells_->find(d.id)) {
                const std::string other = clash->content_id;
                for (uint32_t id : added) spells_->erase(id);
                for (const auto& o : old) spells_->add(o);
                return a.id + ": synthetic spell id of '" + d.content_id + "' collides with '" + other + "'";
            }
            spells_->add(d);
            added.push_back(d.id);
        }
    }
    // R-G7 v0 wield model (sim has no equipment state): a versatile melee weapon of a stat block that carries no shield is
    // held in two hands (the AI also requires no two-weapon bonus option, see driver.cpp). The id is the attack's own id.
    // A later subset (true form, another form) still names that attack; an index into the subset would not.
    if (!carries_shield(doc))
        for (const auto& at : c.attacks)
            if (!at.ranged && rules5e::has_property(at, rules5e::kWeaponVersatile)) a.two_handed_grip.emplace_back(at.id);
    // Priced materials (CONTENT_CONVENTIONS §7): equipment[] entries with their value_gp (integer >= 0, default 0).
    if (auto eq = doc.find("equipment"); eq != doc.end() && eq->is_array())
        for (const auto& e : *eq) {
            EquipmentEntry ent;
            ent.id = equipment_entry_id(e);
            if (e.is_object())
                if (auto v = e.find("value_gp"); v != e.end()) {
                    if (!v->is_number_integer() || v->get<int64_t>() < 0 || v->get<int64_t>() > 0xFFFFFFFFll)
                        return a.id + ": equipment value_gp must be a non-negative integer";
                    ent.value_gp = uint32_t(v->get<int64_t>());
                }
            if (e.is_object())
                if (auto q = e.find("equipped"); q != e.end() && q->is_boolean()) ent.equipped = q->get<bool>();
            if (e.is_object())
                if (auto n = e.find("count"); n != e.end() && n->is_number_integer())
                    ent.count = uint16_t(std::clamp<int64_t>(n->get<int64_t>(), 0, 65535));
            a.equipment.push_back(std::move(ent));
        }
    note_possession_class_base(c, a.features, doc, schema_type, declared, *features_, attack_actions);
    by_id_[a.id] = std::move(a);
    commit_change_shape_pools();
    resolve_ready_summons();
    return std::nullopt;
}

std::optional<std::string> ContentLibrary::summon_options_from_json(const Json& doc, SummonOptions& out,
                                                                  std::optional<uint8_t>& max_slot) const {
    if (!doc.contains("effects") || !doc["effects"].is_array() || doc["effects"].empty())
        return std::string("summon: archetypes must list 1..255 monster ids");
    const Json& e = doc["effects"][0];
    if (!e.is_object() || e.value("kind", "") != "summon") return std::string("not a Summon spell");
    out = SummonOptions{};
    if (!e.contains("archetypes") || !e["archetypes"].is_array() || e["archetypes"].empty() || e["archetypes"].size() > 255)
        return doc.value("id", std::string("spell")) + ": summon needs 1..255 archetypes";
    for (const Json& a : e["archetypes"]) {
        if (!a.is_string() || a.get<std::string>().empty())
            return doc.value("id", std::string("spell")) + ": summon needs 1..255 archetypes";
        out.archetypes.push_back(a.get<std::string>());
    }
    const std::string table = e.value("table", "");
    if (table == "any") out.table = SummonOptions::Table::Any;
    else if (table == "cr_band") out.table = SummonOptions::Table::CrBand;
    else return doc.value("id", std::string("spell")) + ": summon: table must be any or cr_band";
    if (e.contains("max_count")) {
        if (!e["max_count"].is_number_integer()) return doc.value("id", std::string("spell")) + ": summon max_count must be 1..255";
        const int mc = e["max_count"].get<int>();
        if (mc < 1 || mc > 255) return doc.value("id", std::string("spell")) + ": summon max_count must be 1..255";
        out.max_count = uint8_t(mc);
    }
    max_slot.reset();
    if (e.contains("max_slot")) {
        if (!e["max_slot"].is_number_integer()) return doc.value("id", std::string("spell")) + ": summon: max_slot must be an integer 1..9";
        const int ms = e["max_slot"].get<int>();
        if (ms < 1 || ms > 9) return doc.value("id", std::string("spell")) + ": summon: max_slot must be an integer 1..9";
        max_slot = uint8_t(ms);
    }
    return std::nullopt;
}

bool summon_requires_sight_of(const Json& doc) {
    if (!doc.contains("effects") || !doc["effects"].is_array() || doc["effects"].empty()) return true;
    const Json& e = doc["effects"][0];
    if (!e.is_object() || !e.contains("requires_sight") || !e["requires_sight"].is_boolean()) return true;
    return e["requires_sight"].get<bool>();
}

std::optional<std::string> summon_gm_beasts_of(const Json& doc, std::map<uint8_t, std::string>& out) {
    out.clear();
    if (!doc.contains("effects") || !doc["effects"].is_array() || doc["effects"].empty()) return std::nullopt;
    const Json& e = doc["effects"][0];
    if (!e.is_object() || !e.contains("options")) return std::nullopt;
    if (!e["options"].is_array()) return std::string("summon: cr_band needs options with a beast for each supplied count");
    for (const Json& opt : e["options"]) {
        if (!opt.is_object() || !opt.contains("count") || !opt.contains("beast") || !opt["beast"].is_string())
            return std::string("summon: option must be {count, beast}");
        out[uint8_t(opt["count"].get<int>())] = opt["beast"].get<std::string>();
    }
    return std::nullopt;
}

void ContentLibrary::resolve_ready_summons() {
    std::vector<PendingSummon> keep;
    for (auto& p : pending_summons_) {
        bool ready = true;
        for (const auto& id : p.options.archetypes)
            if (!find(id)) { ready = false; break; }
        if (!ready) { keep.push_back(std::move(p)); continue; }
        if (p.options.max_count && p.options.table == SummonOptions::Table::CrBand) {
            const rules5e::SpellDef* d = spells_->find(p.id);
            const unsigned level = d ? std::max<unsigned>(d->level, 1) : 1;
            const unsigned hi = p.max_slot ? *p.max_slot : 9;
            for (unsigned lvl = level; lvl <= hi; ++lvl) {
                const unsigned mult = lvl >= 9 ? 4 : lvl >= 7 ? 3 : lvl >= 5 ? 2 : 1;
                for (unsigned n : {1u, 2u, 4u, 8u})
                    if (n * mult > *p.options.max_count)
                        warnings_.push_back(p.content_id + ": summon max_count " + std::to_string(*p.options.max_count) +
                                            " clips the CR band count " + std::to_string(n * mult) + " at slot level " +
                                            std::to_string(lvl));
            }
        }
        summons_[p.id] = std::move(p.options);
        if (p.max_slot) summon_max_slot_[p.id] = *p.max_slot;
        summon_requires_sight_[p.id] = p.requires_sight;
        if (!p.gm_beasts.empty()) {
            std::map<uint8_t, uint8_t> idx;
            for (const auto& [count, beast] : p.gm_beasts) {
                uint8_t k = 0;
                bool found = false;
                for (; k < summons_[p.id].archetypes.size(); ++k)
                    if (summons_[p.id].archetypes[k] == beast) { found = true; break; }
                if (!found) continue;
                idx[count] = k;
            }
            summon_gm_options_[p.id] = std::move(idx);
        }
    }
    pending_summons_ = std::move(keep);
}

std::optional<std::string> ContentLibrary::add_spell(const Json& doc) {
    auto r = rules5e_content::spell_from_json(doc);
    if (!r.def) return r.error;
    const bool summon = r.def->kind == rules5e::SpellEffectKind::Summon;
    SummonOptions opts;
    std::optional<uint8_t> max_slot;
    bool requires_sight = true;
    std::map<uint8_t, std::string> gm_beasts;
    if (summon) {
        if (auto e = summon_options_from_json(doc, opts, max_slot)) return e;
        requires_sight = summon_requires_sight_of(doc);
        if (auto e = summon_gm_beasts_of(doc, gm_beasts)) return e;
        if (spells_->find(r.def->id) || summons_.count(r.def->id)) return r.def->content_id + ": duplicate spell id";
    }
    std::string e;
    const uint32_t id = r.def->id;
    const std::string cid = r.def->content_id;
    if (!rules5e_content::add_spell(*spells_, std::move(*r.def), e)) return e;
    if (summon) {
        pending_summons_.push_back(PendingSummon{id, cid, std::move(opts), max_slot, requires_sight, std::move(gm_beasts)});
        resolve_ready_summons();
    }
    return std::nullopt;
}

const assets::ClipRegistry* ContentLibrary::clip_kit(std::string_view id) const {
    auto it = clip_by_id_.find(id);
    return it == clip_by_id_.end() ? nullptr : &it->second;
}

std::vector<std::string> ContentLibrary::load(const assets::PackSet& packs) {
    if (!packs.ok()) return packs.error_strings();
    std::vector<std::string> errors = packs.document_errors();
    // art/clips.json is kit data, not a manifest content document. Invalid JSON or a non-member alias fails the load.
    for (const assets::PackInfo& p : packs.packs()) {
        const auto path = p.dir / "art" / "clips.json";
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) continue;
        assets::ClipFile file;
        if (auto e = assets::load_clip_file(path, file)) {
            errors.push_back(p.id + ": art/clips.json: " + *e);
            continue;
        }
        for (auto& kit : file.kits) {
            if (clip_by_id_.find(kit.id) != clip_by_id_.end())
                errors.push_back(p.id + ": art/clips.json: duplicate kit '" + kit.id + "'");
            else
                clip_by_id_.emplace(kit.id, std::move(kit));
        }
    }
    for (const assets::PackDocument& d : packs.documents()) {
        if (!d.doc.ok || d.doc.current.type != "spell") continue;
        const std::string& pack_id = packs.packs()[d.pack].id;
        try {
            if (auto e = add_spell(d.doc.data)) errors.push_back(pack_id + ":" + d.path + ": " + *e);
        } catch (const std::exception& ex) {
            errors.push_back(pack_id + ":" + d.path + ": " + ex.what());
        }
    }
    // item@1 (EQUIPMENT.md 9): the def table. Archetype load reads it for worn armor and shields
    // (possession). Combat with CombatOptions::equipment on reads it again for the loadout.
    for (const assets::PackDocument& d : packs.documents()) {
        if (!d.doc.ok || d.doc.current.type != "item") continue;
        const std::string& pack_id = packs.packs()[d.pack].id;
        try {
            if (auto e = add_item(d.doc.data)) errors.push_back(pack_id + ":" + d.path + ": " + *e);
        } catch (const std::exception& ex) {
            errors.push_back(pack_id + ":" + d.path + ": " + ex.what());
        }
    }
    for (const assets::PackDocument& d : packs.documents()) {
        if (!d.doc.ok || (d.doc.current.type != "monster" && d.doc.current.type != "character")) continue;
        const std::string& pack_id = packs.packs()[d.pack].id;
        try {
            if (auto e = add(d.doc.data, d.doc.current.type, pack_id, d.doc.declared.version, packs.packs()[d.pack].dir.string()))
                errors.push_back(pack_id + ":" + d.path + ": " + *e);
        } catch (const std::exception& ex) {
            errors.push_back(pack_id + ":" + d.path + ": " + ex.what());
        }
    }
    // Explicit Change Shape forms[] are checked after every monster is loaded, so a form that sorts
    // earlier or later in the same pack, or that lives in a dependency pack or a later pack of this
    // load, is visible. Only load() rejects an unknown id. add() does not, and must not: it sees only
    // monsters already inserted, so the same id would be refused or kept depending on add order. An
    // owner added before its form (a later same-pack document, or a later pack) is a valid load and
    // would be refused. A form that sorts first, or that comes from a dependency pack, is visible only
    // because it was inserted earlier. The finished set exists only after this loop.
    // The check is existence-only by design: an explicit list bypasses the D4 / D4(e) / D4(f) pool
    // filters, and a form that exists is kept even when a select pool would have dropped it. Wild
    // Shape still resolves at use time.
    for (const auto& [id, a] : by_id_)
        for (const auto& [fid, ff] : a.form_features) {
            (void)fid;
            if ((ff.sub_kind != Archetype::FormSubKind::ChangeShapeMerge &&
                 ff.sub_kind != Archetype::FormSubKind::ChangeShapeReplace) ||
                ff.select_pool)
                continue;
            for (const std::string& form : ff.forms)
                if (by_id_.find(form) == by_id_.end())
                    errors.push_back(a.pack_id + ":" + id + ": change_shape: unknown form '" + form + "'");
        }
    // Summon archetypes resolve after every monster is loaded (same order as Change Shape forms).
    resolve_ready_summons();
    for (const auto& p : pending_summons_) {
        for (const auto& id : p.options.archetypes)
            if (!find(id))
                errors.push_back(p.content_id + ": unknown summon archetype '" + id + "'");
    }
    pending_summons_.clear();
    // Spellcasting references must resolve to a loaded spell@1 (same rule as the validator).
    for (const auto& [id, a] : by_id_)
        {
            for (const std::string& sid : a.spell_ids) {
                const rules5e::SpellDef* d = spells_->find(rules5e::spell_id_of(sid));
                if (!d || d->content_id != sid) errors.push_back(a.pack_id + ":" + id + ": spellcasting.spells '" + sid + "' is not a loaded spell@1");
            }
            for (const std::string& sid : a.innate_spell_ids) {
                const rules5e::SpellDef* d = spells_->find(rules5e::spell_id_of(sid));
                if (!d || d->content_id != sid) errors.push_back(a.pack_id + ":" + id + ": spellcasting.innate '" + sid + "' is not a loaded spell@1");
            }
        }
    return errors;
}

std::vector<std::string> ContentLibrary::load_pack(const std::string& pack_dir) {
    return load(assets::PackSet::from_pack_dir(pack_dir));
}

std::optional<std::string> ContentLibrary::add_summon_spell(const rules5e::SpellDef& def, SummonOptions options) {
    if (def.kind != rules5e::SpellEffectKind::Summon) return def.content_id + ": not a Summon spell";
    if (options.archetypes.empty() || options.archetypes.size() > 255) return def.content_id + ": summon needs 1..255 archetypes";
    for (const auto& id : options.archetypes)
        if (!find(id)) return def.content_id + ": unknown summon archetype '" + id + "'";
    if (spells_->find(def.id) || summons_.count(def.id)) return def.content_id + ": duplicate spell id";
    if (options.max_count && *options.max_count == 0) return def.content_id + ": summon max_count must be 1..255";
    rules5e::SpellDef d = def;
    // Absent max_count follows the printed cap: one creature on table Any (Find Familiar),
    // and 32 on CrBand (Conjure Animals at a 9th-level slot: 8 x 4). A present cap is written as given.
    if (options.max_count) d.summon.max_count = *options.max_count;
    else d.summon.max_count = options.table == SummonOptions::Table::CrBand ? uint8_t(32) : uint8_t(1);
    if (options.max_count && options.table == SummonOptions::Table::CrBand)
        for (unsigned lvl = std::max<unsigned>(def.level, 1); lvl <= 9; ++lvl) {
            const unsigned mult = lvl >= 9 ? 4 : lvl >= 7 ? 3 : lvl >= 5 ? 2 : 1;
            for (unsigned n : {1u, 2u, 4u, 8u})
                if (n * mult > *options.max_count)
                    warnings_.push_back(def.content_id + ": summon max_count " + std::to_string(*options.max_count) +
                                        " clips the CR band count " + std::to_string(n * mult) + " at slot level " +
                                        std::to_string(lvl));
        }
    spells_->add(d);
    summons_[def.id] = std::move(options);
    return std::nullopt;
}

const SummonOptions* ContentLibrary::summon_options(uint32_t spell_id) const {
    auto it = summons_.find(spell_id);
    return it == summons_.end() ? nullptr : &it->second;
}

std::optional<uint8_t> ContentLibrary::summon_max_slot(uint32_t spell_id) const {
    auto it = summon_max_slot_.find(spell_id);
    if (it == summon_max_slot_.end()) return std::nullopt;
    return it->second;
}

bool ContentLibrary::summon_requires_sight(uint32_t spell_id) const {
    auto it = summon_requires_sight_.find(spell_id);
    return it == summon_requires_sight_.end() ? true : it->second;
}

const std::map<uint8_t, uint8_t>* ContentLibrary::summon_gm_options(uint32_t spell_id) const {
    auto it = summon_gm_options_.find(spell_id);
    return it == summon_gm_options_.end() ? nullptr : &it->second;
}

const Archetype* ContentLibrary::find(const std::string& id) const {
    auto it = by_id_.find(id);
    return it == by_id_.end() ? nullptr : &it->second;
}

} // namespace eng::sim
