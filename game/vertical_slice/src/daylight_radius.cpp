#include "daylight_radius.hpp"

#include "footprint_visuals.hpp"
#include "iso2d/light_map.hpp"

namespace slice {

namespace {

const TileView* floor_tile(const ViewModel& vm, eng::Vec2i t) noexcept {
    const TileView* found = nullptr;
    for (const TileView& tv : vm.tiles) {
        if (tv.tile != t || tv.kind == TileKind::Wall || tv.layer >= 2) continue;
        if (!found || tv.layer < found->layer) found = &tv;
    }
    return found;
}

bool tile_visible(const LightView& L, eng::Vec2i t) noexcept {
    if (!L.present || !L.fog) return true;
    const LightChunkView* c = L.chunk_of_tile(t);
    if (!c) return false;
    const int32_t cx = t.x >= 0 ? t.x / 32 : -((-t.x + 31) / 32);
    const int32_t cy = t.y >= 0 ? t.y / 32 : -((-t.y + 31) / 32);
    const int lx = t.x - cx * 32, ly = t.y - cy * 32;
    if (lx < 0 || ly < 0 || lx >= 32 || ly >= 32) return false;
    return c->seen(lx, ly);
}

bool packed_at(const LightView& L, eng::Vec2i t, uint8_t& packed) noexcept {
    packed = 0;
    if (!L.present) return false;
    const LightChunkView* c = L.chunk_of_tile(t);
    if (!c) return false;
    const int32_t cx = t.x >= 0 ? t.x / 32 : -((-t.x + 31) / 32);
    const int32_t cy = t.y >= 0 ? t.y / 32 : -((-t.y + 31) / 32);
    const int lx = t.x - cx * 32, ly = t.y - cy * 32;
    if (lx < 0 || ly < 0 || lx >= 32 || ly >= 32) return false;
    packed = c->samples[std::size_t(ly * 32 + lx)];
    return true;
}

// Fill follows the published combined level, capped by Daylight's geometric reach.
// No sample or published Dark: no fill. Published Dim: at most the Dim fill.
// Published Bright inside the geometric bright band: Bright fill. Geometric dim stays Dim.
DaylightBand daylight_fill_band(DaylightBand geometric, bool have_sample, uint8_t packed) noexcept {
    if (geometric == DaylightBand::None || !have_sample) return DaylightBand::None;
    const eng::iso2d::LightLevel lvl = eng::iso2d::light_level(packed);
    if (lvl == eng::iso2d::LightLevel::Dark) return DaylightBand::None;
    if (lvl == eng::iso2d::LightLevel::Dim) return DaylightBand::Dim;
    return geometric;
}

void diamond(eng::iso2d::SpriteBatch& world, eng::render::TextureId tex, eng::Color tint, int32_t z, float w, float h,
             float ax, float ay, eng::Vec2f iso, uint32_t key) {
    if (tint.a <= 0.f) return;
    eng::iso2d::Sprite s{tex, w, h, ax, ay};
    s.tint = tint;
    world.draw(s, iso, iso, 0, key, z);
}

} // namespace

eng::Color daylight_fill_tint(DaylightBand band) noexcept {
    if (band == DaylightBand::Bright) return {0.86f, 0.78f, 0.42f, 0.28f};   // Grease / lantern warm wash
    if (band == DaylightBand::Dim) return {0.55f, 0.64f, 0.82f, 0.18f};      // Fog Cloud cool wash
    return {0.f, 0.f, 0.f, 0.f};
}

eng::Color daylight_rim_tint(DaylightBand band) noexcept {
    if (band == DaylightBand::Bright) return {0.95f, 0.88f, 0.45f, 0.85f};
    if (band == DaylightBand::Dim) return {0.70f, 0.78f, 0.95f, 0.55f};
    return {0.f, 0.f, 0.f, 0.f};
}

eng::Color daylight_ring_tint(DaylightBand band) noexcept {
    if (band == DaylightBand::Bright) return {1.00f, 0.92f, 0.50f, 0.90f};
    if (band == DaylightBand::Dim) return {0.72f, 0.80f, 0.98f, 0.62f};
    return {0.f, 0.f, 0.f, 0.f};
}

eng::Vec2i daylight_centre(const ViewModel& vm, const LightSourceView& s) noexcept {
    if (s.carrier == 1) {
        for (const ActorView& a : vm.actors) {
            if (a.id != s.carrier_id) continue;
            const FootprintGeom fp = footprint_geom(a.tile, a.footprint, 64.f, 32.f);
            return fp.centre_tile;
        }
    }
    return s.tile;
}

bool daylight_any(const LightView& light) noexcept {
    if (!light.present) return false;
    for (const LightSourceView& s : light.sources)
        if (daylight_source(s)) return true;
    return false;
}

void paint_daylight_radius(const DaylightRadiusGfx& g, const ViewModel& vm) {
    if (!daylight_any(vm.light)) return;
    const float tw = float(g.tile_w), th = float(g.tile_h);

    for (const LightSourceView& src0 : vm.light.sources) {
        if (!daylight_source(src0)) continue;
        LightSourceView src = src0;
        src.tile = daylight_centre(vm, src0);

        for (const TileView& tv : vm.tiles) {
            if (tv.kind == TileKind::Wall || tv.layer >= 2) continue;
            if (!floor_tile(vm, tv.tile)) continue;
            if (!tile_visible(vm.light, tv.tile)) continue;
            const DaylightBand band = daylight_band(src, tv.tile);
            if (band == DaylightBand::None) continue;

            uint8_t packed = 0;
            const bool have_sample = packed_at(vm.light, tv.tile, packed);
            const bool magical_dark = have_sample && (packed & eng::iso2d::light_bits::kMagicalDark) != 0;
            const DaylightBand fill = daylight_fill_band(band, have_sample, packed);
            const float lift = float(tv.elevation) * float(g.elev_px);
            const eng::Vec2f iso{float(tv.tile.x), float(tv.tile.y)};
            const uint32_t key = uint32_t(tv.tile.y * 32 + tv.tile.x);

            // Magical darkness keeps the Darkness look. Geometric rims still mark Daylight's reach.
            if (!magical_dark && fill != DaylightBand::None)
                diamond(g.world, g.floor, daylight_fill_tint(fill), kDaylightFillZ, tw, th, tw * 0.5f, lift, iso, key);
            if (daylight_band_edge(src, tv.tile, band))
                diamond(g.world, g.ring, daylight_rim_tint(band), kDaylightRimZ, tw, th, tw * 0.5f, lift, iso, key);
        }

        auto radius_ring = [&](DaylightBand band, int radius_tiles) {
            if (radius_tiles < 0) return;
            if (!tile_visible(vm.light, src.tile) && vm.light.fog) return;
            const int side = radius_tiles * 2 + 1;
            const eng::Vec2i anchor{src.tile.x - radius_tiles, src.tile.y - radius_tiles};
            const FootprintGeom fp = footprint_geom(anchor, side, tw, th);
            const TileView* floor = floor_tile(vm, src.tile);
            const float lift = floor ? float(floor->elevation) * float(g.elev_px) : 0.f;
            eng::iso2d::Sprite r{g.ring, fp.ring_w, fp.ring_h, fp.ring_anchor_x, fp.ring_anchor_y + lift};
            r.tint = daylight_ring_tint(band);
            g.world.draw(r, fp.sort_iso, fp.sort_iso, 0, src.sort_key(), kDaylightRingZ);
        };
        radius_ring(DaylightBand::Bright, daylight_bright_tiles(src));
        radius_ring(DaylightBand::Dim, daylight_dim_outer_tiles(src));
    }
}

} // namespace slice
