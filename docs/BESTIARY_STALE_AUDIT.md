# Bestiary stale-note audit

Docs-only memo from Rules. It audits the `docs/SRD_MONSTERS_DEFERRED.md` partial notes that the sequencing plan flagged as possibly stale. It changes no code, golden, schema, pin or count.

* Base: `origin/main` at `d973fa4ff5fd5cb62535810517c799d804626f98`. All `path:line` cites are at that sha. Ledger line numbers are the pre-edit rows of `docs/SRD_MONSTERS_DEFERRED.md`.
* Ledger state at base: 221 authored, 4 deferred, 116 partial (a row is partial iff its notes hold the literal `**partial**`; `tools/bestiary_editor/ledger.py` `PARTIAL_MARK`). This PR clears four rows (116 to 112). It does not edit the headline count cells. Clearing a partial changes none of them.
* Source text compared against: the official SRD 5.1 PDF (pages 266, 305–306, 311–312, 343, 372, 377, 379, 382, 384, 385, 387, 399, 400). No SRD 5.1 wording was approximated. The 5e-database mirror `a6212be` is the test-pin snapshot only, not the print.

## Verdicts

| Verdict | Meaning |
|---|---|
| **real gap** | The mechanic or the content is still missing. Ledger note is correct (or only its wording is stale). |
| **stale** | The mechanic exists. The ledger note says it does not. |
| **accept-as-final** | The only remaining gap is non-combat text or a permanent grid-model limit. Approved by Zach row by row (Dec 1 2026, 3:50 PM CT, Producer widget t871s3469). |
| **verify-needed** | No real gap seems to remain, but no test exercises the path. The row is not cleared. |

A row is cleared only when no real gap remains and a test exercises the mechanic. A stale note on a row that has other real gaps is corrected, not cleared.

## 1. Summary

