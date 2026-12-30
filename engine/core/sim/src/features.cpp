#include "sim/features.hpp"

#include <algorithm>
#include <cctype>
#include <optional>
#include <set>
#include <utility>

#include "rules5e/armor.hpp"
#include "rules5e/font_of_magic.hpp"

#include "rules5e_content/spell_loader.hpp"
#include "sim/content.hpp"

namespace eng::sim {

std::string equipment_entry_id(const assets::Json& entry) {
    if (entry.is_string()) return entry.get<std::string>();
    if (!entry.is_object()) return {};
    if (auto it = entry.find("item"); it != entry.end() && it->is_string()) return it->get<std::string>();
    if (auto jt = entry.find("id"); jt != entry.end() && jt->is_string()) return jt->get<std::string>();
    return {};
}

using assets::Json;

namespace {
bool has_property(const Json& action, const char* p) {
    auto it = action.find("properties");
    if (it == action.end() || !it->is_array()) return false;
    for (const auto& v : *it)
        if (v.is_string() && v.get_ref<const std::string&>() == p) return true;
    return false;
}

// "fighter_level" -> that class's level; "level" -> total level; integer -> itself.
std::optional<int> resolve_amount(const Json& doc, const Json& v) {
    if (v.is_number_integer()) return v.get<int>();
    if (!v.is_string()) return std::nullopt;
    const std::string& s = v.get_ref<const std::string&>();
    if (s == "level") return doc.value("level", 0);
    const std::string suffix = "_level";
    if (s.size() > suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0) {
        const std::string cls = s.substr(0, s.size() - suffix.size());
        int lvl = 0;
        for (const auto& c : doc.value("classes", Json::array()))
            if (c.value("class", "") == cls) lvl += c.value("level", 0);
        return lvl;
    }
    return std::nullopt;
}

std::optional<std::string> apply_damage_bonus(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    const auto amount = f.effect.find("amount");
    if (amount == f.effect.end() || !amount->is_number_integer()) return f.id + ": damage_bonus needs integer amount";
    const std::string cond = f.effect.value("condition", "");
    const ActionPredicate* pred = cond.empty() ? nullptr : ctx.registry.condition(cond);
    if (!cond.empty() && !pred) return f.id + ": unknown condition '" + cond + "'";
    for (std::size_t i = 0; i < a.base.attacks.size(); ++i)
        if (!pred || (*pred)(ctx.doc, *ctx.attack_actions[i]))
            a.base.attacks[i].damage.bonus = int16_t(a.base.attacks[i].damage.bonus + amount->get<int>());
    return std::nullopt;
}

std::optional<std::string> apply_bonus_action_grant(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    const auto acts = f.effect.find("actions");
    if (acts == f.effect.end() || !acts->is_array()) return f.id + ": bonus_action_grant needs actions[]";
    std::vector<rules5e::ActionKind> ks;
    for (const auto& v : *acts) {
        const std::string s = v.is_string() ? v.get<std::string>() : "";
        rules5e::ActionKind k;
        if (s == "dash") k = rules5e::ActionKind::Dash;
        else if (s == "disengage") k = rules5e::ActionKind::Disengage;
        else if (s == "hide") k = rules5e::ActionKind::Hide;
        else if (s == "dodge") k = rules5e::ActionKind::Dodge;
        else if (s == "use_object") k = rules5e::ActionKind::UseObject;   // 7.2y Fast Hands (UseObject 1..3)
        else return f.id + ": bonus_action_grant: unsupported action '" + s + "'";
        ks.push_back(k);
    }
    // 7.2zb (Patient Defense / Step of the Wind): `usage` {kind: pool, pool, cost?} makes each listed action cost pool points
    // as a bonus action (rules5e::BonusActionCost). Dash / disengage / dodge only; @4 files only (an older file is refused,
    // never silently free). An action another grant already gives for free stays free (no cost entry).
    rules5e::BonusActionCost cost{};
    bool costed = false;
    if (const auto u = f.effect.find("usage"); u != f.effect.end()) {
        if (ctx.declared_version != 0 && ctx.declared_version < 4) return f.id + ": bonus_action_grant: usage needs a @4 file";
        if (!u->is_object() || u->value("kind", "") != "pool") return f.id + ": bonus_action_grant: usage must be {kind: pool, pool, cost?}";
        for (auto it = u->begin(); it != u->end(); ++it)
            if (it.key() != "kind" && it.key() != "pool" && it.key() != "cost") return f.id + ": bonus_action_grant: usage: unknown key '" + it.key() + "'";
        const std::string pid = u->value("pool", "");
        const int pc = u->value("cost", 1);
        if (pc < 1 || pc > 65535) return f.id + ": bonus_action_grant: bad pool cost";
        bool found = false;
        for (const auto& r : a.resources) found = found || r.id == pid;
        if (!found) return f.id + ": bonus_action_grant: usage names unknown (or unlimited) pool '" + pid + "'";
        cost.pool = rules5e::spell_id_of(pid); cost.cost = uint16_t(pc); costed = true;
    }
    for (rules5e::ActionKind k : ks) {
        if (costed) {
            if (k != rules5e::ActionKind::Dash && k != rules5e::ActionKind::Disengage && k != rules5e::ActionKind::Dodge)
                return f.id + ": bonus_action_grant: usage covers dash, disengage and dodge only";
            const bool free_already = (a.base.bonus_action_grants & rules5e::bit(k)) != 0 &&
                std::none_of(a.base.bonus_action_costs.begin(), a.base.bonus_action_costs.end(), [&](const auto& c) { return c.kind == k; });
            if (!free_already) { cost.kind = k; a.base.bonus_action_costs.push_back(cost); }
        } else   // a free grant replaces an earlier costed one
            std::erase_if(a.base.bonus_action_costs, [&](const auto& c) { return c.kind == k; });
        a.base.bonus_action_grants |= rules5e::bit(k);
    }
    return std::nullopt;
}

// 7.2zb (T&C Agonizing / Repelling Blast): static {kind: spell_mod, spell, damage_bonus_ability?, on_hit_push_ft?}: each attack
// hit (beam) of that spell adds the ability's modifier to its damage and/or pushes the target (rules5e::SpellMod, forced movement).
// Characters only; @4 files only (an older file lists it inert). A spell the creature never casts is harmless (never matches);
// the validator warns when it is not in the document's spells and errors when the pack does not define it.
std::optional<std::string> apply_spell_mod(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "spell" && it.key() != "damage_bonus_ability" && it.key() != "on_hit_push_ft")
            return f.id + ": spell_mod: unknown key '" + it.key() + "'";
    if (a.schema_type == "monster") return f.id + ": spell_mod: not valid on monsters";
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (spell_mod)");
        return std::nullopt;
    }
    rules5e::SpellMod m{};
    const auto sp = f.effect.find("spell");
    if (sp == f.effect.end() || !sp->is_string() || sp->get<std::string>().empty()) return f.id + ": spell_mod needs spell";
    m.spell_id = rules5e::spell_id_of(sp->get<std::string>());
    bool any = false;
    if (const auto ab = f.effect.find("damage_bonus_ability"); ab != f.effect.end()) {
        static const char* const names[] = {"str", "dex", "con", "int", "wis", "cha"};
        const std::string s = ab->is_string() ? ab->get<std::string>() : "";
        for (uint8_t i = 0; i < 6; ++i) if (s == names[i]) m.damage_ability = i;
        if (m.damage_ability == 0xFF) return f.id + ": spell_mod: bad damage_bonus_ability";
        any = true;
    }
    if (const auto pu = f.effect.find("on_hit_push_ft"); pu != f.effect.end()) {
        const int ft = pu->is_number_integer() ? pu->get<int>() : 0;
        if (ft < 5 || ft > 30 || ft % 5 != 0) return f.id + ": spell_mod: on_hit_push_ft must be 5..30, a multiple of 5";
        m.push_ft = uint16_t(ft); any = true;
    }
    if (!any) return f.id + ": spell_mod needs damage_bonus_ability or on_hit_push_ft";
    a.base.spell_mods.push_back(m);
    return std::nullopt;
}

// 7.2zc (T&C Disciple of Life): static {kind: heal_bonus, flat?: 0..10, per_spell_level: bool}: every creature a Heal effect of a
// spell cast with a slot of level 1+ heals regains flat (+ the slot level) more (rules5e::Combatant::heal_bonus_*). Characters
// only; @4 files only (an older file lists it inert). Two declarations add their flat parts (the per-level part does not stack).
std::optional<std::string> apply_heal_bonus(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "flat" && it.key() != "per_spell_level")
            return f.id + ": heal_bonus: unknown key '" + it.key() + "'";
    if (a.schema_type == "monster") return f.id + ": heal_bonus: not valid on monsters";
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (heal_bonus)");
        return std::nullopt;
    }
    const auto pl = f.effect.find("per_spell_level");
    if (pl == f.effect.end() || !pl->is_boolean()) return f.id + ": heal_bonus needs per_spell_level (true or false)";
    int flat = 0;
    if (const auto fl = f.effect.find("flat"); fl != f.effect.end()) {
        flat = fl->is_number_integer() ? fl->get<int>() : -1;
        if (flat < 0 || flat > 10) return f.id + ": heal_bonus: flat must be an integer 0..10";
    }
    a.base.has_heal_bonus = true;
    a.base.heal_bonus_flat = int8_t(std::min(127, int(a.base.heal_bonus_flat) + flat));
    a.base.heal_bonus_per_level = a.base.heal_bonus_per_level || pl->get<bool>();
    return std::nullopt;
}

