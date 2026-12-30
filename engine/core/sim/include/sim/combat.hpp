#pragma once
// Combat state machine v0: chunk spawns -> ECS entities + rules5e encounter; grid movement;
// opportunity attacks through rules5e LeavingReach reaction windows; the rules5e action log
// (plus each Move's destination tile) alone replays the fight.
//
// Reaction windows are owned by rules5e (#11/#15): sim flags `leaves_reach` on each Move and
// fills `hooks.in_range` from grid positions. Async: submit() may return NeedsDecision (the
// pending window lives in EncounterState; read it with pending()); answer with decide(), which
// sends rules5e::decision_request. settle() is the sync adapter for AI/tests.
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "base/math.hpp"
#include "ecs/registry.hpp"
#include "rules5e/encounter.hpp"
#include "sim/components.hpp"
#include "sim/content.hpp"
#include "sim/events.hpp"
#include "sim/grid.hpp"
#include "world/chunk.hpp"

namespace eng::sim {
class LightDriver;   // sim/light_driver.hpp

using rules5e::CombatantId;

// ---- Reaction windows: rules5e types ------------------------------------------------------
using rules5e::NeedsDecision;
using rules5e::PollOrderFn;
using rules5e::ReactionDecision;
using rules5e::ReactionOption;
using rules5e::ReactionTrigger;
using rules5e::StepStatus;
using rules5e::default_poll_order;
class Combat;

// Built-in end policies a headless scenario can name. Teams is rules5e::default_end_condition.
enum class ScenarioEndKind : uint8_t { Teams, NoPcConscious, NoPcOrNoOpponent };

// Replay input for a built-in end policy plus a round cap (parallel to surprised_at_start()).
// round_cap 0 means no cap. The value is not an input to Combat::hash; see set_scenario_end.
struct ScenarioEnd {
    ScenarioEndKind kind = ScenarioEndKind::Teams;
    uint16_t round_cap = 0;
    friend bool operator==(const ScenarioEnd&, const ScenarioEnd&) = default;
};
struct CombatTestAccess;   // tests only (sim_tests): lets a test register state rows; not part of the contract
// Sync decision adapter (AI, tests). Empty = decline.
using ReactionDeciderFn = std::function<ReactionDecision(const Combat&, const NeedsDecision&)>;

// ---- Commands ---------------------------------------------------------------------------------
enum class CommandKind : uint8_t {
    Rules,    // request: any rules5e ActionRequest for the current actor. sim fills the facts rules
              // needs (target_within_5ft, ranged disadvantage facts, Ready response details);
              // Ready with ready_kind Move uses `to` as the destination.
    Step,     // to: move the current actor one tile (8-neighbour) -> rules5e Move{leaves_reach}
    // Long or high jump. `to` is the landing tile. A long jump (`request.jump_kind` 1) must be a
    // straight 8-way line; sim walks it one adjacent tile at a time through do_step, so opportunity
    // attacks, zones and interrupts apply on the crossed tiles. A high jump (`jump_kind` 2) stays on
    // the current tile and `request.jump_ft` is the height cleared. The command is not itself logged
    // or hashed: each tile is an ordinary Move with the existing 0xE4 fold. Step stays adjacent-only.
    Jump,
};
struct Command {
    CommandKind kind = CommandKind::Rules;
    rules5e::ActionRequest request{};
    Vec2i to{};
    // LegendaryAction use.move is either a walk (`request.alt_to` 0) or a vertical change
    // on the creature's current tile, never both. `to` must be that tile. Same resolution as
    // a Step alt_to. No altitude ceiling. The per-move cap is the lesser of the mode speed and
    // the walk-derived legendary allowance. Result: Combatant::alt_ft, abs_height_ft
    // (elevation × 5 + alt_ft), and AltitudeChanged cause kAltMove.
    // Phase 1.2b: a LegendaryAction whose option has then_fly_half (Wing Attack) may add the optional flight with
    // request.move_mode 1: `to` is the tile flown to (the ordinary legendary path, per-tile opportunity attacks and
    // zones), then request.alt_to on that tile. Budget: half the fly speed. move_mode 0 declines (pre-1.2b request).
    // CastSpell of an area spell: `to` is the aim tile and sim derives the targets (the creatures inside the template)
    // when `request.targets` is empty. Opt-in: without it an area spell keeps the caller-supplied target list.
    bool aim = false;
    // Step: request.squeeze == 1 opts in to SRD Squeezing (a Large+ fits a space one size smaller; feat/size-space).
};
// Replay log entry: rules5e's LoggedStep (request + Ask decisions) plus, for Moves, the tile.
struct LogEntry {
    rules5e::LoggedStep step;
    std::optional<Vec2i> to;
};

struct SubmitResult {
    bool ok = false;
    std::string error;
    StepStatus status = StepStatus::Rejected;
    std::optional<NeedsDecision> needs;               // status == NeedsDecision
    std::vector<rules5e::ReactionRecord> reactions;   // Done: Ask decisions of the completed request
};

// Ready triggers (sim interprets rules5e's opaque trigger_id): kind << 8 | tiles.
//   TargetWithin:  the response's target ends a move within `tiles` of the readier.
//   HostileWithin: any hostile ends a move within `tiles` of the readier.
// A readied Attack also needs, when it fires: target alive, within range, line of sight (ranged).
// A readied Move goes to the Command's `to` tile (pathed at Ready time) and fires only if that
// tile is free; leaving reach on the way opens LeavingReach windows like any move.
enum class ReadyTriggerKind : uint8_t { TargetWithin = 1, HostileWithin = 2 };
constexpr uint32_t ready_trigger_id(ReadyTriggerKind k, uint8_t tiles) { return (uint32_t(k) << 8) | tiles; }

// CastSpell (v5): submit a Command{Rules, request{actor, ActionKind::CastSpell, target, ...,
// spell_id = rules5e::spell_id_of(<spell@1 content id>), spell_level = slot level (0 = cantrip),
// targets = affected creatures when not just `target`}}. The spell must be in the loaded SpellBook
// (ContentLibrary::spells()) and known by the caster (spellcasting.spells). Sim supplies the facts
// rules5e asks for: range / line of sight (spell_target_ok: self = caster only, touch = adjacent,
// else Chebyshev range in tiles with line of sight), targets_within, can_see (line of sight, not
// Blinded), can_provide_components (V/S and unpriced M always; a priced material, cost_cp > 0,
// needs the first combat-local equipment entry whose id equals components.m.item exactly and whose
// value_gp * 100 >= cost_cp; no item key = refused; a `consumed` material removes that one entry when
// the cast completes, CONTENT_CONVENTIONS §7, hashed under 0xAD once something was consumed), and reaction reach (Shield: the creature hit; Counterspell: a reactor within the
// counter spell's range of the caster). Area templates are NOT computed: the caller lists the
// creatures inside the area in `targets`. Slots are spent by rules5e.

// Team ids: the distinct team names of the combatant spawns (overrides.team, else "party" for
// characters / "monsters" for monsters), byte-sorted; id = index. Spawn-order independent.
std::optional<std::string> spawn_team_name(const world::EntitySpawn& sp, const Archetype& a, std::string* error = nullptr);

// docs/proposals/EQUIPMENT.md 7.2 / 9 (Engine Core): per-combat options. Default = every pre-equipment behaviour and hash.
//  equipment: build loadouts from character@4 equipment[] entries naming a loaded item@1 (setup order: combatant, then entry),
//    install the rules hooks loadout_of / item_def / apply_equip, recompute derived stats, keep ground items, and list PickUp /
//    HandOver in legal_actions(). Off: none of it (no loadout, no hook, no new fold).
struct CombatOptions {
    bool equipment = false;
    // §93: explicit encounter sunlight. Bright light alone is not sunlight. Default false.
    bool sunlight = false;
};

// An equipped light item as a light producer (EQUIPMENT.md 6, LIGHTING 10.1 / #233): the light id is allocated once at setup
// (item instance order) and never changes; holder_id is the creature holding or carrying it, 0 on the ground (tile = where it
// lies; carrier stays Item). lit: kHeldLit while held or on the ground (stowed lights are covered).
struct EquipmentLight {
    uint32_t light_id = 0;
    uint32_t item = 0;          // carrier_id (Carrier::Item)
    uint32_t def = 0;
    CombatantId holder_id = 0;
    Vec2i tile{};
    bool lit = false;
    // Light state (EQUIPMENT.md 6): rules5e::LightDef::states index (0 = top-level radii; a hooded lantern: 1 = hooded), from
    // HeldItem::flags bits 4-6 (rules5e::light_state_index). bright_ft / dim_ft: rules5e::light_radii (0 / 0 while unlit).
    uint8_t state = 0;
    uint16_t bright_ft = 0, dim_ft = 0;
    rules5e::LightShape shape = rules5e::LightShape::Radius;
};

// Ground item ECS entities (EQUIPMENT.md 4.4): StableId kGroundItemIdBase + instance, with TilePos and this component.
inline constexpr uint8_t kHeldRelight = 0x80;   // sim-only HeldItem flag: a lit light stowed (covered), relit when drawn
inline constexpr uint64_t kGroundItemIdBase = uint64_t(1) << 40;
struct GroundItemLink { uint32_t instance = 0, def = 0; };

class Combat {
public:
    // Spawns every chunk spawn whose archetype is in `content` as an ECS entity (StableId =
    // spawn stable_id = CombatantId). Teams: see spawn_team_name. Rolls initiative.
    static std::optional<Combat> create(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content,
                                        uint64_t seed, std::string* error = nullptr);
    // Combat spanning several chunks of one level (e.g. ChunkStreamer::resident(level)). Positions
    // are world tiles (Grid::to_world); spawns are taken in chunk-coord order, then file order,
    // so the argument order does not matter. The single-chunk overload uses the chunk-local frame
    // (as if the chunk were at (0,0)); this one uses absolute world tiles.
    static std::optional<Combat> create(ecs::Registry& reg, std::span<const world::Chunk* const> chunks,
                                        const ContentLibrary& content, uint64_t seed, std::string* error = nullptr);
    // As above with options (CombatOptions{} is identical to the overloads without them).
    static std::optional<Combat> create(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content,
                                        uint64_t seed, CombatOptions options, std::string* error = nullptr);
    static std::optional<Combat> create(ecs::Registry& reg, std::span<const world::Chunk* const> chunks,
                                        const ContentLibrary& content, uint64_t seed, CombatOptions options,
                                        std::string* error = nullptr);
    const CombatOptions& options() const noexcept { return options_; }

