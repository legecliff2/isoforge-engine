# Design note: Enlarge/Reduce scale cue (renderer)

Status: presentation only. Stacked on Enlarge/Reduce sim PR #552 (`cursor/eng-enlarge-reduce-0xef`). No sim, rules, schema, content, or hash change.

## What is read from sim

`Session::view` copies live combatant fields the sim already stores. The renderer never writes them back.

| View field | Sim source | Use |
|---|---|---|
| `ActorView::size_steps` | `Combatant::size_steps` | `0` draws nothing. `+1` is Enlarge. `-1` is Reduce. |
| `ActorView::body_size` | `Combatant::size` | Live category after fit and clamps. Badge text. |
| `ActorView::size_base` | `Combatant::size_base` | Category before the spell. Badge shows `base>live` when they differ. |
| `ActorView::footprint` | `Combat::footprint_size` | Live NxN side. The cue ring uses this side, including Large 2x2, Huge 3x3, and Gargantuan 4x4. |
| `ActorView::tile` | committed tile / `Combat::pos` | Footprint anchor (min-x / min-y). |

`size_spell` is not copied. The cue does not read events, `Footprint` logs, or concentration. When the spell ends, sim sets `size_steps` back to 0 and the next snapshot drops the cue.

## How the cue looks

Existing patterns only. No new sprite, clip, or image asset.

1. **Footprint ring.** The same procedural diamond `ring()` already used for the current-turn ring, the multi-tile base ring, and the Faerie Fire outline. Enlarge scales that diamond to 1.18 of the live footprint. Reduce scales it to 0.72. Placement matches `footprint_geom`: drawn on the front tile, diamond covering the NxN. Layer 0, z 9, same slot as the selection ring. Drawn after that ring so the scale cue stays readable on the current actor.
2. **Tint.** Sprite multiply, the same path as `light_tint` (#270) and the zone look table (#315). Enlarge uses Grease amber `{0.86, 0.68, 0.16}`. Reduce uses Fog Cloud cool wash `{0.55, 0.64, 0.82}`. The body (pawn or stand-in) is multiplied by a light warm or cool factor so the token itself reads as grown or shrunk. Invisible still ghosts; the ring alpha drops the same way Faerie Fire does.
3. **Size badge.** Screen-space text above the name, using the existing bitmap font. `ENL` or `RED`, then the live size short name. When live size differs from `size_base`, the badge is `ENL MED>LRG` (and the Reduce mirror).

The stand-in canvas stays 1:1. Footprint rings and the cue follow the live side. A missing kit still grows the placeholder pawn with the footprint, as it already does.

## Edge cases

- **No-room fit.** Enlarge can leave size and footprint unchanged (`size_steps == +1`, Medium still 1x1, Huge still 3x3). The outer amber ring and `ENL` badge still draw, keyed off `size_steps`, so a cast that could not grow is still visible.
- **Tiny / Gargantuan clamps.** Reduce on Tiny keeps Tiny and a 1x1 footprint, with `size_steps == -1`. Enlarge on Gargantuan keeps Gargantuan and a 4x4, with `size_steps == +1`. The inner or outer ring still draws on that live footprint. The badge shows the clamped live size.
- **Ending the effect.** Concentration loss restores `size_base` and clears `size_steps`. The cue disappears on the next view. A refused Immutable Form cast never sets `size_steps`, so no cue appears.
- **Dead.** No cue, matching the Faerie Fire outline.
- **Unseen / fog.** The actor loop already skips tokens the shown team cannot see. The cue is not drawn for a hidden actor.
- **Hop and altitude.** The cue ring stays on the ground point with the selection ring. The badge follows the name / HP head anchor.

## Tests

Hand-built `ViewModel` overlay tests (null device), plus a Combat fixture that copies the same sim fields `Session::view` copies. New frame goldens cover Enlarge and Reduce. Existing overlay, equip, and sim hashes stay pinned.
