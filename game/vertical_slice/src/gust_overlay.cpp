#include "gust_overlay.hpp"

#include <algorithm>
#include <span>
#include <vector>

#include "aoe_overlay.hpp"
#include "breath_overlay.hpp"
#include "iso2d/zone_look.hpp"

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

bool tile_seen(const ViewModel& vm, eng::Vec2i t) noexcept {
    if (!vm.light.present || !vm.light.fog) return true;
    const LightChunkView* ch = vm.light.chunk_of_tile(t);
    if (!ch) return false;
    const int32_t cx = t.x >= 0 ? t.x / 32 : -((-t.x + 31) / 32);
    const int32_t cy = t.y >= 0 ? t.y / 32 : -((-t.y + 31) / 32);
    const int lx = t.x - cx * 32;
    const int ly = t.y - cy * 32;
    if (lx < 0 || ly < 0 || lx >= 32 || ly >= 32) return false;
    return ch->seen(lx, ly);
}

// Cool pale wash, see-through. Stripe gain is the Grease / Entangle flow cue.
eng::iso2d::ZoneLook gust_look() noexcept {
    eng::iso2d::ZoneLook look;
    look.kind = eng::iso2d::ZoneKind::None;
    look.content_id = kGustContentId;
    look.tint = {0.72f, 0.86f, 0.92f, 0.30f};
    look.pattern = eng::iso2d::ZonePattern::Stripes;
    look.edge = eng::iso2d::ZoneEdge::Soft;
    look.obscure = eng::iso2d::ZoneObscure::None;
    look.animates = true;
    return look;
}

} // namespace

bool gust_line_active(const ZoneOverlayView& z) noexcept {
    return z.content_id == kGustContentId && (z.dir_x != 0 || z.dir_y != 0) && !z.tiles.empty();
}

int64_t gust_lateral(eng::Vec2i tile, eng::Vec2i owner_tile, int footprint, int dir_x, int dir_y) noexcept {
    const int n = footprint > 0 ? footprint : 1;
    const int64_t c2x = int64_t(owner_tile.x) * 2 + (n - 1);
    const int64_t c2y = int64_t(owner_tile.y) * 2 + (n - 1);
    const int64_t a2x = int64_t(dir_x) * 2;
    const int64_t a2y = int64_t(dir_y) * 2;
    const int64_t v2x = int64_t(tile.x) * 2 - c2x;
    const int64_t v2y = int64_t(tile.y) * 2 - c2y;
    const int64_t cross = v2x * a2y - v2y * a2x;
    return cross < 0 ? -cross : cross;
}

int gust_along(eng::Vec2i tile, eng::Vec2i owner_tile, int footprint) noexcept {
    return breath_mouth_distance(tile, owner_tile, footprint);
}

void paint_gust_overlay(const GustOverlayGfx& g, const ViewModel& vm) {
    const AreaMapSpan map = area_map_span(vm);
    const eng::iso2d::ZoneLook look = gust_look();
    const float tw = float(g.tile_w), th = float(g.tile_h);

    auto diamond = [&](eng::render::TextureId tex, eng::Color tint, int32_t z, float w, float h, eng::Vec2f iso,
                       uint32_t key, float lift) {
        if (tint.a <= 0.f) return;
        eng::iso2d::Sprite s{tex, w, h, w * 0.5f, lift};
        s.tint = tint;
        g.world.draw(s, iso, iso, eng::iso2d::kZoneOverlayLayer, key, z);
    };

    for (const ZoneOverlayView& zone : vm.zones) {
        if (!gust_line_active(zone)) continue;

        std::vector<eng::Vec2i> tiles;
        tiles.reserve(zone.tiles.size());
        for (eng::Vec2i t : zone.tiles) {
            if (!map.contains(t) || !floor_tile(vm, t) || !tile_seen(vm, t)) continue;
            if (std::find(tiles.begin(), tiles.end(), t) != tiles.end()) continue;
            tiles.push_back(t);
        }
        if (tiles.empty()) continue;

        int64_t spine = 0;
        bool spine_set = false;
        for (eng::Vec2i t : tiles) {
            const int64_t lat = gust_lateral(t, zone.owner_tile, zone.owner_footprint, zone.dir_x, zone.dir_y);
            if (!spine_set || lat < spine) {
                spine = lat;
                spine_set = true;
            }
        }

        const std::span<const eng::Vec2i> span{tiles.data(), tiles.size()};
        for (eng::Vec2i t : tiles) {
            const TileView* floor = floor_tile(vm, t);
            const float lift = floor ? float(floor->elevation) * float(g.elev_px) : 0.f;
            const eng::Vec2f iso{float(t.x), float(t.y)};
            const uint32_t key = map.key(t);
            diamond(g.floor, eng::iso2d::zone_fill_tint(look, t.x, t.y, vm.anim_phase), kGustFillZ, tw, th, iso, key,
                    lift);
            if (eng::iso2d::zone_tile_is_edge(span, t) && eng::iso2d::zone_draws_edge(look, t)) {
                diamond(g.ring, eng::iso2d::zone_edge_tint(look, t.x, t.y), kGustFillZ, tw, th, iso, key, lift);
            }
            if (spine_set && gust_lateral(t, zone.owner_tile, zone.owner_footprint, zone.dir_x, zone.dir_y) == spine) {
                const int along = gust_along(t, zone.owner_tile, zone.owner_footprint);
                if (((along + int(vm.anim_phase & 1u)) & 1) == 0) {
                    eng::Color c{0.93f, 0.96f, 0.98f, 0.72f};
                    diamond(g.white, c, kGustChevronZ, tw * 0.28f, th * 0.28f, iso, key, lift);
                    // Second mark, stepped along the stored ray, so the chevron points with the push.
                    const eng::Vec2i tip{t.x + int(zone.dir_x), t.y + int(zone.dir_y)};
                    if (std::find(tiles.begin(), tiles.end(), tip) != tiles.end() && floor_tile(vm, tip) &&
                        tile_seen(vm, tip)) {
                        const TileView* tip_floor = floor_tile(vm, tip);
                        const float tip_lift = tip_floor ? float(tip_floor->elevation) * float(g.elev_px) : 0.f;
                        diamond(g.white, c, kGustChevronZ, tw * 0.16f, th * 0.16f, {float(tip.x), float(tip.y)},
                                map.key(tip), tip_lift);
                    }
                }
            }
        }
    }
}

} // namespace slice