// Multiattack (static): declared options, each an ordered list of this creature's attack action ids made
// with one Attack action. `options: [{id, attacks: [...]}]`, or the shorthand `attacks: [...]` = one option
// named "multiattack". Option order is the order content declares them (the AI prefers earlier ones).
std::optional<std::string> apply_multiattack(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    // Batch 3 (Lich-approved): an option's `count_dice` ("1d4"; monster@5 only) names ONE attack made a rolled number
    // of times (SRD 5.1 violet fungus: "The violet fungus makes 1d4 Rotting Touch attacks.").
    // B7: engulf_both_hits on an option (Shambling Mound). Parsed here; content.cpp compiles the SpellDef.
    // Phase 2.2 (SRD 5.1 Multiattack conditions, CONTENT_CONVENTIONS section 81): parsed into Cond, checked against the
    // option's attacks below and compiled in content.cpp.
    struct Cond { bool distinct = false; std::vector<std::string> after_hit; std::string in_place_of_one; std::vector<std::string> lead_in_place_of; bool lead_required = false; };
    struct Opt { std::string id; const Json* list; const Json* count; std::string rider; std::optional<Archetype::EngulfBothSpec> engulf; std::string lead; std::vector<Archetype::InsteadPair> instead; Cond cond; };
    auto take_conditions = [&](const Json& o, const std::string& where, Cond& c) -> std::optional<std::string> {
        const bool any = o.contains("distinct_targets") || o.contains("after_hit_same_target") || o.contains("in_place_of_one") ||
                         o.contains("lead_in_place_of") || o.contains("lead_required");
        if (!any) return std::nullopt;
        if (a.schema_type != "monster" || (ctx.declared_version != 0 && ctx.declared_version < 5))
            return where + ": multiattack conditions need a monster@5 file";
        if (auto it = o.find("distinct_targets"); it != o.end()) {
            if (!it->is_boolean() || !it->get<bool>()) return where + ": distinct_targets must be true";
            c.distinct = true;
        }
        auto id_list = [&](const char* key, std::vector<std::string>& out) -> std::optional<std::string> {
            auto it = o.find(key);
            if (it == o.end()) return std::nullopt;
            if (!it->is_array() || it->empty()) return where + ": " + key + " must name attacks of this option";
            for (const Json& n : *it) {
                if (!n.is_string() || n.get<std::string>().empty()) return where + ": " + key + " must name attacks of this option";
                out.push_back(n.get<std::string>());
            }
            return std::nullopt;
        };
        if (auto e = id_list("after_hit_same_target", c.after_hit)) return e;
        if (auto e = id_list("lead_in_place_of", c.lead_in_place_of)) return e;
        if (auto it = o.find("in_place_of_one"); it != o.end()) {
            if (!it->is_object()) return where + ": in_place_of_one must be {attack, while}";
            for (auto k = it->begin(); k != it->end(); ++k)
                if (k.key() != "attack" && k.key() != "while") return where + ": in_place_of_one: unknown key '" + k.key() + "'";
            const auto at = it->find("attack");
            if (at == it->end() || !at->is_string() || at->get<std::string>().empty()) return where + ": in_place_of_one needs an attack";
            const auto wh = it->find("while");
            if (wh == it->end() || !wh->is_string() || wh->get<std::string>() != "flying")
                return where + ": in_place_of_one while must be flying";
            c.in_place_of_one = at->get<std::string>();
        }
        if (auto it = o.find("lead_required"); it != o.end()) {
            if (!it->is_boolean() || !it->get<bool>()) return where + ": lead_required must be true";
            c.lead_required = true;
        }
        return std::nullopt;
    };
    std::vector<Opt> opts;
    auto count_of = [](const Json& o) -> const Json* { auto c = o.find("count_dice"); return c == o.end() ? nullptr : &*c; };
    auto take_rider = [](const Json& o) -> std::optional<std::string> {
        auto fr = o.find("free_rider");
        if (fr == o.end()) return std::string{};
        if (!fr->is_string() || fr->get<std::string>().empty()) return std::nullopt;
        return fr->get<std::string>();
    };
    auto take_lead = [](const Json& o) -> std::optional<std::string> {
        auto la = o.find("lead_action");
        if (la == o.end()) return std::string{};
        if (!la->is_string() || la->get<std::string>().empty()) return std::nullopt;
        return la->get<std::string>();
    };
    // C-T T10. The variant_of check is in content.cpp, once attacks exist. This only reads the object.
    auto take_instead = [&](const Json& o, const std::string& where)
        -> std::pair<std::optional<std::string>, std::vector<Archetype::InsteadPair>> {
        auto it = o.find("instead");
        if (it == o.end()) return {std::nullopt, {}};
        if (a.schema_type != "monster" || (ctx.declared_version != 0 && ctx.declared_version < 5))
            return {where + ": instead needs a monster@5 file", {}};
        if (!it->is_object() || it->empty()) return {where + ": instead names no attack of this option", {}};
        std::vector<Archetype::InsteadPair> pairs;
        for (auto k = it->begin(); k != it->end(); ++k) {
            if (k.key().empty() || !k.value().is_string() || k.value().get<std::string>().empty())
                return {where + ": instead: the alternate must be a variant_of that attack", {}};
            pairs.push_back({k.key(), k.value().get<std::string>()});
        }
        return {std::nullopt, std::move(pairs)};
    };
    auto take_engulf = [](const Json& o, const std::string& where)
        -> std::pair<std::optional<std::string>, std::optional<Archetype::EngulfBothSpec>> {
        auto it = o.find("engulf_both_hits");
        if (it == o.end()) return {std::nullopt, std::nullopt};
        if (!it->is_object()) return {where + ": engulf_both_hits must be an object", std::nullopt};
        for (auto k = it->begin(); k != it->end(); ++k)
            if (k.key() != "max_size" && k.key() != "escape_dc" && k.key() != "while" && k.key() != "damage")
                return {where + ": engulf_both_hits: unknown key '" + k.key() + "'", std::nullopt};
        Archetype::EngulfBothSpec spec;
        static const char* kSizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
        const auto ms = it->find("max_size");
        int sz = -1;
        if (ms != it->end() && ms->is_string())
            for (int i = 0; i < 6; ++i) if (ms->get<std::string>() == kSizes[i]) sz = i;
        if (sz < 0) return {where + ": bad engulf_both_hits max_size", std::nullopt};
        spec.max_size = int8_t(sz);
        const auto dc = it->find("escape_dc");
        if (dc == it->end() || !dc->is_number_integer()) return {where + ": bad engulf_both_hits escape_dc", std::nullopt};
        const int n = dc->get<int>();
        if (n < 1 || n > 30) return {where + ": bad engulf_both_hits escape_dc", std::nullopt};
        spec.escape_dc = int8_t(n);
        const auto wh = it->find("while");
        if (wh == it->end() || !wh->is_string() || wh->get<std::string>() != "blinded")
            return {where + ": engulf_both_hits while must be blinded", std::nullopt};
        const auto dm = it->find("damage");
        if (dm == it->end() || !dm->is_object()) return {where + ": engulf_both_hits needs damage {dice, type}", std::nullopt};
        for (auto k = dm->begin(); k != dm->end(); ++k)
            if (k.key() != "dice" && k.key() != "type")
                return {where + ": engulf_both_hits: unknown key '" + k.key() + "'", std::nullopt};
        auto dice = dm->contains("dice") && (*dm)["dice"].is_string() ? parse_dice((*dm)["dice"].get<std::string>()) : std::nullopt;
        auto ty = dm->contains("type") && (*dm)["type"].is_string() ? damage_type_from_name((*dm)["type"].get<std::string>()) : std::nullopt;
        if (!dice || !ty) return {where + ": bad engulf_both_hits damage", std::nullopt};
        spec.damage = *dice; spec.damage_type = *ty;
        return {std::nullopt, spec};
    };
    if (auto o = f.effect.find("options"); o != f.effect.end()) {
        if (!o->is_array() || o->empty()) return f.id + ": multiattack options must be a non-empty array";
        for (const Json& x : *o) {
            if (!x.is_object() || !x.contains("id") || !x["id"].is_string()) return f.id + ": multiattack option needs an id";
            const std::string oid = x["id"].get<std::string>();
            auto rider = take_rider(x);
            if (!rider) return f.id + ": multiattack option '" + oid + "': free_rider must name an action";
            auto lead = take_lead(x);
            if (!lead) return f.id + ": multiattack option '" + oid + "': lead_action must name an action";
            auto [eerr, spec] = take_engulf(x, f.id + ": multiattack option '" + oid + "'");
            if (eerr) return *eerr;
            auto [ierr, instead] = take_instead(x, f.id + ": multiattack option '" + oid + "'");
            if (ierr) return *ierr;
            Cond cond;
            if (auto e = take_conditions(x, f.id + ": multiattack option '" + oid + "'", cond)) return *e;
            opts.push_back({oid, &x["attacks"], count_of(x), *rider, spec, *lead, std::move(instead), std::move(cond)});
        }
    } else if (auto at = f.effect.find("attacks"); at != f.effect.end()) {
        auto rider = take_rider(f.effect);
        if (!rider) return f.id + ": multiattack free_rider must name an action";
        auto lead = take_lead(f.effect);
        if (!lead) return f.id + ": multiattack option 'multiattack': lead_action must name an action";
        auto [eerr, spec] = take_engulf(f.effect, f.id + ": multiattack option 'multiattack'");
        if (eerr) return *eerr;
        auto [ierr, instead] = take_instead(f.effect, f.id + ": multiattack option 'multiattack'");
        if (ierr) return *ierr;
        Cond cond;
        if (auto e = take_conditions(f.effect, f.id + ": multiattack option 'multiattack'", cond)) return *e;
        opts.push_back({"multiattack", &*at, count_of(f.effect), *rider, spec, *lead, std::move(instead), std::move(cond)});
    } else {
        return f.id + ": multiattack needs options[] or attacks[]";
    }
    for (const auto& [oid, list, count, rider, engulf, lead, instead, cond] : opts) {
        if (oid.empty()) return f.id + ": multiattack option id is empty";
        for (const auto& d : a.multiattack_decls)
            if (d.id == oid) return f.id + ": duplicate multiattack option '" + oid + "'";
        if (!list->is_array() || list->empty() || list->size() > 255)
            return f.id + ": multiattack option '" + oid + "' needs 1..255 attacks";
        Archetype::MultiattackDecl d;
        d.id = oid;
        for (const Json& n : *list) {
            const std::string aid = n.is_string() ? n.get<std::string>() : "";
            bool found = false;
            for (std::size_t i = 0; i < ctx.attack_actions.size() && !found; ++i)
                if (ctx.attack_actions[i]->value("id", "") == aid) { d.attacks.push_back(uint8_t(i)); found = true; }
            if (!found) return f.id + ": multiattack option '" + oid + "' names unknown attack action '" + aid + "'";
        }
        if (count) {
            if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": multiattack count_dice needs a monster@5 file";
            auto cd = count->is_string() ? parse_dice(count->get<std::string>()) : std::nullopt;
            if (!cd || cd->count == 0 || cd->sides == 0 || cd->bonus != 0)
                return f.id + ": multiattack option '" + oid + "': count_dice must be dice like \"1d4\"";
            if (d.attacks.size() != 1) return f.id + ": multiattack option '" + oid + "': count_dice needs exactly one attack";
            d.count_dice = *cd;
        }
        if (!rider.empty()) {   // B3b: one save after the attacks, not an action. Resolved to a spell id once save_effects compile.
            if (a.schema_type != "monster" || (ctx.declared_version != 0 && ctx.declared_version < 5))
                return f.id + ": multiattack free_rider needs a monster@5 file";
            if (d.count_dice.count > 0)
                return f.id + ": multiattack option '" + oid + "': free_rider can't be combined with count_dice";
            d.free_rider = rider;
        }
        if (engulf) {   // B7: both hits on the same creature engulf it. Not a cast.
            if (a.schema_type != "monster" || (ctx.declared_version != 0 && ctx.declared_version < 5))
                return f.id + ": multiattack engulf_both_hits needs a monster@5 file";
            if (d.count_dice.count > 0)
                return f.id + ": multiattack option '" + oid + "': engulf_both_hits can't be combined with count_dice";
            if (!d.free_rider.empty())
                return f.id + ": multiattack option '" + oid + "': engulf_both_hits can't be combined with free_rider";
            if (d.attacks.size() < 2)
                return f.id + ": multiattack option '" + oid + "': engulf_both_hits needs at least two attacks";
            d.engulf_both_hits = *engulf;
        }
        if (!lead.empty()) d.lead_action = lead;
        d.instead = instead;
        // Phase 2.2: the conditions name this option's own attacks; ids resolve in content.cpp.
        const std::string where = f.id + ": multiattack option '" + oid + "'";
        const bool has_cond = cond.distinct || !cond.after_hit.empty() || !cond.in_place_of_one.empty() ||
                              !cond.lead_in_place_of.empty() || cond.lead_required;
        if (has_cond && (d.count_dice.count > 0 || !d.free_rider.empty() || d.engulf_both_hits))
            return where + ": multiattack conditions take no count_dice, free_rider or engulf_both_hits";
        auto in_option = [&](const std::string& aid) {
            for (const Json& n : *list) if (n.is_string() && n.get<std::string>() == aid) return true;
            return false;
        };
        if (cond.distinct && (d.attacks.size() < 2 || d.attacks.size() > 8))
            return where + ": distinct_targets needs 2..8 attacks";
        for (const auto& aid : cond.after_hit) {
            if (!in_option(aid)) return where + ": after_hit_same_target names no attack of this option";
            if ((*list)[0].get<std::string>() == aid) return where + ": after_hit_same_target can't gate the first attack";
        }
        if (!cond.in_place_of_one.empty()) {
            if (in_option(cond.in_place_of_one)) return where + ": in_place_of_one names an attack of this option";
            if (!instead.empty()) return where + ": in_place_of_one can't be combined with instead";
            bool known = false;
            for (const Json* act : ctx.attack_actions) known = known || act->value("id", "") == cond.in_place_of_one;
            if (!known) return where + ": in_place_of_one names unknown attack action '" + cond.in_place_of_one + "'";
        }
        if ((!cond.lead_in_place_of.empty() || cond.lead_required) && lead.empty())
            return where + ": lead_in_place_of and lead_required need a lead_action";
        if (!cond.lead_in_place_of.empty()) {
            if (cond.lead_required) return where + ": lead_in_place_of can't be combined with lead_required";
            if (!cond.after_hit.empty()) return where + ": lead_in_place_of can't be combined with after_hit_same_target";
            if (cond.lead_in_place_of.size() != 2 || cond.lead_in_place_of[0] == cond.lead_in_place_of[1])
                return where + ": lead_in_place_of names two different attacks";
            for (const auto& aid : cond.lead_in_place_of) {
                int n = 0;
                for (const Json& x : *list) n += x.is_string() && x.get<std::string>() == aid;
                if (n != 1) return where + ": lead_in_place_of names attacks made once in this option";
            }
        }
        d.distinct_targets = cond.distinct;
        d.after_hit_same_target = cond.after_hit;
        d.in_place_of_one = cond.in_place_of_one;
        d.lead_in_place_of = cond.lead_in_place_of;
        d.lead_required = cond.lead_required;
        a.multiattack_decls.push_back(std::move(d));
    }
    return std::nullopt;
}

// Qualified resistances / immunities ("from nonmagical attacks [that aren't silvered / adamantine]").
std::optional<std::string> mitigation_masks(const FeatureDecl& f, const char* key, rules5e::QualifiedDamageMask& m) {
    auto it = f.effect.find(key);
    if (it == f.effect.end()) return std::nullopt;
    if (!it->is_object()) return f.id + ": damage_mitigation " + key + " must be an object";
    for (const auto& [qual, list] : it->items()) {
        uint32_t* mask = qual == "nonmagical"                   ? &m.nonmagical
                         : qual == "nonmagical_not_silvered"    ? &m.nonmagical_not_silvered
                         : qual == "nonmagical_not_adamantine"  ? &m.nonmagical_not_adamantine
                                                                 : nullptr;
        if (!mask) return f.id + ": damage_mitigation: unknown qualifier '" + qual + "'";
        if (!list.is_array()) return f.id + ": damage_mitigation " + qual + " must be an array of damage types";
        for (const auto& n : list) {
            auto t = damage_type_from_name(n.is_string() ? n.get<std::string>() : "");
            if (!t) return f.id + ": damage_mitigation: bad damage type in " + qual;
            *mask |= rules5e::bit(*t);
        }
    }
    return std::nullopt;
}

std::optional<std::string> apply_damage_mitigation(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    if (!f.effect.contains("resistances") && !f.effect.contains("immunities"))
        return f.id + ": damage_mitigation needs resistances and/or immunities";
    if (auto e = mitigation_masks(f, "resistances", a.base.resist_qualified)) return e;
    return mitigation_masks(f, "immunities", a.base.immune_qualified);
}

// Magic Weapons: every attack counts as magical (bypasses "nonmagical" resistance / immunity).
std::optional<std::string> apply_magic_weapons(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    for (auto& at : a.base.attacks) at.qualifiers |= rules5e::kAttackMagical;
    a.magic_weapons = true;   // D7b: build_form re-applies the flag to a Change Shape form's attack rows
    return std::nullopt;
}

