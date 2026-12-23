# Design note: Gust of Wind line overlay (renderer)

Status: presentation only. Stacked on Gust of Wind sim PR #557 (`cursor/phase3-gust-of-wind`). No sim, rules, schema, content, or hash change.

## What is read from sim

`Session::view` copies live zone fields the sim already stores. The renderer never writes them back, and it does not recompute coverage.

| View field | Sim source | Use |
|---|---|---|
| `ZoneOverlayView::tiles` | `Combat::zone_tiles` | The strip the sim covers. Empty list draws nothing. |
| `ZoneOverlayView::content_id` | `SpellDef::content_id` | `"srd51.spell.gust_of_wind"` selects this overlay. Other zones keep the #315 look table. |
| `ZoneOverlayView::dir_x` / `dir_y` | `ActiveZone::dir_x` / `dir_y` | Stored unit step, one of the eight grid rays. `0,0` draws nothing. |
| `ZoneOverlayView::owner` | `ActiveZone::owner` | Caster id. |
| `ZoneOverlayView::owner_tile` | `Combat::pos(owner)` | Footprint anchor (min-x / min-y). |
| `ZoneOverlayView::owner_footprint` | `Combat::footprint_size(owner)` | Live NxN. Large 2x2, Huge 3x3, Gargantuan 4x4. |
| `ZoneOverlayView::length_ft` / `width_ft` | `SpellDef::zone.length_ft` / `width_ft` | Gust is 60 / 10. The overlay paints the sim tile list; these values document the strip. |

The overlay does not call `zone_covers`, `area_preview`, or a local line template. When the caster steps, the next `zone_tiles` list moves with the footprint. When a bonus-action redirect stores a new `dir_x` / `dir_y`, the next snapshot paints that ray.

## How the overlay looks

Existing patterns only. No new sprite, clip, or image asset.

1. **Strip fill.** Same ground diamond as the #315 zone fills. Cool pale wash in the Fog Cloud / cold-breath family, see-through (`ZoneObscure::None`). Stripe gain from the Grease / Entangle pattern, scrolled with `anim_phase`, so the wind reads as flow rather than a fog bank.
2. **Strip rim.** The existing `ring()` diamond on boundary tiles of the sim list, same helper as zone rims, Faerie Fire, and the footprint ring. Soft rim, same lift as the Fog Cloud edge.
3. **Direction cue.** Small white diamonds on the spine, the same mark the breath line overlay already draws for a line burst (`breath_lateral` against the stored ray). Marks sit every other along-line step and scroll with `anim_phase`, so the push direction stays readable after a redirect.
4. **Tint path.** Sprite multiply, the same path as `light_tint` (#270). Fill, rim, and chevron stay alpha blend.

Depth: fill and rim occupy the zone overlay slot (layer 0, z = 1). Chevrons sit at z = 2, above that fill and below breath bursts (z = 5). A fight that never casts Gust keeps the previous draw list.

## Edge cases

- **Diagonal directions.** Sim stores one of the eight grid rays. The overlay follows `dir_x` / `dir_y` and the tiles `zone_tiles` already clipped to that ray. A diagonal strip is two tiles wide in the same way the sim coverage test is.
- **Walls.** `zone_covers` keeps a tile only when some caster-footprint tile has line of sight to it. Tiles behind a wall never enter `zone_tiles`, so the overlay stops where the sim stops. The painter also skips wall tiles and tiles with no floor.
- **Map edge.** `zone_tiles` walks a pad around the caster and does not clip to the chunk. The overlay draws a listed tile only when the view has a floor for it, so the strip ends at the last on-map floor.
- **Ending concentration.** Concentration loss removes the zone. The next view has no Gust `ZoneOverlayView`, and the overlay draws nothing.
- **Large casters.** The line starts at the live footprint. `zone_tiles` already excludes the caster's own NxN. Chevrons measure along-line distance from that footprint, the same origin `zone_covers` uses (doubled centre, stored unit step). An even footprint still uses the stored direction, not an aim tile.
- **Large targets.** Coverage is per tile. A Large, Huge, or Gargantuan body is in the line when any of its tiles is in `zone_tiles`. The overlay paints those tiles; it does not invent a second footprint test.
- **Redirect.** The bonus-action re-aim stores a new direction. Fill, rim, and chevrons follow the new tiles and the new ray on the next view.
- **Unseen / fog.** Unseen tiles stay bare, matching the zone overlay. The painter does not invent fog of war.
- **Dead caster.** If the owner is gone, `zone_tiles` is empty and nothing draws.

## Tests

Hand-built `ViewModel` overlay tests (null device), plus a Combat fixture that copies the same sim fields `Session::view` copies. New frame goldens cover an east strip, a diagonal strip, and a Large caster. Existing overlay, breath, and sim hashes stay pinned.
