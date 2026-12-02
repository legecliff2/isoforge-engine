# Charge "straight toward" scaffold (research only)

Status: scaffold and research only. Not an implementation plan and not a Rules contract.
The Rules contract C-CHG is still being drafted (`/workspace/contracts/c-chg-charge-straight-toward-v0.1.md` was not present when this note was written) and is not approved. Do not lock "straight" semantics, do not edit ledger rows or headline cells, and do not edit schema enums from this note.

Lane (Zach t871s3469, as kicked by Rules Manager): nine Charge rows — boar, goat, giant goat, giant sea horse, giant boar, rhinoceros, centaur, minotaur skeleton, minotaur. This note does not author or close those rows.

This branch is `cursor/charge-straight-toward`, opened as a draft off main `89ed3e5d`. It queues behind Keen batch 2 (#490). After #485 squashes, merge that main in by merge commit (never rebase). Do not freeze until Producer pings.

## Where a CONTENT_CONVENTIONS section would go

On this main, `docs/CONTENT_CONVENTIONS.md` ends at §62 (Swallow). New monster-mechanics sections are reserved for the §73–82 block. PR #485 adds §73 Sunlight Sensitivity in that block; it is not on this main yet. A Charge "straight toward" section would be the next free number in that block once #485 lands (expected §74). This draft does not add that section.

## Sources

- **SRD 5.1 print:** Wizards of the Coast, *System Reference Document 5.1* (SRD-OGL_V5.1.pdf, 2016). Page numbers below are the printed footer numbers (the same pagination §73 uses: kobold p.324, wight p.354). Quotes are the Charge trait only, stitched across a page break where needed.
- **a6212be mirror:** 5e-bits/5e-database commit `a6212beb4b278917c2cff41c2b04c4ef4f3e0d6f`, `src/2014/en/5e-SRD-Monsters.json`. The repo cites this file. The in-tree pin `tests/validate/data/srd51_monsters_5e_database_a6212be.json` is a reduced combat-stat table (name, AC, HP, attacks, and so on) and does **not** carry special-ability text, so Charge wording was read from that commit's full monsters file, not from the reduced pin.
- **Authored content:** `content/packs/srd51.core/monsters/<id>.json` on this main, `source.ref` "SRD 5.1".

The print writes "feet". a6212be usually abbreviates that to "ft." (exceptions noted). Authored `description` strings are mixed: some follow the print, some follow a6212be. This note quotes both and does not pick a winner.

## Exact Charge text for the nine lane monsters

Each block is: print quote (with page), then the a6212be `special_abilities` Charge `desc` (index in backticks), then how the JSON authors it today.

### Boar — `srd51.monster.boar` (Medium, walk 40, tusk reach 5)

SRD 5.1 print p.368–369 (the sentence breaks at the footer):

> Charge. If the boar moves at least 20 feet straight toward a target and then hits it with a tusk attack on the same turn, the target takes an extra 3 (1d6) slashing damage. If the target is a creature, it must succeed on a DC 11 Strength saving throw or be knocked prone.

a6212be index `boar`:

> If the boar moves at least 20 ft. straight toward a target and then hits it with a tusk attack on the same turn, the target takes an extra 3 (1d6) slashing damage. If the target is a creature, it must succeed on a DC 11 Strength saving throw or be knocked prone.

JSON: trait `charge` is `on_event` / `on: hit` / `limit: once_per_turn`, `when` = `weapon melee` + `moved_at_least_ft` 20. Effects: `extra_damage` 1d6 slashing, `save_condition` Str DC 11 prone (untimed). The only attack is tusk, so the melee gate is equivalent to "a tusk attack" on this stat block. The authored description uses "20 feet", matching the print, not a6212be's "20 ft."

Ledger (`docs/SRD_MONSTERS_DEFERRED.md` boar row): **partial** because "straight toward the target" isn't checked (the predicate counts movement only).

### Goat — `srd51.monster.goat` (Medium, walk 40, ram reach 5)

SRD 5.1 print p.381:

> Charge. If the goat moves at least 20 feet straight toward a target and then hits it with a ram attack on the same turn, the target takes an extra 2 (1d4) bludgeoning damage. If the target is a creature, it must succeed on a DC 10 Strength saving throw or be knocked prone.

a6212be index `goat`: same sentence with "20 ft." in place of "20 feet".

JSON: same trait shape as boar (`on_event hit`, once per turn, `weapon melee` + `moved_at_least_ft` 20). Effects: `extra_damage` 1d4 bludgeoning, Str DC 10 prone. Authored description uses "20 feet" (print). Sure-Footed is a separate description-only trait (not this lane).

### Giant Goat — `srd51.monster.giant_goat` (Large, walk 40, ram reach 5)

SRD 5.1 print p.376:

> Charge. If the goat moves at least 20 feet straight toward a target and then hits it with a ram attack on the same turn, the target takes an extra 5 (2d4) bludgeoning damage. If the target is a creature, it must succeed on a DC 13 Strength saving throw or be knocked prone.

a6212be index `giant-goat`: same sentence with "20 ft.". The subject is "the goat", not "the giant goat".

JSON: same trait shape as goat. Effects: `extra_damage` 2d4 bludgeoning, Str DC 13 prone. Authored description uses "20 ft." (a6212be), not the print's "20 feet".

### Giant Sea Horse — `srd51.monster.giant_sea_horse` (Large, walk 0 / swim 40, ram reach 5)

SRD 5.1 print p.379:

> Charge. If the sea horse moves at least 20 feet straight toward a target and then hits it with a ram attack on the same turn, the target takes an extra 7 (2d6) bludgeoning damage. It the target is a creature, it must succeed on a DC 11 Strength saving throw or be knocked prone.

The second sentence in the print begins **"It the target"**. That is the glyph sequence in the 2016 PDF, not an extraction artifact (the same sentence is checked against the raw text). a6212be index `giant-sea-horse` prints **"If the target"** and abbreviates "20 ft.":

> If the sea horse moves at least 20 ft. straight toward a target and then hits it with a ram attack on the same turn, the target takes an extra 7 (2d6) bludgeoning damage. If the target is a creature, it must succeed on a DC 11 Strength saving throw or be knocked prone.

JSON: same trait shape as goat. Effects: `extra_damage` 2d6 bludgeoning, Str DC 11 prone. Authored description follows a6212be ("20 ft.", "If the target"), not the print typo. The subject is "the sea horse". Speed is swim-only. Water Breathing is description only (not this lane).

### Giant Boar — `srd51.monster.giant_boar` (Large, walk 40, tusk reach 5)

SRD 5.1 print p.373:

> Charge. If the boar moves at least 20 feet straight toward a target and then hits it with a tusk attack on the same turn, the target takes an extra 7 (2d6) slashing damage. If the target is a creature, it must succeed on a DC 13 Strength saving throw or be knocked prone.

a6212be index `giant-boar`: same sentence with "20 ft.". The subject is "the boar", not "the giant boar".

JSON: same trait shape as boar. Effects: `extra_damage` 2d6 slashing, Str DC 13 prone. Authored description uses "20 ft." (a6212be). Relentless is a separate trait (damage_at_most 10); not this lane. The ledger already notes that a6212be's Relentless name omits the recharge clause, which the authored name keeps.

### Rhinoceros — `srd51.monster.rhinoceros` (Large, walk 40, gore reach 5)

SRD 5.1 print p.388:

> Charge. If the rhinoceros moves at least 20 feet straight toward a target and then hits it with a gore attack on the same turn, the target takes an extra 9 (2d8) bludgeoning damage. If the target is a creature, it must succeed on a DC 15 Strength saving throw or be knocked prone.

a6212be index `rhinoceros`: same sentence with "20 ft.".

JSON: same trait shape as boar/goat. Effects: `extra_damage` 2d8 bludgeoning, Str DC 15 prone. Authored description uses "20 ft." (a6212be). The only attack is gore.

### Centaur — `srd51.monster.centaur` (Large, walk 50, pike reach 10, hooves, longbow)

SRD 5.1 print p.267:

> Charge. If the centaur moves at least 30 feet straight toward a target and then hits it with a pike attack on the same turn, the target takes an extra 10 (3d6) piercing damage.

There is no saving throw and no prone. The required distance is **30 feet**, not 20. The trigger attack is specifically the pike (reach 10), not hooves.

a6212be index `centaur`: same sentence with "30 ft.".

JSON: trait `charge` is description only (no `effect`). Mechanics live on the pike's `on_hit`: `extra_damage` 3d6 piercing, `when` = `moved_at_least_ft` 30 only (no `weapon melee` conjunct; the rider is already on the pike). Hooves and longbow have no Charge rider, which is why this is not a trait-level melee `on_event` (that would also fire on hooves). Authored description uses "30 ft." (a6212be). Multiattack is pike + hooves, or longbow ×2.

### Minotaur Skeleton — `srd51.monster.minotaur_skeleton` (Large, walk 40, greataxe, gore reach 5)

SRD 5.1 print p.346:

> Charge. If the skeleton moves at least 10 feet straight toward a target and then hits it with a gore attack on the same turn, the target takes an extra 9 (2d8) piercing damage. If the target is a creature, it must succeed on a DC 14 Strength saving throw or be pushed up to 10 feet away and knocked prone.

The required distance is **10 feet**, not 20. The failed-save result is a **push of up to 10 feet and prone**, not prone alone. The subject is "the skeleton".

a6212be index `minotaur-skeleton`: the same wording, including "10 feet" and "10 feet away" (this is one of the a6212be rows that does **not** abbreviate to "ft.").

JSON: trait `charge` is description only. Mechanics live on the gore's `on_hit`: `extra_damage` 2d8 piercing and `save_condition` Str DC 14 prone, each gated by `moved_at_least_ft` 10. The greataxe has no Charge rider. **The push is not authored** — the ledger already records that the failed-save push of up to 10 feet stays in the Charge text (packing lock: not `forced_move`). That gap is not "straight toward" and is not in scope for this scaffold. Authored description matches the print / a6212be ("10 feet").

### Minotaur — `srd51.monster.minotaur` (Large, walk 40, greataxe, gore reach 5)

SRD 5.1 print p.333:

> Charge. If the minotaur moves at least 10 feet straight toward a target and then hits it with a gore attack on the same turn, the target takes an extra 9 (2d8) piercing damage. If the target is a creature, it must succeed on a DC 14 Strength saving throw or be pushed up to 10 feet away and knocked prone.

Same mechanical shape as the skeleton (10 feet, gore only, extra 2d8 piercing, Str DC 14, push up to 10 feet and prone). The subject is "the minotaur". No Multiattack.

a6212be index `minotaur`: same sentences with "10 ft." and "10 ft. away".

JSON: same authoring as the skeleton (description-only trait; gore `on_hit` with extra 2d8 piercing and Str DC 14 prone, both `moved_at_least_ft` 10; no push rider). Authored description follows a6212be ("10 ft.", "10 ft. away"), not the print's "feet". Reckless and Labyrinthine Recall are not this lane. The ledger records the same push packing-lock as the skeleton.

## Authoring shapes (summary)

Two live shapes, both already using `moved_at_least_ft`. A "straight toward" check has to work in both.

| Monster | Distance | Attack | Extra damage | Failed save | Where it is authored |
|---|---|---|---|---|---|
| Boar | 20 | tusk | 1d6 slashing | Str DC 11 prone | trait `on_event hit`, once per turn, `weapon melee` + `moved_at_least_ft` |
| Goat | 20 | ram | 1d4 bludgeoning | Str DC 10 prone | same trait shape |
| Giant goat | 20 | ram | 2d4 bludgeoning | Str DC 13 prone | same trait shape |
| Giant sea horse | 20 | ram | 2d6 bludgeoning | Str DC 11 prone | same trait shape |
| Giant boar | 20 | tusk | 2d6 slashing | Str DC 13 prone | same trait shape |
| Rhinoceros | 20 | gore | 2d8 bludgeoning | Str DC 15 prone | same trait shape |
| Centaur | **30** | **pike only** | 3d6 piercing | **none** | pike `on_hit` only; trait has no effect |
| Minotaur skeleton | **10** | **gore only** | 2d8 piercing | Str DC 14 **prone; push unauthored** | gore `on_hit`; trait has no effect |
| Minotaur | **10** | **gore only** | 2d8 piercing | Str DC 14 **prone; push unauthored** | gore `on_hit`; trait has no effect |

Seven of the nine are Large. The centaur is the only one with reach 10 and a 50-ft walk, and the only Charge in this lane with no save.

## Other SRD Charge / Pounce text (out of this lane, for comparison)

These are **not** among the nine rows. They are listed because they share the "moves at least N feet straight toward …" clause, so a shared predicate would be visible to them if they keep using `moved_at_least_ft`. This draft does not touch their JSON, ledger rows, or holds.

- **Elk** (print p.372) and **giant elk** (print p.375): Charge, 20 feet, ram, "extra 7 (2d6) damage" with no type word, then a Str prone save (DC 13 / 14). Already authored on the ram `on_hit` only. Ledger partial for "straight toward" (and, on elk, the typeless damage and hooves prone-target gate).
- **Unicorn** (print p.352): Charge, 20 feet, horn, extra 9 (2d8) piercing, Str DC 15 prone. Held; do not touch.
- **Wereboar** (print p.327): "Charge (Boar or Hybrid Form Only)", **15 feet**, "hits it with its tusks", extra 7 (2d6) slashing, Str DC 13 prone. Lycanthrope hold; do not touch. a6212be indexes `wereboar-boar` / `wereboar-hybrid`.
- **Trampling Charge** (elephant p.372, gorgon p.318, mammoth p.384, triceratops p.279, warhorse p.392): "moves at least 20 feet straight toward a **creature**" (not "a target"), gore/hooves, a prone save, then a bonus-action stomp/hooves if the target is prone. The bonus attack is a known separate gap (prone-target gate, later in this lane as PR 3). "Straight toward" is also called out as partial on those rows.
- **Pounce** (lion, panther, tiger, saber-toothed tiger, weretiger): "straight toward a **creature**", then a claw hit and a bonus bite if prone. Weretiger is held. Same "straight toward" clause; not this PR.

Wording differences worth flagging inside the nine, relative to that wider set:

1. Distances are not all 20: centaur 30, both minotaurs 10 (wereboar, out of lane, is 15).
2. Centaur Charge has no save and no prone — extra pike damage only.
3. Both minotaurs add a failed-save push, which is not authored.
4. Print typo on giant sea horse: "It the target"; a6212be and the authored description silently read "If".
5. "feet" vs "ft." is inconsistent across print, a6212be, and authored descriptions, including between the two minotaurs in a6212be itself (skeleton uses "feet", living minotaur uses "ft.").
6. Several "giant" stat blocks name the smaller creature in the sentence ("the goat", "the boar", "the sea horse", "the skeleton").

## Existing `moved_at_least_ft` path

Historic decision, still in force until a new contract says otherwise: **VERSION_BUMP_BATCH Q4** (`docs/proposals/VERSION_BUMP_BATCH.md` around lines 494–499). `moved_at_least_ft` means the owner has moved at least `ft` feet this turn (`TurnBudget::moved_ft`, tiles × 5, fed by sim's `ActionRequest::move_tiles`) before the attack. There is no path history, so "in a straight line toward the target" is **not** enforced: a creature that walks 20 ft sideways or away and then attacks still qualifies. Q4 called this slightly generous to the attacker, and said that if it matters later, a sim-supplied `charged_straight` fact could be added **as a new predicate without changing this one**. `types.hpp` still comments `MovedAtLeastFt` as "Q4: no path direction".

This scaffold does not adopt or reject that sketch.

### Content and schema

- JSON key: `{ "kind": "moved_at_least_ft", "ft": N }`. Used in trait `effect.when` and in attack `on_hit[].when`.
- Schema: `schemas/common/v2.schema.json` (kind enum and the `if`/`then` that requires `ft` and allows only `kind`/`ft`). Same kind also appears in older monster schema copies. **Do not edit these enums in this draft.**
- Loader (rules): `engine/rules/content/src/spell_loader.cpp` — kind `moved_at_least_ft`, `ft` must be in `[5, 32767]`, stored as `PredicateKind::MovedAtLeastFt` with `Predicate::a = ft`.
- Sim content compiler: `engine/core/sim/src/content.cpp` uses the same common predicate loader for `on_event` triggers and `on_hit` riders (no Charge-specific kind).

### Rules evaluation

- Enum: `engine/rules/include/rules5e/types.hpp` (`PredicateKind::MovedAtLeastFt`).
- Predicate: `engine/rules/src/encounter.cpp` — `owner.id == turn_body(s) && s.budget.moved_ft >= p.a`. Own turn only (the acting creature's turn, including a possessed body on the ghost's turn; see tests).
- Budget: `TurnBudget::moved_ft` in `engine/rules/include/rules5e/encounter.hpp`. Incremented only when an own-turn `ActionKind::Move` **completes** (`Moved` is emitted): `moved_ft += 5 * req.move_tiles`. An opportunity-attack-interrupted move does not count. A rejected request changes nothing. The counter resets with the turn budget. `move_tiles` is a sim fact (tile count, not terrain cost; difficult terrain can raise `move_ft` without raising `moved_ft`). A request with `move_tiles == 0` adds nothing.
- Positions and paths do not live in rules. `encounter.hpp` says positions/distances/perception live in sim; requests carry the facts rules needs. There is today **no** path history, start tile, dest tile, or "toward target" flag on `ActionRequest` or `TurnBudget` for Charge. `move_tiles` is only a count.
- Sim fills `move_tiles` from a path in `engine/core/sim/src/combat.cpp` (ordinary steps, some forced/legendary/readied moves). Built-in walking is typically one tile per Step (`chebyshev(from, to) == 1`). Grid distance is chebyshev / `rect_distance` over footprints (Large creatures occupy more than one tile). Rules never sees that path, only the resulting `move_tiles` when the move completes.

### Tests already on main (distance and turn, not direction)

- `engine/rules/tests/triggers_tests.cpp`: `"Charge / Pounce: moved_at_least_ft uses moved_ft of the owner's own turn"` — 15 ft does not fire, 20 and 30 ft do. No path, no target direction.
- `engine/rules/tests/foundation_tests.cpp`: `"moved_ft: 5 * move_tiles only when the move completes, reset each turn"` and `"moved_ft: an opportunity-attack-interrupted move does not count; a declined one does"`.
- `engine/rules/tests/possession_tests.cpp`: `"Haste, Slow, Command and moved_at_least_ft follow the body on the ghost's turn"` — 20 ft of the body's movement on the ghost's turn fires the rider.
- `engine/core/sim/tests/trigger_content_tests.cpp` loads a `moved_at_least_ft` 20 predicate in pack JSON.
- `engine/core/sim/tests/shapechanger_content_tests.cpp` covers wereboar Charge only as a form gate (held lycanthrope; not this lane).
- There is no existing test that a sideways, away, or bent path fails Charge.

## What "straight toward" would need (open questions; no decision)

Do not treat any of the following as a ruling. C-CHG has to answer them. Implementation must not approximate the SRD if a case cannot be represented honestly.

1. **Encoding, without locking it.** Q4 sketched a new sim-supplied `charged_straight` predicate that would sit beside `moved_at_least_ft` rather than changing it. Other shapes (a new conjunct on the existing kind, a richer `moved_at_least_ft`, a sim fact folded into the current predicate) are also imaginable. This draft must not add a `PredicateKind`, schema enum, EventKind, or hash tag. 0xEC–0xED are not approved. Schema stays 14.
2. **What "straight" means on this grid.** The sim steps to adjacent tiles, including diagonals (chebyshev). Open: axis-aligned only; a king-move diagonal as a straight line; a Bresenham / "no detour" corridor; forbidding any step that does not stay on the line from the start tile to the target.
3. **What "toward the target" means.** Open: every step must decrease `rect_distance` to the target's footprint; the path must stay on the start-to-target line; a later step may be sideways as long as the net displacement is toward the target. The sentence is "straight toward a target and then hits it", not "ends closer than it started".
4. **Which feet of the turn count.** Open: any `moved_ft` this turn plus a straight last-approach of N feet; the entire move since turn start; only a single uninterrupted Move action of N feet. A creature could walk in a circle and then go straight, or walk straight past and come back.
5. **Large footprints.** Seven of the nine are Large. Open: line to which tile of the target; from which tile of the charger (anchor, nearest tiles, centres). `rect_distance` already uses footprints; a straight-line rule has to say more than that.
6. **Reach.** The centaur pike has reach 10, so a legal hit can end two tiles away. Open: a straight path that stops at reach still qualifies; the charger must enter a 5-ft adjacent tile.
7. **Movement mode.** Giant sea horse is swim-only. `moved_ft` already counts a completed own-turn Move regardless of `move_mode`, but a contract should say whether a swim path is measured the same way as a walk path.
8. **Forced, interrupted, and off-turn movement.** Interrupted moves already do not add `moved_ft`. Open: being shoved first; a readied Move (Q4 already excludes off-turn readied Moves from `moved_ft`); difficult terrain (tiles vs cost); jumping (`jumped_ft` is not `moved_ft`).
9. **Scope.** The nine Charge rows only, or every existing `moved_at_least_ft` user that prints "straight toward" (elk, giant elk, Trampling Charge, Pounce)? A shared predicate would change those rows' outcomes even if this PR does not edit their ledger cells. Wereboar, weretiger, and unicorn stay held either way.
10. **Two authoring shapes.** The check has to hold for trait-level `on_event` (boar group, any melee weapon on a one-attack block) and for attack-scoped `on_hit` (centaur pike, minotaur gore) so hooves / greataxe / longbow still do not carry Charge.
11. **The minotaur push** is a documented packing lock, not part of "straight toward". Do not sneak it in.
12. **Description typography** ("feet" vs "ft.", the giant sea horse "It" typo) is a source-fidelity question, not a predicate question. Do not silently "fix" print text without a Rules call.

## Candidate tests (not written in this draft)

Distance and turn regressions that already exist should keep passing for the current predicate until a contract replaces or wraps it.

Direction / approach (once C-CHG defines "straight"):

- Axis-aligned path of the required feet straight toward the target, then the named attack hits: Charge fires (boar 20, centaur 30, minotaur 10 — just at the threshold and one tile short).
- The same feet sideways, or away from the target, then the named attack hits: does not fire (this is the case Q4 currently allows).
- A bent path of at least N feet that ends adjacent (or at pike reach) but is not straight: outcome per the contract.
- Wander, then a final straight approach of N feet: outcome per the contract.
- Centaur: 30 feet straight, pike hits, extra 3d6; hooves or longbow after the same movement do not deal the Charge damage. Reach 10: a straight path that stops two tiles away and hits with the pike.
- Minotaur / skeleton: 10 feet straight, gore hits, extra 2d8 and the prone save; greataxe after the same movement does not. Do not assert a push unless the contract separately authors it.
- One of the trait-level blocks (boar or goat): melee `on_event` still requires the hit and once-per-turn.
- Large footprint charger and/or Large target (giant boar, rhinoceros, centaur).
- Giant sea horse: a swim Move of 20 feet straight toward, then ram.
- An opportunity-attack-interrupted approach does not qualify (already true of `moved_ft`).
- Off-turn / not the body's turn does not qualify; possession still follows the body (existing tests).
- Difficult terrain: tile count, not movement cost, is what `moved_ft` uses; the contract should say whether "straight toward" cares about that.

Out of scope for this candidate list: Pounce bonus bites, Trampling Charge bonus stomps, Sure-Footed, Relentless, lycanthropes, unicorn, ledger headline cells, and new EventKind / hash-tag tests.

## Invariants this draft must not disturb

Schema 14; pins `0x40c5e7a2531bae06` and `0x67bca9677135717d` not re-baselined; wyrmling `e3a911c69efcd4bc`; pool 42; no new EventKind or hash tag; no headline-cell edits; lycanthropes and other holds untouched; no approximation of the SRD.