std::optional<std::string> apply_self_heal(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    const std::string dice = f.effect.value("dice", "");
    auto d = parse_dice(dice);
    if (!d) return f.id + ": self_heal needs dice";
    if (auto p = f.effect.find("plus"); p != f.effect.end()) {
        auto plus = resolve_amount(ctx.doc, *p);
        if (!plus) return f.id + ": self_heal: cannot resolve plus";
        d->bonus = int16_t(d->bonus + *plus);
    }
    af.heal = *d;
    const std::string cost = f.effect.value("cost", "action");
    if (cost == "bonus_action") af.cost = FeatureCost::BonusAction;
    else if (cost == "reaction")
        return f.id + ": self_heal cost 'reaction' is reserved, not supported by this engine (use action or bonus_action)";
    else if (cost != "action") return f.id + ": unknown cost '" + cost + "'";
    af.uses = uint8_t(f.effect.value("uses", 0));
    // recharge: omitted = never; otherwise short_rest | long_rest (CONTENT_EFFECTS.md). Unknown values
    // are errors rather than silently "never".
    if (auto rc_it = f.effect.find("recharge"); rc_it != f.effect.end()) {
        const std::string rc = rc_it->is_string() ? rc_it->get<std::string>() : std::string("<non-string>");
        if (rc == "short_rest") af.recharge = Recharge::ShortRest;
        else if (rc == "long_rest") af.recharge = Recharge::LongRest;
        else return f.id + ": unknown recharge '" + rc + "' (expected short_rest or long_rest; omit for never)";
    }
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// Row 13: `cost` and `usage` of a grant_action / heal_pool effect -> the ActiveFeature and its rules5e::FeatureSpec.
// usage: at_will (none) | per_day / per_rest (uses, recharge) | pool (declared in resources[]; an `unlimited` pool
// leaves FeatureSpec::pool = 0 so nothing is spent). cost: action (default) | bonus_action | free; reaction is not offered.
std::optional<std::string> fill_spec(Archetype& a, const FeatureDecl& f, ActiveFeature& af, rules5e::FeatureSpec& spec) {
    const std::string cost = f.effect.value("cost", "action");
    if (cost == "action") { af.cost = FeatureCost::Action; spec.cost = 1; }
    else if (cost == "bonus_action") { af.cost = FeatureCost::BonusAction; spec.cost = 2; }
    else if (cost == "free") { af.cost = FeatureCost::Free; spec.cost = 4; }
    else return f.id + ": " + f.kind + " cost '" + cost + "' is not supported (use action, bonus_action or free)";
    const auto u = f.effect.find("usage");
    if (u == f.effect.end()) return std::nullopt;
    if (!u->is_object()) return f.id + ": bad usage";
    const std::string k = u->value("kind", "");
    if (k == "at_will") return std::nullopt;
    if (k == "per_day" || k == "per_rest") {
        const int uses = u->value("uses", 0);
        if (uses < 1 || uses > 255) return f.id + ": bad uses";
        af.uses = uint8_t(uses);
        af.recharge = k == "per_day" || u->value("rest", "long") == "long" ? Recharge::LongRest : Recharge::ShortRest;
        return std::nullopt;
    }
    if (k == "pool") {
        const std::string pid = u->value("pool", "");
        const int pc = u->value("cost", 1);
        if (pc < 1 || pc > 65535) return f.id + ": bad pool cost";
        bool unlimited = false, found = false;
        for (const auto& r : a.resources) found = found || r.id == pid;
        for (const auto& r : a.unlimited_resources) unlimited = unlimited || r == pid;
        if (!found && !unlimited) return f.id + ": usage names unknown pool '" + pid + "'";
        if (!unlimited) { spec.pool = rules5e::spell_id_of(pid); spec.pool_cost = uint16_t(pc); }
        return std::nullopt;
    }
    return f.id + ": unsupported usage kind '" + k + "'";
}

// grant_action (Action Surge): UseFeature adds `count` extra actions to the turn's budget.
std::optional<std::string> apply_grant_action(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx&) {
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    rules5e::FeatureSpec spec;
    if (auto e = fill_spec(a, f, af, spec)) return e;
    const int count = f.effect.value("count", 1);
    if (count < 1 || count > 2) return f.id + ": grant_action count must be 1 or 2";
    spec.grant_actions = uint8_t(count);
    a.feature_specs[fid] = spec;
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// heal_pool (Lay on Hands): the caller / AI sets ActionRequest::amount and target; the pool is charged the amount.
std::optional<std::string> apply_heal_pool(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    rules5e::FeatureSpec spec;
    if (auto e = fill_spec(a, f, af, spec)) return e;
    if (f.effect.contains("per_class_level")) {   // 7.2zd Preserve Life: a split heal paid from the usage pool
        if (f.effect.contains("pool")) return f.id + ": heal_pool: pool and per_class_level don't mix";
        const auto u = f.effect.find("usage");
        if (u == f.effect.end() || !u->is_object() || u->value("kind", "") != "pool" || spec.pool == 0)
            return f.id + ": heal_pool per_class_level needs a usage pool (Channel Divinity)";
        const Json& pcl = f.effect["per_class_level"];
        if (!pcl.is_number_integer() || pcl.get<int>() < 1 || pcl.get<int>() > 10) return f.id + ": heal_pool per_class_level must be an integer 1..10";
        const auto rg = f.effect.find("range_ft");
        if (rg == f.effect.end() || !rg->is_number_integer() || rg->get<int>() < 5 || rg->get<int>() > 120 || rg->get<int>() % 5 != 0)
            return f.id + ": heal_pool range_ft must be a multiple of 5 in 5..120";
        if (f.effect.value("cap", "") != "half_max") return f.id + ": heal_pool cap must be half_max";
        uint32_t excluded = 0;
        if (auto ex = f.effect.find("excludes_types"); ex != f.effect.end()) {
            static const char* names[] = {"aberration", "beast", "celestial", "construct", "dragon", "elemental", "fey",
                                          "fiend", "giant", "humanoid", "monstrosity", "ooze", "plant", "undead"};
            if (!ex->is_array()) return f.id + ": heal_pool excludes_types must be a list of unique creature types";
            for (const Json& t : *ex) {
                uint32_t b = 0;
                for (int k = 0; k < 14; ++k) if (t.is_string() && t.get<std::string>() == names[k]) b = 1u << k;
                if (b == 0 || (excluded & b)) return f.id + ": heal_pool excludes_types must be a list of unique creature types";
                excluded |= b;
            }
        }
        int level = 0;   // `class` (optional): that class's level; absent: the total character level
        const std::string cls = f.effect.value("class", "");
        for (const Json& c : ctx.doc.value("classes", Json::array()))
            if (c.is_object() && (cls.empty() || c.value("class", "") == cls)) level += c.value("level", 0);
        if (level == 0 && cls.empty()) level = ctx.doc.value("level", 0);
        if (level < 1) return f.id + ": heal_pool per_class_level has no class level to resolve against";
        spec.split_pool = uint16_t(std::min(65535, pcl.get<int>() * level));
        spec.split_range_ft = uint16_t(rg->get<int>());
        spec.split_cap_half = true;
        spec.split_excluded = excluded;
        a.feature_specs[fid] = spec;
        a.active.push_back(std::move(af));
        return std::nullopt;
    }
    const std::string pid = f.effect.value("pool", "");
    bool found = false;
    for (const auto& r : a.resources) found = found || r.id == pid;
    if (!found) return f.id + ": heal_pool names unknown (or unlimited) pool '" + pid + "'";
    spec.pool = rules5e::spell_id_of(pid);
    spec.pool_cost = 0;
    spec.heal_pool = true;
    a.feature_specs[fid] = spec;
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// apply_modifier (row 12): Rage, Bardic Inspiration token, Leadership. `modifier` or `modifiers[]` compile to rows the
// feature_modifiers hook hands to rules when the feature is used (UseFeature). A damage `bonus_table` resolves against
// the owner's level in `class` (else the total level). usage kind "pool" is row 13's; other usage shapes are listed
// as unsupported and the feature is not offered.
// 7.2z helpers: closed string-enum arrays (unique items) -> bitmask; false on a bad / repeated entry.
bool enum_bits(const Json& arr, std::initializer_list<const char*> names, uint32_t& out) {
    out = 0;
    if (!arr.is_array() || arr.empty()) return false;
    for (const Json& v : arr) {
        const std::string s = v.is_string() ? v.get<std::string>() : "";
        uint32_t i = 0, hit = 0;
        for (const char* n : names) { if (s == n) hit = 1u << i; ++i; }
        if (hit == 0 || (out & hit)) return false;
        out |= hit;
    }
    return true;
}
constexpr std::initializer_list<const char*> kAbilities7z = {"str", "dex", "con", "int", "wis", "cha"};
constexpr std::initializer_list<const char*> kConditions7z = {"blinded", "charmed", "deafened", "frightened", "grappled",
    "incapacitated", "invisible", "paralyzed", "petrified", "poisoned", "prone", "restrained", "stunned", "unconscious", "exhaustion"};

// 7.2z Danger Sense: apply_modifier {passive: true, advantage_on: {saves: [..]}, when: {save, source_seen?, not_conditions?}}:
// a static Combatant::save_advantages entry per listed save; nothing to activate.
std::optional<std::string> apply_passive_advantage(Archetype& a, const FeatureDecl& f) {
    for (const char* k : {"modifier", "modifiers", "cost", "usage", "duration", "scope", "ends_early", "blocks", "on_end"})
        if (f.effect.contains(k)) return f.id + ": passive: '" + std::string(k) + "' is not allowed";
    const auto ao = f.effect.find("advantage_on");
    const auto w = f.effect.find("when");
    if (ao == f.effect.end() || !ao->is_object() || !ao->contains("saves") || ao->contains("checks") || ao->size() != 1)
        return f.id + ": passive needs advantage_on {saves} only";
    uint32_t saves = 0, when_save = 0, notc = 0;
    if (!enum_bits((*ao)["saves"], kAbilities7z, saves)) return f.id + ": bad advantage_on.saves";
    if (w == f.effect.end() || !w->is_object()) return f.id + ": passive needs when";
    for (auto it = w->begin(); it != w->end(); ++it)
        if (it.key() != "save" && it.key() != "source_seen" && it.key() != "not_conditions") return f.id + ": when: unknown key '" + it.key() + "'";
    if (!enum_bits(Json::array({w->value("save", "")}), kAbilities7z, when_save) || !(saves & when_save))
        return f.id + ": when.save must be one of advantage_on.saves";
    if (auto nc = w->find("not_conditions"); nc != w->end() && !enum_bits(*nc, kConditions7z, notc)) return f.id + ": bad when.not_conditions";
    const auto ss = w->find("source_seen");
    if (ss != w->end() && !ss->is_boolean()) return f.id + ": bad when.source_seen";
    rules5e::SaveAdvantage sa;
    for (int i = 0; i < 6; ++i) if (when_save & (1u << i)) sa.ability = rules5e::Ability(i);
    sa.source_seen = ss == w->end() ? false : ss->get<bool>();
    sa.not_conditions = notc;
    a.base.save_advantages.push_back(sa);
    return std::nullopt;
}

std::optional<std::string> apply_apply_modifier(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    if (auto p = f.effect.find("passive"); p != f.effect.end()) {
        if (!p->is_boolean() || !p->get<bool>()) return f.id + ": passive must be true";
        return apply_passive_advantage(a, f);
    }
    if (f.effect.contains("when")) return f.id + ": when needs passive";
    std::vector<const Json*> mods;
    if (auto m = f.effect.find("modifier"); m != f.effect.end()) mods.push_back(&*m);
    if (auto ms = f.effect.find("modifiers"); ms != f.effect.end() && ms->is_array())
        for (const Json& m : *ms) mods.push_back(&m);
    const auto adv_on = f.effect.find("advantage_on");   // 7.2z Rage: advantage on Str checks and saves
    if ((mods.empty() && adv_on == f.effect.end()) || mods.size() > 16)
        return f.id + ": apply_modifier needs modifier, 1..16 modifiers[] or advantage_on";
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    const std::string cost = f.effect.value("cost", "action");
    if (cost == "bonus_action") af.cost = FeatureCost::BonusAction;
    else if (cost != "action") return f.id + ": apply_modifier cost '" + cost + "' is not supported (use action or bonus_action)";
    rules5e::FeatureSpec pool_spec;   // 7.2y: usage {kind: pool, pool, cost?} spends from resources[] (refused when empty)
    if (auto u = f.effect.find("usage"); u != f.effect.end()) {
        if (!u->is_object() || u->value("kind", "") != "pool") {
            a.unsupported_features.push_back(f.id + " (apply_modifier: usage other than pool)");
            return std::nullopt;
        }
        ActiveFeature tmp; tmp.feature_id = fid;
        if (auto e = fill_spec(a, f, tmp, pool_spec)) return e;
    }
    // scope (7.2y / 7.2z, closed, at least one key): weapon "wielded" (Sacred Weapon), attack melee_weapon | ranged_weapon,
    // ability str | dex (Rage: melee_weapon + str). Read by AttackRoll / Damage rows.
    uint8_t weapon_scope = 0, attack_scope = 0, ability_scope = 0;
    uint32_t from_types = 0;   // 7.2zd scope from_types (Protection from Evil and Good shape): rows with applies_to attackers
    if (auto sc = f.effect.find("scope"); sc != f.effect.end()) {
        if (!sc->is_object() || sc->empty()) return f.id + ": scope needs at least one of weapon, attack, ability";
        for (auto it = sc->begin(); it != sc->end(); ++it) {
            const std::string v = it.value().is_string() ? it.value().get<std::string>() : "";
            if (it.key() == "from_types") {
                static const char* names[] = {"aberration", "beast", "celestial", "construct", "dragon", "elemental", "fey",
                                              "fiend", "giant", "humanoid", "monstrosity", "ooze", "plant", "undead"};
                if (!it.value().is_array() || it.value().empty()) return f.id + ": scope from_types must be a non-empty list of creature types";
                for (const Json& t : it.value()) {
                    uint32_t b = 0;
                    for (int k = 0; k < 14; ++k) if (t.is_string() && t.get<std::string>() == names[k]) b = 1u << k;
                    if (b == 0) return f.id + ": scope from_types must be a non-empty list of creature types";
                    if (from_types & b) return f.id + ": scope from_types items must be unique";
                    from_types |= b;
                }
                continue;
            }
            if (it.key() == "weapon" && v == "wielded") weapon_scope = 1;
            else if (it.key() == "attack" && (v == "melee_weapon" || v == "ranged_weapon")) attack_scope = v == "melee_weapon" ? 1 : 2;
            else if (it.key() == "ability" && (v == "str" || v == "dex")) ability_scope = v == "str" ? 1 : 2;
            else if (it.key() == "target" && v == "marked") return f.id + ": scope: target marked is for spells only";   // 7.2zc
            else return f.id + ": scope: bad key or value '" + it.key() + "'";
        }
    }
    uint32_t ends = 0, blocks = 0;
    if (auto e = f.effect.find("ends_early"); e != f.effect.end() && !enum_bits(*e, {"no_attack_or_damage_since_last_turn", "unconscious"}, ends))
        return f.id + ": bad ends_early";
    if (auto e = f.effect.find("blocks"); e != f.effect.end() && !enum_bits(*e, {"casting", "concentration"}, blocks))
        return f.id + ": bad blocks";
    int exhaustion = 0;
    if (auto e = f.effect.find("on_end"); e != f.effect.end()) {
        if (!e->is_object() || e->size() != 1 || !e->contains("exhaustion") || !(*e)["exhaustion"].is_number_integer())
            return f.id + ": on_end must be {exhaustion: 1..6}";
        exhaustion = (*e)["exhaustion"].get<int>();
        if (exhaustion < 1 || exhaustion > 6) return f.id + ": on_end must be {exhaustion: 1..6}";
    }
    std::vector<rules5e::ModifierSpec> rows;
    const uint32_t source = rules5e::spell_id_of(a.id + "#" + f.id);
    for (std::size_t i = 0; i < mods.size(); ++i) {
        rules5e::ModifierSpec m;
        const Json* table = nullptr;
        if (auto e = rules5e_content::parse_modifier(*mods[i], m, &table); !e.empty()) return f.id + ": " + e;
        if (m.chosen_ability) return f.id + ": modifier ability chosen needs scope target marked";   // 7.2zc: spells only
        if (table) {
            if (m.stat != rules5e::ModStat::Damage) return f.id + ": bonus_table only applies to damage modifiers";
            int level = 0;
            const std::string cls = table->is_object() ? table->value("class", "") : "";
            for (const Json& c : ctx.doc.value("classes", Json::array()))
                if (c.value("class", "") == cls) level += c.value("level", 0);
            if (level == 0 && cls.empty()) level = ctx.doc.value("level", 0);
            if (level < 1) return f.id + ": bonus_table has no level to resolve against";
            const auto bl = table->find("by_level");
            if (bl == table->end() || !bl->is_array()) return f.id + ": bonus_table needs by_level";
            int best_level = 0, value = 0;
            for (const Json& e : *bl)
                if (e.is_object() && e.value("level", 0) <= level && e.value("level", 0) >= best_level) {
                    best_level = e.value("level", 0);
                    value = e.value("value", 0);
                }
            if (best_level == 0) return f.id + ": bonus_table has no entry for level " + std::to_string(level);
            m.bonus = int16_t(value);
        }
        m.source = source;
        m.id = rules5e::spell_id_of(a.id + "#" + f.id + "#m" + std::to_string(i));
        m.weapon_scope = weapon_scope;
        rows.push_back(m);
    }
    if (adv_on != f.effect.end()) {   // 7.2z: Save / AbilityCheck advantage rows, timed like the first modifier (else untimed)
        if (!adv_on->is_object() || adv_on->empty()) return f.id + ": bad advantage_on";
        for (auto it = adv_on->begin(); it != adv_on->end(); ++it) {
            uint32_t bits = 0;
            if ((it.key() != "checks" && it.key() != "saves") || !enum_bits(it.value(), kAbilities7z, bits)) return f.id + ": bad advantage_on";
            for (int ab = 0; ab < 6; ++ab) {
                if (!(bits & (1u << ab))) continue;
                rules5e::ModifierSpec m = rows.empty() ? rules5e::ModifierSpec{} : rows.front();
                m.stat = it.key() == "saves" ? rules5e::ModStat::Save : rules5e::ModStat::AbilityCheck;
                m.bonus = 0; m.die = {0, 0, 0}; m.mode = rules5e::RollMode::Advantage;
                m.has_ability = true; m.ability = rules5e::Ability(ab); m.has_damage_type = false; m.when.clear();
                if (rows.empty()) m.applies_to = rules5e::ModAppliesTo::Self;
                m.source = source;
                m.id = rules5e::spell_id_of(a.id + "#" + f.id + "#m" + std::to_string(rows.size()));
                rows.push_back(m);
            }
        }
    }
    for (auto& m : rows) {   // 7.2z: the effect-level keys on every row (rules act on the source)
        if (from_types != 0 && m.applies_to != rules5e::ModAppliesTo::Attackers) return f.id + ": scope from_types needs applies_to attackers";
        m.from_types = from_types;   // 7.2zd
        m.weapon_scope = weapon_scope;
        if (m.stat == rules5e::ModStat::Damage || m.stat == rules5e::ModStat::AttackRoll) {
            if (attack_scope) m.scope = attack_scope;
            m.scope_ability = ability_scope;
        }
        m.ends_early = uint8_t(ends); m.blocks = uint8_t(blocks); m.on_end_exhaustion = uint8_t(exhaustion);
    }
    a.feature_modifiers[fid] = std::move(rows);
    if (f.effect.contains("usage")) a.feature_specs[fid] = pool_spec;   // 7.2y: the pool gates UseFeature ("not enough resource")
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// 7.2za: the shared closed roll-kind enum (`applies_to`, unique items) of grant_die and the subtract_roll reaction.
constexpr std::initializer_list<const char*> kRollKinds72za = {"attack", "save", "check", "damage"};   // = rules5e kRoll* bits

// grant_die (7.2za, Bardic Inspiration): {die, scale?: [{level, die}] (closed, levels strictly ascending, each above 1),
// class?, range_ft: 1..300, duration: {kind: rounds, n}, applies_to: [attack | save | check | damage], cost?, usage?}.
// Compiles to one HeldDie modifier row the feature_modifiers hook hands to rules on UseFeature (target: an ally, not self).
// The die is the last scale entry at or below the owner's level in `class` (else the total level); below every entry, `die`.
std::optional<std::string> apply_grant_die(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it) {
        static const std::set<std::string> keys = {"kind", "die", "scale", "class", "range_ft", "duration", "applies_to", "cost", "usage"};
        if (!keys.count(it.key())) return f.id + ": grant_die: unknown key '" + it.key() + "'";
    }
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (grant_die)");
        return std::nullopt;
    }
    const auto die_of = [](const Json& j) -> std::optional<rules5e::DiceExpr> {
        // #214 follow-up: plain NdM only (no +modifier), like the schema pattern
        auto d = j.is_string() ? parse_dice(j.get<std::string>()) : std::nullopt;
        if (d && (d->count == 0 || d->bonus != 0)) d = std::nullopt;
        return d;
    };
    const auto base = f.effect.find("die");
    if (base == f.effect.end() || !die_of(*base)) return f.id + ": grant_die needs die";
    rules5e::DiceExpr die = *die_of(*base);
    int level = 0;
    const std::string cls = f.effect.value("class", "");
    for (const Json& c : ctx.doc.value("classes", Json::array()))
        if (c.value("class", "") == cls) level += c.value("level", 0);
    if (!cls.empty()) {   // #214 follow-up: a class the document does not have is an error, not a fallback
        bool has = false;
        for (const Json& c : ctx.doc.value("classes", Json::array())) has = has || c.value("class", "") == cls;
        if (!has) return f.id + ": grant_die class '" + cls + "' is not one of the document's classes";
    }
    if (level == 0 && cls.empty()) level = ctx.doc.value("level", 0);
    if (auto sc = f.effect.find("scale"); sc != f.effect.end()) {
        if (!sc->is_array() || sc->empty() || sc->size() > 20) return f.id + ": grant_die scale must be 1..20 entries";
        int prev = 1;
        for (const Json& e : *sc) {
            if (!e.is_object() || e.size() != 2 || !e.contains("level") || !e["level"].is_number_integer() || !e.contains("die") || !die_of(e["die"]))
                return f.id + ": grant_die scale entries are {level, die}";
            const int lv = e["level"].get<int>();
            if (lv <= prev || lv > 20) return f.id + ": grant_die scale levels must ascend (2..20)";
            prev = lv;
            if (lv <= level) die = *die_of(e["die"]);
        }
    }
    const auto r = f.effect.find("range_ft");
    if (r == f.effect.end() || !r->is_number_integer() || r->get<int>() < 1 || r->get<int>() > 300)
        return f.id + ": grant_die range_ft must be 1..300";
    uint32_t applies = 0;
    if (auto ap = f.effect.find("applies_to"); ap == f.effect.end() || !enum_bits(*ap, kRollKinds72za, applies))
        return f.id + ": grant_die: bad applies_to";
    const auto du = f.effect.find("duration");
    if (du == f.effect.end() || !du->is_object() || du->size() != 2 || du->value("kind", "") != "rounds" || !du->contains("n") ||
        !(*du)["n"].is_number_integer() || (*du)["n"].get<int>() < 1 || (*du)["n"].get<int>() > 65535)
        return f.id + ": grant_die duration must be {kind: rounds, n: 1..65535}";
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    rules5e::FeatureSpec spec;
    if (auto e = fill_spec(a, f, af, spec)) return e;
    if (spec.cost == 4) return f.id + ": grant_die cost must be action or bonus_action";
    rules5e::ModifierSpec m;
    m.stat = rules5e::ModStat::HeldDie;
    m.die = die;
    m.applies_to = rules5e::ModAppliesTo::Target;
    m.expiry = 1; m.rounds = uint16_t((*du)["n"].get<int>());
    m.held_applies = uint8_t(applies);
    m.range_ft = uint16_t(r->get<int>());
    m.source = rules5e::spell_id_of(a.id + "#" + f.id);
    m.id = rules5e::spell_id_of(a.id + "#" + f.id + "#m0");
    a.feature_modifiers[fid] = {m};
    a.feature_specs[fid] = spec;
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// half_proficiency (7.2za, Jack of All Trades): static {on: [checks | initiative]} (closed, unique). Characters only.
std::optional<std::string> apply_half_proficiency(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "on") return f.id + ": half_proficiency: unknown key '" + it.key() + "'";
    if (a.schema_type == "monster") return f.id + ": half_proficiency: not valid on monsters";
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (half_proficiency)");
        return std::nullopt;
    }
    uint32_t on = 0;
    if (auto o = f.effect.find("on"); o == f.effect.end() || !enum_bits(*o, {"checks", "initiative"}, on))
        return f.id + ": half_proficiency: bad on";
    a.base.half_proficiency = uint8_t(a.base.half_proficiency | on);
    return std::nullopt;
}

// R-G5 static feature kinds (character@4 / monster@4).
// attack_bonus {attacks: "ranged" | "melee", amount}: weapon attack rolls (Archery +2 ranged); several sum.
std::optional<std::string> apply_attack_bonus(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    const std::string which = f.effect.value("attacks", "");
    const auto amt = f.effect.find("amount");
    if (amt == f.effect.end() || !amt->is_number_integer()) return f.id + ": attack_bonus needs integer amount";
    int8_t& slot = which == "ranged" ? a.base.attack_bonus_ranged : a.base.attack_bonus_melee;
    if (which != "ranged" && which != "melee") return f.id + ": attack_bonus attacks must be 'ranged' or 'melee'";
    const int v = int(slot) + amt->get<int>();
    if (v < -20 || v > 20) return f.id + ": attack_bonus out of range";
    slot = int8_t(v);
    return std::nullopt;
}
// crit_range {min}: Improved Critical 19, Superior Critical 18; the lowest wins.
std::optional<std::string> apply_crit_range(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    const int m = f.effect.value("min", 0);
    if (m < 2 || m > 20) return f.id + ": crit_range min must be 2..20";
    if (m < a.base.crit_min) a.base.crit_min = int8_t(m);
    return std::nullopt;
}
// ac_bonus {amount, requires_armor}: rules5e::compute_ac with AcInput::armored_bonus (requires_armor) or flat_bonus; the
// difference is added to the content AC. "Wearing armor" (sim has no equipment model): equipment[] names an SRD armor item, or
// armor_class.note names one (e.g. "chain mail, shield"); "natural armor" does not count. Entries take any
// equipment_entry_id form, so character@4 {"item": "srd51.item.chain_mail"} counts.
bool wears_armor(const Json& doc) {
    static const char* kArmor[] = {"padded", "leather", "studded_leather", "hide", "chain_shirt", "scale_mail", "breastplate",
                                   "half_plate", "ring_mail", "chain_mail", "splint", "plate"};
    if (auto eq = doc.find("equipment"); eq != doc.end() && eq->is_array())
        for (const Json& e : *eq) {
            // A namespaced id ("srd51.item.chain_mail") matches on its last '.'-segment, as carries_shield does.
            const std::string id = equipment_entry_id(e);
            const std::size_t dot = id.rfind('.');
            const std::string name = dot == std::string::npos ? id : id.substr(dot + 1);
            for (const char* k : kArmor) if (name == k || name == std::string(k) + "_armor") return true;
        }
    std::string note;
    if (auto ac = doc.find("armor_class"); ac != doc.end() && ac->is_object()) note = ac->value("note", "");
    for (char& ch : note) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    if (note.find("natural armor") != std::string::npos) return false;
    for (const char* k : kArmor) {
        std::string n = k;
        for (char& ch : n) if (ch == '_') ch = ' ';
        if (note.find(n) != std::string::npos) return true;
    }
    return false;
}
std::optional<std::string> apply_ac_bonus(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    const auto amt = f.effect.find("amount");
    if (amt == f.effect.end() || !amt->is_number_integer() || amt->get<int>() < -10 || amt->get<int>() > 10)
        return f.id + ": ac_bonus needs integer amount (-10..10)";
    rules5e::AcInput in;
    in.abilities = a.base.abilities;
    in.has_armor = wears_armor(ctx.doc);
    const int before = rules5e::compute_ac(in).ac;
    if (f.effect.value("requires_armor", false)) in.armored_bonus = int16_t(amt->get<int>());
    else in.flat_bonus = int16_t(amt->get<int>());
    const int ac = int(a.base.ac) + rules5e::compute_ac(in).ac - before;
    if (ac < 0 || ac > 127) return f.id + ": ac_bonus puts AC out of range";
    a.base.ac = int8_t(ac);
    return std::nullopt;
}

// R-G7 static feature kinds (open kinds, live at any declared version like R-G5's).
// reroll_ones {rolls: ["attack", "check", "save"]} (Halfling Lucky): rules5e Combatant::reroll_ones bits 1 attack roll,
// 2 ability check, 4 saving throw; `rolls` omitted = all three (7). Several declarations OR together.
std::optional<std::string> apply_reroll_ones(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    uint8_t mask = 7;
    if (auto rl = f.effect.find("rolls"); rl != f.effect.end()) {
        if (!rl->is_array() || rl->empty()) return f.id + ": reroll_ones rolls must be a non-empty array";
        mask = 0;
        for (const Json& r : *rl) {
            const std::string n = r.is_string() ? r.get<std::string>() : "";
            if (n == "attack") mask |= 1;
            else if (n == "check") mask |= 2;
            else if (n == "save") mask |= 4;
            else return f.id + ": reroll_ones rolls entries must be 'attack', 'check' or 'save'";
        }
    }
    a.base.reroll_ones = uint8_t(a.base.reroll_ones | mask);
    return std::nullopt;
}
// great_weapon_fighting {} (Fighting Style): weapon dice of two-handed / versatile-in-two-hands melee attacks showing 1-2 are
// rerolled once (rules5e). The grip of a versatile weapon is ActionRequest::two_handed_grip (sim AI, Archetype::two_handed_grip).
std::optional<std::string> apply_great_weapon_fighting(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    a.base.great_weapon_fighting = true;
    return std::nullopt;
}
// evasion {} (Rogue / Monk): a Dex save against a half-on-success effect deals 0 on a success, half on a failure (rules5e).
std::optional<std::string> apply_evasion(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    a.base.evasion = true;
    return std::nullopt;
}

// Small leftovers (rules #111, VERSION_BUMP_BATCH 7.2j hand-off a): open static kinds, no fields (the object stays open).
// aggressive {} (orc Aggressive): rules5e Combatant::aggressive, a bonus-action Dash (ActionRequest::aggressive); sim keeps the
// movement past the creature's own toward a hostile it can see (Combat::aggressive_step_ok).
std::optional<std::string> apply_aggressive(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    a.base.aggressive = true;
    return std::nullopt;
}
// reckless_attack {} (Barbarian Reckless Attack; minotaur / berserker Reckless): rules5e Combatant::reckless_attack. Declared by
// the caller with ActionRequest::reckless on the turn's first Attack; the built-in AI declares it on its first melee attack.
std::optional<std::string> apply_reckless_attack(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    a.base.reckless_attack = true;
    return std::nullopt;
}

// R-G14 sim wiring (rules #109, VERSION_BUMP_BATCH 7.2i hand-off a), open static kinds:
// metamagic {options: [careful | distant | empowered | extended | heightened | quickened | subtle | twinned], pool}: Sorcerer
// Metamagic. rules5e Combatant::metamagic_known (kMeta* bits) and sorcery_pool = the resources[] pool `pool` (sorcery points);
// the caller sets ActionRequest::metamagic (log_hash 0xB1). Several declarations add options; the pool must agree.
std::optional<std::string> apply_metamagic(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    static const char* kNames[] = {"careful", "distant", "empowered", "extended", "heightened", "quickened", "subtle", "twinned"};
    const auto opts = f.effect.find("options");
    if (opts == f.effect.end() || !opts->is_array() || opts->empty()) return f.id + ": metamagic needs options";
    uint8_t known = 0;
    for (const Json& o : *opts) {
        const std::string n = o.is_string() ? o.get<std::string>() : "";
        int bitpos = -1;
        for (int i = 0; i < 8; ++i) if (n == kNames[i]) bitpos = i;
        if (bitpos < 0) return f.id + ": unknown metamagic option '" + n + "'";
        known = uint8_t(known | (1u << bitpos));   // kMetaCareful 1 ... kMetaTwinned 128, in kNames order
    }
    const std::string pid = f.effect.value("pool", "");
    bool found = false;
    for (const auto& r : a.resources) found = found || r.id == pid;
    if (!found) return f.id + ": metamagic pool '" + pid + "' is not a limited resources[] pool";
    const uint32_t pool = rules5e::spell_id_of(pid);
    if (a.base.sorcery_pool != 0 && a.base.sorcery_pool != pool) return f.id + ": metamagic declarations name different pools";
    a.base.metamagic_known = uint8_t(a.base.metamagic_known | known);
    a.base.sorcery_pool = pool;
    return std::nullopt;
}
// font_of_magic {pool} (Sorcerer 2+, VERSION_BUMP_BATCH 7.2o hand-off): the sorcery pool is the resources[] pool `pool`
// (registered here when resources[] lacks it), resolved to max = start = sorcery_points_max(sorcerer level from classes[])
// with recharge LongRest, and Combatant::sorcery_pool points at it even without a metamagic feature. A metamagic declaration
// naming a different pool (either order) is a load error, as for two metamagic declarations.
std::optional<std::string> apply_font_of_magic(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    const std::string pid = f.effect.value("pool", "");
    if (pid.empty()) return f.id + ": font_of_magic needs pool";
    for (const auto& u : a.unlimited_resources)
        if (u == pid) return f.id + ": font_of_magic pool '" + pid + "' is unlimited";
    int level = 0;
    for (const Json& c : ctx.doc.value("classes", Json::array()))
        if (c.is_object() && c.value("class", "") == "sorcerer") level += c.value("level", 0);
    const int max = rules5e::sorcery_points_max(level);
    if (max <= 0) return f.id + ": font_of_magic needs sorcerer level 2+ (sorcerer level " + std::to_string(level) + ")";
    const uint32_t pool = rules5e::spell_id_of(pid);
    if (a.base.sorcery_pool != 0 && a.base.sorcery_pool != pool) return f.id + ": font_of_magic and metamagic name different pools";
    Archetype::Resource* res = nullptr;
    for (auto& r : a.resources)
        if (r.id == pid) res = &r;
    if (!res) {
        a.resources.push_back(Archetype::Resource{pid, pool, 0, 0, 0});
        res = &a.resources.back();
    }
    res->max = uint16_t(max);
    res->start = uint16_t(max);
    res->recharge = uint8_t(rules5e::FeatureRecharge::LongRest);
    a.base.sorcery_pool = pool;
    return std::nullopt;
}
// sculpt_spells {} (Evocation Wizard): rules5e Combatant::sculpt_spells; the caller lists ActionRequest::spared.
std::optional<std::string> apply_sculpt_spells(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    a.base.sculpt_spells = true;
    return std::nullopt;
}

// slot_recovery {class: wizard | druid, max_slot_level 1..9 = 5, uses 1..255 = 1} (Arcane Recovery / Natural Recovery,
// VERSION_BUMP_BATCH 7.2n hand-off 1): a rules5e SlotRecoverySpec with the class level from classes[]. Load errors: unknown
// class, class missing from classes[], non-integer or out-of-range max_slot_level / uses, two declarations for one class.
std::optional<std::string> apply_slot_recovery(Archetype& a, const FeatureDecl& f, uint32_t feature_id, const FeatureBuildCtx& ctx) {
    const std::string cls = f.effect.value("class", "");
    if (cls != "wizard" && cls != "druid") return f.id + ": slot_recovery class must be wizard or druid";
    int level = 0;
    bool listed = false;
    for (const Json& c : ctx.doc.value("classes", Json::array()))
        if (c.is_object() && c.value("class", "") == cls) {
            listed = true;
            level += c.value("level", 0);
        }
    if (!listed) return f.id + ": slot_recovery class '" + cls + "' is not in classes[]";
    if (level < 1 || level > 20) return f.id + ": slot_recovery class level out of range 1..20";
    auto int_key = [&](const char* key, int def, int lo, int hi, int& out) -> std::optional<std::string> {
        const auto it = f.effect.find(key);
        if (it == f.effect.end()) { out = def; return std::nullopt; }
        if (!it->is_number_integer()) return f.id + ": slot_recovery " + key + " must be an integer";
        const int64_t v = it->get<int64_t>();
        if (v < lo || v > hi) return f.id + ": slot_recovery " + key + " out of range " + std::to_string(lo) + ".." + std::to_string(hi);
        out = int(v);
        return std::nullopt;
    };
    int max_level = 5, uses = 1;
    if (auto e = int_key("max_slot_level", 5, 1, 9, max_level)) return e;
    if (auto e = int_key("uses", 1, 1, 255, uses)) return e;
    for (const auto& prev : a.slot_recovery)
        if (a.features[prev.feature_id - 1].effect.value("class", "") == cls)
            return f.id + ": slot_recovery declared twice for class '" + cls + "'";
    a.slot_recovery.push_back(rules5e::SlotRecoverySpec{feature_id, uint8_t(level), uint8_t(max_level), uint8_t(uses)});
    return std::nullopt;
}

// pack_tactics {} (SRD Pack Tactics: jackal, kobold, wolf, dire wolf; T&C-G7): advantage on the creature's attack rolls
// against a creature when at least one of its allies that is not incapacitated is within 5 ft of it. Fills the rules5e
// roll trait {Attack, Advantage, kWhenAllyNearTarget}; sim supplies the fact (ActionRequest::ally_near_target, Combat::ally_near).
// No fields; a second declaration adds nothing. Static data, not state: no hash tag.
std::optional<std::string> apply_pack_tactics(Archetype& a, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) {
    rules5e::RollTrait t{};
    t.roll = rules5e::TraitRoll::Attack;
    t.mode = rules5e::RollMode::Advantage;
    t.when = rules5e::kWhenAllyNearTarget;
    for (const rules5e::RollTrait& have : a.base.roll_traits)
        if (have.roll == t.roll && have.mode == t.mode && have.when == t.when && have.target_conditions == 0 &&
            have.target_types == 0)
            return std::nullopt;
    a.base.roll_traits.push_back(t);
    return std::nullopt;
}

// blood_frenzy {} (CONTENT_CONVENTIONS §78; SRD 5.1 quipper, sahuagin, swarm of quippers, hunter shark, giant shark):
// advantage on melee attack rolls against any creature that doesn't have all its hit points. Fills the rules5e roll trait
// {Attack, Advantage, kWhenTargetDamaged | kWhenMeleeAttack}; rules compares hp to effective_hp_max (temporary hit points
// do not count) and has no creature-type filter. Open kind (live at @3 and above, like pack_tactics). No fields; refused on
// a character. A second declaration adds nothing. Static data, not state: no hash tag.
std::optional<std::string> apply_blood_frenzy(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    if (a.schema_type != "monster") return f.id + ": blood_frenzy: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind")
            return f.id + ": blood_frenzy: unknown key '" + it.key() + "'";
    rules5e::RollTrait t{};
    t.roll = rules5e::TraitRoll::Attack;
    t.mode = rules5e::RollMode::Advantage;
    t.when = uint16_t(rules5e::kWhenTargetDamaged | rules5e::kWhenMeleeAttack);
    for (const rules5e::RollTrait& have : a.base.roll_traits)
        if (have.roll == t.roll && have.mode == t.mode && have.when == t.when && have.target_conditions == 0 &&
            have.target_types == 0)
            return std::nullopt;
    a.base.roll_traits.push_back(t);
    return std::nullopt;
}

