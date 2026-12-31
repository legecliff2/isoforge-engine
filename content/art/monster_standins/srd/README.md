# SRD per-monster art

This directory stores the canonical 4-facing, 9-clip kits for **2 tiny**, **1 small**, **42 medium**, **3 large**, **22 Huge**, and **5 Gargantuan** SRD creatures. The frames are Long Dusk Mapping B.

Twenty-six medium kits landed in [PR #449](https://github.com/legecliff2/isoforge-engine/pull/449) and were remapped to Mapping B in [PR #458](https://github.com/legecliff2/isoforge-engine/pull/458). Eleven more — ten Group D creatures that now have content rows, plus couatl — were added as Mapping B kits in [PR #461](https://github.com/legecliff2/isoforge-engine/pull/461). The 22 Huge kits (every `size: huge` row in srd51.core, including the five adult chromatics and the five adult metallics) are added here, remapped from the local construction-grey sources with the same Mapping B swap as R3 (`remap_long_dusk.py`).

## Why not `frames/{bin}/{facing}/`

The generic silhouette stand-ins stay at:

`content/art/monster_standins/frames/{bin}/{facing}/mon_{bin}_{facing}_{clip}_{ff:02d}.png`

This tree does not overwrite them, and it does not change `content/packs/srd51.core/art/clips.json` or any monster content row. The renderer loads a creature from `srd/{slug}/{bin}/` when that directory exists, and otherwise keeps the generic bin kit. There is still no shared `frames/huge/` fallback; these 22 per-monster Huge kits are what replace the magenta checkers for pack Huges.

## Layout

```
content/art/monster_standins/srd/{slug}/tiny/{facing}/mon_{slug}_tiny_{facing}_{clip}_{ff:02d}.png
content/art/monster_standins/srd/{slug}/small/{facing}/mon_{slug}_small_{facing}_{clip}_{ff:02d}.png
content/art/monster_standins/srd/{slug}/medium/{facing}/mon_{slug}_medium_{facing}_{clip}_{ff:02d}.png
content/art/monster_standins/srd/{slug}/large/{facing}/mon_{slug}_large_{facing}_{clip}_{ff:02d}.png
content/art/monster_standins/srd/{slug}/huge/{facing}/mon_{slug}_huge_{facing}_{clip}_{ff:02d}.png
content/art/monster_standins/srd/{slug}/gargantuan/{facing}/mon_{slug}_gargantuan_{facing}_{clip}_{ff:02d}.png
content/art/monster_standins/srd/clips.json          # art manifest for the 2 tiny + 1 small + 42 medium + 3 large + 22 Huge + 5 Gargantuan kits
content/art/monster_standins/srd/SMOKE21.md … SMOKE30.md
```

`{facing}` is `se`, `sw`, `ne`, or `nw`. The 9 clips and frame counts match `MONSTER_STANDIN_SPEC.md`: idle 4, walk 6, react 3, attack 6, cast 4, stun 4, death 5, fall 3, fall_impact 3 (38 frames × 4 facings = 152 PNG per creature).

- Tiny: canvas 16×16, pivot (8,15).
- Small: canvas 24×32, pivot (12,31).
- Medium: canvas 32×48, pivot (16,47).
- Large: canvas 48×64, pivot (24,63).
- Huge: canvas 72×96, pivot (36,95), drawn 1:1.
- Gargantuan: canvas 96×128, pivot (48,127), drawn 1:1.

## Roster (26 from PR #449 / #458)

| smoke | slugs |
|---|---|
| 21 | gargoyle, invisible-stalker, xorn |
| 22 | blink-dog, dryad, green-hag, satyr |
| 23 | sea-hag |
| 24 | hell-hound |
| 25 | succubus-incubus, basilisk, death-dog |
| 26 | ettercap, grick, harpy |
| 27 | medusa, rust-monster, gray-ooze |
| 28 | shrieker, violet-fungus, swarm-of-bats |
| 29 | swarm-of-insects, swarm-of-poisonous-snakes, swarm-of-quippers |
| 30 | swarm-of-rats, swarm-of-ravens |

## Added (11 Group D + couatl)

| smoke | slugs added |
|---|---|
| 21 | azer |
| 23 | barbed-devil, bearded-devil |
| 24 | erinyes, lemure, night-hag |
| 28 | swarm-of-beetles |
| 29 | swarm-of-centipedes |
| 30 | swarm-of-spiders, swarm-of-wasps |
| 17 | couatl (no SMOKE17 note in this repo; the production record stays local) |

## Added (22 Huge)

adult-black-dragon, adult-blue-dragon, adult-brass-dragon, adult-bronze-dragon, adult-copper-dragon, adult-gold-dragon, adult-green-dragon, adult-red-dragon, adult-silver-dragon, adult-white-dragon, awakened-tree, elephant, giant-ape, giant-constrictor-snake, giant-crocodile, giant-elk, giant-shark, hill-giant, killer-whale, mammoth, stone-giant, triceratops.

These are every `size: huge` row in srd51.core, including the five adult chromatics and the five adult metallics. Local animation notes stay local; fps and mode in `clips.json` follow the engine 9-clip template.

## Added (5 ancient chromatic Gargantuan)

ancient-black-dragon, ancient-blue-dragon, ancient-green-dragon, ancient-red-dragon, ancient-white-dragon.

Real 96×128 Palette B kits (pivot (48,127)) for the five ancient chromatic dragons, 152 frames each (760 PNG). Stills used 40 fal; animation used 0 fal. Authorized under Zach t881s3516 via Producer. `monster_art_dir(srd51.monster.ancient_<color>_dragon)` is `ancient-<color>-dragon`, and with no `visual` key `bin_of(Gargantuan)` is `gargantuan`, so these load from `srd/{slug}/gargantuan/` once the L3 content rows land (they are not on main yet). fps and mode in `clips.json` follow the engine 9-clip template.

Softs: white and green NE/NW are SE-as-NE copies (byte-identical to the front facing). The pivot marker is merged into a foot on black, blue, and red NE/NW, as delivered in the stills.

## Added (7 formerly held)

imp, quasit (tiny); doppelganger, mimic (medium); aboleth, solar, unicorn (large). Released from the held list on 2026-12-23. Art only: no content rows are added here. Remapped from the local construction-grey sources with the same Mapping B swap; no new image generation.

## Added (wererat-rat-form)

`wererat-rat-form` (small): Long Dusk Palette B shapechanger kit, canvas 24×32, pivot (12,31). 9 clips × 4 facings = 36 entries in `clips.json`, 152 PNG frames. `clips.json` now has 2,628 entries (previously 2,592). fps and mode follow the engine 9-clip template; `mirrored_from` is null for all entries of this kit.

A wererat paperdoll draws `wererat-rat-form` when the wererat wears rat form and the kit directory exists at the form's live size. True form, and a form with no kit directory, stay on the paperdoll.

## Added (werewolf-hybrid-form)

`werewolf-hybrid-form` (medium): Long Dusk Palette B shapechanger kit, canvas 32×48, pivot (16,47). 9 clips × 4 facings = 36 entries in `clips.json`, 152 PNG frames. `clips.json` now has 2,664 entries (previously 2,628). fps and mode follow the engine 9-clip template; `mirrored_from` is null for all entries of this kit.

A werewolf paperdoll draws this form kit when the werewolf wears hybrid form and the kit directory exists at the form's live size. The form kit is drawn as a whole body, without equipment overlays. In true form, or when this kit directory is missing, the werewolf draws the paperdoll.

## Added (wererat-hybrid-form)

`wererat-hybrid-form` (medium): Long Dusk Palette B shapechanger kit, canvas 32×48, pivot (16,47). 9 clips × 4 facings = 36 entries in `clips.json`, 152 PNG frames. `clips.json` now has 2,700 entries (previously 2,664). fps and mode follow the engine 9-clip template; `mirrored_from` is null for all entries of this kit.

A wererat paperdoll draws this form kit when the wererat wears hybrid form and the kit directory exists at the form's live size. The form kit is drawn as a whole body, without equipment overlays. In true form, or when this kit directory is missing, the wererat draws the paperdoll.

## Held back (kept local, not in this tree)

`chain-devil` and `rakshasa` still have no content spec row on main (held for Rules contracts). The other 10 D-list Huge creatures (tyrannosaurus-rex, balor, cloud/fire/frost/storm giant, behir, hydra, remorhaz, treant) have local art but no pack row yet. The gargantuan bin is in the engine (96×128, pivot (48, 127); added in [PR #484](https://github.com/legecliff2/isoforge-engine/pull/484)); the five ancient chromatic dragons are its first per-monster kits (see Added above).

## Facings / mirrors

SW/NW are not exact mirrors of SE/NE. A pixel comparison of all 1,976 west frames of the original 26 kits (horizontal flip plus the known +1px pivot shift, matching engine `hflip_pivot`, and also the art-script variant that then clears columns 0 and 31) found:

- 1,086 / 1,976 exact under the art-script flip+shift+clear-edges transform. 200 of those also match engine `hflip_pivot` with no extra edge clear.
- 890 / 1,976 differ further (hand-retouched flips: many walk, attack, and death frames have large deltas; a smaller set are 2px-class edge or bridge touch-ups).
- No kit is an exact `hflip_pivot` match on every west frame. `swarm-of-bats` is the only kit whose 76 west frames are all exact under the clear-edges variant.

The 11 added medium kits and the 22 Huge kits also leave `mirrored_from` null, so a lookup will not treat SW/NW as derived; those west frames are hand-retouched flips rather than exact mirrors.

## Source

The original 26 grey medium kits were copied from `/workspace/isoforge-default-art/monster-srd/` after the 2026-11-24 tiny/small/medium/large dedupe, then remapped to Long Dusk Mapping B. The 11 added medium kits were copied from the verified Mapping B tree `/workspace/isoforge-default-art/monster-srd/frames_long_dusk/`. The 22 Huge kits were remapped from the local construction-grey sources with `remap_long_dusk.py`'s Mapping B tables (`#1E2228→#2E1A24`, `#5C6370→#5C453E`, `#8C7A62→#7E6450`, `#828282→#A77C57`); alpha, canvas, and pivot were left unchanged. Original construction greys remain the local source, so the remap is reversible. Backups (`_v1`, `_v2`, `_v2_preplant`, `_soft`, `_soft2`) were not included.
