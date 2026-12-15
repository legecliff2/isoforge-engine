# Content compatibility: schema-version gates + compat behaviour goldens

Shipped content packs must keep playing the same after an engine upgrade. A pack that was valid
under the old engine must keep the same mechanics under the new one. This doc gives the two rules
that make that true. The first case was PR #30 (feature hooks): fl1's `fighter_1.json` already
baked Dueling into its longsword (`1d8+5`). When the engine started applying `damage_bonus`
effects, that fighter would have hit for `1d8+7`.

## 1. Gate new mechanics by schema version

If a field that used to be descriptive becomes mechanical, or an existing field changes meaning,
the engine must not reinterpret old files.

- Bump the content type's schema version in `engine/core/assets` (`content_migrations.hpp`).
- Activate the new behaviour **only** for files authored at the new version.
- Add a migration from the previous version that keeps old files' meaning explicit. For example,
  `character_2_to_3` marks each `features[]/traits[]` `effect` `"inert": true`.
- The consumer (`sim::ContentLibrary::add`) honours the marker. Inert effects are listed in
  `Archetype::inert_features` and are never applied.
- Migrations chain (v1 -> v2 -> v3), so every older file goes through the gate.
- Content that wants the new behaviour is moved to the new version. Its numbers are de-baked in the
  same change: the sample fighter is `character@3` with longsword `1d8+3` plus an active Dueling
  effect.
- Add the matching `schemas/<type>/vN.schema.json`. Tools & Content owns these files, so the
  engine adds a minimal one and flags it to T&C.

Current gates:

