#pragma once
// Content -> rules adapters: monster@N / character@N stat blocks -> rules5e::Combatant.
#include <deque>
#include <memory>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "assets/clip_registry.hpp"
#include "assets/pack_set.hpp"
#include "assets/schema_registry.hpp"
#include "sim/equipment.hpp"
#include "sim/presentation.hpp"
#include "rules5e/spells.hpp"
#include "sim/features.hpp"
#include "rules5e/spells.hpp"
#include "rules5e/encounter.hpp"
#include "rules5e/rest.hpp"
#include "rules5e/types.hpp"

namespace eng::sim {

// SRD creature size category, from the stat block's "size".
enum class CreatureSize : uint8_t { Tiny, Small, Medium, Large, Huge, Gargantuan };
// Side of the square space a creature occupies, in tiles (5 ft each): Tiny/Small/Medium 1, Large 2,
// Huge 3, Gargantuan 4. Tiny/Small share a tile with nobody (SRD sharing rules are out of scope).
constexpr uint8_t footprint_of(CreatureSize s) noexcept {
    return s == CreatureSize::Large ? 2 : s == CreatureSize::Huge ? 3 : s == CreatureSize::Gargantuan ? 4 : 1;
}

// character@4 equipment[] entry as the sim's priced-material check sees it (CONTENT_CONVENTIONS §7): id read like
// equipment_entry_id, value_gp default 0. Every entry is kept, in array order.
struct EquipmentEntry {
    std::string id;
    uint32_t value_gp = 0;
    bool equipped = false;
    uint16_t count = 1;      // appended (EQUIPMENT.md Q10): {"item": ..., "count": N} stack size (ammunition); default 1   // appended (EQUIPMENT.md 9): {"item": ..., "equipped": true}; read only by CombatOptions::equipment
};

struct Archetype {
    std::string id;                       // "srd51.monster.goblin"
    std::string pack_id;                  // owning pack ("" when added directly via add())
    std::string schema_type;              // "monster" | "character"
    rules5e::Combatant base{};            // id/team filled per spawn
    // Per base.attacks[i]: ranged normal / long range in feet (0 for melee). rules5e::Attack keeps
    // only a uint8_t reach_or_range_ft, so sim owns the full range data.
    std::vector<uint16_t> normal_range_ft, long_range_ft;
    std::vector<FeatureDecl> features;    // declared (features[] then traits[]); feature_id = index + 1
    std::vector<ActiveFeature> active;    // usable via UseFeature (from active hooks)
    std::vector<std::string> inert_features;         // "<id> (<kind>)" pre-character@3 effect, not applied
    std::vector<std::string> unsupported_features;   // "<id> (<kind>)" with no registered hook
    // Pre-@3 descriptive defenses / extra damage entries carried by the file (migration marker
    // "inert_mechanics"): listed, never applied (docs/CONTENT_COMPAT.md).
    std::vector<std::string> inert_mechanics;
    // monster@4 / character@4 `save_effect` actions (VERSION_BUMP_BATCH 2.3): each compiles to a synthetic rules5e
    // SpellDef (id = spell_id_of("<archetype id>#<action id>"), is_spell = false) registered in the library's
    // SpellBook and appended to Combatant::spells_known. Combat::create registers the usage rows.
    struct SaveAction {
        std::string id;                 // content action id
        uint32_t spell_id = 0;
        uint8_t usage_kind = 0;         // SpellDef::usage_kind: 0 at-will, 1 recharge, 2 per-day / per-rest, 3 pool
        // monster@7 shares_recharge_with. 0 = own spell_id. A follower stores the leader SpellDef id. Not hashed.
        uint32_t usage_key = 0;
        bool recharge_follower = false; // built-in AI never picks a follower. Scripted and player requests still can.
        uint32_t pool_id = 0;           // usage_kind 3: spell_id_of(resources[].id)
        uint16_t pool_max = 0, pool_start = 0;
        uint8_t pool_cost = 0;
        Recharge pool_recharge = Recharge::None;
        uint8_t uses = 0;               // usage_kind 2
        Recharge recharge = Recharge::None;   // usage_kind 2
        bool area = false;              // has an area template (the AI never picks these before the area-template row).
                                        // monster@5 area_effect always sets this: one synthetic SpellDef on the spell area path.
        uint16_t range_ft = 0;
        bool teleport = false;          // batch 3 `teleport` action (blink dog): needs a destination, the AI skips it
        bool rider_only = false;        // B3b: not a standalone action; only the multiattack free rider (chuul Tentacles)
        bool leap = false;              // B8: Deadly Leap. The built-in AI does not declare a jump or pick a landing.
        bool whirl = false;             // B10: Whirlwind. The built-in AI does not pick a random fling.
        bool whelm = false;             // B11: Whelm. The built-in AI does not use it.
        bool ethereal = false;          // B19: Etherealness. The built-in AI does not toggle planes.
        bool illusory = false;          // visible figure: the built-in AI does not start or end it.
        bool passage = false;           // Invisible Passage: the built-in AI does not use it.
        bool healing_touch = false;     // Healing Touch: the built-in AI does not use it (it would heal the current foe).
        bool create_zone = false;       // §86 Ink Cloud / Darkness Aura. The built-in AI does not choose these.
    };
    std::vector<SaveAction> save_actions;
    // resources[] (row 13): pools Combat::create registers (resolved against the archetype's level / abilities at load).
    // `unlimited` table entries register no pool. legendary_resistance names the pool base.legendary_pool points at.
    struct Resource { std::string id; uint32_t pool_id = 0; uint16_t max = 0, start = 0; uint8_t recharge = 0; };   // recharge: FeatureRecharge
    std::vector<Resource> resources;
    // slot_recovery features (Arcane Recovery / Natural Recovery, VERSION_BUMP_BATCH 7.2n hand-off 1): one spec per
    // declaration (feature_id = 1-based index in features). Never registered by Combat::create (rests stay outside Combat
    // and its hash); sim::register_slot_recovery puts the FeatureUses rows into a kept roster.
    std::vector<rules5e::SlotRecoverySpec> slot_recovery;
    std::vector<std::string> unlimited_resources;
    // UseFeature specs (row 13: usage.pool / cost, grant_action, heal_pool), by feature_id; hooks.feature_spec reads them.
    std::map<uint32_t, rules5e::FeatureSpec> feature_specs;
    // apply_modifier features (row 12): the modifier rows hooks.feature_modifiers hands to rules, by feature_id (1-based index in features)
    std::map<uint32_t, std::vector<rules5e::ModifierSpec>> feature_modifiers;
    // on_hit[] kind "grapple" (R-G8): attack index -> the rider (escape DC; Druid gap G appends restrains / exclusive /
    // max_grapples); a hit by that attack grapples the target (sim calls rules5e::grapple).
    std::map<uint8_t, rules5e::GrappleRider> grapple_on_hit;
    // R-G7 v0 wield model: attack ids of versatile melee weapons held in two hands (the stat block carries no shield).
    // Keyed by attack id, not by index in base.attacks. A true form or a later form is a subset of that list, so an index
    // there is a different attack. The AI sets ActionRequest::two_handed_grip for such an attack unless the creature has a
    // two-weapon bonus option.
    std::vector<std::string> two_handed_grip;
    bool two_handed_grip_for(std::string_view attack_id) const {
        for (const std::string& grip_id : two_handed_grip) if (grip_id == attack_id) return true;
        return false;
    }
    std::vector<uint32_t> trigger_spell_ids;
    // batch 3 ghast Stench: monster@5 "aura" traits -> synthetic Zone SpellDefs (built by the hook, registered by
    // ContentLibrary::add); Combat::create attaches one feature aura per id to each spawn of this archetype.
    std::vector<rules5e::SpellDef> aura_defs;
    std::vector<uint32_t> aura_spell_ids;   // synthetic Save SpellDefs of area_save riders and gaze features (SpellBook only, not spells_known)
    // monster@7 legendary effect bodies compiled to synthetic SpellDefs (SpellBook only, not spells_known,
    // so they are not ordinary actions). Erased with the archetype on replace.
    std::vector<uint32_t> legendary_effect_ids;
    std::vector<std::string> forward_compat;         // monster@4 / character@4 "forward_compat" flags: listed, ignored
    CreatureSize size = CreatureSize::Medium;        // stat block "size"
    // Side of the footprint in tiles: footprint_of(size) for monster@3 / character@3, always 1 for
    // pre-@3 content (its size was descriptive; migration marker "size" in inert_mechanics).
    uint8_t footprint = 1;
    // EC swarm: a monster tagged "swarm" (SRD "Swarm" trait): shares spaces both ways (Combat::occupied_except) and cannot regain
    // HP or gain temp HP (Combatant::no_regain_hp). Squeezing through Tiny openings needs no grid change (no sub-tile openings).
    bool swarm = false;
    // Change Shape pool facts (D4, D4(e), D4(f), D7b). Content-only: not copied onto the combatant and not hashed.
    // pool_spellcasting: a spellcasting object, or a trait id spellcasting / innate_spellcasting (descriptive innate counts).
    // pool_nonattack: an action that is not a melee or ranged weapon attack or multiattack, or any reactions[] / bonus_actions[] entry
    // (the Parry exclusion: offering the form would drop a printed capability).
    // pool_bite: an attack whose id or name contains "bite" (D4(e), until the bite rule is built).
    // pool_shapechanger: a live shapechanger or Change Shape form feature (a nested form).
    // pool_uncarried (D4(f)): a compiled trait of kind bonus_action_grant, aggressive, or reckless_attack; any
    // usage whose kind is per_rest, per_day, recharge, or pool (a trait, an action, or a nested effect); or a
    // resources[] pool. Same reason as Parry: the bonus action or trait is lost (those fields are not in
    // FormStats), or the per-archetype row is not registered for the form, so a limited use becomes unlimited.
    bool magic_weapons = false;
    bool pool_spellcasting = false;
    bool pool_nonattack = false;
    bool pool_bite = false;
    bool pool_shapechanger = false;
    bool pool_uncarried = false;
    std::vector<std::string> spell_ids;   // spellcasting.spells content ids (monster@3 / character@3)
    std::vector<std::string> innate_spell_ids;   // spellcasting.innate.* content ids (monster@4 / character@4); base.innate holds the rows
    // `multiattack` effect options as authored: option id + indices into base.attacks. ContentLibrary::add
    // turns them into base.multiattacks (ids stored in the library). Declared order = option order.
    // B7: both-hits Engulf (Shambling Mound). Compiled to an ApplyCondition contain SpellDef; not an action.
    struct EngulfBothSpec {
        int8_t max_size = -1;   // rules5e::Size
        int8_t escape_dc = 0;
        rules5e::DiceExpr damage{};
        rules5e::DamageType damage_type = rules5e::DamageType::Bludgeoning;
    };
    struct InsteadPair { std::string slot; std::string alternate; };   // C-T T10: multiattack instead {slot attack id: variant id}
    struct MultiattackDecl { std::string id; std::vector<uint8_t> attacks; rules5e::DiceExpr count_dice{0, 0, 0}; std::string free_rider; std::optional<EngulfBothSpec> engulf_both_hits; std::string lead_action; std::vector<InsteadPair> instead;
        // Phase 2.2 (SRD 5.1 Multiattack conditions, CONTENT_CONVENTIONS section 81): distinct_targets; after_hit_same_target
        // attack ids; in_place_of_one {attack, while: flying}; lead_in_place_of (two attack ids the lead action replaces one
        // of); lead_required ("uses ... if it can").
        bool distinct_targets = false; std::vector<std::string> after_hit_same_target; std::string in_place_of_one;
        std::vector<std::string> lead_in_place_of; bool lead_required = false; };   // count_dice: batch 3; free_rider: B3b action id; engulf_both_hits: B7; lead_action: C-D D6 save_effect id; instead: C-T T10
    std::vector<MultiattackDecl> multiattack_decls;
    std::optional<std::string> ai;        // behavior.ai (monster@2 / character@2), pack-relative
    // Script id of behavior.ai, resolved within the archetype's own pack: "pack_id:path".
    std::optional<std::string> ai_script_id() const {
        if (!ai) return std::nullopt;
        return assets::make_script_key(pack_id, *ai);
    }
    // R-G12 transforms (VERSION_BUMP_BATCH 7.2q hand-off, sim side). Stat-block facts build_form checks: challenge.rating
    // times 8 (1/8 -> 1, 1/4 -> 2, 1/2 -> 4, 1 -> 8; -1 = no rating, e.g. characters), speed.fly / speed.swim in feet, and
    // the character level (sum of classes[] levels, else `level`; 0 for monsters).
    int16_t cr_x8 = -1;
    uint16_t fly_ft = 0, swim_ft = 0;
    uint8_t char_level = 0;
    // Change Shape (contract v0.1.2 P1) reuses FormKind::Shapechanger. The sub-kind is sim-side only:
    // no new FormKind, ActionKind, EventKind, or hash byte. Shapechanger is the existing fixed-form trait.
    // ChangeShapeMerge is the couatl sentence (AC, movement, Str, Dex, and attacks from the form; size and
    // creature type stay the creature's own).
    enum class FormSubKind : uint8_t { Shapechanger = 0, ChangeShapeMerge = 1, ChangeShapeReplace = 2 };