    // ---- Equipment (CombatOptions::equipment; EQUIPMENT.md 9) ----
    // rules5e::legal_actions plus, with equipment on, the Engine Core entries appended after them: PickUp (ground items within
    // 5 ft of the actor, instance order, hand 1 then 2), HandOver (held instance order, recipient combatant order, to
    // creatures with a loadout within 5 ft), then SetLightState (held lights in instance order: each state index, then douse).
    // Each is filtered through rules5e::equip_legal.
    std::vector<rules5e::ActionRequest> legal_actions();   // re-binds the hooks first (like submit)
    std::vector<rules5e::ActionRequest> legal_actions() const;   // the same list for AI queries (re-binds like ward_alternates)
    const rules5e::Loadout* loadout(CombatantId id) const;   // nullptr: no loadout (always with equipment off)
    const ItemDefTable* item_defs() const noexcept { return items_.get(); }
    std::vector<EquipmentLight> equipment_lights() const;    // light id order
    // One attached creature light per living carrier (not dead, not gone) whose archetype emits_light, or whose
    // ignited_illumination is ablaze. Ids are kCreatureLightIdBase plus the combatant's index. Presentation preset only.
    struct CreatureLightSource {
        uint32_t id = 0;
        uint32_t carrier = 0;
        Vec2i tile{};
        uint16_t bright_ft = 0;
        uint16_t dim_ft = 0;
        std::string preset;
        bool from_toggle = false;
    };
    std::vector<CreatureLightSource> creature_lights() const;
    bool ignited(CombatantId id) const;   // the ablaze bit; false when the creature has no toggle
    // Daylight (CONTENT_CONVENTIONS §91): one tile source per live zone whose spell carries kZoneDaylight.
    // Bright 60 / dim +60, magical light (not sunlight), spell_level = the cast slot. Ids are kDaylightLightIdBase + zone_id.
    // Not hashed: the zone already folds under 0xAB. Replay rebuilds the source from the zone.
    struct DaylightLightSource {
        uint32_t id = 0;
        uint32_t zone_id = 0;
        Vec2i tile{};
        uint16_t bright_ft = 60;
        uint16_t dim_ft = 60;
        uint8_t spell_level = 3;
    };
    std::vector<DaylightLightSource> daylight_lights() const;
    uint32_t recomputes() const noexcept { return recomputes_; }   // recompute_derived calls (diagnostics, never hashed)
    // Setup diagnostics (never hashed): rules5e::hands_overfull_error lines for creatures whose equipped holdables need more
    // hands than they have (the extra items start carried).
    const std::vector<std::string>& equipment_errors() const noexcept { return equipment_errors_; }

    // Rejected while a decision is pending.
    SubmitResult submit(const Command& cmd);
    // Answers the pending window (rules5e::decision_request). May return the next NeedsDecision.
    SubmitResult decide(const ReactionDecision& d);
    // Answers windows with `decider` until nothing is pending. Returns the final result.
    SubmitResult settle(const ReactionDeciderFn& decider);
    std::optional<NeedsDecision> pending() const { return rules5e::pending_decision(state_); }
    void set_poll_order(PollOrderFn f) { poll_order_ = std::move(f); }

    bool ended() const noexcept { return state_.ended; }
    const rules5e::EncounterState& state() const noexcept { return state_; }
    const std::vector<SimEvent>& events() const noexcept { return events_; }
    const std::vector<LogEntry>& log() const noexcept { return log_; }
    uint64_t seed() const noexcept { return seed_; }
    const Grid& grid() const noexcept { return grid_; }
    const std::vector<std::string>& team_names() const noexcept { return team_names_; }
    ecs::Registry& registry() const noexcept { return *reg_; }
    // Priced materials: the combatant's combat-local equipment (copied from content at create; consumed entries removed).
    const std::vector<EquipmentEntry>& equipment(CombatantId id) const;
    struct MaterialUse { CombatantId caster; uint32_t spell_id; uint32_t entry; uint32_t value_gp; };
    const std::vector<MaterialUse>& materials_consumed() const noexcept { return materials_used_; }

