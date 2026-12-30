#include "rules5e/encounter.hpp"
#include "rules5e/equipment.hpp"

#include <algorithm>
#include <cassert>
#include <limits>
#include <array>
#include <utility>

#include "rules5e/abilities.hpp"
#include "rules5e/checks.hpp"
#include "rules5e/weapon.hpp"
#include "rules5e/d20.hpp"
#include "rules5e/saves.hpp"
#include "rules5e/conditions.hpp"
#include "rules5e/damage.hpp"
#include "rules5e/dice.hpp"
#include "rules5e/healing.hpp"
#include "rules5e/font_of_magic.hpp"

namespace rules5e {

namespace {

// True when `id` is a class, background, or proficiency-race feature, or the synthetic spell id of a
// save action whose content id is one of those features (Turn Undead, Turn the Unholy).
bool possession_feature_blocked(const Combatant& a, uint32_t id) {
    return std::find(a.possession_blocked_features.begin(), a.possession_blocked_features.end(), id) !=
           a.possession_blocked_features.end();
}

// Set for the duration of a step to the pre-step state (sight reads that). Declared here so repeat saves can see it.
thread_local const EncounterState* g_sight_base = nullptr;

Combatant* find_mut(EncounterState& s, CombatantId id) {
    for (auto& c : s.combatants) if (c.id == id) return &c;
    return nullptr;
}

bool can_act(const Combatant& c) { return !c.dead && c.hp > 0 && !is_incapacitated(c); }
const SpellDef* spell_def(const EncounterState& s, uint32_t id);
bool is_dying(const Combatant& c) { return !c.dead && c.hp <= 0 && !c.death.stable; }

void emit(std::vector<Event>& ev, EventKind k, CombatantId actor, CombatantId target = 0,
          int32_t a = 0, int32_t b = 0, int32_t c = 0) {
    ev.push_back(Event{k, actor, target, a, b, c});
}

// R-G12: a transform ends (Reverted{actor, a = source, b = reason, c = overflow}); no-op when not transformed.
void form_reverted(Combatant& c, int reason, int overflow, std::vector<Event>& ev) {
    const uint32_t src = c.form_source;
    if (!revert_form(c)) return;
    emit(ev, EventKind::Reverted, c.id, 0, int32_t(src), reason, overflow);
}

void kill(Combatant& c, std::vector<Event>& ev) {
    form_reverted(c, 4, 0, ev);   // R-G12: a creature that dies in a form reverts (shapechanger: "reverts on death")
    c.dead = true;
    c.hp = 0;
    c.form_lock_zones.clear();   // a corpse cannot leave the light; keeping the lock would fold 0xEA until the zone ends
    emit(ev, EventKind::CombatantDied, c.id);
}

// Batch 3 shadow Strength Drain (SRD 5.1): the Strength score drops by `amount` (never below 0); "The target dies if this
// reduces its Strength to 0" (the existing death path, kill). ability_reduction records the drop actually applied (saturating
// at 127), so a rest restores exactly that much.
static_assert(std::numeric_limits<decltype(AbilityScores{}.score)::value_type>::max() == 127,
              "ability_reduction saturates at 127: the largest drop an int8_t score can take");
// TODO(deferred, SRD_COMBAT_COVERAGE "Shadow spawn"): a non-evil humanoid killed by Strength Drain rises as a new shadow
// 1d4 hours later (needs an hour clock and spawn-on-death).
void strength_drain(Combatant& t, int amount, std::vector<Event>& ev) {
    if (t.dead || amount <= 0) return;
    auto& score = t.abilities.score[std::size_t(Ability::Str)];
    const int applied = std::min(amount, std::max(0, int(score)));
    score = int8_t(int(score) - applied);
    auto& red = t.ability_reduction[std::size_t(Ability::Str)];
    red = uint8_t(std::min(127, int(red) + applied));
    if (score <= 0) kill(t, ev);
}

// ---- Timed modifiers (row 12) ----
void refresh_mod_cache(EncounterState& s) {
    for (auto& c : s.combatants) c.mod_resist = 0;
    for (const auto& m : s.modifiers)
        if (!m.possession_held && m.spec.stat == ModStat::Resistance && (m.spec.has_damage_type || m.spec.resist_all))
            for (auto& c : s.combatants) if (c.id == m.target)
                c.mod_resist |= m.spec.resist_all ? uint32_t((1u << 13) - 1u) : bit(m.spec.damage_type);
}

bool mod_in_scope(const ModifierSpec& m, ModStat st, int ability) {
    // 7.2ze: a Bless / Bane row also applies to the rolls in also_rolls (attack rolls, saving throws)
    const bool also = (st == ModStat::AttackRoll && (m.also_rolls & kRollAttack) != 0) ||
                      (st == ModStat::Save && (m.also_rolls & kRollSave) != 0);
    if (m.stat != st && !also) return false;
    return !(m.has_ability && ability >= 0 && int(m.ability) != ability);
}

// Advantage / disadvantage sources from the modifiers of `id` for `st` (AttackRoll, Save, AbilityCheck, AttacksAgainst).
void mod_modes(const EncounterState& s, CombatantId id, ModStat st, int ability, bool& adv, bool& dis) {
    for (const auto& m : s.modifiers) {
        if (m.possession_held || m.gated || m.target != id || !mod_in_scope(m.spec, st, ability)) continue;
        if (m.spec.mode == RollMode::Advantage) adv = true;
        else if (m.spec.mode == RollMode::Disadvantage) dis = true;
    }
}

// 7.2zg Faerie Fire: `id` carries an `outlined` row.
bool is_outlined(const EncounterState& s, CombatantId id) {
    return std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) { return m.target == id && m.spec.stat == ModStat::Outlined; });
}

// Dice of the modifiers of `id` for `st`, rolled now in application order (one rng draw per die, none without one).
int mod_roll(EncounterState& s, CombatantId id, ModStat st, int ability) {
    int total = 0;
    for (const auto& m : s.modifiers) {
        if (m.possession_held || m.gated || m.target != id || !mod_in_scope(m.spec, st, ability) || m.spec.die.count == 0) continue;
        total += m.spec.die_mult * roll_dice(s.rng, m.spec.die, false);
    }
    return total;
}

void remove_modifier(EncounterState& s, std::size_t i, int reason, std::vector<Event>& ev) {
    const ActiveModifier m = s.modifiers[i];
    s.modifiers.erase(s.modifiers.begin() + std::ptrdiff_t(i));
    emit(ev, EventKind::ModifierExpired, m.caster, m.target, int32_t(m.spec.id), reason);
    if (m.spec.stat == ModStat::Resistance) refresh_mod_cache(s);
    if (m.spec.stat == ModStat::TempHp && m.spec.lost_on_end && reason != 2)   // Phase 2.3 Enhance Ability: lost when the spell ends
        if (Combatant* t = find_mut(s, m.target)) t->temp_hp = 0;
    if (m.spec.stat == ModStat::Haste && reason != 2) {   // Haste ended: lethargy (none while another Haste still holds)
        const bool still = std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& o) {
            return o.target == m.target && o.spec.stat == ModStat::Haste; });
        Combatant* t = find_mut(s, m.target);
        if (!still && t && !t->dead) t->lethargy = 1;
    }
}

// Phase 2.3: a new temporary hit point pool replaced a lost_on_end pool (any but keep_id's): that spell has no pool left to take.
static void drop_replaced_temp_hp(EncounterState& s, CombatantId target, uint32_t keep_id, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        const ActiveModifier& m = s.modifiers[i];
        if (m.target == target && m.spec.stat == ModStat::TempHp && m.spec.lost_on_end && m.spec.id != keep_id) remove_modifier(s, i, 2, ev);
        else ++i;
    }
}

bool has_marker(const EncounterState& s, CombatantId id, ModStat st) {
    return std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) {
        return !m.possession_held && m.target == id && m.spec.stat == st; });
}

// 7.2u: Chill Touch: a NoHealing marker stops hit point regain on every path (temp HP is not regaining hit points).
HealingApplied heal_hp(const EncounterState& s, const Combatant& c, int16_t amount) {
    if (!s.modifiers.empty() && has_marker(s, c.id, ModStat::NoHealing)) return {0, c.hp, false};
    return apply_healing(c, amount);
}

// reason: 0 duration ran out, 1 concentration ended, 2 replaced by a same-id modifier, 3 spent by an attack roll, 4 damaged, 5 dispelled (R-G15),
// 6 repeat save succeeded (Slow)
void tick_modifiers_round_start(EncounterState& s, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        if (tick_round_start(s.modifiers[i].timed)) remove_modifier(s, i, 0, ev); else ++i;
    }
}
void tick_modifiers_turn_end(EncounterState& s, CombatantId cid, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        if (s.modifiers[i].target == cid && tick_target_turn_end(s.modifiers[i].timed)) remove_modifier(s, i, 0, ev); else ++i;
    }
}
void drop_caster_turn_modifiers(EncounterState& s, CombatantId caster, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        const auto& m = s.modifiers[i];
        if ((m.caster == caster && m.spec.until_caster_turn) ||
            (m.target == caster && m.timed.kind == Expiry::StartOfTargetNextTurn)) remove_modifier(s, i, 0, ev);   // 7.2u
        else ++i;
    }
}
// 7.2u: end of `cid`'s turn: EndOfCasterNextTurn timers of modifiers `cid` applied tick.
void tick_caster_turn_end(EncounterState& s, CombatantId cid, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        auto& m = s.modifiers[i];
        if (m.caster == cid && m.timed.kind == Expiry::EndOfCasterNextTurn && m.timed.rounds_left > 0 && --m.timed.rounds_left == 0)
            remove_modifier(s, i, 0, ev);
        else ++i;
    }
}
void drop_concentration_modifiers(EncounterState& s, CombatantId caster, uint32_t source, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        const auto& m = s.modifiers[i];
        if (m.caster == caster && m.spec.concentration && m.spec.source == source) remove_modifier(s, i, 1, ev); else ++i;
    }
}

// Early consumption (ModifierExpired reason 3: spent by an attack roll, 4: the target took damage).
void consume_modifiers(EncounterState& s, int kind, CombatantId id, int reason, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        if (!s.modifiers[i].gated && s.modifiers[i].spec.consume == kind && s.modifiers[i].target == id) remove_modifier(s, i, reason, ev); else ++i;
    }
}

int aura_save_bonus(const EncounterState& s, const Combatant& t, Ability ab);   // R-G11 PR 2 (D7), below spell_def
DamageApplied zone_apply_damage(const EncounterState& s, const Combatant& t, int16_t amount, DamageType type, uint8_t qualifiers);
DamageApplied zone_apply_damage_parts(const EncounterState& s, const Combatant& t, std::span<const DamagePiece> parts, uint8_t qualifiers);

// ---- Phase 3 Bestow Curse (CONTENT_CONVENTIONS §89, provisional) ----
// The curse rows are modifiers on the cursed target (caster = the curser), so they are hashed with the other modifiers,
// end with the caster's concentration and are removed by Dispel Magic like any spell modifier. The option is known from
// which rows exist. Nothing here runs unless such a row exists.
bool curse_row(const EncounterState& s, CombatantId target, CombatantId caster, uint8_t option) {
    for (const auto& m : s.modifiers) {
        if (m.possession_held || m.target != target || m.caster != caster) continue;
        const ModStat st = m.spec.stat;
        if (option == 4 && st == ModStat::CurseExtraDamage) return true;
        if (option == 3 && st == ModStat::CurseWastedAction) return true;
        if (option == 1 && (st == ModStat::AbilityCheck || st == ModStat::Save) && m.spec.chosen_ability) return true;
        if (option == 2 && st == ModStat::AttackRoll && m.spec.when.size() == 1 &&
            m.spec.when[0].kind == PredicateKind::SubjectIsCaster) return true;
    }
    return false;
}

// Option 4: "your attacks and spells deal an extra 1d8 necrotic damage to the target". The d8 (doubled on a critical hit)
// joins the same damage packet, so the packet is mitigated once and concentration is checked once.
void curse_extra_damage(EncounterState& s, CombatantId caster, const Combatant& t, bool crit, std::vector<DamagePiece>& parts, bool halved = false);
// The packet for `amount` of `type` from `caster`, plus the extra 1d8 necrotic when `t` is cursed by `caster` (option 4).
// Without a curse row it is exactly zone_apply_damage, and no die is rolled.
// halved: the spell's own damage to `t` was halved (save for half, Evasion on a failed save, Acid Arrow's miss), so the
// extra 1d8 is halved too (Design ruling 2026-12-23). When the spell deals no damage the caller adds nothing.
DamageApplied curse_packet(EncounterState& s, CombatantId caster, const Combatant& t, int amount, DamageType type, uint8_t qualifiers,
                           bool halved = false) {
    std::vector<DamagePiece> cp;
    if (!s.modifiers.empty() && caster != 0) curse_extra_damage(s, caster, t, false, cp, halved);
    if (cp.empty()) return zone_apply_damage(s, t, int16_t(amount), type, qualifiers);
    cp.insert(cp.begin(), {int16_t(amount), type});
    return zone_apply_damage_parts(s, t, cp, qualifiers);
}

void curse_extra_damage(EncounterState& s, CombatantId caster, const Combatant& t, bool crit, std::vector<DamagePiece>& parts, bool halved) {
    if (s.modifiers.empty() || !curse_row(s, t.id, caster, 4)) return;
    int x = std::max(0, roll_dice(s.rng, DiceExpr{1, 8, 0}, crit));
    if (halved) x /= 2;
    parts.push_back({int16_t(x), DamageType::Necrotic});
}

// True when this caster's Bestow Curse holder on `delayed.target` sits before `delayed` in `s.effects`.
// Effects stay in application order (hashed under 0xA5), so that order is whether the curse was already
// on when the delayed rider was written. The delayed-damage record itself is unchanged.
bool curse_holder_before_effect(const EncounterState& s, const ActiveSpellEffect& delayed) {
    std::size_t delayed_at = s.effects.size(), curse_at = s.effects.size();
    for (std::size_t i = 0; i < s.effects.size(); ++i) {
        const ActiveSpellEffect& o = s.effects[i];
        if (delayed_at == s.effects.size() && o.spell_id == delayed.spell_id && o.caster == delayed.caster &&
            o.target == delayed.target && o.damage_when == delayed.damage_when && o.cast_stamp == delayed.cast_stamp)
            delayed_at = i;
        if (curse_at == s.effects.size() && o.caster == delayed.caster && o.target == delayed.target &&
            o.no_condition && o.damage_when == 0) {
            const SpellDef* cd = spell_def(s, o.spell_id);
            if (cd && cd->curse_options) curse_at = i;
        }
    }
    return curse_at < s.effects.size() && delayed_at < s.effects.size() && curse_at < delayed_at;
}


// 7.2z: the creature whose effect forces the save in progress (a cast's caster; 0 = unknown: a trap, a zone's later turn).
thread_local CombatantId g_save_from = 0;
int roll_window(EncounterState& s, Combatant& a, uint8_t kind, int total, int dc, std::vector<Event>& ev);   // 7.2za, below
struct SaveFromGuard {
    CombatantId prev;
    explicit SaveFromGuard(CombatantId id) : prev(g_save_from) { g_save_from = id; }
    ~SaveFromGuard() { g_save_from = prev; }
};

SaveResult save_roll_raw(EncounterState& s, const Combatant& t, Ability ab, int dc, RollMode mode, const SaveSource* src,
                         int cover = 0) {
    // 7.2zi: a Save row with save_vs_conditions applies only when the save is against one of those conditions.
    // A null source (or one with no condition) does not satisfy the mask. Restored before return.
    struct Ungate {
        EncounterState& s; std::vector<std::pair<std::size_t, bool>> prev;
        ~Ungate() { for (auto [i, g] : prev) if (i < s.modifiers.size()) s.modifiers[i].gated = g; }
    } ungate{s, {}};
    const uint32_t cond = src ? src->conditions : 0u;
    for (std::size_t i = 0; i < s.modifiers.size(); ++i) {
        auto& m = s.modifiers[i];
        if (m.target != t.id || m.spec.save_vs_conditions == 0) continue;
        if (m.spec.stat != ModStat::Save && (m.spec.also_rolls & kRollSave) == 0) continue;
        if ((m.spec.save_vs_conditions & cond) != 0) continue;
        ungate.prev.push_back({i, m.gated});
        m.gated = true;
    }
    bool adv = mode == RollMode::Advantage, dis = mode == RollMode::Disadvantage;
    for (const SaveAdvantage& sa : t.save_advantages) {   // 7.2z Danger Sense
        if (sa.ability != ab || (t.conditions & sa.not_conditions) != 0) continue;
        if (sa.source_seen && g_save_from != 0 && g_save_from != t.id && !sight(s, t.id, g_save_from).can_see) continue;
        adv = true;
    }
    mod_modes(s, t.id, ModStat::Save, int(ab), adv, dis);
    if (t.squeezing && ab == Ability::Dex) dis = true;   // SRD Squeezing
    if (t.form_save_advantage != 0) {   // §93: per-form advantage on Str / Dex / Con
        const uint8_t bit = ab == Ability::Str ? 1 : ab == Ability::Dex ? 2 : ab == Ability::Con ? 4 : 0;
        if (bit != 0 && (t.form_save_advantage & bit) != 0) adv = true;
    }
    if (nonproficient_armor(t) && (ab == Ability::Str || ab == Ability::Dex)) dis = true;   // SRD p.62, possessed body only
    const RollMode m = combine_modes(adv, dis);
    SaveResult r = src ? saving_throw(s.rng, t, ab, dc, m, *src) : saving_throw(s.rng, t, ab, dc, m);
    if (r.auto_fail) return r;
    if ((t.reroll_ones & 4) && reroll_natural_one(s.rng, r.roll)) r.success = r.roll.total >= dc;   // Lucky
    const int add = modifier_flat(s, t.id, ModStat::Save, int(ab)) + mod_roll(s, t.id, ModStat::Save, int(ab)) +
                    (s.zones.empty() ? 0 : aura_save_bonus(s, t, ab)) + (ab == Ability::Dex ? cover : 0);   // 7.2t cover
    if (add != 0) { r.roll.total = int16_t(r.roll.total + add); r.success = r.roll.total >= dc; }
    return r;
}

// B8: Strength or Dexterity, the target's choice. Automated: the higher save_modifier (ability modifier plus
// proficiency in that save). Tie: the first listed ability (save_ability). Cover, advantage, and flat bonuses
// apply to the chosen ability afterwards; they are not part of the choice.
Ability leap_save_ability(const Combatant& t, const SpellDef& def) {
    if (!def.has_save_choice) return def.save_ability;
    return save_modifier(t, def.save_alt) > save_modifier(t, def.save_ability) ? def.save_alt : def.save_ability;
}

// d20 saving throw with modifiers: modes merge, then flat bonus and dice (drawn after the d20, only if a die exists).
// Row 13, Legendary Resistance: a failed save turns into a success by spending 1 from Combatant::legendary_pool
// (ResourceSpent is emitted before the caller's SavingThrowRolled, which then reports success).
// Product choice M4: the SRD says the creature can choose to succeed. This engine spends automatically. No choice.
SaveResult save_roll(EncounterState& s, const Combatant& t, Ability ab, int dc, RollMode mode, std::vector<Event>& ev,
                     const SaveSource* src = nullptr, int cover = 0) {
    SaveResult r = save_roll_raw(s, t, ab, dc, mode, src, cover);
    if (!r.auto_fail) {   // 7.2za: Bardic Inspiration (the roller's held die)
        if (Combatant* tm = find_mut(s, t.id))
            if (const int chg = roll_window(s, *tm, kRollSave, r.roll.total, dc, ev)) {
                r.roll.total = int16_t(r.roll.total + chg); r.success = r.roll.total >= dc;
            }
    }
    if (!r.success && t.legendary_pool != 0 && can_spend(s, t.id, t.legendary_pool, 1) && spend_pool(s, t.id, t.legendary_pool, 1)) {
        r.success = true;
        emit(ev, EventKind::ResourceSpent, t.id, 0, int32_t(t.legendary_pool), 1, find_pool(s, t.id, t.legendary_pool)->cur);
    }
    return r;
}

// 7.2t cover: sim's answer for one source -> target pair (Cover::None without the hook).
Cover cover_of(const EncounterState& s, CombatantId source, CombatantId target, bool from_area, uint32_t spell_id,
               bool has_origin = false, int32_t ox = 0, int32_t oy = 0) {
    if (source == target) return Cover::None;
    for (const auto& e : s.effects)   // 7.2w: swallowed: total cover against everything outside its container
        if (e.contain == 2 && e.target == target && e.caster != source) return Cover::Total;
    if (!s.hooks.cover) return Cover::None;
    return s.hooks.cover(s, CoverQuery{source, target, from_area, spell_id, has_origin, ox, oy});
}
// The AC / Dex save bonus, after SpellDef::ignores_cover (`def` may be null: a weapon attack).
int cover_bonus_for(Cover c, const SpellDef* def) { return def && def->ignores_cover ? 0 : cover_bonus(c); }

// R-G8: record the source of a spell-applied Charmed / Frightened (other conditions carry no source).
void note_source(EncounterState& s, Condition c, CombatantId source, CombatantId target) {
    if (c != Condition::Charmed && c != Condition::Frightened) return;
    for (auto& e : s.sourced) if (e.condition == c && e.target == target && e.source == source) return;
    s.sourced.push_back(SourcedCondition{c, target, source, 0});
}
// charmed_by is public (encounter.hpp): the driver and the kiss gate both read it.

// R-G12 PR 2: summon `c` ends (reason 1 concentration, 3 0 HP, 5 encounter ended): SummonEnded, then it is dead and gone (no
// CombatantDied of its own; a form it wears ends silently with it).
void end_concentration(EncounterState& s, CombatantId caster, std::vector<Event>& ev);
void end_summon(EncounterState& s, Combatant& c, int32_t reason, std::vector<Event>& ev) {
    if (c.summoner == 0 || c.gone) return;
    // A summon that is possessing does not reappear: it is leaving play. A summon that is the body
    // drops the link (reason 1) and the ghost is placed. The form-lock clear below is unchanged.
    if (c.possessing != 0) end_possession(s, c.id, 5, ev, false);
    if (c.possessed_by != 0) end_possession(s, c.possessed_by, 1, ev, true);
    // its own concentration ends the usual way first (ConcentrationEnded; modifiers, zones, Polymorph links cleaned up)
    if (c.concentration_spell != 0) end_concentration(s, c.id, ev);
    c.form = FormKind::None; c.form_source = 0; c.form_caster = 0; c.form_archetype = 0; c.form_end_round = 0;
    c.base.reset(); c.form_blocked_features.clear();
    c.gone = true; c.dead = true; c.hp = 0; c.commanded = 0;
    c.form_lock_zones.clear();   // same as kill: a removed summon cannot leave the light; keeping the lock would fold 0xEA
    emit(ev, EventKind::SummonEnded, c.summoner, c.id, int32_t(c.summon_source), reason);
}

void end_effect(EncounterState& s, std::size_t i, std::vector<Event>& ev);
// 7.2w: a dead container frees what it engulfed / swallowed (SRD giant toad: the creature is no longer restrained).
// C-T T8: another restraint still holds `who` once effect `skip` is ignored (release_grapple_restraint's test).
bool other_restraint(const EncounterState& s, CombatantId who, std::size_t skip) {
    for (std::size_t k = 0; k < s.effects.size(); ++k) {
        if (k == skip) continue;
        const ActiveSpellEffect& o = s.effects[k];
        if (!o.no_condition && o.target == who && o.condition == Condition::Restrained) return true;
    }
    for (const auto& sc : s.sourced)
        if (sc.condition == Condition::Grappled && sc.target == who && sc.restrains) return true;
    return false;
}
void release_contained(EncounterState& s, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.effects.size();) {
        ActiveSpellEffect& e = s.effects[i];
        const Combatant* c = e.contain != 0 ? find(s, e.caster) : nullptr;
        if (e.contain != 0 && (!c || c->dead)) {
            // C-T T8: a swallow with exit_ft stays in the corpse. Restrained ends. Blinded and the contain stay.
            // Already in that state (container dead and no_condition): run once.
            if (e.contain == 2 && e.contain_exit_ft > 0) {
                if (e.no_condition) { ++i; continue; }
                const CombatantId who = e.target;
                Combatant* t = find_mut(s, who);
                if (!other_restraint(s, who, i) && t && t->has(Condition::Restrained)) {
                    remove_condition(*t, Condition::Restrained);
                    emit(ev, EventKind::ConditionRemoved, who, 0, int32_t(Condition::Restrained));
                }
                e.no_condition = true;
                ++i;
                continue;
            }
            const CombatantId who = e.target, box = e.caster;
            const bool swallowed = e.contain == 2;
            end_effect(s, i, ev);
            Combatant* t = find_mut(s, who);
            if (swallowed && t && !t->dead && !t->has(Condition::Prone) && !(t->condition_immunities & bit(Condition::Prone))) {
                add_condition(*t, Condition::Prone);   // SRD: it escapes, exiting prone (sim spends 5 ft / 15 ft of its movement)
                emit(ev, EventKind::ConditionAdded, who, 0, int32_t(Condition::Prone));
            }
            // E-C: engulf (contain == 1) is kind 2, so place_regurgitated gives each freed creature its own
            // tile. The corpse does not occupy, so the first free tile is the anchor and later ones take the
            // next free tiles. Kind 2 adds no prone; the prone above stays contain == 2. Swallow death stays kind 1.
            s.contain_exits.push_back({box, who, uint8_t(swallowed ? 1 : 2)});
        } else ++i;
    }
}

// 7.2w: fill the containment of the effect just pushed for `t` (and Swallow's blindness, owned only if it added it).
void set_contain(ActiveSpellEffect& e, const SpellDef& def, Combatant& t, std::vector<Event>& ev) {
    if (def.contain == 0) return;
    e.contain = def.contain; e.damage_when = 3; e.damage = def.contain_dice; e.damage_type = def.contain_damage_type;
    e.magical = def.magical;
    e.regurgitate_dc = def.regurgitate_dc; e.regurgitate_damage = def.regurgitate_damage;
    e.regurgitate_all = def.regurgitate_all; e.contain_exit_ft = def.contain_exit_ft;   // C-T T6 / T8
    if (def.contain == 2 && !t.has(Condition::Blinded) && !(t.condition_immunities & bit(Condition::Blinded))) {
        e.has_also = true; e.also = Condition::Blinded;
        add_condition(t, Condition::Blinded);
        emit(ev, EventKind::ConditionAdded, t.id, 0, int32_t(Condition::Blinded));
    }
}

// 7.2w: `t` can't receive this containing condition from `a`: too large, formless (Net), or `a` already holds a swallowed
// creature (SRD: one at a time).
bool contain_refused(const EncounterState& s, const Combatant& a, const Combatant& t, const SpellDef& def) {
    if (!plane_affect_refusal(a, t).empty()) return true;   // B19: a contain does not cross planes (no save)
    if (def.condition_max_size >= 0 && int(t.size) > int(def.condition_max_size)) return true;
    if (def.excludes_formless && t.formless) return true;
    // C-T T5: one at a time only when the rider is not capacity "unlimited". attack_effect stays one.
    if (def.contain == 2 && !def.contain_unlimited)
        for (const auto& e : s.effects) if (e.contain == 2 && e.caster == a.id) return true;
    // B7: Shambling Mound Engulf holds one creature. Any contain this user already has blocks another.
    if (def.contain_one)
        for (const auto& e : s.effects) if (e.contain != 0 && e.caster == a.id) return true;
    return false;
}

// 7.2w: at the end of each turn, a container that took regurgitate_damage or more from what it swallowed makes a Con save;
// on a failure it regurgitates the creature (prone, sim places it within 10 ft). Every container_damage resets.
void regurgitation(EncounterState& s, std::vector<Event>& ev) {
    std::vector<std::pair<CombatantId, CombatantId>> due;
    for (auto& e : s.effects) {
        if (e.contain == 2 && e.regurgitate_dc > 0 && e.container_damage >= e.regurgitate_damage) due.emplace_back(e.caster, e.target);
        e.container_damage = 0;
    }
    for (auto [box, who] : due) {
        Combatant* c = find_mut(s, box);
        if (!c || c->dead) continue;
        std::size_t i = s.effects.size();
        for (std::size_t k = 0; k < s.effects.size(); ++k)
            if (s.effects[k].contain == 2 && s.effects[k].caster == box && s.effects[k].target == who) i = k;
        if (i == s.effects.size()) continue;
        const int dc = s.effects[i].regurgitate_dc;
        auto r = save_roll(s, *c, Ability::Con, dc, RollMode::Normal, ev, nullptr, 0);
        emit(ev, EventKind::SavingThrowRolled, box, CombatantId(Ability::Con), r.roll.natural, r.roll.total, int32_t(r.success));
        if (r.success) continue;
        // C-T T6: all ends every swallow of this container, in effect order. Default ends only the due one.
        if (!s.effects[i].regurgitate_all) {
            end_effect(s, i, ev);
            Combatant* t = find_mut(s, who);
            if (t && !t->dead && !t->has(Condition::Prone) && !(t->condition_immunities & bit(Condition::Prone))) {
                add_condition(*t, Condition::Prone);
                emit(ev, EventKind::ConditionAdded, who, 0, int32_t(Condition::Prone));
            }
            s.contain_exits.push_back({box, who, 2});
            continue;
        }
        std::vector<CombatantId> freed;
        std::vector<std::size_t> idx;
        for (std::size_t k = 0; k < s.effects.size(); ++k)
            if (s.effects[k].contain == 2 && s.effects[k].caster == box) {
                idx.push_back(k);
                freed.push_back(s.effects[k].target);
            }
        for (auto it = idx.rbegin(); it != idx.rend(); ++it) end_effect(s, *it, ev);
        for (CombatantId w : freed) {
            Combatant* t = find_mut(s, w);
            if (t && !t->dead && !t->has(Condition::Prone) && !(t->condition_immunities & bit(Condition::Prone))) {
                add_condition(*t, Condition::Prone);
                emit(ev, EventKind::ConditionAdded, w, 0, int32_t(Condition::Prone));
            }
            s.contain_exits.push_back({box, w, 2});
        }
    }
}

uint32_t turn_stamp(const EncounterState& s);   // below
void check_end(EncounterState& s, std::vector<Event>& ev) {
    sweep_possession(s, ev);   // a body at 0 HP, or a dead possessor, ends the link before the win check
    if (!s.effects.empty()) release_contained(s, ev);
    for (auto& m : s.modifiers) {   // ward / mark follow-ups: when the marked creature is first seen at 0 hit points (move_mark)
        if (m.mark == 0) continue;
        const Combatant* mc = find(s, m.mark);
        const bool down = !mc || mc->dead || mc->hp <= 0;
        if (down && !m.mark_dropped) { m.mark_dropped = true; m.mark_dropped_stamp = turn_stamp(s); }
        else if (!down && m.mark_dropped) { m.mark_dropped = false; m.mark_dropped_stamp = 0; }
    }
    if (s.ended) return;
    auto o = s.hooks.end_condition ? s.hooks.end_condition(s) : default_end_condition(s);
    if (!o) return;
    s.ended = true;
    if (s.summons != 0) {   // R-G12 PR 2 (D15): every summon ends first, ascending id (a transformed summon just ends: no Reverted)
        std::vector<CombatantId> ids;
        for (const auto& c : s.combatants) if (c.summoner != 0 && !c.gone) ids.push_back(c.id);
        for (const auto& w : s.summon_weapons) ids.push_back(w.token_id);   // PR 3: weapon tokens in the same pass, by token id
        std::sort(ids.begin(), ids.end());
        // their own concentration ends first, before the contiguous teardown block (teardown_begin stays one block)
        for (CombatantId id : ids) if (const Combatant* c = find(s, id); c && c->concentration_spell != 0) end_concentration(s, id, ev);
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](CombatantId id) { const Combatant* c = find(s, id); return c && c->gone; }), ids.end());
        for (CombatantId id : ids) {
            if (Combatant* c = find_mut(s, id)) { end_summon(s, *c, 5, ev); continue; }
            for (std::size_t k = 0; k < s.summon_weapons.size(); ++k) {
                if (s.summon_weapons[k].token_id != id) continue;
                const ActiveSummonWeapon w = s.summon_weapons[k];
                s.summon_weapons.erase(s.summon_weapons.begin() + std::ptrdiff_t(k));
                emit(ev, EventKind::SummonEnded, w.owner, w.token_id, int32_t(w.spell_id), 5);
                break;
            }
        }
    }
    // R-G12 (D15, SUMMONS_TRANSFORMS.md §3.5): every transform ends with the encounter, ascending id, before EncounterEnded
    if (s.transforms != 0) {
        std::vector<CombatantId> ids;
        for (const auto& c : s.combatants) if (c.form != FormKind::None) ids.push_back(c.id);
        std::sort(ids.begin(), ids.end());
        for (CombatantId id : ids) form_reverted(*find_mut(s, id), 5, 0, ev);
    }
    emit(ev, EventKind::EncounterEnded, 0, 0, int32_t(o->reason));
    s.outcome = std::move(*o);
}

void stabilize(Combatant& t, std::vector<Event>& ev) {
    t.death = DeathSaves{0, 0, true};
    emit(ev, EventKind::Stabilized, t.id);
}

// Everything that follows damage: dropping to 0, massive damage, death-save failures.
void after_damage(EncounterState& s, Combatant& t, const DamageApplied& d, bool critical, std::vector<Event>& ev) {
    if (d.dropped_to_zero && (t.form == FormKind::Polymorph || t.form == FormKind::WildShape)) {
        // R-G12: the form drops to 0 HP and the creature reverts; excess damage carries over to its normal form, where the drop,
        // massive damage (against the normal form's hp_max, D12) and death saves apply as usual. No massive damage in the form.
        const int to_hp = int(d.dealt) - (int(t.temp_hp) - int(d.temp_hp_after));
        const int overflow = std::max(0, to_hp - int(t.hp));
        commit_damage(t, d);
        emit(ev, EventKind::DamageDealt, 0, t.id, int32_t(d.dealt) - overflow, 0);   // what the form (and temp HP) absorbed
        form_reverted(t, 2, overflow, ev);   // the carried DamageDealt below holds the overflow: the two sum to the hit
        if (overflow > 0) {
            const DamageApplied carried{int16_t(std::min(overflow, 32767)), t.temp_hp, t.hp, false, false, d.types_dealt};
            after_damage(s, t, reduce_applied(t, carried, 0), critical, ev);
        }
        return;
    }
    bool was_at_zero = t.hp <= 0;
    commit_damage(t, d);
    emit(ev, EventKind::DamageDealt, 0, t.id, d.dealt, d.hp_after);
    if (t.regeneration.amount > 0 && (d.types_dealt & t.regeneration.suppressed_by)) t.regen_suppressed = true;
    if (d.instant_death) { kill(t, ev); return; }
    if (d.dropped_to_zero && s.hooks.shape_zero_hp) {
        const bool was_formed = t.form != FormKind::None;
        const uint32_t old_src = t.form_source;
        if (s.hooks.shape_zero_hp(s, t)) {
            if (was_formed) emit(ev, EventKind::Reverted, t.id, 0, int32_t(old_src), 2, 0);
            emit(ev, EventKind::Transformed, t.id, 0, int32_t(t.form_source), int32_t(t.form_archetype - 1), int32_t(t.form));
            return;
        }
    }
    if (d.dropped_to_zero) {
        if (!t.uses_death_saves && t.regeneration.amount > 0) {   // regenerators die only at their next turn start
            t.regen_down = true;
            emit(ev, EventKind::CombatantDowned, t.id);
            return;
        }
        if (!t.uses_death_saves) { kill(t, ev); return; }
        emit(ev, EventKind::CombatantDowned, t.id);
        t.death = DeathSaves{};
        for (Condition k : {Condition::Unconscious, Condition::Prone}) {
            if (!t.has(k)) {
                add_condition(t, k);
                if (t.has(k)) emit(ev, EventKind::ConditionAdded, t.id, 0, int32_t(k));   // not if immune
            }
        }
        return;
    }
    if (was_at_zero && d.dealt > 0 && t.uses_death_saves) {
        t.death = death_save_failures_from_damage(t.death, critical);
        emit(ev, EventKind::DeathSaveRolled, t.id, 0, 0, t.death.successes, t.death.failures);
        if (t.death.failures >= 3) kill(t, ev);
    }
}

// B15 Death Glare: hit points become 0. Not a damage packet: no DamageDealt, no damage type, no resistance,
// no DropToZero trigger (Undead Fortitude is damage). Temporary hit points are cleared so the creature is in the
// existing downed state. A Polymorph / Wild Shape form reverts with no overflow (there is no damage to carry).
void drop_to_zero_hp(EncounterState& s, Combatant& t, std::vector<Event>& ev) {
    if (t.dead || t.hp <= 0) return;
    if (t.form == FormKind::Polymorph || t.form == FormKind::WildShape) {
        form_reverted(t, 2, 0, ev);
        return;
    }
    t.hp = 0;
    t.temp_hp = 0;
    if (!t.uses_death_saves && t.regeneration.amount > 0) {
        t.regen_down = true;
        emit(ev, EventKind::CombatantDowned, t.id);
    } else if (!t.uses_death_saves) {
        kill(t, ev);
    } else {
        emit(ev, EventKind::CombatantDowned, t.id);
        t.death = DeathSaves{};
        for (Condition k : {Condition::Unconscious, Condition::Prone}) {
            if (!t.has(k)) {
                add_condition(t, k);
                if (t.has(k)) emit(ev, EventKind::ConditionAdded, t.id, 0, int32_t(k));
            }
        }
    }
    if (t.dead || t.hp <= 0) end_concentration(s, t.id, ev);
}

// ---- Lasting spell effects and concentration ----

// 7.2zj: a Calm Emotions effect ending lets suppressed charmed / frightened resume when a holder is still live.
void resume_suppressed(EncounterState& s, const ActiveSpellEffect& calm, std::vector<Event>& ev) {
    if (calm.suppress_mask == 0) return;
    auto dec = [](uint8_t& n) { if (n > 0) --n; };
    for (auto& o : s.effects) {
        if (o.target != calm.target || o.no_condition) continue;
        if ((calm.suppress_mask & bit(o.condition)) == 0) continue;
        dec(o.suppress_count);
    }
    for (auto& sc : s.sourced) {
        if (sc.target != calm.target || (calm.suppress_mask & bit(sc.condition)) == 0) continue;
        dec(sc.suppress_count);
    }
    Combatant* t = find_mut(s, calm.target);
    if (!t) return;
    for (Condition k : {Condition::Charmed, Condition::Frightened}) {
        if ((calm.suppress_mask & bit(k)) == 0) continue;
        bool still = false;
        for (const auto& o : s.effects)
            if (o.target == calm.target && (o.suppress_mask & bit(k)) != 0) still = true;
        bool live = (calm.suppress_untracked & bit(k)) != 0 && !still;
        for (const auto& o : s.effects)
            if (o.target == calm.target && !o.no_condition && o.condition == k && o.suppress_count == 0) live = true;
        for (const auto& sc : s.sourced)
            if (sc.target == calm.target && sc.condition == k && sc.suppress_count == 0) live = true;
        if (live && !t->has(k)) {
            add_condition(*t, k);
            if (t->has(k)) emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(k));
        }
    }
}

// Removes effect `i`; its condition ends unless another effect still imposes it.
void end_effect(EncounterState& s, std::size_t i, std::vector<Event>& ev) {
    const ActiveSpellEffect e = s.effects[i];
    s.effects.erase(s.effects.begin() + std::ptrdiff_t(i));
    if (e.granted_fly != 0) revoke_fly(s, e.target, e.spell_id, ev);   // 7.2zj Fly: aloft creatures fall unless they still fly
    if (!e.no_condition && (e.condition == Condition::Charmed || e.condition == Condition::Frightened)) {
        const bool other = std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
            return o.target == e.target && o.caster == e.caster && !o.no_condition && o.condition == e.condition; });
        if (!other) {
            for (std::size_t k = 0; k < s.sourced.size();)
                if (s.sourced[k].target == e.target && s.sourced[k].source == e.caster && s.sourced[k].condition == e.condition)
                    s.sourced.erase(s.sourced.begin() + std::ptrdiff_t(k));
                else ++k;
        }
    }
    if (e.suppress_mask != 0) resume_suppressed(s, e, ev);
    Combatant* t = find_mut(s, e.target);
    if (!t) return;
    if (e.max_hp_bonus > 0) {   // 7.2zd Aid: the maximum drops back; current hit points clamp to it
        t->hp_max = int16_t(std::max(1, int(t->hp_max) - int(e.max_hp_bonus)));
        if (t->hp > t->hp_max) t->hp = t->hp_max;
    }
    // EC spider follow-up (flagged): an effect's `also` condition holds the condition too, and ends with its effect.
    // B14: an innate-invisibility trait holds Invisible. The spell effect still ends; the bit does not.
    auto held = [&](Condition k) {
        if (k == Condition::Invisible && t->innate_invisible) return true;
        return std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
            return o.target == e.target && ((!o.no_condition && o.condition == k) || (o.has_also && o.also == k)); }) ||
               // Lich ruling (Stench expiry is per source): a sourced instance (R-G8) of the same condition from ANOTHER
               // source still holds it (a spell's Charmed / Frightened sourced entry from its own caster is this instance)
               std::any_of(s.sourced.begin(), s.sourced.end(), [&](const SourcedCondition& o) {
            return o.target == e.target && o.condition == k && o.source != e.caster; });
    };
    if (e.has_also && !held(e.also) && t->has(e.also)) {
        remove_condition(*t, e.also);
        emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(e.also));
    }
    bool still = held(e.condition);
    if (e.control == uint8_t(ControlKind::Laughter)) still = true;   // 7.2v: it fell prone; it stays prone (stands up as usual)
    if (!e.no_condition && !still && t->has(e.condition)) {
        remove_condition(*t, e.condition);
        emit(ev, EventKind::SpellEffectEnded, t->id, 0, int32_t(e.spell_id), int32_t(e.condition));
        emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(e.condition));
    } else {
        emit(ev, EventKind::SpellEffectEnded, t->id, 0, int32_t(e.spell_id), -1);
    }
    // B15: a success is recorded at the save. Ending the effect (repeat success or the minute) grants the same
    // per-source aura immunity. A dead creature is not recorded.
    if (e.immunity_on_end_hours > 0 && !t->dead)
        s.aura_immunities.push_back(AuraImmunity{e.target, e.caster, e.spell_id,
                                                 uint32_t(s.round) + uint32_t(e.immunity_on_end_hours) * 600u});
    // B16 Charm: ending the effect (a repeat save, the day, or a new charm) grants the same action immunity as a success.
    if (e.action_immunity_on_end_hours > 0 && !t->dead)
        s.action_immunities.push_back(ActionImmunity{e.target, e.action_immunity_on_end_scope == 1 ? e.caster : CombatantId(0),
                                                     e.spell_id, uint32_t(s.round) + uint32_t(e.action_immunity_on_end_hours) * 600u});
}

// ---- R-G11 zones: lifetime (triggers are further down, after damage_creature) ----
uint32_t turn_stamp(const EncounterState& s) { return (uint32_t(s.round) << 16) | s.turn_index; }

// R-G12 PR 2: the ids the next `n` summons take: from the counter (seeded by sim), never at or below an existing id.
std::vector<CombatantId> next_summon_ids(const EncounterState& s, std::size_t n) {
    CombatantId top = 0;
    for (const auto& c : s.combatants) top = std::max(top, c.id);
    const CombatantId base = std::max<CombatantId>(s.next_summon_id, top + 1);
    std::vector<CombatantId> ids;
    for (std::size_t k = 0; k < n; ++k) ids.push_back(CombatantId(base + k));
    return ids;
}

// R-G12 PR 2: a turn entry inserted at `pos` moves every later turn of this round one index on: every stored cast_stamp
// (round << 16 | turn_index) of this round at or after `pos` follows its turn, so it still names the same turn.
void shift_turn_stamps(EncounterState& s, std::size_t pos) {
    auto fix = [&](uint32_t& st) {
        if ((st >> 16) == s.round && (st & 0xFFFFu) >= pos) ++st;
    };
    for (auto& e : s.effects) fix(e.cast_stamp);
    for (auto& z : s.zones) { fix(z.cast_stamp); for (auto& f : z.fired) fix(f.stamp); }
    for (auto& c : s.combatants) fix(c.trigger_turn_stamp);
}

// Does summon `c` need a command to act this turn (else it only Dodges, D4)?
bool awaits_command(const Combatant& c) {
    return c.summoner != 0 && c.commanded != 1 &&
           (c.summon_control == uint8_t(SummonControl::Verbal) || c.summon_control == uint8_t(SummonControl::BonusAction));
}

ActiveZone* find_zone_mut(EncounterState& s, uint32_t id) {
    for (auto& z : s.zones) if (z.zone_id == id) return &z;
    return nullptr;
}

// A live zone of `owner`'s spell (keeps its concentration alive like a remaining effect).
bool zone_alive(const EncounterState& s, CombatantId owner, uint32_t spell) {
    return std::any_of(s.zones.begin(), s.zones.end(), [&](const ActiveZone& z) { return z.owner == owner && z.spell_id == spell; });
}

// 7.2zj: a concentration spell with no effects, modifiers, or zones left ends (one target of an upcast charm ends alone).
bool concentration_still_held(const EncounterState& s, CombatantId caster, uint32_t spell) {
    if (zone_alive(s, caster, spell)) return true;
    for (const auto& e : s.effects) if (e.spell_id == spell && e.caster == caster) return true;
    for (const auto& m : s.modifiers) if (m.spec.source == spell && m.caster == caster) return true;
    return false;
}
void end_concentration_if_empty(EncounterState& s, CombatantId caster, uint32_t spell, std::vector<Event>& ev) {
    const Combatant* c = find(s, caster);
    if (!c || c->concentration_spell != spell || concentration_still_held(s, caster, spell)) return;
    end_concentration(s, caster, ev);
}

// Ends the "while in the zone" effects of zone `zone_id` (on `who` only, or on everyone when 0), in application order.
void end_zone_effects(EncounterState& s, uint32_t zone_id, CombatantId who, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.effects.size();) {
        const ActiveSpellEffect& e = s.effects[i];
        if (e.zone_id == zone_id && (who == 0 || e.target == who)) end_effect(s, i, ev); else ++i;
    }
}

// Shapechange B7: each failed Moonbeam is one zone id, kept sorted. Leaving that zone, or the zone ending, drops
// only that id. The creature stays locked while any remaining zone still holds it.
void add_form_lock(Combatant& c, uint32_t zone_id) {
    const auto it = std::lower_bound(c.form_lock_zones.begin(), c.form_lock_zones.end(), zone_id);
    if (it == c.form_lock_zones.end() || *it != zone_id) c.form_lock_zones.insert(it, zone_id);
}
void drop_form_lock(Combatant& c, uint32_t zone_id) {
    const auto it = std::lower_bound(c.form_lock_zones.begin(), c.form_lock_zones.end(), zone_id);
    if (it != c.form_lock_zones.end() && *it == zone_id) c.form_lock_zones.erase(it);
}
void clear_form_lock(EncounterState& s, CombatantId who, uint32_t zone_id) {
    if (Combatant* c = find_mut(s, who)) drop_form_lock(*c, zone_id);
}
void clear_form_lock_zone(EncounterState& s, uint32_t zone_id) {
    for (auto& c : s.combatants) drop_form_lock(c, zone_id);
}
bool held_in_form_lock(const EncounterState& s, const Combatant& a) {
    for (const uint32_t zone_id : a.form_lock_zones) {
        if (!find_zone(s, zone_id)) continue;
        if (!s.hooks.zone_contains || s.hooks.zone_contains(s, zone_id, a.id, false)) return true;
    }
    return false;
}

// Removes zone `i`: ZoneEnded{owner, a = zone id, b = reason}, then its "while in the zone" effects end.
void end_zone(EncounterState& s, std::size_t i, int32_t reason, std::vector<Event>& ev);
void disperse_zone_impl(EncounterState& s, uint32_t zone_id, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.zones.size(); ++i) {
        if (s.zones[i].zone_id != zone_id) continue;
        const CombatantId owner = s.zones[i].owner;
        const uint32_t spell = s.zones[i].spell_id;
        const bool conc = s.zones[i].concentration;
        end_zone(s, i, 3, ev);
        if (conc) {
            bool left = false;
            for (const auto& z : s.zones) if (z.owner == owner && z.spell_id == spell) left = true;
            for (const auto& e : s.effects) if (e.caster == owner && e.spell_id == spell) left = true;
            if (!left) end_concentration(s, owner, ev);
        }
        return;
    }
}

void end_zone(EncounterState& s, std::size_t i, int32_t reason, std::vector<Event>& ev) {
    const ActiveZone z = s.zones[i];
    s.zones.erase(s.zones.begin() + std::ptrdiff_t(i));
    emit(ev, EventKind::ZoneEnded, z.owner, 0, int32_t(z.zone_id), reason);
    end_zone_effects(s, z.zone_id, 0, ev);
    clear_form_lock_zone(s, z.zone_id);   // B7: the light is gone, so the form lock is gone
}

// Ends `c`'s concentration and every effect that depends on it.
void end_concentration(EncounterState& s, CombatantId caster, std::vector<Event>& ev) {
    Combatant* c = find_mut(s, caster);
    if (!c || c->concentration_spell == 0) return;
    const uint32_t sp = c->concentration_spell;
    c->concentration_spell = 0;
    emit(ev, EventKind::ConcentrationEnded, caster, 0, int32_t(sp));
    for (auto& t : s.combatants)   // R-G12: Polymorph ends with its caster's concentration (Reverted b = 1)
        if (t.form == FormKind::Polymorph && t.form_caster == caster && t.form_source == sp) form_reverted(t, 1, 0, ev);
    // TODO(R-G12 D5): Conjure Elemental's elemental turns hostile (its own turn, not controlled) instead of ending; later PR.
    for (auto& t : s.combatants)   // R-G12 PR 2 (D10): concentration summons end with it (SummonEnded b = 1), ascending order
        if (t.summoner == caster && t.summon_source == sp && t.summon_concentration && !t.gone) end_summon(s, t, 1, ev);
    drop_concentration_modifiers(s, caster, sp, ev);
    for (std::size_t i = 0; i < s.zones.size();) {   // R-G11: its zones end first (ZoneEnded reason 1)
        if (s.zones[i].owner == caster && s.zones[i].concentration && s.zones[i].spell_id == sp) end_zone(s, i, 1, ev);
        else ++i;
    }
    for (std::size_t i = 0; i < s.effects.size();) {
        const auto& e = s.effects[i];
        if (e.caster == caster && e.concentration && e.spell_id == sp) end_effect(s, i, ev);
        else ++i;
    }
    for (std::size_t i = 0; i < s.summon_weapons.size();) {   // 7.2zh Flame Blade: a held blade ends with concentration
        const ActiveSummonWeapon w = s.summon_weapons[i];
        if (w.owner == caster && w.concentration && w.spell_id == sp) {
            s.summon_weapons.erase(s.summon_weapons.begin() + std::ptrdiff_t(i));
            emit(ev, EventKind::SummonEnded, w.owner, w.token_id, int32_t(w.spell_id), 1);
        } else ++i;
    }
}

// 7.2zc Invisibility (SpellEffect::ends_on): `who` made an attack (kEndsOnAttack) or cast a spell (kEndsOnCast): its effects
// with that bit end (only those of the (spell, caster) pairs in `only`, when given: a cast keeps the effects it made itself).
// A caster's concentration on such a spell ends too once nothing of the spell is left (effects, modifiers, zones).
void end_on_own_action(EncounterState& s, CombatantId who, uint8_t bitv, std::vector<Event>& ev,
                       const std::vector<std::pair<uint32_t, CombatantId>>* only = nullptr) {
    std::vector<std::pair<uint32_t, CombatantId>> ended;
    for (std::size_t i = 0; i < s.effects.size();) {
        const ActiveSpellEffect& e = s.effects[i];
        const std::pair<uint32_t, CombatantId> key{e.spell_id, e.caster};
        if (e.target == who && (e.ends_on & bitv) != 0 && (!only || std::find(only->begin(), only->end(), key) != only->end())) {
            ended.push_back(key);
            end_effect(s, i, ev);
        } else ++i;
    }
    for (const auto& k : ended) {
        Combatant* c = find_mut(s, k.second);
        if (!c || c->concentration_spell != k.first) continue;
        end_concentration_if_empty(s, k.second, k.first, ev);
    }
}

// The (spell, caster) pairs of `who`'s effects with ends_on bit `bitv` in force now (a cast ends only these, 7.2zc).
std::vector<std::pair<uint32_t, CombatantId>> ends_on_keys(const EncounterState& s, CombatantId who, uint8_t bitv) {
    std::vector<std::pair<uint32_t, CombatantId>> out;
    for (const auto& e : s.effects) if (e.target == who && (e.ends_on & bitv) != 0) out.push_back({e.spell_id, e.caster});
    return out;
}

// Petrifying Gaze: the effect's condition becomes its escalate_to condition for good (no more saves, no timer). Same
// events as any condition change: ConditionRemoved for the old one (unless something else still imposes it), ConditionAdded.
void escalate_effect(EncounterState& s, std::size_t i, std::vector<Event>& ev) {
    ActiveSpellEffect& e = s.effects[i];
    Combatant* t = find_mut(s, e.target);
    const Condition old = e.condition, next = e.escalate_to;
    e.condition = next; e.escalates = false; e.repeat_save = RepeatSave::None; e.timed = Timed{};
    if (!t) return;
    const bool still = std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
        return o.target == t->id && !o.no_condition && o.condition == old; });
    if (!still && t->has(old)) {
        remove_condition(*t, old);
        emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(old));
    }
    if (!(t->condition_immunities & bit(next)) && !t->has(next)) {
        add_condition(*t, next);
        emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(next));
    }
}

// Repeat saves with this timing for effects on `c` (Hold Person: end of turn). A success ends that
// effect; the caster's concentration ends once none of its effects from that spell remain.
void repeat_saves(EncounterState& s, CombatantId cid, RepeatSave timing, std::vector<Event>& ev) {
    std::vector<ActiveSpellEffect> due;
    const Combatant* who = find(s, cid);
    auto due_now = [&](const ActiveSpellEffect& e) {
        if (e.repeat_save == timing) return true;
        if (timing == RepeatSave::EndOfTurn && e.repeat_save == RepeatSave::EndOfTurnOrDamageAdv) return true;
        if (timing == RepeatSave::OnDamage && e.repeat_save == RepeatSave::EndOfTurnOrDamageAdv) return true;
        if (timing == RepeatSave::EndOfTurn && e.repeat_save == RepeatSave::EndOfTurnUnseen) {   // Fear: no line of sight
            const Combatant* caster = find(s, e.caster);
            if (!who || !caster) return false;
            if (s.hooks.sight_facts) return !sight(s, who->id, caster->id).can_see;   // 7.2x; else the older can_see hook
            return s.hooks.can_see && !s.hooks.can_see(s, *who, *caster);
        }
        return false;
    };
    for (const auto& e : s.effects) if (e.target == cid && due_now(e)) due.push_back(e);
    std::vector<std::pair<uint32_t, CombatantId>> done;   // one save per (spell, caster) even if it left several effects
    for (const auto& e : due) {
        Combatant* c = find_mut(s, cid);
        if (!c || c->dead) return;
        if (std::find(done.begin(), done.end(), std::make_pair(e.spell_id, e.caster)) != done.end()) continue;
        done.emplace_back(e.spell_id, e.caster);
        auto it = std::find_if(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
            return o.spell_id == e.spell_id && o.caster == e.caster && o.target == e.target; });
        if (it == s.effects.end()) continue;
        const SaveSource ssrc{it->repeat_save_magical, 0, 0};   // B17: a visage repeat follows the action; every other effect stays magical
        RollMode rm = timing == RepeatSave::OnDamage && e.repeat_save == RepeatSave::EndOfTurnOrDamageAdv
                          ? RollMode::Advantage : RollMode::Normal;   // Hideous Laughter: advantage when damage triggers it
        if (e.repeat_los_disadvantage && timing == RepeatSave::EndOfTurn) {   // B15: disadvantage while the source is in line of sight
            bool los = true;   // no sight hook: within line of sight (Fear's no-hook = seen)
            const Combatant* caster = find(s, e.caster);
            if (s.hooks.sight_facts && caster) {
                const EncounterState* b = g_sight_base ? g_sight_base : &s;
                const Combatant* vv = find(*b, cid);
                const Combatant* cc = find(*b, caster->id);
                if (vv && cc) los = s.hooks.sight_facts(*b, *vv, *cc).line_of_sight;
            }
            if (los) rm = rm == RollMode::Advantage ? RollMode::Normal : RollMode::Disadvantage;
        }
        auto r = save_roll(s, *c, e.save_ability, e.dc, rm, ev, &ssrc);   // an ongoing spell effect
        emit(ev, EventKind::SavingThrowRolled, cid, CombatantId(e.save_ability), r.roll.natural, r.roll.total, int32_t(r.success));
        if (!r.success) {
            if (it->escalates) escalate_effect(s, std::size_t(it - s.effects.begin()), ev);   // Petrifying Gaze: second failure
            continue;
        }
        end_effect(s, std::size_t(it - s.effects.begin()), ev);
        for (;;) {   // a multi-effect spell ends all its effects on this target together
            auto more = std::find_if(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                return o.spell_id == e.spell_id && o.caster == e.caster && o.target == e.target; });
            if (more == s.effects.end()) break;
            end_effect(s, std::size_t(more - s.effects.begin()), ev);
        }
        bool remaining = std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
            return o.caster == e.caster && o.spell_id == e.spell_id; }) || zone_alive(s, e.caster, e.spell_id);
        Combatant* caster = find_mut(s, e.caster);
        if (!remaining && caster && caster->concentration_spell == e.spell_id) end_concentration(s, e.caster, ev);
    }
}

// Slow-style modifier repeat saves at the end of `cid`'s turn: one save per (source, caster); a success removes every
// modifier of that source and caster on it (ModifierExpired reason 6), then ends the caster's concentration on the source
// once nothing of it remains. SavingThrowRolled as for repeat_saves.
void repeat_modifier_saves(EncounterState& s, CombatantId cid, std::vector<Event>& ev) {
    std::vector<ActiveModifier> due;
    for (const auto& m : s.modifiers) if (m.target == cid && m.spec.repeat_save == 1) due.push_back(m);
    std::vector<std::pair<uint32_t, CombatantId>> done;
    for (const auto& m : due) {
        Combatant* c = find_mut(s, cid);
        if (!c || c->dead) return;
        const uint32_t src = m.spec.source ? m.spec.source : m.spec.id;
        if (std::find(done.begin(), done.end(), std::make_pair(src, m.caster)) != done.end()) continue;
        done.emplace_back(src, m.caster);
        // A spell source (Slow) stays magical, and a missing book entry does too, so those bytes do not move.
        // A non-spell source (Slowing Breath, Weakening Breath) uses that def's magical flag. Breaths are not magical.
        bool magical = true;
        if (const SpellDef* origin = spell_def(s, src)) {
            if (!origin->is_spell) magical = origin->magical;
        }
        const SaveSource ssrc{magical, 0, 0};
        auto r = save_roll(s, *c, m.spec.repeat_ability, m.spec.repeat_dc, RollMode::Normal, ev, &ssrc);
        emit(ev, EventKind::SavingThrowRolled, cid, CombatantId(m.spec.repeat_ability), r.roll.natural, r.roll.total, int32_t(r.success));
        if (!r.success) continue;
        for (std::size_t k = 0; k < s.modifiers.size();) {
            const auto& o = s.modifiers[k];
            if (o.target == cid && o.caster == m.caster && (o.spec.source ? o.spec.source : o.spec.id) == src) remove_modifier(s, k, 6, ev);
            else ++k;
        }
        const bool remaining = std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& o) {
            return o.caster == m.caster && o.spec.source == src; });
        Combatant* caster = find_mut(s, m.caster);
        if (!remaining && caster && caster->concentration_spell == src) end_concentration(s, m.caster, ev);
    }
}

// Timed effects that ran out: end them (and any sibling effects of the same spell on the same target, like a
// repeat-save success), then end the caster's concentration once nothing of that spell remains. Events are the
// existing SpellEffectEnded (+ ConditionRemoved when the condition goes away).
using GoneEffect = std::pair<uint32_t, std::pair<CombatantId, CombatantId>>;   // (spell, (caster, target))
void expire_effects(EncounterState& s, const std::vector<GoneEffect>& gone, std::vector<Event>& ev) {
    for (const auto& g : gone) {
        for (;;) {
            auto it = std::find_if(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                return o.spell_id == g.first && o.caster == g.second.first && o.target == g.second.second; });
            if (it == s.effects.end()) break;
            end_effect(s, std::size_t(it - s.effects.begin()), ev);
        }
        bool remaining = std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
            return o.caster == g.second.first && o.spell_id == g.first; }) || zone_alive(s, g.second.first, g.first);
        Combatant* caster = find_mut(s, g.second.first);
        if (!remaining && caster && caster->concentration_spell == g.first) end_concentration(s, g.second.first, ev);
    }
}

// New round: Rounds timers tick (all effects, in application order).
struct TrigSrc;
struct Ctx;
void damage_creature(EncounterState& s, Combatant& t, const DamageApplied& d, bool critical, std::vector<Event>& ev,
                     const TrigSrc* src, Ctx* ctx);
// R-G15: delayed damage (Acid Arrow) lands as its timer runs out, before the effect ends.
void deal_effect_damage(EncounterState& s, const ActiveSpellEffect& e, std::vector<Event>& ev) {
    Combatant* t = find_mut(s, e.target);
    if (!t || t->dead) return;
    if (const Combatant* src = find(s, e.caster); src && !plane_affect_refusal(*src, *t).empty()) return;   // B19: no roll
    const int dmg = std::max(0, roll_dice(s.rng, e.damage));
    // Phase 3 Bestow Curse option 4 (§89): the extra 1d8 applies once per attack roll that hits (each Scorching Ray
    // beam counts). For spells without attack rolls, it applies once per cast per target on the first damage instance
    // while the target is cursed; Heat Metal's sustain damage and zone re-triggers get it on each instance (§89). A
    // SpellAttack's delayed tick (Acid Arrow) gets the extra
    // only when the curse landed after the hit, so the hit itself carried none. If the curse holder already precedes
    // this delayed rider, the hit carried the extra and this tick gets none (curser 0).
    const SpellDef* sd = spell_def(s, e.spell_id);
    const bool spell_attack_later = sd && sd->kind == SpellEffectKind::SpellAttack;
    const CombatantId curser = spell_attack_later && curse_row(s, e.target, e.caster, 4) && curse_holder_before_effect(s, e)
                                   ? CombatantId(0)
                                   : e.caster;
    if (dmg > 0)
        damage_creature(s, *t, curse_packet(s, curser, *t, dmg, e.damage_type, e.magical ? uint8_t(kAttackMagical) : uint8_t(0)), false, ev, nullptr, nullptr);
    else
        damage_creature(s, *t, zone_apply_damage(s, *t, int16_t(dmg), e.damage_type, e.magical ? uint8_t(kAttackMagical) : uint8_t(0)), false, ev, nullptr, nullptr);
}

// EC loader durations (flagged rules5e edit): a condition effect's timer. EndOfCasterNextTurn counts the caster's turns
// (make_timed's acting flag is then "the caster is acting", as for modifiers); every other kind counts the target's.
Timed effect_timed(const EncounterState& s, const SpellDef& def, CombatantId caster, CombatantId target) {
    const Expiry k = Expiry(def.expiry);
    // turn_body: a body-cast or body-targeted "end of next turn" effect counts the ghost's slot,
    // when the body is the one acting, as that creature's turn (D1). Slot-timing readers stay on current_actor.
    return make_timed(k, def.duration_rounds, turn_body(s) == (k == Expiry::EndOfCasterNextTurn ? caster : target));
}

void tick_effects_round_start(EncounterState& s, std::vector<Event>& ev) {
    std::vector<GoneEffect> gone;
    std::vector<ActiveSpellEffect> due;
    for (auto& e : s.effects)
        if (tick_round_start(e.timed)) { gone.push_back({e.spell_id, {e.caster, e.target}}); if (e.damage_when == 1) due.push_back(e); }
    for (const auto& e : due) deal_effect_damage(s, e, ev);
    expire_effects(s, gone, ev);
    tick_modifiers_round_start(s, ev);
    for (std::size_t i = 0; i < s.zones.size();) {   // R-G11 PR 2: a feature aura ends with its dead owner (ZoneEnded reason 2)
        const Combatant* o = s.zones[i].feature ? find(s, s.zones[i].owner) : nullptr;
        if (s.zones[i].feature && (!o || o->dead)) end_zone(s, i, 2, ev); else ++i;
    }
    if (!s.zones.empty()) {   // R-G11: zone timers (ZoneEnded reason 0); the spell ends with its last zone
        std::vector<uint32_t> out;
        for (auto& z : s.zones) if (tick_round_start(z.timed)) out.push_back(z.zone_id);
        for (uint32_t id : out) {
            for (std::size_t i = 0; i < s.zones.size(); ++i) {
                if (s.zones[i].zone_id != id) continue;
                const CombatantId owner = s.zones[i].owner; const uint32_t sp = s.zones[i].spell_id;
                end_zone(s, i, 0, ev);
                const Combatant* c = find(s, owner);
                const bool left = zone_alive(s, owner, sp) || std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                    return o.caster == owner && o.spell_id == sp; });
                if (!left && c && c->concentration_spell == sp) end_concentration(s, owner, ev);
                break;
            }
        }
    }
}

// End of `cid`'s turn: EndOfTargetNextTurn timers on `cid` tick.
void tick_effects_turn_end(EncounterState& s, CombatantId cid, std::vector<Event>& ev) {
    std::vector<GoneEffect> gone;
    std::vector<ActiveSpellEffect> due;
    for (auto& e : s.effects)
        if (e.target == cid && e.timed.kind != Expiry::EndOfCasterNextTurn && tick_target_turn_end(e.timed)) {
            gone.push_back({e.spell_id, {e.caster, e.target}});
            if (e.damage_when == 1) due.push_back(e);
        }
    // Guard (Rules review #212): EndOfCasterNextTurn is handled only by the caster loop below, so a self-targeted effect
    // (caster == target == cid) is decremented and pushed to `gone` once per turn end.
    for (auto& e : s.effects)   // EC loader durations (flagged): EndOfCasterNextTurn effects `cid` applied tick at its turn end
        if (e.caster == cid && e.timed.kind == Expiry::EndOfCasterNextTurn && e.timed.rounds_left > 0 && --e.timed.rounds_left == 0) {
            gone.push_back({e.spell_id, {e.caster, e.target}});
            if (e.damage_when == 1) due.push_back(e);
        }
    for (const auto& e : due) deal_effect_damage(s, e, ev);
    expire_effects(s, gone, ev);
    // 7.2zj Ice Storm: a zone timed until the end of the caster's next turn. Existing zones use Expiry::Rounds
    // and tick only at round start, so this does not move them. The zone is not concentration.
    if (!s.zones.empty()) {
        std::vector<uint32_t> out;
        for (auto& z : s.zones)
            if (z.owner == cid && z.timed.kind == Expiry::EndOfCasterNextTurn && z.timed.rounds_left > 0 && --z.timed.rounds_left == 0)
                out.push_back(z.zone_id);
        for (uint32_t id : out) {
            for (std::size_t i = 0; i < s.zones.size(); ++i) {
                if (s.zones[i].zone_id != id) continue;
                end_zone(s, i, 0, ev);
                break;
            }
        }
    }
    tick_modifiers_turn_end(s, cid, ev);
    if (!s.modifiers.empty()) tick_caster_turn_end(s, cid, ev);
}

// SRD: concentration ends when the caster is incapacitated or dies.
void sweep_concentration(EncounterState& s, std::vector<Event>& ev) {
    if (s.transforms != 0 && !s.ended) {
        for (auto& c : s.combatants)   // R-G12: Wild Shape also ends when the druid falls unconscious (Reverted b = 2)
            if (c.form == FormKind::WildShape && c.has(Condition::Unconscious)) form_reverted(c, 2, 0, ev);
        for (const auto& c : s.combatants) {   // a Polymorph whose target reverted (0 HP, death) ends: the caster's concentration
            if (c.concentration_spell == 0 || !s.hooks.spells) continue;
            const SpellDef* d = s.hooks.spells->find(c.concentration_spell);
            if (!d || d->kind != SpellEffectKind::Polymorph) continue;
            const bool live = std::any_of(s.combatants.begin(), s.combatants.end(), [&](const Combatant& t) {
                return t.form == FormKind::Polymorph && t.form_caster == c.id && t.form_source == c.concentration_spell; });
            if (!live) end_concentration(s, c.id, ev);
        }
    }
    for (std::size_t i = 0; i < s.combatants.size(); ++i) {
        const Combatant& c = s.combatants[i];
        if (c.concentration_spell != 0 && (c.dead || c.hp <= 0 || is_incapacitated(c)))
            end_concentration(s, c.id, ev);
    }
}

// ---- Triggers (rows 9a/9b), defined before do_attack ----
struct TrigSrc {                 // who dealt the damage, and how (attack facts for weapon predicates)
    Combatant* who = nullptr;
    const Attack* atk = nullptr; // null for spell/save damage
    bool is_spell = false;
    RollMode mode = RollMode::Normal;
    bool ally = false;
};
struct TrigCtx {                 // facts a predicate can read
    const Attack* atk = nullptr;
    bool is_spell = false;
    RollMode mode = RollMode::Normal;
    bool ally = false;
    bool crit = false;
    uint32_t types = 0;          // damage types of the event (bitmask)
    int dmg = 0;                 // damage taken / dealt (Save predicate dc_from_damage)
    CombatantId mod_caster = 0;  // 7.2u: the caster of the modifier whose `when` is evaluated (SubjectIsCaster)
    uint32_t bonus_attack = 0;   // 7.2zb: BonusAttack::id of the compiled bonus attack making this hit (AttackFromFeature)
    uint16_t charge_ft = 0;      // C-CHG: Ctx::charge_ft for the request's own target, else 0 (ChargedStraight)
};
struct Ctx;
struct TrigOut { bool set_hp = false; int16_t hp = 0; };
bool run_event_triggers(EncounterState& s, Combatant& owner, Combatant& subject, TriggerOn on, const TrigCtx& x,
                        std::vector<Event>& ev, TrigOut* out = nullptr, Ctx* ctx = nullptr);

struct Ctx;
void damage_creature(EncounterState& s, Combatant& t, const DamageApplied& d, bool critical, std::vector<Event>& ev,
                     const TrigSrc* src = nullptr, Ctx* ctx = nullptr);
void land_fall(EncounterState& s, CombatantId id, int fell_ft, std::vector<Event>& ev, bool record);   // altitude PR4

const SpellDef* spell_def(const EncounterState& s, uint32_t id) {
    return s.hooks.spells ? s.hooks.spells->find(id) : nullptr;
}

// ---- R-G11 rules PR 2: passive zone queries (Silence, D7 auras). All answer false / 0 at once without zones. ----
// A needs_conscious_owner zone does nothing while its owner is dead, at 0 HP or unconscious.
bool zone_suppressed(const EncounterState& s, const ActiveZone& z, const SpellDef& def) {
    if (z.feature) {   // batch 3 (ghast Stench): a feature aura does nothing once its owner is dead (before the round-start removal)
        const Combatant* o = find(s, z.owner);
        if (!o || o->dead) return true;
    }
    if (!def.zone.needs_conscious_owner) return false;
    const Combatant* o = find(s, z.owner);
    return !o || o->dead || o->hp <= 0 || o->has(Condition::Unconscious);
}
// Is `c` covered by the passive part of aura `z`: the owner of a creature aura (always inside it) or a creature in the zone;
// the owner's team only when aura_allies_only.
bool in_aura(const EncounterState& s, const ActiveZone& z, const SpellDef& def, const Combatant& c) {
    if (c.dead || zone_suppressed(s, z, def)) return false;
    if (const Combatant* o = find(s, z.owner); o && !plane_affect_refusal(*o, c).empty()) return false;   // B19
    if (def.zone.aura_allies_only) {
        const Combatant* o = find(s, z.owner);
        if (!o || side_of(s, *o) != side_of(s, c)) return false;
    }
    if (def.zone.anchor == ZoneAnchor::Creature && c.id == z.owner) return true;
    return s.hooks.zone_contains && s.hooks.zone_contains(s, z.zone_id, c.id, false);
}
// D7: flat save bonus from auras (aura_modifier, stat Save). The same spell's auras don't stack: the highest counts.
int aura_save_bonus(const EncounterState& s, const Combatant& t, Ability ab) {
    std::vector<std::pair<uint32_t, int>> best;   // (spell, bonus)
    for (const auto& z : s.zones) {
        const SpellDef* d = spell_def(s, z.spell_id);
        if (!d || d->zone.aura_modifier.id == 0 || !mod_in_scope(d->zone.aura_modifier, ModStat::Save, int(ab)) || !in_aura(s, z, *d, t))
            continue;
        int bonus = d->zone.aura_modifier.bonus;
        if (d->zone.has_aura_bonus_ability) {
            const Combatant* o = find(s, z.owner);
            bonus = std::max(1, o ? modifier(o->abilities, d->zone.aura_bonus_ability) : 1);
        }
        auto it = std::find_if(best.begin(), best.end(), [&](const std::pair<uint32_t, int>& p) { return p.first == z.spell_id; });
        if (it == best.end()) best.emplace_back(z.spell_id, bonus);
        else it->second = std::max(it->second, bonus);
    }
    int sum = 0;
    for (const auto& p : best) sum += p.second;
    return sum;
}
// D7: can `t` not be given `c` because of an aura (aura_immunity)?
bool aura_immune(const EncounterState& s, const Combatant& t, Condition c) {
    for (const auto& z : s.zones) {
        const SpellDef* d = spell_def(s, z.spell_id);
        if (d && (d->zone.aura_immunity & bit(c)) && in_aura(s, z, *d, t)) return true;
    }
    return false;
}
// Condition immunity: the creature's own, or an aura's.
bool immune_to(const EncounterState& s, const Combatant& t, Condition c) {
    if ((t.condition_immunities & bit(c)) != 0 || (!s.zones.empty() && aura_immune(s, t, c))) return true;
    for (const auto& e : s.effects)   // 7.2zg Heroism: immune from any source while the spell lasts (immune_from_types = all)
        if (e.target == t.id && e.immune_from_types == kImmuneFromAnySource && (e.immune_conditions & bit(c)) != 0) return true;
    if (c == Condition::Invisible)   // 7.2zh Branding Smite: a revealed brand cannot become invisible
        for (const auto& e : s.effects)
            if (e.target == t.id && e.smite_brand && e.smite_reveal) return true;
    return false;
}
// 7.2zd Protection from Evil and Good: `t` can't get `c` from `source` while a ConditionImmunityFrom effect of the source's
// creature type lasts on it (unknown source: not immune).
bool immune_from(const EncounterState& s, const Combatant& t, Condition c, CombatantId source) {
    for (const auto& e : s.effects) {
        if (e.target != t.id || (e.immune_conditions & bit(c)) == 0) continue;
        for (const auto& x : s.combatants)
            if (x.id == source && (e.immune_from_types & bit(x.creature_type)) != 0) return true;
    }
    return false;
}
// Damage as apply_damage, plus Silence's thunder immunity for a creature completely inside a Silence zone.
DamageApplied zone_apply_damage(const EncounterState& s, const Combatant& t, int16_t amount, DamageType type, uint8_t qualifiers) {
    if (type == DamageType::Thunder && !s.zones.empty() && in_silence(s, t.id)) {
        Combatant immune = t;
        immune.immunities |= bit(DamageType::Thunder);
        return apply_damage(immune, amount, type, qualifiers);
    }
    return apply_damage(t, amount, type, qualifiers);
}
DamageApplied zone_apply_damage_parts(const EncounterState& s, const Combatant& t, std::span<const DamagePiece> parts, uint8_t qualifiers) {
    if (!s.zones.empty() && std::any_of(parts.begin(), parts.end(), [](const DamagePiece& p) { return p.type == DamageType::Thunder; }) &&
        in_silence(s, t.id)) {
        Combatant immune = t;
        immune.immunities |= bit(DamageType::Thunder);
        return apply_damage_parts(immune, parts, qualifiers);
    }
    return apply_damage_parts(t, parts, qualifiers);
}

// Reaction spells the reactor can cast now for this trigger (SpellBook options), before hook options.
// One option per available slot level, ascending (Auto takes option 0 = the lowest slot).
std::vector<ReactionOption> spell_reaction_options(const EncounterState& s, const Combatant& r,
                                                   const ReactionWindow& w, SpellEffectKind kind) {
    const ReactionTrigger trig = w.trigger;
    // BeingHit without an attack roll = targeted by a spell (Magic Missile): only spells that list it.
    const bool targeted_only = trig == ReactionTrigger::BeingHit && w.spell_id != 0 && w.attack_natural == 0;
    const Combatant* trigger_actor = find(s, w.trigger_actor);
    std::vector<ReactionOption> out;
    if (r.possessed_by != 0) return out;   // a possessed body's spells are not available
    if (!s.hooks.spells) return out;
    for (uint32_t id : r.spells_known) {
        const SpellDef* d = s.hooks.spells->find(id);
        if (!d || d->casting_time != CastingTime::Reaction || d->reaction_trigger != trig || d->kind != kind) continue;
        if ((d->components & kComponentV) && !s.zones.empty() && in_silence(s, r.id)) continue;   // R-G11 PR 2: Silence
        if (s.hooks.can_provide_components && !s.hooks.can_provide_components(s, r, *d)) continue;
        if (targeted_only && std::find(d->or_targeted_by.begin(), d->or_targeted_by.end(), w.spell_id) == d->or_targeted_by.end()) continue;
        if (d->requires_sight && s.hooks.can_see && trigger_actor && !s.hooks.can_see(s, r, *trigger_actor)) continue;
        for (uint8_t L = std::max<uint8_t>(d->level, 1); L <= 9; ++L) {
            if (!has_slot(r, L)) continue;
            ReactionOption o{0, kind == SpellEffectKind::AcBonus ? ReactionOptionKind::AcBonus : ReactionOptionKind::Counter,
                             kind == SpellEffectKind::AcBonus ? d->ac_bonus : int8_t(0), d->id, L};
            out.push_back(o);   // ascending: option 0 = lowest slot (what Auto takes)
        }
    }
    return out;
}

// Per-call reaction context: decision source, recorded decisions, current chain depth.
struct Ctx {
    std::vector<ReactionRecord>& records;
    const std::vector<ReactionRecord>* replay = nullptr;   // replay_step: answer Ask from here
    std::size_t replay_pos = 0;
    bool replay_only = false;                              // replay_step: running out of decisions = desync
    bool desync = false;
    std::optional<NeedsDecision> need = std::nullopt;      // first unanswered Ask poll (run is then discarded)
    uint8_t depth = 0;                                     // 0 = action, 1+ = inside a reaction
    // R-G14: per-cast options of the spell being resolved (set by cast_spell around resolve_spell only).
    const std::vector<CombatantId>* spared = nullptr;      // Careful / Sculpt Spells: automatic save success
    bool spared_no_damage = false;                         //   Sculpt: no damage on a half-on-save spell
    CombatantId heighten = 0;                              // Heightened: disadvantage on this creature's first save
    int empower = 0;                                       // Empowered: damage dice rerolled (0 = off)
    uint32_t bonus_attack_id = 0;                          // 7.2zb: the compiled bonus attack being made (set around its do_attack)
    // R-G9: the cast's forced-move / teleport choices (set by cast_spell around resolve_spell only) and the forced moves
    // queued by effects, turned into placeholders by defer_forced (before SpellResolved, else at the end of the step) and resolved by finalize_forced.
    uint16_t forced_feet = 0, teleport_feet = 0;
    bool has_teleport_dest = false; int32_t teleport_x = 0, teleport_y = 0;
    std::vector<ForcedMoveQuery> forced_queue{};
    // R-G9 deferral: every forced move / teleport of the step, in emission order, waiting for finalize_forced (after all of
    // the step's decision points). flags = Moved.c; group = one effect's batch (forced_move_order sorts within a group).
    struct Deferred { ForcedMoveQuery q; int32_t flags = 0; uint32_t group = 0; };
    std::vector<Deferred> forced_deferred{};
    uint32_t forced_groups = 0;
    bool forced_resolved = false;
    // R-G11: the cast's zone choices (set by cast_spell around resolve_spell only).
    bool has_zone_dest = false; int32_t zone_x = 0, zone_y = 0;
    int32_t zone_dir_x = 0, zone_dir_y = 0;
    // §86: footprint snapshot taken before the action is spent. Not a request field.
    bool has_footprint_anchor = false; int32_t footprint_x = 0, footprint_y = 0; uint8_t footprint_n = 0;
    const std::vector<CombatantId>* zone_excluded = nullptr;
    bool has_zone_end = false; int32_t zone_x2 = 0, zone_y2 = 0; int8_t zone_side = 0; bool zone_ring = false;   // PR 2: walls
    // R-G11 (Q7): forced-move results recorded by an earlier run of this request (PendingDecision::forced_results), reused
    // instead of calling the hook; and every result of this run, stored with the pause when the run is discarded.
    const std::vector<std::pair<uint32_t, ForcedMoveResult>>* forced_recorded = nullptr;
    std::vector<std::pair<uint32_t, ForcedMoveResult>> forced_results{};
    bool zone_fired = false;   // a zone trigger resolved inside finalize_forced (deaths / concentration are swept again)
    uint8_t command_word = 0;     // 7.2v: Command's word (set by cast_spell around resolve_spell only)
    uint8_t form_archetype = 0;   // R-G12: the cast's form choice (set by cast_spell around resolve_spell only)
    bool grapple_instead = false; // Tier-A §27: the Attack's hit grapples instead of dealing damage (set around do_attack only)
    bool guess_miss = false;      // 7.2x: the Attack guessed the wrong tile for a hidden target (automatic miss)
    // R-G12 PR 2: the cast's creature choices (set around resolve_spell only), the creatures built by the Summon effect (placed
    // by attempt after the step: appending to combatants would move the step's Combatant references), and the ids they took.
    const std::vector<uint8_t>* summon_archetypes = nullptr;
    const std::vector<ActionRequest::SummonTile>* summon_tiles = nullptr;   // R-G12 PR 3: the weapon's spawn tile
    std::vector<std::pair<Combatant, uint8_t>> summons_pending{};
    SummonSpec summon_spec{};
    std::vector<CombatantId> assigned_summon_ids{};
    uint32_t heat_item = 0;             // 7.2zh: CastSpell equip_item, the heated object (held instance or worn armor def)
    bool ranged_disadvantage = false;   // EC spider follow-up (flagged): the cast's ranged facts (cast_spell around resolve_spell)
    // 7.2t cover: the explicit origin for the attack / area in progress (Spiritual Weapon tile; ActionRequest area origin)
    bool has_cover_origin = false; int32_t cover_x = 0, cover_y = 0;
    bool has_area_origin = false; int32_t area_x = 0, area_y = 0;   // set by cast_spell around resolve_spell only
    // 7.2zc (set by cast_spell_impl around resolve_spell only): the cast spent a spell slot (not innate: Disciple of Life), and
    // ActionRequest::mark_ability (a marked `ability: "chosen"` row).
    bool slot_cast = false;
    uint8_t mark_ability = 0;
    // C-CHG (set by the Attack handler around do_attack only): ActionRequest::charge_straight_ft when the creature being
    // attacked is the request's target, else 0.
    uint16_t charge_ft = 0;
};

// R-G11 zone triggers (defined after damage_creature).
void zone_membership(EncounterState& s, Ctx* ctx, CombatantId who, const std::vector<uint32_t>& entered,
                     const std::vector<uint32_t>& left, const std::vector<uint32_t>& within, std::vector<Event>& ev);
void zone_changes(EncounterState& s, Ctx* ctx, const std::vector<ZoneChange>& changes, std::vector<Event>& ev);

// B11: the crush effect lasts while the Whelm grapple does. contain stays 0 (this is a grapple, not an engulf).
void end_whelm_crush(EncounterState& s, CombatantId source, CombatantId target, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.effects.size();) {
        const ActiveSpellEffect& e = s.effects[i];
        if (e.damage_when == 3 && e.contain == 0 && e.caster == source && e.target == target) {
            const SpellDef* d = spell_def(s, e.spell_id);
            if (d && d->whelm) { end_effect(s, i, ev); continue; }
        }
        ++i;
    }
}

bool whelm_holds(const EncounterState& s, CombatantId grappler, CombatantId target) {
    for (const auto& e : s.sourced)
        if (e.condition == Condition::Grappled && e.source == grappler && e.target == target && e.via_attack == kWhelmGrapple)
            return true;
    return false;
}

// One Large, or up to two Medium or smaller. A creature this action already holds is a refresh, not a new slot.
// Anything Large or bigger takes the single Large slot. Named-target order is the order the cast listed.
bool whelm_has_room(const EncounterState& s, CombatantId grappler, const Combatant& incoming) {
    if (whelm_holds(s, grappler, incoming.id)) return true;
    int large = 0, smaller = 0;
    for (const auto& e : s.sourced) {
        if (e.condition != Condition::Grappled || e.source != grappler || e.via_attack != kWhelmGrapple) continue;
        if (e.target == incoming.id) continue;
        const Combatant* t = find(s, e.target);
        if (!t) continue;
        if (int(t->size) >= int(Size::Large)) ++large;
        else ++smaller;
    }
    if (int(incoming.size) >= int(Size::Large)) return large == 0 && smaller == 0;
    return large == 0 && smaller < 2;
}

void ensure_whelm_crush(EncounterState& s, const Combatant& user, const Combatant& target, const SpellDef& def) {
    for (const auto& e : s.effects)
        if (e.spell_id == def.id && e.caster == user.id && e.target == target.id && e.damage_when == 3 && e.contain == 0)
            return;
    ActiveSpellEffect x{def.id, user.id, target.id, Condition::Paralyzed, Ability::Str, 0, RepeatSave::None, false};
    x.no_condition = true;
    x.damage_when = 3;
    x.damage = def.whelm_crush;
    x.damage_type = def.whelm_crush_type;
    x.magical = false;
    s.effects.push_back(x);
}

void apply_whelm_grapple(EncounterState& s, Combatant& user, Combatant& target, const SpellDef& def, std::vector<Event>& ev) {
    if (def.whelm_max_size >= 0 && int(target.size) > int(def.whelm_max_size)) return;
    if (!whelm_has_room(s, user.id, target)) return;
    GrappleRider g;
    g.escape_dc = def.whelm_escape_dc;
    g.restrains = true;
    g.max_size = def.whelm_max_size;
    if (!grapple(s, user.id, target.id, g, kWhelmGrapple, ev)) return;
    ensure_whelm_crush(s, user, target, def);
}

// R-G9: ends the grapple between `x` and `y` (either way round) after a forced move left them out of reach: the sourced entries
// go, and Grappled goes from a creature no other grappler still holds (ConditionRemoved).
void end_grapple_pair(EncounterState& s, CombatantId x, CombatantId y, std::vector<Event>& ev) {
    std::vector<CombatantId> freed;
    for (std::size_t i = 0; i < s.sourced.size();) {
        const SourcedCondition& e = s.sourced[i];
        if (e.condition == Condition::Grappled && ((e.source == x && e.target == y) || (e.source == y && e.target == x))) {
            freed.push_back(e.target);
            const SourcedCondition gone = e;
            s.sourced.erase(s.sourced.begin() + std::ptrdiff_t(i));
            release_grapple_restraint(s, gone, ev);
            if (gone.via_attack == kWhelmGrapple) end_whelm_crush(s, gone.source, gone.target, ev);
        } else ++i;
    }
    for (CombatantId id : freed) {
        Combatant* c = find_mut(s, id);
        if (!c || !c->has(Condition::Grappled)) continue;
        const bool still = std::any_of(s.sourced.begin(), s.sourced.end(), [&](const SourcedCondition& e) {
            return e.condition == Condition::Grappled && e.target == id; });
        if (still) continue;
        remove_condition(*c, Condition::Grappled);
        emit(ev, EventKind::ConditionRemoved, id, 0, int32_t(Condition::Grappled));
    }
}

// R-G9: emits a placeholder Moved{actor = mover, target = source, a = requested feet, b = 0, c = flags} for each queued forced
// move / teleport (one group = one effect) and defers it. Ready triggers see these placeholders (the intent). The hook runs
// later, in finalize_forced, once the step can no longer pause. A creature already dead is not moved.
void defer_forced(EncounterState& s, Ctx& ctx, std::vector<Event>& ev, int32_t shove_flags = -1) {
    if (ctx.forced_queue.empty()) return;
    std::vector<ForcedMoveQuery> q = std::move(ctx.forced_queue);
    ctx.forced_queue.clear();
    const uint32_t group = ctx.forced_groups++;
    for (ForcedMoveQuery& m : q) {
        const Combatant* c = find_mut(s, m.mover);
        if (!c || c->dead) continue;
        const int32_t flags = shove_flags >= 0 ? shove_flags : (m.teleport ? kMovedTeleport : kMovedForced);
        m.step_seq = uint32_t(ctx.forced_deferred.size());
        ctx.forced_deferred.push_back(Ctx::Deferred{m, flags, group});
        emit(ev, EventKind::Moved, m.mover, m.source, int32_t(m.feet), 0, flags);
        // A forced move or teleport of the turn body breaks a running start. An opportunity attack that
        // does not move the jumper does not. The Move handler applies this to its budget copy if the
        // step has not committed yet; otherwise the live budget is already cleared here.
        if (!s.order.empty() && m.mover == turn_body(s)) {
            s.runup_broken = true;
            s.budget.runup_ft = 0;
            s.budget.jump_leg = 0;
            s.budget.jump_leg_ft = 0;
            s.budget.jump_leg_running = false;
        }
    }
}

// B10: a Whirlwind fling that the hook says struck something. feet_moved / impact_per_ft is the number of times
// impact_die is rolled (a flat die's bonus is multiplied, and draws no rng). An object damages the mover. A creature
// saves first; a failure takes that same packet and falls prone. A success takes nothing. No reaction window on the
// damage (the fall peer: ctx is null). The save still spends Legendary Resistance.
void whirl_impact(EncounterState& s, const ForcedMoveQuery& q, const ForcedMoveResult& res, std::vector<Event>& ev) {
    if (q.impact_per_ft == 0 || (!res.struck_object && res.struck == 0)) return;
    const int dice_n = int(res.feet_moved) / int(q.impact_per_ft);
    auto packet = [&](Combatant& who) {
        if (dice_n <= 0 || who.dead) return;
        DiceExpr e = q.impact_die;
        const int count = int(e.count) * dice_n;
        e.count = uint8_t(std::min(count, 255));
        const int bonus = int(q.impact_die.bonus) * dice_n;
        e.bonus = int16_t(std::clamp(bonus, -32768, 32767));
        const int rolled = e.count == 0 ? e.bonus : roll_dice(s.rng, e);
        if (rolled <= 0) return;
        Combatant* src = find_mut(s, q.source);
        TrigSrc ts{src && !src->dead ? src : nullptr, nullptr, false};
        damage_creature(s, who, zone_apply_damage(s, who, int16_t(rolled), q.impact_type, 0), false, ev,
                        ts.who ? &ts : nullptr, nullptr);
    };
    if (res.struck_object) {
        if (Combatant* m = find_mut(s, q.mover)) packet(*m);
        return;
    }
    if (res.struck == q.mover) return;
    Combatant* other = find_mut(s, res.struck);
    if (!other || other->dead) return;
    SaveFromGuard guard(q.source);
    const SaveSource src{false, bit(Condition::Prone), bit(q.impact_type)};
    const SaveResult r = save_roll(s, *other, q.impact_save, q.impact_dc, RollMode::Normal, ev, &src, 0);
    emit(ev, EventKind::SavingThrowRolled, other->id, CombatantId(q.impact_save), r.roll.natural, r.roll.total,
         int32_t(r.success));
    if (r.success) return;
    other = find_mut(s, res.struck);
    if (!other || other->dead) return;
    packet(*other);
    Combatant* t = find_mut(s, res.struck);
    if (t && !t->dead && !t->has(Condition::Prone) && !immune_to(s, *t, Condition::Prone)) {
        add_condition(*t, Condition::Prone);
        emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(Condition::Prone));
    }
}

// R-G9: resolves the step's deferred forced moves after every decision point of the step (the run can no longer be
// discarded), so `forced_move` sees each (step, step_seq) exactly once. Each group is ordered by `forced_move_order` (a
// permutation, else the given order); each placeholder Moved becomes Moved{a = feet actually moved} followed by
// ConditionRemoved{Grappled} for every grapple the hook reports out of reach (same reaction depth). No hook: a = requested
// feet and no grapple ends (the placeholder stands).
void finalize_forced(EncounterState& s, Ctx& ctx, std::vector<Event>& events) {
    assert(!ctx.forced_resolved && !ctx.need);   // once per step, and only in the run that is kept
    ctx.forced_resolved = true;
    if (ctx.forced_deferred.empty()) return;
    const auto& D = ctx.forced_deferred;
    // placeholders: the rules Moved events with a source (target != 0); voluntary and readied moves have target 0
    std::vector<std::size_t> slot;
    for (std::size_t i = 0; i < events.size(); ++i)
        if (events[i].kind == EventKind::Moved && events[i].target != 0) slot.push_back(i);
    assert(slot.size() == D.size());
    if (slot.size() != D.size()) return;   // release builds: leave the intents as they are
#ifndef NDEBUG
    std::vector<bool> called(D.size(), false);
#endif
    std::vector<std::vector<Event>> replace(D.size());   // per placeholder: what it becomes (empty = dropped; group head holds all)
    std::vector<bool> drop(D.size(), false);
    for (std::size_t k = 0; k < D.size();) {
        std::size_t e = k;
        while (e < D.size() && D[e].group == D[k].group) ++e;
        std::vector<ForcedMoveQuery> qs;
        for (std::size_t i = k; i < e; ++i) qs.push_back(D[i].q);
        std::vector<std::size_t> order(qs.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        if (s.hooks.forced_move_order && qs.size() > 1) {
            std::vector<std::size_t> o = s.hooks.forced_move_order(s, std::span<const ForcedMoveQuery>(qs));
            std::vector<bool> seen(qs.size(), false);
            bool perm = o.size() == qs.size();
            for (std::size_t x = 0; perm && x < o.size(); ++x) {
                if (o[x] >= qs.size() || seen[o[x]]) perm = false;
                else seen[o[x]] = true;
            }
            if (perm) order = std::move(o);
        }
        std::vector<Event>& out = replace[k];
        for (std::size_t oi : order) {
            const std::size_t at = k + oi;
            const Ctx::Deferred& d = D[at];
            const Event& ph = events[slot[at]];
            ForcedMoveResult res;
            Combatant* m = find_mut(s, d.q.mover);
            const ForcedMoveResult* rec = nullptr;   // R-G11 (Q7): an earlier run of this request already asked the hook
            if (ctx.forced_recorded)
                for (const auto& x : *ctx.forced_recorded) if (x.first == d.q.step_seq) rec = &x.second;
            if (rec) {
                res = *rec;
            } else if (m && !m->dead && s.hooks.forced_move) {
#ifndef NDEBUG
                assert(!called[at]);   // each (step, step_seq) reaches the hook once
                called[at] = true;
#endif
                res = s.hooks.forced_move(s, d.q);
            } else {
                res.feet_moved = d.q.feet;
            }
            if (rec || (m && !m->dead && s.hooks.forced_move)) ctx.forced_results.emplace_back(d.q.step_seq, res);
            std::vector<Event> tail;
            emit(tail, EventKind::Moved, d.q.mover, d.q.source, int32_t(res.feet_moved), 0, d.flags);
            // B8: a successful Deadly Leap save that cannot leave the space falls prone there. Half damage already landed.
            if (d.q.prone_if_blocked && res.feet_moved == 0 && m && !m->dead && !m->has(Condition::Prone) &&
                !immune_to(s, *m, Condition::Prone)) {
                add_condition(*m, Condition::Prone);
                emit(tail, EventKind::ConditionAdded, m->id, 0, int32_t(Condition::Prone));
            }
            if (d.q.impact_per_ft > 0) whirl_impact(s, d.q, res, tail);   // B10: object impact, or the Dexterity save
            if (res.fell_ft > 0 && m && !m->dead) land_fall(s, d.q.mover, int(res.fell_ft), tail, true);   // altitude PR4
            // C-CHG (minotaur Charge, "pushed ... and knocked prone"): after the push and after any fall it caused, whatever
            // feet it moved. A creature the fall killed, one already prone (the landing) or one immune gets no prone.
            if (d.q.prone_after)
                if (Combatant* pm = find_mut(s, d.q.mover); pm && !pm->dead && !pm->has(Condition::Prone) &&
                                                            !immune_to(s, *pm, Condition::Prone)) {
                    add_condition(*pm, Condition::Prone);
                    emit(tail, EventKind::ConditionAdded, pm->id, 0, int32_t(Condition::Prone));
                }
            for (CombatantId other : res.out_of_reach_of) end_grapple_pair(s, d.q.mover, other, tail);
            const uint8_t saved_depth = ctx.depth;
            if (!s.zones.empty() && m && !m->dead &&   // R-G11: the move's zone triggers, before the next forced move
                (!res.zones_entered.empty() || !res.zones_left.empty() || !res.zones_within.empty())) {
                ctx.zone_fired = true;
                ctx.depth = ph.reaction_depth;
                zone_membership(s, &ctx, d.q.mover, res.zones_entered, res.zones_left, res.zones_within, tail);
                ctx.depth = saved_depth;
            }
            for (Event& t : tail) { if (t.reaction_depth < ph.reaction_depth) t.reaction_depth = ph.reaction_depth; out.push_back(t); }
        }
        for (std::size_t i = k + 1; i < e; ++i) drop[i] = true;
        k = e;
    }
    std::vector<Event> rebuilt;
    rebuilt.reserve(events.size() + 4);
    std::size_t next = 0;
    for (std::size_t i = 0; i < events.size(); ++i) {
        if (next < slot.size() && slot[next] == i) {
            if (!drop[next]) rebuilt.insert(rebuilt.end(), replace[next].begin(), replace[next].end());
            ++next;
            continue;
        }
        rebuilt.push_back(events[i]);
    }
    events = std::move(rebuilt);
}

// R-G14 Empowered Spell: rolls each die, then rerolls up to `n` dice that rolled below the die's average, lowest first (earliest
// on ties); the new rolls are kept. Same draws as roll_dice when no die is rerolled.
int roll_empowered(rng::Rng& r, DiceExpr e, bool critical, int n) {
    const int cnt = int(e.count) * (critical ? 2 : 1);
    std::vector<int> v;
    for (int k = 0; k < cnt; ++k) v.push_back(r.d(e.sides));
    std::vector<bool> done(v.size(), false);
    for (int k = 0; k < n; ++k) {
        int pick = -1;
        for (std::size_t i = 0; i < v.size(); ++i)
            if (!done[i] && v[i] * 2 < e.sides + 1 && (pick < 0 || v[i] < v[std::size_t(pick)])) pick = int(i);
        if (pick < 0) break;
        done[std::size_t(pick)] = true;
        v[std::size_t(pick)] = r.d(e.sides);
    }
    int total = e.bonus;
    for (int x : v) total += x;
    return total;
}

// Marks events appended since `from` as produced at reaction depth `d`.
void mark_depth(std::vector<Event>& ev, std::size_t from, uint8_t d) {
    for (std::size_t i = from; i < ev.size(); ++i) if (ev[i].reaction_depth < d) ev[i].reaction_depth = d;
}

// Eligible ids (initiative order) -> poll order via the hook; unknown/duplicate ids are dropped.
std::vector<CombatantId> poll_order(const EncounterState& s, const std::vector<CombatantId>& eligible) {
    if (eligible.empty()) return {};
    auto ordered = s.hooks.poll_order ? s.hooks.poll_order(s, eligible) : default_poll_order(s, eligible);
    std::vector<CombatantId> out;
    for (CombatantId id : ordered)
        if (std::find(eligible.begin(), eligible.end(), id) != eligible.end() &&
            std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    return out;
}

std::vector<CombatantId> initiative_ids(const EncounterState& s) {
    std::vector<CombatantId> ids;
    for (const auto& e : s.order) ids.push_back(e.id);
    return ids;
}

// 7.2v control conditions: the reason `req` is refused for actor `a`, or nullptr. Rules restricts the legal actions; sim
// picks the path (away from the caster, toward it for Approach). Not-turn requests (ReactionDecision, Heal, AbilityCheck,
// EndConcentration, GazeResponse) are never refused.
const char* control_refuses(const EncounterState& s, const Combatant& a, const ActionRequest& req) {
    if (s.effects.empty()) return nullptr;
    const ActionKind k = req.kind;
    if (k == ActionKind::ReactionDecision || k == ActionKind::Heal || k == ActionKind::AbilityCheck ||
        k == ActionKind::EndConcentration || k == ActionKind::GazeResponse || k == ActionKind::EndTurn) return nullptr;
    const bool moving = k == ActionKind::Move || k == ActionKind::Dash || k == ActionKind::StandUp;
    for (const auto& e : s.effects) {
        if (e.target != a.id || e.control == 0) continue;
        switch (ControlKind(e.control)) {
        case ControlKind::Turned:   // SRD Turn Undead: only Dash or escape; Dodge when there is nowhere to move (sim's call)
            if (!(moving || k == ActionKind::Dodge || (k == ActionKind::Attack && req.special == 4))) return "turned: move, Dash, escape or Dodge only";
            break;
        case ControlKind::Fear:     // SRD Fear: Dash away; Dodge only with nowhere to move. Only while frightened by it
            if (a.has(Condition::Frightened) && !(moving || k == ActionKind::Dodge)) return "fear: Dash away or Dodge only";
            break;
        case ControlKind::Laughter:
            if (k == ActionKind::StandUp) return "hideous laughter: can't stand up";
            break;
        case ControlKind::Command: {
            if (turn_body(s) != a.id) break;
            const auto w = CommandWord(e.command_word);
            if ((w == CommandWord::Approach || w == CommandWord::Flee) && !moving) return "command: move only";
            if (w == CommandWord::Drop || w == CommandWord::Grovel || w == CommandWord::Halt) return "command: the turn ends";
            break;
        }
        default: break;
        }
    }
    return nullptr;
}

bool may_react(const EncounterState& s, const Combatant& c, ReactionTrigger t) {
    if (c.form_no_actions) return false;   // §93: mist takes no reactions
    if (c.lethargy != 0 || (!s.modifiers.empty() && (has_marker(s, c.id, ModStat::Slow) || has_marker(s, c.id, ModStat::NoReactions))))
        return false;   // Haste ended / Slow / 7.2u Shocking Grasp
    if (std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& e) {
            return e.target == c.id && e.control == uint8_t(ControlKind::Turned); })) return false;   // 7.2v: turned
    // R-G12 PR 3 (SRD Find Familiar): a familiar never attacks, so it takes no opportunity attack (Pact's trade is its only one)
    if (t == ReactionTrigger::LeavingReach && c.summoner != 0 && c.summon_control == uint8_t(SummonControl::Telepathic)) return false;
    return !c.dead && !c.surprised && can_act(c) && !c.reaction_used &&
           c.reaction_policy[std::size_t(t)] != ReactionPolicy::Never;
}

// Returns true if a window may open at this depth (no chaining unless the hook allows it).
bool may_open(const EncounterState& s, const ReactionWindow& w) {
    return w.depth == 0 || (s.hooks.allow_chain && s.hooks.allow_chain(s, w));
}

ReactionWindow new_window(EncounterState& s, const Ctx& ctx, ReactionTrigger t, CombatantId actor) {
    ReactionWindow w{};
    w.trigger = t; w.seq = s.next_window_seq; w.trigger_actor = actor; w.depth = ctx.depth;
    return w;
}

// Asks one reactor. Auto: take option 0 (BeingHit: only if `auto_ok`). Ask: the decisions given so
// far (log / async answers / sync adapter); if none is left, the run pauses (ctx.need). Invalid choices decline. Emits Taken/Declined.
ReactionDecision poll(EncounterState&, Ctx& ctx, const ReactionWindow& w, const Combatant& r,
                      std::span<const ReactionOption> opts, std::vector<Event>& ev, bool auto_ok = true) {
    ReactionDecision d{};
    if (r.reaction_policy[std::size_t(w.trigger)] == ReactionPolicy::Auto) {
        d = ReactionDecision{w.seq, auto_ok, 0};
    } else {
        if (ctx.replay && ctx.replay_pos < ctx.replay->size()) {
            const auto& rec = (*ctx.replay)[ctx.replay_pos];
            if (rec.window_seq == w.seq && rec.reactor == r.id && rec.trigger == w.trigger) {
                d = rec.decision; ++ctx.replay_pos;
            } else ctx.desync = true;
        } else if (ctx.replay_only) {
            ctx.desync = true;
        } else if (!ctx.need) {
            // Pause: record what to ask. The rest of this run is discarded by the caller.
            ctx.need = make_needs_decision(w, r.id, std::vector<ReactionOption>(opts.begin(), opts.end()));
        }
        if (d.react && d.option >= opts.size()) d = ReactionDecision{};
        d.window_seq = w.seq;
        ctx.records.push_back(ReactionRecord{w.seq, w.trigger, r.id, d});
    }
    if (d.react && d.option >= opts.size()) d = ReactionDecision{w.seq, false, 0};
    emit(ev, d.react ? EventKind::ReactionTaken : EventKind::ReactionDeclined, r.id, w.trigger_actor,
         int32_t(w.trigger), int32_t(w.seq), d.option);
    return d;
}

bool in_range(const EncounterState& s, const ReactionWindow& w, const Combatant& r) {
    if (s.hooks.in_range) return s.hooks.in_range(s, w, r);
    return (w.trigger == ReactionTrigger::BeingHit || w.trigger == ReactionTrigger::Damaged) && r.id == w.target;
}

bool evaluate_hit(const D20Roll& roll, const Combatant& t, const AttackContext& ctx, bool& crit, int crit_min = 20) {
    crit = false;
    if (roll.natural == 20) { crit = true; return true; }
    if (roll.natural == 1) return false;
    const bool hit = roll.total >= attack_target_ac(t, ctx);
    crit = hit && roll.natural >= std::max(2, crit_min);
    return hit;
}

// One attack roll, including Help and hidden-attacker advantage. Attacking reveals the attacker.
// On a hit, a BeingHit window opens for the target before damage (Shield-style AC bump).
// Dice order matches resolve_attack: d20(s), then damage dice.
bool spell_cast_window(EncounterState& s, Ctx& ctx, Combatant& caster, uint32_t spell_id, uint8_t level,
                       CombatantId target, std::vector<Event>& ev);

// A melee weapon the creature is wielding (CONTENT_CONVENTIONS §80). The v0 model has no separate hand:
// a non-ranged attack compiled from a weapon key sets weapon_dice_base. A natural attack stays at 0.
// A ranged weapon attack does not count. Not hashed.
bool wields_melee_weapon(const Combatant& c) {
    for (const Attack& at : c.attacks)
        if (!at.ranged && at.weapon_dice_base > 0) return true;
    return false;
}

// Parry (CONTENT_CONVENTIONS §80). Offered on a BeingHit that is an attack roll, not a targeted spell
// (Magic Missile: attack_natural 0). One AcBonus option per SelfAc row. The bonus is this attack only.
std::vector<ReactionOption> self_ac_options(const EncounterState& s, const Combatant& r, const ReactionWindow& w) {
    std::vector<ReactionOption> out;
    if (w.attack_natural == 0 || !wields_melee_weapon(r)) return out;
    for (const Reaction& rx : r.reactions) {
        if (rx.kind != ReactionEffectKind::SelfAc || rx.window != ReactionTrigger::BeingHit) continue;
        if ((rx.melee_only && w.ranged) || (rx.ranged_only && !w.ranged)) continue;
        if (rx.requires_sight && (w.trigger_actor == 0 || !sight(s, r.id, w.trigger_actor).can_see)) continue;
        ReactionOption o{};
        o.kind = ReactionOptionKind::AcBonus;
        o.ac_bonus = rx.ac_bonus;
        o.option_id = rx.id;
        o.uses_reaction = true;
        out.push_back(o);
    }
    return out;
}

// BeingHit window for `t` (attack hit, or a spell such as Magic Missile with w.spell_id set).
// Returns true if `t` reacted. SpellBook AcBonus options (Shield) spend a slot and are spells
// themselves (a nested SpellCast window when chaining is allowed); hook options just apply.
// `one_attack_ac`, when set, receives a Parry bonus (SelfAc). That bonus is not written to
// reaction_ac_bonus and does not emit AcBonus. The caller adds it to AttackContext::self_ac_bonus.
bool being_hit_window(EncounterState& s, Ctx& ctx, Combatant& a, Combatant& t, const ReactionWindow& w,
                      std::vector<Event>& ev, const std::function<bool(const ReactionOption&)>& auto_ok,
                      int8_t* one_attack_ac = nullptr) {
    if (!may_open(s, w) || !may_react(s, t, w.trigger) || !in_range(s, w, t)) return false;
    auto opts = spell_reaction_options(s, t, w, SpellEffectKind::AcBonus);
    if (s.hooks.being_hit_options) {
        auto extra = s.hooks.being_hit_options(s, w, t);
        opts.insert(opts.end(), extra.begin(), extra.end());
    }
    if (auto extra = self_ac_options(s, t, w); !extra.empty()) opts.insert(opts.end(), extra.begin(), extra.end());
    if (opts.empty()) return false;
    ++s.next_window_seq;
    emit(ev, EventKind::ReactionWindowOpened, a.id, t.id, int32_t(w.trigger), int32_t(w.seq));
    auto d = poll(s, ctx, w, t, opts, ev, auto_ok(opts[0]));
    if (!d.react) return false;
    const ReactionOption o = opts[d.option];
    if (o.uses_reaction) t.reaction_used = true;
    if (o.kind != ReactionOptionKind::AcBonus) return true;
    for (const Reaction& rx : t.reactions) {
        if (rx.id != o.option_id || rx.kind != ReactionEffectKind::SelfAc) continue;
        if (one_attack_ac) *one_attack_ac = o.ac_bonus;   // §80: this attack only. No AcBonus event.
        return true;
    }
    const SpellDef* def = o.slot_level > 0 ? spell_def(s, o.option_id) : nullptr;
    if (def) {
        spend_slot(t, o.slot_level);
        std::size_t from = ev.size();
        ++ctx.depth;
        emit(ev, EventKind::SpellCast, t.id, a.id, int32_t(def->id), o.slot_level);
        bool countered = spell_cast_window(s, ctx, t, def->id, o.slot_level, a.id, ev);
        emit(ev, countered ? EventKind::SpellCountered : EventKind::SpellResolved, t.id, a.id, int32_t(def->id), o.slot_level);
        if (!s.effects.empty()) end_on_own_action(s, t.id, kEndsOnCast, ev);   // 7.2zc: casting ends Invisibility
        --ctx.depth;
        mark_depth(ev, from, uint8_t(ctx.depth + 1));
        if (countered) return true;
        t.reaction_blocks_spell = def->blocks_spell;
    }
    t.reaction_ac_bonus = int8_t(t.reaction_ac_bonus + o.ac_bonus);
    emit(ev, EventKind::AcBonus, t.id, 0, o.ac_bonus, t.ac + t.reaction_ac_bonus);
    return true;
}

// ---- Triggers (rows 9a/9b): predicates, limits, effects ----

std::vector<Combatant*> area_save_targets(EncounterState& s, const Combatant& owner, const SpellDef& def);
std::vector<Combatant*> resolve_effect(EncounterState& s, Ctx& ctx, Combatant& a, const SpellDef& def, uint8_t lvl,
                                       const std::vector<Combatant*>& T, bool within_5ft, std::vector<Event>& ev);

struct DepthGuard {   // an area_save / damage_dealt chain cannot recurse without bound
    static int& depth() { thread_local int d = 0; return d; }
    DepthGuard() { ++depth(); }
    ~DepthGuard() { --depth(); }
};

// EC deferred monsters (flagged): a trigger with usage recharge is gated by its ActionUse row (owner, trigger id); no row =
// unlimited. Firing expends it; the owner's turn start rolls it back (start_turn, with the recharge actions).
bool trigger_recharging(const EncounterState& s, const Combatant& owner, const Trigger& tr) {
    if (tr.recharge_min == 0) return false;
    const ActionUse* u = find_action_use(s, owner.id, tr.id);
    return u && u->expended;
}
void expend_trigger(EncounterState& s, const Combatant& owner, const Trigger& tr) {
    if (tr.recharge_min == 0) return;
    for (auto& u : s.action_uses) if (u.actor == owner.id && u.spell_id == tr.id) u.expended = true;
}

// Evaluates one predicate. `failed_save` is set when a Save predicate was rolled and failed.
bool predicate_holds(EncounterState& s, Combatant& owner, const Combatant& subject, const TrigCtx& x, const Predicate& p,
                     std::vector<Event>& ev, bool& failed_save) {
    switch (p.kind) {
    case PredicateKind::Weapon: {
        if (x.is_spell || !x.atk) return false;
        const Attack& atk = *x.atk;
        switch (WeaponIs(p.a)) {
        case WeaponIs::Melee: return !atk.ranged;
        case WeaponIs::Ranged: return atk.ranged;
        case WeaponIs::Finesse: return is_finesse(atk);
        case WeaponIs::FinesseOrRanged: return is_finesse(atk) || atk.ranged;
        }
        return false;
    }
    case PredicateKind::AdvantageOrAllyAdjacent: return x.mode == RollMode::Advantage || (x.ally && x.mode != RollMode::Disadvantage);
    case PredicateKind::TargetCreatureType: return (p.mask & bit(subject.creature_type)) != 0;
    case PredicateKind::NotCreatureType: return (p.mask & bit(subject.creature_type)) == 0;
    case PredicateKind::DamageTypeIs: return (p.mask & x.types) != 0;
    case PredicateKind::DamageTypeNot: return (p.mask & x.types) == 0;
    case PredicateKind::NotCrit: return !x.crit;
    case PredicateKind::MovedAtLeastFt: return owner.id == turn_body(s) && s.budget.moved_ft >= p.a;   // the acting creature's turn
    case PredicateKind::ChargedStraight: return owner.id == turn_body(s) && x.charge_ft >= p.a;   // C-CHG: sim's straight stretch
    case PredicateKind::SelfHpBelow: return int(owner.hp) * int(p.b) < int(owner.hp_max) * int(p.a);
    case PredicateKind::Save: {   // the owner rolls: a = Ability, b = DC (or the base with mask bit 0 = dc_from_damage)
        const int dc = int(p.b) + ((p.mask & 1u) ? x.dmg : 0);
        const Ability ab = Ability(p.a);
        auto r = save_roll(s, owner, ab, dc, RollMode::Normal, ev);
        emit(ev, EventKind::SavingThrowRolled, owner.id, CombatantId(ab), r.roll.natural, r.roll.total, int32_t(r.success));
        if (!r.success) failed_save = true;
        return r.success;
    }
    case PredicateKind::TargetSurprised: return s.round == 1 && subject.surprised_at_start;   // EC monster predicates (flagged)
    case PredicateKind::WeaponAttack: return !x.is_spell && x.atk != nullptr;
    case PredicateKind::TargetTag: return std::find(subject.tags.begin(), subject.tags.end(), p.mask) != subject.tags.end();
    case PredicateKind::NotTargetTag: return std::find(subject.tags.begin(), subject.tags.end(), p.mask) == subject.tags.end();
    case PredicateKind::AllyNearTarget: return x.ally;
    case PredicateKind::SubjectIsCaster: return x.mod_caster != 0 && subject.id == x.mod_caster;   // 7.2u
    case PredicateKind::TargetBelowMaxHp: return subject.hp < subject.hp_max;   // 7.2y Colossus Slayer
    case PredicateKind::AttackFromFeature: return p.mask != 0 && x.bonus_attack == p.mask;   // 7.2zb Open Hand Technique
    case PredicateKind::OwnerCreatureType: return (p.mask & bit(owner.creature_type)) != 0;
    case PredicateKind::SubjectHostile: return side_of(s, subject) != side_of(s, owner);   // EC loader temp HP (flagged)
    case PredicateKind::DamageAtMost: return x.dmg <= p.a;
    case PredicateKind::AttackIs: return !x.is_spell && x.atk && x.atk >= owner.attacks.data() && x.atk < owner.attacks.data() + owner.attacks.size() &&
                                         std::size_t(x.atk - owner.attacks.data()) == std::size_t(p.a);   // pointer identity into owner.attacks
    }
    return false;
}

// Modifier `when` scope: every predicate must hold. Rolling predicates (Save) never hold in a modifier.
bool when_ok(EncounterState& s, Combatant& owner, const Combatant& subject, const TrigCtx& x, const std::vector<Predicate>& when) {
    std::vector<Event> sink;
    bool failed = false;
    for (const Predicate& p : when) {
        if (p.kind == PredicateKind::Save) return false;
        if (!predicate_holds(s, owner, subject, x, p, sink, failed)) return false;
    }
    return true;
}

// Can effect `e` of a trigger on `on` do something right now? Reserved combinations never fire.
bool effect_applies(const EncounterState& s, const Combatant& owner, TriggerOn on, const RiderEffect& e) {
    switch (e.kind) {
    case RiderKind::HealSelf: case RiderKind::TempHp:
        return on != TriggerOn::Hit && on != TriggerOn::Crit && !owner.dead;
    case RiderKind::SetHp: return on == TriggerOn::DropToZero;
    case RiderKind::BonusAttack:
        return (on == TriggerOn::ReduceToZero || on == TriggerOn::DamageDealt) && !owner.dead && owner.id == turn_body(s) &&
               s.budget.bonus_action && e.value >= 0 && std::size_t(e.value) < owner.attacks.size();
    case RiderKind::AreaSave: {
        if (on == TriggerOn::Hit || on == TriggerOn::Crit || !s.hooks.area_targets) return false;
        const SpellDef* d = s.hooks.spells ? s.hooks.spells->find(e.spell_id) : nullptr;
        return d && d->kind == SpellEffectKind::Save;
    }
    default: return false;   // ExtraDamage (hit/crit only, in fire_hit_triggers), save_condition/apply_condition/spend (9c)
    }
}

// Fires the non-attack-roll triggers of `owner` for event `on` (damage_dealt, reduce_to_zero, drop_to_zero, death,
// turn_start, turn_end). Emits FeatureTriggered (actor = owner, target = subject, a = trigger id, b = TriggerOn,
// c = 1 applied / 3 failed save) and applies the effects in order. No triggers, no events, no rng.
bool run_event_triggers(EncounterState& s, Combatant& owner, Combatant& subject, TriggerOn on, const TrigCtx& x,
                        std::vector<Event>& ev, TrigOut* out, Ctx* ctx) {
    if (owner.triggers.empty() || DepthGuard::depth() >= 4) return false;
    DepthGuard guard;
    const uint32_t turn_stamp = uint32_t(s.round) << 16 | s.turn_index;
    if (owner.trigger_turn_stamp != turn_stamp) { owner.trigger_turn_stamp = turn_stamp; owner.trigger_turn_mask = 0; }
    if (owner.trigger_round_stamp != s.round) { owner.trigger_round_stamp = s.round; owner.trigger_round_mask = 0; }
    bool fired = false;
    for (std::size_t i = 0; i < owner.triggers.size() && i < 32; ++i) {
        const Trigger& tr = owner.triggers[i];
        if (tr.on != on || tr.choice != 0) continue;
        const uint32_t m = uint32_t(1) << i;
        if (tr.limit == TriggerLimit::OncePerTurn && (owner.trigger_turn_mask & m)) continue;
        if (tr.limit == TriggerLimit::OncePerRound && (owner.trigger_round_mask & m)) continue;
        if (trigger_recharging(s, owner, tr)) continue;   // EC deferred monsters (flagged): usage recharge
        bool any = false;
        for (const RiderEffect& e : tr.effects) if (effect_applies(s, owner, on, e)) any = true;
        if (!any) continue;
        bool ok = true, failed_save = false;
        for (const Predicate& p : tr.when)
            if (!predicate_holds(s, owner, subject, x, p, ev, failed_save)) { ok = false; break; }
        if (!ok) {
            if (failed_save) emit(ev, EventKind::FeatureTriggered, owner.id, subject.id, int32_t(tr.id), int32_t(on), 3);
            continue;
        }
        // EC monster predicates (flagged rules5e edit): a pool Spend gates and pays an event trigger too (per-rest usage, Relentless).
        // No registered pool = unlimited, as for hit triggers; slot spends stay hit-only.
        const RiderEffect* pool_spend = nullptr;
        for (const RiderEffect& e : tr.effects) if (e.kind == RiderKind::Spend && e.slot == 0) { pool_spend = &e; break; }
        const uint16_t pool_cost = pool_spend && pool_spend->value > 0 ? uint16_t(pool_spend->value) : uint16_t(1);
        if (pool_spend && find_pool(s, owner.id, pool_spend->pool) && !can_spend(s, owner.id, pool_spend->pool, pool_cost)) continue;
        if (pool_spend && find_pool(s, owner.id, pool_spend->pool) && spend_pool(s, owner.id, pool_spend->pool, pool_cost))
            emit(ev, EventKind::ResourceSpent, owner.id, 0, int32_t(pool_spend->pool), pool_cost, find_pool(s, owner.id, pool_spend->pool)->cur);
        expend_trigger(s, owner, tr);   // EC deferred monsters (flagged)
        if (tr.limit == TriggerLimit::OncePerTurn) owner.trigger_turn_mask |= m;
        if (tr.limit == TriggerLimit::OncePerRound) owner.trigger_round_mask |= m;
        emit(ev, EventKind::FeatureTriggered, owner.id, subject.id, int32_t(tr.id), int32_t(on), 1);
        fired = true;
        for (const RiderEffect& e : tr.effects) {
            if (!effect_applies(s, owner, on, e)) continue;
            switch (e.kind) {
            case RiderKind::HealSelf: case RiderKind::TempHp: {
                const bool maxed = e.kind == RiderKind::HealSelf && !s.modifiers.empty() &&
                    std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) {
                        return m.target == owner.id && m.spec.heal_maximum != 0; });
                const int rolled = (e.dice.count > 0 || e.dice.bonus > 0)
                                       ? (maxed ? dice_max(e.dice) : roll_dice(s.rng, e.dice)) : int(e.value);
                const int amt = std::max(0, rolled);
                if (amt <= 0) break;
                if (e.kind == RiderKind::TempHp) {   // temporary HP never stack: keep the larger pool
                    if (amt > owner.temp_hp && !owner.no_regain_hp) {
                        owner.temp_hp = int16_t(amt);
                        if (!s.modifiers.empty()) drop_replaced_temp_hp(s, owner.id, 0, ev);   // Phase 2.3
                    }
                } else {
                    auto h = heal_hp(s, owner, int16_t(amt));
                    commit_healing(owner, h);
                    emit(ev, EventKind::Healed, owner.id, owner.id, h.healed, h.hp_after, h.from_zero);
                }
                break;
            }
            case RiderKind::SetHp:
                if (out) { out->set_hp = true; out->hp = e.value; }
                break;
            case RiderKind::BonusAttack:
                s.budget.bonus_attack_grant = uint8_t(e.value + 1);   // spent by Attack with as_bonus_action
                s.budget.bonus_attack_target = 0;   // C-PG: Rampage is unbound; a stale hit-binding must not leak
                break;
            case RiderKind::AreaSave: {
                const SpellDef* d = s.hooks.spells->find(e.spell_id);
                std::vector<Combatant*> T = area_save_targets(s, owner, *d);
                if (T.empty()) break;
                std::vector<ReactionRecord> recs;   // no caller context (turn_start): reactions do not open (depth 1)
                Ctx local{recs};
                local.depth = 1;
                resolve_effect(s, ctx ? *ctx : local, owner, *d, 0, T, false, ev);
                break;
            }
            default: break;
            }
        }
    }
    return fired;
}

std::vector<Combatant*> area_save_targets(EncounterState& s, const Combatant& owner, const SpellDef& def) {
    std::vector<Combatant*> T;
    for (CombatantId id : s.hooks.area_targets(s, owner, def)) {
        Combatant* c = find_mut(s, id);
        if (c && !c->dead && c->id != owner.id && std::find(T.begin(), T.end(), c) == T.end()) T.push_back(c);
    }
    return T;
}

// Death triggers (Death Burst) of creatures that died during this step, after all the step's events: queued so a
// reaction window cannot nest inside a death. A burst that kills another trigger owner is handled on the next pass.
void sweep_dead_figures(EncounterState& s) {
    std::erase_if(s.figures, [&](const VisibleFigure& f) {
        for (const auto& c : s.combatants) if (c.id == f.bearer) return c.dead;
        return true;
    });
}

void process_deaths(EncounterState& s, std::vector<Event>& ev, Ctx* ctx = nullptr) {
    sweep_dead_figures(s);   // a figure ends when its bearer dies. Discernment stays.
    for (std::size_t pass = 0; pass < s.combatants.size(); ++pass) {
        bool any = false;
        for (std::size_t i = 0; i < s.combatants.size(); ++i) {
            Combatant& c = s.combatants[i];
            if (!c.dead || c.death_triggers_done || c.triggers.empty()) continue;
            c.death_triggers_done = true;
            any = true;
            TrigCtx x;
            run_event_triggers(s, c, c, TriggerOn::Death, x, ev, nullptr, ctx);
        }
        if (!any) break;
    }
}

// ---- Reactions of row 11: Damaged and AllyAttacked windows ----

// Life Drain: the target's hit point maximum drops by `taken` (after a Con save vs `dc` when non-zero; success: no
// reduction) until it finishes a long rest; HP over the new maximum is lost; a maximum of 0 kills it. Event: ModifierApplied
// {actor = source, target, a = 0, b = ModStat::MaxHp, c = -taken} (+ CombatantDied).
void life_drain(EncounterState& s, Combatant& t, int taken, int dc, CombatantId source, std::vector<Event>& ev) {
    if (taken <= 0) return;
    if (dc > 0) {
        const SaveSource ssrc{false, 0, 0};
        auto r = save_roll(s, t, Ability::Con, dc, RollMode::Normal, ev, &ssrc);
        emit(ev, EventKind::SavingThrowRolled, t.id, CombatantId(Ability::Con), r.roll.natural, r.roll.total, int32_t(r.success));
        if (r.success) return;
    }
    t.hp_max_reduction = int16_t(std::min(int(t.hp_max), int(t.hp_max_reduction) + taken));
    emit(ev, EventKind::ModifierApplied, source, t.id, 0, int32_t(ModStat::MaxHp), -taken);
    const int cap = effective_hp_max(t);
    if (t.hp > cap) t.hp = int16_t(cap);
    if (cap <= 0) { kill(t, ev); check_end(s, ev); }
}

// The body is target_gate_reason (public). Kept as a name the cast path already uses.
static std::string_view target_gate_refusal(const EncounterState& s, const Combatant& a, const Combatant& t, uint8_t g, bool willing) {
    return target_gate_reason(s, a, t, g, willing);
}
// g_sight_base is declared at the top of this namespace (7.2x: the start-of-step state sight reads during a step).

// 7.2y: is `atk` the weapon a wielded-scope modifier is bound to?
// 7.2z: scope_ability's code for the ability an attack uses (rules5e::attack_ability): 1 Str, 2 Dex, 0 other.
uint8_t scope_ability_of(const Combatant& a, const Attack& atk) {
    const Ability ab = attack_ability(a, atk);
    return ab == Ability::Str ? uint8_t(1) : ab == Ability::Dex ? uint8_t(2) : uint8_t(0);
}

// 7.2z: end every modifier of `source` on `target` (ModifierExpired reason 8), then on_end exhaustion: the largest
// on_end_exhaustion of the removed rows; when a bonus attack of the owner requires one of them (Frenzy), only if it was used.
void end_source(EncounterState& s, CombatantId target, uint32_t source, std::vector<Event>& ev) {
    uint8_t exh = 0; bool frenzied = false, needs = false;
    Combatant* c = find_mut(s, target);
    for (std::size_t i = 0; i < s.modifiers.size();) {
        const ActiveModifier& m = s.modifiers[i];
        if (m.target != target || m.spec.source != source) { ++i; continue; }
        exh = std::max(exh, m.spec.on_end_exhaustion);
        frenzied = frenzied || m.frenzied;
        if (c) for (const BonusAttack& b : c->bonus_attacks) needs = needs || (b.requires_modifier != 0 && b.requires_modifier == m.spec.id);
        remove_modifier(s, i, 8, ev);
    }
    if (exh == 0 || !c || c->dead || (needs && !frenzied)) return;
    c->exhaustion_level = uint8_t(std::min(6, int(c->exhaustion_level) + int(exh)));
    add_condition(*c, Condition::Exhaustion);
    emit(ev, EventKind::ConditionAdded, target, 0, int32_t(Condition::Exhaustion), c->exhaustion_level);   // b = the new level
    if (dies_of_exhaustion(*c)) kill(*c, ev);
}

// 7.2z ends_early bit 0, at the end of `who`'s turn.
void ends_early_turn_end(EncounterState& s, CombatantId who, std::vector<Event>& ev) {
    std::vector<uint32_t> end;
    for (auto& m : s.modifiers) {
        if (m.target != who || !(m.spec.ends_early & 1)) continue;
        if (!m.fought) { if (std::find(end.begin(), end.end(), m.spec.source) == end.end()) end.push_back(m.spec.source); }
        else m.fought = false;
    }
    for (uint32_t src : end) end_source(s, who, src, ev);
}
void mark_fought(EncounterState& s, CombatantId who) {
    for (auto& m : s.modifiers) if (m.target == who && (m.spec.ends_early & 1)) m.fought = true;
}

bool wields(const Combatant& a, const ActiveModifier& m, const Attack& atk) {
    return m.weapon != 0 && std::size_t(m.weapon - 1) < a.attacks.size() && &a.attacks[std::size_t(m.weapon - 1)] == &atk;
}

// 7.2y: a wielded-scope modifier ends when the weapon leaves the hand: the owner died, fell unconscious, or was commanded
// to Drop (ModifierExpired reason 7).
void sweep_wielded(EncounterState& s, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();) {
        const ActiveModifier& m = s.modifiers[i];
        bool gone = false;
        if (m.weapon != 0) {
            const Combatant* c = find(s, m.target);
            gone = !c || c->dead || c->hp <= 0 || c->has(Condition::Unconscious) ||
                   std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& e) {
                       return e.target == m.target && e.control == uint8_t(ControlKind::Command) &&
                              e.command_word == uint8_t(CommandWord::Drop); });
        }
        if (gone) remove_modifier(s, i, 7, ev); else ++i;
    }
    for (std::size_t i = 0; i < s.modifiers.size(); ++i) {   // 7.2z ends_early bit 1: unconscious (or 0 hp / dead)
        const ActiveModifier& m = s.modifiers[i];
        if (!(m.spec.ends_early & 2)) continue;
        const Combatant* c = find(s, m.target);
        if (c && !c->dead && c->hp > 0 && !c->has(Condition::Unconscious)) continue;
        end_source(s, m.target, m.spec.source, ev);
        i = std::size_t(-1);   // restart: end_source erased rows
    }
}

std::vector<Combatant*> resolve_spell(EncounterState& s, Ctx& ctx, Combatant& a, const SpellDef& def, uint8_t lvl,
                                      const std::vector<Combatant*>& T_in, bool within_5ft, std::vector<Event>& ev);
// 7.2zf: the attack a weapon_imbue binds to (index into a.attacks; -1 = none). Weapon attacks only: an Attack whose id is a
// listed item id or its last segment (any weapon attack when the list is empty).
int imbue_attack_index(const Combatant& a, const WeaponImbueSpec& w) {
    for (std::size_t i = 0; i < a.attacks.size(); ++i) {
        const std::string_view id = a.attacks[i].id;
        if (w.weapons.empty()) return int(i);
        for (const std::string& want : w.weapons) {
            const std::size_t dot = want.rfind('.');
            const std::string_view last = dot == std::string::npos ? std::string_view(want) : std::string_view(want).substr(dot + 1);
            if (id == want || id == last) return int(i);
        }
    }
    return -1;
}
// Lich ruling (Strength Drain): the change of the attack's ability modifier from the unreduced score (abilities +
// ability_reduction) to the effective one (abilities), added to to-hit (which_damage false) or damage (true) when the attack is
// used. A finesse attack uses the better of Str and Dex on both sides, so a drained Str switches it to Dex. 0 while every
// reduction is 0 (existing goldens unchanged).
// The ability code an attack's roll (or damage) uses: Ability, kAttackAbilityFinesse or kAttackAbilityNone.
int attack_ability_code(const Attack& atk, bool which_damage) {
    int code = which_damage && atk.damage_ability_used >= 0 ? atk.damage_ability_used : atk.ability_used;
    if (code < 0) code = is_finesse(atk) ? kAttackAbilityFinesse : atk.ranged ? int(Ability::Dex) : int(Ability::Str);
    return code;
}
// The modifier `code` gives with scores `sc` (finesse: the better of Str / Dex; none: 0).
int attack_ability_mod(const AbilityScores& sc, int code) {
    if (code == kAttackAbilityNone) return 0;
    if (code == kAttackAbilityFinesse) return std::max(modifier(sc, Ability::Str), modifier(sc, Ability::Dex));
    return modifier(sc, Ability(code));
}
int attack_drain_delta(const Combatant& a, const Attack& atk, bool which_damage) {
    bool any = false;
    for (uint8_t r : a.ability_reduction) any = any || r != 0;
    if (!any) return 0;
    const int code = attack_ability_code(atk, which_damage);
    if (code == kAttackAbilityNone) return 0;
    AbilityScores base = a.abilities;
    for (std::size_t i = 0; i < 6; ++i) base.score[i] = int8_t(std::min(127, int(base.score[i]) + int(a.ability_reduction[i])));
    return attack_ability_mod(a.abilities, code) - attack_ability_mod(base, code);
}

// 7.2zf: the attack as imbued (true) when `atk` is the caster's imbued attack, else false.
bool imbued_attack(const EncounterState& s, const Combatant& a, const Attack& atk, Attack& out) {
    for (const ActiveSpellEffect& e : s.effects) {
        if (e.target != a.id || e.imbue_attack == 0 || std::size_t(e.imbue_attack - 1) >= a.attacks.size()) continue;
        if (&a.attacks[std::size_t(e.imbue_attack - 1)] != &atk) continue;
        const SpellDef* def = spell_def(s, e.spell_id);
        if (!def) continue;
        out = atk;
        const WeaponImbueSpec& w = def->imbue;
        int delta = e.imbue_bonus;
        if (w.spellcasting_ability && !atk.ranged)
            delta += modifier(a.abilities, a.spellcasting_ability) - modifier(a.abilities, Ability::Str);
        out.to_hit = int8_t(std::clamp(int(atk.to_hit) + delta, -128, 127));
        if (w.die > 0) out.damage.sides = w.die;
        out.damage.bonus = int16_t(int(out.damage.bonus) + delta);
        if (w.magical) out.qualifiers = uint8_t(out.qualifiers | kAttackMagical);
        return true;
    }
    return false;
}
// 7.2zf Mirror Image: does the attacker fall for t's duplicates? Not when it can't see t (Blinded, or no sight of it), or
// perceives t with blindsight or truesight in range (without sim's sight facts: any blindsight / truesight counts).
// 7.2zg `exempt_senses` (shared by Mirror Image duplicates and Blur): is attacker `a` fooled by an illusion on `t`? Not when it
// cannot see `t` (Blinded or otherwise) or perceives it through an exempt sense in range (truesight: with line of sight;
// tremorsense: on the same surface). Without a sight hook: any exempt sense the attacker has counts as in range.
bool fooled_by_illusion(const EncounterState& s, const Combatant& a, const Combatant& t, uint8_t exempt) {
    if (a.has(Condition::Blinded)) return false;
    const uint16_t bs_ft = a.blindsight_in_use_ft();   // Echolocation: no blindsight while Deafened (§79)
    const bool bs = (exempt & kSenseBlindsight) && bs_ft > 0, ts = (exempt & kSenseTruesight) && a.truesight_ft > 0;
    const bool rs = (exempt & kSenseTremorsense) && a.tremorsense_ft > 0;
    if (!s.hooks.sight_facts) return !bs && !ts && !rs;
    const SightFacts f = s.hooks.sight_facts(s, a, t);
    if (!derive_sight(a, f).can_see) return false;
    if (bs && f.distance_ft <= bs_ft) return false;
    if (ts && f.distance_ft <= a.truesight_ft && f.line_of_sight) return false;
    if (rs && f.distance_ft <= a.tremorsense_ft && f.subject_grounded) return false;
    return true;
}

bool do_attack(EncounterState& s, Ctx& ctx, Combatant& a, Combatant& t, const Attack& atk,
               bool within_5ft, std::vector<Event>& ev, bool ranged_disadvantage = false,
               uint32_t spell_id = 0, bool ally_near_target = false, const DiceExpr* damage_override = nullptr,
               bool two_handed_grip = false);

// The options `r` has in window `w` from its compiled Combatant::reactions, then the hook options.
std::vector<ReactionOption> reaction_options(const EncounterState& s, const Combatant& r, const ReactionWindow& w) {
    std::vector<ReactionOption> out;
    const Combatant* damager = w.trigger == ReactionTrigger::Damaged ? find(s, w.trigger_actor) : nullptr;
    const bool has_damager = damager && !damager->dead && damager->id != r.id;
    for (const Reaction& rx : r.reactions) {
        if (rx.window != w.trigger) continue;
        if ((rx.melee_only && w.ranged) || (rx.ranged_only && !w.ranged)) continue;
        if (rx.requires_sight && (w.trigger_actor == 0 || !sight(s, r.id, w.trigger_actor).can_see)) continue;   // 7.2y: a seen attacker
        ReactionOption o{};
        o.option_id = rx.id; o.uses_reaction = true;
        switch (rx.kind) {
        case ReactionEffectKind::ReduceDamage:
            if (w.trigger != ReactionTrigger::Damaged) continue;
            if (rx.half && !w.from_attack) continue;   // 7.2y Uncanny Dodge: an attack's damage, never a save effect
            if (rx.attack_kinds != 0) {   // 7.2zb Deflect Missiles: only these attack kinds
                const uint8_t k = uint8_t(1u << ((w.spell_id != 0 ? 2 : 0) + (w.ranged ? 1 : 0)));
                if (!w.from_attack || !(rx.attack_kinds & k)) continue;
            }
            o.kind = ReactionOptionKind::ReduceDamage; o.half = rx.half; o.dice = rx.dice; break;
        case ReactionEffectKind::ImposeDisadvantage:
            if (w.trigger != ReactionTrigger::AllyAttacked) continue;
            o.kind = ReactionOptionKind::ImposeDisadvantage; break;
        case ReactionEffectKind::Retaliate:
            if (w.trigger != ReactionTrigger::Damaged || !has_damager || !spell_def(s, rx.spell_id)) continue;
            o.kind = ReactionOptionKind::Retaliate; o.option_id = rx.spell_id; break;
        case ReactionEffectKind::Attack:
            if (w.trigger != ReactionTrigger::Damaged || !has_damager || rx.attack_index >= r.attacks.size()) continue;
            o.kind = ReactionOptionKind::Attack; o.attack_index = rx.attack_index; break;
        case ReactionEffectKind::SubtractRoll:
            if (w.trigger != ReactionTrigger::AttackRolled) continue;
            if (((rx.applies ? rx.applies : kRollAttack) & (w.roll_kind ? w.roll_kind : kRollAttack)) == 0) continue;   // 7.2za
            if (rx.pool != 0 && !can_spend(s, r.id, rx.pool, rx.pool_cost ? rx.pool_cost : uint16_t(1))) continue;
            o.kind = ReactionOptionKind::SubtractRoll; o.dice = rx.dice; break;
        case ReactionEffectKind::WearerAc:
            continue;   // §54: wearer_shield_window offers it. The disadvantage poll does not.
        case ReactionEffectKind::SelfAc:
            continue;   // §80: being_hit_window offers it. Not this poll.
        }
        out.push_back(o);
    }
    if (w.trigger == ReactionTrigger::Damaged && has_damager && w.target == r.id && r.possessed_by == 0 && s.hooks.spells) {   // 7.2zg Hellish Rebuke
        for (uint32_t id : r.spells_known) {
            const SpellDef* d = s.hooks.spells->find(id);
            if (!d || d->kind == SpellEffectKind::Descriptive || d->casting_time != CastingTime::Reaction ||
                d->reaction_trigger != ReactionTrigger::Damaged) continue;
            if ((d->components & kComponentV) && !s.zones.empty() && in_silence(s, r.id)) continue;
            if (s.hooks.can_provide_components && !s.hooks.can_provide_components(s, r, *d)) continue;
            if (!sight(s, r.id, damager->id).can_see) continue;   // a creature the caster can see
            if (s.hooks.sight_facts && s.hooks.sight_facts(s, r, *damager).distance_ft > d->range_ft) continue;   // within range (60 ft)
            for (uint8_t L = std::max<uint8_t>(d->level, 1); L <= 9; ++L)
                if (has_slot(r, L)) out.push_back(ReactionOption{0, ReactionOptionKind::Retaliate, 0, d->id, L});
        }
    }
    if (w.trigger != ReactionTrigger::Damaged && w.trigger != ReactionTrigger::AllyAttacked) return out;
    const auto& hook = w.trigger == ReactionTrigger::Damaged ? s.hooks.damaged_options : s.hooks.ally_attacked_options;
    if (hook) { auto extra = hook(s, w, r); out.insert(out.end(), extra.begin(), extra.end()); }
    return out;
}

// AllyAttacked: before the attack roll, each creature on the target's team (not the target) that can react and is
// "in range" (hook: Engine Core supplies adjacency; no hook = nobody) may impose disadvantage. Returns true if the
// attack is made with disadvantage.
bool ally_attacked_window(EncounterState& s, Ctx& ctx, Combatant& a, Combatant& t, bool ranged, uint32_t spell_id,
                          std::vector<Event>& ev) {
    ReactionWindow w = new_window(s, ctx, ReactionTrigger::AllyAttacked, a.id);
    w.target = t.id; w.ranged = ranged; w.spell_id = spell_id;
    if (!may_open(s, w)) return false;
    auto eligible = [&](const Combatant& r) {
        return r.id != a.id && r.id != t.id && side_of(s, r) == side_of(s, t) && may_react(s, r, w.trigger) && s.hooks.in_range &&
               in_range(s, w, r) && !reaction_options(s, r, w).empty();
    };
    bool any = false;
    for (const auto& c : s.combatants) { if (eligible(c)) { any = true; break; } }
    if (!any) return false;
    std::vector<CombatantId> cands;
    for (CombatantId id : initiative_ids(s)) if (eligible(*find_mut(s, id))) cands.push_back(id);
    bool opened = false;
    for (CombatantId rid : poll_order(s, cands)) {
        Combatant& r = *find_mut(s, rid);
        if (!eligible(r)) continue;
        auto opts = reaction_options(s, r, w);
        if (!opened) {
            opened = true; ++s.next_window_seq;
            emit(ev, EventKind::ReactionWindowOpened, a.id, t.id, int32_t(w.trigger), int32_t(w.seq));
        }
        auto d = poll(s, ctx, w, r, opts, ev);
        if (!d.react) continue;
        const ReactionOption o = opts[d.option];
        if (o.uses_reaction) r.reaction_used = true;
        if (o.kind == ReactionOptionKind::ImposeDisadvantage) return true;   // disadvantage does not stack
    }
    return false;
}

// Options the Shield reaction (CONTENT_CONVENTIONS §54) offers. Not the generic AllyAttacked list: that list is
// disadvantage, and taking it returns before a later reactor. This reaction grants AC instead.
std::vector<ReactionOption> wearer_ac_options(const EncounterState& s, const Combatant& r, CombatantId attacker, bool ranged) {
    std::vector<ReactionOption> out;
    for (const Reaction& rx : r.reactions) {
        if (rx.kind != ReactionEffectKind::WearerAc || rx.window != ReactionTrigger::AllyAttacked) continue;
        if ((rx.melee_only && ranged) || (rx.ranged_only && !ranged)) continue;
        if (rx.requires_sight && (attacker == 0 || !sight(s, r.id, attacker).can_see)) continue;
        ReactionOption o{};
        o.kind = ReactionOptionKind::AcBonus; o.ac_bonus = rx.ac_bonus; o.option_id = rx.id; o.uses_reaction = true;
        out.push_back(o);
    }
    return out;
}

// Shield Guardian Shield (CONTENT_CONVENTIONS §54). Before the attack roll: "when a creature makes an attack"
// against the bound wearer, not "when the wearer is hit". The sentence does not exclude the guardian's own attack.
// Each guardian with WearerAc, whose bound.wearer is `t`, and who is within 5 feet may spend its reaction.
// Product choice (not the SRD sentence): the first guardian who grants the bonus ends the offer. Later guardians
// are not asked and do not spend. The one bonus is AttackContext::wearer_ac_bonus for this attack only.
// No sight hook: the distance is unknown, so nobody is within 5 feet. Not the in_range hook. Not team.
// A natural 20 still hits; this function does not write reaction_ac_bonus and does not emit AcBonus.
int wearer_shield_window(EncounterState& s, Ctx& ctx, Combatant& a, Combatant& t, bool ranged, std::vector<Event>& ev) {
    ReactionWindow w = new_window(s, ctx, ReactionTrigger::AllyAttacked, a.id);
    w.target = t.id; w.ranged = ranged;
    if (!may_open(s, w)) return 0;
    auto within_5 = [&](const Combatant& r) {
        if (!s.hooks.sight_facts) return false;
        return s.hooks.sight_facts(s, r, t).distance_ft <= 5;
    };
    auto eligible = [&](const Combatant& r) {
        // The wearer is the target, so the reactor is not `t`. The attacker is not excluded: the sentence
        // is any creature's attack, including the guardian's own, and a reaction can be taken on one's own turn.
        return r.id != t.id && r.bound.radius_ft != 0 && r.bound.wearer == t.id &&
               may_react(s, r, w.trigger) && within_5(r) && !wearer_ac_options(s, r, a.id, ranged).empty();
    };
    bool any = false;
    for (const auto& c : s.combatants) { if (eligible(c)) { any = true; break; } }
    if (!any) return 0;
    std::vector<CombatantId> cands;
    for (CombatantId id : initiative_ids(s)) if (eligible(*find_mut(s, id))) cands.push_back(id);
    bool opened = false;
    int bonus = 0;
    for (CombatantId rid : poll_order(s, cands)) {
        Combatant& r = *find_mut(s, rid);
        if (!eligible(r)) continue;
        auto opts = wearer_ac_options(s, r, a.id, ranged);
        if (opts.empty()) continue;
        if (!opened) {
            opened = true; ++s.next_window_seq;
            emit(ev, EventKind::ReactionWindowOpened, a.id, t.id, int32_t(w.trigger), int32_t(w.seq));
        }
        auto d = poll(s, ctx, w, r, opts, ev);
        if (!d.react) continue;
        const ReactionOption o = opts[d.option];
        if (o.uses_reaction) r.reaction_used = true;
        if (o.kind == ReactionOptionKind::AcBonus) bonus = std::min(int(o.ac_bonus), 2);
        break;   // product choice: one grant. Later guardians are not offered and do not spend.
    }
    return bonus;
}

// AttackRolled (R-G7, widened 7.2za): after a roll (attack: not a natural 1 or 20; save: not an automatic failure) and before
// its outcome. First each enemy of the roller that can react and is in range (hook: Engine Core; no hook = nobody) may subtract a
// die if its SubtractRoll reaction applies to `kind` (Cutting Words); the first taker ends that part. Then the roller may add its
// HeldDie (Bardic Inspiration) if it applies to `kind`; no reaction is spent and the die is gone (ModifierExpired reason 9).
// Auto takes an option only when the largest roll of the die could change the outcome (damage: always). Returns the change.
thread_local Ctx* g_ctx = nullptr;   // 7.2za: the step in progress (attempt), for rolls made without a Ctx at hand
int roll_window(EncounterState& s, Ctx& ctx, Combatant& a, CombatantId target, uint8_t kind, int total, int dc, bool ranged,
                uint32_t spell_id, std::vector<Event>& ev) {
    ReactionWindow w = new_window(s, ctx, ReactionTrigger::AttackRolled, a.id);
    w.target = target; w.ranged = ranged; w.spell_id = spell_id;
    w.attack_total = int16_t(total); w.target_ac = int16_t(dc);
    w.roll_kind = kind == kRollAttack ? uint8_t(0) : kind;
    if (!may_open(s, w)) return 0;
    const auto max_of = [](const DiceExpr& d) { return int(d.count) * int(d.sides) + int(d.bonus); };
    int change = 0;
    bool opened = false;
    const auto open = [&] {
        if (opened) return;
        opened = true; ++s.next_window_seq;
        emit(ev, EventKind::ReactionWindowOpened, a.id, target, int32_t(w.trigger), int32_t(w.seq));
    };
    if (s.hooks.in_range) {
        auto eligible = [&](const Combatant& r) {
            return r.id != a.id && side_of(s, r) != side_of(s, a) && may_react(s, r, w.trigger) && in_range(s, w, r) && !reaction_options(s, r, w).empty();
        };
        bool any = false;
        for (const auto& c : s.combatants) { if (eligible(c)) { any = true; break; } }
        if (any) {
            std::vector<CombatantId> cands;
            for (CombatantId id : initiative_ids(s)) if (eligible(*find_mut(s, id))) cands.push_back(id);
            for (CombatantId rid : poll_order(s, cands)) {
                Combatant& r = *find_mut(s, rid);
                if (!eligible(r)) continue;
                auto opts = reaction_options(s, r, w);
                open();
                const bool could_flip = kind == kRollDamage || (total >= dc && total - max_of(opts[0].dice) < dc);
                auto d = poll(s, ctx, w, r, opts, ev, could_flip);
                if (!d.react) continue;
                const ReactionOption o = opts[d.option];
                if (o.uses_reaction) r.reaction_used = true;
                if (o.kind != ReactionOptionKind::SubtractRoll) break;
                for (const Reaction& rx : r.reactions) {
                    if (rx.id != o.option_id || rx.kind != ReactionEffectKind::SubtractRoll || rx.pool == 0) continue;
                    const uint16_t cost = rx.pool_cost ? rx.pool_cost : uint16_t(1);
                    if (spend_pool(s, r.id, rx.pool, cost))
                        emit(ev, EventKind::ResourceSpent, r.id, 0, int32_t(rx.pool), cost, find_pool(s, r.id, rx.pool)->cur);
                    break;
                }
                change -= std::max(0, roll_dice(s.rng, o.dice));
                break;
            }
        }
    }
    // the roller's held die (7.2za)
    std::size_t held = s.modifiers.size();
    for (std::size_t i = 0; i < s.modifiers.size(); ++i)
        if (s.modifiers[i].target == a.id && s.modifiers[i].spec.stat == ModStat::HeldDie && (s.modifiers[i].spec.held_applies & kind)) { held = i; break; }
    if (held == s.modifiers.size() || a.dead || a.reaction_policy[std::size_t(w.trigger)] == ReactionPolicy::Never) return change;
    ReactionOption o{};
    o.kind = ReactionOptionKind::AddHeldDie; o.option_id = s.modifiers[held].spec.id; o.uses_reaction = false;
    o.dice = s.modifiers[held].spec.die;
    w.attack_total = int16_t(total + change);
    open();
    const int now = total + change;
    const bool could_flip = kind == kRollDamage || (now < dc && now + max_of(o.dice) >= dc);
    const ReactionOption opts[1] = {o};
    auto d = poll(s, ctx, w, a, opts, ev, could_flip);
    if (!d.react) return change;
    remove_modifier(s, held, 9, ev);
    return change + std::max(0, roll_dice(s.rng, o.dice));
}
int roll_window(EncounterState& s, Combatant& a, uint8_t kind, int total, int dc, std::vector<Event>& ev) {
    return g_ctx ? roll_window(s, *g_ctx, a, 0, kind, total, dc, false, 0, ev) : 0;
}

// 7.2zi: every modifier of one spell source from one caster (Warding Bond's AC, save, resistance and share rows together).
void end_linked_source(EncounterState& s, CombatantId caster, uint32_t source, int reason, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.modifiers.size();)
        if (s.modifiers[i].caster == caster && s.modifiers[i].spec.source == source) remove_modifier(s, i, reason, ev);
        else ++i;
}
void end_caster_zero_bonds(EncounterState& s, const Combatant& c, std::vector<Event>& ev) {
    if (c.hp > 0 && !c.dead) return;
    std::vector<std::pair<CombatantId, uint32_t>> srcs;
    for (const auto& m : s.modifiers)
        if (m.caster == c.id && m.spec.end_caster_at_zero &&
            std::find(srcs.begin(), srcs.end(), std::make_pair(m.caster, m.spec.source)) == srcs.end())
            srcs.push_back({m.caster, m.spec.source});
    for (const auto& p : srcs) end_linked_source(s, p.first, p.second, 0, ev);
}
// Distance uses EncounterHooks::sight_facts. No hook: the bond does not end for distance (rules have no positions).
void end_distant_bonds(EncounterState& s, std::vector<Event>& ev) {
    if (!s.hooks.sight_facts || s.modifiers.empty()) return;
    std::vector<std::pair<CombatantId, uint32_t>> srcs;
    auto note = [&](CombatantId caster, uint32_t source) {
        if (std::find(srcs.begin(), srcs.end(), std::make_pair(caster, source)) == srcs.end()) srcs.push_back({caster, source});
    };
    for (const auto& m : s.modifiers) {
        if (m.spec.end_beyond_ft == 0) continue;
        Combatant* caster = find_mut(s, m.caster);
        Combatant* tgt = find_mut(s, m.target);
        if (!caster || !tgt) { note(m.caster, m.spec.source); continue; }
        if (s.hooks.sight_facts(s, *caster, *tgt).distance_ft > m.spec.end_beyond_ft) note(m.caster, m.spec.source);
    }
    for (const auto& p : srcs) end_linked_source(s, p.first, p.second, 0, ev);
}
// Recast of the same spell on either creature of an existing bond ends that bond (reason 2, replaced) before the new rows apply.
void end_recast_bonds(EncounterState& s, const SpellDef& def, CombatantId neu, std::vector<Event>& ev) {
    if (neu == 0) return;
    bool bond = def.modifier.stat == ModStat::ShareDamage || def.modifier.end_caster_at_zero != 0;
    for (const SpellEffect& e : def.extra_effects)
        bond = bond || e.modifier.stat == ModStat::ShareDamage || e.modifier.end_caster_at_zero != 0;
    if (!bond) return;
    std::vector<std::pair<CombatantId, uint32_t>> srcs;
    for (const auto& m : s.modifiers) {
        if (m.possession_held) continue;
        if (m.spec.source != def.id || (m.spec.stat != ModStat::ShareDamage && m.spec.end_caster_at_zero == 0)) continue;
        if (m.caster != neu && m.target != neu) continue;
        if (std::find(srcs.begin(), srcs.end(), std::make_pair(m.caster, m.spec.source)) == srcs.end())
            srcs.push_back({m.caster, m.spec.source});
    }
    for (const auto& p : srcs) end_linked_source(s, p.first, p.second, 2, ev);
}
thread_local std::vector<CombatantId> g_share_stack;
// B18 Bound (CONTENT_CONVENTIONS §50). Not share_damage: the link stays past 60 feet, and the half rounded up
// is removed from the wearer. A creature already on this stack does not take a further transfer (a cycle stops).
thread_local std::vector<CombatantId> g_bound_stack;
bool bound_in_range(const EncounterState& s, const Combatant& guardian, const Combatant& wearer) {
    if (guardian.bound.radius_ft == 0 || !s.hooks.sight_facts) return false;
    return s.hooks.sight_facts(s, guardian, wearer).distance_ft <= guardian.bound.radius_ft;
}
void transfer_bound_damage(EncounterState& s, Combatant& victim, DamageApplied& applied, std::vector<Event>& ev, Ctx* ctx) {
    if (applied.dealt <= 0) return;
    if (std::find(g_bound_stack.begin(), g_bound_stack.end(), victim.id) != g_bound_stack.end()) return;
    bool any = false;
    for (const auto& g : s.combatants)
        if (g.bound.radius_ft != 0 && g.bound.wearer == victim.id && g.id != victim.id && !g.dead) any = true;
    if (!any) return;
    g_bound_stack.push_back(victim.id);
    struct Pop { ~Pop() { if (!g_bound_stack.empty()) g_bound_stack.pop_back(); } } pop;
    const CombatantId wearer_id = victim.id;
    for (std::size_t i = 0; i < s.combatants.size() && applied.dealt > 0; ++i) {
        const CombatantId gid = s.combatants[i].id;
        const Combatant* g = find(s, gid);
        if (!g || g->dead || g->id == wearer_id || g->bound.radius_ft == 0 || g->bound.wearer != wearer_id) continue;
        if (std::find(g_bound_stack.begin(), g_bound_stack.end(), gid) != g_bound_stack.end()) continue;
        Combatant* wearer = find_mut(s, wearer_id);
        if (!wearer || !bound_in_range(s, *g, *wearer)) continue;
        const int transfer = (int(applied.dealt) + 1) / 2;
        applied = reduce_applied(*wearer, applied, transfer);
        Combatant* guard = find_mut(s, gid);
        if (!guard || guard->dead) continue;
        damage_creature(s, *guard, apply_damage_fixed(*guard, int16_t(transfer)), false, ev, nullptr, ctx);
    }
}
void share_ward_damage(EncounterState& s, Combatant& victim, const DamageApplied& applied, std::vector<Event>& ev, Ctx* ctx) {
    if (applied.dealt <= 0 || s.modifiers.empty()) return;
    if (std::find(g_share_stack.begin(), g_share_stack.end(), victim.id) != g_share_stack.end()) return;
    g_share_stack.push_back(victim.id);
    struct Pop { ~Pop() { if (!g_share_stack.empty()) g_share_stack.pop_back(); } } pop;
    std::vector<std::pair<CombatantId, uint32_t>> rows;
    for (const auto& m : s.modifiers)
        if (!m.possession_held && m.target == victim.id && m.spec.stat == ModStat::ShareDamage) rows.push_back({m.caster, m.spec.source});
    for (const auto& row : rows) {
        if (std::find(g_share_stack.begin(), g_share_stack.end(), row.first) != g_share_stack.end()) continue;
        bool live = false;
        for (const auto& m : s.modifiers)
            live = live || (!m.possession_held && m.target == victim.id && m.caster == row.first && m.spec.source == row.second && m.spec.stat == ModStat::ShareDamage);
        if (!live) continue;
        Combatant* caster = find_mut(s, row.first);
        if (!caster || caster->dead || caster == &victim) continue;
        damage_creature(s, *caster, apply_damage_fixed(*caster, applied.dealt), false, ev, nullptr, ctx);
    }
}

// Damage plus the Damaged window, triggers and the concentration check (SRD: CON save, DC max(10, half the damage)).
// Order: Damaged window (reduce_damage) -> drop_to_zero triggers -> commit and DamageDealt -> damage_dealt /
// reduce_to_zero triggers -> retaliate / riposte reactions -> concentration -> repeat saves.
void damage_creature(EncounterState& s, Combatant& t, const DamageApplied& d, bool critical, std::vector<Event>& ev,
                     const TrigSrc* src, Ctx* ctx) {
    DamageApplied applied = d;
    Combatant* attacker = src && src->who && src->who != &t && !src->who->dead ? src->who : nullptr;
    const bool was_up = t.hp > 0;
    std::optional<ReactionOption> after_reaction;   // retaliate / riposte: after the damage lands
    if (ctx && d.dealt > 0 && !t.dead && (!t.reactions.empty() || s.hooks.damaged_options || (!t.spells_known.empty() && s.hooks.spells))) {
        ReactionWindow w = new_window(s, *ctx, ReactionTrigger::Damaged, attacker ? attacker->id : 0);
        w.target = t.id; w.damage = d.dealt; w.ranged = src && src->atk && src->atk->ranged;
        w.spell_id = src && src->is_spell ? 1u : 0u;
        w.from_attack = src && src->atk != nullptr;
        if (may_open(s, w) && may_react(s, t, w.trigger) && in_range(s, w, t)) {
            auto opts = reaction_options(s, t, w);
            if (!opts.empty()) {
                ++s.next_window_seq;
                emit(ev, EventKind::ReactionWindowOpened, w.trigger_actor, t.id, int32_t(w.trigger), int32_t(w.seq));
                const auto dec = poll(s, *ctx, w, t, opts, ev);
                if (dec.react) {
                    const ReactionOption o = opts[dec.option];
                    if (o.uses_reaction) t.reaction_used = true;
                    if (o.kind == ReactionOptionKind::ReduceDamage) {
                        // halve: SRD rounds the halved damage down, so the reduction is the larger half
                        const int red = o.half ? d.dealt - d.dealt / 2 : std::max(0, roll_dice(s.rng, o.dice));
                        applied = reduce_applied(t, d, red);
                    } else if (o.kind == ReactionOptionKind::Retaliate || o.kind == ReactionOptionKind::Attack) {
                        after_reaction = o;
                    }
                }
            }
        }
    }
    transfer_bound_damage(s, t, applied, ev, ctx);   // B18 Bound: half of damage taken, rounded up, before the drop is committed
    if (!t.triggers.empty() && applied.dropped_to_zero && !applied.instant_death) {   // Undead Fortitude: before the drop applies
        TrigCtx x; x.atk = src ? src->atk : nullptr; x.is_spell = src && src->is_spell; x.crit = critical;
        x.types = applied.types_dealt; x.dmg = applied.dealt;
        TrigOut o;
        run_event_triggers(s, t, attacker ? *attacker : t, TriggerOn::DropToZero, x, ev, &o, ctx);
        if (o.set_hp) {
            applied.hp_after = std::max<int16_t>(1, std::min<int16_t>(o.hp, t.hp_max));
            applied.dropped_to_zero = false;
        }
    }
    if (applied.dealt > 0 && attacker && !s.effects.empty())   // 7.2w: damage from inside a container counts toward regurgitation
        for (auto& e : s.effects)
            if (e.contain == 2 && e.caster == t.id && e.target == attacker->id)
                e.container_damage = uint16_t(std::min(65535, int(e.container_damage) + int(applied.dealt)));
    if (applied.dealt > 0 && !s.effects.empty()) {   // R-G15: Sleep-style effects end when the creature takes damage
        for (std::size_t i = 0; i < s.effects.size();) {
            if (s.effects[i].ends_on_damage && s.effects[i].target == t.id) end_effect(s, i, ev); else ++i;
        }
    }
    after_damage(s, t, applied, critical, ev);
    if (!t.dead && t.freeze.by != 0 && t.freeze.speed_sub != 0 && (applied.types_dealt & t.freeze.by)) {
        // B12 Freeze: one Speed row, refreshed (stack is false). EndOfTargetNextTurn: the acting creature's current
        // turn does not count. types_dealt is the regeneration signal (above 0 after mitigation, before temp HP).
        ModifierSpec spec;
        spec.id = t.freeze.modifier_id;
        spec.source = t.freeze.modifier_id;
        spec.stat = ModStat::Speed;
        spec.speed_num = 1;
        spec.speed_den = 1;
        spec.speed_sub = t.freeze.speed_sub;
        spec.expiry = uint8_t(Expiry::EndOfTargetNextTurn);
        apply_modifier(s, t.id, t.id, spec, ev);
    }
    if (!t.dead && applied.absorbed_heal > 0) {
        // B13 Lightning Absorption: the listed type was not part of this hit. Regain that amount on the existing
        // heal path (NoHealing, no_regain_hp, the maximum, and a dead creature). A killing blow from another type
        // in the same hit has already set dead; this does not bring the creature back. Pure lightning leaves
        // dealt at 0, so the concentration check below does not run.
        auto h = heal_hp(s, t, applied.absorbed_heal);
        commit_healing(t, h);
        emit(ev, EventKind::Healed, t.id, t.id, h.healed, h.hp_after, h.from_zero);
    }
    if (applied.dealt > 0 && attacker && s.hooks.spells) {   // 7.2zj: damage from the caster's team ends the charm on this creature
        std::vector<std::pair<uint32_t, CombatantId>> ended;
        for (std::size_t i = 0; i < s.effects.size();) {
            const ActiveSpellEffect& e = s.effects[i];
            if (e.target != t.id) { ++i; continue; }
            const SpellDef* spell = spell_def(s, e.spell_id);
            if (!spell || !spell->ends_on_ally_harm) { ++i; continue; }
            const Combatant* caster = find(s, e.caster);
            if (!caster || side_of(s, *caster) != side_of(s, *attacker)) { ++i; continue; }
            ended.push_back({e.spell_id, e.caster});
            end_effect(s, i, ev);
        }
        for (const auto& k : ended) end_concentration_if_empty(s, k.second, k.first, ev);
    }
    share_ward_damage(s, t, applied, ev, ctx);   // 7.2zi Warding Bond: the caster takes applied.dealt (after Bound, when that transfer ran)
    end_caster_zero_bonds(s, t, ev);             // 7.2zi: the caster (not the warded creature) at 0 HP ends the bond
    if (applied.dealt > 0 && !s.modifiers.empty()) consume_modifiers(s, 3, t.id, 4, ev);   // "until damaged"
    if (applied.dealt > 0 && !s.modifiers.empty()) mark_fought(s, t.id);   // 7.2z ends_early: took damage
    if (attacker && !attacker->triggers.empty() && applied.dealt > 0) {
        TrigCtx x; x.atk = src->atk; x.is_spell = src->is_spell; x.mode = src->mode; x.ally = src->ally; x.crit = critical;
        x.types = applied.types_dealt; x.dmg = applied.dealt;
        run_event_triggers(s, *attacker, t, TriggerOn::DamageDealt, x, ev, nullptr, ctx);
        if (was_up && (t.dead || t.hp <= 0) && !attacker->dead)
            run_event_triggers(s, *attacker, t, TriggerOn::ReduceToZero, x, ev, nullptr, ctx);
    }
    if (after_reaction && attacker && !attacker->dead && !t.dead && t.hp > 0) {   // the reactor must still stand
        const ReactionOption& o = *after_reaction;
        const std::size_t from = ev.size();
        ++ctx->depth;
        if (o.kind == ReactionOptionKind::Retaliate) {
            const SpellDef* def = spell_def(s, o.option_id);
            if (def && def->kind != SpellEffectKind::Descriptive && o.slot_level > 0) {   // 7.2zg Hellish Rebuke: a reaction spell cast at the damager
                spend_slot(t, o.slot_level);
                emit(ev, EventKind::SpellCast, t.id, attacker->id, int32_t(def->id), o.slot_level);
                const bool countered = spell_cast_window(s, *ctx, t, def->id, o.slot_level, attacker->id, ev);
                if (!countered && !attacker->dead) resolve_effect(s, *ctx, t, *def, o.slot_level, std::vector<Combatant*>{attacker}, false, ev);
                emit(ev, countered ? EventKind::SpellCountered : EventKind::SpellResolved, t.id, attacker->id, int32_t(def->id), o.slot_level);
                if (!s.effects.empty()) end_on_own_action(s, t.id, kEndsOnCast, ev);
            } else if (def && def->kind != SpellEffectKind::Descriptive)
                resolve_effect(s, *ctx, t, *def, 0, std::vector<Combatant*>{attacker}, true, ev);
        } else if (o.attack_index < t.attacks.size()) {
            do_attack(s, *ctx, t, *attacker, t.attacks[o.attack_index], true, ev);
        }
        --ctx->depth;
        mark_depth(ev, from, uint8_t(ctx->depth + 1));
    }
    if (applied.dealt <= 0) return;
    if (t.concentration_spell != 0) {
        if (t.dead || t.hp <= 0) end_concentration(s, t.id, ev);
        else {
            const int dc = std::max(10, applied.dealt / 2);
            auto r = save_roll(s, t, Ability::Con, dc, RollMode::Normal, ev);
            emit(ev, EventKind::SavingThrowRolled, t.id, CombatantId(Ability::Con), r.roll.natural, r.roll.total,
                 int32_t(r.success) | 2);
            if (!r.success) end_concentration(s, t.id, ev);
        }
    }
    repeat_saves(s, t.id, RepeatSave::OnDamage, ev);
}

// altitude PR4 (SRD 5.1 Falling): 1d6 bludgeoning per 10 ft fallen, max 20d6 (rules RNG); the creature lands prone unless it
// takes no damage from the fall. It ends at the ground (alt_ft = 0); `record` adds it to s.landed (sim's AltitudeChanged).
// No reaction window: nothing in the SRD reacts to falling damage (ctx = nullptr).
void land_fall(EncounterState& s, CombatantId id, int fell_ft, std::vector<Event>& ev, bool record) {
    Combatant* c = find_mut(s, id);
    if (!c) return;
    c->alt_ft = 0;
    if (record) s.landed.push_back({id, uint16_t(std::clamp(fell_ft, 0, 0xFFFF))});
    const int dice = std::min(fell_ft / 10, 20);
    if (c->dead || dice <= 0) return;
    if (!s.modifiers.empty() && !is_incapacitated(*c))   // Phase 2.3 Enhance Ability (Cat's Grace): no damage, so not prone
        for (const auto& m : s.modifiers)
            if (!m.possession_held && m.target == id && m.spec.fall_guard_ft != 0 && fell_ft <= int(m.spec.fall_guard_ft)) return;
    const int rolled = roll_dice(s.rng, DiceExpr{uint8_t(dice), 6, 0});
    const DamageApplied d = apply_damage(*c, int16_t(rolled), DamageType::Bludgeoning, 0);
    damage_creature(s, *c, d, false, ev, nullptr, nullptr);
    Combatant* t = find_mut(s, id);
    if (t && !t->dead && d.dealt > 0 && !t->has(Condition::Prone) && !immune_to(s, *t, Condition::Prone)) {
        add_condition(*t, Condition::Prone);
        emit(ev, EventKind::ConditionAdded, id, 0, int32_t(Condition::Prone));
    }
}
// SRD 5.1: a flying creature knocked prone, with its speed reduced to 0 or deprived of its fly speed falls, unless it can
// hover or is held aloft by magic (a granted fly speed). `before` (the state when the step began) detects a lost fly speed.
// True when someone fell.
bool fall_check(EncounterState& s, const EncounterState* before, std::vector<Event>& ev) {
    std::vector<CombatantId> due;
    for (const auto& c : s.combatants) {
        if (c.alt_ft <= 0 || c.hover) continue;
        bool falls = c.fly_speed() > 0 && c.granted_fly_ft == 0 && (c.has(Condition::Prone) || mode_speed(s, c, 1) <= 0);
        if (!falls && c.fly_speed() == 0 && before)
            if (const Combatant* b = find(*before, c.id)) falls = b->fly_speed() > 0;
        if (falls) due.push_back(c.id);
    }
    for (CombatantId id : due)
        if (const Combatant* c = find(s, id)) land_fall(s, id, c->alt_ft, ev, true);
    return !due.empty();
}

// What the Hit / Crit triggers of one attack contribute: damage dice rolled with the attack, and synthetic
// save_condition / apply_condition effects applied after the damage (spell ids resolved with resolve_effect).
struct HitRiderPiece { DiceExpr dice; DamageType type; bool same_as_weapon; };
struct HitRiders { std::vector<HitRiderPiece> pieces; std::vector<uint32_t> after; };

// C-PG: a hit-position BonusAttack (if_target_prone) grants only on the turn body's own weapon hit, while the bonus
// action is free and the index names an attack. The same guards as effect_applies' BonusAttack arm, for a hit.
bool hit_effect_ok(const EncounterState& s, const Combatant& owner, const RiderEffect& e, bool is_spell) {
    switch (e.kind) {
    case RiderKind::ExtraDamage: return true;
    case RiderKind::SaveCondition: case RiderKind::ApplyCondition: {
        const SpellDef* d = spell_def(s, e.spell_id);
        return d && d->kind == (e.kind == RiderKind::SaveCondition ? SpellEffectKind::Save : SpellEffectKind::ApplyCondition);
    }
    case RiderKind::Effect: return spell_def(s, e.spell_id) != nullptr;   // 7.2zb forced_move / apply_modifier riders
    case RiderKind::BonusAttack:
        return e.if_target_prone && !is_spell && !owner.dead && owner.id == turn_body(s) && s.budget.bonus_action &&
               e.value >= 0 && std::size_t(e.value) < owner.attacks.size();
    default: return false;
    }
}

// Slot levels at which the Spend effect of `tr` can be paid now (empty: it cannot). A trigger without a slot spend
// yields {0} (one option, no slot). Pool spends are checked here; the pool is charged when the trigger applies.
std::vector<uint8_t> spend_levels(const EncounterState& s, const Combatant& a, const Trigger& tr) {
    const RiderEffect* sp = nullptr;
    for (const RiderEffect& e : tr.effects) if (e.kind == RiderKind::Spend) { sp = &e; break; }
    if (!sp) return {0};
    if (sp->slot == 0) {   // pool: no registered row = unlimited (like pool-limited actions)
        const uint16_t cost = sp->value > 0 ? uint16_t(sp->value) : uint16_t(1);
        if (find_pool(s, a.id, sp->pool) && !can_spend(s, a.id, sp->pool, cost)) return {};
        return {0};
    }
    std::vector<uint8_t> out;
    const uint8_t lo = sp->slot == 10 ? uint8_t(1) : sp->slot, hi = sp->slot == 10 ? uint8_t(9) : sp->slot;
    for (uint8_t L = lo; L <= hi; ++L) if (has_slot(a, L)) out.push_back(L);
    return out;
}

// Fires every Hit / Crit trigger of `a` whose predicates hold, whose limit allows it and whose cost can be paid.
// choice auto: applies at once (a slot spend takes the lowest affordable level). choice ask: opens a HitRider window
// with the attacker as reactor (free options: one per affordable slot level, ascending; option 0 is what Auto takes);
// declining emits FeatureTriggered c = 2 and costs nothing. Applying emits FeatureTriggered (actor = owner,
// target = the creature hit, a = trigger id, b = TriggerOn, c = 1) in trigger order. No triggers: no events, no rng.
HitRiders fire_hit_triggers(EncounterState& s, Ctx& ctx, Combatant& a, Combatant& t, const Attack& atk,
                            bool is_spell, RollMode mode, bool ally_near, bool crit, const D20Roll& roll,
                            std::vector<Event>& ev) {
    HitRiders out;
    if (a.triggers.empty()) return out;
    TrigCtx x; x.atk = &atk; x.is_spell = is_spell; x.mode = mode; x.ally = ally_near; x.crit = crit; x.types = bit(atk.type);
    x.bonus_attack = ctx.bonus_attack_id;
    x.charge_ft = ctx.depth == 0 ? ctx.charge_ft : 0;   // C-CHG ChargedStraight: the action's own attack, not a reaction's
    const uint32_t turn_stamp = uint32_t(s.round) << 16 | s.turn_index;
    if (a.trigger_turn_stamp != turn_stamp) { a.trigger_turn_stamp = turn_stamp; a.trigger_turn_mask = 0; }
    if (a.trigger_round_stamp != s.round) { a.trigger_round_stamp = s.round; a.trigger_round_mask = 0; }
    for (std::size_t i = 0; i < a.triggers.size() && i < 32; ++i) {
        const Trigger& tr = a.triggers[i];
        if (tr.choice == 2) continue;                                  // never
        if (!(tr.on == TriggerOn::Hit || (tr.on == TriggerOn::Crit && crit))) continue;
        const uint32_t m = uint32_t(1) << i;
        if (tr.limit == TriggerLimit::OncePerTurn && (a.trigger_turn_mask & m)) continue;
        if (tr.limit == TriggerLimit::OncePerRound && (a.trigger_round_mask & m)) continue;
        if (trigger_recharging(s, a, tr)) continue;   // EC deferred monsters (flagged): usage recharge
        bool any = false;
        for (const RiderEffect& e : tr.effects) if (hit_effect_ok(s, a, e, is_spell)) any = true;
        if (ctx.grapple_instead) {   // Tier-A §27: no damage, so extra_damage riders do not fire; the others still do
            any = false;
            for (const RiderEffect& e : tr.effects) if (hit_effect_ok(s, a, e, is_spell) && e.kind != RiderKind::ExtraDamage) any = true;
        }
        if (!any) continue;                                            // no hit effect: other kinds do not fire here
        bool ok = true, failed_save = false;
        for (const Predicate& p : tr.when)
            if (!predicate_holds(s, a, t, x, p, ev, failed_save)) { ok = false; break; }
        if (!ok) continue;
        const std::vector<uint8_t> levels = spend_levels(s, a, tr);
        if (levels.empty()) continue;                                  // cannot pay
        uint8_t level = levels[0];
        int picked = -1;   // 7.2zb pick_one: the chosen effect index (auto: the first applicable)
        if (tr.pick_one)
            for (std::size_t k = 0; k < tr.effects.size(); ++k)
                if (tr.effects[k].kind != RiderKind::Spend && hit_effect_ok(s, a, tr.effects[k], is_spell)) { picked = int(k); break; }
        if (tr.choice == 1) {                                          // ask: HitRider window, the attacker decides
            if (a.dead || a.reaction_policy[std::size_t(ReactionTrigger::HitRider)] == ReactionPolicy::Never) continue;
            std::vector<ReactionOption> opts;
            if (tr.pick_one) {   // 7.2zb: one option per effect (slot_level = 1 + effect index)
                for (std::size_t k = 0; k < tr.effects.size() && k < 255; ++k)
                    if (tr.effects[k].kind != RiderKind::Spend && hit_effect_ok(s, a, tr.effects[k], is_spell))
                        opts.push_back(ReactionOption{uint8_t(i), ReactionOptionKind::Rider, 0, tr.id, uint8_t(k + 1), false});
            } else
            for (uint8_t L : levels) opts.push_back(ReactionOption{uint8_t(i), ReactionOptionKind::Rider, 0, tr.id, L, false});
            ReactionWindow w = new_window(s, ctx, ReactionTrigger::HitRider, a.id);
            w.target = t.id; w.attack_total = roll.total; w.attack_natural = roll.natural;
            ++s.next_window_seq;
            emit(ev, EventKind::ReactionWindowOpened, a.id, t.id, int32_t(w.trigger), int32_t(w.seq));
            const ReactionDecision d = poll(s, ctx, w, a, opts, ev, true);
            if (!d.react) {
                emit(ev, EventKind::FeatureTriggered, a.id, t.id, int32_t(tr.id), int32_t(tr.on), 2);
                continue;
            }
            if (tr.pick_one) picked = int(opts[d.option].slot_level) - 1;
            else level = opts[d.option].slot_level;
        }
        for (const RiderEffect& e : tr.effects) {                      // pay
            if (e.kind != RiderKind::Spend) continue;
            if (e.slot != 0) spend_slot(a, level);
            else {
                const uint16_t cost = e.value > 0 ? uint16_t(e.value) : uint16_t(1);
                if (find_pool(s, a.id, e.pool) && spend_pool(s, a.id, e.pool, cost))
                    emit(ev, EventKind::ResourceSpent, a.id, 0, int32_t(e.pool), cost, find_pool(s, a.id, e.pool)->cur);
            }
            break;
        }
        expend_trigger(s, a, tr);   // EC deferred monsters (flagged)
        if (tr.limit == TriggerLimit::OncePerTurn) a.trigger_turn_mask |= m;
        if (tr.limit == TriggerLimit::OncePerRound) a.trigger_round_mask |= m;
        emit(ev, EventKind::FeatureTriggered, a.id, t.id, int32_t(tr.id), int32_t(tr.on), 1);
        for (std::size_t k = 0; k < tr.effects.size(); ++k) {
            const RiderEffect& e = tr.effects[k];
            if (!hit_effect_ok(s, a, e, is_spell)) continue;
            if (tr.pick_one && int(k) != picked) continue;
            if (ctx.grapple_instead && e.kind == RiderKind::ExtraDamage) continue;
            if (e.kind == RiderKind::BonusAttack) {   // C-PG: grant now, bound to the creature just hit; queue nothing
                s.budget.bonus_attack_grant = uint8_t(e.value + 1);
                s.budget.bonus_attack_target = t.id;
            } else if (e.kind == RiderKind::ExtraDamage) {
                out.pieces.push_back({e.dice, e.type, e.same_as_weapon});
                if (e.vs_types & bit(t.creature_type)) out.pieces.push_back({e.vs_dice, e.type, e.same_as_weapon});   // 7.2y bonus_vs
                if (e.slot_dice.count > 0 && level > e.slot_base)      // scale.per_slot_level: +add_dice per level above base
                    out.pieces.push_back({DiceExpr{uint8_t(e.slot_dice.count * (level - e.slot_base)), e.slot_dice.sides, 0},
                                          e.type, e.same_as_weapon});
            } else out.after.push_back(e.spell_id);
        }
    }
    return out;
}

bool while_held_disadvantage(const EncounterState& s, CombatantId id) {
    for (const auto& e : s.effects) if (e.target == id && e.while_held) return true;
    return false;
}

// 7.2zh Branding Smite: the brand makes the target visible and ends Invisible effects on it (and that caster's
// concentration once nothing of the spell remains).
void reveal_branded(EncounterState& s, Combatant& t, std::vector<Event>& ev) {
    std::vector<std::pair<uint32_t, CombatantId>> ended;
    for (std::size_t i = 0; i < s.effects.size();) {
        const ActiveSpellEffect& e = s.effects[i];
        if (e.target == t.id && !e.no_condition && e.condition == Condition::Invisible) {
            ended.push_back({e.spell_id, e.caster});
            end_effect(s, i, ev);
        } else ++i;
    }
    if (t.has(Condition::Invisible)) {
        remove_condition(t, Condition::Invisible);
        emit(ev, EventKind::ConditionRemoved, t.id, 0, int32_t(Condition::Invisible));
    }
    for (const auto& k : ended) {
        Combatant* c = find_mut(s, k.second);
        if (!c || c->concentration_spell != k.first) continue;
        bool left = zone_alive(s, k.second, k.first);
        for (const auto& e : s.effects) left = left || (e.spell_id == k.first && e.caster == k.second);
        for (const auto& m : s.modifiers) left = left || (m.spec.source == k.first && m.caster == k.second);
        for (const auto& w : s.summon_weapons) left = left || (w.concentration && w.spell_id == k.first && w.owner == k.second);
        if (!left) end_concentration(s, k.second, ev);
    }
}

// The oldest pending Branding Smite on `attacker` was rolled into this hit. A reveal or a dim radius stays on the
// target for the remaining duration; otherwise the charge ends (and concentration with it, once nothing remains).
void settle_weapon_smite(EncounterState& s, Combatant& attacker, Combatant& target, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.effects.size(); ++i) {
        ActiveSpellEffect& e = s.effects[i];
        if (!e.smite_pending || e.caster != attacker.id) continue;
        const uint32_t spell = e.spell_id;
        const CombatantId caster = e.caster;
        const bool brand = e.smite_reveal || e.smite_dim_ft > 0;
        const bool do_reveal = e.smite_reveal;
        if (brand) {
            e.smite_pending = false;
            e.smite_brand = true;
            e.target = target.id;
            if (do_reveal) reveal_branded(s, target, ev);
        } else {
            end_effect(s, i, ev);
            bool left = zone_alive(s, caster, spell);
            for (const auto& o : s.effects) left = left || (o.caster == caster && o.spell_id == spell);
            for (const auto& m : s.modifiers) left = left || (m.caster == caster && m.spec.source == spell);
            for (const auto& w : s.summon_weapons) left = left || (w.concentration && w.spell_id == spell && w.owner == caster);
            Combatant* c = find_mut(s, caster);
            if (!left && c && c->concentration_spell == spell) end_concentration(s, caster, ev);
        }
        return;
    }
}

bool do_attack(EncounterState& s, Ctx& ctx, Combatant& a, Combatant& t, const Attack& atk,
               bool within_5ft, std::vector<Event>& ev, bool ranged_disadvantage,
               uint32_t spell_id, bool ally_near_target, const DiceExpr* damage_override, bool two_handed_grip) {
    if (spell_id == 0 && !s.effects.empty()) {   // 7.2zf Shillelagh / Magic Weapon: attack with the imbued copy
        Attack imb;
        if (imbued_attack(s, a, atk, imb))
            return do_attack(s, ctx, a, t, imb, within_5ft, ev, ranged_disadvantage, spell_id, ally_near_target, damage_override, two_handed_grip);
    }
    // B4: a possessed body re-derives with proficient = false. A printed total with no split does not roll.
    if (spell_id == 0 && a.possessed_by != 0 && atk.pb_in_to_hit > 0) {
        Attack stripped = atk;
        stripped.to_hit = int8_t(std::clamp(int(atk.to_hit) - int(atk.pb_in_to_hit), -128, 127));
        stripped.pb_in_to_hit = 0;
        return do_attack(s, ctx, a, t, stripped, within_5ft, ev, ranged_disadvantage, spell_id, ally_near_target, damage_override, two_handed_grip);
    }
    if (spell_id == 0 && a.possessed_by != 0 && atk.pb_in_to_hit < 0) return false;
    for (std::size_t di = 0; di < s.effects.size(); ++di) {   // 7.2zf Mirror Image: the d20 only when duplicates can fool it
        ActiveSpellEffect& de = s.effects[di];
        if (de.target != t.id || de.duplicates == 0 || &a == &t) continue;
        const SpellDef* dd = spell_def(s, de.spell_id);
        if (!dd) break;
        if (!fooled_by_illusion(s, a, t, dd->duplicates.exempt_senses)) continue;
        const int d20 = roll_d20(s.rng, 0, RollMode::Normal).natural;
        const bool redirected = d20 >= int(dd->duplicates.thresholds[std::size_t(de.duplicates - 1)]);
        emit(ev, EventKind::FeatureTriggered, t.id, a.id, int32_t(de.spell_id), d20, int32_t(redirected));
        if (!redirected) break;
        // The attack targets a duplicate: one roll vs its AC (base + the caster's ability modifier); a hit destroys it, no damage.
        const int dup_ac = int(dd->duplicates.ac_base) + modifier(t.abilities, dd->duplicates.ac_ability);
        const D20Roll r = roll_d20(s.rng, int(atk.to_hit) + modifier_flat(s, a.id, ModStat::AttackRoll) +
                                   (spell_id != 0 ? 0 : attack_drain_delta(a, atk, false)) +
                                   (spell_id != 0 ? 0 : atk.ranged ? int(a.attack_bonus_ranged) : int(a.attack_bonus_melee)), RollMode::Normal);
        const bool dhit = r.natural == 20 || (r.natural != 1 && int(r.total) >= dup_ac);
        emit(ev, EventKind::AttackResolved, a.id, t.id, r.natural, r.total, int32_t(dhit) | 4);   // c bit 2: against a duplicate
        if (dhit && --de.duplicates == 0) end_effect(s, di, ev);
        return false;
    }
    bool adv = false;
    if (a.helped_vs == t.id) { adv = true; a.helped_vs = 0; a.helped_by = 0; }
    if (t.reckless_active) adv = true;   // Reckless Attack: attacks against it have advantage
    const bool gaze_dis = a.gaze_averted && !t.gazes.empty();   // Petrifying Gaze: eyes averted, the gazer is unseen
    if (t.squeezing) adv = true;                                  // SRD Squeezing: attacks against it have advantage
    if (t.gaze_averted && !a.gazes.empty()) adv = true;         // ... and the gazer is an unseen attacker to it
    if (a.reckless_active && !atk.ranged && spell_id == 0 &&
        !(atk.finesse && modifier(a.abilities, Ability::Dex) > modifier(a.abilities, Ability::Str))) adv = true;   // Str melee
    const int drain_before = int(t.hp) + int(t.temp_hp);   // Life Drain: damage taken by this hit
    if (a.stealth_total > 0) { adv = true; a.stealth_total = 0; }   // unseen attacker; now revealed
    bool unseen_target = false;
    if (s.hooks.sight_facts) {   // 7.2x: unseen attackers and targets (start-of-step sight); attacking reveals the attacker
        if (!sight(s, t.id, a.id).can_see || is_hidden_from(s, a.id, t.id)) adv = true;
        const Sight at = sight(s, a.id, t.id);
        if (!at.can_see || is_hidden_from(s, t.id, a.id)) unseen_target = true;
        if (sunlight_disadvantage(a.sunlight_sensitive, at)) unseen_target = true;   // SRD Sunlight Sensitivity: the attacker in sunlight (§73)
    }
    if (!s.hidden.empty())
        s.hidden.erase(std::remove_if(s.hidden.begin(), s.hidden.end(), [&](const EncounterState::Hidden& h) { return h.who == a.id; }),
                       s.hidden.end());
    // 7.2t: cover from sim. Total: no attack at all (validation refuses it; this guards OA / Ready / reaction attacks)
    const Cover cov = cover_of(s, a.id, t.id, false, spell_id, ctx.has_cover_origin, ctx.cover_x, ctx.cover_y);
    if (cov == Cover::Total) return false;
    AttackContext actx;
    actx.cover_ac_bonus = int8_t(cover_bonus_for(cov, spell_id != 0 ? spell_def(s, spell_id) : nullptr));
    actx.target_within_5ft = within_5ft;
    actx.ally_near_target = ally_near_target;
    actx.ranged = atk.ranged;
    actx.mode = adv ? RollMode::Advantage : RollMode::Normal;
    const bool protected_by_ally = ally_attacked_window(s, ctx, a, t, atk.ranged, spell_id, ev);   // Protection-style reactions
    actx.wearer_ac_bonus = int8_t(std::clamp(wearer_shield_window(s, ctx, a, t, atk.ranged, ev), 0, 2));   // §54, this attack only, at most +2
    const bool heat_dis = while_held_disadvantage(s, a.id);   // 7.2zh Heat Metal: attack rolls, weapon and spell
    bool armor_dis = false;
    if (spell_id == 0 && nonproficient_armor(a)) {
        const int code = attack_ability_code(atk, false);
        armor_dis = code == int(Ability::Str) || code == int(Ability::Dex) || code == kAttackAbilityFinesse;
    }
    actx.extra_disadvantage = (ranged_disadvantage && atk.ranged) || weapon_disadvantage(a, atk, within_5ft) || protected_by_ally || gaze_dis || a.squeezing || unseen_target || heat_dis || armor_dis;   // combined with conditions in one place
    if (!s.modifiers.empty()) {   // timed modifiers (row 12): sources merged into the one advantage/disadvantage resolution
        bool attackers_dis = false, attackers_adv = false;
        for (auto& m : s.modifiers) {   // `when` scope of roll-time modifiers (follow-up): gate the ones that do not hold
            m.gated = false;
            if (m.possession_held) { m.gated = true; continue; }   // a class feature suspended for the possession
            if (m.spec.on_next_turn && !m.zi_armed) { m.gated = true; continue; }   // 7.2zi True Strike: not until the caster's next turn
            if (m.spec.mark_scope != 0 && m.spec.stat == ModStat::AttackRoll && m.target == a.id && m.mark != t.id) {
                m.gated = true; continue;   // 7.2zi: advantage and consume only against the marked creature
            }
            if (m.spec.applies_to == ModAppliesTo::Attackers) {   // 7.2zd: a row on the attacked creature, never its own rolls
                m.gated = true;
                if (m.target == t.id && m.spec.stat == ModStat::AttackRoll &&
                    (m.spec.from_types == 0 || (m.spec.from_types & bit(a.creature_type)) != 0)) {
                    if (m.spec.mode == RollMode::Disadvantage) attackers_dis = true;
                    else if (m.spec.mode == RollMode::Advantage) attackers_adv = true;
                }
                continue;
            }
            if (m.spec.exempt_senses != 0 && m.target == t.id && m.spec.stat == ModStat::AttacksAgainst &&
                !fooled_by_illusion(s, a, t, m.spec.exempt_senses)) { m.gated = true; continue; }   // 7.2zg Blur
            if (m.weapon != 0 && m.target == a.id && (spell_id != 0 || !wields(a, m, atk))) { m.gated = true; continue; }   // 7.2y
            if (m.target == a.id && m.spec.stat == ModStat::AttackRoll && (m.spec.scope != 0 || m.spec.scope_ability != 0) &&
                (spell_id != 0 || (m.spec.scope == 1 && atk.ranged) || (m.spec.scope == 2 && !atk.ranged) ||
                 (m.spec.scope_ability != 0 && m.spec.scope_ability != scope_ability_of(a, atk)))) { m.gated = true; continue; }   // 7.2z
            if (m.spec.when.empty()) continue;
            Combatant* owner = nullptr; const Combatant* subject = nullptr;
            if (m.spec.stat == ModStat::AttackRoll && m.target == a.id) { owner = &a; subject = &t; }
            else if ((m.spec.stat == ModStat::AttacksAgainst || m.spec.stat == ModStat::Ac) && m.target == t.id) { owner = &t; subject = &a; }
            if (!owner) continue;
            TrigCtx x; x.atk = &atk; x.is_spell = spell_id != 0; x.mode = actx.mode; x.ally = ally_near_target;
            x.mod_caster = m.caster; x.charge_ft = ctx.depth == 0 ? ctx.charge_ft : 0;
            m.gated = !when_ok(s, *owner, *subject, x, m.spec.when);
        }
        bool madv = false, mdis = false;
        mod_modes(s, a.id, ModStat::AttackRoll, -1, madv, mdis);
        mod_modes(s, t.id, ModStat::AttacksAgainst, -1, madv, mdis);
        madv = madv || attackers_adv; mdis = mdis || attackers_dis;   // 7.2zd Protection from Evil and Good
        if (is_outlined(s, t.id) && !a.has(Condition::Blinded) && sight(s, a.id, t.id).can_see) madv = true;   // 7.2zg outlined
        actx.target_outlined = is_outlined(s, t.id); actx.attacker_outlined = is_outlined(s, a.id);
        if (madv) actx.mode = RollMode::Advantage;
        if (mdis) actx.extra_disadvantage = true;
        actx.cover_ac_bonus = int8_t(std::clamp(int(actx.cover_ac_bonus) + modified_ac_bonus(s, t.id), -128, 127));
    }
    const RollMode atk_mode = attack_roll_mode(a, t, actx);
    D20Roll roll = roll_d20(s.rng, int(atk.to_hit) + modifier_flat(s, a.id, ModStat::AttackRoll) +
                                (spell_id != 0 ? 0 : attack_drain_delta(a, atk, false)) +   // Strength Drain (0 unless reduced)
                                (spell_id != 0 ? 0 : atk.ranged ? int(a.attack_bonus_ranged) : int(a.attack_bonus_melee)), atk_mode);
    if (a.reroll_ones & 1) reroll_natural_one(s.rng, roll);   // Lucky
    if (!s.modifiers.empty()) {
        roll.total = int16_t(roll.total + mod_roll(s, a.id, ModStat::AttackRoll, -1));
        consume_modifiers(s, 1, a.id, 3, ev);   // True Strike: spent by this attack roll
        consume_modifiers(s, 2, t.id, 3, ev);   // Guiding Bolt: spent by this attack roll against the target
        for (auto& m : s.modifiers) m.gated = false;
    }
    bool crit = false;
    if (roll.natural != 20 && roll.natural != 1) {   // Cutting Words-style subtraction, before hit or miss
        const int tac = attack_target_ac(t, actx);
        if (const int chg = roll_window(s, ctx, a, t.id, kRollAttack, roll.total, tac, atk.ranged, spell_id, ev)) roll.total = int16_t(roll.total + chg);
    }
    const int crit_min = spell_id != 0 ? 20 : int(a.crit_min);   // Improved Critical: weapon attacks only
    bool hit = evaluate_hit(roll, t, actx, crit, crit_min);
    if (ctx.guess_miss) { hit = false; crit = false; ctx.guess_miss = false; }   // 7.2x: wrong tile guessed
    if (hit) {
        ReactionWindow w = new_window(s, ctx, ReactionTrigger::BeingHit, a.id);
        w.target = t.id; w.attack_total = roll.total; w.attack_natural = roll.natural;
        w.target_ac = int16_t(attack_target_ac(t, actx));
        w.spell_id = spell_id;
        w.ranged = atk.ranged;   // §80: Parry is melee_only. A ranged attack does not offer it.
        // Auto only spends the reaction when option 0 would turn the hit into a miss.
        auto would_miss = [&](const ReactionOption& o) {
            return o.kind == ReactionOptionKind::AcBonus && roll.natural != 20 &&
                   roll.total < int(w.target_ac) + o.ac_bonus;
        };
        int8_t parry_ac = 0;
        if (being_hit_window(s, ctx, a, t, w, ev, would_miss, &parry_ac)) {
            if (parry_ac != 0) actx.self_ac_bonus = parry_ac;   // this attack only; reaction_ac_bonus stays
            hit = evaluate_hit(roll, t, actx, crit, crit_min);
        }
    }
    if (hit && within_5ft && (t.has(Condition::Paralyzed) || t.has(Condition::Unconscious))) crit = true;
    std::optional<DamagePiece> smite_piece;   // 7.2zh: extra dice of the oldest pending weapon smite, crit doubles them
    if (hit && spell_id == 0)
        for (const auto& e : s.effects)
            if (e.smite_pending && e.caster == a.id) {
                smite_piece = DamagePiece{int16_t(std::max(0, roll_dice(s.rng, e.damage, crit))), e.damage_type};
                break;
            }
    const bool chose_grab = hit && ctx.grapple_instead && spell_id == 0;   // Tier-A §27: c bit 3 (8), the choice
    const bool grab_only = chose_grab || (hit && spell_id == 0 && atk.grapple_no_damage);   // B5: always, no choice bit
    emit(ev, EventKind::AttackResolved, a.id, t.id, roll.natural, roll.total,
         int32_t(hit) | (int32_t(crit) << 1) | (int32_t(chose_grab) << 3));
    if (side_of(s, t) != side_of(s, a) && !s.modifiers.empty()) mark_fought(s, a.id);   // 7.2z ends_early: attacked a hostile
    if (spell_id != 0) {   // 7.2zi hit_only: the roll and the hit stand; no damage dice and no hit points (riders still see the hit)
        if (const SpellDef* sd = spell_def(s, spell_id); sd && sd->hit_only) {
            if (!s.effects.empty()) end_on_own_action(s, a.id, kEndsOnAttack, ev);
            return hit;
        }
    }
    if (grab_only) {   // Tier-A §27 / B5: no damage roll (a crit too), no damage, no concentration save. The choice sets c & 8;
                       // no_damage does not. The sim grapples a no_damage hit on the hit bit; a choice only when c & 8.
        // On-hit riders that do not deal damage still fire (save / apply condition); damage-keyed ones (drain, curse, Strength
        // Drain, smite) do not.
        const HitRiders riders = fire_hit_triggers(s, ctx, a, t, atk, false, atk_mode, ally_near_target, crit, roll, ev);
        for (uint32_t sid : riders.after) {
            if (t.dead) break;
            if (const SpellDef* d = spell_def(s, sid)) resolve_spell(s, ctx, a, *d, 0, std::vector<Combatant*>{&t}, within_5ft, ev);
        }
        if (!s.effects.empty()) end_on_own_action(s, a.id, kEndsOnAttack, ev);
        return hit;
    }
    const TrigSrc tsrc{&a, &atk, spell_id != 0, atk_mode, ally_near_target};
    // 7.2zi Ray of Enfeeblement: each component of a Strength weapon attack is halved, round down, before the target's resistances.
    auto halve_piece = [&](int amt) {
        if (spell_id != 0 || amt <= 0 || s.modifiers.empty()) return amt;
        for (const auto& m : s.modifiers)
            if (!m.gated && m.target == a.id && m.spec.stat == ModStat::HalveWeaponDamage &&
                (m.spec.scope_ability == 0 || m.spec.scope_ability == scope_ability_of(a, atk)))
                return amt / 2;
        return amt;
    };
    if (hit) {
        // Triggers that fire on this hit (Sneak Attack-style): their FeatureTriggered events come before the damage
        // dice; extra_damage riders are rolled with the attack's damage so a crit doubles them.
        const HitRiders riders = fire_hit_triggers(s, ctx, a, t, atk, spell_id != 0, atk_mode, ally_near_target, crit, roll, ev);
        // EC swarm: the half-HP damage variant (only when authored)
        // Uses base max HP, not exhaustion-reduced max (Director ruling).
        const DiceExpr& wdice0 = damage_override ? *damage_override
                                : (atk.half_hp_damage.count > 0 && 2 * int(a.hp) <= int(a.hp_max)) ? atk.half_hp_damage : atk.damage;
        DiceExpr wdice = wdice0;   // Strength Drain (Lich ruling): the damage modifier change, 0 unless a score is reduced
        // damage_override is only the two-weapon off-hand without the style (dice, bonus 0). SRD 5.1 Two-Weapon Fighting: "You
        // don't add your ability modifier to the damage of the bonus attack, unless that modifier is negative." The effective
        // (possibly drained) modifier, added only when negative; otherwise the Strength Drain delta of the authored total.
        if (spell_id == 0 && damage_override)
            wdice.bonus = int16_t(int(wdice.bonus) + std::min(0, attack_ability_mod(a.abilities, attack_ability_code(atk, true))));
        else if (spell_id == 0) wdice.bonus = int16_t(int(wdice.bonus) + attack_drain_delta(a, atk, true));
        const bool gwf = a.great_weapon_fighting && spell_id == 0 && !atk.ranged &&
                         (has_property(atk, kWeaponTwoHanded) || (two_handed_grip && has_property(atk, kWeaponVersatile)));
        int dmg = gwf ? roll_dice_reroll_low(s.rng, wdice, crit, 2)
                      : (spell_id != 0 && ctx.empower > 0 ? roll_empowered(s.rng, wdice, crit, ctx.empower)
                                                          : roll_dice(s.rng, wdice, crit));
        dmg += roll_window(s, ctx, a, t.id, kRollDamage, dmg, 0, atk.ranged, spell_id, ev);   // 7.2za: the attack's damage roll
        if (dmg < 0) dmg = 0;
        std::vector<std::pair<int, DamageType>> modp;   // Damage modifiers (Rage): weapon attacks only; marked rows: any attack
        if (!s.modifiers.empty()) {
            for (const auto& m : s.modifiers) {
                if (m.possession_held || m.target != a.id || m.spec.stat != ModStat::Damage) continue;
                if (m.spec.mark_scope != 0 ? m.mark != t.id : spell_id != 0) continue;   // 7.2zc: a marked row: hits on the mark only
                if (m.weapon != 0 && !wields(a, m, atk)) continue;   // 7.2y: bound to another weapon
                if ((m.spec.scope == 1 && atk.ranged) || (m.spec.scope == 2 && !atk.ranged)) continue;
                if (m.spec.scope_ability != 0 && m.spec.scope_ability != scope_ability_of(a, atk)) continue;   // 7.2z Rage: Str
                if (!m.spec.when.empty()) {
                    TrigCtx x; x.atk = &atk; x.is_spell = spell_id != 0; x.mode = atk_mode; x.ally = ally_near_target; x.crit = crit;
                    x.types = bit(m.spec.has_damage_type ? m.spec.damage_type : atk.type); x.charge_ft = ctx.depth == 0 ? ctx.charge_ft : 0;
                    if (!when_ok(s, a, t, x, m.spec.when)) continue;
                }
                int amt = m.spec.bonus;
                if (m.spec.die.count > 0) amt += m.spec.die_mult * roll_dice(s.rng, m.spec.die, crit);
                modp.push_back({std::max(0, amt), m.spec.has_damage_type ? m.spec.damage_type : atk.type});
            }
        }
        const std::size_t ev_before_damage = ev.size();   // Phase 2.3: the DamageDealt events of this hit
        const uint32_t tbit = bit(t.creature_type);   // 7.2y bonus_vs
        bool vs_any = (atk.vs_types & tbit) != 0;
        for (const DamagePart& p : atk.extra_damage) vs_any = vs_any || (p.vs_types & tbit) != 0;
        int typed_dealt = 0;   // batch 3: damage of atk.drain_damage_type after immunity / resistance / vulnerability
        auto note_typed = [&](const std::vector<DamagePiece>& ps) {
            if (atk.drain_damage_type < 0) return;
            for (const DamagePiece& p : ps)
                if (int(p.type) == atk.drain_damage_type) typed_dealt += zone_apply_damage(s, t, p.amount, p.type, atk.qualifiers).dealt;
        };
        // Phase 3 Bestow Curse option 4: the attacker's extra 1d8 necrotic against a target it cursed (crit doubles it)
        std::vector<DamagePiece> curse_parts;
        if (!s.modifiers.empty()) curse_extra_damage(s, a.id, t, crit, curse_parts);
        const bool cursed_extra = !curse_parts.empty();
        if (!riders.pieces.empty() || !modp.empty() || vs_any || cursed_extra) {
            std::vector<DamagePiece> parts{{int16_t(dmg), atk.type}};
            if (atk.vs_types & tbit) parts.push_back({int16_t(std::max(0, roll_dice(s.rng, atk.vs_dice, crit))), atk.type});
            for (const DamagePart& p : atk.extra_damage) {
                parts.push_back({int16_t(std::max(0, roll_dice(s.rng, p.dice, crit))), p.type});
                if (p.vs_types & tbit) parts.push_back({int16_t(std::max(0, roll_dice(s.rng, p.vs_dice, crit))), p.type});
            }
            for (const HitRiderPiece& r : riders.pieces)
                parts.push_back({int16_t(std::max(0, roll_dice(s.rng, r.dice, crit))), r.same_as_weapon ? atk.type : r.type});
            for (const auto& mp : modp) parts.push_back({int16_t(mp.first), mp.second});
            if (smite_piece) parts.push_back(*smite_piece);
            for (auto& p : parts) p.amount = int16_t(halve_piece(p.amount));
            for (const auto& p : curse_parts) parts.push_back(p);
            note_typed(parts);
            damage_creature(s, t, zone_apply_damage_parts(s, t, parts, atk.qualifiers), crit, ev, &tsrc, &ctx);
        } else if (atk.extra_damage.empty() && !smite_piece && !cursed_extra) {
            note_typed({{int16_t(halve_piece(dmg)), atk.type}});
            damage_creature(s, t, zone_apply_damage(s, t, int16_t(halve_piece(dmg)), atk.type, atk.qualifiers), crit, ev, &tsrc, &ctx);
        } else {   // multi-component hit: one DamageDealt carrying the per-type-modified sum
            std::vector<DamagePiece> parts{{int16_t(dmg), atk.type}};
            for (const DamagePart& p : atk.extra_damage)
                parts.push_back({int16_t(std::max(0, roll_dice(s.rng, p.dice, crit))), p.type});
            if (smite_piece) parts.push_back(*smite_piece);
            for (auto& p : parts) p.amount = int16_t(halve_piece(p.amount));
            for (const auto& p : curse_parts) parts.push_back(p);
            note_typed(parts);
            damage_creature(s, t, zone_apply_damage_parts(s, t, parts, atk.qualifiers), crit, ev, &tsrc, &ctx);
        }
        if (atk.heal_half_typed && !a.dead) {   // Phase 2.3 Vampiric Touch: half the necrotic damage dealt, rounded down
            // The DamageDealt events on the target carry the damage after immunity / resistance / vulnerability and after a
            // reduce-damage reaction (and a Bound transfer). SRD 5.1: no cap at the hit points the target had left.
            int dealt = 0;
            for (std::size_t i = ev_before_damage; i < ev.size(); ++i)
                if (ev[i].kind == EventKind::DamageDealt && ev[i].target == t.id) dealt += int(ev[i].a);
            // Other damage types in the same hit (riders) are not the spell's necrotic damage: bound by typed_dealt.
            const int necrotic = std::min(std::max(0, dealt), typed_dealt);
            const int amt = necrotic / 2;
            if (amt > 0) {
                auto h = heal_hp(s, a, int16_t(amt));
                commit_healing(a, h);
                emit(ev, EventKind::Healed, a.id, a.id, h.healed, h.hp_after, h.from_zero);
            }
        }
        if (atk.drain_max_hp && !t.dead) {
            const int lost = drain_before - (int(t.hp) + int(t.temp_hp));
            const int amt = atk.drain_damage_type >= 0 ? std::min(lost, typed_dealt) : lost;   // a reaction may have reduced it
            const int16_t red0 = t.hp_max_reduction;
            life_drain(s, t, amt, atk.drain_save_dc, a.id, ev);
            const int reduced = int(t.hp_max_reduction) - int(red0);   // 0 after a successful save
            if (atk.drain_heal_self && amt > 0 && (reduced > 0 || t.dead) && !a.dead) {   // "regains hit points equal to that amount"
                auto h = heal_hp(s, a, int16_t(amt));
                commit_healing(a, h);
                emit(ev, EventKind::Healed, a.id, a.id, h.healed, h.hp_after, h.from_zero);
            }
        }
        if (atk.curse_no_regain_dc > 0 && !t.dead && !t.no_regain_hp) {   // batch 3 mummy rot: an already cursed target rolls no save
            const SaveSource ssrc{false, 0, 0};
            auto r = save_roll(s, t, Ability::Con, atk.curse_no_regain_dc, RollMode::Normal, ev, &ssrc);
            emit(ev, EventKind::SavingThrowRolled, t.id, CombatantId(Ability::Con), r.roll.natural, r.roll.total, int32_t(r.success));
            if (!r.success) t.no_regain_hp = true;
        }
        if (atk.strength_drain.count > 0 && !t.dead)   // batch 3 shadow Strength Drain: after the damage, if it still stands
            strength_drain(t, std::max(0, roll_dice(s.rng, atk.strength_drain)), ev);
        for (uint32_t sid : riders.after) {   // save_condition / apply_condition riders: after the damage, if it still stands
            if (t.dead) break;
            if (const SpellDef* d = spell_def(s, sid)) resolve_spell(s, ctx, a, *d, 0, std::vector<Combatant*>{&t}, within_5ft, ev);   // 7.2zb: + extra effects
        }
        if (smite_piece) settle_weapon_smite(s, a, t, ev);   // 7.2zh: the charge is spent on this weapon hit
    }
    if (!s.effects.empty()) end_on_own_action(s, a.id, kEndsOnAttack, ev);   // 7.2zc Invisibility: after the attack resolves
    return hit;
}

// LeavingReach: polls hostile reactors before the mover leaves reach. Returns false if the move
// is stopped (mover dead, at 0 HP, or speed 0). `move` is the Move being resolved (mode and alt_to).
bool leaving_reach_window(EncounterState& s, Ctx& ctx, Combatant& mover, const ActionRequest& move, std::vector<Event>& ev) {
    ReactionWindow w = new_window(s, ctx, ReactionTrigger::LeavingReach, mover.id);
    // SRD 5.1 Flyby: no opportunity attack when it flies out of an enemy's reach. A fly leave is
    // move_mode 1: a horizontal fly, or a vertical alt_to that spends the fly speed. Walk, climb,
    // swim, and burrow still open the window. leaves_reach stays set.
    const bool horizontal_fly = move.move_mode == 1 && move.alt_to == 0;
    const bool vertical_fly = move.alt_to != 0 && move.move_mode == 1;
    const bool flies_out = mover.flyby && (horizontal_fly || vertical_fly);
    if (!may_open(s, w) || mover.disengaged || flies_out) return true;
    auto options_for = [&s, &mover](const Combatant& r) {
        std::vector<ReactionOption> opts;
        for (uint8_t i = 0; i < r.attacks.size(); ++i) {
            if (r.attacks[i].ranged || attack_locked(s, r.id, i, mover.id)) continue;
            if (!possession_attack_refusal(r, r.attacks[i]).empty()) continue;   // a printed total would burn the reaction and not roll
            opts.push_back({i, ReactionOptionKind::Attack});
        }
        return opts;
    };
    auto eligible = [&](const Combatant& r) {
        return r.id != mover.id && mover.possessing == 0 && side_of(s, r) != side_of(s, mover) && may_react(s, r, w.trigger) && in_range(s, w, r) &&
               !options_for(r).empty() && cover_of(s, r.id, mover.id, false, 0) != Cover::Total &&   // 7.2t: not offered
               plane_affect_refusal(r, mover).empty();   // B19: an opportunity attack does not cross planes
    };
    std::vector<CombatantId> cands;
    for (CombatantId id : initiative_ids(s)) if (eligible(*find_mut(s, id))) cands.push_back(id);
    bool opened = false;
    for (CombatantId rid : poll_order(s, cands)) {
        Combatant& r = *find_mut(s, rid);
        if (!eligible(r)) continue;   // re-check: earlier reactions can change eligibility
        auto opts = options_for(r);
        if (!opened) {
            opened = true; ++s.next_window_seq;
            emit(ev, EventKind::ReactionWindowOpened, mover.id, 0, int32_t(w.trigger), int32_t(w.seq));
        }
        auto d = poll(s, ctx, w, r, opts, ev);
        if (!d.react) continue;
        if (opts[d.option].uses_reaction) r.reaction_used = true;
        std::size_t from = ev.size();
        ++ctx.depth;
        do_attack(s, ctx, r, mover, r.attacks[opts[d.option].attack_index], true, ev);   // reach: within 5 ft
        --ctx.depth;
        mark_depth(ev, from, uint8_t(ctx.depth + 1));
        if (mover.dead || mover.hp <= 0 || effective_speed(mover) == 0) return false;
    }
    return true;
}

// SpellCast: polls hostile counters. Returns true if the spell was countered. A counter is itself a spell,
// so it opens a nested SpellCast window when allow_chain permits (counter the counter).
// SpellBook counters (Counterspell) spend the chosen slot; they succeed automatically if the slot
// level >= the spell's level, otherwise with a spellcasting ability check, DC counter_dc_base + level.
// Hook counters (option_id not in the SpellBook) are opaque, cast at level 3, and always succeed.
bool spell_cast_window(EncounterState& s, Ctx& ctx, Combatant& caster, uint32_t spell_id, uint8_t level,
                       CombatantId target, std::vector<Event>& ev) {
    ReactionWindow w = new_window(s, ctx, ReactionTrigger::SpellCast, caster.id);
    w.spell_id = spell_id; w.spell_level = level; w.target = target;
    if (!may_open(s, w)) return false;
    auto options_for = [&](const Combatant& r) {
        auto opts = spell_reaction_options(s, r, w, SpellEffectKind::Counter);
        if (s.hooks.spell_cast_options) {
            auto extra = s.hooks.spell_cast_options(s, w, r);
            opts.insert(opts.end(), extra.begin(), extra.end());
        }
        return opts;
    };
    auto eligible = [&](const Combatant& r) {
        return r.id != caster.id && side_of(s, r) != side_of(s, caster) && may_react(s, r, w.trigger) && in_range(s, w, r) &&
               !options_for(r).empty();
    };
    std::vector<CombatantId> cands;
    for (CombatantId id : initiative_ids(s)) if (eligible(*find_mut(s, id))) cands.push_back(id);
    bool opened = false;
    for (CombatantId rid : poll_order(s, cands)) {
        Combatant& r = *find_mut(s, rid);
        if (!eligible(r)) continue;
        auto opts = options_for(r);
        if (!opened) {
            opened = true; ++s.next_window_seq;
            emit(ev, EventKind::ReactionWindowOpened, caster.id, 0, int32_t(w.trigger), int32_t(w.seq));
        }
        auto d = poll(s, ctx, w, r, opts, ev);
        if (!d.react) continue;
        const ReactionOption o = opts[d.option];
        if (o.uses_reaction) r.reaction_used = true;
        const SpellDef* def = o.slot_level > 0 ? spell_def(s, o.option_id) : nullptr;
        const uint8_t clvl = def ? o.slot_level : 3;
        if (def) spend_slot(r, clvl);
        std::size_t from = ev.size();
        ++ctx.depth;
        emit(ev, EventKind::SpellCast, r.id, caster.id, int32_t(o.option_id), clvl);
        bool counter_countered = spell_cast_window(s, ctx, r, o.option_id, clvl, caster.id, ev);
        bool success = !counter_countered;
        if (success && def && level > clvl) {
            auto roll = roll_d20(s.rng, modifier(r.abilities, r.spellcasting_ability), check_roll_mode(r));
            success = roll.total >= int(def->counter_dc_base) + int(level);
            emit(ev, EventKind::SpellCheckRolled, r.id, caster.id, roll.natural, roll.total, int32_t(success));
        }
        if (!s.effects.empty()) end_on_own_action(s, r.id, kEndsOnCast, ev);   // 7.2zc: casting ends Invisibility
        --ctx.depth;
        mark_depth(ev, from, uint8_t(ctx.depth + 1));
        if (counter_countered) {
            emit(ev, EventKind::SpellCountered, r.id, 0, int32_t(o.option_id), clvl);
            continue;   // the counter failed; later reactors may still try
        }
        if (!success) continue;   // check failed: the spell goes on; later reactors may still try
        return true;    // spell countered
    }
    return false;
}

// ---- R-G11 zone triggers (docs/proposals/ZONES_AURAS.md §2.2) ----
TriggerOn zone_trigger_on(ZoneTrigger t) {
    switch (t) {
    case ZoneTrigger::Appear: return TriggerOn::ZoneAppear;
    case ZoneTrigger::Enter: return TriggerOn::ZoneEnter;
    case ZoneTrigger::StartTurn: return TriggerOn::ZoneStartTurn;
    case ZoneTrigger::EndTurn: return TriggerOn::ZoneEndTurn;
    case ZoneTrigger::MoveWithin: return TriggerOn::ZoneMoveWithin;
    }
    return TriggerOn::ZoneEnter;
}

// Is `c` affected by zone `z` at all: alive, not excluded, and not the owner of its own aura (§2.2).
bool zone_affects(const ActiveZone& z, const SpellDef& def, const Combatant& c) {
    if (c.dead) return false;
    if (def.zone.anchor == ZoneAnchor::Creature && c.id == z.owner) return false;
    return !std::binary_search(z.excluded.begin(), z.excluded.end(), c.id);
}

// One trigger row of zone `zone_id` for `who`. `hook_membership`: Appear / StartTurn / EndTurn ask hooks.zone_contains; the
// others come from sim's membership facts (a completely_within row still asks the hook for the whole footprint). Emits
// FeatureTriggered{owner, who, a = spell id, b = TriggerOn::Zone*, c = 0 saved / 1 no save / 3 failed}, then the save,
// damage and condition exactly as a Save / ApplyCondition effect would. Nothing is copied by pointer: damage can end the
// owner's concentration and with it the zone.
void zone_membership(EncounterState& s, Ctx* ctx, CombatantId who, const std::vector<uint32_t>& entered,
                     const std::vector<uint32_t>& left, const std::vector<uint32_t>& within, std::vector<Event>& ev);
void zone_row(EncounterState& s, Ctx* ctx, uint32_t zone_id, std::size_t row_index, CombatantId who, bool hook_membership,
              std::vector<Event>& ev, bool explicit_look = false) {
    const ActiveZone* zp = find_zone(s, zone_id);
    const SpellDef* def = zp ? spell_def(s, zp->spell_id) : nullptr;
    Combatant* t = find_mut(s, who);
    if (!zp || !def || !t || row_index >= def->zone.triggers.size() || !zone_affects(*zp, *def, *t)) return;
    if (zone_suppressed(s, *zp, *def)) return;   // D7: a feature aura whose owner is not conscious
    const ActiveZone z = *zp;
    const ZoneTriggerRow row = def->zone.triggers[row_index];
    if (row.own_turn_only && current_actor(s) != who) return;
    if (hook_membership || row.completely_within) {
        const bool in = s.hooks.zone_contains && s.hooks.zone_contains(s, zone_id, who, row.completely_within);
        // region 1 (Wall of Fire's end of turn): the damaging side counts too, for hook-answered rows
        const bool side = !in && hook_membership && row.region == 1 && s.hooks.zone_side_contains && s.hooks.zone_side_contains(s, zone_id, who);
        if (!in && !side) return;
    }
    const SpellEffect& e = row.effect;
    // A creature already held by this zone's "while in the zone" condition is not saved against it again (Web).
    if (row.while_in_zone && e.applies_condition)
        for (const auto& x : s.effects) if (x.zone_id == zone_id && x.target == who) return;
    if (row.success_immunity_hours != 0)   // batch 3 ghast Stench: immune to THIS owner's aura after a success (per source)
        for (const auto& im : s.aura_immunities)
            if (im.creature == who && im.source == z.owner && im.spell_id == z.spell_id && s.round < im.until_round) return;
    // B15 Horrific Appearance. These return before the once-per-turn mark, so a deferred avert row can still resolve
    // when AppearanceResponse looks. A creature already carrying this owner's effect is not saved again.
    if (row.creature_types != 0 && (row.creature_types & bit(t->creature_type)) == 0) return;
    if (const Combatant* owner_now = find(s, z.owner); owner_now && !plane_affect_refusal(*owner_now, *t).empty())
        return;   // B19: an aura does not reach the other plane (no save, no damage roll)
    if (row.must_see_source) {
        const Sight seen = sight(s, who, z.owner);
        if (!seen.can_see || seen.sense != Sense::Sight) return;
    }
    if (row.avert_eyes && std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
            return o.spell_id == z.spell_id && o.caster == z.owner && o.target == who; }))
        return;
    if (row.avert_eyes && !explicit_look) return;
    if (row.group != 0) {   // once per creature per zone per turn, per group (D2)
        const uint32_t now = turn_stamp(s);
        ActiveZone* zm = find_zone_mut(s, zone_id);
        for (const auto& f : zm->fired) if (f.creature == who && f.stamp == now && f.group == row.group) return;
        zm->fired.push_back(ZoneFired{who, now, row.group});
    }
    Combatant* owner = find_mut(s, z.owner);
    DiceExpr dice = e.dice;
    if (dice.count > 0 && z.slot_level > def->level)
        dice.count = uint8_t(std::min(255, int(dice.count) + int(def->upcast_dice) * (int(z.slot_level) - int(def->level))));
    // Spirit Guardians: an evil owner's aura deals its evil damage type (necrotic) instead
    const DamageType dtype = (row.has_evil_damage_type && owner && owner->evil) ? row.evil_damage_type : e.damage_type;
    const bool damaging = dice.count > 0 || dice.bonus > 0;
    // Stinking Cloud: immune to poison / poisoned, or not breathing: an automatic success, no roll (and no damage draw)
    const bool auto_success = e.kind == SpellEffectKind::Save &&
        ((row.auto_success_damage & t->immunities) != 0 || (row.auto_success_conditions & t->condition_immunities) != 0 ||
         (row.auto_success_no_breath && t->no_breath));
    const int dmg = damaging && !auto_success ? std::max(0, roll_dice(s.rng, dice)) : 0;
    const std::size_t at = ev.size();
    emit(ev, EventKind::FeatureTriggered, z.owner, who, int32_t(z.spell_id), int32_t(zone_trigger_on(row.on)), auto_success ? 2 : 1);
    bool failed = true;
    if (auto_success) failed = false;
    else if (e.kind == SpellEffectKind::Save) {
        const SaveSource src{def->magical, e.applies_condition ? bit(e.condition) : 0u, damaging ? bit(dtype) : 0u};
        // Moonbeam: a shapechanger makes the save with disadvantage
        const RollMode mode = row.shapechanger_disadvantage && t->shapechanger ? RollMode::Disadvantage : RollMode::Normal;
        const SaveResult r = save_roll(s, *t, e.save_ability, z.dc, mode, ev, &src);
        emit(ev, EventKind::SavingThrowRolled, who, CombatantId(e.save_ability), r.roll.natural, r.roll.total, int32_t(r.success));
        failed = !r.success;
        ev[at].c = failed ? 3 : 0;
        // B7: a shapechanger who fails Moonbeam cannot assume a different form until it leaves the light.
        // "Instantly reverts" only when it is in a Shapechanger form; a true form still takes the lock.
        // trait:false (no shapechanger fact), Wild Shape, and Polymorph are not this sentence. Reason 6 is not a new EventKind.
        if (failed && row.shapechanger_disadvantage && t->shapechanger) {
            if (t->form == FormKind::Shapechanger) form_reverted(*t, 6, 0, ev);
            if (!t->dead) add_form_lock(*t, zone_id);
        }
        if (!failed && row.success_immunity_hours != 0)   // batch 3: "immune to the ghast's Stench for 24 hours"
            s.aura_immunities.push_back(AuraImmunity{who, z.owner, z.spell_id, uint32_t(s.round) + uint32_t(row.success_immunity_hours) * 600u});
    }
    int dealt = failed ? dmg : (e.on_save == OnSave::Half ? dmg / 2 : 0);
    if (e.kind == SpellEffectKind::Save && t->evasion && e.save_ability == Ability::Dex && e.on_save == OnSave::Half)
        dealt = failed ? dmg / 2 : 0;   // Evasion
    if (dealt > 0) {
        const TrigSrc ts{owner, nullptr, true};
        damage_creature(s, *t, curse_packet(s, z.owner, *t, std::min(dealt, 32767), dtype, def->magical ? uint8_t(kAttackMagical) : uint8_t(0),
                                     dealt < dmg),   // Phase 3: the extra follows the spell's halving (save for half, Evasion)
                        false, ev, owner ? &ts : nullptr, ctx);
    }
    // Stinking Cloud (D9): the creature spends its action this turn (only on its own turn; movement and bonus action remain)
    if (row.loses_action && failed && !t->dead && turn_body(s) == who) { s.budget.action = false; s.budget.action_lost = true; }
    if (e.applies_condition && failed && !t->dead && !immune_to(s, *t, e.condition) && !(owner && immune_from(s, *t, e.condition, owner->id))) {
        // Lich ruling (Stench expiry is per source): the condition is already on the creature from a source no effect or
        // sourced condition tracks (scenario / content state). Then this instance does not own the condition bit: when it
        // ends it must not clear the other source's condition (end_effect clears only an instance it owns).
        const bool untracked_prior = t->has(e.condition) &&
            std::none_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                return o.target == who && ((!o.no_condition && o.condition == e.condition) || (o.has_also && o.also == e.condition)); }) &&
            std::none_of(s.sourced.begin(), s.sourced.end(), [&](const SourcedCondition& o) {
                return o.target == who && o.condition == e.condition; });
        if (!t->has(e.condition)) {
            add_condition(*t, e.condition);
            emit(ev, EventKind::ConditionAdded, who, 0, int32_t(e.condition));
        }
        note_source(s, e.condition, z.owner, who);
        if (row.while_in_zone && find_zone(s, zone_id)) {   // lasts while in the zone (Web): ends on leaving, escape, zone end
            ActiveSpellEffect x{z.spell_id, z.owner, who, e.condition, e.save_ability, z.dc, RepeatSave::None, z.concentration,
                                Timed{}, z.slot_level, false};
            x.zone_id = zone_id;
            s.effects.push_back(x);
        } else if (row.condition_rounds > 0) {   // B15: frightened for 1 minute (10 rounds), repeat save on the effect
            ActiveSpellEffect x{z.spell_id, z.owner, who, e.condition, e.save_ability, z.dc, e.repeat_save, false,
                                make_timed(Expiry::Rounds, row.condition_rounds, false), z.slot_level, false};
            x.no_condition = untracked_prior;
            x.repeat_los_disadvantage = row.repeat_los_disadvantage;
            x.immunity_on_end_hours = row.immunity_on_end ? row.success_immunity_hours : uint16_t(0);
            s.effects.push_back(x);
        } else if (row.condition_until == 1) {   // batch 3 ghast Stench: "poisoned until the start of its next turn"
            ActiveSpellEffect x{z.spell_id, z.owner, who, e.condition, e.save_ability, z.dc, RepeatSave::None, false,
                                make_timed(Expiry::StartOfTargetNextTurn, 1, current_actor(s) == who), z.slot_level, false};
            x.no_condition = untracked_prior;   // the instance is keyed (spell_id, owner); it clears only what it owns
            s.effects.push_back(x);
        }
    }
    // §87 Gust of Wind: a failed Strength save pushes 15 ft along the line, away from the caster.
    if (failed && e.forced.feet != 0 && e.forced.mode == 3 && !t->dead) {
        ForcedMoveQuery q;
        q.mover = who; q.source = z.owner; q.mode = 3; q.feet = e.forced.feet;
        q.dir_x = int8_t((z.dir_x > 0) - (z.dir_x < 0));
        q.dir_y = int8_t((z.dir_y > 0) - (z.dir_y < 0));
        if (q.dir_x == 0 && q.dir_y == 0) q.dir_x = 1;
        if (ctx) {
            ctx->forced_queue.push_back(q);
        } else if (s.hooks.forced_move) {
            const ForcedMoveResult res = s.hooks.forced_move(s, q);
            emit(ev, EventKind::Moved, who, z.owner, int32_t(res.feet_moved), 0, kMovedForced);
            Combatant* moved = find_mut(s, who);
            if (res.fell_ft > 0 && moved && !moved->dead) land_fall(s, who, int(res.fell_ft), ev, true);
            for (CombatantId other : res.out_of_reach_of) end_grapple_pair(s, who, other, ev);
            if (moved && !moved->dead && (!res.zones_entered.empty() || !res.zones_left.empty() || !res.zones_within.empty()))
                zone_membership(s, nullptr, who, res.zones_entered, res.zones_left, res.zones_within, ev);
        }
    }
}

// Silence (kZoneSilence, PR 2): a creature completely inside is deafened while it stays in the zone (a zone-bound effect,
// like Web's restraint: it ends on leaving or when the zone ends). No FeatureTriggered, no roll.
void silence_deafen(EncounterState& s, uint32_t zone_id, CombatantId who, std::vector<Event>& ev) {
    const ActiveZone* z = find_zone(s, zone_id);
    const SpellDef* def = z ? spell_def(s, z->spell_id) : nullptr;
    Combatant* t = find_mut(s, who);
    if (!z || !def || !t || t->dead || !(def->zone.flags & kZoneSilence) || zone_suppressed(s, *z, *def)) return;
    if (!s.hooks.zone_contains || !s.hooks.zone_contains(s, zone_id, who, true)) return;
    for (const auto& x : s.effects) if (x.zone_id == zone_id && x.target == who) return;
    if (immune_to(s, *t, Condition::Deafened)) return;
    if (!t->has(Condition::Deafened)) {
        add_condition(*t, Condition::Deafened);
        emit(ev, EventKind::ConditionAdded, who, 0, int32_t(Condition::Deafened));
    }
    ActiveSpellEffect x{z->spell_id, z->owner, who, Condition::Deafened, Ability::Wis, z->dc, RepeatSave::None, z->concentration,
                        Timed{}, z->slot_level, false};
    x.zone_id = zone_id;
    s.effects.push_back(x);
}

// Every row of zone `zone_id` with trigger `on` for `who`, in row order. `aura_move`: the zone moved onto `who` (Enter rows
// only with counts_aura_move_as_enter, D1).
void zone_event(EncounterState& s, Ctx* ctx, uint32_t zone_id, CombatantId who, ZoneTrigger on, bool hook_membership,
                bool aura_move, std::vector<Event>& ev) {
    const ActiveZone* z = find_zone(s, zone_id);
    const SpellDef* def = z ? spell_def(s, z->spell_id) : nullptr;
    if (!def) return;
    const std::size_t n = def->zone.triggers.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (!find_zone(s, zone_id) || s.ended) return;
        const Combatant* c = find(s, who);
        if (!c || c->dead) return;
        const ZoneTriggerRow& row = def->zone.triggers[i];
        if (row.on != on || (aura_move && !row.counts_aura_move_as_enter)) continue;
        zone_row(s, ctx, zone_id, i, who, hook_membership, ev);
    }
}

// StartTurn / EndTurn rows of every zone for `who` (ascending zone id), membership from hooks.zone_contains.
void zone_turn_triggers(EncounterState& s, Ctx* ctx, CombatantId who, ZoneTrigger on, std::vector<Event>& ev) {
    std::vector<uint32_t> ids;
    for (const auto& z : s.zones) ids.push_back(z.zone_id);
    std::sort(ids.begin(), ids.end());
    for (uint32_t id : ids) {
        zone_event(s, ctx, id, who, on, true, false, ev);
        if (on == ZoneTrigger::StartTurn) silence_deafen(s, id, who, ev);   // PR 2: Silence catches who is inside now
    }
}

void zone_membership(EncounterState& s, Ctx* ctx, CombatantId who, const std::vector<uint32_t>& entered,
                     const std::vector<uint32_t>& left, const std::vector<uint32_t>& within, std::vector<Event>& ev) {
    std::vector<uint32_t> ids = entered;
    ids.insert(ids.end(), left.begin(), left.end());
    ids.insert(ids.end(), within.begin(), within.end());
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    for (uint32_t id : ids) {   // per zone, ascending (Q9): Enter, MoveWithin once per 5 ft, then leaving
        if (!find_zone(s, id)) continue;
        const auto n_in = std::count(entered.begin(), entered.end(), id);
        const auto n_within = std::count(within.begin(), within.end(), id);
        if (n_in > 0) zone_event(s, ctx, id, who, ZoneTrigger::Enter, false, false, ev);
        for (std::ptrdiff_t k = 0; k < n_in + n_within; ++k) zone_event(s, ctx, id, who, ZoneTrigger::MoveWithin, false, false, ev);
        if (std::find(left.begin(), left.end(), id) != left.end()) {
            end_zone_effects(s, id, who, ev);   // exits never deal damage
            clear_form_lock(s, who, id);        // B7: leaving the light lifts the form lock
        } else if (n_in + n_within > 0) silence_deafen(s, id, who, ev);   // PR 2: now completely inside a Silence zone
    }
}

// Other creatures' membership changes from an aura owner's move or a zone move (Q8): ascending zone id, then initiative
// order, then lower id (Q9). Entering counts only for rows with counts_aura_move_as_enter (D1); leaving ends "while in" effects.
void zone_changes(EncounterState& s, Ctx* ctx, const std::vector<ZoneChange>& changes, std::vector<Event>& ev) {
    if (changes.empty()) return;
    auto init_pos = [&](CombatantId id) {
        for (std::size_t i = 0; i < s.order.size(); ++i) if (s.order[i].id == id) return i;
        return s.order.size();
    };
    std::vector<ZoneChange> sorted = changes;
    std::stable_sort(sorted.begin(), sorted.end(), [&](const ZoneChange& x, const ZoneChange& y) {
        if (x.zone_id != y.zone_id) return x.zone_id < y.zone_id;
        const std::size_t px = init_pos(x.creature), py = init_pos(y.creature);
        return px != py ? px < py : x.creature < y.creature;
    });
    for (const ZoneChange& c : sorted) {
        if (!find_zone(s, c.zone_id)) continue;
        if (c.entered) {
            zone_event(s, ctx, c.zone_id, c.creature, ZoneTrigger::Enter, false, true, ev);
            silence_deafen(s, c.zone_id, c.creature, ev);   // PR 2: "while in the area" starts with the aura / zone move
        } else {
            end_zone_effects(s, c.zone_id, c.creature, ev);
            clear_form_lock(s, c.creature, c.zone_id);   // B7: the beam moved off this creature
        }
    }
}

// Petrifying Gaze: a living gazer other than c is on the board (c must answer GazeResponse at its turn start).
bool gaze_applies(const EncounterState& s, const Combatant& c) {
    if (c.dead || c.hp <= 0) return false;
    for (const auto& g : s.combatants)
        if (g.id != c.id && !g.dead && !g.gazes.empty()) return true;
    return false;
}

// B6: a failed disease save registers one row. The same rider on the same creature does not stack or reset the clock.
// The initial success does not cure a disease already contracted.
void contract_disease(EncounterState& s, Combatant& t, const SpellDef& def, CombatantId source, int dc) {
    if (!def.disease || def.disease_hours == 0 || t.dead) return;
    for (const Disease& d : s.diseases)
        if (d.target == t.id && d.spell_id == def.id) return;
    Disease d;
    d.target = t.id;
    d.spell_id = def.id;
    d.source = source;
    d.save_ability = def.save_ability;
    d.dc = int16_t(dc);
    d.dice = def.disease_dice;
    d.condition = def.applies_condition ? def.condition : Condition::Poisoned;
    d.interval_rounds = uint32_t(def.disease_hours) * 600u;
    d.next_round = uint32_t(s.round) + d.interval_rounds;
    s.diseases.push_back(d);
}

// Put this disease's hit point maximum back. Current hit points stay where they are. Poisoned ends only when no other
// disease and no tracked effect still applies that condition (one condition bit).
void cure_disease_at(EncounterState& s, std::size_t index, std::vector<Event>& ev) {
    const Disease d = s.diseases[index];
    s.diseases.erase(s.diseases.begin() + static_cast<std::ptrdiff_t>(index));
    Combatant* t = find_mut(s, d.target);
    if (!t) return;
    const int back = std::min(int(d.reduction), int(t->disease_hp_max_reduction));
    t->disease_hp_max_reduction = int16_t(int(t->disease_hp_max_reduction) - back);
    if (back > 0)
        emit(ev, EventKind::ModifierApplied, d.source, t->id, 0, int32_t(ModStat::MaxHp), back);
    bool held = false;
    for (const Disease& o : s.diseases)
        if (o.target == t->id && o.condition == d.condition) held = true;
    if (!held)
        for (const auto& e : s.effects)
            if (e.target == t->id && !e.no_condition && e.condition == d.condition) held = true;
    if (!held && t->has(d.condition)) {
        remove_condition(*t, d.condition);
        emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(d.condition));
    }
}

void disease_reduce(EncounterState& s, Combatant& t, Disease& d, int roll, std::vector<Event>& ev) {
    if (roll <= 0 || t.dead) return;
    const int room = std::min(32767 - int(d.reduction), 32767 - int(t.disease_hp_max_reduction));
    const int applied = std::min(roll, std::max(0, room));
    if (applied <= 0) return;
    d.reduction = int16_t(int(d.reduction) + applied);
    t.disease_hp_max_reduction = int16_t(int(t.disease_hp_max_reduction) + applied);
    emit(ev, EventKind::ModifierApplied, d.source, t.id, 0, int32_t(ModStat::MaxHp), -applied);
    const int cap = effective_hp_max(t);
    if (t.hp > cap) t.hp = int16_t(cap);
    if (cap <= 0) { kill(t, ev); check_end(s, ev); }
}

// "Every 24 hours that elapse": on the diseased creature's turn, once the round clock has reached next_round.
void disease_checks(EncounterState& s, Combatant& c, std::vector<Event>& ev) {
    if (c.dead || s.diseases.empty()) return;
    for (std::size_t i = 0; i < s.diseases.size();) {
        Disease& d = s.diseases[i];
        if (d.target != c.id || uint32_t(s.round) < d.next_round) { ++i; continue; }
        const SaveSource src{false, bit(d.condition), 0};
        auto r = save_roll(s, c, d.save_ability, d.dc, RollMode::Normal, ev, &src);
        emit(ev, EventKind::SavingThrowRolled, c.id, CombatantId(d.save_ability), r.roll.natural, r.roll.total,
             int32_t(r.success));
        if (r.success) {
            cure_disease_at(s, i, ev);
            if (c.dead) return;
            continue;
        }
        const int roll = std::max(0, roll_dice(s.rng, d.dice));
        disease_reduce(s, c, d, roll, ev);
        if (c.dead) return;
        d.next_round = uint32_t(s.round) + d.interval_rounds;
        ++i;
    }
}

// B15: one Horrific Appearance row that would force a save at the start of `who`'s turn. Range is the feature
// aura (zone membership). Seeing the owner is can_see and Sense::Sight. Already frightened by this owner, or
// immune to this owner's aura, is not asked again.
struct AppearanceHit { uint32_t zone_id; std::size_t row; CombatantId owner; uint32_t spell_id; };
std::vector<AppearanceHit> appearance_hits(const EncounterState& s, CombatantId who) {
    std::vector<AppearanceHit> out;
    const Combatant* t = find(s, who);
    if (!t || t->dead || t->hp <= 0 || !s.hooks.zone_contains) return out;
    std::vector<uint32_t> ids;
    for (const auto& z : s.zones) ids.push_back(z.zone_id);
    std::sort(ids.begin(), ids.end());
    for (uint32_t id : ids) {
        const ActiveZone* z = find_zone(s, id);
        const SpellDef* def = z ? spell_def(s, z->spell_id) : nullptr;
        if (!z || !def || zone_suppressed(s, *z, *def)) continue;
        if (!zone_affects(*z, *def, *t)) continue;
        const Combatant* owner = find(s, z->owner);
        if (!owner || owner->dead) continue;
        for (std::size_t i = 0; i < def->zone.triggers.size(); ++i) {
            const ZoneTriggerRow& row = def->zone.triggers[i];
            if (!row.avert_eyes || row.on != ZoneTrigger::StartTurn) continue;
            if (row.creature_types != 0 && (row.creature_types & bit(t->creature_type)) == 0) continue;
            if (!s.hooks.zone_contains(s, id, who, row.completely_within)) continue;
            if (row.success_immunity_hours != 0 && std::any_of(s.aura_immunities.begin(), s.aura_immunities.end(),
                    [&](const AuraImmunity& im) { return im.creature == who && im.source == z->owner && im.spell_id == z->spell_id &&
                                                         s.round < im.until_round; }))
                continue;
            if (std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& e) {
                    return e.spell_id == z->spell_id && e.caster == z->owner && e.target == who; }))
                continue;
            const Sight seen = sight(s, who, owner->id);
            if (!seen.can_see || seen.sense != Sense::Sight) continue;
            out.push_back(AppearanceHit{id, i, z->owner, z->spell_id});
        }
    }
    return out;
}

// Reaction, Dodge, Disengage, Shield, Help, Reckless, gaze aversion, and an unused readied action.
// While a body is possessed these clear only at the possessor's start of turn, on the body (§2.1.1).
void clear_turn_owner(EncounterState& s, Combatant& who, std::vector<Event>& ev) {
    who.reaction_used = false;
    who.dodging = false;
    who.disengaged = false;
    who.reaction_ac_bonus = 0;       // Shield-style bonus lasts until the start of the acting turn
    who.reaction_blocks_spell = 0;
    who.gaze_averted = false;
    who.reckless_active = false;
    for (auto& o : s.combatants) {
        if (o.helped_by == who.id) { o.helped_by = 0; o.helped_vs = 0; }
        if (o.check_helped_by == who.id) o.check_helped_by = 0;
    }
    if (who.has_readied) {
        std::erase_if(s.readied, [&](const ReadiedAction& r) { return r.actor == who.id; });
        who.has_readied = false;
        emit(ev, EventKind::ReadyExpired, who.id);
    }
}

void start_turn(EncounterState& s, std::vector<Event>& ev) {
    s.runup_broken = false;   // a forced move last turn must not eat this turn's first step
    Combatant& c = *find_mut(s, s.order[s.turn_index].id);
    // B10: a linked body or possessor is never refilled. No SRD humanoid has legendary actions (D9).
    if (c.la_max > 0 && c.la_cur < c.la_max && c.possessing == 0 && c.possessed_by == 0) {   // legendary actions refill only here, and only when something was spent
        const int32_t before = c.la_cur;
        c.la_cur = c.la_max;
        emit(ev, EventKind::LegendaryActionsRegained, c.id, 0, before, c.la_max);
    }
    // The body's slot skips the turn-owner clear only while the link is live. Once the link ends,
    // that slot is the body's own next turn and resets Dodge, Shield and the reaction (SRD p.91, p.93).
    if (c.possessed_by == 0) clear_turn_owner(s, c, ev);
    if (c.possessing != 0 && find(s, c.possessing))
        clear_turn_owner(s, *find_mut(s, c.possessing), ev);
    emit(ev, EventKind::TurnStarted, c.id, 0, s.round);
    if (!c.dead) disease_checks(s, c, ev);   // B6: the 24-hour disease save, before the rest of the turn
    for (auto& e : s.effects)   // 7.2zh Heat Metal: disadvantage lasts until the start of the caster's next turn
        if (e.caster == c.id) e.while_held = false;
    if (c.form != FormKind::None && c.form_end_round != 0 && s.round >= c.form_end_round) form_reverted(c, 0, 0, ev);   // R-G12
    for (std::size_t k = 0; k < s.summon_weapons.size();) {   // R-G12 PR 3: a Spiritual Weapon's minute ends (SummonEnded b = 0)
        const ActiveSummonWeapon w = s.summon_weapons[k];
        if (w.owner != c.id || w.end_round == 0 || s.round < w.end_round) { ++k; continue; }
        s.summon_weapons.erase(s.summon_weapons.begin() + std::ptrdiff_t(k));
        emit(ev, EventKind::SummonEnded, w.owner, w.token_id, int32_t(w.spell_id), 0);
        if (w.concentration) {   // 7.2zh Flame Blade: the minute ending drops concentration once nothing of the spell remains
            bool left = zone_alive(s, w.owner, w.spell_id);
            for (const auto& e : s.effects) left = left || (e.caster == w.owner && e.spell_id == w.spell_id);
            for (const auto& m : s.modifiers) left = left || (m.caster == w.owner && m.spec.source == w.spell_id);
            for (const auto& o : s.summon_weapons) left = left || (o.owner == w.owner && o.spell_id == w.spell_id && o.concentration);
            if (!left && c.concentration_spell == w.spell_id) end_concentration(s, c.id, ev);
        }
    }
    drop_caster_turn_modifiers(s, c.id, ev);
    for (auto& m : s.modifiers)   // 7.2zi True Strike: the row arms on the caster's next turn, before they act
        if (m.caster == c.id && m.spec.on_next_turn) m.zi_armed = true;
    end_distant_bonds(s, ev);   // 7.2zi Warding Bond: farther than end_beyond_ft (no sight hook: unchanged)
    if (!s.effects.empty()) {   // EC loader durations (flagged): StartOfTargetNextTurn effects on `c` end as its turn starts
        std::vector<GoneEffect> gone;
        for (const auto& e : s.effects)
            if (e.target == c.id && e.timed.kind == Expiry::StartOfTargetNextTurn) gone.push_back({e.spell_id, {e.caster, e.target}});
        if (!gone.empty()) expire_effects(s, gone, ev);
    }
    uint32_t regranted = 0;   // Phase 2.3: the Heroism row whose pool replaced the one before it
    for (const auto& m : s.modifiers)   // Heroism: temp hp again at the start of each turn
        if (!m.possession_held && m.target == c.id && m.spec.stat == ModStat::TempHp && m.spec.per_turn && !c.dead && !c.no_regain_hp && m.spec.bonus > c.temp_hp) {
            c.temp_hp = m.spec.bonus;
            regranted = m.spec.id;
            emit(ev, EventKind::ModifierApplied, m.caster, c.id, int32_t(m.spec.id), int32_t(m.spec.stat), m.spec.bonus);
        }
    if (regranted != 0) drop_replaced_temp_hp(s, c.id, regranted, ev);
    bool zone_downed = false;   // R-G11: dropped to 0 HP by a zone this turn start: no death save until its next turn
    bool action_lost = false;   // R-G11 PR 2: a StartTurn row took this turn's action (Stinking Cloud); kept over the budget reset
    if (!s.zones.empty()) {
        for (auto& z : s.zones)   // once-per-turn bookkeeping of earlier turns is stale now
            std::erase_if(z.fired, [&](const ZoneFired& f) { return f.stamp != turn_stamp(s); });
        const bool up = c.hp > 0;
        s.budget.action_lost = false;
        if (!c.dead) zone_turn_triggers(s, nullptr, c.id, ZoneTrigger::StartTurn, ev);   // no reaction windows (no Ctx)
        zone_downed = up && c.hp <= 0;
        action_lost = s.budget.action_lost;
    }
    repeat_saves(s, c.id, RepeatSave::StartOfTurn, ev);
    for (const auto& e : s.effects)   // 7.2v Command "Grovel": falls prone (then ends its turn)
        if (e.target == c.id && e.control == uint8_t(ControlKind::Command) && e.command_word == uint8_t(CommandWord::Grovel) &&
            !c.dead && !c.has(Condition::Prone) && !(c.condition_immunities & bit(Condition::Prone))) {
            add_condition(c, Condition::Prone);
            emit(ev, EventKind::ConditionAdded, c.id, 0, int32_t(Condition::Prone));
        }
    if (!s.effects.empty()) release_contained(s, ev);   // 7.2w: a container that died out of a step (sim) frees first
    if (!c.dead && !s.effects.empty()) {   // 7.2w: what it has engulfed / swallowed takes its acid now. B11: a Whelm grapple's crush.
        std::vector<ActiveSpellEffect> inside;
        std::vector<std::size_t> stale;
        for (std::size_t i = 0; i < s.effects.size(); ++i) {
            const auto& e = s.effects[i];
            if (e.caster != c.id || e.damage_when != 3) continue;
            if (e.contain != 0) { inside.push_back(e); continue; }
            const SpellDef* d = spell_def(s, e.spell_id);
            if (!d || !d->whelm) continue;
            bool held = false;
            for (const auto& sc : s.sourced)
                if (sc.condition == Condition::Grappled && sc.source == c.id && sc.target == e.target && sc.via_attack == kWhelmGrapple)
                    held = true;
            if (held) inside.push_back(e);
            else stale.push_back(i);
        }
        for (auto it = stale.rbegin(); it != stale.rend(); ++it) end_effect(s, *it, ev);
        for (const auto& e : inside) deal_effect_damage(s, e, ev);
    }
    if (dies_of_exhaustion(c) && !c.dead) kill(c, ev);
    if (!c.dead && c.regeneration.amount > 0) {   // Regeneration (troll, vampire spawn)
        const bool suppressed = c.regen_suppressed;
        c.regen_suppressed = false;
        if (suppressed) {
            if (c.regen_down) { c.regen_down = false; kill(c, ev); }
        } else if (c.regen_down || c.hp < effective_hp_max(c)) {
            c.regen_down = false;
            auto h = heal_hp(s, c, c.regeneration.amount);
            commit_healing(c, h);
            emit(ev, EventKind::Healed, c.id, c.id, h.healed, h.hp_after, h.from_zero);
        }
    }
    // §55: regain hit points only while already at 1 or more. A creature at 0 is not kept in the fight.
    if (!c.dead && c.hp >= 1 && c.regain > 0 && c.hp < effective_hp_max(c)) {
        auto h = heal_hp(s, c, c.regain);
        commit_healing(c, h);
        if (h.healed > 0) emit(ev, EventKind::Healed, c.id, c.id, h.healed, h.hp_after, h.from_zero);
    }
    if (!c.dead) {   // Recharge: one d6 per expended recharge action of this creature (draws only when one exists)
        for (auto& u : s.action_uses) {
            if (u.actor != c.id || !u.expended) continue;
            const SpellDef* d = spell_def(s, u.spell_id);
            int need = d && d->recharge_min ? d->recharge_min : 6;
            if (!d)   // EC deferred monsters (flagged): a recharge trigger's row (spell_id = trigger id)
                for (const Trigger& tr : c.triggers) if (tr.id == u.spell_id && tr.recharge_min) need = tr.recharge_min;
            const int roll = roll_dice(s.rng, DiceExpr{1, 6, 0}, false);
            const bool back = roll >= need;
            if (back) u.expended = false;
            emit(ev, EventKind::RechargeRolled, c.id, 0, int32_t(u.spell_id), roll, back ? 1 : 0);
        }
    }
    if (!c.dead) {   // Innate "Recharge N-6" spells: same roll, same position, after the action rows
        for (auto& is : c.innate) {
            if (is.recharge_min == 0 || is.uses_left > 0) continue;
            const int roll = roll_dice(s.rng, DiceExpr{1, 6, 0}, false);
            const bool back = roll >= is.recharge_min;
            if (back) is.uses_left = 1;
            emit(ev, EventKind::RechargeRolled, c.id, 0, int32_t(is.spell_id), roll, back ? 1 : 0);
        }
    }
    if (!c.dead && !c.triggers.empty()) {   // turn_start triggers (after regeneration and recharge)
        TrigCtx x;
        run_event_triggers(s, c, c, TriggerOn::TurnStart, x, ev);
    }
    if (is_dying(c) && c.uses_death_saves && !zone_downed) {
        const bool dadv = !s.modifiers.empty() && std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) {
            return m.target == c.id && m.spec.death_save_adv != 0; });   // 7.2zi Beacon of Hope
        auto r = dadv ? roll_death_save(s.rng, c.death, RollMode::Advantage) : roll_death_save(s.rng, c.death);
        c.death = r.after;
        emit(ev, EventKind::DeathSaveRolled, c.id, 0, r.natural, c.death.successes, c.death.failures);
        switch (r.outcome) {
            case DeathSaveOutcome::Died: kill(c, ev); break;
            case DeathSaveOutcome::Stabilized: emit(ev, EventKind::Stabilized, c.id); break;
            case DeathSaveOutcome::RegainedHp:
                if (!s.modifiers.empty() && has_marker(s, c.id, ModStat::NoHealing)) break;   // 7.2u Chill Touch: no regain (counts reset)
                c.hp = 1;
                remove_condition(c, Condition::Unconscious);   // stays Prone
                emit(ev, EventKind::RegainedHp, c.id, 0, 1);
                emit(ev, EventKind::ConditionRemoved, c.id, 0, int32_t(Condition::Unconscious));
                break;
            case DeathSaveOutcome::Pending: break;
        }
    }
    // Phase 3 Bestow Curse option 3. SRD 5.1: "While cursed, the target must make a Wisdom saving throw at the start of
    // each of its turns. If it fails, it wastes its action that turn doing nothing." Possession is no exception: a cursed
    // possessor saves on its own turn and on a failure wastes that turn's action (the one it would take with the body).
    auto curse_wasted_action = [&] {
        if (s.modifiers.empty() || c.dead || c.hp <= 0 || !s.budget.action) return;
        std::vector<std::pair<CombatantId, uint32_t>> curses;
        for (const auto& m : s.modifiers)
            if (!m.possession_held && m.target == c.id && m.spec.stat == ModStat::CurseWastedAction &&
                std::find(curses.begin(), curses.end(), std::make_pair(m.caster, m.spec.source)) == curses.end())
                curses.emplace_back(m.caster, m.spec.source);
        for (const auto& [caster_id, src] : curses) {
            const Combatant* caster = find(s, caster_id);
            if (!caster || caster->dead || !s.budget.action) continue;
            const SpellDef* cd = spell_def(s, src);
            const int dc = cd ? spell_save_dc(*caster, *cd) : spell_save_dc(*caster);
            const SaveSource ssrc{cd ? cd->magical : true, 0, 0};
            Combatant* t = find_mut(s, c.id);
            auto r = save_roll(s, *t, Ability::Wis, dc, RollMode::Normal, ev, &ssrc);
            emit(ev, EventKind::SavingThrowRolled, c.id, CombatantId(Ability::Wis), r.roll.natural, r.roll.total, int32_t(r.success));
            if (!r.success) {   // "it wastes its action that turn doing nothing"; a success does not end the curse
                s.budget.action = false; s.budget.action_lost = true;
            }
        }
    };
    if (c.possessed_by != 0) {
        // Default member initializers leave action/bonus/reaction true. The slot is bookkeeping only.
        s.budget = TurnBudget{false, false, false, 0, 0, 0, 0};
    } else if (c.possessing != 0 && find(s, c.possessing)) {
        Combatant& body = *find_mut(s, c.possessing);
        const bool act = can_act(body);
        s.budget = TurnBudget{act, act, act, int16_t((body.hp > 0 || body.form_cant_revert_at_zero) ? modified_speed(s, body) : 0), 0, 0, 0};
        if (body.lethargy != 0) {
            body.lethargy = 2;
            s.budget.action = s.budget.bonus_action = false;
            s.budget.movement_ft = 0;
        } else if (act && !s.modifiers.empty() && has_marker(s, body.id, ModStat::Haste)) {
            s.budget.haste_action = true;
        }
        curse_wasted_action();
        s.budget.gaze_pending = gaze_applies(s, body);
        s.budget.appearance_pending = !appearance_hits(s, body.id).empty();
    } else {
        const bool act = can_act(c);
        s.budget = TurnBudget{act, act, act, int16_t((c.hp > 0 || (!c.dead && c.form_cant_revert_at_zero)) ? modified_speed(s, c) : 0), 0, 0, 0};
        if (action_lost) { s.budget.action = false; s.budget.action_lost = true; }   // R-G11 PR 2 (D9): movement and bonus action remain
        curse_wasted_action();
        if (c.lethargy != 0) {       // Haste ended: no move, action or bonus action this turn
            c.lethargy = 2;
            s.budget.action = s.budget.bonus_action = false;
            s.budget.movement_ft = 0;
        } else if (act && !s.modifiers.empty() && has_marker(s, c.id, ModStat::Haste)) {
            s.budget.haste_action = true;
        }
        s.budget.gaze_pending = gaze_applies(s, c);   // Petrifying Gaze: answered by GazeResponse before anything else
        s.budget.appearance_pending = !appearance_hits(s, c.id).empty();   // B15: after gaze; AppearanceResponse before anything else
    }
    check_end(s, ev);
}

// Entries whose initiative total is at least kLairInitiative. They form a prefix of order
// (highest total first). The lair slot is that count: a total of exactly 20 acts first.
std::size_t lair_slot(const EncounterState& s) {
    std::size_t p = 0;
    for (const InitiativeEntry& e : s.order)
        if (e.total >= kLairInitiative) ++p;
    return p;
}

// Read-only. No event, no la_cur change, no window. Skipped once the encounter has ended.
// Asserts the two states advance_turn does not run in today (contract v0.1 D1).
void fire_lair(EncounterState& s, const std::vector<Event>& ev, uint16_t round, std::size_t slot) {
    if (s.ended) return;
    assert(!s.pending);
    assert(s.legendary_window.x == 0);
    if (!s.hooks.lair_turn) return;
    assert(slot < 256);
    s.hooks.lair_turn(s, LairTurn{round, static_cast<uint8_t>(slot), static_cast<uint32_t>(ev.size())});
}

// Lair hook (contract v0.1 D1). p is recomputed from order on every call, so a summon
// place_summons just inserted moves the slot. Exactly one fire per round:
//   0 < p < n  when the walk crosses p-1 -> p, before the next start_turn.
//              If that cross is after the wrap in this same call (every entry ahead of
//              the slot is dead), the fire waits until after the new round's tick.
//   p == n     at the wrap, before ++round and the round-start tick (belongs to round r)
//   p == 0     after ++round and the tick, before the first start_turn
// Skipping a dead creature still crosses the slot once. No fire once s.ended is set.
void advance_turn(EncounterState& s, std::vector<Event>& ev) {
    const auto n = s.order.size();
    const uint16_t round_before = s.round;
    const std::size_t p = lair_slot(s);
    bool fired = false;
    bool deferred = false;
    auto once = [&](uint16_t round, std::size_t slot) {
        if (s.ended || fired) return;
        fired = true;
        fire_lair(s, ev, round, slot);
    };
    for (std::size_t k = 0; k < n; ++k) {
        const bool wrap = std::size_t(s.turn_index) + 1 >= n;
        if (wrap && p == n) once(s.round, p);   // before ++round; this round, before the tick
        if (++s.turn_index >= n) { s.turn_index = 0; ++s.round; }
        else if (p > 0 && p < n && std::size_t(s.turn_index) == p) {
            if (s.round != round_before) deferred = true;   // after the wrap: fire after the tick
            else once(s.round, p);
        }
        if (!find_mut(s, s.order[s.turn_index].id)->dead) break;
    }
    if (s.round != round_before) tick_effects_round_start(s, ev);   // timed effects: a new round has started
    if (deferred) once(s.round, p);                                 // same fired-once guard as the other paths
    if (p == 0 && s.round != round_before) once(s.round, 0);        // after the tick, before start_turn
    start_turn(s, ev);
}

// Ready: offer each event of this step to each readied action (readied order, then event order)
// through a ReadiedTrigger window for the readier. Events produced inside reactions are only
// offered when allow_chain permits.
void fire_readies(EncounterState& s, Ctx& ctx, std::vector<Event>& ev) {
    if (!s.hooks.ready_trigger || s.readied.empty()) return;
    const std::size_t n = ev.size();
    for (std::size_t i = 0; i < n && !s.ended; ++i) {
        const Event e = ev[i];
        for (std::size_t k = 0; k < s.readied.size();) {
            ReadiedAction r = s.readied[k];
            Combatant* a = find_mut(s, r.actor);
            ReactionWindow w = new_window(s, ctx, ReactionTrigger::ReadiedTrigger, e.actor);
            w.depth = e.reaction_depth;
            if (!a || !may_react(s, *a, w.trigger) || !may_open(s, w) || !s.hooks.ready_trigger(s, r, e)) { ++k; continue; }
            // 7.2t: a readied attack at a target with total cover is not offered (the readied action is kept)
            if (r.response.kind == ActionKind::Attack && cover_of(s, a->id, r.response.target, false, 0) == Cover::Total) { ++k; continue; }
            if (r.response.kind == ActionKind::Attack) {   // B19: not offered across planes (the readied action is kept)
                const Combatant* rt = find(s, r.response.target);
                if (rt && !plane_affect_refusal(*a, *rt).empty()) { ++k; continue; }
                if (r.response.attack_index < a->attacks.size() &&
                    !possession_attack_refusal(*a, a->attacks[r.response.attack_index]).empty())
                    { ++k; continue; }   // a printed total would spend the reaction and not roll; the readied action stays
            }
            ++s.next_window_seq;
            emit(ev, EventKind::ReactionWindowOpened, e.actor, a->id, int32_t(w.trigger), int32_t(w.seq));
            const ReactionOption fire{r.response.attack_index, ReactionOptionKind::FireReady, 0, r.trigger_id};
            auto d = poll(s, ctx, w, *a, std::span<const ReactionOption>(&fire, 1), ev);
            if (!d.react) { ++k; continue; }   // ignoring the trigger keeps the readied action
            s.readied.erase(s.readied.begin() + std::ptrdiff_t(k));
            a->has_readied = false;
            a->reaction_used = true;
            std::size_t from = ev.size();
            // Re-evaluate the response's facts now that it fires (range, hostiles adjacent, ...).
            if (s.hooks.refresh_ready)
                if (auto q = s.hooks.refresh_ready(s, r, e)) {
                    q->actor = r.response.actor;   // the readier and the kind/target stay as readied
                    q->kind = r.response.kind;
                    q->target = r.response.target;
                    r.response = *q;
                }
            emit(ev, EventKind::ReadyTriggered, a->id, r.response.target, int32_t(r.trigger_id));
            ++ctx.depth;
            if (r.response.kind == ActionKind::Attack) {
                Combatant* t = find_mut(s, r.response.target);
                if (t && !t->dead && r.response.attack_index < a->attacks.size())
                    do_attack(s, ctx, *a, *t, a->attacks[r.response.attack_index], r.response.target_within_5ft, ev,
                              r.response.ranged_hostile_within_5ft || r.response.beyond_normal_range, 0,
                              r.response.ally_near_target);
            } else if (r.response.kind == ActionKind::Move) {
                int16_t ft = r.response.move_ft;
                int sp = effective_speed(*a);
                if (ft > sp) ft = int16_t(sp);
                // SRD: a readied move provokes like any other move. Its LeavingReach window opens at
                // depth 0 (allowed without allow_chain); its events stay marked as reaction events, so
                // they don't fire further Ready triggers (no chaining from the reaction itself).
                bool go = true;
                if (r.response.leaves_reach) {
                    uint8_t saved = ctx.depth;
                    ctx.depth = 0;
                    go = leaving_reach_window(s, ctx, *a, r.response, ev);
                    ctx.depth = saved;
                }
                if (go) {
                    emit(ev, EventKind::Moved, a->id, 0, ft, 0);
                    if (!s.zones.empty()) {   // R-G11: the readied move's membership facts (sim refreshes them in refresh_ready)
                        zone_membership(s, &ctx, a->id, r.response.zones_entered, r.response.zones_left, r.response.zones_within, ev);
                        zone_changes(s, &ctx, r.response.zone_changes, ev);
                    }
                } else emit(ev, EventKind::MoveInterrupted, a->id, 0, ft);
            }
            --ctx.depth;
            mark_depth(ev, from, uint8_t(ctx.depth + 1));
            check_end(s, ev);
        }
    }
}

StepResult fail(std::string_view why) { return {false, why, {}}; }

// Skill check inside the encounter: Help's "next check" advantage is consumed here.
CheckResult roll_check(EncounterState& s, Combatant& c, Skill k, int dc, RollMode mode, std::vector<Event>& ev) {
    bool helped = c.check_helped_by != 0;
    if (helped) {
        c.check_helped_by = 0;
        mode = combine_modes(true, mode == RollMode::Disadvantage);
    }
    {   // modifiers: modes merge, then flat bonus and dice after the d20
        const Ability cab = skill_ability(k);
        bool adv = mode == RollMode::Advantage, dis = mode == RollMode::Disadvantage || while_held_disadvantage(s, c.id);
        if (nonproficient_armor(c) && (cab == Ability::Str || cab == Ability::Dex)) dis = true;
        mod_modes(s, c.id, ModStat::AbilityCheck, int(cab), adv, dis);
        mode = combine_modes(adv, dis);
    }
    auto r = skill_check(s.rng, c, k, dc, mode);
    if ((c.reroll_ones & 2) && reroll_natural_one(s.rng, r.roll)) r.success = r.roll.total >= dc;   // Lucky
    if (const int add = modifier_flat(s, c.id, ModStat::AbilityCheck, int(skill_ability(k))) + mod_roll(s, c.id, ModStat::AbilityCheck, int(skill_ability(k)))) {
        r.roll.total = int16_t(r.roll.total + add);
        r.success = r.roll.total >= dc;
    }
    if (const int chg = roll_window(s, c, kRollCheck, r.roll.total, dc, ev)) {   // 7.2za: Cutting Words, Bardic Inspiration
        r.roll.total = int16_t(r.roll.total + chg); r.success = r.roll.total >= dc;
    }
    emit(ev, EventKind::CheckRolled, c.id, CombatantId(k), r.roll.natural, r.roll.total,
         int32_t(r.success) | (int32_t(helped) << 1));
    return r;
}

// R-G11: a plain ability check (no skill; Web's Strength check to break free), same rules as roll_check. CheckRolled target =
// 0x100 | Ability (a Skill value otherwise).
CheckResult roll_ability_check(EncounterState& s, Combatant& c, Ability ab, int dc, std::vector<Event>& ev, int bonus = 0) {
    const bool helped = c.check_helped_by != 0;
    if (helped) c.check_helped_by = 0;
    bool adv = helped, dis = while_held_disadvantage(s, c.id);   // 7.2zh Heat Metal: ability checks, not saves
    mod_modes(s, c.id, ModStat::AbilityCheck, int(ab), adv, dis);
    const D20Roll roll = roll_d20(s.rng, modifier(c.abilities, ab) + bonus + ((c.half_proficiency & 1) ? c.proficiency_bonus / 2 : 0), check_roll_mode(c, combine_modes(adv, dis)));
    CheckResult r{roll, roll.total >= dc};
    if ((c.reroll_ones & 2) && reroll_natural_one(s.rng, r.roll)) r.success = r.roll.total >= dc;   // Lucky
    if (const int add = modifier_flat(s, c.id, ModStat::AbilityCheck, int(ab)) + mod_roll(s, c.id, ModStat::AbilityCheck, int(ab))) {
        r.roll.total = int16_t(r.roll.total + add);
        r.success = r.roll.total >= dc;
    }
    if (const int chg = roll_window(s, c, kRollCheck, r.roll.total, dc, ev)) {   // 7.2za: Cutting Words, Bardic Inspiration
        r.roll.total = int16_t(r.roll.total + chg); r.success = r.roll.total >= dc;
    }
    emit(ev, EventKind::CheckRolled, c.id, CombatantId(0x100u | uint32_t(ab)), r.roll.natural, r.roll.total,
         int32_t(r.success) | (int32_t(helped) << 1));
    return r;
}

// 7.2zb (Patient Defense / Step of the Wind): the pool cost of taking req.kind as a bonus action (nullptr = free).
const BonusActionCost* bonus_cost_of(const Combatant& a, const ActionRequest& req) {
    if (!req.as_bonus_action) return nullptr;
    for (const BonusActionCost& c : a.bonus_action_costs) if (c.kind == req.kind) return &c;
    return nullptr;
}
bool bonus_cost_ok(const EncounterState& s, const Combatant& a, const TurnBudget& b, const ActionRequest& req) {
    const BonusActionCost* c = bonus_cost_of(a, req);
    return !c || !b.bonus_action || can_spend(s, a.id, c->pool, c->cost);   // no bonus action left: spend_action refuses
}
void pay_bonus_cost(EncounterState& s, const Combatant& a, const ActionRequest& req, std::vector<Event>& ev) {
    const BonusActionCost* c = bonus_cost_of(a, req);
    if (c && spend_pool(s, a.id, c->pool, c->cost))
        emit(ev, EventKind::ResourceSpent, a.id, 0, int32_t(c->pool), c->cost, find_pool(s, a.id, c->pool)->cur);
}

bool spend_action(TurnBudget& b, const Combatant& c, ActionKind k, bool bonus, bool extra_bonus = false) {
    if (bonus) {
        if (!b.bonus_action || !(extra_bonus || (c.bonus_action_grants & bit(k)))) return false;
        b.bonus_action = false;
        return true;
    }
    if (!b.action) {
        if (b.extra_actions == 0) return false;   // Action Surge: an extra action stands in for the spent one
        --b.extra_actions;
        b.free_rider = 0;   // B3b: a new action closes an unused multiattack rider
        return true;
    }
    b.action = false;
    b.free_rider = 0;
    return true;
}

StepResult step_impl(EncounterState& s, Ctx& ctx, const ActionRequest& req);

// Resolves ONE effect (def.kind and its fields) over T. Returns the targets it affected (for rider effects).
// R-G12 rules PR 3 (D3): the Spiritual Weapon's melee spell attack (the cast's, and each later bonus action): dice + upcast
// (upcast_dice per summon_weapon.upcast_every levels above the spell's) + the spellcasting modifier, magical force (content).
bool summon_weapon_attack(EncounterState& s, Ctx& ctx, Combatant& a, const SpellDef& def, uint8_t lvl, Combatant& t,
                          std::vector<Event>& ev) {
    DiceExpr d = def.dice;
    const int every = def.summon_weapon.upcast_every == 0 ? 1 : def.summon_weapon.upcast_every;
    if (lvl > def.level) d.count = uint8_t(std::min(255, int(d.count) + int(def.upcast_dice) * ((lvl - def.level) / every)));
    if (def.add_spellcasting_modifier) d.bonus = int16_t(d.bonus + modifier(a.abilities, a.spellcasting_ability));
    Attack atk{def.content_id, int8_t(spell_attack_bonus(a, def)), d, def.damage_type, def.summon_weapon.reach_ft, false, false};
    atk.qualifiers = def.magical ? kAttackMagical : 0;
    // 7.2t: cover is measured from the weapon's tile (after its move), not the caster's space
    const ActiveSummonWeapon* w = nullptr;
    for (const auto& x : s.summon_weapons) if (x.owner == a.id && x.spell_id == def.id) w = &x;   // the newest row
    const bool had = ctx.has_cover_origin;
    if (w && w->has_tile) { ctx.has_cover_origin = true; ctx.cover_x = w->tile_x; ctx.cover_y = w->tile_y; }
    const bool hit = do_attack(s, ctx, a, t, atk, false, ev, false, def.id);
    ctx.has_cover_origin = had;
    return hit;
}

uint32_t spell_rounds(const SpellDef& d) {
    if (d.duration == SpellDuration::Rounds) return d.duration_amount;
    if (d.duration == SpellDuration::Minutes) return uint32_t(d.duration_amount) * 10u;
    if (d.duration == SpellDuration::Hours) return uint32_t(d.duration_amount) * 600u;
    return 0;
}

// EC spider follow-up (flagged): the giant spider bite's 0-HP clause (SpellDef::zero_hp_*): stable, then one timed effect
// (zero_hp_condition for zero_hp_rounds; 600 = 1 hour) that also holds zero_hp_while. Immunity to either skips that condition.
void zero_hp_clause(EncounterState& s, const Combatant& a, Combatant& t, const SpellDef& def, std::vector<Event>& ev) {
    if (!t.death.stable) stabilize(t, ev);
    const bool main_ok = !immune_to(s, t, def.zero_hp_condition), also_ok = !immune_to(s, t, def.zero_hp_while);
    if (!main_ok && !also_ok) return;
    for (Condition k : {def.zero_hp_condition, def.zero_hp_while}) {
        if ((k == def.zero_hp_condition ? main_ok : also_ok) && !t.has(k)) {
            add_condition(t, k);
            emit(ev, EventKind::ConditionAdded, t.id, 0, int32_t(k));
        }
    }
    ActiveSpellEffect e{def.id, a.id, t.id, def.zero_hp_condition, def.save_ability, 0, RepeatSave::None, false,
                        make_timed(Expiry::Rounds, def.zero_hp_rounds, current_actor(s) == t.id), 0, false};
    e.no_condition = !main_ok;
    e.has_also = also_ok; e.also = def.zero_hp_while;
    s.effects.push_back(e);
}

// 7.2zh: a heatable object is a worn or held weapon, armor, or shield. Hands are matched by instance; worn armor has
// no instance, so equip_item is the armor def id. A hand match wins over armor.
// manufactured_metal is the predicate cast_spell_impl and legal_actions share (a hand whose instance equals the armor
// def claims that id, so a non-metal hand does not fall through to the armor). Rust-type effects use it too.
// Absent material falls back to the category rule (any weapon, armor, or shield). Only an explicit non-metal value
// (wood, leather, hide, cloth, rope) removes the target.
struct HeatedPick { uint32_t instance = 0; uint32_t def = 0; bool worn = false; };
bool explicit_non_metal(ItemMaterial m) {
    return m == ItemMaterial::Wood || m == ItemMaterial::Leather || m == ItemMaterial::Hide ||
           m == ItemMaterial::Cloth || m == ItemMaterial::Rope;
}
bool manufactured_metal(const EncounterState& s, uint32_t def_id) {
    if (def_id == 0 || !s.hooks.item_def) return false;
    const ItemDef* d = s.hooks.item_def(def_id);
    if (!d || explicit_non_metal(d->material)) return false;
    return d->kind == ItemKind::Weapon || d->kind == ItemKind::Armor || d->kind == ItemKind::Shield;
}
std::optional<HeatedPick> pick_heated_object(const EncounterState& s, const LoadoutView& v, uint32_t equip_item) {
    if (equip_item == 0 || !s.hooks.item_def) return std::nullopt;
    const HeldItem* hand = nullptr;
    if (v.main.instance == equip_item) hand = &v.main;
    else if (v.off.instance == equip_item) hand = &v.off;
    if (hand) return manufactured_metal(s, hand->def) ? std::optional<HeatedPick>{HeatedPick{hand->instance, hand->def, false}} : std::nullopt;
    if (v.armor_def != 0 && equip_item == v.armor_def && manufactured_metal(s, v.armor_def))
        return HeatedPick{v.armor_def, v.armor_def, true};
    return std::nullopt;
}
bool heat_metal_eligible(const EncounterState& s, const LoadoutView& v, uint32_t equip_item) {
    return pick_heated_object(s, v, equip_item).has_value();
}
// Deterministic equip_item ids pick_heated_object accepts: main instance, off instance, then worn armor def.
std::vector<uint32_t> heat_metal_equip_items(const EncounterState& s, const LoadoutView& v) {
    std::vector<uint32_t> ids;
    auto add = [&](uint32_t id) {
        if (id == 0 || std::find(ids.begin(), ids.end(), id) != ids.end()) return;
        if (heat_metal_eligible(s, v, id)) ids.push_back(id);
    };
    add(v.main.instance);
    add(v.off.instance);
    add(v.armor_def);
    return ids;
}
bool heated_still_held(const LoadoutView& v, const ActiveSpellEffect& e) {
    if (e.heated_worn) return e.heated_def != 0 && v.armor_def == e.heated_def;
    return e.heated_item != 0 && (v.main.instance == e.heated_item || v.off.instance == e.heated_item);
}
// After the fire damage: a CON save. Failure drops a held object (worn armor cannot be dropped) and, while the
// creature is still in contact, imposes disadvantage until the start of the caster's next turn. Success does neither.
void heat_metal_rider(EncounterState& s, Combatant& caster, Combatant& target, ActiveSpellEffect& e, const SpellDef& def,
                      std::vector<Event>& ev) {
    if (!def.held_object || target.dead) return;
    const LoadoutView* v = s.hooks.loadout_of ? s.hooks.loadout_of(s, target.id) : nullptr;
    if (!v || !heated_still_held(*v, e)) { e.while_held = false; return; }
    const SaveSource src{def.magical, 0u, 0u};
    const SaveResult r = save_roll(s, target, Ability::Con, spell_save_dc(caster, def), RollMode::Normal, ev, &src);
    emit(ev, EventKind::SavingThrowRolled, target.id, CombatantId(Ability::Con), r.roll.natural, r.roll.total, int32_t(r.success));
    if (r.success) { e.while_held = false; return; }
    bool dropped = false;
    if (!e.heated_worn && s.hooks.apply_equip) {
        ActionRequest drop{target.id, ActionKind::UseObject};
        drop.equip_op = uint8_t(EquipOp::Drop);
        drop.equip_item = e.heated_item;
        s.hooks.apply_equip(s, drop, 0, ev);
        const LoadoutView* now = s.hooks.loadout_of ? s.hooks.loadout_of(s, target.id) : nullptr;
        dropped = !now || !heated_still_held(*now, e);
    }
    e.while_held = !dropped;
}

// 7.2zj Greater Restoration: the chosen option has something to undo on `t`.
bool restore_option_applies(const EncounterState& s, const Combatant& t, RestoreOption opt) {
    switch (opt) {
    case RestoreOption::Exhaustion: return t.exhaustion_level > 0;
    case RestoreOption::Charmed:
        if (t.has(Condition::Charmed)) return true;
        for (const auto& e : s.effects)
            if (e.target == t.id && !e.no_condition && e.condition == Condition::Charmed) return true;
        return false;
    case RestoreOption::Petrified:
        if (t.has(Condition::Petrified)) return true;
        for (const auto& e : s.effects)
            if (e.target == t.id && !e.no_condition && e.condition == Condition::Petrified) return true;
        return false;
    case RestoreOption::AbilityStr: case RestoreOption::AbilityDex: case RestoreOption::AbilityCon:
    case RestoreOption::AbilityInt: case RestoreOption::AbilityWis: case RestoreOption::AbilityCha:
        return t.ability_reduction[std::size_t(int(opt) - int(RestoreOption::AbilityStr))] != 0;
    case RestoreOption::HitPointMaximum: return t.hp_max_reduction != 0;
    }
    return false;
}

// One option, then every effect on the target with ends_on_restoration (Geas ends whichever option was chosen).
void apply_one_restore(EncounterState& s, Combatant& t, RestoreOption opt, std::vector<Event>& ev) {
    switch (opt) {
    case RestoreOption::Exhaustion:
        if (t.exhaustion_level > 0) t.exhaustion_level = uint8_t(t.exhaustion_level - 1);
        if (t.exhaustion_level == 0 && t.has(Condition::Exhaustion)) {
            remove_condition(t, Condition::Exhaustion);
            emit(ev, EventKind::ConditionRemoved, t.id, 0, int32_t(Condition::Exhaustion));
        }
        break;
    case RestoreOption::Charmed:
    case RestoreOption::Petrified: {
        const Condition c = opt == RestoreOption::Charmed ? Condition::Charmed : Condition::Petrified;
        bool ended = false;
        uint32_t sp = 0;
        CombatantId caster = 0;
        for (std::size_t i = 0; i < s.effects.size(); ++i) {
            if (s.effects[i].target != t.id || s.effects[i].no_condition || s.effects[i].condition != c) continue;
            sp = s.effects[i].spell_id; caster = s.effects[i].caster;
            end_effect(s, i, ev);
            ended = true;
            break;
        }
        if (ended) end_concentration_if_empty(s, caster, sp, ev);
        else if (t.has(c)) {
            remove_condition(t, c);
            emit(ev, EventKind::ConditionRemoved, t.id, 0, int32_t(c));
        }
        break;
    }
    case RestoreOption::AbilityStr: case RestoreOption::AbilityDex: case RestoreOption::AbilityCon:
    case RestoreOption::AbilityInt: case RestoreOption::AbilityWis: case RestoreOption::AbilityCha: {
        const std::size_t i = std::size_t(int(opt) - int(RestoreOption::AbilityStr));
        const int red = t.ability_reduction[i];
        t.abilities.score[i] = int8_t(std::min(127, int(t.abilities.score[i]) + red));
        t.ability_reduction[i] = 0;
        break;
    }
    case RestoreOption::HitPointMaximum:
        t.hp_max_reduction = 0;
        break;
    }
    std::vector<std::pair<uint32_t, CombatantId>> ended;
    for (std::size_t i = 0; i < s.effects.size();) {
        if (s.effects[i].target == t.id && s.effects[i].ends_on_restoration) {
            ended.push_back({s.effects[i].spell_id, s.effects[i].caster});
            end_effect(s, i, ev);
        } else ++i;
    }
    for (const auto& k : ended) end_concentration_if_empty(s, k.second, k.first, ev);
}

std::vector<Combatant*> resolve_effect(EncounterState& s, Ctx& ctx, Combatant& a, const SpellDef& def, uint8_t lvl,
                                       const std::vector<Combatant*>& T, bool within_5ft, std::vector<Event>& ev) {
    std::vector<Combatant*> affected;
    if (def.ethereal_toggle || def.illusory_appearance || def.invisible_passage) return affected;   // the action returned before resolve_effect
    switch (def.kind) {
    case SpellEffectKind::SpellAttack: {
        Attack atk{def.content_id, int8_t(spell_attack_bonus(a, def)), scaled_dice(def, lvl, a.caster_level),
                   def.damage_type, uint8_t(std::min<int>(def.range_ft, 255)), !def.melee, false};
        atk.qualifiers = def.magical ? kAttackMagical : 0;   // spell damage is magical (bypasses "nonmagical" resistance)
        if (def.heal_caster_half) { atk.drain_damage_type = int8_t(def.damage_type); atk.heal_half_typed = true; }   // Phase 2.3
        const int beams = scaled_beams(def, lvl, a.caster_level);
        for (int i = 0; i < beams; ++i) {   // one attack roll per beam: one target, or one per beam
            Combatant* t = T.size() == 1 ? T[0] : T[std::size_t(i)];
            // EC spider follow-up (flagged): a non-spell ranged attack_effect (Web) takes the ranged facts sim filled
            const bool rdis = !def.is_spell && !def.melee && ctx.ranged_disadvantage;
            const SpellMod* sm = nullptr;   // 7.2zb Agonizing / Repelling Blast: per beam hit
            for (const SpellMod& m : a.spell_mods) if (m.spell_id == def.id && def.is_spell) { sm = &m; break; }
            Attack batk = atk;
            if (sm && sm->damage_ability < 6) batk.damage.bonus = int16_t(batk.damage.bonus + modifier(a.abilities, Ability(sm->damage_ability)));
            if (!t->dead && do_attack(s, ctx, a, *t, batk, within_5ft, ev, rdis, def.id)) {   // TODO: ranged facts for spell attacks
                affected.push_back(t);
                if (sm && sm->push_ft > 0 && !t->dead) {
                    ForcedMoveQuery q; q.mover = t->id; q.source = a.id; q.mode = 1; q.feet = sm->push_ft;
                    ctx.forced_queue.push_back(q);
                }
            } else if (def.miss_half && !t->dead) {   // 7.2zg Acid Arrow on_miss half: half the initial damage, no rider
                bool duplicate = false;   // an attack that went to a Mirror Image duplicate never reaches the caster
                for (auto it = ev.rbegin(); it != ev.rend(); ++it)
                    if (it->kind == EventKind::AttackResolved) { duplicate = (it->c & 4) != 0; break; }
                const int dealt = duplicate ? 0 : std::max(0, roll_dice(s.rng, batk.damage)) / 2;
                if (dealt > 0) {
                    const TrigSrc ts{&a, nullptr, true};
                    std::vector<DamagePiece> cp;   // Phase 3 Bestow Curse option 4
                    if (!s.modifiers.empty()) curse_extra_damage(s, a.id, *t, false, cp, true);   // the miss halves the extra too
                    if (cp.empty()) damage_creature(s, *t, zone_apply_damage(s, *t, int16_t(dealt), def.damage_type, batk.qualifiers), false, ev, &ts, &ctx);
                    else { cp.insert(cp.begin(), {int16_t(dealt), def.damage_type}); damage_creature(s, *t, zone_apply_damage_parts(s, *t, cp, batk.qualifiers), false, ev, &ts, &ctx); }
                }
            }
        }
        break;
    }
    case SpellEffectKind::AutoHit: {
        const int darts = scaled_darts(def, lvl);
        std::vector<Combatant*> per_dart(std::size_t(darts), T[0]);
        if (T.size() > 1) per_dart = T;
        std::vector<Combatant*> distinct;
        for (Combatant* t : per_dart) if (std::find(distinct.begin(), distinct.end(), t) == distinct.end()) distinct.push_back(t);
        // Shield's trigger includes being targeted by Magic Missile: a BeingHit window with spell_id
        // (attack_total 0). Simultaneous darts: every target reacts before any damage.
        auto react = [&](Combatant* t) {
            if (t->dead || t->reaction_blocks_spell == def.id) return;
            ReactionWindow w = new_window(s, ctx, ReactionTrigger::BeingHit, a.id);
            w.target = t->id; w.spell_id = def.id; w.target_ac = int16_t(t->ac + t->reaction_ac_bonus);
            auto blocks = [&](const ReactionOption& o) {
                const SpellDef* sd = o.slot_level > 0 ? spell_def(s, o.option_id) : nullptr;
                return o.kind == ReactionOptionKind::AcBonus && sd && sd->blocks_spell == def.id;
            };
            being_hit_window(s, ctx, a, *t, w, ev, blocks);
        };
        if (def.simultaneous) for (Combatant* t : distinct) react(t);
        for (Combatant* t : distinct) {
            if (t->dead) continue;
            affected.push_back(t);
            if (!def.simultaneous) react(t);
            for (Combatant* d : per_dart) {
                if (d != t || t->dead) continue;
                if (t->reaction_blocks_spell == def.id) continue;   // Shield: no damage from the darts
                int dmg = std::max(0, roll_dice(s.rng, def.dice));
                { const TrigSrc ts{&a, nullptr, true}; damage_creature(s, *t, zone_apply_damage(s, *t, int16_t(dmg), def.damage_type, kAttackMagical), false, ev, &ts, &ctx); }   // Magic Missile: no curse extra (deferred)
            }
        }
        break;
    }
    case SpellEffectKind::Save: {
        if (def.possess) {
            for (Combatant* t : T) {
                if (!t || t->dead || t == &a) continue;
                if (const auto why = possession_target_refusal(*t, &def); !why.empty()) continue;
                if (possession_immune(s, t->id, a.id, def.id)) continue;   // already immune: no roll, the action is spent
                const int dc = spell_save_dc(a, def);
                const SaveSource src{false, 0, 0};   // the sentence does not say magic
                auto r = save_roll(s, *t, def.save_ability, dc, RollMode::Normal, ev, &src);
                emit(ev, EventKind::SavingThrowRolled, t->id, CombatantId(def.save_ability), r.roll.natural, r.roll.total,
                     int32_t(r.success));
                if (r.success) {
                    if (def.success_immunity_hours > 0 && !t->dead)
                        s.action_immunities.push_back(ActionImmunity{t->id, def.success_immunity_scope == 1 ? a.id : CombatantId(0),
                                                                     def.id, uint32_t(s.round) + uint32_t(def.success_immunity_hours) * 600u});
                    continue;
                }
                if (const auto why = begin_possession(s, a.id, t->id, def.id, def.success_immunity_hours, def.success_immunity_scope, ev);
                    !why.empty())
                    continue;
            }
            break;
        }
        const int dc = spell_save_dc(a, def);
        const uint8_t dq = def.magical ? kAttackMagical : 0;
        const DiceExpr sdice = scaled_dice(def, lvl, a.caster_level);
        // B10: an empty Whirlwind names nobody, so it draws no damage dice. A named target still shares one roll.
        const bool whirl_quiet = T.empty() && is_space_save(def);
        const bool roll_dmg = !whirl_quiet && (def.dice.count > 0 || def.dice.bonus > 0);
        const int dmg = roll_dmg ? std::max(0, ctx.empower > 0 ? roll_empowered(s.rng, sdice, false, ctx.empower)
                                                                : roll_dice(s.rng, sdice))
                                 : 0;   // one roll for all targets
        const bool roll_also = !whirl_quiet && def.has_also_damage && (def.also_dice.count > 0 || def.also_dice.bonus > 0);
        const int also_dmg = roll_also ? std::max(0, roll_dice(s.rng, def.also_dice)) : 0;   // 7.2zj: second packet, not upcast, not empowered
        bool applied = false;
        const bool area = def.area != AreaShape::None;
        for (Combatant* t : T) {
            if (ctx.zone_excluded && std::find(ctx.zone_excluded->begin(), ctx.zone_excluded->end(), t->id) != ctx.zone_excluded->end())
                continue;   // C-D D2: not chosen. No save, no event, no immunity, no aging.
            if (t->dead) continue;
            if (possession_target_refusal(*t, &def).size() != 0) continue;   // a possessing ghost is not in the area
            const Cover cov = area ? cover_of(s, a.id, t->id, true, def.id, ctx.has_area_origin, ctx.area_x, ctx.area_y)
                                   : cover_of(s, a.id, t->id, false, def.id);   // 7.2t: per target (Dex saves only)
            if (cov == Cover::Total && !def.total_cover_saves) continue;   // total cover skips unless the save says it still saves (C-D D1b)
            if (def.control != ControlKind::None && ((def.control_excluded & bit(t->creature_type)) ||
                                                     (def.control_min_int > 0 && t->abilities[Ability::Int] <= def.control_min_int)))
                continue;   // 7.2v: unaffected (Command: undead; Hideous Laughter: Intelligence 4 or less): no save
            if ((def.contain != 0 || def.condition_max_size >= 0) && contain_refused(s, a, *t, def))
                continue;   // 7.2w: too large / already holding one: no save (also a size-gated save_condition rider: Shield Bash)
            if (!def.is_spell && def.target_types != 0 && !valid_target_type(def, *t))
                continue;   // 7.2y target_creature_types (Turn Undead: undead): others are not affected and make no save
            if (!def.is_spell && (def.excluded_types & bit(t->creature_type)) != 0)
                continue;   // B17 exclude_creature_types (Horrifying Visage: undead): no save, no immunity, no aging
            if ((def.control == ControlKind::Turned || (def.control == ControlKind::Command && !def.charm_command)) && s.hooks.sight_facts) {
                // Turn Undead on a possessing ghost uses the body's space and the body's senses (a ruling).
                const CombatantId perceiver = (def.control == ControlKind::Turned && t->possessing != 0) ? t->possessing : t->id;
                if (!sight(s, perceiver, a.id).perceives)
                    continue;   // 7.2x: Turn Undead / Command need the target to see or hear the user. Charm is telepathic (no perceive gate).
            }
            if (def.charm_immune && (immune_to(s, *t, Condition::Charmed) || immune_from(s, *t, Condition::Charmed, a.id)))
                continue;   // 7.2zj Suggestion: immune to the charmed condition, so immune to the effect (no save)
            if (def.requires_hearing && t->has(Condition::Deafened))
                continue;   // 7.2zj: a deafened creature is unaffected (no save)
            if (def.target_sees_source && (t->has(Condition::Blinded) || (s.hooks.sight_facts && !sight(s, t->id, a.id).can_see))) {
                // Tier-A §26 (Dreadful Glare "that can see the mummy"): no save, no immunity
                emit(ev, EventKind::FeatureTriggered, a.id, t->id, int32_t(def.id), 0, 3);
                continue;
            }
            if (def.aware_only && (t->has(Condition::Unconscious) || is_hidden_from(s, a.id, t->id)))
                continue;   // C-D D3: not aware. No save, no event, no immunity.
            if (def.success_immunity_hours > 0 && std::any_of(s.action_immunities.begin(), s.action_immunities.end(),
                    [&](const ActionImmunity& im) { return im.creature == t->id && im.spell_id == def.id &&
                                                           (im.source == 0 || im.source == a.id) && uint32_t(s.round) < im.until_round; }))
                continue;   // Tier-A §26: immune after a success (no roll, no event, like the ghast Stench)
            uint32_t dmg_types = 0;
            if (def.dice.count > 0 || def.dice.bonus > 0) dmg_types |= bit(def.damage_type);
            if (def.has_also_damage) dmg_types |= bit(def.also_damage_type);
            SaveSource src{def.magical, def.applies_condition ? bit(def.condition) : 0u, dmg_types};
            for (const auto& xe : def.extra_effects)   // C-CHG SF4: a failed save is pushed and then knocked prone
                if (xe.kind == SpellEffectKind::ForcedMove && xe.forced.then_prone) src.conditions |= bit(Condition::Prone);
            const bool spared = ctx.spared && std::find(ctx.spared->begin(), ctx.spared->end(), t->id) != ctx.spared->end();
            SaveResult r{};
            RollMode mode = RollMode::Normal;
            if (ctx.heighten == t->id) mode = RollMode::Disadvantage;
            if (def.hostile_save_advantage && side_of(s, *t) != side_of(s, a)) {   // 7.2zj: fighting the caster's side; Heightened cancels it
                mode = mode == RollMode::Disadvantage ? RollMode::Normal : RollMode::Advantage;
            }
            const Ability ab = leap_save_ability(*t, def);   // B8: Str or Dex, the higher save bonus (tie: the first)
            if (spared) {   // R-G14 Careful / Sculpt Spells: automatic success, no roll (natural 0, total 0)
                r.success = true;
            } else {
                r = save_roll(s, *t, ab, dc, mode, ev, &src, cover_bonus_for(cov, &def));
            }
            emit(ev, EventKind::SavingThrowRolled, t->id, CombatantId(ab), r.roll.natural, r.roll.total,
                 int32_t(r.success));
            int dealt = r.success ? (def.on_save == OnSave::Half ? dmg / 2 : 0) : dmg;
            if (spared && ctx.spared_no_damage) dealt = 0;
            if (t->evasion && ab == Ability::Dex && def.on_save == OnSave::Half) dealt = r.success ? 0 : dmg / 2;   // Evasion
            const int16_t hp_before = t->hp;
            int drained = 0;   // B16: the mitigated packet, before temporary hit points and before a reduce-damage reaction
            if (dealt > 0) {
                DamageApplied preview = zone_apply_damage(s, *t, int16_t(std::min(dealt, 32767)), def.damage_type, dq);
                std::vector<DamagePiece> cp;   // Phase 3 Bestow Curse option 4: the caster's spell damage
                if (!s.modifiers.empty()) curse_extra_damage(s, a.id, *t, false, cp, dealt < dmg);   // the extra follows the spell's halving
                if (!cp.empty()) {
                    cp.insert(cp.begin(), {int16_t(std::min(dealt, 32767)), def.damage_type});
                    preview = zone_apply_damage_parts(s, *t, cp, dq);
                }
                drained = preview.dealt;
                const TrigSrc ts{&a, nullptr, true};
                damage_creature(s, *t, preview, false, ev, &ts, &ctx);
            }
            if (def.save_drain_max_hp && drained > 0 && !t->dead) life_drain(s, *t, drained, 0, a.id, ev);
            if (def.has_also_damage && !t->dead) {   // 7.2zj Ice Storm: the cold packet uses the same save, half, and Evasion
                int extra = r.success ? (def.on_save == OnSave::Half ? also_dmg / 2 : 0) : also_dmg;
                if (spared && ctx.spared_no_damage) extra = 0;
                if (t->evasion && ab == Ability::Dex && def.on_save == OnSave::Half) extra = r.success ? 0 : also_dmg / 2;
                if (extra > 0) { const TrigSrc ts{&a, nullptr, true}; damage_creature(s, *t, dealt > 0 ? zone_apply_damage(s, *t, int16_t(extra), def.also_damage_type, dq)
                                                                              : curse_packet(s, a.id, *t, extra, def.also_damage_type, dq, extra < also_dmg), false, ev, &ts, &ctx); }   // Phase 3: curse extra once
            }
            if (def.zero_hp_rounds > 0 && dealt > 0 && hp_before > 0 && t->hp <= 0 && !t->dead)   // EC spider follow-up (flagged)
                zero_hp_clause(s, a, *t, def, ev);
            if (!r.success) affected.push_back(t);
            // B10: queue the fling before the untracked-prone `continue` below. Face 1 is +x; the eight faces go
            // clockwise. The d8 is drawn only on a failure, after the save, in named-target order. A dead target is not moved.
            if (!r.success && def.whirl_ft > 0 && !t->dead) {
                static constexpr int8_t kDx[8] = {1, 1, 0, -1, -1, -1, 0, 1};
                static constexpr int8_t kDy[8] = {0, 1, 1, 1, 0, -1, -1, -1};
                const int face = s.rng.d(8);
                ForcedMoveQuery q; q.mover = t->id; q.source = a.id; q.mode = 1; q.feet = def.whirl_ft;
                q.dir_x = kDx[face - 1]; q.dir_y = kDy[face - 1];
                q.impact_per_ft = def.impact_per_ft; q.impact_die = def.impact_die; q.impact_type = def.impact_type;
                q.impact_save = def.impact_save; q.impact_dc = def.impact_dc;
                ctx.forced_queue.push_back(q);
            }
            // B11: the failure damage already landed. Large or smaller, and only while the cap has room.
            // A success takes none of it (on_save is None) and is pushed below.
            if (!r.success && def.whelm && !t->dead) apply_whelm_grapple(s, a, *t, def, ev);
            if (!r.success && def.drop_to_zero && !t->dead) drop_to_zero_hp(s, *t, ev);   // B15 Death Glare
            if (r.success && def.success_immunity_hours > 0 && !t->dead)   // Tier-A §26: "immune to ... for the next 24 hours"
                s.action_immunities.push_back(ActionImmunity{t->id, def.success_immunity_scope == 1 ? a.id : CombatantId(0), def.id,
                                                             uint32_t(s.round) + uint32_t(def.success_immunity_hours) * 600u});
            // B17: fail by age_margin or more ages, even when the primary condition is not applied. Not a second condition.
            if (def.age_margin > 0 && !r.success && !t->dead && int(r.roll.total) <= dc - int(def.age_margin)) {
                const int rolled = std::max(0, roll_dice(s.rng, def.age_dice));
                const int years = rolled * int(def.age_years_per);
                if (years > 0)
                    t->aged_years = uint16_t(std::min(65535, int(t->aged_years) + years));
            }
            if (!r.success && !t->dead && def.disease)   // B6: the failed disease save. Immunity to the condition does not skip it.
                contract_disease(s, *t, def, a.id, dc);
            if (r.success && def.contain == 1 && !t->dead) s.contain_exits.push_back({a.id, t->id, 3});   // 7.2w: sim pushes it 5 ft
            // Turn Undead on a possessing ghost: end (reason 3), place, then Turned or Destroy.
            if (!r.success && t->possessing != 0 && def.control == ControlKind::Turned)
                end_possession(s, t->id, 3, ev, true);
            if (!r.success && !t->dead && def.destroy_cr8_max > 0 && t->creature_type == CreatureType::Undead && t->cr8 >= 0 &&
                t->cr8 <= int(def.destroy_cr8_max)) {   // 7.2v Destroy Undead: destroyed instead of turned
                kill(*t, ev);
                continue;
            }
            if (def.suppress_conditions != 0 && !r.success && !t->dead) {   // 7.2zj Calm Emotions: suppress, do not apply a condition
                ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, def.save_ability, int16_t(dc),
                                    RepeatSave::None, def.concentration, effect_timed(s, def, a.id, t->id), lvl, false};
                x.no_condition = true;
                x.suppress_mask = def.suppress_conditions;
                for (auto& o : s.effects) {
                    if (o.target != t->id || o.no_condition) continue;
                    if ((def.suppress_conditions & bit(o.condition)) == 0) continue;
                    if (o.suppress_count < 255) ++o.suppress_count;
                }
                for (auto& sc : s.sourced) {
                    if (sc.target != t->id || (def.suppress_conditions & bit(sc.condition)) == 0) continue;
                    if (sc.suppress_count < 255) ++sc.suppress_count;
                }
                for (Condition k : {Condition::Charmed, Condition::Frightened}) {
                    if ((def.suppress_conditions & bit(k)) == 0) continue;
                    bool holder = false;
                    for (const auto& o : s.effects)
                        if (o.target == t->id && !o.no_condition && o.condition == k && o.suppress_count == 0) holder = true;
                    for (const auto& sc : s.sourced)
                        if (sc.target == t->id && sc.condition == k && sc.suppress_count == 0) holder = true;
                    if (holder || !t->has(k)) continue;
                    bool tracked = false;
                    for (const auto& o : s.effects)
                        if (o.target == t->id && !o.no_condition && o.condition == k) tracked = true;
                    for (const auto& sc : s.sourced)
                        if (sc.target == t->id && sc.condition == k) tracked = true;
                    if (!tracked) x.suppress_untracked |= bit(k);
                    remove_condition(*t, k);
                    emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(k));
                }
                s.effects.push_back(x);
                applied = true;
                continue;
            }
            if (def.control != ControlKind::None && !def.applies_condition && !r.success && !t->dead) {   // Turned / Command
                ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, def.save_ability, int16_t(dc), def.repeat_save,
                                    def.concentration, effect_timed(s, def, a.id, t->id),
                                    lvl, def.control == ControlKind::Turned};
                x.no_condition = true; x.control = uint8_t(def.control);
                x.command_word = def.control == ControlKind::Command ? ctx.command_word : uint8_t(0);
                s.effects.push_back(x);
                applied = true;
                continue;
            }
            // Petrifying Gaze: failing by escalate_margin or more applies escalate_to at once, with no repeat save
            const bool at_once = def.escalates && def.escalate_margin > 0 && !r.success && int(r.roll.total) <= dc - int(def.escalate_margin);
            const Condition cond = at_once ? def.escalate_to : def.condition;
            // Tier-A §26: failing by also_margin or more also applies also_condition on the same entry, even when the target
            // is immune to the primary condition (then the entry carries only also_condition).
            const bool also_hit = def.also_margin > 0 && def.applies_condition && !r.success && !t->dead &&
                                  int(r.roll.total) <= dc - int(def.also_margin) &&
                                  !immune_to(s, *t, def.also_condition) && !immune_from(s, *t, def.also_condition, a.id);
            if (also_hit && (immune_to(s, *t, cond) || immune_from(s, *t, cond, a.id))) {
                if (!t->has(def.also_condition)) {
                    add_condition(*t, def.also_condition);
                    emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(def.also_condition));
                }
                note_source(s, def.also_condition, a.id, t->id);
                applied = true;
                s.effects.push_back(ActiveSpellEffect{def.id, a.id, t->id, def.also_condition, def.save_ability, int16_t(dc),
                                                      def.repeat_save, def.concentration, effect_timed(s, def, a.id, t->id), lvl, false});
                s.effects.back().ends_on = def.ends_on;
                continue;
            }
            if (def.applies_condition && !r.success && !t->dead && !immune_to(s, *t, cond) && !immune_from(s, *t, cond, a.id)) {
                if (def.charm_command) {   // one charmed target: the previous effect ends (and that ending grants the immunity)
                    for (;;) {
                        auto old = std::find_if(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                            return o.spell_id == def.id && o.caster == a.id && o.target != t->id &&
                                   o.control == uint8_t(ControlKind::Command); });
                        if (old == s.effects.end()) break;
                        end_effect(s, std::size_t(old - s.effects.begin()), ev);
                    }
                }
                if (!t->has(cond)) {
                    add_condition(*t, cond);
                    emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(cond));
                }
                note_source(s, cond, a.id, t->id);
                applied = true;
                if (def.condition_untracked && !at_once) continue;   // ends by its own rules (prone): no effect entry, like Shove
                s.effects.push_back(ActiveSpellEffect{def.id, a.id, t->id, cond, def.save_ability,
                                                      int16_t(dc), at_once ? RepeatSave::None : def.repeat_save, def.concentration,
                                                      at_once ? Timed{} : effect_timed(s, def, a.id, t->id),
                                                      lvl, (def.ends_on & kEndsOnDamage) != 0});   // 7.2zg Hypnotic Pattern
                s.effects.back().ends_on = def.ends_on;
                s.effects.back().ends_on_restoration = def.ends_on_restoration;   // 7.2zj Geas
                if (def.escalates && !at_once) { s.effects.back().escalates = true; s.effects.back().escalate_to = def.escalate_to; }
                s.effects.back().control = uint8_t(def.control);
                if (def.charm_command && def.success_immunity_hours > 0) {   // B16: the effect ending grants the same immunity as a success
                    s.effects.back().action_immunity_on_end_hours = def.success_immunity_hours;
                    s.effects.back().action_immunity_on_end_scope = def.success_immunity_scope;
                }
                if (def.immune_on_effect_end && def.success_immunity_hours > 0) {   // B17: the fright ending grants the same immunity
                    s.effects.back().action_immunity_on_end_hours = def.success_immunity_hours;
                    s.effects.back().action_immunity_on_end_scope = def.success_immunity_scope;
                    s.effects.back().repeat_save_magical = def.magical;
                }
                // Shared-recharge followers (breaths are not magical). Other spells and actions leave the
                // flag false, so their repeat saves stay the default magical and the bytes do not move.
                if (def.repeat_save_follows_magical)
                    s.effects.back().repeat_save_magical = def.magical;
                s.effects.back().repeat_los_disadvantage = def.repeat_los_disadvantage;   // C-D D4: derived, not hashed
                // 7.2v: prone and incapacitated. Incapacitated is this effect's own only if it added it, so ending the
                // laughter never strips an Incapacitated from another source.
                if (def.control == ControlKind::Laughter && !t->has(Condition::Incapacitated)) {
                    s.effects.back().has_also = true; s.effects.back().also = Condition::Incapacitated;
                    add_condition(*t, Condition::Incapacitated);
                    emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(Condition::Incapacitated));
                }
                if (also_hit && !t->has(def.also_condition)) {   // Tier-A §26: one entry, so ending it ends both
                    s.effects.back().has_also = true; s.effects.back().also = def.also_condition;
                    add_condition(*t, def.also_condition);
                    emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(def.also_condition));
                    note_source(s, def.also_condition, a.id, t->id);
                }
                // B3b: paralyzed while poisoned. Only when the primary condition was applied (immunity to it skips this
                // block). One entry, so a successful repeat save or the timer ends both.
                if (def.has_while && !s.effects.back().has_also &&
                    !immune_to(s, *t, def.while_condition) && !immune_from(s, *t, def.while_condition, a.id)) {
                    s.effects.back().has_also = true; s.effects.back().also = def.while_condition;
                    if (!t->has(def.while_condition)) {
                        add_condition(*t, def.while_condition);
                        emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(def.while_condition));
                    }
                    note_source(s, def.while_condition, a.id, t->id);
                }
                if (def.escape_dc > 0) { s.effects.back().dc = def.escape_dc; s.effects.back().escape_check = true; }   // 7.2w: Engulf
                set_contain(s.effects.back(), def, *t, ev);
            }
            // B8: a successful save is pushed out of the leaper's space. The push is queued with the spell's other
            // forced moves and resolved in finalize_forced. Zero feet (the hook found no space) knocks the creature prone.
            if (r.success && def.leap_push_ft > 0 && !t->dead) {
                ForcedMoveQuery q; q.mover = t->id; q.source = a.id; q.mode = 1; q.feet = def.leap_push_ft;
                q.prone_if_blocked = true;
                ctx.forced_queue.push_back(q);
            }
            // B11: pushed out of the user's space. No damage on this success, and not prone if the walk stops short.
            if (r.success && def.whelm && !t->dead) {
                ForcedMoveQuery q; q.mover = t->id; q.source = a.id; q.mode = 1; q.feet = kWhelmPushCapFt;
                q.clear_of_source = true;
                ctx.forced_queue.push_back(q);
            }
        }
        if (def.difficult_until == 1 && def.area != AreaShape::None) {   // 7.2zj Ice Storm: difficult terrain even if every save succeeds
            ActiveZone z;
            z.zone_id = s.next_zone_id++;
            z.spell_id = def.id; z.owner = a.id; z.slot_level = lvl; z.dc = int16_t(dc);
            z.concentration = false;
            z.timed = make_timed(Expiry::EndOfCasterNextTurn, 1, current_actor(s) == a.id);
            if (ctx.has_area_origin) { z.has_anchor_tile = true; z.anchor_x = ctx.area_x; z.anchor_y = ctx.area_y; }
            z.size_ft = def.area_size_ft;
            const uint32_t id = z.zone_id;
            s.zones.push_back(std::move(z));
            emit(ev, EventKind::ZoneCreated, a.id, 0, int32_t(id), int32_t(def.id), int32_t(def.zone.flags));
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        ctx.heighten = 0;   // R-G14: Heightened covers only the first save against the spell
        break;
    }
    case SpellEffectKind::Heal: {
        const DiceExpr dice = scaled_dice(def, lvl, a.caster_level);
        for (Combatant* t : T) {
            if (t->dead || (def.excluded_types & bit(t->creature_type))) continue;   // no effect (Cure Wounds: undead)
            const bool maxed = !s.modifiers.empty() && std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) {
                return m.target == t->id && m.spec.heal_maximum != 0; });   // 7.2zi Beacon of Hope: no rng draw
            int amt = (maxed ? dice_max(dice) : roll_dice(s.rng, dice)) + (def.add_spellcasting_modifier ? modifier(a.abilities, a.spellcasting_ability) : 0);
            if (a.has_heal_bonus && def.is_spell && ctx.slot_cast && lvl >= 1)   // 7.2zc Disciple of Life: a spell cast with a slot of level 1+
                amt += int(a.heal_bonus_flat) + (a.heal_bonus_per_level ? int(lvl) : 0);
            if (amt <= 0) continue;
            bool was_unconscious = t->has(Condition::Unconscious);
            auto h = heal_hp(s, *t, int16_t(amt));
            commit_healing(*t, h);
            emit(ev, EventKind::Healed, a.id, t->id, h.healed, h.hp_after, h.from_zero);
            affected.push_back(t);
            if (h.from_zero && was_unconscious)
                emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(Condition::Unconscious));
        }
        break;
    }
    case SpellEffectKind::ApplyCondition: {   // no save: the condition lasts with the spell
        bool applied = false;
        for (Combatant* t : T) {
            if (t->dead) continue;
            // C-T T4: immunity to restrained does not block a swallow. It skips only adding Restrained.
            const bool immune_cond = immune_to(s, *t, def.condition) || immune_from(s, *t, def.condition, a.id);
            if (immune_cond && def.contain != 2) continue;
            if (contain_refused(s, a, *t, def)) continue;   // 7.2w: Net (size, formless), Swallow (size, one at a time)
            if (!immune_cond && !t->has(def.condition)) {
                add_condition(*t, def.condition);
                emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(def.condition));
            }
            note_source(s, def.condition, a.id, t->id);
            if (!def.condition_untracked) {   // ends by its own rules (prone): no effect entry, like Shove
                s.effects.push_back(ActiveSpellEffect{def.id, a.id, t->id, def.condition, Ability::Wis, 0, RepeatSave::None,
                                                      def.concentration,
                                                      effect_timed(s, def, a.id, t->id),
                                                      lvl, (def.ends_on & kEndsOnDamage) != 0});   // 7.2zg
                s.effects.back().ends_on = def.ends_on;   // 7.2zc Invisibility; 7.2zd Sanctuary (harmful_cast)
                if (immune_cond && def.contain == 2) s.effects.back().no_condition = true;   // C-T T4: swallowed, not restrained
                if (def.has_ward) {   // 7.2zd Sanctuary: the ward save is against the caster's spell save DC
                    s.effects.back().save_ability = def.ward_save;
                    s.effects.back().dc = int16_t(spell_save_dc(a, def));
                }
                if (def.escape_dc > 0) { s.effects.back().dc = def.escape_dc; s.effects.back().escape_check = true; }   // EC (flagged): Web
                if (def.escape_dc > 0 && def.object_hp > 0) {   // EC spider follow-up (flagged): the web as an object
                    auto& w = s.effects.back();
                    w.object_hp = def.object_hp; w.object_ac = def.object_ac;
                    w.object_vulnerable = def.object_vulnerable; w.object_immune = def.object_immune;
                }
                set_contain(s.effects.back(), def, *t, ev);   // 7.2w: Swallow (a rider of the bite)
                if (def.contain == 2 && def.contain_ends_grapple)   // C-T T3: bite damage, then swallowed, then the grapple ends
                    end_grapple_pair(s, a.id, t->id, ev);
                // B7: blinded while restrained (Shambling Mound Engulf). Same one-entry rule as the Save path's `while`.
                // Swallow (contain 2) already set has_also, so this does not add a second blindness.
                if (def.has_while && !s.effects.back().has_also &&
                    !immune_to(s, *t, def.while_condition) && !immune_from(s, *t, def.while_condition, a.id)) {
                    s.effects.back().has_also = true; s.effects.back().also = def.while_condition;
                    if (!t->has(def.while_condition)) {
                        add_condition(*t, def.while_condition);
                        emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(def.while_condition));
                    }
                    note_source(s, def.while_condition, a.id, t->id);
                }
            }
            affected.push_back(t);
            applied = true;
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::ForcedMove: {   // R-G9: queued; deferred (defer_forced) after the effect's saves and damage
        const uint16_t feet = def.forced.up_to && ctx.forced_feet > 0 ? std::min(ctx.forced_feet, def.forced.feet) : def.forced.feet;
        for (Combatant* t : T) {
            if (t->dead || t == &a) continue;
            if (def.forced.max_size >= 0 && int(t->size) > int(def.forced.max_size)) continue;   // too big: only the push is skipped
            ForcedMoveQuery q; q.mover = t->id; q.source = a.id; q.mode = def.forced.mode; q.feet = feet;
            q.prone_after = def.forced.then_prone;   // C-CHG: prone after the push (finalize_forced)
            ctx.forced_queue.push_back(q);
            affected.push_back(t);
        }
        break;
    }
    case SpellEffectKind::Teleport: {   // R-G9: the caster; the destination is sim's
        ForcedMoveQuery q; q.mover = a.id; q.source = a.id; q.mode = 0; q.feet = ctx.teleport_feet; q.teleport = true;
        q.has_dest = ctx.has_teleport_dest; q.dest_x = ctx.teleport_x; q.dest_y = ctx.teleport_y;
        ctx.forced_queue.push_back(q);
        affected.push_back(&a);
        break;
    }
    case SpellEffectKind::ApplyModifier: if (def.curse_options) {   // Phase 3 Bestow Curse: the chosen curse option
        const SaveSource src{def.magical, 0, 0};
        bool applied = false;
        for (Combatant* t : T) {
            if (t->dead) continue;
            auto r = save_roll(s, *t, def.modifier_save, spell_save_dc(a, def), RollMode::Normal, ev, &src);
            emit(ev, EventKind::SavingThrowRolled, t->id, CombatantId(def.modifier_save), r.roll.natural, r.roll.total,
                 int32_t(r.success) | 8);
            if (r.success) continue;   // a success resists: not cursed
            ModifierSpec base = def.modifier;
            base.source = def.id; base.concentration = def.concentration; base.stack = true;
            bool any = false;
            auto put = [&](ModifierSpec m, const char* tag) {
                m.id = spell_id_of(def.content_id + tag);
                if (apply_modifier(s, a.id, t->id, m, ev)) {
                    any = true;
                    for (auto& am : s.modifiers) if (am.spec.id == m.id && am.target == t->id && am.caster == a.id) am.slot_level = lvl;
                }
            };
            switch (def.curse_choice) {
            case 1: {   // "disadvantage on ability checks and saving throws made with that ability score"
                ModifierSpec c = base;
                c.mode = RollMode::Disadvantage; c.has_ability = true; c.ability = Ability(def.curse_ability); c.chosen_ability = true;
                c.stat = ModStat::AbilityCheck; put(c, "#curse_check");
                c.stat = ModStat::Save; put(c, "#curse_save");
                break;
            }
            case 2: {   // "disadvantage on attack rolls against you"
                ModifierSpec c = base;
                c.stat = ModStat::AttackRoll; c.mode = RollMode::Disadvantage;
                c.when = {Predicate{PredicateKind::SubjectIsCaster, 0, 0, 0}};
                put(c, "#curse_attack");
                break;
            }
            case 3: {   // start of each of its turns: Wisdom save, a failure wastes its action (the curse stays)
                ModifierSpec c = base; c.stat = ModStat::CurseWastedAction; c.mode = RollMode::Normal; put(c, "#curse_action");
                break;
            }
            case 4: {   // "your attacks and spells deal an extra 1d8 necrotic damage to the target"
                ModifierSpec c = base; c.stat = ModStat::CurseExtraDamage; c.mode = RollMode::Normal; put(c, "#curse_damage");
                break;
            }
            default: break;
            }
            if (!any) continue;
            // the spell's duration ("up to 1 minute"): a no_condition holder whose expiry ends the caster's concentration
            ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                                effect_timed(s, def, a.id, t->id), lvl, false};
            x.no_condition = true;
            s.effects.push_back(x);
            affected.push_back(t); applied = true;
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        break;
    } else {   // timed modifier on each target (applies_to Self: the caster)
        ModifierSpec m = def.modifier;
        m.source = def.id; m.concentration = def.concentration;
        // 7.2zc: a marked row follows the spell's one target (cast_spell_impl checked it); a chosen ability is the cast's
        const CombatantId marked = m.mark_scope != 0 && !T.empty() ? T[0]->id : 0;
        if (m.chosen_ability && ctx.mark_ability >= 1 && ctx.mark_ability <= 6) { m.ability = Ability(ctx.mark_ability - 1); m.has_ability = true; }
        if (m.fall_guard_ft != 0 && !(m.has_ability && m.ability == m.fall_guard_ability)) m.fall_guard_ft = 0;   // Phase 2.3 Cat's Grace
        std::vector<Combatant*> to = T;
        if (m.applies_to == ModAppliesTo::Self) to = {&a};
        else if (m.applies_to == ModAppliesTo::AlliesWithin30 && s.hooks.area_targets) {
            SpellDef area; area.area = AreaShape::Sphere; area.area_size_ft = 30;
            to.clear();
            for (CombatantId id : s.hooks.area_targets(s, a, area)) {
                Combatant* c = find_mut(s, id);
                if (c && !c->dead && c->id != a.id && side_of(s, *c) == side_of(s, a)) to.push_back(c);
            }
        }
        bool applied = false;
        for (Combatant* t : to) {
            if (t->dead) continue;
            if (def.has_modifier_save) {   // 7.2ze Bane: a success resists (no modifier, not affected)
                const SaveSource src{def.magical, 0, 0};
                auto r = save_roll(s, *t, def.modifier_save, spell_save_dc(a, def), RollMode::Normal, ev, &src);
                emit(ev, EventKind::SavingThrowRolled, t->id, CombatantId(def.modifier_save), r.roll.natural, r.roll.total,
                     int32_t(r.success) | 8);
                if (r.success) continue;
            }
            if (apply_modifier(s, a.id, t->id, m, ev)) {
                affected.push_back(t); applied = true;
                for (auto& am : s.modifiers) if (am.spec.id == m.id && am.target == t->id && am.caster == a.id) {
                    am.slot_level = lvl;
                    am.mark = marked;   // 7.2zc
                    if (am.spec.repeat_save != 0 && am.spec.repeat_dc == 0) am.spec.repeat_dc = int16_t(spell_save_dc(a, def));   // Slow
                }
            }
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        // 7.2zi Expeditious Retreat: "When you cast this spell ... you can take the Dash action." The bonus action was
        // already spent to cast, so this Dash is part of the cast, not a second action. Same grant as ActionKind::Dash.
        // Later turns still Dash as a bonus action via the BonusDash marker. No rng. Unused movement stays legal.
        // The flag is not a modifier field (not 0x5F, not a new tag). Only the current actor's budget moves.
        if (def.dash_on_cast && applied && turn_body(s) == a.id) {
            s.budget.movement_ft = int16_t(s.budget.movement_ft + modified_speed(s, a));
            if (s.budget.dashes < 255) ++s.budget.dashes;
            emit(ev, EventKind::Dashed, a.id, 0, s.budget.movement_ft);
        }
        break;
    }
    case SpellEffectKind::HpPool: {   // Sleep / Color Spray: lowest current HP first while the pool covers them
        int pool = std::max(0, roll_dice(s.rng, scaled_dice(def, lvl, a.caster_level)));
        std::vector<Combatant*> order;
        for (Combatant* t : T) {
            if (t->dead || t->hp <= 0 || t->has(def.condition) || immune_to(s, *t, def.condition)) continue;
            if (def.excluded_types & bit(t->creature_type)) continue;
            order.push_back(t);
        }
        std::stable_sort(order.begin(), order.end(), [](const Combatant* x, const Combatant* y) {
            return x->hp != y->hp ? x->hp < y->hp : x->id < y->id; });
        for (Combatant* t : order) {
            if (t->hp > pool) break;   // the rest have at least as many hit points
            pool -= t->hp;
            add_condition(*t, def.condition);
            emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(def.condition));
            s.effects.push_back(ActiveSpellEffect{def.id, a.id, t->id, def.condition, Ability::Wis, 0, RepeatSave::None,
                                                  def.concentration,
                                                  effect_timed(s, def, a.id, t->id),
                                                  lvl, def.ends_on_damage});
            affected.push_back(t);
        }
        if (def.concentration && !affected.empty()) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::Dispel: {
        for (Combatant* t : T) {
            struct OnTarget { uint32_t spell; CombatantId caster; int level; };
            std::vector<OnTarget> list;
            auto note = [&](uint32_t sp, CombatantId caster, uint8_t slot) {
                for (const auto& o : list) if (o.spell == sp && o.caster == caster) return;
                const SpellDef* d = spell_def(s, sp);
                if (!d && slot == 0) return;   // not a spell (a feature's modifier): not dispellable
                if (d && d->invisible_passage) return;   // §53: no spell level. Not dispellable.
                list.push_back({sp, caster, slot ? int(slot) : int(d->level)});
            };
            for (const auto& e : s.effects) if (e.target == t->id) note(e.spell_id, e.caster, e.slot_level);
            for (const auto& m : s.modifiers) if (m.target == t->id && m.spec.source != 0) note(m.spec.source, m.caster, m.slot_level);
            bool ended = false;
            for (const auto& o : list) {
                bool ends = o.level <= int(lvl);
                if (!ends) {   // ability check with the spellcasting ability, DC base + the spell's level
                    D20Roll roll = roll_d20(s.rng, modifier(a.abilities, a.spellcasting_ability), RollMode::Normal);
                    ends = roll.total >= int(def.dispel_dc_base) + o.level;
                    emit(ev, EventKind::SpellCheckRolled, a.id, t->id, roll.natural, roll.total, int32_t(ends));
                }
                if (!ends) continue;
                ended = true;
                for (std::size_t i = 0; i < s.effects.size();) {
                    const auto& e = s.effects[i];
                    if (e.target == t->id && e.spell_id == o.spell && e.caster == o.caster) end_effect(s, i, ev); else ++i;
                }
                for (std::size_t i = 0; i < s.modifiers.size();) {
                    const auto& m = s.modifiers[i];
                    if (m.target == t->id && m.spec.source == o.spell && m.caster == o.caster) remove_modifier(s, i, 5, ev); else ++i;
                }
                // the spell has nothing left anywhere: the caster's concentration on it ends too
                Combatant* c = find_mut(s, o.caster);
                if (c && c->concentration_spell == o.spell) {
                    bool left = false;
                    for (const auto& e : s.effects) left = left || (e.spell_id == o.spell && e.caster == o.caster);
                    for (const auto& m : s.modifiers) left = left || (m.spec.source == o.spell && m.caster == o.caster);
                    left = left || zone_alive(s, o.caster, o.spell);   // R-G11: its zone is still up
                    if (!left) end_concentration(s, o.caster, ev);
                }
            }
            if (ended) affected.push_back(t);
        }
        break;
    }
    case SpellEffectKind::Revive: {
        for (Combatant* t : T) {
            if (!t->dead || t->died_round == 0 || int(s.round) - int(t->died_round) > int(def.revive_within_rounds)) continue;
            t->dead = false; t->hp = 1; t->death = DeathSaves{}; t->died_round = 0; t->death_triggers_done = false;
            if (t->has(Condition::Unconscious)) {
                remove_condition(*t, Condition::Unconscious);
                emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(Condition::Unconscious));
            }
            emit(ev, EventKind::Healed, a.id, t->id, 1, 1, 1);
            affected.push_back(t);
        }
        break;
    }
    case SpellEffectKind::EndCondition: {   // Lesser Restoration: one condition, the lowest Condition value present (the chosen one
        // when ActionRequest::condition_choice narrowed ends_conditions to it, see cast_spell)
        for (Combatant* t : T) {
            if (t->dead) continue;
            const uint32_t present = t->conditions & def.ends_conditions;
            if (present == 0) continue;
            Condition c = Condition::Blinded;
            for (int k = 0; k < 32; ++k) if (present & (uint32_t(1) << k)) { c = Condition(k); break; }
            bool via_effect = false;
            for (std::size_t i = 0; i < s.effects.size();) {
                if (s.effects[i].target == t->id && !s.effects[i].no_condition && s.effects[i].condition == c) { end_effect(s, i, ev); via_effect = true; }
                else ++i;
            }
            if (t->has(c)) {   // also when an effect still claims it, or it came from elsewhere
                remove_condition(*t, c);
                emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(c));
            } else if (!via_effect) continue;
            affected.push_back(t);
        }
        break;
    }
    case SpellEffectKind::DelayedDamage: case SpellEffectKind::SustainedDamage: {
        const bool sustained = def.kind == SpellEffectKind::SustainedDamage;
        const DiceExpr dice = scaled_dice(def, lvl, a.caster_level);
        for (Combatant* t : T) {
            if (t->dead) continue;
            if (sustained) {
                const int dmg = std::max(0, roll_dice(s.rng, dice));
                if (dmg > 0)   // Phase 3 Bestow Curse option 4
                    damage_creature(s, *t, curse_packet(s, a.id, *t, dmg, def.damage_type, def.magical ? uint8_t(kAttackMagical) : uint8_t(0)), false, ev);
                else
                    damage_creature(s, *t, zone_apply_damage(s, *t, int16_t(dmg), def.damage_type, def.magical ? uint8_t(kAttackMagical) : uint8_t(0)), false, ev);
            }
            ActiveSpellEffect e{def.id, a.id, t->id, Condition::Blinded, Ability::Wis, 0, RepeatSave::None, def.concentration,
                                effect_timed(s, def, a.id, t->id), lvl, false};
            e.no_condition = true; e.damage_when = sustained ? 2 : 1; e.damage = dice; e.damage_type = def.damage_type;
            e.magical = def.magical; e.cast_stamp = (uint32_t(s.round) << 16) | s.turn_index;
            if (sustained && def.held_object && s.hooks.loadout_of) {   // 7.2zh: the object named by equip_item
                if (const LoadoutView* v = s.hooks.loadout_of(s, t->id))
                    if (const auto pick = pick_heated_object(s, *v, ctx.heat_item)) {
                        e.heated_item = pick->instance; e.heated_def = pick->def; e.heated_worn = pick->worn;
                    }
            }
            s.effects.push_back(e);
            if (sustained && def.held_object && !t->dead) heat_metal_rider(s, a, *t, s.effects.back(), def, ev);
            affected.push_back(t);
        }
        if (def.concentration && !affected.empty()) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::Zone: {   // R-G11: a persistent zone / aura (primary effect only), then its Appear rows
        ActiveZone z;
        z.zone_id = s.next_zone_id++;
        z.spell_id = def.id; z.owner = a.id; z.slot_level = lvl; z.dc = int16_t(spell_save_dc(a, def));
        z.concentration = def.concentration;
        z.timed = make_timed(Expiry(def.expiry), def.duration_rounds, false);
        z.cast_stamp = turn_stamp(s);
        if (def.zone.anchor == ZoneAnchor::Point && ctx.has_zone_dest) {
            z.has_anchor_tile = true; z.anchor_x = ctx.zone_x; z.anchor_y = ctx.zone_y;
            if (def.zone.footprint_fixed) z.anchor_n = ctx.footprint_n;
        }
        if (zone_blast_line(def.zone)) { z.dir_x = int8_t(ctx.zone_dir_x); z.dir_y = int8_t(ctx.zone_dir_y); }
        // PR 2: the size after upcasting (Fog Cloud), or the ring's; a wall's end tile, side and form
        z.ring = ctx.zone_ring;
        if (z.ring) z.size_ft = def.zone.ring_size_ft;
        else z.size_ft = uint16_t(std::min(65535, int(def.zone.size_ft) + int(def.zone.upcast_size_ft) * std::max(0, int(lvl) - int(def.level))));
        if (ctx.has_zone_end) { z.has_end_tile = true; z.end_x = ctx.zone_x2; z.end_y = ctx.zone_y2; }
        z.side = ctx.zone_side;
        if (ctx.zone_excluded) {
            z.excluded = *ctx.zone_excluded;
            std::sort(z.excluded.begin(), z.excluded.end());
            z.excluded.erase(std::unique(z.excluded.begin(), z.excluded.end()), z.excluded.end());
        }
        const uint32_t id = z.zone_id;
        s.zones.push_back(std::move(z));
        if (def.concentration) a.concentration_spell = def.id;
        emit(ev, EventKind::ZoneCreated, a.id, def.zone.anchor == ZoneAnchor::Creature ? a.id : 0, int32_t(id), int32_t(def.id),
             int32_t(def.zone.flags));
        // §86: "After releasing the ink, the octopus can use the Dash action as a bonus action."
        // The grant is this turn's budget. The next turn replaces the budget, so it is gone.
        if (def.then_bonus_dash && turn_body(s) == a.id) s.budget.bonus_dash_grant = true;
        const bool appear = std::any_of(def.zone.triggers.begin(), def.zone.triggers.end(), [](const ZoneTriggerRow& r) {
            return r.on == ZoneTrigger::Appear; });
        if (appear || (def.zone.flags & kZoneSilence)) {   // creatures in it when it appears, in initiative order
            std::vector<CombatantId> ids;
            for (const auto& o : s.order) ids.push_back(o.id);
            for (CombatantId c : ids) {
                if (appear) zone_event(s, &ctx, id, c, ZoneTrigger::Appear, true, false, ev);
                silence_deafen(s, id, c, ev);   // PR 2: Silence deafens who is completely inside
            }
        }
        break;
    }
    case SpellEffectKind::Polymorph: {   // R-G12: unwilling (another team): Wisdom save; then the form (build_form)
        for (Combatant* t : T) {
            if (t->dead || t->hp <= 0 || t->shapechanger || t->form != FormKind::None || ctx.form_archetype == 0) continue;
            if (side_of(s, *t) != side_of(s, a)) {
                SaveSource src{def.magical, 0u, 0u};
                const SaveResult r = save_roll(s, *t, def.polymorph_save, spell_save_dc(a, def), RollMode::Normal, ev, &src);
                emit(ev, EventKind::SavingThrowRolled, t->id, CombatantId(def.polymorph_save), r.roll.natural, r.roll.total, int32_t(r.success));
                if (r.success) continue;
            }
            const auto f = s.hooks.build_form ? s.hooks.build_form(s, *t, FormKind::Polymorph, def.id, uint8_t(ctx.form_archetype - 1))
                                              : std::optional<FormStats>{};
            if (!f || !apply_form(*t, FormKind::Polymorph, *f)) continue;
            t->form_source = def.id; t->form_caster = a.id; t->form_archetype = ctx.form_archetype; t->form_end_round = 0;
            ++s.transforms;
            emit(ev, EventKind::Transformed, t->id, 0, int32_t(def.id), int32_t(ctx.form_archetype - 1), int32_t(FormKind::Polymorph));
            affected.push_back(t);
        }
        if (def.concentration && !affected.empty()) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::Summon: {   // R-G12 PR 2: built now, placed in the order by attempt after the step (Summoned there)
        if (!ctx.summon_archetypes || !s.hooks.build_summon) break;
        const std::vector<CombatantId> ids = next_summon_ids(s, ctx.summon_archetypes->size());
        ctx.assigned_summon_ids = ids;
        ctx.summon_spec = def.summon;
        for (std::size_t k = 0; k < ids.size(); ++k) {
            const uint8_t arch = (*ctx.summon_archetypes)[k];
            auto c = s.hooks.build_summon(s, a, def, lvl, arch);
            if (!c) continue;   // validated before anything was spent
            c->id = ids[k]; c->team = a.team;
            c->summoner = a.id; c->summon_source = def.id;
            c->summon_group = def.summon.initiative == SummonInitiative::Group ? ids[0] : ids[k];
            c->summon_control = uint8_t(def.summon.control); c->summon_vanishes = def.summon.vanishes_at_zero_hp;
            c->summon_concentration = def.concentration; c->commanded = 0; c->gone = false; c->dead = false;
            ctx.summons_pending.emplace_back(std::move(*c), arch);
        }
        if (def.concentration && !ctx.summons_pending.empty()) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::SummonWeapon: {   // R-G12 PR 3 (D3): the token, then (a creature target) its first attack
        const CombatantId id = next_summon_ids(s, 1)[0];
        ctx.assigned_summon_ids = {id};
        const uint32_t rounds = spell_rounds(def);
        ActiveSummonWeapon w{id, a.id, def.id, lvl, rounds ? uint32_t(s.round) + rounds : 0u};
        if (ctx.summon_tiles && !ctx.summon_tiles->empty()) {
            w.has_tile = true; w.tile_x = (*ctx.summon_tiles)[0].x; w.tile_y = (*ctx.summon_tiles)[0].y;
        }
        if (def.summon_weapon.held) {   // 7.2zh Flame Blade: in hand, no attack on the cast, concentration ends it
            w.held = true;
            w.concentration = def.concentration;
        }
        s.summon_weapons.push_back(w);
        s.next_summon_id = id + 1;
        ++s.summons;
        emit(ev, EventKind::Summoned, a.id, id, int32_t(def.id), 0, -1);
        if (def.summon_weapon.held) {
            if (def.concentration) a.concentration_spell = def.id;
        } else if (T.size() == 1 && T[0] != &a && !T[0]->dead && summon_weapon_attack(s, ctx, a, def, lvl, *T[0], ev))
            affected.push_back(T[0]);
        break;
    }
    case SpellEffectKind::ConditionImmunityFrom: {   // 7.2zd Protection from Evil and Good: lasts with the spell
        bool applied = false;
        for (Combatant* t : T) {
            if (t->dead) continue;
            ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                                effect_timed(s, def, a.id, t->id), lvl, false};
            x.no_condition = true;
            x.immune_conditions = def.immune_conditions; x.immune_from_types = def.immune_from_types;
            x.blocks_possession = def.blocks_possession;
            s.effects.push_back(x);
            affected.push_back(t);
            applied = true;
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::TempHp: {   // 7.2zg False Life / Heroism
        const TempHpSpec& th = def.temp_hp;
        const int above = std::max(0, int(lvl) - int(def.level));
        bool applied = false;
        // Phase 2.3 Enhance Ability (Bear's Endurance): only when the cast chose that ability
        const bool gated = th.only_if_chosen && ctx.mark_ability != uint8_t(int(th.chosen) + 1);
        for (Combatant* t : T) {
            if (t->dead || gated) continue;
            int amt = th.dice.count > 0 ? roll_dice(s.rng, th.dice) : int(th.dice.bonus);
            amt += int(th.per_slot_above) * above;
            if (th.ability) amt += modifier(a.abilities, a.spellcasting_ability);
            ModifierSpec m; m.id = def.id; m.source = def.id; m.stat = ModStat::TempHp; m.applies_to = ModAppliesTo::Target;
            m.bonus = int16_t(std::clamp(amt, 0, 32767)); m.per_turn = th.per_turn; m.concentration = def.concentration;
            m.lost_on_end = th.lost_on_end;   // Phase 2.3
            (void)apply_modifier(s, a.id, t->id, m, ev);
            if (th.immune_conditions != 0) {
                ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                                    effect_timed(s, def, a.id, t->id), lvl, false};
                x.no_condition = true;
                x.immune_conditions = th.immune_conditions; x.immune_from_types = kImmuneFromAnySource;
                s.effects.push_back(x);
            }
            affected.push_back(t); applied = true;
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::MaxHpBonus: {   // 7.2zd Aid: maximum and current hit points up; the same spell keeps the higher bonus
        const int above = std::max(0, int(lvl) - int(def.level));
        const int bonus = std::clamp(int(def.hp_bonus_flat) + int(def.hp_bonus_per_slot) * above, 0, 32767);
        bool applied = false;
        for (Combatant* t : T) {
            if (t->dead || bonus <= 0) continue;
            bool keep_old = false;
            for (std::size_t i = 0; i < s.effects.size(); ++i) {
                const ActiveSpellEffect& o = s.effects[i];
                if (o.target != t->id || o.spell_id != def.id || o.max_hp_bonus <= 0) continue;
                if (int(o.max_hp_bonus) >= bonus) keep_old = true;
                else end_effect(s, i, ev);
                break;
            }
            if (keep_old) continue;
            const bool was_unconscious = t->has(Condition::Unconscious);
            const int16_t before = t->hp;
            t->hp_max = int16_t(std::min(32767, int(t->hp_max) + bonus));
            t->hp = int16_t(std::min(int(t->hp_max), std::max(0, int(t->hp)) + bonus));
            const HealingApplied h{int16_t(t->hp - std::max<int16_t>(before, 0)), t->hp, before <= 0 && t->hp > 0};
            commit_healing(*t, h);
            emit(ev, EventKind::Healed, a.id, t->id, h.healed, h.hp_after, h.from_zero);
            if (h.from_zero && was_unconscious) emit(ev, EventKind::ConditionRemoved, t->id, 0, int32_t(Condition::Unconscious));
            ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                                effect_timed(s, def, a.id, t->id), lvl, false};
            x.no_condition = true; x.max_hp_bonus = int16_t(bonus);
            s.effects.push_back(x);
            affected.push_back(t);
            applied = true;
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::WeaponImbue: case SpellEffectKind::Duplicates: {   // 7.2zf: on the caster; a new cast replaces the old
        for (std::size_t i = s.effects.size(); i-- > 0;)
            if (s.effects[i].target == a.id && s.effects[i].spell_id == def.id) end_effect(s, i, ev);
        ActiveSpellEffect x{def.id, a.id, a.id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                            effect_timed(s, def, a.id, a.id), lvl, false};
        x.no_condition = true;
        if (def.kind == SpellEffectKind::WeaponImbue) {
            const int wi = imbue_attack_index(a, def.imbue);
            if (wi < 0) break;
            x.imbue_attack = uint8_t(wi + 1); x.imbue_bonus = int8_t(imbue_bonus(def.imbue, lvl));
        } else {
            x.duplicates = def.duplicates.count;
        }
        s.effects.push_back(x);
        affected.push_back(&a);
        if (def.concentration) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::Stabilize: {   // 7.2zi Spare the Dying: one dying creature; undead and constructs are excluded and unchanged
        for (Combatant* t : T) {
            if (t->dead || !is_dying(*t)) continue;
            if (def.excluded_types & bit(t->creature_type)) continue;
            stabilize(*t, ev);
            affected.push_back(t);
        }
        break;
    }
    case SpellEffectKind::WeaponSmite: {   // 7.2zh Branding Smite: the charge waits on the caster for a weapon-attack hit
        if (T.size() != 1 || T[0] != &a) break;
        ActiveSpellEffect x{def.id, a.id, a.id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                            effect_timed(s, def, a.id, a.id), lvl, false};
        x.no_condition = true;
        x.damage = scaled_dice(def, lvl, a.caster_level);
        x.damage_type = def.damage_type;
        x.magical = def.magical;
        x.smite_pending = true;
        x.smite_reveal = def.weapon_smite.reveal_invisible;
        x.smite_dim_ft = def.weapon_smite.dim_ft;
        s.effects.push_back(x);
        affected.push_back(&a);
        if (def.concentration) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::GrantFly: {   // 7.2zj Fly: willing is the caster's team, including the caster
        bool applied = false;
        for (Combatant* t : T) {
            if (t->dead || (side_of(s, *t) != side_of(s, a) && t->id != a.id)) continue;
            if (def.fly_ft == 0 || !grant_fly(s, t->id, def.fly_ft, def.id)) continue;
            ActiveSpellEffect x{def.id, a.id, t->id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None,
                                def.concentration, effect_timed(s, def, a.id, t->id), lvl, false};
            x.no_condition = true;
            x.granted_fly = def.fly_ft;
            s.effects.push_back(x);
            affected.push_back(t);
            applied = true;
        }
        if (def.concentration && applied) a.concentration_spell = def.id;
        break;
    }
    case SpellEffectKind::Restore: {   // 7.2zj Greater Restoration: cast_spell narrowed restore_options to the chosen one
        if (def.restore_options.size() != 1) break;
        const RestoreOption opt = def.restore_options.front();
        for (Combatant* t : T) {
            if (t->dead || !restore_option_applies(s, *t, opt)) continue;
            apply_one_restore(s, *t, opt, ev);
            affected.push_back(t);
        }
        break;
    }
    case SpellEffectKind::Descriptive: break;   // text-only: no roll, no state, no event
    case SpellEffectKind::AcBonus: case SpellEffectKind::Counter: break;   // reactions only
    }
    return affected;
}

// Applies a resolved (not countered) spell: the first effect, then each extra effect in order. A rider
// (affected_only) resolves over the targets the previous effect affected; others over every target.
// Returns every creature any effect affected (7.2zd harmful_cast), in order, with repeats.
std::vector<Combatant*> resolve_spell(EncounterState& s, Ctx& ctx, Combatant& a, const SpellDef& def, uint8_t lvl,
                                      const std::vector<Combatant*>& T_in, bool within_5ft, std::vector<Event>& ev) {
    if (def.kind == SpellEffectKind::Descriptive) return {};   // text-only: nothing to resolve
    // 7.2t: an area skips every creature with total cover from its point of origin (all effects of the spell)
    std::vector<Combatant*> T;
    for (Combatant* t : T_in)
        if (def.area == AreaShape::None ||
            cover_of(s, a.id, t->id, true, def.id, ctx.has_area_origin, ctx.area_x, ctx.area_y) != Cover::Total) T.push_back(t);
    if (T.size() == 1) end_recast_bonds(s, def, T[0]->id, ev);   // 7.2zi Warding Bond: cast again on either connected creature
    std::vector<Combatant*> affected = resolve_effect(s, ctx, a, def, lvl, T, within_5ft, ev);
    std::vector<Combatant*> all = affected;
    for (const SpellEffect& e : def.extra_effects) {
        const std::vector<Combatant*>& targets = e.affected_only ? affected : T;
        if (targets.empty()) { affected.clear(); continue; }
        const SpellDef view = effect_view(def, e);
        affected = resolve_effect(s, ctx, a, view, lvl, std::vector<Combatant*>(targets), within_5ft, ev);
        all.insert(all.end(), affected.begin(), affected.end());
    }
    return all;
}

// CastSpell for a SpellBook spell: validates, spends the action and slot, runs the SpellCast
// window, then resolves the effect.
// 7.2zd Sanctuary: the ward on `t` that `actor` must save against (0 = none): t is warded and the actor is someone else.
std::size_t ward_index(const EncounterState& s, const Combatant& t, CombatantId actor) {
    if (actor == t.id || !t.has(Condition::Warded)) return 0;
    for (std::size_t i = 0; i < s.effects.size(); ++i) {
        const ActiveSpellEffect& e = s.effects[i];
        if (e.target == t.id && !e.no_condition && e.condition == Condition::Warded && e.dc > 0) return i + 1;
    }
    return 0;
}
// The ward save: SavingThrowRolled with c bit 2 set (4 | success). True = the actor may go on against the warded creature.
bool ward_save(EncounterState& s, Combatant& a, std::size_t ward, std::vector<Event>& ev) {
    const Ability ab = s.effects[ward - 1].save_ability;
    const int dc = s.effects[ward - 1].dc;
    const SaveSource src{true, 0, 0};
    auto r = save_roll(s, a, ab, dc, RollMode::Normal, ev, &src);
    emit(ev, EventKind::SavingThrowRolled, a.id, CombatantId(ab), r.roll.natural, r.roll.total, int32_t(r.success) | 4);
    return r.success;
}

// Shared by cast_spell_impl and legal_actions, before a target is considered. Empty when the cast may proceed:
// the spell is known or an innate use remains (at its own level), a slot is available, usage rows allow it, and
// components can be provided (Silence, the component hook, free hands / focus). Concentration is not a refusal:
// a concentration spell replaces the one already held.
std::string_view spell_cast_resource_refusal(const EncounterState& s, const Combatant& a, const SpellDef& def,
                                             bool innate, uint8_t level) {
    if (def.kind == SpellEffectKind::Descriptive) return "descriptive spells cannot be cast";
    const InnateSpell* inn = nullptr;
    if (innate) {
        for (const auto& is : a.innate) if (is.spell_id == def.id) inn = &is;   // last match, as cast_spell_impl
        if (!inn) return "not an innate spell";
        if (!inn->available()) return "innate spell has no uses left";
        if (level != def.level) return "innate spells cannot be upcast";
    } else if (!knows_spell(a, def.id)) return "spell not known";
    if (def.casting_time == CastingTime::Reaction) return "reaction spells are cast from reaction windows";
    if (def.casting_time == CastingTime::Minute || def.casting_time == CastingTime::Hour)
        return "casting time too long for an encounter";
    if (is_incapacitated(a)) return "incapacitated";
    // SRD p.62: non-proficient armor stops spells. A non-spell action is not a spell.
    if (def.is_spell && nonproficient_armor(a)) return "can't cast spells in armor you aren't proficient with";
    // SRD 5.1 Possession: the ghost uses the body's statistics and does not gain its knowledge.
    // A spell is knowledge. A non-spell save action is a statistic and is not refused here.
    if (a.possessed_by != 0 && def.is_spell) return "possessed: the body's spells are not available";
    if (a.possessed_by != 0 && possession_feature_blocked(a, def.id))
        return "possessed: class features are not available";
    if (def.level == 0 && level != 0) return "cantrips use no slot";
    if (def.level > 0 && (level < def.level || level > 9)) return "bad slot level";
    if (!inn && !has_slot(a, level)) return "no spell slot of that level";
    if (def.usage_kind == 1) {
        const ActionUse* au = nullptr;
        const uint32_t key = usage_key_of(def);
        for (const auto& u : s.action_uses) if (u.actor == a.id && u.spell_id == key) au = &u;
        if (au && au->expended) return "action has not recharged";
    } else if (def.usage_kind == 2) {
        const FeatureUses* fu = nullptr;
        for (const auto& f : s.features) if (f.actor == a.id && f.feature_id == def.id) fu = &f;
        if (fu && fu->max > 0 && fu->used >= fu->max) return "no uses left";
    } else if (def.usage_kind == 3) {
        const uint16_t pcost = def.pool_cost ? def.pool_cost : 1;
        if (find_pool(s, a.id, def.pool_id) && !can_spend(s, a.id, def.pool_id, pcost)) return "not enough resource";
    }
    const bool listed = !inn || inn->as_listed;
    if (listed && (def.components & kComponentV) && !s.zones.empty() && in_silence(s, a.id))
        return "silence: no verbal component inside a Silence zone";
    if (listed && s.hooks.can_provide_components && !s.hooks.can_provide_components(s, a, def))
        return "components unavailable";
    if (listed && s.hooks.loadout_of) {
        const std::string_view why = components_refusal(s, a.id, def);
        if (!why.empty()) return why;
    }
    return {};
}

VisibleFigure* find_figure(EncounterState& s, CombatantId bearer) {
    for (auto& f : s.figures) if (f.bearer == bearer) return &f;
    return nullptr;
}
const VisibleFigure* find_figure(const EncounterState& s, CombatantId bearer) {
    for (const auto& f : s.figures) if (f.bearer == bearer) return &f;
    return nullptr;
}
void snapshot_covered(const EncounterState& s, CombatantId id, VisibleFigure& fig) {
    if (!s.hooks.loadout_of) return;
    const LoadoutView* v = s.hooks.loadout_of(s, id);
    if (!v) return;
    fig.armor_def = v->armor_def;
    auto add = [&](const HeldItem& h) {
        if (h.instance == 0) return;
        if (std::find(fig.covered_items.begin(), fig.covered_items.end(), h.instance) == fig.covered_items.end())
            fig.covered_items.push_back(h.instance);
    };
    add(v->main);
    add(v->off);
    for (const HeldItem& h : v->carried) add(h);
    std::sort(fig.covered_items.begin(), fig.covered_items.end());
}
bool already_discerned(const EncounterState& s, CombatantId observer, CombatantId subject) {
    for (const auto& d : s.figure_discerned)
        if (d.observer == observer && d.subject == subject) return true;
    return false;
}

StepResult cast_spell_impl(EncounterState& s, Ctx& ctx, Combatant& a, TurnBudget b, const SpellDef& def,
                           const ActionRequest& req, int meta_cost) {
    if (def.illusory_appearance) {   // visible figure. Not a spell, not a form.
        if (req.sustain || req.innate) return fail("illusory appearance: an action");
        if ((req.target != 0 && req.target != a.id) || !req.targets.empty()) return fail("illusory appearance: no target");
        if (req.as_bonus_action) {   // printed: a bonus action ends it
            if (!find_figure(s, a.id)) return fail("illusory appearance: no illusion");   // bonus action not spent
            if (!b.bonus_action) return fail("no bonus action available");
            b.bonus_action = false;
            s.budget = b;
            std::erase_if(s.figures, [&](const VisibleFigure& f) { return f.bearer == a.id; });
            StepResult out{true, {}, {}};
            emit(out.events, EventKind::ActionUsed, a.id, a.id, int32_t(def.id), 1, def.usage_kind);
            return out;
        }
        // PRODUCT CHOICE: a second start while a figure is up is refused and does not spend the action.
        if (find_figure(s, a.id)) return fail("illusory appearance: already disguised");
        if (const std::string_view why = spell_cast_resource_refusal(s, a, def, false, req.spell_level); !why.empty())
            return fail(why);
        if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
        s.budget = b;
        VisibleFigure fig;
        fig.instance = s.next_figure_instance++;
        fig.bearer = a.id;
        fig.spell_id = def.id;
        fig.shape = FigureShape::Humanoid;
        fig.size = a.size;
        fig.dc = def.fixed_dc;
        snapshot_covered(s, a.id, fig);
        s.figures.push_back(std::move(fig));
        StepResult out{true, {}, {}};
        emit(out.events, EventKind::ActionUsed, a.id, a.id, int32_t(def.id), 0, def.usage_kind);
        return out;
    }
    if (def.invisible_passage) {   // §53: an action. Invisible until attack, cast, or concentration ends. Not a spell.
        if (req.as_bonus_action || req.sustain || req.innate) return fail("invisible passage: an action");
        if ((req.target != 0 && req.target != a.id) || !req.targets.empty()) return fail("invisible passage: no target");
        if (const std::string_view why = spell_cast_resource_refusal(s, a, def, req.innate, req.spell_level); !why.empty())
            return fail(why);
        if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
        s.budget = b;
        StepResult out{true, {}, {}};
        if (!immune_to(s, a, Condition::Invisible)) {
            if (a.concentration_spell != 0) end_concentration(s, a.id, out.events);   // one concentration channel
            if (!a.has(Condition::Invisible)) {
                add_condition(a, Condition::Invisible);
                emit(out.events, EventKind::ConditionAdded, a.id, 0, int32_t(Condition::Invisible));
            }
            s.effects.push_back(ActiveSpellEffect{def.id, a.id, a.id, Condition::Invisible, Ability::Wis, 0, RepeatSave::None,
                                                  true, Timed{}, 0, false});
            s.effects.back().ends_on = uint8_t(kEndsOnAttack | kEndsOnCast);
            a.concentration_spell = def.id;
        }
        emit(out.events, EventKind::ActionUsed, a.id, a.id, int32_t(def.id), 0, def.usage_kind);
        check_end(s, out.events);
        return out;
    }
    if (def.ethereal_toggle) {   // B19: an action, no target, no roll. Material ↔ Border Ethereal.
        if (req.as_bonus_action || req.sustain) return fail("etherealness: an action");
        if ((req.target != 0 && req.target != a.id) || !req.targets.empty()) return fail("etherealness: no target");
        if (const std::string_view why = spell_cast_resource_refusal(s, a, def, req.innate, req.spell_level); !why.empty())
            return fail(why);
        if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
        s.budget = b;
        a.plane = a.plane == Plane::Material ? Plane::BorderEthereal : Plane::Material;
        StepResult out{true, {}, {}};
        emit(out.events, EventKind::ActionUsed, a.id, a.id, int32_t(def.id), 0, def.usage_kind);
        return out;
    }
    if (def.healing_touch) {   // §56: touch another creature. Heal, then the stored-disease cure, then Poisoned.
        if (req.as_bonus_action || req.sustain || req.innate || req.spell_level != 0) return fail("healing touch: an action");
        std::vector<CombatantId> ids = req.targets;
        if (ids.empty() && req.target != 0) ids.push_back(req.target);
        if (ids.size() != 1) return fail("healing touch: one other creature");
        if (ids[0] == a.id) return fail("healing touch: another creature");
        Combatant* t = find_mut(s, ids[0]);
        if (!t || t->dead) return fail("bad target");
        if (!req.target_within_5ft) return fail("healing touch: touch range");
        if (cover_of(s, a.id, t->id, false, def.id) == Cover::Total) return fail("target has total cover");
        if (!plane_affect_refusal(a, *t).empty()) return fail(plane_affect_refusal(a, *t));
        if (const std::string_view why = spell_cast_resource_refusal(s, a, def, false, 0); !why.empty()) return fail(why);
        if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
        s.budget = b;
        FeatureUses* fu = nullptr;
        if (def.usage_kind == 2)
            for (auto& f : s.features)
                if (f.actor == a.id && f.feature_id == def.id) fu = &f;
        if (fu && fu->max > 0) ++fu->used;
        StepResult out{true, {}, {}};
        const bool maxed = !s.modifiers.empty() && std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) {
            return m.target == t->id && m.spec.heal_maximum != 0; });
        const int amt = std::max(0, maxed ? dice_max(def.dice) : roll_dice(s.rng, def.dice));
        const bool was_unconscious = t->has(Condition::Unconscious);
        const auto h = heal_hp(s, *t, int16_t(amt));
        commit_healing(*t, h);
        emit(out.events, EventKind::Healed, a.id, t->id, h.healed, h.hp_after, h.from_zero);
        if (h.from_zero && was_unconscious)
            emit(out.events, EventKind::ConditionRemoved, t->id, 0, int32_t(Condition::Unconscious));
        for (std::size_t i = 0; i < s.diseases.size();)
            if (s.diseases[i].target == t->id) cure_disease_at(s, i, out.events);
            else ++i;
        std::vector<std::pair<uint32_t, CombatantId>> ended;
        for (std::size_t i = 0; i < s.effects.size();) {
            const ActiveSpellEffect& e = s.effects[i];
            const bool applies = e.target == t->id && ((!e.no_condition && e.condition == Condition::Poisoned) ||
                                                       (e.has_also && e.also == Condition::Poisoned));
            if (!applies) { ++i; continue; }
            ended.push_back({e.spell_id, e.caster});
            end_effect(s, i, out.events);
        }
        for (const auto& k : ended) end_concentration_if_empty(s, k.second, k.first, out.events);
        if (t->has(Condition::Poisoned)) {
            remove_condition(*t, Condition::Poisoned);
            emit(out.events, EventKind::ConditionRemoved, t->id, 0, int32_t(Condition::Poisoned));
        }
        emit(out.events, EventKind::ActionUsed, a.id, t->id, int32_t(def.id), 0, def.usage_kind);
        check_end(s, out.events);
        return out;
    }
    if (def.kind == SpellEffectKind::Descriptive) return fail("descriptive spells cannot be cast");
    if (req.zone_move != 0) {   // R-G11: move the actor's zone (Moonbeam); no slot, no SpellCast window
        if (req.sustain) return fail("zone_move: not with sustain");
        const ActiveZone* z = find_zone(s, req.zone_move);
        if (!z || z->owner != a.id || z->spell_id != def.id) return fail("zone_move: not a zone of this spell of yours");
        const bool redirect = zone_blast_line(def.zone) && def.zone.redirect_cost == 2;
        if (!redirect && (def.zone.move_cost == 0 || def.zone.anchor != ZoneAnchor::Point)) return fail("zone_move: this zone cannot be moved");
        if (!redirect && z->cast_stamp == turn_stamp(s)) return fail("zone_move: not on the turn it was cast");
        if (is_incapacitated(a)) return fail("incapacitated");
        if (!redirect && (req.zone_move_ft % 5 != 0 || req.zone_move_ft > def.zone.move_ft)) return fail("zone_move: beyond the zone's move distance");
        if (redirect && (req.zone_dir_x == 0 && req.zone_dir_y == 0)) return fail("zone: a blast line needs a direction");
        if (!req.zone_excluded.empty()) return fail("zone_move: zone_excluded is chosen at the cast");
        if (req.has_zone_end || req.zone_side != 0 || req.zone_ring) return fail("zone_move: wall choices are made at the cast");
        if (req.metamagic != 0 || !req.spared.empty() || req.innate) return fail("zone_move: not a cast");
        if (redirect || def.zone.move_cost == 2) {
            if (!b.bonus_action) return fail("no bonus action available");
            b.bonus_action = false;
        } else if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
        s.budget = b;
        ActiveZone* zm = find_zone_mut(s, req.zone_move);
        if (redirect) { zm->dir_x = int8_t(req.zone_dir_x); zm->dir_y = int8_t(req.zone_dir_y); }
        else if (req.has_zone_dest) { zm->has_anchor_tile = true; zm->anchor_x = req.zone_x; zm->anchor_y = req.zone_y; }
        StepResult out{true, {}, {}};
        emit(out.events, EventKind::ZoneMoved, a.id, 0, int32_t(req.zone_move), int32_t(req.zone_move_ft));
        zone_changes(s, &ctx, req.zone_changes, out.events);   // only the final position counts (Q10)
        check_end(s, out.events);
        return out;
    }
    if (req.zone_move_ft != 0) return fail("zone_move_ft: zone_move only");
    if (req.move_mark) {   // 7.2zc: move the mark of the actor's concentration spell; a bonus action, no slot, no SpellCast window
        if (req.sustain || req.innate || req.metamagic != 0 || !req.spared.empty() || !req.targets.empty() || req.mark_ability != 0)
            return fail("move_mark: not a cast");
        if (def.move_mark == 0) return fail("move_mark: the spell's mark cannot be moved");
        if (a.concentration_spell != def.id) return fail("move_mark: not concentrating on that spell");
        CombatantId old_mark = 0;
        for (const auto& m : s.modifiers)
            if (m.caster == a.id && m.spec.source == def.id && m.spec.mark_scope != 0 && m.mark != 0) { old_mark = m.mark; break; }
        if (old_mark == 0) return fail("move_mark: no mark of that spell");
        const Combatant* om = find(s, old_mark);
        if (om && !om->dead && om->hp > 0) return fail("move_mark: the marked creature has not dropped to 0 hit points");
        for (const auto& m : s.modifiers)   // SRD: "on a subsequent turn"
            if (m.caster == a.id && m.spec.source == def.id && m.mark == old_mark && m.mark_dropped && m.mark_dropped_stamp == turn_stamp(s))
                return fail("move_mark: the mark dropped this turn");
        Combatant* t = find_mut(s, req.target);
        if (!t || t->dead || t == &a || t->id == old_mark) return fail("bad target");
        if (is_incapacitated(a)) return fail("incapacitated");
        if (!b.bonus_action) return fail("no bonus action available");
        b.bonus_action = false;
        s.budget = b;
        StepResult out{true, {}, {}};
        for (auto& m : s.modifiers) {   // the same rows, retargeted: ModifierExpired reason 10 (moved), then ModifierApplied
            if (m.caster != a.id || m.spec.source != def.id || m.spec.mark_scope == 0 || m.mark != old_mark) continue;
            emit(out.events, EventKind::ModifierExpired, m.caster, m.target, int32_t(m.spec.id), 10);
            if (m.target == old_mark) m.target = t->id;   // a row on the marked creature (the chosen-ability check) follows the mark
            m.mark = t->id;
            emit(out.events, EventKind::ModifierApplied, m.caster, m.target, int32_t(m.spec.id), int32_t(m.spec.stat), modifier_magnitude(m.spec));
        }
        check_end(s, out.events);
        return out;
    }
    uint8_t repeat_lvl = 0;   // Phase 2.3 repeat (Vampiric Touch): the spell's attack again, as an action, while concentrating
    const bool repeat = req.sustain && def.repeat_action;
    if (repeat) {
        if (req.innate || req.metamagic != 0 || !req.spared.empty()) return fail("repeat: not a cast");
        for (const auto& x : s.effects)
            if (x.spell_id == def.id && x.caster == a.id && x.target == a.id && x.no_condition && x.damage_when == 0) repeat_lvl = x.slot_level;
        if (a.concentration_spell != def.id || repeat_lvl == 0) return fail("repeat: not concentrating on that spell");
        if (req.spell_level != 0 && req.spell_level != repeat_lvl) return fail("repeat: the slot level is the cast's");
    }
    if (req.sustain && !repeat) {   // R-G15: Heat Metal's repeat damage with a bonus action, no slot, no SpellCast window
        Combatant* t = find_mut(s, req.target);
        if (!t || t->dead) return fail("bad target");
        const uint32_t now = (uint32_t(s.round) << 16) | s.turn_index;
        const ActiveSpellEffect* e = nullptr;
        for (const auto& x : s.effects)
            if (x.spell_id == def.id && x.caster == a.id && x.target == t->id && x.damage_when == 2) e = &x;
        if (!e) return fail("no sustained effect of that spell on the target");
        if (e->cast_stamp == now) return fail("cannot sustain on the turn it was cast");
        if (!b.bonus_action) return fail("no bonus action available");
        b.bonus_action = false;
        s.budget = b;
        StepResult out{true, {}, {}};
        const ActiveSpellEffect copy = *e;
        const int dmg = std::max(0, roll_dice(s.rng, copy.damage));
        if (dmg > 0)   // Phase 3 Bestow Curse option 4
            damage_creature(s, *t, curse_packet(s, a.id, *t, dmg, copy.damage_type, copy.magical ? uint8_t(kAttackMagical) : uint8_t(0)), false, out.events, nullptr, &ctx);
        else
            damage_creature(s, *t, zone_apply_damage(s, *t, int16_t(dmg), copy.damage_type, copy.magical ? uint8_t(kAttackMagical) : uint8_t(0)), false, out.events, nullptr, &ctx);
        if (def.held_object && !t->dead)   // 7.2zh: the same object, the same save
            for (auto& x : s.effects)
                if (x.spell_id == copy.spell_id && x.caster == a.id && x.target == t->id && x.damage_when == 2) {
                    heat_metal_rider(s, a, *t, x, def, out.events);
                    break;
                }
        emit(out.events, EventKind::SpellResolved, a.id, t->id, int32_t(def.id), copy.slot_level);
        check_end(s, out.events);
        return out;
    }
    const uint8_t lvl = repeat ? repeat_lvl : req.spell_level;
    if (!repeat)   // Phase 2.3: a repeat is not a cast (no slot, no components)
        if (const std::string_view why = spell_cast_resource_refusal(s, a, def, req.innate, lvl); !why.empty()) return fail(why);
    InnateSpell* inn = nullptr;
    if (req.innate)
        for (auto& is : a.innate) if (is.spell_id == def.id) inn = &is;
    // Usage rows (registered only; no row = unlimited). spell_cast_resource_refusal already accepted them.
    ActionUse* au = nullptr; FeatureUses* fu = nullptr;
    const uint16_t pcost = def.pool_cost ? def.pool_cost : 1;
    if (def.usage_kind == 1) {
        const uint32_t key = usage_key_of(def);
        for (auto& u : s.action_uses) if (u.actor == a.id && u.spell_id == key) au = &u;
    } else if (def.usage_kind == 2) {
        for (auto& f : s.features) if (f.actor == a.id && f.feature_id == def.id) fu = &f;
    }
    std::vector<CombatantId> ids = req.targets;
    if (ids.empty() && req.target != 0) ids.push_back(req.target);
    if (ids.empty() && (def.kind == SpellEffectKind::Teleport || def.kind == SpellEffectKind::Zone)) ids.push_back(a.id);   // R-G9 / R-G11: self
    const bool whirl_empty = ids.empty() && is_space_save(def);   // B10 / B11: no creature in the space. The action still happens.
    if (ids.empty() && !whirl_empty) return fail("target required");
    std::vector<Combatant*> T;
    for (CombatantId id : ids) {
        Combatant* t = find_mut(s, id);
        if (!t || (t->dead && def.kind != SpellEffectKind::Revive)) return fail("bad target");
        // B19: an area skips the other plane (no roll, the cast still happens). A named target is refused
        // before the action is spent. Not a miss. Same plane, including ethereal with ethereal, is unaffected.
        if (t != &a && !plane_affect_refusal(a, *t).empty()) {
            if (def.area != AreaShape::None) continue;
            return fail(plane_affect_refusal(a, *t));
        }
        // B17: an area save skips an excluded type (the cast still happens). A single-target save that names one is refused.
        if (!def.is_spell && def.kind == SpellEffectKind::Save && (def.excluded_types & bit(t->creature_type)) != 0) {
            if (def.area != AreaShape::None || def.within_ft > 0) continue;   // C-D D1a: within_ft skips like an area
            return fail("invalid creature type for this spell");
        }
        if (def.kind == SpellEffectKind::Revive) {
            if (!t->dead) return fail("target is not dead");
            if (t->died_round == 0 || int(s.round) - int(t->died_round) > int(def.revive_within_rounds)) return fail("dead too long");
        }
        if (!valid_target_type(def, *t)) return fail("invalid creature type for this spell");
        if (s.hooks.spell_target_ok && !s.hooks.spell_target_ok(s, a, def, *t)) return fail("invalid spell target");
        // 7.2t: a creature with total cover can't be targeted directly (an area skips it at resolution instead)
        if (req.has_area_origin && def.area == AreaShape::None) return fail("area_origin: area spells only");
        if (def.charm_command) {
            if (req.command_word > uint8_t(CommandWord::Suicidal)) return fail("command_word: 0..6 for a Charm");
        } else if (def.control == ControlKind::Command ? (req.command_word < 1 || req.command_word > 5) : req.command_word != 0)
            return fail("command_word: 1..5 for a Command spell only");
        if (def.area == AreaShape::None && def.within_ft == 0 && t != &a) {   // C-D D1a: resolution decides total cover
            const bool sw = def.kind == SpellEffectKind::SummonWeapon && !req.summon_tiles.empty();   // from the spawn tile
            if (cover_of(s, a.id, t->id, false, def.id, sw, sw ? req.summon_tiles[0].x : 0, sw ? req.summon_tiles[0].y : 0) == Cover::Total)
                return fail("target has total cover");
        }
        T.push_back(t);
    }
    auto distinct = [&] {
        for (std::size_t i = 0; i < T.size(); ++i)
            for (std::size_t j = i + 1; j < T.size(); ++j) if (T[i] == T[j]) return false;
        return true;
    };
    switch (def.kind) {
    case SpellEffectKind::SpellAttack: {
        const int beams = scaled_beams(def, lvl, a.caster_level);
        if (T.size() != 1 && int(T.size()) != beams) return fail("one target, or one per beam");
        for (Combatant* t : T) if (t == &a) return fail("bad target");
        break;
    }
    case SpellEffectKind::Save: case SpellEffectKind::Heal: case SpellEffectKind::ApplyCondition: case SpellEffectKind::ApplyModifier:
    case SpellEffectKind::HpPool: case SpellEffectKind::Dispel: case SpellEffectKind::Revive:
    case SpellEffectKind::EndCondition: case SpellEffectKind::DelayedDamage: case SpellEffectKind::SustainedDamage:
    case SpellEffectKind::ForcedMove: case SpellEffectKind::ConditionImmunityFrom: case SpellEffectKind::MaxHpBonus:
    case SpellEffectKind::TempHp:   // 7.2zg
        if ((def.area == AreaShape::None && def.within_ft == 0 && int(T.size()) > scaled_targets(def, lvl)) || !distinct())
            return fail("too many targets");
        if (def.kind == SpellEffectKind::SustainedDamage && def.held_object) {   // 7.2zh Heat Metal
            if (T.size() != 1) return fail("heat_metal: no metal object");
            const LoadoutView* hv = s.hooks.loadout_of ? s.hooks.loadout_of(s, T[0]->id) : nullptr;
            if (!hv) return fail("heat_metal: equipment required");
            if (!heat_metal_eligible(s, *hv, req.equip_item)) return fail("heat_metal: no metal object");
        }
        break;
    case SpellEffectKind::AutoHit: {
        const int darts = scaled_darts(def, lvl);
        if (def.distribution == DartDistribution::Single && T.size() != 1) return fail("all darts at one creature");
        if (def.distribution == DartDistribution::Distinct && (int(T.size()) != darts || !distinct()))
            return fail("one different creature per dart");
        if (T.size() != 1 && int(T.size()) != darts) return fail("one target, or one per dart");
        break;
    }
    case SpellEffectKind::AcBonus: case SpellEffectKind::Counter:
        return fail("reaction spells are cast from reaction windows");
    case SpellEffectKind::WeaponImbue: {   // 7.2zf Shillelagh, Magic Weapon: the caster's own weapon
        if (T.size() != 1 || T[0] != &a) return fail("weapon_imbue: self only");
        const int wi = imbue_attack_index(a, def.imbue);
        if (wi < 0) return fail("weapon_imbue: no weapon to imbue");
        if (def.imbue.requires_nonmagical && (a.attacks[std::size_t(wi)].qualifiers & kAttackMagical) != 0)
            return fail("magic_weapon: the weapon is already magical");
        break;
    }
    case SpellEffectKind::Duplicates:   // 7.2zf Mirror Image
        if (T.size() != 1 || T[0] != &a) return fail("duplicates: self only");
        break;
    case SpellEffectKind::Teleport:   // R-G9: self only (Dimension Door companions are deferred)
        if (T.size() != 1 || T[0] != &a) return fail("teleport: self only");
        break;
    case SpellEffectKind::Polymorph: {   // R-G12 (D13): no effect on a shapechanger or a creature with 0 hit points: refused
        if (T.size() != 1) return fail("polymorph: one target");
        const Combatant& t = *T[0];
        if (t.shapechanger) return fail("polymorph: target is a shapechanger");
        if (t.hp <= 0) return fail("polymorph: target has 0 hit points");
        if (t.form != FormKind::None) return fail("polymorph: target already transformed");
        if (req.form_archetype == 0) return fail("form_archetype required");
        if (!s.hooks.build_form || !s.hooks.build_form(s, t, FormKind::Polymorph, def.id, uint8_t(req.form_archetype - 1)))
            return fail("form not available");
        break;
    }
    case SpellEffectKind::Summon: {   // R-G12 PR 2 (D1): the caster's choice of creatures; ids come from the counter
        if (T.size() != 1 || T[0] != &a) return fail("summon: no creature targets");
        const auto& ar = req.summon_archetypes;
        if (ar.empty() || ar.size() > def.summon.max_count) return fail("summon: bad creature count");
        if (s.hooks.summon_choice_ok && !s.hooks.summon_choice_ok(s, a, def, lvl, ar)) return fail("summon: choice not allowed");
        for (uint8_t k : ar)
            if (!s.hooks.build_summon || !s.hooks.build_summon(s, a, def, lvl, k)) return fail("summon not available");
        if (!req.summon_tiles.empty() && req.summon_tiles.size() != ar.size()) return fail("summon_tiles: one per creature");
        if (!ctx.replay_only && !req.summon_ids.empty()) return fail("summon_ids: assigned by rules (leave empty)");
        if (ctx.replay_only && req.summon_ids != next_summon_ids(s, ar.size())) return fail("summon_ids: do not match the summon counter");
        break;
    }
    case SpellEffectKind::SummonWeapon:   // R-G12 PR 3: target = the creature its first attack hits, or the caster (no attack)
        if (def.summon_weapon.held) {   // 7.2zh Flame Blade: self, a free hand, no tile
            if (T.size() != 1 || T[0] != &a) return fail("summon_weapon: held is self only");
            if (!req.summon_tiles.empty()) return fail("summon_weapon: held does not move");
            if (s.hooks.loadout_of && s.hooks.loadout_of(s, a.id) && free_hands(s, a.id) == 0)
                return fail("summon_weapon: held needs a free hand");
            for (const auto& w : s.summon_weapons)
                if (w.owner == a.id && w.held && w.spell_id == def.id) {
                    const bool replaced = def.concentration && w.concentration && a.concentration_spell == def.id;
                    if (!replaced) return fail("summon_weapon: held already active");
                }
        } else {
            if (T.size() != 1) return fail("spiritual weapon: one target");
            if (T[0] != &a && T[0]->dead) return fail("target is dead");
            if (req.summon_tiles.size() != 1) return fail("spiritual weapon: one tile");   // the spawn tile (sim checks 60 ft)
        }
        if (!ctx.replay_only && !req.summon_ids.empty()) return fail("summon_ids: assigned by rules (leave empty)");
        if (ctx.replay_only && req.summon_ids != next_summon_ids(s, 1)) return fail("summon_ids: do not match the summon counter");
        break;
    case SpellEffectKind::WeaponSmite:   // 7.2zh Branding Smite: the caster only
        if (T.size() != 1 || T[0] != &a) return fail("weapon_smite: self only");
        break;
    case SpellEffectKind::GrantFly:   // 7.2zj Fly: willing is the caster's team, including the caster
        if (T.empty() || (def.area == AreaShape::None && int(T.size()) > scaled_targets(def, lvl)) || !distinct())
            return fail("too many targets");
        for (Combatant* t : T)
            if (side_of(s, *t) != side_of(s, a) && t->id != a.id) return fail("fly: the target is not willing");
        break;
    case SpellEffectKind::Restore:   // 7.2zj Greater Restoration: one creature; the choice was checked in cast_spell
        if (def.restore_options.size() != 1) return fail("bad restoration choice");
        if (T.size() != 1) return fail("restore: one creature");
        break;
    case SpellEffectKind::Stabilize:   // 7.2zi Spare the Dying: touch, one dying creature, not the caster
        if (T.size() != 1 || T[0] == &a) return fail("stabilize: one living creature");
        if (!req.target_within_5ft) return fail("stabilize: touch range");
        if (def.excluded_types & bit(T[0]->creature_type)) return fail("stabilize: no effect on undead or constructs");
        if (!is_dying(*T[0])) return fail("stabilize: target is not dying");
        break;
    case SpellEffectKind::Zone:   // R-G11: cast at a point (zone_x / zone_y) or on the caster; no creature targets
        if (T.size() != 1 || T[0] != &a) return fail("zone: no creature targets");
        if (req.has_zone_dest && def.zone.anchor == ZoneAnchor::Creature && !zone_blast_line(def.zone))
            return fail("zone: an aura has no destination");
        if (zone_blast_line(def.zone) && !req.has_zone_dest) return fail("zone: a blast line needs a direction");
        if (zone_blast_line(def.zone) && req.zone_dir_x == 0 && req.zone_dir_y == 0) return fail("zone: a blast line needs a direction");
        break;
    case SpellEffectKind::Descriptive:   // text-only: refused before a target is considered (also the switch's case)
        return fail("descriptive spells cannot be cast");
    }
    {   // 7.2zc generic mark: one marked creature other than the caster; mark_ability only for (and required by) a chosen ability
        bool marked = def.kind == SpellEffectKind::ApplyModifier && def.modifier.mark_scope != 0;
        bool chosen = def.kind == SpellEffectKind::ApplyModifier && def.modifier.chosen_ability;
        for (const SpellEffect& x : def.extra_effects)
            if (x.kind == SpellEffectKind::ApplyModifier) { marked = marked || x.modifier.mark_scope != 0; chosen = chosen || x.modifier.chosen_ability; }
        if (marked && (T.size() != 1 || T[0] == &a)) return fail("marked: one creature other than the caster");
        chosen = chosen || (def.curse_options && req.curse_option == 1);   // Phase 3: option 1 names the ability score
        if (def.curse_options && req.curse_option != 1) chosen = false;
        if (chosen ? (req.mark_ability < 1 || req.mark_ability > 6) : req.mark_ability != 0)
            return fail(chosen ? "mark_ability: 1..6 (Str..Cha) for this spell" : "mark_ability: the spell has no chosen ability");
    }
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::Zone) return fail("zone: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::Polymorph) return fail("polymorph: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::Summon) return fail("summon: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::SummonWeapon) return fail("spiritual weapon: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::WeaponSmite) return fail("weapon_smite: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::Stabilize) return fail("stabilize: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::GrantFly) return fail("grant_fly: primary effect only");
    for (const SpellEffect& x : def.extra_effects)
        if (x.kind == SpellEffectKind::Restore) return fail("restore: primary effect only");
    if (def.requires_hearing && def.area == AreaShape::None) {   // 7.2zj Suggestion: a deafened target cannot hear
        bool hears = false;
        for (Combatant* t : T) if (!t->has(Condition::Deafened)) hears = true;
        if (!hears) return fail("target cannot hear");
    }
    if (def.caster_sees_target && s.hooks.sight_facts) {   // no sight hook: the cast is allowed
        for (Combatant* t : T)
            if (!sight(s, a.id, t->id).can_see) return fail("caster cannot see the target");
    }
    if (def.target_requires_any != 0)   // Chuul Tentacles / Otyugh Tentacle Slam / B16 Draining Kiss: before the action is spent
        for (Combatant* t : T)
            if (const auto why = target_gate_refusal(s, a, *t, def.target_requires_any, req.target_willing); !why.empty()) return fail(why);
    if (def.has_target_condition)   // B15 Death Glare: the named target must already be frightened. Action unspent.
        for (Combatant* t : T)
            if (!t->has(def.target_condition)) return fail("target is not frightened");
    if (!req.summon_archetypes.empty() && def.kind != SpellEffectKind::Summon) return fail("summon: not a summon spell");
    if (!req.summon_tiles.empty() && def.kind != SpellEffectKind::Summon && def.kind != SpellEffectKind::SummonWeapon)
        return fail("summon: not a summon spell");
    if (!req.summon_ids.empty() && def.kind != SpellEffectKind::Summon && def.kind != SpellEffectKind::SummonWeapon)
        return fail("summon: not a summon spell");
    if (req.form_archetype != 0 && def.kind != SpellEffectKind::Polymorph) return fail("form_archetype: not a polymorph spell");
    if (req.has_zone_dest && def.kind != SpellEffectKind::Zone) return fail("zone: not a zone spell");
    if (!req.zone_excluded.empty() && def.kind != SpellEffectKind::Zone && !def.chooses_targets) return fail("zone: not a zone spell");
    if (!req.zone_excluded.empty() && !def.zone.chooses_excluded && !def.chooses_targets) return fail("zone_excluded: the spell does not let the caster choose");
    if (def.chooses_targets) {   // C-D D2: each exclusion is in the derived set, once, before anything is spent
        std::vector<CombatantId> seen;
        for (CombatantId id : req.zone_excluded) {
            if (std::find(seen.begin(), seen.end(), id) != seen.end()) return fail("bad zone_excluded");
            seen.push_back(id);
            if (std::find(ids.begin(), ids.end(), id) == ids.end()) return fail("chosen creature is not eligible");
        }
    }
    if ((req.has_zone_end || req.zone_side != 0 || req.zone_ring) && def.kind != SpellEffectKind::Zone) return fail("zone: not a zone spell");
    if (def.kind == SpellEffectKind::Zone) {   // R-G11 PR 2: wall choices (Wall of Fire)
        if (req.zone_ring && def.zone.ring_size_ft == 0) return fail("zone_ring: the spell has no ring form");
        if (req.has_zone_end && (def.zone.shape != AreaShape::Line || req.zone_ring)) return fail("zone_end: only a line wall has an end tile");
        if (def.zone.sided ? (req.zone_side != 1 && req.zone_side != -1) : req.zone_side != 0)
            return fail(def.zone.sided ? "zone_side: choose the damaging side (+1 or -1)" : "zone_side: the spell has no damaging side");
    }
    if (req.forced_feet != 0) {   // R-G9: the chosen distance of an "up to N ft" forced move
        int most = -1;
        if (def.kind == SpellEffectKind::ForcedMove && def.forced.up_to) most = def.forced.feet;
        for (const SpellEffect& x : def.extra_effects)
            if (x.kind == SpellEffectKind::ForcedMove && x.forced.up_to) most = std::max(most, int(x.forced.feet));
        if (most < 0) return fail("forced_feet: no 'up to' forced move in this spell");
        if (req.forced_feet % 5 != 0 || int(req.forced_feet) > most) return fail("forced_feet: a multiple of 5 up to the effect's distance");
    }
    if (req.teleport_feet != 0 || req.has_teleport_dest) {   // R-G9: sim validated the destination; rules checks the distance budget
        if (def.kind != SpellEffectKind::Teleport) return fail("teleport: not a teleport spell");
        if (req.teleport_feet % 5 != 0 || req.teleport_feet > def.teleport.max_feet) return fail("teleport: beyond the spell's range");
    }
    if (def.max_spread_ft > 0 && ids.size() > 1 && s.hooks.targets_within && !s.hooks.targets_within(s, ids, def.max_spread_ft))
        return fail("targets too far apart");
    // 7.2zd Sanctuary (ward follow-ups): a harmful spell without an area, cast by anyone but the warded creature at it, meets the ward
    std::vector<std::size_t> warded_at;
    if (def.area == AreaShape::None && spell_harmful(def))
        for (std::size_t i = 0; i < T.size(); ++i)
            if (T[i] != &a && ward_index(s, *T[i], a.id) != 0) warded_at.push_back(i);
    Combatant* ward_alt = nullptr;
    if (req.ward_alternate != 0) {
        if (warded_at.empty()) return fail("ward_alternate: no target is warded");
        const auto alts = ward_alternate_targets(s, a.id, T[warded_at[0]]->id, def.id, 0);
        if (std::find(alts.begin(), alts.end(), req.ward_alternate) == alts.end() ||
            std::find(ids.begin(), ids.end(), req.ward_alternate) != ids.end())
            return fail("ward_alternate: not a legal alternate target");
        ward_alt = find_mut(s, req.ward_alternate);
    }
    if (def.charm_command && T.size() == 1) {   // B16: an order does not spend the action and does not save again
        ActiveSpellEffect* held = nullptr;
        for (auto& e : s.effects)
            if (e.spell_id == def.id && e.caster == a.id && e.target == T[0]->id && e.control == uint8_t(ControlKind::Command))
                held = &e;
        if (held) {
            if (req.command_word < 1 || req.command_word > uint8_t(CommandWord::Suicidal))
                return fail("command_word: 1..6 to command the charmed target");
            StepResult out{true, {}, {}};
            if (req.command_word == uint8_t(CommandWord::Suicidal)) {
                const SaveSource ssrc{true, 0, 0};
                auto r = save_roll(s, *T[0], held->save_ability, held->dc, RollMode::Normal, out.events, &ssrc);
                emit(out.events, EventKind::SavingThrowRolled, T[0]->id, CombatantId(held->save_ability),
                     r.roll.natural, r.roll.total, int32_t(r.success));
                if (r.success) {
                    const uint32_t sid = def.id;
                    const CombatantId caster = a.id, target = T[0]->id;
                    for (;;) {
                        auto it = std::find_if(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                            return o.spell_id == sid && o.caster == caster && o.target == target; });
                        if (it == s.effects.end()) break;
                        end_effect(s, std::size_t(it - s.effects.begin()), out.events);
                    }
                }
            } else {
                held->command_word = req.command_word;
            }
            check_end(s, out.events);
            return out;
        }
        if (req.command_word != 0) return fail("command_word: a Charm cast takes no word");
    }
    if (def.possess) {   // before the action is spent, except a PfEG ward, which spends it and makes no save
        if (T.size() != 1 || T[0] == &a || T[0]->dead) return fail("possession: one living humanoid");
        Combatant* t = T[0];
        if (a.possessing != 0) return fail("already possessing");
        if (t->possessed_by != 0) return fail("target is already possessed");
        if (t->possessing != 0) return fail("can't possess a possessing ghost");
        if (def.target_types != 0 && (def.target_types & bit(t->creature_type)) == 0) return fail("invalid creature type");
        const bool warded = possession_warded(s, t->id, bit(a.creature_type));
        const bool immune = possession_immune(s, t->id, a.id, def.id);
        if (warded || immune) {
            if (def.casting_time == CastingTime::BonusAction) {
                if (!b.bonus_action) return fail("no bonus action available");
                b.bonus_action = false;
            } else if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
            s.budget = b;
            StepResult wout{true, {}, {}};
            emit(wout.events, EventKind::ActionUsed, a.id, t->id, int32_t(def.id), 0, def.usage_kind);
            const uint32_t key = usage_key_of(def);
            for (auto& u : s.action_uses) if (u.actor == a.id && u.spell_id == key) u.expended = true;
            return wout;
        }
    }
    if (def.requires_water) {   // §86: empty hook means not underwater. Nothing is spent.
        if (!s.hooks.underwater || !s.hooks.underwater(s, a.id)) return fail("not underwater");
    }
    if (def.zone.footprint_fixed) {
        if (def.kind != SpellEffectKind::Zone || def.zone.anchor != ZoneAnchor::Point ||
            (def.zone.shape != AreaShape::Sphere && def.zone.shape != AreaShape::Cylinder))
            return fail("footprint zone: point sphere or cylinder only");
        if (req.has_zone_dest || req.zone_move != 0) return fail("footprint zone has no destination");
        if (!s.hooks.footprint_anchor) return fail("footprint anchor unavailable");
        const auto fa = s.hooks.footprint_anchor(s, a.id);
        if (!fa || fa->n == 0) return fail("footprint anchor unavailable");
        ctx.has_footprint_anchor = true;
        ctx.footprint_x = fa->x;
        ctx.footprint_y = fa->y;
        ctx.footprint_n = fa->n;
    }
    if (def.requires_jumped_ft > 0) {   // B8 Deadly Leap: the jump already happened. The action is not spent when it did not.
        if (s.budget.jumped_ft < def.requires_jumped_ft) return fail("has not jumped far enough");
        for (Combatant* t : T) if (t == &a) return fail("bad target");
    }
    if (is_space_save(def))   // B10 / B11: the elemental is not a creature in its own space. Refused before the action is spent.
        for (Combatant* t : T) if (t == &a) return fail("bad target");
    if (def.rider_only) {   // B3b: the multiattack free rider. The gate above already refused a bad target without consuming it.
        if (b.free_rider != def.id) return fail("only a multiattack rider");
        b.free_rider = 0;
    } else if (def.casting_time == CastingTime::BonusAction) {
        if (!b.bonus_action) return fail("no bonus action available");
        b.bonus_action = false;
    } else if (!spend_action(b, a, ActionKind::CastSpell, false)) return fail("no action available");
    s.budget = b;
    if (inn) {   // one use; "Recharge N-6" is a single use
        if (inn->recharge_min > 0) inn->uses_left = 0;
        else if (inn->uses_max > 0) --inn->uses_left;
    } else if (!repeat) spend_slot(a, lvl);   // Phase 2.3: a repeat spends no slot
    // An innate block with its own ability casts with that ability for this resolution.
    struct AbilitySwap {
        Combatant& c; Ability saved; bool on;
        ~AbilitySwap() { if (on) c.spellcasting_ability = saved; }
    } swap{a, a.spellcasting_ability, inn && inn->has_ability};
    if (swap.on) a.spellcasting_ability = inn->ability;
    if (au) au->expended = true;
    if (fu && fu->max > 0) ++fu->used;
    if (!def.is_spell)   // batch 3 (blink dog): arm the action's follow-up attack(s); no other action is spent
        for (std::size_t k = 0; k < a.multiattacks.size() && k < 255; ++k)
            if (a.multiattacks[k].after_action == def.id && !a.multiattacks[k].attacks.empty()) {
                s.budget.sequence = uint8_t(k + 1);
                s.budget.sequence_pos = 0;
                s.budget.attacks_remaining = uint8_t(a.multiattacks[k].attacks.size());
                s.budget.loading_fired = 0;
                reset_multiattack_progress(s.budget);   // Phase 2.2: the lead action is not one of its attacks
                break;
            }
    StepResult out{true, {}, {}};
    if (!repeat && def.concentration && a.concentration_spell != 0) end_concentration(s, a.id, out.events);
    if (def.is_spell && !repeat) emit(out.events, EventKind::SpellCast, a.id, ids[0], int32_t(def.id), lvl);
    else if (!repeat) emit(out.events, EventKind::ActionUsed, a.id, ids.empty() ? CombatantId(0) : ids[0], int32_t(def.id), 0, def.usage_kind);   // not a spell: no SpellCast window
    if (def.usage_kind == 3 && spend_pool(s, a.id, def.pool_id, pcost))
        emit(out.events, EventKind::ResourceSpent, a.id, 0, int32_t(def.pool_id), pcost, find_pool(s, a.id, def.pool_id)->cur);
    if (meta_cost > 0 && spend_pool(s, a.id, a.sorcery_pool, uint16_t(meta_cost)))   // R-G14: sorcery points for Metamagic
        emit(out.events, EventKind::ResourceSpent, a.id, 0, int32_t(a.sorcery_pool), meta_cost, find_pool(s, a.id, a.sorcery_pool)->cur);
    const auto ends_keys = def.is_spell && !repeat ? ends_on_keys(s, a.id, kEndsOnCast) : std::vector<std::pair<uint32_t, CombatantId>>{};   // 7.2zc
    const auto harm_keys = def.is_spell && !repeat ? ends_on_keys(s, a.id, kEndsOnHarmfulCast) : std::vector<std::pair<uint32_t, CombatantId>>{};   // 7.2zd
    // 7.2zg Slow: a slowed caster of a 1-action spell rolls a d20 (PRNG, only then); on 11+ the spell doesn't take effect
    // (FeatureTriggered{caster, caster, Slow's spell id, d20, 1}). v1: the slot and action are spent and the spell is lost; the
    // SRD's completion on the next turn is deferred.
    bool slow_lost = false;
    if (def.is_spell && !repeat && def.casting_time == CastingTime::Action && !s.modifiers.empty() && has_marker(s, a.id, ModStat::Slow)) {
        uint32_t src = 0;
        for (const auto& m : s.modifiers) if (m.target == a.id && m.spec.stat == ModStat::Slow) { src = m.spec.source; break; }
        // Slowing Breath reuses this marker. The d20 is the Slow spell's clause; the printed breath does not have it.
        // A source SpellDef that is not a spell skips the roll. A missing def (unit tests apply the marker with no
        // book entry) and a spell source keep the roll, so the Slow spell's replay bytes stay put.
        const SpellDef* origin = spell_def(s, src);
        if (!origin || origin->is_spell) {
            const int d20 = roll_d20(s.rng, 0, RollMode::Normal).natural;
            slow_lost = d20 >= 11;
            emit(out.events, EventKind::FeatureTriggered, a.id, a.id, int32_t(src), d20, int32_t(slow_lost));
        }
    }
    bool countered = slow_lost || (def.is_spell && !repeat && spell_cast_window(s, ctx, a, def.id, lvl, ids[0], out.events));
    bool harmful = false;
    if (!countered && !warded_at.empty()) {   // 7.2zd: each ward save in target order; a failure retargets once, else that target is lost
        std::vector<Combatant*> kept;
        for (std::size_t i = 0; i < T.size(); ++i) {
            const bool w = std::find(warded_at.begin(), warded_at.end(), i) != warded_at.end();
            const std::size_t wi = w ? ward_index(s, *T[i], a.id) : 0;
            if (wi == 0 || ward_save(s, a, wi, out.events)) { kept.push_back(T[i]); continue; }
            if (ward_alt) { kept.push_back(ward_alt); ward_alt = nullptr; }
        }
        T = kept;
    }
    if (!countered && !T.empty()) {
        const bool careful = (req.metamagic & kMetaCareful) != 0;
        if (!req.spared.empty()) { ctx.spared = &req.spared; ctx.spared_no_damage = !careful; }
        ctx.heighten = (req.metamagic & kMetaHeightened) ? req.heighten_target : 0;
        ctx.empower = (req.metamagic & kMetaEmpowered) ? std::max(1, modifier(a.abilities, Ability::Cha)) : 0;
        ctx.forced_feet = req.forced_feet; ctx.teleport_feet = req.teleport_feet;
        ctx.has_teleport_dest = req.has_teleport_dest; ctx.teleport_x = req.teleport_x; ctx.teleport_y = req.teleport_y;
        ctx.has_zone_dest = req.has_zone_dest; ctx.zone_x = req.zone_x; ctx.zone_y = req.zone_y;
        ctx.zone_dir_x = req.zone_dir_x; ctx.zone_dir_y = req.zone_dir_y;
        if (def.zone.footprint_fixed && ctx.has_footprint_anchor) {
            ctx.has_zone_dest = true;
            ctx.zone_x = ctx.footprint_x;
            ctx.zone_y = ctx.footprint_y;
        }
        ctx.zone_excluded = req.zone_excluded.empty() ? nullptr : &req.zone_excluded;
        ctx.has_zone_end = req.has_zone_end; ctx.zone_x2 = req.zone_x2; ctx.zone_y2 = req.zone_y2;
        ctx.zone_side = req.zone_side; ctx.zone_ring = req.zone_ring;
        ctx.form_archetype = req.form_archetype; ctx.command_word = req.command_word;
        ctx.summon_archetypes = &req.summon_archetypes; ctx.summon_tiles = &req.summon_tiles;
        ctx.heat_item = req.equip_item;   // 7.2zh Heat Metal: the object the cast names
        ctx.has_area_origin = req.has_area_origin; ctx.area_x = req.area_x; ctx.area_y = req.area_y;
        ctx.ranged_disadvantage = req.beyond_normal_range || req.ranged_hostile_within_5ft;   // EC spider follow-up (flagged)
        ctx.slot_cast = inn == nullptr && lvl >= 1; ctx.mark_ability = req.mark_ability;   // 7.2zc
        for (Combatant* x : resolve_spell(s, ctx, a, def, lvl, T, req.target_within_5ft, out.events))
            harmful = harmful || side_of(s, *x) != side_of(s, a);   // 7.2zd harmful_cast (SRD): the spell affected an enemy creature, harmful or not
        ctx.slot_cast = false; ctx.mark_ability = 0;
        ctx.ranged_disadvantage = false;
        ctx.spared = nullptr; ctx.spared_no_damage = false; ctx.heighten = 0; ctx.empower = 0;
        ctx.forced_feet = 0; ctx.teleport_feet = 0; ctx.has_teleport_dest = false; ctx.teleport_x = 0; ctx.teleport_y = 0;
        ctx.has_zone_dest = false; ctx.zone_x = 0; ctx.zone_y = 0; ctx.zone_dir_x = 0; ctx.zone_dir_y = 0; ctx.zone_excluded = nullptr;
        ctx.has_zone_end = false; ctx.zone_x2 = 0; ctx.zone_y2 = 0; ctx.zone_side = 0; ctx.zone_ring = false;
        ctx.form_archetype = 0; ctx.command_word = 0; ctx.summon_archetypes = nullptr; ctx.summon_tiles = nullptr;
        ctx.heat_item = 0;
        ctx.has_area_origin = false; ctx.area_x = 0; ctx.area_y = 0;
        defer_forced(s, ctx, out.events);   // R-G9: placeholders after every save and damage of the spell, before SpellResolved
    }
    emit(out.events, countered ? EventKind::SpellCountered : EventKind::SpellResolved, a.id, ids.empty() ? CombatantId(0) : ids[0], int32_t(def.id), lvl);
    if (def.repeat_action && !repeat && !countered && !a.dead) {   // Phase 2.3: the spell lasts on the caster for its later attacks
        ActiveSpellEffect x{def.id, a.id, a.id, Condition::Paralyzed, Ability::Wis, 0, RepeatSave::None, def.concentration,
                            effect_timed(s, def, a.id, a.id), lvl, false};
        x.no_condition = true;
        s.effects.push_back(x);
        if (def.concentration) a.concentration_spell = def.id;
    }
    if (!ends_keys.empty()) end_on_own_action(s, a.id, kEndsOnCast, out.events, &ends_keys);   // 7.2zc: after the spell is cast
    if (harmful && !harm_keys.empty()) end_on_own_action(s, a.id, kEndsOnHarmfulCast, out.events, &harm_keys);   // 7.2zd Sanctuary
    check_end(s, out.events);
    return out;
}

// R-G14: validates the per-cast options and resolves the spell as modified by them (a copy of `def`); no option = as before.
StepResult cast_spell(EncounterState& s, Ctx& ctx, Combatant& a, TurnBudget b, const SpellDef& def, const ActionRequest& req) {
    if (def.kind == SpellEffectKind::Descriptive) return fail("descriptive spells cannot be cast");
    SpellDef base = def;
    if (req.curse_option != 0 && !def.curse_options) return fail("curse_option: the spell has no curse options");
    if (def.curse_options) {   // Phase 3 Bestow Curse: the caster chooses the nature of the curse (SRD 5.1 order 1..4)
        if (req.curse_option < 1 || req.curse_option > 4) return fail("curse_option: 1..4 (choose the nature of the curse)");
        if (req.spell_level > def.level)
            return fail("bestow curse: higher-level slots are not available");   // D-7
        if (req.curse_option == 1) {
            if (req.mark_ability < 1 || req.mark_ability > 6) return fail("mark_ability: 1..6 (Str..Cha) for this curse");
        } else if (req.mark_ability != 0) return fail("mark_ability: only the chosen-ability curse option");
        base.curse_choice = req.curse_option;
        base.curse_ability = req.curse_option == 1 ? uint8_t(req.mark_ability - 1) : uint8_t(0);
    }
    if (def.kind == SpellEffectKind::Restore) {   // before the !any return: choice 0 must still be refused
        if (req.condition_choice == 0 || std::size_t(req.condition_choice) > def.restore_options.size())
            return fail("bad restoration choice");
        std::vector<CombatantId> ids = req.targets;
        if (req.target != 0 && std::find(ids.begin(), ids.end(), req.target) == ids.end()) ids.insert(ids.begin(), req.target);
        if (ids.empty()) return fail("bad target");
        const RestoreOption opt = def.restore_options[std::size_t(req.condition_choice - 1)];
        for (CombatantId id : ids) {
            const Combatant* t = find(s, id);
            if (!t || t->dead) return fail("bad target");
            if (!restore_option_applies(s, *t, opt)) return fail("restore: nothing to restore");
        }
        base.restore_options = {opt};
    }
    const bool any = req.metamagic != 0 || !req.spared.empty() || req.heighten_target != 0 || req.damage_choice != 0 ||
                     req.condition_choice != 0 || !def.damage_choices.empty() || !def.condition_choices.empty();
    if (!any || req.sustain || req.zone_move != 0) return cast_spell_impl(s, ctx, a, b, base, req, 0);
    SpellDef eff = base;
    const uint8_t lvl = req.spell_level;
    // Cast-time choices (Chromatic Orb, Blindness/Deafness).
    if (req.damage_choice != 0) {
        if (std::size_t(req.damage_choice) > def.damage_choices.size()) return fail("bad damage choice");
        eff.damage_type = def.damage_choices[std::size_t(req.damage_choice - 1)];
        if (eff.kind == SpellEffectKind::ApplyModifier && eff.modifier.stat == ModStat::Resistance)   // 7.2zg Protection from Energy
            eff.modifier.damage_type = eff.damage_type;
    }
    if (req.condition_choice != 0 && def.kind == SpellEffectKind::EndCondition) {
        // Lesser Restoration: 1 + index into ends_condition_list (the spell's JSON list order); each target must have the chosen
        // one. Refused before anything is spent. No choice = the lowest listed condition present (as before).
        std::vector<Condition> listed = def.ends_condition_list;
        if (listed.empty())   // a def built without the loader: mask order
            for (int k = 0; k < 32; ++k) if (def.ends_conditions & (uint32_t(1) << k)) listed.push_back(Condition(k));
        uint32_t chosen = 0;
        if (std::size_t(req.condition_choice) <= listed.size()) chosen = bit(listed[std::size_t(req.condition_choice - 1)]) & def.ends_conditions;
        if (chosen == 0) return fail("bad condition choice");
        auto has_it = [&](CombatantId id) { const Combatant* t = find(s, id); return t != nullptr && (t->conditions & chosen) != 0; };
        if (req.target != 0 && !has_it(req.target)) return fail("target does not have the chosen condition");
        for (CombatantId id : req.targets) if (!has_it(id)) return fail("target does not have the chosen condition");
        if (req.target == 0 && req.targets.empty()) return fail("target does not have the chosen condition");
        eff.ends_conditions = chosen;
    } else if (req.condition_choice != 0 && def.kind != SpellEffectKind::Restore) {
        if (std::size_t(req.condition_choice) > def.condition_choices.size()) return fail("bad condition choice");
        eff.condition = def.condition_choices[std::size_t(req.condition_choice - 1)];
    }
    if (!def.damage_choices.empty() && req.damage_choice == 0) return fail("choose a damage type");
    if (!def.condition_choices.empty() && req.condition_choice == 0) return fail("choose a condition");
    const uint8_t m = req.metamagic;
    if (req.heighten_target != 0 && !(m & kMetaHeightened)) return fail("heighten_target needs Heightened Spell");
    if (m != 0) {
        if (!def.is_spell) return fail("metamagic needs a spell");
        if ((m & ~a.metamagic_known) != 0) return fail("metamagic option not known");
        const uint8_t primary = uint8_t(m & ~kMetaEmpowered);
        if ((primary & (primary - 1)) != 0) return fail("one metamagic option per spell (Empowered may be added)");
        const int cost = metamagic_cost(m, lvl);
        if (a.sorcery_pool == 0 || !can_spend(s, a.id, a.sorcery_pool, uint16_t(cost))) return fail("not enough sorcery points");
        if (m & kMetaCareful) {
            if (def.kind != SpellEffectKind::Save) return fail("Careful Spell needs a saving throw");
            if (req.spared.empty() || int(req.spared.size()) > std::max(1, modifier(a.abilities, Ability::Cha)))
                return fail("Careful Spell: 1 to Cha modifier creatures");
        }
        if (m & kMetaDistant) {
            if (def.range_ft < 5) return fail("Distant Spell needs a range of 5 ft or more");
            eff.range_ft = uint16_t(def.range_ft == 5 ? 30 : std::min<int>(def.range_ft * 2, 65535));
        }
        if (m & kMetaExtended) {
            const bool long_enough = def.duration == SpellDuration::Minutes || def.duration == SpellDuration::Hours ||
                                     def.duration_rounds >= 10;
            if (!long_enough) return fail("Extended Spell needs a duration of 1 minute or longer");
            eff.duration_amount = uint16_t(std::min<int>(def.duration_amount * 2, 65535));
            eff.duration_rounds = uint16_t(std::min<int>(def.duration_rounds * 2, 65535));
            eff.modifier.rounds = uint16_t(std::min<int>(def.modifier.rounds * 2, 65535));
            for (auto& x : eff.extra_effects) {
                x.duration_rounds = uint16_t(std::min<int>(x.duration_rounds * 2, 65535));
                x.modifier.rounds = uint16_t(std::min<int>(x.modifier.rounds * 2, 65535));
            }
        }
        if (m & kMetaHeightened) {
            if (def.kind != SpellEffectKind::Save) return fail("Heightened Spell needs a saving throw");
            if (req.heighten_target == 0) return fail("Heightened Spell needs heighten_target");
            const bool listed = req.heighten_target == req.target ||
                                std::find(req.targets.begin(), req.targets.end(), req.heighten_target) != req.targets.end();
            if (!listed) return fail("heighten_target must be a target of the spell");
        }
        if (m & kMetaQuickened) {
            if (def.casting_time != CastingTime::Action) return fail("Quickened Spell needs a casting time of 1 action");
            eff.casting_time = CastingTime::BonusAction;
        }
        if (m & kMetaSubtle) eff.components = uint8_t(def.components & ~(kComponentV | kComponentS));
        if (m & kMetaTwinned) {
            const bool single = def.area == AreaShape::None && def.range_ft > 0 &&
                (def.kind == SpellEffectKind::SpellAttack ? scaled_beams(def, lvl, a.caster_level) == 1
                                                          : scaled_targets(def, lvl) == 1);
            const bool kind_ok = def.kind == SpellEffectKind::SpellAttack || def.kind == SpellEffectKind::Save ||
                                 def.kind == SpellEffectKind::Heal || def.kind == SpellEffectKind::ApplyCondition ||
                                 def.kind == SpellEffectKind::ApplyModifier;
            if (!single || !kind_ok) return fail("Twinned Spell needs a spell that targets only one creature");
            if (req.targets.size() != 2 || req.targets[0] == req.targets[1]) return fail("Twinned Spell needs two different targets");
            if (def.kind == SpellEffectKind::SpellAttack) { eff.beams = 2; eff.upcast_beams = 0; eff.cantrip_adds_beams = false; }
            else { eff.targets = 2; eff.upcast_targets = 0; }
        }
    }
    if (!req.spared.empty() && !(m & kMetaCareful)) {   // Sculpt Spells
        if (!a.sculpt_spells || !def.evocation) return fail("spared creatures need Careful Spell or Sculpt Spells");
        if (def.kind != SpellEffectKind::Save) return fail("Sculpt Spells needs a saving throw");
        if (int(req.spared.size()) > 1 + int(lvl)) return fail("Sculpt Spells: up to 1 + spell level creatures");
    }
    for (std::size_t i = 0; i < req.spared.size(); ++i)
        for (std::size_t j = i + 1; j < req.spared.size(); ++j)
            if (req.spared[i] == req.spared[j]) return fail("spared creatures must be different");
    return cast_spell_impl(s, ctx, a, b, eff, req, m != 0 ? metamagic_cost(m, lvl) : 0);
}

} // namespace

// ---- Queries & policies ----

const Combatant* find(const EncounterState& s, CombatantId id) {
    for (const auto& c : s.combatants) if (c.id == id) return &c;
    return nullptr;
}

CombatantId container_of(const EncounterState& s, CombatantId id) {
    for (const auto& e : s.effects) if (e.contain != 0 && e.target == id) return e.caster;
    return 0;
}

CombatantId current_actor(const EncounterState& s) {
    return s.order.empty() ? 0 : s.order[s.turn_index].id;
}

bool is_conscious(const Combatant& c) {
    return !c.dead && c.hp > 0 && !c.has(Condition::Unconscious);
}

PcState pc_state(const Combatant& c) {
    if (c.dead) return PcState::Dead;
    if (is_conscious(c)) return PcState::Conscious;
    if (c.hp <= 0) return c.death.stable ? PcState::Stable : PcState::Dying;
    return PcState::Unconscious;   // above 0 HP but Unconscious (e.g. magical sleep)
}

std::vector<PcStatus> pc_statuses(const EncounterState& s) {
    std::vector<PcStatus> out;
    for (const auto& c : s.combatants) if (c.is_pc) out.push_back({c.id, pc_state(c)});
    return out;
}

std::optional<EncounterOutcome> end_when_no_pc_conscious(const EncounterState& s) {
    for (const auto& c : s.combatants) if (c.is_pc && is_conscious(c)) return std::nullopt;
    return EncounterOutcome{EndReason::NoPcConscious, pc_statuses(s)};
}

std::optional<EncounterOutcome> default_end_condition(const EncounterState& s) {
    std::array<bool, 256> present{}, conscious{};
    int teams = 0;
    for (const auto& c : s.combatants) {
        if (!present[c.team]) { present[c.team] = true; ++teams; }
        // D7: a possessed body does not count as conscious for its own team. `team` itself is not flipped.
        if (c.possessed_by == 0 && (is_conscious(c) || (c.regen_down && !c.dead))) conscious[c.team] = true;
        // §93: mist at 0 HP is not destroyed, so the team is not finished while that form holds.
        if (!c.dead && c.hp <= 0 && c.form_cant_revert_at_zero) conscious[c.team] = true;
    }
    if (teams < 2) return EncounterOutcome{EndReason::InvalidSetup, pc_statuses(s)};
    std::vector<uint8_t> down;
    for (int t = 0; t < 256; ++t) if (present[std::size_t(t)] && !conscious[std::size_t(t)]) down.push_back(uint8_t(t));
    if (down.empty()) return std::nullopt;
    return EncounterOutcome{EndReason::TeamNoConscious, pc_statuses(s), std::move(down)};
}

std::optional<EncounterOutcome> end_when_no_pc_or_no_opponent(const EncounterState& s) {
    if (auto o = end_when_no_pc_conscious(s)) return o;
    for (const auto& c : s.combatants) if (!c.is_pc && is_conscious(c)) return std::nullopt;
    return EncounterOutcome{EndReason::NoOpponentConscious, pc_statuses(s)};
}

// ---- Driving ----

void disperse_zone(EncounterState& s, uint32_t zone_id, std::vector<Event>& ev) {
    disperse_zone_impl(s, zone_id, ev);
}

EncounterState begin_encounter(std::vector<Combatant> cs, uint64_t seed, std::vector<Event>* out,
                               EncounterHooks hooks) {
    EncounterState s;
    s.hooks = std::move(hooks);
    s.rng = rng::Rng(seed, 0);
    s.combatants = std::move(cs);
    s.order = roll_initiative(s.rng, s.combatants);
    std::vector<Event> ev;
    for (const auto& e : s.order) emit(ev, EventKind::InitiativeRolled, e.id, 0, e.total);
    if (!s.order.empty()) {
        // p == 0: round 1, after InitiativeRolled, before the first start_turn or the dead-skip.
        if (lair_slot(s) == 0) fire_lair(s, ev, s.round, 0);
        if (find_mut(s, s.order[0].id)->dead) advance_turn(s, ev);
        else start_turn(s, ev);
    } else {
        check_end(s, ev);   // no combatants: InvalidSetup under the default policy
    }
    if (out) *out = std::move(ev);
    return s;
}

namespace {

// R-G12 PR 2: the creatures of this step's Summon cast join the encounter and the turn order. Initiative: d20 + Dex each (Own),
// or one roll and one slot (the first creature's Dex, carried by every member) for the cast's group, members consecutive by id (D2). A creature goes after every entry
// with a higher total, or an equal total and an equal or higher Dex modifier. Inserted at or before the current turn: the
// current actor keeps its turn (turn_index + 1, stamps rewritten); a slot that has passed acts next round (D14).
// Summoned actor=summoner target=creature a=spell b=archetype c=initiative total, in id order, after the cast's events.
void place_summons(EncounterState& s, Ctx& ctx, CombatantId summoner, std::vector<Event>& ev) {
    if (ctx.summons_pending.empty()) return;
    const bool group = ctx.summon_spec.initiative == SummonInitiative::Group;
    int16_t shared = 0;
    const int8_t group_dex = int8_t(modifier(ctx.summons_pending[0].first.abilities, Ability::Dex));
    if (group) shared = roll_d20(s.rng, group_dex, RollMode::Normal).total;
    uint32_t source = 0;
    for (auto& [c, arch] : ctx.summons_pending) {
        // D2: a group shares one slot, so every member carries the group's Dex (mixed stat blocks stay consecutive by id)
        const int8_t dex = group ? group_dex : int8_t(modifier(c.abilities, Ability::Dex));
        const int16_t total = group ? shared : roll_d20(s.rng, dex, RollMode::Normal).total;
        std::size_t pos = 0;
        while (pos < s.order.size() && (s.order[pos].total > total || (s.order[pos].total == total && s.order[pos].dex_mod >= dex))) ++pos;
        s.order.insert(s.order.begin() + std::ptrdiff_t(pos), InitiativeEntry{c.id, total, dex});
        if (pos <= s.turn_index) { ++s.turn_index; shift_turn_stamps(s, pos); }
        const CombatantId id = c.id;
        source = c.summon_source;
        s.combatants.push_back(std::move(c));
        ++s.summons;
        s.next_summon_id = id + 1;
        emit(ev, EventKind::Summoned, summoner, id, int32_t(source), arch, total);
    }
    ctx.summons_pending.clear();
}

// R-G12 PR 2: a summon that disappears at 0 HP ends (SummonEnded b = 3) once it drops (it still dies first if killed outright).
void sweep_summons(EncounterState& s, std::vector<Event>& ev) {
    if (s.summons == 0) return;
    for (auto& c : s.combatants)
        if (c.summoner != 0 && !c.gone && c.summon_vanishes && (c.dead || c.hp <= 0)) end_summon(s, c, 3, ev);
}

// One deterministic attempt at `req` with the decisions known so far. If an Ask poll has no answer,
// the state is restored to `before` and the pending decision is stored.
StepResult attempt(EncounterState& s, const ActionRequest& req, const std::vector<ReactionRecord>& decided,
                   bool replay_only, const std::vector<std::pair<uint32_t, ForcedMoveResult>>* forced_recorded = nullptr) {
    EncounterState before = s;
    struct SightBase {   // 7.2x: sight answers come from the start-of-step state
        const EncounterState* prev;
        explicit SightBase(const EncounterState* b) : prev(g_sight_base) { if (b) g_sight_base = b; }
        ~SightBase() { g_sight_base = prev; }
    } sight_base(s.hooks.sight_facts ? &before : nullptr);
    std::vector<ReactionRecord> records;
    Ctx ctx{records, &decided, 0, replay_only, false, std::nullopt, 0};
    ctx.forced_recorded = forced_recorded;
    struct CtxGuard {   // 7.2za: roll_window for saves / checks / damage rolled without a Ctx
        Ctx* prev;
        explicit CtxGuard(Ctx* c) : prev(g_ctx) { g_ctx = c; }
        ~CtxGuard() { g_ctx = prev; }
    } ctx_guard(&ctx);
    StepResult r = step_impl(s, ctx, req);
    if (r.ok) place_summons(s, ctx, req.actor, r.events);   // R-G12 PR 2: after SpellResolved, before Ready triggers
    else ctx.summons_pending.clear();
    if (r.ok) defer_forced(s, ctx, r.events);   // R-G9: forced moves queued outside a cast (on-hit riders), before Ready triggers
    else { ctx.forced_queue.clear(); ctx.forced_deferred.clear(); }
    if (r.ok && req.kind != ActionKind::Ready) fire_readies(s, ctx, r.events);
    if (!r.ok) return r;
    if (!s.hidden.empty()) {   // 7.2x: hiding ends against an observer that could see the hider when the step began, or a dead one
        s.hidden.erase(std::remove_if(s.hidden.begin(), s.hidden.end(), [&](const EncounterState::Hidden& h) {
            const Combatant* w = find(s, h.who); const Combatant* f = find(s, h.from);
            return !w || !f || w->dead || f->dead || (s.hooks.sight_facts && find(before, h.who) && find(before, h.from) &&
                                                      sight(before, h.from, h.who).can_see); }),
            s.hidden.end());
    }
    process_deaths(s, r.events, &ctx);
    sweep_concentration(s, r.events);
    sweep_summons(s, r.events);
    if (!s.modifiers.empty()) sweep_wielded(s, r.events);   // 7.2y
    prune_sourced(s, r.events);
    for (auto& c : s.combatants) if (c.dead && c.died_round == 0) c.died_round = s.round;   // R-G15: Revivify's window
    if (!ctx.need) {
        const std::size_t landed0 = s.landed.size();
        finalize_forced(s, ctx, r.events);   // R-G9: after every decision point of the step
        // altitude PR4: flyers knocked prone, to speed 0 or out of their fly speed by the step fall (only when someone is
        // off the ground: an altitude-0 step is unchanged)
        bool fell = s.landed.size() != landed0;
        for (const auto& c : s.combatants) if (c.alt_ft > 0) { fell = fall_check(s, &before, r.events) || fell; break; }
        if (ctx.zone_fired || fell) {   // R-G11: zone triggers of the forced moves (damage, conditions) settle like the step's own
            process_deaths(s, r.events, &ctx);
            sweep_concentration(s, r.events);
            sweep_summons(s, r.events);
            prune_sourced(s, r.events);
            for (auto& c : s.combatants) if (c.dead && c.died_round == 0) c.died_round = s.round;
            check_end(s, r.events);
        }
    }
    if (ctx.need && !replay_only) {   // R-G11 (Q7): a zone trigger inside finalize_forced may also pause the step
        std::vector<Event> provisional = std::move(r.events);
        s = std::move(before);
        s.pending = PendingDecision{req, decided, ctx.need->window, ctx.need->reactor, ctx.need->options};
        s.pending->forced_results = std::move(ctx.forced_results);
        StepResult out{true, {}, std::move(provisional)};
        out.status = StepStatus::NeedsDecision;
        out.needs = std::move(ctx.need);
        out.reactions = decided;
        return out;
    }
    r.status = StepStatus::Done;
    if (s.ended && !before.ended) {   // R-G12 (D15): the teardown block runs up to EncounterEnded
        for (std::size_t i = r.events.size(); i-- > 0;) {
            if (r.events[i].kind != EventKind::EncounterEnded) continue;
            std::size_t k = i;
            while (k > 0 && (r.events[k - 1].kind == EventKind::Reverted || r.events[k - 1].kind == EventKind::SummonEnded) &&
                   r.events[k - 1].b == 5) --k;
            if (k < i) r.teardown_begin = k;
            break;
        }
    }
    r.reactions = std::move(records);
    r.desync = ctx.desync || ctx.replay_pos != decided.size();
    r.logged = LoggedStep{req, r.reactions};
    if (!replay_only && !ctx.assigned_summon_ids.empty()) r.logged->request.summon_ids = ctx.assigned_summon_ids;   // 0xBC
    return r;
}

// Synchronous adapter: answer NeedsDecision with hooks.decide_reaction until the request is done.
StepResult settle(EncounterState& s, StepResult r) {
    while (r.status == StepStatus::NeedsDecision && s.hooks.decide_reaction) {
        const auto& p = *s.pending;
        ReactionDecision d = s.hooks.decide_reaction(s, p.window, *find(s, p.reactor), p.options);
        r = step(s, decision_request(*r.needs, d));   // window_seq comes from the pending window
    }
    return r;
}

} // namespace

std::vector<CombatantId> default_poll_order(const EncounterState& s, const std::vector<CombatantId>& eligible) {
    std::vector<CombatantId> out;
    const std::size_t n = s.order.size();
    for (std::size_t k = 1; k <= n; ++k) {
        const CombatantId id = s.order[(s.turn_index + k) % n].id;
        if (std::find(eligible.begin(), eligible.end(), id) != eligible.end()) out.push_back(id);
    }
    return out;
}

std::optional<NeedsDecision> pending_decision(const EncounterState& s) {
    if (!s.pending) return std::nullopt;
    const auto& p = *s.pending;
    return make_needs_decision(p.window, p.reactor, p.options);
}

NeedsDecision make_needs_decision(const ReactionWindow& w, CombatantId reactor, std::vector<ReactionOption> options) {
    NeedsDecision n{w.seq, w.trigger, reactor, w.trigger_actor, std::move(options), w};
    n.target = w.target;
    if (w.trigger == ReactionTrigger::BeingHit) {
        n.attack_total = w.attack_total; n.target_ac = w.target_ac; n.attack_natural = w.attack_natural;
    }
    n.spell_id = w.spell_id;
    if (w.trigger == ReactionTrigger::SpellCast) n.spell_level = w.spell_level;
    return n;
}

ActionRequest heal_request(CombatantId target, int16_t amount) {
    ActionRequest r{0, ActionKind::Heal, target};
    r.amount = amount;
    return r;
}

ActionRequest check_request(CombatantId id, Skill k, int dc, RollMode mode) {
    ActionRequest r{id, ActionKind::AbilityCheck};
    r.skill = k; r.dc = int16_t(dc); r.check_mode = mode;
    return r;
}

ActionRequest decision_request(const NeedsDecision& n, ReactionDecision d) {
    ActionRequest r{n.reactor, ActionKind::ReactionDecision};
    r.decision = d;
    r.decision.window_seq = n.window_seq;
    return r;
}

ActionRequest decision_request(const NeedsDecision& n, bool react, uint8_t option) {
    return decision_request(n, ReactionDecision{n.window_seq, react, option});
}

StepResult step(EncounterState& s, const ActionRequest& req) {
    if (req.grapple_instead && req.kind != ActionKind::Attack) return fail("grapple_instead is only valid on an Attack");   // Tier-A §27: never an ignored, hashed flag
    if (req.perception_senses != 0) {   // Keen Senses (§30): never an ignored flag on a non-Perception check
        if (req.kind != ActionKind::AbilityCheck || req.skill != Skill::Perception)
            return fail("perception_senses is only valid on a Wisdom (Perception) check");
        if (req.perception_senses & ~uint8_t(kKeenSight | kKeenHearing | kKeenSmell))
            return fail("perception_senses: only sight, hearing, smell");
    }
    if (req.kind == ActionKind::ReactionDecision) {
        if (!s.pending) return fail("no pending reaction decision");
        const PendingDecision& p = *s.pending;
        if (req.actor != p.reactor || req.decision.window_seq != p.window.seq) return fail("decision does not match the pending window");
        if (req.decision.react && req.decision.option >= p.options.size()) return fail("bad option");
        auto decided = p.decided;
        decided.push_back(ReactionRecord{p.window.seq, p.window.trigger, p.reactor, req.decision});
        ActionRequest original = p.request;
        const auto recorded = p.forced_results;   // R-G11 (Q7): reused by the re-run (copied: s.pending is reset below)
        s.pending.reset();
        return settle(s, attempt(s, original, decided, false, recorded.empty() ? nullptr : &recorded));
    }
    if (s.pending) return fail("awaiting a reaction decision");
    return settle(s, attempt(s, req, {}, false));
}

StepResult step_logged(EncounterState& s, const ActionRequest& req, ActionLog& log) {
    StepResult r = step(s, req);
    if (r.status == StepStatus::Done) log.push_back(*r.logged);
    return r;
}

StepResult replay_step(EncounterState& s, const LoggedStep& e) {
    if (s.pending) return fail("awaiting a reaction decision");
    return attempt(s, e.request, e.reactions, true);
}

StepResult encounter_check(EncounterState& s, CombatantId id, Skill k, int dc, RollMode mode) {
    return step(s, check_request(id, k, dc, mode));
}

StepResult heal(EncounterState& s, CombatantId id, int16_t amount) { return step(s, heal_request(id, amount)); }

namespace {

// ---- R-G8: grapple, shove, escape ----
bool drags_grappled(const EncounterState& s, const Combatant& a) {
    for (const auto& e : s.sourced) {
        if (e.condition != Condition::Grappled || e.source != a.id) continue;
        const Combatant* t = find(s, e.target);
        if (t && !t->dead && int(a.size) - int(t->size) < 2) return true;   // no penalty against a creature two or more sizes smaller
    }
    return false;
}

Skill best_defence(const Combatant& c) {
    return skill_modifier(c, Skill::Athletics) >= skill_modifier(c, Skill::Acrobatics) ? Skill::Athletics : Skill::Acrobatics;
}

StepResult special_action(EncounterState& s, Ctx& ctx, Combatant& a, TurnBudget b, const ActionRequest& req) {
    StepResult out{true, {}, {}};
    if (req.special == 5) {   // Wake: shake a sleeper awake (ends its ends_on_damage effects); uses the action
        if (req.as_bonus_action) return fail("not a bonus action");
        Combatant* t = find_mut(s, req.target);
        if (!t || t == &a || t->dead) return fail("bad target");
        if (!req.target_within_5ft) return fail("target must be within 5 ft");
        bool asleep = false;
        // R-G15 Sleep (ends_on_damage); 7.2zg `ends_on: [shake_awake]` (Hypnotic Pattern)
        auto wakes = [&](const ActiveSpellEffect& e) { return e.target == t->id && (e.ends_on_damage || (e.ends_on & kEndsOnShakeAwake)); };
        for (const auto& e : s.effects) asleep = asleep || wakes(e);
        if (!asleep) return fail("target is not under an effect that waking ends");
        if (!spend_action(b, a, ActionKind::Attack, false)) return fail("no action available");
        s.budget = b;
        for (std::size_t i = 0; i < s.effects.size();) {
            if (wakes(s.effects[i])) end_effect(s, i, out.events); else ++i;
        }
        return out;
    }
    if (req.special == 6) {   // EC spider follow-up (flagged): attack the web (an object) restraining req.target (itself too)
        Combatant* t = find_mut(s, req.target);
        if (!t || t->dead) return fail("bad target");
        if (req.as_bonus_action || req.multiattack != 0 || b.sequence != 0) return fail("an action's attack, no multiattack");
        std::size_t wi = s.effects.size();
        for (std::size_t i = 0; i < s.effects.size() && wi == s.effects.size(); ++i)
            if (s.effects[i].target == t->id && s.effects[i].object_hp > 0 && (req.spell_id == 0 || s.effects[i].spell_id == req.spell_id)) wi = i;
        if (wi == s.effects.size()) return fail("no web on that creature");
        if (req.attack_index >= a.attacks.size()) return fail("bad attack");
        const Attack& atk = a.attacks[req.attack_index];
        if (!atk.ranged && !req.target_within_5ft && t != &a) return fail("target must be within 5 ft");   // sim checks reach / range
        if (b.attacks_remaining > 0) --b.attacks_remaining;
        else if (spend_action(b, a, ActionKind::Attack, false)) {
            b.loading_fired = 0;
            b.attacks_remaining = uint8_t(a.attacks_per_action > 1 ? a.attacks_per_action - 1 : 0);
        } else return fail("no action available");
        s.budget = b;
        // an object: no target conditions, no reactions, no triggers. The attacker's own disadvantage: poisoned, restrained,
        // blinded, prone (melee too: simplified), and the ranged facts.
        const bool dis = a.has(Condition::Poisoned) || a.has(Condition::Restrained) || a.has(Condition::Blinded) || a.has(Condition::Prone) ||
                         (atk.ranged && (req.beyond_normal_range || req.ranged_hostile_within_5ft));
        const D20Roll roll = roll_d20(s.rng, atk.to_hit + attack_drain_delta(a, atk, false) +
                                      (atk.ranged ? a.attack_bonus_ranged : a.attack_bonus_melee),
                                      dis ? RollMode::Disadvantage : RollMode::Normal);
        ActiveSpellEffect& w = s.effects[wi];
        const bool crit = roll.natural == 20, hit = crit || (roll.natural != 1 && roll.total >= int(w.object_ac));
        // AttackResolved c bit 2 (4): the target was the web, not the creature
        emit(out.events, EventKind::AttackResolved, a.id, t->id, roll.natural, roll.total, int32_t(hit) | (int32_t(crit) << 1) | 4);
        if (hit) {
            auto part = [&](const DiceExpr& d, DamageType ty) {
                int n = std::max(0, roll_dice(s.rng, d, crit));
                if (w.object_immune & (1u << unsigned(ty))) return 0;
                if (w.object_vulnerable & (1u << unsigned(ty))) n *= 2;
                return n;
            };
            DiceExpr d0 = atk.damage;
            d0.bonus = int16_t(int(d0.bonus) + attack_drain_delta(a, atk, true));   // Strength Drain
            int dmg = part(d0, atk.type);
            for (const DamagePart& p : atk.extra_damage) dmg += part(p.dice, p.type);
            w.object_hp = int16_t(std::max(0, int(w.object_hp) - dmg));
            if (w.object_hp == 0) end_effect(s, wi, out.events);   // destroyed: the restraint ends
        }
        check_end(s, out.events);
        return out;
    }
    if (req.special > 4) return fail("bad special attack");
    if (req.special == 1 && counts_as_incapacitated(a)) return fail("incapacitated");
    if (req.as_bonus_action) return fail("not a bonus action");
    if (req.multiattack != 0 || b.sequence != 0) return fail("a multiattack is in progress or declared");
    const bool escape = req.special == 4;
    Combatant* t = nullptr;
    SourcedCondition held{};
    bool has_held = false;
    if (!escape) {
        t = find_mut(s, req.target);
        if (!t || t == &a) return fail("bad target");
        if (t->dead) return fail("target is dead");
        if (const auto why = plane_affect_refusal(a, *t); !why.empty()) return fail(why);   // B19: before the contest
        if (charmed_by(s, a.id, t->id)) return fail("a charmed creature cannot attack its charmer");
        if (!req.target_within_5ft) return fail("target must be within 5 ft");
        if (!size_within_one(a.size, t->size)) return fail("target is more than one size larger");
        if (req.ward_alternate != 0) {   // ward follow-ups: Grapple / Shove meet a Sanctuary ward like attacks
            if (ward_index(s, *t, a.id) == 0) return fail("ward_alternate: the target is not warded");
            const auto alts = ward_alternate_targets(s, a.id, t->id, 0, kWardSpecialAttack);
            if (std::find(alts.begin(), alts.end(), req.ward_alternate) == alts.end()) return fail("ward_alternate: not a legal alternate target");
        }
        if (b.attacks_remaining > 0) --b.attacks_remaining;
        else if (spend_action(b, a, ActionKind::Attack, false)) {
            b.loading_fired = 0;
            b.attacks_remaining = uint8_t(a.attacks_per_action > 1 ? a.attacks_per_action - 1 : 0);
        } else return fail("no action available");
    } else {
        // R-G11: break free of a zone's "while in the zone" condition (Web: restrained): an action, a Strength check vs the
        // zone's DC. Chosen with spell_id, or when the creature is not grappled.
        std::size_t zi = s.effects.size();
        if (req.spell_id != 0 || !a.has(Condition::Grappled))
            for (std::size_t i = 0; i < s.effects.size() && zi == s.effects.size(); ++i) {
                const ActiveSpellEffect& e = s.effects[i];
                if ((e.zone_id != 0 || e.escape_check) && e.target == a.id && e.condition == Condition::Restrained && (req.spell_id == 0 || e.spell_id == req.spell_id)) zi = i;   // EC (flagged): + escape_check
            }
        if (zi < s.effects.size()) {
            if (!spend_action(b, a, ActionKind::Attack, false)) return fail("no action available");
            s.budget = b;
            const int zdc = s.effects[zi].dc;
            const uint32_t zone = s.effects[zi].zone_id;
            if (roll_ability_check(s, a, Ability::Str, zdc, out.events).success) {
                if (zone != 0) end_zone_effects(s, zone, a.id, out.events);
                else {
                    const uint8_t contain_kind = s.effects[zi].contain;
                    const CombatantId host_id = s.effects[zi].caster;
                    const CombatantId prey_id = s.effects[zi].target;
                    // E-C: a living contain == 1 container. The check succeeded, but the effect stays until
                    // sim finds a free tile within 1 tile of the footprint (kind 5). No tile: the escape
                    // fails and the creature stays engulfed. A dead container is release_contained.
                    // Swallow and a Web (contain 0) still end here.
                    if (contain_kind == 1) {
                        const Combatant* host = find(s, host_id);
                        if (host && !host->dead) {
                            s.contain_exits.push_back({host_id, prey_id, 5});
                        } else {
                            end_effect(s, zi, out.events);
                        }
                    } else {
                        end_effect(s, zi, out.events);   // EC (flagged): a Web escape_check effect, only that one
                    }
                }
            }
            check_end(s, out.events);
            return out;
        }
        if (req.spell_id != 0) return fail("not restrained by that spell's zone");
        if (!a.has(Condition::Grappled)) return fail("not grappled");
        for (const auto& e : s.sourced)
            if (!has_held && e.condition == Condition::Grappled && e.target == a.id && (req.target == 0 || e.source == req.target)) { held = e; has_held = true; }
        if (!has_held && req.dc <= 0) return fail("no grappler recorded and no escape dc");
        if (has_held) t = find_mut(s, held.source);
        if (!spend_action(b, a, ActionKind::Attack, false)) return fail("no action available");
    }
    s.budget = b;
    std::vector<Event>& ev = out.events;
    if (escape) {
        const int dc = has_held ? held.escape_dc : req.dc;
        bool free = false;
        if (dc > 0) free = roll_check(s, a, best_defence(a), dc, RollMode::Normal, ev).success;
        else {   // contest: the escaper rolls first, then the grappler must match or beat it
            auto first = roll_check(s, a, best_defence(a), 0, RollMode::Normal, ev);
            free = !t || !roll_check(s, *t, Skill::Athletics, first.roll.total, RollMode::Normal, ev).success;
        }
        if (free) {
            const CombatantId src = has_held ? held.source : 0;
            for (std::size_t i = 0; i < s.sourced.size();) {
                if (s.sourced[i].condition == Condition::Grappled && s.sourced[i].target == a.id && (src == 0 || s.sourced[i].source == src)) {
                    const SourcedCondition gone = s.sourced[i];
                    s.sourced.erase(s.sourced.begin() + std::ptrdiff_t(i));
                    release_grapple_restraint(s, gone, ev);
                    if (gone.via_attack == kWhelmGrapple) end_whelm_crush(s, gone.source, gone.target, ev);
                } else ++i;
            }
            bool still = false;
            for (const auto& e : s.sourced) still = still || (e.condition == Condition::Grappled && e.target == a.id);
            if (!still) { remove_condition(a, Condition::Grappled); emit(ev, EventKind::ConditionRemoved, a.id, 0, int32_t(Condition::Grappled)); }
        }
        check_end(s, ev);
        return out;
    }
    if (const std::size_t wi = ward_index(s, *t, a.id); wi != 0 && !ward_save(s, a, wi, ev)) {   // ward follow-ups: like an attack
        if (req.ward_alternate == 0) { check_end(s, ev); return out; }   // lost: the attack of the Attack action is spent
        t = find_mut(s, req.ward_alternate);
    }
    // contest: the attacker rolls Athletics, the target the better of Athletics / Acrobatics and wins ties
    auto first = roll_check(s, a, Skill::Athletics, 0, RollMode::Normal, ev);
    const bool held_off = roll_check(s, *t, best_defence(*t), first.roll.total, RollMode::Normal, ev).success;
    if (!held_off) {
        if (req.special == 1) apply_sourced_condition(s, a.id, t->id, Condition::Grappled, 0, ev);
        else if (req.special == 2) {
            if (!t->has(Condition::Prone) && !immune_to(s, *t, Condition::Prone)) {
                add_condition(*t, Condition::Prone);
                emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(Condition::Prone));
            }
        } else {   // forced movement (R-G9): a = feet, target = the shover; c = 1 only with hooks.shove_forced_flag (EC #104)
            ForcedMoveQuery q; q.mover = t->id; q.source = a.id; q.mode = 1; q.feet = 5;
            ctx.forced_queue.push_back(q);
            defer_forced(s, ctx, ev, s.hooks.shove_forced_flag ? kMovedForced : 0);
        }
    }
    // SRD 5.1: Grapple and Shove are special melee attacks, so making one ends "ends on attack" effects (Sanctuary on the
    // shover, Invisibility), as after do_attack
    if (!s.effects.empty()) end_on_own_action(s, a.id, kEndsOnAttack, ev);
    check_end(s, ev);
    return out;
}

// Petrifying Gaze (VERSION_BUMP_BATCH 7.2p): the turn-start answer. Averting: no save, gazers unseen until the next turn
// starts. Otherwise each gazer (initiative order) that is alive, not incapacitated and in req.gaze_seen applies its gaze
// SpellDef (a Save with escalation) to the actor, unless the actor already carries that gaze's effect or its end condition.
StepResult gaze_response(EncounterState& s, Combatant& a, const ActionRequest& req) {
    if (!s.budget.gaze_pending) return fail("no gaze pending");
    if (req.avert_gaze && a.surprised) return fail("surprised: cannot avert the eyes");
    StepResult out{true, {}, {}};
    s.budget.gaze_pending = false;
    if (req.avert_gaze) { a.gaze_averted = true; check_end(s, out.events); return out; }
    std::vector<ReactionRecord> recs;   // no reaction windows at turn start (as zone / turn_start triggers)
    Ctx local{recs};
    local.depth = 1;
    for (const auto& slot : s.order) {
        Combatant* g = find_mut(s, slot.id);
        if (!g || g->id == a.id || g->dead || g->gazes.empty() || is_incapacitated(*g)) continue;
        uint16_t dist_ft = 0;
        if (s.hooks.sight_facts) {   // 7.2x: a gaze needs the actor to see the gazer with sight (not blindsight / tremorsense)
            const Sight v = sight(s, a.id, g->id);
            if (!v.can_see || v.sense != Sense::Sight) continue;
            // Gaze range_ft (same as Combat::gaze_seen): Hellish Rebuke pattern — distance from SightFacts.
            const EncounterState* b = g_sight_base ? g_sight_base : &s;
            if (!find(*b, a.id) || !find(*b, g->id)) b = &s;
            const Combatant* vv = find(*b, a.id); const Combatant* tt = find(*b, g->id);
            if (!vv || !tt) continue;
            dist_ft = s.hooks.sight_facts(*b, *vv, *tt).distance_ft;
        } else if (std::find(req.gaze_seen.begin(), req.gaze_seen.end(), g->id) == req.gaze_seen.end()) continue;
        for (const auto& gz : g->gazes) {
            if (s.hooks.sight_facts && dist_ft > gz.range_ft) continue;
            const SpellDef* d = spell_def(s, gz.spell_id);
            if (!d || a.dead || a.hp <= 0) continue;
            if (d->escalates && a.has(d->escalate_to)) continue;   // already petrified
            const bool carrying = std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& e) {
                return e.spell_id == d->id && e.caster == g->id && e.target == a.id; });
            if (carrying) continue;   // already turning to stone: the repeat save decides
            resolve_effect(s, local, *g, *d, 0, std::vector<Combatant*>{&a}, false, out.events);
        }
    }
    check_end(s, out.events);
    return out;
}

// B15 Horrific Appearance. Looking resolves each deferred StartTurn row (the save). Averting skips the save and puts
// an AttackRoll disadvantage on the actor against that source until the start of the actor's next turn. Not gaze_averted.
StepResult appearance_response(EncounterState& s, Combatant& a, const ActionRequest& req) {
    if (!s.budget.appearance_pending) return fail("no appearance pending");
    if (req.avert_gaze && a.surprised) return fail("surprised: cannot avert the eyes");
    StepResult out{true, {}, {}};
    s.budget.appearance_pending = false;
    const std::vector<AppearanceHit> hits = appearance_hits(s, a.id);
    if (req.avert_gaze) {
        for (const AppearanceHit& h : hits) {
            const SpellDef* d = spell_def(s, h.spell_id);
            if (!d) continue;
            ModifierSpec spec;
            spec.id = spell_id_of(d->content_id + "#avert");
            spec.source = d->id;
            spec.stat = ModStat::AttackRoll;
            spec.mode = RollMode::Disadvantage;
            spec.mark_scope = 1;
            spec.expiry = uint8_t(Expiry::StartOfTargetNextTurn);
            spec.applies_to = ModAppliesTo::Target;
            if (!apply_modifier(s, h.owner, a.id, spec, out.events)) continue;
            for (auto& am : s.modifiers)
                if (am.spec.id == spec.id && am.target == a.id && am.caster == h.owner) am.mark = h.owner;
        }
    } else {
        for (const AppearanceHit& h : hits)
            zone_row(s, nullptr, h.zone_id, h.row, a.id, true, out.events, true);
    }
    check_end(s, out.events);
    return out;
}

// Phase 2.2: one attack of a declared multiattack was made at `target` (0 = lost to a ward) and hit or missed.
void note_multiattack_swing(TurnBudget& b, CombatantId target, bool hit) {
    if (b.seq_n < b.seq_targets.size()) b.seq_targets[b.seq_n] = target;
    if (b.seq_n < 255) ++b.seq_n;
    b.seq_last_target = target;
    b.seq_last_hit = hit && target != 0;
}

// B7: one swing of a multiattack that carries engulf_both. A miss, or a hit on a different creature, spoils the engulf.
void note_engulf_swing(TurnBudget& b, CombatantId target, bool hit) {
    if (b.engulf_spell == 0) return;
    if (!hit) { b.engulf_bad = true; return; }
    if (b.engulf_hits == 0) b.engulf_hit_id = target;
    else if (target != b.engulf_hit_id) b.engulf_bad = true;
    if (b.engulf_hits < 255) ++b.engulf_hits;
}

// B7: the last attack of that multiattack just resolved. Both hits on one living creature apply the contain.
// Anything else clears the window. No cast, no save, no action. The contain effect is the gelatinous-cube one.
void finish_engulf_both(EncounterState& s, Ctx& ctx, Combatant& a, std::vector<Event>& ev) {
    if (!s.budget.engulf_due) return;
    const uint32_t spell = s.budget.engulf_spell;
    const bool ok = !s.budget.engulf_bad && s.budget.engulf_hits >= 2 && s.budget.engulf_hit_id != 0;
    const CombatantId tid = s.budget.engulf_hit_id;
    s.budget.engulf_due = false;
    s.budget.engulf_spell = 0;
    s.budget.engulf_hits = 0;
    s.budget.engulf_hit_id = 0;
    s.budget.engulf_bad = false;
    if (!ok) return;
    const SpellDef* def = spell_def(s, spell);
    Combatant* t = find_mut(s, tid);
    if (!def || !t || t->dead) return;
    resolve_spell(s, ctx, a, *def, 0, std::vector<Combatant*>{t}, true, ev);
}

// ---- Legendary actions ----
// Eligible to be offered: a pool, able to act (L8), not surprised (L9), not in Haste lethargy, and able to pay
// the cheapest option. Turned and Slow do not block. Dead and 0 HP fail can_act.
bool legendary_ready(const EncounterState&, const Combatant& c) {
    if (c.possessing != 0 || c.possessed_by != 0) return false;   // B10: a link is never offered a legendary action
    if (c.la_max == 0 || c.legendary.empty()) return false;
    if (!can_act(c) || c.surprised || c.lethargy != 0) return false;
    uint8_t cheap = 255;
    for (const auto& o : c.legendary) cheap = std::min(cheap, o.cost);
    return c.la_cur >= cheap;
}

// Initiative order after X, wrapping, the same walk as default_poll_order. hooks.poll_order is not read.
// A lower CombatantId breaks a tie (two creatures the walk does not separate).
std::vector<CombatantId> legendary_queue(const EncounterState& s, CombatantId x) {
    const int n = int(s.order.size());
    int xi = 0;
    for (int i = 0; i < n; ++i) if (s.order[std::size_t(i)].id == x) xi = i;
    struct Item { int dist; CombatantId id; };
    std::vector<Item> items;
    for (const auto& c : s.combatants) {
        if (c.id == x || !legendary_ready(s, c)) continue;
        int ii = -1;
        for (int i = 0; i < n; ++i) if (s.order[std::size_t(i)].id == c.id) ii = i;
        int dist = ii < 0 ? n + 1 : (ii - xi + n) % n;
        if (dist == 0) dist = n;
        items.push_back({dist, c.id});
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.dist != b.dist) return a.dist < b.dist;
        return a.id < b.id;
    });
    std::vector<CombatantId> out;
    for (const auto& it : items) out.push_back(it.id);
    return out;
}

bool open_legendary_window(EncounterState& s, CombatantId x) {
    auto q = legendary_queue(s, x);
    if (q.empty()) return false;
    s.legendary_window.x = x;
    s.legendary_window.index = 0;
    s.legendary_window.candidate = q[0];
    s.legendary_window.queue = std::move(q);
    return true;
}

void close_legendary_window(EncounterState& s) { s.legendary_window = {}; }

// True when another candidate is now the offer. False when the queue is finished (window left open for the caller to close).
bool advance_legendary_queue(EncounterState& s) {
    auto& w = s.legendary_window;
    for (std::size_t i = std::size_t(w.index) + 1; i < w.queue.size(); ++i) {
        const Combatant* c = find(s, w.queue[i]);
        if (!c || !legendary_ready(s, *c)) continue;
        w.index = uint8_t(i);
        w.candidate = c->id;
        return true;
    }
    return false;
}

// After this answer: a use re-offers the same creature while it can still pay. A pass always advances.
// The next candidate, or advance_turn once the queue is finished. An ended encounter does not advance.
void finish_legendary_offer(EncounterState& s, CombatantId who, bool reoffer, std::vector<Event>& ev) {
    check_end(s, ev);
    if (s.ended) { close_legendary_window(s); return; }
    const Combatant* c = find(s, who);
    if (reoffer && c && c->id == s.legendary_window.candidate && legendary_ready(s, *c)) return;   // D1
    if (!advance_legendary_queue(s)) {
        close_legendary_window(s);
        advance_turn(s, ev);
    }
}

// Targets named by the request, target first. Fails before any spend.
std::string_view legendary_targets(EncounterState& s, const ActionRequest& req, const SpellDef& def,
                                   std::vector<Combatant*>& T) {
    std::vector<CombatantId> ids = req.targets;
    if (req.target != 0 && std::find(ids.begin(), ids.end(), req.target) == ids.end()) ids.insert(ids.begin(), req.target);
    for (CombatantId id : ids) {
        Combatant* t = find_mut(s, id);
        if (!t || t->dead) return "bad target";
        T.push_back(t);
    }
    if (T.empty() && def.kind != SpellEffectKind::Descriptive) return "target required";
    return {};
}

// A referenced action, an inline effect, or a spell. Does not spend the turn's action or that action's usage
// or recharge. A spell requires a casting time of 1 action, spends a slot as a normal cast, and does not apply
// the bonus-action spell rule. Slow's "lost on 11+" roll is not applied: Slow does not block a legendary action.
std::string_view legendary_resolve_ref(EncounterState& s, Ctx& ctx, Combatant& a, const LegendaryOption& opt,
                                       const ActionRequest& req, std::vector<Event>& ev) {
    const SpellDef* def = spell_def(s, opt.ref_id);
    if (!def) return "legendary option: unknown action or spell";
    const bool as_spell = opt.use == LegendaryUse::Spell;
    uint8_t lvl = 0;
    if (as_spell) {
        if (def->casting_time != CastingTime::Action) return "legendary spell: casting time must be 1 action";
        if (!def->is_spell) return "legendary spell: not a spell";
        lvl = req.spell_level != 0 ? req.spell_level : def->level;
        if (def->level == 0) lvl = 0;
        if (auto why = spell_cast_resource_refusal(s, a, *def, false, lvl); !why.empty()) return why;
    }
    std::vector<Combatant*> T;
    if (auto why = legendary_targets(s, req, *def, T); !why.empty()) return why;
    if (as_spell) {
        if (!spend_slot(a, lvl)) return "no spell slot of that level";
        if (def->concentration && a.concentration_spell != 0) end_concentration(s, a.id, ev);
        const CombatantId first = T.empty() ? CombatantId(0) : T[0]->id;
        emit(ev, EventKind::SpellCast, a.id, first, int32_t(def->id), lvl);
        const bool countered = spell_cast_window(s, ctx, a, def->id, lvl, first, ev);
        if (!countered && !T.empty()) resolve_spell(s, ctx, a, *def, lvl, T, req.target_within_5ft, ev);
        emit(ev, countered ? EventKind::SpellCountered : EventKind::SpellResolved, a.id, first, int32_t(def->id), lvl);
        return {};
    }
    // §86: the non-spell path used to skip the water check and the footprint snapshot. Same refusals
    // as a normal cast, and nothing is spent (the legendary cost is taken by the caller only on success).
    if (def->requires_water && (!s.hooks.underwater || !s.hooks.underwater(s, a.id))) return "not underwater";
    if (def->zone.footprint_fixed) {
        if (def->kind != SpellEffectKind::Zone || def->zone.anchor != ZoneAnchor::Point ||
            (def->zone.shape != AreaShape::Sphere && def->zone.shape != AreaShape::Cylinder))
            return "footprint zone: point sphere or cylinder only";
        if (req.has_zone_dest || req.zone_move != 0) return "footprint zone has no destination";
        if (!s.hooks.footprint_anchor) return "footprint anchor unavailable";
        const auto fa = s.hooks.footprint_anchor(s, a.id);
        if (!fa || fa->n == 0) return "footprint anchor unavailable";
        ctx.has_footprint_anchor = true;
        ctx.footprint_x = fa->x;
        ctx.footprint_y = fa->y;
        ctx.footprint_n = fa->n;
        ctx.has_zone_dest = true;
        ctx.zone_x = fa->x;
        ctx.zone_y = fa->y;
    }
    if (!T.empty()) resolve_spell(s, ctx, a, *def, 0, T, req.target_within_5ft, ev);
    return {};
}

// C-T T2: a target larger than the attack's cap is refused before the roll. -1 means no extra cap.
static std::string_view target_too_large(const Attack& atk, const Combatant& t) {
    if (atk.target_max_size >= 0 && int(t.size) > int(atk.target_max_size)) return "target is too large";
    return {};
}

// C-D D7: a legendary use.attack runs the own-turn target refusals. A warded target is not a refusal.
// has_guess false refuses a hidden target. Nothing here spends the legendary action.
static std::string_view legendary_attack_target_refusal(const EncounterState& s, const Combatant& a, const Combatant& t,
                                                 uint8_t attack_index, bool has_guess, bool willing) {
    if (const auto why = plane_affect_refusal(a, t); !why.empty()) return why;
    if (cover_of(s, a.id, t.id, false, 0) == Cover::Total) return "target has total cover";
    if (charmed_by(s, a.id, t.id)) return "a charmed creature cannot attack its charmer";
    if (is_hidden_from(s, t.id, a.id) && !has_guess) return "target is hidden: guess its tile (has_guess)";
    if (attack_index >= a.attacks.size()) return "bad attack index";
    if (const auto why = possession_attack_refusal(a, a.attacks[attack_index]); !why.empty()) return why;
    if (const auto why = possession_target_refusal(t, nullptr); !why.empty()) return why;
    if (const auto why = target_gate_refusal(s, a, t, a.attacks[attack_index].target_requires_any, willing); !why.empty()) return why;
    if (const auto why = target_too_large(a.attacks[attack_index], t); !why.empty()) return why;
    if (attack_locked(s, a.id, attack_index, t.id)) return "that attack holds a grappled creature: it can't attack another target";
    return {};
}

enum class LegendaryWalk : uint8_t { Done, Paused, Unreachable };

// One legendary move request, walked tile by tile through the sim's legendary_step hook, or the single-step facts
// when no hook is bound (rules-only callers, and #521's vertical change). Each step that leaves a hostile's reach opens
// its own window against that step's two tiles. An interrupt stops on the last tile kept. Zones are the same per-tile
// facts a Step would use. The logged destination still re-derives the path. Phase 1.2b: Wing Attack's flight uses the
// same walk; its last entry may be the vertical change on the tile reached (no zone retile).
LegendaryWalk legendary_walk(EncounterState& s, Ctx& ctx, const ActionRequest& req, int allow, bool no_oa,
                             std::vector<Event>& events) {
    Combatant* a = find_mut(s, req.actor);
    if (!a) return LegendaryWalk::Done;
    if (s.hooks.legendary_step) {
        s.hooks.legendary_step(s, a->id, -1);
        int moved = 0;
        for (int i = 0;; ++i) {
            auto st = s.hooks.legendary_step(s, a->id, i);
            if (!st) {
                if (i == 0) return LegendaryWalk::Unreachable;
                break;
            }
            if (st->cost_ft <= 0 || moved + st->cost_ft > allow) break;
            if (!no_oa && st->leaves_reach && !leaving_reach_window(s, ctx, *a, req, events)) {
                emit(events, EventKind::MoveInterrupted, a->id, 0, st->cost_ft);
                break;
            }
            if (ctx.need) return LegendaryWalk::Paused;
            a = find_mut(s, req.actor);
            if (!a || a->dead || a->hp <= 0) break;
            moved += st->cost_ft;
            if (s.hooks.legendary_step_kept) s.hooks.legendary_step_kept(s, a->id, i);
            if (!s.zones.empty()) {
                zone_membership(s, &ctx, a->id, st->zones_entered, st->zones_left, st->zones_within, events);
                zone_changes(s, &ctx, st->zone_changes, events);
            }
            if (ctx.need) return LegendaryWalk::Paused;
            a = find_mut(s, req.actor);
            if (!a || a->dead || a->hp <= 0 || effective_speed(*a) == 0) break;
        }
        if (ctx.need) return LegendaryWalk::Paused;
        s.hooks.legendary_step(s, req.actor, -2);
        a = find_mut(s, req.actor);
        if (a && moved > 0) emit(events, EventKind::Moved, a->id, 0, moved, 0);
    } else if (!no_oa && req.leaves_reach && !leaving_reach_window(s, ctx, *a, req, events)) {
        emit(events, EventKind::MoveInterrupted, a->id, 0, req.move_ft);
    } else if (!a->dead && a->hp > 0) {
        emit(events, EventKind::Moved, a->id, 0, req.move_ft, 0);
        if (!s.zones.empty()) {
            zone_membership(s, &ctx, a->id, req.zones_entered, req.zones_left, req.zones_within, events);
            zone_changes(s, &ctx, req.zone_changes, events);
        }
    }
    return LegendaryWalk::Done;
}

StepResult legendary_action(EncounterState& s, Ctx& ctx, const ActionRequest& req) {
    if (s.legendary_window.x == 0) return fail("no legendary window");
    if (req.actor != s.legendary_window.candidate) return fail("not the creature offered a legendary action");
    Combatant* a = find_mut(s, req.actor);
    if (!a) return fail("bad combatant");
    if (req.feature_id == 0) {   // pass: spends nothing and yields the offer
        StepResult out{true, {}, {}};
        finish_legendary_offer(s, a->id, false, out.events);
        return out;
    }
    if (req.feature_id > a->legendary.size()) return fail("bad legendary option");
    const LegendaryOption opt = a->legendary[std::size_t(req.feature_id - 1)];
    if (opt.cost == 0 || opt.cost > a->la_cur) return fail("not enough legendary actions");
    if (!legendary_ready(s, *a)) return fail("cannot take a legendary action");
    // Phase 1.2b: Wing Attack's "The dragon can then fly up to half its flying speed". Optional: move_mode 1 opts in,
    // move_mode 0 (the default, and every legal_actions row) declines, and the request is the pre-1.2b one.
    const bool flight = opt.then_fly_half && req.move_mode != 0;
    if (req.alt_to != 0 && opt.use != LegendaryUse::Move && !flight) return fail("alt_to: legendary move only");
    int flight_allow = 0;
    if (flight) {   // checked before the effect, so a refused flight spends and resolves nothing
        if (req.move_mode != 1) return fail("bad move_mode");
        if (a->has(Condition::Prone)) return fail("cannot fly while prone");
        const int fly = mode_speed(s, *a, 1);
        if (fly < 0) return fail("no such speed");
        flight_allow = fly / 2;   // half the FLY speed (fly 80 -> 40), not half_speed's half of the walk speed
        if (req.move_ft <= 0) return fail("move_ft must be positive");
        if (req.move_ft > fly) return fail("not enough movement");
        if (req.move_ft > flight_allow) return fail("legendary flight exceeds half its flying speed");
    }
    StepResult out{true, {}, {}};
    if (opt.use == LegendaryUse::Attack) {
        if (opt.attack_index >= a->attacks.size()) return fail("bad legendary attack");
        Combatant* t = find_mut(s, req.target);
        if (!t || t == a || t->dead) return fail("bad target");
        if (const auto why = legendary_attack_target_refusal(s, *a, *t, opt.attack_index, req.has_guess, req.target_willing); !why.empty())
            return fail(why);
        if (is_hidden_from(s, t->id, a->id) && req.has_guess)
            ctx.guess_miss = s.hooks.guess_correct && !s.hooks.guess_correct(s, *a, *t, req.guess_x, req.guess_y);
        // C-D D7 Sanctuary: the own-turn ward, copied step for step. A refusal spends nothing.
        // A lost attack still uses the option (the spend below). The ward save is before do_attack.
        const bool warded = ward_index(s, *t, a->id) != 0;
        Combatant* ward_alt = nullptr;
        if (req.ward_alternate != 0) {
            if (!warded) return fail("ward_alternate: the target is not warded");
            const auto alts = ward_alternate_targets(s, a->id, t->id, 0, opt.attack_index);
            if (std::find(alts.begin(), alts.end(), req.ward_alternate) == alts.end())
                return fail("ward_alternate: not a legal alternate target");
            ward_alt = find_mut(s, req.ward_alternate);
        }
        bool lost = false;
        if (warded && !ward_save(s, *a, ward_index(s, *t, a->id), out.events)) {
            if (!ward_alt) lost = true;
            else t = ward_alt;
        }
        if (!lost)
            do_attack(s, ctx, *a, *t, a->attacks[opt.attack_index], req.target_within_5ft, out.events,
                      req.ranged_hostile_within_5ft || req.beyond_normal_range, 0, req.ally_near_target);
    } else if (opt.use == LegendaryUse::Check) {
        if (req.target != 0 || !req.targets.empty()) return fail("legendary check or move takes no targets");
        roll_check(s, *a, Skill::Perception, req.dc, req.check_mode, out.events);
    } else if (opt.use == LegendaryUse::Move) {
        if (req.target != 0 || !req.targets.empty()) return fail("legendary check or move takes no targets");
        const int allow = opt.half_speed ? modified_speed(s, *a) / 2 : modified_speed(s, *a);
        if (req.move_ft <= 0) return fail("move_ft must be positive");
        if (req.move_ft > allow) return fail("legendary move exceeds speed");
        // A walk leaves alt_to and move_mode at 0 and does not reach this check. A vertical fly
        // (or any non-walk mode sim selected the way a Step alt_to does) must also fit that mode's
        // speed. mode_speed is what move_allowance equals at the start of this creature's own turn;
        // a legendary action is not the current turn, so it does not read that turn's movement budget.
        if (req.alt_to != 0 || req.move_mode != 0) {
            if (req.move_mode > 4) return fail("bad move_mode");
            if (req.move_mode == 1 && a->has(Condition::Prone)) return fail("cannot fly while prone");
            const int cap = mode_speed(s, *a, req.move_mode);
            if (cap < 0) return fail("no such speed");
            if (req.move_ft > cap) return fail("not enough movement");
        }
        const LegendaryWalk w = legendary_walk(s, ctx, req, allow, opt.no_opportunity_attacks, out.events);
        if (w == LegendaryWalk::Unreachable) return fail("legendary move destination unreachable");
        if (w == LegendaryWalk::Paused) return out;
    } else if (opt.use == LegendaryUse::Action || opt.use == LegendaryUse::Effect || opt.use == LegendaryUse::Spell) {
        if (auto why = legendary_resolve_ref(s, ctx, *a, opt, req, out.events); !why.empty()) {
            if (out.events.empty()) return fail(why);
            // A spell may have ended concentration before a later failure. That path validates first.
            return fail(why);
        }
        if (flight && !ctx.need) {   // the wings beat first; then the optional flight
            const LegendaryWalk w = legendary_walk(s, ctx, req, flight_allow, false, out.events);
            if (w == LegendaryWalk::Unreachable) return fail("legendary move destination unreachable");
            if (w == LegendaryWalk::Paused) return out;
        }
    } else {
        return fail("bad legendary option");
    }
    if (ctx.need) return out;   // a reaction paused the run; attempt discards it and re-runs with the answer
    a = find_mut(s, req.actor);
    if (!a) return out;
    a->la_cur = uint8_t(a->la_cur - opt.cost);
    const CombatantId first = req.target != 0 ? req.target : (req.targets.empty() ? CombatantId(0) : req.targets[0]);
    emit(out.events, EventKind::LegendaryActionUsed, a->id, first, int32_t(req.feature_id), opt.cost, a->la_cur);
    finish_legendary_offer(s, a->id, true, out.events);
    return out;
}

// Small leftovers around the per-request core: Reckless Attack's declaration, Haste's extra action and Slow's limits.
StepResult step_impl_core(EncounterState& s, Ctx& ctx, const ActionRequest& req);
StepResult step_impl(EncounterState& s, Ctx& ctx, const ActionRequest& req) {
    s.contain_exits.clear();   // 7.2w: the exits of this step only
    s.possession_exits.clear();
    s.landed.clear();          // altitude PR4: the falls of this step only
    const bool own_turn = !s.ended && !s.order.empty() && req.actor == turn_body(s) &&
                          req.kind != ActionKind::Heal && req.kind != ActionKind::AbilityCheck &&
                          req.kind != ActionKind::EndConcentration &&
                          req.kind != ActionKind::ReactionDecision && req.kind != ActionKind::OpportunityAttack &&
                          req.kind != ActionKind::LegendaryAction;
    Combatant* a = own_turn ? find_mut(s, req.actor) : nullptr;
    if (req.jump_ft != 0 && req.kind != ActionKind::Move) return fail("jump_ft: Move only");   // B8: never an ignored flag
    if (req.jump_kind > 2) return fail("bad jump_kind");
    if (req.jump_kind != 0 && req.kind != ActionKind::Move) return fail("jump_kind: Move only");
    if ((req.forced_feet != 0 || req.teleport_feet != 0 || req.has_teleport_dest) && req.kind != ActionKind::CastSpell)
        return fail("forced_feet / teleport: CastSpell only");
    if ((req.has_zone_dest || req.zone_move != 0 || req.zone_move_ft != 0 || !req.zone_excluded.empty() || req.has_zone_end ||
         req.zone_side != 0 || req.zone_ring) && req.kind != ActionKind::CastSpell)
        return fail("zone fields: CastSpell only");
    if (req.form_archetype != 0 && req.kind != ActionKind::CastSpell && req.kind != ActionKind::UseFeature)
        return fail("form_archetype: UseFeature or CastSpell only");
    if (!a || a->dead || req.kind == ActionKind::EndTurn) {
        if (req.haste_action) return fail("haste_action: not a turn action");
        if (req.reckless) return fail("reckless: Attack only");
        return step_impl_core(s, ctx, req);
    }
    if (req.reckless) {   // Reckless Attack: declared with the first attack of the turn
        if (req.kind != ActionKind::Attack || req.as_bonus_action || req.special != 0) return fail("reckless: Attack only");
        if (!a->reckless_attack) return fail("no Reckless Attack");
        if (a->reckless_active || s.budget.attacks_used_mask != 0 || s.budget.sequence != 0 || !s.budget.action)
            return fail("reckless: only on the first attack of the turn");
    }
    const bool slowed = !s.modifiers.empty() && has_marker(s, a->id, ModStat::Slow);
    if (slowed && req.kind == ActionKind::Attack && s.budget.slow_attacked) return fail("slowed: one attack per turn");
    const TurnBudget saved = s.budget;
    if (req.haste_action) {   // Haste: one weapon attack, Dash, Disengage or Hide, beside the action
        if (!s.budget.haste_action) return fail("no Haste action");
        const bool ok_kind = (req.kind == ActionKind::Attack && req.multiattack == 0 && req.special == 0 && req.bonus_option == 0) ||
                             req.kind == ActionKind::Dash || req.kind == ActionKind::Disengage || req.kind == ActionKind::Hide;
        if (!ok_kind || req.as_bonus_action) return fail("haste_action: Attack (one weapon attack), Dash, Disengage or Hide");
        s.budget.action = true; s.budget.extra_actions = 0; s.budget.attacks_remaining = 0;   // restored after
        s.budget.sequence = 0; s.budget.sequence_pos = 0;
    }
    const bool was_reckless = a->reckless_active;
    if (req.reckless) a->reckless_active = true;   // before the roll: this attack has advantage too
    StepResult r = step_impl_core(s, ctx, req);
    if (r.ok) {   // 7.2zi: a successful step rechecks bond distance (one step after positions change)
        std::vector<Event> ended;
        end_distant_bonds(s, ended);
        r.events.insert(r.events.end(), ended.begin(), ended.end());
    }
    a = find_mut(s, req.actor);
    if (!r.ok) {
        s.budget = saved;
        s.runup_broken = false;
        if (a) a->reckless_active = was_reckless;
        return r;
    }
    // Phase 2: an action, a bonus action, or standing up by the jumper breaks a running start.
    // A Move updates the run-up itself. EndTurn replaces the budget. Heal, AbilityCheck and
    // EndConcentration are not own_turn. GazeResponse and AppearanceResponse are turn-start
    // answers, not actions. A reaction does not reach here.
    if (own_turn && req.kind != ActionKind::Move && req.kind != ActionKind::EndTurn &&
        req.kind != ActionKind::GazeResponse && req.kind != ActionKind::AppearanceResponse) {
        s.budget.runup_ft = 0;
        s.budget.jump_leg = 0;
        s.budget.jump_leg_ft = 0;
        s.budget.jump_leg_running = false;
        s.runup_broken = false;
    }
    if (req.haste_action) {   // the extra action is spent; the creature's own action, surges and attack sequence are as before
        s.budget.action = saved.action; s.budget.extra_actions = saved.extra_actions;
        s.budget.attacks_remaining = saved.attacks_remaining; s.budget.sequence = saved.sequence;
        s.budget.sequence_pos = saved.sequence_pos; s.budget.attacks_used_mask = saved.attacks_used_mask;
        s.budget.haste_action = false;
    }
    if (slowed && a && !a->dead && turn_body(s) == a->id) {   // Slow: an action or a bonus action, not both; one attack
        if ((saved.action && !s.budget.action) || (saved.bonus_action && !s.budget.bonus_action) ||
            (saved.haste_action && !s.budget.haste_action)) {
            s.budget.action = false; s.budget.bonus_action = false; s.budget.extra_actions = 0; s.budget.haste_action = false;
        }
        if (req.kind == ActionKind::Attack) {
            s.budget.slow_attacked = true; s.budget.attacks_remaining = 0; s.budget.sequence = 0; s.budget.sequence_pos = 0;
            s.budget.bonus_attack_grant = 0; s.budget.bonus_attack_target = 0;
            s.budget.bonus_option = 0; s.budget.bonus_remaining = 0;
        }
    }
    return r;
}

StepResult step_impl_core(EncounterState& s, Ctx& ctx, const ActionRequest& req) {
    if (s.ended) return fail("encounter ended");
    if (s.order.empty()) return fail("no combatants");
    // Opportunity attacks are offered through LeavingReach reaction windows (Move.leaves_reach).
    if (req.kind == ActionKind::OpportunityAttack)
        return fail("opportunity attacks come from LeavingReach reaction windows");

    if (req.kind == ActionKind::Heal) {   // any time; from spells, potions, features
        Combatant* t = find_mut(s, req.target);
        if (!t) return fail("bad target");
        if (t->dead) return fail("target is dead");
        if (req.amount <= 0) return fail("amount must be positive");
        StepResult out{true, {}, {}};
        bool was_unconscious = t->has(Condition::Unconscious);
        auto h = heal_hp(s, *t, req.amount);
        commit_healing(*t, h);
        emit(out.events, EventKind::Healed, 0, t->id, h.healed, h.hp_after, h.from_zero);
        if (h.from_zero && was_unconscious)
            emit(out.events, EventKind::ConditionRemoved, t->id, 0, int32_t(Condition::Unconscious));
        check_end(s, out.events);
        return out;
    }
    if (req.kind == ActionKind::AbilityCheck) {   // any time; content/sim driven
        Combatant* c = find_mut(s, req.actor);
        if (!c || c->dead) return fail("bad combatant");
        StepResult out{true, {}, {}};
        RollMode mode = req.check_mode;
        if (req.skill == Skill::Perception && req.perception_senses != 0) {   // Keen Senses (§30)
            uint8_t relies = req.perception_senses;
            if (c->has(Condition::Deafened)) relies = uint8_t(relies & ~uint8_t(kKeenHearing));
            int penalty = 0;
            bool sight_works = (relies & kKeenSight) != 0;   // no subject: a named sight check is treated as sight working
            if (req.target != 0) {
                const Sight v = sight(s, c->id, req.target);   // no hook: Sight{} (everyone sees everyone)
                penalty = passive_sight_penalty(v, c->sunlight_sensitive);
                sight_works = v.sense == Sense::Sight;
            } else if (c->sunlight_sensitive && (relies & kKeenSight) != 0) {
                if (sunlight_disadvantage(true, sight(s, c->id, c->id))) penalty = -5;   // §73: no subject, so its own tile says whether it is in sunlight
            }
            const KeenPerception kp = keen_perception(c->keen_senses, relies, penalty, sight_works);
            mode = combine_modes(mode == RollMode::Advantage || kp.mode == RollMode::Advantage,
                                 mode == RollMode::Disadvantage || kp.mode == RollMode::Disadvantage);
        }
        roll_check(s, *c, req.skill, req.dc, mode, out.events);
        return out;
    }
    if (req.kind == ActionKind::EndConcentration) {   // any time; no action, bonus action, or reaction (SRD concentration)
        Combatant* c = find_mut(s, req.actor);
        if (!c || c->dead) return fail("bad combatant");
        if (c->concentration_spell == 0) return fail("not concentrating");
        StepResult out{true, {}, {}};
        end_concentration(s, c->id, out.events);
        check_end(s, out.events);
        return out;
    }
    if (req.kind == ActionKind::ReactionDecision) return fail("no pending reaction decision");
    if (req.kind == ActionKind::LegendaryAction) return legendary_action(s, ctx, req);   // any time the window is open

    {
        const CombatantId slot = current_actor(s);
        const CombatantId acting = turn_body(s);
        const Combatant* slot_c = find(s, slot);
        if (req.actor != slot && req.actor != acting) return fail("not this combatant's turn");
        // The ghost's own actions are not available. EndTurn stays on the ghost so the body's
        // end-of-turn bookkeeping does not run twice. Revert on the ghost ends the possession.
        if (slot_c && slot_c->possessing != 0 && req.actor == slot &&
            req.kind != ActionKind::EndTurn && req.kind != ActionKind::Revert)
            return fail("possessing: the ghost uses the body's statistics");
        if (slot_c && slot_c->possessing != 0 && req.actor == acting && req.kind == ActionKind::EndTurn)
            return fail("not this combatant's turn");
        // The body's own slot is bookkeeping: only EndTurn.
        if (slot_c && slot_c->possessed_by != 0 && req.kind != ActionKind::EndTurn)
            return fail("possessed: no control of its body");
    }
    Combatant& a = *find_mut(s, req.actor);
    if (a.dead && req.kind != ActionKind::EndTurn) return fail("actor is down");
    // §93: Misty Escape leaves the creature at 0 HP in mist. It can still move. Revert stays refused below.
    if (a.hp <= 0 && req.kind != ActionKind::EndTurn &&
        !(a.form_cant_revert_at_zero && req.kind == ActionKind::Move))
        return fail("actor is down");
    if (req.kind == ActionKind::GazeResponse) return gaze_response(s, a, req);   // Petrifying Gaze (7.2p): also while surprised
    if (s.budget.gaze_pending) return fail("gaze pending: answer with GazeResponse first");
    if (req.kind == ActionKind::AppearanceResponse) return appearance_response(s, a, req);   // B15: also while surprised
    if (s.budget.appearance_pending) return fail("appearance pending: answer with AppearanceResponse first");
    if (a.surprised && req.kind != ActionKind::EndTurn) return fail("surprised: can only end the turn");
    if (req.kind != ActionKind::CommandSummons && (req.command != 0 || !req.command_ids.empty()))
        return fail("command: CommandSummons only");
    if (req.kind != ActionKind::Attack && req.familiar_id != 0) return fail("familiar_id: Attack only");
    if (req.kind != ActionKind::CastSpell && (!req.summon_archetypes.empty() || !req.summon_ids.empty() ||
                                              (!req.summon_tiles.empty() && req.kind != ActionKind::SummonWeaponAttack)))
        return fail("summon: not a summon spell");
    // R-G12 PR 3 (SRD Find Familiar): a familiar never attacks on its own turn; Pact of the Chain's trade is its only attack
    if (a.summoner != 0 && a.summon_control == uint8_t(SummonControl::Telepathic) && req.kind == ActionKind::Attack)
        return fail("familiar_attack: a familiar cannot attack on its own turn");
    // R-G12 PR 2 (D4): an uncommanded (or told to defend) summon that takes commands only Dodges: SRD "it defends itself"
    if (awaits_command(a) && req.kind != ActionKind::EndTurn && req.kind != ActionKind::Dodge)
        return fail("summon not commanded: Dodge only");
    if (const char* why = control_refuses(s, a, req)) return fail(why);   // 7.2v control conditions
    if (a.form_no_actions && req.kind != ActionKind::Move && req.kind != ActionKind::Revert && req.kind != ActionKind::EndTurn)
        return fail("this form can take no actions");
    TurnBudget b = s.budget;               // mutate a copy; commit only on success
    StepResult out{true, {}, {}};

    // Target of a dying-creature action (Stabilize / Spare the Dying).
    auto dying_target = [&](Combatant*& t) -> std::string_view {
        t = find_mut(s, req.target);
        if (!t || t == &a) return "bad target";
        if (!is_dying(*t)) return "target is not dying";
        return {};
    };

    switch (req.kind) {
    case ActionKind::EndTurn:
        if (!s.zones.empty() && !a.dead) zone_turn_triggers(s, &ctx, a.id, ZoneTrigger::EndTurn, out.events);   // R-G11
        repeat_saves(s, a.id, RepeatSave::EndOfTurn, out.events);
        if (!s.effects.empty()) regurgitation(s, out.events);   // 7.2w: end of this turn
        if (!s.modifiers.empty()) repeat_modifier_saves(s, a.id, out.events);   // Slow
        if (!s.modifiers.empty()) ends_early_turn_end(s, a.id, out.events);   // 7.2z Rage
        tick_effects_turn_end(s, a.id, out.events);
        if (!a.dead && !a.triggers.empty()) {   // turn_end triggers
            TrigCtx x;
            run_event_triggers(s, a, a, TriggerOn::TurnEnd, x, out.events, nullptr, &ctx);
        }
        emit(out.events, EventKind::TurnEnded, a.id);
        a.commanded = 0;   // R-G12 PR 2: a command lasts for the summon's one turn
        a.surprised = false;   // R-G16: surprise ends with the creature's first turn
        if (a.lethargy == 2) a.lethargy = 0;   // Haste lethargy lasts until after this turn
        // Legendary window (D5): after every end-of-turn effect, TurnEnded and the surprise clear, before advance_turn.
        // No window after this creature's own turn (it is X). None opens once the encounter has already ended.
        if (!s.ended && open_legendary_window(s, a.id)) return out;
        advance_turn(s, out.events);
        return out;
    case ActionKind::Move: {
        if (req.move_ft <= 0) return fail("move_ft must be positive");
        // C-T T8: inside a dead swallower, only a Move that spends exit_ft is an exit. The tile is sim's (TP2).
        // Any other move is refused before the budget check. A short budget then fails as any other move.
        std::optional<std::size_t> corpse;
        for (std::size_t i = 0; i < s.effects.size(); ++i) {
            const ActiveSpellEffect& e = s.effects[i];
            if (e.contain != 2 || e.target != a.id || e.contain_exit_ft == 0 || !e.no_condition) continue;
            const Combatant* box = find(s, e.caster);
            if (box && !box->dead) continue;
            corpse = i;
            break;
        }
        if (corpse && req.move_ft != int(s.effects[*corpse].contain_exit_ft))
            return fail("inside a corpse: exit with exit_ft of movement");
        int cost = req.move_ft * (a.has(Condition::Prone) ? 2 : 1);   // crawling
        if (drags_grappled(s, a)) cost *= 2;                           // SRD: half speed while moving a grappled creature
        if (req.move_mode > 4) return fail("bad move_mode");
        // jump_kind 0 keeps the B8 label: feet of this step, not a speed, no Strength check.
        // jump_kind 1 / 2 is a checked long / high jump. The cost is still move_ft (the feet cleared).
        bool jump_cont = false, jump_running = false;
        if (req.jump_kind == 0 && req.jump_ft != 0) {
            if (req.jump_ft % 5 != 0) return fail("jump_ft: a multiple of 5");
            if (req.move_tiles == 0 || req.jump_ft > uint16_t(5 * req.move_tiles)) return fail("jump_ft exceeds this step");
            if (a.has(Condition::Prone)) return fail("cannot jump while prone");
        } else if (req.jump_kind != 0) {
            if (a.has(Condition::Prone)) return fail("cannot jump while prone");
            if (req.move_mode != 0) return fail("jump: on foot only");
            if (req.alt_to != 0) return fail("jump does not change altitude");
            if (req.jump_ft == 0 || req.jump_ft % 5 != 0) return fail("jump_ft: a multiple of 5");
            if (req.jump_kind == 1) {
                if (req.move_tiles == 0 || req.jump_ft > uint16_t(5 * req.move_tiles)) return fail("jump_ft exceeds this step");
                if (req.move_ft != int(req.jump_ft)) return fail("jump costs the feet it clears");
            } else {
                if (req.move_tiles != 0) return fail("high jump stays on its tile");
                if (req.move_ft != int(req.jump_ft)) return fail("high jump costs the feet it clears");
            }
            // Later tiles of one long jump share the leg the first tile opened.
            // A high jump is one complete hop. It never continues a previous leg,
            // so each hop is checked against its own limit and the movement left.
            jump_cont = req.jump_kind == 1 && b.jump_leg == 1;
            jump_running = jump_cont ? b.jump_leg_running : b.runup_ft >= 10;
            const int raw = req.jump_kind == 1 ? long_jump_limit_ft(a, jump_running) : high_jump_limit_ft(a, jump_running);
            const int used = jump_cont ? int(b.jump_leg_ft) : 0;
            if (used + int(req.jump_ft) > jump_usable_ft(raw))
                return fail(req.jump_kind == 1 ? "jump exceeds long jump distance" : "jump exceeds high jump distance");
        }
        if (req.move_mode != 0) {   // feat/move-modes: fly / swim / climb / burrow speed; the shared budget may go below 0
            const int allow = move_allowance(s, a, req.move_mode);
            if (allow < 0) return fail("no such speed");
            if (req.move_mode == 1 && a.has(Condition::Prone)) return fail("cannot fly while prone");
            if (cost > allow) return fail("not enough movement");
        } else if (cost > b.movement_ft) return fail("not enough movement");
        // Pause before leaving reach; opportunity attacks may stop the move.
        if (req.leaves_reach && !leaving_reach_window(s, ctx, a, req, out.events)) {
            if (s.runup_broken) s.runup_broken = false;   // a shove already cleared the live run-up
            emit(out.events, EventKind::MoveInterrupted, a.id, 0, req.move_ft);
            check_end(s, out.events);
            return out;
        }
        const bool runup_broke = s.runup_broken;
        s.runup_broken = false;
        if (runup_broke) {
            b.runup_ft = 0;
            b.jump_leg = 0;
            b.jump_leg_ft = 0;
            b.jump_leg_running = false;
            jump_cont = false;
            jump_running = false;
        }
        b.movement_ft = int16_t(b.movement_ft - cost);
        b.moved_ft = uint16_t(b.moved_ft + 5 * req.move_tiles);   // only a completed move counts
        if (req.jump_ft != 0)   // B8: only a completed own-turn jump. An interrupted move returned above.
            b.jumped_ft = uint16_t(std::min(65535, int(b.jumped_ft) + int(req.jump_ft)));
        if (req.jump_kind != 0 && !runup_broke) {
            b.jump_leg = req.jump_kind;
            b.jump_leg_running = jump_running;
            b.jump_leg_ft = uint16_t((jump_cont ? b.jump_leg_ft : 0) + req.jump_ft);
            b.runup_ft = 0;   // the jump consumes the run-up; later tiles of this jump keep jump_leg
        } else if (req.jump_kind != 0) {
            // The break already forced this step to be standing. Record that standing leg so the
            // next tile of the same jump accumulates, instead of starting another fresh 5 ft.
            b.jump_leg = req.jump_kind;
            b.jump_leg_running = false;
            b.jump_leg_ft = req.jump_ft;
            b.runup_ft = 0;
        } else if (req.move_mode == 0 && req.alt_to == 0 && req.jump_ft == 0 && !a.has(Condition::Prone) &&
                   req.move_tiles > 0) {
            b.runup_ft = uint16_t(std::min(65535, int(b.runup_ft) + 5 * int(req.move_tiles)));
            b.jump_leg = 0;
            b.jump_leg_ft = 0;
            b.jump_leg_running = false;
        } else {
            b.runup_ft = 0;   // fly, swim, climb, burrow, crawl, a vertical move, or a legacy jump label
            b.jump_leg = 0;
            b.jump_leg_ft = 0;
            b.jump_leg_running = false;
        }
        if (req.squeeze == 1) a.squeezing = true;    // SRD Squeezing (sim fact)
        else if (req.squeeze == 2) a.squeezing = false;
        s.budget = b;
        emit(out.events, EventKind::Moved, a.id, 0, req.move_ft, b.movement_ft, req.jump_kind != 0 ? kMovedJump : 0);
        // Re-find: an opportunity attack on the way out can insert or drop an earlier effect.
        if (corpse) {
            corpse.reset();
            for (std::size_t i = 0; i < s.effects.size(); ++i) {
                const ActiveSpellEffect& e = s.effects[i];
                if (e.contain != 2 || e.target != a.id || e.contain_exit_ft == 0 || !e.no_condition) continue;
                const Combatant* box = find(s, e.caster);
                if (box && !box->dead) continue;
                corpse = i;
                break;
            }
        }
        if (corpse) {
            // C-T T8: the exit costs exit_ft. Blinded owned by the swallow ends. The creature lands prone.
            // Kind 4 is rules output, not an event. Sim places the logged tile in TP2.
            const CombatantId box = s.effects[*corpse].caster, who = s.effects[*corpse].target;
            end_effect(s, *corpse, out.events);
            Combatant* t = find_mut(s, who);
            if (t && !t->dead && !t->has(Condition::Prone) && !(t->condition_immunities & bit(Condition::Prone))) {
                add_condition(*t, Condition::Prone);
                emit(out.events, EventKind::ConditionAdded, who, 0, int32_t(Condition::Prone));
            }
            s.contain_exits.push_back({box, who, 4});
        }
        if (!s.zones.empty()) {   // R-G11: the step's zone membership (sim's facts), then other creatures' changes (aura move)
            zone_membership(s, &ctx, a.id, req.zones_entered, req.zones_left, req.zones_within, out.events);
            zone_changes(s, &ctx, req.zone_changes, out.events);
        }
        check_end(s, out.events);
        return out;
    }
    case ActionKind::CastSpell: {
        if (req.spell_id == 0) return fail("spell_id required");
        const SpellDef* def = spell_def(s, req.spell_id);
        // An id with no definition is an opaque spell (the SpellCast window). Armor and the
        // possession spell refusal apply to spells only. A non-spell save action proceeds.
        if ((!def || def->is_spell) && nonproficient_armor(a))
            return fail("can't cast spells in armor you aren't proficient with");
        if (a.possessed_by != 0 && (!def || def->is_spell))
            return fail("possessed: the body's spells are not available");
        if (a.possessed_by != 0 && def && possession_feature_blocked(a, def->id))
            return fail("possessed: class features are not available");
        // Change Shape own-actions gate (R-a). Keyed on the list, not on a.form: the list holds only this
        // creature's save-action spell ids and its non-Change-Shape feature ids. A real spell is not on it.
        if (def && std::find(a.form_blocked_features.begin(), a.form_blocked_features.end(), def->id) != a.form_blocked_features.end())
            return fail("feature not usable in this form");
        if (a.form == FormKind::Polymorph || a.form == FormKind::WildShape) return fail("cannot cast spells in this form");   // R-G12
        if ((!def || def->is_spell) && std::any_of(s.modifiers.begin(), s.modifiers.end(), [&](const ActiveModifier& m) {
                return !m.possession_held && m.target == a.id && (m.spec.blocks & 1); }))
            return fail("cannot cast spells while this effect lasts (blocks casting)");   // 7.2z Rage
        if (def) { SaveFromGuard g(a.id); return cast_spell(s, ctx, a, b, *def, req); }   // 7.2z: the save's source (Danger Sense)
        if (req.innate) return fail("innate spells must be in the spell book");
        // Opaque spell (not in the SpellBook): only the SpellCast window; sim/content resolve it.
        if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        emit(out.events, EventKind::SpellCast, a.id, req.target, int32_t(req.spell_id), req.spell_level);
        bool countered = spell_cast_window(s, ctx, a, req.spell_id, req.spell_level, req.target, out.events);
        emit(out.events, countered ? EventKind::SpellCountered : EventKind::SpellResolved, a.id, req.target,
             int32_t(req.spell_id), req.spell_level);
        check_end(s, out.events);
        return out;
    }
    case ActionKind::UseFeature: {
        if (req.feature_id == 0) return fail("feature_id required");
        FeatureUses* fu = nullptr;
        for (auto& f : s.features) if (f.actor == a.id && f.feature_id == req.feature_id) fu = &f;
        if (fu && fu->max > 0 && fu->used >= fu->max) return fail("feature has no uses left");
        if (a.possessed_by != 0 &&
            std::find(a.possession_blocked_features.begin(), a.possession_blocked_features.end(), req.feature_id) !=
                a.possession_blocked_features.end())
            return fail("possessed: class features are not available");
        if (a.form != FormKind::None && std::find(a.form_blocked_features.begin(), a.form_blocked_features.end(), req.feature_id) !=
                                            a.form_blocked_features.end())
            return fail("feature not usable in this form");   // R-G12 (D7): the form is not physically capable
        std::optional<FeatureSpec> fs;
        if (s.hooks.feature_spec) fs = s.hooks.feature_spec(s, a, req.feature_id);
        std::optional<FormStats> form_stats;   // R-G12: a transform feature (Wild Shape, shapechanger)
        // B4: hybrid -> wolf is one action of the same Shapechanger feature. Any other form still refuses.
        const bool switch_shape = fs && fs->form == uint8_t(FormKind::Shapechanger) && a.form == FormKind::Shapechanger &&
                                  a.form_source == req.feature_id;
        if (fs && fs->form != 0) {
            if (fs->form != uint8_t(FormKind::WildShape) && fs->form != uint8_t(FormKind::Shapechanger))
                return fail("feature form: 2 (Wild Shape) or 3 (shapechanger)");
            if (switch_shape && a.form_archetype == req.form_archetype) return fail("already in that form");
            if (a.form != FormKind::None && !switch_shape) return fail("already transformed");
            if (is_incapacitated(a)) return fail("incapacitated");
            // B7: Moonbeam. Refused while any locking zone still exists and the creature is still in it
            // (no zone_contains hook: the lock stands). Leaving and zone end drop that zone themselves.
            if (held_in_form_lock(s, a))
                return fail("can't assume a different form until you leave the light");
            if (s.hooks.shape_refused && s.hooks.shape_refused(s, a))
                return fail("can't change shape in sunlight");
            if (req.form_archetype == 0) return fail("form_archetype required");
            if (fs->form_choices != 0 && req.form_archetype > fs->form_choices) return fail("bad form_archetype");
            if (s.hooks.build_form) form_stats = s.hooks.build_form(s, a, FormKind(fs->form), req.feature_id, uint8_t(req.form_archetype - 1));
            if (!form_stats || (fs->form == uint8_t(FormKind::WildShape) && form_stats->hp_max <= 0)) return fail("form not available");
        } else if (req.form_archetype != 0) {
            return fail("form_archetype: not a transform feature");
        }
        bool binds = false;   // 7.2y: a wielded-scope modifier needs the weapon (attack_index) now, before any state changes
        if (s.hooks.feature_modifiers)
            for (const ModifierSpec& m : s.hooks.feature_modifiers(s, a, req.feature_id)) binds = binds || m.weapon_scope == 1;
        if (binds && (req.attack_index >= a.attacks.size() || a.attacks[req.attack_index].ranged ||
                      a.has(Condition::Unconscious)))
            return fail("feature: wield a weapon (attack_index) to bind it");
        if (s.hooks.feature_modifiers)   // 7.2za Bardic Inspiration: an ally other than the user, in range, who can hear
            for (const ModifierSpec& m : s.hooks.feature_modifiers(s, a, req.feature_id)) {
                if (m.stat != ModStat::HeldDie) continue;
                const Combatant* h = req.target != 0 ? find(s, req.target) : nullptr;
                if (!h || h->dead || h->id == a.id || side_of(s, *h) != side_of(s, a)) return fail("held die: target an ally other than yourself");
                if (h->has(Condition::Deafened)) return fail("held die: the target can't hear you");
                if (m.range_ft != 0 && s.hooks.targets_within && !s.hooks.targets_within(s, {a.id, h->id}, int(m.range_ft)))
                    return fail("held die: target out of range");
            }
        uint16_t pool_spend = 0;
        Combatant* heal_to = nullptr;
        if (fs && fs->pool != 0) {   // validate everything before any state changes
            if (!find_pool(s, a.id, fs->pool)) return fail("no such resource");
            if (fs->heal_pool) {
                if (req.amount <= 0) return fail("amount required");
                heal_to = req.target == 0 ? &a : find_mut(s, req.target);
                if (!heal_to || heal_to->dead) return fail("bad target");
                pool_spend = uint16_t(req.amount);
            } else {
                pool_spend = fs->pool_cost ? fs->pool_cost : uint16_t(1);
            }
            if (!can_spend(s, a.id, fs->pool, pool_spend)) return fail("not enough resource");
        }
        if (fs && fs->split_pool > 0) {   // 7.2zd Preserve Life: the whole split is checked before anything changes
            if (req.heal_split.empty()) return fail("heal_split required");
            const HealSplitCheck hc = check_heal_split(s, a, *fs, req.heal_split);
            if (hc.index >= 0) return fail(heal_split_reason_text(hc.reason));
        } else if (!req.heal_split.empty()) {
            return fail("heal_split: not a split heal feature");
        }
        const uint8_t cost = fs ? fs->cost : uint8_t(0);
        if (cost == 4) {
            // free: no action economy
        } else if (cost == 3) {
            if (!b.reaction) return fail("no reaction available");
            b.reaction = false;
        } else if (cost == 2 || (cost == 0 && req.as_bonus_action)) {
            if (!b.bonus_action) return fail("no bonus action available");
            b.bonus_action = false;
        } else if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        if (fs) b.extra_actions = uint8_t(std::min<int>(255, int(b.extra_actions) + int(fs->grant_actions)));
        s.budget = b;
        if (fu && fu->max > 0) ++fu->used;
        emit(out.events, EventKind::FeatureUsed, a.id, 0, int32_t(req.feature_id), req.as_bonus_action ? 1 : 0);
        if (form_stats && switch_shape) form_reverted(a, 3, 0, out.events);   // B4: Reverted b = 3, then Transformed
        if (form_stats && apply_form(a, FormKind(fs->form), *form_stats)) {   // R-G12: Transformed after FeatureUsed
            a.form_source = req.feature_id; a.form_caster = 0; a.form_archetype = req.form_archetype;
            a.form_end_round = fs->form_rounds != 0 ? uint32_t(s.round) + fs->form_rounds : 0u;
            ++s.transforms;
            emit(out.events, EventKind::Transformed, a.id, 0, int32_t(req.feature_id), int32_t(req.form_archetype - 1), int32_t(fs->form));
        }
        if (pool_spend > 0 && spend_pool(s, a.id, fs->pool, pool_spend))
            emit(out.events, EventKind::ResourceSpent, a.id, 0, int32_t(fs->pool), pool_spend, find_pool(s, a.id, fs->pool)->cur);
        if (heal_to) {   // Lay on Hands: the spent amount is the healing
            auto h = heal_hp(s, *heal_to, int16_t(pool_spend));
            commit_healing(*heal_to, h);
            emit(out.events, EventKind::Healed, a.id, heal_to->id, h.healed, h.hp_after, h.from_zero);
        }
        if (fs && fs->split_pool > 0)   // 7.2zd Preserve Life: in the split's order
            for (const HealShare& sh : req.heal_split) {
                Combatant* to = find_mut(s, sh.target);
                const bool was_unconscious = to->has(Condition::Unconscious);
                auto h = heal_hp(s, *to, sh.amount);
                commit_healing(*to, h);
                emit(out.events, EventKind::Healed, a.id, to->id, h.healed, h.hp_after, h.from_zero);
                if (h.from_zero && was_unconscious) emit(out.events, EventKind::ConditionRemoved, to->id, 0, int32_t(Condition::Unconscious));
            }
        if (s.hooks.feature_modifiers) {   // Rage, Bardic Inspiration token, Leadership (row 12)
            for (ModifierSpec m : s.hooks.feature_modifiers(s, a, req.feature_id)) {
                if (m.source == 0) m.source = req.feature_id;
                std::vector<CombatantId> to;
                if (m.applies_to == ModAppliesTo::Self) to.push_back(a.id);
                else if (m.applies_to == ModAppliesTo::Target) { if (req.target != 0) to.push_back(req.target); }
                else if (m.applies_to == ModAppliesTo::Attackers) to.push_back(req.target != 0 ? req.target : a.id);   // 7.2zd: on the protected creature
                else if (s.hooks.area_targets) {
                    SpellDef area; area.area = AreaShape::Sphere; area.area_size_ft = 30;
                    for (CombatantId id : s.hooks.area_targets(s, a, area)) {
                        const Combatant* c = find(s, id);
                        if (c && !c->dead && c->id != a.id && side_of(s, *c) == side_of(s, a)) to.push_back(id);
                    }
                }
                for (CombatantId id : to) {
                    const bool put = apply_modifier(s, a.id, id, m, out.events);
                    if (put && m.weapon_scope == 1 && m.stat != ModStat::TempHp && !s.modifiers.empty() && id == a.id)
                        s.modifiers.back().weapon = uint8_t(req.attack_index + 1);   // 7.2y: bound to the wielded weapon
                }
            }
        }
        if (req.heal_dice.count > 0 || req.heal_dice.bonus > 0) {
            int amount = roll_dice(s.rng, req.heal_dice, false);
            if (amount > 0) {
                auto h = heal_hp(s, a, int16_t(amount));
                commit_healing(a, h);
                emit(out.events, EventKind::Healed, a.id, a.id, h.healed, h.hp_after, h.from_zero);
            }
        }
        check_end(s, out.events);
        return out;
    }
    case ActionKind::SummonWeaponAttack: {   // R-G12 PR 3 (D3): bonus action: the weapon moves (sim) and attacks
        ActiveSummonWeapon* w = nullptr;
        for (auto& x : s.summon_weapons) if (x.owner == a.id && x.spell_id == req.spell_id) { w = &x; break; }
        if (!w) return fail("spiritual weapon: none active");
        if (w->held && !req.summon_tiles.empty()) return fail("summon_weapon: held does not move");   // 7.2zh
        if (req.summon_tiles.size() > 1) return fail("spiritual weapon: one tile");
        if (is_incapacitated(a)) return fail("incapacitated");
        if (w->held) {
            if (!b.action && b.extra_actions == 0) return fail("no action available");
        } else if (!b.bonus_action) return fail("no bonus action available");
        Combatant* t = find_mut(s, req.target);
        if (!t || t == &a) return fail("bad target");
        if (t->dead) return fail("target is dead");
        if (const auto why = plane_affect_refusal(a, *t); !why.empty()) return fail(why);
        const SpellDef* def = spell_def(s, w->spell_id);
        if (!def) return fail("unknown spell");
        const uint8_t lvl = w->slot_level;
        {   // 7.2t: from the tile it attacks from (after the move), before anything is spent. A held blade uses the caster.
            const bool mv = !w->held && !req.summon_tiles.empty();
            const bool ho = mv || (!w->held && w->has_tile);
            const int32_t ox = mv ? req.summon_tiles[0].x : w->tile_x, oy = mv ? req.summon_tiles[0].y : w->tile_y;
            if (cover_of(s, a.id, t->id, false, def->id, ho, ox, oy) == Cover::Total) return fail("target has total cover");
        }
        if (!w->held && !req.summon_tiles.empty()) { w->has_tile = true; w->tile_x = req.summon_tiles[0].x; w->tile_y = req.summon_tiles[0].y; }
        if (w->held) {
            if (!spend_action(b, a, ActionKind::SummonWeaponAttack, false)) return fail("no action available");
        } else b.bonus_action = false;
        s.budget = b;
        summon_weapon_attack(s, ctx, a, *def, lvl, *t, out.events);
        check_end(s, out.events);
        return out;
    }
    case ActionKind::CommandSummons: {   // R-G12 PR 2: verbal (conjure) / telepathic: free; Animate Dead: the bonus action
        if (req.command != 1 && req.command != 2) return fail("command: 1 act or 2 defend");
        if (is_incapacitated(a)) return fail("incapacitated");
        std::vector<Combatant*> to;
        if (req.command_ids.empty()) {
            for (auto& c : s.combatants)
                if (c.summoner == a.id && !c.gone && c.summon_control != uint8_t(SummonControl::None)) to.push_back(&c);
        } else {
            for (std::size_t i = 0; i < req.command_ids.size(); ++i) {
                Combatant* c = find_mut(s, req.command_ids[i]);
                if (!c || c->summoner != a.id || c->gone) return fail("command: not your summon");
                if (c->summon_control == uint8_t(SummonControl::None)) return fail("command: it takes no commands");
                for (std::size_t j = 0; j < i; ++j) if (req.command_ids[j] == req.command_ids[i]) return fail("command: duplicate id");
                to.push_back(c);
            }
        }
        if (to.empty()) return fail("command: no summons to command");
        const bool costs = std::any_of(to.begin(), to.end(), [](const Combatant* c) {
            return c->summon_control == uint8_t(SummonControl::BonusAction); });
        if (costs) {
            if (!b.bonus_action) return fail("no bonus action available");
            b.bonus_action = false;
        }
        s.budget = b;
        for (Combatant* c : to) c->commanded = req.command;
        if (req.command_ids.empty()) emit(out.events, EventKind::Commanded, a.id, 0, req.command);
        else for (Combatant* c : to) emit(out.events, EventKind::Commanded, a.id, c->id, req.command);
        return out;
    }
    case ActionKind::Revert: {   // R-G12: Wild Shape: a bonus action; shapechanger: an action; Polymorph: not by choice
        // Possession: the possessor's Revert is the bonus action that ends the link (reason 2).
        // The body's Revert still ends the body's form. actor disambiguates (D8).
        if (a.possessing != 0) {
            const Combatant* body = find(s, a.possessing);
            const bool body_can = body && can_act(*body);
            if (body_can && !b.bonus_action) return fail("no bonus action available");
            if (body_can) b.bonus_action = false;
            s.budget = b;
            end_possession(s, a.id, 2, out.events, true);   // D2: rewrites the budget from the ghost's speed
            check_end(s, out.events);
            return out;
        }
        if (a.form == FormKind::None) return fail("not transformed");
        if (a.form == FormKind::Polymorph) return fail("polymorph ends with the spell, not by choice");
        if (a.form == FormKind::Shapechanger && s.hooks.shape_refused && s.hooks.shape_refused(s, a))
            return fail("can't change shape in sunlight");
        if (a.form_cant_revert_at_zero && a.hp <= 0) return fail("can't revert at 0 hit points");
        if (is_incapacitated(a)) return fail("incapacitated");
        if (a.form == FormKind::WildShape) {
            if (!b.bonus_action) return fail("no bonus action available");
            b.bonus_action = false;
        } else if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        form_reverted(a, 3, 0, out.events);
        check_end(s, out.events);
        return out;
    }
    case ActionKind::StandUp: {
        int speed = modified_speed(s, a);   // fix/sim-modified-speed (rules5e, flagged): half the speed after modifiers, as sim
        if (!a.has(Condition::Prone)) return fail("not prone");
        if (speed == 0 || b.movement_ft < speed / 2) return fail("not enough movement");
        b.movement_ft = int16_t(b.movement_ft - speed / 2);
        s.budget = b;
        remove_condition(a, Condition::Prone);
        emit(out.events, EventKind::StoodUp, a.id, 0, b.movement_ft);
        return out;
    }
    case ActionKind::FlexibleCasting: {   // Font of Magic (VERSION_BUMP_BATCH 7.2o): a bonus action, no SpellCast window
        if (is_incapacitated(a)) return fail("incapacitated");
        if (!b.bonus_action) return fail("no bonus action available");
        const FlexibleOutcome fo = flexible_casting(a, s.pools, req.flexible, req.flexible_level);
        switch (fo.result) {
        case FlexibleResult::Ok: break;
        case FlexibleResult::NoPool: return fail("no sorcery points");
        case FlexibleResult::BadDirection: return fail("flexible must be 1 (slot to points) or 2 (points to slot)");
        case FlexibleResult::BadLevel: return fail("bad flexible_level");
        case FlexibleResult::NoSlot: return fail("no spell slot of that level");
        case FlexibleResult::OverMax: return fail("sorcery points would exceed the maximum");
        case FlexibleResult::NotEnoughPoints: return fail("not enough sorcery points");
        }
        b.bonus_action = false;
        s.budget = b;
        // ResourceSpent b = points spent; negative = gained (slot to points). The level follows from b (costs are distinct).
        emit(out.events, EventKind::ResourceSpent, a.id, 0, int32_t(a.sorcery_pool), -int32_t(fo.points_delta), fo.points_after);
        return out;
    }
    case ActionKind::Dash:
        if (req.aggressive) {   // Aggressive: a bonus-action Dash (sim keeps it toward a hostile)
            if (!a.aggressive) return fail("no Aggressive");
            if (!b.bonus_action || !req.as_bonus_action) return fail("Aggressive needs the bonus action");
            b.bonus_action = false; b.aggressive_dash = true;
        } else {
            if (!bonus_cost_ok(s, a, b, req)) return fail("not enough resource for this bonus action");
            // 7.2zi Expeditious Retreat, and §86 the rest-of-this-turn grant after a create_zone.
            const bool granted = req.as_bonus_action && (has_marker(s, a.id, ModStat::BonusDash) || b.bonus_dash_grant);
            if (!spend_action(b, a, req.kind, req.as_bonus_action, granted)) return fail("no action available");
            pay_bonus_cost(s, a, req, out.events);
        }
        b.movement_ft = int16_t(b.movement_ft + modified_speed(s, a));   // 7.2u: Dash adds the speed after modifiers (Ray of Frost)
        if (b.dashes < 255) ++b.dashes;
        s.budget = b;
        emit(out.events, EventKind::Dashed, a.id, 0, b.movement_ft);
        return out;
    case ActionKind::Disengage:
        if (!bonus_cost_ok(s, a, b, req)) return fail("not enough resource for this bonus action");
        if (!spend_action(b, a, req.kind, req.as_bonus_action)) return fail("no action available");
        pay_bonus_cost(s, a, req, out.events);
        s.budget = b; a.disengaged = true;
        emit(out.events, EventKind::Disengaged, a.id);
        return out;
    case ActionKind::Dodge:
        if (counts_as_incapacitated(a)) return fail("incapacitated");
        if (!bonus_cost_ok(s, a, b, req)) return fail("not enough resource for this bonus action");
        if (!spend_action(b, a, req.kind, req.as_bonus_action)) return fail("no action available");
        pay_bonus_cost(s, a, req, out.events);
        s.budget = b; a.dodging = true;
        emit(out.events, EventKind::Dodged, a.id);
        return out;
    case ActionKind::Attack: {
        if (req.special != 0) return special_action(s, ctx, a, b, req);
        if (req.familiar_id != 0) {   // R-G12 PR 3 (D6): Pact of the Chain: one of the Attack action's attacks, made by the familiar
            if (!a.pact_of_chain) return fail("familiar_attack: needs Pact of the Chain");
            if (req.as_bonus_action || req.bonus_option != 0 || req.multiattack != 0 || b.sequence != 0)
                return fail("familiar_attack: one attack of the Attack action");
            Combatant* f = find_mut(s, req.familiar_id);
            if (!f || f->summoner != a.id || f->gone || f->summon_control != uint8_t(SummonControl::Telepathic))
                return fail("familiar_attack: not your familiar");
            if (f->reaction_used || f->dead || f->hp <= 0 || is_incapacitated(*f)) return fail("familiar_attack: the familiar cannot react");
            Combatant* t = find_mut(s, req.target);
            if (!t || t == &a || t == f) return fail("bad target");
            if (t->dead) return fail("target is dead");
            if (const auto why = plane_affect_refusal(*f, *t); !why.empty()) return fail(why);
            if (cover_of(s, f->id, t->id, false, 0) == Cover::Total) return fail("target has total cover");
            if (charmed_by(s, f->id, t->id)) return fail("a charmed creature cannot attack its charmer");
            if (req.attack_index >= f->attacks.size()) return fail("bad attack index");
            if (const auto why = target_gate_refusal(s, *f, *t, f->attacks[req.attack_index].target_requires_any, false); !why.empty()) return fail(why);
            if (const auto why = target_too_large(f->attacks[req.attack_index], *t); !why.empty()) return fail(why);
            if (b.attacks_remaining > 0) --b.attacks_remaining;
            else if (spend_action(b, a, req.kind, false)) {
                b.loading_fired = 0;
                b.attacks_remaining = uint8_t(a.attacks_per_action > 1 ? a.attacks_per_action - 1 : 0);
            } else return fail("no action available");
            s.budget = b;
            f->reaction_used = true;
            do_attack(s, ctx, *f, *t, f->attacks[req.attack_index], req.target_within_5ft, out.events,
                      req.ranged_hostile_within_5ft || req.beyond_normal_range, 0, req.ally_near_target, nullptr, false);
            check_end(s, out.events);
            return out;
        }
        // A bonus-action attack is a granted trigger rider (Rampage: bonus_attack_grant = index + 1) or a compiled option
        // (bonus_option = 1 + index into bonus_attacks).
        const BonusAttack* bopt = nullptr;
        bool bonus_continue = false;
        if (req.bonus_option != 0) {
            if (!req.as_bonus_action) return fail("a bonus attack option needs as_bonus_action");
            if (req.bonus_option > a.bonus_attacks.size()) return fail("bad bonus attack option");
            bopt = &a.bonus_attacks[std::size_t(req.bonus_option - 1)];
            bonus_continue = b.bonus_option == req.bonus_option && b.bonus_remaining > 0;
            if (!bonus_continue && !bonus_attack_available(s, a, req.bonus_option)) return fail("bonus attack not available");
            if (bopt->any_melee) { if (req.attack_index >= a.attacks.size() || a.attacks[req.attack_index].ranged) return fail("bonus attack must be a melee attack"); }
            else if (req.attack_index != bopt->attack_index) return fail("bonus attack uses a different attack");
        }
        const bool granted = bopt == nullptr && req.as_bonus_action && b.bonus_attack_grant != 0 && b.bonus_action &&
                             req.attack_index + 1 == b.bonus_attack_grant;
        if (req.as_bonus_action && !granted && !bopt) return fail("attack is not a bonus action");
        Combatant* t = find_mut(s, req.target);
        if (!t || t == &a) return fail("bad target");
        if (t->dead) return fail("target is dead");
        // C-PG: a bound grant is spent against the creature just hit, and only while that creature is prone.
        // A refusal does not spend the grant (the budget is stored later, and a failed step restores it).
        if (granted && b.bonus_attack_target != 0) {
            if (t->id != b.bonus_attack_target) return fail("the bonus attack is against the creature just hit");
            if (!t->has(Condition::Prone)) return fail("the bonus attack needs a prone target");
        }
        if (const auto why = plane_affect_refusal(a, *t); !why.empty()) return fail(why);
        if (cover_of(s, a.id, t->id, false, 0) == Cover::Total) return fail("target has total cover");
        if (charmed_by(s, a.id, t->id)) return fail("a charmed creature cannot attack its charmer");
        if (is_hidden_from(s, t->id, a.id)) {   // 7.2x: its location is unknown: guess a tile
            if (!req.has_guess) return fail("target is hidden: guess its tile (has_guess)");
            ctx.guess_miss = s.hooks.guess_correct && !s.hooks.guess_correct(s, a, *t, req.guess_x, req.guess_y);
        }
        if (req.attack_index >= a.attacks.size()) return fail("bad attack index");
        if (const auto why = possession_attack_refusal(a, a.attacks[req.attack_index]); !why.empty()) return fail(why);
        if (const auto why = possession_target_refusal(*t, nullptr); !why.empty()) return fail(why);
        if (const auto why = target_gate_refusal(s, a, *t, a.attacks[req.attack_index].target_requires_any, req.target_willing); !why.empty()) return fail(why);
        if (const auto why = target_too_large(a.attacks[req.attack_index], *t); !why.empty()) return fail(why);
        if (attack_locked(s, a.id, req.attack_index, t->id)) return fail("that attack holds a grappled creature: it can't attack another target");
        if (req.grapple_instead && counts_as_incapacitated(a)) return fail("incapacitated");
        if (req.grapple_instead && !a.attacks[req.attack_index].grapple_instead_ok) return fail("grapple_instead needs an instead_of_damage grapple rider");
        if (s.hooks.loadout_of) {   // EQUIPMENT.md 3: hands / ammunition (only creatures with a loadout view)
            const std::string_view why = attack_refusal(s, a.id, req.attack_index);
            if (!why.empty()) return fail(why);
        }
        const bool warded = ward_index(s, *t, a.id) != 0;   // 7.2zd Sanctuary
        Combatant* ward_alt = nullptr;
        if (req.ward_alternate != 0) {
            if (!warded) return fail("ward_alternate: the target is not warded");
            const auto alts = ward_alternate_targets(s, a.id, t->id, 0, req.attack_index);
            if (std::find(alts.begin(), alts.end(), req.ward_alternate) == alts.end()) return fail("ward_alternate: not a legal alternate target");
            ward_alt = find_mut(s, req.ward_alternate);
        }
        uint32_t pending_pool = 0; uint16_t pending_cost = 0;
        // Phase 2.2: a declared multiattack's conditions, at the request's target and at a ward alternate it names.
        bool seq_swing = false;
        auto seq_condition = [&](uint8_t sequence, bool starting) -> std::string_view {
            std::string_view why = multiattack_refusal(s, a, sequence, req.attack_index, t->id, starting);
            if (why.empty() && ward_alt) why = multiattack_refusal(s, a, sequence, req.attack_index, ward_alt->id, starting);
            return why;
        };
        if (bopt) {
            if (bonus_continue) {
                if (--b.bonus_remaining == 0) b.bonus_option = 0;
            } else {
                b.bonus_action = false;
                if (bopt->count > 1) { b.bonus_option = req.bonus_option; b.bonus_remaining = uint8_t(bopt->count - 1); }
                if (bopt->pool != 0) { pending_pool = bopt->pool; pending_cost = bopt->pool_cost ? bopt->pool_cost : uint16_t(1); }
                if (bopt->requires_modifier != 0)   // 7.2z Frenzy: the required source's on_end now applies
                    for (auto& m : s.modifiers) if (m.target == a.id && m.spec.id == bopt->requires_modifier) {
                        for (auto& o : s.modifiers) if (o.target == a.id && o.spec.source == m.spec.source) o.frenzied = true;
                        break;
                    }
            }
        } else if (granted) {
            b.bonus_action = false;
            b.bonus_attack_grant = 0;
            b.bonus_attack_target = 0;
        } else if (b.sequence != 0) {                                            // multiattack in progress
            if (req.multiattack != 0 && req.multiattack != b.sequence) return fail("another multiattack is in progress");
            if (b.sequence > a.multiattacks.size()) return fail("bad multiattack");
            const int next = multiattack_next(a.multiattacks, b.sequence, b.sequence_pos);
            if (next < 0 || !multiattack_accepts(a.multiattacks[std::size_t(b.sequence - 1)], uint8_t(next), req.attack_index))
                return fail("attack out of multiattack sequence");
            if (const auto why = seq_condition(b.sequence, false); !why.empty()) return fail(why);   // Phase 2.2
            if (req.attack_index != uint8_t(next)) b.seq_alt_used = true;
            seq_swing = true;
            const auto& seq = a.multiattacks[std::size_t(b.sequence - 1)];
            const uint32_t rider = seq.free_rider;   // B3b: arm after the last attack
            ++b.sequence_pos;
            if (--b.attacks_remaining == 0) {
                b.sequence = 0; b.sequence_pos = 0; b.free_rider = rider;
                if (seq.engulf_both != 0) b.engulf_due = true;   // B7: this swing is the last; record it, then engulf
            }
        } else if (req.multiattack != 0) {                                // start a declared multiattack
            if (b.attacks_remaining > 0) return fail("attack action already in progress");
            if (req.multiattack > a.multiattacks.size()) return fail("bad multiattack");
            if (a.multiattacks[std::size_t(req.multiattack - 1)].after_action != 0) return fail("bad multiattack");   // an action's follow-up
            const auto& seq = a.multiattacks[std::size_t(req.multiattack - 1)].attacks;
            if (seq.empty()) return fail("bad multiattack");
            for (uint8_t i : seq) if (i >= a.attacks.size()) return fail("bad multiattack");
            if (!multiattack_accepts(a.multiattacks[std::size_t(req.multiattack - 1)], seq[0], req.attack_index))
                return fail("attack out of multiattack sequence");
            if (const auto why = seq_condition(req.multiattack, true); !why.empty()) return fail(why);   // Phase 2.2
            if (!spend_action(b, a, req.kind, false)) return fail("no action available");
            b.loading_fired = 0;
            reset_multiattack_progress(b);
            b.seq_alt_used = req.attack_index != seq[0];
            seq_swing = true;
            std::size_t n = seq.size();
            if (const DiceExpr cd = a.multiattacks[std::size_t(req.multiattack - 1)].count_dice; cd.count > 0)
                n = std::size_t(std::clamp(roll_dice(s.rng, cd), 1, 255));   // "makes 1d4 ... attacks"
            b.attacks_remaining = uint8_t(n - 1);
            if (b.attacks_remaining > 0) { b.sequence = req.multiattack; b.sequence_pos = 1; }
            else b.free_rider = a.multiattacks[std::size_t(req.multiattack - 1)].free_rider;   // B3b: the one attack was this one
            // B7: arm both-hits Engulf only for a sequence of at least two attacks. A rolled count of one does not engulf.
            b.engulf_hits = 0; b.engulf_hit_id = 0; b.engulf_bad = false; b.engulf_due = false; b.engulf_spell = 0;
            if (n >= 2 && a.multiattacks[std::size_t(req.multiattack - 1)].engulf_both != 0)
                b.engulf_spell = a.multiattacks[std::size_t(req.multiattack - 1)].engulf_both;
        } else if (b.attacks_remaining > 0) --b.attacks_remaining;       // Extra Attack
        else if (spend_action(b, a, req.kind, false)) {
            b.loading_fired = 0;
            b.attacks_remaining = uint8_t(a.attacks_per_action > 1 ? a.attacks_per_action - 1 : 0);
        } else return fail("no action available");
        if (has_property(a.attacks[req.attack_index], kWeaponLoading) && req.attack_index < 32) {
            const uint32_t lbit = uint32_t(1) << req.attack_index;
            if (b.loading_fired & lbit) return fail("loading weapon already fired this action");
            b.loading_fired |= lbit;
        }
        if (!bopt && !granted && req.attack_index < 32) b.attacks_used_mask |= uint32_t(1) << req.attack_index;
        s.budget = b;
        if (pending_pool != 0 && spend_pool(s, a.id, pending_pool, pending_cost))
            emit(out.events, EventKind::ResourceSpent, a.id, 0, int32_t(pending_pool), pending_cost, find_pool(s, a.id, pending_pool)->cur);
        if (warded && !ward_save(s, a, ward_index(s, *t, a.id), out.events)) {   // 7.2zd: a new target, or the attack is lost
            if (!ward_alt) {
                if (seq_swing) note_multiattack_swing(s.budget, 0, false);   // Phase 2.2: made at no creature
                note_engulf_swing(s.budget, t->id, false);   // B7: the swing was lost
                finish_engulf_both(s, ctx, a, out.events);
                check_end(s, out.events); return out;
            }
            t = ward_alt;
        }
        ctx.bonus_attack_id = bopt ? bopt->id : 0;   // 7.2zb AttackFromFeature
        ctx.grapple_instead = req.grapple_instead;
        ctx.charge_ft = t->id == req.target ? req.charge_straight_ft : 0;   // C-CHG ChargedStraight (the request's own target)
        const CombatantId engulf_target = t->id;
        const bool hit = do_attack(s, ctx, a, *t, a.attacks[req.attack_index], req.target_within_5ft, out.events,
                  req.ranged_hostile_within_5ft || req.beyond_normal_range, 0, req.ally_near_target,
                  bopt && bopt->has_damage ? &bopt->damage : nullptr, req.two_handed_grip);
        ctx.bonus_attack_id = 0;
        ctx.grapple_instead = false;
        ctx.charge_ft = 0;
        if (seq_swing) note_multiattack_swing(s.budget, t->id, hit);   // Phase 2.2
        note_engulf_swing(s.budget, engulf_target, hit);   // B7
        finish_engulf_both(s, ctx, a, out.events);
        check_end(s, out.events);
        return out;
    }
    case ActionKind::Help: {
        Combatant* ally = find_mut(s, req.ally);
        if (!ally || ally == &a || !is_conscious(*ally)) return fail("bad ally");
        if (req.target == 0) {   // help with the ally's next ability check
            if (!spend_action(b, a, req.kind, false)) return fail("no action available");
            s.budget = b;
            ally->check_helped_by = a.id;
            emit(out.events, EventKind::Helped, a.id, ally->id, 0);
            return out;
        }
        Combatant* foe = find_mut(s, req.target);
        if (!foe || foe == &a || foe == ally || foe->dead) return fail("bad target");
        if (!req.target_within_5ft) return fail("target must be within 5 ft of the helper");
        if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        ally->helped_vs = foe->id; ally->helped_by = a.id;
        emit(out.events, EventKind::Helped, a.id, ally->id, int32_t(foe->id));
        return out;
    }
    case ActionKind::UseObject: {   // 7.2y: Use an Object; Fast Hands also via the bonus action (bonus_action_grants)
        if (req.equip_op != 0) {   // EQUIPMENT.md 4.2: rules checks legality and spends the action; Engine Core applies the op
            const EquipCost c = equip_legal(s, req);
            if (c.kind == EquipCost::Refused) return fail(c.refusal);
            if (!s.hooks.apply_equip) return fail("equip: equipment play is off");
            if (c.kind == EquipCost::Action) {
                if (!spend_action(b, a, req.kind, false)) return fail("equip: no action left");
                s.budget = b;
            }
            s.hooks.apply_equip(s, req, uint8_t(c.kind), out.events);
            return out;
        }
        if (req.object_use < 1 || req.object_use > 3) return fail("object_use: 1 use an object, 2 sleight of hand, 3 thieves' tools");
        if (req.object_use != 1 && req.dc <= 0) return fail("object_use: a check needs dc");
        if (!spend_action(b, a, req.kind, req.as_bonus_action)) return fail(req.as_bonus_action ? "no bonus action for this (Fast Hands)" : "no action available");
        s.budget = b;
        if (req.object_use == 2) roll_check(s, a, Skill::SleightOfHand, req.dc, RollMode::Normal, out.events);
        else if (req.object_use == 3) roll_ability_check(s, a, Ability::Dex, req.dc, out.events, a.thieves_tools ? int(a.proficiency_bonus) : 0);
        return out;   // 1: Use an Object: no roll; sim / content resolves the object (no event)
    }
    case ActionKind::Hide: {
        if (!spend_action(b, a, req.kind, req.as_bonus_action)) return fail("no action available");
        s.budget = b;
        auto chk = roll_check(s, a, Skill::Stealth, 0, RollMode::Normal, out.events);
        const int16_t total = int16_t(chk.roll.total > 0 ? chk.roll.total : 1);
        if (s.hooks.sight_facts) {   // 7.2x: hidden from each hostile that can't see it and whose passive Perception it beats
            s.hidden.erase(std::remove_if(s.hidden.begin(), s.hidden.end(), [&](const EncounterState::Hidden& h) { return h.who == a.id; }),
                           s.hidden.end());
            for (const auto& o : s.combatants) {
                if (o.id == a.id || o.dead || side_of(s, o) == side_of(s, a)) continue;
                const Sight v = sight(s, o.id, a.id);
                if (v.can_see) continue;   // can't hide from a creature that sees you
                // Keen Senses (§30): the better of the sight passive (penalty included; Keen Sight does not add +5 while
                // unseen) and the keen hearing/smell passive (+5). No mask: the bonus is the sight penalty, as before.
                const int bonus = unseen_perception_bonus(o.keen_senses, passive_sight_penalty(v, o.sunlight_sensitive), v.perceives);
                if (total >= passive_perception(o, bonus)) s.hidden.push_back({a.id, o.id, total});
            }
        } else {
            a.stealth_total = total;
        }
        emit(out.events, EventKind::Hid, a.id, 0, total);
        return out;
    }
    case ActionKind::Ready: {
        const auto& rk = req.ready_kind;
        if (req.multiattack != 0) return fail("a readied action is a single attack");
        if (rk == ActionKind::Attack && a.summoner != 0 && a.summon_control == uint8_t(SummonControl::Telepathic))
            return fail("familiar_attack: a familiar cannot ready an attack");
        if (rk == ActionKind::Attack) {
            Combatant* t = find_mut(s, req.target);
            if (!t || t == &a || t->dead) return fail("bad target");
            if (req.attack_index >= a.attacks.size()) return fail("bad attack index");
        } else if (rk == ActionKind::Move) {
            if (req.move_ft <= 0) return fail("move_ft must be positive");
        } else return fail("only Attack or Move can be readied");
        if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        ActionRequest resp = req;
        resp.kind = rk;
        s.readied.push_back(ReadiedAction{a.id, resp, req.trigger_id});
        a.has_readied = true;
        emit(out.events, EventKind::Readied, a.id, req.target, int32_t(rk), int32_t(req.trigger_id));
        return out;
    }
    case ActionKind::Stabilize: {
        Combatant* t = nullptr;
        if (auto e = dying_target(t); !e.empty()) return fail(e);
        if (!req.target_within_5ft) return fail("target must be within 5 ft");
        if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        auto chk = roll_check(s, a, Skill::Medicine, 10, RollMode::Normal, out.events);   // SRD: DC 10 Wisdom (Medicine)
        emit(out.events, EventKind::MedicineCheck, a.id, t->id, chk.roll.natural, chk.roll.total, chk.success);
        if (chk.success) stabilize(*t, out.events);
        return out;
    }
    case ActionKind::SpareTheDying: {
        Combatant* t = nullptr;
        if (auto e = dying_target(t); !e.empty()) return fail(e);
        if (!s.hooks.spare_the_dying || !s.hooks.spare_the_dying(s, a, *t)) return fail("cannot cast Spare the Dying");
        if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        stabilize(*t, out.events);
        return out;
    }
    case ActionKind::OpportunityAttack: case ActionKind::ReactionDecision:
    case ActionKind::Heal: case ActionKind::AbilityCheck: case ActionKind::EndConcentration:
    case ActionKind::GazeResponse:
    case ActionKind::AppearanceResponse:
    case ActionKind::LegendaryAction: break;  // handled above
    case ActionKind::InspectFigure: {   // spends the action. A free AbilityCheck is not this.
        Combatant* t = find_mut(s, req.target);
        if (!t || t->dead) return fail("bad target");
        if (!find_figure(s, t->id)) return fail("illusory appearance: no illusion");   // action not spent
        const Sight seen = sight(s, a.id, t->id);
        if (!seen.can_see || seen.sense != Sense::Sight) return fail("illusory appearance: cannot see the illusion");
        if (!spend_action(b, a, req.kind, false)) return fail("no action available");
        s.budget = b;
        const int dc = find_figure(s, t->id)->dc;
        const CheckResult rolled = roll_check(s, a, Skill::Investigation, dc, RollMode::Normal, out.events);
        // A failure does not remove a record. PRODUCT CHOICE: the record is observer+subject, not this instance.
        if (rolled.success && !already_discerned(s, a.id, t->id))
            s.figure_discerned.push_back(FigureDiscernment{a.id, t->id});
        emit(out.events, EventKind::ActionUsed, a.id, t->id, 0, int32_t(rolled.success));
        return out;
    }
    }
    return fail("unknown action");
}

} // namespace

bool end_engulf_escape(EncounterState& s, CombatantId container, CombatantId creature, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.effects.size(); ++i) {
        const ActiveSpellEffect& e = s.effects[i];
        if (e.contain == 1 && e.caster == container && e.target == creature) {
            end_effect(s, i, ev);
            return true;
        }
    }
    return false;
}

namespace {
// R-G11 PR 2: one zone cast per form the caster picks at the cast: a sided zone (Wall of Fire) once per side (+1, then -1),
// and with ring_size_ft also as a ring (inside +1, outside -1). Sim adds the tiles (destination, a wall's end tile).
void push_zone_forms(std::vector<ActionRequest>& out, const ActionRequest& base, const SpellDef& d) {
    if (d.kind != SpellEffectKind::Zone || (!d.zone.sided && d.zone.ring_size_ft == 0)) { out.push_back(base); return; }
    for (int ring = 0; ring < (d.zone.ring_size_ft > 0 ? 2 : 1); ++ring) {
        for (int side = 0; side < (d.zone.sided ? 2 : 1); ++side) {
            ActionRequest r = base;
            r.zone_ring = ring == 1;
            r.zone_side = d.zone.sided ? int8_t(side == 0 ? 1 : -1) : int8_t(0);
            out.push_back(r);
        }
    }
}
// range_ft 0 is self. A mark still names another creature (True Strike). An area template is sim's.
bool self_range_modifier(const SpellDef& d) {
    return d.kind == SpellEffectKind::ApplyModifier && d.range_ft == 0 && d.area == AreaShape::None && d.modifier.mark_scope == 0;
}
void append_spell_targets(std::vector<ActionRequest>& out, const EncounterState& s, const Combatant& a,
                          const SpellDef& d, ActionRequest r) {
    if (d.kind == SpellEffectKind::Descriptive) return;   // text-only: never a legal cast
    auto choices = [](ActionRequest& q, const SpellDef& def) {
        q.damage_choice = uint8_t(def.damage_choices.empty() ? 0 : 1);
        q.condition_choice = uint8_t(def.condition_choices.empty() ? 0 : 1);
    };
    if (d.within_ft > 0) {   // C-D D1a: sim derives the set. Name exclusions in zone_excluded, not as targets.
        r.target = 0;
        r.targets.clear();
        choices(r, d);
        out.push_back(r);
        return;
    }
    auto creature_ok = [&](const Combatant& t) {
        if (!valid_target_type(d, t) || (d.excluded_types & bit(t.creature_type))) return false;
        if (!plane_affect_refusal(a, t).empty()) return false;   // B19: not offered across planes
        if (s.hooks.spell_target_ok && !s.hooks.spell_target_ok(s, a, d, t)) return false;
        return true;
    };
    if (d.invisible_passage) {   // §53: self. The built-in AI does not pick it.
        r.target = a.id;
        out.push_back(r);
        return;
    }
    if (d.ethereal_toggle) {   // B19: self. The built-in AI does not pick it.
        r.target = a.id;
        out.push_back(r);
        return;
    }
    if (d.illusory_appearance) {   // start while down; bonus-action end while up. The AI does not pick either.
        r.target = a.id;
        if (find_figure(s, a.id)) {
            if (s.budget.bonus_action) { r.as_bonus_action = true; out.push_back(r); }
        } else out.push_back(r);
        return;
    }
    if (d.healing_touch) {   // §56: any other living creature in reach. Self is not a target. The AI does not pick it.
        for (const auto& t : s.combatants) {
            if (t.dead || t.id == a.id || !creature_ok(t)) continue;
            ActionRequest q = r;
            q.target = t.id;
            out.push_back(q);
        }
        return;
    }
    if (d.kind == SpellEffectKind::Teleport || d.kind == SpellEffectKind::Zone) {   // R-G9 / R-G11: self; sim adds the destination
        r.target = a.id;
        push_zone_forms(out, r, d);
        return;
    }
    if (is_space_save(d)) {   // B10 / B11: overlapping hostiles, or one empty cast when none are in the space
        bool any = false;
        for (const auto& t : s.combatants) {
            if (t.dead || side_of(s, t) == side_of(s, a) || t.id == a.id || !creature_ok(t)) continue;
            ActionRequest q = r;
            q.target = t.id;
            choices(q, d);
            out.push_back(q);
            any = true;
        }
        if (!any) { r.target = 0; choices(r, d); out.push_back(r); }
        return;
    }
    if (self_range_modifier(d)) {   // Blur, Expeditious Retreat: target = the caster (the hostile loop never offered self)
        if (!creature_ok(a)) return;
        r.target = a.id;
        choices(r, d);
        out.push_back(r);
        return;
    }
    if (d.kind == SpellEffectKind::Restore) {   // 7.2zj: any living creature, one request per option that applies
        for (const auto& t : s.combatants) {
            if (t.dead || !creature_ok(t)) continue;
            for (std::size_t i = 0; i < d.restore_options.size(); ++i) {
                if (!restore_option_applies(s, t, d.restore_options[i])) continue;
                ActionRequest q = r;
                q.target = t.id;
                q.condition_choice = uint8_t(i + 1);
                out.push_back(q);
            }
        }
        return;
    }
    const bool heal = d.kind == SpellEffectKind::Heal || d.kind == SpellEffectKind::GrantFly ||
                      (d.kind == SpellEffectKind::ApplyCondition && d.condition == Condition::Invisible);
    const bool heat = d.kind == SpellEffectKind::SustainedDamage && d.held_object;
    for (const auto& t : s.combatants) {
        if (t.dead) continue;
        if (heal ? side_of(s, t) != side_of(s, a) : (side_of(s, t) == side_of(s, a) || t.id == a.id)) continue;
        if (!creature_ok(t)) continue;
        if (const auto why = target_gate_refusal(s, a, t, d.target_requires_any, false); !why.empty()) continue;
        if (d.charm_command) {   // a creature this caster already charmed is ordered, not charmed again
            bool held = false;
            for (const auto& e : s.effects)
                if (e.spell_id == d.id && e.caster == a.id && e.target == t.id && e.control == uint8_t(ControlKind::Command))
                    held = true;
            if (held) continue;
        }
        if (d.has_target_condition && !t.has(d.target_condition)) continue;   // B15: not offered when the cast would be refused
        if (d.caster_sees_target && s.hooks.sight_facts && !sight(s, a.id, t.id).can_see) continue;
        if (heat) {   // one action per eligible worn or held metal item; none when submit would refuse the cast
            if (!s.hooks.loadout_of) continue;
            const LoadoutView* v = s.hooks.loadout_of(s, t.id);
            if (!v) continue;
            for (uint32_t item : heat_metal_equip_items(s, *v)) {
                ActionRequest q = r;
                q.target = t.id;
                q.equip_item = item;
                choices(q, d);
                out.push_back(q);
            }
            continue;
        }
        ActionRequest q = r;
        q.target = t.id;
        choices(q, d);
        out.push_back(q);
    }
}
} // namespace

std::string_view multiattack_refusal(const EncounterState& s, const Combatant& a, uint8_t sequence, uint8_t requested,
                                     CombatantId target, bool starting) {
    if (sequence == 0 || sequence > a.multiattacks.size()) return {};
    const AttackSequence& m = a.multiattacks[std::size_t(sequence - 1)];
    const TurnBudget& b = s.budget;
    if (!starting && b.sequence != sequence) return {};
    const std::size_t pos = starting ? 0 : b.sequence_pos;
    const int slot = starting ? (m.attacks.empty() ? -1 : int(m.attacks[0])) : multiattack_next(a.multiattacks, sequence, b.sequence_pos);
    if (slot >= 0 && requested != uint8_t(slot)) {   // an alternate fills the slot
        const AttackSequence::Alternate* alt = nullptr;
        for (const auto& p : m.alternates)
            if (p.slot == uint8_t(slot) && p.instead == requested) { alt = &p; break; }
        if (alt) {
            // SRD 5.1 wyvern "While flying": aloft on a fly speed, as sim's Combat::airborne (a prone flyer has fallen).
            if (alt->while_flying && !(a.alt_ft > 0 && a.fly_speed() > 0 && !a.has(Condition::Prone)))
                return "multiattack: that attack replaces another only while flying";
            if (m.one_alternate && !starting && b.seq_alt_used) return "multiattack: only one attack can be replaced";
        }
    }
    if (pos < 32 && (m.hit_gate >> pos & 1u))   // grick: "If that attack hits ... against the same target"
        if (starting || b.seq_n == 0 || !b.seq_last_hit || b.seq_last_target != target)
            return "multiattack: only after the previous attack hits, and only against that target";
    if (m.distinct_targets && !starting)   // tyrannosaurus rex: "It can't make both attacks against the same target."
        for (std::size_t i = 0; i < b.seq_n && i < b.seq_targets.size(); ++i)
            if (b.seq_targets[i] == target) return "multiattack: these attacks can't be made against the same target";
    if (starting && m.lead_required != 0 && m.after_action == 0) {   // nalfeshnee: "uses Horror Nimbus if it can"
        const SpellDef* d = spell_def(s, m.lead_required);
        const bool form_blocked =
            std::find(a.form_blocked_features.begin(), a.form_blocked_features.end(), m.lead_required) != a.form_blocked_features.end();
        if (d && !form_blocked && spell_cast_resource_refusal(s, a, *d, false, 0).empty())
            return "multiattack: its lead action comes first while it can be used";
    }
    return {};
}

std::vector<ActionRequest> legal_actions(const EncounterState& s) {
    std::vector<ActionRequest> out;
    if (s.ended || s.order.empty()) return out;
    if (s.legendary_window.x != 0) {   // the window's answers, and nothing else (the turn has ended)
        const Combatant* c = find(s, s.legendary_window.candidate);
        if (!c) return out;
        out.push_back(ActionRequest{c->id, ActionKind::LegendaryAction});   // pass, feature_id 0
        for (std::size_t i = 0; i < c->legendary.size(); ++i) {
            const LegendaryOption& o = c->legendary[i];
            if (o.cost > c->la_cur) continue;
            ActionRequest base{c->id, ActionKind::LegendaryAction};
            base.feature_id = uint32_t(i + 1);
            base.attack_index = o.attack_index;
            if (o.use == LegendaryUse::Move) {
                const int allow = o.half_speed ? modified_speed(s, *c) / 2 : modified_speed(s, *c);
                if (allow <= 0) continue;
                base.move_ft = int16_t(std::min(allow, 32767));
                out.push_back(base);
                continue;
            }
            if (o.use == LegendaryUse::Check) { out.push_back(base); continue; }
            if (o.use == LegendaryUse::Attack) {
                for (const auto& t : s.combatants) {
                    if (t.dead || t.id == c->id || side_of(s, t) == side_of(s, *c)) continue;
                    // C-D D7: the same refusals as the use. A warded target stays listed (the ward is a save).
                    if (!legendary_attack_target_refusal(s, *c, t, o.attack_index, false, false).empty()) continue;
                    ActionRequest r = base;
                    r.target = t.id;
                    out.push_back(r);
                }
                continue;
            }
            const SpellDef* d = o.ref_id != 0 && s.hooks.spells ? s.hooks.spells->find(o.ref_id) : nullptr;
            if (d && d->within_ft > 0) {   // C-D D1a: one row; sim derives the set. A named target is refused.
                base.spell_id = d->id;
                out.push_back(base);
                continue;
            }
            if (o.use == LegendaryUse::Spell && (!d || !d->is_spell || d->casting_time != CastingTime::Action)) continue;
            const bool self_only = d && d->range_ft == 0 && d->area == AreaShape::None && d->kind != SpellEffectKind::Heal;
            const bool heal = d && d->kind == SpellEffectKind::Heal;
            if (self_only) {
                base.target = c->id;
                if (d) base.spell_id = d->id;
                out.push_back(base);
                continue;
            }
            for (const auto& t : s.combatants) {
                if (t.dead) continue;
                if (heal) {
                    if (side_of(s, t) != side_of(s, *c)) continue;
                } else if (t.id == c->id || side_of(s, t) == side_of(s, *c)) {
                    continue;
                }
                ActionRequest r = base;
                r.target = t.id;
                if (d) r.spell_id = d->id;
                out.push_back(r);
            }
        }
        return out;
    }
    const CombatantId slot = current_actor(s);
    const Combatant* slot_c = find(s, slot);
    if (slot_c && slot_c->possessed_by != 0) {
        out.push_back(ActionRequest{slot, ActionKind::EndTurn});
        return out;
    }
    const Combatant& a = *find(s, turn_body(s));
    const TurnBudget& b = s.budget;
    // Change Shape own-actions gate: save actions are CastSpell offers. The same list can_use_feature reads.
    auto spell_blocked = [&](uint32_t id) {
        return std::find(a.form_blocked_features.begin(), a.form_blocked_features.end(), id) != a.form_blocked_features.end();
    };
    auto add = [&](ActionKind k, bool bonus = false, CombatantId target = 0) {
        ActionRequest r{a.id, k, target};
        r.as_bonus_action = bonus;
        out.push_back(r);
    };
    if (b.gaze_pending) {   // Petrifying Gaze: only the turn-start answer (sim fills gaze_seen)
        add(ActionKind::GazeResponse);
        if (!a.surprised) { ActionRequest r{a.id, ActionKind::GazeResponse}; r.avert_gaze = true; out.push_back(r); }
        return out;
    }
    if (b.appearance_pending) {   // B15 Horrific Appearance: look, or avert unless surprised
        add(ActionKind::AppearanceResponse);
        if (!a.surprised) { ActionRequest r{a.id, ActionKind::AppearanceResponse}; r.avert_gaze = true; out.push_back(r); }
        return out;
    }
    if (a.surprised) { add(ActionKind::EndTurn); return out; }   // R-G16
    if (awaits_command(a)) {   // R-G12 PR 2 (D4): Dodge until commanded
        if ((b.action || b.extra_actions > 0) && !counts_as_incapacitated(a)) add(ActionKind::Dodge);
        add(ActionKind::EndTurn);
        return out;
    }
    const bool can_act = b.action || b.extra_actions > 0;   // row 13: an extra action counts
    const bool familiar = a.summoner != 0 && a.summon_control == uint8_t(SummonControl::Telepathic);   // R-G12 PR 3: no attacks
    auto push_attack = [&](ActionRequest r) {   // Tier-A §27: an instead_of_damage grapple attack is listed both ways
        out.push_back(r);
        if (!counts_as_incapacitated(a) && r.attack_index < a.attacks.size() && a.attacks[r.attack_index].grapple_instead_ok) {
            r.grapple_instead = true; out.push_back(r);
        }
    };
    if (!familiar && (can_act || b.attacks_remaining > 0)) {
        for (const auto& t : s.combatants) {
            if (t.dead || t.id == a.id || side_of(s, t) == side_of(s, a)) continue;
            if (!plane_affect_refusal(a, t).empty()) continue;   // B19: not a legal attack
            // C-T T2 / T10: omit a row the gate or the size cap would refuse, and list a slot's alternate.
            auto row_ok = [&](uint8_t idx) {
                if (idx >= a.attacks.size()) return false;
                const Attack& atk = a.attacks[idx];
                if (!target_gate_refusal(s, a, t, atk.target_requires_any, false).empty()) return false;
                if (!target_too_large(atk, t).empty()) return false;
                if (attack_locked(s, a.id, idx, t.id)) return false;
                return true;
            };
            auto offer = [&](uint8_t idx, uint8_t multi, bool starting) {
                if (!row_ok(idx)) return;
                if (!multiattack_refusal(s, a, multi, idx, t.id, starting).empty()) return;   // Phase 2.2
                ActionRequest r{a.id, ActionKind::Attack, t.id, idx};
                r.multiattack = multi;
                push_attack(r);
            };
            if (const int next = multiattack_next(a.multiattacks, b.sequence, b.sequence_pos); next >= 0) {   // multiattack in progress: the next slot, or its alternate
                const auto& seq = a.multiattacks[std::size_t(b.sequence - 1)];
                offer(uint8_t(next), b.sequence, false);
                for (const auto& alt : seq.alternates)
                    if (alt.slot == uint8_t(next)) offer(alt.instead, b.sequence, false);
                continue;
            }
            for (uint8_t i = 0; i < a.attacks.size(); ++i) {
                if (!can_act && i < 32 && has_property(a.attacks[i], kWeaponLoading) && (b.loading_fired >> i & 1)) continue;
                if (!row_ok(i)) continue;   // Druid gap G, and C-T T2
                ActionRequest r{a.id, ActionKind::Attack, t.id, i};
                push_attack(r);
            }
            if (can_act)   // start any declared multiattack (needs a fresh action)
                for (std::size_t k = 0; k < a.multiattacks.size(); ++k) {
                    const auto& seq = a.multiattacks[k];
                    if (seq.attacks.empty() || seq.after_action != 0) continue;
                    offer(seq.attacks[0], uint8_t(k + 1), true);
                    for (const auto& alt : seq.alternates)
                        if (alt.slot == seq.attacks[0]) offer(alt.instead, uint8_t(k + 1), true);
                }
        }
    }
    if (can_act) {
        add(ActionKind::Dash); add(ActionKind::Disengage); add(ActionKind::Hide);
        if (!counts_as_incapacitated(a)) add(ActionKind::Dodge);
        for (const auto& t : s.combatants)
            if (t.id != a.id && is_dying(t) && !t.regen_down && side_of(s, t) == side_of(s, a)) add(ActionKind::Stabilize, false, t.id);
        // Help and Ready need sim facts (adjacency, trigger); sim builds those requests.
    }
    if (b.bonus_action)
        for (ActionKind k : {ActionKind::Dash, ActionKind::Disengage, ActionKind::Dodge, ActionKind::Hide})
            if (a.bonus_action_grants & bit(k) && !(k == ActionKind::Dodge && counts_as_incapacitated(a))) add(k, true);
    if (b.bonus_action && !(a.bonus_action_grants & bit(ActionKind::Dash)) &&
        (has_marker(s, a.id, ModStat::BonusDash) || b.bonus_dash_grant))
        add(ActionKind::Dash, true);   // 7.2zi Expeditious Retreat, or §86 for the rest of this turn
    if (b.bonus_action && a.sorcery_pool != 0 && !is_incapacitated(a)) {   // Font of Magic: every valid conversion
        for (uint8_t dir = 1; dir <= 2; ++dir)
            for (uint8_t lvl = 1; lvl <= 9; ++lvl)
                if (check_flexible_casting(a, s.pools, dir, lvl).result == FlexibleResult::Ok) {
                    ActionRequest r{a.id, ActionKind::FlexibleCasting};
                    r.as_bonus_action = true; r.flexible = dir; r.flexible_level = lvl;
                    out.push_back(r);
                }
    }
    if (a.form == FormKind::WildShape ? b.bonus_action : (a.form == FormKind::Shapechanger && can_act)) {
        if (!is_incapacitated(a)) add(ActionKind::Revert, a.form == FormKind::WildShape);   // R-G12
    }
    if (!is_incapacitated(a)) {   // R-G12 PR 3: Spiritual Weapon (bonus). 7.2zh Flame Blade: the action, no move.
        bool floating_listed = false;
        for (const auto& w : s.summon_weapons) {
            if (w.owner != a.id) continue;
            if (w.held) {
                if (!can_act) continue;
                for (const auto& t : s.combatants) {
                    if (t.dead || t.id == a.id || side_of(s, t) == side_of(s, a)) continue;
                    ActionRequest r{a.id, ActionKind::SummonWeaponAttack, t.id};
                    r.spell_id = w.spell_id;
                    out.push_back(r);
                }
            } else if (b.bonus_action && !floating_listed) {
                for (const auto& t : s.combatants) {
                    if (t.dead || t.id == a.id || side_of(s, t) == side_of(s, a)) continue;
                    ActionRequest r{a.id, ActionKind::SummonWeaponAttack, t.id};
                    r.spell_id = w.spell_id; r.as_bonus_action = true;
                    out.push_back(r);
                }
                floating_listed = true;
            }
        }
    }
    if (!is_incapacitated(a)) {   // R-G12 PR 2: command every summon that takes commands (act); bonus action if one needs it
        bool any = false, costs = false;
        for (const auto& c : s.combatants)
            if (c.summoner == a.id && !c.gone && c.summon_control != uint8_t(SummonControl::None)) {
                any = true; costs = costs || c.summon_control == uint8_t(SummonControl::BonusAction);
            }
        if (any && (!costs || b.bonus_action)) { ActionRequest r{a.id, ActionKind::CommandSummons}; r.command = 1; out.push_back(r); }
    }
    if (b.bonus_action && a.aggressive) {   // Aggressive: bonus-action Dash (sim moves it toward a hostile)
        ActionRequest r{a.id, ActionKind::Dash};
        r.as_bonus_action = true; r.aggressive = true;
        out.push_back(r);
    }
    if (b.haste_action) {   // Haste: one weapon attack, Dash, Disengage or Hide
        for (const auto& t : s.combatants) {
            if (t.dead || t.id == a.id || side_of(s, t) == side_of(s, a)) continue;
            for (uint8_t i = 0; i < a.attacks.size(); ++i) {
                ActionRequest r{a.id, ActionKind::Attack, t.id, i};
                r.haste_action = true;
                out.push_back(r);
            }
        }
        for (ActionKind k : {ActionKind::Dash, ActionKind::Disengage, ActionKind::Hide}) {
            ActionRequest r{a.id, k};
            r.haste_action = true;
            out.push_back(r);
        }
    }
    int speed = modified_speed(s, a);   // fix/sim-modified-speed (rules5e, flagged): matches StandUp
    if (a.has(Condition::Prone) && speed > 0 && b.movement_ft >= speed / 2) add(ActionKind::StandUp);
    if (b.movement_ft >= (a.has(Condition::Prone) ? 10 : 5)) {
        ActionRequest r{a.id, ActionKind::Move};
        r.move_ft = 5;
        out.push_back(r);
    }
    // Spells: every known non-reaction SpellBook spell, at every slot level spell_cast_resource_refusal allows
    // (slot or innate uses, components, and concentration — an existing concentration spell is not a refusal),
    // at each valid target (hostile for attacks/saves/darts, same team for healing, self for a self-range
    // modifier). Heat Metal is one action per eligible metal item (equip_item). Range and sight are sim's
    // (hooks.spell_target_ok); multi-target / split-dart requests are built by sim or AI.
    const bool no_casting = a.form == FormKind::Polymorph || a.form == FormKind::WildShape;   // R-G12: can't cast in the form
    if (s.hooks.spells && !is_incapacitated(a) && !no_casting) {
        for (uint32_t id : a.spells_known) {
            if (spell_blocked(id)) continue;
            const SpellDef* d = s.hooks.spells->find(id);
            if (d && (d->kind == SpellEffectKind::Polymorph || d->kind == SpellEffectKind::Summon ||
                      d->kind == SpellEffectKind::SummonWeapon || d->kind == SpellEffectKind::Descriptive || d->rider_only)) continue;   // R-G12: sim builds Polymorph requests (form choice); descriptive is never cast; B3b rider_only is not a standalone action
            if (!d || (d->casting_time != CastingTime::Action && d->casting_time != CastingTime::BonusAction)) continue;
            if (d->casting_time == CastingTime::BonusAction ? !b.bonus_action : !can_act) continue;
            if (d->requires_jumped_ft > 0 && b.jumped_ft < d->requires_jumped_ft) continue;   // B8: the jump is not done
            if (d->requires_water && !(s.hooks.underwater && s.hooks.underwater(s, a.id))) continue;   // §86: submit refuses the same cast
            for (uint8_t L = d->level; L <= (d->level == 0 ? 0 : 9); ++L) {
                if (!spell_cast_resource_refusal(s, a, *d, false, L).empty()) continue;
                ActionRequest r{a.id, ActionKind::CastSpell};
                r.spell_id = d->id; r.spell_level = L;
                append_spell_targets(out, s, a, *d, r);
            }
        }
    }
    if (s.hooks.spells && !is_incapacitated(a) && !no_casting) {   // innate spells: no slot, own level, uses left (at will / per-day / recharged)
        for (const InnateSpell& is : a.innate) {
            const SpellDef* d = s.hooks.spells->find(is.spell_id);
            if (!d || d->kind == SpellEffectKind::Descriptive || !is.available()) continue;
            if (d->casting_time != CastingTime::Action && d->casting_time != CastingTime::BonusAction) continue;
            if (d->casting_time == CastingTime::BonusAction ? !b.bonus_action : !can_act) continue;
            if (!spell_cast_resource_refusal(s, a, *d, true, d->level).empty()) continue;
            ActionRequest r{a.id, ActionKind::CastSpell};
            r.spell_id = d->id; r.spell_level = d->level; r.innate = true;
            append_spell_targets(out, s, a, *d, r);
        }
    }
    if (b.free_rider != 0 && s.hooks.spells && !is_incapacitated(a) && !no_casting && !spell_blocked(b.free_rider)) {   // B3b: after the pincers, one free rider, no action
        if (const SpellDef* d = s.hooks.spells->find(b.free_rider)) {
            ActionRequest r{a.id, ActionKind::CastSpell};
            r.spell_id = d->id; r.spell_level = 0;
            append_spell_targets(out, s, a, *d, r);
        }
    }
    if (b.bonus_action && a.concentration_spell != 0 && !is_incapacitated(a))   // ward / mark follow-ups: move_mark (a concentration spell with a movable mark)
        if (const SpellDef* d = spell_def(s, a.concentration_spell); d && d->move_mark != 0) {
            const ActiveModifier* row = nullptr;
            for (const auto& m : s.modifiers)
                if (m.caster == a.id && m.spec.source == d->id && m.spec.mark_scope != 0 && m.mark != 0) { row = &m; break; }
            const Combatant* om = row ? find(s, row->mark) : nullptr;
            const bool dropped = row && (!om || om->dead || om->hp <= 0);
            const bool this_turn = row && row->mark_dropped && row->mark_dropped_stamp == turn_stamp(s);
            if (dropped && !this_turn && !spell_blocked(d->id))
                for (const Combatant& t : s.combatants) {   // any living creature but the caster and the old mark (no range / sight)
                    if (t.dead || t.gone || t.id == a.id || t.id == row->mark) continue;
                    ActionRequest r{a.id, ActionKind::CastSpell, t.id};
                    r.spell_id = d->id; r.move_mark = true;
                    out.push_back(r);
                }
        }
    if (s.hooks.spells && !is_incapacitated(a))   // R-G11: move a zone (Moonbeam); sim adds the destination (legal_zone_tiles)
        for (const auto& z : s.zones) {
            const SpellDef* d = s.hooks.spells->find(z.spell_id);
            const bool redirect = d && zone_blast_line(d->zone) && d->zone.redirect_cost == 2;
            if (z.owner != a.id || !d || spell_blocked(d->id)) continue;
            if (!redirect && (d->zone.move_cost == 0 || d->zone.anchor != ZoneAnchor::Point || z.cast_stamp == turn_stamp(s))) continue;
            if (redirect ? !b.bonus_action : (d->zone.move_cost == 2 ? !b.bonus_action : !can_act)) continue;
            ActionRequest r{a.id, ActionKind::CastSpell, a.id};
            r.spell_id = z.spell_id; r.spell_level = z.slot_level; r.zone_move = z.zone_id;
            out.push_back(r);
        }
    if (a.id != slot) out.push_back(ActionRequest{slot, ActionKind::EndTurn});
    else add(ActionKind::EndTurn);
    if (slot_c && slot_c->possessing != 0) {   // the bonus action that ends the link, even when the body cannot act
        ActionRequest endp{slot, ActionKind::Revert};
        endp.as_bonus_action = true;
        out.push_back(endp);
    }
    if (s.hooks.spells && !is_incapacitated(a)) {   // B16: order the charmed creature. Does not spend the action.
        for (const auto& e : s.effects) {
            if (e.caster != a.id || e.control != uint8_t(ControlKind::Command)) continue;
            const SpellDef* d = s.hooks.spells->find(e.spell_id);
            if (!d || !d->charm_command || spell_blocked(d->id)) continue;
            const Combatant* t = find(s, e.target);
            if (!t || t->dead) continue;
            for (uint8_t w = 1; w <= uint8_t(CommandWord::Suicidal); ++w) {
                ActionRequest r{a.id, ActionKind::CastSpell, t->id};
                r.spell_id = d->id;
                r.command_word = w;
                r.targets = {t->id};
                out.push_back(r);
            }
        }
    }
    {   // 7.2v: a Command cast is listed once per word (step requires one). Charm lists word 0; the orders are above.
        std::vector<ActionRequest> x; x.reserve(out.size());
        for (auto& r : out) {
            const SpellDef* d = r.kind == ActionKind::CastSpell && r.zone_move == 0 && !r.sustain ? spell_def(s, r.spell_id) : nullptr;
            if (d && d->control == ControlKind::Command && !d->charm_command && r.command_word == 0)
                for (uint8_t w = 1; w <= 5; ++w) { x.push_back(r); x.back().command_word = w; }
            else x.push_back(std::move(r));
        }
        out = std::move(x);
    }
    for (const auto& t : s.combatants) {   // visual inspect. Not offered when the viewer cannot see the figure.
        if (t.dead || !find_figure(s, t.id)) continue;
        const Sight seen = sight(s, a.id, t.id);
        if (!seen.can_see || seen.sense != Sense::Sight) continue;
        out.push_back({a.id, ActionKind::InspectFigure, t.id});
    }
    if (!s.effects.empty())   // 7.2v: drop what a control condition refuses
        std::erase_if(out, [&](const ActionRequest& r) { return control_refuses(s, a, r) != nullptr; });
    if (s.hooks.loadout_of) {   // EQUIPMENT.md 4: equip ops, appended after every existing entry (creatures with a loadout view)
        auto eq = equip_legal_actions(s);
        out.insert(out.end(), eq.begin(), eq.end());
    }
    if (a.form_no_actions) {   // §93: mist may move, and revert only above 0 HP
        std::erase_if(out, [&](const ActionRequest& r) {
            if (r.kind == ActionKind::Move || r.kind == ActionKind::EndTurn) return false;
            if (r.kind == ActionKind::Revert && a.hp > 0) return false;
            return true;
        });
    }
    if (a.form == FormKind::Shapechanger && s.hooks.shape_refused && s.hooks.shape_refused(s, a))
        std::erase_if(out, [](const ActionRequest& r) { return r.kind == ActionKind::Revert; });
    return out;
}

} // namespace rules5e

namespace rules5e {

void register_feature(EncounterState& s, CombatantId actor, uint32_t feature_id, uint8_t max_uses,
                      FeatureRecharge recharge, uint8_t used) {
    for (auto& f : s.features)
        if (f.actor == actor && f.feature_id == feature_id) { f.max = max_uses; f.recharge = recharge; f.used = used; return; }
    s.features.push_back({actor, feature_id, max_uses, used, recharge});
}

const FeatureUses* find_feature(const EncounterState& s, CombatantId actor, uint32_t feature_id) {
    for (const auto& f : s.features) if (f.actor == actor && f.feature_id == feature_id) return &f;
    return nullptr;
}

uint8_t feature_uses_left(const EncounterState& s, CombatantId actor, uint32_t feature_id) {
    const FeatureUses* f = find_feature(s, actor, feature_id);
    if (!f || f->max == 0) return 255;
    return f->used >= f->max ? 0 : uint8_t(f->max - f->used);
}

void recover_features(EncounterState& s, bool long_rest) {
    for (auto& f : s.features)
        if (f.recharge == FeatureRecharge::ShortRest || (long_rest && f.recharge == FeatureRecharge::LongRest)) f.used = 0;
    for (auto& p : s.pools)
        if (p.recharge == FeatureRecharge::ShortRest || (long_rest && p.recharge == FeatureRecharge::LongRest)) p.cur = p.max;
}

uint64_t feature_uses_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    u32(uint32_t(s.features.size()));
    for (const auto& f : s.features) {   // registration order is deterministic (setup + replay)
        u32(f.actor); u32(f.feature_id); byte(f.max); byte(f.used); byte(uint8_t(f.recharge));
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

Timed make_timed(Expiry kind, uint16_t rounds, bool target_acting) {
    switch (kind) {
    case Expiry::Rounds: return {kind, int16_t(std::min<int>(rounds, 32767))};
    case Expiry::EndOfTargetNextTurn: return {kind, int16_t(target_acting ? 2 : 1)};   // the acting target's current turn does not count
    case Expiry::EndOfCasterNextTurn: return {kind, int16_t(target_acting ? 2 : 1)};   // here target_acting = the caster is acting
    case Expiry::StartOfTargetNextTurn: return {kind, 1};
    default: return {};
    }
}

bool tick_round_start(Timed& t) {
    if (t.kind != Expiry::Rounds || t.rounds_left <= 0) return false;
    return --t.rounds_left == 0;
}

bool tick_target_turn_end(Timed& t) {
    if (t.kind != Expiry::EndOfTargetNextTurn || t.rounds_left <= 0) return false;
    return --t.rounds_left == 0;
}

const ActiveZone* find_zone(const EncounterState& s, uint32_t id) {
    for (const auto& z : s.zones) if (z.zone_id == id) return &z;
    return nullptr;
}

bool dispel_zone(EncounterState& s, uint32_t zone_id, std::vector<Event>& ev) {
    for (std::size_t i = 0; i < s.zones.size(); ++i) {
        if (s.zones[i].zone_id != zone_id) continue;
        const CombatantId owner = s.zones[i].owner;
        const uint32_t sp = s.zones[i].spell_id;
        const bool conc = s.zones[i].concentration;
        end_zone(s, i, 3, ev);
        if (conc) {
            const Combatant* c = find(s, owner);
            const bool left = zone_alive(s, owner, sp) || std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& o) {
                return o.caster == owner && o.spell_id == sp; });
            if (!left && c && c->concentration_spell == sp) end_concentration(s, owner, ev);
        }
        return true;
    }
    return false;
}

bool has_zone_state(const EncounterState& s) { return !s.zones.empty() || s.next_zone_id != 1; }   // a zone existed

uint64_t zones_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    u32(s.next_zone_id);
    u32(uint32_t(s.zones.size()));
    for (const auto& z : s.zones) {
        u32(z.zone_id); u32(z.spell_id); u32(z.owner); byte(z.slot_level); u32(uint32_t(uint16_t(z.dc)));
        byte(uint8_t(z.concentration)); byte(uint8_t(z.timed.kind)); u32(uint32_t(uint16_t(z.timed.rounds_left)));
        u32(z.cast_stamp); byte(uint8_t(z.has_anchor_tile)); u32(uint32_t(z.anchor_x)); u32(uint32_t(z.anchor_y));
        u32(uint32_t(z.excluded.size())); for (CombatantId id : z.excluded) u32(id);
        u32(uint32_t(z.fired.size())); for (const auto& f : z.fired) { u32(f.creature); u32(f.stamp); byte(f.group); }
        // PR 2: size, wall end tile, side, ring, feature aura
        u32(z.size_ft); byte(uint8_t(z.has_end_tile)); u32(uint32_t(z.end_x)); u32(uint32_t(z.end_y));
        byte(uint8_t(z.side)); byte(uint8_t(z.ring)); byte(uint8_t(z.feature));
    }
    // §87: gust exposure, only once some zone has been covered by a blast line. A fight with no such exposure hashes as before.
    {
        bool any = false;
        for (const auto& z : s.zones) if (z.gust_round != 0) any = true;
        if (any) for (const auto& z : s.zones) { byte(uint8_t(z.gust_round)); byte(uint8_t(z.gust_round >> 8)); }
    }
    for (const auto& e : s.effects) {   // the zone-bound effects (Web's restraint), in application order
        if (e.zone_id == 0) continue;
        u32(e.zone_id); u32(e.spell_id); u32(e.caster); u32(e.target); byte(uint8_t(e.condition)); u32(uint32_t(uint16_t(e.dc)));
    }
    byte(uint8_t(s.budget.action_lost));   // PR 2: Stinking Cloud took this turn's action (the budget is not hashed otherwise)
    // §86. 0xF2 is a sub-byte of this digest, not a Combat::hash registry tag. It is emitted only when
    // some live zone has a non-zero anchor_n, then one anchor_n byte per zone in zone order. A fight
    // whose zones are all anchor_n 0 (Fog Cloud, Darkness, Web) omits it, so those digests stay put.
    if (std::any_of(s.zones.begin(), s.zones.end(), [](const ActiveZone& z) { return z.anchor_n != 0; })) {
        byte(0xF2);
        for (const auto& z : s.zones) byte(z.anchor_n);
    }
    return h;
}

bool in_silence(const EncounterState& s, CombatantId id) {
    if (!s.hooks.zone_contains) return false;
    for (const auto& z : s.zones) {
        const SpellDef* d = spell_def(s, z.spell_id);
        if (d && (d->zone.flags & kZoneSilence) && !zone_suppressed(s, z, *d) && s.hooks.zone_contains(s, z.zone_id, id, true)) return true;
    }
    return false;
}

uint32_t add_feature_aura(EncounterState& s, CombatantId owner, uint32_t spell_id, std::vector<Event>* events) {
    const SpellDef* d = spell_def(s, spell_id);
    const Combatant* o = find(s, owner);
    if (!d || d->kind != SpellEffectKind::Zone || d->zone.anchor != ZoneAnchor::Creature || !o || o->dead) return 0;
    ActiveZone z;
    z.zone_id = s.next_zone_id++;
    z.spell_id = spell_id; z.owner = owner; z.slot_level = d->level; z.dc = int16_t(spell_save_dc(*o, *d));
    z.cast_stamp = turn_stamp(s); z.size_ft = d->zone.size_ft; z.feature = true;
    s.zones.push_back(z);
    if (events) emit(*events, EventKind::ZoneCreated, owner, owner, int32_t(z.zone_id), int32_t(spell_id), int32_t(d->zone.flags));
    return z.zone_id;
}

bool has_timed_effects(const EncounterState& s) {
    return std::any_of(s.effects.begin(), s.effects.end(), [](const ActiveSpellEffect& e) { return e.timed.kind != Expiry::None; });
}

uint64_t timed_effects_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& e : s.effects) {   // application order is deterministic
        if (e.timed.kind == Expiry::None) continue;
        u32(e.spell_id); u32(e.caster); u32(e.target); byte(uint8_t(e.condition));
        byte(uint8_t(e.timed.kind)); u32(uint32_t(uint16_t(e.timed.rounds_left)));
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

void register_action_use(EncounterState& s, CombatantId actor, uint32_t spell_id, bool expended) {
    for (auto& u : s.action_uses) if (u.actor == actor && u.spell_id == spell_id) { u.expended = expended; return; }
    s.action_uses.push_back({actor, spell_id, expended});
}

const ActionUse* find_action_use(const EncounterState& s, CombatantId actor, uint32_t spell_id) {
    for (const auto& u : s.action_uses) if (u.actor == actor && u.spell_id == spell_id) return &u;
    return nullptr;
}

void register_pool(EncounterState& s, CombatantId actor, uint32_t pool_id, uint16_t max, uint16_t cur,
                   FeatureRecharge recharge) {
    cur = std::min(cur, max);
    for (auto& p : s.pools)
        if (p.actor == actor && p.pool_id == pool_id) { p.max = max; p.cur = cur; p.recharge = recharge; return; }
    s.pools.push_back({actor, pool_id, max, cur, recharge});
}

const ResourcePool* find_pool(const EncounterState& s, CombatantId actor, uint32_t pool_id) {
    for (const auto& p : s.pools) if (p.actor == actor && p.pool_id == pool_id) return &p;
    return nullptr;
}

bool can_spend(const EncounterState& s, CombatantId actor, uint32_t pool_id, uint16_t n) {
    const ResourcePool* p = find_pool(s, actor, pool_id);
    return p && p->cur >= n;
}

bool spend_pool(EncounterState& s, CombatantId actor, uint32_t pool_id, uint16_t n) {
    for (auto& p : s.pools)
        if (p.actor == actor && p.pool_id == pool_id) {
            if (p.cur < n) return false;
            p.cur = uint16_t(p.cur - n);
            return true;
        }
    return false;
}

uint64_t action_uses_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    u32(uint32_t(s.action_uses.size()));
    for (const auto& u : s.action_uses) { u32(u.actor); u32(u.spell_id); byte(u.expended ? 1 : 0); }
    return h;
}

uint64_t pools_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    u32(uint32_t(s.pools.size()));
    for (const auto& p : s.pools) {
        u32(p.actor); u32(p.pool_id); u32(p.max); u32(p.cur); byte(uint8_t(p.recharge));
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

bool has_innate_state(const EncounterState& s) {
    for (const auto& c : s.combatants)
        if (!c.innate.empty() || c.spell_dc_override != 0 || c.spell_attack_override != 0) return true;
    return false;
}

uint64_t innate_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& c : s.combatants) {   // combatant order is deterministic
        if (c.innate.empty() && c.spell_dc_override == 0 && c.spell_attack_override == 0) continue;
        u32(c.id); u32(uint32_t(uint16_t(c.spell_dc_override))); u32(uint32_t(uint16_t(c.spell_attack_override)));
        u32(uint32_t(c.innate.size()));
        for (const auto& is : c.innate) {
            u32(is.spell_id); byte(is.uses_max); byte(is.uses_left); byte(is.recharge_min);
            byte(is.has_ability ? uint8_t(1 + uint8_t(is.ability)) : 0); byte(is.as_listed ? 1 : 0);
        }
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

bool has_trigger_state(const EncounterState& s) {
    for (const auto& c : s.combatants) if (!c.triggers.empty()) return true;
    return false;
}

uint64_t triggers_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& c : s.combatants) {
        if (c.triggers.empty()) continue;
        u32(c.id); u32(uint32_t(c.triggers.size()));
        for (const auto& t : c.triggers) { u32(t.id); byte(uint8_t(t.on)); byte(uint8_t(t.limit)); byte(t.choice); }
        byte(c.death_triggers_done ? 1 : 0);
        u32(c.trigger_turn_mask); u32(c.trigger_turn_stamp); u32(c.trigger_round_mask); u32(c.trigger_round_stamp);
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

// ModifierApplied's c: the bonus, else the die (count * 100 + sides), the roll mode, the speed change or the AC floor.
int32_t modifier_magnitude(const ModifierSpec& spec) {
    int32_t magnitude = spec.bonus;
    if (magnitude == 0 && spec.die.count > 0) magnitude = int32_t(spec.die.count) * 100 + spec.die.sides;
    else if (magnitude == 0 && spec.mode != RollMode::Normal) magnitude = int32_t(spec.mode);
    else if (magnitude == 0 && spec.stat == ModStat::Speed)
        magnitude = (spec.speed_num == spec.speed_den && spec.speed_sub > 0) ? int32_t(spec.speed_sub) : int32_t(spec.speed_num) * 100 + spec.speed_den;
    else if (magnitude == 0 && spec.stat == ModStat::Ac && spec.ac_floor > 0) magnitude = spec.ac_floor;
    return magnitude;
}

bool apply_modifier(EncounterState& s, CombatantId caster, CombatantId target, const ModifierSpec& spec, std::vector<Event>& ev) {
    Combatant* t = find_mut(s, target);
    if (!t) return false;
    const int32_t magnitude = modifier_magnitude(spec);
    if (spec.stat == ModStat::TempHp) {   // granted at once; the larger pool is kept; no record
        const bool granted = spec.bonus > t->temp_hp && !t->no_regain_hp;   // EC swarm: no temp HP
        if (granted) {
            t->temp_hp = spec.bonus;
            if (!s.modifiers.empty()) drop_replaced_temp_hp(s, target, spec.id, ev);   // Phase 2.3
        }
        emit(ev, EventKind::ModifierApplied, caster, target, int32_t(spec.id), int32_t(spec.stat), magnitude);
        // Heroism keeps a record and grants again each turn; Phase 2.3 lost_on_end keeps one for the pool it granted
        if (!spec.per_turn && !(spec.lost_on_end && granted)) return true;
    }
    if (!spec.stack) {
        for (std::size_t i = 0; i < s.modifiers.size();) {
            if (s.modifiers[i].spec.id == spec.id && s.modifiers[i].target == target) remove_modifier(s, i, 2, ev); else ++i;
        }
    }
    if (spec.stat == ModStat::HeldDie)   // 7.2za: one held die per creature; a new one replaces it
        for (std::size_t i = 0; i < s.modifiers.size();) {
            if (s.modifiers[i].target == target && s.modifiers[i].spec.stat == ModStat::HeldDie) remove_modifier(s, i, 2, ev); else ++i;
        }
    if (spec.blocks & 2) end_concentration(s, target, ev);   // 7.2z Rage: concentration breaks when it starts
    ActiveModifier m;
    m.spec = spec; m.caster = caster; m.target = target;
    m.timed = make_timed(Expiry(spec.expiry), spec.rounds, current_actor(s) == (spec.expiry == 3 ? caster : target));
    s.modifiers.push_back(m);
    if (spec.stat == ModStat::Resistance) refresh_mod_cache(s);
    if (spec.stat != ModStat::TempHp) emit(ev, EventKind::ModifierApplied, caster, target, int32_t(spec.id), int32_t(spec.stat), magnitude);
    return true;
}

int modifier_flat(const EncounterState& s, CombatantId id, ModStat st, int ability) {
    int sum = 0;
    for (const auto& m : s.modifiers)
        if (!m.possession_held && !m.gated && m.target == id && mod_in_scope(m.spec, st, ability)) sum += m.spec.bonus;
    return sum;
}

int modified_ac_bonus(const EncounterState& s, CombatantId id) {
    int bonus = modifier_flat(s, id, ModStat::Ac);
    const Combatant* c = nullptr;
    for (const auto& x : s.combatants) if (x.id == id) c = &x;
    if (!c) return bonus;
    int floor_ac = 0;   // Barkskin / Mage Armor: AC is at least this before the bonuses
    for (const auto& m : s.modifiers)
        if (!m.possession_held && !m.gated && m.target == id && m.spec.stat == ModStat::Ac && m.spec.ac_floor > 0)
            floor_ac = std::max(floor_ac, int(m.spec.ac_floor) + (m.spec.ac_floor_dex ? modifier(c->abilities, Ability::Dex) : 0));
    return bonus + std::max(0, floor_ac - int(c->ac));
}

int mode_speed(const EncounterState& s, const Combatant& c, uint8_t mode) {
    if (mode == 0) return modified_speed(s, c);
    const uint8_t base = mode == 1 ? c.fly_speed() : mode == 2 ? c.swim_ft : mode == 3 ? c.climb_ft : mode == 4 ? c.burrow_ft : 0;
    if (base == 0) return -1;
    Combatant k = c;
    k.speed_ft = base;
    return modified_speed(s, k);
}

int move_allowance(const EncounterState& s, const Combatant& c, uint8_t mode) {
    if (mode == 0) return s.budget.movement_ft;
    if ((c.hp <= 0 && !c.form_cant_revert_at_zero) || c.lethargy == 2) return std::min<int>(s.budget.movement_ft, 0);   // no movement this turn at all
    const int m = mode_speed(s, c, mode);
    if (m < 0) return -1;
    const int w = modified_speed(s, c);
    return int(s.budget.movement_ft) + (m - w) * (1 + int(s.budget.dashes));
}

int modified_speed(const EncounterState& s, const Combatant& c) {
    int sp = effective_speed(c);
    if (sp <= 0) return sp;
    // 7.2zg Hypnotic Pattern (SRD: incapacitated and a speed of 0): an effect that ends on a shake awake holds speed 0
    // while it lasts (every mode: mode_speed and move_allowance read this); waking or damage ends it, and the next
    // turn's budget has the speed again.
    for (const auto& e : s.effects)
        if (e.target == c.id && (e.ends_on & kEndsOnShakeAwake)) return 0;
    for (const auto& m : s.modifiers)
        if (!m.possession_held && m.target == c.id && m.spec.stat == ModStat::Speed && m.spec.speed_den > 0)
            sp = std::max(0, sp * m.spec.speed_num / m.spec.speed_den - int(m.spec.speed_sub));
    return sp;
}

bool has_modifier_state(const EncounterState& s) { return !s.modifiers.empty(); }

uint64_t modifiers_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& m : s.modifiers) {   // application order is deterministic
        const ModifierSpec& p = m.spec;
        u32(p.id); u32(p.source); u32(m.caster); u32(m.target);
        byte(uint8_t(p.stat)); u32(uint32_t(uint16_t(p.bonus))); byte(p.die.count); byte(p.die.sides); u32(uint32_t(uint16_t(p.die.bonus)));
        byte(uint8_t(p.die_mult)); byte(uint8_t(p.mode)); byte(p.speed_num); byte(p.speed_den);
        byte(uint8_t(p.damage_type)); byte(p.has_damage_type); byte(uint8_t(p.ability)); byte(p.has_ability);
        byte(p.scope); byte(p.until_caster_turn); byte(p.concentration);
        byte(p.consume); byte(p.speed_sub); u32(uint32_t(uint16_t(p.ac_floor))); byte(p.ac_floor_dex); byte(p.per_turn);
        byte(uint8_t(p.when.size()));
        for (const Predicate& w : p.when) { byte(uint8_t(w.kind)); u32(uint32_t(uint16_t(w.a))); u32(uint32_t(uint16_t(w.b))); u32(w.mask); }
        byte(uint8_t(m.timed.kind)); u32(uint32_t(uint16_t(m.timed.rounds_left)));
        if (p.repeat_save != 0) { byte(p.repeat_save); byte(uint8_t(p.repeat_ability)); u32(uint32_t(uint16_t(p.repeat_dc))); }   // Slow
        if (m.weapon != 0) { byte(0x57); byte(m.weapon); }
        if (p.scope_ability != 0 || p.ends_early != 0 || p.blocks != 0 || p.on_end_exhaustion != 0 || m.fought || m.frenzied) {   // 7.2z
            byte(0x58); byte(p.scope_ability); byte(p.ends_early); byte(p.blocks); byte(p.on_end_exhaustion);
            byte(uint8_t(m.fought)); byte(uint8_t(m.frenzied));
        }
        if (p.held_applies != 0 || p.range_ft != 0) { byte(0x59); byte(p.held_applies); u32(p.range_ft); }
        if (p.applies_to == ModAppliesTo::Attackers) { byte(0x5B); u32(p.from_types); }
        if (p.exempt_senses != 0) { byte(0x5E); byte(p.exempt_senses); }   // 7.2zg Blur: only for such rows
        if (p.also_rolls != 0) { byte(0x5C); byte(p.also_rolls); }   // 7.2ze Bless / Bane: only for such rows   // 7.2zd: only for such rows
        if (m.mark_dropped) { byte(0x5D); u32(m.mark_dropped_stamp); }   // ward / mark follow-ups: only when set
        if (m.mark != 0) { byte(0x5A); u32(m.mark); byte(p.mark_scope); byte(uint8_t(p.chosen_ability)); }   // 7.2zc mark: only when set   // 7.2za held die   // 7.2y wielded-scope binding: only when bound (older digests unchanged)
        if (p.on_next_turn || m.zi_armed || p.save_vs_conditions || p.death_save_adv || p.heal_maximum || p.resist_all ||
            p.end_beyond_ft || p.end_caster_at_zero) {   // 7.2zi: sub-byte 0x5F, not a SIM_EVENTS tag
            byte(0x5F); byte(p.on_next_turn); byte(uint8_t(m.zi_armed)); u32(p.save_vs_conditions);
            byte(p.death_save_adv); byte(p.heal_maximum); byte(p.resist_all); u32(p.end_beyond_ft); byte(p.end_caster_at_zero);
        }
        if (m.possession_held) byte(0x61);   // possession suspend: only while a class feature is held
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

bool bonus_attack_available(const EncounterState& s, const Combatant& a, uint8_t option) {
    if (option == 0 || option > a.bonus_attacks.size() || !s.budget.bonus_action || s.budget.bonus_option != 0) return false;
    const BonusAttack& o = a.bonus_attacks[std::size_t(option - 1)];
    if (o.requires_attacks != 0) {
        uint32_t used = s.budget.attacks_used_mask & o.requires_attacks;
        if (o.different_weapon && o.attack_index < 32) used &= ~(uint32_t(1) << o.attack_index);
        if (used == 0) return false;
    }
    if (o.requires_modifier != 0) {
        bool on = false;
        for (const auto& m : s.modifiers) on = on || (m.target == a.id && m.spec.id == o.requires_modifier);
        if (!on) return false;
    }
    if (o.pool != 0 && !can_spend(s, a.id, o.pool, o.pool_cost ? o.pool_cost : uint16_t(1))) return false;
    return true;
}

}  // namespace rules5e

namespace rules5e {

bool size_within_one(Size g, Size t) { return int(t) <= int(g) + 1; }

bool apply_sourced_condition(EncounterState& s, CombatantId source, CombatantId target, Condition c, int escape_dc, std::vector<Event>& ev) {
    Combatant* t = find_mut(s, target);
    const Combatant* src = find(s, source);
    if (!t || !src || t->dead || t == src || immune_to(s, *t, c) || immune_from(s, *t, c, source)) return false;
    if (!plane_affect_refusal(*src, *t).empty()) return false;   // B19: a grapple or other sourced condition does not cross planes
    if (c == Condition::Grappled && !size_within_one(src->size, t->size)) return false;
    if (!t->has(c)) {
        add_condition(*t, c);
        emit(ev, EventKind::ConditionAdded, t->id, 0, int32_t(c));
    }
    for (auto& e : s.sourced)
        if (e.condition == c && e.target == target && e.source == source) { e.escape_dc = int16_t(escape_dc); return true; }
    s.sourced.push_back(SourcedCondition{c, target, source, int16_t(escape_dc)});
    return true;
}

CombatantId condition_source(const EncounterState& s, CombatantId target, Condition c) {
    for (const auto& e : s.sourced) if (e.condition == c && e.target == target) return e.source;
    return 0;
}

bool charmed_by(const EncounterState& s, CombatantId actor, CombatantId other) {
    for (const auto& e : s.sourced)
        if (e.condition == Condition::Charmed && e.target == actor && e.source == other && e.suppress_count == 0) return true;
    return false;
}

std::string_view target_gate_reason(const EncounterState& s, const Combatant& a, const Combatant& t, uint8_t g, bool willing) {
    if (g == 0) return {};
    if ((g & kTargetGateWilling) && willing && side_of(s, t) == side_of(s, a)) return {};
    if ((g & kTargetGateGrappledBySelf) && t.has(Condition::Grappled) && condition_source(s, t.id, Condition::Grappled) == a.id) return {};
    if ((g & kTargetGateIncapacitated) && counts_as_incapacitated(t)) return {};
    if ((g & kTargetGateRestrained) && t.has(Condition::Restrained)) return {};
    if ((g & kTargetGateCharmedBySelf) && charmed_by(s, t.id, a.id)) return {};
    if ((g & kTargetGateProne) && t.has(Condition::Prone)) return {};   // C-PG: Stomp / elk Hooves
    if (g == kTargetGateGrappledBySelf) return "target must be grappled by the user";
    if (g == kTargetGateCharmedBySelf) return "target must be charmed by the user";
    if (g == kTargetGateWilling) return "target must be willing";
    if (g == kTargetGateProne) return "target must be prone";
    if (g == (kTargetGateCharmedBySelf | kTargetGateWilling)) return "target must be charmed by the user or willing";
    return "target must be willing, grappled by the attacker, incapacitated, restrained, or prone";
}

std::vector<CombatantId> grappled_by(const EncounterState& s, CombatantId g) {
    std::vector<CombatantId> out;
    for (const auto& e : s.sourced) if (e.condition == Condition::Grappled && e.source == g) out.push_back(e.target);
    return out;
}

void prune_sourced(EncounterState& s, std::vector<Event>& ev) {
    if (s.sourced.empty()) return;
    std::vector<CombatantId> ended;   // grapple targets whose holder let go
    std::vector<SourcedCondition> released;   // Druid gap G: dropped grapples (an owned Restrained goes with them)
    for (std::size_t i = 0; i < s.sourced.size();) {
        const SourcedCondition e = s.sourced[i];
        const Combatant* t = find(s, e.target);
        const Combatant* src = find(s, e.source);
        bool drop = !t || t->dead || (!t->has(e.condition) && e.suppress_count == 0);   // 7.2zj: a suppressed charm keeps its source
        if (!drop && e.condition == Condition::Grappled && (!src || src->dead || counts_as_incapacitated(*src))) { drop = true; ended.push_back(e.target); }
        if (drop) {
            s.sourced.erase(s.sourced.begin() + std::ptrdiff_t(i));
            if (e.condition == Condition::Grappled) released.push_back(e);
        } else ++i;
    }
    for (const SourcedCondition& e : released) {
        release_grapple_restraint(s, e, ev);
        if (e.via_attack == kWhelmGrapple) end_whelm_crush(s, e.source, e.target, ev);
    }
    for (CombatantId id : ended) {
        bool still = false;
        for (const auto& e : s.sourced) still = still || (e.condition == Condition::Grappled && e.target == id);
        Combatant* t = find_mut(s, id);
        if (!still && t && t->has(Condition::Grappled)) { remove_condition(*t, Condition::Grappled); emit(ev, EventKind::ConditionRemoved, id, 0, int32_t(Condition::Grappled)); }
    }
}

bool grapple(EncounterState& s, CombatantId grappler, CombatantId target, const GrappleRider& g, uint8_t attack_index, std::vector<Event>& ev) {
    if (const Combatant* src = find(s, grappler))
        if (const Combatant* t = find(s, target); t && !plane_affect_refusal(*src, *t).empty()) return false;
    if (g.max_size >= 0) {   // Chuul pincer (Large) / Otyugh tentacle (Medium): a larger creature is not grappled
        const Combatant* t = find(s, target);
        if (!t || int(t->size) > int(g.max_size)) return false;
    }
    if (!g.extended()) return grapple(s, grappler, target, g.escape_dc, ev);
    if (g.max_grapples != 0) {   // giant crab: each claw can grapple only one target; a hit past the limit only deals damage
        int held = 0;
        for (const auto& e : s.sourced)
            if (e.condition == Condition::Grappled && e.source == grappler && e.via_attack == attack_index && e.target != target) ++held;
        if (held >= g.max_grapples) return false;
    }
    if (!apply_sourced_condition(s, grappler, target, Condition::Grappled, g.escape_dc, ev)) return false;
    SourcedCondition* mine = nullptr;
    for (auto& e : s.sourced)
        if (e.condition == Condition::Grappled && e.target == target && e.source == grappler) mine = &e;
    if (!mine) return true;
    mine->via_attack = attack_index;
    mine->exclusive = mine->exclusive || g.exclusive;
    if (g.restrains && !mine->restrains) {
        mine->restrains = true;
        Combatant* t = find_mut(s, target);
        if (t && !t->has(Condition::Restrained) && !immune_to(s, *t, Condition::Restrained) && !immune_from(s, *t, Condition::Restrained, grappler)) {
            add_condition(*t, Condition::Restrained);   // owned, like Swallow's blindness: only if it was not already there
            emit(ev, EventKind::ConditionAdded, target, 0, int32_t(Condition::Restrained));
            mine->owns_restrained = true;
        }
    }
    return true;
}

bool attack_locked(const EncounterState& s, CombatantId actor, uint8_t attack_index, CombatantId target) {
    for (const auto& e : s.sourced)
        if (e.condition == Condition::Grappled && e.exclusive && e.source == actor && e.via_attack == attack_index && e.target != target)
            return true;
    return false;
}

void release_grapple_restraint(EncounterState& s, const SourcedCondition& ended, std::vector<Event>& ev) {
    if (ended.condition != Condition::Grappled || !ended.owns_restrained) return;
    for (auto& e : s.sourced)
        if (e.condition == Condition::Grappled && e.target == ended.target && e.restrains) { e.owns_restrained = true; return; }
    for (const auto& e : s.effects)   // another live restraint (Web, a Swallow's contain, Entangle) keeps the condition
        if (!e.no_condition && e.target == ended.target && e.condition == Condition::Restrained) return;
    Combatant* t = find_mut(s, ended.target);
    if (!t || !t->has(Condition::Restrained)) return;
    remove_condition(*t, Condition::Restrained);
    emit(ev, EventKind::ConditionRemoved, ended.target, 0, int32_t(Condition::Restrained));
}

bool has_sourced_conditions(const EncounterState& s) { return !s.sourced.empty(); }

uint64_t sourced_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& e : s.sourced) { byte(uint8_t(e.condition)); u32(e.target); u32(e.source); u32(uint32_t(uint16_t(e.escape_dc))); }
    // 7.2zj: sub-byte 0x60 (not a registry tag) only when a calm is suppressing a sourced charm or fear.
    if (std::any_of(s.sourced.begin(), s.sourced.end(), [](const SourcedCondition& e) { return e.suppress_count != 0; })) {
        byte(0x60);
        for (const auto& e : s.sourced) byte(e.suppress_count);
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

namespace {

Combatant* mut_of(EncounterState& s, CombatantId id) {
    for (auto& c : s.combatants) if (c.id == id) return &c;
    return nullptr;
}

void apply_ghost_mind(Combatant& body) {
    const Combatant::PossessionOverlay& o = *body.possession_overlay;
    body.abilities.score[std::size_t(Ability::Int)] = o.ghost_int;
    body.abilities.score[std::size_t(Ability::Wis)] = o.ghost_wis;
    body.abilities.score[std::size_t(Ability::Cha)] = o.ghost_cha;
    body.save_proficiencies = 0;
    body.skill_proficiencies = 0;
    body.half_proficiency = 0;
    body.condition_immunities = o.condition_immunities | bit(Condition::Charmed) | bit(Condition::Frightened);
}

Combatant::PossessionClassBase capture_class_live(const Combatant& body) {
    Combatant::PossessionClassBase live;
    live.attacks_per_action = body.attacks_per_action;
    live.half_proficiency = body.half_proficiency;
    live.bonus_action_grants = body.bonus_action_grants;
    live.save_advantages = body.save_advantages;
    live.triggers = body.triggers;
    live.bonus_attacks = body.bonus_attacks;
    live.bonus_action_costs = body.bonus_action_costs;
    live.attacks = body.attacks;
    live.reactions = body.reactions;
    live.spell_mods = body.spell_mods;
    live.thieves_tools = body.thieves_tools;
    live.evasion = body.evasion;
    live.reckless_attack = body.reckless_attack;
    live.great_weapon_fighting = body.great_weapon_fighting;
    live.sculpt_spells = body.sculpt_spells;
    live.has_heal_bonus = body.has_heal_bonus;
    live.heal_bonus_per_level = body.heal_bonus_per_level;
    live.ac = body.ac;
    live.attack_bonus_melee = body.attack_bonus_melee;
    live.attack_bonus_ranged = body.attack_bonus_ranged;
    live.crit_min = body.crit_min;
    live.heal_bonus_flat = body.heal_bonus_flat;
    live.speed_ft = body.speed_ft;
    live.climb_ft = body.climb_ft;
    live.metamagic_known = body.metamagic_known;
    return live;
}

// Class numbers FormStats does not carry. A form's snapshot and put_stats never write these,
// so an unlink while a form is up still has to put them back or they stay stripped.
void put_class_body(Combatant& body, const Combatant::PossessionClassBase& b) {
    body.half_proficiency = b.half_proficiency;
    body.bonus_action_grants = b.bonus_action_grants;
    body.save_advantages = b.save_advantages;
    body.bonus_action_costs = b.bonus_action_costs;
    body.spell_mods = b.spell_mods;
    body.thieves_tools = b.thieves_tools;
    body.evasion = b.evasion;
    body.reckless_attack = b.reckless_attack;
    body.great_weapon_fighting = b.great_weapon_fighting;
    body.sculpt_spells = b.sculpt_spells;
    body.has_heal_bonus = b.has_heal_bonus;
    body.heal_bonus_per_level = b.heal_bonus_per_level;
    body.attack_bonus_melee = b.attack_bonus_melee;
    body.attack_bonus_ranged = b.attack_bonus_ranged;
    body.crit_min = b.crit_min;
    body.heal_bonus_flat = b.heal_bonus_flat;
    body.metamagic_known = b.metamagic_known;
}

void put_class_base(Combatant& body, const Combatant::PossessionClassBase& b) {
    put_class_body(body, b);
    body.attacks_per_action = b.attacks_per_action;
    body.triggers = b.triggers;
    body.bonus_attacks = b.bonus_attacks;
    body.reactions = b.reactions;
    body.climb_ft = b.climb_ft;
}

// AC, speed and attack to-hit / damage move by the load-time class deltas (`deltas`), applied to
// the live numbers. The attack's other fields come from `shape` (the stripped row, or the row saved
// at the link). sign is -1 while the link starts and +1 when it ends.
void apply_attack_shape(Combatant& body, const std::vector<Attack>& shape,
                        const Combatant::PossessionClassBase& deltas, int sign) {
    const auto n = std::min(body.attacks.size(), shape.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int hit = body.attacks[i].to_hit;
        const int bonus = body.attacks[i].damage.bonus;
        body.attacks[i] = shape[i];
        const int hd = i < deltas.attack_hit_delta.size() ? int(deltas.attack_hit_delta[i]) : 0;
        const int dd = i < deltas.attack_dmg_delta.size() ? int(deltas.attack_dmg_delta[i]) : 0;
        body.attacks[i].to_hit = int8_t(std::clamp(hit + sign * hd, -128, 127));
        body.attacks[i].damage.bonus = int16_t(std::clamp(bonus + sign * dd, -32768, 32767));
    }
}

void apply_class_strip(Combatant& body) {
    if (body.form != FormKind::None || !body.possession_class_base) return;
    const Combatant::PossessionClassBase& b = *body.possession_class_base;
    put_class_base(body, b);
    apply_attack_shape(body, b.attacks, b, -1);
    body.ac = int8_t(std::clamp(int(body.ac) - int(b.ac_delta), -128, 127));
    body.speed_ft = uint8_t(std::clamp(int(body.speed_ft) - int(b.speed_delta), 0, 255));
    if (body.possession_overlay) body.possession_overlay->class_stripped = true;
}

void restore_overlay_stats(Combatant& body) {
    const Combatant::PossessionOverlay& o = *body.possession_overlay;
    body.abilities.score[std::size_t(Ability::Int)] = o.body_int;
    body.abilities.score[std::size_t(Ability::Wis)] = o.body_wis;
    body.abilities.score[std::size_t(Ability::Cha)] = o.body_cha;
    body.save_proficiencies = o.save_proficiencies;
    body.skill_proficiencies = o.skill_proficiencies;
    body.condition_immunities = o.condition_immunities;
    // Design H1. Unlink while a Shapechanger, Wild Shape, or Polymorph form is up.
    // FormStats already holds AC, speed, attacks, attacks per action, triggers, reactions,
    // bonus attacks, and climb, on the live form and on the saved true form. Writing those
    // from class_live would replace the form. The class numbers FormStats does not carry
    // were stripped at the link and nothing else puts them back, so they are restored here.
    // Draconic Resilience's removed maximum goes back onto the saved true-form maximum.
    // The form's own hit-point maximum is left as it is.
    if (body.form != FormKind::None) {
        if (o.class_live) put_class_body(body, *o.class_live);
        if (o.hp_max_removed != 0 && body.base)
            body.base->hp_max = int16_t(std::min(32767, int(body.base->hp_max) + int(o.hp_max_removed)));
        return;
    }
    if (o.class_live) {
        const int ac = body.ac;
        const int speed = body.speed_ft;
        put_class_base(body, *o.class_live);
        if (o.class_stripped && body.possession_class_base) {
            const Combatant::PossessionClassBase& d = *body.possession_class_base;
            apply_attack_shape(body, o.class_live->attacks, d, +1);
            body.ac = int8_t(std::clamp(ac + int(d.ac_delta), -128, 127));
            body.speed_ft = uint8_t(std::clamp(speed + int(d.speed_delta), 0, 255));
        }
    }
    if (o.hp_max_removed != 0)
        body.hp_max = int16_t(std::min(32767, int(body.hp_max) + int(o.hp_max_removed)));
}

void suspend_charm_fear(EncounterState& s, Combatant& body, std::vector<Event>& ev) {
    uint32_t bits = 0;
    for (Condition k : {Condition::Charmed, Condition::Frightened}) {
        if (!body.has(k)) continue;
        bits |= bit(k);
        remove_condition(body, k);
        emit(ev, EventKind::ConditionRemoved, body.id, 0, int32_t(k));
    }
    for (auto& sc : s.sourced) {
        if (sc.target != body.id) continue;
        if (sc.condition != Condition::Charmed && sc.condition != Condition::Frightened) continue;
        if (sc.suppress_count < 255) ++sc.suppress_count;
    }
    body.possession_overlay->suspended_conditions = bits;
}

// The eight FormStats fields a true-form snapshot carries. The other class numbers on
// PossessionClassBase were captured at the link, before the strip. A re-apply must not
// read those off a stripped body.
//
// true_form: the live body currently holds the true form (revert just restored it, and the
// strip has not run again). Copy the eight fields as they stand.
// Otherwise, if the link already stripped the body, copy only AC, speed, and per-attack
// to-hit and damage, each plus the load-time class delta. Attack identity, dice,
// attacks per action, triggers, bonus attacks, reactions, and climb stay on the snapshot.
// If the link never stripped (no class base), the live eight fields are already the true
// ones, including an equip, and are copied whole.
//
// Audited re-apply / re-snapshot paths:
//   begin_possession          initial capture, before the strip. Not a re-apply.
//   revert_form               reapply with true_form (this function). Then the strip runs.
//   apply_form                this function (not true_form) before own_stats, then reapply
//                             while the form is up, which does not touch the snapshot.
//   recompute_derived         note_possession_gear. Equip, unequip, draw, stow, drop,
//                             pick up, hand over, a death drop, and a derive-input refresh.
//   restore_overlay_stats     writes the snapshot onto the body. Does not recapture.
//   own_stats                 reads the snapshot's eight fields. Does not write them.
//   stats_of / build_form     reads the live body for a shapechanger form. Does not write
//                             the snapshot.
void refresh_class_live_form_stats(Combatant::PossessionOverlay& o, const Combatant& body, bool true_form) {
    if (!o.class_live) return;
    Combatant::PossessionClassBase& snap = *o.class_live;
    const bool stripped = o.class_stripped && !true_form;
    if (!stripped) {
        snap.attacks_per_action = body.attacks_per_action;
        snap.triggers = body.triggers;
        snap.bonus_attacks = body.bonus_attacks;
        snap.reactions = body.reactions;
        snap.climb_ft = body.climb_ft;
        snap.attacks = body.attacks;
        snap.ac = body.ac;
        snap.speed_ft = body.speed_ft;
        return;
    }
    if (!body.possession_class_base) return;
    const Combatant::PossessionClassBase& d = *body.possession_class_base;
    snap.ac = int8_t(std::clamp(int(body.ac) + int(d.ac_delta), -128, 127));
    snap.speed_ft = uint8_t(std::clamp(int(body.speed_ft) + int(d.speed_delta), 0, 255));
    const auto n = std::min(snap.attacks.size(), body.attacks.size());
    for (std::size_t i = 0; i < n; ++i) {
        const int hd = i < d.attack_hit_delta.size() ? int(d.attack_hit_delta[i]) : 0;
        const int dd = i < d.attack_dmg_delta.size() ? int(d.attack_dmg_delta[i]) : 0;
        snap.attacks[i].to_hit = int8_t(std::clamp(int(body.attacks[i].to_hit) + hd, -128, 127));
        snap.attacks[i].damage.bonus = int16_t(std::clamp(int(body.attacks[i].damage.bonus) + dd, -32768, 32767));
    }
}

void resume_charm_fear(EncounterState& s, Combatant& body, std::vector<Event>& ev) {
    const uint32_t bits = body.possession_overlay ? body.possession_overlay->suspended_conditions : 0;
    for (auto& sc : s.sourced) {
        if (sc.target != body.id || sc.suppress_count == 0) continue;
        if (sc.condition != Condition::Charmed && sc.condition != Condition::Frightened) continue;
        --sc.suppress_count;
    }
    for (Condition k : {Condition::Charmed, Condition::Frightened}) {
        if ((bits & bit(k)) == 0 || body.has(k)) continue;
        if (body.condition_immunities & bit(k)) continue;
        add_condition(body, k);
        if (body.has(k)) emit(ev, EventKind::ConditionAdded, body.id, 0, int32_t(k));
    }
}

}  // namespace

CombatantId turn_body(const EncounterState& s) {
    const CombatantId slot = current_actor(s);
    const Combatant* c = find(s, slot);
    if (c && c->possessing != 0 && find(s, c->possessing)) return c->possessing;
    return slot;
}

uint8_t side_of(const EncounterState& s, const Combatant& c) {
    if (c.possessed_by == 0) return c.team;
    const Combatant* g = find(s, c.possessed_by);
    return g ? g->team : c.team;
}

CombatantId controller_of(const EncounterState& s, CombatantId id) {
    const Combatant* c = find(s, id);
    if (c && c->possessed_by != 0 && find(s, c->possessed_by)) return c->possessed_by;
    return id;
}

bool nonproficient_armor(const Combatant& c) {
    // SRD p.311: the ghost doesn't gain the target's proficiencies. SRD p.62: any armor or shield
    // the body wears is then armor it lacks proficiency with. The host's list is not consulted.
    if (c.possessed_by == 0) return false;
    return c.worn_armor != 0 || c.worn_shield;
}

std::string_view possession_attack_refusal(const Combatant& a, const Attack& atk) {
    if (a.possessed_by == 0 || atk.pb_in_to_hit >= 0) return {};
    return "possessed: printed attack has no proficiency split";
}

std::string_view possession_target_refusal(const Combatant& target, const SpellDef* def) {
    if (target.possessing == 0) return {};
    if (def && def->control == ControlKind::Turned && (def->target_types & bit(CreatureType::Undead)) != 0) return {};
    return "can't target a possessing ghost";
}

void reapply_possession_overlay(Combatant& body) {
    if (body.possessed_by == 0 || !body.possession_overlay) return;
    // The live scores are the form's (or the true form's) own. Capture them, then put the ghost's mind back.
    Combatant::PossessionOverlay o = *body.possession_overlay;
    o.body_int = body.abilities.score[std::size_t(Ability::Int)];
    o.body_wis = body.abilities.score[std::size_t(Ability::Wis)];
    o.body_cha = body.abilities.score[std::size_t(Ability::Cha)];
    o.save_proficiencies = body.save_proficiencies;
    o.skill_proficiencies = body.skill_proficiencies;
    o.condition_immunities = body.condition_immunities;
    // A true-form revert has just put the true form back, and the strip has not run again.
    // Refresh only the eight FormStats fields. The other class numbers stay as captured
    // at the link. A form enter does not refresh: the live body is the form, and writing
    // it would replace the true form. apply_form refreshed the snapshot before own_stats.
    if (body.form == FormKind::None) refresh_class_live_form_stats(o, body, true);
    body.possession_overlay = o;
    apply_ghost_mind(body);
    if (body.form == FormKind::None) apply_class_strip(body);
}

void note_possession_gear(Combatant& body) {
    if (body.possessed_by == 0 || body.form != FormKind::None || !body.possession_overlay) return;
    refresh_class_live_form_stats(*body.possession_overlay, body, false);
}

void suspend_class_modifiers(EncounterState& s, const Combatant& body) {
    if (!s.hooks.feature_modifiers) return;
    for (const uint32_t fid : body.possession_blocked_features) {
        for (const ModifierSpec& spec : s.hooks.feature_modifiers(s, body, fid)) {
            for (auto& m : s.modifiers) {
                if (m.possession_held || m.target != body.id || m.caster != body.id) continue;
                if (m.spec.id == spec.id) m.possession_held = true;
            }
        }
    }
    refresh_mod_cache(s);
}

void resume_class_modifiers(EncounterState& s, CombatantId body) {
    for (auto& m : s.modifiers)
        if (m.target == body) m.possession_held = false;
    refresh_mod_cache(s);
}

bool possession_immune(const EncounterState& s, CombatantId creature, CombatantId source, uint32_t spell) {
    return std::any_of(s.action_immunities.begin(), s.action_immunities.end(), [&](const ActionImmunity& im) {
        return im.creature == creature && im.spell_id == spell && (im.source == 0 || im.source == source) &&
               uint32_t(s.round) < im.until_round;
    });
}

bool possession_warded(const EncounterState& s, CombatantId target, uint32_t possessor_types) {
    return std::any_of(s.effects.begin(), s.effects.end(), [&](const ActiveSpellEffect& e) {
        return e.target == target && e.blocks_possession &&
               (e.immune_from_types == 0 || (e.immune_from_types & possessor_types) != 0);
    });
}

std::string_view begin_possession(EncounterState& s, CombatantId ghost_id, CombatantId body_id, uint32_t spell_id,
                                  uint16_t immunity_hours, uint8_t immunity_scope, std::vector<Event>& ev) {
    Combatant* ghost = mut_of(s, ghost_id);
    Combatant* body = mut_of(s, body_id);
    if (!ghost || !body || ghost == body) return "bad target";
    if (ghost->dead || body->dead) return "target is dead";
    // D16: a possessor that is already in a form cannot start the link. D13 (refuse Possession of a body
    // that is in a Change Shape form, and refuse Change Shape while possessed or possessing) stays
    // DEFERRED under D5(a): the couatl keeps its own creature type, so the ghost's humanoid gate never
    // opens on it. If a later ruling takes the form's type (D5(b)), that guard becomes live.
    if (ghost->form != FormKind::None) return "possessor is transformed";
    if (ghost->possessing != 0) return "already possessing";
    if (body->possessed_by != 0) return "target is already possessed";
    if (body->possessing != 0) return "can't possess a possessing ghost";
    if (!body->possession_refuse.empty()) return body->possession_refuse;
    if (body->possession_unsupported) return "possessed: unsupported host";
    if (!plane_affect_refusal(*ghost, *body).empty()) return plane_affect_refusal(*ghost, *body);
    Combatant::PossessionOverlay o;
    o.body_int = body->abilities.score[std::size_t(Ability::Int)];
    o.body_wis = body->abilities.score[std::size_t(Ability::Wis)];
    o.body_cha = body->abilities.score[std::size_t(Ability::Cha)];
    o.ghost_int = ghost->abilities.score[std::size_t(Ability::Int)];
    o.ghost_wis = ghost->abilities.score[std::size_t(Ability::Wis)];
    o.ghost_cha = ghost->abilities.score[std::size_t(Ability::Cha)];
    o.save_proficiencies = body->save_proficiencies;
    o.skill_proficiencies = body->skill_proficiencies;
    o.condition_immunities = body->condition_immunities;
    o.spell_id = spell_id;
    o.immunity_hours = immunity_hours;
    o.immunity_scope = immunity_scope;
    o.class_live = capture_class_live(*body);
    body->possession_overlay = o;
    ghost->possessing = body->id;
    body->possessed_by = ghost->id;
    apply_ghost_mind(*body);
    apply_class_strip(*body);
    if (body->possession_hp_bonus != 0) {
        // A link that starts in a form takes Draconic Resilience from the saved true form.
        // The form's own maximum is a different pool (Polymorph, Wild Shape) or the shared
        // live number (Shapechanger). Crediting the form's maximum, then a revert, would
        // add the bonus onto a true-form maximum that was never reduced.
        const bool in_form = body->form != FormKind::None && body->base;
        const int before = in_form ? body->base->hp_max : body->hp_max;
        const int max = std::max(1, before - int(body->possession_hp_bonus));
        if (in_form) {
            body->base->hp_max = int16_t(max);
            if (body->base->hp > body->base->hp_max) body->base->hp = body->base->hp_max;
        } else {
            body->hp_max = int16_t(max);
            if (body->hp > body->hp_max) body->hp = body->hp_max;
        }
        body->possession_overlay->hp_max_removed = int16_t(before - max);
    }
    if (body->has_readied) {
        std::erase_if(s.readied, [&](const ReadiedAction& r) { return r.actor == body->id; });
        body->has_readied = false;
        emit(ev, EventKind::ReadyExpired, body->id);
    }
    suspend_class_modifiers(s, *body);
    if (body->concentration_spell != 0) end_concentration(s, body->id, ev);   // SRD: incapacitated ends concentration
    suspend_charm_fear(s, *body, ev);
    prune_sourced(s, ev);   // grapples the body holds end (the grappler counts as incapacitated)
    // The ghost takes the body's plane. Etherealness is unavailable while the link lasts.
    ghost->plane = body->plane;
    emit(ev, EventKind::Possessed, ghost->id, body->id);
    return {};
}

void end_possession(EncounterState& s, CombatantId ghost_id, int reason, std::vector<Event>& ev, bool place) {
    Combatant* ghost = mut_of(s, ghost_id);
    if (!ghost || ghost->possessing == 0) return;
    Combatant* body = mut_of(s, ghost->possessing);
    const CombatantId body_id = ghost->possessing;
    const bool on_ghost_turn = current_actor(s) == ghost->id;
    const int moved = s.budget.moved_ft;
    const bool action_left = s.budget.action;
    const bool haste_left = s.budget.haste_action;
    if (body && body->possession_overlay) {
        const uint32_t spell = body->possession_overlay->spell_id;
        const uint16_t hours = body->possession_overlay->immunity_hours;
        const uint8_t scope = body->possession_overlay->immunity_scope;
        restore_overlay_stats(*body);
        resume_class_modifiers(s, body->id);
        resume_charm_fear(s, *body, ev);
        body->possession_overlay.reset();
        body->possessed_by = 0;
        // 24 h immunity unless the body is dead. A dead creature is not recorded.
        if (hours > 0 && spell != 0 && !body->dead)
            s.action_immunities.push_back(ActionImmunity{body->id, scope == 1 ? ghost->id : CombatantId(0), spell,
                                                         uint32_t(s.round) + uint32_t(hours) * 600u});
    } else if (body) {
        body->possessed_by = 0;
    }
    ghost->possessing = 0;
    emit(ev, EventKind::PossessionEnded, ghost->id, body_id, reason);
    if (place) s.possession_exits.push_back(PossessionExit{ghost->id, body_id, true});
    // D2: ending on the ghost's own turn carries the unspent action over. Movement is the
    // speed-switch rule: subtract the feet already moved from the ghost's speed.
    if (on_ghost_turn && !ghost->dead && ghost->hp > 0) {
        const int speed = modified_speed(s, *ghost);
        s.budget.movement_ft = int16_t(std::max(0, speed - moved));
        s.budget.action = action_left;
        s.budget.haste_action = haste_left && has_marker(s, ghost->id, ModStat::Haste);
        if (reason == 2) s.budget.bonus_action = false;
    }
}

void sweep_possession(EncounterState& s, std::vector<Event>& ev) {
    std::vector<CombatantId> ghosts;
    for (const auto& c : s.combatants) if (c.possessing != 0) ghosts.push_back(c.id);
    for (CombatantId id : ghosts) {
        const Combatant* ghost = find(s, id);
        if (!ghost || ghost->possessing == 0) continue;
        const Combatant* body = find(s, ghost->possessing);
        if (ghost->gone) { end_possession(s, id, 5, ev, false); continue; }
        if (ghost->dead || ghost->hp <= 0) { end_possession(s, id, 5, ev, !ghost->gone); continue; }
        if (!body || body->dead || body->hp <= 0) end_possession(s, id, 1, ev, true);
    }
}

}  // namespace rules5e

namespace rules5e {

std::vector<CombatantId> surprised_by_stealth(const std::vector<Combatant>& cs, const std::vector<StealthTotal>& hiders) {
    std::vector<CombatantId> out;
    for (const auto& c : cs) {
        if (c.dead) continue;
        bool any_enemy = false, noticed = false;
        const int passive = passive_perception(c, keen_surprise_bonus(c.keen_senses, c.has(Condition::Deafened)));
        for (const auto& e : cs) {
            if (e.dead) continue;
            auto side = [](const Combatant& who, const std::vector<Combatant>& all) {
                if (who.possessed_by == 0) return who.team;
                for (const auto& g : all) if (g.id == who.possessed_by) return g.team;
                return who.team;
            };
            if (side(e, cs) == side(c, cs)) continue;
            any_enemy = true;
            const StealthTotal* h = nullptr;
            for (const auto& x : hiders) if (x.id == e.id) h = &x;
            if (!h || h->total < passive) { noticed = true; break; }
        }
        if (any_enemy && !noticed) out.push_back(c.id);
    }
    return out;
}

void apply_surprise(std::vector<Combatant>& cs, const std::vector<CombatantId>& ids) {
    for (auto& c : cs)
        for (CombatantId id : ids) if (c.id == id) { c.surprised = true; c.surprised_at_start = true; }   // #158: the set kept
}

bool has_surprised(const EncounterState& s) {
    return std::any_of(s.combatants.begin(), s.combatants.end(), [](const Combatant& c) { return c.surprised; });
}

uint64_t surprised_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    for (const auto& c : s.combatants)
        if (c.surprised) for (int i = 0; i < 4; ++i) byte(uint8_t(uint32_t(c.id) >> (8 * i)));
    return h;
}

Sight derive_sight(const Combatant& v, const SightFacts& f) {
    Sight out;
    out.light_at_viewer = f.viewer.light;
    out.subject_in_sunlight = f.subject.sunlight;
    out.viewer_in_sunlight = f.viewer.sunlight;
    const auto within = [&](uint16_t r) { return r != 0 && f.distance_ft <= r; };
    const uint16_t blindsight_ft = v.blindsight_in_use_ft();   // Echolocation: no blindsight while Deafened (§79)
    Light l = f.subject.light;
    // Devil's Sight lifts only the magical-darkness block, and only inside darkvision range. The raised
    // level is dim light: the creature can see, with disadvantage on sight-based Perception.
    if (within(v.darkvision_ft) && (!f.subject.magical_darkness || v.devils_sight) && l != Light::Bright)
        l = Light(uint8_t(l) - 1);
    out.light_at_subject = l;
    const Obscured from_light = l == Light::Dark ? Obscured::Heavy : l == Light::Dim ? Obscured::Light : Obscured::None;
    // The Darkness spell sets heavy_obscured on the same tiles as magical_darkness. That heavy
    // flag is the darkness, which darkvision (with Devil's Sight) already turns into dim light.
    // Fog is heavy obscurement that is not magical darkness, on the subject or on the line, and
    // it still blocks.
    Obscured subject_obs = f.subject.obscured;
    Obscured between = f.between;
    if (v.devils_sight && within(v.darkvision_ft)) {
        if (f.subject.magical_darkness && subject_obs == Obscured::Heavy) subject_obs = Obscured::None;
        if (f.between_heavy_only_magical) between = Obscured::None;
    }
    out.obscured = std::max({from_light, subject_obs, between});
    const bool blind = v.has(Condition::Blinded);
    if (!blind && f.line_of_sight && out.obscured != Obscured::Heavy && !f.subject_invisible) out.sense = Sense::Sight;
    else if (!blind && f.line_of_sight && within(v.truesight_ft)) out.sense = Sense::Truesight;
    else if (within(blindsight_ft)) out.sense = Sense::Blindsight;
    else if (within(v.tremorsense_ft) && f.subject_grounded) out.sense = Sense::Tremorsense;
    else out.sense = Sense::None;
    if (out.sense == Sense::Sight && (within(v.truesight_ft) || within(blindsight_ft))) out.obscured = Obscured::None;
    if (out.sense == Sense::Truesight || out.sense == Sense::Blindsight) out.obscured = Obscured::None;
    out.can_see = out.sense != Sense::None;
    out.perceives = out.can_see || (f.audible && !v.has(Condition::Deafened));
    return out;
}

Sight sight(const EncounterState& s, CombatantId viewer, CombatantId subject) {
    if (!s.hooks.sight_facts) return Sight{};
    const EncounterState* b = g_sight_base ? g_sight_base : &s;
    if (!find(*b, viewer) || !find(*b, subject)) b = &s;   // created during the step (a summon): its current state
    const Combatant* v = find(*b, viewer); const Combatant* t = find(*b, subject);
    if (!v || !t) return Sight{};
    SightFacts f = s.hooks.sight_facts(*b, *v, *t);
    if (f.subject_invisible && is_outlined(s, subject)) f.subject_invisible = false;   // 7.2zg: an outlined creature can't hide in invisibility
    if (f.subject_invisible)   // 7.2zh Branding Smite: a revealed brand is visible
        for (const auto& e : s.effects)
            if (e.target == subject && e.smite_brand && e.smite_reveal) { f.subject_invisible = false; break; }
    return derive_sight(*v, f);
}

VisibleFigureView visible_figure(const EncounterState& s, CombatantId viewer, CombatantId subject) {
    VisibleFigureView v;
    for (const auto& d : s.figure_discerned)
        if (d.observer == viewer && d.subject == subject) v.discerned = true;
    if (const VisibleFigure* f = find_figure(s, subject)) {
        v.active = true;
        v.instance = f->instance;
        v.shape = f->shape;
        v.size = f->size;
        v.armor_def = f->armor_def;
        v.covered_items = f->covered_items;
    }
    return v;
}

PhysicalMismatch physical_mismatch(const EncounterState& s, CombatantId subject) {
    PhysicalMismatch m;
    const Combatant* c = find(s, subject);
    if (!c) return m;
    m.true_size = c->size;
    m.true_type = c->creature_type;
    m.true_attack_count = uint8_t(std::min<std::size_t>(255, c->attacks.size()));
    if (const VisibleFigure* f = find_figure(s, subject)) {
        m.active = true;
        m.presented_shape = f->shape;
        m.presented_size = f->size;
        m.armor_def = f->armor_def;
        m.covered_items = f->covered_items;
    }
    return m;
}

TrackAnswer track_evidence(const EncounterState& s, CombatantId subject, TrackEvidence evidence) {
    if (evidence != TrackEvidence::Physical) return TrackAnswer::Unanswered;
    for (const auto& e : s.effects) {
        if (e.target != subject) continue;
        const SpellDef* d = spell_def(s, e.spell_id);
        if (d && d->invisible_passage) return TrackAnswer::None;
    }
    return TrackAnswer::Unanswered;
}

bool is_hidden_from(const EncounterState& s, CombatantId who, CombatantId from) {
    return std::any_of(s.hidden.begin(), s.hidden.end(), [&](const EncounterState::Hidden& h) { return h.who == who && h.from == from; });
}

bool has_hidden_state(const EncounterState& s) { return !s.hidden.empty(); }

uint64_t hidden_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t x) { h ^= x; h *= 0x100000001B3ull; };
    for (int i = 0; i < 4; ++i) byte(uint8_t(uint32_t(s.hidden.size()) >> (8 * i)));
    for (const auto& e : s.hidden) {
        for (int i = 0; i < 4; ++i) byte(uint8_t(uint32_t(e.who) >> (8 * i)));
        for (int i = 0; i < 4; ++i) byte(uint8_t(uint32_t(e.from) >> (8 * i)));
        for (int i = 0; i < 2; ++i) byte(uint8_t(uint16_t(e.stealth) >> (8 * i)));
    }
    return h;
}

bool has_gaze_state(const EncounterState& s) {
    return std::any_of(s.combatants.begin(), s.combatants.end(), [](const Combatant& c) { return c.gaze_averted; });
}

uint64_t gaze_digest(const EncounterState& s, uint64_t h) {
    for (const auto& c : s.combatants) {
        if (!c.gaze_averted) continue;
        for (int i = 0; i < 4; ++i) { h ^= uint8_t(uint32_t(c.id) >> (8 * i)); h *= 0x100000001B3ull; }
    }
    return h;
}

// ---- R-G12 transforms ----
namespace {
FormStats own_stats(const Combatant& c) {
    FormStats f;
    f.abilities = c.abilities; f.hp = c.hp; f.hp_max = c.hp_max; f.ac = c.ac; f.proficiency_bonus = c.proficiency_bonus;
    f.speed_ft = c.speed_ft; f.save_proficiencies = c.save_proficiencies; f.skill_proficiencies = c.skill_proficiencies;
    f.resistances = c.resistances; f.immunities = c.immunities; f.vulnerabilities = c.vulnerabilities;
    f.condition_immunities = c.condition_immunities; f.resist_qualified = c.resist_qualified; f.immune_qualified = c.immune_qualified;
    f.attacks = c.attacks; f.multiattacks = c.multiattacks; f.attacks_per_action = c.attacks_per_action; f.size = c.size;
    f.creature_type = c.creature_type; f.roll_traits = c.roll_traits; f.triggers = c.triggers; f.reactions = c.reactions;
    f.bonus_attacks = c.bonus_attacks;
    f.fly_ft = c.fly_ft; f.swim_ft = c.swim_ft; f.climb_ft = c.climb_ft; f.burrow_ft = c.burrow_ft; f.hover = c.hover;   // feat/move-modes
    f.ability_reduction = c.ability_reduction;   // batch 3 Strength Drain
    f.keen_senses = c.keen_senses;   // Keen Senses (§30)
    f.set_senses = true;   // the saved block restores these on revert; a form that leaves set_senses false does not write them
    f.darkvision_ft = c.darkvision_ft; f.blindsight_ft = c.blindsight_ft;
    f.tremorsense_ft = c.tremorsense_ft; f.truesight_ft = c.truesight_ft;
    f.set_replace_traits = true;   // revert restores the true-form flags; other form kinds leave the gate false
    f.echolocation = c.echolocation;
    f.sunlight_sensitive = c.sunlight_sensitive;
    // Evasion is a class field. A possessed body is stripped, and class_live still holds the
    // true value. Saving the live flag would make revert write the stripped false back over
    // the value unlink just restored.
    f.evasion = c.evasion;
    if (c.possession_overlay && c.possession_overlay->class_live)
        f.evasion = c.possession_overlay->class_live->evasion;
    // The live mental scores are the ghost's. The saved block is the body's own, so a revert
    // restores them and reapply_possession_overlay puts the ghost's mind back on top.
    if (c.possession_overlay) {
        f.abilities.score[std::size_t(Ability::Int)] = c.possession_overlay->body_int;
        f.abilities.score[std::size_t(Ability::Wis)] = c.possession_overlay->body_wis;
        f.abilities.score[std::size_t(Ability::Cha)] = c.possession_overlay->body_cha;
        f.save_proficiencies = c.possession_overlay->save_proficiencies;
        f.skill_proficiencies = c.possession_overlay->skill_proficiencies;
        f.condition_immunities = c.possession_overlay->condition_immunities;
        if (c.possession_overlay->class_live) {
            const Combatant::PossessionClassBase& live = *c.possession_overlay->class_live;
            f.attacks = live.attacks;
            f.attacks_per_action = live.attacks_per_action;
            f.triggers = live.triggers;
            f.bonus_attacks = live.bonus_attacks;
            f.ac = live.ac;
            f.speed_ft = live.speed_ft;
            f.reactions = live.reactions;
            f.climb_ft = live.climb_ft;
        }
    }
    return f;
}
void put_stats(Combatant& c, const FormStats& f) {   // everything but hp / hp_max
    c.abilities = f.abilities; c.ac = f.ac; c.proficiency_bonus = f.proficiency_bonus; c.speed_ft = f.speed_ft;
    c.save_proficiencies = f.save_proficiencies; c.skill_proficiencies = f.skill_proficiencies;
    c.resistances = f.resistances; c.immunities = f.immunities; c.vulnerabilities = f.vulnerabilities;
    c.condition_immunities = f.condition_immunities; c.resist_qualified = f.resist_qualified; c.immune_qualified = f.immune_qualified;
    c.attacks = f.attacks; c.multiattacks = f.multiattacks; c.attacks_per_action = f.attacks_per_action; c.size = f.size;
    c.creature_type = f.creature_type; c.roll_traits = f.roll_traits; c.triggers = f.triggers; c.reactions = f.reactions;
    c.bonus_attacks = f.bonus_attacks;
    c.fly_ft = f.fly_ft; c.swim_ft = f.swim_ft; c.climb_ft = f.climb_ft; c.burrow_ft = f.burrow_ft; c.hover = f.hover;   // feat/move-modes
    c.ability_reduction = f.ability_reduction;   // batch 3 Strength Drain
    c.keen_senses = f.keen_senses;   // Keen Senses (§30)
    if (f.set_senses) {   // Shapechange B3: Wild Shape / Polymorph leave senses (set_senses stays false)
        c.darkvision_ft = f.darkvision_ft; c.blindsight_ft = f.blindsight_ft;
        c.tremorsense_ft = f.tremorsense_ft; c.truesight_ft = f.truesight_ft;
    }
    if (f.set_replace_traits) {   // REPLACE form traits, and the true-form restore on revert
        c.echolocation = f.echolocation;
        c.sunlight_sensitive = f.sunlight_sensitive;
        c.evasion = f.evasion;
    }
}
template <class T> void append_all(std::vector<T>& to, const std::vector<T>& from) { to.insert(to.end(), from.begin(), from.end()); }
}  // namespace

bool apply_form(Combatant& c, FormKind kind, const FormStats& f) {
    if (kind == FormKind::None || c.form != FormKind::None) return false;
    if (kind != FormKind::Shapechanger && f.hp_max <= 0) return false;
    // The true-form snapshot is about to be taken from class_live. Fold the live gear in
    // first. A stripped body contributes only AC, speed, and attack bonuses (plus the
    // class deltas). It does not contribute evasion or the other class fields.
    if (c.possessed_by != 0 && c.possession_overlay) refresh_class_live_form_stats(*c.possession_overlay, c, false);
    const FormStats own = own_stats(c);
    FormStats n = f;
    if (kind == FormKind::WildShape) {   // keeps Int / Wis / Cha, its proficiencies (and the beast's) and its features (D7)
        for (std::size_t i = 3; i < 6; ++i) n.abilities.score[i] = own.abilities.score[i];
        n.save_proficiencies |= own.save_proficiencies;
        n.skill_proficiencies |= own.skill_proficiencies;
        n.proficiency_bonus = std::max(n.proficiency_bonus, own.proficiency_bonus);
        FormStats merged = own;   // own features first (their trigger bookkeeping bits stay valid), then the beast's
        append_all(merged.roll_traits, n.roll_traits); append_all(merged.triggers, n.triggers);
        append_all(merged.reactions, n.reactions); append_all(merged.bonus_attacks, n.bonus_attacks);
        n.roll_traits = merged.roll_traits; n.triggers = merged.triggers; n.reactions = merged.reactions;
        n.bonus_attacks = merged.bonus_attacks;
    }
    c.base = own;
    put_stats(c, n);
    if (kind == FormKind::Shapechanger) {   // one HP pool: hp / hp_max stay
    } else {
        c.hp_max = n.hp_max; c.hp = n.hp_max;   // a fresh pool (temp HP stay on the creature, D8)
    }
    if (kind == FormKind::Polymorph && (c.la_max > 0 || !c.legendary.empty() || c.legendary_pool != 0)) {
        // Only a real legendary pool or Legendary Resistance is suspended. An empty Polymorph must not set
        // la_suspended: Combat::hash 0xE8 is emitted for that flag, and a plain polymorph would move every digest.
        c.la_saved_max = c.la_max;
        c.la_saved_cur = c.la_cur;
        c.la_saved_pool = c.legendary_pool;
        c.la_saved = c.legendary;
        c.la_suspended = true;
        c.la_max = 0;
        c.la_cur = 0;
        c.legendary.clear();
        c.legendary_pool = 0;
    }
    // REPLACE: no legendary actions in the new form, neither the creature's nor the form's.
    // Legendary Resistance stays on legendary_pool. la_suspended stays false so 0xE8 does not
    // grow a Polymorph trailing section; dropping la_max to 0 is already a live-pool change
    // and only happens once a REPLACE form is worn.
    if (f.drop_legendary_actions && (c.la_max > 0 || !c.legendary.empty())) {
        c.la_saved_max = c.la_max;
        c.la_saved_cur = c.la_cur;
        c.la_saved = c.legendary;
        c.la_max = 0;
        c.la_cur = 0;
        c.legendary.clear();
        c.la_actions_dropped = true;
    }
    c.form = kind;
    c.form_no_actions = f.form_no_actions;
    c.form_cant_revert_at_zero = f.form_cant_revert_at_zero;
    c.form_immune_nonmagical = f.form_immune_nonmagical;
    c.form_save_advantage = f.form_save_advantage;
    if (c.form_no_actions && c.la_max > 0) {   // mist: no legendary actions while the form lasts
        c.la_saved_max = c.la_max;
        c.la_saved_cur = c.la_cur;
        c.la_saved = c.legendary;
        c.la_max = 0;
        c.la_cur = 0;
        c.legendary.clear();
    }
    // Wild Shape, or Change Shape MERGE (FormStats::own_actions_gate). A classic Shapechanger leaves the
    // gate false and the list empty, so existing forms are unchanged.
    c.form_blocked_features = (kind == FormKind::WildShape || f.own_actions_gate) ? f.blocked_features : std::vector<uint32_t>{};
    if (c.possessed_by != 0) reapply_possession_overlay(c);   // B12: the overlay survives the form
    return true;
}

bool revert_form(Combatant& c) {
    if (c.form == FormKind::None || !c.base) return false;
    const FormStats b = *c.base;
    const bool poly = c.form == FormKind::Polymorph;
    put_stats(c, b);
    if (poly && c.la_suspended) {   // the value at transformation, not a refill
        c.la_max = c.la_saved_max;
        c.la_cur = c.la_saved_cur;
        c.legendary_pool = c.la_saved_pool;
        c.legendary = std::move(c.la_saved);
        c.la_suspended = false;
        c.la_saved_max = 0;
        c.la_saved_cur = 0;
        c.la_saved_pool = 0;
    }
    if (c.la_actions_dropped) {
        c.la_max = c.la_saved_max;
        c.la_cur = c.la_saved_cur;
        c.legendary = std::move(c.la_saved);
        c.la_actions_dropped = false;
        c.la_saved_max = 0;
        c.la_saved_cur = 0;
    }
    if (c.form_no_actions && c.la_saved_max > 0 && !c.la_suspended) {
        c.la_max = c.la_saved_max;
        c.la_cur = c.la_saved_cur;
        c.legendary = std::move(c.la_saved);
        c.la_saved_max = 0;
        c.la_saved_cur = 0;
    }
    c.form_no_actions = false;
    c.form_cant_revert_at_zero = false;
    c.form_immune_nonmagical = false;
    c.form_save_advantage = 0;
    if (c.form == FormKind::Shapechanger) {
        c.hp_max = b.hp_max; c.hp = std::min(c.hp, b.hp_max);
    } else {
        c.hp_max = b.hp_max; c.hp = b.hp;
    }
    c.form = FormKind::None; c.form_source = 0; c.form_caster = 0; c.form_archetype = 0; c.form_end_round = 0;
    c.base.reset();
    c.form_blocked_features.clear();
    if (c.possessed_by != 0) reapply_possession_overlay(c);   // B12
    return true;
}

bool has_summon_state(const EncounterState& s) { return s.summons != 0 || s.transforms != 0; }

uint64_t summons_digest(const EncounterState& s, uint64_t h) {
    auto mix = [&](uint64_t v, int bytes) {
        for (int i = 0; i < bytes; ++i) { h ^= (v >> (8 * i)) & 0xFF; h *= 0x100000001B3ull; }
    };
    mix(s.next_summon_id, 4); mix(s.summons, 4);
    for (const auto& c : s.combatants) {   // R-G12 PR 2: summon records, combatants order
        if (c.summoner == 0) continue;
        mix(c.id, 4); mix(c.summoner, 4); mix(c.summon_source, 4); mix(c.summon_group, 4);
        mix(uint8_t(c.gone), 1); mix(c.commanded, 1);
    }
    if (!s.summon_weapons.empty()) {   // R-G12 PR 3: Spiritual Weapon rows, only while one exists (other digests unchanged)
        mix(s.summon_weapons.size(), 4);
        for (const auto& w : s.summon_weapons) {
            mix(w.token_id, 4); mix(w.owner, 4); mix(w.spell_id, 4); mix(w.slot_level, 1); mix(w.end_round, 4);
            mix(uint8_t(w.has_tile), 1); mix(uint32_t(w.tile_x), 4); mix(uint32_t(w.tile_y), 4);
        }
        // 7.2zh Flame Blade: held / concentration only when some row is held (sub-byte 0xE1, not a registry tag).
        if (std::any_of(s.summon_weapons.begin(), s.summon_weapons.end(), [](const ActiveSummonWeapon& w) { return w.held; })) {
            mix(uint8_t(0xE1), 1);
            for (const auto& w : s.summon_weapons)
                mix(uint8_t((w.held ? 1u : 0u) | (w.concentration ? 2u : 0u)), 1);
        }
    }
    mix(s.transforms, 4);
    for (const auto& c : s.combatants) {
        if (c.form == FormKind::None) continue;
        mix(c.id, 4); mix(uint8_t(c.form), 1); mix(c.form_source, 4); mix(c.form_caster, 4); mix(c.form_archetype, 1);
        mix(c.form_end_round, 4);
        mix(uint16_t(c.base ? c.base->hp : 0), 2); mix(uint16_t(c.base ? c.base->hp_max : 0), 2);
    }
    // §93: per-form flags, only while one is set. A classic shapechanger form leaves them clear, so older digests stay.
    bool shape_rules = false;
    for (const auto& c : s.combatants)
        if (c.form_no_actions || c.form_cant_revert_at_zero || c.form_immune_nonmagical || c.form_save_advantage != 0)
            shape_rules = true;
    if (shape_rules) {
        mix(uint8_t(0x60), 1);   // sub-byte inside summons_digest, not a registry tag
        for (const auto& c : s.combatants) {
            if (!(c.form_no_actions || c.form_cant_revert_at_zero || c.form_immune_nonmagical || c.form_save_advantage != 0))
                continue;
            mix(c.id, 4);
            mix(uint8_t((c.form_no_actions ? 1u : 0u) | (c.form_cant_revert_at_zero ? 2u : 0u) |
                        (c.form_immune_nonmagical ? 4u : 0u)), 1);
            mix(c.form_save_advantage, 1);
        }
    }
    return h;
}

bool has_smite_state(const EncounterState& s) {
    return std::any_of(s.effects.begin(), s.effects.end(), [](const ActiveSpellEffect& e) {
        return e.smite_pending || e.smite_brand; });
}

uint64_t smite_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    auto u16 = [&](uint16_t v) { byte(uint8_t(v)); byte(uint8_t(v >> 8)); };
    for (const auto& e : s.effects) {
        if (!e.smite_pending && !e.smite_brand) continue;
        u32(e.spell_id); u32(e.caster); u32(e.target);
        byte(uint8_t((e.smite_pending ? 1 : 0) | (e.smite_brand ? 2 : 0) | (e.smite_reveal ? 4 : 0)));
        byte(e.damage.count); byte(e.damage.sides); u16(uint16_t(e.damage.bonus));
        byte(uint8_t(e.damage_type)); byte(e.slot_level); u16(e.smite_dim_ft);
    }
    return h;
}

bool has_heat_metal_state(const EncounterState& s) {
    return std::any_of(s.effects.begin(), s.effects.end(), [](const ActiveSpellEffect& e) {
        return e.heated_item != 0 || e.while_held; });
}

uint64_t heat_metal_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& e : s.effects) {
        if (e.heated_item == 0 && !e.while_held) continue;
        u32(e.spell_id); u32(e.caster); u32(e.target); u32(e.heated_item); u32(e.heated_def);
        byte(uint8_t((e.heated_worn ? 1 : 0) | (e.while_held ? 2 : 0)));
    }
    return h;
}

bool zj_effect_extra(const ActiveSpellEffect& e) {
    return e.suppress_count != 0 || e.suppress_mask != 0 || e.suppress_untracked != 0 || e.granted_fly != 0 || e.ends_on_restoration;
}

bool has_leftover_state(const EncounterState& s) {
    return std::any_of(s.combatants.begin(), s.combatants.end(), [](const Combatant& c) {
               return c.hp_max_reduction != 0 || c.lethargy != 0 || c.reckless_active; }) ||
           std::any_of(s.effects.begin(), s.effects.end(), [](const ActiveSpellEffect& e) {
               return e.escalates || e.control != 0 || zj_effect_extra(e); });
}

uint64_t leftover_digest(const EncounterState& s, uint64_t h) {
    auto byte = [&](uint8_t b) { h ^= b; h *= 0x100000001B3ull; };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) byte(uint8_t(v >> (8 * i))); };
    for (const auto& c : s.combatants) {
        if (c.hp_max_reduction == 0 && c.lethargy == 0 && !c.reckless_active) continue;
        u32(c.id); u32(uint32_t(uint16_t(c.hp_max_reduction))); byte(c.lethargy); byte(uint8_t(c.reckless_active));
    }
    byte(0xFF);   // separator: combatant records / escalating effects
    for (const auto& e : s.effects)
        if (e.escalates) { u32(e.spell_id); u32(e.caster); u32(e.target); byte(uint8_t(e.escalate_to)); }
    if (std::any_of(s.effects.begin(), s.effects.end(), [](const ActiveSpellEffect& e) { return e.control != 0; })) {
        byte(0xFE);   // 7.2v control effects: only when one exists (older digests unchanged)
        for (const auto& e : s.effects)
            if (e.control != 0) { u32(e.spell_id); u32(e.caster); u32(e.target); byte(e.control); byte(e.command_word); }
    }
    if (std::any_of(s.effects.begin(), s.effects.end(), [](const ActiveSpellEffect& e) { return zj_effect_extra(e); })) {
        byte(0x60);   // 7.2zj: not a registry tag; omitted when every new field is zero
        for (const auto& e : s.effects) {
            if (!zj_effect_extra(e)) continue;
            u32(e.spell_id); u32(e.caster); u32(e.target);
            byte(e.suppress_count); u32(e.suppress_mask); u32(e.suppress_untracked);
            byte(e.granted_fly); byte(uint8_t(e.ends_on_restoration));
        }
    }
    return h;
}

}  // namespace rules5e

namespace rules5e {

// 7.2zd Sanctuary (see encounter.hpp).
std::vector<CombatantId> ward_alternate_targets(const EncounterState& s, CombatantId actor, CombatantId warded, uint32_t spell_id,
                                                uint8_t attack_index) {
    std::vector<CombatantId> out;
    const Combatant* a = find(s, actor);
    if (!a) return out;
    const SpellDef* def = spell_id != 0 ? spell_def(s, spell_id) : nullptr;
    if (spell_id != 0 && !def) return out;
    const bool special = spell_id == 0 && attack_index == kWardSpecialAttack;   // Grapple / Shove
    if (spell_id == 0 && !special && attack_index >= a->attacks.size()) return out;
    for (const Combatant& c : s.combatants) {
        if (c.id == actor || c.id == warded || c.dead || c.gone || c.has(Condition::Warded)) continue;
        if (cover_of(s, actor, c.id, false, spell_id) == Cover::Total) continue;
        if (def) {
            if (!valid_target_type(*def, c)) continue;
            if (s.hooks.spell_target_ok && !s.hooks.spell_target_ok(s, *a, *def, c)) continue;
        } else if (special) {
            if (charmed_by(s, actor, c.id) || !size_within_one(a->size, c.size)) continue;
            if (s.hooks.targets_within && !s.hooks.targets_within(s, {actor, c.id}, 5)) continue;
        } else {
            const Attack& atk = a->attacks[attack_index];
            if (charmed_by(s, actor, c.id) || is_hidden_from(s, c.id, actor)) continue;
            // C-D D7: the same refusals as a legendary use.attack, so a Sanctuary redirect cannot
            // land on a creature the attack itself would refuse. Own-turn Attack uses this list too.
            if (!plane_affect_refusal(*a, c).empty()) continue;
            if (!possession_target_refusal(c, nullptr).empty()) continue;
            if (!target_gate_reason(s, *a, c, atk.target_requires_any, false).empty()) continue;
            if (atk.target_max_size >= 0 && int(c.size) > int(atk.target_max_size)) continue;
            if (attack_locked(s, actor, attack_index, c.id)) continue;
            const int reach = atk.ranged ? long_range_ft(atk) : int(atk.reach_or_range_ft);
            if (s.hooks.targets_within && !s.hooks.targets_within(s, {actor, c.id}, reach)) continue;
        }
        out.push_back(c.id);
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Ward / mark follow-ups (see encounter.hpp).
bool spell_harmful(const SpellDef& def) {
    auto negative_condition = [](Condition c) { return c != Condition::Invisible && c != Condition::Warded; };
    auto negative_modifier = [](const ModifierSpec& m) {
        if (m.applies_to == ModAppliesTo::Self || m.applies_to == ModAppliesTo::AlliesWithin30) return false;
        if (m.applies_to == ModAppliesTo::Attackers) return m.mode == RollMode::Advantage;   // attacks against it get easier
        if (m.bonus < 0 || (m.die.count > 0 && m.die_mult < 0) || m.repeat_save != 0) return true;
        switch (m.stat) {
        case ModStat::AttackRoll: case ModStat::Save: case ModStat::AbilityCheck: return m.mode == RollMode::Disadvantage;
        case ModStat::AttacksAgainst: return m.mode == RollMode::Advantage;
        case ModStat::Speed: return m.speed_num < m.speed_den || m.speed_sub > 0;
        case ModStat::Slow: case ModStat::MaxHp: case ModStat::NoReactions: case ModStat::NoHealing: return true;
        default: return false;
        }
    };
    auto one = [&](const SpellDef& d) {
        switch (d.kind) {
        case SpellEffectKind::SpellAttack: case SpellEffectKind::Save: case SpellEffectKind::AutoHit:
        case SpellEffectKind::DelayedDamage: case SpellEffectKind::SustainedDamage: case SpellEffectKind::HpPool:
        case SpellEffectKind::ForcedMove:
            return true;   // damage, a saving throw, or a condition imposed (Sleep)
        case SpellEffectKind::ApplyCondition: return d.applies_condition && negative_condition(d.condition);
        case SpellEffectKind::ApplyModifier: return negative_modifier(d.modifier);
        case SpellEffectKind::Descriptive: return false;   // text-only: not a harmful cast
        case SpellEffectKind::GrantFly: case SpellEffectKind::Restore: return false;   // 7.2zj: beneficial
        default: return false;
        }
    };
    if (one(def)) return true;
    for (const SpellEffect& e : def.extra_effects)
        if (one(effect_view(def, e))) return true;
    return false;
}

std::optional<std::size_t> meets_ward(const EncounterState& s, const ActionRequest& req) {
    std::size_t wi = 0;
    if (req.kind == ActionKind::Attack) {
        if (req.special > 3 || req.target == 0) return std::nullopt;   // Escape / Wake / the web: no creature attacked
        if (const Combatant* t = find(s, req.target)) wi = ward_index(s, *t, req.actor);
    } else if (req.kind == ActionKind::CastSpell && !req.sustain && req.zone_move == 0 && !req.move_mark) {
        const SpellDef* d = spell_def(s, req.spell_id);
        if (!d || d->area != AreaShape::None || !spell_harmful(*d)) return std::nullopt;
        std::vector<CombatantId> ids = req.targets;
        if (ids.empty() && req.target != 0) ids.push_back(req.target);
        for (CombatantId id : ids)
            if (const Combatant* t = find(s, id); t && (wi = ward_index(s, *t, req.actor)) != 0) break;
    }
    if (wi == 0) return std::nullopt;
    return wi - 1;
}

// 7.2zd Preserve Life (see encounter.hpp).
HealSplitCheck check_heal_split(const EncounterState& s, const Combatant& user, const FeatureSpec& spec,
                                const std::vector<HealShare>& split) {
    int total = 0;
    for (std::size_t i = 0; i < split.size(); ++i) {
        const HealShare& sh = split[i];
        const int idx = int(i);
        const Combatant* t = find(s, sh.target);
        bool dup = false;
        for (std::size_t j = 0; j < i; ++j) dup = dup || split[j].target == sh.target;
        if (!t || t->dead || t->gone || dup || sh.amount < 1) return {idx, HealSplitReason::BadTarget};
        if (spec.split_excluded & bit(t->creature_type)) return {idx, HealSplitReason::ExcludedType};
        if (t->id != user.id && spec.split_range_ft > 0 && s.hooks.targets_within &&
            !s.hooks.targets_within(s, {user.id, t->id}, int(spec.split_range_ft)))
            return {idx, HealSplitReason::OutOfRange};
        if (spec.split_cap_half) {
            const int half = int(t->hp_max) / 2;
            const int room = std::max(0, half - std::max(0, int(t->hp)));
            if (int(sh.amount) > room) return {idx, HealSplitReason::OverCap};
        }
        total += int(sh.amount);
        if (total > int(spec.split_pool)) return {idx, HealSplitReason::OverPool};
    }
    return {};
}

const char* heal_split_reason_text(HealSplitReason r) {
    switch (r) {
    case HealSplitReason::None: return "";
    case HealSplitReason::OverCap: return "heal_split: over the cap (half the hit point maximum)";
    case HealSplitReason::OutOfRange: return "heal_split: target out of range";
    case HealSplitReason::ExcludedType: return "heal_split: excluded creature type";
    case HealSplitReason::OverPool: return "heal_split: more than the pool";
    case HealSplitReason::BadTarget: return "heal_split: bad target or amount";
    }
    return "";
}

}  // namespace rules5e

namespace rules5e {
Attack effective_attack(const EncounterState& s, CombatantId id, std::size_t index) {
    const Combatant* a = find(s, id);
    if (!a || index >= a->attacks.size()) return Attack{};
    Attack out;
    if (!imbued_attack(s, *a, a->attacks[index], out)) out = a->attacks[index];
    // Strength Drain (Lich ruling): as the attack is used
    if (a->possessed_by != 0 && out.pb_in_to_hit > 0) {
        out.to_hit = int8_t(std::clamp(int(out.to_hit) - int(out.pb_in_to_hit), -128, 127));
        out.pb_in_to_hit = 0;
    }
    out.to_hit = int8_t(std::clamp(int(out.to_hit) + attack_drain_delta(*a, out, false), -128, 127));
    out.damage.bonus = int16_t(int(out.damage.bonus) + attack_drain_delta(*a, out, true));
    return out;
}
int duplicates_left(const EncounterState& s, CombatantId id) {
    int n = 0;
    for (const ActiveSpellEffect& e : s.effects) if (e.target == id) n += e.duplicates;
    return n;
}
int imbue_bonus(const WeaponImbueSpec& w, int slot) {   // 7.2zf Magic Weapon: base, then the last at_slot pair reached
    int b = w.bonus_base;
    for (const auto& [sl, bonus] : w.bonus_at_slot) if (slot >= int(sl)) b = bonus;
    return w.bonus_base > 0 ? b : 0;
}
} // namespace rules5e

namespace rules5e {
// Phase 2 jumping. The standing half is effective_speed's exhaustion halving: s /= 2, which floors.
int halved_speed_ft(int ft) {
    if (ft <= 0) return 0;
    Combatant c{};
    c.speed_ft = uint8_t(std::min(ft, 255));
    c.exhaustion_level = 2;
    return effective_speed(c);
}

int long_jump_limit_ft(const Combatant& c, bool running_start) {
    if (c.leap.long_ft > 0 && (running_start || !c.leap.needs_run)) return int(c.leap.long_ft);
    int str = std::max(0, int(c.abilities[Ability::Str]));
    if (!running_start) str = halved_speed_ft(str);
    return str;
}

int high_jump_limit_ft(const Combatant& c, bool running_start) {
    if (c.leap.high_ft > 0 && (running_start || !c.leap.needs_run)) return int(c.leap.high_ft);
    int h = 3 + modifier(c.abilities, Ability::Str);
    if (h < 0) h = 0;
    if (!running_start) h = halved_speed_ft(h);
    return h;
}

int jump_usable_ft(int limit_ft) { return limit_ft <= 0 ? 0 : (limit_ft / 5) * 5; }

void jump_landing(EncounterState& s, CombatantId id, std::vector<Event>& out) {
    Combatant* c = find_mut(s, id);
    if (!c || c->dead) return;
    const CheckResult rolled = roll_check(s, *c, Skill::Acrobatics, 10, RollMode::Normal, out);
    if (!rolled.success && !c->has(Condition::Prone) && (c->condition_immunities & bit(Condition::Prone)) == 0) {
        add_condition(*c, Condition::Prone);
        emit(out, EventKind::ConditionAdded, c->id, 0, int32_t(Condition::Prone));
    }
}

// ---- altitude PR4: falling and the Fly spell hook (SRD 5.1 Falling; docs/SRD_COMBAT_COVERAGE.md 11.8) ----
void fall(EncounterState& s, CombatantId id, int fell_ft, std::vector<Event>& out) {
    if (!find(s, id) || fell_ft <= 0) return;
    land_fall(s, id, fell_ft, out, false);
    process_deaths(s, out, nullptr);
    sweep_concentration(s, out);
    sweep_summons(s, out);
    prune_sourced(s, out);
    for (auto& c : s.combatants) if (c.dead && c.died_round == 0) c.died_round = s.round;
    check_end(s, out);
}

bool settle_falls(EncounterState& s, std::vector<Event>& out) {
    bool any = false;
    for (const auto& c : s.combatants) any = any || c.alt_ft > 0;
    if (!any || !fall_check(s, nullptr, out)) return false;
    process_deaths(s, out, nullptr);
    sweep_concentration(s, out);
    sweep_summons(s, out);
    prune_sourced(s, out);
    for (auto& c : s.combatants) if (c.dead && c.died_round == 0) c.died_round = s.round;
    check_end(s, out);
    return true;
}

bool grant_fly(EncounterState& s, CombatantId id, uint8_t fly_ft, uint32_t source) {
    Combatant* c = find_mut(s, id);
    if (!c || c->dead || fly_ft == 0) return false;
    c->granted_fly_ft = fly_ft;
    c->granted_fly_src = source;
    return true;
}

bool revoke_fly(EncounterState& s, CombatantId id, uint32_t source, std::vector<Event>& out) {
    Combatant* c = find_mut(s, id);
    if (!c || c->granted_fly_ft == 0 || (source != 0 && c->granted_fly_src != source)) return false;
    const EncounterState before = s;
    c->granted_fly_ft = 0;
    c->granted_fly_src = 0;
    if (c->alt_ft > 0 && fall_check(s, &before, out)) {
        process_deaths(s, out, nullptr);
        sweep_concentration(s, out);
        sweep_summons(s, out);
        prune_sourced(s, out);
        for (auto& k : s.combatants) if (k.dead && k.died_round == 0) k.died_round = s.round;
        check_end(s, out);
    }
    return true;
}
}  // namespace rules5e
