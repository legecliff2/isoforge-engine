# Content conventions the sim compiles (timed modifiers, bonus-attack options, R-G7 reactions and feature kinds, R-G11 zones, R-G8 grapple rider, R-G15 spell kinds, priced materials, R-G16 encounter surprise, slot recovery, headless scenario@1)

Owner: Tools & Content. Source of truth is the C++ loader; this file records what it reads and what the validator checks.
All numbers are integers.

## 1. Timed modifier properties (`common@2 $defs/modifier`, spell@1 `apply_modifier`)

Compiled by `rules5e_content::parse_modifier` (`engine/rules/content/src/spell_loader.cpp`, sim #96, proposal section 6.2b) for
spell `apply_modifier` effects and for feature `apply_modifier` effects (`modifier` / `modifiers[]`, min schema 4).

| property | shape | allowed on `stat` | meaning |
|---|---|---|---|
| `consume` | `next_attack` \| `next_attack_against` \| `until_damaged` | any | spent early (`ModifierSpec::consume` 1 / 2 / 3), combined with any `duration` |
| `speed_sub` | integer 1..255 | `speed` | feet subtracted after `speed_scale` (a speed modifier still needs `speed_scale`; `{"num":1,"den":1}` for a pure subtraction) |
| `ac_floor` | integer 1..40 | `ac` | AC is at least this before flat bonuses; an `ac` modifier needs `bonus` **or** `ac_floor` |
| `ac_floor_dex` | boolean | `ac`, needs `ac_floor` | add the target's Dex modifier to the floor |
| `per_turn` | boolean | `temp_hp` | re-grant `bonus` at the start of each of the target's turns |
| `when` | array of `predicate` (row 9 vocabulary) | `attack_roll`, `ac`, `damage`, `attacks_against` | every predicate must hold |

Spells: `apply_modifier` is a spell@1 effect kind with `modifier` (one, no `modifiers[]`, no `bonus_table`: check 18),
optional `applies_to: all|affected` after the first effect (Guiding Bolt rider).

Versioning: these are **optional additive properties** on the already-live `common@2 modifier` def and an additive spell@1
effect kind. No tag change, no migration, no api_level gate: `docs/CONTENT_COMPAT.md` section 1 gates only fields that were
descriptive or change meaning, and the old schemas rejected every one of these properties, so no existing file can carry
them (`tests/compat` and both shipped packs validate unchanged). Spell@1 gets the kind additively as proposal 1.1 decided.

## 2. Bonus-action attack options (sim #100, proposal 7.2b)

No schema change: the options compile from existing fields, only for documents declared @4 (or undeclared), never for older
files. Conventions (ids are matched literally against `features[]` / `traits[]` ids):

| option | content |
|---|---|
| two-weapon fighting | a **character** with >= 2 `melee_weapon_attack` actions whose `properties` list `light`: one off-hand option per light weapon (a different light weapon than the Attack action used). Off-hand dice drop the ability modifier unless a feature `two_weapon_fighting` exists |
| `martial_arts` | feature; needs a `melee_weapon_attack` action with property `unarmed`. Prerequisite attack: any `unarmed` or `monk` action |
| `flurry_of_blows` | feature; same unarmed action; 2 strikes spending 1 from the pool whose `resources[].id` is **`ki`** |
| `frenzy` | feature; needs a feature with id `rage` (load error otherwise); available while the Rage modifier `<archetype>#rage#m0` is in force, i.e. the `rage` feature's first modifier (`modifier`, or `modifiers[0]`) |

Validator (`tools/validate/checks_v4.py`, @4 monsters and characters):

- error: `martial_arts` / `flurry_of_blows` without an unarmed melee action; `frenzy` without a `rage` feature (the sim refuses to load these).
- warning: `flurry_of_blows` with no `ki` resource (loads, but the option can never be paid; the sim does not check this itself); `frenzy` whose `rage` feature has no live `apply_modifier` effect (the option is never available).
- the `ki` pool counts as referenced for check 12 when `flurry_of_blows` is present.
- nothing is required for two-weapon fighting, `light`, `monk`, or the `rage` / `ki` resource shapes beyond the above.

## 3. R-G7: Cutting Words (`roll_attack` / `subtract_roll`), Lucky, Great Weapon Fighting, Evasion (sim #114)

Compiled by `compile_reactions` (`engine/core/sim/src/content.cpp`) and the feature hooks in `engine/core/sim/src/features.cpp`
(sim #114; rules side #103, proposal section 7.2e).

### 3.1 Reactions: window `roll_attack`, effect `subtract_roll`

```json
{ "id": "cutting_words", "name": "Cutting Words",
  "window": { "kind": "roll_attack" },
  "effect": { "kind": "subtract_roll", "dice": "1d6" },
  "usage":  { "kind": "pool", "pool": "bardic_inspiration", "cost": 1 } }
```

Compiles to `rules5e::Reaction{window AttackRolled, kind SubtractRoll, dice, pool, pool_cost}`. The sim opens the window for an
enemy of the attacker within 60 ft (footprint-aware) that is not Blinded and has line of sight to the attacker; the default decider
takes option 0. Check 9 (`roll_attack` / `subtract_roll` reserved, Q6) is lifted.

| part | loader rule | schema / validator |
|---|---|---|
| `window.kind` | `damaged`, `ally_attacked`, `roll_attack` compile; any other window is listed in `unsupported_features` and skipped | schema enum unchanged (`roll_attack` was already in it); warning when `subtract_roll` sits in a window that is not compiled |
| `effect` on `roll_attack` | only `subtract_roll`: any other kind is a **load error** (`the roll_attack window only takes subtract_roll`) | error |
| `subtract_roll` elsewhere | in `damaged` / `ally_attacked`: **load error** (`subtract_roll needs the roll_attack window`) | error |
| `subtract_roll.dice` | required, `NdS[+/-B]` with N >= 1 (`subtract_roll needs dice`) | schema (`dice` required, `$defs/dice` pattern starts at 1; arm closed to `kind`, `dice`) |
| `usage` | optional; omitted = ungated. Compiled only on `roll_attack` + `subtract_roll` and only as `kind: pool`; any other usage kind (or a usage on any other reaction) makes the reaction listed as unsupported | schema `$defs/usage` unchanged; warning for a non-pool usage on `roll_attack`, or a usage on another `roll_attack` / `subtract_roll` reaction |
| `usage.pool` | must name a `resources[].id` (or a level-unlimited pool, which then gates nothing): **load error** `usage names unknown pool` | check 2 (already covers reaction usages); the pool counts as referenced for check 12 |
| `usage.cost` | integer 1..65535, default 1: **load error** `bad usage cost` | schema `minimum: 1` + integer + float rejection; validator error above 65535 (`(R-G7 reactions)`); check 2 also rejects a cost above the pool's constant `max` (stricter than the loader, which never checks it) |
| `window.source` / `visible` | `source` other than `self` or `visible: false`: listed as unsupported | warning on `roll_attack` / `subtract_roll` reactions |
| `melee_only` + `ranged_only` | both true: **load error** | error on `roll_attack` reactions |

### 3.2 Feature / trait effect kinds `reroll_ones`, `great_weapon_fighting`, `evasion`, `pack_tactics`, `aggressive`, `reckless_attack`, `metamagic`, `sculpt_spells`, `font_of_magic`

| kind | fields | compiles to |
|---|---|---|
| `reroll_ones` | `rolls` (optional): non-empty array of `attack`, `check`, `save` (repeats allowed); omitted = all three | `Combatant::reroll_ones` bits 1 / 2 / 4 (Halfling Lucky = 7); several declarations OR together. Empty array or another entry: **load error** |
| `great_weapon_fighting` | none | `Combatant::great_weapon_fighting` |
| `evasion` | none | `Combatant::evasion` |
| `pack_tactics` | none | rules5e `RollTrait {Attack, Advantage, kWhenAllyNearTarget}` (sim #127; the sim supplies `ally_near_target`). A second declaration adds nothing: validator **warning** |
| `aggressive` | none | rules5e `Combatant::aggressive` (sim #129; bonus-action Dash toward a visible hostile). Duplicate: validator **warning** |
| `reckless_attack` | none | rules5e `Combatant::reckless_attack` (sim #129; the caller declares `ActionRequest::reckless`, the built-in AI does not). Duplicate: validator **warning** |
| `metamagic` | `options` (required): non-empty array of `careful`, `distant`, `empowered`, `extended`, `heightened`, `quickened`, `subtle`, `twinned`; `pool` (required): a `resources[].id` | rules5e `Combatant::metamagic_known` (kMeta* bits) and `sorcery_pool` (sim #143; the caller sets `ActionRequest::metamagic`, one option per cast, log_hash 0xB1). `pool` must be a **limited** `resources[]` pool of the document (absent, or a `max.table` entry that is `unlimited` at the document's level: **load error** `<id>: metamagic pool '<pool>' is not a limited resources[] pool`; so a `@3` document, which has no `resources[]`, can never declare it). Several declarations OR their options and must name the same pool (else **load error** `metamagic declarations name different pools`). Empty `options` or an unknown name: **load error** (schema). A repeated option adds nothing: validator **warning**. The pool counts as referenced (check 12) |
| `sculpt_spells` | none | rules5e `Combatant::sculpt_spells` (sim #143; Evocation Wizard: the caller lists `ActionRequest::spared` for its evocation spells, spell@1 `school: "evocation"`). Fields are ignored by the loader: validator **warning**. Duplicate: validator **warning** |
| `font_of_magic` | `pool` (required): a `resources[].id` (VERSION_BUMP_BATCH 7.2o) | sim #152: the pool becomes max = start = sorcerer level (`classes[]` sorcerer entries), recharge `long_rest` (registered when `resources[]` lacks it), and `sorcery_pool` (Flexible Casting, log_hash 0xBA). **Load errors**: `<id>: font_of_magic needs sorcerer level 2+ (sorcerer level N)`, `font_of_magic pool '<pool>' is unlimited`, `font_of_magic and metamagic name different pools` (either order; metamagic after it: `metamagic declarations name different pools`). A metamagic after it may name the pool even when `resources[]` lacks it (the loader registered it). Validator **warnings**: max not the sorcerer level, recharge not `long_rest`, start not the max, pool not in `resources[]`. The pool counts as referenced (check 12) |

They are **open kinds** (registered with no minimum version, like the sim's R-G5 kinds): the sim applies them in every document
whose effects are active (`character@3`/`@4`, `monster@3`/`@4`; `@1`/`@2` effects are inert through the 2 -> 3 migration) and they
are not in the frozen 3 -> 4 list, so the migration never stamps them. Schema: nine appended arms of `common@1 $defs/effect` (the
open, append-only effect contract that `@3` `trait_active` and `@4` `effect_live` both use, so the rule is the same at `@3` and
`@4`); the object stays open (the loader ignores fields it does not read). Validator: `checks_v4.OPEN_EFFECT_KINDS_RG7` joins every
row of the tag table (no unknown-kind warning; shape violations are errors at `@3`/`@4`, warnings at `@1`/`@2`).

### 3.3 Grip for Great Weapon Fighting (v0 wield model, no schema change)

Read from existing fields: an action's `properties` `two_handed` (or `two-handed`) and `versatile` are carried onto the attack.
A versatile **melee** weapon counts as held in two hands when the stat block carries no shield and the creature has no two-weapon
bonus option. A shield is an `equipment[]` entry whose id is `shield` or a namespaced id whose last `.`-segment is `shield`: a bare
string, or the character@4 item object `{"item": "srd51.item.shield"}` (the sim does not load item@1 definitions, so it matches the
id, not the item's `category`); or an `armor_class.note` containing `shield` (case-insensitive). Name a custom shield item id so
that it ends in `.shield`, or mention the shield in `armor_class.note`.

`Archetype::two_handed_grip` stores those attack ids, in attack-list order. `build_loadout` and the AI match the id of the attack
being linked or made. A true-form subset that drops an earlier attack does not move the grip onto a different row. The 32-attack
bit mask is gone with the index. No pack file has that many attacks.

Versioning: no tag change, no migration. The reaction parts were already in the `@4` schemas (only check 9 rejected them), and the
feature arms only constrain kinds that no file can have relied on (they were unknown kinds; no shipped pack or `tests/compat` file
uses them, and both validate unchanged). No new hash byte. Next free stays **0xEC** (historical; 0xEC is now creature lights §84, 0xEE is Gust of Wind §87).


## 4. R-G11 zones and auras: spell@1 effect kind `zone` (loader contract)

Rules side: #118 (merged 49d4fe2), `SpellEffectKind::Zone` with `SpellDef::zone` (`rules5e::ZoneSpec`,
`engine/rules/include/rules5e/spells.hpp`), proposal `docs/proposals/VERSION_BUMP_BATCH.md` section 7.2l and
`docs/proposals/ZONES_AURAS.md`. **The loader parses zones** since R-G11 rules PR 2: `rules5e_content` (`spell_loader.cpp`)
maps kind `zone` onto `SpellDef::zone` (`needs_conscious_owner` onto the D7 field of the same name) and gives the zone an
expiry timer from the spell's duration. This section is the **contract for the loader author (Engine Core / Rules)**: the schema
(`schemas/spell/v1.schema.json` `$defs/zone`, `zone_trigger`, `zone_effect`) and `tools/validate` `check_spell_zone` define
the keys, values, ranges and errors below, and the loader must map them exactly and refuse the same documents with the same
wording (the validator's messages are quoted). Schema, validator and loader now agree; change all three together.

```json
{ "kind": "zone",
  "zone": { "shape": "cylinder", "size_ft": 5, "height_ft": 40, "anchor": "point", "flags": ["light_obscured"],
            "move": { "cost": "action", "feet": 60 },
            "triggers": [
              { "on": "zone_enter",      "effect": { "kind": "save", "ability": "con", "on_success": "half",
                                                     "damage": { "dice": "2d10", "type": "radiant" } } },
              { "on": "zone_start_turn", "effect": { "kind": "save", "ability": "con", "on_success": "half",
                                                     "damage": { "dice": "2d10", "type": "radiant" } } } ] } }
```

(Moonbeam, with `scaling.upcast.dice: 1`. Fixtures for Moonbeam, Spirit Guardians, Fog Cloud, Darkness, Silence, Spike
Growth, Web and Grease: `tests/validate/fixtures/zones/spells/`. None are in `srd51.core` yet.)
Entangle's specimen is `tests/validate/fixtures/zones/spells/entangle.json` (differences from Web in that directory's README).
T&C authors `srd51.spell.entangle` from it.

### 4.1 `zone` (`ZoneSpec`)

Closed object, discriminated by `shape`; each arm is a propertyNames allow-list (`tests/validate/test_union_arms.py`).

| key | shape | maps to | notes |
|---|---|---|---|
| `shape` | `sphere` \| `cylinder` \| `cube` | `ZoneSpec::shape` (`AreaShape::Sphere` / `Cylinder` / `Cube`) | required. `line` (walls, Wall of Fire): appended by rules PR 2, see 4.6 |
| `size_ft` | integer 5..65530, multiple of 5 | `size_ft` | required (forbidden on `line`, 4.6). Sphere / cylinder radius, cube side |
| `height_ft` | integer 5..65530, multiple of 5 | `height_ft` | required on `cylinder` and `line` (4.6), refused on the other shapes |
| `anchor` | `point` \| `creature` | `ZoneAnchor::Point` / `Creature` | required. `creature` = an aura centred on the caster |
| `flags` | non-empty array of unique names | `flags` bitmask, OR of `kZone*` | `difficult` 1, `light_obscured` 2, `heavy_obscured` 4, `magical_darkness` 8, `silence` 16, `halve_speed` 32, `opaque` 64, `daylight` 128 (§91). Named strings, never a raw integer. Omitted = 0 |
| `move` | `{cost, feet}`, both required | `move_cost`, `move_ft` | `cost`: `action` = 1 (Moonbeam, D3), `bonus_action` = 2. `feet`: integer 5..65530, multiple of 5. Omitted = `move_cost` 0 (cannot move) |
| `chooses_excluded` | boolean | `chooses_excluded` | Spirit Guardians. Default false |
| `needs_conscious_owner` | boolean | `needs_conscious_owner` | the zone / aura only functions while its owner is conscious (D7; rules R-G11 PR 2). Default false. The Spirit Guardians fixture sets it |
| `triggers` | non-empty array of trigger rows (4.2), in order | `triggers` | omitted = no rows (Fog Cloud, Darkness, Silence) |

`length_ft` arrived with `line` (append-only); the PR 2 keys are in 4.6.

### 4.2 `zone.triggers[]` rows (`ZoneTriggerRow`)

Closed object. Rows live only under `zone.triggers`; they are unrelated to spell@1 `casting_time.trigger` (a reaction window)
and to common@2 `on_event` `on` (row 9 `TriggerOn`), which is why the `on` values carry a `zone_` prefix.

| key | shape | maps to | default |
|---|---|---|---|
| `on` | `zone_appear` \| `zone_enter` \| `zone_start_turn` \| `zone_end_turn` \| `zone_move_within` | `ZoneTrigger::Appear` / `Enter` / `StartTurn` / `EndTurn` / `MoveWithin` | required |
| `group` | integer 0..255 | `group` | **1** (Enter + StartTurn share group 1, D2). 0 = no per-turn limit (Spike Growth, Grease) |
| `own_turn_only` | boolean | `own_turn_only` | false |
| `completely_within` | boolean | `completely_within` | false |
| `counts_aura_move_as_enter` | boolean | `counts_aura_move_as_enter` | false (D1) |
| `while_in_zone` | boolean | `while_in_zone` | false |
| `effect` | 4.3 | `effect` (`SpellEffect`) | required |

### 4.3 `effect` of a row (`SpellEffect`)

Closed object, discriminated by `kind`, propertyNames arms. Damage dice gain `scaling.upcast.dice` per slot level above the
spell's level (rules does this from `SpellDef::upcast_dice`).

| `kind` | keys | maps to |
|---|---|---|
| `save` | `ability` (required); `damage` + `on_success` (`half` \| `none`, each requires the other); `condition`; at least one of `damage` / `condition`; `description` | `SpellEffectKind::Save`, `save_ability`, `dice` / `damage_type`, `on_save` (`half` = `OnSave::Half`), `applies_condition` + `condition`. No `repeat_save`, no `applies_to` |
| `damage` | `damage` (required); `condition`; `description` | no save: `SpellEffectKind::ApplyCondition` (any non-Save kind; rules applies the damage and the condition without a save), `applies_condition` iff `condition` |
| `apply_condition` | `condition` (required); `description` | `SpellEffectKind::ApplyCondition`, `applies_condition` = true |

### 4.4 Cross-field rules (validator `check_spell_zone` / `check_spell`; the loader must refuse the same)

Messages start with `zone` on purpose: `spell_loader_tests` compares the loader's first error with a negative case's `.expect`
only for the prefixes `effect`, `scaling.`, `'`, `zone`, ...; the loader (R-G11 rules PR 2) uses these messages verbatim, so
the cross-field `tests/validate/cases/zone_*` cases compare their first error there.
Every rule in the table below has a `tests/validate/cases/zone_*` case (loader-checked by `spell_loader_tests`) as well as a
`tools/validate/test_validate_packs.py` row.

| rule | message |
|---|---|
| `zone` only as `effects[0]` (cast refuses an extra effect of kind Zone) | `zone must be the primary effect (effects[N] is a zone)` |
| no top-level `area` (the zone carries its geometry) | `zone: area not allowed (zone.shape / size_ft give the zone's geometry)` |
| no top-level `targets` | existing `targets not allowed on a zone effect (one target, per dart/beam, or self)` |
| `duration.kind` not `instantaneous` (the spell's duration is the zone's lifetime) | `zone: needs a lasting duration (not instantaneous)` |
| `anchor: creature` needs `range.kind: self` | `zone: anchor creature (an aura on the caster) needs range self` |
| `move` needs `anchor: point` | `zone: move needs anchor point` |
| `light_obscured` and `heavy_obscured` not together | `zone: flags light_obscured and heavy_obscured are exclusive` |
| at least one of `flags` / `triggers` | `zone: needs triggers or flags (it would do nothing)` |
| row `effect.kind` in `save`, `damage`, `apply_condition` (also schema) | `zone.triggers[N].effect.kind '<k>' is not a zone trigger effect (save, damage, apply_condition)` |
| `own_turn_only` only on `zone_enter` / `zone_move_within` | `zone.triggers[N]: own_turn_only is only for zone_enter / zone_move_within` |
| `counts_aura_move_as_enter` only on `zone_enter` | `zone.triggers[N]: counts_aura_move_as_enter is only for zone_enter` |
| ... and not on a point zone without `move` (it never moves) | `zone.triggers[N]: counts_aura_move_as_enter on a zone that never moves` |
| `while_in_zone` needs an effect `condition` | `zone.triggers[N]: while_in_zone needs an effect condition` |
| `scaling.upcast.dice` allowed on `zone`, needs a row with `damage` | existing `scaling.upcast.dice needs effect dice or damage` |
| other `scaling.upcast` keys, `scaling.cantrip` beams, reaction casting | existing messages (`scaling.upcast.targets not allowed on a zone effect`, ...) |

Ranges are integers only (floats are rejected: the content spec's integers-only rule, §4.3 in the schema descriptions). Loader mapping for the fixed parts:
`SpellDef::kind = Zone`; `targets` stays 1 (rules uses the caster); the spell's `duration` / `concentration` as for any spell.

### 4.5 Rules PR 2 keys: specified (formerly pending)

The keys this section used to list as pending (`ZoneSpec` `upcast_size_ft`, `ring_size_ft`, `sided`, `side_ft`, the `line` shape
with `length_ft`, the D7 aura fields `aura_modifier` / `aura_bonus_ability` / `aura_immunity` / `aura_allies_only`; row `region`,
`loses_action`, `auto_success_damage` / `_conditions` / `_no_breath`, `shapechanger_disadvantage`, `evil_damage_type`) are now
specified in 4.6 and accepted by `schemas/spell/v1.schema.json` (`$defs/zone`, `$defs/zone_aura_modifier`, `$defs/zone_trigger`;
the `line` arm is its own propertyNames allow-list) and `check_spell_zone`, together with the loader (`parse_zone`) in the same PR.
Optional additive keys: no tag change (docs/CONTENT_COMPAT.md). Type, range, enum and shape-arm errors are the schema's (the
validator prints jsonschema wording; the loader its own 4.6 wording); the cross-field rules print the 4.6 loader messages verbatim
and each has a `tests/validate/cases/zone_*` case. Fixtures: `tests/validate/fixtures/zones/spells` `fog_cloud` (upcast_size_ft),
`moonbeam` (shapechanger_disadvantage), `spirit_guardians` (evil_damage_type) (still the loader's 8-spell book), and
`tests/validate/fixtures/zones/spells_pr2` `stinking_cloud`, `wall_of_fire`, `warding_aura` (test-only D7 aura). The creature
facts `no_breath`, `shapechanger`, `evil` (booleans, default false) are accepted on `monster@4` / `character@4` but are
**reserved**: their reader is the sim archetype loader (`engine/core/sim/src/content.cpp`, Engine Core), not wired yet, so
the validator warns (`/<key>: <key> is reserved: the sim archetype loader does not read it yet ...`, not an error) and they have
no effect until Engine Core lands it. Silence needs none of these: `flags: ["silence"]`.

Formerly not expressible, now expressed by those keys: Fog Cloud's +20 ft radius per slot level, Spirit Guardians' necrotic
for an evil caster, Moonbeam's shapechanger disadvantage, Stinking Cloud's lost action (D9), walls (`line`, Wall of Fire) and
the D7 aura fields (the paladin aura content itself stays deferred). Silence's deafened / thunder immunity come from the
`silence` flag alone. Still not expressible: see the end of 4.6.

Versioning: an additive spell@1 effect kind with new closed `$defs`. No tag change, no migration, no api_level gate: the old
schema rejected kind `zone`, so no existing file can carry it (`tests/compat` and both shipped packs validate unchanged).

### 4.6 R-G11 rules PR 2 keys (loader `parse_zone`, branch `feat/rules-zone-loader-keys`; supersedes the 4.5 pending list)

All keys optional; absent = the default. Feet are integers 5..65530, multiples of 5 (floats rejected). Enum values are the
existing common@1 names (`damage_type`, `condition`, `ability`). The loader checks in table order; the first failure is the error.

**`zone` (`ZoneSpec`)**

| key | JSON type / range | default | maps to | loader error |
|---|---|---|---|---|
| `shape` | adds `"line"` (sphere, cylinder, cube, line) | — | `AreaShape::Line` | `zone.shape must be sphere, cylinder, cube or line` |
| `size_ft` | feet; **required except** for `line`, **forbidden** on `line` | — | `size_ft` | `zone.size_ft invalid (5..65530, a multiple of 5)` / `zone.size_ft not allowed on a line (length_ft / height_ft give a wall's geometry)` |
| `length_ft` | feet; required for (and only for) `line` | 0 | `length_ft` | `zone.length_ft is required for (and only for) lines` / `zone.length_ft invalid (5..65530, a multiple of 5)` |
| `height_ft` | feet; now required for `cylinder` **and** `line` | 0 | `height_ft` | `zone.height_ft is required for (and only for) cylinders and lines` |
| `upcast_size_ft` | feet; not on `line` | 0 | `upcast_size_ft` (+ per slot level above) | `zone.upcast_size_ft invalid (5..65530, a multiple of 5)` / `zone: upcast_size_ft not allowed on a line` |
| `ring_size_ft` | feet; only on `line` | 0 | `ring_size_ft` | `zone.ring_size_ft invalid (5..65530, a multiple of 5)` / `zone: ring_size_ft needs shape line` |
| `sided` | boolean; only on `line` | false | `sided` | `zone.sided must be a boolean` / `zone: sided needs shape line` |
| `side_ft` | feet; required iff `sided: true` | 0 | `side_ft` | `zone.side_ft invalid (5..65530, a multiple of 5)` / `zone: side_ft is required for (and only for) sided zones` |
| `aura_modifier` | closed object `{stat, bonus, ability}`: `stat` must be `"save"`; `bonus` integer -30..30 (default 0); `ability` an ability (scope; absent = all saves). No duration (the aura lasts while in the zone) | absent | `aura_modifier` (stat Save, id = `spell_id_of(content_id + "#aura")`) | `zone.aura_modifier must be {stat, bonus, ability}` / `zone.aura_modifier stat must be save` / `zone.aura_modifier bonus invalid (-30..30)` / `zone.aura_modifier ability invalid` |
| `aura_bonus_ability` | ability enum | absent | `has_aura_bonus_ability` + `aura_bonus_ability` | `zone.aura_bonus_ability invalid` / `zone: aura_bonus_ability needs aura_modifier` |
| `aura_immunity` | non-empty array of unique conditions | [] | `aura_immunity` (bit mask) | `zone.aura_immunity must be a non-empty array of unique conditions` |
| `aura_allies_only` | boolean | false | `aura_allies_only` | `zone.aura_allies_only must be a boolean` |
| (cross) | `aura_modifier` / `aura_immunity` / `aura_allies_only` need `anchor: creature` | | | `zone: aura fields need anchor creature` |

`zone: needs triggers or flags (it would do nothing)` also accepts a zone with `aura_modifier` or `aura_immunity` (D7 auras).

**`zone.triggers[N]` (`ZoneTriggerRow`)**

| key | JSON type / range | default | maps to | loader error (`where` = `zone.triggers[N]`) |
|---|---|---|---|---|
| `region` | `"zone"` \| `"zone_or_side"` | `"zone"` | `region` 0 / 1 | `where.region must be zone or zone_or_side` |
| (cross) | `zone_or_side` needs a `sided` zone and `on` in zone_appear / zone_start_turn / zone_end_turn | | | `where: region zone_or_side needs a sided zone` / `where: region zone_or_side is only for zone_appear / zone_start_turn / zone_end_turn` |
| `loses_action` | boolean | false | `loses_action` | `where: flags must be booleans` |
| `auto_success_damage` | non-empty array of unique damage types; row effect `save` only | [] | `auto_success_damage` (mask) | `where.auto_success_damage must be a non-empty array of unique damage types` |
| `auto_success_conditions` | non-empty array of unique conditions; `save` only | [] | `auto_success_conditions` (mask) | `where.auto_success_conditions must be a non-empty array of unique conditions` |
| `auto_success_no_breath` | boolean; `save` only | false | `auto_success_no_breath` | `where: flags must be booleans` |
| `shapechanger_disadvantage` | boolean; `save` only | false | `shapechanger_disadvantage` | `where: flags must be booleans` |
| (cross) | the four above on a non-`save` row | | | `where: auto_success / shapechanger_disadvantage need effect kind save` |
| `evil_damage_type` | damage type; the row effect needs `damage` | absent | `has_evil_damage_type` + `evil_damage_type` | `where.evil_damage_type invalid` / `where: evil_damage_type needs effect damage` |

**Creature facts** (`monster@4` / `character@4` top level): `no_breath`, `shapechanger`, `evil`, booleans, default false, map to
`Combatant::no_breath / shapechanger / evil`. They are read by the sim archetype loader (`engine/core/sim/src/content.cpp`, Engine
Core's), not by this PR: until EC wires them the schema should accept them but they have no effect (tracked for EC).

Still not expressible: Darkness on an object, Moonbeam's form revert, the Paladin auras' content (fields exist, content deferred, D7).

## 5. R-G8 grapple hit rider: `common@2 $defs/rider` kind `grapple` (sim #104)

Read by the sim loader (`engine/core/sim/src/content.cpp`, the `on_hit[]` loop over the archetype's attack actions) since
sim #104; rules side `rules5e::grapple(state, attacker, target, escape_dc, ev)` (proposal section 7.2c). Until this schema change
the kind was a reserved name that the schema rejected (VERSION_BUMP_BATCH `$defs/rider`).

```json
{ "id": "claw", "name": "Claw", "kind": "melee_weapon_attack", "to_hit": 3, "reach": 5, "targets": 1,
  "damage": [{ "dice": "1d6+1", "type": "bludgeoning" }],
  "on_hit": [{ "kind": "grapple", "escape_dc": 11 }] }
```

A hit by the creature's own Attack action (not a reaction or bonus attack) with that attack calls `grapple(...)`: the target gains Grappled with the
attacker as its source and the given escape DC (rules refuses a dead, immune or self target). The grapple rider compiles to
`Archetype::grapple_on_hit[attack index]`, **not** to a trigger: it gets no derived trigger id (check 8 skips it) and does not
count toward the 32-trigger limit. Other riders in the same `on_hit[]` keep their positional ids (`<action id>#<index>`).

| part | loader rule | schema / validator |
|---|---|---|
| where | only `on_hit[]` of `actions[]` entries of kind `melee_weapon_attack` / `ranged_weapon_attack` in `monster@4` / `character@4` (`declared >= 4`) | schema: `on_hit` is allowed only on those kinds (existing); `common@2` riders exist only in `@4` documents and `item@1` |
| `escape_dc` | optional; absent = 0 = escape by a contest against the grappler's Athletics; otherwise an integer 1..30. Not an integer (a float `11.0`, a string) or outside 0..30: **load error** `on_hit: bad grapple escape_dc` | schema `integer`, `minimum` 0, `maximum` 30 + the float rejection; validator error `grapple escape_dc must be an integer 0..30` (`(R-G8 grapple)`) |
| other fields | ignored by the loader | schema: arm closed to `kind`, `escape_dc` (no `condition`, `save`, ...); `escape_dc` is forbidden on every other rider kind |
| two `grapple` riders on one attack | the last one wins (map assignment), no error | warning `the sim keeps only the last one` |
| `bonus_actions[]` weapon attacks | their `on_hit[]` is never read | warning `this grapple rider never applies` |
| `on_event` `effects[]` | reaches `compile_rider`: **load error** `unknown rider kind 'grapple'` | error (`grapple is an on_hit[] rider of a weapon attack only`) |
| `item@1` `on_hit[]` | not read by the sim | error (check 17, like `bonus_attack`): items carry no attack of their own; put the rider on the wielder's action |

Druid gap G (monster@5) carries the clauses this section used to leave in `description`: `restrains` ("until this grapple ends, the target is restrained"), `exclusive` ("can't bite another target"), and `max_grapples` ("each claw can grapple only one target"). Giant Crab's Claw is `max_grapples: 2` with `escape_dc` 11 and no `restrains` (the SRD grapples only). Restrained with an escape on a non-grapple attack (giant spider Web) stays an `attack_effect` apply, not this rider.

`max_size` (`tiny` .. `gargantuan`, monster@5 only) is the largest creature the hit grapples. A larger target takes the attack's damage and is not grappled. Omit it for no cap beyond the existing one-size-larger rule. Chuul's pincer is `large`; an otyugh's tentacle is `medium`. It is not an extended rider field: a size-only grapple leaves `via_attack` unset, so `Combat::hash` is unchanged. A bad string is `on_hit: bad grapple max_size`. Below monster@5 the loader says `grapple max_size needs a monster@5 file`. The one-size-larger rule still applies on top of this cap.

Versioning: an additive kind with a new closed arm in `common@2 $defs/rider` and one new base property (`escape_dc`). No tag change,
no migration, no api_level gate: the old schema rejected kind `grapple`, so no existing file can carry it (`tests/compat` and the
shipped packs validate unchanged). Fixture: `tests/validate/fixtures/v4/extra/giant_crab_grappler.json`; cases: `test_v4_validator.py`
`GRAPPLE_CASES`.

## 6. R-G15 spell@1 kinds wired by sim #120: `hp_pool`, `dispel`, `revive`, `end_condition`, `delayed_damage`, `sustained_damage`

Compiled by `rules5e_content::spell_from_json` (`engine/rules/content/src/spell_loader.cpp`,
#120, 66012c7; rules #105 / #106, proposal sections 7.2f / 7.2g). Schema: six closed arms of spell@1 `$defs/effect` (each also a
propertyNames allow-list, `tests/validate/test_union_arms.py` `SpellEffectArmsR120`) and the closed `$defs/delayed_expiry` union.
Fixtures: `tests/validate/fixtures/spell_kinds/spells/` (Sleep, Color Spray, Dispel Magic, Revivify, Lesser Restoration, Acid
Arrow, Heat Metal; test namespace, not in `srd51.core`).

| kind | keys (required **bold**) | compiles to | loader errors |
|---|---|---|---|
| `hp_pool` | **`dice`** (`NdS[+/-B]`), **`condition`**, `ends_on_damage` (boolean), `excludes_creature_type` (non-empty creature types, as on `heal`) | `HpPool`: roll `dice` (+ `scaling.upcast.dice`), cover targets by lowest current HP with `condition` for the spell's duration (Sleep, Color Spray) | `effect dice invalid`, `effect condition invalid`, `effect ends_on_damage must be a boolean`, `effect excludes_creature_type invalid` |
| `dispel` | `check` = `{ability: "spellcasting", dc_base: 1..99, plus: "spell_level"}` (all three required; omitted = dc_base 10) | `Dispel`: spells of the slot level or lower end; higher ones on a check, DC `dc_base` + their level (Dispel Magic) | see note |
| `revive` | `within_rounds` 1..255 (default 10 = 1 minute) | `Revive`: a creature dead at most that long returns with 1 HP (Revivify) | `effect within_rounds invalid` |
| `end_condition` | **`conditions`**: non-empty array of common@1 conditions (unique in the schema) | `EndCondition`: ends the lowest `Condition` value present (Lesser Restoration) | `effect conditions invalid` |
| `delayed_damage` | **`damage`** `{dice, type}`, **`expiry`**: `{kind: "rounds", n: 1..65535}` or `{kind: "until_end_of_target_next_turn"}`; `applies_to` | `DelayedDamage` with its own timer (Acid Arrow's 2d4 rides the spell attack with `applies_to: affected`) | `effect damage invalid`, `effect expiry must be {kind: rounds, n} or {kind: until_end_of_target_next_turn}`, `effect expiry n invalid` |
| `sustained_damage` | **`damage`** `{dice, type}`; no `expiry` | `SustainedDamage`: damage now and on each bonus-action sustain while the spell lasts (Heat Metal) | `effect damage invalid`, `effect expiry is only for delayed_damage (sustained_damage lasts the spell's duration)` |

Every arm also takes `description`; only `delayed_damage` takes `applies_to`. Cross-field rules (validator `check_spell`, same
wording as the loader):

- `effects[N]: <kind> is only allowed as the first effect` for `hp_pool`, `dispel`, `revive`, `end_condition`,
  `sustained_damage` (only `delayed_damage` rides another effect).
- `hp_pool needs a rounds, minutes or hours duration` / `sustained_damage needs ...`: their timer is the spell's duration in rounds
  (minutes x 10, hours x 600; Color Spray's "until the end of your next turn" is written as 1 round).
- `scaling.upcast.dice` is allowed on `hp_pool`, `delayed_damage`, `sustained_damage` (first effect); `scaling.upcast.dice not
  allowed on a dispel effect` (and on `revive` / `end_condition`). `targets` is not allowed on any of the six.

**Dispel DC (note).** The #120 loader reads a bare integer `effect.dc_base`; Engine Core is switching it (follow-up PR) to the
`check` object above, the same shape as `counter`'s. The schema follows the check-object form and intentionally does **not**
accept the bare `dc_base` (it was never valid content). Until the follow-up lands the loader ignores `check`, so authored DCs other
than 10 do not take effect yet; SRD Dispel Magic uses 10.

Shapes the #120 description gave that the loader does not use (loader wins): `hp_pool` takes a bare `dice` string, not
`damage {dice, type}` (the pool is hit points, not damage); `damage {dice, type}` is used by `delayed_damage` /
`sustained_damage` only.

Versioning: additive spell@1 kinds and a new `$defs`; no tag change, no migration, no api_level gate (the old schema rejected
these kinds, so no existing file carries them; `tests/compat` and both shipped packs validate unchanged).

### 6.1 R-G9 spell@1 kinds `forced_move` and `teleport` (sim #144)

Compiled by `rules5e_content::spell_from_json` (`spell_loader.cpp`, R-G9 / VERSION_BUMP_BATCH 7.2k; sim wiring #144). Schema: two
closed arms of spell@1 `$defs/effect` (propertyNames allow-lists, `tests/validate/test_union_arms.py` `SPELL_EFFECT_RG9`).
Fixtures: `tests/validate/fixtures/spell_forced/spells/` (Misty Step, a save + push test spell; test namespace).

| kind | keys (required **bold**) | compiles to | loader errors |
|---|---|---|---|
| `forced_move` | **`feet`** integer, positive multiple of 5 (5..65530); `mode` `push` (default) \| `pull`; `up_to` boolean (default false); `max_size` tiny..gargantuan (omitted = any); `provokes_oa` `false` only; `applies_to` (effects after the first) | `ForcedMove` (`SpellDef::forced` / `SpellEffect::forced`): the sim walks each target tile by tile, farthest first, stopping at the last free tile | `effect mode must be push or pull` (`line`, Gust of Wind, is data only in R-G9), `effect feet must be a positive multiple of 5`, `effect max_size invalid`, `effect provokes_oa: true is not supported (R-G9: forced moves never provoke)` |
| `teleport` | **`max_feet`** integer, positive multiple of 5; `needs_sight` boolean (default true) | `Teleport` (`SpellDef::teleport`): the caster moves to the request's destination, re-validated by the sim (Misty Step) | `effect max_feet must be a positive multiple of 5`; `effects[N]: teleport is only allowed as the first effect` |

Both arms also take `description`. Cross-field rules (validator `check_spell`, loader wording): `teleport` is first-effect only
(`FIRST_EFFECT_ONLY`); `targets` is not allowed on either (`targets not allowed on a forced_move effect`); `scaling.upcast` has no
key for them. Shape errors (feet, mode, max_size, provokes_oa) are the schema's, so the negative cases
(`tests/validate/cases/forced_*`, `teleport_*`) expect the schema wording, which does not start with a loader-compared prefix.

Versioning: additive spell@1 kinds; no tag change, no migration (the old schema rejected these kinds).

## 7. Priced material components (Director ruling; contract agreed with Engine Core)

Content keys (all integers; additive, no tag change, no migration):

| where | key | shape | meaning |
|---|---|---|---|
| spell@1 `components.m` | `cost_cp` | integer >= 1, optional | the material's price in copper (`SpellDef::material_cost_cp`, loaded today) |
| spell@1 `components.m` | `consumed` | boolean, needs `cost_cp` | the cast uses the material up (`SpellDef::material_consumed`, loaded today) |
| spell@1 `components.m` | **`item`** | content id string (common@1 `content_id`: dotted lowercase, e.g. `srd51.item.diamond`), optional | the equipment id that provides the priced material. Read by the spell loader into `SpellDef::material_item` (EC, priced materials PR) |
| character@4 `equipment[]` item object | **`value_gp`** | integer >= 0, optional, **default 0** | the entry's value in gold pieces |

Example (Revivify, fixture `tests/validate/fixtures/spell_kinds/spells/revivify.json`) and a caster that can pay for it:

```json
"components": { "v": true, "s": true,
                "m": { "text": "diamonds worth 300 gp, which the spell consumes", "item": "srd51.item.diamond",
                       "cost_cp": 30000, "consumed": true } }

"equipment": [ { "item": "srd51.item.diamond", "value_gp": 300 } ]
```

Sim semantics (agreed; implemented by Engine Core: `Archetype::equipment`, `Combat`'s combat-local copy, `can_provide_components`, consumption at cast completion, `Combat::hash` tag 0xAD once something was consumed):

1. A material with no cost (`cost_cp` absent) needs nothing.
2. A priced material (`cost_cp` > 0) is satisfied by the **first** `equipment[]` entry, in array order, whose id equals
   `components.m.item` **exactly** (the full content id; not the last-segment suffix match used for shields / armor) and whose
   `value_gp * 100 >= cost_cp`. The entry id is read like `equipment_entry_id`: a bare string, `{"id": ...}` or `{"item": ...}`.
   An entry without `value_gp` counts as 0 gp, so bare strings (which cannot carry `value_gp`) never satisfy a priced material.
   Values are **not summed** across entries: one entry has to cover the cost on its own.
3. No `item` key on a priced material: it is unsatisfiable and the cast is refused (today's behaviour for every priced material).
4. `consumed: true` removes that one entry (the one that satisfied the cast) from the caster's combat-local equipment state; one
   entry per cast. Nothing is written back to the content document.
5. No item@1 document is needed for the id: the match is on the id string and `value_gp`, never on an item@1 definition (the sim
   does not load item@1 documents). `srd51.item.diamond` now also exists as an item@1 `valuable` (section 7.1), so a reference to it
   resolves, but an entry with `value_gp` naming an id that has no document stays valid.

Validator:

- `components.m.item`: schema `content_id` pattern; **no existence check** against item@1 documents (the sim requires none).
- warning: `cost_cp` > 0 without `item` (`/components/m: cost_cp N without item: no equipment entry can provide this material,
  so the sim refuses the cast (priced materials)`): the spell loads, but nobody can ever cast it.
- warning: `item` without `cost_cp` (`... is ignored without cost_cp (a material with no cost needs nothing; priced
  materials)`).
- There is no "not loaded yet" warning for `item`: like the zone keys (section 4), it is a contract the loader is written
  against, and valid content should validate clean.
- character@4 `value_gp`: integer >= 0 (floats and negatives are schema errors). An equipment entry with `value_gp` is exempt from
  check 6/11 (its `item` need not resolve to an item@1); an entry without `value_gp` must still resolve.

### 7.1 item@1 category `valuable` (gems)

An additive arm of the closed item@1 union (Director-approved): `category: "valuable"` takes **only the common item fields**
(`$schema`, `id`, `name`, `category` required; `source`, `cost_cp`, `weight_oz`, `description` optional). It has no value field of its
own: a valuable's worth is per instance, so it lives on the character@4 `equipment[]` entry as `value_gp` (section 7 table), not
on the item. `cost_cp` stays available for a valuable with a fixed list price; `value_gp` on an item is a schema error.

```json
{ "$schema": "item@1", "id": "srd51.item.diamond", "name": "Diamond", "category": "valuable",
  "source": { "ref": "SRD 5.1", "license": "CC-BY-4.0" }, "description": "..." }
```

`srd51.item.diamond` (`content/packs/srd51.core/items/diamond.json`): the SRD equipment list (5e-bits/5e-database `a6212be`,
`5e-SRD-Equipment.json`: categories weapon, armor, adventuring-gear, tools, mounts-and-vehicles) has **no Diamond and no gems**, so
the item is based on the SRD spell material text (Revivify "Diamonds worth 300gp, which the spell consumes", Raise Dead,
Resurrection, Greater Restoration, Stoneskin, ...) and has no `cost_cp` or `weight_oz` (the SRD gives neither). Pinned by
`tests/validate/test_srd51_equipment.py` (`VALUABLES`).

Validator: the schema arm (closed, `test_union_arms.py` row); `check_item` (checks 15 / 17) applies to weapons only, so nothing else
is checked. Check 6/11: an `equipment[]` entry `{"item": "srd51.item.diamond"}` resolves to the document; with `value_gp` it is exempt
as before. Loader: the C++ side registers `item@1` by type and version only (`content_migrations.cpp`, `pack_set.cpp` indexes the
id); nothing reads `category`, so a `valuable` document loads like any item. No tag change, no migration: the old schema rejected
the category, and `tests/compat` has no items.

### Untimed `save_condition` riders (validator mirror of the sim loader)

A `save_condition` rider (an attack's `on_hit[]` or an `on_event` `effects[]` entry) whose `apply[]` entry has neither
`duration` nor `repeat_save` fails to load in the sim ("save_condition uses an unsupported duration"); the validator reports the
same error. `checks_v4.UNTIMED_ON_HIT_CONDITIONS` lists the exceptions, mirroring the loader's `kEndsByOwnRules` (#133): `prone`
only, a condition that ends by its own rules (the target stands up). The sim applies it untracked, the condition bit only with no
timed entry, as Shove does; a timed prone rider loads as before. Every other untimed condition, including one beside an untimed
prone in the same `apply[]`, is still the load error. The exception covers riders only: a `save_effect` action with an untimed
condition (prone included) is still listed unsupported by the loader (it loads, the action is not compiled). Example, the SRD wolf
bite: `"on_hit": [{"kind": "save_condition", "save": {"ability": "str", "dc": 11}, "apply": [{"condition": "prone"}]}]`.

## 8. R-G16 encounter surprise: chunk@1 top-level `surprise` (reserved; contract for the loader)

**Status: reserved.** The key is in the schema and the validator checks its references, but **no loader reads it yet**: the
validator warns `surprise is reserved: no loader reads it yet ... so it has no effect until that loader lands` on every chunk that
carries it (the same "declared, validated, not applied" pattern as check 12's declaration-only pools and `forward_compat`).
Engine Core's #123 added the runtime entry point `sim::Combat::apply_surprise(ids)`; this section is the contract for the code that
will call it from content.

```json
"surprise": { "sides": ["party"] }
"surprise": { "spawns": [0, 3] }
```

| part | rule | schema / validator |
|---|---|---|
| shape | closed object, **exactly one** of `sides` / `spawns` | schema `oneOf` required + `additionalProperties: false` |
| `sides` | non-empty, unique team names `^[a-z][a-z0-9_]*$`. A spawn's team is `sim::spawn_team_name`: `overrides.team`, else `party` for a character archetype, `monsters` for a monster archetype | schema; validator error when no combatant spawn **of this chunk** is on the team (`surprise.sides[k]: no combatant spawn in this chunk is on team ...`) |
| `spawns` | non-empty, unique indices into this chunk's `spawns[]` (`EntitySpawn.stable_id` is derived from the index and is forbidden in files) | schema integer 0..2^32-1 + the float rejection; validator errors for an index past the end and for a spawn whose archetype is not a monster / character (no combatant: `apply_surprise` would refuse its id) |
| hashing | not part of `content_hash`: `chunk_codec.cpp` ignores unknown top-level keys, and the Python mirror hashes the decoded chunk | `test_surprise_is_not_hashed` |

**Loader contract** (Engine Core, when it lands):

1. Resolve per chunk: `sides` -> every combatant spawn of that chunk whose `spawn_team_name` is listed; `spawns` -> `spawns[i].stable_id`.
   A chunk's `surprise` only ever names that chunk's own spawns (a multi-chunk combat takes the union over its chunks). Spawns whose
   archetype is not loaded are skipped like in `Combat::create` (non-combatants).
2. Call `Combat::apply_surprise(ids)` once, after `Combat::create` and before the first command (the call is refused after a command,
   with a pending decision, or for an unknown or dead id). Replays pass the same set: `surprised_at_start()` -> `replay(..., surprised)`.
3. Semantics are the rules' (#108): a surprised creature only ends its turn in round 1 and cannot react until that turn ends; the
   0xA8 hash fold applies only while one is surprised. Listing every side is legal (everyone loses round 1).
4. Rolled surprise (Dexterity (Stealth) vs passive Perception, `Combat::surprised_by_stealth`) is **not** part of this key; a later
   additive key (for example a `stealth` list of hiders) would be a third, exclusive arm.

Versioning: an additive optional top-level key of chunk@1 with a new closed `$defs/surprise`. No tag change, no migration: the old
schema rejected the key (chunk@1 is closed), and no shipped or `tests/compat` chunk carries it (pinned by
`test_no_shipped_or_compat_chunk_carries_surprise`), so nothing existing changes meaning when the loader lands. A chunk that carries it
today is authored with that intent (the warning says so). Fixtures: `tests/validate/fixtures/surprise/`; cases:
`tools/validate/test_validate_packs.py` `SURPRISE_CASES`.

## 9. R-G12 transforms: spell@1 `polymorph`, common@2 `wild_shape` / `shapechanger`, `requires_humanoid_form`

Agreed with Rules (PR #156, `docs/proposals/VERSION_BUMP_BATCH.md` 7.2q). Additive optional schema keys and new closed arms only,
so no version bump (`docs/CONTENT_COMPAT.md`). Integers only: CRs are monster@4 `challenge.rating` strings compared as CR*8
(0, 1/8 = 1, 1/4 = 2, 1/2 = 4, n = 8n). `form_archetype` (ActionRequest) = 1 + index into `forms[]` (at most 255 forms).
Form ids resolve across the pack set, dependency packs included; every form must be a beast.

**Version gate (sim, EC fix/reach0-gates).** `wild_shape` and `shapechanger` are live at `character@4` / `monster@4` only. Like `extra_attack` and `gaze` (section 11) they are not in the frozen 3 -> 4 kind list, so the sim gates them in the loader hook: a file that declares `@3` or older lists the feature in `Archetype::inert_features` (`<fid> (wild_shape)` / `<fid> (shapechanger)`) and never parses it (no key errors, no FeatureSpec, no form swap); `@1` / `@2` effects are already inert through the 2 -> 3 migration. This is the CONTENT_COMPAT convention (a version below a kind's minimum is inert, never a load error). The `shapechanger` creature fact is read as before. Pinned by `transforms_content_tests.cpp` ("version gate").

**spell@1 `polymorph`** `{kind, forms (required, 1..255), max_cr ("target_level" default, or a CR string), save {ability} (default wis)}`.
Loader: rules spell loader key `polymorph` -> `SpellEffectKind::Polymorph`, concentration from the spell; Rules parses it with
these exact strings.

| finding | severity |
|---|---|
| `polymorph: primary effect only` | error (polymorph in effects[1..]) |
| `polymorph: one target` | error (`targets.count` != 1 or an `area`) |
| `polymorph: needs concentration` | error |
| `polymorph: unknown form '<id>'` / `polymorph: form '<id>' is not a beast` / `polymorph: duplicate form '<id>'` | error |
| `polymorph: form '<id>' above max_cr` | warning (fixed `max_cr` only; `target_level` is sim's cast-time check) |

**common@2 `wild_shape`** (character feature) `{kind, pool (required), cost (action), class (druid), forms (required),
max_cr_by_level (required), no_fly_below (8), no_swim_below (4)}`; no duration key (the engine computes it). Loader: Engine Core
`build_form`.

| finding | severity |
|---|---|
| `wild_shape: unknown pool '<id>'` / `wild_shape: pool '<id>' must recharge on short_rest` | error |
| `wild_shape: max_cr_by_level levels must be strictly ascending` | error |
| `wild_shape: unknown form '<id>'` / `wild_shape: form '<id>' is not a beast` / `wild_shape: duplicate form '<id>'` | error |
| `wild_shape: one declaration per document` | error |
| `wild_shape: pool '<id>' max should be 2` | warning |
| `wild_shape: form '<id>' above every max_cr_by_level row` | warning |
| `wild_shape: class '<c>' not in classes[]` | warning |

**common@2 `shapechanger`** (monster or character trait) `{kind, cost (action), forms: [{id, name, size?, armor_class?, speed?
(replaces the whole object), actions? (own actions[] ids, unique), creature_type?}] (1..255)}`. Loader: Engine Core `build_form`.

| finding | severity |
|---|---|
| `shapechanger trait requires shapechanger: true` (the #141 creature fact) | error |
| `shapechanger: duplicate form id '<id>'` / `shapechanger: form '<f>' names unknown action '<a>'` | error |
| `shapechanger: one declaration per document` | error |
| `shapechanger: form '<f>' changes nothing` / `shapechanger: form '<f>' allows no actions` (empty list) | warning |

With the trait present, the #141 `shapechanger is reserved` warning is dropped (the trait reads the boolean); the boolean without
the trait stays legal and keeps that warning.

**`requires_humanoid_form`** (common@2 `$defs/trait`, optional boolean, default false): error `requires_humanoid_form on the
wild_shape feature itself`; warning `requires_humanoid_form has no effect without wild_shape`.

**Loaded kinds (EC #176).** The sim loaders for `wild_shape` / `shapechanger` read the common@2 keys above (#176), so both are
known kinds of the `@4` rows of the tag table (`checks_v4.COMPILED_EFFECT_KINDS_AT_4`) and no longer get the unknown-kind
warning there; below `@4` they keep it. The schema arms match the loader's key lists: shapechanger effect `{kind, cost, forms}`,
form `{id, name, size, armor_class, speed, actions, creature_type}` (anything else, e.g. `speed_walk`, is refused: use
`speed {walk}`), `requires_humanoid_form` on the feature object. `polymorph` is parsed by the rules spell loader since #171
(no reserved warning; the unknown-form, not-a-beast and above-max_cr checks stay).

**Cast-time refusals (rules only; documented, not validated):** `polymorph: target is a shapechanger`, `target has 0 hit points`,
`target already transformed`, `feature not usable in this form`.

Tests: `tests/validate/test_v4_validator.py` `RG12Transforms`, `tests/validate/cases/polymorph_*`,
`tests/validate/effect_cases/v4_wild_shape_*` / `v4_shapechanger_*`, `tests/validate/test_union_arms.py` `TransformArmsRG12`.

## 10. Feature kind `slot_recovery` (open kind, VERSION_BUMP_BATCH 7.2n, sim #148)

**Status: loaded.** sim #148 (`features.cpp` `apply_slot_recovery`) reads it, so it is an open kind like the R-G7 / R-G14 kinds
(`checks_v4.OPEN_EFFECT_KINDS_RG7`; no minimum version, active at @3/@4, inert at @1/@2). The former reserved warning is gone.
The schema arm checks the shape; `checks_v4.check_slot_recovery` mirrors the loader errors the arm cannot express.

```json
"effect": { "kind": "slot_recovery", "class": "wizard", "max_slot_level": 5, "uses": 1 }
```

| part | rule | schema / validator |
|---|---|---|
| `class` | `wizard` \| `druid`, required | schema enum (loader: `slot_recovery class must be wizard or druid`); validator error `<id>: slot_recovery class '...' is not in classes[]` when no `classes[]` entry has that class (always on a monster), `slot_recovery class level out of range 1..20` when the summed class level is outside 1..20, and `slot_recovery declared twice for class '...'` for a second declaration of one class (all loader wording) |
| `max_slot_level` | integer 1..9, default 5 | schema + float rejection |
| `uses` | integer 1..255, default 1 | schema + float rejection |
| other keys | ignored (the effect object is open, append-only) | none |

**Loader** (sim #148): `SlotRecoverySpec { feature_id, class_level = summed level of the classes[] entries named by class,
max_slot_level, uses }`; after a successful `sim::short_rest` the caller's choice goes to `rules5e::apply_slot_recovery`. The budget,
ceil(class level / 2), is derived, not authored.

Content: `srd51.character.wizard_level_1..5` carry `arcane_recovery`; `srd51.character.druid_level_2..5` carry `natural_recovery`
(`class druid`). Cases: `tests/validate/effect_cases/*slot_recovery*`.

## 11. Feature kind `gaze` (Petrifying Gaze, VERSION_BUMP_BATCH 7.2p, sim #153)

`monster@4` / `character@4` trait or feature effect, compiled by sim `content.cpp` `compile_gaze` (#153) into a synthetic Save
`SpellDef` and a `Combatant::Gaze{spell_id, range_ft}`. Not a registry kind and not in the frozen 3 -> 4 list: the sim gates it at
@4 itself, so a file that declares `@3` or older lists it inert (validator: unknown-kind warning there). Schema: the closed inline
`gaze` arm of `common@2 $defs/effect` (no new `$defs` entry: the VERSION_BUMP_BATCH 1.1 def list is unchanged) (`effect_live` excludes `gaze`, so only the closed arm accepts it).

```json
"effect": { "kind": "gaze", "range_ft": 30, "save": { "ability": "con", "dc": 12 }, "condition": "restrained",
            "repeat_save": "end_of_turn", "escalates": true, "escalate_to": "petrified" }
```

| key | rule | loader default / error (`<id>: gaze '<fid>': ...`) |
|---|---|---|
| `range_ft` | required, integer multiple of 5 in 5..65530 | `bad range_ft` |
| `save` | required, `{ability, dc 1..30}` (common@2 `$defs/save`) | `missing save` / `bad save` |
| `condition` | common@1 condition | default `restrained`; `bad condition` |
| `repeat_save` | `end_of_turn` \| `start_of_turn` \| `none` | default `end_of_turn`; `bad repeat_save` |
| `escalates` | boolean | default false: a failed repeat save turns `condition` into `escalate_to` |
| `escalate_to` | common@1 condition | default `petrified`; `bad escalate_to` |
| `escalate_margin` | integer 0..30 | default 0; failing the first save by this much or more gives `escalate_to` at once (medusa 5); `bad escalate_margin` |

Validator (`checks_v4.check_gaze`, @4 rows only): the loader's refusals above as errors in its wording (the closed arm also rejects
them, but its `anyOf` message names no field), keys outside the arm as errors, and a **warning** when `condition`, `repeat_save` or
`escalate_to` is omitted (the loader's defaults restrained / end_of_turn / petrified then apply silently). The averting choice, the
sight check (`gaze_seen`) and the turn-start `GazeResponse` are the sim's (7.2p hand-off), not content. Cases:
`tests/validate/effect_cases/*gaze*`.

## 12. Character senses and racial Darkvision (EC #236, validator `checks_v4.check_race_senses`)

PC senses use the stat block's existing `senses` object (`common@1 $defs/senses`, required on character@2 / @3 / @4 since those versions): `senses.darkvision` / `blindsight` / `tremorsense` / `truesight` are integer feet, `passive_perception` stays 10 + Perception. No schema change, no version bump: EC #236's loader reads the same block for characters and monsters into `Combatant::darkvision_ft` ... `truesight_ft` (0 when absent; never hashed).

The validator ties the race string to Darkvision (character@2+, errors):

| race strings | rule |
|---|---|
| `dwarf`, `hill_dwarf`, `elf`, `high_elf`, `gnome`, `rock_gnome`, `half_elf`, `half_orc`, `tiefling` | `senses.darkvision` must be 60: `race '<race>': senses.darkvision must be 60 (SRD racial Darkvision), got <value>` |
| `human`, `halfling`, `lightfoot_halfling`, `dragonborn` | no `senses.darkvision`: `race '<race>': senses.darkvision <value> not allowed (the race has no Darkvision in SRD 5.1)` |

Other race strings are not checked. The level-1 hit point check adds SRD Dwarven Toughness (+1 per level) for `hill_dwarf`. Sample PCs: `srd51.character.sample_hill_dwarf_cleric_1`, `sample_high_elf_wizard_1`, `sample_tiefling_warlock_1` (`characters/sample_*.json`).

Elf Keen Senses is proficiency in Perception, already carried by `skills.perception`. It is not the monster trait in §30.


## 13. Light gear (item@2 category `gear`, docs/proposals/EQUIPMENT.md 6.2)

srd51.core carries the SRD 5.1 light sources as item@2 `gear` (5e-database a6212be, costs in cp, weights in oz, descriptions verbatim):

| Item | `light` | Notes |
|---|---|---|
| `srd51.item.torch` | 20 / 20 radius, 600 rounds, no fuel (consumed) | `torch_attack {damage [{flat 1, fire}], requires_lit}` |
| `srd51.item.candle` | 5 / 5 radius, 600 rounds, no fuel | |
| `srd51.item.lamp` | 15 / 30 radius, 3600 rounds, fuel `srd51.item.oil_flask` | |
| `srd51.item.lantern_hooded` | 30 / 30 radius, 3600 rounds, oil | state `hooded` (bright 0, dim 5), `toggle: action` |
| `srd51.item.lantern_bullseye` | 60 / 60 cone (length = bright_ft), 3600 rounds, oil | |
| `srd51.item.oil_flask` | none | the fuel; splash / thrown / pooled-fire effects are not modelled yet |
| `srd51.item.tinderbox` | none | |

- `dim_ft` is additional beyond `bright_ft`. 1 hour = 600 rounds, and 6 hours per flask = 3600.
- Every light source has `lit_by_default: false`, `hands: 1` and `light.preset` `srd51.core.light.<name>` (`torch`, `candle`, `lamp`, `lantern_hooded`, `lantern_bullseye`), the keys Render's #233 / #255 glow palette uses. No `visual` is authored, so the built-in styles apply. **Lighting takes an action** (Tinderbox: "Using it to light a torch--or anything else with abundant, exposed fuel--takes an action").
- **Inert until equipment produces light (after #244).** The sim does not load item documents. Listing these items in `equipment[]` changes no fight, and Session `carried_lights` / `pc_torches` remain the light producers. Tests: `tests/validate/test_srd51_equipment.py` (`LIGHT_GEAR`).

## 14. srd51.core monsters at monster@5 with `derive: true` (docs/proposals/EQUIPMENT.md 5)

All 33 srd51.core monster@4 files are now monster@5 with `derive: true`. `goblin` stays at monster@3 for fl1 compatibility. The printed `armor_class.value`, `to_hit` and `damage[0].dice` are kept and become assertions. The validator (`checks_v4.check_monster_derive`, a mirror of `rules5e::derive_monster`) uses the 5.6 strings.

- **Armor and shield** are `equipment[]` entries with `equipped: true`, taken from the printed AC note.
- **Weapons:** every weapon attack names its `weapon` (an item id, or `#local`), and the item is listed in `equipment[]`. The melee weapon is equipped; ranged backups and javelins are carried.
- **`use`** (added to the monster@5 action): `two_hands` for a versatile die or a two-handed melee weapon, `thrown` for a thrown use. The default is `one_hand`. It is explicit, never inferred from the action id.
- **Natural attacks:** `natural {dice, ability}`. Gelatinous Cube Pseudopod has `damage_ability: "none"`.
- **Local weapons:** lizardfolk Heavy Club 1d6 and Spiked Shield 1d6, grimlock Spiked Bone Club 1d4. The 1d4 rider stays as `damage[1]`, unchecked.
- **Structure:**
  - `natural_armor`: animated armor 18, basilisk 13, black bear 11, black dragon wyrmling 15, blue dragon wyrmling 17, boar 11, dire wolf 12, gargoyle 15, giant spider 11, green dragon wyrmling 16, lizardfolk 13, medusa 13, red dragon wyrmling 17, white dragon wyrmling 16, wolf 11.
  - Ogre: `weapon_dice_multiplier: 2`.
  - Bugbear Brute: `{kind: weapon_extra_dice, dice: 1, melee_only: true}`. It is read only by the derivation, so the sim still uses the printed dice.
- **`hands`** is explicit: 0 for beasts, the dragon, the cube, the gargoyle, the swarm, the toad and the spider; 2 otherwise.
- **The 4 approved adjustments**, which the validator lists as warnings:
  - skeleton `ac_adjust +1` ("armor scraps");
  - black bear bite and claws `attack_bonus 3`;
  - ghoul bite `attack_bonus 2`;
  - mule hooves `attack_bonus 2` (bestiary v0.1 batch 2: SRD prints +2, derived +4; the printed value wins wherever printed and derived differ, with a test DEVIATIONS entry).
- **The loader:** until Engine Core wires `derive`, it uses the printed numbers exactly as written, so no fight changes. `rules5e::derive_monster` reproduces all 33 with no errors (cross-checked locally).

- **Alignment.** `schemas/common/v1.schema.json` `$defs/alignment` includes the enum value "neutral good (50%) or neutral evil (50%)", the cloud giant's SRD 5.1 print. The sim does not read alignment.

## 15. srd51.core PCs at character@5 with `derive: true` (docs/proposals/EQUIPMENT.md 1, 2, 3; PR C)

All 63 srd51.core PCs are now character@5 with `derive: true`. The sample pack's character@3 stays as it is: @3 -> @5 is not an identity migration, and the vertical slice goldens read it.

- **Equipment:**
  - The equipped weapon has `hand: "main"` and the equipped shield `hand: "off"`. Backup weapons are carried.
  - Every weapon attack names its `weapon` (an `equipment[]` item) and `use` (`two_hands` for two-handed and versatile grips, `thrown` for thrown uses). These are character@5 action keys, appended like monster@5's. The monk's `unarmed_strike` stays underived (an engine built-in).
- **Ammunition:**
  - Ammunition weapons are item@2 with `ammo_kind`.
  - Starting ammunition is a stack: 20 `srd51.item.arrow` / `crossbow_bolt` / `sling_bullet`, or 50 `blowgun_needle`, replacing the descriptive `arrows_20` / `crossbow_bolts_20` strings.
  - The ammunition items are per piece. `weight_oz` is omitted, and so is the sling bullet's `cost_cp` (not whole numbers).
- **Proficiencies:**
  - `weapon_proficiencies` / `armor_proficiencies` are the SRD class plus race grants. The mirror is `checks_v4.SRD_CLASS_PROFICIENCIES` / `SRD_RACE_WEAPON_PROFICIENCIES`, pinned to `tests/validate/data/srd51_proficiencies_5e_database_a6212be.json`.
  - A named weapon covered by `simple` / `martial` is not listed again.
  - A missing grant is an error: `<id>: <key> missing '<entry>' (SRD 5.1 class / race)`. An extra one is a warning: `<id>: <key> '<entry>' is not granted by the SRD 5.1 class / race`.
- **Derivation** (`checks_v4.check_character_derive`, rules5e `compute_ac` / `derive_weapon_attack` semantics):
  - AC comes from the equipped armor and shield, plus feature bases: barbarian and monk `unarmored_defense` (the monk's is lost with a shield), `draconic_resilience` 13 + Dex, and `armor_of_shadows` (Mage Armor counted as in force).
  - To-hit adds PB only with proficiency. Monk Martial Arts uses the higher of Str / Dex with monk weapons.
  - Feature rows (Defense, Archery, Dueling) are applied by the engine on top, so they are never part of the printed numbers.
  - The strings follow the 5.6 forms (`<id>: derived AC ...`, `<id>.<action>: derived to-hit ...`, `... derived damage ...`).
  - All 63 PCs reproduce their printed AC and attacks (also cross-checked locally against the rules5e functions).

## 16. Ammunition containers (item@2 gear `container`, EQUIPMENT 2.5)

These are SRD 5.1 containers from 5e-database a6212be, with exact costs, weights and descriptions:

| Item | Cost / weight | `container.holds` |
|---|---|---|
| `srd51.item.quiver` | 1 gp / 1 lb | arrow 20 |
| `srd51.item.case_crossbow_bolt` | 1 gp / 1 lb | bolt 20 |
| `srd51.item.pouch` | 5 sp / 1 lb | sling_bullet 20 or needle 50 (one kind at a time) |

- The SRD has no blowgun needle case: the Pouch is the needle container.
- `container` is `{holds: [{ammo_kind, capacity}]}`, gear only, with unique kinds. A list was needed because the Pouch's capacity differs per kind.
- **Ammunition pieces** (`srd51.item.arrow`, `crossbow_bolt`, `sling_bullet`, `blowgun_needle`):
  - Arrows and bolts cost 5 cp each, needles 2 cp each.
  - The sling bullet (0.2 cp) has no `cost_cp`, and no piece has `weight_oz` (none is a whole number of ounces).
- **Ready for the ammunition recovery rule** (EQUIPMENT 2.5: spend one per attack; recover `floor(spent / 2)` after combat). Stacks are `equipment[]` counts (§15), and these containers give the capacity a stack fits in.
- **Inert today:** the sim loads no item documents. PCs do not list containers yet; adding them changes no number.

## 17. Burrow speed (`speed.burrow`)

Burrowed creatures pass under the surface per the approved altitude engine conventions, docs/SRD_COMBAT_COVERAGE.md §11.8 "Altitude engine conventions (approved)".

`common@1 $defs/speed` already accepts optional `burrow` (the same `feet` def as `fly`, `swim` and `climb`: integer 0..255, multiple of 5). The loader (`ContentLibrary::add`) reads it for monsters and characters into `rules5e::Combatant::burrow_ft` (`uint8_t`, 0 when the key is absent, not an integer, or negative; values above 255 clamp to 255), the same way it reads `speed.climb`. `FormStats::burrow_ft` is copied with the other speeds when a form is saved, applied or built, so a transform replaces it and a revert restores it. A shapechanger form's `speed` object still replaces only `walk`, the same as it does for `climb`.

It is static content and is not folded into `summons_digest` or `Combat::hash`, the same way `fly_ft`, `swim_ft` and `climb_ft` are not. Since altitude PR2 (feat/altitude-move) burrow **is a movement mode**: `ActionRequest::move_mode` 4 spends the burrow speed through `move_allowance`, budgeted like fly / swim / climb (the turn's budget is shared, Dash grants it again), and a creature without a burrow speed cannot burrow (`no such speed`; the sim refuses going below the ground). A burrowed creature (`alt_ft < 0` on walkable, non-water ground) moves under difficult terrain, ledges and surface creatures at 5 ft per tile. **Tunnelling** (leaving a passable tunnel, burrowing through solid rock or walls) has no engine support. No content-schema version bump and no new sim-event tag: the key was already optional, and mode 4 is a new value of the existing 0xC3 `move_mode` fold.

## 18. Spellcasting focus family (item@2 gear `focus`)

`focus: "arcane" | "druidic" | "holy"` is an optional, closed, additive key on item@2 `gear` (no version bump; gear arm only, `test_union_arms.py` row). It marks the SRD spellcasting foci:

| `focus` | srd51.core items |
|---|---|
| `arcane` | `arcane_focus_crystal`, `_orb`, `_rod`, `_staff`, `_wand` |
| `druidic` | `druidic_focus_sprig_of_mistletoe`, `_totem`, `_wooden_staff`, `_yew_wand` |
| `holy` | `holy_symbol_amulet`, `_emblem`, `_reliquary` |

- The component pouch carries no `focus`: it holds materials, it is not a focus.
- **Inert until rules reads it.** No C++ reads the key yet. The sim loads gear as `ItemKind::Other`, not `ItemKind::Focus` (EQUIPMENT 3.2: focus hand, worn holy symbol, emblem on a shield). Adding it changes no fight and no hash.
- Tests: `tests/validate/test_srd51_equipment.py` (`FOCUS_FAMILY`, `test_focus_field_schema`).
- Deferred equipment mechanics are listed in `docs/SRD_EQUIPMENT_DEFERRED.md`.

## 19. Flat action damage (monster@5)

SRD stat blocks such as rat, cat, owl, crab, and scorpion print a fixed amount: "Hit: 1 piercing damage." A monster@5 action
`damage[]` component (including `extra_damage`) may be written as `{"flat": N, "type": "<damage_type>"}`, with N between 1 and 255.

- `$defs/monster_damage` in `schemas/monster/v5.schema.json` is a `oneOf` of the common@2 `damage` component (`dice`) and the
  flat arm. A component has `flat` or `dice`, never both. The flat arm is closed: no `bonus_vs`, and no separate modifier field.
  A modifier belongs in the dice string (`"1d4+2"`), and `flat` is already the whole amount.
- The loader maps `flat: N` to `DiceExpr{0, 0, N}`. With count 0, `roll_dice` draws no RNG, and a critical hit does not double the
  amount (only dice double).
- Use `flat` only for amounts printed without dice. Do not write `"dice": "1d1"`, because a crit doubles it.
- Only monster@5 accepts it. monster@4, character, and common@2 are unchanged. Archetype data is static, so there is no hash
  format change and no SIM_EVENTS tag.
- Mixed components are fine: `[{"flat": 1, "type": "piercing"}, {"dice": "3d4", "type": "poison"}]`.
- **Natural weapon source.** monster@5 attacks name their source with `weapon` or `natural`, and that rule is unchanged. For a flat
  attack, `natural` takes `flat` instead of `dice`: `"natural": {"flat": 1, "ability": "dex"}`. `natural.flat` (1..255) and
  `natural.dice` (NdM) are exclusive (`oneOf`). Never write `"dice": "1"`. `flat` is the whole amount, so `damage_ability` is not
  allowed with it. The validator requires `natural.flat` to equal `damage[0].flat`
  (`/actions/<i>: natural.flat N != damage[0] flat M`). With `derive: true`, the derived damage is the flat amount and the to-hit
  is derived from `ability` as usual. Use `attack_bonus` with a reason when the printed to-hit differs (the SRD Cat prints +0).
  Example: `tests/validate/fixtures/monster_flat/monsters/cat.json`:

  ```json
  {"id": "claws", "name": "Claws", "kind": "melee_weapon_attack",
   "natural": {"flat": 1, "ability": "dex"},
   "attack_bonus": {"value": 0, "reason": "SRD Cat Claws prints +0; Dex 15 + PB 2 = +4"},
   "to_hit": 0, "reach": 5, "targets": 1,
   "damage": [{"flat": 1, "type": "slashing"}],
   "description": "Melee Weapon Attack: +0 to hit, reach 5 ft., one target. Hit: 1 slashing damage."}
  ```

## 20. SRD tools (item@2 gear `tool_kind`)

(Sections 17 to 19 are taken: 17 burrow (#290), 18 the gear `focus` key (#292), 19 flat damage.) SRD 5.1 tools are item@2 `gear` with an optional, closed, additive `tool_kind`. It takes one of four values, which mirror the 5e-database `tool_category`:

| `tool_kind` | SRD category |
|---|---|
| `artisans_tools` | Artisan's Tools |
| `gaming_set` | Gaming Sets |
| `musical_instrument` | Musical Instrument |
| `other_tools` | Other Tools (navigator's, thieves') |

- **Why a field, not a new category:** a key on the gear arm keeps every gear key (`hands`, `description`, ...) and needs no union arm. It follows the same pattern as `container` and `focus`, and needs no version bump.
- **Content:** ids are the snake_case of the 5e-database index; names, costs, weights and descriptions are verbatim.
- **Disguise, forgery, herbalism and poisoner's kits** are printed in the SRD 5.1 Tools table, but the 5e-database mirror files them under adventuring-gear kits and `tool_kind` mirrors the mirror's `tool_category`, so (Phase 0.6) they are plain gear with no `tool_kind`, like the healer's kit. `TOOLS` stays 31.
- **Inert:** no tool-proficiency checks exist. No validator check, rules code or sim reads `tool_kind`, and characters' tool proficiencies stay descriptive.
- **Healer's kit** is SRD adventuring gear (kits), not a tool, so it is plain gear with no `tool_kind`.
- **Tests:** `tests/validate/test_srd51_equipment.py` (`TOOLS`, `test_tools`, `test_tool_kind_schema`).

## 21. Printed-damage override and size-gated save riders (monster@5, Gladiator)

- **`damage_override {dice, reason}`** is an optional monster@5 action key, the damage counterpart of `attack_bonus`.
  - It replaces the derived `damage[0]` (it is not a delta) when the derivation can't reach the stat block's printed damage. `reason` is required and must cite the SRD 5.1 stat block.
  - It is an error when the reason is blank, or when the derived damage already matches ("damage_override is not needed"). The validator lists every override as a warning, as it does for `attack_bonus`.
  - Brute (`weapon_extra_dice`, `melee_only: true`) adds its die on melee use only. The SRD Bugbear Javelin prints "9 (2d6 + 2) piercing damage in melee or 5 (1d6 + 2) piercing damage at range", so the bugbear stays as printed and needs no override.
  - The SRD Gladiator Spear prints a single line for both uses: "Melee or Ranged Weapon Attack: +7 to hit, reach 5 ft. or range 20/60 ft., one target. Hit: 11 (2d6 + 4) piercing damage". Its `use: thrown` action therefore carries `damage_override {dice: "2d6+4", reason: ...}`. There is no thrown variant of Brute.
- **Size gate on a `save_condition` rider.** The first `apply[]` entry may carry `max_size` without `contain`.
  - SRD Gladiator Shield Bash: "If the target is a Medium or smaller creature, it must succeed on a DC 15 Strength saving throw or be knocked prone."
  - A target larger than `max_size` makes no save and gets no condition. The hit's damage still applies.
  - On a later `apply[]` entry, or on a `save_effect` action without `contain`, `max_size` is a load error (`checks_v4.check_save_max_size` mirrors the sim loader).
  - There is no new state, so no hash change.

## 22. Item `material` (item@1 / item@2 weapon, armor, shield)

Optional on the weapon, armor, and shield arms of `item@1` and `item@2`. Gear, ammunition, and valuable do not take it (the arm `propertyNames` lists omit it; `tests/validate/test_union_arms.py`).

| value | meaning |
|---|---|
| `metal` | manufactured metal |
| `wood` | wood |
| `leather` | leather |
| `hide` | hide |
| `cloth` | cloth |
| `rope` | rope |

**When `material` is absent, `manufactured_metal()` falls back to the old category rule.** Omitting the key is `ItemMaterial::Absent`. The predicate (`engine/rules/src/encounter.cpp`) then uses the category rule that used to sit at encounter.cpp ~3078: any weapon, armor, or shield counts as manufactured metal. Only an explicit non-metal value (`wood`, `leather`, `hide`, `cloth`, `rope`) removes a Heat Metal or rust target. An unknown string is not one of those values. `material_of` (`engine/core/sim/src/equipment.cpp`) leaves it `ItemMaterial::Absent` and emits a loader warning on `ContentLibrary::warnings()` (the same channel as a summon `max_count` that clips a CR band). It does not map the string to a non-metal material. No `item@1` / `item@2` bump: an old file that omits the key keeps the meaning it had.

Heat Metal and rust-type effects key off `manufactured_metal()`. The predicate is true when the kind is weapon, armor, or shield and the material is `metal` or absent. It is false for an explicit non-metal value. `legal_actions` and `cast_spell_impl` share it, so a listed Heat Metal cast is one `equip_item` per object the cast would accept: a hand instance whose def is manufactured metal, or worn armor whose def id is manufactured metal. A hand whose instance equals the armor def id wins, so a non-metal object in that hand does not fall through to the armor. Worn armor cannot be dropped. Ammunition, a light, a focus, and a weapon, armor, or shield with an explicit non-metal material are refused with `heat_metal: no metal object`. Rust Metal is not authored yet; when it is, it uses this predicate rather than item category.

A weapon with a metal head or blade counts as a manufactured metal object. The spear and the javelin are `metal`, matching the pike, the halberd, the glaive, the lance, and the crossbows. All-wood or otherwise non-metal gear stays non-metal: club, greatclub, quarterstaff, shortbow, longbow, sling, blowgun, a dart when it is all wood (otherwise `metal`; the srd51 dart is metal), whip (`leather`) and net (`rope`), and padded, leather, studded leather, and hide armor. The generic shield is `metal` (the SRD allows wood or metal; metal is the default, so the shield is a Heat Metal target). srd51.core sets the key on every weapon, armor, and shield (`tests/validate/test_srd51_equipment.py` `MATERIAL`).

Versioning: appended, no tag change, no migration, no `api_level` gate. The field is not hashed, so goldens are unchanged. The justification and the Elf (tools/content) sign-off are in `docs/proposals/VERSION_BUMP_BATCH.md` (7.2zh follow-up).

§20-21 are reserved for in-flight branches.

<!-- Code, schema and tests cite this section by its title ("Attack ability"), not its number. -->
## 23. Attack ability (monster@5 action `ability`, Strength Drain ruling)

An optional monster@5 weapon-attack key: `"ability": "str" | "dex" | "none"`. It names the ability the printed `to_hit` and damage
use; `none` means no ability modifier. It is read only when it matters: when a score is reduced (Strength Drain recomputes the
attack at use time by the modifier change) and for the two-weapon off-hand.

- **Present: it wins** (over a finesse property and over inference).
- **Absent: still valid, no version bump.** The loader falls back in this order (Lich ruling):
  1. a ranged weapon attack (`ranged_weapon_attack`) that is not thrown (no `thrown` on the action, the item, or the `weapons[]`
     entry it names) uses Dex;
  2. a finesse weapon (action `properties`, or the item / `weapons[]` entry it names) uses the better of Str / Dex;
  3. otherwise it is inferred from the number: Str if `to_hit` = Str mod + PB, else Dex if = Dex mod + PB, else none. When both
     match (an ambiguous Str/Dex tie) it picks Str and emits a loader warning (`ContentLibrary::warnings()`); set `ability` to
     silence it.
- Any other value is a load error; on a monster@4 or older file the key is a load error; on a non-weapon action the validator
  refuses it (`checks_v4.BATCH3_WEAPON_ONLY_KEYS`).
- Two-weapon fighting (SRD 5.1): the off-hand bonus attack adds the attack's effective ability modifier to damage only when it is
  negative (the Two-Weapon Fighting style still adds it in full).

## 24. Headless encounter scenarios (`scenario@1`)

Not a pack document and not a migrated content type. The C++ `SchemaRegistry` does not register it. `tools/validate/validate_packs.py` loads `schemas/scenario/v1.schema.json` on the default `content_validate` run (no pack arguments) and checks each `scenarios/<name>/scenario.json`. `tools/encounter_runner` parses the file itself. See `tools/encounter_runner/README.md`.

| field | rule |
|---|---|
| `id` | dotted id, unique under `scenarios/` |
| `seed` | integer 0 .. 2^64-1. The encounter RNG seed |
| `pack` | pack id under `content/packs`. Archetypes resolve through that pack and its depends |
| `board` | exactly one of `chunk` (pack-relative `chunk@` file, no `..`) or `map` (open 32×32 floor, optional `blocked` tiles that block move and sight) |
| `party`, `monsters` | at least one each. `id`, `archetype`, `tile` `{x,y}` in 0..31, optional `team` (default `party` / `monsters`), optional `ablaze` (boolean). Party archetypes are characters; monster archetypes are monsters. Ids and tiles are unique. At least two teams. `ablaze` true is copied into the spawn override and starts a creature with `ignited_illumination` ablaze (§84). Absent or false leaves it dark. A creature without that trait is `spawn overrides.ablaze needs ignited_illumination`. Old scenarios omit the key and load unchanged |
| `surprise` | roster ids, or `{hiders: [{who, stealth}]}` (`stealth` is a Dexterity (Stealth) total, -32768..32767). An empty array surprises nobody |
| `end_condition` | `teams` (a team with nobody conscious), `no_pc_conscious`, or `no_pc_or_no_opponent` |
| `round_cap` | integer 1..10000 |

Roster order is party, then monsters. Stable ids are `spawn_stable_id(chunk coord, index)` in that order. A chunk file's own spawns are replaced. An open map is chunk coord `(0,0,0)`.

The runner applies surprise before the first command, then `sim::set_scenario_end`. The built-in policy runs first. Round cap: when `round_cap != 0` and `state.round > round_cap`, and the built-in policy returned nothing, the outcome is `EndReason::Custom` (a cap of N fires at the start of round N+1). `ScenarioEnd` is replay input (`replay(..., surprised_at_start(), scenario_end())`). It is not an input to `Combat::hash`. The `EncounterEnded` event it emits (`a` = `EndReason`) is folded with the rest of the event stream, so a custom end changes the digest only through that event.

Both sides use `sim::NearestEnemyPolicy`. The same seed and pack contents print the same stdout. `golden.txt` is that stdout without `--log`, LF. `encounter_scenario_<name>` runs it twice against the golden.

Directory name: `^[a-z][a-z0-9_]*$`. Integers only. `golden.txt` must be non-empty. Explicit pack arguments to the validator skip this check, so the pack summary line is unchanged.

Parked monsters are soft-blocked from these playable encounters. A roster `archetype` on `party` or `monsters` whose id is a Deferred row in `docs/SRD_MONSTERS_DEFERRED.md` prints `warning <scenario>: <slot>: archetype '<id>' is Parked ... and is soft-blocked from this playable encounter`. The warning does not fail the scenario. Authored rows, including **partial** rows, are not parked. `srd51.monster.goblin` is not in that ledger. The check reads the ledger; it does not add a stat block and does not approximate the blocking mechanic. `encounter_runner` still loads whatever the pack contains. A Deferred id with no monster file fails the existing archetype lookup, and the soft-block warning is printed as well.

## 25. Printed passive Perception (monster@5 `passive_perception_reason`, Tier-A)

- `senses.passive_perception` must equal 10 + Perception (the `skills.perception` value, else the Wis modifier). On a
  monster@5 file a mismatch is allowed only with top-level `passive_perception_reason: "srd_printed"` (the SRD 5.1 printed
  value; validator warning instead of an error). The reason on a matching value, any other value, or on a non-monster@5 file
  is refused.
- The sim stores the printed value in `Combatant::passive_perception_override` (static content, never hashed) and
  `rules5e::passive_perception` uses it instead of 10 + Perception (Hide, hidden-from, surprise). It shifts by the same
  effective-Wis modifier delta as the derived value (a Wis reduction moves both), and caller bonuses (dim light -5) still apply.
- Printed SRD passives never include Keen Senses (wolf, hell hound: 10 + Perception exactly). The keen hook (§30) adds
  +5 only on a Wisdom (Perception) check that relies on a listed sense, and on the Hide / surprise passives described there.
  It never changes `passive_perception` or the printed number.
- SRD 5.1 data blocks whose printed passive differs from 10 + Perception (5e-database copy): black bear,
  half-red dragon veteran, spider, swarm of ravens. The blink dog was listed here from that copy (passive 10) but was
  corrected to the SRD 5.1 print of 13, which matches 10 + Perception +3, so it does not carry `passive_perception_reason`.
  The half-red dragon veteran is authored: its printed Perception +2 and passive 12 already match (10 + the printed skill
  total), so it does not need `passive_perception_reason`. Black bear and swarm of ravens are authored, and their printed
  passives already match 10 + Perception, so they do not carry `passive_perception_reason`. Spider is not authored.

## 26. Save-effect fail-by margin, success immunity, must see (monster@5, Tier-A)

- `also_on_fail_by: {margin, condition}` (save_effect, monster@5): failing the save by `margin` (1..30) or more ALSO applies
  `condition` on the same effect entry, so it has the primary's duration and ending the entry (expiry or a successful repeat
  save) ends both. It differs from gaze `escalate_margin`, which replaces. It needs a tracked primary condition in apply[]
  (not prone untracked, not until_cured) that differs from it; no escalates / control / area. When the target is immune to
  the primary condition, the margin still applies `condition` alone (Lich ruling).
- `immune_on_success: {hours, scope}`: a success makes the target immune to this action for `hours` (1..8760):
  `same_action` = every creature using this archetype's action (SRD "all mummies"; keyed by the action's spell_id, so a
  different archetype's glare is a different action), `same_source` = that creature only. State: `EncounterState::action_immunities`,
  hashed under 0xE1 only when non-empty (separate from the ghast aura 0xDE). An immune target makes no roll.
- `target_must_see_source: true`: a target that cannot see the user (blinded, or the sight hook) makes no roll and gains no
  immunity; FeatureTriggered (actor user, target, a = spell_id, c = 3).
- An area save may carry `immune_on_success` and `target_must_see_source` (B17, §49). `also_on_fail_by` still takes no
  area (`also_on_fail_by takes no area`).
- Exemptions (undead, elves) are authored only where the SRD text says so; Dreadful Glare has none. Horrifying Visage's
  non-undead gate is `exclude_creature_types` (§49), not this section's margin condition.
- Mummy Multiattack (glare + fist) is deferred: the glare is its own action (SRD_COMBAT_COVERAGE).

## 27. Grapple instead of damage (monster@5 grapple rider `instead_of_damage`, Tier-A)

SRD 5.1 vampire spawn Claws: "Instead of dealing damage, the vampire can grapple the target (escape DC 13)." Author it as the
attack's `on_hit` grapple rider with `"instead_of_damage": true` (a bool; the loader and validator refuse it together with
`restrains`, and the validator warns when the attack has other on_hit riders). It is a per-attack choice:
`ActionRequest::grapple_instead` (log_hash 0xE2). With the choice, a hit (a crit too) grapples and deals no damage: no damage
riders, no concentration save; non-damage on-hit riders still fire; AttackResolved c bit 8 marks it. Without it the attack
deals damage and does not grapple. The request is refused on an attack without such a rider. The driver AI picks the grapple
only when a Bite (grappled_by_self gated attack) is still left in the multiattack and in reach, and the target is not already
grappled by the attacker, incapacitated or restrained, and the claw's average damage would not drop it.

## 28. Text-only spell effect `descriptive` (spell@1)

`{"kind":"descriptive"}` is a spell@1 effect. The object has no other keys, and it is the spell's only effect. An empty `effects` array is still an error (schema `minItems: 1`; the loader says `effects missing`).

The spell loads and stays on a creature's spell list. `legal_actions` never offers it. `cast_spell` refuses it (`descriptive spells cannot be cast`), including an innate cast. The innate AI skips it. Effect resolution does nothing: no roll, no state, no event. There is no `SIM_EVENTS` tag and goldens are unchanged.

`schemas/spell/v1.schema.json` `$defs/effect` adds `descriptive` to the kind enum and a `oneOf` arm that allows only `kind`. `tools/validate/checks_v4.py` `check_spell_descriptive` and `tools/validate/validate_packs.py` `check_spell` use the loader's wording and order (`engine/rules/content/src/spell_loader.cpp`):

| case | error |
|---|---|
| any key besides `kind` on the first effect | `descriptive effect: unknown key '<key>'` (the schema also rejects it: additional properties are not allowed) |
| mixed with another effect, either order | `descriptive effect must be the spell's only effect` |
| `effects` empty or absent | schema error (`[] should be non-empty`, or `'effects' is a required property`). The loader's string for an empty list is `effects missing` |

**No version bump.** `docs/CONTENT_COMPAT.md` §1 bumps a schema when a field that used to be descriptive becomes mechanical, or an existing field changes meaning. `descriptive` is a new effect-kind value. The previous `spell@1` kind enum did not include it, and the arm is closed, so no existing file can carry it. No tag change, no migration, no `api_level` gate. The decision is recorded in `docs/proposals/VERSION_BUMP_BATCH.md`.

## 29. Monster area action (`area_effect`, monster@5)

A monster area ability is an action of kind `area_effect`. The loader (`compile_area_action`) builds one synthetic `SpellDef` (`is_spell` false, kind `Save`, fixed `save.dc`) and a `SaveAction` row, the same path a `save_effect` with an `area` already uses. Targets come from `Combat::area_targets`. No new recharge roll and no `SIM_EVENTS` tag.

- **Shapes.** `area.shape` is `cone`, `line`, `cube`, `sphere`, or `cylinder`. `size_ft` is the cone or line length, the cube side, or the sphere or cylinder radius, a multiple of 5. A line needs `width_ft`. A cylinder needs `height_ft`; that height is stored on the spell and still ignored by membership (the cylinder-height gap). Other shapes must not carry the other shape's extra field.
- **Origin.** `self` (the default) starts at the caster. `range_ft` is forbidden then. `point` needs `range_ft` and centres a cube or a sphere on the aim tile.
- **Save and damage.** `save` `{ability, dc}` is required. `damage[]` needs `on_success` `half` (`OnSave::Half`, integer division) or `none` (`OnSave::None`). A breath that deals no damage uses `apply[]` (a condition), `forced_move` (a push), `slow`, or `weaken`, and no `on_success`.
- **Uses.** `usage` is the existing object: `recharge` with `min` 2..6 (`ActionUse`, the turn-start d6), or `per_day` / `per_rest` (`FeatureUses`). One action is one use. Two shapes that share a recharge are two actions (`save_effect` or `area_effect`). `shares_recharge_with` is the key that spends one row for both.
- **Not this kind.** `save_effect` is unchanged, including breaths already authored that way. Whirlwind is its own action (§40), not an area template. Whelm and ghast Stench stay on the zones work. Cover on area saves, the square sphere, and cylinder height are not changed here.
- **Shared recharge.** On monster@7, `shares_recharge_with` names another action on the same monster (the damage breath). Both actions keep `usage` recharge with the same `min`. The follower does not register its own ActionUse row: using either action reads and expends the leader's row, and the turn-start d6 (`RechargeRolled`) stays keyed to the leader id. The named action must exist, carry that same recharge, and must not itself set `shares_recharge_with`. Several followers may share one leader. Each action keeps its own id. The built-in AI does not choose a follower; a scripted or player request still can. Absent, the action keeps its own row. No schema version bump.

Silver Paralyzing Breath and brass Sleep Breath are cone `save_effect` actions with `shares_recharge_with` naming the damage breath (`cold_breath`, `fire_breath`). The action id stays `paralyzing_breath` or `sleep_breath`. The SpellDef id is `spell_id_of(arch_id + "#" + action_id)`. Cones are 15 / 30 / 60 / 90 ft for wyrmling / young / adult / ancient. The save is Constitution, at the printed DC. Paralyzing applies `paralyzed` for 10 rounds with `repeat_save` `end_of_turn`. Sleep applies `unconscious` for the printed duration (1 minute is 10 rounds, 5 minutes is 50, 10 minutes is 100) and sets `ends_on_damage`, which sets `kEndsOnDamage` on the SpellDef. `ends_on_damage` is a monster@7 `save_effect` key. The loader rejects it on monster@4, monster@5, and monster@6 (`ends_on_damage needs a monster@7 file`), the same gate as `shares_recharge_with`. It must be true, and the save needs a tracked primary condition.

Bronze Repulsion Breath is a cone `save_effect` with `shares_recharge_with` naming `lightning_breath`. The action id stays `repulsion_breath`. The cone is 30 feet at every age. The save is Strength, at the printed DC. `forced_move` is `{feet}`: 30 / 40 / 60 / 60 for wyrmling / young / adult / ancient. `forced_move` is a monster@7 `save_effect` key. The loader rejects it on monster@4, monster@5, and monster@6 (`forced_move needs a monster@7 file`), the same gate as `ends_on_damage`. A failed save pushes that far away. A success does nothing. The push is `SpellEffectKind::ForcedMove` (mode push, `affected_only`, not `up_to`), the existing forced-movement convention (`docs/proposals/FORCED_MOVEMENT.md`): eight directions, stopping at walls and at creatures. Feet are 5..60, a multiple of 5, the on-hit `forced_move` rider cap (`content.cpp`). The printed distances are inside that cap.

Copper Slowing Breath is a cone `save_effect` with `shares_recharge_with` naming `acid_breath`. The action id stays `slowing_breath`. Cones are 15 / 30 / 60 / 90 ft for wyrmling / young / adult / ancient. The save is Constitution, at the printed DC. `slow` is `true`, a monster@7 `save_effect` key. The loader rejects it on monster@4, monster@5, and monster@6 (`slow needs a monster@7 file`), the same gate as `forced_move`. It must be true, and it takes no `damage`, `apply`, `forced_move`, or `control`. A failed save applies the existing Slow marker (`ModStat::Slow`: no reactions, an action or a bonus action, one attack) and a Speed row of 1/2, both for 10 rounds (1 minute). A success applies nothing. The marker's repeat save is the action's Constitution save at the end of each of the target's turns; a success ends every modifier of this source. The printed breath does not include the Slow spell's −2 AC, −2 Dexterity saves, or the d20 that delays a spell the creature is casting. That d20 runs only when the Slow marker's source `SpellDef` is a spell (or the source is not in the book, which is how the Slow spell's own tests apply the marker). A Slowing Breath source is not a spell, so the breath does not roll it. The Slow spell's replay bytes stay the pre-change hash.

Gold Weakening Breath is a cone `save_effect` with `shares_recharge_with` naming `fire_breath`. The action id stays `weakening_breath`. Cones are 15 / 30 / 60 / 90 ft. The save is Strength, at the printed DC. `weaken` is `true`, gated like `slow` (`weaken needs a monster@7 file`). A failed save applies three existing modifier rows for 10 rounds: an AttackRoll disadvantage with `scope_ability` 1 (Strength; a Dexterity attack is not covered), an AbilityCheck disadvantage with `has_ability` Strength, and a Save disadvantage with `has_ability` Strength. `scope_ability` filters attack rolls only, so checks and saves use `has_ability`. No new modifier stat. The AttackRoll row repeats the action's Strength save at the end of each of the target's turns; a success ends every modifier of this source. While the rows last, that repeat save is itself a Strength save, so the disadvantage applies to it. A success on the breath applies nothing.

A modifier repeat save whose source `SpellDef` is not a spell uses that def's `magical` flag. These breaths are not magical, so Magic Resistance does not apply to the repeat. A spell source, including Slow, keeps the historical magical repeat, and a missing book entry does too, so those bytes do not move.

The AI does not choose a shared-recharge follower.

Breaths are not magical. A shared-recharge follower sets `SpellDef::repeat_save_follows_magical`, and the effect path copies `def.magical` onto `repeat_save_magical`. Other spells and actions leave the flag false, so their repeat saves stay the historical magical default.

**Sleep limit.** The engine applies only the Unconscious condition, as the Sleep spell does. It does not apply prone or drop held items. Under SRD 5.1 those belong to the Unconscious condition ("The creature drops whatever it's holding and falls prone."), and this is an existing engine-wide limit shared with the Sleep spell. Do not mark a Sleep Breath row fully exact because of it.

**Wake.** Ending the effect with an action uses only the existing Wake action (`encounter.cpp:6262`). The 5 ft check is at `encounter.cpp:6266`. That 5 ft requirement is the existing engine Wake convention, the same one the Sleep spell already uses.

monster@4 and character files cannot carry `area_effect`. No schema version bump: the kind is a new monster@5 enum value. The first shipped file to use it is `content/packs/srd51.core/monsters/storm_giant.json` (Lightning Strike).

## 30. Keen Senses (monster@5 trait `keen_senses`)

SRD 5.1 wolf: "The wolf has advantage on Wisdom (Perception) checks that rely on hearing or smell." The same sentence, with a different sense list, is Keen Sight, Keen Smell, Keen Hearing, Keen Hearing and Sight, Keen Sight and Smell, and the pseudodragon's Keen Senses (sight, hearing, or smell). The list is the mechanic. The trait name is not.

This is not the elf racial trait of the same name (§12: proficiency in Perception). Death dog Two-Headed is advantage on every Wisdom (Perception) check, not on a named sense; that blanket advantage stays deferred (the save half is already `save_advantage`).

Author it on a monster@5 trait:

```json
"effect": { "kind": "keen_senses", "senses": ["hearing", "smell"] }
```

`senses` is a non-empty set of `sight`, `hearing`, and `smell` (unique). Several traits on one creature union the bits. A second trait that adds no new sense does nothing (validator warning). The loader refuses the kind on a character and on a file below monster@5. Wolf is stamped (`hearing`, `smell`). Batch 1 also stamps badger, black bear, brown bear, cat, and giant badger (`smell`); blink dog and dire wolf (`hearing`, `smell`); blood hawk, eagle, and giant eagle (`sight`); giant bat (`hearing`); and giant owl (`hearing`, `sight`). Batch 2 also stamps giant rat and lion (`smell`); killer whale (`hearing`); griffon and hippogriff (`sight`); giant vulture and owlbear (`sight`, `smell`); giant weasel, grimlock, hell hound, jackal, and mastiff (`hearing`, `smell`); and owl (`hearing`, `sight`). Batch 3 also stamps panther, polar bear, rat, saber-toothed tiger, swarm of rats, and tiger (`smell`); swarm of bats (`hearing`); scout (`hearing`, `sight`); vulture (`sight`, `smell`); winter wolf and worg (`hearing`, `smell`); and pseudodragon (`sight`, `hearing`, `smell`). SM1 also stamps bat (`hearing`), weasel (`hearing`, `smell`), and the diseased giant rat (`smell`). Stat blocks that still carry the sentence as description only do not gain the bonus until an author adds the effect. Wererat, werewolf, weretiger, and werebear stay on HOLD. Winter wolf is stamped (`hearing`, `smell`); its printed passive, like the wolf's, is 10 + Perception and stays that.

The loader stores `Combatant::keen_senses` (bits `kKeenSight` 1, `kKeenHearing` 2, `kKeenSmell` 4). Static content, not hashed. No `SIM_EVENTS` tag. `perception_senses` on an ability check is not folded into `log_hash` (same as `skill`, `dc`, and `check_mode`). Replay stores the request. A fight that never sets the mask hashes as before. When the mask changes who is hidden, that is the existing 0xC5 fold.

`rules5e::passive_perception` is unchanged: 10 + Perception, or the §25 printed override, shifted by a Wisdom reduction. Keen Senses never adds 5 to that number. SRD passive checks add 5 only for a check that has advantage, and only on the paths below. Two listed senses on one check are still one advantage (+5), never +10.

**Named sense.** Advantage applies only when the Wisdom (Perception) check relies on a sense the creature has. A smell-only check does not gain Keen Hearing. A sight-only check does not gain Keen Smell.

**Sight, and the vision hook.** Dim light, other light obscurement, and Sunlight Sensitivity still impose the existing −5 (`passive_sight_penalty`); those two sources do not stack. Keen Sight's advantage applies only when the viewer perceives the subject with sight (`Sight::sense == Sight`). On that same sight check, advantage and the −5 cancel (passive +0, a normal roll). While the subject is unseen, Keen Sight does not raise the opposing passive: the viewer is not seeing them. The engine still does not auto-fail a sight check for the blinded condition, or a hearing check for the deafened condition. Deafened only removes the hearing path (no Keen Hearing, and Hide will not treat the subject as heard).

**Hide / unseen.** The creature is still hidden only from a hostile that cannot see it. The Stealth total is compared with the better of:

- the sight passive: `passive_perception` plus the existing sight penalty (0 or −5). Keen Sight does not add +5 on this unseen path;
- the keen non-sight passive: `passive_perception` + 5, when a listed non-sight sense can be used.

Hearing can be used when the subject is audible and the viewer is not Deafened. On this path the viewer cannot see the subject, so `Sight::perceives` is that fact. Smell can be used on this opposing check whenever the creature has Keen Smell. SRD Keen Smell states no range, and the vision model has no smell fact, so range, wind, and cover for smell are deferred rather than invented. The two passives are never summed. A creature with no keen senses is unchanged (the sight passive only, including the −5).

**Surprise.** `surprised_by_stealth` has no per-pair light or audible fact. Keen Hearing (unless Deafened) and Keen Smell add +5 to the passive it compares, still not stacked, and still not written into the printed passive. Keen Sight does not: there is no light fact, and dim light might have cancelled it. Audible gating is the Hide hook only.

**Active Perception.** `ActionKind::AbilityCheck` with `skill` Perception and `perception_senses` naming the senses that check relies on (the same bits). Zero means the check names no sense, and Keen Senses does not apply; the caller may still pass `check_mode`. With a target, light, sunlight, and whether sight works come from `sight(actor, target)` (no sight hook: everyone sees everyone, as today). With no target there is no light penalty (the one exception is Sunlight Sensitivity, §73: the creature's own tile still says whether it is in sunlight), and a named sight check is treated as sight working. The field is refused on any other action or skill, and if any other bit is set. Active Search as its own action stays unmodelled; this is the roll.

**Forms.** Wild Shape and Polymorph copy the beast's `keen_senses` through `FormStats` and restore the creature's own on revert. A druid in wolf form uses the wolf's hearing and smell. The druid's Wisdom is still the one Wild Shape keeps.

**Not this.** Magic Resistance, elf Perception proficiency, death dog's blanket Perception advantage, revealing a hidden creature by noise, and a smell range.

## 31. Regeneration (monster@5 trait `regen`)

SRD 5.1 troll: "The troll regains 10 hit points at the start of its turn. If the troll takes acid or fire damage, this trait doesn't function at the start of the troll's next turn. The troll dies only if it starts its turn with 0 hit points and doesn't regenerate."

That sentence is the mechanic. The trait name is not. Author it on a monster@5 trait:

```json
"effect": { "kind": "regen", "amount": 10, "suppressed_by": ["acid", "fire"] }
```

`amount` is an integer 1..32767, the hit points regained, capped at the creature's hit point maximum. `suppressed_by` is a non-empty unique list of damage types (the common@1 enum). The loader stores one `Combatant::regeneration`: `amount`, and `suppressed_by` as a bitmask over `DamageType` in that enum's order. A second trait with the same amount and the same set adds nothing (validator warning). A second trait that differs is a load error (`a creature has one regeneration`). The loader refuses the kind on a character and on a file below monster@5.

At the start of the creature's turn, a listed damage type taken since its previous turn started suppresses the heal. Any other damage does not. A resistance or immunity that reduces the hit points dealt to 0 leaves that type out of `DamageApplied::types_dealt`, so it does not suppress. Otherwise the creature regains `amount`. Dropping to 0 hit points does not kill it. It stays in the fight until a later turn of its own starts. Suppressed at that start, it dies. Clear at that start, it regenerates and stands. Massive damage still kills at once. A creature with no `regen` effect dies at 0 hit points as usual. The rules tests are `engine/rules/tests/regeneration_tests.cpp`. The content path is `engine/core/sim/tests/regeneration_content_tests.cpp` (`features.cpp` `apply_regen`, dispatched from `content.cpp`).

`amount` and `suppressed_by` are static content, copied onto the combatant at spawn. They are not hashed. `regen_suppressed` and `regen_down` are the existing rules flags for "took a suppressing type since its last turn started" and "at 0 hit points, waiting for its turn." This kind does not fold them and does not claim a `SIM_EVENTS` tag. The next free hash tag stays **0xE3**. A fight whose creatures have no regeneration hashes as before. A completed heal or a death is already in hit points and `dead`. Replay of a loaded regenerator reproduces the heal from a logged hit. The 0 HP death is the same rules path; the sim test sets hit points for that case the way the rules tests do, because a content file sets only the starting hit points, so it cannot start a creature at 0.

**Not this kind.** Oni and the shield guardian regain hit points only while they already have at least 1, with no damage-type list and with an ordinary death at 0. Loading `regen` on them would keep them up at 0. The shield guardian sentence is §55 (`regain`), not this trait. Radiant damage does suppress vampire spawn. The spawn still stays off `regen`: it heals only while it has at least 1 hit point, sunlight and running water also stop it, and it dies at 0. Rejuvenation (lich, ghost) is a different trait. Wild Shape and Polymorph do not copy `regeneration`: `FormStats` does not carry it, and `build_form` does not write it. The stat block is `content/packs/srd51.core/monsters/troll.json` (`srd51.monster.troll`): this effect, amount 10, `suppressed_by` acid and fire, and Keen Smell as `keen_senses` with `smell` (§30). The deferred troll row is unparked. Oni, the shield guardian, and vampire spawn still do not carry `regen`. Nothing authors `regen` and §55 `regain` on the same creature. The loader does not refuse that pair. Both would apply on the same turn start. Authors should not combine them.

## 32. Presentation visual and clip registry (character@6 / monster@6, Engine Core M0)

`visual` is optional on `character@6` and `monster@6`. Migration 5 -> 6 is identity: older files do not gain a `visual` key. The loader still resolves a presentation for every stat block it accepts.

| Authored | Resolved |
|---|---|
| `visual` absent, `type` `humanoid` | `kind` paperdoll, `kit` `paperdoll`, empty `standin_bin` |
| `visual` absent, any other type, size tiny / small / medium / large / huge / gargantuan | `kind` standin, `standin_bin` from size, `kit` `standin.<standin_bin>` |
| `visual.kind` / `visual.standin_bin` | override the default. `standin_bin` is `tiny`, `small`, `medium`, `large`, `huge`, or `gargantuan` |
| `visual.kit` | kit id. Wins over `presentation.sprite` |
| `presentation.sprite` | kit id when `visual.kit` is absent |
| `visual.art_root` | pack-relative directory under `art/`. When `ContentLibrary::add` is given the pack directory, the directory must exist. `..` is refused |
| `visual.size_short` | stored on `CreatureVisual`. `kSizeShortRuntime` is false, so M0 does not swap `_short` plates and does not scale |

`CreatureVisual` sits on `Archetype`. `ActorView` copies `visual_kind` (`"paperdoll"` / `"standin"` / `"unbinned"`), `kit`, `standin_bin`, `art_root`, and `size_short`. `ActorView::clip` is the clip-clock request (Render & Platform). There is no `hard_land` field; that name is only a registry alias. None of these fields are written back into sim, and none are folded into `Combat::hash` or `log_hash`. No new `SIM_EVENTS` tag. A humanoid with no visual block, including the sample goblin, resolves to paperdoll, not `standin.<size>`.

The clip registry is `content/packs/srd51.core/art/clips.json` (not a manifest content document; `validate_packs` skips `art/`). `ContentLibrary::load` reads `<pack>/art/clips.json` when the file is present. Every alias target must be a clip id in that kit. `ClipRegistry::resolve` maps `-` to `_` and is the only alias path. The paperdoll kit resolves `hard_land` / `hard-land` to `prone_idle`, `dodge` to `guard`, `knockback` to `react`, and swim / fly idle and move to `idle` / `walk`. The stand-in kits (`standin.tiny` through `standin.gargantuan`) resolve `climb` and `crawl` to `walk`, `hide` to `idle`, `melee` / `melee_near` / `melee_far` to `attack`, `hard_land` / `hard-land` to `fall_impact` (not `prone_idle`), and an unknown name to `idle`. `standin.gargantuan` copies `standin.huge`'s nine clips and aliases. Frames are `srd/{slug}/gargantuan/{facing}/mon_{slug}_gargantuan_{facing}_{clip}_{ff}.png` when that directory exists, otherwise the shared bin kit.

Facing stays the four iso values `SouthEast`, `SouthWest`, `NorthEast`, `NorthWest`. Art still authors eight. A committed `TileMoved` or a later aim / attack sets `ActorView::facing` from the tile step (`+x` SouthEast, `+y` SouthWest). That state lives on the presentation feed, not on the combatant. `SouthWest` and `NorthWest` are the west mirror. Gargantuan is drawn 1:1 on a 96×128 canvas, feet pivot (48, 127). `size_short` runtime and an 8-value facing enum are not M0.

## 33. Save grappled by the user, and grapple `max_size` (monster@5)

Chuul Tentacles and Otyugh Tentacle Slam name creatures the monster has grappled. A monster@5 `save_effect` may set `target_requires_any: ["grappled_by_self"]` and nothing else from that enum. Each creature the cast names must be grappled by the user (`condition_source` of Grappled is the user). Any other target refuses the cast before the action is spent (`target must be grappled by the user`). `legal_actions` does not list those targets. The built-in AI skips the save when its current target fails the gate, and uses it when that target passes.

`targets` on that save is an integer 1..8 (default 1): how many creatures one cast may name. Tentacle Slam sets it high enough to name each creature the tentacles are holding. The engine does not add a grappled creature the caller left out, and one creature outside the gate refuses the whole cast. Other `target_requires_any` values stay weapon-attack-only. An area save cannot carry the key (`target_requires_any takes no area`). Below monster@5 the loader says `target_requires_any on a save_effect needs a monster@5 file`. The bit is `SpellDef::target_requires_any` (`kTargetGateGrappledBySelf`). Static content, not hashed. No new `SIM_EVENTS` tag.

Grapple `max_size` is §5. Chuul's pincer is Large or smaller; an otyugh's tentacle is Medium or smaller.

**Not this key.** A negative gate ("one target not grappled by the user", giant crocodile tail, ankheg Acid Spray) is not `grappled_by_self`. `attack_effect` still has no such gate. Swallow's `grappled_by_self` gate and `target_max_size` are on the weapon-attack row (§62), which is how giant toad and giant frog Swallow are authored. Otyugh Tentacle Slam is that standalone save on `srd51.monster.otyugh` (`targets` 2, `range_ft` 10, half damage, stunned until the end of the otyugh's next turn). It is not a free rider.

**Multiattack free rider (B3b, chuul Tentacles).** A monster@5 multiattack option may set `free_rider` to the id of a `rider_only: true` save_effect on the same creature. The option is still two (or more) attack indices. When those attacks finish, `TurnBudget::free_rider` is that save's spell id until it is used or another action is spent. The cast does not spend an action. The save's `grappled_by_self` gate is checked at that moment, so a pincer in this same Multiattack that just established the grapple counts, and so does a grapple already held. One use; one named target (`targets` stays 1 for chuul). It is not listed in `legal_actions` and the built-in AI does not cast it as its own action. Outside that window the cast is refused (`only a multiattack rider`) and the action is not spent. A refused target does not consume the use. `count_dice` cannot be combined with `free_rider`. A `rider_only` save that no option names, or a `free_rider` that does not name one, is a load error. Below monster@5 the loader says `multiattack free_rider needs a monster@5 file` or `rider_only needs a monster@5 file`. Not hashed: the cast is an ordinary `CastSpell` in the log, and replay re-arms the window. No new `SIM_EVENTS` tag.

**Paralyzed while poisoned.** The first `apply[]` entry of that save may set `while` to a different condition (`poisoned`, `while: paralyzed`). The primary condition's effect holds both. A successful repeat save, or the timer (1 minute is 10 rounds), ends both. Immunity to the primary condition applies neither (unlike `also_on_fail_by`). `while` needs a tracked primary condition, takes no area, and takes no `also_on_fail_by` or `control`. On a later `apply[]` entry the loader says `while goes on the first apply[] entry`.

Chuul is authored (`srd51.monster.chuul`): pincer `max_size: large` and `max_grapples: 2`, Multiattack `pincer` ×2 with `free_rider: tentacles`. Amphibious and Sense Magic stay descriptive.

**Legendary `use.attack` (C-D D7).** A legendary `use.attack` runs the own-turn target refusals, after the bad-or-dead check and before anything is spent: `plane_affect_refusal`, total cover (`target has total cover`), `charmed_by`, a hidden target with no guessed tile, `possession_attack_refusal`, `possession_target_refusal`, `target_gate_refusal` (including `grappled_by_self`), and `attack_locked`. `legal_actions` omits those rows. A creature warded by Sanctuary stays listed: the ward is a save, not a refusal. The attacker then makes that Wisdom save (`SavingThrowRolled`, c bit 2) against the caster's DC, before `do_attack`. Success attacks the warded creature. Failure with no `ward_alternate` loses the attack; `la_cur` still drops by the option's cost and `LegendaryActionUsed` is emitted. Failure with a legal `ward_alternate` attacks that creature. `ward_alternate` on an unwarded target, or naming a creature that is not in `ward_alternate_targets`, is refused and nothing is spent. The attack branch of `ward_alternate_targets` applies the same plane, possession, target-gate (including `target_max_size`), and `attack_locked` filters, so an own-turn Attack redirected by Sanctuary uses them too. Reach stays the sim check (`combat.cpp`, the same test as an own-turn melee attack). `grapple_instead` and the loadout and hands checks are not copied. `ward_alternate` already folds as 0xCD. No new hash tag and no new event. Next free stays **0xEC** (historical; 0xEC is now creature lights §84, 0xEE is Gust of Wind §87).

Otyugh is authored (`srd51.monster.otyugh`): tentacle `max_size: medium`, `max_grapples: 2`, and `restrains` (escape DC 13). Tentacle Slam is its own action. `range_ft` 10 is the tentacle reach; the slam text names no separate distance, and the cast does not add a grappled creature the caller left out. Limited Telepathy stays descriptive.

## 34. Area-save petrify escalation (`escalates` on `save_effect`, monster@5)

SRD 5.1 Gorgon Petrifying Breath is the basilisk sentence on a cone, not a gaze. A failed save restrains. The restrained target repeats the save at the end of its next turn. Success ends the effect. Failure replaces restrained with petrified. That is `SpellDef::escalates` / `escalate_to` / `escalate_margin`, which the save resolver already applies. The keys now compile on a monster@5 `save_effect`, including one with an `area`. Gaze (§11) is unchanged.

```json
"kind": "save_effect", "save": { "ability": "con", "dc": 13 }, "origin": "self",
"area": { "shape": "cone", "size_ft": 30 },
"apply": [ { "condition": "restrained", "repeat_save": "end_of_turn" } ],
"escalates": true, "escalate_to": "petrified", "escalate_margin": 0,
"usage": { "kind": "recharge", "min": 5 }
}
```

| key | rule | loader error (`<id>: save_effect '<aid>': ...`) |
|---|---|---|
| `escalates` | boolean, required true to turn the path on | `escalates must be a boolean`; `escalate_to / escalate_margin need escalates` |
| `escalate_to` | common@1 condition; omitted means `petrified` | `bad escalate_to`; `escalate_to must differ from the primary condition` |
| `escalate_margin` | integer 0..30; omitted means 0 | `bad escalate_margin`. Above 0, failing the first save by that much applies `escalate_to` at once (medusa). Gorgon is 0 |

The primary `apply[]` entry must be a tracked condition with a repeat save (`end_of_turn`, `start_of_turn`, `on_damage`, or `until_save`). Further `apply[]` entries, `while`, `control`, and `also_on_fail_by` are refused. A `save_condition` rider is refused (`escalates is a save_effect action, not a rider`). Below monster@5: `escalates / escalate_to / escalate_margin need a monster@5 file`. `area_effect` does not gain the keys; breaths that already use `save_effect` with an `area` do.

No new hash and no new `SIM_EVENTS` tag. `ActiveSpellEffect::escalates` is already folded under 0xAA while the repeat is pending, and cleared when the effect petrifies or ends.

`srd51.monster.gorgon` authors the breath (cone 30 ft, Con DC 13, recharge 5–6, margin 0). "Until freed by the greater restoration spell" stays description only, as basilisk. Trampling Charge is the gore's `on_hit` (`moved_at_least_ft` 20 + `charged_straight` 20, Str DC 16, prone untimed, and a `bonus_attack` hooves with `if_target_prone`; elk / boar, so it does not also fire on hooves). Hooves as an action stays ungated. The greater-restoration sentence is the remaining partial (CONTENT_CONVENTIONS §75).

## 35. Damageless restraining grapple, and pull (monster@5, B5)

SRD 5.1 roper Tendril: "Hit: The target is grappled (escape DC 15). Until the grapple ends, the target is restrained". The hit never deals damage. That is not §27. §27 is a choice (`instead_of_damage`, `ActionRequest::grapple_instead`, log_hash 0xE2), and the loader still refuses that choice together with `restrains`.

Author the tendril as a weapon attack with no `damage` array and an `on_hit` grapple rider `"no_damage": true` (a bool). A hit grapples and deals no damage: no damage roll, no concentration save from this attack. It is not a request bit. `no_damage` may combine with `restrains`, `exclusive`, `max_grapples`, and `max_size`. It cannot combine with `instead_of_damage`. Listing `damage` or `half_hp_damage` on that attack is a load error (`grapple no_damage can't list damage`). Below monster@5 the loader says `grapple no_damage needs a monster@5 file`. A bad bool is `bad grapple no_damage`.

`no_damage` is an extended rider, so the grapple records `via_attack`. The lasting state folds under the existing 0xDB when `via_attack` is set. There is no new flag bit and no new `SIM_EVENTS` tag. The grapple ends when the two creatures are farther apart than that attack's reach (a plain Grapple action, `via_attack` 0xFF, stays 5 feet). A 50-foot tendril still holds a creature a 25-foot pull left at 25 feet.

**Pull.** SRD Reel: "The roper pulls each creature grappled by it up to 25 feet straight toward it." A monster@5 action:

```json
{ "id": "reel", "name": "Reel", "kind": "pull", "feet": 25, "targets": 6,
  "target_requires_any": ["grappled_by_self"] }
```

`feet` is 5..60, a multiple of 5. `targets` is 1..8 (default 1): how many creatures one use may name. `target_requires_any` is `["grappled_by_self"]` and nothing else. Each named creature must be grappled by the user. One that is not refuses the use before the action is spent (`target must be grappled by the user`). The engine does not add a grappled creature the caller left out. There is no save and no damage. The pull is toward the user (`ForcedMoveSpec` mode 2) and `up_to`. Omitting `ActionRequest::forced_feet` pulls the full distance. A multiple of 5 up to `feet` pulls that far and folds under the existing 0xB4. There is no second range and no sight check: being grappled is the constraint. Below monster@5 the loader says `pull needs a monster@5 file`.

This is not a `free_rider`. A free rider runs after every attack in the option, and only for a `rider_only` save. Reel inside the roper's Multiattack sits between the tendril attacks and the bite. That order is not this action. The pull stays its own action.

monster@5's action schema (and the same arm on monster@6) requires `damage` on a weapon attack unless `on_hit` contains a grapple with `no_damage` true. That attack must omit `damage`. Listing it is a schema error and the loader's `grapple no_damage can't list damage`.

`srd51.monster.roper` authors the tendril (`no_damage`, `restrains`, escape DC 15, `max_grapples` 6, reach 50, no damage array) and Reel (`pull`, `feet` 25, `targets` 6). Multiattack is tendril ×4 then bite. Reel is not between them. Grasping Tendrils as attackable objects, and disadvantage on Strength checks and Strength saving throws, stay description only. The built-in AI does not use Reel (`SaveAction::range_ft` is 0, so the save-action loop skips it). False Appearance and Spider Climb stay descriptive. Counts are 204 authored and 6 deferred.

Not hashed beyond 0xB4 and 0xDB. No new tag. B5 left **0xE3** free; B6 claims it (§36). Next free is **0xE4**.

## 36. Bite disease, 24-hour hit point maximum (monster@5 `save_condition` `disease`)

SRD 5.1 otyugh Bite (the death dog prints the same repeat-save schedule at DC 12, but no cure-on-success clause; see the death dog note below): "it must succeed on a DC 15 Constitution saving throw against disease or become poisoned until the disease is cured. Every 24 hours that elapse, the target must repeat the saving throw, reducing its hit point maximum by 5 (1d10) on a failure. The disease is cured on a success. The target dies if the disease reduces its hit point maximum to 0. This reduction to the target's hit point maximum lasts until the disease is cured." The 5 is the average. The roll is 1d10.

Author it on the bite's `on_hit` `save_condition`, not as a second save:

```json
"on_hit": [{
  "kind": "save_condition",
  "save": {"ability": "con", "dc": 15},
  "apply": [{"condition": "poisoned", "duration": {"kind": "until_cured"}}],
  "disease": {"every_hours": 24, "hp_max": "1d10"}
}]
```

`every_hours` is 24. `hp_max` is dice (`1d10` for both printed bites). The save is Constitution. `apply` is exactly one `until_cured` poisoned entry. The rider lists no `damage`. It is an `on_hit` rider, not an `on_event` and not a `save_effect`. Below monster@5 the loader says `disease needs a monster@5 file`.

A failed save applies poisoned (the existing untracked `until_cured` bit) and contracts one disease for that rider's spell id. A second failed save from the same rider does not add another row and does not reset the clock. A successful bite save does not cure a disease already contracted. Immunity to poisoned skips the condition and still contracts the schedule: the hit point maximum loss is the disease, not the condition.

The clock is the encounter round. 24 hours is 14400 rounds (`hours × 600`, the same hour as ghast Stench and Dreadful Glare). On the diseased creature's turn, once `round` has reached `next_round`, it repeats that Constitution save. Failure rolls `hp_max`, adds it to that disease's reduction, and schedules another 24 hours. Current hit points above the new maximum are lost. A maximum of 0 kills. Success removes that disease's reduction and, when no other disease and no tracked effect still applies poisoned, removes poisoned. Current hit points do not rise when the maximum does.

`effective_hp_max` subtracts Life Drain and this reduction. A long rest clears Life Drain only. This reduction stays until that disease is cured.

`Combat::hash` tag **0xE3** folds the rows, then any `disease_hp_max_reduction`, only while one of them exists. Empty state hashes as before. Next free is **0xE4**.

Not this key. Mummy rot lowers the maximum by 3d6 every 24 hours with no repeat save and no cure-on-success; `curse` is still only `no_regain_hp`. Lesser Restoration ends the poisoned condition and does not cure this disease. Lay on Hands' disease spend and Divine Health are not wired. Greater Restoration's hit point maximum option clears Life Drain only. Two `until_cured` poisons without a disease row share one condition bit; curing a disease clears that bit unless another disease row or a tracked effect still applies it. `srd51.monster.otyugh` authors the bite with this object (Con DC 15). Death dog stays on its poisoned-only rider: its SRD 5.1 bite (p.370) has no "cured on a success" clause, which this key applies, so the schedule stays description only. The SRD 5.1 diseased giant rat bite (`srd51.monster.giant_rat_diseased`, Con DC 10: no regaining hit points except by magical means, maximum down 3 (1d6) every 24 hours, 0 kills) is not this schedule: it prints no poisoned condition, no repeat save, and no cure on success, and `curse.no_regain_hp` would also block magical healing. It stays description only, with no `on_hit`.

Healing Touch (§56) is the one action that cures every stored `Disease` row on its target, by the cure rule in this section, and then ends `Condition::Poisoned` and every tracked effect that applies it. It does not grant poison resistance or save advantage. Run 2 stays outside this key and outside §56: mummy rot (it is not a `Disease` row), lycanthropy, any poison that is not the one Poisoned bit, and a general cure on Lesser Restoration, Lay on Hands, or Greater Restoration. Those three still do not cure a bite disease. Lesser Restoration still only ends one listed condition. Lay on Hands still does not spend 5 points to cure a disease or neutralize a poison. Greater Restoration's hit point maximum option still clears Life Drain only.

## 37. Both-hits Engulf (monster@5 multiattack `engulf_both_hits`)

SRD 5.1 Shambling Mound Multiattack: "The shambling mound makes two slam attacks. If both attacks hit a Medium or smaller target, the target is grappled (escape DC 14), and the shambling mound uses its Engulf on it." Engulf: "The shambling mound engulfs a Medium or smaller creature grappled by it. The engulfed target is blinded, restrained, and unable to breathe, and it must succeed on a DC 14 Constitution saving throw at the start of each of the mound's turns or take 13 (2d8 + 4) bludgeoning damage. If the mound moves, the engulfed target moves with it. The mound can have only one creature engulfed at a time."

A monster@5 multiattack option may set `engulf_both_hits`. The option lists at least two attacks. When every attack in that option hits the same creature, the engine applies a gelatinous-cube contain (kind `engulf`) to that creature. No save is rolled to avoid it. It is not a `free_rider` and not an action. One attack missing, or the attacks hitting different creatures, does not engulf. A target larger than `max_size` takes the hits' damage and is not engulfed. Ending the turn before the last attack forfeits it.

```json
"options": [{
  "id": "slams",
  "attacks": ["slam", "slam"],
  "engulf_both_hits": {
    "max_size": "medium",
    "escape_dc": 14,
    "while": "blinded",
    "damage": {"dice": "2d8+4", "type": "bludgeoning"}
  }
}]
```

| key | rule | loader error |
|---|---|---|
| `max_size` | `tiny` .. `gargantuan` | `bad engulf_both_hits max_size` |
| `escape_dc` | integer 1..30. A Strength check, the cube's escape (special 4) | `bad engulf_both_hits escape_dc` |
| `while` | `blinded` only | `engulf_both_hits while must be blinded` |
| `damage` | `{dice, type}` dealt at the start of each of the user's turns | `engulf_both_hits needs damage {dice, type}` / `bad engulf_both_hits damage` |

The condition is restrained. Blinded lasts as long as that effect (`while`, the B3b one-entry rule). Immunity to restrained applies neither. Immunity to blinded still restrains and contains. `contain_one` refuses a second engulf while this user already holds any contained creature. The first one stays. Escape (special 4, Strength vs `escape_dc`) ends restrained, blinded, and the contain. The user's death frees the creature and does not knock it prone (that is swallow).

`count_dice` and `free_rider` cannot combine with this key. Below monster@5 the loader says `multiattack engulf_both_hits needs a monster@5 file`. The synthetic spell id is `<archetype>#<option>#engulf`. It is not in `spells_known` and it is not a `save_action`.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The contain effect's turn-start damage is `damage_when` 3 under the existing 0xAC. Blinded is the effect's `while`, derived from the SpellDef. The both-hits window is `TurnBudget` and is not hashed; replay re-runs the attacks. Next free stays **0xE4**.

Product calls, not a second contain model:

* The printed "grappled (escape DC 14)" is the Strength escape check on the contain. A sourced Grappled condition is not added. Two escapes would be a second action the stat block does not print. Drag-by-grapple is not this sentence.
* Turn-start damage is automatic, the gelatinous cube's contain damage. The printed "DC 14 Constitution saving throw or take 13 (2d8 + 4)" is not rolled. The dice are the printed `2d8+4`.
* "Unable to breathe" is the existing suffocation gap (coverage row 11). Not modelled.
* "If the mound moves, the engulfed target moves with it" is the existing contain carry. `container_of` is set. Sim carries the engulfed creature with the mound (§62 T9). Swallow carry is the same section.
* Lightning Absorption is §43. It is not this key.

`srd51.monster.shambling_mound` authors this option on Multiattack (`slams`: slam ×2) and Lightning Absorption (§43). Slam is natural 2d8 Str (+7 / 2d8 + 4 bludgeoning, reach 5). The printed Constitution save is not rolled. There is no sourced Grappled condition. Unable to breathe stays the contain gap. The engulfed creature moving with the mound is §62 T9. Counts are 204 authored and 6 deferred.

## 38. Deadly Leap (monster@5 action `deadly_leap`)

SRD 5.1 Bulette Deadly Leap (5e-database `a6212be`): "If the bulette jumps at least 15 feet as part of its movement, it can then use this action to land on its feet in a space that contains one or more other creatures. Each of those creatures must succeed on a DC 16 Strength or Dexterity saving throw (target's choice) or be knocked prone and take 14 (3d6 + 4) bludgeoning damage plus 14 (3d6 + 4) slashing damage. On a successful save, the creature takes only half the damage, isn't knocked prone, and is pushed 5 feet out of the bulette's space into an unoccupied space of the creature's choice. If no unoccupied space is within range, the creature instead falls prone in the bulette's space."

It is its own action. It is not a Multiattack rider and not a `free_rider`. A monster@5 action:

```json
{
  "id": "deadly_leap",
  "name": "Deadly Leap",
  "kind": "deadly_leap",
  "jump_ft": 15,
  "save": { "ability": "str", "dc": 16 },
  "save_alt": "dex",
  "damage": [
    { "dice": "3d6+4", "type": "bludgeoning" },
    { "dice": "3d6+4", "type": "slashing" }
  ],
  "push_ft": 5
}
```

| key | rule | loader error |
|---|---|---|
| `jump_ft` | 5..60, a multiple of 5. The turn's `jumped_ft` must already be at least this | `deadly_leap: jump_ft must be 5..60, a multiple of 5` |
| `save` | `{ability, dc}`. `dc` is 1..30. This ability is used on a tie | `deadly_leap: missing save` / `deadly_leap: bad save` |
| `save_alt` | the other ability. Must differ from `save.ability` | `deadly_leap: save_alt must be a different ability` |
| `damage` | exactly two `{dice, type}` packets. One save covers both | `deadly_leap: damage needs two components` / `deadly_leap: bad damage` |
| `push_ft` | 5..30, a multiple of 5. The success push | `deadly_leap: push_ft must be 5..30, a multiple of 5` |

`on_success`, `apply`, and `usage` are not keys. Half damage, prone, and at-will are the sentence. Below monster@5 the loader says `deadly_leap needs a monster@5 file`. The synthetic spell id is `<archetype>#<action id>`. It is a `save_action` and it is in `spells_known`. The cast is `ActionKind::CastSpell` of that id. It spends the action. A cast that has not jumped far enough, or that names the user, is refused with the action unspent.

The two packets are one roll each, shared by every target (`also_damage`, the Ice Storm peer: one save, not two). Half is integer division. A creature killed by the first packet does not take the second. Resistance, immunity, and vulnerability are the existing per-type mitigation. The damage is not magical. Prone on a failure is untracked, the Shove peer. Immunity to prone skips the condition. The damage still applies.

`log_hash` tag **0xE4** folds `ActionRequest::jump_ft` on a Move, only when it is non-zero. When `jump_kind` is non-zero the same tag also appends that byte (§82). A `jump_kind` of 0 keeps the u16-only payload. `TurnBudget::jumped_ft` is not hashed. Replay re-runs the moves. Next free is **0xE5**.

Product calls:

* **Jump distance.** A completed own-turn Move may set `jump_ft`: a multiple of 5, at most `5 * move_tiles` (the distance of the step, not its terrain cost). Those feet add to `jumped_ft`. They are not a second movement spend (`move_ft` is the cost). An interrupted move does not add them, the same place `moved_ft` is added. A prone creature cannot jump. A walk with `jump_ft` 0 does not qualify, including a walk of 15 feet or more. This is not the Charge / Pounce `moved_ft` proxy. Strength, a 10-foot running start, and high jump are not checked on a `jump_ft` label (`jump_kind` 0). A checked jump is `jump_kind` (§82). The built-in pathing does not set `jump_ft`. A caller does.
* **Landing.** A Step with `jump_ft` greater than 0 may enter and end in another creature's space, including a hostile fewer than two sizes away. The occupied tile still costs as difficult terrain (the existing through-creature cost). The action does not move the token. Sim requires every named target's footprint to overlap the leaper's current footprint (`target is not in the landing space`). Rules does not see tiles: the named targets are the creatures in the space. The engine does not add a creature the caller left out. At most 8, the existing multi-target save cap. There is no size gate. Overlap is the space, so a Large leaper's footprint is the space. An ally may be named. `legal_actions` lists hostiles only, the existing save-action list, and only once `jumped_ft` meets the gate.
* **Str or Dex.** At the roll, each target uses whichever of the two abilities has the higher `save_modifier` (ability modifier, plus proficiency when proficient in that save). A tie uses `save.ability` (Strength for the printed leap). The choice is not a request field and is not hashed. Cover's bonus and Evasion apply only when Dexterity is the one rolled (the existing Dexterity save rules). Legendary Resistance can turn a failure into a success (the existing rule). A caller cannot pick the lower bonus.
* **Push.** A success queues the existing push (mode 1): straight away from the leaper's centre, coincident centres break toward +x, exactly `push_ft`, not "up to". That walk is the creature's choice of unoccupied space. There is no per-creature destination. If the hook moves 0 feet, the creature falls prone in the space unless it is immune to prone, and it still has the half damage. With no hook the push is reported as the full distance (the existing no-hook rule), so the blocked case is the sim.
* **End of turn.** The existing refusal to end a turn in another creature's space still applies to the leaper. A failed save, or a push that cannot move, leaves that creature in the space, so EndTurn is refused while a step out exists. The leap does not grant a lasting exception. A creature that already has Air Form or Water Form (§39) may keep a hostile's space. The leap's push still needs an unoccupied tile, and that form does not make its own tile unoccupied.
* **AI.** The built-in AI does not declare a jump and does not use this action.

`srd51.monster.bulette` authors this action with those packets. Standing Leap's 30-foot long jump and 15-foot high jump, with or without a running start, are the `leap` trait (§82). Burrow is the speed entry, not this key. The built-in AI does not leap. Counts are 204 authored and 6 deferred.

## 39. Air Form / Water Form (monster trait ids `air_form`, `water_form`)

SRD 5.1 Air Form, as the deferred ledger states it: the elemental can enter a hostile creature's space and stop there. It can move through a space as narrow as 1 inch wide without squeezing. SRD 5.1 Water Form is the same two sentences. Whelm is §41 and Freeze is §42. The movement sentence is the Air Form sentence.

A descriptive trait is enough. No effect object. The Flyby peer (`traits[].id`), not a new effect kind.

```json
{ "id": "air_form", "name": "Air Form", "description": "The elemental can enter a hostile creature's space and stop there. It can move through a space as narrow as 1 inch wide without squeezing." }
```

`water_form` is the same object with that id and the name Water Form. Either id sets `Combatant::enter_hostile_space`. Both on one creature are still one flag. Any other id, including the authored `fire_form`, does not.

The flag is static content. It is not hashed. No `SIM_EVENTS` tag. Next free stays **0xE5**. Replay reloads the trait with the archetype.

Product calls:

* **Who may overlap whom.** Only the mover with the flag. It may enter a hostile creature's space at any size difference, including fewer than two sizes apart, and it may stop there. It may end its turn there. The other creature does not gain the exception: a same-size hostile still cannot enter the elemental's space, and a creature two or more sizes apart may pass through and still may not stop. A swarm is unchanged (both ways, `occupied_except`).
* **Hostile only.** `hostile` is a different team, the existing test. A nonhostile space is the existing rule: the elemental may move through an ally, and it may not willingly stop there. A footprint that overlaps a hostile and a nonhostile may not stop. Two allied elementals therefore may not both stop in one hostile's space, because each would also be stopping in its ally's space. Two elementals that are hostile to each other may both stop in the same hostile's space.
* **Difficult terrain.** The occupied tile still costs as difficult terrain (the existing through-creature cost, 10 ft on open ground). The form does not waive it. An airborne or burrowed mover still ignores that cost (the existing altitude rule). A vertical span that does not overlap is not in the way.
* **Deadly Leap.** A jump step (`jump_ft` > 0) may still end in any creature's space, and EndTurn still refuses that overlap for a leaper that lacks this flag while a step out exists (§38). The form is not granted by the leap. A success push still walks to an unoccupied tile (`occupied_except`). The form does not make the elemental's tile unoccupied, and it does not let the push end inside another creature. A push that moves 0 feet still knocks the target prone in the space.
* **Pathing.** `occupied_except` still lists the other creature's tiles. The built-in pathing, readied moves, teleports, summons, and forced movement do not route through them. That is the size-space audit's existing deferral of AI movement through spaces. A caller Steps. The built-in AI does not seek the overlap.
* **Forms.** The flag is not a `FormStats` field, the Flyby peer. A transform does not add it or clear it.
* **1 inch.** Deferred. The grid has no sub-tile openings (the swarm Tiny-openings peer, and the authored ooze / shadow / Fire Form sentences that only describe the gap). Squeezing stays the existing Large+ opt-in. This flag is not squeezing and does not open a 1-inch gap.

`fire_form` on the authored fire elemental includes the enter-and-stop clause and also the 1d10 contact fire. This flag does not apply that damage, so `fire_form` is not this id. The fire row stays partial. Whirlwind is §40. Whelm is §41. Freeze is §42.

`srd51.monster.air_elemental` authors Air Form with this id. `srd51.monster.water_elemental` authors Water Form with `water_form`. The 1-inch gap is unmodelled on both and accepted as final (a permanent grid-model limit; `docs/BESTIARY_STALE_AUDIT.md` §2.3 and §2.17). Counts are 204 authored and 6 deferred, the snapshot when this footer was last updated (2026-11-06), not the live ledger.

## 40. Whirlwind (monster@5 action `whirlwind`)

SRD 5.1 Air Elemental Whirlwind, as dnd5eapi states the action: "Whirlwind (Recharge 4–6). Each creature in the elemental's space must make a DC 13 Strength saving throw. On a failure, a target takes 15 (3d8 + 2) bludgeoning damage and is flung up 20 feet away from the elemental in a random direction and knocked prone. If a thrown target strikes an object, such as a wall or floor, the target takes 3 (1d6) bludgeoning damage for every 10 feet it was thrown. If the target is thrown at another creature, that creature must succeed on a DC 13 Dexterity saving throw or take the same damage and be knocked prone. If the saving throw is successful, the target takes half the bludgeoning damage and isn't flung away or knocked prone."

The success sentence is the Strength save. The Dexterity clause stays "or take the same damage and be knocked prone."

It is its own action. It is not a Multiattack rider, not an `area_effect`, and not Whelm.

```json
{
  "id": "whirlwind",
  "name": "Whirlwind",
  "kind": "whirlwind",
  "save": { "ability": "str", "dc": 13 },
  "damage": [ { "dice": "3d8+2", "type": "bludgeoning" } ],
  "fling_ft": 20,
  "impact": { "dice": "1d6", "per_ft": 10, "type": "bludgeoning" },
  "impact_save": { "ability": "dex", "dc": 13 },
  "usage": { "kind": "recharge", "min": 4 }
}
```

| key | rule | loader error |
|---|---|---|
| `save` | `{ability, dc}`. `dc` is 1..30. The Strength save | `whirlwind: missing save` / `whirlwind: bad save` |
| `damage` | one `{dice, type}` or `{flat, type}` packet | `whirlwind: damage needs one component` / `whirlwind: bad damage` |
| `fling_ft` | 5..60, a multiple of 5. Up to this far | `whirlwind: fling_ft must be 5..60, a multiple of 5` |
| `impact` | `{dice` or `flat`, `per_ft`, `type}`. `per_ft` is 5..30, a multiple of 5 | `whirlwind: missing impact` / `whirlwind: bad impact` |
| `impact_save` | `{ability, dc}` for the creature thrown into | `whirlwind: missing impact_save` / `whirlwind: bad impact_save` |
| `usage` | `recharge` with `min` 2..6. At-will and pool are refused | `whirlwind: recharge is the sentence` |

`on_success` and `apply` are not keys. Half on the Strength success, prone, and the fling are the sentence. Below monster@5 the loader says `whirlwind needs a monster@5 file`. The synthetic spell id is `<archetype>#<action id>`. It is a `save_action` and it is in `spells_known`. The cast is `ActionKind::CastSpell` of that id. It spends the action and the recharge. A cast that names the user, or a creature that is not in the space, is refused with the action unspent.

One `3d8+2` roll is shared by every named target (the existing save). A success takes half of that roll, integer division (`OnSave::Half`). A failure takes the full roll. A creature killed by that packet is not flung (a dead creature is not moved). Resistance, immunity, and vulnerability are the existing per-type mitigation, applied after the half. The damage is not magical. Prone on a failure is untracked, the Shove peer. Immunity to prone skips the condition. The damage and the fling still apply on a failure. The Dexterity impact save is not this half.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The direction is an RNG draw, not a request field. Replay re-runs the save, the d8, and the walk. Next free stays **0xE5**.

Product calls:

* **Strength success.** "If the saving throw is successful, the target takes half the bludgeoning damage and isn't flung away or knocked prone." Half is integer division of the shared roll. `on_save` is `Half`. No fling and no prone. The Dexterity impact save is a different sentence and stays failure-only.
* **In the space.** Footprint overlap, the Deadly Leap landing test (§38). B9 `enter_hostile_space` is how a same-size hostile comes to be there. The action does not require `air_form`. The caller names the creatures. The engine does not add one the caller left out. At most 8. An ally may be named. `legal_actions` lists overlapping hostiles only. Nobody overlapping: one cast with no target. The action and the recharge are spent, and no save and no dice are rolled. A named creature that does not overlap is refused (`target is not in the elemental's space`). The user is not a target.
* **Random direction.** One d8 per creature that fails, in named-target order, from the encounter RNG, after that save and only then. Face 1 is +x and the faces go clockwise: E, SE, S, SW, W, NW, N, NE. That replaces the push's away-from-centre direction. "Away" is the fling along that ray, up to `fling_ft`. A ray that first crosses the elemental's own tiles still counts. Those tiles are not an object and not a creature. The caller cannot choose a shorter fling (`forced_feet` is not this action).
* **Object.** The next step's footprint is not walkable (a wall, or off the map). The thrown creature takes `impact` once per `per_ft` of feet it actually moved before the stop (`feet_moved / per_ft`, integer, one roll of that many dice, or a flat bonus times that count and no roll). Under `per_ft` feet: the strike happens and the dice are 0. A clear path of the full distance strikes nothing.
* **Creature.** The next step holds another creature, not the elemental. The lowest id wins if several share the step. The thrown creature does not take the object packet. That creature makes `impact_save`. A failure takes the same impact packet (the feet the first creature moved, not the `3d8+2`) and is knocked prone. A success takes no damage and is not prone. Not half. Evasion does not apply (it is not a half-on-success Dexterity effect). Cover is not added. Legendary Resistance can turn the failure into a success (the existing save). An object and a creature on the same step: the object wins, and there is no Dexterity save.
* **Floor.** A fling that walks onto a ledge uses the existing fall (1d6 bludgeoning per 10 feet fallen, prone when that damage lands). Whirlwind does not add a second packet for the horizontal feet. A flat landing is not a floor strike.
* **No grid.** With no forced-move hook the fling is reported as the full distance and strikes nothing (the existing no-hook rule). Impact is what the hook reports.
* **Recharge.** Available at the start of combat, the breath-weapon peer. The built-in AI does not use the action.
* **Not this action.** Whelm (§41), Freeze (§42), and the 1-inch gap. `srd51.monster.air_elemental` authors this action. The 1-inch gap stays description only. The built-in AI does not use it. `srd51.monster.water_elemental` authors Whelm (§41) and Freeze (§42). Counts are 204 authored and 6 deferred.

## 41. Whelm (monster@5 action `whelm`)

SRD 5.1 Water Elemental Whelm. dnd5eapi records `success_type` `none` and this action text. The API `desc` drops the word "check" ("a DC 14 Strength and succeeding"). The complete sentence is the SRD's. Quote it in full, because a truncated success sentence is what set Whirlwind's `on_save` wrong (§40):

"Whelm (Recharge 4–6). Each creature in the elemental's space must make a DC 15 Strength saving throw. On a failure, a target takes 13 (2d8 + 4) bludgeoning damage. If it is Large or smaller, it is also grappled (escape DC 14). Until this grapple ends, the target is restrained and unable to breathe unless it can breathe water. If the saving throw is successful, the target is pushed out of the elemental's space.

The elemental can grapple one Large creature or up to two Medium or smaller creatures at one time. At the start of each of the elemental's turns, each target grappled by it takes 13 (2d8 + 4) bludgeoning damage. A creature within 5 feet of the elemental can pull a creature or object out of it by taking an action to make a DC 14 Strength check and succeeding."

The success sentence is the push. It is not half damage. `on_save` is `None`.

It is its own action. It is not a Multiattack rider, not an `area_effect`, not a contain, and not Whirlwind.

```json
{
  "id": "whelm",
  "name": "Whelm",
  "kind": "whelm",
  "save": { "ability": "str", "dc": 15 },
  "damage": [ { "dice": "2d8+4", "type": "bludgeoning" } ],
  "grapple": { "escape_dc": 14, "max_size": "large" },
  "crush": { "dice": "2d8+4", "type": "bludgeoning" },
  "usage": { "kind": "recharge", "min": 4 }
}
```

| key | rule | loader error |
|---|---|---|
| `save` | `{ability, dc}`. `dc` is 1..30. The Strength save | `whelm: missing save` / `whelm: bad save` |
| `damage` | one `{dice, type}` or `{flat, type}` packet. The failed save | `whelm: damage needs one component` / `whelm: bad damage` |
| `grapple.escape_dc` | integer 1..30. The grapple's escape DC | `whelm: missing grapple` / `whelm: bad grapple` |
| `grapple.max_size` | `tiny` .. `gargantuan`. A larger target is not grappled | `whelm: bad grapple` |
| `crush` | one `{dice, type}` or `{flat, type}` packet. Later turns | `whelm: missing crush` / `whelm: bad crush` |
| `usage` | `recharge` with `min` 2..6. At-will and pool are refused | `whelm: recharge is the sentence` |

`on_success`, `apply`, and `restrains` are not keys. No damage on a success, the push, and restrained-until-the-grapple-ends are the sentence. Below monster@5 the loader says `whelm needs a monster@5 file`. The synthetic spell id is `<archetype>#<action id>`. It is a `save_action` and it is in `spells_known`. The cast is `ActionKind::CastSpell` of that id. It spends the action and the recharge. A cast that names the user, or a creature that is not in the space, is refused with the action unspent.

One roll of `damage` is shared by every named target (the existing save). A failure takes that roll. A success takes none of it. Not half. A creature killed by that packet is not grappled and is not pushed. Resistance, immunity, and vulnerability are the existing per-type mitigation. The damage is not magical.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The grapple records `via_attack` **0xFE** (not an attack index, and not 0xFF, which 0xDB skips). Restrained rides the existing 0xDB fold. The crush is an effect with `damage_when` 3 and `contain` 0, so it folds under the existing 0xAC. The push direction is not a request field. Replay re-runs the save and the walk. Next free stays **0xE5**.

Product calls:

* **Success.** "If the saving throw is successful, the target is pushed out of the elemental's space." No damage. `on_save` is `None`. Whirlwind's success is half (§40). This one is not.
* **In the space.** Footprint overlap, the Whirlwind test (§40). The action does not require `water_form`. The caller names the creatures. The engine does not add one the caller left out. At most 8. An ally may be named. `legal_actions` lists overlapping hostiles only. Nobody overlapping: one cast with no target. The action and the recharge are spent, and no save and no dice are rolled. A named creature that does not overlap is refused (`target is not in the elemental's space`). The user is not a target.
* **Grapple.** A failure, and the target is not dead, and its size is at most `max_size`, and the cap has room: `grapple()` with `restrains` and `escape_dc`. That is the Roper restraining grapple (§35), called from the save instead of from a hit. The general one-size rule still applies (`size_within_one`). A Large user can hold a Large target. A Small user cannot hold a Large target, even when `max_size` is Large. Immunity to grappled skips the grapple and the crush. The damage still applies. Immunity to restrained still grapples. Restrained is not added, and this grapple does not own it.
* **Cap.** One creature of size Large or bigger fills the action. Up to two of Medium or smaller, and only while no Large or bigger is held. A Large does not combine with anything. Counts only grapples this action made (`via_attack` 0xFE). Named-target order. A creature already held by this action is refreshed, not a new slot, and does not gain a second crush row. A target the cap refuses still takes the failure damage.
* **Escape.** The grappled creature uses the existing grapple escape (special 4): the better of Strength (Athletics) and Dexterity (Acrobatics) against `escape_dc`. That is the parenthetical "grappled (escape DC 14)". It ends the grapple, restrained when this grapple added it, and the crush. It does not move the creature. Reach is 5 feet (0xFE is not an attack). Out of that reach, the user's death, or the user incapacitated ends it the same way.
* **Crush.** At the start of each of the user's later turns, each creature this grapple still holds takes `crush`. One roll each. Automatic. The gelatinous cube's turn-start damage (`damage_when` 3), not a contain: the creature is not engulfed, not blinded, and does not move with the user as a swallowed creature. The turn the grapple begins has already started, so the first crush is the next turn. A grapple that ended before that turn deals nothing, and the effect is removed.
* **Push.** Away from the user's centre. Coincident centres break toward +x (the existing push). The user's tiles do not block the walk. Another creature, or a tile that is not walkable, stops it. The walk stops on the first step whose footprint does not overlap the user's. The cap is 60 feet. The sentence names no distance, so 60 is not a content key. A walk that stops short may still overlap. The creature is not knocked prone. With no forced-move hook the move is reported as the full 60 feet (the existing no-hook rule). The push does not itself end a grapple. A creature pushed one tile off a Large footprint is still within 5 feet, so a grapple this action already held stays held until the reach check says otherwise. A success of this cast does not create a grapple.
* **Recharge.** Available at the start of combat, the breath-weapon peer. The built-in AI does not use the action.

Deferred, not approximated:

* **"Unable to breathe unless it can breathe water."** Suffocation inside an encounter is the coverage row 11 gap. `no_breath` is a zone-save fact, not a lasting condition. Not modelled.
* **Ally assist.** "A creature within 5 feet of the elemental can pull a creature or object out of it by taking an action to make a DC 14 Strength check and succeeding." That Strength check is not the grapple escape. Roper Reel pulls the roper's own victims toward the roper (§35). The gelatinous cube's "pull a creature out" is the deferred Ooze Cube sentence. Objects are not combatants. Not this action.
* **Freeze** is §42. The 1-inch gap (§39) is not this action.

`srd51.monster.water_elemental` authors this action. Strength save DC 15. Failure: 13 (2d8 + 4) bludgeoning, and if Large or smaller and the cap has room (one Large, or up to two Medium or smaller), grappled (escape DC 14) and restrained until that grapple ends. Success: no damage and a push out of the space. Crush is 13 (2d8 + 4) bludgeoning at the start of each later turn. Recharge 4–6. Unable to breathe unless it can breathe water stays unmodelled. An ally's DC 14 Strength check to pull a creature or object out stays unmodelled. The built-in AI does not use it. The 1-inch gap is §39. Freeze is §42. Counts are 204 authored and 6 deferred.

## 42. Freeze (monster@5 trait `freeze`)

SRD 5.1 Water Elemental Freeze, the whole trait:

"Freeze. If the water elemental takes cold damage, it partially freezes; its speed is reduced by 20 feet until the end of its next turn."

"Partially freezes" is that speed reduction. It is not a condition. The elemental is not restrained, grappled, or prone because of it.

It is a trait, not an action. It is not Whelm (§41) and not Water Form (§39).

```json
"effect": { "kind": "freeze", "by": ["cold"], "speed_sub": 20 }
```

| key | rule | loader error |
|---|---|---|
| `by` | non-empty unique damage types (the common@1 enum). A listed type in `DamageApplied::types_dealt` applies the slow | `freeze: bad by` |
| `speed_sub` | integer 1..255. Feet subtracted | `freeze: speed_sub must be an integer 1..255` |

Any other key is `freeze: unknown key '...'`. Below monster@5 the loader says `freeze needs a monster@5 file`. On a character it says `freeze: only valid on monsters`. One freeze per creature: an identical second declaration (same `speed_sub`, same set) adds nothing (validator warning). A different second declaration is `freeze: a creature has one freeze`. The modifier id is `spell_id_of("<archetype>#<trait id>#freeze")` of the first declaration.

The effect is the existing Speed modifier (§1): `speed_scale` `{"num":1,"den":1}` and `speed_sub`. `stack` is false, so a later hit replaces that same id. Duration is `Expiry::EndOfTargetNextTurn`. It is not a content key. The sentence fixes it. Applied while that creature is the current actor, the current turn does not count (`rounds_left` 2). Otherwise `rounds_left` is 1. The row ends at the end of its next turn.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The Speed row folds under the existing 0xA2 only while it is on the creature. `by`, `speed_sub`, and the modifier id are static content, copied onto the combatant at spawn, and are not hashed. Replay re-runs the cold hit. Next free stays **0xE5**.

Product calls:

* **Takes cold damage.** `types_dealt`, the regeneration signal (§31). A component above 0 after immunity, resistance, and vulnerability. Temporary hit points still count: the mask is taken before they absorb. A `reduce_damage` reaction that zeroes the hit clears the mask (`reduce_applied`). A mixed hit keeps every surviving type when any damage remains (the existing mask). Untyped damage (`types_dealt` 0), including a Warding Bond share, does not count. A hit that kills the creature does not apply the row.
* **Twenty feet, once.** The sentence is one reduction of 20, not 20 more each time. A second cold hit replaces the row and starts "until the end of its next turn" again. Walk 30 and swim 90 become 10 and 70. `speed_sub` runs on every mode (`modified_speed` / `mode_speed`), the Ray of Frost peer. A speed already at 0 stays 0. Two different Speed rows (this, and a Ray of Frost) both subtract.
* **Banked movement.** `TurnBudget::movement_ft` is written at turn start from `modified_speed`. A cold hit during the creature's own turn does not rewrite feet already banked. Dash, standing up, and a readied move read `modified_speed` after the hit, so a Dash on that turn adds the reduced speed. The next turn's budget is the reduced speed, and the row ends at the end of that turn.
* **AI.** No new branch. The built-in AI spends `movement_ft`, so the slowed turn uses the reduced speed.
* **Forms.** `FormStats` does not carry `freeze`. A transform does not add it or clear it (the regeneration peer).

Deferred, not this trait:

* The 1-inch gap (§39).
* Whelm's "unable to breathe unless it can breathe water," and an ally's DC 14 Strength check to pull a creature or object out (§41).

`srd51.monster.water_elemental` authors this trait (`by: ["cold"]`, `speed_sub` 20). The 1-inch gap (§39), unable to breathe, and the ally's pull (§41) stay unmodelled. Counts are 204 authored and 6 deferred.

## 43. Lightning Absorption (monster@5 trait `absorb`)

SRD 5.1 Shambling Mound Lightning Absorption, the whole trait:

"Lightning Absorption. Whenever the shambling mound is subjected to lightning damage, it takes no damage and regains a number of hit points equal to the lightning damage dealt."

The same stat block lists lightning under Damage Immunities. The trait is the specific rule. Immunity is the general rule that would make the hit points dealt 0. Reading "the lightning damage dealt" as that 0 would make the trait do nothing on the printed block.

It is a trait, not an action. It is not Engulf (§37) and not Freeze (§42).

```json
"effect": { "kind": "absorb", "by": ["lightning"] }
```

| key | rule | loader error |
|---|---|---|
| `by` | non-empty unique damage types (the common@1 enum). A listed component is not taken. The creature regains hit points equal to that component's amount | `absorb: bad by` |

Any other key is `absorb: unknown key '...'`. Below monster@5 the loader says `absorb needs a monster@5 file`. On a character it says `absorb: only valid on monsters`. One absorb per creature: an identical second declaration (the same set) adds nothing (validator warning). A different second declaration is `absorb: a creature has one absorb`.

The amount is the component passed to `apply_damage` / `apply_damage_parts`. That is the number after the source's own critical hit and after `OnSave::Half`, and before this creature's immunity, resistance, and vulnerability. Those three do not change it. The creature takes none of that type, so a modifier of damage taken does not apply. The mound is immune to lightning, not resistant or vulnerable to it.

The component is left out of `dealt` and out of `types_dealt` (a type reduced to 0, the regeneration signal, §31). Temporary hit points are not spent by it. A `reduce_damage` reaction does not reduce the regain. Other types in the same hit are one ordinary hit. The regain is applied after that hit is committed, and only when the creature is not dead.

The regain is the existing heal path: `heal_hp`, `commit_healing`, `EventKind::Healed`. It is capped at the hit point maximum. `NoHealing` and `no_regain_hp` block the regain. The lightning is still not taken. A creature healed from 0 hit points follows that path (death saves reset, Unconscious ends, Prone stays). A monster killed by another type in the same hit is not brought back.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. `by` is static content, copied onto the combatant at spawn, and is not hashed. The regain is hit points and `Healed`, which a fight already records. Replay re-runs the lightning hit. Next free stays **0xE5**.

Product calls:

* **Subjected to lightning.** The source's lightning number, not the post-immunity total. A successful save that already halved the packet heals the half. A critical hit heals the doubled dice, because that doubling happens before `apply_damage`. A component of 0 heals nothing.
* **Takes no damage.** No concentration check when the hit's `dealt` is 0. Sleep and "until damaged" do not end on a pure lightning hit. A Warding Bond share copies `dealt` and is untyped, so it is not this trait. Temporary hit points stay.
* **Mixed hit.** The other types resolve first. If they leave the creature alive, the regain follows. If they kill it, there is no regain.
* **Not Freeze and not regeneration.** Freeze and regeneration read `types_dealt`. An absorbed type is not in that mask, so it does not slow and does not suppress regeneration.
* **Forms.** `FormStats` does not carry `absorb`. A transform does not add it or clear it (the regeneration and Freeze peer).

Deferred, not this trait:

* Engulf's printed Constitution save, "unable to breathe," and moving the engulfed creature (§37).

`srd51.monster.shambling_mound` authors this trait (`by: ["lightning"]`) with the printed lightning immunity. Multiattack is §37. The Constitution save, suffocation, and contain-carry stay unmodelled on that row. Counts are 204 authored and 6 deferred.

The GL batch authors the same trait on `srd51.monster.flesh_golem` (Lightning Absorption, `by: ["lightning"]`), `srd51.monster.clay_golem` (Acid Absorption, `by: ["acid"]`), and `srd51.monster.iron_golem` (Fire Absorption, `by: ["fire"]`). Each keeps the printed immunity of that type, as the mound does. No new key and no new hash tag. Counts are 301 authored and 1 deferred.

## 44. Innate Invisibility (monster@5 trait `innate_invisibility`)

SRD 5.1 Invisible Stalker Invisibility, the whole trait:

"Invisibility. The stalker is invisible."

That is the Invisible condition (SRD Appendix A). It is not the Invisibility spell. The spell ends when the target attacks or casts a spell, and it is concentration. This trait does not.

```json
"effect": { "kind": "innate_invisibility" }
```

The object has no other key. The sentence has no number, no duration, and no save.

| key | rule | loader error |
|---|---|---|
| (none) | the creature has `Condition::Invisible` | — |

Any other key is `innate_invisibility: unknown key '...'`. Below monster@5 the loader says `innate_invisibility needs a monster@5 file`. On a character it says `innate_invisibility: only valid on monsters`. A second declaration adds nothing (validator warning). There is no second shape.

The loader sets `Combatant::innate_invisible` and calls `add_condition` for Invisible. A condition immunity still refuses the bit (`add_condition`). The flag stays set. The trait does not bypass immunity.

There is no `ActiveSpellEffect`, so there is no timer and no concentration. `end_effect` treats the flag as a holder of Invisible: a spell effect that applied Invisible still ends, and that caster's concentration still ends once nothing of the spell remains, and the condition bit stays. A creature without the flag is unchanged. Spell `ends_on` is not edited.

Attack rolls use the existing Invisible condition (`attack_roll_mode`: the attacker's rolls have advantage, rolls against it have disadvantage, unless outlined). Sight uses the existing fact: sim sets `SightFacts::subject_invisible` from the condition, and `derive_sight` reads that fact. `Combat::gaze_seen` already skips a gazer who has the condition. Petrifying Gaze's turn-start save already requires the actor to see the gazer with `sight`.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. `innate_invisible` is static content, copied onto the combatant at spawn, and is not hashed. The condition bit is the existing Invisible bit. It is not a new fold. Replay copies the archetype again. Next free stays **0xE5**.

Product calls, not decided in this trait:

* **See Invisibility, Faerie Fire outlined, and Branding Smite `reveal_invisible`.** This trait does not add an exemption and does not re-apply the condition after those paths. See Invisibility is out of encounter scope and is not wired. Faerie Fire's existing outlined state still clears `subject_invisible` and suppresses Invisible's attack modes for any creature who has the condition. Branding Smite's existing `reveal_branded` still removes `Condition::Invisible` after it ends Invisible effects, including a bit this trait set. Whether a permanent-trait holder should be revealed by any of those is not decided here.
* **Built-in AI targeting.** No new branch. `NearestEnemyPolicy` does not skip Invisible creatures. The Wild Shape proximity check already ignores a hostile who has the condition. Whether the AI should treat a permanent-trait holder differently is not decided here.
* **A hash tag.** Not claimed. Whether the starting Invisible bit needs one, because `Combat::hash` does not fold the condition mask, is not decided here.

Deferred, not this trait:

* Faultless Tracker. `srd51.monster.invisible_stalker` carries the SRD sentences as a description-only trait. It is not `innate_invisibility` and it is not a tracking mechanic.
* Heard or noticed hiding (coverage: Invisible is attack advantage and disadvantage only).
* Will-o'-wisp's optional Invisibility action and duergar Invisibility. Green hag Invisible Passage is §53. It is not this trait.

`FormStats` does not carry `innate_invisible`. A transform does not add the flag or clear it (the regeneration, Freeze, and Lightning Absorption peer).

`srd51.monster.invisible_stalker` authors this trait (`{"kind": "innate_invisibility"}`). Faultless Tracker stays description only. See Invisibility, Faerie Fire outlined, and Branding Smite `reveal_invisible` versus a permanent holder stay open. Built-in AI targeting stays unchanged. Whether Invisible needs a `Combat::hash` tag stays open. Counts are 204 authored and 6 deferred.

## 45. Horrific Appearance (monster@5 trait `horrific_appearance`)

SRD 5.1 Sea Hag Horrific Appearance, the whole trait except the two clauses called out under product calls:

"Horrific Appearance. Any humanoid that starts its turn within 30 feet of the hag and can see the hag's true form must make a DC 11 Wisdom saving throw. On a failed save, the creature is frightened for 1 minute. A creature can repeat the saving throw at the end of each of its turns, with disadvantage if the hag is within line of sight, ending the effect on itself on a success. If a creature's saving throw is successful or the effect ends for it, the creature is immune to the hag's Horrific Appearance for the next 24 hours. Unless the target is surprised or the revelation of the hag's true form is sudden, the target can avert its eyes and avoid making the initial saving throw. Until the start of its next turn, a creature that averts its eyes has disadvantage on attack rolls against the hag."

It is a trait, not an action. It is not ghast Stench (§4 / `aura`) and not Petrifying Gaze (§11). Illusory Appearance is not this trait.

```json
"effect": { "kind": "horrific_appearance", "radius_ft": 30, "save": { "ability": "wis", "dc": 11 }, "immunity_hours": 24 }
```

| key | rule | loader error |
|---|---|---|
| `radius_ft` | multiple of 5 in 5..120. The feature aura's radius | `horrific_appearance: radius_ft must be a multiple of 5 in 5..120` |
| `save` | `{ability, dc}`. `dc` is 1..30. The initial save and the repeat save | `horrific_appearance: save {ability, dc} required` / `horrific_appearance: bad save.ability` / `horrific_appearance: save.dc must be 1..30` / `horrific_appearance: unknown save key '...'` |
| `immunity_hours` | integer 1..168. Per this owner, in `EncounterState::aura_immunities` | `horrific_appearance: immunity_hours must be 1..168` |

Any other key is `horrific_appearance: unknown key '...'`. Below monster@5 the loader says `horrific_appearance needs a monster@5 file`. On a character it says `horrific_appearance: only valid on monsters`. One trait per creature: an identical second declaration (same radius, same save, same hours) adds nothing (validator warning). A different second declaration is `horrific_appearance: a creature has one horrific appearance`.

The loader compiles one synthetic Zone `SpellDef` (`is_spell` false, `magical` false, anchor Creature, sphere `radius_ft`) and `add_feature_aura` attaches it, the Stench peer. It works while the owner is alive, including unconscious, and ends when the owner dies. The row does not resolve during `start_turn`. `TurnBudget::appearance_pending` is set when a row would apply. The actor answers with `ActionKind::AppearanceResponse` before any other action, after a pending Petrifying Gaze. `appearance_pending` is not hashed.

What the kind fixes, because the sentence fixes it:

* **Humanoid.** Other creature types are not offered the answer and make no save.
* **Can see.** `sight` must be `can_see` and `Sense::Sight` (the Petrifying Gaze peer). No sight hook: `Sight{}` is that (everyone sees everyone). Blinded, or a viewer who perceives the owner only by blindsight or truesight, makes no save.
* **Within the radius.** Feature-aura membership (`zone_contains`). The owner is not affected by its own aura.
* **Frightened for 1 minute.** 10 rounds (`Expiry::Rounds`). The existing Frightened condition, with `note_source` so the owner is the source. Not magical, so Magic Resistance does not apply.
* **Repeat save.** At the end of each of the frightened creature's turns. Disadvantage when `SightFacts::line_of_sight` to the owner is true. No sight hook: within line of sight (Fear's no-hook = seen). A success ends the effect.
* **Already carrying this owner's effect.** No new initial save. The repeat save is the one that ends it.
* **Immunity.** A successful initial save, or the effect ending (a successful repeat save, or the minute), pushes `aura_immunities` for `immunity_hours` from this owner (0xDE). An immune creature makes no save. A failed save that applies no condition, because the creature is immune to frightened, does not grant it.
* **Avert.** Unless `surprised`, `AppearanceResponse` with `avert_gaze` (log_hash 0xBB, the same bit as GazeResponse) skips the initial save. It does not set `gaze_averted`. It applies one AttackRoll disadvantage modifier (`mark_scope`, mark = the owner) until the start of the averter's next turn (`Expiry::StartOfTargetNextTurn`, the existing 0xA2 row). Attack rolls against anyone else are not affected. A surprised creature is offered only the look, and averting is refused (`surprised: cannot avert the eyes`).

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The aura zone folds under the existing 0xAB. The modifier folds under 0xA2. The immunity folds under 0xDE. The frightened effect folds under the existing effect rows. Replay re-runs the turn start and the save. Next free stays **0xE5**.

Product calls, not decided here:

* **Sudden revelation.** The sentence also refuses the avert when "the revelation of the hag's true form is sudden." That clause belongs to Illusory Appearance, which is not this trait. There is no sudden flag. Avert is refused only while surprised.
* **True form.** Without Illusory Appearance, the creature the viewer sees is the owner. A disguise that hides the true form is not modelled.
* **Truesight and See Invisibility.** The initial save requires `Sense::Sight`, the gaze peer. A viewer who sees the owner only through truesight does not make it. See Invisibility is not wired. Whether either should count as seeing the true form is not decided here.
* **Built-in AI.** It looks and does not avert, the Petrifying Gaze default. A different policy is not decided here.

Deferred, not this trait:

* Illusory Appearance. `srd51.monster.sea_hag` carries the SRD sentences as a description-only action. It is not `horrific_appearance` and it is not a disguise mechanic. There is no Investigation DC and no sudden-revelation flag. §52 does not read this trait and does not edit `sea_hag.json`.
* Death Glare is §46.

`srd51.monster.sea_hag` authors this trait (`{"kind": "horrific_appearance", "radius_ft": 30, "save": {"ability": "wis", "dc": 11}, "immunity_hours": 24}`). Illusory Appearance stays description only. Sudden revelation is not a flag. True form is sight of the creature; the disguise is not modelled. The built-in AI looks and does not avert. Counts are 204 authored and 6 deferred.

## 46. Death Glare (monster@5 `save_effect` keys)

SRD 5.1 Sea Hag Death Glare, the whole action:

"Death Glare. The hag targets one frightened creature she can see within 30 feet of her. If the target can see the hag, it must succeed on a DC 11 Wisdom saving throw against this magic or drop to 0 hit points."

It is an action, not the trait in §45. It is not mummy Dreadful Glare (§26), which frightens. This action does not apply a condition.

```json
{ "id": "death_glare", "name": "Death Glare", "kind": "save_effect", "range_ft": 30,
  "save": { "ability": "wis", "dc": 11 }, "magical": true,
  "target_must_see_source": true, "caster_sees_target": true,
  "target_has_condition": "frightened", "drop_to_zero": true }
```

| key | rule | loader error |
|---|---|---|
| `drop_to_zero` | `true`. A failed save sets the target's hit points to 0. No `damage`, `apply`, or `control`. No area | `drop_to_zero must be true` / `drop_to_zero takes no damage, apply or control` |
| `target_has_condition` | `"frightened"` only. The named target must already have it, or the cast is refused and the action is not spent (`target is not frightened`) | `target_has_condition must be frightened` |
| `caster_sees_target` | `true`. The existing cast gate: the user must be able to see the target (`caster cannot see the target`). No sight hook: the cast is allowed | `caster_sees_target must be true` |
| `target_must_see_source` | the §26 key. A target that cannot see the user makes no save and is not dropped (FeatureTriggered c = 3). The action is still spent | (the §26 strings) |
| `magical` | `true`. The save is magic (`SaveSource::magical`), so Magic Resistance applies | (existing) |
| `range_ft` / `save` | the existing save_effect fields. 30 feet, Wisdom DC 11 for the sea hag | (existing) |

Below monster@5, or on an action that is not `save_effect`, or with an area, the loader says `drop_to_zero / target_has_condition / caster_sees_target need a monster@5 file`, `... are save_effect only` is the validator's kind check, and `... take no area`.

`drop_to_zero` is not damage. There is no `DamageDealt`, no damage type, and no resistance or immunity. `DropToZero` triggers do not run (Undead Fortitude is damage). Temporary hit points are cleared: the creature is in the existing downed state (hit points 0, temporary hit points 0). They are not spent as a buffer in front of a damage packet. A monster without death saves dies (`CombatantDied`). A creature with death saves is downed (`CombatantDowned`, unconscious, prone) on the existing path. A regenerator is `regen_down` instead of dead, the troll peer. A Polymorph or Wild Shape form reverts with overflow 0 (there is no damage to carry onto the true form). Concentration ends when hit points are 0, the existing path.

The action is not offered for a creature that is not frightened, or that the user cannot see. The built-in AI skips those targets the way it skips a `grappled_by_self` save the current target fails.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The save is the existing `SavingThrowRolled`. The drop is hit points and the existing downed or dead events. Replay re-runs the cast. Next free stays **0xE5**.

Product calls, not decided here:

* **Temporary hit points remaining.** This reading clears them so a downed creature matches every other drop to 0 in this engine. A ruling that they should stay, because the sentence is not damage, is not taken.
* **The true form under Polymorph.** Overflow is 0. The true form keeps the hit points `revert_form` restores. A ruling that the creature itself should be at 0 hit points is not taken.

Deferred, not this action:

* Illusory Appearance. `srd51.monster.sea_hag` carries the SRD sentences as a description-only action. It is not this action and it is not a disguise mechanic. There is no Investigation DC and no sudden-revelation flag. §52 does not edit `sea_hag.json`.
* Horrific Appearance is §45. This action does not frighten; it requires frightened.

`srd51.monster.sea_hag` authors this action with those keys. A failed Wisdom save drops the target to 0 hit points. Not a damage packet. Illusory Appearance stays description only. Counts are 204 authored and 6 deferred.

## 47. Charm (monster@5 `save_effect` key `charm_command`)

SRD 5.1 Succubus/Incubus Charm, the whole action except the clauses called out under product calls:

"Charm. One humanoid the fiend can see within 30 feet of it must succeed on a DC 15 Wisdom saving throw or be magically charmed for 1 day. The charmed target obeys the fiend's verbal or telepathic commands. If the target suffers any harm or receives a suicidal command, it can repeat the saving throw, ending the effect on a success. If the target successfully saves against the effect, or if the effect on it ends, the target is immune to this fiend's Charm for the next 24 hours. The fiend can have only one target charmed at a time. If it charms another, the effect on the previous target ends."

It is an action. It is not Charm Person (`ends_on_ally_harm` ends with no save, and only when the caster's team deals the damage). It is not the Command spell (the word is chosen at that cast, and the effect is one round). This action uses both: the charmed condition, and `ControlKind::Command` with no word until the fiend gives one.

```json
{ "id": "charm", "name": "Charm", "kind": "save_effect", "range_ft": 30,
  "save": { "ability": "wis", "dc": 15 }, "magical": true, "caster_sees_target": true,
  "target_creature_types": ["humanoid"], "control": "command", "charm_command": true,
  "immune_on_success": { "hours": 24, "scope": "same_source" },
  "apply": [{ "condition": "charmed", "duration": { "kind": "rounds", "n": 14400 }, "repeat_save": "on_damage" }] }
```

| key | rule | loader error |
|---|---|---|
| `charm_command` | `true`. Allows `control: command` on a monster save. The cast takes no word | `charm_command must be true` / `charm_command needs control command` / `control command needs a spell (the word is a cast choice)` when the key is absent |
| `control` | `"command"` | `charm_command needs control command` |
| `magical` | `true`. The save is magic, so Magic Resistance applies | `charm_command needs magical: true` |
| `caster_sees_target` | `true`. The fiend must be able to see the target (`caster cannot see the target`). No sight hook: the cast is allowed | `charm_command needs caster_sees_target` |
| `target_creature_types` | `["humanoid"]` for this action. Another type is `invalid creature type for this spell`, and the action is not spent | `charm_command needs target_creature_types` |
| `apply` | one tracked `charmed`, `repeat_save: on_damage`, `duration` rounds. 1 day is 14400 rounds (24 × 600) | `charm_command needs a tracked charmed apply` / `charm_command needs repeat_save on_damage` / `charm_command needs a rounds duration` |
| `immune_on_success` | `{hours, scope}`. `same_source` is this fiend only (`action_immunities`, 0xE1) | `charm_command needs immune_on_success` |

Any area is `charm_command takes no area`. Below monster@5 the loader says `charm_command needs a monster@5 file`. `drop_to_zero` is `charm_command takes no drop_to_zero`.

What the key fixes, because the sentence fixes it:

* **Charmed for 1 day.** The existing Charmed condition, sourced to the fiend (`note_source`), so a later kiss can tell this fiend's charm from someone else's. `ControlKind::Command` is on the same effect, with `command_word` 0. Ending the effect ends both.
* **Obeys commands.** On the fiend's later turn, `CastSpell` of this same action at the charmed creature with `command_word` 1..5 (Approach, Drop, Flee, Grovel, Halt) sets the word. It does not roll a save and it does not spend the action. The existing Command restrictions then apply on the charmed creature's turns until the word changes. Word 0 leaves the charmed restriction only: it cannot attack its charmer.
* **Suicidal command.** `command_word` 6 (`CommandWord::Suicidal`) is not stored and is not obeyed. The target repeats the Wisdom save immediately. A success ends the effect. A failure leaves the charm and the previous word.
* **Any harm.** `repeat_save: on_damage` is the existing repeat save, from any creature's damage, not only the fiend's team. A success ends the effect.
* **Immunity.** A successful initial save pushes `action_immunities` for `immune_on_success.hours` (0xE1). `same_source` records this fiend. Ending the effect (the repeat save, the day, or a replacement) pushes the same row. An immune creature makes no save. The action is still spent.
* **One at a time.** Applying the charm ends this fiend's previous charm from this action. That ending grants the previous target the immunity.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The word reuses `command_word` (log_hash 0xC4), including 6. The immunity reuses 0xE1. The charmed effect folds under the existing effect rows. Replay re-runs the cast and the save. Next free stays **0xE8**.

The built-in AI casts Charm (word 0) at a humanoid it can see. It does not issue a later word. A creature it already charmed is not offered the cast again, so the turn does not stall on a refused order.

Product calls, not decided here:

* **A command costs nothing and is given on the fiend's turn.** The sentence does not spend an action. Language and a telepathy channel are not modelled, the same gap as the Command spell.
* **The five Command words, plus suicidal as 6.** A command other than those words is not expressible. On a failed suicidal save the command is not carried out.
* **Sight on a later command.** The order uses the spell's `caster_sees_target` gate. A command given while the fiend cannot see the target is refused.
* **Replacement grants immunity.** The previous target's effect ended, so the sentence's immunity applies. A ruling that replacement should not immunize is not taken.
* **The fiend's death.** The charm is not concentration. The fiend dying does not end it.
* **The Command spell's "the target must see or hear you" gate does not apply.** The commands are telepathic. `charm_command` does not use that gate.

Deferred, not this action:

* Etherealness. `srd51.monster.succubus` carries that sentence as a description-only action. It is not §51.
* Shapechanger. No shape, no forms, no shapechanger effect. The authored trait does not set `shapechanger`.
* Draining Kiss is §48.
* Telepathic Bond stays description only on that row.

`srd51.monster.succubus` authors this action with those keys. A command other than words 1..5, or suicidal 6, is not expressible. Etherealness and Shapechanger stay description only. Counts are 204 authored and 6 deferred.

## 48. Draining Kiss (monster@5 `save_effect` keys `drain_max_hp` and `charmed_by_self`)

SRD 5.1 Succubus/Incubus Draining Kiss, the whole action except the willing-enemy clause called out under product calls:

"Draining Kiss. The fiend kisses a creature charmed by it or a willing creature. The target must make a DC 15 Constitution saving throw against this magic, taking 32 (5d10 + 5) psychic damage on a failed save, or half as much damage on a successful one. The target's hit point maximum is reduced by an amount equal to the damage taken. This reduction lasts until the target finishes a long rest. The target dies if this effect reduces its hit point maximum to 0."

It is an action. It is not weapon-attack Life Drain. That `drain` object deals its damage on a hit and may roll a second Constitution save to avoid the reduction. This action has one save. The reduction equals the damage taken on a failure and on a success.

```json
{ "id": "draining_kiss", "name": "Draining Kiss", "kind": "save_effect", "range_ft": 5,
  "save": { "ability": "con", "dc": 15 }, "magical": true, "on_success": "half",
  "damage": [{ "dice": "5d10+5", "type": "psychic" }], "drain_max_hp": true,
  "target_requires_any": ["charmed_by_self", "willing"] }
```

| key | rule | loader error |
|---|---|---|
| `drain_max_hp` | `true`. After the save's damage, `life_drain` with DC 0 reduces the maximum by the damage taken. A maximum of 0 kills. A long rest clears `hp_max_reduction` | `drain_max_hp must be true` / `drain_max_hp needs damage` / `drain_max_hp takes no charm_command or drop_to_zero` |
| `damage` / `on_success` | the existing save damage. `half` is this kiss | (existing) |
| `magical` | `true`. Psychic damage is magic, and the save is magic | (existing) |
| `target_requires_any` | `charmed_by_self`, `willing`, or `grappled_by_self`, any non-empty set of those three. `charmed_by_self` is Charmed sourced to the user. `willing` is the existing `ActionRequest::target_willing` (0xDD) and only an ally | `target_requires_any on a save_effect is grappled_by_self, charmed_by_self, or willing` |

`incapacitated` and `restrained` stay weapon-attack gates. No area. Below monster@5 the loader says `drain_max_hp needs a monster@5 file` or `target_requires_any on a save_effect needs a monster@5 file`. A target that meets neither gate is refused before the action is spent (`target must be charmed by the user or willing` when both bits are set).

The damage taken is `DamageApplied::dealt`: after immunity, resistance, and vulnerability, before temporary hit points. Half on a success is halved before that mitigation (the existing `OnSave::Half` path). Overkill counts. A creature immune to psychic takes 0 and the maximum does not drop. A creature already dead from the damage is not reduced again. A creature with death saves that is only downed still takes the reduction, and a maximum of 0 uses the existing `kill` path.

The built-in AI does not offer the kiss when the current target fails the gate, and it does not set `target_willing`. A willing ally is a caller request. `legal_actions` lists hostile targets, so it does not list that ally.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. `target_willing` reuses 0xDD. The maximum reduction is the existing `hp_max_reduction` fold. The save is the existing `SavingThrowRolled`. Replay re-runs the cast. Next free stays **0xE8**.

Product calls, not decided here:

* **A hostile creature with `target_willing` set is not willing.** The existing gate requires the same team. A willing enemy is not this gate.
* **A reaction that reduces the damage does not reduce the maximum-HP loss.** The reduction is the mitigated packet computed before that reaction.
* **Temporary hit points do not shrink the reduction.** They absorb current hit points only.
* **Range.** The sentence says the fiend kisses. `range_ft` 5 is the touch the stat block will author. This key does not force 5.

Deferred, not this action:

* Etherealness. `srd51.monster.succubus` carries that sentence as a description-only action. It is not §51.
* Shapechanger. No shape, no forms, no shapechanger effect. The authored trait does not set `shapechanger`.
* Charm is §47.
* Telepathic Bond stays description only on that row.

`srd51.monster.succubus` authors this action with those keys. `willing` is an ally with `target_willing`. A hostile willing creature is not this gate. Etherealness and Shapechanger stay description only. Counts are 204 authored and 6 deferred.

## 49. Horrifying Visage (monster@5 `save_effect` keys)

SRD 5.1 Ghost Horrifying Visage, the whole action except the aging-reversal sentence called out under product calls:

"Horrifying Visage. Each non-undead creature within 60 feet of the ghost that can see it must succeed on a DC 13 Wisdom saving throw or be frightened for 1 minute. If the save fails by 5 or more, the target also ages 1d4 × 10 years. A frightened target can repeat the saving throw at the end of each of its turns, ending the effect on itself on a success. If a target's saving throw is successful or the effect ends for it, the target is immune to this ghost's Horrifying Visage for the next 24 hours."

It is an action. It is not mummy Dreadful Glare (§26), which is one creature, frightens until the end of the mummy's next turn, and paralyzes on a fail by 5. It is not Sea Hag Horrific Appearance (§45), which is a trait that fires at the start of a humanoid's turn. The sentence does not say "against this magic."

```json
{ "id": "horrifying_visage", "name": "Horrifying Visage", "kind": "save_effect", "origin": "self",
  "area": { "shape": "sphere", "size_ft": 60 },
  "save": { "ability": "wis", "dc": 13 }, "target_must_see_source": true,
  "exclude_creature_types": ["undead"],
  "immune_on_success": { "hours": 24, "scope": "same_source" }, "immune_on_end": true,
  "age_on_fail_by": { "margin": 5, "dice": "1d4", "years_per": 10 },
  "apply": [{ "condition": "frightened", "duration": { "kind": "rounds", "n": 10 }, "repeat_save": "end_of_turn" }] }
```

| key | rule | loader error |
|---|---|---|
| `area` | a sphere. `origin` self (the default), so `range_ft` is 0. 60 feet is the ghost's radius. Membership is the existing self-origin sphere, Chebyshev tiles, including the boundary | `age_on_fail_by needs a sphere area` / `age_on_fail_by needs origin self` |
| `exclude_creature_types` | a non-empty list of creature types. An area save skips them: no roll, no immunity, no aging, and the cast is not refused. A single-target save that names one is refused (`invalid creature type for this spell`) and the action is not spent | `bad exclude_creature_types` |
| `target_must_see_source` | the §26 key. A target that cannot see the user makes no save, gains no immunity, and does not age (FeatureTriggered c = 3) | `age_on_fail_by needs target_must_see_source` |
| `apply` | one tracked condition, `repeat_save: end_of_turn`, `duration` rounds. 1 minute is 10 rounds. The ghost uses frightened | `age_on_fail_by needs a tracked primary condition with an end-of-turn repeat` / `age_on_fail_by needs a rounds duration` |
| `immune_on_success` | `{hours, scope}`. `same_source` is this ghost only (`action_immunities`, 0xE1). A success pushes it. 24 hours is 14400 rounds | `age_on_fail_by needs immune_on_success` |
| `immune_on_end` | `true`. Ending the applied condition (a successful repeat save, or the minute) pushes the same immunity. Needs `immune_on_success` and a tracked primary condition. The repeat save uses this action's magical flag | `immune_on_end must be true` / `immune_on_end needs immune_on_success` / `immune_on_end needs a tracked primary condition` / `age_on_fail_by needs immune_on_end` |
| `age_on_fail_by` | `{margin, dice, years_per}`. `margin` is 1..30. `dice` is `NdS[+/-B]` with at least one die. `years_per` is 1..255. Failing by `margin` or more (the §26 comparison, total <= dc - margin) adds the dice roll times `years_per` to `Combatant::aged_years`. The ghost is margin 5, `1d4`, 10 | `bad age_on_fail_by` / `bad age_on_fail_by margin (1..30)` / `bad age_on_fail_by dice` / `bad age_on_fail_by years_per (1..255)` |

Any of the three keys below monster@5 is `age_on_fail_by / immune_on_end / exclude_creature_types need a monster@5 file`. On an action that is not `save_effect`, the validator says `age_on_fail_by / immune_on_end / exclude_creature_types are save_effect only`. `also_on_fail_by` with an area is still `also_on_fail_by takes no area`. `age_on_fail_by` takes no `also_on_fail_by`, `control`, `escalates`, `while`, `drop_to_zero`, `charm_command`, or `drain_max_hp`.

What the keys fix, because the sentence fixes it:

* **Each creature within 60 feet.** A self-origin sphere. The caster is not in `area_targets`. Allies are. The built-in AI uses the existing area-save policy.
* **Non-undead.** `exclude_creature_types: ["undead"]`. Other types save.
* **That can see it.** `target_must_see_source`. No sight hook: only blinded blocks the save, the §26 peer.
* **Wisdom save or frightened for 1 minute.** The existing Frightened condition, sourced to the ghost (`note_source`). 10 rounds. Not magical, so Magic Resistance does not apply to the initial save or to this action's repeat save.
* **Repeat save.** At the end of each of the frightened creature's turns. A success ends the effect. No disadvantage while the ghost is in sight (the sentence does not say that; Horrific Appearance does).
* **Fail by 5 or more.** Ages `1d4 × 10` years, one roll per such creature, in target order, from the encounter RNG. The years are added to `Combatant::aged_years` (uint16, saturates at 65535). The same comparison as `also_on_fail_by`. It still applies when the target is immune to the primary condition, the §26 margin ruling. It is not a second condition, and ending the fright does not remove the years.
* **Immunity.** A successful initial save pushes `action_immunities` for 24 hours from this ghost (0xE1, `same_source`). Ending the effect pushes the same row. An immune creature makes no save and does not age. A failed save that applies no condition does not grant it. A dead creature is not recorded, the existing `end_effect` gate. Another ghost's action is a different source.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The immunity reuses 0xE1. The frightened effect folds under the existing effect rows. The years are not hashed: nothing reads them. Replay re-runs the save and the d4. Next free stays **0xE8**.

Product calls, not decided here:

* **Greater restoration.** The SRD sentence continues: "The aging effect can be reversed with a greater restoration spell, but only within 24 hours of it occurring." There is no aging subsystem and no peer for reversing a year counter. This key does not wire that reversal, and it does not start a 24-hour clock on the years.
* **Ability scores.** The sentence ages the target. It does not reduce ability scores. This key does not.
* **Not magical.** The sentence does not say "against this magic." The action leaves `magical` off. A ruling that Magic Resistance should apply is not taken.
* **Immune to frightened.** A fail by 5 or more still ages, and does not grant the 24-hour immunity, because the save failed and no effect started. A ruling that immunity to frightened skips the aging is not taken.
* **The built-in AI.** It uses the existing area-save policy: it will not catch an ally, and it wants two hostiles, or one when no attack is legal. The sentence does affect allies. Whether the AI should, and whether it should ignore undead when it counts hostiles, is not decided here.
* **`aged_years` is not hashed.** A fight that differs only in the year counter hashes the same. The d4 still consumes the encounter RNG, which is already hashed.

`srd51.monster.ghost` authors this action with those keys. Greater restoration does not reverse the years. No ability-score aging. `aged_years` is not hashed. Not magical. The built-in AI uses the existing area-save policy. Possession is §59. Ethereal Sight and Incorporeal Movement stay description only. Etherealness is §51. Not full Ghost support. No new hash tag. Counts are 301 authored and 1 deferred.
Deferred, not this action:

* Possession is §59. `srd51.monster.ghost` authors it as a live `save_effect`. It is not succubus `charm_command`.
* Etherealness is §51, not this action.
* Ethereal Sight and Incorporeal Movement stay description only on that row.
* Shapechange. Monster forms are §58. The 9th-level spell and Change Shape catalogs stay deferred.

## 50. Bound (monster@5 trait `bound`)

SRD 5.1 Shield Guardian Bound, the damage sentence only:

"If the guardian is within 60 feet of the amulet's wearer, half of any damage the wearer takes (rounded up) is transferred to the guardian."

The rest of the trait (same plane, the telepathic call, the guardian knowing the distance and direction to the amulet) is not modelled. This is not Warding Bond. That spell's `share_damage` modifier copies `DamageApplied.dealt` 1:1 onto the caster, and `end_beyond_ft` ends the spell when the two are farther than 60 feet (`end_at_zero: caster` ends it when the caster drops to 0). Bound does not grant AC, saves, or resistance. The half rounded up is removed from the wearer. The link does not end past 60 feet, and it does not end when the guardian drops to 0 hit points. The roles are the guardian and the amulet's wearer, not a spell's caster and target. `share_damage` cannot say that, so this is a trait, not a reuse of that modifier.

```json
{ "id": "bound", "name": "Bound", "kind": "bound", "radius_ft": 60 }
```

| key | rule | loader error |
|---|---|---|
| `radius_ft` | a multiple of 5 in 5..120. The shield guardian is 60. The transfer happens only when `EncounterHooks::sight_facts` reports `distance_ft` less than or equal to this, from the guardian to the wearer. No sight hook: the distance is unknown, so nothing is transferred (rules have no positions). The link stays | `bound: radius_ft must be a multiple of 5 in 5..120` |

The wearer is not a content field. The trait fills `Combatant::bound.radius_ft` on the guardian. `Combatant::bound.wearer` is the link: a spawn override `bound_wearer` (that combatant's id), or a caller writing the field. It is not an amulet item. A wearer of 0 does nothing. The override is refused when the spawn has no `bound` trait (`spawn overrides.bound_wearer needs the bound trait`), when it names the guardian (`spawn overrides.bound_wearer cannot be the guardian`), when it is not an id (`spawn overrides.bound_wearer must be a combatant id`), or when that id is not in the fight (`spawn overrides.bound_wearer is not a combatant in this fight`). One trait per creature: an identical second declaration adds nothing; a different radius is `bound: a creature has one bound`. Below monster@5, or on a character, the loader says `bound needs a monster@5 file` or `bound: only valid on monsters`.

What the sentence fixes, read against the damage pipeline:

* **Damage the wearer takes** is `DamageApplied::dealt` after the wearer's immunity, resistance, and vulnerability (`apply_damage`: immunity to 0, resistance halves rounding down, then vulnerability doubles) and after a Damaged `reduce_damage` reaction, and before temporary hit points. `dealt` is that integer (`damage.hpp`: after mitigation, before temp HP). Warding Bond already treats it as the damage taken. A halving reaction leaves `dealt / 2` (the reduction is the larger half, so the remainder rounds down). Bound then runs, before the drop is committed, before Undead Fortitude, and before concentration.
* **Half, rounded up**, is `(dealt + 1) / 2`. That many hit points are removed from the wearer's packet (`reduce_applied`). The wearer keeps the rest (`dealt / 2`). 11 becomes 6 transferred and 5 kept. 1 becomes 1 transferred and 0 kept. 0 transfers nothing.
* **Transferred** means those hit points are not kept. The guardian is damaged for that integer through `apply_damage_fixed` (the same delivery Warding Bond uses for a resolved number, not the `share_damage` modifier). SRD 5.1 does not name a type for the transferred half, and `dealt` is already one sum: `apply_damage_parts` has added the mitigated components. Immunity, resistance, and vulnerability on the guardian do not apply again. Temporary hit points on the guardian still absorb it. `types_dealt` on that packet stays 0. The source is null, so the guardian does not retaliate and the hit is not an attack by the original damager.
* **Within 60 feet** is the gate for that hit. At 60 feet the transfer happens. At 65 it does not, and `bound.wearer` is unchanged, so a later hit inside the radius transfers again. Warding Bond's `end_beyond_ft` would have ended the bond instead.
* **Concentration** uses the post-transfer `applied.dealt` (`max(10, dealt / 2)`). A transfer of the whole point leaves 0, so no concentration save is rolled. Warding Bond's share, if the wearer also has one, copies that same post-transfer `dealt`.
* **Temporary hit points on the wearer** absorb only the remainder. They are not part of `dealt`.
* **A cycle** (each is the other's wearer) stops when the creature is already on the transfer stack. A second guardian of the same wearer, in combatant order, transfers half of what still remains, rounded up, so the parts still add up to the original `dealt`. The SRD states one guardian.

`Combat::hash` tag **0xE5** folds the link only while some `bound.wearer` is non-zero: count, then per such combatant in order the guardian id, the wearer id, and `radius_ft`. A radius with no wearer is static and is not hashed. No new `SIM_EVENTS` tag. Next free is **0xE6**. Replay reads `bound_wearer` from the spawn override. `FormStats` does not carry the trait; the fields stay on the creature. Shapechange is not this trait.

Product calls, not decided here:

* **The guardian's resistances.** SRD 5.1 does not say they apply, and it does not say they do not. The 2024 sentence "damage transferred in this way can't be reduced" is not imported. The pipeline only has the summed integer, so the transfer uses `apply_damage_fixed`.
* **Two guardians, one wearer.** Sequential half-up of the remainder is what keeps "transferred" from handing out more hit points than the wearer took. A ruling that only the first guardian receives the half is not taken.
* **No sight hook.** Nothing is transferred. A ruling that missing positions count as within 60 feet is not taken.

`srd51.monster.shield_guardian` authors this trait (`radius_ft` 60) with the printed construct stat block. The damage sentence is the trait. Same plane, the telepathic call, and the distance and direction stay descriptive. There is no amulet item. Spell Storing stays description only (HOLD). The Shield reaction is §54. Regeneration is §55 (`regain`). Multiattack is two fist attacks. Not full Shield Guardian support. No new hash tag. Counts are 301 authored and 1 deferred.
Deferred, not this trait:

* Spell Storing. `srd51.monster.shield_guardian` carries the SRD sentences as a description-only trait. No stored spell and no cast.
* The Shield reaction is §54. It is the same amulet, and it is not this damage transfer. `srd51.monster.shield_guardian` authors that reaction.
* Regeneration is §55 (`regain`), not this trait. `srd51.monster.shield_guardian` authors that trait. The fist and the rest of the stat block are authored on `shield_guardian.json`, outside this Bound trait.
* An amulet magic item. The spawn override is the link, not item UX.
* Same plane, the telepathic call, and the distance and direction the guardian knows. Those sentences stay in the Bound description. They are not this damage transfer.

## 51. Etherealness (monster@5 action `etherealness`)

SRD 5.1 Ghost Etherealness, the whole action. Verified against 5e-bits/5e-database commit a6212be (`src/2014/en/5e-SRD-Monsters.json`, index `ghost`), the source the in-repo monster table is reduced from. `srd51.monster.ghost` authors this action:

"Etherealness. The ghost enters the Ethereal Plane from the Material Plane, or vice versa. It is visible on the Material Plane while it is in the Border Ethereal, and vice versa, yet it can't affect or be affected by anything on the other plane."

It is an action. It is not Phase Spider Ethereal Jaunt (a bonus action, description only, no plane). It is not the succubus action, whose sentence is only "The fiend magically enters the Ethereal Plane from the Material Plane, or vice versa." That sentence has no Border and no affect rule, and this action does not implement it. It is not the Etherealness spell, Blink, or Forcecage.

```json
{ "id": "etherealness", "name": "Etherealness", "kind": "etherealness" }
```

| key | rule | loader error |
|---|---|---|
| (none) | id, name, kind, and an optional description. No save, no area, no target, no usage | `etherealness: unknown key '...'` / `etherealness needs a monster@5 file` / `etherealness: only valid on monsters` |

The action spends the action and toggles `Combatant::plane` between `Material` (the default) and `BorderEthereal`. A second use returns to Material. It names no creature. It is not a bonus action (`etherealness: an action`). A request that names another creature is `etherealness: no target`, and the action is not spent. Below monster@5 the loader says `etherealness needs a monster@5 file`. On a character it says `etherealness: only valid on monsters`. The built-in AI does not choose it.

What the sentence fixes:

* **Enters the Ethereal Plane from the Material Plane, or vice versa.** Two planes only. `Plane::Material` and `Plane::BorderEthereal`. The Ethereal Plane in this sentence is the Border Ethereal, because the next sentence is about being visible while in the Border Ethereal. Deep Ethereal is not a value.
* **Visible on the Material Plane while it is in the Border Ethereal, and vice versa.** Sight is unchanged. The creature does not gain Invisible. It is not hidden. `derive_sight` does not read `plane`. An area's geometry still contains it. It can still be seen.
* **Can't affect or be affected by anything on the other plane.** One predicate, `plane_affect_refusal`: empty when the two are the same creature or on the same plane. It is the admission check at the places that already decide a creature is affected:
  * A named attack, familiar attack, spiritual-weapon attack, or special melee attack (grapple or shove) is refused with `can't affect a creature on the other plane` before the action is spent and before any roll. Not a miss. An opportunity attack and a readied attack are not offered.
  * A cast's named target is refused the same way, before the action is spent. An area (`area != none`) skips a creature on the other plane: it is not in the affected set, so it makes no save and takes no damage from that cast. The cast is not refused. Same plane, including Border Ethereal with Border Ethereal, is a normal target.
  * An aura does not reach the other plane. `in_aura` is false, and `zone_row` returns before the damage die and the save.
  * A grapple is not established (`apply_sourced_condition` and `grapple`). The Grapple action is the refusal above, so the contest is not rolled.
  * A contain is `contain_refused`, so the save or the condition does not start. Ongoing effect damage (`deal_effect_damage`, including contain acid) does not roll while the source and the target are on different planes.

`Combat::hash` tag **0xE6** folds `plane` only while some combatant is not Material: count, then per such combatant in order the id and the plane byte. All Material hashes as before. No new `SIM_EVENTS` tag. The toggle emits the existing `ActionUsed`. Next free is **0xE8**. Replay re-runs the action. `FormStats` does not carry the plane; it stays on the creature. Shapechange is not this action.

Product calls, not decided here:

* **An effect already on a creature stays.** The sentence does not say that conditions, grapples, or contains end when the plane changes. A new one does not start across planes. Ongoing effect damage does not roll while the planes differ. Whether a grapple's restraint should drop is not decided here.
* **Help, the Heal action, and Stabilize** are not on the admission list above. They are not this slice.
* **Ethereal Sight** (60 feet into the other plane) is a different trait. This action does not change sight range.
* **Incorporeal Movement** is not this action. The creature does not move through creatures or objects.
* **The built-in AI** does not use the action. Whether it should is not decided here.

`srd51.monster.ghost` authors this action (`kind: etherealness`). Deep Ethereal is not a value. The built-in AI does not use it. Possession is §59. Ethereal Sight and Incorporeal Movement stay description only. Not full Ghost support. Hash 0xE6 only while some combatant is not Material. No new hash tag. Counts are 301 authored and 1 deferred.
Deferred, not this action:

* Possession is §59. `srd51.monster.ghost` authors it as a live `save_effect`. It is not succubus `charm_command`.
* Ethereal Sight. `srd51.monster.ghost` carries that sentence as a description-only trait. Sight range does not change.
* Incorporeal Movement. `srd51.monster.ghost` carries that sentence as a description-only trait. No pass-through and no end-of-turn force damage.
* Shapechange. Monster forms are §58. The 9th-level spell and Change Shape catalogs stay deferred.
* Phase Spider Ethereal Jaunt.
* The succubus Etherealness sentence. `srd51.monster.succubus` carries it as a description-only action and does not use this kind.
* The Etherealness spell, Blink, and Force Cage.

## 52. Visible figure (monster@5 action `illusory_appearance`)

SRD 5.1 Green Hag Illusory Appearance, the whole action. Verified against 5e-bits/5e-database commit a6212be (`src/2014/en/5e-SRD-Monsters.json`, index `green-hag`). `srd51.monster.green_hag` authors this action. The a6212be sentence:

"Illusory Appearance. The hag covers herself and anything she is wearing or carrying with a magical illusion that makes her look like another creature of her general size and humanoid shape. The illusion ends if the hag takes a bonus action to end it or if she dies.
The changes wrought by this effect fail to hold up to physical inspection. For example, the hag could appear to have smooth skin, but someone touching her would feel her rough flesh. Otherwise, a creature must take an action to visually inspect the illusion and succeed on a DC 20 Intelligence (Investigation) check to discern that the hag is disguised."

It is an action. It is not Shapechange, not `FormKind`, and not a change of size, creature type, attacks, kit, or name. "Humanoid shape" is a body plan (`FigureShape::Humanoid`). It is not `CreatureType::Humanoid`. Sea hag's action of the same name is a different sentence (an ugly creature, DC 16) and stays description-only on `sea_hag.json`. Disguise Self, Minor Illusion's "becomes faint," and the Invisibility spell's "as long as it is on the target's person" are not this action.

```json
{ "id": "illusory_appearance", "name": "Illusory Appearance", "kind": "illusory_appearance", "dc": 20 }
```

| key | rule | loader error |
|---|---|---|
| `dc` | integer 1..30. The Intelligence (Investigation) DC of `InspectFigure` | `illusory appearance: dc must be 1..30` |
| (none other) | id, name, kind, an optional description | `illusory appearance: unknown key '...'` / `illusory appearance needs a monster@5 file` / `illusory appearance: only valid on monsters` |

What the sentences fix:

* **Covers herself.** One figure on the user. `shape` is humanoid. `size` is a copy of her `Size` at the moment the action resolves. `Combatant::size` is not written. The action spends the action. A target is `illusory appearance: no target`, and the action is not spent.
* **Anything she is wearing or carrying.** At that same moment, `EncounterHooks::loadout_of` supplies `LoadoutView`: `main`, `off`, and `carried` instance ids (each instance once, sorted), and `armor_def`. No loadout hook: the covered set is empty and `armor_def` is 0. The record does not subscribe to `EquipOp`. A later change of the loadout does not edit the record. Pickup and drop are not given a result.
* **Bonus action to end it.** `CastSpell` of this action with `as_bonus_action` erases the figure. It spends the bonus action. It does not spend the action. Discernment is not erased.
* **If she dies.** `sweep_dead_figures` erases the figure when the bearer is dead. Hit points 0 with `dead` still false does not. Discernment is not erased.
* **Physical inspection.** `physical_mismatch(subject)` returns the figure beside the true size, creature type, and attack count, and the covered set. It does not write discernment. A melee hit, a grapple, and a shove do not call it.
* **Otherwise, an action to visually inspect.** `ActionKind::InspectFigure` spends the action. It is not `AbilityCheck`. The viewer must `sight` the subject with `can_see` and `Sense::Sight`, or the action is refused and not spent (`illusory appearance: cannot see the illusion`). No figure: `illusory appearance: no illusion`, not spent. The roll is Intelligence (Investigation) against the figure's `dc`. `CheckRolled` is the roll. Success adds one `(observer, subject)` row if that pair is absent. Failure does not remove a row. The figure stays up for every viewer, including one who succeeded. There is no foot range.

The built-in AI does not start the figure, end it, or inspect. `legal_actions` lists the start while no figure is up, the bonus-action end while one is up and the bonus action remains, and `InspectFigure` for each living subject the current actor can see.

`Combat::hash` tag **0xE7** folds while any figure or any discernment row exists: figure count, then each figure in vector order (bearer, instance, spell id, shape, size, dc, armor def, covered-item count, items), then discernment count, then each pair in vector order (observer, subject). `next_figure_instance` is not folded. No new `SIM_EVENTS` tag. Replay re-runs the actions. Next free is **0xE8**.

`Session::view` copies the figure onto `ActorView` after `copy_visual`. `kit`, `visual_kind`, `standin_bin`, and `name` stay the true form. `equip_layers` does not draw a covered instance. Worn armor has no quad. `illusion_discerned` is the camera viewer's row and does not change what is drawn.

### Product choices

These are not printed in the SRD sentence. Zach fixed them for this slice:

* **Repeat while disguised.** A start while that bearer already has a figure is `illusory appearance: already disguised`. The action is not spent.
* **Discernment persists.** The row is `(observer, subject)`, not the figure instance. Ending the figure, the bearer dying, or a later start does not clear it. A failed inspect does not clear it.
* **What the session may show.** Shape, size, and covered equipment. Body art stays the true form (Art HOLD).

### Not this action

* Invisible Passage. That action is §53. This action does not start it.
* Voluntary concentration end. That is `ActionKind::EndConcentration` (the Heal / AbilityCheck admission; SRD "at any time, no action required"). It is not this action.
* Passage's "wears or carries" reading. This action's covered set is the loadout at activation only.
* Shapechange. Monster forms are §58. The 9th-level spell and Change Shape catalogs stay deferred.
* Sea hag Illusory Appearance and `sea_hag.json`.
* `srd51.monster.green_hag` authors this action (`dc` 20). A start while a figure is up is refused and the action is not spent. Discernment persists. Body art stays the true form (Art HOLD; no art assets). Innate Spellcasting and Mimicry stay description only on that row. Counts are 204 authored and 6 deferred.
* Truesight and See Invisibility. The inspect uses the existing `sight` answer. Those calls stay open.

## 53. Invisible Passage (monster@5 action `invisible_passage`)

SRD 5.1 Green Hag Invisible Passage. Verified against 5e-bits/5e-database commit a6212be (`src/2014/en/5e-SRD-Monsters.json`, index `green-hag`). `srd51.monster.green_hag` authors this action. The equipment sentence and which magic tracks stay escalated on that row. Counts are 204 authored and 6 deferred.

"Invisible Passage. The hag magically turns invisible until she attacks or casts a spell, or until her concentration ends (as if concentrating on a spell). While invisible, she leaves no physical evidence of her passage, so she can be tracked only by magic. Any equipment she wears or carries is invisible with her."

It is an action. It is not `innate_invisibility` (§44: that trait does not end when the creature attacks or casts). It is not the Invisibility spell (touch, up to 1 hour, a spell slot, upcast, "as long as it is on the target's person"). It is not Greater Invisibility. Sprite, duergar, and will-o'-wisp invisibility stay description-only.

```json
{ "id": "invisible_passage", "name": "Invisible Passage", "kind": "invisible_passage" }
```

| key | rule | loader error |
|---|---|---|
| (none) | id, name, kind, an optional description | `invisible passage: unknown key '...'` / `invisible passage needs a monster@5 file` / `invisible passage: only valid on monsters` |

What the sentences fix:

* **An action.** `CastSpell` of this action spends the action. A target is `invisible passage: no target`, and the action is not spent. A bonus action is `invisible passage: an action`, and nothing is spent. The user is the target. The synthetic `SpellDef` is not a spell (`is_spell` false, not magical). The cast returns before `resolve_effect`, so this action does not count as casting a spell and does not end itself.
* **Turns invisible.** `Condition::Invisible` on the user, held by one effect of this action. A creature immune to Invisible spends the action and does not gain the effect or the concentration. `innate_invisible` is not set and is not cleared.
* **Until she attacks or casts a spell.** The effect's `ends_on` is attack and cast. The existing `end_on_own_action` path ends the effect, then concentration when nothing of that concentration remains. A miss is an attack. An opportunity attack is an attack.
* **Until her concentration ends (as if concentrating on a spell).** The effect is concentration. `concentration_spell` is this action. `ActionKind::EndConcentration` ends it and spends neither the action, the bonus action, nor the reaction. Damage, incapacitation, and death use the existing concentration breaks. No duration and no round timer.
* **One concentration channel.** Starting this action ends the user's current concentration first, then applies this one. That is the existing "as if concentrating on a spell" channel. A later concentration spell does the same in the other direction.
* **No physical evidence of her passage.** `track_evidence(subject, Physical)` is `None` while this action's effect is on that subject. It is not Hide, not Survival, and not surprise. When the effect is down, the answer is `Unanswered`. The engine does not say that tracks exist.
* **Tracked only by magic.** `track_evidence(subject, Magical)` is `Unanswered`. There is no magical-track query and no spell list.

The built-in AI does not use it. `legal_actions` lists the self cast. No new `Combat::hash` tag. The effect row is the existing effect fold. Replay re-runs the action and `EndConcentration`. Next free stays **0xE8**.

Dispel Magic is not in the sentence. The action has no spell level. A level of 0 would make the existing dispel path end it at any slot. That path skips this flag only. Other effects on the same creature are unchanged.

### Escalated

* **Equipment.** "Any equipment she wears or carries is invisible with her" is present tense. There is no per-item visibility consumer. The Invisible condition is the creature. This is not the Invisibility spell's "as long as it is on the target's person," and it does not subscribe to `EquipOp`.
* **Which magic tracks.** No existing query names a spell that tracks. Magical stays `Unanswered`.
* **A second use while it is already up.** The sentence does not say. This is not Illusory Appearance's product choice (a start while disguised is refused and the action is not spent). A second use is another start of this concentration: the previous one ends, this one applies, and the action is spent.

### Not this action

* Illusory Appearance (§52), including its three product choices. Body art stays the true form (Art HOLD).
* `innate_invisibility`, the Invisibility spell, and Greater Invisibility.
* Shapechange. Monster forms are §58. The 9th-level spell and Change Shape catalogs stay deferred.
* `srd51.monster.green_hag` authors this action. Innate Spellcasting and Mimicry stay description only.
* Hide, Survival, and surprise.

## 54. Shield (monster@5 reaction, bound wearer)

SRD 5.1 Shield Guardian, the Reactions entry only. Verified against 5e-bits/5e-database commit a6212be (`src/2014/en/5e-SRD-Monsters.json`, index `shield-guardian`). The entry is in `reactions`, not in `special_abilities`. The description:

"When a creature makes an attack against the wearer of the guardian's amulet, the guardian grants a +2 bonus to the wearer's AC if the guardian is within 5 feet of the wearer."

It is a reaction. The trigger is "makes an attack", before the attack roll is compared to AC. It is not "when the wearer is hit". The Shield spell is that later trigger (`BeingHit`), and its bonus is `reaction_ac_bonus` until the start of the caster's next turn. This reaction is not that spell. Parry is §80. A `being_hit` `ac_bonus` without `melee_only` and `requires_sight` stays uncompiled.

```json
{ "id": "shield", "name": "Shield", "window": { "kind": "ally_attacked" }, "effect": { "kind": "ac_bonus", "bonus": 2 } }
```

The window kind `ally_attacked` is the existing moment: an attack roll against the target is about to be made (`ReactionTrigger::AllyAttacked`, before `roll_d20`). The reactor is the guardian, not the wearer. The target of the window is the wearer. `attack_total` is 0. The roll has not been made.

| key | rule | loader error |
|---|---|---|
| `window.kind` | `ally_attacked`. A `being_hit` `ac_bonus` is Parry (§80) only when `melee_only` and `requires_sight` are both set. Any other window with `ac_bonus` stays uncompiled | listed unsupported, as before |
| `effect.bonus` | 2. The sentence's bonus | `shield: bonus must be 2` |
| bound trait | the creature has `bound` (`Combatant::bound.radius_ft` non-zero). monster@5 only. Not a character | `shield: needs the bound trait` / `shield reaction needs a monster@5 file` / `shield: only valid on monsters` |
| one | a second Shield reaction | `shield: a creature has one shield` |

What the sentence fixes:

* **When a creature makes an attack.** The window opens in `do_attack` after a total-cover refusal and after the duplicate redirect, beside the Protection poll, and before the d20. It does not open for an attack that never reaches the wearer. It follows the existing no-chaining rule (`may_open`).
* **Against the wearer of the guardian's amulet.** `Combatant::bound.wearer` is the attack's target. That is the §50 link. Spawn override `bound_wearer`. Not an item. Not a team check. An attack against anyone else does not offer it. The sentence does not exclude the guardian. The guardian's own attack against that wearer offers the reaction, including on the guardian's turn. A reaction can be taken on one's own turn.
* **Grants a +2 bonus to the wearer's AC.** `ReactionEffectKind::WearerAc` offers one `AcBonus` option, `ac_bonus` 2, `uses_reaction` true. Taking it adds 2 to `AttackContext::wearer_ac_bonus` for this attack only. The value is bounded to 2. A larger `ac_bonus` on the reaction row does not raise it. `evaluate_hit`, the Cutting Words DC, and a later `BeingHit` prompt all read `attack_target_ac`, which includes it. It is not written to `reaction_ac_bonus` and it does not emit `AcBonus`. A natural 20 still hits and is a critical hit. A natural 1 still misses. A total equal to the wearer's AC hits without the bonus and misses with it.
* **If the guardian is within 5 feet.** `sight_facts(guardian, wearer).distance_ft <= 5`. At 5 feet the reaction is offered. At 6 it is not. The bound radius (60) is not this distance. No sight hook: the distance is unknown, so it is not offered. This is not the `in_range` hook. `source: ally_within_5ft` stays uncompiled.
* **A reaction.** Optional. `Ask` may decline and keeps the reaction. `Auto` takes option 0 without seeing the roll (the BeingHit "only if it would turn the hit into a miss" rule does not apply). `Never` opens nothing. Taking it sets `reaction_used`. That clears at the start of the guardian's turn. `may_react` still requires the guardian alive, above 0 hit points, able to act, and not surprised. The built-in policy takes `AllyAttacked` option 0, so it spends this reaction. Eligible guardians are polled in the existing poll order until one grants the bonus. That stop is the product choice below, not this sentence.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The bonus is not stored. `reaction_used` is the existing spend. Replay re-runs the attack and the Ask decision. Next free stays **0xE8**. `FormStats` does not carry `bound`. Shapechange is not this reaction.

### Product choice

SRD 5.1 does not say what two monsters with this reaction do to one attack. The same-spell stacking rule does not settle it. Zach, via Producer, Nov 7: do not stack Shield bonuses. After one guardian grants +2, later guardians are not offered this reaction for that attack and do not spend it. If that guardian declines, the next eligible guardian is offered. The Shield bonus on one attack is 2 or 0. The only place that applies it is `wearer_shield_window`. This choice is not the SRD sentence.

Product calls, not decided here:

* **The sentence does not say "can".** The entry is the Reactions section, so it spends the reaction and it can be declined. A ruling that the bonus is mandatory whenever the guardian is within 5 feet and still has a reaction is not taken.
* **The reactor does not see the d20.** The sentence says "makes an attack", not "makes an attack roll" and not "when hit". `AttackRolled` is the later window.
* **No sight hook.** The reaction is not offered.

`srd51.monster.shield_guardian` authors this reaction (`ally_attacked`, `ac_bonus` 2) with the `bound` trait. The bonus is for the triggering attack only. A natural 20 still hits. Product choice, separate from the SRD sentence: after one guardian grants +2, later guardians are not offered and do not spend for that attack. A decline offers the next. The bonus is 2 or 0. The wearer is spawn override `bound_wearer`, not an amulet item. Spell Storing stays description only (HOLD). Same plane, the telepathic call, and the distance and direction stay descriptive on Bound. Regeneration is §55. Not full Shield Guardian support. No new hash tag. Counts are 301 authored and 1 deferred.
Deferred, not this reaction:

* Spell Storing. `srd51.monster.shield_guardian` carries the SRD sentences as a description-only trait. No stored spell and no cast.
* Regeneration is §55 (`regain`). It is not this reaction. `srd51.monster.shield_guardian` authors that trait.
* The rest of Bound (the telepathic call, the plane, the distance the guardian knows). Those sentences stay descriptive on the Bound trait.
* An amulet magic item. The spawn override is the link, not item UX.

## 55. Regain (monster@5 trait `regain`)

SRD 5.1 Shield Guardian Regeneration. Verified against 5e-bits/5e-database commit a6212be (`src/2014/en/5e-SRD-Monsters.json`, index `shield-guardian`, `special_abilities` name Regeneration). The mirror prints:

"The shield guardian regains 10 hit points at the start of its turn if it has at least 1 hit. point."

The period in "hit. point" is a mirror typo. The sentence is "at least 1 hit point." It is not troll Regeneration (§31). There is no damage-type list and no "dies only if it starts its turn with 0 hit points and doesn't regenerate."

```json
{ "id": "regeneration", "name": "Regeneration", "effect": { "kind": "regain", "amount": 10 } }
```

| key | rule | loader error |
|---|---|---|
| `amount` | integer 1..32767. The shield guardian is 10. Regained at the start of this creature's turn, capped at `effective_hp_max` | `regain: amount must be an integer 1..32767` |
| (none other) | id, name, kind, amount, an optional description. Not `regen` | `regain: unknown key '...'` / `regain needs a monster@5 file` / `regain: only valid on monsters` |

One trait per creature. An identical second declaration adds nothing. A different amount is `regain: a creature has one regain`. Below monster@5, or on a character, the loader says `regain needs a monster@5 file` or `regain: only valid on monsters`.

What the sentence fixes:

* **At the start of its turn.** `start_turn` of this creature only. Another creature's turn does not heal it.
* **10 hit points.** `heal_hp` of `amount`, then `commit_healing`. A `Healed` event is emitted when the regain is above 0. At the effective maximum there is no event and the hit points stay.
* **At least 1 hit point.** `hp >= 1`. Temporary hit points are not hit points. A creature at 1 regains. A creature at 0 does not.
* **Ordinary death at 0.** This trait does not set `regeneration` and does not set `regen_down`. A monster with no death saves that drops to 0 dies on the existing path. A dead creature stays dead. A troll with `regen` still waits at 0 and stands on a clear turn.

Nothing authors `regen` (§31) and `regain` on the same creature. The loader does not refuse the pair. If both were set, both would apply at the start of that creature's turn. Authors should not combine them.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. `regain` is static. Hit points and `Healed` are already hashed. Next free stays **0xE8**. Replay re-runs the turn. `FormStats` does not carry it. Shapechange is not this trait.

`srd51.monster.shield_guardian` authors this trait (`amount` 10). The a6212be mirror prints "1 hit. point."; that period is a mirror typo. The authored sentence is "at least 1 hit point." Oni prints the same one-sentence shape and is not authored here. Vampire spawn is not this sentence. Spell Storing is not this trait. It stays description only (HOLD) on the shield guardian row. Not full Shield Guardian support. No new hash tag. Counts are 301 authored and 1 deferred.
## 56. Healing Touch (monster@5 action `healing_touch`)

SRD 5.1 unicorn Healing Touch. Verified against 5e-bits/5e-database commit a6212be (`src/2014/en/5e-SRD-Monsters.json`, index `unicorn`, `actions` entry Healing Touch). The description:

"The unicorn touches another creature with its horn. The target magically regains 11 (2d8 + 2) hit points. In addition, the touch removes all diseases and neutralizes all poisons afflicting the target."

`usage` is `{ "type": "per day", "times": 3 }`. The entry has no attack bonus and no damage array. It is an action. The Horn attack is a different entry (melee, +7, reach 5 ft., 1d8+4 piercing). Legendary Heal Self is a different sentence and stays held.

```json
{ "id": "healing_touch", "name": "Healing Touch", "kind": "healing_touch" }
```

| key | rule | loader error |
|---|---|---|
| (none) | id, name, kind, and an optional description. The dice are 2d8+2. The uses are 3, long rest. The range is 5 ft. | `healing touch: unknown key '...'` / `healing touch needs a monster@5 file` / `healing touch: only valid on monsters` |
| one | a second Healing Touch action | `healing touch: a creature has one` |

What the sentence fixes, on this action only:

* **Another creature.** The user is refused (`healing touch: another creature`). The action is not spent. Legendary Heal Self is not this action.
* **Touches.** `target_within_5ft`. At 5 feet the touch resolves. Past 5 feet it is `healing touch: touch range`, and the action is not spent. Total cover is the existing cover refusal. A creature on the other plane is the existing plane refusal. A dead creature is `bad target`.
* **11 (2d8 + 2).** `SpellDef::dice` is `{2, 8, 2}`. The roll is that dice. Beacon of Hope's `heal_maximum` takes the maximum and draws no die, the same way other healing dice do. The amount goes through `heal_hp` and `commit_healing`. The result caps at `effective_hp_max` as it is when the heal happens, before the disease cure raises a reduced maximum. `NoHealing` and `no_regain_hp` heal 0 and still emit `Healed`. Temporary hit points are not hit points and are not spent by the heal. A creature healed from 0 follows that path (death saves reset, Unconscious ends, Prone stays). The heal is not a spell slot and does not add a spellcasting modifier.
* **3/Day.** `usage_kind` 2, three uses, `FeatureRecharge::LongRest`. `Combat::create` registers the row. A fourth use is `no uses left` and does not spend the action. A short rest does not refill it. A long rest does.
* **Removes all diseases** that the engine stores. Every `Disease` row on the target is cured with `cure_disease_at` (§36): that row's hit point maximum comes back, and the row's condition ends only when no other disease and no tracked effect still applies it. Current hit points do not rise when the maximum does. A disease row on a different creature stays.
* **Neutralizes all poisons** the engine stores. After the disease cure, every tracked effect on the target whose condition is Poisoned, or whose `also` is Poisoned, ends. Then the Poisoned bit ends if it is still set. A frightened effect, a poison resistance modifier, and a save advantage against Poisoned stay. This action does not grant Protection from Poison's resistance or its save advantage.

The heal runs first, then the disease cure, then the Poisoned end. `NoHealing` does not skip the cure. The built-in AI does not use the action. `legal_actions` lists every other living creature the range hook accepts, including a foe. Self is not listed.

No new `Combat::hash` tag and no new `SIM_EVENTS` tag. The dice and the three uses are static. Hit points, `Healed`, `FeatureUses`, disease rows (0xE3), and the Poisoned bit are already hashed. Next free stays **0xE8**. Replay re-runs the action. `FormStats` does not carry the action. Shapechange is not this action. The Horn attack is a separate weapon attack and is not rewritten.

### Run 2, not this action

* Mummy rot. It is not a `Disease` row. `curse` is still only `no_regain_hp`.
* Lycanthropy.
* A poison that is not the one `Condition::Poisoned` bit. Two `until_cured` poisons still share that bit.
* A general cure for Lesser Restoration, Lay on Hands, or Greater Restoration. They do not call this cure. Lesser Restoration still ends one listed condition and does not cure a bite disease. Lay on Hands still does not spend 5 points to cure a disease or neutralize a poison. Greater Restoration's hit point maximum option still clears Life Drain only.
* Legendary actions, including Heal Self. Spell Storing. `unicorn.json`.

`srd51.monster.unicorn` authors this action. Legendary Heal Self stays description only: this action cannot target the user. Counts are 301 authored and 1 deferred.
## 57. Legendary actions (monster@7)

A monster@7 file may declare `legendary_actions_per_round` (1-5) and `legendary_actions`. Each option has `id`, `name`, `cost` (1-3, default 1, at most the pool), `description`, and exactly one of `use` or `effect`. On a file that declared monster@1 through monster@6 the same array stays descriptive: the loader ignores an entry that has neither `use` nor `effect`, and a mechanical entry is a load error. The pool starts full (`la_cur` = `la_max`) and is not `Combatant::legendary_pool` (that pool is Legendary Resistance).

`use` is one of:

| key | meaning |
|---|---|
| `attack` | one weapon attack id in `actions[]`, never Multiattack. Does not spend that action. |
| `action` | one non-weapon action id. Does not spend that action's usage or recharge. |
| `check` | `"perception"` only. Takes no creature targets. |
| `move` | `"half_speed"` or `"speed"`. Optional `no_opportunity_attacks` (default false). Takes no creature targets. |
| `spell` | a spell this creature knows. Casting time must be 1 action. A bonus-action or reaction spell is a load error and a validator error, and `legal_actions` does not list it. The slot is spent as a normal cast. The bonus-action spell rule is not applied. |

`effect` is an inline monster action body. The loader compiles only `save_effect`, `attack_effect`, `area_effect`, and `healing_touch`. Any other kind, including a modifier-only body, is a load error and is not approximated. `healing_touch` still cannot target the user.

A legendary move with `alt_to` 0 is a walk. The allowance is `modified_speed`, or half of that when the option says `half_speed`. The path is the ordinary walk path to the logged destination. Other creatures are obstacles. The price is the sum of those step costs. It does not use a fly, climb, swim, or burrow mode, it does not add the prone crawl multiplier, and it does not squeeze. A frightened creature cannot end closer to the source of its fear. Unless the option sets `no_opportunity_attacks`, each step that leaves a hostile's reach can provoke, and an interrupt stops on the last tile kept. A zone the path enters or leaves is entered or left on that step. That request leaves `alt_to` and `move_mode` at 0, so its events and hashes match a walk from before altitude was offered here.

A legendary move is either that walk or a vertical change, never both. `ActionRequest::alt_to` non-zero changes altitude on the creature's current tile, and `to` must be that tile (`alt_to: a vertical move is a Step to the mover's own tile`). SRD 5.1 "up to its speed" and Wing Attack's "fly up to half its flying speed" allow a combined move. A plain `use.move` stays walk-only or vertical-only (no authored flyer uses it). Wing Attack's flight (Phase 1.2b) is the combined move: an `effect` option with `then_fly` `half_fly_speed` (`LegendaryOption::then_fly_half`). The request opts in with `move_mode` 1; `move_mode` 0 declines, and that request, its events and its hashes are the pre-1.2b Wing Attack. Every `legal_actions` row and the built-in policy decline. The effect resolves first. Then the horizontal leg is the ordinary legendary path to `to` at the current height, walked tile by tile with the same per-tile opportunity attacks, interrupts and zone membership as a legendary walk. Then `alt_to` on the tile reached is the vertical resolution above, measured from the altitude the horizontal leg leaves the creature at: an airborne step re-bases `alt_ft` to the destination ground (a hill raises abs height and lowers `alt_ft`; a ledge drop keeps a flyer up), so a drop that would end below that ground is refused up front with `alt_to: cannot go below the ground`. The whole flight is one `AltitudeChanged` (cause `kAltMove`) carrying the net `alt_ft`, not one for the re-base and one for the change (a flight whose net change is zero emits none). The vertical leg is the same `resolve_vertical` change (fly only: `legendary flight: fly only`; `AltitudeChanged` cause `kAltMove`; it opens a LeavingReach window like any rise and does not retile zones). An interrupt on the horizontal leg keeps the last tile and skips the vertical change. The budget is half the modified FLY speed (`mode_speed` fly / 2; fly 60 gives 30, fly 80 gives 40), never `half_speed` (half the walk speed) and never the walk-derived legendary allowance, which is unchanged for `use.move`. Refusals, all before the effect resolves: `bad move_mode`, `no such speed`, `cannot fly while prone`, `not enough movement`, `legendary flight exceeds half its flying speed`, `legendary flight: no movement`, `alt_to: cannot go below the ground`, `frightened: cannot move closer to the source`, `legendary move destination unreachable`. Logged as `move_ft` (total), `move_mode` 1 (0xC3) and `alt_to` (0xD7), each folded only when non-zero; `then_fly_half` is static content and is not hashed. No new field, EventKind, ActionKind or hash tag. Schema stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). Replay re-derives the horizontal path from the logged destination. The tarrasque (SRD 5.1 p.351) and the vampire (p.353) are not given a flyer path. No ledger count or partial flag changes: the 20 dragons stay partial for their other rows (lair actions, Frightful Presence model limitation, the description-only breaths and Change Shape). The tarrasque (SRD 5.1 p.351, "moves up to half its speed"; authored, walk 40, no fly) and the vampire (p.353, "moves up to its speed without provoking opportunity attacks"; not authored) are not given a flyer path. No authored flyer uses this path.

There is no altitude ceiling. SRD 5.1 prints none. `alt_ft` stacks across moves, as repeated Steps do. Each legendary vertical move is capped at the lesser of the mode's modified speed (`mode_speed`) and the legendary allowance. The allowance is `modified_speed` of the walk speed, or half of that when the option says `half_speed`. Walk 40 and fly 80 can rise 40 ft on `speed`, or 20 ft on `half_speed`. A walk speed of 0 cannot rise. A cost above the mode speed is `not enough movement`. A cost above the allowance is `legendary move exceeds speed`. A legendary action is not the current turn, so this does not read `TurnBudget::movement_ft`. `mode_speed` is what `move_allowance` equals at the start of the creature's own turn, before any of that turn's movement is spent.

The change is otherwise the Step `alt_to` resolution (COVERAGE §11.7–11.8): a multiple of 5 ft; fly (`move_mode` 1) when the creature has a fly speed and is not prone; otherwise the same climb-wall, burrow, and water branches and the same clamp. The cost is the absolute clamped change in feet, doubled when that Step would double it. Sim refusals: `alt_to: multiple of 5 ft`, `cannot fly while prone`, `alt_to: needs flight or climbable terrain`, `alt_to: cannot burrow here`, `alt_to: cannot go below the ground`, `alt_to: no altitude change`. Rules also refuses `alt_to: legendary move only` when the field is set on an option that is not `use.move`, `no such speed`, and `bad move_mode`. `cannot fly while prone`, `not enough movement`, and `legendary move exceeds speed` are checked in both layers. Absolute height stays `Combat::abs_height_ft`: the footprint's ground (elevation × 5 on a chunk@3 map, 0 on a flat map) plus `alt_ft`. Flyby skips the opportunity attack on a fly leave (`move_mode` 1, including this vertical leave), as it does for a Step. `no_opportunity_attacks` skips that window. A walk, climb, swim, or burrow leave still provokes unless that flag is set. A vertical change does not retile zones; zones cover every altitude, and a Step vertical move does not emit zone membership either. The signal is the existing `AltitudeChanged` with cause `kAltMove`. `log_hash` folds `alt_to` under 0xD7 and `move_mode` under 0xC3 only when non-zero. No new tag. Schema stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). Callers set `request.alt_to` and `to` to the creature's tile on a `LegendaryAction` whose option is `use.move`.

Legendary Resistance is unchanged: a failed save still spends `Combatant::legendary_pool` automatically (product choice M4). That is not a legendary action.

A legendary `use.attack` uses the target refusals in §33, including the Sanctuary ward. A legendary `effect` of kind `save_effect` may apply untimed prone (§61). Wing Attack's optional flight is `then_fly` (§57, §61).

`Combat::hash` tag **0xE8** folds the live pool and the open window while some creature has `la_max > 0`, and appends a Polymorph-suspended pool (saved `la_max`, `la_cur`, option identity, and `legendary_pool`) only when `la_suspended` is set. That flag is set only when the creature had a pool, an option, or Legendary Resistance, so a Polymorph with none of those emits no 0xE8. `log_hash` tag **0xE9** folds a `LegendaryAction` creature-target list only. §58 claims 0xEA while a Moonbeam form lock is set. §59 claims 0xEB while a possession link exists. 0xEC is creature lights (§84). 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). Initiative count 20, lair loses ties, is an engine convention (lair-hooks contract v0.1), not SRD 5.1 text. monster@7 carries no lair key.

## 58. Shapechanger forms (live)

SRD 5.1 Shapechanger, the "statistics are the same except …" family, and Change Shape actions with that same sentence (the oni). Not the 9th-level Shapechange spell. Change Shape that replaces AC, movement, Strength, Dexterity, and actions from a challenge-rating catalog is §60. The lycanthrope, succubus, oni, night hag, and mimic JSON in `srd51.core` author these keys. Couatl Change Shape is the MERGE feature in §60, not these keys. This section is the engine the lycanthrope, succubus, oni, night hag, and mimic files use.

The kind is the existing `FormKind::Shapechanger`. There is no new `FormKind`, `ActionKind`, or `EventKind`. §58 did not change `kSimEventSchemaVersion` (it was 13 when §58 shipped). §59 sets that constant to 14, and `event_stream_version` returns 14 only for a stream that contains kinds 55 or 56. The new keys are in place on common@2 `shapechanger_effect` / `shapechanger_form`. A file older than monster@5, and every character file, keeps the old key set: naming a new key is `<key> needs a monster@5 file`. A monster@4 form speed may still name `walk`. `fly`, `swim`, `climb`, `burrow`, and `hover` on that object are `speed.<key> needs a monster@5 file`. Before this, a monster@4 or character file that named one of those keys loaded and the key was ignored. No file in this repo named one.

```json
{ "kind": "shapechanger", "cost": "action", "trait": true,
  "true_form": { "actions": ["multiattack", "spear"], "traits": ["shapechanger", "keen_hearing_and_smell"] },
  "forms": [
    { "id": "hybrid", "name": "Hybrid", "armor_class": 12,
      "actions": ["multiattack_hybrid", "bite", "claws"] },
    { "id": "wolf", "name": "Wolf", "armor_class": 12, "speed": { "walk": 40 },
      "actions": ["bite"] } ] }
```

| key | rule | loader error |
|---|---|---|
| `trait` | bool, default true. true requires and sets the creature fact `shapechanger`. false does neither (the oni). Moonbeam disadvantage and the Polymorph refusal read only `Combatant::shapechanger` | `trait needs a monster@5 file` / `shapechanger bad trait` / `shapechanger trait requires shapechanger: true` |
| `true_form.actions` | ids of this document's `actions[]`, or a multiattack option id. Omitted = all. Ids not listed are dropped from attacks, multiattacks, and triggers at spawn. Revert restores that saved subset | `true_form needs a monster@5 file` / `shapechanger true_form names unknown action '<id>'` |
| `true_form.traits` | ids of this document's `traits[]` or `features[]`. Omitted = all. Same spawn drop, for triggers whose owner is that trait | `shapechanger true_form names unknown trait '<id>'` |
| form `speed` | walk, fly, swim, climb, burrow, hover. A present key overrides that speed. 0 removes it. An omitted key keeps the true form's value | `shapechanger bad speed.<key>` / `speed.<key> needs a monster@5 file` |
| form `actions` | subset of the same ids as `true_form.actions`. Omitted = all. `build_form` starts from the archetype's full block, so a form can regain an attack the true form lacks | `shapechanger form '<id>' names unknown action '<id>'` |
| form `traits` | subset of trait ids. Triggers carry `Trigger::owner_id = spell_id_of(<owner>)`. A blocked owner is dropped. The list gates triggers only: `roll_traits`, `keen_senses`, regeneration, and reactions are not filtered, and the loader still accepts any trait id | `traits needs a monster@5 file` / `shapechanger form '<id>' names unknown trait '<id>'` |
| form `senses` | `darkvision`, `blindsight`, `tremorsense`, `truesight`. A present key overrides. 0 removes it. An omitted sense is kept. `put_stats` writes senses only when `FormStats::set_senses` is set, so Wild Shape and Polymorph do not | `senses needs a monster@5 file` / `shapechanger bad senses.<key>` |
| form `weapon_dice_multiplier` | integer 1..4. Replaces the monster's `weapon_dice_multiplier` for weapon attacks whose printed count divides that monster multiplier (`Attack::weapon_dice_base`). Natural attacks are not scaled. Revert and death restore the true form's dice | `weapon_dice_multiplier needs a monster@5 file` / `shapechanger bad weapon_dice_multiplier` |

What the sentences fix:

* **Statistics are the same** except the keys the form lists. Abilities, saves, skills, resistances, the legendary pool, and `la_*` stay. One hit-point pool: damage in a form is still there after the revert.
* **Speed.** A succubus humanoid form sets `fly: 0`. A werebear form sets climb. An imp-style raven form sets fly. Revert restores the true speeds.
* **Form-only attacks.** The true form lists the attacks it has. A hybrid lists bite and claws. The wolf lists bite. The true form does not have bite.
* **Form-only traits.** Charge and Pounce are triggers owned by those traits. They are on the creature only in a form that lists them. `traits[]` drops those triggers by `owner_id` and nothing else.
* **Senses.** Darkvision that the stat block prints for one form is that form's `senses` override.
* **One action to change from one form to another** of the same feature. `UseFeature` emits `Reverted` with b = 3, then `Transformed`. Naming the form the creature is already in is refused (`already in that form`) and spends nothing. A different feature, Wild Shape, or Polymorph is still `already transformed`.
* **The glaive shrinks.** The oni's Small or Medium form sets `weapon_dice_multiplier: 1` (2d10 becomes 1d10). Death reverts first, so the glaive is 2d10 again.
* **Change Shape without the shapechanger tag.** `trait: false`. No Moonbeam disadvantage and no Polymorph refusal.
* **Moonbeam.** A shapechanger makes the save at disadvantage, as before. A failed save adds that zone to `form_lock_zones` (sorted, one entry per zone) whether or not the creature is already in its true form. `Reverted` reason 6 is emitted only when it was in a Shapechanger form. The creature stays locked while it is still inside any of those zones. `UseFeature` of a form is refused with `can't assume a different form until you leave the light` while `zone_contains` says it is still inside one of them (no hook: the lock stands). Leaving a zone, or that zone ending, drops only that zone. Death clears the set. `end_summon` clears that creature's set the same way: a removed summon cannot leave the light, and keeping the lock would fold 0xEA until the zone ends. Another creature's lock is left as it is.
* **It reverts if it dies.** Unchanged: `Reverted` b = 4 before `CombatantDied`.
* **A bigger form must fit.** Unchanged: the action is not spent.

`Combat::hash` tag **0xEA** folds only while some `form_lock_zones` is not empty: a u32 count of locked combatants, then per such combatant in `combatants` order the u32 id, the u32 zone count, and those zone ids in ascending order. B1-B6 claim no tag. The form state is already in 0xAF. `log_hash` is unchanged (0xBD already folds `form_archetype`). Possession (§59) claims **0xEB**. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). The pins 0x40c5e7a2531bae06 (seed 11) and 0x67bca9677135717d (seed 4) are not re-pinned. The built-in AI never uses a Shapechanger feature (`driver.cpp`, the spawn form is kept). `end_summon` still clears that summon's `form_lock_zones` after any possession link on it has ended.

Recorded, not changed (G16): Polymorph refuses a creature with the shapechanger fact outright. The SRD says a shapechanger automatically succeeds on the save. Polymorph is 4th level and is not in the pack, so this step does not change that refusal.

Deferred, not this section:

* The 9th-level Shapechange spell, True Polymorph, and Polymorph content. Spell levels 4-9 stay held.
* Change Shape for the deva is authored description-only (kind special, no effect; not these keys). Dragon Change Shape is §92, not these keys. The couatl MERGE engine is §60, and `srd51.monster.couatl` is live. Printed to-hit has no proficiency term.
* The vampire, in bat and mist form. No sunlight gate and no running water.
* The mimic authors one generic object form with id `object` and the same statistics (CONTENT_CONVENTIONS §58). Arbitrary objects and their appearances are not modelled. Adhesive, False Appearance, Grappler, and the Pseudopod adhesive clause stay description only, so the mimic stays partial. The doppelganger is authored as a partial (mimic/doppelganger batch): Shapechanger stays description only because "a humanoid it has seen" is not a fixed form list, and Ambusher and Read Thoughts remain description only.
* The imp and the quasit are in the pack. Shapechanger is this kind with `shapechanger: true` (the type line has the tag). Forms change speed only. The imp's Invisibility is live through `invisible_passage` (imp.json; the kind ends on an attack, a cast, or concentration end, and equipment invisibility is not per-item). The quasit's Invisibility stays description only (quasit.json; Invisible Passage does not end when the quasit uses Scare). The couatl MERGE engine is not this sentence. `srd51.monster.night_hag` is in the pack: Change Shape is this kind with `trait: false`, and the humanoid forms drop the claws.
* The lycanthropy curse on a bite.
* AI form choice.
* A form that gains a weapon attack the loadout has not linked. `align_loadout_attacks` still stores that fresh row with a word-matched weapon link, `WeaponUse::TwoHands` for every versatile weapon, and hit and damage adjusts of 0. Calibrating it the way `build_loadout` does cannot match SRD 5.1 Versatile, so the code is unchanged. The gap is the appendix in `docs/ARCHITECTURE.md` (shapechanger loadout gap). `build_loadout` itself matches `two_handed_grip` by attack id (§3.3).

### Form art

Stand-in kits for a live Shapechanger form use the directory slug `{creature}-{form}-form` under `content/art/monster_standins/srd/`. `{creature}` is `monster_art_dir` of the monster id (`werewolf`, `succubus-incubus`). `{form}` is the content form `id` with underscores written as hyphens. A werewolf in hybrid form looks up `werewolf-hybrid-form`. A succubus in the small humanoid form looks up `succubus-incubus-small-humanoid-form`.

The renderer reads `Combat::current_shape_id` each frame. That accessor returns the content `Shape::id` while a fixed Shapechanger form is worn. Wild Shape, Polymorph, and Change Shape MERGE keep the current kit. For a Change Shape pool form, `current_shape_id` returns the form's archetype id; the kit lookup ignores that string and stays on the current kit. The lookup does not follow `Transformed` or `Reverted` events.

When `srd/{creature}-{form}-form/{bin}/` is missing, the lookup falls back to the base creature kit `srd/{creature}/{bin}/`, then to the shared bin kit. No active form uses that same base kit. Form art files themselves land in separate art PRs.

### Form tags

The SRD prints a form restriction once, as a parenthetical on the heading. Write that tag once.

* When `name` is the full heading, the tag stays in `name` and `description` is the sentence after it. Werewolf Multiattack is this case. `name` is `Multiattack (Humanoid or Hybrid Form Only)`. `description` is `The werewolf makes two attacks: one with its bite and one with its claws or spear.` That is the SRD 5.1 print. Do not copy the tag into `description`.
* When `name` is the bare attack (`Bite`, `Claws`, `Spear`, `Spear (two hands)`, `Spear (thrown)`), `description` starts with the heading, tag included. Werewolf `spear`, `spear_two_handed`, and `spear_thrown` each start `Spear (Humanoid Form Only).` Bite and claws already start with theirs. No other lycanthrope or shapechanger in that set has a spear.
* A Multiattack whose `name` stays `Multiattack` keeps the form note in `description` (wererat, wereboar, weretiger, werebear). That note is not repeated in `name`.

The werewolf humanoid form takes that Multiattack as two spear attacks. The authored options are `spear_x2`, `spear_two_handed_x2`, and `spear_thrown_x2`, one option per existing spear row. A single option does not mix those grips. The hybrid is one bite and one claws, `bite_claws` or `claws_bite`. The SRD gives no order. The wolf form is not in the Multiattack heading, so it has none.

### Form AC and worn armor

`recompute_derived` writes `Combatant::ac` only while `form == None`. A Shapechanger form's `armor_class`, a Wild Shape beast's AC, and a Polymorph beast's AC all stand. Worn armor is not written over them. Revert puts the saved true-form AC back. A recompute after that, once `form` is None, applies the worn armor again. The same guard is the shapechanger n9 case. It is not a new mechanic and it claims no hash byte.

Wild Shape gear is merged: worn armor does not apply to the beast's AC. That is the engine's model. SRD 5.1 lets the druid choose whether equipment falls to the ground, merges into the new form, or is worn by it. That choice is not modeled yet.

A gear AC change made while the form is up is not applied on revert. `base.ac` is still the AC from the transform, and revert does not recompute when `DeriveInputs` did not change. No pack shapechanger carries a shield. That recompute is not this section.

## 59. Possession (engine)

SRD 5.1 Ghost, Possession. `srd51.monster.ghost` authors this action (`possess: true`, Recharge 6, one humanoid the ghost can see within 5 feet, DC 13 Charisma, `immune_on_success` 24 hours `same_source`). This section is the engine that action uses.

The link is `Combatant::possessing` (the body) and `Combatant::possessed_by` (the ghost). The body's Int, Wis, Cha, save proficiencies, skill proficiencies, and condition immunities are saved on `possession_overlay` and replaced: the ghost's Int, Wis and Cha, no proficiencies, and immunity to charmed and frightened. The overlay is not `FormStats`. `apply_form` and `revert_form` re-apply it. `end_summon` ends a link on that summon first, then clears `form_lock_zones` as it does today.

`turn_body` is the creature whose action, bonus action, movement and budget the current initiative slot spends. It is the body when the slot holder is possessing, and the slot holder otherwise. `current_actor` stays the slot. The body's own slot has an empty budget. Its `EndTurn` is the only legal request, and it is the only place the body's end-of-turn effects run. The possessor's `EndTurn` stays `actor` = the possessor. `ActionKind::Revert` on the possessor ends the link (reason 2) and does not add an ActionKind. It spends the possessor's own bonus action. When the body cannot act (stunned, paralyzed, unconscious, or otherwise `can_act` false), that Revert is still legal: the ghost takes the bonus action, not the body.

A possessed body has no Incapacitated bit (`can_act` stays open so the ghost can spend the body's actions). `counts_as_incapacitated` is that bit or `possessed_by != 0`. It is what Pack Tactics, the hostile-within-5-ft ranged penalty, the grapple drop, and the incapacitated target gate read. Host spells (`SpellDef::is_spell`, and an id with no spell definition) are refused with `possessed: the body's spells are not available`. A non-spell action is a statistic of the body (SRD 5.1: the ghost "otherwise uses the possessed target's statistics") and is not refused for possession. Class-feature save actions are not statistics the ghost gains. Turn Undead and Turn the Unholy are class features: the loader records each synthetic spell id on `possession_blocked_features` next to the feature index, and `CastSpell` refuses that id with `possessed: class features are not available`. The same list still refuses class and background `UseFeature` ids, and the proficiency-granting race traits `dwarven_combat_training`, `elf_weapon_training`, and `stonecunning` (that list is the named table in `content.cpp`; a renamed trait is not on it). A character file that omits `origin` is class, so every feature in the class-level files is blocked, including a racial activated trait that was not tagged `origin: race`.

Class-origin numbers baked at load are removed for the link and restored at the end: Extra Attack (`attacks_per_action`), Jack of All Trades (`half_proficiency`), Danger Sense (`save_advantages`), Cunning Action and the other `bonus_action_grant`s, Sneak Attack and other class `on_event` triggers, Martial Arts / Flurry of Blows / Frenzy bonus attacks, Fighting Style `damage_bonus`, thieves' tools, Unarmored Defense (only when the printed AC is exactly 10 + Dex + Con, or 10 + Dex + Wis, plus 2 with a barbarian's shield), Fast Movement (+10 while not in heavy armor), Unarmored Movement (the SRD monk table), and the martial-arts die on an unarmed strike (back to 1 + Str). Each of those is checked against the printed number. If the check fails, the host is `possession_unsupported` and `begin_possession` refuses it. It is not approximated.

These class features are saved at the link and restored at the end, and they are off while the body is possessed: Evasion, Reckless Attack (`reckless_attack`), Archery and any other `attack_bonus`, Improved Critical (`crit_min`), Great Weapon Fighting, Sculpt Spells, Metamagic's known options, Disciple of Life (`heal_bonus`), Agonizing Blast and Repelling Blast (`spell_mods`), class reactions (Deflect Missiles, Uncanny Dodge, Cutting Words), and Second-Story Work's climb speed. A monster has no class base, so `apply_class_strip` does not replace its reactions. A printed monster reaction the loader compiles stays on the body and is still offered (Design N15). Draconic Resilience puts AC back to 10 + Dex when that is the printed value. Its hit points are a maximum only: at the link the maximum drops by 1 per sorcerer level and current HP is capped at the new maximum, and at the end the maximum rises and current HP is left as it is. A body at 0 HP stays at 0. The link does not drop a living body to 0. A split that does not match the printed number refuses the host. The reason is `possessed: unsupported host: <feature>`. Draconic Resilience does not refuse a host for its current HP.

AC, speed, and per-attack to-hit and damage are class deltas applied to the live numbers, not a snapshot from load or from the link. An equip before the link is still there after the strip. An equip during the link does not bring Unarmored Defense, Draconic AC, or Dueling back, and that equip is still there when the link ends. `recompute_derived` subtracts the same deltas while `possessed_by != 0`.

A class or background feature the body had already turned on (Rage, Sacred Weapon) is suspended for the link and resumed at the end if it is still in duration. A suspended Rage still has its end-early check (a turn with no attack and no damage taken) while the link lasts, so it can expire before the end and is not resumed. `UseFeature` still refuses a new use.

Activated class features are already refused by `UseFeature`: Rage, Sacred Weapon, Second Wind, Action Surge, Lay on Hands, Preserve Life, Wild Shape, Bardic Inspiration, and Font of Magic. Host spells stay unavailable, so Circle Spells, Bonus Cantrip, and Pact of the Tome do not cast. Shield, Counterspell, and Hellish Rebuke are not offered. That reaction-spell gate is possession, not `is_spell`: `spell_reaction_options` returns nothing while `possessed_by != 0`. A printed reaction is a `reactions[]` row and is not that gate. Armor of Shadows keeps the baked 13 + Dex. That invocation is Mage Armor already in force, a spell effect, not a class number being used. Expertise and other skill numbers sit on the proficiency mask, which the overlay clears. Bonus proficiencies are armor and weapon lists; armor is non-proficient while possessed regardless of the list. Divine Health is not modelled for paladins. Slow Fall is not modelled. Thieves' Cant, Druidic, and Dragon Ancestor are not combat statistics.

A weapon attack whose `pb_in_to_hit` is -1 (no `derive: true` source; the goblin and `fighter_1`) is refused, including an opportunity attack and a readied attack, which are not offered. A derived attack, including a natural weapon, drops that many points of proficiency bonus (D12). `effective_attack` zeroes `pb_in_to_hit` after the subtraction.

`side_of` is `team`, or the possessor's team while the creature is a possessed body. The 29 hostility comparisons in `encounter.cpp`, `Combat::hostile`, `Combat::ally_near`, and the three AI `team` reads in `driver.cpp` use it. The win check, visibility, and `Combat::hash`'s team byte stay on raw `team`. A possessed creature does not count as conscious for its own team (D7).

Armor non-proficiency (SRD p.62) is enforced only while `possessed_by != 0`. While the link lasts, every worn armor and every worn shield is non-proficient, whatever the host's `armor_proficiencies` list says. The ghost does not gain the target's proficiencies. Unpossessed fights do not read `worn_armor` or `worn_shield`. Worn pieces come from equipment entries with `equipped: true`, using the item's `category` and `armor_category`. A monster whose equipment did not resolve falls back to `armor_class.note` (for example "chain shirt, shield" or "splint"). "natural armor" names no worn piece. The effect is disadvantage on Strength and Dexterity attack rolls, saves, and ability checks, and the cast refusal "can't cast spells in armor you aren't proficient with". That refusal is spells only (`is_spell`, or an id with no spell definition). A non-spell save action is not refused for the armor. For a spell, the armor sentence is reported before "body's spells are not available", so it is the one a possessed armored caster sees.

A possessing ghost has no tile in occupancy, areas, cover, or sight. Turn Undead is the exception: the ghost is perceived through the body's senses. When the link ends, sim places the ghost in the nearest unoccupied space within 5 feet of the body, then the nearest space at any distance (D11, an engine convention). A summon that is the possessor is not placed (`end_summon` removes it).

`Combat::hash` **0xEB** folds only while a link exists: the possessor, the body, and the overlay's saved mental block. `class_live` and the load-time class snapshot are not in that fold. `Combat::hash` never folds AC, attacks, or speed. `class_live` is captured deterministically at the link (kind 55 is in the hashed stream), and replay re-derives it. Kinds 55 `Possessed` and 56 `PossessionEnded` use the existing rules-event fields. `event_stream_version` returns 14 only when the stream contains a kind past `LegendaryActionsRegained`; every other stream stays at 13 or below. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

The 24-hour immunity is an `action_immunities` row (same-source when the action says `same_source`). It is checked before the save on every attempt, and the cast spends the action and makes no roll when the row is unexpired. A different ghost is not that source.

`possess` on a monster action is monster@5 only: no area, `possess: true`, `caster_sees_target`, `target_creature_types` exactly `[humanoid]`, `targets` 1, `immune_on_success` with `same_source`, no damage, no apply, no control, and not magical. Protection from Evil and Good's `condition_immunity_from` may set `possession: true`. A warded creature spends the possessor's action and makes no save. An existing possession is not ended.

Turn-owner state (reaction, Dodge, Disengage, Shield, Help, Reckless, gaze aversion, and an unused readied action) clears on the body at the start of the possessor's turn, and is skipped on the body's slot only while the link is live. The body's first own turn after the link ends resets Dodge, Shield and the reaction. A readied action the host prepared before the link expires when the link begins (`ReadyExpired`). Repeat saves, damage ticks, and reaction denial that other creatures tie to the body's turns stay on the body's slot. Stinking Cloud's `loses_action` save stays on the body's slot and does not carry into the possessor's budget. The cloud never costs the possessor an action. Recharge rows roll in `start_turn` for the slot holder, so they roll on the body's own slot and not on the ghost's turn.

`passive_perception_override` is not recomputed from the ghost's Wisdom or from the dropped proficiency. No authored monster currently carries `srd_printed` (the blink dog was corrected to the SRD 5.1 print of 13, which matches 10 + Perception), so a possession never reads that override.

Unlink while the body is in a form keeps that form. The class numbers FormStats does not carry are restored once from the link snapshot. Draconic Resilience is credited to the saved true-form maximum (and, when the link began in a form, it was taken from that saved maximum).

The built-in AI (`driver.cpp`) offers a possessed body's non-spell save actions and skips a spell and a class-feature save action on `possession_blocked_features`, the same line the rules refuse, so a refused cast does not stall the turn. It uses the same single-target save-action walk as every other save action, and it draws no number. The target is the one that walk already has: the nearest conscious hostile, lowest id on a tie. It does not search the board for a different creature. When Possession is recharged and that target is legal, the AI casts Possession instead of Withering Touch. Legal means a humanoid the ghost can see, within 5 feet, on the same plane, not immune for 24 hours from this ghost (`same_source`), not already possessed, not itself possessing, not warded by Protection from Evil and Good, not a host `begin_possession` refuses (`possession_unsupported`, or a non-empty `possession_refuse`), and able to act (`can_act`: not dead, not at 0 hit points, and not paralyzed, stunned, petrified, unconscious, or otherwise incapacitated). The rules still allow possessing a target that cannot act. The AI does not: it would end that link on the same turn, spend the Recharge, and grant the 24-hour immunity. An area save the existing area policy already returns (Horrifying Visage, two or more hostiles, or no legal attack) still comes first. An illegal target is not chosen, and the turn uses Withering Touch. The AI does not end the link while the body can act. It ends the link as the possessor's bonus action (reason 2) only when the body cannot act (`can_act` false: stunned, paralyzed, unconscious, or otherwise incapacitated), so the ghost is not stuck in a body that cannot spend the turn.

A possessor that is already in a form is refused, not deferred (D16). `begin_possession` returns `possessor is transformed` when `form` is not `None`, before the link is written. That is any form: Shapechanger, Wild Shape, Polymorph, and Change Shape. Refusing Possession of a body that is in a Change Shape form, and refusing Change Shape while possessed or possessing, stay deferred (D13).

Deferred, not this section: D9 legendary host or possessor beyond the B10 guard (a linked creature is never `legendary_ready` and is not refilled); D10 player possessor and Magic Jar; Dispel Evil and Good, Hallow, and Magic Circle (reason 4 is reserved and never emitted); casting Polymorph on a possessed body; languages as knowledge; Incorporeal Movement and Ethereal Sight. A host is refused, not deferred, when a class feature's baked number does not match the printed statistic (`possessed: unsupported host: <feature>`).

A stat-block spell (`is_spell` true), including a monster's innate or prepared spell, stays refused. SRD 5.1 does not say whether spellcasting printed on the stat block is the target's knowledge or one of its statistics. This section does not treat a spell as a statistic. A non-spell save action keeps the action's printed DC (`fixed_dc`), including the proficiency bonus already inside that number. The ghost's Intelligence, Wisdom, and Charisma are not substituted into that DC, and the proficiency bonus is not removed from it. The SRD does not say to recompute it. A possessed humanoid host's Etherealness, teleport, and leap are not gated. Those actions are not spells, so a cast is not refused for possession. SRD 5.1 does not say whether they are statistics the ghost uses. They are not approximated. The built-in AI does not choose them. A printed reaction the loader does not compile stays uncompiled. It is not given another window. Parry (§80) is compiled, so a possessed body that has it is still offered that reaction (Design N15).

D3: `counts_as_incapacitated` is `is_incapacitated` or a possessed body. `can_act` stays on the real condition, so the possessor's Attack, Dash, and the other actions through the body still run. Dodge gives no benefit (the attack-roll disadvantage and the Dexterity-save advantage). Dodge, Grapple (`special` 1), and `grapple_instead` are refused with `incapacitated` and are not offered. An on-hit grapple a body attack starts is dropped at the next prune, because the grappler counts as incapacitated. An opportunity attack is not offered against the possessing ghost.

## 60. Change Shape (MERGE)

SRD 5.1 Change Shape that keeps the creature's own statistics except armor class, movement, Strength, Dexterity, and actions (the couatl). Not the oni's "statistics are the same except" Change Shape (§58) and not the 9th-level Shapechange spell. `srd51.monster.couatl` authors this feature: `select` of humanoid and beast, `max_cr` `own`, no `forms[]` list. Innate Spellcasting and Shielded Mind stay descriptive. The bite-in-form clause stays deferred (D4(e)). Gear absorbed or borne stays deferred (the couatl has no `equipment[]`, D8). The built-in AI never enters a form (D12). Magic Weapons stays the creature's own trait and is re-applied to the form's attack rows while transformed (D7b); revert drops those rows. The kind is the existing `FormKind::Shapechanger`. The sub-kind is `FormFeature::sub_kind` `ChangeShapeMerge`. There is no new `FormKind`, `ActionKind`, or `EventKind`, and no new hash byte. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

`common@2` `change_shape_effect` is `profile` `merge`, `cost` `action` or `bonus_action`, and either `forms` or `select`. `equipment[]` on the creature is a load error (D8). MERGE keeps size, creature type, and the one hit point pool (D5). It copies the form's AC, speeds, Strength, Dexterity, and attack rows. Resistances, immunities, vulnerabilities, condition immunities, save proficiencies, and senses are a union. The form's `on_hit` riders fire on the form's attacks. The creature's own `on_hit` riders (an `AttackIs` predicate) are dropped for the form and return on revert. An own `on_event` trigger that is not `AttackIs` stays on the creature and still fires in the form. The built-in AI never uses the feature (D12). In its true form the same AI still picks the creature's own save action.

`select` builds the pool at load. The monster must be rated (`cr_x8` from 0 through the owner's), and its type must be one of `select.types` (`humanoid` and/or `beast`). The order is id byte order of the monsters loaded into that library. The order depends on which monsters are loaded: adding or removing a monster can change a later id's index. A replay of a select pool needs the same loaded set.

D4 drops a form with spellcasting or innate spellcasting (a spell list, or a trait id `spellcasting` / `innate_spellcasting`), a live shapechanger or Change Shape form feature, the swarm tag, or an action that is not a melee or ranged weapon attack or multiattack, or any `reactions[]` or `bonus_actions[]` entry.

D4(e) drops a form with an attack whose id or name contains `bite`, until the bite rule is built. That exclusion is separate from the six forms below.

D4(f) drops a form whose compiled traits include `bonus_action_grant`, `aggressive`, or `reckless_attack`, or that carries any usage kind `per_rest`, `per_day`, `recharge`, or `pool` (a trait, an action, or a nested effect), or a `resources[]` pool. Those rows are registered for the slot's own archetype. MERGE does not register them, so the use would be lost or unlimited. The six `srd51.core` forms that rule removes are goblin (Nimble Escape), spy (Cunning Action), orc (Aggressive), berserker (Reckless), boar (Relentless), and giant_boar (Relentless). The `srd51.core` humanoid-or-beast pool at CR 4 is 42 ids, pinned in order. That list is the couatl's pool.

An explicit `forms[]` list bypasses D4, D4(e), and D4(f) and is kept in authored order. Only `ContentLibrary::load()` rejects an unknown explicit form, after every monster document in that load is in. `ContentLibrary::add()` does not. `add()` sees only monsters already inserted, so rejecting an unknown id there would depend on insertion order. An owner added before its form (later in the same pack, or in a later pack) is a valid load and would be refused. A form that sorts before its owner, and a form from a dependency pack, are visible only because those documents are inserted first. The rejection stays on the post-pass so every one of those loads is judged against the finished set. The check is existence-only by design: a form that exists is kept even when a select pool would have dropped it. A form that sorts before its owner, a form from a dependency pack, and a form from a later pack of the same load are all visible to that pass. More than 255 select forms is a load error. The message names the refused document and the owner whose pool overflowed (D17).

Deferred, not this section:

* DEFERRED 15. An own Reaction whose use is an attack still carries `attack_index` into the creature's own rows. MERGE still unions the reaction rows. No pool form has `reactions[]`, and the couatl has none. A BonusAttack rider bound by `AttackIs` is unreachable for the same reason.
* DEFERRED 15. An own `on_event` trigger that is not `AttackIs`, whose `RiderKind::BonusAttack` `e.value` indexes the live attacks (`encounter.cpp` `effect_applies`, the size check, and the grant that stores `e.value + 1`). MERGE keeps that trigger, so the index addresses the form's rows. The one shipped instance is the warhorse Trampling Charge trait (C-PG, §75): the couatl in warhorse form charges, knocks the target prone, and the bonus hooves grant addresses the form's hooves row (index 0). Gnoll and giant hyena Rampage stay excluded by D4(e). No other pool form has one.
* D10 (the deva's proficiency split), D13 (Possession of a body in a Change Shape form, and Change Shape while possessed or possessing). D11 and the REPLACE profile are §92. AI form choice stays deferred. The bite rule that would lift D4(e) is not built.

## 61. Dragon kit (`within_ft` and `lead_action`)

Frightful Presence and Wing Attack. The five adult chromatic dragons are authored at monster@7: `srd51.monster.adult_white_dragon`, `srd51.monster.adult_black_dragon`, `srd51.monster.adult_green_dragon`, `srd51.monster.adult_blue_dragon`, and `srd51.monster.adult_red_dragon`. The five adult metallic dragons are authored at monster@7: `srd51.monster.adult_brass_dragon`, `srd51.monster.adult_copper_dragon`, `srd51.monster.adult_bronze_dragon`, `srd51.monster.adult_silver_dragon`, and `srd51.monster.adult_gold_dragon`. The five ancient chromatic dragons are authored at monster@7 (L3): `srd51.monster.ancient_white_dragon`, `srd51.monster.ancient_black_dragon`, `srd51.monster.ancient_green_dragon`, `srd51.monster.ancient_blue_dragon`, and `srd51.monster.ancient_red_dragon`. The five ancient metallic dragons are authored at monster@7 (L4): `srd51.monster.ancient_brass_dragon`, `srd51.monster.ancient_copper_dragon`, `srd51.monster.ancient_bronze_dragon`, `srd51.monster.ancient_silver_dragon`, and `srd51.monster.ancient_gold_dragon`. The tarrasque is not authored here. The keys are static content and are not hashed. No new `EventKind`. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). `zone_excluded` rides the existing 0xB7 fold. Frightened and the 24-hour immunity ride the existing effect rows and 0xE1. Prone is the existing condition bit. `TurnBudget` (the armed attacks) is not hashed.

**`within_ft` (D1a).** On a `save_effect`, integer 5..65535 and a multiple of 5. It needs `origin: self` (the default) and no `area`. Sim's `Combat::within_targets` includes every slot, in slot order, other than the caster, the dead, and possessors, when `distance_tiles × 5` is at most N. Distance is 3D. There is no line-of-sight gate. A cast that names targets or an aim is refused: `within_ft derives its targets; name exclusions in zone_excluded`. An empty set is refused before anything is spent: `no creature within range`. A non-empty set that is fully excluded or unaware is not refused. `spell_in_reach` accepts a listed creature exactly when that distance holds, so replay re-checks the logged list. Rules treats the save like an area for the creature-type skip and does not refuse total cover at cast time. `range_ft` is stored 0: membership is `within_ft`, not a touch. Loader errors: `within_ft takes no area`, `bad within_ft`, `within_ft needs origin self`.

**`total_cover` (D1b).** `"skip"` or `"no_skip"`, only with `within_ft` (`total_cover needs within_ft`, `bad total_cover`). Omitted means skip. Cover is the existing `cover_of` with `from_area` false. The bonus is the existing `cover_bonus_for`, and it is added only to Dexterity saves. A Wisdom save (Frightful Presence) gains nothing from half or three-quarters cover. `no_skip` (Q6a, engine convention): a creature with total cover still saves, with no bonus. `skip` (Q6b, engine convention, and every authored area save): total cover emits no save and no event. Wing Attack never sets `ignores_cover`.

**`chooses_targets` (D2, PCC-D1).** `true`, only with `within_ft` (`chooses_targets needs within_ft`, `chooses_targets must be true`). The choice is `ActionRequest::zone_excluded`, folded under 0xB7 when non-empty. Every existing non-zone cast has an empty list, so no existing byte changes. An id outside the derived set is `chosen creature is not eligible`. A duplicate is `bad zone_excluded`. Both are refused before anything is spent. A creature in the list is skipped first in the save loop: no save, no event, no immunity, no aging. An empty list chooses every eligible creature. Allies are eligible and choosable.

**`aware_only` (D3).** `true` (`aware_only must be true`). A creature is not eligible when it has Unconscious, or `is_hidden_from(user, it)` is true. No save, no event, no immunity. The check runs after the choice skip and before the immunity skip. Surprised is not a test. Blinded or deafened alone does not drop eligibility. `target_must_see_source` is not used. Model limitation, not exact SRD: a creature on the far side of a wall, with no Hide result against the user, stays eligible. The same holds for a creature swallowed by another monster. The user's own hidden entries are unchanged.

**`repeat_disadvantage_in_sight` (D4).** `true`. Needs a tracked primary condition with an end-of-turn repeat, else `repeat_disadvantage_in_sight needs a tracked primary condition with an end-of-turn repeat`. The save path sets `ActiveSpellEffect::repeat_los_disadvantage` from the spell. The existing end-of-turn repeat then rolls at disadvantage while line of sight from the creature to the source holds. With no sight hook, it counts as in sight. The field is derived and not hashed.

**Untimed prone (D5).** `compile_save_action` takes `untimed_prone_ok`. It is passed true for a top-level `save_effect` and for a legendary `effect` of kind `save_effect`. A prone `apply[]` entry with no duration and no repeat save is untracked: the save path adds Prone and `note_source`, and pushes no effect entry. `untimed_ok` stays false at those sites, so `escalates`, `rider_only`, `disease`, and `max_size` keep their rider-only refusals. `area_effect`, area-save riders, and `save_condition` riders are unchanged. An untimed condition that does not end by its own rules is still unsupported (descriptive at top level, a load error in a legendary body). `kEndsByOwnRules` stays `{Prone}`. A prone non-hover flyer falls (altitude PR4).

**`lead_action` (D6).** A multiattack option may name a `save_effect` id of this creature. The loader keeps that option (the attacks, no lead save) and appends a second `AttackSequence` with the same attacks and `after_action` set to that save's spell id. Using the save arms those attacks without spending another action. The copy cannot be declared directly and is not listed. `EndTurn` can decline the armed attacks, so a standalone use of the save is a second way into the same outcomes. Loader errors: `lead_action names no save_effect of this creature`, `lead_action: one option per action`, `lead_action takes no free_rider, count_dice or engulf_both`, `lead_action needs a monster@5 file`. Not hashed.

**Wing Attack (D8).** A legendary `effect` `{kind: save_effect, within_ft, save: {ability: dex, dc}, damage, on_success: none, apply: [{condition: prone}]}`. `total_cover` is omitted (skip). `chooses_targets` and `aware_only` are absent: every creature in the radius is caught. One shared damage roll. Cost is the option's `cost`.

**Wing Attack flight (Phase 1.2b).** The option sets `then_fly: "half_fly_speed"` next to its `effect` (loader: `then_fly must be half_fly_speed`, `then_fly needs an effect`, `then_fly needs a fly speed`; validator the same). The description is the SRD 5.1 text verbatim. The flight is optional and follows the save, damage and prone (§57).

**L1.** The five adult chromatic dragons use these keys. Frightful Presence is a `save_effect` (`within_ft` 120, `total_cover` `no_skip`, `chooses_targets`, `aware_only`, the row's Wisdom DC, frightened 10 rounds, `repeat_save` `end_of_turn`, `immune_on_success` 24 hours `same_source`, `immune_on_end`). It is not magical. Multiattack's one option sets `lead_action` to that action. Legendary actions are Detect (`use.check` `perception`), Tail Attack (`use.attack` `tail`), and Wing Attack (cost 2, the D8 `save_effect`, untimed prone). Legendary Resistance is a `resources[]` pool whose id is `legendary_resistance`, max 3, recharge `long_rest`. The loader sets `Combatant::legendary_pool` from that id. The spend is still automatic (product choice M4). The trait text has no effect. Ice Walk and Amphibious stay descriptive. Lair actions and regional effects are not authored: monster@7 carries no lair key, and they are not stubbed. Counts are 301 authored and 1 deferred.

**L2.** The five adult metallic dragons use the same keys. The damage breath is the mechanical `save_effect` (recharge min 5, `on_success` half): adult brass Fire Breath (60-foot line; the SRD prints "an 60-foot line"), adult copper Acid Breath (60-foot line; the SRD prints "an 60-foot line"), adult bronze Lightning Breath (90-foot line), adult silver Cold Breath (60-foot cone), and adult gold Fire Breath (60-foot cone). Adult silver Paralyzing Breath and adult brass Sleep Breath are second `save_effect` actions that `shares_recharge_with` the damage breath (CONTENT_CONVENTIONS §29). Adult bronze Repulsion Breath is a 30-foot cone `save_effect` (Strength DC 19, `forced_move` 60 feet) that `shares_recharge_with` `lightning_breath`. The push is the existing forced-movement convention (`docs/proposals/FORCED_MOVEMENT.md`). Adult copper Slowing Breath is a 60-foot cone `save_effect` (Constitution DC 18, `slow`) that `shares_recharge_with` `acid_breath`. Adult gold Weakening Breath is a 60-foot cone `save_effect` (Strength DC 21, `weaken`) that `shares_recharge_with` `fire_breath`. Both last 1 minute (10 rounds) and repeat the breath's save at the end of each of the target's turns (CONTENT_CONVENTIONS §29). Change Shape on adult bronze, adult silver, and adult gold is the live REPLACE trait (CONTENT_CONVENTIONS §92). Adult brass and adult copper have no Change Shape. Amphibious on adult bronze and adult gold is descriptive. Adult silver Wing Attack is Dex DC 21 (a6212be's legendary text says DC 22; SRD 5.1 prints DC 21). Adult brass burrow speed is 30 (a6212be lists 40; SRD 5.1 prints 30). Counts are 301 authored and 1 deferred.

**L3.** The five ancient chromatic dragons use the L1 shape with the ancient numbers: Bite reach 15, Claw reach 10, Tail reach 20, Wing Attack `within_ft` 15 ("within 15 feet", as the PDF prints). They are the first authored Gargantuan stat blocks. `size` `gargantuan` gives a 4x4 footprint anchored at its min-x / min-y tile (`footprint_size` 4). Reach, `within_ft`, and area membership are measured edge to edge from the nearest tile of that footprint (`rect_distance`), which is the SRD's "within 15 feet of the dragon". A self-origin cone from the even 4x4 footprint starts at the footprint centre, as for every multi-tile creature (docs/proposals/AOE_MONSTER_ABILITIES.md, "Centre origin shortens cone reach"). A self-origin line starts at the caster's front edge: the authored length lies past that edge, the band is centred with the cube rule (extra width toward +x / +y), and no tile of the 4x4 footprint is inside. They carry no `visual` key. `#484` added the gargantuan stand-in bin, so `bin_of` resolves size `gargantuan` to `standin_bin` `gargantuan` and kit `standin.gargantuan` (the same default as every other size). Ice Walk (ancient white) and Amphibious (ancient black and green) stay descriptive. No ancient chromatic block prints a Keen trait, so none carries `keen_senses`. SRD 5.1 prints no lair actions or regional effects for them, and none are authored. Counts are 301 authored and 1 deferred.

**L4.** The five ancient metallic dragons use the L2 shape with the L3 Gargantuan numbers: Bite reach 15, Claw reach 10, Tail reach 20, Wing Attack `within_ft` 15 ("within 15 feet", as the PDF prints; a6212be writes "15 ft."), a 4x4 footprint, and edge-to-edge reach. The damage breath is the mechanical `save_effect` (recharge min 5, `on_success` half): ancient brass Fire Breath (90-foot line 10 feet wide; the SRD prints "an 90-foot line"), ancient copper Acid Breath (90-foot line 10 feet wide; the SRD prints "an 90-foot line"), ancient bronze Lightning Breath (120-foot line 10 feet wide), ancient silver Cold Breath (90-foot cone), and ancient gold Fire Breath (90-foot cone). Ancient silver Paralyzing Breath and ancient brass Sleep Breath are second `save_effect` actions that `shares_recharge_with` the damage breath (CONTENT_CONVENTIONS §29). Ancient bronze Repulsion Breath is a 30-foot cone `save_effect` (Strength DC 23, `forced_move` 60 feet) that `shares_recharge_with` `lightning_breath`. The push is the existing forced-movement convention (`docs/proposals/FORCED_MOVEMENT.md`). Ancient copper Slowing Breath is a 90-foot cone `save_effect` (Constitution DC 22, `slow`) that `shares_recharge_with` `acid_breath`. Ancient gold Weakening Breath is a 90-foot cone `save_effect` (Strength DC 24, `weaken`) that `shares_recharge_with` `fire_breath`. Both last 1 minute (10 rounds) and repeat the breath's save at the end of each of the target's turns (CONTENT_CONVENTIONS §29). All five author Change Shape as the live REPLACE trait (CONTENT_CONVENTIONS §92). Amphibious on ancient bronze and ancient gold is descriptive. They carry no `visual` key, so `bin_of` resolves size `gargantuan` to kit `standin.gargantuan` (#484), as L3. No ancient metallic block prints a Keen trait, so none carries `keen_senses`. SRD 5.1 prints no lair actions or regional effects for them, and none are authored. Counts are 301 authored and 1 deferred.

**L5.** The tarrasque (`srd51.monster.tarrasque`, SRD 5.1 pp.350-351) is authored at monster@7, Gargantuan, with no `visual` key (`bin_of` resolves size `gargantuan` to kit `standin.gargantuan`, #484). Frightful Presence is this section's compiled `save_effect` (DC 17) and also sets `repeat_disadvantage_in_sight` (D4), because the tarrasque prints the in-sight clause. Multiattack is one option: `lead_action` `frightful_presence`, then bite, claw, claw, horns and tail, with `instead` `{bite: swallow}` (§62 T10). Swallow is the §62 bite variant: `variant_of` bite, `target_requires_any` `grappled_by_self`, `target_max_size` large, and the swallow rider with acid 16d6, `capacity` unlimited, `regurgitate` `{dc: 20, damage: 60, all: true}`, and `exit_ft` 30. The bite grapples (escape DC 20, restrains, exclusive). The tail is a Strength DC 20 `save_condition` prone rider. Legendary actions follow the R3 ruling: Attack is split into Attack (Claw) and Attack (Tail) at cost 1, Move is `use.move` `half_speed`, and Chomp is split into Chomp: Bite and Chomp: Swallow at cost 2 (§62 T11: `use.attack` names the variant row). Magic Resistance is `save_advantage` `magical`. The nonmagical bludgeoning, piercing and slashing immunity is a `damage_mitigation` trait (the couatl pattern). Reflective Carapace and Siege Monster are description only. No Keen trait is printed, so the file carries no `keen_senses`. SRD 5.1 prints no lair actions or regional effects for it, and none are authored. Counts are 301 authored and 1 deferred.

**AI (D10).** The built-in policy uses a `chooses_targets` `within_ft` save when at least one hostile is in range and aware, and is neither immune nor already frightened by this user. `zone_excluded` lists every non-hostile in that derived set. That cast arms the `lead_action` sequence. Otherwise the plain option is used. The policy still never spends legendary actions.

**Not this section.** Dragon Change Shape is §92. The tarrasque's Swallow is §62 (L5 above). Lair actions and regional effects. Searing Burst waits on its own contract. Awareness beyond Unconscious and hidden-from has no engine fact.

## 62. Swallow (monster@5 weapon-attack variant)

Extends 7.2w. No tarrasque JSON is authored here. The keys are static content and are not hashed. No new `EventKind`. No new hash tag. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). `ContainExit` kind 4 is rules output, cleared each step, not an event. The corpse flag is `no_condition`, already bit 1 of the 0xAC flags byte. The container's death is already state.

**`variant_of` (T1).** On a monster@5 weapon attack, the row copies `to_hit`, reach, the natural block and `damage` from the named attack of the same creature. It does not copy that row's `on_hit`. Its own keys are `id`, `name`, `kind`, `description`, `variant_of`, `target_requires_any`, `target_max_size` and `on_hit`. A copied key named again is `variant_of copies <key> from <id>`. Loader errors: `variant_of names no attack of this creature`, `variant_of can't name a variant`, `variant_of needs a monster@5 file`. It is a weapon attack. A critical hit uses the existing weapon path: the bite's dice double and the modifier does not.

**`target_max_size` (T2).** `tiny` .. `gargantuan` on a monster@5 weapon attack. A larger target is refused before the roll (`target is too large`), next to the existing gate, on the creature's own turn and on a legendary `use.attack`. `legal_actions` omits the row. `ward_alternate_targets` already filters it (C-D D7). Absent means any size (`Attack::target_max_size` -1). `bad target_max_size`. `target_max_size needs a monster@5 file`.

**`on_hit` `swallow` (T3–T6, T8 rules).** Only on a monster@5 melee weapon attack. Keys: `damage {dice, type}`, `capacity` (`one` or `unlimited`, required), `regurgitate {dc, damage, all}` and `exit_ft`. It compiles to an ApplyCondition of restrained with `contain` 2. It resolves after the attack's damage, and only if the target is still alive. A `contain_ends_grapple` row then calls `end_grapple_pair`. The swallow's restrained keeps the condition when that grapple had been the other restraint. Loader errors: `swallow rider needs a melee weapon attack`, `swallow rider needs a monster@5 file`, `swallow rider: capacity is required`.

Immunity to restrained skips only adding Restrained (T4). The creature is still swallowed: blinded unless immune or already blinded, total cover, acid. An `attack_effect` swallow uses the same ApplyCondition rule and does not gain `variant_of`, the gate, or `exit_ft`. Giant toad and giant frog Swallow are the bite-variant rider: `variant_of` the bite, `grappled_by_self`, `target_max_size`, `capacity` one, acid, and `exit_ft` 5.

`capacity: "unlimited"` sets `SpellDef::contain_unlimited` (T5). `contain_refused` applies the one-at-a-time test only when that flag is false. Omitted on an `attack_effect` swallow, that path stays one. Giant toad and giant frog set `capacity: "one"` on the bite-variant swallow rider, so they stay one the same way.

`regurgitate.all` (T6) ends every `contain == 2` effect of that container on a failed Con save, in effect order, each prone unless immune, each a kind-2 exit. The trigger stays one creature's `container_damage`. The save is not against a spell, so Magic Resistance does not apply. `all` defaults false.

**Corpse (T8, rules).** `exit_ft` > 0: when the container is dead, `release_contained` does not end the effect. It removes Restrained unless another restraint holds the creature, and sets `no_condition`. Blinded and the contain stay. No prone and no `contain_exits` yet. A second pass sees `no_condition` and leaves the effect. There is no acid and no regurgitation, because a dead creature has no turn. Without `exit_ft`, death still frees the creature prone with kind 1.

On its own turn a Move whose `move_ft` is not `exit_ft` is refused: `inside a corpse: exit with exit_ft of movement`. A Move that spends `exit_ft` is checked like any other move, so a slower creature needs a Dash. When that move completes, rules end the effect (owned blinded ends), add Prone unless immune, and push `contain_exits` kind 4. Rules do not see tiles. The logged destination, and sim setting `move_ft`, are the exit move (TP2).

**`instead` (T10).** A multiattack option may set `instead: { "<attack id>": "<variant id>" }`. The key must be an attack in that option (`instead names no attack of this option`). The value must be a `variant_of` of that attack (`instead: the alternate must be a variant_of that attack`). `instead needs a monster@5 file`. The slot accepts either index, including the `lead_action` copy. `legal_actions` lists both. Not hashed.

**Legendary shape (T11).** No new legendary key. `use.attack` names the attack id, including a `variant_of` row, and `cost` is the option's cost. C-D D7 applies the gate, `target_max_size` and `attack_locked` to that attack.

**Carry (T9).** While `container_of` is a `contain == 1` or `contain == 2` effect, sim gives the creature no tile of its own: it does not occupy or block, and `distance_tiles`, reach, `within_ft` and area templates use the container's footprint and altitude. The stored anchor and `alt_ft` follow the container. For swallow, that includes the corpse state, because the effect remains. Carry applies to engulf (`contain == 1`) the same way while the effect lasts. Swallow corpse retention and the corpse exit stay `contain == 2`.

**Engulf escape (T9).** SRD gelatinous cube Engulf: on a successful Strength check the creature "enters a space of its choice within 5 feet of the cube." The engine picks the tile. It uses the nearest free walkable tile within 5 ft (1 tile, 3D distance from the container's footprint). Ties take the first tile in row scan (y, then x). If no free tile is within 5 ft, the escape fails: the effect does not end, and the creature stays engulfed and carried. The shambling mound's Strength escape uses this same placement. Its print has no placement clause, so that choice is an engine convention for the mound.

**Engulf death (T9).** When the container dies, each engulfed creature is a kind-2 exit in effect order. Kind-2 placement gives each its own tile: the corpse does not occupy, so the first creature gets the anchor and later ones take the next free tiles. No prone and no corpse exit.

**Regurgitation placement (T7, Q-T4).** For each kind-2 exit, in order, sim puts the creature on the unoccupied walkable tile within 10 ft (2 tiles, 3D distance from the container's footprint) nearest that footprint. Ties take the first tile in row scan (y, then x). If none, the nearest walkable tile at any distance. Nothing is logged. Kind 1 is not placed: the creature keeps the anchor carry last stored. Kind 4 is the exit move's logged tile. Kind 5 is not this placement; engulf escape is T9 above.

**Corpse exit (T8, Q-T3).** A Step whose `to` is an unoccupied walkable tile in the corpse's footprint or within 5 ft (1 tile, the same 3D distance) is one Move with `move_ft` = `exit_ft`, whatever the tile. The logged `to` is that tile. Any other Step is refused: `inside a corpse: exit with exit_ft of movement`. Rules then spend that budget, end the effect, add Prone unless immune, and push kind 4.

**AI (T12).** In a Multiattack slot that has a `grappled_by_self` alternate, the built-in policy uses that alternate when the target is grappled by the user, Large or smaller (and not above the alternate's `target_max_size`), and alive, and the stomach is not already full (a `contain == 2` effect whose caster is this user, unless that rider is `capacity: "unlimited"`). Otherwise it uses the listed attack. It still never spends a legendary action. When the policy would not start or continue a Multiattack, it uses a standalone Swallow weapon attack against a legal target. A standalone Swallow is a melee weapon attack whose on-hit trigger compiles to a `contain == 2` rider for that attack index. The `grappled_by_self` gate alone is not Swallow. Legal means a fresh Attack action, the sticky target is conscious and grappled by the user, not above that attack's `target_max_size`, the stomach is not full, and the target is in that attack's reach or would be after the same approach the picker already uses. The earliest such index is chosen, with `multiattack` 0. A melee Multiattack this policy would start keeps the Multiattack path, including when that option has no swallow alternate. Giant toad and giant frog have no Multiattack, so this branch is what uses their Swallow.

**Limitations.**

The altitude (`alt_ft`) a carried creature takes from its swallower is kept when it is regurgitated. The contract names a tile, not a landing altitude.

The built-in policy does not shove a held creature prone when a legal Swallow target exists. Legal is the same test as the Swallow choice, and it includes the standalone branch. A slot of the melee Multiattack the policy would start has a `grappled_by_self` alternate, the target is grappled by this creature, Large or smaller and not above that alternate's `target_max_size`, alive, the stomach is not full, and the loadout allows the alternate. Or the policy would not start a melee Multiattack, and a standalone Swallow is legal against that target (grappled by this creature, not above that attack's `target_max_size`, conscious, stomach not full). A shove is not a Multiattack slot, so taking it drops the rest of the Multiattack. When no legal Swallow target exists, a held creature that is not prone is still shoved prone. A full stomach is not a legal Swallow target, so that shove still happens.

The built-in AI does not choose a corpse-exit Move for a creature swallowed by a giant toad or giant frog. It issues an ordinary Step toward a living hostile. `combat.cpp` rewrites a Step onto an unoccupied walkable tile in the corpse's footprint or within 5 feet into a Move of exactly `exit_ft` (5 on those rows), and the creature leaves prone. Any other move from inside the corpse is refused (`inside a corpse: exit with exit_ft of movement`).

There is no nested or recursive swallow footprint. A swallowed creature that is itself a container gets none.

**Not this section.** Swallowing a creature the bite's damage kills stays deferred: the attack's after-riders do not run on a dead target. Bite-kill swallow limit (engine-wide for all swallowers, Dec 23 2026): a target the bite kills is not swallowed, on every swallower (giant toad, giant frog, behir, remorhaz, purple worm, tarrasque). SRD 5.1 prints no exception for a target the bite kills. `do_attack` in `engine/rules/src/encounter.cpp` runs the swallow after-riders only while the target is not dead (the `riders.after` loop breaks on `t.dead`). A creature that uses death saves is not dead at 0 HP (`drop_to_zero_hp`); a monster with no death saves is killed at 0 HP. Design released the #512 override for the behir (Dec 23 2026, 1:06 PM CT), so this limit is disclosed and does not keep a swallower partial. Giant toad (`srd51.monster.giant_toad`) and giant frog (`srd51.monster.giant_frog`) are this weapon-attack Swallow: `variant_of` the bite, `grappled_by_self`, `target_max_size` medium or small, `capacity` one, acid 3d6 or 2d4, `exit_ft` 5, and no `regurgitate`. Line of sight, zones, and outbound targeting from inside are not given a new rule. Reflective Carapace, Siege Monster, and the tarrasque statistics row are not ruled here. A map with no walkable tile at all is not given a placement.

Sections 63 through 72 are not used. The jump from §62 to §73 is intentional.

## 73. Sunlight Sensitivity (monster@5 trait `sunlight_sensitivity`)

SRD 5.1 Sunlight Sensitivity, the whole trait (kobold, wight, drow, duergar, specter, wraith and drider print the same sentence; SRD 5.1 print, kobold p.324 and wight p.354; also verified against 5e-bits/5e-database commit a6212be, `src/2014/en/5e-SRD-Monsters.json`, index `kobold` and `wight`):

"Sunlight Sensitivity. While in sunlight, the kobold has disadvantage on attack rolls, as well as on Wisdom (Perception) checks that rely on sight."

The wight prints the same sentence with "the wight". The condition is the creature itself being in sunlight. It is not the creature's target, and not what it tries to perceive.

```json
{ "id": "sunlight_sensitivity", "name": "Sunlight Sensitivity", "description": "...", "effect": { "kind": "sunlight_sensitivity" } }
```

| key | rule | loader error |
|---|---|---|
| (none) | `kind` only. The sentence has no parameters | `sunlight_sensitivity: unknown key '...'` |

Below monster@5 the loader says `sunlight_sensitivity needs a monster@5 file`. On a character it says `sunlight_sensitivity: only valid on monsters`. An identical second declaration adds nothing (validator warning). The loader sets `Combatant::sunlight_sensitive`, copied onto the combatant at spawn. It is static content, not hashed. `FormStats` does not carry it. Change Shape REPLACE (§92) is the exception: the form's Sunlight Sensitivity carries for the life of the form and drops on revert.

What the sentence fixes:

* **The creature in sunlight.** Rules read `Sight::viewer_in_sunlight`: the viewer's own tile, from sim's `TileLight.sunlight` (`LightSample` flag `kSunlight`). A sunlit target or subject does not count. Before this section the existing helper also fired when the subject tile was in sunlight, which the SRD sentence does not say. `sunlight_disadvantage(sensitive, sight)` is now `sensitive && viewer_in_sunlight`. No content set the flag before this section, so only tests exercised the old rule.
* **Attack rolls.** Every attack roll by that creature, weapon or spell, melee or ranged, has disadvantage. It joins the other disadvantage sources in one resolution, so it cancels advantage and never stacks. Saving throws and ability checks other than the one below are not touched.
* **Wisdom (Perception) checks that rely on sight.** A `perception_senses` check that names sight (§30) is at disadvantage. With a target the viewer tile comes from `sight(actor, target)`. With no target the creature's own tile is read (`sight(actor, actor)`), because the sentence needs only where the creature stands. A check that names no sight (hearing or smell only) is not affected, and a check that names no sense (`perception_senses` 0) is not a named sight check and is not affected. Passive Perception on the Hide path already takes the same -5 (`passive_sight_penalty`) and does not stack with dim light.
* **No sunlight, no effect.** With no light driver (everyone is lit and nothing is sunlit) there is no sunlight fact and the creature rolls normally. A scenario must configure sunlight (an `Ambient` of kind `Sun`, or a `kSunlight` source). SRD 5.1 Daylight is magical bright light, 60 ft bright plus 60 ft dim, and dispels darkness from spells of 3rd level or lower. It is not sunlight and does not trigger Sunlight Sensitivity.

No new `Combat::hash` tag, no new `SIM_EVENTS` tag, and no new `EventKind`. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). Replay re-runs the attack and the check.

Limitations (not approximated):

* **Surprise.** `surprised_by_stealth` has no per-pair light fact (§30), so a sunlit creature's passive Perception at the start of an encounter is not reduced. This is the same limit dim light has.
* **Active Perception without a subject** is the one place a light fact is read with no target. A check that names sight but is not about a subject uses the creature's own sunlight only.
* **Other rows.** The shadow's wider Sunlight Weakness (attack rolls, ability checks and saving throws) is not this kind and stays a description-only trait.
* **Forms.** `FormStats` does not carry `sunlight_sensitive`. A transform does not add it or clear it (the Flyby peer). A couatl that Change Shapes into a kobold therefore does not gain Sunlight Sensitivity. Change Shape REPLACE (§92) is the exception: duergar and kobold Sunlight Sensitivity carries with the form.
* **Shade and roofs.** An `Ambient` of kind `Sun` is world-wide. There is no per-tile shade or roof model. Sunlight at a tile is that ambient Sun, or a `kSunlight` source that reaches the tile. A scenario author should not expect an indoor tile to be shaded. The SRD prints "sunlight", not "direct sunlight".

`srd51.monster.kobold`, `wight`, `drow`, `duergar`, `specter`, `wraith` and `drider` author this trait (P0.3 added the last five). Wight's Life Drain zombie rising 24 hours after a humanoid dies is out-of-encounter text and stays in the description (accepted as final on the ledger). Counts are 301 authored and 1 deferred.

## 74. Charge, "straight toward" (`charged_straight`; `forced_move` `up_to` / `then_prone`; Sure-Footed)

Contract: C-CHG v1.0 (`/workspace/contracts/c-chg-charge-straight-toward-v1.0.md`).

SRD 5.1 Charge: "If the \<creature\> moves at least N feet straight toward a target and then hits it with a \<named\> attack on the same turn, …" N is 20 feet on boar, goat, giant goat, giant sea horse, giant boar, rhinoceros, elk and giant elk; 30 feet on the centaur (pike only, extra 3d6 piercing, no save); 10 feet on the minotaur and the minotaur skeleton (gore only). The print and the a6212be wording differ only in typography ("feet" / "ft.") except for Giant Sea Horse, whose print reads "It the target" (p.379). Pack descriptions are not rewritten in this section.

`moved_at_least_ft` is still VERSION_BUMP_BATCH Q4: `TurnBudget::moved_ft` of the owner's own turn, `5 × move_tiles`, completed Moves only; it does not check direction. `charged_straight` (`{kind, ft}`, `ft` required and equal to the row's `moved_at_least_ft`) is the sim-derived fact that the **final stretch** of the turn's completed own-turn steps, of at least `ft` feet and ending at the attack tile, was a **Chebyshev-shortest path toward the creature hit**: every step strictly closes the planar footprint `rect_distance` to that creature's footprint as it stood at the start of the stretch, by exactly one tile, and the steps use at most two directions that are adjacent on the compass. **That is a shortest path, not a geometric straight line:** one 45° kink or an interleaving of two adjacent directions is accepted; a sideways step, a detour, or two non-adjacent directions is not. Diagonals are 5 ft (this is not 5/10/5). The same creature must still be in reach when the attack hits. Swim, jump and Dash tiles on completed own-turn Moves count; difficult terrain changes cost, not distance. **Any forced move, teleport, fall, size or footprint change, or vertical Move between the steps, including a shove after the last step, resets the stretch.** `charge_end` appends only a willing, uninterrupted, same-footprint, same-altitude one-tile Move by the turn body (`move_tiles == 1` and one of the eight adjacent steps). A multi-tile (>1) own-turn Move, for example a corpse or containment exit of more than one tile (`move_tiles` is the Chebyshev distance), clears the trail and is never appended. A corpse exit of exactly one tile has `move_tiles == 1` and is appended like any other one-tile step. A forced move, or any other non-step that changes the body's pose, clears the trail the same way. A qualifying one-tile step changes pose and is appended. A legendary move is a `LegendaryAction` by a creature who is not the turn body, so it does not clear this body's trail. A readied move fires inside another step and does not clear the turn body's trail unless that body is the one who moved. The consequence is under-count only, never a false charge. (Change Shape MERGE keeps the couatl's own size, §60, so taking a Large beast form does not change its footprint.) The fact is a derived, unhashed field on the Attack request (`ActionRequest::charge_straight_ft`, copied to the trigger context), re-derived from the replayed Moves; no new `EventKind`, no new hash tag, `kSimEventSchemaVersion` stays 14. An opportunity or readied attack off the owner's turn, or a reaction-depth attack, reads 0. **`charged_straight` is valid only on hit triggers and hit-time modifiers** (a melee `on_event` on `hit`, an attack-scoped `on_hit`, and the attack-roll and damage modifier contexts of that same attack); every other trigger context (`damage_dealt`, `reduce_to_zero`, any other event) does not carry the fact, reads 0 and never holds, so do not author it there. Both predicates appear in the same `when` list, for a trait-level melee `on_event` and for an attack-scoped `on_hit`.

```json
"when": [
  { "kind": "weapon", "is": "melee" },
  { "kind": "moved_at_least_ft", "ft": 20 },
  { "kind": "charged_straight", "ft": 20 }
]
```

The minotaur and minotaur skeleton failed-save clause is one DC 14 Strength save on an extended common@2 `forced_move` rider: `mode: push`, `feet: 10`, `up_to: true`, `then_prone: true`. On a failure the target is pushed up to 10 feet away and then knocked prone where it ends (`finalize_forced`: a new step after the push's `Moved` and after any fall it caused via `land_fall`; the existing `prone_if_blocked` step is unchanged). A 0-foot push still knocks prone; a creature immune to prone is pushed only; one already prone (or knocked prone by the landing) gets no second `ConditionAdded`; a creature the fall killed gets none. The rider's save reports prone to `SaveSource`, so save traits keyed to prone apply. `then_prone` needs a `save` (load error `forced_move: then_prone needs a save`); both keys are booleans. **The push is always the full 10 feet (or to the last free tile): the caller cannot choose a shorter push (`forced_feet` is not this action). That is a declared product call, not a partial (as Whirlwind, §40).** Open Hand riders without `up_to` / `then_prone` are unchanged.

```json
{ "kind": "forced_move", "save": { "ability": "str", "dc": 14 }, "mode": "push", "feet": 10,
  "up_to": true, "then_prone": true,
  "when": [ { "kind": "moved_at_least_ft", "ft": 10 }, { "kind": "charged_straight", "ft": 10 } ] }
```

Sure-Footed (SRD 5.1 print, goat p.381 and giant goat p.376, the same sentence including "The goat"; the mule p.384 prints it with "The mule" in place of "The goat"):

"Sure-Footed. The goat has advantage on Strength and Dexterity saving throws made against effects that would knock it prone."

Goat, giant goat and mule Sure-Footed is `save_advantage {abilities: [str, dex], save_vs_conditions: [prone]}`; the Charge riders and Whirlwind report prone to the save, so it applies exactly as printed.

```json
{ "kind": "save_advantage", "abilities": ["str", "dex"], "save_vs_conditions": ["prone"] }
```

Elk and giant elk take the same Charge conjunct on the ram's `on_hit`. Untyped charge riders only: the elk and giant elk Charge prints "the target takes an extra 7 (2d6) damage" with no damage type; the print gives no type; the engine uses the ram's bludgeoning, Design ruling Dec 23 2026 1:05 PM CT. Their hooves "one prone creature" gate is the `prone` member of `target_requires_any` (CONTENT_CONVENTIONS §75). Pounce and Trampling Charge on panther, lion, tiger, saber-toothed tiger, warhorse, elephant, triceratops, mammoth and gorgon also carry `charged_straight` beside `moved_at_least_ft` (§75). Wereboar (15 feet, tusks `on_hit`, hold lifted 2026-12-23; waits on Rules lycanthropy/vampire work) and weretiger (15 feet, claw `on_hit`, hold lifted 2026-12-23; waits on Rules lycanthropy/vampire work) still use `moved_at_least_ft` alone. The unicorn horn carries `charged_straight` 20. Giant sea horse already uses `charged_straight`. Giant Sea Horse Water Breathing stays descriptive. Minotaur Labyrinthine Recall is accepted as final (non-combat, t871s3469). Counts are 301 authored and 1 deferred.

## 75. Prone-target bonus attack (`prone` gate; `if_target_prone`)

Contract: C-PG v1.0. The second clause of Pounce and Trampling Charge, and the "one prone creature" line on Stomp and on elk and giant elk Hooves.

`target_requires_any` gains `prone` (`kTargetGateProne` = 32) on a monster@5 weapon attack. `prone` is in that shared enum, and the loader refuses it on a `save_effect` (`content.cpp` 1710 and 1718); the gate is weapon-attack only. The target must have the Prone condition. A single-bit miss is `target must be prone`. Any other combination that misses falls through to the generic gate message, which names prone. Stomp (elephant, triceratops, mammoth) is an ordinary action with that gate, listed after Gore, and the Trampling Charge grant reuses the same row. Elk and giant elk Hooves take the same gate. Cat Bite, warhorse Hooves and gorgon Hooves do not: the print lets those hit any target as an action.

A `bonus_attack` rider in a hit position (an attack `on_hit`, or a trait `on_event` with `on: "hit"`) requires `if_target_prone: true`. Without it the loader refuses (`bonus_attack on a hit trigger needs if_target_prone`). On `reduce_to_zero` or `damage_dealt` the key is refused (`if_target_prone is a hit-trigger key`). On `crit` the rider is refused. Rampage is unchanged and stays unbound.

At the hit, while the owner is the turn body, the bonus action is free, the attack is a weapon hit and the index is valid, the rider sets `TurnBudget::bonus_attack_grant` to the attack index + 1 and `TurnBudget::bonus_attack_target` to the creature just hit. The field is 0 when the grant is unbound. It is cleared where the grant is cleared (when the bonus attack is spent, and when Slow clears the grant) and set to 0 by a Rampage grant so a stale binding does not leak. It is not hashed and not serialized. Replay rebuilds it by re-running the hit.

The prone check on a bound grant is at declaration, not at the grant. The grant is applied in `fire_hit_triggers`, before `riders.after` resolves the Strength save that may knock the target prone. When the bonus attack is declared, rules refuse it unless the target is the bound creature (`the bonus attack is against the creature just hit`) and that creature is prone (`the bonus attack needs a prone target`). A refusal leaves the grant set. There is no retarget. A dead target is still `target is dead`. Spending the grant clears it and spends the bonus action before the bonus attack's own hit, so that hit cannot grant again.

The built-in AI, when the grant is bound, submits it only against that creature and only while it is prone, and does not retarget. The AI's choice of the first melee attack is unchanged: the cats list Bite before Claw, so the AI never selects Claw and never Pounces; Stomp is used only as the granted bonus attack. That is a note, not a partial (Rampage precedent). No new `EventKind`, hash tag or `ActionKind`. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

```json
"on_hit": [
  { "kind": "save_condition", "save": { "ability": "str", "dc": 12 }, "apply": [{ "condition": "prone" }],
    "when": [ { "kind": "moved_at_least_ft", "ft": 20 }, { "kind": "charged_straight", "ft": 20 } ] },
  { "kind": "bonus_attack", "attack_id": "bite", "if_target_prone": true,
    "when": [ { "kind": "moved_at_least_ft", "ft": 20 }, { "kind": "charged_straight", "ft": 20 } ] }
]
```

Warhorse keeps the grant on the trait `on_event` (the shape C-CHG shipped), beside the prone save, with the same `when` including `weapon melee`. Counts are 301 authored and 1 deferred. Derived partials are 110.

## 78. Blood Frenzy (monster trait `blood_frenzy`)

Contract: C-BF v1.0 (an external design doc, not in this repo). Section 78 is taken from the Mechanics #2 block (73–82). §75 is the prone-target gate (C-PG). Sections 76 and 77 are not used, like the gap from §62 to §73.

SRD 5.1 Blood Frenzy (SRD 5.1 print, quipper p.387, sahuagin p.343, swarm of quippers p.390, hunter shark p.382, giant shark p.379; also verified against 5e-bits/5e-database commit a6212be, `src/2014/en/5e-SRD-Monsters.json`):

"Blood Frenzy. The quipper has advantage on melee attack rolls against any creature that doesn't have all its hit points."

The sahuagin, the swarm ("The swarm") and both sharks ("The shark") print the same sentence with their own subject. The PDF prints a typographic apostrophe; the pack descriptions keep the a6212be ASCII apostrophe and are not rewritten. No other SRD 5.1 monster prints Blood Frenzy. Reef Shark has Pack Tactics, not this trait.

```json
{ "id": "blood_frenzy", "name": "Blood Frenzy", "description": "...", "effect": { "kind": "blood_frenzy" } }
```

| key | rule | loader error |
|---|---|---|
| (none) | `kind` only. The sentence has no parameters | `blood_frenzy: unknown key '...'` |

An open kind, like `pack_tactics` (common@1 `$defs/effect`; no monster-local schema arm): live at `@3` and above, inert at `@1` / `@2`. On a character the loader says `blood_frenzy: only valid on monsters`. A second declaration adds nothing (validator warning, `NO_STACK_EFFECT_KINDS`). The loader fills one rules5e `RollTrait {Attack, Advantage, when = kWhenTargetDamaged | kWhenMeleeAttack}` on the creature, copied at spawn. It is static content, not hashed.

What the sentence fixes:

* **Melee attack rolls only.** `kWhenMeleeAttack` fails when the attack is ranged (`Attack::ranged`). A thrown weapon is a ranged attack, so the sahuagin's `spear_thrown` rolls normally against a damaged target while its bite, claws and spear in melee get advantage. A melee spell attack would qualify and a ranged one would not (none of these monsters has one). Saving throws, ability checks and grapple contests are not attack rolls and are not touched.
* **"Doesn't have all its hit points."** The target's current hit points are below its current hit point maximum, `effective_hp_max` (Life Drain `hp_max_reduction`, bite-disease `disease_hp_max_reduction`, exhaustion 4 halving). A creature at its reduced maximum has all its hit points. Temporary hit points are not hit points: a full-HP creature with temporary hit points rolls normally against it, and a damaged one with temporary hit points still grants advantage. A creature at 0 hit points is below its maximum.
* **Any creature.** No creature-type filter. Constructs and undead count.
* **One advantage source.** It joins the other advantage and disadvantage sources in one resolution: any disadvantage (poisoned attacker, Dodge, an invisible target, and so on) cancels it to a normal roll, and a second advantage source changes nothing.

Rules correction in the same change: `attack_trait_modes` compared the target's `hp` to raw `hp_max` for `kWhenTargetDamaged`; it now compares to `effective_hp_max`. No content used that predicate before this section, so no golden or pin moves.

No new `Combat::hash` tag, no new `SIM_EVENTS` tag, and no new `EventKind`. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

Limitations (not approximated):

* **Forms.** Roll traits travel with a form's stats: `put_stats` copies `FormStats::roll_traits` onto the combatant (`engine/rules/src/encounter.cpp` ~9339), Wild Shape appends the beast's to its own (~9367), and a Change Shape form takes the roll traits of the creature it is built from (`combat.cpp` ~4045). A form that carries these roll traits therefore applies Blood Frenzy. None of the five monsters changes shape.
* **Sahuagin.** Shark Telepathy and Limited Amphibiousness stay description only, so the sahuagin row stays partial.
* **Water Breathing.** It stays descriptive on quipper, swarm of quippers, hunter shark and giant shark: there is no suffocation or out-of-water model. Revisit it if one is added.

`srd51.monster.quipper`, `srd51.monster.sahuagin`, `srd51.monster.swarm_of_quippers`, `srd51.monster.hunter_shark` and `srd51.monster.giant_shark` author this trait. Water Breathing stays descriptive. Counts are 301 authored and 1 deferred. Derived partials are 110: 107 after the mimic and doppelganger batch, plus imp, quasit, and unicorn (authored as honest partials). Prior: 107: 105 after the Dec 23 2026 ruling batch (#573), plus mimic and doppelganger (authored as partials, mimic/doppelganger batch). Prior: 105: 124 after the octopus ledger flip after #544, minus the 20 rows flipped by the Dec 23 2026 ruling batch, plus Animated Armor (back to partial for the dispel magic Constitution save). Prior: 124: 126 after the post-#537 ledger review in #543, minus the giant octopus and the octopus (octopus ledger flip after #544; Ink Cloud is create_zone since #544, §86, and was the only partial reason on both rows). Prior: 126: 127 after the bone devil flip, minus the lemure (post-#537 ledger review in #543; Devil's Sight was its only other gap, and the BESTIARY_STALE_AUDIT §2.16 accept-as-final on Hellish Rejuvenation, Zach, Dec 1 2026, now applies). Prior: 127: 128 after the post-jump ledger review, minus the bone devil (post-#537 ledger review after Devil's Sight; Devil's Sight was its only partial reason). Prior: 128: 132 after the Phase 2.2 post-merge ledger review, minus giant toad, giant frog, lion and bulette (post-jump ledger review after #536, Rules' ruling on the jumping ledger as relayed by Producer). Prior: 132: 134 after the Phase 2.2 post-merge ledger review, minus grick and chimera (Rules ruling 6370577911). Prior: 134: 137 after the Parry ledger flip, minus wyvern, nalfeshnee, and tyrannosaurus rex (Phase 2.2 post-merge ledger review after #534). Prior: 137: 141 after the Phase 1.3 flip 2, minus noble, bandit captain, gladiator, and erinyes (Parry ledger flip after #533). Prior: 141: 147 after the Phase 1.3 flip 1, minus copper, bronze and gold dragon wyrmling and young copper, young bronze and young gold dragon (Phase 1.3 flip 2). Prior: 147: 151 after the MNG batch, plus homunculus and assassin (MISC), minus silver dragon wyrmling, young silver dragon, brass dragon wyrmling and young brass dragon (Phase 1.3 ledger flip). Prior: 97 after this section cleared quipper, swarm of quippers, hunter shark and giant shark, plus grimlock (Blind Senses), plus the five L3 ancient chromatic dragons, plus the base Veteran row (the shortsword is always equipped), plus cloud giant, storm giant, and treant, plus the five WY2 metallic dragon wyrmlings, plus the five L4 ancient metallic dragons, plus the five GL monsters (flesh, clay, stone and iron golems and the flying sword), plus the L5 tarrasque, plus young bronze dragon, young silver dragon, and young gold dragon (YD), plus deva, planetar, djinni, and efreeti (CE), plus bone devil, horned devil, and ice devil (DV), plus dretch, vrock, glabrezu, and nalfeshnee (DM1), plus marilith, balor, pit fiend, nightmare, and magmin (DM2), plus octopus and giant rat (diseased) (SM1), plus remorhaz, tyrannosaurus rex, and behir (MN1), plus purple worm and dragon turtle (MNG), plus homunculus and assassin (MISC).

## 79. Echolocation (monster trait `echolocation`)

Section 79 is the next free number after §78 on main 4adc670b (no open branch or PR defines a heading above 78). It sits in the same Mechanics #2 block (73–82).

SRD 5.1 Echolocation (SRD 5.1 print; page cites from `SRD_CC_v5.1.pdf`, checked against the repo's `srd51r.txt`):

"Echolocation. The bat can't use its blindsight while deafened." (Bat, p.367; Giant Bat, p.373)
"Echolocation. The swarm can't use its blindsight while deafened." (Swarm of Bats, p.389)
"Echolocation. The darkmantle can't use its blindsight while deafened." (Darkmantle, p.270)
"Echolocation. The whale can't use its blindsight while deafened." (Killer Whale, p.383)

The PDF prints a typographic apostrophe; the pack descriptions keep the ASCII apostrophe and are not rewritten. These are the only five SRD 5.1 prints of the trait. The grimlock's Blind Senses is a different trait ("while deafened and unable to smell", ledger L30) and does not use this kind.

```json
{ "id": "echolocation", "name": "Echolocation", "description": "...", "effect": { "kind": "echolocation" } }
```

| key | rule | loader error |
|---|---|---|
| (none) | `kind` only. The sentence has no parameters | `echolocation: unknown key '...'` |

An open kind, like `pack_tactics` and `blood_frenzy` (common@1 `$defs/effect`; no monster-local schema arm): live at `@3` and above, inert at `@1` / `@2`. On a character the loader says `echolocation: only valid on monsters`. A second declaration adds nothing (validator warning, `NO_STACK_EFFECT_KINDS`). The loader sets `Combatant::echolocation` (static content, copied at spawn, not hashed).

What the sentence fixes:

* **Only this creature's blindsight, only while Deafened.** `Combatant::blindsight_in_use_ft()` returns 0 when `echolocation` is set and the creature has the Deafened condition, else `blindsight_ft`. `derive_sight` (`engine/rules/src/encounter.cpp`) reads that value for the blindsight sense and for the "blindsight clears obscurement" step, `fooled_by_illusion` (Mirror Image, Blur `exempt_senses`) reads it too, and the sim's per-viewer `senses_of` (`engine/core/sim/src/visibility.cpp`) passes it to the visibility map. The range comes back when Deafened ends.
* **Other blindsight is untouched.** A creature without the kind keeps its blindsight while deafened (shrieker, hunter shark, shambling mound, grimlock, the dragons). The kind gates nothing but the creature that declares it.
* **Other senses are untouched.** Sight, truesight, tremorsense and darkvision work as before; Deafened still only removes hearing (`Sight::perceives`).
* **Not a condition on the print.** The sentence is conditional on the creature's own Deafened condition. A Silence zone does apply Deafened to a creature completely inside it (`silence_deafen`, `engine/rules/src/encounter.cpp`; a Deafened-immune creature is skipped), so a bat inside Silence loses its blindsight while it stays in the zone. Spells that prevent sound without applying Deafened, and the "unable to smell" clause of Blind Senses, are not modelled.

No new `Combat::hash` tag, no new `SIM_EVENTS` tag, and no new `EventKind`. `kSimEventSchemaVersion` stays 14. Creature lights (§84) claim **0xEC**. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). Content is static, so no golden or pin moves.

Limitations:

* **Forms.** The flag stays on the creature's own combatant. A shapechange form that sets senses (`FormStats::set_senses`, Change Shape MERGE) replaces `blindsight_ft` but not `echolocation`; none of the five monsters changes shape and none is in a reachable shapechange pool (the couatl Change Shape pool of 42, the player Wild Shape list). Change Shape REPLACE (§92) is the exception: bat, giant bat, and killer whale Echolocation carries with the form and drops on revert.

`srd51.monster.bat`, `srd51.monster.giant_bat`, `srd51.monster.swarm_of_bats`, `srd51.monster.darkmantle` and `srd51.monster.killer_whale` author this trait. The ledger partial flags and counts were 292 authored, 4 deferred, 149 partial when #513 merged: these rows only lose the "Echolocation descriptive" note (the darkmantle row stays partial for Crush's attach clauses, which are description only, and for Darkness Aura's dispel of light from spells of 2nd level or lower, which is not wired; Darkness Aura itself is live as `create_zone` since #544, §86).

## 80. Parry (monster reaction `being_hit` + `ac_bonus`)

SRD 5.1 Parry, the Reactions entry. The six prints, quoted from the authored stat blocks (SRD 5.1, not the 2014 Monster Manual and not later errata):

"The noble adds 2 to its AC against one melee attack that would hit it. To do so, the noble must see the attacker and be wielding a melee weapon." (p.401)

"The captain adds 2 to its AC against one melee attack that would hit it. To do so, the captain must see the attacker and be wielding a melee weapon." (p.397)

"The knight adds 2 to its AC against one melee attack that would hit it. To do so, the knight must see the attacker and be wielding a melee weapon." (p.400)

"The gladiator adds 3 to its AC against one melee attack that would hit it. To do so, the gladiator must see the attacker and be wielding a melee weapon." (p.399)

"The erinyes adds 4 to its AC against one melee attack that would hit it. To do so, the erinyes must see the attacker and be wielding a melee weapon."

"The marilith adds 5 to its AC against one melee attack that would hit it. To do so, the marilith must see the attacker and be wielding a melee weapon."

```json
{ "id": "parry", "name": "Parry", "window": { "kind": "being_hit", "melee_only": true, "requires_sight": true }, "effect": { "kind": "ac_bonus", "bonus": 2 } }
```

`bonus` is the stat block's own N (1..30). The noble, the bandit captain, and the knight are 2. The gladiator is 3. The erinyes is 4. The marilith is 5.

| key | rule | loader |
|---|---|---|
| `window.kind` | `being_hit` | a `being_hit` entry that is not this shape stays unsupported |
| `window.melee_only` | true. A ranged attack does not offer it | without it, the entry stays unsupported |
| `window.requires_sight` | true. The reactor must see the attacker (`rules5e::sight`) | without it, the entry stays unsupported |
| `effect.kind` | `ac_bonus` | other effects on `being_hit` stay unsupported |
| `effect.bonus` | integer 1..30 | `parry: bonus must be an integer 1..30` |
| monster | not a character | `parry: only valid on monsters` |

What the sentences fix:

* **Adds N to its AC against one melee attack that would hit it.** The window is `ReactionTrigger::BeingHit`, after the roll and before damage, only when the attack would hit. Taking it adds N to `AttackContext::self_ac_bonus` for that attack only. `evaluate_hit` reads it. A total that met AC and is now short of AC + N misses. A natural 20 still hits. The bonus is not `reaction_ac_bonus` and it does not last until the creature's next turn. It does not emit `AcBonus`. The Shield spell still does both of those.
* **Must see the attacker.** `requires_sight`. Blinded, with no sense that still sees, does not offer it. An invisible attacker the reactor cannot see does not offer it. No sight hook: `sight()` reports that the reactor can see, the same as other `requires_sight` reactions.
* **Must be wielding a melee weapon.** A non-ranged attack with `weapon_dice_base` > 0. That field is set when the action has a `weapon` key and is not a natural attack. A natural attack (the marilith's tail) does not count. A ranged weapon attack does not count. The v0 wield model has no separate hand. Clearing those attacks is not wielding a melee weapon.
* **A reaction, one per round.** `reaction_used`, cleared at the start of the creature's turn. The loader sets `ReactionPolicy::Auto` for `BeingHit`. Auto spends the reaction only when option 0 would turn the hit into a miss. That is the existing BeingHit rule. A bonus that cannot change the hit is not spent.

The render signal is the existing `ReactionTaken` event (the feed line "REACTS") and the existing `react` clip. No new clip id.

No new `EventKind`, `ActionKind`, `Combat::hash` tag, or `SIM_EVENTS` tag. `kSimEventSchemaVersion` stays 14. No new hash tag. `ReactionEffectKind::SelfAc` is appended after `WearerAc` (value 6). `self_ac_bonus` is not stored and not hashed. Replay re-runs the attack. The Auto decision is not logged.

`srd51.monster.noble`, `srd51.monster.bandit_captain`, `srd51.monster.knight`, `srd51.monster.gladiator`, `srd51.monster.erinyes`, and `srd51.monster.marilith` author this reaction. Knight Leadership stays description only. Marilith Reactive (a reaction on every turn) and the tail's automatic hit stay description only. The ledger partial marks and the partial count stayed until the Parry ledger flip (#539), which flipped noble, bandit captain, gladiator, and erinyes; knight and marilith stay partial. Counts in this file are unchanged.

## 81. Multiattack conditions (Phase 2.2: `distinct_targets`, `after_hit_same_target`, `in_place_of_one`, `lead_in_place_of`, `lead_required`)

SRD 5.1 prints conditions inside some Multiattack actions. These multiattack option keys (monster@5 only; a monster@4 file is a load error) make them rules legality: `step` refuses an Attack that breaks one, and `legal_actions` does not list it. They are static `AttackSequence` data. They are not hashed, and the per-turn progress (`TurnBudget::seq_targets`, `seq_n`, `seq_last_target`, `seq_last_hit`, `seq_alt_used`) is not hashed either: replay re-runs the attacks. No EventKind, ActionKind or sim-event tag is added. The shared check is `rules5e::multiattack_refusal`. None of these keys combines with `count_dice`, `free_rider` or `engulf_both_hits`.

* **`distinct_targets: true`.** No two attacks of the option at the same creature. The option has 2 to 8 attacks. Tyrannosaurus rex: "It can't make both attacks against the same target." Refusal: `multiattack: these attacks can't be made against the same target`.
* **`after_hit_same_target: [attack ids]`.** Each listed attack of the option, never the first, is legal only when the attack just before it in this Multiattack hit, and only against that creature. Grick: "If that attack hits, the grick can make one beak attack against the same target." A swing lost to a ward (Sanctuary with no alternate) counts as a miss at no creature. Refusal: `multiattack: only after the previous attack hits, and only against that target`.
* **`in_place_of_one: {attack, while: "flying"}`.** That other attack action of the creature may fill any one slot of the option (one `AttackSequence::Alternate` per distinct slot, `while_flying` set; `one_alternate` on the sequence). It is legal only while the creature is flying: `alt_ft` > 0 with a fly speed and not prone, which is sim's `Combat::airborne` test. Only one slot per Multiattack. Not with `instead`. Wyvern: "While flying, it can use its claws in place of one other attack." Refusals: `multiattack: that attack replaces another only while flying`, `multiattack: only one attack can be replaced`.
* **`lead_in_place_of: [a, b]`** (with `lead_action`, section 61). The lead save takes the place of one of the two attacks, each made once in the option. The armed copy drops the first and its other slot also accepts the dropped one. The plain option stays as authored. Chimera: "When its fire breath is available, it can use the breath in place of its bite or horns." The plain option is bite, horns, claws. Fire Breath arms horns (or bite), then claws. "Available" is the recharge row: an expended Fire Breath can't be used (`action has not recharged`). Not with `after_hit_same_target` or `lead_required`.
* **`lead_required: true`** (with `lead_action`). While the lead action can be used, the plain option is refused (`multiattack: its lead action comes first while it can be used`). "Can be used" is the save action's own cast check (recharge row, possession, incapacitation, components) and the Change Shape own-actions list. Using the lead arms the attacks as in section 61. Once it is expended, the plain option is legal. Nalfeshnee: "The nalfeshnee uses Horror Nimbus if it can."

**Order.** As for every declared option, the attacks follow the declared order (`multiattack_accepts`). A lead action comes first. This section does not change that.

**AI.** The built-in policy never sends a refused attack. When a condition refuses the next attack at the current target, it makes that attack at the first other hostile in reach that `legal_actions` lists (combatant order). With none, the turn ends. Example: the tyrannosaurus tail after the bite. While a `lead_required` lead can be used and the policy would start that option, it uses the lead (an area save aimed at the target that catches a hostile and no ally). Otherwise it makes a plain attack. The policy never uses an `in_place_of_one` alternate.

`srd51.monster.grick`, `srd51.monster.tyrannosaurus_rex`, `srd51.monster.chimera`, `srd51.monster.wyvern` and `srd51.monster.nalfeshnee` author these keys. Tests are in `engine/core/sim/tests/multiattack_conditions_tests.cpp`. The ledger partial flags and counts were unchanged by this section when it landed. T&C's post-merge ledger review (#540) then flipped the wyvern, nalfeshnee, tyrannosaurus rex, grick and chimera to complete (296/4/137 -> 296/4/132).

## 82. Jumping (SRD 5.1 Strength, long jump and high jump)

A Move may set `ActionRequest::jump_kind`: 0 none, 1 long jump, 2 high jump. `jump_kind` 0 with `jump_ft` is the B8 label (§38) and is unchanged. The caller does not send a running start. The engine derives it.

**Same turn.** The SRD says "if you move at least 10 feet on foot immediately before the jump." The engine reads that as this turn. `TurnBudget::runup_ft` is reset with the turn budget, so feet from an earlier turn do not count. `EncounterState::runup_broken` is cleared at the start of the turn as well.

**Running start.** At least 10 feet of the creature's own walking, on foot, immediately before the jump. A checked jump locks that answer for the rest of the jump. These break it: an action or a bonus action by the jumper (Attack, CastSpell, Dash, Disengage, Dodge, Help, Hide, Ready, UseFeature, StandUp, and the other turn actions); standing up; fly, swim, climb, burrow, crawl, a vertical move, or a `jump_ft` label; forced movement, teleport, or drag of the jumper. Heal, AbilityCheck, EndConcentration, GazeResponse and AppearanceResponse do not break it. A reaction or an opportunity attack against the jumper does not break it when the jumper is not moved. Jump tiles do not count as the run-up for a later jump.

**Limits.** Long jump: Strength score with a running start, otherwise half. High jump: 3 + Strength modifier with a running start, otherwise half. The half is `halved_speed_ft`, which is `effective_speed`'s exhaustion halving (`s /= 2`). That divides in integers, so it floors. The score is the effective Strength. Usable distance is then the last whole 5 foot tile (`jump_usable_ft`): Strength 17 standing is 8 feet, which clears 5 feet. That cutoff is an engine grid limit. Movement cost is the feet cleared (tiles × 5). Difficult terrain under the path adds nothing. A jump over the limit or over the movement left is refused. A prone creature cannot jump.

**Long jump.** `CommandKind::Jump` names the landing tile. A `jump_kind` 1 Step is the same jump for one adjacent tile: its landing must be standable, its altitude is measured from its take-off, and it is not a tile of a longer per-step jump. Any other Step stays adjacent-only. The engine checks the whole line before it moves anyone: each tile is walkable or open air, hostile passage is the size rule, the landing is standable, the step-up is from the take-off to the landing, the distance and the movement are enough, and a frightened jumper does not end a tile closer to the source. A refused jump moves nobody and spends nothing. The command then walks the straight 8-way line one tile at a time through `do_step`. There is no second movement or altitude path. Opportunity attacks and zones apply as for a walk. The command is not logged and not hashed: each tile is an ordinary Move, and 0xE4 is unchanged.

The named tile is the landing. The DC 10 Dexterity (Acrobatics) check runs only there, and only when that tile is difficult. A middle tile the jump continues past never rolls. If the jumper reaches a tile and the jump stops there (downed, with no interrupt), that tile is the landing for the check and for altitude, in live play and on replay.

**Land first.** This is an engine limit of the no-new-tag contract, not an SRD rule. SRD 5.1 does not forbid a second long jump. With no new tag and no logged jump command, replay and the renderer take a run of `jump_kind` 1 Moves as one jump, so a second long jump with nothing between them would land the check and the altitude on the wrong tile. After a completed long-jump landing, another long jump is refused (`land first`) while that jump's leg is still open. Heal, AbilityCheck, EndConcentration, GazeResponse and AppearanceResponse are logged, and they do not count as doing something else: they leave the leg open, so the next long jump is still refused and does not inherit the first jump's running start or the feet it already used. The lock lifts when the leg closes. That is a walk on foot, an action or a bonus action, a non-jump move (fly, swim, climb, burrow, crawl, a vertical move, or a `jump_ft` label), a forced move, teleport, or drag of the jumper, or the turn ending and replacing the budget. It applies to a second `Jump` and to a `jump_kind` 1 Step. The refusal is at the start of the jump, before any tile, so a refused jump moves nobody and spends nothing. The later tiles of the jump already underway still share that one leg. It is how one jump stays one run in the log without a new tag. A jump that stops early on a reached tile is that landing.

A middle tile may be open air, and only open air among non-walkable tiles. A climbable wall is refused (`tile not walkable`). A middle open-air tile does not fall, including on a chunk@3 map whose gap is lower than the edge. Altitude is settled on the landing: the walk step-up (5 feet) is measured from the take-off ground to the landing ground, and a drop on the landing uses `step_altitude` and the existing fall. A jump fall that leaves the jumper on open air at altitude 0 closes the jump, so the turn can end.

A checked jump uses the normal hostile-space rule on middle and landing tiles: it passes through a hostile only when that creature is at least two sizes larger or smaller. The Deadly Leap landing exception (§38) stays on `jump_kind` 0.

**Open air.** While a checked jump is still open and the jumper is on open air at altitude 0, the jumper cannot act and cannot end the turn (`cannot act while jumping over open air`, `landing tile is not standable`). A flyer at altitude 0 who is not mid-jump can end the turn. Engine reading: if an interruption leaves the jumper over open air (downed, incapacitated, or the move stopped), the jumper falls through `step_altitude` from the take-off ground, the jump closes, and the jumper can end the turn.

**High jump.** `CommandKind::Jump` with `to` the current tile, or a Step to that tile. Each high jump is its own complete hop. It does not continue a previous hop's leg, so a second high jump is checked against its own high-jump limit (running or standing, from the run-up rules) and the movement left. It spends the usable feet and writes no `alt_ft`. No `AltitudeChanged`. The feet added to `TurnBudget::jumped_ft` are the height actually cleared, already capped by that hop's own limit and the movement left (an over-limit or over-movement request is refused and adds nothing). The turn total still feeds the bulette Deadly Leap gate. A `jump_kind` 0 label is unchanged. The Moved flag is the render hop.

**Leap.** Optional `leap` on a trait: `{long_ft, high_ft, needs_run}`. Added in place (monster schema unchanged, event schema 14). A set distance replaces the Strength limit. `needs_run` false applies it with or without a running start. `needs_run` true applies it only to that running jump; the other jumps stay on Strength. Omitted distance means Strength. Authored from 5e-database `a6212be`: bulette Standing Leap 30 / 15, `needs_run` false; giant toad 20 / 10, `needs_run` false; giant frog 20 / 10, `needs_run` false (the file was already authored); lion Running Leap long 25, `needs_run` true. The frog (10 / 5) is not authored.

**Events.** `Moved.c` bit3 is `kMovedJump` (8), set only when `jump_kind` is not 0. No new `EventKind`. No new hash tag: `jump_kind` is a trailing byte of 0xE4 only when non-zero. `kSimEventSchemaVersion` stays 14. `0xEC` is creature lights (§84). 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

**Rendering.** R&P recovers the hop from the existing stream. A run is the maximal sequence of depth-0 `Moved` events for one actor with bit3 set, and another logged request by that actor ends it. Dodge is such a request: it emits no `Moved`, and a renderer that keeps only `Moved` events would otherwise join the jump before it to the jump after it. Take-off is the actor's tile before the first `TileMoved` of that run (the tile occupied when the first jump `Moved` was logged; the previous log `to` for that actor, or the spawn tile). Landing is the tile of the last `TileMoved` of the run, which is also the `to` of the last jump Move in the log. A high jump logs no `TileMoved`; take-off and landing are that same tile. Intermediate tiles are the crossed path. A second long jump cannot start while the leg is open (`land first`), so one run is one jump.

**Deferred.**

* Arm reach (half the creature's height). The engine has no creature height.
* The GM-option obstacle check (DC 10 Strength (Athletics), "otherwise you hit it" is undefined, and no low-obstacle tile exists).
* The GM-option higher jump (Strength (Athletics) to jump higher).
* A high jump onto a ledge. The hop does not change altitude, and the height is often not a multiple of 5 feet.
* Spells and class features that change jump distance (Jump, Step of the Wind, Second-Story Work, and the rest).
* AI use of jumps. The built-in policy does not set `jump_kind`.
* A second long jump with no walk or action in between. `land first` refuses it. That is the engine limit above, not an SRD rule.

## 83. Phase 2.3 spell mechanics (`repeat`, `heal_caster`, `if_chosen_ability`, `lost_on_end`, `chosen_fall_guard`, zone `unoccupied`)

Main 9b098c23 (#540) uses §80 (Parry) and §81 (Multiattack conditions) and does not use §83, so this section stays §83.

Phase 2.3 adds the spell@1 keys below for the SRD 5.1 spells Vampiric Touch, Enhance Ability and Flaming Sphere, and a content-only specimen for Sleet Storm. The specimens are in `tests/validate/fixtures/phase2_3`. Tools & Content packs them into `srd51.core` after merge, so the counts in `docs/SRD_SPELLS_DEFERRED.md` do not move in this change. Call Lightning and Wind Wall stay deferred (see the end of this section).

| key | where | rule | loader / validator error |
|---|---|---|---|
| `repeat: {action: action}` | spell | Vampiric Touch: "Until the spell ends, you can make the attack again on each of your turns as an action." Concentration spells whose first effect is a `spell_attack` only. | `repeat needs a concentration spell`; `repeat needs a spell_attack as the first effect` |
| `heal_caster: half_damage` | `spell_attack` (first effect) | "you regain hit points equal to half the amount of necrotic damage dealt": half, rounded down, of the damage of the spell's damage type actually dealt: after immunity, resistance and vulnerability and after a reduce-damage reaction (Uncanny Dodge, Deflect Missiles) or a Bound transfer. There is no cap at the hit points (or temporary hit points) the target had left: a target at 3 hit points hit for 12 necrotic heals the caster 6. The heal goes through `heal_hp` / `commit_healing`: it stops at the caster's hit point maximum, and `NoHealing` (Chill Touch) and `no_regain_hp` block it. | `effects[N]: heal_caster is only allowed on the first effect` |
| `if_chosen_ability: <ability>` | `temp_hp` | Granted only when the cast's chosen ability (`ActionRequest::mark_ability`) is this ability (Bear's Endurance: `con`). | `effect if_chosen_ability needs an apply_modifier with modifier ability chosen` |
| `lost_on_end: true` | `temp_hp` | "which are lost when the spell ends". | `effect lost_on_end needs a concentration spell` |
| `chosen_fall_guard: {ability, max_ft}` | `apply_modifier` with `modifier.ability: chosen` | Cat's Grace: "The target also doesn't take damage from falling 20 feet or less if it isn't incapacitated." Kept on the applied row only when the chosen ability is `ability`. | `effect chosen_fall_guard needs modifier ability chosen` |
| `zone.unoccupied: true` | zone | Flaming Sphere: "in an unoccupied space of your choice within range". | `zone: unoccupied needs anchor point` |

**Chosen ability without a mark.** Before Phase 2.3 a `modifier.ability: chosen` row needed `scope: {target: marked}` (§ on the generic mark, 7.2zc). That error now applies only when the spell has a marked row: in an unmarked spell (Enhance Ability) the ability is the cast's own choice, made once for the cast, and every target gets it. The existing case `tests/validate/cases/mark_chosen_without_scope` still fails with the same wording.

**Repeat (rules).** The cast leaves a `no_condition` `ActiveSpellEffect` on the caster with the spell's duration and slot level. It holds the concentration, so concentration ending (a new concentration spell, a failed Constitution save, incapacitation) ends the spell. A later `CastSpell` request with `sustain` and the target makes the attack again. It spends the action and no slot, at the cast's slot level (`spell_level` 0 or that level), with no components, no `SpellCast` event or reaction window and no Slow d20, because it is not casting a spell. Ward saves (Sanctuary) still apply, and the attack still ends the attacker's Invisibility. It ends with `SpellResolved` as before. It is refused when the caster is not concentrating on the spell (`repeat: not concentrating on that spell`) and with metamagic or innate casting (`repeat: not a cast`). The request is already logged and hashed (`sustain`, the existing log byte). The AI does not use the repeat yet.

**Range self with a melee spell attack.** "Make a melee spell attack against a creature within your reach" with range Self reaches like Touch (5 ft, `SpellDef::range_ft` 5). No other spell@1 document has range self with a `spell_attack`.

**Temporary hit points lost at the end.** A `lost_on_end` grant that takes effect keeps an `ActiveModifier` TempHp row (the record Heroism already keeps). When that row ends for any reason except replacement, the target's temporary hit points drop to 0. Temporary hit points don't stack: when a larger pool from another source replaces this one, the row is removed (ModifierExpired reason 2), so the other source's pool is never taken. A grant smaller than the pool the creature already has does nothing and leaves no row.

**Falling.** `land_fall` rolls no damage, and so leaves the creature standing, when a row on it has `fall_guard_ft` at least the distance fallen and the creature isn't incapacitated.

**Unoccupied anchor.** Sim `legal_zone_tiles` drops tiles that a creature occupies when `zone.unoccupied` is set. Flaming Sphere is a 5-foot-diameter sphere (one tile). Its zone is the 5-foot radius around that tile, which is "within 5 feet of the sphere" for the end-of-turn save.

No new `EventKind`, `ActionKind`, `Combat::hash` tag or `SIM_EVENTS` tag is claimed. `kSimEventSchemaVersion` stays 14. The new fields are static content and are not hashed. The holder effect and the TempHp record use the existing effect and modifier digests. Existing content sets none of the keys, so no golden or pin moves.

Deferred, and not approximated:

* **Vampiric Touch.** Nothing beyond the AI hand-off.
* **Enhance Ability.** Bull's Strength's doubled carrying capacity has no engine model; the advantage on Strength checks is modelled. At higher levels, each target gets the same chosen ability: a different choice per target is not expressible (one `mark_ability` per cast).
* **Flaming Sphere.** Moving the sphere with a bonus action (up to 30 feet, ramming a creature), the stop at barriers and the jump over pits, igniting unattended flammable objects, and the bright and dim light.
* **Sleet Storm.** Dousing exposed flames in the area, and the concentration save for a creature concentrating in the area (the SRD does not say when it is made).
* **Call Lightning** (whole spell). SRD 5.1: the storm cloud is a cylinder 10 feet tall with a 60-foot radius, "centered on a point you can see 100 feet directly above you". SRD 5.1: "When you cast the spell, choose a point you can see within range." Exact modelling needs two things the engine lacks: (1) "The spell fails if you can't see a point in the air where the storm cloud could appear (for example, if you are in a room that can't accommodate the cloud)": there is no ceiling-height or open-air data; (2) "outdoors in stormy conditions" (control of the existing storm and +1d10 damage): there is no weather model. Treating every cast as outdoors, clear and with room for the cloud would approximate the spell.
* **Wind Wall** (whole spell). SRD 5.1: a wall up to 50 feet long, 15 feet high and 1 foot thick, "in any way you choose so long as it makes one continuous path along the ground"; a Strength save (3d8 bludgeoning, half on a success) for each creature in its area when it appears; it keeps fog, smoke and other gases at bay, Small or smaller flying creatures or objects can't pass through it, loose lightweight materials are flung upward, ordinary arrows, bolts and projectiles aimed at targets behind it automatically miss (boulders and siege projectiles are unaffected), and creatures in gaseous form can't pass through it. The zone shape is only a straight line, the sim refuses wall zones ("zone: walls and rings are not supported by sim yet"), and the projectile, flyer and gas rules have no hook in attacks, movement or zones.


## 84. Creature lights (`emits_light`, trait `ignited_illumination`)

SRD 5.1 text from 5e-database commit `a6212be` (`src/2014/en/5e-SRD-Monsters.json`):

> Magmin, Ignited Illumination: "As a bonus action, the magmin can set itself ablaze or extinguish its flames. While ablaze, the magmin sheds bright light in a 10-foot radius and dim light for an additional 10 ft."
> Nightmare, Illumination: "The nightmare sheds bright light in a 10-foot radius and dim light for an additional 10 feet."
> Azer, Illumination: "The azer sheds bright light in a 10-foot radius and dim light for an additional 10 ft."
> Giant Fire Beetle, Illumination: "The beetle sheds bright light in a 10-foot radius and dim light for an additional 10 ft."

`dim_ft` is the extra distance past the bright radius, so 10 and 10 reach 20 ft. Distance is Chebyshev tiles times 5 ft, the same rule as a torch. The light is not magical and does not illuminate a Darkness zone.

`emits_light` `{bright_ft, dim_ft}` is the existing optional monster@5–@7 key. The loader reads it. Absent means no always-on light. `srd51.monster.nightmare` authors 10/10. Azer and giant fire beetle already authored 10/10; they shed that light when a combat has a light driver. That is the printed trait. Combats with no driver are unchanged, and the light is not hashed.

`ignited_illumination` `{bright_ft, dim_ft}` is a trait effect, not an `emits_light` toggle flag. It is a bonus action through the existing `UseFeature` (`FeatureSpec::cost` 2). Each use flips the spawn's ablaze bit and emits `FeatureUsed`. No new `ActionKind` and no new `EventKind`. Refused when the bonus action is spent, it is not the creature's turn, or the creature is incapacitated. Monster@5 or later, monsters only. Carrying it together with `emits_light` is a load error. A second declaration with the same radii adds nothing.

The magmin starts **not ablaze**. a6212be does not print an initial state. A scenario or chunk spawn may set `overrides.ablaze` true (optional boolean). Absent or false leaves it dark. Old scenarios and old chunks omit the key and load unchanged. `scenario@1` copies an optional actor `ablaze` into that override only when true.

The flame goes out on death and when the creature is removed. It stays lit while the magmin is unconscious. Death clears the bit on the committed step that observes `dead`. Unconscious does not.

`Combat::hash` tag **0xEC** folds only while some combatant with this trait is ablaze: a u32 count, then those ids in `combatants` order. A fight that never lights a magmin hashes as before. Always-on `emits_light` is static and claims no tag. `log_hash` is unchanged: the toggle is the existing `UseFeature` feature id. Replay runs the same flip and the same death clear. The next free tag was **0xED** when this section landed (#535, commit 162be316); #544 later moved it to **0xEE**. The current tag registry is docs/SIM_EVENTS.md. `kSimEventSchemaVersion` stays 14. `kMonsterSchemaVersion` stays 7. The new kind is optional, so a file that omits it loads as before.

The light id is `kCreatureLightIdBase` (`0x20000000`) plus the combatant's index, so it does not collide with equipment ids (from 1) or interim carried lights (from `0x40000000`). The source sits on `carrier_centre`. The driver appends one source per living carrier (not dead, not gone). Rules sight and fog of war both read that frame. No game-side producer is required.

The preset is presentation only. Named ids: `magmin`, `nightmare`, `azer`, `giant_fire_beetle`. Magmin, nightmare and azer use the torch glow `rgba8(255, 170, 70)`. Giant fire beetle uses `#FF7A3C` (`rgba8(255, 122, 60)`), same alpha and torch flicker. Any other id, including a missing one, is the torch preset `srd51.core.light.torch`.

The built-in AI does not toggle the flame.

Deferred, not this section: will-o'-wisp variable illumination, fire elemental illumination, the warlock invocation Devil's Sight (a different sentence), and light by height (lighting stays 2D; a flying nightmare lights the tile under it). Ledger rows are not flipped here.

Limitations: the light is read from the spawn archetype on the slot. A form does not replace it. No authored carrier of this light changes shape. The ablaze bit stays on the slot, not on `FormStats`. Change Shape REPLACE (§92) is the exception: giant fire beetle Illumination carries with the form and drops on revert.

## 85. Devil's Sight (monster@5 trait `devils_sight`)

SRD 5.1 text from 5e-database commit `a6212be` (`src/2014/en/5e-SRD-Monsters.json`):

> Barbed, bearded, bone, horned, and ice devils: "Magical darkness doesn't impede the devil's darkvision."
> Lemure: "Magical darkness doesn't impede the lemure's darkvision."

Every authored carrier also has darkvision 120 ft. The warlock invocation is a different sentence ("You can see normally in darkness, both magical and nonmagical, to a distance of 120 feet") and is not this trait.

```json
{ "id": "devils_sight", "name": "Devil's Sight", "effect": { "kind": "devils_sight" } }
```

| key | rule | loader error |
|---|---|---|
| (none) | `kind` only | `devils_sight: unknown key '...'` |

Monster@5 or later, monsters only. A file that declared an older version, or a character, is refused. A second declaration adds nothing. The flag is `Combatant::devils_sight`. It is static, copied at spawn, and not hashed. No new `EventKind`. No new hash tag. `kSimEventSchemaVersion` stays 14. `kMonsterSchemaVersion` stays 7. Creature lights (§84) claim **0xEC**. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

What the sentence does:

* **Only magical darkness, only inside darkvision.** `derive_sight` and fog-of-war `perceived_light` skip the magical-darkness block when the viewer has the flag and the distance is within `darkvision_ft`. At 120 ft a devil sees. At 125 ft magical darkness blocks sight as usual.
* **As in dim light.** Darkness raised by darkvision is dim light, which is lightly obscured. The creature can see. Sight-based Perception has disadvantage (`passive_sight_penalty` -5). It is not blindness, and it is not sight as in bright light.
* **Mundane darkness is unchanged.** A devil and another creature with the same darkvision see mundane darkness the same way.
* **Other blocks stay.** Fog stays a block. The Darkness spell also sets `heavy_obscured` on its tiles; that flag is the darkness, and Devil's Sight ignores it inside darkvision, on the subject tile and on a line whose every Heavy tile is magical darkness. A Heavy tile that is not magical darkness, including fog on the line, still blocks. A tile that is both magical darkness and a separate heavy zone cannot be told apart, so it is read as the darkness. No line of sight, the Blinded condition, and a creature with no darkvision are unchanged. The flag does not grant a new sense.

`srd51.monster.barbed_devil`, `bearded_devil`, `bone_devil`, `horned_devil`, `ice_devil`, and `lemure` author the kind. Ledger rows are not flipped. Bone Devil and Lemure are the unlock candidates (BESTIARY_STALE_AUDIT §2.16 for the lemure's Hellish Rejuvenation). Flips belong to Rules and T&C.

The flag stays on the creature. `FormStats` does not carry it. No authored devil is a shapechanger.

Deferred: will-o'-wisp variable illumination, fire elemental illumination, the warlock invocation, and light by height. Darkmantle Darkness Aura is §86.

## 86. Monster zones and clouds (`create_zone`)

SRD 5.1 text from 5e-database commit `a6212be`, quoted in the action `description`:

> Octopus, Ink Cloud (Recharges after a Short or Long Rest): "A 5-foot-radius cloud of ink extends all around the octopus if it is underwater. The area is heavily obscured for 1 minute, although a significant current can disperse the ink. After releasing the ink, the octopus can use the Dash action as a bonus action."
> Giant Octopus, Ink Cloud: the same sentence with a 20-foot radius. The giant octopus is Large (2x2).
> Darkmantle, Darkness Aura (1/Day): "A 15-foot radius of magical darkness extends out from the darkmantle, moves with it, and spreads around corners. The darkness lasts as long as the darkmantle maintains concentration, up to 10 minutes (as if concentrating on a spell). Darkvision can't penetrate this darkness, and no natural light can illuminate it. If any of the darkness overlaps with an area of light created by a spell of 2nd level or lower, the spell creating the light is dispelled."

`create_zone` is an action kind on monster@5, monster@6, and monster@7. `kMonsterSchemaVersion` stays 7. A file that omits the kind loads as before. It compiles to one synthetic Zone `SpellDef` (`is_spell` false, so no `SpellCast` window and not Counterspellable). `id` is `spell_id_of("<monster id>#<action id>")`.

| key | rule |
|---|---|
| `zone.shape` | `sphere`, `cylinder`, or `cube`. `line` is refused. |
| `zone.size_ft` | 5..65530, a multiple of 5. |
| `zone.anchor` | `point` stays where it was released. `self` is a creature anchor and moves with the user. |
| `zone.flags` | The existing zone flags. `light_obscured` and `heavy_obscured` together are refused. |
| `zone.footprint_fixed` | Optional. Only a point sphere or cylinder. The cast snapshots the footprint. Coverage is that rectangle plus `size_ft` past every edge. A 20-foot cloud on a 2x2 reaches 4 tiles past every edge. The zone does not follow a later move. |
| `duration_rounds` | The zone lasts this many rounds. Exclusive with `concentration`. |
| `concentration.max_rounds` | The user concentrates, and the zone also ends after this many rounds. Exclusive with `duration_rounds`. |
| `usage` | The existing usage object. `per_rest` short is refilled by a long rest as well. |
| `requires_water` | Refused with `not underwater` unless `EncounterHooks::underwater` is true. An empty hook is false, and nothing is spent. |
| `then_bonus_dash` | After the zone resolves, Dash is a bonus action for the rest of that turn only. |

Ink Cloud uses `footprint_fixed` and anchor `point`, not `self`. The octopus cloud is 5 feet and the giant octopus cloud is 20 feet, both `heavy_obscured` (4), 10 rounds, `per_rest` short, `requires_water`, `then_bonus_dash`. Darkness Aura is anchor `self`, flags `heavy_obscured` and `magical_darkness` (4|8), concentration up to 100 rounds, `per_day` 1. It is not `footprint_fixed`.

`Combat::underwater` is true only when every footprint tile is Grid water and the feet are at or below the surface (absolute height 0 or less). Sim installs it on `EncounterHooks::underwater` next to `zone_contains`. `EncounterHooks::footprint_anchor` returns the min corner and the side. The cast writes `ActiveZone::anchor_x`, `anchor_y`, and `anchor_n` from that snapshot. `anchor_n` 0 remains a single tile, so Fog Cloud, Darkness, and Web keep their coverage and their hash.

`zones_digest` (Combat::hash tag **0xAB**) appends sub-byte **0xF2** at the end, after the `action_lost` byte. 0xF2 is not a registry tag and does not take the next free tag. It is emitted only when some active zone has a non-zero `anchor_n`, and then one `anchor_n` byte follows per zone, in zone order. A fight whose zones all have `anchor_n` 0 omits the sub-byte, so those digests stay byte-identical. Inside `zones_digest` the other single bytes are field values, not markers: `slot_level`, `concentration`, `timed.kind`, `has_anchor_tile`, each `fired.group`, `has_end_tile`, `side`, `ring`, `feature`, each zone-bound effect's `condition`, and `action_lost`. None of them is a constant tag, so 0xF2 does not collide with another marker in this digest.

`Combat::hash` tag **0xED** folds only while `TurnBudget::bonus_dash_grant` is set: a u32 count of 1, then the current actor. The next turn replaces the budget, so the grant is gone. A fight that never grants it hashes as before. `log_hash` is unchanged. No new `EventKind`. No new `ActionKind`. `kSimEventSchemaVersion` stays 14. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87).

The built-in AI does not choose a `create_zone` action.

Deferred, not this section: a significant current dispersing Ink Cloud; Darkness Aura dispelling a light spell of 2nd level or lower (`dispels_light` is not a sim flag); sight in a combat with no light driver (those fights stay Bright and clear, so a zone does not block sight there). Ledger rows are not flipped. Darkmantle stays partial for attach. The counts on `docs/SRD_MONSTERS_DEFERRED.md` are 301 authored, 1 deferred, 110 partial.

## 87. Gust of Wind (SRD 5.1)

SRD 5.1 text from 5e-database commit `a6212be` (`src/2014/en/5e-SRD-Spells.json`):

> A line of strong wind 60 feet long and 10 feet wide blasts from you in a direction you choose for the spell's duration. Each creature that starts its turn in the line must succeed on a strength saving throw or be pushed 15 feet away from you in a direction following the line.
> Any creature in the line must spend 2 feet of movement for every 1 foot it moves when moving closer to you.
> The gust disperses gas or vapor, and it extinguishes candles, torches, and similar unprotected flames in the area. It causes protected flames, such as those of lanterns, to dance wildly and has a 50 percent chance to extinguish them.
> As a bonus action on each of your turns before the spell ends, you can change the direction in which the line blasts from you.

Casting time 1 action, range Self, components V S M (a legume seed), duration up to 1 minute, concentration. Level 2 evocation. Classes: druid, sorcerer, wizard.

The spell is a creature-anchored blast line: `shape` `line`, `length_ft` 60, `width_ft` 10, `anchor` `creature`. The cast and the redirect name an aim tile (`has_zone_dest`). Sim accepts that aim only when it lies on one of the eight grid rays from a tile of the caster's footprint: a cardinal step, or a diagonal whose absolute deltas are equal. Every footprint tile that names a ray must name the same ray. Any other aim is refused with `zone: a blast line aims along one of the eight grid directions`. That eight-ray limit is an engine limit. An even footprint can name a cardinal ray: a Large caster stores east when the aim tile is due east of either row of its footprint. The any-footprint-tile rule refuses a few near-footprint aims (8 for Large, 12 for Huge, 16 for Gargantuan). Sim stores the unit step (`ActiveZone::dir_x` / `dir_y`, each -1, 0, or 1). The tie-break is derived only from the stored direction, applies only to zones with dir != 0, and uses no RNG and no iteration order. The line is 2 tiles wide and 12 tiles long, starting at the first tile row past the caster's footprint edge in the chosen cardinal direction; across the line it covers the footprint's centre tile (the lower of an even pair) and the next tile toward +x/+y. Cross columns and rows are {mid, mid+1}, with mid = p + (n-1)/2. Offsets from p: n=1 +0/+1, n=2 +0/+1, n=3 +1/+2, n=4 +1/+2. On a diagonal, the line is the 12 tiles stepping diagonally from the footprint's front corner, plus the same 12 tiles shifted one tile along x back toward the caster. The front corner is NE (px+n-1, py), SE (px+n-1, py+n-1), SW (px, py+n-1), NW (px, py). Every shape is 24 tiles before bounds and line-of-sight clipping, and never covers the footprint. The line needs an unobstructed straight line from the caster, the same gate Lightning Bolt uses. A wall line still uses `length_ft` and `height_ft` and stays unsupported by sim.

The start-of-turn row is a Strength save. On a failure, `forced_move` `{mode: line, feet: 15}` pushes along the stored direction through the existing forced-movement hook. A wall or another blocked tile stops the push short. A success does not push. The save is not made when the line appears, only when a creature starts its turn in the line.

A creature that starts a step in the line and ends it closer to the caster spends 2 feet of movement for every 1 foot. Closer is measured to the caster's whole footprint (`rect_distance`). Difficult terrain still adds its own extra foot, so a closer step through difficult terrain costs 3 feet per foot. A step that does not close the distance is unchanged. The line follows the caster.

`redirect` `{cost: bonus_action}` spends the bonus action and stores a new direction. The SRD allows this on each of the caster's turns before the spell ends, including the turn of the cast. Concentration ending removes the zone.

`Combat::hash` tag **0xEE** folds the blast direction only while some zone has a non-zero `dir_x` or `dir_y`: a u32 count, then per such zone the zone id, the owner, and `dir_x` and `dir_y` as `int8`. `zones_digest` (tag 0xAB) appends each zone's `gust_round` only after some gas zone has been covered by a blast line. A fight with no blast line hashes as before. `log_hash` already folds the aim tile under 0xB7. No other new hash tag. `kSimEventSchemaVersion` stays 14. `kMonsterSchemaVersion` stays 7. No new `EventKind` or `ActionKind`.

Gas or vapor is decided from each zone spell's own description, not from its name. The loader sets `gas_or_vapor` when that text contains the word gas, vapor, vapour, or fog. While a blast line is active, including the cast, a redirect, and every later step, sim compares tiles. zones have no tile mask, so if the line touches any tile of a gas zone, the whole zone disperses on that zone's own timing (`ZoneEnded` reason 3).

Treated as gas or vapor:

* **Fog Cloud.** The description says "a 20-foot-radius sphere of fog". It also says a wind of moderate or greater speed disperses it, with no delay, so the zone ends as soon as the line covers a tile.
* **Stinking Cloud.** The description says "a 20-foot-radius sphere of yellow, nauseating gas". The same text says a strong wind disperses it after 1 round. The zone stays through the round in which the line first covers it, and ends on a later round while the line still covers it. `gust_round` records the round exposure began. Stinking Cloud's exposure count resets when the line stops covering it.

Not treated as gas or vapor:

* **Darkness.** The description says "Magical darkness". It does not say gas, vapor, vapour, or fog.
* **Entangle.** Grasping weeds and vines. No qualifying word.
* **Grease.** Slick grease on the ground. No qualifying word.
* **Gust of Wind.** A line of strong wind. No qualifying word. The line does not disperse itself.
* **Moonbeam.** A beam of light. "Ghostly flames" is not gas or vapor.
* **Silence.** No sound. No qualifying word.
* **Spike Growth.** Spikes and thorns. No qualifying word.
* **Spirit Guardians.** Spirits. No qualifying word.
* **Web.** Webbing. No qualifying word.
* **Octopus and Giant Octopus Ink Cloud.** The description says "cloud of ink" and "underwater". Ink is not gas, vapor, vapour, or fog. Since §86 these are underwater zones, and the line does not disperse them.

No zone record, so nothing to disperse:

* **Dretch Fetid Cloud.** The description says "disgusting green gas", but the pack leaves it descriptive only. No zone.
* **Vrock Spores.** "Cloud of toxic spores." Spores are not gas, and there is no zone.
* **Steam Mephit death burst.** "Cloud of steam." The text does not say gas, vapor, vapour, or fog, and there is no zone.
* **Dragon, gorgon, and iron golem breath.** Those texts say gas, but the breath is an instantaneous cone, not a zone.
* **Poison Spray.** "A puff of noxious gas." Instantaneous, no zone.
* **Cloudkill** is not in `content/packs/srd51.core`.

Flames stay deferred. `LightDriver` and `light_src` describe light radii, magical light, sunlight, and a lit bit. They do not mark a source as a flame, a candle, a torch, or a protected lantern. Item lights can be lit or doused, and creature lights can be ablaze, but neither is a flame driver. Candles, torches, unprotected flames, and the 50 percent lantern chance are not applied.

No SRD 5.1 monster in `content/packs/srd51.core` lists Gust of Wind. The druid, mage, and archmage prepared lists do not include it. No caster row is wired. Ledger counts are unchanged.

The SRD 5.1 text of this spell does not mention ranged attacks.
## 89. Phase 3: Bestow Curse (`curse_options`, `ActionRequest::curse_option`) (provisional)

SRD 5.1 text from 5e-database commit `a6212be` (`src/2014/en/5e-SRD-Spells.json`, `bestow-curse`):

> You touch a creature, and that creature must succeed on a wisdom saving throw or become cursed for the duration of the spell. When you cast this spell, choose the nature of the curse from the following options:
> - Choose one ability score. While cursed, the target has disadvantage on ability checks and saving throws made with that ability score.
> - While cursed, the target has disadvantage on attack rolls against you.
> - While cursed, the target must make a wisdom saving throw at the start of each of its turns. If it fails, it wastes its action that turn doing nothing.
> - While the target is cursed, your attacks and spells deal an extra 1d8 necrotic damage to the target.
>
> A remove curse spell ends this effect. At the GM's option, you may choose an alternative curse effect, but it should be no more powerful than those described above. The GM has final say on such a curse's effect.

The specimen is `tests/validate/fixtures/phase3/bestow_curse.json`. Tools & Content packs it into `srd51.core` after merge.

| key | rule | loader error |
|---|---|---|
| `curse_options` | `true`. The caster chooses one of the four printed options at cast. Needs a concentration spell whose first effect is an `apply_modifier` with `save: {ability: wis, dc: caster}`. | `curse_options must be true`; `curse_options needs a concentration spell`; `curse_options needs an apply_modifier as the first effect`; `curse_options needs save {ability: wis, dc: caster}` |
| modifier `ability: "chosen"` | Now also allowed on a `save` modifier (saving throws made with the chosen ability), besides `ability_check`. | `modifier ability chosen: ability_check and save modifiers only` |

**Chooser.** `ActionRequest::curse_option` on the CastSpell, in SRD order: 1 chosen ability score, 2 attack rolls against the caster, 3 start-of-turn Wisdom save, 4 extra 1d8 necrotic. Option 1 also needs `mark_ability` 1..6 (Str..Cha); the other options refuse a non-zero `mark_ability`. 0 or above 4 is refused, and so is a non-zero `curse_option` on a spell without `curse_options`. Every refusal happens before the action or slot is spent. No new `ActionKind`.

**Curse rows.** The target makes the Wisdom save against the caster's spell save DC. On a failure the engine writes modifier rows on the target, with the caster as `caster` and the spell as `source`, so they are hashed with the other modifiers:

* Option 1: an `ability_check` row and a `save` row, both disadvantage, both with `has_ability` and the chosen ability. `mod_in_scope` limits each row to that ability.
* Option 2: an `attack_roll` disadvantage row with `when: [{kind: subject_is_caster}]`, as Chill Touch does.
* Option 3: a `CurseWastedAction` marker. At the start of each of the target's turns, after the budget reset, the target makes a Wisdom save against the caster's spell save DC. A failure sets `budget.action = false` and `budget.action_lost = true`; movement and the bonus action remain. A success does not end the curse. The save is rolled only while the curse row exists.
* Option 4: a `CurseExtraDamage` marker. When the curse's caster deals damage to that target with an attack hit (weapon or spell attack, a critical hit doubles the d8) or with a spell (save spells, the `also_damage` component, Acid Arrow's miss half, zone spells, delayed-only and sustained damage, Heat Metal), one extra 1d8 necrotic joins the same damage packet. The extra 1d8 applies once per attack roll that hits, so each Scorching Ray beam that hits gets it. For a spell without an attack roll, the extra applies once per cast per target, on the first damage instance against that target while it is cursed; Heat Metal's sustain damage and zone re-triggers are the exception below. Acid Arrow's delayed tick is the first-damage-instance case for that spell against that target: after a hit, the extra is suppressed on the delayed tick, as coded, and the tick gets the extra only if the curse landed after the hit. Acid Arrow's miss still deals the halved extra. Heat Metal's bonus-action sustain damage and zone re-triggers get the extra on each damage instance. That follows the SRD's literal text, "your attacks and spells deal an extra 1d8". A possible future cap is tracked as a Rules follow-up. If the curse ends and is recast between Acid Arrow's hit and its tick, the tick gets the extra again, because the recast is a new curse. A save for half halves the extra too, rounded down; a save that deals no damage adds no extra (Design ruling 2026-12-23). The extra follows the spell's own halving everywhere: Acid Arrow's miss half and a failed save under Evasion halve it, and a successful Evasion save drops it. Magic Missile is deferred: "Magic Missile gets no Bestow Curse extra damage; SRD 5.1 doesn't say whether it applies once per cast or per dart."

The two marker stats are appended to `ModStat` and are never authored.

**Duration.** The cast also leaves a `no_condition` concentration effect on the target with the spell's duration (10 rounds). When it runs out, the caster's concentration ends, and the curse rows end with it. Concentration ending for any other reason, and Dispel Magic on the target, remove the rows the same way as for other spell modifiers.

**Hash.** `log_hash` tag **0xF0** (provisional) folds `ActionRequest::curse_option` as one byte, only when it is non-zero. Every existing replay and pin is unchanged. The curse rows fold under the existing modifier digest. No new `Combat::hash` tag, `EventKind` or `ActionKind`. `kSimEventSchemaVersion` stays 14. Monster schema stays 7.

**Deferred.** D-5: Remove Curse is not authored; "Remove Curse can't end this curse yet; Dispel Magic can." D-6: "Alternative curses chosen by the GM aren't available." D-7: a slot above 3rd level is refused; "Bestow Curse can be cast only with a 3rd-level slot (concentration, up to 1 minute); casting it at higher levels is not available yet." The built-in AI does not choose a curse option, so it does not cast Bestow Curse.

## 90. Creature summons (`summon`: Find Familiar, Conjure Animals)

SRD 5.1 text from 5e-database commit `a6212be` (`src/2014/en/5e-SRD-Spells.json`). Specimens live in `tests/validate/fixtures/phase3_summons` until Tools & Content packs them. Event schema stays 14. Monster schema stays 7. No new `EventKind` or `ActionKind`. Existing summon state stays on `Combat::hash` 0xAF and `log_hash` 0xBC. Hash tag **0xF1** is reserved for §90 Summons and is not folded: these spells set no new hashed field. 0xED is used by #544's bonus Dash. 0xEE is used by Gust of Wind (§87, #557) and 0xF0 by Bestow Curse (§89, #565). 0xEF (Enlarge/Reduce #552) is claimed by an open PR. The current tag registry is docs/SIM_EVENTS.md. 0xF2 is a gated sub-byte inside 0xAB from #544, not a registry tag. Daylight claims no tag. 0xF1 stays reserved and unfolded.

The mid-combat spawn path already exists (R-G12): `SpellEffectKind::Summon`, `EncounterHooks::build_summon`, `Combat::spawn_summon`, initiative insertion, summoner team, `end_summon` on concentration / 0 HP / encounter end. This section adds the spell@1 `summon` arm and registers `SummonOptions` from that arm in `ContentLibrary::add_spell`.

```json
{ "kind": "summon", "max_count": 1, "initiative": "own", "control": "telepathic",
  "vanishes_at_zero_hp": true, "table": "any",
  "archetypes": ["srd51.monster.owl"] }
```

| key | rule | loader / validator |
|---|---|---|
| `initiative` | `own` (Find Familiar) or `group` (Conjure Animals) | `summon: initiative must be own or group` |
| `control` | `none`, `verbal`, `bonus_action`, `telepathic` | `summon: control must be none, verbal, bonus_action or telepathic` |
| `table` | `any` or `cr_band` | `summon: table must be any or cr_band` |
| `archetypes` | 1..255 unique monster ids | `summon: archetypes must list 1..255 monster ids`; unknown: `summon: unknown archetype '...'` |
| `max_count` | optional 1..255. Absent `table: any` = 1 (Find Familiar: one familiar at a time). Absent `table: cr_band` = the largest printed option count the allowed slots permit: 8 at slots 3–4, 16 / 24 / 32 when `max_slot` allows 5 / 7 / 9. The chosen option's count is still checked separately. | `summon: max_count must be an integer 1..255` |
| `max_slot` | optional 1..9; a higher slot is `summon: choice not allowed` | `summon: max_slot must be an integer 1..9` |
| `vanishes_at_zero_hp` | optional boolean, default true | `summon: vanishes_at_zero_hp must be a boolean` |
| `requires_sight` | optional boolean, default true | `summon: requires_sight must be a boolean` |
| `options` | `cr_band` only: `{count, beast}` for each supplied printed count | `summon: cr_band needs options with a beast for each supplied count` |

First effect only. Cast on the caster. `legal_actions` does not invent the creature list: the caller fills `summon_archetypes`. The `summon` key is optional on spell@1; a file that omits it loads as before.

**Find Familiar.** Print text, SRD 5.1 p.143. Casting time 1 hour, ritual, range 10 feet, instantaneous, material 10 gp consumed. An encounter refuses the hour cast. `requires_sight` is false: the print says "Appearing in an unoccupied space within range" and does not require sight. Available forms are the authored ones: bat, cat, crab, lizard, owl, poisonous snake, quipper, rat, raven, spider, weasel. Combat tests use an action-time clone. The familiar cannot attack on its own turn. The sim cannot start a fight with a familiar already present as a summon: a scenario spawn of the beast form has no `summoner`, so the no-attack and vanish-at-0-HP rules would not apply.

**Conjure Animals.** Print text, SRD 5.1 p.127, including "four times as many with a 9th-level slot". 3rd level, 1 action, 60 feet, concentration. The caster chooses one of the four printed options. "The GM has the creatures' statistics": the encounter or scenario author stands in for the GM and supplies the beast for each option in `options`. If no beast is supplied for the chosen count, the cast is refused (`summon: choice not allowed`). There is no default pick. `max_slot` 4 holds 5th-level and higher scaling. Uncommanded beasts Dodge. Placement still requires sight, matching "that you can see".

Deferred, with the spec disclosures:

* FF-1: "Find Familiar is cast outside combat (1 hour). Familiars are not yet carried into encounters, so a familiar does not appear in fights."
* FF-2: "A familiar keeps the beast creature type of its form; the celestial/fey/fiend choice is not modelled."
* FF-3: "Familiar forms frog, hawk and sea horse are not available yet."
* FF-4: "The octopus familiar form stays deferred. Ink Cloud is the monster zone in §86, so this deferral is the familiar form, not the ink."
* FF-5: "A familiar acts on its own; you cannot direct its specific actions."
* FF-6: "Seeing through your familiar's senses is not modelled."
* FF-7: "Dismissing and recalling a familiar is not modelled." No `ActionKind::Dismiss`.
* FF-8: "Recasting Find Familiar to change your familiar's form is not modelled."
* FF-9: "A familiar cannot deliver touch spells." The print uses the caster's attack modifier; that clause stays deferred with delivery.
* FF-10: covered by FF-1.
* FF-11: not kept. Find Familiar placement does not require line of sight.
* FF-12: Pact of the Chain extra forms are out of this spell's scope.
* CA-2: "Conjured beasts keep the beast creature type; they are not treated as fey."
* CA-3: "You can command conjured beasts to act or to defend; you cannot give a specific order, target or destination."
* CA-4: "Frog, hawk and sea horse cannot be conjured yet."
* CA-6: "The caster chooses which of the four printed options appears. The encounter author supplies the beast for that option. A missing beast refuses the cast."
* CA-9: none of the supplied CR 2 or lower beasts needs a feature aura note beyond the existing sim TODO.
* Higher-slot scaling at 5th, 7th and 9th stays deferred under the D5 hold.
* No shapechange. Encounter end still tears summons down (D15).

## 91. Daylight (spell@1 zone flag `daylight`)

Sections 87–89 and 92 are not used on main `743a2384`. §86 is Monster zones on main, §87 is claimed by Gust of Wind, §88 by Enlarge/Reduce, and §89 by Bestow Curse. §90 is Creature summons on main. §93 is Shapechanger trait extensions on main. §94 is Innate Spellcasting caster level on main. This section is §91.

SRD 5.1 Daylight, quoted verbatim from 5e-bits/5e-database commit `a6212be` (`src/2014/en/5e-SRD-Spells.json`, index `daylight`):

> A 60-foot-radius sphere of light spreads out from a point you choose within range. The sphere is bright light and sheds dim light for an additional 60 feet.
> If you chose a point on an object you are holding or one that isn't being worn or carried, the light shines from the object and moves with it. Completely covering the affected object with an opaque object, such as a bowl or a helm, blocks the light.
> If any of this spell's area overlaps with an area of darkness created by a spell of 3rd level or lower, the spell that created the darkness is dispelled.

Range 60 feet. Casting time 1 action. Components V, S. Duration 1 hour. No concentration. Level 3. School evocation. Classes: cleric, druid, paladin, ranger, sorcerer.

The specimen is `tests/validate/fixtures/phase3_daylight/daylight.json`. Tools & Content packs `srd51.spell.daylight` after merge. The counts in `docs/SRD_SPELLS_DEFERRED.md` do not move in this change.

The spell is a point-anchored sphere zone of `size_ft` 60 with the new flag `daylight` (`kZoneDaylight` = 128). The light driver publishes one tile source per live such zone: bright radius 12 tiles (60 ft), dim out to 24 tiles (120 ft), magical, `spell_level` equal to the cast slot. The source is created **without** `light_src::kSunlight`. SRD 5.1 Daylight never says sunlight. Daylight's light is not sunlight and does not trigger Sunlight Sensitivity. Light ids are `kDaylightLightIdBase` (`0x30000000`) plus the zone id. Distance is Chebyshev tiles times 5 ft. Lighting is 2D, so the sphere is a Chebyshev square on the plane. Walls block the light the way they block any other source. A level-3 magical source lights a level-2 Darkness zone by the existing level rule; the dispel below then ends that Darkness spell. The zone lasts 600 rounds (1 hour). It does not end when the caster casts another spell. There is no concentration.

**D3 ruling.** "This spell's area" means the 60-foot-radius sphere only, which is the bright core (12 tiles Chebyshev). The additional 60 ft of dim light is light the spell sheds, not its area, so the dim ring does not dispel. This matches the mirror's `area_of_effect` of sphere 60. After a committed cast, and after a zone move, sim ends every live spell zone with `magical_darkness` whose slot level is 3 or lower and whose tiles share a tile with a live Daylight bright sphere. The end is `ZoneEnded` reason 3, which ends the whole darkness spell. If that Darkness was the caster's concentration and nothing else of that spell remains, concentration ends. Darkness cast at a 4th-level slot is a spell of 4th level and is not dispelled. A feature aura is not a spell and is not dispelled here.

The Darkness spell on main does not yet dispel overlapping light of 2nd level or lower. That clause stays deferred on Darkness. Daylight does not implement it.

No new `EventKind`, `ActionKind`, `Combat::hash` tag, or `SIM_EVENTS` tag. The zone folds under the existing 0xAB while zone state exists. The light source is derived from that zone and is not hashed. Replay re-runs the cast and the dispel. `kSimEventSchemaVersion` stays 14. `kMonsterSchemaVersion` stays 7. Tag **0xF3** is unused. At `743a2384` the registry's next free tag is **0xEE**. 0xED is used by monster zones §86. 0xEE is claimed by Gust of Wind, 0xEF by Enlarge/Reduce, and 0xF0 by Bestow Curse. 0xF1 is reserved by summons §90 and is not folded. 0xF2 is a gated sub-byte inside 0xAB from monster zones §86, not a registry tag. Daylight claims no tag. 0xF3 is free and is not claimed.

Deferred, with the spec disclosure text:

* **D4.** "Daylight can be cast only on a point; casting it on an object so the light moves with it is not modelled."
* **D5.** "Covering a Daylight object to block its light is not modelled."
* **D6.** Duration is modelled as the zone's 600-round timer. Dispel Magic ends effects and modifiers on a creature and does not end zones, so "Daylight's duration and dispelling are not modelled until spell lights exist" applies to Dispel Magic on Daylight, not to the 1-hour expiry.
* **D7.** "Daylight's light is not sunlight and does not trigger Sunlight Sensitivity."
* **D8.** "Daylight's point must be in sight (engine limit)." Point targeting reuses `legal_zone_tiles`.
* **#544 Darkness Aura.** Main includes the darkmantle Darkness Aura with `magical_darkness` and defers that aura's "dispels light spells of 2nd level or lower" clause. Daylight dispels only a darkness spell, so the aura is not dispelled. Daylight's sentence names "a spell of 3rd level or lower."

## 92. Dragon Change Shape (REPLACE)

SRD 5.1 Change Shape on the eight partial metallic dragons. Source text from 5e-database commit `a6212be` (`src/2014/en/5e-SRD-Monsters.json`). Ancient brass, copper, bronze, silver, and gold print the action. a6212be omits it from the adult bronze, silver, and gold action lists; SRD 5.1 prints the same sentence on those three blocks. The authored description is that sentence:

> The dragon magically polymorphs into a humanoid or beast that has a challenge rating no higher than its own, or back into its true form. It reverts to its true form if it dies. Any equipment it is wearing or carrying is absorbed or borne by the new form (the dragon's choice).
> In a new form, the dragon retains its alignment, hit points, Hit Dice, ability to speak, proficiencies, Legendary Resistance, lair actions, and Intelligence, Wisdom, and Charisma scores, as well as this action. Its statistics and capabilities are otherwise replaced by those of the new form, except any class features or legendary actions of that form.

The kind is the existing `FormKind::Shapechanger`. The sub-kind is `FormFeature::sub_kind` `ChangeShapeReplace`. There is no new `FormKind`, `ActionKind`, or `EventKind`. Monster schema stays 7. `kSimEventSchemaVersion` stays 14. No new hash tag. Form state is already in **0xAF** via `form_archetype`. A fight that never enters a REPLACE form hashes as before. This section claims no hash tag. On main `3f2d4eec`, **0xEC** is creature lights and **0xED** is the bonus Dash grant. **0xEE** is Gust of Wind (§87, #557) on main, **0xEF** is claimed by open #552, **0xF0** is used by Bestow Curse (§89, #565) on main, and **0xF1** by merged #549 (reserved, not folded). The current tag registry is docs/SIM_EVENTS.md. **0xF2** is a gated sub-byte inside 0xAB, not a registry tag. The first tag no one uses or has reserved is **0xF3**. The pins `0x40c5e7a2531bae06`, `0x67bca9677135717d`, walk-only `7d07f41eb15cb93c` / `56e20376f120e057` / `be39aaf00a82fb29`, wyrmling digest `e3a911c69efcd4bc`, and slow replay `0x2d92e256d65f9a70` are not re-pinned. The couatl MERGE pool stays 42 ids.

```json
{ "id": "change_shape", "name": "Change Shape",
  "effect": { "kind": "change_shape", "profile": "replace", "cost": "action",
              "select": { "types": ["humanoid", "beast"], "max_cr": "own" } } }
```

The feature is a trait so the loader's `declared_features` walk sees it. The SRD prints the sentence as an action. Cost is `action`. Revert is the existing Shapechanger revert.

What the sentence keeps, and what the form replaces:

* **Kept.** Hit points and Hit Dice (one pool), Intelligence, Wisdom, and Charisma, the dragon's own save and skill proficiencies, its own proficiency bonus, Legendary Resistance, and this action. Alignment and speech are not combat statistics. Lair actions are not authored (monster@7 has no lair key) and nothing in a form invents them.
* **Replaced.** Size, creature type, AC, speeds, Strength, Dexterity, Constitution, attacks, multiattacks, reactions, defenses, senses, and roll traits come from the form. Size and footprint follow `Combatant::size`. Form traits carry over, drawbacks included. The engine already implements these on pool forms, and REPLACE copies them for the life of the form and drops them on revert: Echolocation (bat, giant bat, killer whale), Sunlight Sensitivity (duergar, kobold), Illumination (`emits_light` on giant fire beetle), and Evasion (assassin). Assassin Sneak Attack already rides the form's triggers. No form is excluded for these traits.
* **Legendary actions.** In a new form the dragon has none, neither its own nor the form's. `apply_form` saves the live pool, sets `la_max` to 0, and restores it on revert. Legendary Resistance stays. A form that prints legendary actions still qualifies for the pool and does not receive them.
* **Class features.** SRD NPC stat-block traits (e.g. Assassin Sneak Attack, Evasion) are not class features and carry; only true class features would be dropped. The dragon's own features and save actions are blocked while the form lasts, except Change Shape itself.
* **Proficiency, Rules' reading for Design to confirm.** The dragon keeps its own save and skill proficiencies at its own proficiency bonus. Those apply to the form's Strength, Dexterity, and Constitution and to the dragon's own Intelligence, Wisdom, and Charisma. Attacks use the form's printed to-hit and damage. `Combat::recompute` does not rewrite a worn form.

**Pool.** Every loaded SRD humanoid or beast with CR at most the dragon's own CR, in id byte order. This filter is not the couatl filter, so the couatl list cannot move. A form is left out only when REPLACE cannot run it honestly: spellcasting or innate spellcasting (FormStats carries no slots; the 4th–9th level hold and high innate lists are the same gap), a nested shapechanger or Change Shape feature, the swarm tag (occupancy reads the slot archetype), a `save_effect` or `attack_effect` the slot does not register for a form, or a limited-use trait FormStats does not copy (`pool_uncarried`: Relentless, Aggressive, Reckless, bonus-action grants, recharge and pool usages). Each excluded pack form is listed in `docs/SRD_MONSTERS_DEFERRED.md`. Bite forms, reactions, and forms with legendary actions stay in. Bat, giant bat, killer whale, duergar, kobold, giant fire beetle, and assassin stay in: their implemented traits carry. No form is excluded for a trait this section now carries. The eight dragons share one count, **101**, pinned in `dragon_change_shape_tests.cpp`. Every authored humanoid and beast is CR 8 or lower, and the lowest of these dragons is CR 15. The couatl pool stays 42.

**Revert.** Reverting at 0 HP, on death, and by the Shapechanger action uses the existing nearest-free-anchor relocation (`combat.cpp` `form_footprint`) when the true form no longer fits. A Gargantuan revert in a cramped space is tested.

`srd51.monster.adult_bronze_dragon`, `adult_silver_dragon`, `adult_gold_dragon`, `ancient_brass_dragon`, `ancient_copper_dragon`, `ancient_bronze_dragon`, `ancient_silver_dragon`, and `ancient_gold_dragon` author the trait. The built-in AI never enters a form.

Deferred, not this section: gear absorbed or borne (these files have no `equipment[]`), the form's save actions and attack effects, spellcasting forms, swarm forms, nested shapechangers, limited-use traits FormStats does not copy, AI form choice, and form art.
## 93. Shapechanger trait extensions

§58 `shapechanger` gains optional keys. Omitted keys keep the old meaning, so older files load unchanged. Monster schema stays 7. Event schema stays 14. No new `EventKind`, `ActionKind`, or hash registry tag.

Per form, all optional and default off: `cant_revert_at_zero`, `no_actions`, `immune_nonmagical`, `save_advantage` (`str`, `dex`, `con`). On the effect: `refuse_in_sunlight` and `zero_hp_form`.

`Combat::current_shape_id(id)` returns the content `Shape::id` while a fixed form is worn (`hybrid`, `mist`). It returns empty in true form. For a Change Shape pool form it returns the form's archetype id. `shape_form(id)` is the same string. `in_true_form(id)` is true only for a known combatant whose form is None. An unknown id, Polymorph, and Wild Shape return false. These reads are stable for the life of the `Combat` and safe every frame.

`in_sunlight(id)` is true only when a light sample on the creature's tile carries `light_flags::kSunlight`, or `CombatOptions::sunlight` is set. No light driver and the option false: false. Bright light is not sunlight. `refuse_in_sunlight` refuses the Shapechanger action while that predicate holds. SRD 5.1 gates only the Shapechanger action itself on sunlight.

`force_shape_form` assumes a named form and spends no action. It is refused while `refuse_in_sunlight` holds and the creature is in sunlight. It is also refused for a dead or removed creature, for a Revert or form change while the 0 HP `cant_revert_at_zero` lock holds, and for a named form that is not one of the creature's Shapechanger forms (or for a creature with no Shapechanger trait). Those refusals are deterministic: they emit no `Transformed` or `Reverted` events and do not draw RNG. A forced change from one form to another emits `Reverted` with `c` 0, then `Transformed` with `c` equal to `FormKind::Shapechanger`. `zero_hp_form` uses that path at 0 HP when the creature is not in sunlight, instead of dying. Sunlight at 0 HP does not take the form. A Shapechanger revert is also refused while that gate holds, and `legal_actions` omits Revert. Those three refusals — Revert, `force_shape_form`, and `zero_hp_form` not applying in sunlight — are a Producer reading. The behaviour is unchanged; this sentence only attributes it.

Mist reasoning, for Design: at 0 HP the mist form cannot revert (`cant_revert_at_zero`), and it can still move. At positive HP it can revert with its Shapechanger action, unless the creature is in sunlight. That sunlight refusal of Revert is the Producer reading above. While mist it can move and takes no other actions, reactions, or legendary actions (`no_actions`). Nonmagical damage is not taken (`immune_nonmagical`); magical damage still is. Sunlight trait damage is a separate packet and is not this immunity. Str, Dex, and Con saves have advantage in that form.

Mist form clauses that are not modelled stay deferred. Entering a hostile creature's space and stopping there is not modelled: the existing `enter_hostile_space` flag is base-trait only, from `air_form` / `water_form`, with no per-form key. Passing through spaces too small for anything but air without squeezing is not modelled. Not being able to pass through water is not modelled. "Can't speak" and "weightless" have no engine model.

Misty Escape clauses that are not modelled stay deferred. It must reach its resting place within 2 hours or be destroyed. Once there it reverts to true form and is paralyzed until it regains at least 1 HP. After 1 hour in its resting place at 0 HP it regains 1 HP. The "outside its resting place" condition is not modelled: the engine has no resting-place concept.

Lycanthrope size, AC, and attack rows already fit §58 (`size`, `armor_class`, `actions`). Bite only in beast or hybrid is an `actions` list. Statistics that stay the same, equipment that does not transform, and revert on death stay the §58 rules. "Not in running water" is treated as always true. Harmed by Running Water is deferred.

The mimic authors one generic object form with id `object` (CONTENT_CONVENTIONS §58). Statistics stay the same in that form. The mimic stays partial: arbitrary objects are not modelled (a single generic form, with chest art as a visual stand-in); Adhesive stays description only (touch adhesion, disadvantage on escape checks, the Huge limit, and the Pseudopod clause); False Appearance stays description only; Grappler advantage stays description only; the built-in AI never shapechanges (`driver.cpp`). Doppelganger's "a humanoid it has seen" is not a fixed form list, so the doppelganger is authored as a partial: Shapechanger (needs the ECM Shapechanger engine), Ambusher and Read Thoughts remain partial. Vampire and lycanthrope content is Rules' own PR.

Hash: the new flags fold inside `summons_digest` (0xAF) behind sub-byte `0x60`, and only while one flag is set. A classic shapechanger form leaves them clear. Pins `0x40c5e7a2531bae06` and `0x67bca9677135717d` stay byte-identical.

## 94. Innate Spellcasting caster level (`spellcasting.caster_level`)

SRD 5.1 Innate Spellcasting:

> If a monster has a cantrip where its level matters and no level is given, use the monster's challenge rating.

A monster `spellcasting` block that has only innate spells (`innate` present, no `slots`, no `pact`, and no prepared or known `spells`) may omit `caster_level` and `spells`. The loader already treats `spells` as optional from monster@4 on. When `caster_level` is omitted, the loader sets `Combatant::caster_level` from the monster's challenge rating. The omitted level is non-zero when CR is known and at least 1. Cantrip scaling (`scaled_dice` / `scaled_beams`) reads that value.

**Rounding.** Challenge rating is stored as `cr_x8`. The effective caster level is `cr_x8 / 8`, integer floor. CR 0 through 1/2 floors to 0, so a scaling cantrip keeps its base dice. CR 1 resolves to 1. CR 5 resolves to 5, so Fire Bolt deals 2d10. CR 21 through 30 resolve to 21 through 30; authored `caster_level` stays 1 through 20.

A block with slot spellcasting (`slots` or `pact`) or a non-empty `spells` list still requires `caster_level` in 1 through 20. An authored `caster_level` wins over challenge rating. Characters have no challenge rating, so they still require `caster_level`. `common@2` `$defs/spellcasting` carries the same rule. `kMonsterSchemaVersion` stays 7. `kSimEventSchemaVersion` stays 14. No new `EventKind`, `ActionKind`, or hash tag.

Tools & Content authors innate blocks on mephits, the drider, and the green hag after this change merges. This section does not change those files or the ledger headline counts in `docs/SRD_MONSTERS_DEFERRED.md`.