| type | version | gate |
|---|---|---|
| character | @3 | feature effects (`damage_bonus`, `bonus_action_grant`, `self_heal`, ...) are active only for @3 files. Effects from @1/@2 files are inert. |
| character, monster | @3 | **defenses and multi-component damage**: `damage_resistances`, `damage_immunities`, `damage_vulnerabilities`, `condition_immunities` (mapped onto `rules5e::Combatant` masks) and every `damage[]` entry after the first (`Attack::extra_damage`). Pre-@3 files listed these as text and the engine read none of them (only `damage[0]`). Migration 2 -> 3 records the ones a pre-@3 file carries in a top-level `inert_mechanics` array (`damage_resistances`, ..., `damage[1..]`); `ContentLibrary` ignores exactly those and lists them in `Archetype::inert_mechanics`. Files carrying none are left byte-identical. Pinned by `compat_defenses_tests.cpp`. |
| character, monster | @3 | **creature type, size, spellcasting**: `type` -> `Combatant::creature_type`, `size` -> `Archetype::size`, and the `spellcasting` block (`ability`, `caster_level`, `slots`, `pact`, `spells`) -> slots / caster level / ability / `spells_known`, which lets the creature cast through `sim::Combat` (CastSpell, event schema v5). The 2 -> 3 migration adds `spellcasting` to `inert_mechanics` when a pre-@3 file carries a block, and `creature_type` when its `type` is not `humanoid` (the pre-@3 sim treated everything as Humanoid); plain humanoid files stay byte-identical. `size` is read for every version. Pinned by `compat_defenses_tests.cpp` (pre-@3 decorated with spellcasting and `undead` still reproduces the fl1 digests) and `casting_tests.cpp` (caster golden, pinned once on the engine that first cast). |
| character, monster | @3 | **footprint**: `size` -> `Archetype::footprint` (Tiny/Small/Medium 1, Large 2, Huge 3, Gargantuan 4 tiles per side; `Archetype::size` itself is stored for every version). The 2 -> 3 migration adds `size` to `inert_mechanics` when a pre-@3 file says `large`, `huge` or `gargantuan`, so that creature keeps a 1x1 footprint (the pre-@3 sim gave everything one tile); smaller sizes leave the file byte-identical. Anchor convention, occupancy and spawn rules: `sim/combat.hpp` (`Combat::footprint_*`). Pinned by `footprint_tests.cpp`. |
| character, monster | @3 | **multiattack**: the `multiattack` effect (declared options of ordered attack action ids) -> `Combatant::multiattacks`. Gated like every effect: inert before @3 (listed in `Archetype::inert_features`). The sim AI uses an option only for monster@3 / character@3 content that declares one; creatures without it behave exactly as before. Pinned by `multiattack_content_tests.cpp` (golden pinned once) and by every existing golden, none of which declares a multiattack. |
| character, monster | @3 | **damage qualifiers**: an action's `qualifiers` (`magical`, `silvered`, `adamantine`) -> `Attack::qualifiers`; the `damage_mitigation` effect (qualified resistances / immunities -> `Combatant::resist_qualified` / `immune_qualified`) and the `magic_weapons` effect (all attacks magical). The effects are gated like every effect (inert before @3); the 2 -> 3 migration adds `attack_qualifiers` to `inert_mechanics` when a pre-@3 action carries `qualifiers`. Pinned by `qualifiers_tests.cpp` and by `compat_defenses_tests.cpp` (pre-@3 files decorated with all three still reproduce the fl1 digests). |
| character, monster | @4 | **loader accepts @4** (VERSION_BUMP_BATCH row 3). Migration 3 -> 4 (`monster_3_to_4`, `character_3_to_4`; follows `tools/validate/migrate_v4.py` step for step and is meant to be equal to it as JSON (nlohmann sorts keys, so not byte-identical); a mistyped `kind` is ignored like the reference does, never a load error; a parity test on the `tests/validate/fixtures/v4/at3` fixtures waits for T&C's expected @4 outputs) stamps `inert: true` on every `reactions[]` entry (marker `reactions`), on `bonus_actions[]` entries @4 would load (`kind != special`, marker `bonus_actions`) and on traits/features effects of the frozen new kinds (`assets::effect_kinds_introduced_at(4)`: on_event, apply_modifier, grant_action, heal_pool, save_effect, reaction); characters with a non-empty `equipment` list get the marker `equipment`. `inert_mechanics` is merged (union, sorted), never overwritten. Nothing loads those sections yet, so behaviour and every digest are unchanged; the markers only extend `Archetype::inert_mechanics` (fl1 fighter: +`equipment`). A file that *declared* a version below a kind's minimum lists the effect in `Archetype::inert_features` even without a marker (`ContentLibrary::add` declared version; 0 = parse the document's own `$schema`; an unparsable tag, or a tag of another type than the document's schema type, means no refusal). `forward_compat` flags are listed in `Archetype::forward_compat` and ignored. Pinned by `content_migration_tests.cpp` and `features_tests.cpp`. |
| monster | @3 | the same gate (`monster_2_to_3`). The sample goblin is `monster@3`: Nimble Escape is active, and no numbers are baked in (`bonus_actions` is empty, the scimitar is a plain `1d6+2`). fl1's monster@1 goblin keeps Nimble Escape descriptive. |
| character | @5 | **feature `origin`** (`class`, `race`, `background`). Absent on a character means class. It is not hashed. A possessed character cannot use class or background features, or a race trait that grants a proficiency (`dwarven_combat_training`, `elf_weapon_training`, `stonecunning`). Other race traits stay. Monster traits are statistics and are not tagged. No schema version bump. |
| monster | @5 and later | **`possess`** (#441) is the `save_effect` anyOf arm on monster@5, monster@6, and monster@7. Absent means the action is not Possession. `srd51.monster.ghost` authors it and must stay monster@5 or later: Recharge 6, one humanoid the ghost can see within 5 feet, DC 13 Charisma, `possess: true`, `immune_on_success` 24 hours `same_source`. The arm accepts `possess` with no damage, apply, control, or `drop_to_zero`, which is what the loader already required. Added with no schema version bump. That is allowed under §1: a bump is required when a field that used to be descriptive becomes mechanical, or an existing field changes meaning. `possess` is a new key on those three schemas; older monster schemas reject it (`possess needs a monster@5 file`), so no existing file is reinterpreted. #408 is the precedent: it added the `drop_to_zero` `save_effect` anyOf arm on monster@5 and monster@6 while `kMonsterSchemaVersion` stayed 6. |
| spell | @1 | **Protection from Evil and Good `possession`** (`schemas/spell/v1.schema.json`, the `condition_immunity_from` effect, `possession` const true). Absent means the ward does not block possession. Present and true sets `blocks_possession` on that effect: a new possession of a warded creature by one of the listed types spends the action and the Recharge and makes no save (the action use is marked expended). An existing possession is not ended. The spell's advantage on a new save against an effect already on the target is not this key. That clause is moot for the ghost: Possession has no repeat save. `srd51.spell.protection_from_evil_and_good` authors it on spell@1. Added with no schema version bump. §1 does not require one. A bump is required when a field that used to be descriptive becomes mechanical, or an existing field changes meaning. `possession` is a new key on that effect arm. The arm is `additionalProperties: false`, so a spell@1 file could not name the key until the arm accepted it, and a ward that omits the key is not reinterpreted. `kSpellSchemaVersion` stays 1. There is no spell@2 gate. |
| monster | @5 (character: all versions) | **shapechanger form speed other than `walk`.** A monster@4 file, and every character file, whose form `speed` uses a key other than `walk` now fails to load (`speed.<key> needs a monster@5 file`). `fly`, `swim`, `climb`, `burrow`, and `hover` are that error. A monster@4 form may still name `walk`. Before this, those keys loaded and were ignored. Character files have no @5 gate: every character file fails on those keys. |
| character, monster | @6 | **presentation `visual`** (optional `kind`, `kit`, `standin_bin`, `art_root`, `size_short`). Migration 5 -> 6 is identity: it does not write `visual`. Absent `visual` resolves at load to paperdoll for `type` humanoid, otherwise `standin_bin` from `size` (`tiny` / `small` / `medium` / `large` / `huge` / `gargantuan`). Kit id is `visual.kit`, else `presentation.sprite`, else `paperdoll` or `standin.<standin_bin>`. None of this is folded into `Combat::hash`, `log_hash`, or content hashes. `size_short` is stored and not applied (`kSizeShortRuntime` is false; M1). Pinned by `visual_content_tests.cpp`. The `standin_bin` enum gained `gargantuan` in place on character@6, monster@6, and monster@7, with no schema version bump. The loader accepts that bin on every version, so monster@6 matches it. |
| monster | @7 | **legendary actions.** monster@6 carried in full, including `huge` and `gargantuan` in `visual.standin_bin`, plus `legendary_actions_per_round` (1-5) and a mechanical `legendary_actions` list (`use` or an inline action `effect`). Migration 6 -> 7 is identity. `gargantuan` is on the monster@6 and monster@7 enums in place; there is no schema version bump. A file that declared @1 through @6 keeps a descriptive `legendary_actions` list; the loader ignores entries with neither `use` nor `effect`. A monster@7 document must give each entry `use` or `effect`. `Combatant::la_max` / `la_cur` start full. `Combat::hash` 0xE8 folds a live pool while `la_max > 0`, and a Polymorph-suspended pool (saved `la_max`, `la_cur`, options, `legendary_pool`) while `la_suspended`. The tag is omitted only when neither exists. Forms do not carry the pool (`build_form` / `stats_of`). Authoring rules: `docs/CONTENT_CONVENTIONS.md` §57. |
| monster | @7 | **`shares_recharge_with`**. A recharge action names another action of this monster. Absent means the action keeps its own ActionUse row. Present, the follower expends the named leader's row and registers none of its own. Several followers may share one leader. The named action must exist, use the same recharge `min`, and must not itself set `shares_recharge_with`. No schema version bump. `kMonsterSchemaVersion` stays 7. Authoring rules: `docs/CONTENT_CONVENTIONS.md` §29. |
| monster | @7 | **`ends_on_damage`** on a `save_effect`. Absent means the effect does not end when the target takes damage. `true` sets `kEndsOnDamage` on the SpellDef. Wake is the existing special-5 action. No schema version bump. |
| monster | @7 | **`then_fly`** on a legendary `effect` option (Phase 1.2b, Wing Attack's optional flight). The only accepted value is `"half_fly_speed"`; any other value is rejected by the schema, the validator (`then_fly: must be half_fly_speed`) and the loader. It needs an `effect` (`then_fly needs an effect`) and a fly speed (`then_fly needs a fly speed`). Absent means the option resolves its effect only and offers no flight. Present, the option sets `LegendaryOption::then_fly_half`, and a request opts in to the flight with `move_mode` 1. The key is static content and is not folded into `Combat::hash` or `log_hash`. Added to monster@7 in place: no schema version bump, `kMonsterSchemaVersion` stays 7. Authoring rules: `docs/CONTENT_CONVENTIONS.md` §57. |
| monster | @7 | **`forced_move`** on a `save_effect` ({feet}, 5..60, multiple of 5). Absent means no push. A failed save pushes away from the user. No schema version bump. |
| monster | @7 | **`slow`** on a `save_effect`. Absent means no Slow marker. `true` applies the Slow marker and halves speed for 10 rounds, repeating the action's save at the end of each of the target's turns. Not the Slow spell's AC, Dexterity-save, or spell-delay clauses. No schema version bump. |
| monster | @7 | **`weaken`** on a `save_effect`. Absent means no Strength disadvantage. `true` imposes disadvantage on Strength attack rolls, Strength checks, and Strength saves for 10 rounds, repeating the action's save at the end of each of the target's turns. No schema version bump. |

Reserved keys: a key the schema accepts before any loader reads it (today: chunk@1 `surprise`, R-G16, see
`docs/CONTENT_CONVENTIONS.md` section 8) is a new key the old schema rejected, so no old file carries it and no gate is needed. The
validator warns on every use that it has no effect yet; the loader that lands it follows the contract recorded for it.

## 2. Pin old content with a compat behaviour golden

The `tests/compat/<pack>` fixtures are frozen copies of shipped content. Never edit them.
Each fixture gets a behaviour golden. fl1 has two:

- `engine/core/sim/tests/compat_fl1_tests.cpp`: the fighter fight.
- `compat_defenses_tests.cpp`: fl1 copied to a temp dir with resistances/immunities/vulnerabilities/condition immunities and a second damage entry bolted onto both stat blocks (declared @1 and @2). Fights must equal the undecorated fl1 goblin digests: the decoration was never read, so the pins are the same numbers, computed on main `6012567` before the gate.
- `compat_fl1_goblin_tests.cpp`: the goblin's stat block, an inert Nimble Escape, and per-goblin attacks, hits, damage dealt and taken, and final hp, over 5 seeds. Pinned on main 19a372a, before the monster gate.

Each golden has these parts:

- **Semantics check:** stat blocks as the engine sees them. For example, the fl1 longsword is
  `1d8+5` with to-hit 5.
- **Seeded fights:** a few seeds run a **fixed command script** that lives in the test file. The
  script is: attack the first conscious hostile when adjacent, else step along the path, else end
  the turn; always take reaction windows. The script is melee-only, so new ranged or line-of-sight rules can't move it. It never uses the built-in policy or Luau AI, so AI and
  policy work does not change these values. Only rules-level behaviour does.
- **Digest:** an FNV hash of the rules events present since sim v0 (initiative, turns, moves,
  attacks, damage, downs, deaths, death saves, encounter end), plus final hp, dead flag and position
  per combatant. Event-schema versions and newly added event kinds are excluded. Additive event
  contract changes therefore do not trip the golden.
- **Pin values:** computed on the engine **before** the change under test (fl1: `main` at
  `c09ea79`, before #30).

**Policy:** these values never change. If the golden fails, the engine has changed what old
content does. Fix the engine (add a schema gate); do not re-pin. The only exception is an explicit
Director-approved rules fix, recorded in the PR.