    Vec2i pos(CombatantId id) const;
    ecs::Entity entity(CombatantId id) const;
    const Archetype* archetype(CombatantId id) const;
    // Footprint (Large 2x2, Huge 3x3, Gargantuan 4x4; monster@3 / character@3 only, see Archetype::footprint).
    // Convention: pos(id) is the ANCHOR, the footprint's min-x / min-y tile, and the footprint is the square
    // [pos.x, pos.x + n) x [pos.y, pos.y + n). Spawn tiles and Step destinations are anchors. n == 1 for
    // every pre-footprint creature, which then behaves exactly as before.
    int footprint_size(CombatantId id) const;
    // feat/size-space: the size's side ignoring squeezing; may `mover` pass through `other`'s space; who covers a tile.
    int natural_footprint(CombatantId id) const;
    bool may_pass(CombatantId mover, CombatantId other) const;
    CombatantId occupant_at(Vec2i t, CombatantId except) const;
    // altitude PR2: only creatures whose vertical span overlaps [mover_abs_ft, + mover's height); mover_abs_ft == kNoHeightFt
    // (combat.cpp; what the two-argument overload passes) = any height.
    CombatantId occupant_at(Vec2i t, CombatantId except, int mover_abs_ft) const;
    bool overlaps_other(CombatantId id, Vec2i anchor, int n) const;
    // B9: the footprint at `anchor` overlaps a living creature this mover may not stop inside. Air/Water Form may stop in a
    // hostile. A swarm mover, and a swarm's tiles, do not count (the same exclusion as occupied_except).
    bool forbids_stop(CombatantId id, Vec2i anchor, int n) const;
    struct StepPlan { int n = 1; int cost = 5; uint8_t squeeze = 0; bool ends_in_other = false; };
    // allow_occupied: a jump step (B8) may enter another creature's space even when may_pass is false.
    // jump_over: a checked long jump may pass over open_air. The landing tile is still checked by do_step.
    // from_at: validate a later tile of a jump as if the mover already stood on that anchor. Empty uses pos().
    std::optional<std::string> plan_step(CombatantId mover, Vec2i to, StepPlan& plan, bool allow_squeeze = false,
                                         bool allow_occupied = false, bool jump_over = false,
                                         std::optional<Vec2i> from_at = std::nullopt) const;
    MoveCaps caps_of(CombatantId id) const;   // feat/move-modes: fly / swim / climb speeds present
    // feat/move-modes: the speed a step from `from` to `to` costing `cost` ft uses (0 walk, 1 fly, 2 swim, 3 climb);
    // 0xFF: no fitting speed has enough left; 0xFE: only flight fits and the mover is prone.
    uint8_t step_mode(CombatantId mover, Vec2i from, Vec2i to, int cost, int fp = 0) const;   // fp 0: the current footprint
    std::vector<Vec2i> footprint_tiles(CombatantId id) const { return footprint_tiles_at(id, pos(id)); }
    std::vector<Vec2i> footprint_tiles_at(CombatantId id, Vec2i anchor) const;   // row-major (y, then x)
    // Nearest-tile distance in tiles between two creatures' footprints (chebyshev for 1x1), and line of
    // sight between them: clear from any tile of one to any tile of the other (SRD: a creature may trace
    // a line from any corner of its space). Both are what reach, range and spell targeting use.
    int distance_tiles(CombatantId a, CombatantId b) const;
    bool line_of_sight(CombatantId a, CombatantId b) const;
    std::vector<Vec2i> occupied_except(CombatantId id) const;   // tiles (every footprint tile) of other non-dead combatants
    // altitude PR2: the same list without creatures whose vertical span does not overlap [abs_ft, abs_ft + id's height)
    // (engine convention, docs/SRD_COMBAT_COVERAGE.md §11.8: Medium and smaller are 1 tile tall, N x N is N tiles). Used for an airborne flyer's paths.
    std::vector<Vec2i> occupied_except(CombatantId id, int abs_ft) const;
    // altitude PR2 (docs/SIM_EVENTS.md "Altitude"): absolute height of a creature's feet = ground under it + alt_ft. The
    // ground is the MAX chunk@3 ground over its footprint (a creature stands on the highest tile it covers; 0 on chunk@1 /
    // chunk@2 maps, so abs == alt_ft there). A legendary vertical fly writes alt_ft through the same
    // AltitudeChanged (kAltMove) a Step fly does; this is the absolute height after that write.
    int abs_height_ft(CombatantId id) const;
    // CONTENT_CONVENTIONS §86. Underwater only when every footprint tile is Grid water and the feet are
    // at or below the surface (absolute height 0 or less). A dry tile, or feet above the surface, is not.
    // Installed on EncounterHooks::underwater. An empty hook is the rules default and means false.
    bool underwater(CombatantId id) const;
    // Airborne flyer: alt_ft > 0, a fly speed, not prone. It flies over terrain: difficult tiles and other creatures'
    // space cost nothing extra, obstacles lower than it and creatures it does not overlap vertically do not block.
    bool airborne(CombatantId id) const;
    // Below the ground (alt_ft < 0) on a non-water tile with a burrow speed (feat/rules-burrow-speed): tunnelling. Its
    // steps and vertical moves use move_mode 4 (the burrow speed's allowance), never the walking speed.
    bool burrowed(CombatantId id) const;
    // The caps search the AI and readied moves use (Grid::path with chunk@3 costs; the airborne variant when airborne).
    std::vector<Vec2i> path_for(CombatantId id, Vec2i from, const std::vector<Vec2i>& goals, int footprint) const;
    // altitude PR2: falls recorded for PR4 (fall damage). Sim-side bookkeeping, not hashed (the AltitudeChanged event
    // with cause kAltFall is): {creature, feet fallen}. Cleared at the start of every turn (each TurnStarted, live and
    // replay alike), so it lists only the current turn's falls; PR4 consumes them before the turn ends.
    struct Fall { CombatantId id = 0; int fell_ft = 0; };
    const std::vector<Fall>& falls() const noexcept { return falls_; }
    bool hostile(CombatantId a, CombatantId b) const;
    // A declared multiattack option by id (the `multiattack` effect's option id): the value for
    // ActionRequest::multiattack (1 + option index), or nullopt if the creature has no such option. To use it,
    // submit Command{Rules, {actor, Attack, target, attack_index = first attack of the option, multiattack = value}};
    // follow-up attacks carry the sequence's next attack_index (multiattack may stay 0). Sim copies the
    // request through unchanged; rules5e checks the order and spends the action once.
    std::optional<uint8_t> multiattack_option(CombatantId id, std::string_view option_id) const;
    // Active features (UseFeature): remaining uses (255 = unlimited), and whether usable now.
    // Would stepping `mover` from `from` to `to` leave some hostile's melee reach?
    bool would_leave_reach(CombatantId mover, Vec2i from, Vec2i to) const { return leaves_reach(mover, from, to); }
    // C-CHG (CONTENT_CONVENTIONS §74): the feet of the longest straight final stretch of this turn's completed own-turn
    // steps by `charger` toward `target` (S2), which an Attack request by it would carry as charge_straight_ft. 0 when
    // `charger` is not the turn body, when it changed position since its last step, or when no stretch qualifies.
    uint16_t charge_straight_ft(CombatantId charger, CombatantId target) const;
    // Ranged attack legality from the current positions: in long range and line of sight.
    bool can_shoot(CombatantId actor, uint8_t attack_index, CombatantId target) const;
    // Would that ranged attack roll with disadvantage (long range or a hostile within 5 ft)?
    bool ranged_disadvantage(CombatantId actor, uint8_t attack_index, CombatantId target) const;
    // ActionRequest::ally_near_target for an attack on `target` from `attacker` (Pack Tactics, Sneak Attack):
    // a same-team creature other than the attacker, conscious and not incapacitated, within 5 ft of `target`.
    bool ally_near_target(CombatantId attacker, CombatantId target) const;
    std::optional<Vec2i> readied_destination(CombatantId id) const {
        auto it = readied_dest_.find(id);
        return it == readied_dest_.end() ? std::nullopt : std::optional<Vec2i>(it->second);
    }
    // Aggressive (rules #111, VERSION_BUMP_BATCH 7.2j b): after the current actor's bonus-action Dash with
    // ActionRequest::aggressive, the movement it had before that Dash is spent first; a Step that needs the Dash's movement
    // must end nearer (footprint distance) to a hostile, not dead, that it can see from where it stands (not Blinded, line of
    // sight). False only for such a step (submit refuses it); true for every other step.
    bool aggressive_step_ok(CombatantId mover, Vec2i to) const;
    bool aggressive_step_ok(CombatantId mover, Vec2i to, int cost, int footprint) const;   // a step already priced by plan_step
    // R-G16 surprise (VERSION_BUMP_BATCH 7.2h hand-off (b)). Marks `ids` surprised (rules5e::apply_surprise) for round 1:
    // each takes only EndTurn on its first turn and cannot react until that turn ends. Setup only: refused (false, *error)
    // once any command was logged or a decision is pending, or after the encounter ended; unknown or dead ids are refused
    // too, and nothing changes on a refusal. May be called more than once before the first command (the sets add up).
    // rules5e reads `surprised` only from turn processing, never in begin_encounter, so marking right after create() is the
    // same as marking before begin_encounter. Replays must pass the same set (surprised_at_start()) to replay().
    bool apply_surprise(const std::vector<CombatantId>& ids, std::string* error = nullptr);
    // The creatures surprised by hiders' Dexterity (Stealth) totals (rules5e::surprised_by_stealth over the current
    // combatants; ties go to the hider). Pure; pass the result to apply_surprise.
    std::vector<CombatantId> surprised_by_stealth(const std::vector<rules5e::StealthTotal>& hiders) const {
        return rules5e::surprised_by_stealth(state_.combatants, hiders);
    }
    // The set given to apply_surprise (combatant order), kept after the flags clear: replay input, like the seed.
    const std::vector<CombatantId>& surprised_at_start() const noexcept { return surprised_at_start_; }
    // Replaces the policy rules checks after every later state change. An empty function restores
    // the built-in team policy and clears scenario_end(). Not applied to the begin_encounter check
    // inside create(). install_hooks() does not replace this field.
    // The function is not an input to Combat::hash. A policy that ends the fight emits EncounterEnded
    // (a = EndReason), and hash() folds that event with the rest of the stream, so a custom end
    // changes the digest only by changing the events.
    // An arbitrary function is not replay input: replay() uses the team rule with no cap unless the
    // caller passes scenario_end(). A round cap is not stored here.
    void set_end_condition(rules5e::EndConditionFn fn);
    // Records `end` and installs it. The built-in policy runs first. Round cap: when round_cap != 0
    // and state.round > round_cap, and the built-in policy returned nothing, the outcome is
    // EndReason::Custom. replay() must be given scenario_end() so it ends on the same step.
    // Teams with round_cap 0 matches the built-in policy. Hash: same as set_end_condition (the
    // EncounterEnded event, not this struct).
    void set_scenario_end(ScenarioEnd end);
    const ScenarioEnd& scenario_end() const noexcept { return scenario_end_; }
    // Petrifying Gaze (VERSION_BUMP_BATCH 7.2p): the gazers `viewer` can see now, in combatant order: every other living
    // creature with a gaze that is within that gaze's range_ft (footprint distance), in line of sight, not Invisible, while
    // the viewer is not Blinded. One visibility fact covers both directions (gazer sees viewer, viewer sees gazer) until
    // R-G13. While TurnBudget::gaze_pending the turn accepts only Command{Rules, {actor, ActionKind::GazeResponse}} with
    // avert_gaze as the caller's choice; submit fills ActionRequest::gaze_seen from this (a caller's list is replaced).
    // A UI calls it to show which gazers threaten the actor before asking whether to avert.
    std::vector<CombatantId> gaze_seen(CombatantId viewer) const;
    // R-G12 summons (7.2r, SUMMONS_TRANSFORMS.md §3.4): the key of the current turn, (round, current actor, TurnStarted
    // count). Unlike (round, turn_index) it does not change when a summon joins the order before the current actor.
    struct TurnKey {
        uint16_t round = 0; CombatantId actor = 0; uint32_t starts = 0;
        friend bool operator==(const TurnKey&, const TurnKey&) = default;
    };
    TurnKey turn_key() const { return {state_.round, rules5e::current_actor(state_), turns_started_}; }
    // R-G12 summons: is `id` a summoned creature (live or gone), and has it ended (SummonEnded; dead, its token removed)?
    bool summoned(CombatantId id) const { const Slot* s = slot(id); return s && s->summoned; }
    bool gone(CombatantId id) const { const Slot* s = slot(id); return s && s->gone; }
    // The anchors a summon cast's creatures would be placed on now (§3.1 deterministic choice), one per archetype index, or
    // empty with *error ("no unoccupied space", ...). Submit fills ActionRequest::summon_tiles from this when it is empty.
    std::vector<Vec2i> summon_tiles_for(CombatantId caster, const rules5e::SpellDef& def, const std::vector<uint8_t>& archetypes,
                                        std::string* error = nullptr) const;
    // AI queries of rules helpers that read positions through EncounterHooks (targets_within, spell_target_ok): the hooks are
    // re-bound to this Combat first (as submit does), so the answer matches what rules will check on submit.
    std::vector<CombatantId> ward_alternates(CombatantId actor, CombatantId warded, uint32_t spell_id, uint8_t attack_index) const;
    rules5e::HealSplitCheck heal_split_check(CombatantId user, const rules5e::FeatureSpec& spec,
                                             const std::vector<rules5e::HealShare>& split) const;
    uint8_t feature_uses_left(CombatantId id, uint32_t feature_id) const;
    bool can_use_feature(CombatantId id, uint32_t feature_id) const;