| # | Item (ledger row, line) | Verdict | Ledger action in this PR |
|---|---|---|---|
| 1 | Bugbear Surprise Attack (L48) | stale | Row cleared |
| 2 | Owl (L114), Flying Snake (L119), Giant Owl (L130) Flyby | stale | Three rows cleared |
| 3 | Air Elemental 1-inch gap and squeeze (L222) | accept-as-final (sub-tile 1-inch gap); real gap (squeeze in `plan_step`) | 1-inch clause accepted; row stays partial for the squeeze gap |
| 4 | Knight (L83), Gladiator (L84) Brave | stale (construct exists, not authored) | Clause corrected, rows stay partial |
| 5 | Mule (L85) Sure-Footed | verify-needed | Clause corrected, row stays partial |
| 6 | Mule Beast of Burden | accept-as-final (clause only) | None; row stays partial for Sure-Footed |
| 7 | Ghast Turning Defiance (L94) | real gap, note wording stale | Clause corrected, row stays partial |
| 8 | Blood Frenzy: Quipper (L115), Sahuagin (L139), Hunter Shark (L176), Giant Shark (L202) (and Swarm of Quippers, L164) | resolved (C-BF, CONTENT_CONVENTIONS §78) | C-BF wired Blood Frenzy (`blood_frenzy`); Quipper, Swarm of Quippers, Hunter Shark and Giant Shark rows clear; Sahuagin stays partial (Shark Telepathy and Limited Amphibiousness) |
| 9 | Oni Regeneration (L217) vs section 55 `regain` | stale | None (HELD row). Memo only |
| 10 | Death Dog disease (L91) | real gap (content only), note correct | None |
| 11 | Vampire Spawn Claws (L90) | stale | None (vampire hold lifted 2026-12-23; waits on Rules lycanthropy/vampire work). Memo only |
| 12 | Greater Restoration vs the Lesser-only pack | real gap | None |
| 13 | "No innate kind" (Drow L131, Deep Gnome L153, Dryad L160, Lamia L198, Drider L214, Oni L217) | stale | None (open row). Memo only |
| 14 | Death Burst "no on-death area construct" (Mephits L134-137) | stale | None (rows also carried unauthored innate spells; since #556 an innate-only block may omit `caster_level`). Memo only |
| 15 | Erinyes Parry (L238), and Parry on rows not marked partial | real gap | None in #474 (flagged for Producer). Follow-up after #474: knight/gladiator notes record Parry; noble and bandit captain marked partial (see §2.15 and §7) |
| 16 | Lemure Hellish Rejuvenation (L234) | accept-as-final (clause only) | None; row has other gaps |
| 17 | Water Elemental 1-inch gap and squeeze (L228) | accept-as-final (sub-tile 1-inch gap); real gap (squeeze in `plan_step`) | Ledger row not edited in #474 or the follow-up; squeeze gap recorded in §2.17 |
| 18 | Wight zombie rising (L89) | accept-as-final (clause only) | None (excluded row) |
| 19 | Remaining SNG singletons: Shrieker, Priest, Blink Dog, Bulette, Invisible Stalker, Merrow, Roper, Earth Elemental, Druid, Sea Hag | see section 4 | None |

Rows cleared (116 to 112): Bugbear, Owl, Flying Snake, Giant Owl.

## 2. Audits, with citations

### 2.1 Bugbear Surprise Attack (L48): stale, cleared

* Ledger said: "during the first round" relies on surprise lasting only for round 1.
* Code: `engine/rules/src/encounter.cpp:1731` evaluates `PredicateKind::TargetSurprised` as `s.round == 1 && subject.surprised_at_start`. The predicate kind is declared at `engine/rules/include/rules5e/types.hpp:350`. The pack row `content/packs/srd51.core/monsters/bugbear.json:90` uses `target_surprised`. That predicate keys on the encounter's surprised set (the creature hit is `surprised_at_start` in round 1), not on "the bugbear surprises" specifically. The two are equivalent under SRD side-based surprise.
* Test: `engine/core/sim/tests/monster_predicates_tests.cpp:152` ("Surprise Attack") covers round 1 hit, round 2 no bonus, and not-surprised no bonus.
* SRD (p.266): "If the bugbear surprises a creature and hits it with an attack during the first round of combat, the target takes an extra 7 (2d6) damage." The predicate is the same sentence.
* Verdict: stale. No real gap and a test. Row cleared. Brute is `weapon_extra_dice` (derivation-only per CONTENT_CONVENTIONS line 662); the sim uses the printed dice. That sentence stays in the row.

### 2.2 Owl, Flying Snake, Giant Owl Flyby (L114, L119, L130): stale, cleared

* Ledger said: Flyby is description only (no OA-immunity construct).
* Code: trait id `flyby` is accepted by the loader (`engine/core/sim/src/content.cpp:2940`) and sets `Combatant::flyby` (`engine/rules/include/rules5e/types.hpp:818`). The mover check is `engine/rules/src/encounter.cpp:3069`. Pack rows: `owl.json:49`, `giant_owl.json:52`, `flying_snake.json:46`.
* Test: `engine/core/sim/tests/altitude_reach_tests.cpp:174` ("Flyby skips an OA") covers a flyer leaving reach with no OA, and a non-flying exit still provoking one.
* SRD (Owl p.385, Flying Snake p.372, Giant Owl p.377): "doesn't provoke opportunity attacks when it flies out of an enemy's reach." The construct is flying-only, which is the SRD sentence.
* Test pin: `tests/validate/test_srd51_monsters.py:420-422` asserts the three `flyby` traits carry no `effect` object. That still holds, because `flyby` is an id-only trait. The comment at `:416` ("partial, description only: ... Flyby ...") was stale; the follow-up after #474 (Producer, Dec 1 2026, 4:22 PM CT) takes Flyby off that description-only list and notes that Flyby is live. The asserts are unchanged.
* Verdict: stale. Three rows cleared. Keen Senses is the trait `keen_senses` (CONTENT_CONVENTIONS §30). Every authored non-lycanthrope Keen monster carries that effect (39 traits). The held lycanthropes do not: wererat and werebear Keen Smell, and werewolf and weretiger Keen Hearing and Smell, stay description only. Owl's Keen Hearing and Sight is `keen_senses` (`hearing`, `sight`), which is why the row clears. The older note that owl still said "Keen Hearing and Sight descriptive", and that batch 1 stamped giant owl "among others", described the tree before those effects were authored.
* Pre-existing wording, not edited: `giant_owl.json` languages (and the ledger mechanics column) read "understands Common, Elvish, and Sylvan but can't speak", dropping the final "them" from the SRD 5.1 print p.377 ("…can't speak them").

### 2.3 Air Elemental 1-inch gap and squeeze (L222): 1-inch accept-as-final; squeeze is a real gap; row stays partial

* Air Form (SRD 5.1 p.306): "It can move through a space as narrow as 1 inch wide without squeezing." The hostile-space half of Air Form is live (CONTENT_CONVENTIONS section 39, line 1201) and Whirlwind is authored (section 40, line 1229); `air_elemental.json` carries both. The trait id only sets `enter_hostile_space` (`engine/core/sim/src/content.cpp:3302`).
* Sub-tile 1-inch gap: the sim is tile-granular. There are no sub-tile openings, so no 1-inch gap exists to pass through. It is a permanent grid-model limit. Zach accepted this clause as final (Dec 1 2026, 3:50 PM CT, Producer widget t871s3469).
* Squeeze gap (real, modelled): Air Form's "without squeezing" exemption is not modelled in `Combat::plan_step` (`engine/core/sim/src/combat.cpp:642` and following). A Large (2×2) air elemental that meets a 1-tile opening still Squeezes: movement cost is doubled, attacks against it have advantage, and it has disadvantage on Dexterity saving throws. There is no `air_form` / `enter_hostile_space` exemption on that path. This is a combat-relevant approximation, not a permanent grid-model limit, so the row stays `**partial**`.
* The second clause in the old note ("the built-in AI does not use Whirlwind") is an AI-policy choice, not an SRD rule. It does not hold the row open.
* Verdict: the 1-inch sub-tile gap is accept-as-final by Zach (approval above). The squeeze gap is a real remaining gap. The ledger row records both. The `**partial**` marker stays.

### 2.4 Knight and Gladiator Brave (L83, L84): stale wording, rows stay partial

* Ledger said: no condition-keyed save-advantage construct, and `save_vs_conditions` has no content loader.
* Code: trait kind `save_advantage` is loaded at `engine/core/sim/src/features.cpp:1722-1763` (hook registered at `:1800`). It requires `abilities` and one of `save_vs_conditions` or `vs_damage_types`, and an optional `magical` gate. The condition list is `kConditions7z` (`:514`). The rules side is `engine/rules/src/saves.cpp:15-26`. Shipped specimen: `content/packs/srd51.core/monsters/cultist.json:65-72` (Dark Devotion, frightened).
* Tests: `engine/core/sim/tests/save_advantage_tests.cpp:40` (loader) and `:81` (rules).
* Not yet authored: `knight.json:66` and `gladiator.json:85` still carry Brave as a description-only trait. `tests/validate/test_srd51_monsters.py` pins both as description-only (`:418-419`: no `effect` on `brave`), so authoring Brave needs a test edit. That is a code/test change and out of scope here.
* Verdict: the "no construct" claim is stale. The rows are not cleared. Brave is still a real content gap until authored (Mechanics). Knight Leadership stays a real gap (the `AlliesWithin30` modifier exists, `types.hpp:467`, `encounter.cpp:4621`, `modifiers_tests.cpp:362`, but no monster@5 action shape uses it).
* Ledger action: the stale clause is replaced by "not yet authored on this file; the construct exists".

### 2.5 Mule Sure-Footed (L85): verify-needed

* Ledger said: Sure-Footed is description only (as goat).
* Construct: SRD "advantage on Strength and Dexterity saving throws made against effects that would knock it prone". `save_advantage` with `abilities: [str, dex]` and `save_vs_conditions: [prone]` loads (see 2.4). The goat row pins Sure-Footed as description-only (`tests/validate/test_srd51_monsters.py:417`, `:696`); the mule has no pin of its own.
* Gap: the mule is not authored with it, and no test sends a prone-imposing save source through `save_advantage`. The cultist specimen only covers frightened.
* Verdict: verify-needed, not cleared. The clause is corrected to say so. Closing it is content plus a test, owned by Mechanics.

### 2.6 Mule Beast of Burden (clause): accept-as-final

* SRD (p.384): "considered to be a Large animal for the purpose of determining its carrying capacity." It is non-combat text (pack and item weight are not combat inputs, and the engine has no carrying-capacity model). `mule.json:43` carries it descriptively.
* Verdict: accept-as-final for this clause, as Zach approved. The mule row stays partial for Sure-Footed (2.5), so the ledger text for this clause is left as written ("descriptive"). Apply the accept when Sure-Footed closes.

### 2.7 Ghast Turning Defiance (L94): real gap, wording corrected

* Ledger said: no turn-undead effect in the pack.
* Code: Turn Undead exists (`ControlKind::Turned`, `engine/rules/src/encounter.cpp:1545`; `content/packs/srd51.core/characters/cleric_level_2.json:81`).
* SRD (p.312): "The ghast and any ghouls within 30 feet of it have advantage on saving throws against effects that turn undead." The print name is Turning Defiance (not "Turn Defiance"). What is missing is that advantage, for the ghast itself and for any ghouls within 30 feet. `save_advantage` has no turn gate (`Turned` is a `ControlKind`, not in `kConditions7z`; its gates are conditions or damage types, `features.cpp:1725-1763`), so the ghast's own half is also missing.
* Verdict: real gap. Note corrected to name the print trait and the real missing piece.

### 2.8 Blood Frenzy: Quipper, Sahuagin, Hunter Shark, Giant Shark (L115, L139, L176, L202)

* Ledger said: no missing-HP advantage construct.
* Rules side exists: a `RollTrait` with `kWhenTargetDamaged` (`engine/rules/include/rules5e/types.hpp:296`) is consumed in `engine/rules/src/attack.cpp:33`, tested in `engine/rules/tests/roll_traits_tests.cpp:32`.
* Missing: no monster@5 trait kind builds a `kWhenTargetDamaged` roll trait. The only content loaders that fill `roll_traits` are `pack_tactics` (`engine/core/sim/src/features.cpp:975-989`) and `save_advantage` (`:1763`).
* SRD (Quipper p.387, Sahuagin p.343, Hunter Shark p.382, Giant Shark p.379): "advantage on melee attack rolls against any creature that doesn't have all its hit points". That matches `kWhenTargetDamaged` with a melee gate.
* Verdict: real gap, in the content loader. Note corrected from "no construct" to "construct exists, no content kind". Swarm of Quippers (L164) already says "as quipper" and is unchanged. The plan called this group "no construct"; that was wrong (section 5).
* Open design call for Producer: a loader hook needs a code change and a schema addition, so it is a Rules contract, not a content PR.
* Resolved (C-BF, 2026-12-02, CONTENT_CONVENTIONS §78): the open kind `blood_frenzy` is authored on all five (quipper, sahuagin, swarm of quippers, hunter shark, giant shark). The four rows other than Sahuagin clear. Sahuagin stays partial for Shark Telepathy and Limited Amphibiousness.

### 2.9 Oni Regeneration vs section 55 `regain` (L217): stale, HELD row

* Ledger said: Regeneration is description only, "so it is not troll `regen`".
* Mechanic exists: section 55 `regain` (`docs/CONTENT_CONVENTIONS.md:1959`, oni text at `:1989`; loader `engine/core/sim/src/features.cpp:1547`, hook `:1803`; tests `engine/core/sim/tests/regain_content_tests.cpp:103,135`). The shield guardian ships it (`shield_guardian.json:75`). SRD oni text: "regains 10 hit points at the start of its turn if it has at least 1 hit point", with no suppression, which is exactly `regain` (not section 31 `regen`).
* Not authored: `oni.json:84` still has Regeneration as a description-only trait.
* Verdict: stale. Oni is HELD (high-spell hold) and its innate spells were also unauthored (caster level no longer blocks since #556), so I did not touch the row. When the hold lifts, Regeneration is content-only.

### 2.10 Death Dog disease, section 36 (L91): real gap (content only), note correct

* Ledger said: the 1d10 max-HP loss is expressible (`disease`, section 36) and not on this file; T&C wires it.
* Code: the `disease` rider is shipped and is authored on the otyugh bite (`content/packs/srd51.core/monsters/otyugh.json:96-115`, `disease` at `:111`). Loader at `engine/core/sim/src/content.cpp:300`, `:1570`. Doc: `docs/CONTENT_CONVENTIONS.md:1083`, which names the death dog at DC 12.
* Death dog: `content/packs/srd51.core/monsters/death_dog.json:100` has the poisoned `save_condition` but no `disease` object.
* Verdict: real gap, content-only. The note is correct as written. Not edited. Two-Headed's Perception half stays a real gap (`CONTENT_CONVENTIONS.md:941`).

### 2.11 Vampire Spawn Claws (L90): stale, vampire hold (lifted 2026-12-23)

* Ledger said: Claws "grapple instead of dealing damage" not carried.
* Code: `instead_of_damage` is shipped (`CONTENT_CONVENTIONS.md:898` section 27; `vampire_spawn.json:181`; driver choice `engine/core/sim/src/driver.cpp:1256`; test `engine/core/sim/tests/tierA_grapple_tests.cpp:101`).
* Verdict: stale. Vampire Spawn stayed in the vampire hold when this was written, so the ledger row was untouched. The hold was lifted 2026-12-23; the row waits on Rules lycanthropy/vampire work. Regeneration (sunlight and running water suppression), Spider Climb, and Vampire Weaknesses stay real gaps.

### 2.12 Greater Restoration vs the Lesser-only pack: real gap

* The only restoration spell in the pack is `content/packs/srd51.core/spells/lesser_restoration.json`. There is no Greater Restoration file.
* A specimen exists in the spell ledger (`docs/SRD_SPELLS_DEFERRED.md:324`: `restore` options in JSON order, charmed, petrified, ability scores, hit point maximum). It is a Rules specimen, not a pack spell.
* Verdict: real gap. Only the Couatl innate list uses it, and the couatl is HELD and open. No ledger edit.

### 2.13 "No innate kind" notes: stale

* Rows: Drow L131, Deep Gnome L153, Dryad L160, Lamia L198, Drider L214, Oni L217.
* Code: common@2 `spellcasting.innate` exists in the schema (`schemas/common/v2.schema.json:4943`, with only `ability` always required on the parent `spellcasting` block; since #556, a monster's innate-only block may omit `caster_level` and `spells`, and the loader uses floor(CR) (CONTENT_CONVENTIONS §94); slot, pact and prepared casters and characters still require `caster_level`; the `innate` block itself requires only `ability`, so `caster_level` is parent-only). The loader reads it at `engine/core/sim/src/content.cpp:3486`. Tests: `engine/core/sim/tests/innate_tests.cpp:82` and `engine/core/sim/tests/mephit_innate_tests.cpp:92` (mephit 1/day).
* No longer a blocker: innate caster level (since #556, a monster's innate-only block may omit `caster_level`, which the SRD does not print for these monsters; CONTENT_CONVENTIONS §94). Still open: unauthored innate blocks and the missing spells: descriptive spells (CONTENT_CONVENTIONS section 28) are uncastable. Those are the open rows Zach excluded.
* Verdict: the "no innate kind" wording is stale. These rows are open or held, so I did not touch them. The caster-level decision landed in #556: replace the clause with the real blocker, such as unauthored innate blocks or missing spells.

### 2.14 Death Burst "no on-death area construct" (Mephits L134-137): stale

* Code: `on_event` death with `area_save` (`engine/core/sim/src/content.cpp:221`, trigger `DropToZero` at `:579`). Tests: `engine/rules/tests/trigger_events_tests.cpp:217` ("Death Burst: death trigger") and `engine/core/sim/tests/trigger_9b_tests.cpp:122`. Coverage doc: `docs/SRD_COMBAT_COVERAGE.md:483`.
* Verdict: stale for the Death Burst clause. The mephit rows also carried unauthored innate spells; since #556 the missing caster level is not a blocker. In that audit they stayed partial and untouched.

### 2.15 Parry is not compiled (Erinyes L238 and others): real gap, flag for Producer

* Code: `engine/core/sim/src/content.cpp:1973-1980` compiles reaction windows `damaged`, `ally_attacked`, `roll_attack` only. Every `being_hit` window is "listed in unsupported_features and not compiled". Test: `engine/core/sim/tests/shield_content_tests.cpp:123-136` asserts `being_hit` is reported unsupported.
* Impact: the erinyes ledger row says "Parry stays uncompiled", which is correct. But `knight.json`, `noble.json` and `gladiator.json` carry the same `being_hit` + `ac_bonus` Parry, and bandit captain's Parry has the same shape. Those rows do not list Parry as a gap (noble's row is not partial at all).
* Verdict: real gap. I did not edit those rows (knight and gladiator Parry cannot be added to a partial note without deciding whether noble and bandit captain are still "authored"). **Producer decision needed**: either note Parry as a gap on the knight, gladiator, noble and bandit captain rows, or accept that the ledger counts "authored with unsupported_features" as authored.
* Follow-up (Producer, Dec 1 2026, 4:22 PM CT, after #474 was squash-merged): note Parry as a gap on the knight, gladiator, noble, and bandit captain rows. Knight and gladiator stay `**partial**` (Brave remains, and knight Leadership remains). Noble and bandit captain become `**partial**` for Parry; the partial count moves 112 to 114. Headline count cells are unchanged (authored 221, deferred 4). SRD 5.1 PDF: the captain (p.397), the knight (p.400), and the noble (p.401) each "adds 2 to its AC against one melee attack that would hit it" and "must see the attacker and be wielding a melee weapon"; the gladiator (p.399) "adds 3 to its AC" under the same conditions. The `being_hit` + `ac_bonus` reaction is still not compiled (`engine/core/sim/src/content.cpp:1973-1980`).

### 2.16 Lemure Hellish Rejuvenation (L234): accept-as-final (clause)

* SRD: "A lemure that dies in the Nine Hells comes back to life with all its hit points in 1d10 days." The plane and the multi-day timescale are outside any encounter. It is non-combat text.
* Verdict: accept-as-final for this clause, as Zach approved. The row is partial for other reasons (`lemure.json:61` Devil's Sight), so the ledger text is left as is. Apply when the other gaps close.
* Correction (post-#537 ledger review, Dec 17 2026): Devil's Sight is engine data since #537 (`devils_sight`, CONTENT_CONVENTIONS §85), so Hellish Rejuvenation is the lemure row's only remaining listed gap. The row stays partial until Rules rules on applying this accept-as-final. Superseded by the next line (:162) (2026-12-23): on Producer's direction, the §2.16 accept-as-final now applies after #537, and the lemure is complete in #543.
* 2026-12-17: on Producer's direction, the §2.16 accept-as-final now applies after #537, and the lemure is complete in #543. Hellish Rejuvenation stays an accepted description-only clause, not modelled.

### 2.17 Water Elemental 1-inch gap and squeeze (L228): 1-inch accept-as-final (clause); squeeze is a real gap; ledger row later updated

* Water Form (SRD 5.1 p.307): "It can move through a space as narrow as 1 inch wide without squeezing." The wording is the same as Air Form (p.306). The trait id `water_form` only sets `enter_hostile_space` (`engine/core/sim/src/content.cpp:2947`), the same path as `air_form`.
* Sub-tile 1-inch gap: the sim is tile-granular. There are no sub-tile openings, so no 1-inch gap exists to pass through. It is a permanent grid-model limit. Zach accepted this clause as final (Dec 1 2026, 3:50 PM CT, Producer widget t871s3469), same reason as 2.3.
* Squeeze gap (real, modelled): Water Form's "without squeezing" exemption is not modelled in `Combat::plan_step` (`engine/core/sim/src/combat.cpp:642` and following). A Large (2×2) water elemental that meets a 1-tile opening still Squeezes: movement cost is doubled, attacks against it have advantage, and it has disadvantage on Dexterity saving throws. There is no `water_form` / `enter_hostile_space` exemption on that path. This is a combat-relevant approximation, not a permanent grid-model limit (the same gap Design required the air elemental row to keep as `**partial**` on #474).
* Ledger: the water elemental row is already `**partial**` for other gaps. Its note records "the 1-inch gap is description only (not modelled)" and does not mention the `plan_step` squeeze gap, and it does not claim accept-as-final for that squeeze gap. This follow-up does not edit that ledger row (Producer, Dec 1 2026, 4:22 PM CT: record the squeeze gap in this memo; leave the row as is). R&M nit 1 on #474. Later, the row did record the squeeze gap. A docs pass then changed the 1-inch clause from "description only (not modelled)" to the same accept-as-final wording as the air elemental row. The row stays `**partial**` for the squeeze gap. `content/packs/srd51.core/monsters/water_elemental.json` Water Form still says the 1-inch gap is not modelled; that file is content and was not edited.

### 2.18 Wight zombie rising (L89): accept-as-final (clause), excluded row

* SRD (Life Drain): "A humanoid slain by this attack rises 24 hours later as a zombie under the wight's control". A 24-hour delay is outside an encounter. The same sentence caps the wight at twelve zombies ("The wight can have no more than twelve zombies under its control at one time"). That twelve-zombie cap is the same out-of-encounter limit. The wight row is on Zach's excluded list. Not touched in that pass. The ledger accepts the rising and the twelve-zombie cap as final (Wight row; Zach widget t871s3469). Sunlight Sensitivity was still open when this memo was written; it is now authored (`sunlight_sensitivity`, CONTENT_CONVENTIONS §73).

## 3. Rows deliberately not touched

* Excluded by Zach: giant toad, giant frog, kobold, wight, the Charge/prone-gate rows, and every HELD row. Vampire spawn stays in the vampire hold. Oni, lamia, night hag, couatl, the lycanthropes and the shield guardian are held.
* Open rows left alone: unauthored innate blocks (caster level may be omitted since #556), missing spells, basilisk and medusa reflection, item corrosion.
* Headline count cells (L16 and neighbors): never edited. Authored 221 and deferred 4 do not change. The partial count moves 116 to 112.

## 4. The remaining singletons

The plan listed 13 SNG rows: Shrieker, Knight, Priest, Ghast, Blink Dog, Bulette, Invisible Stalker, Merrow, Roper, Earth Elemental, Druid, Sea Hag, Air Elemental. Knight, Ghast and Air Elemental are in section 2. The rest are checked against the ledger text only. I did not re-verify each one in code, so "real gap" below means "the ledger note names a gap and I found nothing contradicting it".

| Row (line) | Verdict | Note |
|---|---|---|
| Shrieker (L78) | real gap, flagged | Shriek is a 300 ft alarm. `reactions[]` has no window for it and there is no noise model (`content.cpp:1973-1980`). I did not accept it as final: an alarm that alerts other monsters may matter in combat. Zach should decide. |
| Priest (L178) | real gap | Divine Eminence needs a slot-spend shape. |
| Blink Dog (L97) | real gap | Bite-then-teleport ordering (ledger). Keen Hearing and Smell is wired as `keen_senses` (hearing, smell) on the file. |
| Bulette (L223) | real gap | Standing Leap is description only (jump limits, running start, high jump). Deadly Leap (section 38, `:1154`) is a different feature. |
| Invisible Stalker (L226) | real gap | Faultless Tracker has no model, plus the open Invisible questions in the note. |
| Merrow (L179) | real gap | Pull needs a Strength contest and a pull; `forced_move` is push-only (ledger). |
| Roper (L224) | real gap | Tendril object, Strength-check and save disadvantage, Reel. |
| Earth Elemental (L203) | real gap | Earth Glide and Siege Monster. |
| Druid (L177) | real gap (open row) | Missing spells. Left alone. |
| Sea Hag (L227) | real gap | Illusory Appearance. Section 52 (`:1815`) covers the green hag's Visible Figure, and `:1822` says the sea hag's action of the same name is not that mechanic. |

## 5. Corrections to the sequencing plan

`/workspace/contracts/bestiary-partial-sequencing-plan.md` was wrong on these points. Update the lane plan accordingly.

* FLY group: Flyby is live. The three owl and snake rows are cleared (2.2), not a work group.
* DBU group: Death Burst is live (2.14). Since #556 an innate-only block may omit `caster_level`; the remaining gap was authoring the mephits' innate spells (and dust mephit's blinding Death Burst).
* INN group: innate casting is live and tested for the mephits (2.13). The caster-level decision landed in #556 (CONTENT_CONVENTIONS §94). The remaining blockers are unauthored innate blocks and the missing spells, not a contract.
* BLD group: the rules construct exists (2.8). The missing piece is a content loader hook, which needs a Rules contract.
* Bugbear (W0): stale, cleared (2.1).
* Ghast: Turn Undead exists (2.7). The gap is Turning Defiance: advantage for the ghast and any ghouls within 30 feet.
* Vampire spawn: Claws instead of damage is shipped (2.11).
* Oni Regeneration is `regain`, content-only once the hold lifts (2.9).

## 6. Checks run

* `tools/bestiary_editor/ledger.py`: `load_ledger()` reports no count errors, no warnings. Authored 221 (expected 221), parked 4 (expected 4), partial 112 (was 116).
* `python3 tools/validate/run_unittest_file.py tests/validate/test_bestiary_ledger.py`: 17 tests OK.
* `python3 tools/validate/run_unittest_file.py tests/validate/test_srd51_monsters.py`: 51 tests OK.
* The diff touches only `docs/` (docs-only in CI: the build jobs are skipped). `tools/ci_local.sh` builds C++ and was not run.

## 7. Follow-up after #474 (Producer, Dec 1 2026, 4:22 PM CT)

Docs-only follow-up off new main `70f4735499fe7075fcd91ad6c2dfc9ceb32653c3`. It does not edit the headline count cells (authored 221, deferred 4).

* Parry (see §2.15): knight and gladiator notes now record that Parry is not authored, with the official SRD 5.1 PDF bonuses (+2 on p.400 and +3 on p.399). Noble and bandit captain are marked `**partial**` for Parry (+2 on p.401 and p.397). Partial count moves 112 to 114.
* Flyby comment: `tests/validate/test_srd51_monsters.py:416` no longer lists Flyby as description-only. The three no-`effect` asserts are unchanged (see §2.2).
* Water elemental squeeze (R&M nit 1): §2.17 now records that Water Form has the same `plan_step` squeeze gap as Air Form. The water elemental ledger row is not edited.
* Out of scope: R&M nit 2 (Air/Water Form pack description text) waits on a later Producer OK.