// R-G12 transforms (VERSION_BUMP_BATCH 7.2q hand-off, sim side; docs/proposals/SUMMONS_TRANSFORMS.md). Keys exactly as
// common@2 $defs/wild_shape_effect / shapechanger_effect (#163); any other key is a load error ("unknown key", like the
// rules polymorph loader), so the old sim-only keys (uses, recharge, ai, max_cr_by_level[].cr, forms[].speed_walk) and a
// duration key are refused.
namespace {
bool only_keys(const Json& o, std::initializer_list<const char*> keys, std::string& bad) {
    for (auto it = o.begin(); it != o.end(); ++it)
        if (std::none_of(keys.begin(), keys.end(), [&](const char* k) { return it.key() == k; })) { bad = it.key(); return false; }
    return true;
}
}  // namespace

// wild_shape {pool (required: a limited resources[] pool that recharges on short_rest; SRD max 2), cost: action (default) |
//   bonus_action, class (default druid), forms: [beast content ids] (1..255), max_cr_by_level: [{level 1..20, max_cr: CR
//   string}] (required, levels strictly ascending), no_fly_below 1..20 (default 8), no_swim_below 1..20 (default 4)}.
//   Uses and recharge come from the pool: each use spends 1 (FeatureSpec::pool / pool_cost); the feature has no uses of its
//   own. No duration key: form_rounds = 600 * (class level / 2) (hours = half the level). max_cr is CR * 8 in integer math
//   (cr_x8_of). The forms' ids resolve when the transform is requested (build_form): content load order cannot see every
//   pack yet. Features (features[] / traits[] entries) with requires_humanoid_form: true become the form's blocked_features.
// Version gate (same mechanism as extra_attack / gaze): wild_shape is a common@2 kind, live at character@4 only, and not in the
// frozen 3 -> 4 kind list, so a file that declared < 4 lists it inert (CONTENT_COMPAT.md: never a load error). @1 / @2 effects
// are already inert through the 2 -> 3 migration; this covers @3.
std::optional<std::string> apply_wild_shape(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (wild_shape)");
        return std::nullopt;
    }
    std::string bad;
    if (!only_keys(f.effect, {"kind", "pool", "cost", "class", "forms", "max_cr_by_level", "no_fly_below", "no_swim_below"}, bad))
        return f.id + ": wild_shape effect: unknown key '" + bad + "'";
    if (f.requires_humanoid_form) return f.id + ": requires_humanoid_form on the wild_shape feature itself";
    Archetype::FormFeature ff;
    ff.kind = uint8_t(rules5e::FormKind::WildShape);
    const auto fl = f.effect.find("forms");
    if (fl == f.effect.end() || !fl->is_array() || fl->empty() || fl->size() > 255) return f.id + ": wild_shape needs forms[] (1..255 ids)";
    for (const Json& x : *fl) {
        if (!x.is_string() || x.get<std::string>().empty()) return f.id + ": wild_shape forms[] must be content ids";
        ff.forms.push_back(x.get<std::string>());
    }
    const auto cl = f.effect.find("class");
    if (cl != f.effect.end() && (!cl->is_string() || cl->get<std::string>().empty())) return f.id + ": wild_shape class must be a class name";
    const std::string cls = cl == f.effect.end() ? std::string("druid") : cl->get<std::string>();
    int level = 0;
    for (const Json& c : ctx.doc.value("classes", Json::array()))
        if (c.is_object() && c.value("class", "") == cls && c.value("level", Json()).is_number_integer()) level += c["level"].get<int>();
    if (level < 2 || level > 20) return f.id + ": wild_shape needs " + cls + " level 2..20 in classes[]";
    ff.level = uint8_t(level);
    const auto t = f.effect.find("max_cr_by_level");
    if (t == f.effect.end() || !t->is_array() || t->empty() || t->size() > 20)
        return f.id + ": wild_shape needs max_cr_by_level (1..20 rows)";
    int prev = 0;
    ff.max_cr_x8 = -1;
    for (const Json& e : *t) {
        if (!e.is_object() || !only_keys(e, {"level", "max_cr"}, bad))
            return f.id + ": wild_shape max_cr_by_level: unknown key '" + bad + "'";
        if (!e.contains("level") || !e["level"].is_number_integer() || !e.contains("max_cr"))
            return f.id + ": wild_shape max_cr_by_level entries need level and max_cr";
        const int lv = e["level"].get<int>();
        if (lv < 1 || lv > 20) return f.id + ": wild_shape max_cr_by_level level must be 1..20";
        if (lv <= prev) return f.id + ": wild_shape max_cr_by_level levels must be strictly ascending";
        prev = lv;
        if (!e["max_cr"].is_string()) return f.id + ": wild_shape max_cr must be a CR string (\"1/4\", \"1\", ...)";
        const auto cr = cr_x8_of(e["max_cr"]);
        if (!cr) return f.id + ": wild_shape bad max_cr in max_cr_by_level";
        if (lv <= level) ff.max_cr_x8 = int16_t(*cr);   // ascending: the last row at or below the class level applies
    }
    if (ff.max_cr_x8 < 0) return f.id + ": wild_shape max_cr_by_level has no row at or below " + cls + " level " + std::to_string(level);
    auto lvl_key = [&](const char* k, uint8_t& out) -> std::optional<std::string> {
        const auto it = f.effect.find(k);
        if (it == f.effect.end()) return std::nullopt;   // defaults: FormFeature (no_fly_below 8, no_swim_below 4)
        if (!it->is_number_integer() || it->get<int64_t>() < 1 || it->get<int64_t>() > 20) return f.id + ": wild_shape " + k + " must be 1..20";
        out = uint8_t(it->get<int64_t>());
        return std::nullopt;
    };
    if (auto e = lvl_key("no_fly_below", ff.no_fly_below)) return e;
    if (auto e = lvl_key("no_swim_below", ff.no_swim_below)) return e;
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    rules5e::FeatureSpec spec;
    const std::string cost = f.effect.value("cost", "action");
    if (cost == "action") { af.cost = FeatureCost::Action; spec.cost = 1; }
    else if (cost == "bonus_action") { af.cost = FeatureCost::BonusAction; spec.cost = 2; }
    else return f.id + ": wild_shape cost must be action or bonus_action";
    const std::string pid = f.effect.value("pool", "");
    if (pid.empty()) return f.id + ": wild_shape needs pool (a resources[] id)";
    const Archetype::Resource* res = nullptr;
    for (const auto& r : a.resources) if (r.id == pid) res = &r;
    if (!res) return f.id + ": wild_shape names unknown (or unlimited) pool '" + pid + "'";
    if (res->recharge != uint8_t(rules5e::FeatureRecharge::ShortRest)) return f.id + ": wild_shape pool '" + pid + "' must recharge on short_rest";
    spec.pool = res->pool_id;
    spec.pool_cost = 1;
    af.uses = 0;                      // the pool counts the uses (and recharges on a short rest)
    af.recharge = Recharge::None;
    spec.form = uint8_t(rules5e::FormKind::WildShape);
    spec.form_rounds = uint16_t(600 * (level / 2));
    spec.form_choices = uint8_t(ff.forms.size());
    for (std::size_t i = 0; i < a.features.size(); ++i)
        if (a.features[i].requires_humanoid_form) a.humanoid_only_features.push_back(uint32_t(i + 1));
    a.feature_specs[fid] = spec;
    a.form_features[fid] = std::move(ff);
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// shapechanger {cost, trait?, true_form?, forms[]} (CONTENT_CONVENTIONS §58). Live at monster@4 / character@4.
// The keys added for B1-B6 (trait, true_form, and per form traits / senses / weapon_dice_multiplier, plus a speed
// object that is more than walk) need a monster@5 file. character files keep the old key set. trait defaults true:
// the feature requires and sets the creature fact. trait false (B6) does neither. One HP pool, no timer, at will.
// A file that declared < 4 lists the feature inert (the creature fact is read as before).
std::optional<std::string> apply_shapechanger(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (shapechanger)");
        return std::nullopt;
    }
    std::string bad;
    if (!only_keys(f.effect, {"kind", "cost", "forms", "trait", "true_form", "refuse_in_sunlight", "zero_hp_form"}, bad))
        return f.id + ": shapechanger effect: unknown key '" + bad + "'";
    const bool monster5 = a.schema_type == "monster" && (ctx.declared_version == 0 || ctx.declared_version >= 5);
    auto needs5 = [&](const char* key) -> std::optional<std::string> {
        if (!monster5) return f.id + ": " + key + " needs a monster@5 file";
        return std::nullopt;
    };
    Archetype::FormFeature ff;
    ff.kind = uint8_t(rules5e::FormKind::Shapechanger);
    ff.implies_shapechanger = true;
    if (auto tr = f.effect.find("trait"); tr != f.effect.end()) {
        if (auto e = needs5("trait")) return e;
        if (!tr->is_boolean()) return f.id + ": shapechanger bad trait";
        ff.implies_shapechanger = tr->get<bool>();
    }
    if (ff.implies_shapechanger && ctx.doc.value("shapechanger", Json()) != Json(true))
        return f.id + ": shapechanger trait requires shapechanger: true";
    std::vector<std::string> own_actions;
    for (const Json& x : ctx.doc.value("actions", Json::array()))
        if (x.is_object() && x.value("id", Json()).is_string()) own_actions.push_back(x["id"].get<std::string>());
    for (const char* key : {"traits", "features"})
        for (const Json& feat : ctx.doc.value(key, Json::array())) {
            if (!feat.is_object()) continue;
            const auto ef = feat.find("effect");
            if (ef == feat.end() || !ef->is_object() || ef->value("kind", "") != "multiattack") continue;
            if (auto opts = ef->find("options"); opts != ef->end() && opts->is_array()) {
                for (const Json& o : *opts)
                    if (o.is_object() && o.value("id", Json()).is_string()) own_actions.push_back(o["id"].get<std::string>());
            } else if (ef->contains("attacks")) {
                own_actions.push_back("multiattack");
            }
        }
    std::vector<std::string> own_traits;
    for (const char* key : {"traits", "features"})
        for (const Json& feat : ctx.doc.value(key, Json::array()))
            if (feat.is_object() && feat.value("id", Json()).is_string()) own_traits.push_back(feat["id"].get<std::string>());
    auto id_list = [&](const Json& arr, const char* what) -> std::optional<std::pair<std::string, std::vector<std::string>>> {
        if (!arr.is_array() || arr.size() > 255) return std::make_pair(std::string("shapechanger bad ") + what, std::vector<std::string>{});
        std::vector<std::string> keep;
        for (const Json& id : arr) {
            if (!id.is_string()) return std::make_pair(std::string("shapechanger bad ") + what, std::vector<std::string>{});
            keep.push_back(id.get<std::string>());
        }
        return std::make_pair(std::string(), std::move(keep));
    };
    auto block_of = [](const std::vector<std::string>& all, const std::vector<std::string>& keep) {
        std::vector<std::string> blocked;
        for (const auto& o : all)
            if (std::find(keep.begin(), keep.end(), o) == keep.end()) blocked.push_back(o);
        return blocked;
    };
    if (auto tf = f.effect.find("true_form"); tf != f.effect.end()) {
        if (auto e = needs5("true_form")) return e;
        if (!tf->is_object() || !only_keys(*tf, {"actions", "traits"}, bad))
            return f.id + ": shapechanger true_form: unknown key '" + (tf->is_object() ? bad : std::string("true_form")) + "'";
        if (auto ac = tf->find("actions"); ac != tf->end()) {
            auto got = id_list(*ac, "true_form.actions");
            if (!got->first.empty()) return f.id + ": " + got->first;
            for (const auto& id : got->second)
                if (std::find(own_actions.begin(), own_actions.end(), id) == own_actions.end())
                    return f.id + ": shapechanger true_form names unknown action '" + id + "'";
            ff.limit_true_actions = true;
            ff.true_blocked_actions = block_of(own_actions, got->second);
        }
        if (auto trs = tf->find("traits"); trs != tf->end()) {
            auto got = id_list(*trs, "true_form.traits");
            if (!got->first.empty()) return f.id + ": " + got->first;
            for (const auto& id : got->second)
                if (std::find(own_traits.begin(), own_traits.end(), id) == own_traits.end())
                    return f.id + ": shapechanger true_form names unknown trait '" + id + "'";
            ff.limit_true_traits = true;
            ff.true_blocked_traits = block_of(own_traits, got->second);
        }
    }
    const auto fl = f.effect.find("forms");
    if (fl == f.effect.end() || !fl->is_array() || fl->empty() || fl->size() > 255) return f.id + ": shapechanger needs forms[] (1..255)";
    static const char* sizes[] = {"tiny", "small", "medium", "large", "huge", "gargantuan"};
    static const char* speed_keys[] = {"walk", "fly", "swim", "climb", "burrow"};
    for (const Json& x : *fl) {
        if (!x.is_object() || !x.value("id", Json()).is_string() || x["id"].get<std::string>().empty())
            return f.id + ": shapechanger forms[] entries need an id";
        if (!only_keys(x, {"id", "name", "size", "armor_class", "speed", "actions", "creature_type", "traits", "senses",
                           "weapon_dice_multiplier", "cant_revert_at_zero", "no_actions", "immune_nonmagical",
                           "save_advantage"}, bad))
            return f.id + ": shapechanger form: unknown key '" + bad + "'";
        Archetype::FormFeature::Shape sh;
        sh.id = x["id"].get<std::string>();
        if (!x.value("name", Json()).is_string() || x["name"].get<std::string>().empty())
            return f.id + ": shapechanger form '" + sh.id + "' needs a name";
        for (const auto& o : ff.shapes) if (o.id == sh.id) return f.id + ": shapechanger duplicate form id '" + sh.id + "'";
        if (auto sz = x.find("size"); sz != x.end()) {
            const std::string n = sz->is_string() ? sz->get<std::string>() : std::string();
            for (int i = 0; i < 6; ++i) if (n == sizes[i]) sh.size = CreatureSize(i);
            if (!sh.size) return f.id + ": shapechanger form '" + sh.id + "' has a bad size";
        }
        if (auto ac = x.find("armor_class"); ac != x.end()) {
            if (!ac->is_number_integer() || ac->get<int>() < 0 || ac->get<int>() > 40) return f.id + ": shapechanger bad armor_class";
            sh.ac = static_cast<int16_t>(ac->get<int>());
        }
        if (auto sp = x.find("speed"); sp != x.end()) {
            if (!sp->is_object()) return f.id + ": shapechanger bad speed";
            for (auto it = sp->begin(); it != sp->end(); ++it) {
                const std::string k = it.key();
                bool known = false;
                for (const char* sk : speed_keys) known = known || k == sk;
                if (k == "hover") known = true;
                if (!known) return f.id + ": shapechanger form: unknown key '" + k + "'";
                if (k != "walk" && !monster5) return f.id + ": speed." + k + " needs a monster@5 file";
            }
            auto feet = [&](const char* k, int16_t& out) -> std::optional<std::string> {
                auto it = sp->find(k);
                if (it == sp->end()) return std::nullopt;
                if (!it->is_number_integer() || it->get<int>() < 0 || it->get<int>() > 255)
                    return f.id + ": shapechanger bad speed." + k;
                out = static_cast<int16_t>(it->get<int>());
                return std::nullopt;
            };
            if (auto e = feet("walk", sh.speed_ft)) return e;
            if (monster5) {
                if (auto e = feet("fly", sh.fly_ft)) return e;
                if (auto e = feet("swim", sh.swim_ft)) return e;
                if (auto e = feet("climb", sh.climb_ft)) return e;
                if (auto e = feet("burrow", sh.burrow_ft)) return e;
                if (auto hv = sp->find("hover"); hv != sp->end()) {
                    if (!hv->is_boolean()) return f.id + ": shapechanger bad speed.hover";
                    sh.hover = hv->get<bool>() ? int8_t(1) : int8_t(0);
                }
            }
        }
        if (auto ct = x.find("creature_type"); ct != x.end()) {
            const auto t = ct->is_string() ? creature_type_from_name(ct->get<std::string>()) : std::nullopt;
            if (!t) return f.id + ": shapechanger form '" + sh.id + "' has a bad creature_type";
            sh.creature_type = *t;
        }
        if (auto acts = x.find("actions"); acts != x.end()) {
            if (!acts->is_array() || acts->size() > 255) return f.id + ": shapechanger bad actions";
            std::vector<std::string> keep;
            for (const Json& id : *acts) {
                if (!id.is_string() || std::find(own_actions.begin(), own_actions.end(), id.get<std::string>()) == own_actions.end())
                    return f.id + ": shapechanger form '" + sh.id + "' names unknown action '" + (id.is_string() ? id.get<std::string>() : "?") + "'";
                keep.push_back(id.get<std::string>());
            }
            sh.limit_actions = true;
            sh.blocked_actions = block_of(own_actions, keep);
        }
        if (auto trs = x.find("traits"); trs != x.end()) {
            if (auto e = needs5("traits")) return e;
            if (!trs->is_array() || trs->size() > 255) return f.id + ": shapechanger bad traits";
            std::vector<std::string> keep;
            for (const Json& id : *trs) {
                if (!id.is_string() || std::find(own_traits.begin(), own_traits.end(), id.get<std::string>()) == own_traits.end())
                    return f.id + ": shapechanger form '" + sh.id + "' names unknown trait '" + (id.is_string() ? id.get<std::string>() : "?") + "'";
                keep.push_back(id.get<std::string>());
            }
            sh.limit_traits = true;
            sh.blocked_traits = block_of(own_traits, keep);
        }
        if (auto se = x.find("senses"); se != x.end()) {
            if (auto e = needs5("senses")) return e;
            if (!se->is_object()) return f.id + ": shapechanger bad senses";
            auto sense = [&](const char* k, int32_t& out) -> std::optional<std::string> {
                auto it = se->find(k);
                if (it == se->end()) return std::nullopt;
                if (!it->is_number_integer() || it->get<int64_t>() < 0 || it->get<int64_t>() > 65535)
                    return f.id + ": shapechanger bad senses." + k;
                out = static_cast<int32_t>(it->get<int64_t>());
                return std::nullopt;
            };
            for (auto it = se->begin(); it != se->end(); ++it)
                if (it.key() != "darkvision" && it.key() != "blindsight" && it.key() != "tremorsense" && it.key() != "truesight")
                    return f.id + ": shapechanger form: unknown key '" + it.key() + "'";
            if (auto e = sense("darkvision", sh.darkvision_ft)) return e;
            if (auto e = sense("blindsight", sh.blindsight_ft)) return e;
            if (auto e = sense("tremorsense", sh.tremorsense_ft)) return e;
            if (auto e = sense("truesight", sh.truesight_ft)) return e;
        }
        if (auto wm = x.find("weapon_dice_multiplier"); wm != x.end()) {
            if (auto e = needs5("weapon_dice_multiplier")) return e;
            if (!wm->is_number_integer() || wm->get<int>() < 1 || wm->get<int>() > 4)
                return f.id + ": shapechanger bad weapon_dice_multiplier";
            sh.weapon_dice_multiplier = static_cast<uint8_t>(wm->get<int>());
        }
        auto flag = [&](const char* key, bool& out) -> std::optional<std::string> {
            auto it = x.find(key);
            if (it == x.end()) return std::nullopt;
            if (!it->is_boolean()) return f.id + ": shapechanger form '" + sh.id + "' bad " + key;
            out = it->get<bool>();
            return std::nullopt;
        };
        if (x.contains("cant_revert_at_zero")) { if (auto e = needs5("cant_revert_at_zero")) return e; }
        if (x.contains("no_actions")) { if (auto e = needs5("no_actions")) return e; }
        if (x.contains("immune_nonmagical")) { if (auto e = needs5("immune_nonmagical")) return e; }
        if (x.contains("save_advantage")) { if (auto e = needs5("save_advantage")) return e; }
        if (auto e = flag("cant_revert_at_zero", sh.cant_revert_at_zero)) return e;
        if (auto e = flag("no_actions", sh.no_actions)) return e;
        if (auto e = flag("immune_nonmagical", sh.immune_nonmagical)) return e;
        if (auto sa = x.find("save_advantage"); sa != x.end()) {
            if (!sa->is_array()) return f.id + ": shapechanger form '" + sh.id + "' bad save_advantage";
            for (const auto& ab : *sa) {
                if (!ab.is_string()) return f.id + ": shapechanger form '" + sh.id + "' bad save_advantage";
                const std::string s = ab.get<std::string>();
                if (s == "str") sh.save_advantage |= 1;
                else if (s == "dex") sh.save_advantage |= 2;
                else if (s == "con") sh.save_advantage |= 4;
                else return f.id + ": shapechanger form '" + sh.id + "' save_advantage must be str, dex, or con";
            }
        }
        ff.shapes.push_back(std::move(sh));
    }
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    rules5e::FeatureSpec spec;
    const std::string cost = f.effect.value("cost", "action");
    if (cost == "action") { af.cost = FeatureCost::Action; spec.cost = 1; }
    else if (cost == "bonus_action") { af.cost = FeatureCost::BonusAction; spec.cost = 2; }
    else return f.id + ": shapechanger cost must be action or bonus_action";
    spec.form = uint8_t(rules5e::FormKind::Shapechanger);
    spec.form_rounds = 0;
    spec.form_choices = uint8_t(ff.shapes.size());
    if (auto rs = f.effect.find("refuse_in_sunlight"); rs != f.effect.end()) {
        if (auto e = needs5("refuse_in_sunlight")) return e;
        if (!rs->is_boolean()) return f.id + ": shapechanger bad refuse_in_sunlight";
        ff.refuse_in_sunlight = rs->get<bool>();
    }
    if (auto z = f.effect.find("zero_hp_form"); z != f.effect.end()) {
        if (auto e = needs5("zero_hp_form")) return e;
        if (!z->is_string() || z->get<std::string>().empty()) return f.id + ": shapechanger bad zero_hp_form";
        ff.zero_hp_form = z->get<std::string>();
        bool found = false;
        for (const auto& sh : ff.shapes) if (sh.id == ff.zero_hp_form) found = true;
        if (!found) return f.id + ": shapechanger zero_hp_form names unknown form '" + ff.zero_hp_form + "'";
    }
    if (ff.implies_shapechanger) a.base.shapechanger = true;   // B6: trait false does not imply the fact
    a.pool_shapechanger = true;   // D4: a live shapechanger form feature leaves the Change Shape pool
    a.feature_specs[fid] = spec;
    a.form_features[fid] = std::move(ff);
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// change_shape {profile: "merge"|"replace", cost, forms? | select: {types, max_cr: "own"}}.
// MERGE is the couatl sentence (contract v0.1.2 P1). REPLACE is the dragon sentence (§92).
// Reuses FormKind::Shapechanger. The sub-kind is FormFeature::sub_kind. No new kind and no hash byte.
// An explicit forms list overrides the selector (tests). The selector is resolved by ContentLibrary after the
// archetype is in the library (D3, D4, D4(e), D17). equipment[] on this creature is a load error (D8).
// Does not set the shapechanger creature fact (Moonbeam reads that fact; the couatl is not a lycanthrope).
std::optional<std::string> apply_change_shape(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (change_shape)");
        return std::nullopt;
    }
    std::string bad;
    if (!only_keys(f.effect, {"kind", "profile", "cost", "forms", "select"}, bad))
        return f.id + ": change_shape effect: unknown key '" + bad + "'";
    if (a.schema_type != "monster") return f.id + ": change_shape: monsters only";
    for (const auto& have : a.form_features)
        if (have.second.sub_kind == Archetype::FormSubKind::ChangeShapeMerge ||
            have.second.sub_kind == Archetype::FormSubKind::ChangeShapeReplace)
            return f.id + ": change_shape: one declaration per document";
    const std::string profile = f.effect.value("profile", "");
    if (profile != "merge" && profile != "replace") return f.id + ": change_shape: profile must be merge or replace";
    if (auto eq = ctx.doc.find("equipment"); eq != ctx.doc.end() && eq->is_array() && !eq->empty())
        return f.id + ": change_shape: equipment[] is not allowed";   // D8; merge and replace. add() prefixes the creature id
    const bool has_forms = f.effect.contains("forms");
    const bool has_select = f.effect.contains("select");
    if (!has_forms && !has_select) return f.id + ": change_shape: needs forms or select";
    Archetype::FormFeature ff;
    ff.kind = uint8_t(rules5e::FormKind::Shapechanger);
    ff.sub_kind = profile == "replace" ? Archetype::FormSubKind::ChangeShapeReplace
                                       : Archetype::FormSubKind::ChangeShapeMerge;
    ff.implies_shapechanger = false;
    if (has_forms) {
        const auto fl = f.effect.find("forms");
        if (!fl->is_array() || fl->empty() || fl->size() > 255) return f.id + ": change_shape needs forms[] (1..255 ids)";
        for (const Json& x : *fl) {
            if (!x.is_string() || x.get<std::string>().empty()) return f.id + ": change_shape forms[] must be content ids";
            const std::string id = x.get<std::string>();
            if (std::find(ff.forms.begin(), ff.forms.end(), id) != ff.forms.end())
                return f.id + ": change_shape: duplicate form '" + id + "'";
            ff.forms.push_back(id);
        }
        ff.select_pool = false;   // an explicit list overrides select and bypasses D4 / D4(e) / D4(f) (D3, D6)
    } else {
        const auto sel = f.effect.find("select");
        if (!sel->is_object() || !only_keys(*sel, {"types", "max_cr"}, bad))
            return f.id + ": change_shape select: unknown key '" + (sel->is_object() ? bad : std::string("select")) + "'";
        if (sel->value("max_cr", "") != "own") return f.id + ": change_shape: max_cr must be \"own\"";
        const auto types = sel->find("types");
        if (types == sel->end() || !types->is_array() || types->empty() || types->size() > 2)
            return f.id + ": change_shape: select.types must be humanoid and/or beast";
        for (const Json& t : *types) {
            const std::string name = t.is_string() ? t.get<std::string>() : std::string();
            if (name != "humanoid" && name != "beast")
                return f.id + ": change_shape: select type '" + name + "' is not humanoid or beast";
            if (std::find(ff.select_types.begin(), ff.select_types.end(), name) != ff.select_types.end())
                return f.id + ": change_shape: duplicate select type '" + name + "'";
            ff.select_types.push_back(name);
        }
        ff.select_pool = true;
    }
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    rules5e::FeatureSpec spec;
    const std::string cost = f.effect.value("cost", "action");
    if (cost == "action") { af.cost = FeatureCost::Action; spec.cost = 1; }
    else if (cost == "bonus_action") { af.cost = FeatureCost::BonusAction; spec.cost = 2; }
    else return f.id + ": change_shape cost must be action or bonus_action";
    spec.form = uint8_t(rules5e::FormKind::Shapechanger);
    spec.form_rounds = 0;
    spec.form_choices = ff.select_pool ? uint8_t(0) : uint8_t(ff.forms.size());
    a.pool_shapechanger = true;   // D4: a Change Shape creature is itself a form feature, so it leaves other pools
    a.feature_specs[fid] = spec;
    a.form_features[fid] = std::move(ff);
    a.active.push_back(std::move(af));
    return std::nullopt;
}