    // R-G13 phase 2 (LIGHTING.md §7, §10): the chunks of this combat in its own tile frame (ascending), and the offset to
    // world chunk coords (world = frame + offset; zero except for the single-chunk overload, which keeps the chunk-local frame).
    const std::vector<world::ChunkCoord>& frame_chunks() const noexcept { return frame_chunks_; }
    world::ChunkCoord frame_offset() const noexcept { return frame_offset_; }
    // Attach a light driver (not owned; null detaches). It publishes a frame now (the create-time frame) and after every
    // committed step. While its last step left a wanted halo Pending or Failed, submit() re-evaluates once and refuses
    // ("light halo pending" / "light halo failed") until the halo completes. Copies of a Combat never carry the driver.
    void attach_light_driver(LightDriver* d);
    LightDriver* light_driver() const noexcept { return light_.d; }

    // Canonical hash (StableHash) of the event stream + final positions. Golden material.
    uint64_t hash() const;
    // Altitude PR1: set a creature's Combatant::alt_ft (feet, multiple of 5) and emit SimEvent::AltitudeChanged (v12) with
    // `cause` (AltitudeCause) only when the value changes. Returns whether it changed. No gameplay path calls it yet.
    bool set_altitude(CombatantId id, int16_t alt_ft, uint8_t cause);
    // Canonical hash of the command log alone.
    uint64_t log_hash() const;

