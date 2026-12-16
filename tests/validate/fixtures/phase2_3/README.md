# Phase 2.3 spell specimens

SRD 5.1 spell@1 documents for the Phase 2.3 mechanics (docs/CONTENT_CONVENTIONS.md section 83). Tools & Content packs them into
`srd51.core` after merge. Until then they live here, are validated by `tests/validate/test_spell_phase2_3.py`, and are loaded
by `engine/core/sim/tests/phase2_3_spells_tests.cpp`.

| file | spell | modelled | deferred |
|---|---|---|---|
| `vampiric_touch.json` | Vampiric Touch | the melee spell attack in reach, 3d6 necrotic (+1d6 per slot above 3rd), healing half the necrotic damage dealt, and the repeat attack with an action while concentrating | the AI hand-off |
| `enhance_ability.json` | Enhance Ability | advantage on checks of the chosen ability, Bear's Endurance 2d6 temporary hit points lost when the spell ends, Cat's Grace's fall guard, +1 target per slot above 2nd | Bull's Strength carrying capacity; a different choice per target |
| `flaming_sphere.json` | Flaming Sphere | the sphere in an unoccupied space, the Dex save (2d6 fire, half on a success, +1d6 per slot above 2nd) for a creature ending its turn within 5 feet | the bonus-action move and ram, barriers and pits, light, ignition |
| `sleet_storm.json` | Sleet Storm | the 40-foot-radius, 20-foot-tall cylinder: difficult terrain, heavily obscured, the Dex save against prone on entering or starting a turn there | dousing flames; the in-area concentration save |

Call Lightning and Wind Wall have no specimen: both are deferred whole (docs/SRD_SPELLS_DEFERRED.md).