// extra_attack {attacks_per_action: 2..4} (character@4 features[]; contract agreed with T&C): the Attack action makes N weapon
// attacks (rules5e Combatant::attacks_per_action, TurnBudget::attacks_remaining; grapple / shove replace one of them, moving
// between them is allowed). N is required, no default. Several declarations: the highest wins (no stacking, no error).
// Characters only. Error strings are the contract's exact text.
// Like gaze, it is not in the migration's frozen 3 -> 4 kind list, so the @4 gate is here: a file that declared < 4 lists it inert.
std::optional<std::string> apply_extra_attack(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (extra_attack)");
        return std::nullopt;
    }
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "attacks_per_action") return "extra_attack: unknown key '" + it.key() + "'";
    if (a.schema_type != "character") return std::string("extra_attack: only valid on characters");
    const auto n = f.effect.find("attacks_per_action");
    if (n == f.effect.end() || !n->is_number_integer() || n->get<int64_t>() < 2 || n->get<int64_t>() > 4)
        return std::string("extra_attack: attacks_per_action must be an integer 2..4");
    a.base.attacks_per_action = std::max<uint8_t>(a.base.attacks_per_action, uint8_t(n->get<int64_t>()));
    return std::nullopt;
}

// transparent {dc: 1..30} (monster@4 traits[]; T&C spec, 7.2w): SRD Transparent (gelatinous cube): rules5e
// Combatant::transparent_dc, read by sim's surprise setup. Monsters only; several declarations: the highest wins (the
// validator warns). Like extra_attack it is not in the frozen 3 -> 4 kind list, so the @4 gate is here.
std::optional<std::string> apply_transparent(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 4) {
        a.inert_features.push_back(f.id + " (transparent)");
        return std::nullopt;
    }
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "dc") return "transparent: unknown key '" + it.key() + "'";
    if (a.schema_type != "monster") return std::string("transparent: only valid on monsters");
    const auto n = f.effect.find("dc");
    if (n == f.effect.end() || !n->is_number_integer() || n->get<int64_t>() < 1 || n->get<int64_t>() > 30)
        return std::string("transparent: dc must be an integer 1..30");
    a.base.transparent_dc = std::max<int8_t>(a.base.transparent_dc, int8_t(n->get<int64_t>()));
    return std::nullopt;
}