    // Area templates (VERSION_BUMP_BATCH row 7). The creatures (other than the caster) a spell's template catches when
    // aimed at `aim`, in combatant order; empty with *error set when the aim is invalid. Geometry is over footprint tiles
    // (see docs/SIM_EVENTS.md "Area templates"): range 0 is a self origin (a cone starts at the footprint centre, a
    // line starts at the caster's front edge, a cube starts at the caster and points toward `aim`; sphere / cylinder
    // are centred on the caster), range > 0 a point origin at `aim` (must be within
    // range and in line of sight of the caster). Creatures need line of sight from the origin to a tile of their footprint.
    // area_preview is that same template as a tile list (one geometry path).
    std::vector<CombatantId> area_targets(CombatantId caster, const rules5e::SpellDef& def, Vec2i aim,
                                          std::string* error = nullptr) const;
    // C-D D1a: every slot, in slot order, other than the caster, the dead and possessors, whose 3D
    // distance_tiles × 5 is at most `feet`. No line-of-sight gate. Empty sets *error to "no creature within range".
    std::vector<CombatantId> within_targets(CombatantId caster, int feet, std::string* error = nullptr) const;
    // Tiles of the template area_targets uses, so a preview cannot drift from resolution. Row-scan (y, then x) of the
    // in-bounds tiles that are inside the shape and seen from its origin (the same line of sight area_targets uses).
    // Read-only: no events and no hash change. *error, when non-null, is set only for the aim rejections area_targets
    // uses ("spell has no area", "bad caster", "aim tile out of bounds", "aim beyond range", "aim not in line of sight",
    // "aim must differ from the caster's tile") and is left unchanged on success. A valid template with nobody in it still
    // returns its tiles; it does not report "no creature in the area". Empty, and no error, means the template covers no
    // in-bounds tile.
    // Feet stay on the SpellDef and are converted with area_targets' integer division (5 ft per tile). A line whose
    // width_ft is 0 is one tile wide, because that is what area_targets does. Cylinder height is ignored (the template is
    // 2D), the same as area_targets; this does not stand in for a 3D cylinder. There is no altitude filter. The caster's
    // own tiles are included when they fall inside (a self sphere covers its footprint); area_targets still never returns
    // the caster. The origin is this caster's live footprint, not the anchor from pos(caster) (a larger footprint's centre is
    // not that tile). Pass the SpellDef area_targets already takes. There is no pending flag; that belongs to the view.
    std::vector<Vec2i> area_preview(CombatantId caster, const rules5e::SpellDef& def, Vec2i aim,
                                    std::string* error = nullptr) const;
    const rules5e::SpellDef* spell_def(uint32_t id) const;
    // R-G9 teleport (FORCED_MOVEMENT.md §3, Q8): the anchors `actor` may teleport to with `def` (a Teleport spell), row-major
    // (y, then x): footprint walkable and free, not its own tile, at most max_feet away (anchor-to-anchor Chebyshev x 5 ft), in
    // line of sight when needs_sight, and not closer to a creature it is frightened of. Callers pick one and set
    // ActionRequest::has_teleport_dest / teleport_x / teleport_y; submit re-validates it and fills teleport_feet.
    std::vector<Vec2i> legal_teleport_tiles(CombatantId actor, const rules5e::SpellDef& def) const;
    bool teleport_dest_ok(CombatantId actor, const rules5e::SpellDef& def, Vec2i dest) const;
    struct Spot { Vec2i p; int n; };   // a creature's footprint: anchor tile and side
    // ---- Cover (VERSION_BUMP_BATCH 7.2t hand-off; EncounterHooks::cover; #187 + feat/cover-from-grid) ----
    // Pure, integer only. DMG grid rule: lines from one corner of the origin footprint to every corner of the target's
    // footprint; the origin corner that gives the LEAST cover is used. A line is blocked by a tile whose interior it crosses
    // (grazing an edge or a corner does not): a blocks_sight tile is a full obstruction, another living creature's footprint
    // (not except_a / except_b) half. Degree: no line blocked = None; every line blocked by full obstructions = Total; at
    // least 3/4 of the lines blocked by full obstructions = ThreeQuarters; any line blocked (wall or creature) = Half.
    // Read-only query for R&P debug overlays and tile probes (no render coupling). origin_n / target_n are footprint sides
    // (1 = Medium, 2 = Large). except_a / except_b are combatant ids whose footprints do not count as half-cover bodies.
    rules5e::Cover cover_between(Vec2i origin, int origin_n, Vec2i target, int target_n, CombatantId except_a = 0,
                                 CombatantId except_b = 0) const;
    // altitude PR5: the same with absolute heights (ft) at the origin and target. Every DMG corner line runs from
    // origin_ft to target_ft; a tile's line height is interpolated by its centre's Manhattan distance from the origin
    // corner over the line's Manhattan length (integer, exact). A wall / higher ground (Grid::sight_top_ft) obstructs a
    // line only below its top; a creature footprint gives half cover only where the line height is within its vertical
    // span [abs, abs + body_height_ft). The 6-arg form uses each spot's ground height (0 on flat maps: unchanged).
    rules5e::Cover cover_between(Vec2i origin, int origin_n, int origin_ft, Vec2i target, int target_n, int target_ft,
                                 CombatantId except_a, CombatantId except_b) const;
    // CoverQuery form used by EncounterHooks::cover: has_origin = that single tile; otherwise the source's footprint.
    // Returns None when the target (or source, when has_origin is false) is missing, or source == target.
    rules5e::Cover cover_of(const rules5e::CoverQuery& q) const;
    // ---- Vision (VERSION_BUMP_BATCH 7.2x hand-off; EncounterHooks::sight_facts) ----
    // Per-pair facts for viewer -> subject. Pure and integer-only: LightDriver::latest() samples (or Bright / clear
    // without a driver), LOS, zone obscurement on the line (`between`), distance, Invisible, grounded, audible.
    // Rules derive Sight via derive_sight; answers are not hashed. Empty hook = Sight{} (everyone sees everyone).
    rules5e::SightFacts sight_facts_of(CombatantId viewer, CombatantId subject) const;
    // ---- R-G11 zones (VERSION_BUMP_BATCH 7.2l hand-off, ZONES_AURAS.md §3) ----
    // Geometry: a point zone is centred on its anchor tile; an aura (anchor Creature) on its owner's footprint. Sphere /
    // cylinder: Chebyshev radius size_ft (tiles); cube: side size_ft centred on the anchor (an aura: half the side around the
    // footprint). Walls (shape Line / rings) are not modelled yet: they cover no tile. `owner_at` overrides the owner's
    // footprint and `anchor_at` the anchor tile (a move being evaluated).
    bool zone_covers(const rules5e::ActiveZone& z, Vec2i tile, const Spot* owner_at = nullptr, const Vec2i* anchor_at = nullptr) const;
    // §87 aim: the eight grid rays from any tile of the caster's footprint. Every footprint tile that names a ray must name the same ray.
    bool blast_line_aim(CombatantId actor, Vec2i aim, int& dir_x, int& dir_y, std::string* err = nullptr) const;
    // Every tile zone_covers reports for `z`, in row-scan order (y, then x) over the shape's bounding box.
    // Empty for rings and shapes that cover nothing (walls). The renderer's zone overlay uses this list.
    std::vector<Vec2i> zone_tiles(const rules5e::ActiveZone& z) const;
    // §87: while a blast line is active, disperse overlapping zones whose own text says gas, vapor, vapour, or fog.
    void apply_gust();
    // Is creature `id` standing at `at` in zone `z` (any footprint tile, or every tile when `completely`)?
    bool zone_holds(const rules5e::ActiveZone& z, CombatantId id, Spot at, bool completely, const Spot* owner_at = nullptr,
                    const Vec2i* anchor_at = nullptr) const;
    // Anchor tiles a point zone may be cast at (in the spell's range, in sight, in bounds) or moved to (zone_move: within
    // ZoneSpec::move_ft of its anchor), row-major (y, then x). Empty for auras and non-zone spells.
    std::vector<Vec2i> legal_zone_tiles(CombatantId actor, const rules5e::SpellDef& def, uint32_t zone_move = 0) const;
    // Cost in feet of one step of `mover` from `from` to `to`: the grid's cost, at least 10 when it enters a kZoneDifficult zone
    // and doubled in a kZoneHalveSpeed zone (the mover not excluded), at most 20 ft per tile.
    int step_cost_ft(CombatantId mover, Vec2i from, Vec2i to) const;
    // through_creature: the step enters another creature's space (difficult terrain, SRD Moving Around Other Creatures).
    int step_cost_ft(CombatantId mover, Vec2i from, Vec2i to, int footprint, bool through_creature = false) const;
    // ---- R-G12 transforms (VERSION_BUMP_BATCH 7.2q hand-off, SUMMONS_TRANSFORMS.md §3) ----
    // The archetype form choice `index` (ActionRequest::form_archetype - 1) of transform `kind` from `source` resolves to:
    // Wild Shape: the feature's forms[index]; Polymorph (source = spell id): the index-th beast of the library (byte order of
    // ids, beasts with a challenge rating). nullptr for an unknown id / index or a shapechanger (its forms are its own block).
    const Archetype* form_archetype(CombatantId creature, rules5e::FormKind kind, uint32_t source, uint8_t index) const;
    // EncounterHooks::build_form, also used by the AI: the form's statistics, or nullopt when the form is not allowed (unknown
    // archetype, not a beast, above the CR limit, fly / swim below the druid level, or a bigger footprint that does not fit
    // at the creature's anchor). A function of content, the arguments and the board (positions are replayed identically).
    std::optional<rules5e::FormStats> build_form(const rules5e::Combatant& creature, rules5e::FormKind kind, uint32_t source,
                                                 uint8_t index, std::string* why = nullptr) const;
    // The archetype whose attack-indexed tables (ranges, grapple riders, two-handed grip) match the creature's current
    // attacks: the form's archetype in a Polymorph / Wild Shape form, else its own.
    const Archetype* attack_archetype(CombatantId id) const;
    // Polymorph's choice list (beasts with a rating, id byte order), built at create.
    const std::vector<const Archetype*>& polymorph_forms() const noexcept { return beasts_; }
    // §93 render and Rules APIs. Read-only, stable for the life of this Combat, safe every frame.
    // current_shape_id: the content Shape::id ("hybrid", "mist") while a fixed shapechanger form is worn;
    // the form's archetype id for a Change Shape pool form; empty in true form.
    std::string_view current_shape_id(CombatantId id) const;
    std::string_view shape_form(CombatantId id) const { return current_shape_id(id); }
    // True only for a known combatant whose form is None. Unknown ids, Polymorph, and Wild Shape return false.
    bool in_true_form(CombatantId id) const;
    // Sunlight only from a light_flags::kSunlight sample on the creature's tile, or CombatOptions::sunlight.
    // No light driver and sunlight false: false. Bright is not sunlight.
    bool in_sunlight(CombatantId id) const;
    // Forced free transformation into a named shapechanger form. Spends no action.
    // Refused while shape_refused holds (sunlight), same as the Shapechanger action.
    // Also refused for a dead or removed creature, while the 0 HP cant_revert_at_zero lock holds,
    // and for a named form that is not one of this creature's Shapechanger forms (or no Shapechanger trait).
    // Those refusals emit no Transformed/Reverted events and do not draw RNG.
    bool force_shape_form(CombatantId id, std::string_view form_id, std::string* error = nullptr);

private:
    bool derived_area_ = false;   // targets of the request being resolved came from area_targets (skips the per-target range check)
    // summoned / gone (R-G12): a summon slot (appended after the create-time slots) and whether it ended; `last` = its anchor
    // when it ended (its entity is destroyed at the end of that step).
    struct Slot { CombatantId id; ecs::Entity entity; const Archetype* archetype; bool summoned = false; bool gone = false; Vec2i last{}; bool ablaze = false; };
    Combat(ecs::Registry& reg, Grid grid, CombatOptions options = {}) : reg_(&reg), grid_(std::move(grid)) { options_ = options; }
    // Equipment (EQUIPMENT.md 9): options, the item table, light ids per light item, recompute inputs per loadout (sim-only,
    // derived from the replayed state, not hashed).
    CombatOptions options_{};
    std::shared_ptr<const ItemDefTable> items_;
    std::vector<std::pair<uint32_t, uint32_t>> item_lights_;   // (item instance, light id), instance order
    std::map<CombatantId, DeriveInputs> derive_seen_;
    uint32_t recomputes_ = 0;
    std::vector<std::string> equipment_errors_;
    std::vector<SimEvent> item_events_;   // ItemMoved of the step being resolved (apply_equip on state_ only), pushed by complete
    void item_moved(CombatantId actor, Vec2i tile, uint32_t instance, uint8_t reason, CombatantId holder);
    void ground_drop(rules5e::EncounterState& st, const rules5e::HeldItem& h, Vec2i at) const;
    void setup_equipment(const ContentLibrary& content);
    void apply_equip(rules5e::EncounterState& st, const rules5e::ActionRequest& req, uint8_t cost_kind);
    void equipment_after_step(const rules5e::LoggedStep& ls, const std::vector<rules5e::Event>& evs);
    void refresh_interactions(rules5e::EncounterState& st) const;
    void sync_ground_entities();
    void recompute(rules5e::EncounterState& st, CombatantId id);
    bool within_5ft(CombatantId a, Vec2i tile) const;
    // Non-owning; a copy (lookahead, replay) starts detached so only the attached Combat drives the light frames.
    struct LightLink {
        LightDriver* d = nullptr;
        LightLink() = default;
        LightLink(const LightLink&) noexcept {}
        LightLink& operator=(const LightLink&) noexcept { d = nullptr; return *this; }
        LightLink(LightLink&& o) noexcept : d(o.d) { o.d = nullptr; }
        LightLink& operator=(LightLink&& o) noexcept { d = o.d; o.d = nullptr; return *this; }
    };
    LightLink light_;
    std::vector<world::ChunkCoord> frame_chunks_;
    world::ChunkCoord frame_offset_{0, 0, 0};
    void apply_rules_events(const std::vector<rules5e::Event>& evs);
    void sync_ecs();
    void install_hooks();
    // R-G9: the rules forced_move hook (path walk / teleport, committed at once) and its farthest-first order.
    rules5e::ForcedMoveResult resolve_forced(const rules5e::ForcedMoveQuery& q);
    void set_step_context(const rules5e::ActionRequest& q) {   // which step the hook runs in (shove detection)
        shove_actor_ = q.kind == rules5e::ActionKind::Attack && q.special == 3 ? q.actor : 0;
        shove_target_ = shove_actor_ ? q.target : 0;
        step_alt_ = q.kind == rules5e::ActionKind::Move ? q.alt_to : int16_t(0);   // altitude PR3: vertical Move delta
    }
    int16_t step_alt_ = 0;
    CombatantId shove_actor_ = 0, shove_target_ = 0;
    // R-G11: membership lists of a move of `mover` from `from` to `to` (ascending zone ids; its own auras skipped), and the
    // membership changes of other creatures when `mover` owns auras (aura owner's move) or zone `moved_zone` moves to `anchor_to`.
    void zone_lists(CombatantId mover, Spot from, Spot to, rules5e::ActionRequest& q) const;
    bool zone_spec_anchor_creature(const rules5e::ActiveZone& z) const;   // an aura (moves with its owner)
    std::vector<rules5e::ZoneChange> zone_changes_for(CombatantId mover, Spot from, Spot to, uint32_t moved_zone = 0,
                                                      const Vec2i* anchor_to = nullptr) const;
    std::vector<std::pair<CombatantId, Vec2i>> forced_placed_;   // hook commits of the step being resolved, in order
    // Altitude a forced move keeps (a flyer held aloft). Applied in complete(), after placement, so fall_check still
    // sees the pre-move alt_ft. Cleared with forced_placed_.
    struct ForcedAlt { CombatantId id = 0; int16_t alt_ft = 0; };
    std::vector<ForcedAlt> forced_alt_;
    void clear_forced();
    bool space_free(CombatantId id, Vec2i t) const;
    struct LedgeAdj { uint16_t fell_ft = 0; bool set_alt = false; int16_t alt_ft = 0; };
    LedgeAdj ledge_adjust(CombatantId id, Vec2i from, Vec2i to) const;
    // Some footprint tile is climbable and none is walkable. A walkable climbable floor is not a wall.
    // Shared by subject_grounded, alt_to's climb branch and climb-down clamp, step_mode's wall branch,
    // step_altitude, step_cost, and ledge_adjust. A ground rise of more than 5 ft still selects climb mode
    // without this predicate. Callers that mean "already climbing" still require alt_ft > 0 and not airborne;
    // alt_to uses the predicate on the tile being climbed.
    bool on_climb_wall(Vec2i anchor, int fp) const;
    void note_ledge(CombatantId id, Vec2i from, Vec2i to, rules5e::ForcedMoveResult& res);
    SubmitResult finish(rules5e::StepResult sr);
    SubmitResult do_rules(rules5e::ActionRequest req, Vec2i to, bool aim = false);
    // Step alt_to geometry, shared with a legendary vertical fly. Empty string on success.
    // Does not consult a movement budget. Step checks move_allowance. A legendary move accepts
    // the change only when the cost is at most the lesser of mode_speed and the walk-derived
    // allowance (a miss of the mode speed is "not enough movement"; a miss of the allowance is
    // "legendary move exceeds speed").
    struct VerticalAlt { int16_t alt_to = 0; uint8_t mode = 0; int cost = 0; };
    // cur_alt_ft: the altitude the change is measured from. Default (none) is the creature's alt_ft. A combined
    // flight (Phase 1.2b) passes the altitude after its horizontal leg re-based to the destination ground.
    std::string resolve_vertical(CombatantId id, Vec2i at, int16_t requested, VerticalAlt& out,
                                 std::optional<int> cur_alt_ft = std::nullopt) const;
    int alt_after_leg(CombatantId id, Vec2i from, Vec2i to) const;
    SubmitResult do_step(Vec2i to, bool allow_squeeze = false, int16_t alt_to = 0, uint16_t jump_ft = 0,
                         uint8_t jump_kind = 0);
    // CommandKind::Jump. Walks the named landing through do_step. No new hash tag or EventKind.
    SubmitResult do_jump(const Command& cmd);
    // Empty when the whole line may be walked. A refusal commits no tile and spends nothing.
    std::string check_long_jump(rules5e::CombatantId mover, Vec2i landing) const;
    // The actor's latest logged request is a completed long-jump step. Another long jump must wait.
    bool landed_long_jump(rules5e::CombatantId id) const;
    SubmitResult walk_jump();
    SubmitResult resume_jump(SubmitResult done);
    // A checked jump is still open and the jumper is standing on open air at altitude 0.
    bool jump_open_over_air(rules5e::CombatantId id) const;
    // C-T T9 / E-C1: the container of a contain==1 or contain==2 effect, or 0.
    // Swallow still counts while the effect remains on a corpse. Engulf ends when the container dies.
    rules5e::CombatantId swallow_container(rules5e::CombatantId id) const;
    // Position used for distance_tiles, reach, within_ft and area templates: the container's footprint, else its own.
    Spot query_spot(rules5e::CombatantId id) const;
    int query_height(rules5e::CombatantId id) const;
    // Stored tile and altitude follow the container. Replay runs the same code; no new event kind.
    void sync_swallowed();
    // C-T T7: kind-2 exits, in order. Kind 1 and kind 4 are not placed here.
    void place_regurgitated();
    // Kind 5: engulf escape. Within 1 tile of the footprint, or the effect stays.
    void place_engulf_escape();
    // altitude PR2: the altitude consequences of a committed Move step (Moved handler; replay runs the same code).
    void step_altitude(const rules5e::ActionRequest& q, int from_ground_ft, int from_abs_ft, bool was_airborne);
    std::vector<Fall> falls_;
    void complete(const rules5e::LoggedStep& ls, const std::vector<rules5e::Event>& evs, std::optional<Vec2i> to,
                  std::optional<std::size_t> teardown_begin = std::nullopt);
    // Flip ignited_illumination after a successful UseFeature, then put the flame out on death or removal.
    // Unconscious does not clear the bit. Replay runs the same function.
    void sync_creature_lights(const rules5e::ActionRequest& q);
    // After a committed step: Daylight's 60 ft sphere overlapping a Darkness spell of slot level 3 or lower ends that
    // Darkness (ZoneEnded reason 3). Runs at cast and after a zone move. Not a hash tag: the zones are already 0xAB.
    void dispel_daylight_darkness();
    // R-G12 summons: push one rules event (counting TurnStarted), spawning the summon of a Summoned event (+ TokenSpawned).
    void push_rules_event(const rules5e::Event& e, const rules5e::LoggedStep* ls);
    void spawn_summon(const rules5e::Event& summoned, const rules5e::LoggedStep& ls);
    void register_rows(const Slot& sl);
    SimEvent token_removed(const rules5e::Event& ended);
    // R-G12: footprint bookkeeping of one Transformed / Reverted event (side change: Footprint event, a growing revert that
    // does not fit is moved to the nearest free anchor first); the events go to `out`.
    void form_footprint(const rules5e::Event& e, std::vector<SimEvent>& out);
    std::optional<Vec2i> moving_to(CombatantId id) const;   // destination of a move being resolved
    // A footprint at a position: anchor + side.
    Spot spot(CombatantId id) const { return {pos(id), footprint_size(id)}; }
    Spot spot_at(CombatantId id, Vec2i anchor) const { return {anchor, footprint_size(id)}; }
    bool los_spots(Spot a, Spot b) const;   // each spot at its footprint ground height
    bool los_spots(Spot a, int a_ft, Spot b, int b_ft) const;   // altitude PR5: absolute heights (Grid 3D LoS)
    bool summon_spot_ok(CombatantId caster, const rules5e::SpellDef& def, Spot sp, const std::vector<Spot>& placed) const;
    // Pack Tactics / Sneak Attack fact (ActionRequest::ally_near_target): a creature on the attacker's team,
    // other than the attacker, conscious and not incapacitated, within 5 ft (nearest tile) of `target`.
    bool ally_near(CombatantId attacker, Spot target) const;
    // altitude PR3: target_abs_ft is the target's absolute height (ft); the attacker's is abs_height_ft(actor).
    bool ranged_attack_facts(CombatantId actor, uint8_t attack_index, Spot from, Spot target, int target_abs_ft,
                             rules5e::ActionRequest& req, std::string* error) const;
    bool move_tile(CombatantId mover, Vec2i to, const std::vector<rules5e::Event>& evs);
    friend struct CombatTestAccess;
    friend std::optional<Combat> replay(ecs::Registry&, std::span<const world::Chunk* const>, const ContentLibrary&,
                                        uint64_t, CombatOptions, const std::vector<LogEntry>&, std::string*,
                                        const std::vector<CombatantId>&, ScenarioEnd);
    bool leaves_reach(CombatantId mover, Vec2i from, Vec2i to, int alt_delta_ft = 0) const;
    // altitude PR3: absolute height (ft) of `id` with its anchor at `anchor` (+ alt_delta_ft), and the 3D distance in tiles
    // between two creatures at given anchors / heights (grid.hpp rect_distance, 3D form).
    int abs_height_at(CombatantId id, Vec2i anchor, int alt_delta_ft = 0) const;
    int moving_abs_height(CombatantId id, Vec2i anchor) const;   // includes the pending vertical delta of the resolving Move
    int spot_distance(Spot a, int za_ft, Spot b, int zb_ft) const { return rect_distance(a.p, a.n, za_ft, b.p, b.n, zb_ft); }
    int melee_reach_tiles(CombatantId id) const;   // 0 = no melee attack
    const Slot* slot(CombatantId id) const;
    bool spell_in_reach(const rules5e::SpellDef& def, CombatantId caster, CombatantId target) const;