    // Transform features (effect kinds wild_shape / shapechanger / change_shape), by feature_id. Form choice i
    // (ActionRequest::form_archetype = i + 1) is forms[i] (Wild Shape beast id, or a Change Shape pool entry) or
    // shapes[i] (shapechanger: a form of the creature's own block).
    struct FormFeature {
        uint8_t kind = 0;                       // rules5e::FormKind: 2 Wild Shape, 3 shapechanger (Change Shape too)
        FormSubKind sub_kind = FormSubKind::Shapechanger;
        // Change Shape selector (D3). forms is filled at load, in id byte order. An authored forms list
        // leaves select_pool false and overrides the selector. select_types is "humanoid" / "beast".
        bool select_pool = false;
        std::vector<std::string> select_types;
        std::vector<std::string> forms;         // Wild Shape: beast archetype ids, in content order
        int16_t max_cr_x8 = 0;                  // Wild Shape: the druid level's max CR (x 8)
        uint8_t level = 0;                      // Wild Shape: druid level
        uint8_t no_fly_below = 8, no_swim_below = 4;   // Wild Shape: no fly / swim speed below these druid levels
        struct Shape {
            std::string id;
            std::optional<CreatureSize> size;
            int16_t ac = -1;
            int16_t speed_ft = -1;                          // speed.walk; -1 = keep the true form's value; 0 removes it
            int16_t fly_ft = -1, swim_ft = -1, climb_ft = -1, burrow_ft = -1;   // B1: same sentinel. monster@5+
            int8_t hover = -1;                              // -1 omitted, 0 false, 1 true
            std::optional<rules5e::CreatureType> creature_type;
            bool limit_actions = false;                     // actions[] present (omitted = every action)
            std::vector<std::string> blocked_actions;       // own actions[] / multiattack option ids not in the form's actions[]
            bool limit_traits = false;                      // B3: traits[] present (omitted = every trait)
            std::vector<std::string> blocked_traits;
            int32_t darkvision_ft = -1, blindsight_ft = -1, tremorsense_ft = -1, truesight_ft = -1;   // B3: -1 keep, 0 removes
            uint8_t weapon_dice_multiplier = 0;             // B5: 0 = the monster's multiplier; 1..4 overrides it
            // §93 optional per-form keys. Omitted = false / empty, so older files load unchanged.
            bool cant_revert_at_zero = false;               // mist at 0 HP cannot revert
            bool no_actions = false;                        // mist: move, but no actions or legendary actions
            bool immune_nonmagical = false;                 // mist: immune to nonmagical damage
            uint8_t save_advantage = 0;                     // bit 0 Str, bit 1 Dex, bit 2 Con
        };
        std::vector<Shape> shapes;              // shapechanger forms (statistics other than these are the creature's own)
        // B2: true form. Omitted list = every id. Ids not listed are blocked at spawn and restored on revert
        // (the saved block is already that subset). build_form starts from the archetype's full lists.
        bool limit_true_actions = false, limit_true_traits = false;
        std::vector<std::string> true_blocked_actions, true_blocked_traits;
        bool implies_shapechanger = true;       // B6: trait false neither requires nor sets the creature fact
        bool refuse_in_sunlight = false;        // §93: Shapechanger action refused while in_sunlight
        std::string zero_hp_form;               // §93: Misty Escape form id; empty = none
    };
    std::map<uint32_t, FormFeature> form_features;
    // Feature ids whose effect sets requires_humanoid_form (Wild Shape blocks them in a beast form, D7).
    std::vector<uint32_t> humanoid_only_features;
    std::vector<EquipmentEntry> equipment;   // equipment[] in array order (priced materials; Combat copies it per combatant)
    // Presentation only (Engine Core M0). Not folded into Combat::hash or log_hash.
    CreatureVisual visual;
    // Creature light (CONTENT_CONVENTIONS §84). Static content, not hashed. always_on is emits_light.
    // toggle is ignited_illumination; the ablaze bit lives on the spawn and is hashed as 0xEC only while set.
    // preset is a presentation key. Radius comes from the stat block, not from the preset.
    struct CreatureLight {
        uint16_t bright_ft = 0;
        uint16_t dim_ft = 0;
        bool always_on = false;
        bool toggle = false;
        uint32_t feature_id = 0;
        std::string preset;
    };
    CreatureLight creature_light;
};

// Named creature-light presets (Art Director). Anything else, including a missing id, is the torch glow.
inline std::string creature_light_preset(std::string_view content_id) {
    const auto dot = content_id.rfind('.');
    const std::string_view last = dot == std::string_view::npos ? content_id : content_id.substr(dot + 1);
    if (last == "magmin" || last == "nightmare" || last == "azer" || last == "giant_fire_beetle")
        return std::string(last);
    return "srd51.core.light.torch";
}

// R-G12 summons (VERSION_BUMP_BATCH 7.2r, SUMMONS_TRANSFORMS.md D1): which creatures a Summon spell may bring.
// ActionRequest::summon_archetypes are indices into `archetypes` (content ids). Table:
//  * Any: any 1..SummonSpec::max_count of the listed creatures (Find Familiar, Animate Dead);
//  * CrBand (the conjure family, SRD Conjure Animals / Woodland Beings / Minor Elementals): 1 creature of CR 2 or lower, 2 of
//    CR 1 or lower, 4 of CR 1/2 or lower or 8 of CR 1/4 or lower; times 2 / 3 / 4 at slot level 5 / 7 / 9. Every chosen
//    creature must fit the band of the count (they may differ).
// max_count: present = written to SummonSpec::max_count. Absent table Any = 1 (Find Familiar: one familiar).
// Absent table CrBand = 32 (Conjure Animals at slot 9: 8 x 4). CONTENT_CONVENTIONS §90. When a present
// cap is below a band count the table allows (CrBand: any count x multiplier at slot 1..9), add_summon_spell records one
// deterministic line per clipped (count, slot level) in ContentLibrary::warnings(). Warnings are diagnostics only: never
// hashed, never logged into the encounter (the cap itself reaches rules through the SpellDef, as before).
struct SummonOptions {
    enum class Table : uint8_t { Any = 0, CrBand = 1 };
    std::vector<std::string> archetypes;
    Table table = Table::Any;
    std::optional<uint8_t> max_count;
};

// Owns archetypes and the strings rules5e::Attack::id views into (stable addresses).
class ContentLibrary {
public:
    ContentLibrary() = default;
    explicit ContentLibrary(const FeatureRegistry& features) : features_(&features) {}
    // Adds every monster@N / character@N document of an ordered pack set (pack order, then
    // manifest order). A set with errors is rejected (its errors are returned). Returns error
    // messages (empty = ok).
    std::vector<std::string> load(const assets::PackSet& packs);
    // Adapter: PackSet::load({pack_dir}) + load(). Prefer building the PackSet once.
    std::vector<std::string> load_pack(const std::string& pack_dir);
    // Adds one already-migrated stat block document (owned by pack_id, may be empty).
    // `pack_dir` is the pack root used to check visual.art_root. Empty skips the existence check
    // (direct add() from tests). A non-empty root that is not a directory is a load error.
    std::optional<std::string> add(const assets::Json& doc, const std::string& schema_type, const std::string& pack_id = "",
                                    uint32_t declared_version = 0, std::string_view pack_dir = {});