// Batch 3 (Lich-approved shape, field_shapes_proposal Gap 2): monster@5 trait `save_advantage` {save_vs_conditions?,
// vs_damage_types?, magical?, abilities?, mode?}: one static rules5e RollTrait{Save, mode, when, 0, 0, abilities,
// conditions, damage types}. Magic Resistance (SRD 5.1: "advantage on saving throws against spells and other magical
// effects") = {magical: true}; Dark Devotion = {save_vs_conditions: [charmed, frightened]}. At least one gate is required;
// identical traits are deduped. Static archetype data: no hash tag.
constexpr std::initializer_list<const char*> kDamageTypesB3 = {"acid", "bludgeoning", "cold", "fire", "force", "lightning",
    "necrotic", "piercing", "poison", "psychic", "radiant", "slashing", "thunder"};
// batch 3 ghast Stench (Lich ruling): a creature-sourced aura that exists from the start of combat. monster@5 trait effect
//   {kind: "aura", radius_ft, on: "start_turn", save: {ability, dc}, condition, duration: "until_start_of_next_turn",
//    success_immunity_hours}
// compiles to a synthetic Zone SpellDef (anchor Creature, Sphere radius_ft, fixed DC, one StartTurn Save row) that
// Combat::create attaches with rules5e::add_feature_aura. It works while the owner is alive (unconscious or incapacitated
// included: needs_conscious_owner false) and ends at its death. A success makes that creature immune to this owner's aura
// for success_immunity_hours (EncounterState::aura_immunities, hashed under 0xDE). content.cpp registers a.aura_defs.
std::optional<std::string> apply_aura(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": aura needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": aura: only valid on monsters";
    const Json& e = f.effect;
    for (auto it = e.begin(); it != e.end(); ++it)
        if (it.key() != "kind" && it.key() != "radius_ft" && it.key() != "on" && it.key() != "save" && it.key() != "condition" &&
            it.key() != "duration" && it.key() != "success_immunity_hours")
            return f.id + ": aura: unknown key '" + it.key() + "'";
    const auto r = e.find("radius_ft");
    if (r == e.end() || !r->is_number_integer() || r->get<int>() < 5 || r->get<int>() > 120 || r->get<int>() % 5 != 0)
        return f.id + ": aura: radius_ft must be a multiple of 5 in 5..120";
    if (e.value("on", "") != "start_turn") return f.id + ": aura: on must be start_turn";
    const auto sv = e.find("save");
    if (sv == e.end() || !sv->is_object()) return f.id + ": aura: save {ability, dc} required";
    for (auto it = sv->begin(); it != sv->end(); ++it)
        if (it.key() != "ability" && it.key() != "dc") return f.id + ": aura: unknown save key '" + it.key() + "'";
    int ab = -1;
    {
        const std::string v = sv->value("ability", "");
        int i = 0;
        for (const char* n : kAbilities7z) { if (v == n) ab = i; ++i; }
    }
    if (ab < 0) return f.id + ": aura: bad save.ability";
    const auto dc = sv->find("dc");
    if (dc == sv->end() || !dc->is_number_integer() || dc->get<int>() < 1 || dc->get<int>() > 30) return f.id + ": aura: save.dc must be 1..30";
    int cond = -1;
    {
        const std::string v = e.value("condition", "");
        int i = 0;
        for (const char* n : kConditions7z) { if (v == n) cond = i; ++i; }
    }
    if (cond < 0 || cond == int(rules5e::Condition::Exhaustion)) return f.id + ": aura: bad condition";
    if (e.value("duration", "") != "until_start_of_next_turn") return f.id + ": aura: duration must be until_start_of_next_turn";
    int hours = 0;
    if (auto h = e.find("success_immunity_hours"); h != e.end()) {
        if (!h->is_number_integer() || h->get<int>() < 1 || h->get<int>() > 168) return f.id + ": aura: success_immunity_hours must be 1..168";
        hours = h->get<int>();
    }
    rules5e::SpellDef d{};
    d.content_id = a.id + "#" + f.id;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::Zone;
    d.is_spell = false;   // a trait, not a spell: no SpellCast window, not Counterspellable, not dispellable
    d.fixed_dc = int8_t(dc->get<int>());
    d.zone.shape = rules5e::AreaShape::Sphere;
    d.zone.anchor = rules5e::ZoneAnchor::Creature;
    d.zone.size_ft = uint16_t(r->get<int>());
    d.zone.needs_conscious_owner = false;   // Lich: works while unconscious / incapacitated, ends at death
    rules5e::ZoneTriggerRow row{};
    row.on = rules5e::ZoneTrigger::StartTurn;
    row.group = 1;
    row.effect.kind = rules5e::SpellEffectKind::Save;
    row.effect.save_ability = rules5e::Ability(ab);
    row.effect.on_save = rules5e::OnSave::None;
    row.effect.applies_condition = true;
    row.effect.condition = rules5e::Condition(cond);
    row.condition_until = 1;
    row.success_immunity_hours = uint16_t(hours);
    d.zone.triggers.push_back(row);
    a.aura_defs.push_back(std::move(d));
    return std::nullopt;
}