    ecs::Registry* reg_;
    Grid grid_;
    uint64_t seed_ = 0;
    rules5e::EncounterState state_{};
    std::vector<Slot> slots_;              // in spawn order
    const ContentLibrary* content_ = nullptr;      // R-G12: form archetypes (Wild Shape / Polymorph) resolve against it; summon choices too
    std::vector<const Archetype*> beasts_;         // R-G12: Polymorph choices (see polymorph_forms)
    std::map<CombatantId, int> form_side_;         // R-G12: footprint side of each creature in a form (derived, not hashed)
    std::vector<SimEvent> events_;
    std::vector<LogEntry> log_;
    std::vector<std::string> team_names_;
    PollOrderFn poll_order_;
    std::shared_ptr<const rules5e::SpellBook> spells_;   // content spell@1 defs (null = no spells)
    std::map<CombatantId, Vec2i> readied_dest_;   // readied Move destinations (until fired/expired)
    std::optional<Vec2i> ready_to_;               // destination of the Ready being resolved
    std::optional<Vec2i> aim_to_;                 // aim tile of the area CastSpell being resolved
    std::optional<Vec2i> step_to_;   // destination of the Move being resolved / paused (sim-only)
    // CommandKind::Jump, live only (not hashed, not logged). `next` is the tile index being resolved
    // (1..tiles). takeoff_ground is the ground under the take-off tile, in feet. Replay does not store
    // the command: it re-derives crossing vs landing from the logged Moves (see replay()).
    struct JumpCourse {
        bool active = false;
        Vec2i origin{};
        int sx = 0;
        int sy = 0;
        int tiles = 0;
        int next = 1;
        int takeoff_ground = 0;
    };
    JumpCourse jump_course_{};
    bool jump_continuing_ = false;     // an internal tile of walk_jump, not a new caller action
    bool jump_crossing_ = false;       // a middle tile: do not settle altitude and do not roll the landing
    bool jump_is_landing_ = false;     // the named landing (or a lone Step, which is its own landing)
    bool jump_must_land_ = false;      // the named landing must be standable even if more jump remains
    int jump_takeoff_ground_ = -1;     // ground under the take-off, for the landing and an interrupt fall
    int jump_run_ground_ = -1;         // replay: take-off ground of the current jump_kind 1 run
    // LegendaryAction: the destination tile finish logs (MUST-1). A move walks legendary_path_ one
    // tile at a time; legendary_step_from_/to_ are the tile the LeavingReach check is on, and
    // legendary_stop_ is the last tile kept (an interrupt does not place the creature on the
    // logged destination). Replay re-derives the path from that destination. A vertical fly
    // (alt_to != 0, destination the current tile) does not walk a path: legendary_alt_ is the
    // pending delta, and in_range sees it the way a Step's step_alt_ does.
    std::optional<Vec2i> legendary_log_to_;
    rules5e::CombatantId legendary_mover_ = 0;
    std::optional<Vec2i> legendary_to_;
    std::optional<Vec2i> legendary_origin_;
    std::optional<Vec2i> legendary_stop_;
    std::optional<Vec2i> legendary_step_from_;
    std::optional<Vec2i> legendary_step_to_;
    // While a legendary step is resolving, pos() reports this tile (the tile being left during the
    // opportunity-attack window, then the tile just kept for zone membership). The board token stays
    // put until complete(), so a paused request still reports the real origin.
    std::optional<Vec2i> legendary_pos_;
    std::vector<Vec2i> legendary_path_;
    int16_t legendary_alt_ = 0;   // 0 on a walk, so moving_abs_height is unchanged
    // Phase 1.2b combined move (Wing Attack's optional flight, `then_fly_half`, request move_mode 1): the horizontal leg
    // is legendary_path_ (walked as above, at the current height), then the vertical change legendary_fly_alt_ on the
    // tile reached, as one more hook entry (index == path size). legendary_step_alt_ is that entry's delta while its
    // LeavingReach window is open; legendary_fly_alt_kept_ is set when it is kept. All 0 / false otherwise.
    int16_t legendary_fly_alt_ = 0;
    int16_t legendary_step_alt_ = 0;
    bool legendary_fly_alt_kept_ = false;
    bool legendary_flight_ = false;
    void clear_legendary_move();
    void bind_legendary_walk();
    std::string plan_legendary_flight(rules5e::ActionRequest& req, Vec2i to);
    // Aggressive Dash of the current turn (sim-only, derived from the log, not hashed): the turn stamp (round << 16 |
    // turn_index), the dasher, and the movement left from before the Dash (spent first by its Moves).
    // R-G12: the stamp is the TurnKey (a summon inserted before the current actor shifts turn_index, not the key).
    struct AggressiveDash { TurnKey stamp{}; CombatantId actor = 0; int free_ft = 0; };
    std::optional<AggressiveDash> aggressive_;
    // C-CHG (CONTENT_CONVENTIONS §74): the turn body's run of completed own-turn one-tile Move steps this turn, keyed to
    // turn_key() and the body (sim-only, not hashed; replay rebuilds it from the replayed steps). charge_begin snapshots
    // every living creature before a step; charge_end appends the step, or resets the run on any other change of the
    // body's anchor, footprint side or altitude (and on any forced move or teleport of it).
    struct ChargePose {
        Vec2i p{}; int n = 0; int alt = 0;
        friend bool operator==(const ChargePose&, const ChargePose&) = default;
    };
    struct ChargeSnap { CombatantId id = 0; ChargePose pose{}; };
    struct ChargeStep { ChargePose from{}, to{}; uint8_t dir = 0; uint8_t mode = 0; std::vector<ChargeSnap> others{}; };
    struct ChargeTrail { TurnKey key{}; CombatantId body = 0; std::vector<ChargeStep> steps{}; };
    ChargeTrail charge_trail_{};
    ChargeTrail charge_before_{};   // steps unused: the key, the body and (in a single step's others) every creature now
    std::optional<ChargePose> charge_pose(CombatantId id) const;
    void charge_begin();
    void charge_end(const rules5e::LoggedStep& ls, const std::vector<rules5e::Event>& evs, std::optional<Vec2i> to);
    uint16_t charge_for_request(const rules5e::ActionRequest& req) const;
    std::map<CombatantId, std::vector<EquipmentEntry>> equipment_;   // combat-local (priced materials)
    // R-G12 summons: the content (build_summon / summon options; outlives the combat like the archetypes), the number of
    // create-time slots (the untagged per-slot hash fold covers only those), TurnStarted events so far, and whether the
    // spawn ids reached UINT32_MAX (every summon refused).
    std::size_t created_count_ = 0;
    uint32_t turns_started_ = 0;
    bool summon_ids_exhausted_ = false;
    std::vector<rules5e::Event> pending_removed_;   // non-teardown SummonEnded of the step being completed (TokenRemoved after)
    std::vector<MaterialUse> materials_used_;   // consumed materials, in cast order (0xAD)
    int material_entry(CombatantId caster, const rules5e::SpellDef& d) const;   // -1 = no entry provides it
    std::vector<CombatantId> surprised_at_start_;   // R-G16: apply_surprise input (combatant order)
    ScenarioEnd scenario_end_{};                    // set_scenario_end input; empty fn clears it
};

// Replays a command log from scratch (same chunk, content and seed) into `reg`.
// Returns the rebuilt combat, or nullopt + error if any command is rejected (desync).
// `surprised` (R-G16): the original combat's surprised_at_start(), applied before the first entry (empty = no surprise).
// `end`: the original combat's scenario_end(), installed before the log (Teams and round_cap 0 = the built-in
// team policy, no cap). An arbitrary set_end_condition function is not in the log; omit `end` and the replay
// uses the team rule.
std::optional<Combat> replay(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content,
                             uint64_t seed, const std::vector<LogEntry>& log, std::string* error = nullptr,
                             const std::vector<CombatantId>& surprised = {}, ScenarioEnd end = {});
std::optional<Combat> replay(ecs::Registry& reg, std::span<const world::Chunk* const> chunks, const ContentLibrary& content,
                             uint64_t seed, const std::vector<LogEntry>& log, std::string* error = nullptr,
                             const std::vector<CombatantId>& surprised = {}, ScenarioEnd end = {});
// Replays with the original combat's options (equipment on needs them: loadouts are built at create).
std::optional<Combat> replay(ecs::Registry& reg, const world::Chunk& chunk, const ContentLibrary& content, uint64_t seed,
                             CombatOptions options, const std::vector<LogEntry>& log, std::string* error = nullptr,
                             const std::vector<CombatantId>& surprised = {}, ScenarioEnd end = {});
std::optional<Combat> replay(ecs::Registry& reg, std::span<const world::Chunk* const> chunks, const ContentLibrary& content,
                             uint64_t seed, CombatOptions options, const std::vector<LogEntry>& log,
                             std::string* error = nullptr, const std::vector<CombatantId>& surprised = {},
                             ScenarioEnd end = {});

} // namespace eng::sim