    // Spell definitions of every spell@1 document loaded by load() (pack order). Shared with Combat,
    // which installs it as rules5e hooks.spells. Empty when no pack has spells.
    const std::shared_ptr<rules5e::SpellBook>& spells() const noexcept { return spells_; }
    // Adds one already-migrated spell@1 document. Returns an error message or nullopt.
    std::optional<std::string> add_spell(const assets::Json& doc);
    // item@1 definitions of every item document loaded by load() (EQUIPMENT.md 9, Engine Core). Read by Combat only when
    // CombatOptions::equipment is on. add_item: one already-migrated item@1 document.
    const std::shared_ptr<ItemDefTable>& items() const noexcept { return items_; }
    std::optional<std::string> add_item(const assets::Json& doc) { return items_->add(doc, &warnings_); }

    const Archetype* find(const std::string& id) const;
    // Change Shape selector (D3, D17). Called from add() before the archetype is inserted (the candidate
    // counts) and again after a successful insert to write forms[] / form_choices. More than 255 forms is
    // a load error naming the creature. Explicit forms lists are left alone.
    std::optional<std::string> change_shape_pool_error(const Archetype& candidate) const;
    void commit_change_shape_pools();
    // Kit loaded from <pack>/art/clips.json. nullptr when this library has no kit with that id.
    const assets::ClipRegistry* clip_kit(std::string_view id) const;
    const std::map<std::string, Archetype>& all() const noexcept { return by_id_; }
    // R-G12 summons: a Summon SpellDef (kind Summon) and its creature options. spell@1 `summon` (§90) also registers
    // through add_spell. Errors: not a Summon def, empty or unknown archetypes, duplicate id, max_count 0.
    std::optional<std::string> add_summon_spell(const rules5e::SpellDef& def, SummonOptions options);
    const SummonOptions* summon_options(uint32_t spell_id) const;
    // CONTENT_CONVENTIONS §90: optional slot cap from spell@1 summon.max_slot. Absent = no cap.
    std::optional<uint8_t> summon_max_slot(uint32_t spell_id) const;
    // Absent = true (existing summons keep the line-of-sight gate). Find Familiar sets false.
    bool summon_requires_sight(uint32_t spell_id) const;
    // Conjure Animals GM stand-in: count -> archetype index. Empty = this spell does not use options.
    const std::map<uint8_t, uint8_t>* summon_gm_options(uint32_t spell_id) const;
    // Deterministic load-time diagnostics (registration order; e.g. a summon max_count clipping a CR band). Not hashed.
    const std::vector<std::string>& warnings() const { return warnings_; }

private:
    std::map<uint32_t, SummonOptions> summons_;
    struct PendingSummon {
        uint32_t id = 0;
        std::string content_id;
        SummonOptions options;
        std::optional<uint8_t> max_slot;
        bool requires_sight = true;
        std::map<uint8_t, std::string> gm_beasts;   // count -> beast id
    };
    std::vector<PendingSummon> pending_summons_;
    std::map<uint32_t, uint8_t> summon_max_slot_;
    std::map<uint32_t, bool> summon_requires_sight_;
    std::map<uint32_t, std::map<uint8_t, uint8_t>> summon_gm_options_;
    void resolve_ready_summons();
    std::optional<std::string> summon_options_from_json(const assets::Json& doc, SummonOptions& out,
                                                       std::optional<uint8_t>& max_slot) const;
    std::vector<std::string> warnings_;
    std::map<std::string, Archetype> by_id_;
    std::map<std::string, assets::ClipRegistry, std::less<>> clip_by_id_;
    std::deque<std::string> strings_;
    std::shared_ptr<rules5e::SpellBook> spells_ = std::make_shared<rules5e::SpellBook>();
    std::shared_ptr<ItemDefTable> items_ = std::make_shared<ItemDefTable>();
    const FeatureRegistry* features_ = &FeatureRegistry::builtin();
};

// challenge.rating ("1/8", "1/4", "1/2" or an integer / integer string) times 8; nullopt if malformed.
std::optional<int> cr_x8_of(const assets::Json& rating);

// Content damage type name ("fire") -> rules5e::DamageType; nullopt if unknown.
std::optional<rules5e::DamageType> damage_type_from_name(const std::string& s);
std::optional<rules5e::CreatureType> creature_type_from_name(const std::string& s);

// "1d6+2" -> DiceExpr; nullopt if malformed.
std::optional<rules5e::DiceExpr> parse_dice(std::string_view s);

} // namespace eng::sim