// keen_senses {senses: [sight|hearing|smell]} (CONTENT_CONVENTIONS §30). ORs into Combatant::keen_senses. A declaration
// whose senses are already set adds nothing. Static data: no hash tag. Bit order matches kKeenSight / Hearing / Smell.
std::optional<std::string> apply_keen_senses(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": keen_senses needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": keen_senses: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "senses")
            return f.id + ": keen_senses: unknown key '" + it.key() + "'";
    uint32_t bits = 0;
    const auto senses = f.effect.find("senses");
    if (senses == f.effect.end() || !enum_bits(*senses, {"sight", "hearing", "smell"}, bits))
        return f.id + ": keen_senses: bad senses";
    a.base.keen_senses = uint8_t(a.base.keen_senses | uint8_t(bits));
    return std::nullopt;
}

// regen {amount, suppressed_by} (CONTENT_CONVENTIONS §31). Fills Combatant::regeneration. The rules path
// (start-of-turn heal, damage-type suppression, 0 HP until a turn starts without regenerating) is unchanged.
// One regeneration per creature: an identical second declaration adds nothing; a different one is an error.
// Static config, not hashed. regen_suppressed / regen_down stay the existing rules flags (no SIM_EVENTS tag).
std::optional<std::string> apply_regen(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": regen needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": regen: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "amount" && it.key() != "suppressed_by")
            return f.id + ": regen: unknown key '" + it.key() + "'";
    const auto am = f.effect.find("amount");
    if (am == f.effect.end() || !am->is_number_integer()) return f.id + ": regen: amount must be an integer 1..32767";
    const int64_t n = am->get<int64_t>();
    if (n < 1 || n > 32767) return f.id + ": regen: amount must be an integer 1..32767";
    uint32_t bits = 0;
    const auto sup = f.effect.find("suppressed_by");
    if (sup == f.effect.end() || !enum_bits(*sup, kDamageTypesB3, bits)) return f.id + ": regen: bad suppressed_by";
    if (a.base.regeneration.amount > 0) {
        if (a.base.regeneration.amount == int16_t(n) && a.base.regeneration.suppressed_by == bits) return std::nullopt;
        return f.id + ": regen: a creature has one regeneration";
    }
    a.base.regeneration.amount = int16_t(n);
    a.base.regeneration.suppressed_by = bits;
    return std::nullopt;
}

// regain {amount} (CONTENT_CONVENTIONS §55). Fills Combatant::regain. Start-of-turn healing while hp >= 1.
// Not regen: no suppression list and no 0 HP keep-alive. One per creature. Static, not hashed.
std::optional<std::string> apply_regain(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": regain needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": regain: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "amount")
            return f.id + ": regain: unknown key '" + it.key() + "'";
    const auto am = f.effect.find("amount");
    if (am == f.effect.end() || !am->is_number_integer()) return f.id + ": regain: amount must be an integer 1..32767";
    const int64_t n = am->get<int64_t>();
    if (n < 1 || n > 32767) return f.id + ": regain: amount must be an integer 1..32767";
    if (a.base.regain > 0) {
        if (a.base.regain == int16_t(n)) return std::nullopt;
        return f.id + ": regain: a creature has one regain";
    }
    a.base.regain = int16_t(n);
    return std::nullopt;
}

// freeze {by, speed_sub} (CONTENT_CONVENTIONS §42). Fills Combatant::freeze. A listed type in types_dealt applies one
// Speed modifier (speed_scale 1/1, speed_sub) until the end of this creature's next turn. An identical second
// declaration adds nothing; a different one is an error. Static config, not hashed. The modifier is the existing 0xA2 row.
std::optional<std::string> apply_freeze(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": freeze needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": freeze: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "by" && it.key() != "speed_sub")
            return f.id + ": freeze: unknown key '" + it.key() + "'";
    const auto sub = f.effect.find("speed_sub");
    if (sub == f.effect.end() || !sub->is_number_integer()) return f.id + ": freeze: speed_sub must be an integer 1..255";
    const int64_t n = sub->get<int64_t>();
    if (n < 1 || n > 255) return f.id + ": freeze: speed_sub must be an integer 1..255";
    uint32_t bits = 0;
    const auto by = f.effect.find("by");
    if (by == f.effect.end() || !enum_bits(*by, kDamageTypesB3, bits)) return f.id + ": freeze: bad by";
    if (a.base.freeze.by != 0) {
        if (a.base.freeze.by == bits && a.base.freeze.speed_sub == uint8_t(n)) return std::nullopt;
        return f.id + ": freeze: a creature has one freeze";
    }
    a.base.freeze.by = bits;
    a.base.freeze.speed_sub = uint8_t(n);
    a.base.freeze.modifier_id = rules5e::spell_id_of(a.id + "#" + f.id + "#freeze");
    return std::nullopt;
}

// bound {radius_ft} (CONTENT_CONVENTIONS §50). Fills Combatant::bound.radius_ft. The amulet's wearer is not content:
// Encounter spawn overrides.bound_wearer (or a test) sets Combatant::bound.wearer. An identical second declaration
// adds nothing; a different radius is an error. Static radius, not hashed. The wearer id folds under 0xE5 when set.
std::optional<std::string> apply_bound(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": bound needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": bound: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "radius_ft")
            return f.id + ": bound: unknown key '" + it.key() + "'";
    const auto r = f.effect.find("radius_ft");
    if (r == f.effect.end() || !r->is_number_integer() || r->get<int>() < 5 || r->get<int>() > 120 || r->get<int>() % 5 != 0)
        return f.id + ": bound: radius_ft must be a multiple of 5 in 5..120";
    const auto ft = uint16_t(r->get<int>());
    if (a.base.bound.radius_ft != 0) {
        if (a.base.bound.radius_ft == ft) return std::nullopt;
        return f.id + ": bound: a creature has one bound";
    }
    a.base.bound.radius_ft = ft;
    return std::nullopt;
}

// absorb {by} (CONTENT_CONVENTIONS §43). Fills Combatant::absorb. A listed type is removed from the hit and regained
// as hit points (the source amount, before immunity, resistance, and vulnerability). An identical second declaration
// adds nothing; a different one is an error. Static config, not hashed. The regain is the existing Healed event.
std::optional<std::string> apply_absorb(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": absorb needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": absorb: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "by")
            return f.id + ": absorb: unknown key '" + it.key() + "'";
    uint32_t bits = 0;
    const auto by = f.effect.find("by");
    if (by == f.effect.end() || !enum_bits(*by, kDamageTypesB3, bits)) return f.id + ": absorb: bad by";
    if (a.base.absorb != 0) {
        if (a.base.absorb == bits) return std::nullopt;
        return f.id + ": absorb: a creature has one absorb";
    }
    a.base.absorb = bits;
    return std::nullopt;
}

// innate_invisibility {} (CONTENT_CONVENTIONS §44). Sets Combatant::innate_invisible and the existing Invisible
// condition (add_condition, so a condition immunity still refuses the bit). No duration, no concentration, no
// ends_on. An identical second declaration adds nothing. Static config, not hashed. The condition is the existing bit.
std::optional<std::string> apply_innate_invisibility(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": innate_invisibility needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": innate_invisibility: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind")
            return f.id + ": innate_invisibility: unknown key '" + it.key() + "'";
    if (a.base.innate_invisible) return std::nullopt;
    a.base.innate_invisible = true;
    rules5e::add_condition(a.base, rules5e::Condition::Invisible);
    return std::nullopt;
}

// sunlight_sensitivity {} (CONTENT_CONVENTIONS §73). Sets Combatant::sunlight_sensitive. Static config, copied at spawn,
// not hashed. An identical second declaration adds nothing. SRD Kobold and Wight: while the creature itself is in sunlight
// it has disadvantage on attack rolls and on sight-based Wisdom (Perception) checks. Rules reads the flag.
std::optional<std::string> apply_sunlight_sensitivity(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": sunlight_sensitivity needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": sunlight_sensitivity: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind")
            return f.id + ": sunlight_sensitivity: unknown key '" + it.key() + "'";
    a.base.sunlight_sensitive = true;
    return std::nullopt;
}

// devils_sight {} (CONTENT_CONVENTIONS §85). Sets Combatant::devils_sight. Static, copied at spawn, not hashed.
// Magical darkness does not block that creature's darkvision, and only within the darkvision range.
std::optional<std::string> apply_devils_sight(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": devils_sight needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": devils_sight: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind")
            return f.id + ": devils_sight: unknown key '" + it.key() + "'";
    a.base.devils_sight = true;
    return std::nullopt;
}

// echolocation {} (CONTENT_CONVENTIONS §79; SRD 5.1 bat, giant bat, swarm of bats, darkmantle, killer whale): "The <creature> can't
// use its blindsight while deafened." Sets Combatant::echolocation; rules5e derive_sight (and the sim's per-viewer senses) then
// read the creature's blindsight as 0 while it has the Deafened condition. Open kind (live at @3 and above, like pack_tactics).
// No fields; refused on a character. Static config, copied at spawn, not hashed. A second declaration adds nothing.
std::optional<std::string> apply_echolocation(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx&) {
    if (a.schema_type != "monster") return f.id + ": echolocation: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind")
            return f.id + ": echolocation: unknown key '" + it.key() + "'";
    a.base.echolocation = true;
    return std::nullopt;
}

