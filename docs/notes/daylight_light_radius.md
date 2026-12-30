# Design note: Daylight light-radius overlay (renderer)

Status: presentation only. Daylight sim is on main as `989669f1`. No sim, rules, schema, content, or hash change. The #535 light driver is a read-only source of published frames.

## What is read from sim

`Session::view` already copies the published `LightFrame` onto `LightView`. The renderer never writes those fields back, and it does not call `derive_sight` or `fill_sight_cues`.

| View field | Sim / driver source | Use |
|---|---|---|
| `LightSourceView::preset` | `LightSource::preset` (`srd51.core.light.daylight`) | Marks a Daylight source. Other presets draw no radius overlay. |
| `LightSourceView::index` | `LightId::index` (`kDaylightLightIdBase` + zone id) | Stable sort key. Also accepted when the preset is missing. |
| `LightSourceView::tile` | published source tile | Centre of the bright radius and the dim band. |
| `LightSourceView::bright_ft` / `dim_ft` | published radii (Daylight 60 / 60) | Bright tiles = `bright_ft / 5`. Dim outer tiles = `(bright_ft + dim_ft) / 5`. |
| `LightSourceView::lit` | published lit bit | Unlit sources draw nothing. |
| `LightSourceView::carrier` / `carrier_id` | published carrier | Creature carriers follow the live footprint centre, the same anchor the glow uses. |
| `LightChunkView::samples` | packed `LightSample` | Magical-dark tiles keep the Darkness look. Fills follow the published Bright / Dim level, capped by Daylight's geometric reach. No sample, or published Dark, gets no fill. |
| Fog masks | shown-team `seen_now` | Unseen tiles stay bare. |

Distance is Chebyshev tiles, matching `source_level`. Lighting stays 2D, so the 60 ft sphere is a Chebyshev square. The dim ring is shed light, not the spell's area (D3): the overlay draws it as a second band, and it does not treat that ring as a zone fill.

## How the overlay looks

Existing patterns only. No new sprite, clip, or image asset.

1. **Band fills.** Same ground diamond as #315, drawn at `layer 0`, `z = 2` (above the zone overlays at `z = 1`). The fill band comes from the published sample, not from geometric distance alone. Published Dark, or a tile with no published light chunk, gets no fill. Published Dim gets at most the Dim fill, even when the geometric band is Bright. Published Bright inside the geometric bright band gets the Bright fill. The geometric dim band stays a Dim fill even if the published level is Bright. Nothing fills beyond the geometric dim reach. Bright tiles use a warm wash in the Grease / lantern family. Dim tiles use the Fog Cloud cool wash, at a lower alpha. Both stay see-through.
2. **Band rims.** The existing `ring()` diamond on the bright-edge tiles and the dim-outer tiles, same helper as zone rims, Faerie Fire, and the footprint ring. Rims stay geometric: they mark Daylight's reach even when the published level leaves that tile unfilled.
3. **Radius rings.** Two scaled copies of that diamond, centred on the source tile: one at the bright Chebyshev side (`2 * bright_tiles + 1`), one at the dim outer side. Same placement math as the multi-tile footprint ring.
4. **Tint path.** Sprite multiply, the same path as `light_tint` (#270). Magical-dark samples keep the existing purple-black clamp; the overlay does not paint a bright fill over them.

The token-local glow stays as it is. It is capped and does not replace the radius overlay.

## Edge cases

- **Darkness / magical darkness.** A Darkness spell of slot 3 or lower that overlaps the bright sphere is dispelled by sim, so the next frame has no Darkness zone and the bright fill returns. A 4th-level Darkness stays. Those tiles keep `kMagicalDark` and the Darkness zone look. The radius rings still draw, so Daylight's reach stays visible around the dark patch. Plain Dark from ambient or walls gets the geometric rim and no fill.
- **Published level.** Fills follow the published Bright / Dim level. Rims and radius rings stay geometric. Published samples combine every source plus ambient, so when another source lights a tile the fill reflects the combined level, not Daylight-only occlusion. A wall that leaves the published sample Dark still suppresses the fill; the rim and rings still mark reach.
- **Moving creature or object.** The overlay follows the published source tile each frame. A creature carrier uses the live footprint centre (Large 2x2, Huge 3x3, Gargantuan 4x4). Object carry is deferred on #547 (D4); if a later driver publishes a moved tile or item carrier, the overlay follows that tile with no extra sim read.
- **Ending the effect.** When the Daylight zone ends, the driver drops the source. The next view has no matching `LightSourceView`, and the overlay draws nothing. A fight that never casts Daylight keeps the previous draw list.
- **Multi-tile footprints.** The source sits on `carrier_centre` for a creature. Radius rings stay centred on that published tile, not on the min-x / min-y anchor. Footprint rings on the creature are unchanged.

## Tests

Hand-built `ViewModel` overlay tests (null device), plus a Combat fixture that copies the same `LightFrame` sources `Session::view` copies. New frame goldens cover the bright radius, the dim band, and a magical-dark overlap. Existing overlay, light, and sim hashes stay pinned.