// ignited_illumination {bright_ft, dim_ft} (CONTENT_CONVENTIONS §84). A bonus action that flips the spawn's ablaze bit.
// dim_ft is the extra distance past the bright radius. The magmin starts dark unless the spawn override says otherwise.
// Refused together with emits_light. Monster@5 or later, monsters only. The radii are static; the bit is 0xEC.
std::optional<std::string> apply_ignited_illumination(Archetype& a, const FeatureDecl& f, uint32_t fid, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5)
        return f.id + ": ignited_illumination needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": ignited_illumination: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "bright_ft" && it.key() != "dim_ft")
            return f.id + ": ignited_illumination: unknown key '" + it.key() + "'";
    auto feet = [&](const char* key, uint16_t& out) -> std::optional<std::string> {
        auto it = f.effect.find(key);
        if (it == f.effect.end() || !it->is_number_integer())
            return f.id + ": ignited_illumination: " + key + " must be a multiple of 5 in 0..120";
        const int n = it->get<int>();
        if (n < 0 || n > 120 || n % 5 != 0)
            return f.id + ": ignited_illumination: " + key + " must be a multiple of 5 in 0..120";
        out = uint16_t(n);
        return std::nullopt;
    };
    uint16_t bright = 0, dim = 0;
    if (auto e = feet("bright_ft", bright)) return e;
    if (auto e = feet("dim_ft", dim)) return e;
    if (int(bright) + int(dim) > 120)
        return f.id + ": ignited_illumination: bright_ft + dim_ft " + std::to_string(int(bright) + int(dim)) +
               " exceeds 120 (dim is additional)";
    if (a.creature_light.always_on) return f.id + ": emits_light together with ignited_illumination";
    if (a.creature_light.toggle) {
        if (a.creature_light.bright_ft == bright && a.creature_light.dim_ft == dim) return std::nullopt;
        return f.id + ": ignited_illumination: a creature has one ignited illumination";
    }
    ActiveFeature af;
    af.feature_id = fid;
    af.id = f.id;
    af.kind = f.kind;
    af.cost = FeatureCost::BonusAction;
    af.uses = 0;
    rules5e::FeatureSpec spec;
    spec.cost = 2;   // bonus action, through the existing UseFeature cost path
    a.feature_specs[fid] = spec;
    a.active.push_back(std::move(af));
    a.creature_light.toggle = true;
    a.creature_light.bright_ft = bright;
    a.creature_light.dim_ft = dim;
    a.creature_light.feature_id = fid;
    a.creature_light.preset = creature_light_preset(a.id);
    return std::nullopt;
}

// horrific_appearance {radius_ft, save, immunity_hours} (CONTENT_CONVENTIONS §45). A feature aura (the ghast Stench
// peer) whose StartTurn row is deferred for AppearanceResponse. Humanoid, sight, 1 minute frightened, end-of-turn
// repeat at disadvantage in line of sight, immunity on success or when the effect ends, and avert-eyes are the kind.
// One per creature. Static spell content, not hashed. Immunity rows are the existing 0xDE aura_immunities.
std::optional<std::string> apply_horrific_appearance(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": horrific_appearance needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": horrific_appearance: only valid on monsters";
    const Json& e = f.effect;
    for (auto it = e.begin(); it != e.end(); ++it)
        if (it.key() != "kind" && it.key() != "radius_ft" && it.key() != "save" && it.key() != "immunity_hours")
            return f.id + ": horrific_appearance: unknown key '" + it.key() + "'";
    const auto r = e.find("radius_ft");
    if (r == e.end() || !r->is_number_integer() || r->get<int>() < 5 || r->get<int>() > 120 || r->get<int>() % 5 != 0)
        return f.id + ": horrific_appearance: radius_ft must be a multiple of 5 in 5..120";
    const auto sv = e.find("save");
    if (sv == e.end() || !sv->is_object()) return f.id + ": horrific_appearance: save {ability, dc} required";
    for (auto it = sv->begin(); it != sv->end(); ++it)
        if (it.key() != "ability" && it.key() != "dc") return f.id + ": horrific_appearance: unknown save key '" + it.key() + "'";
    int ab = -1;
    {
        const std::string v = sv->value("ability", "");
        int i = 0;
        for (const char* n : kAbilities7z) { if (v == n) ab = i; ++i; }
    }
    if (ab < 0) return f.id + ": horrific_appearance: bad save.ability";
    const auto dc = sv->find("dc");
    if (dc == sv->end() || !dc->is_number_integer() || dc->get<int>() < 1 || dc->get<int>() > 30)
        return f.id + ": horrific_appearance: save.dc must be 1..30";
    const auto hours = e.find("immunity_hours");
    if (hours == e.end() || !hours->is_number_integer() || hours->get<int>() < 1 || hours->get<int>() > 168)
        return f.id + ": horrific_appearance: immunity_hours must be 1..168";
    const int radius = r->get<int>();
    const int save_dc = dc->get<int>();
    const int immune_h = hours->get<int>();
    for (const rules5e::SpellDef& have : a.aura_defs) {
        if (have.zone.triggers.empty() || !have.zone.triggers[0].avert_eyes) continue;
        const rules5e::ZoneTriggerRow& row = have.zone.triggers[0];
        if (have.zone.size_ft == radius && have.fixed_dc == save_dc && int(row.effect.save_ability) == ab &&
            row.success_immunity_hours == immune_h)
            return std::nullopt;
        return f.id + ": horrific_appearance: a creature has one horrific appearance";
    }
    rules5e::SpellDef d{};
    d.content_id = a.id + "#" + f.id;
    d.id = rules5e::spell_id_of(d.content_id);
    d.level = 0;
    d.kind = rules5e::SpellEffectKind::Zone;
    d.is_spell = false;
    d.magical = false;
    d.fixed_dc = int8_t(save_dc);
    d.zone.shape = rules5e::AreaShape::Sphere;
    d.zone.anchor = rules5e::ZoneAnchor::Creature;
    d.zone.size_ft = uint16_t(radius);
    d.zone.needs_conscious_owner = false;
    rules5e::ZoneTriggerRow row{};
    row.on = rules5e::ZoneTrigger::StartTurn;
    row.group = 1;
    row.effect.kind = rules5e::SpellEffectKind::Save;
    row.effect.save_ability = rules5e::Ability(ab);
    row.effect.on_save = rules5e::OnSave::None;
    row.effect.applies_condition = true;
    row.effect.condition = rules5e::Condition::Frightened;
    row.effect.repeat_save = rules5e::RepeatSave::EndOfTurn;
    row.condition_rounds = 10;   // 1 minute
    row.success_immunity_hours = uint16_t(immune_h);
    row.creature_types = rules5e::bit(rules5e::CreatureType::Humanoid);
    row.must_see_source = true;
    row.repeat_los_disadvantage = true;
    row.immunity_on_end = true;
    row.avert_eyes = true;
    d.zone.triggers.push_back(row);
    a.aura_defs.push_back(std::move(d));
    return std::nullopt;
}

std::optional<std::string> apply_save_advantage(Archetype& a, const FeatureDecl& f, uint32_t, const FeatureBuildCtx& ctx) {
    if (ctx.declared_version != 0 && ctx.declared_version < 5) return f.id + ": save_advantage needs a monster@5 file";
    if (a.schema_type != "monster") return f.id + ": save_advantage: only valid on monsters";
    for (auto it = f.effect.begin(); it != f.effect.end(); ++it)
        if (it.key() != "kind" && it.key() != "save_vs_conditions" && it.key() != "vs_damage_types" && it.key() != "magical" &&
            it.key() != "abilities" && it.key() != "mode")
            return f.id + ": save_advantage: unknown key '" + it.key() + "'";
    rules5e::RollTrait t{};
    t.roll = rules5e::TraitRoll::Save;
    t.mode = rules5e::RollMode::Advantage;
    bool gated = false;
    if (auto m = f.effect.find("mode"); m != f.effect.end()) {
        const std::string v = m->is_string() ? m->get<std::string>() : "";
        if (v == "disadvantage") t.mode = rules5e::RollMode::Disadvantage;
        else if (v != "advantage") return f.id + ": save_advantage: mode must be advantage or disadvantage";
    }
    if (auto c = f.effect.find("save_vs_conditions"); c != f.effect.end()) {
        uint32_t bits = 0;
        if (!enum_bits(*c, kConditions7z, bits)) return f.id + ": save_advantage: bad save_vs_conditions";
        t.save_vs_conditions = bits; gated = true;
    }
    if (auto d = f.effect.find("vs_damage_types"); d != f.effect.end()) {
        uint32_t bits = 0;
        if (!enum_bits(*d, kDamageTypesB3, bits)) return f.id + ": save_advantage: bad vs_damage_types";
        t.save_vs_damage_types = bits; gated = true;
    }
    if (auto ab = f.effect.find("abilities"); ab != f.effect.end()) {
        uint32_t bits = 0;
        if (!enum_bits(*ab, kAbilities7z, bits)) return f.id + ": save_advantage: bad abilities";
        t.save_abilities = uint8_t(bits); gated = true;
    }
    if (auto mg = f.effect.find("magical"); mg != f.effect.end()) {
        if (!mg->is_boolean()) return f.id + ": save_advantage: magical must be a boolean";
        if (mg->get<bool>()) { t.when |= rules5e::kWhenSourceMagical; gated = true; }
    }
    if (!gated) return f.id + ": save_advantage needs at least one of save_vs_conditions, vs_damage_types, abilities, magical: true";
    for (const rules5e::RollTrait& h : a.base.roll_traits)
        if (h.roll == t.roll && h.mode == t.mode && h.when == t.when && h.target_conditions == 0 && h.target_types == 0 &&
            h.save_abilities == t.save_abilities && h.save_vs_conditions == t.save_vs_conditions &&
            h.save_vs_damage_types == t.save_vs_damage_types)
            return std::nullopt;
    a.base.roll_traits.push_back(t);
    return std::nullopt;
}

FeatureRegistry make_builtin() {
    FeatureRegistry r;
    r.add_hook("damage_bonus", {apply_damage_bonus});
    r.add_hook("bonus_action_grant", {apply_bonus_action_grant});
    r.add_hook("spell_mod", {apply_spell_mod});   // 7.2zb Agonizing / Repelling Blast: gated in the hook
    r.add_hook("heal_bonus", {apply_heal_bonus});   // 7.2zc Disciple of Life: gated in the hook
    r.add_hook("self_heal", {apply_self_heal});
    r.add_hook("multiattack", {apply_multiattack});
    r.add_hook("damage_mitigation", {apply_damage_mitigation});
    r.add_hook("magic_weapons", {apply_magic_weapons});
    r.add_hook("apply_modifier", {apply_apply_modifier}, 4);
    r.add_hook("bonus_attack", {[](Archetype&, const FeatureDecl&, uint32_t, const FeatureBuildCtx&) -> std::optional<std::string> {
        return std::nullopt; }});   // 7.2z Frenzy (no minimum: like gaze / transparent, the @4 gate is compile_bonus_attacks': compiled by content.cpp compile_bonus_attacks (requires_effect)
    r.add_hook("attack_bonus", {apply_attack_bonus});
    r.add_hook("crit_range", {apply_crit_range});
    r.add_hook("ac_bonus", {apply_ac_bonus});
    r.add_hook("grant_action", {apply_grant_action}, 4);
    r.add_hook("heal_pool", {apply_heal_pool}, 4);
    r.add_hook("reroll_ones", {apply_reroll_ones});
    r.add_hook("great_weapon_fighting", {apply_great_weapon_fighting});
    r.add_hook("evasion", {apply_evasion});
    r.add_hook("aggressive", {apply_aggressive});
    r.add_hook("reckless_attack", {apply_reckless_attack});
    r.add_hook("pack_tactics", {apply_pack_tactics});
    r.add_hook("blood_frenzy", {apply_blood_frenzy});   // open kind (CONTENT_CONVENTIONS §78): monsters only, gated in the hook
    r.add_hook("echolocation", {apply_echolocation});   // open kind (CONTENT_CONVENTIONS §79): monsters only, gated in the hook
    r.add_hook("metamagic", {apply_metamagic});
    r.add_hook("font_of_magic", {apply_font_of_magic});
    r.add_hook("sculpt_spells", {apply_sculpt_spells});
    r.add_hook("slot_recovery", {apply_slot_recovery});
    r.add_hook("wild_shape", {apply_wild_shape});     // R-G12 (7.2q)
    r.add_hook("shapechanger", {apply_shapechanger}); // R-G12 (7.2q)
    r.add_hook("change_shape", {apply_change_shape}); // Change Shape MERGE (contract v0.1.2 P1); FormKind::Shapechanger
    r.add_hook("extra_attack", {apply_extra_attack});   // character@4: gated in the hook (the 3 -> 4 kind list is frozen)
    r.add_hook("transparent", {apply_transparent});
    r.add_hook("save_advantage", {apply_save_advantage});   // monster@5 (batch 3): gated in the hook, like transparent
    r.add_hook("keen_senses", {apply_keen_senses});         // monster@5 (CONTENT_CONVENTIONS §30): gated in the hook
    r.add_hook("regen", {apply_regen});                     // monster@5 (CONTENT_CONVENTIONS §31): gated in the hook
    r.add_hook("regain", {apply_regain});                   // monster@5 (CONTENT_CONVENTIONS §55): gated in the hook
    r.add_hook("freeze", {apply_freeze});                   // monster@5 (CONTENT_CONVENTIONS §42): gated in the hook
    r.add_hook("bound", {apply_bound});                     // monster@5 (CONTENT_CONVENTIONS §50): gated in the hook
    r.add_hook("absorb", {apply_absorb});                   // monster@5 (CONTENT_CONVENTIONS §43): gated in the hook
    r.add_hook("innate_invisibility", {apply_innate_invisibility});   // monster@5 (CONTENT_CONVENTIONS §44): gated in the hook
    r.add_hook("sunlight_sensitivity", {apply_sunlight_sensitivity});   // monster@5 (CONTENT_CONVENTIONS §73): gated in the hook
    r.add_hook("devils_sight", {apply_devils_sight});                   // monster@5 (CONTENT_CONVENTIONS §85): gated in the hook
    r.add_hook("ignited_illumination", {apply_ignited_illumination});   // monster@5 (CONTENT_CONVENTIONS §84): gated in the hook
    r.add_hook("horrific_appearance", {apply_horrific_appearance});   // monster@5 (CONTENT_CONVENTIONS §45): gated in the hook
    r.add_hook("aura", {apply_aura});                       // monster@5 (batch 3 ghast Stench): gated in the hook
    r.add_hook("grant_die", {apply_grant_die});         // 7.2za Bardic Inspiration: gated in the hook
    r.add_hook("half_proficiency", {apply_half_proficiency});   // 7.2za Jack of All Trades: gated in the hook
    // Kinds the @4 schemas introduce (frozen list of the 3 -> 4 migration; hooks arrive with their rows).
    for (const char* k : {"on_event", "save_effect", "reaction"})
        r.reserve_kind(k, 4);
    // v0 wield model: a melee weapon without the two_handed property counts as wielded in one hand
    // with no other weapon (sim has no equipment/wield state yet).
    r.add_condition("one_handed_melee_no_other_weapon", [](const Json&, const Json& act) {
        return act.value("kind", "") == "melee_weapon_attack" && !has_property(act, "two_handed");
    });
    r.add_condition("melee_weapon", [](const Json&, const Json& act) { return act.value("kind", "") == "melee_weapon_attack"; });
    r.add_condition("ranged_weapon", [](const Json&, const Json& act) { return act.value("kind", "") == "ranged_weapon_attack"; });
    return r;
}
} // namespace

const FeatureHook* FeatureRegistry::hook(const std::string& kind) const {
    auto it = hooks_.find(kind);
    return it == hooks_.end() ? nullptr : &it->second;
}
const ActionPredicate* FeatureRegistry::condition(const std::string& id) const {
    auto it = conditions_.find(id);
    return it == conditions_.end() ? nullptr : &it->second;
}
std::vector<std::string> FeatureRegistry::kinds() const {
    std::vector<std::string> out;
    for (const auto& [k, h] : hooks_) out.push_back(k);
    return out;
}
const FeatureRegistry& FeatureRegistry::builtin() {
    static const FeatureRegistry r = make_builtin();
    return r;
}

std::vector<FeatureDecl> declared_features(const Json& doc) {
    std::vector<FeatureDecl> out;
    for (const char* key : {"features", "traits"}) {
        auto it = doc.find(key);
        if (it == doc.end() || !it->is_array()) continue;
        for (const auto& f : *it) {
            FeatureDecl d;
            d.id = f.value("id", "");
            d.requires_humanoid_form = f.value("requires_humanoid_form", Json()) == Json(true);   // R-G12: a trait / feature key
            if (auto o = f.find("origin"); o != f.end()) {
                if (!o->is_string()) d.origin_invalid = true;
                else d.origin = o->get<std::string>();
            }
            if (auto e = f.find("effect"); e != f.end() && e->is_object()) {
                d.effect = *e;
                d.kind = e->value("kind", "");
            }
            out.push_back(std::move(d));
        }
    }
    return out;
}

} // namespace eng::sim
