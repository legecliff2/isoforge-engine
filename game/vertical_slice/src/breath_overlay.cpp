#include "breath_overlay.hpp"

#include <algorithm>
#include <vector>

namespace slice {

namespace {

int abs_i(int v) noexcept { return v < 0 ? -v : v; }

const TileView* floor_tile(const ViewModel& vm, eng::Vec2i t) noexcept {
    const TileView* found = nullptr;
    for (const TileView& tv : vm.tiles) {
        if (tv.tile != t || tv.kind == TileKind::Wall || tv.layer >= 2) continue;
        if (!found || tv.layer < found->layer) found = &tv;
    }
    return found;
}

float fade_mul(const eng::iso2d::BreathLook& look, uint32_t age_ms) noexcept {
    const uint32_t burst = look.burst_ms;
    const uint32_t fade = eng::iso2d::breath_fade_ms(look);
    if (age_ms <= burst) return 1.f;
    if (fade == 0) return 0.f;
    const uint32_t into = age_ms - burst;
    if (into >= fade) return 0.f;
    return 1.f - float(into) / float(fade);
}

float flicker_mul(const eng::iso2d::BreathLook& look, uint32_t age_ms) noexcept {
    if (eng::iso2d::breath_effective_motion(look) != eng::iso2d::BreathMotion::Flicker) return 1.f;
    return ((age_ms / 40u) & 1u) ? 0.55f : 1.f;
}

bool draws_rim(const eng::iso2d::BreathLook& look, int tile_x, int tile_y) noexcept {
    switch (look.edge) {
    case eng::iso2d::ZoneEdge::None: return false;
    case eng::iso2d::ZoneEdge::Dashed: return ((tile_x + tile_y) & 1) == 0;
    case eng::iso2d::ZoneEdge::Jagged: return !breath_jagged_gap(tile_x, tile_y);
    case eng::iso2d::ZoneEdge::Soft:
    case eng::iso2d::ZoneEdge::Solid:
    case eng::iso2d::ZoneEdge::Bright: return true;
    }
    return false;
}

eng::Color rim_tint(const eng::iso2d::BreathLook& look, eng::Color rgb, float alpha) noexcept {
    rgb.a = alpha;
    const bool bright = look.medium == eng::iso2d::BreathMedium::Energy || look.edge == eng::iso2d::ZoneEdge::Bright;
    switch (look.edge) {
    case eng::iso2d::ZoneEdge::None: rgb.a = 0.f; break;
    case eng::iso2d::ZoneEdge::Soft:
        rgb.r = std::min(1.f, rgb.r + 0.12f);
        rgb.g = std::min(1.f, rgb.g + 0.12f);
        rgb.b = std::min(1.f, rgb.b + 0.12f);
        rgb.a *= 0.82f;
        break;
    case eng::iso2d::ZoneEdge::Solid:
        rgb.r *= 0.75f;
        rgb.g *= 0.75f;
        rgb.b *= 0.75f;
        rgb.a = std::min(1.f, alpha + 0.2f);
        break;
    case eng::iso2d::ZoneEdge::Dashed:
    case eng::iso2d::ZoneEdge::Jagged:
        rgb.r *= 0.7f;
        rgb.g *= 0.7f;
        rgb.b *= 0.7f;
        rgb.a = std::min(1.f, alpha + 0.15f);
        break;
    case eng::iso2d::ZoneEdge::Bright:
        rgb.a = std::min(1.f, alpha + 0.28f);
        break;
    }
    if (bright && look.edge != eng::iso2d::ZoneEdge::Bright)
        rgb.a = std::min(1.f, rgb.a + 0.18f);
    return rgb;
}

} // namespace

int breath_mouth_distance(eng::Vec2i tile, eng::Vec2i origin, int footprint) noexcept {
    const int n = footprint > 0 ? footprint : 1;
    const int x0 = origin.x, x1 = origin.x + n - 1;
    const int y0 = origin.y, y1 = origin.y + n - 1;
    const int dx = tile.x < x0 ? x0 - tile.x : tile.x > x1 ? tile.x - x1 : 0;
    const int dy = tile.y < y0 ? y0 - tile.y : tile.y > y1 ? tile.y - y1 : 0;
    return std::max(dx, dy);
}

int breath_colour_band(int dist, int near, int far) noexcept {
    if (far <= near) return 0;
    const int along = dist - near;
    const int span = far - near;
    if (along * 3 < span) return 0;
    if (along * 3 < span * 2) return 1;
    return 2;
}

eng::Color breath_band_rgb(const eng::iso2d::BreathLook& look, int band) noexcept {
    if (band <= 0) return look.core;
    if (band == 1) return look.mid;
    return look.edge_color;
}

float breath_tile_alpha(const eng::iso2d::BreathLook& look, int dist, int near, int far, uint32_t age_ms) noexcept {
    float u = 0.f;
    if (far > near) u = float(dist - near) / float(far - near);
    if (u < 0.f) u = 0.f;
    if (u > 1.f) u = 1.f;
    float a = look.alpha_max + (look.alpha_min - look.alpha_max) * u;
    a *= fade_mul(look, age_ms) * flicker_mul(look, age_ms);
    if (eng::iso2d::breath_effective_motion(look) == eng::iso2d::BreathMotion::RadialPush && far > near) {
        const int span = far - near;
        const uint32_t curve = eng::iso2d::breath_curve_milli(look, age_ms);
        const int reached = near + int((uint64_t(curve) * uint64_t(span)) / 1000u);
        if (dist + 1 < reached) a *= 0.30f;
    }
    if (a < 0.f) return 0.f;
    if (a > 1.f) return 1.f;
    return a;
}

bool breath_pattern_mark(eng::iso2d::ZonePattern pattern, int tile_x, int tile_y, uint32_t age_ms) noexcept {
    const int step = int((age_ms / 80u) & 255u);
    const int x = abs_i(tile_x), y = abs_i(tile_y);
    switch (pattern) {
    case eng::iso2d::ZonePattern::Stripes: return ((tile_x + tile_y + step) & 1) != 0;
    case eng::iso2d::ZonePattern::Specks: return ((x * 3 + y * 5 + step) % 3) == 0;
    case eng::iso2d::ZonePattern::Mottled: return ((x * 7 + y * 11 + step) % 4) != 0;
    case eng::iso2d::ZonePattern::Wash:
    case eng::iso2d::ZonePattern::Lattice:
    case eng::iso2d::ZonePattern::Pulse: return false;
    }
    return false;
}

bool breath_jagged_gap(int tile_x, int tile_y) noexcept {
    return ((abs_i(tile_x) * 3 + abs_i(tile_y)) % 3) == 0;
}

int64_t breath_lateral(eng::Vec2i tile, eng::Vec2i origin, int footprint, eng::Vec2i aim) noexcept {
    const int n = footprint > 0 ? footprint : 1;
    const int64_t cx = int64_t(origin.x) * 2 + (n - 1);
    const int64_t cy = int64_t(origin.y) * 2 + (n - 1);
    const int64_t ax = int64_t(aim.x) * 2 - cx;
    const int64_t ay = int64_t(aim.y) * 2 - cy;
    const int64_t tx = int64_t(tile.x) * 2 - cx;
    const int64_t ty = int64_t(tile.y) * 2 - cy;
    const int64_t cross = tx * ay - ty * ax;
    return cross < 0 ? -cross : cross;
}

void paint_breath_burst(const BreathOverlayGfx& g, const ViewModel& vm, const BreathBurstView& burst,
                        const eng::iso2d::BreathLook& look) {
    const uint32_t age = vm.frame_ms - burst.start_ms;
    if (age >= eng::iso2d::breath_span_ms(look)) return;
    if (fade_mul(look, age) <= 0.f) return;
    if (burst.tiles.empty()) return;

    const AreaMapSpan map = area_map_span(vm);
    std::vector<eng::Vec2i> tiles;
    tiles.reserve(burst.tiles.size());
    int near = 0, far = 0;
    bool any = false;
    for (eng::Vec2i t : burst.tiles) {
        // Rendering only. A tile with no floor, or a wall, is not drawn. The sim's affected
        // set stays authoritative; this filter does not change it.
        if (!map.contains(t) || !floor_tile(vm, t)) continue;
        if (std::find(tiles.begin(), tiles.end(), t) != tiles.end()) continue;
        tiles.push_back(t);
        const int d = breath_mouth_distance(t, burst.origin, burst.footprint);
        if (!any) { near = far = d; any = true; }
        else {
            if (d < near) near = d;
            if (d > far) far = d;
        }
    }
    if (!any) return;

    const int span = far - near;
    const uint32_t curve = eng::iso2d::breath_curve_milli(look, age);
    const int reached = near + int((uint64_t(curve) * uint64_t(span)) / 1000u);

    int64_t spine = 0;
    bool spine_set = false;
    if (burst.shape == BreathShape::Line) {
        for (eng::Vec2i t : tiles) {
            if (breath_mouth_distance(t, burst.origin, burst.footprint) > reached) continue;
            const int64_t lat = breath_lateral(t, burst.origin, burst.footprint, burst.aim);
            if (!spine_set || lat < spine) { spine = lat; spine_set = true; }
        }
    }

    const float tw = float(g.tile_w), th = float(g.tile_h);
    auto diamond = [&](eng::render::TextureId tex, eng::Color tint, int32_t z, float w, float h, eng::Vec2f iso,
                       uint32_t key, float lift) {
        if (tint.a <= 0.f) return;
        eng::iso2d::Sprite s{tex, w, h, w * 0.5f, lift};
        s.tint = tint;
        g.world.draw(s, iso, iso, eng::iso2d::kBreathLayer, key, z);
    };

    for (eng::Vec2i t : tiles) {
        const int dist = breath_mouth_distance(t, burst.origin, burst.footprint);
        if (dist > reached) continue;
        const TileView* floor = floor_tile(vm, t);
        const float lift = floor ? float(floor->elevation) * float(g.elev_px) : 0.f;
        const eng::Vec2f iso{float(t.x), float(t.y)};
        const uint32_t key = map.key(t);
        const int band = breath_colour_band(dist, near, far);
        eng::Color rgb = breath_band_rgb(look, band);
        const float alpha = breath_tile_alpha(look, dist, near, far, age);
        rgb.a = alpha;
        diamond(g.floor, rgb, eng::iso2d::kBreathFillZ, tw, th, iso, key, lift);

        auto mark = [&](eng::iso2d::ZonePattern pattern) {
            if (!breath_pattern_mark(pattern, t.x, t.y, age)) return;
            float w = tw * 0.22f, h = th * 0.22f;
            if (pattern == eng::iso2d::ZonePattern::Stripes) { w = tw * 0.92f; h = th * 0.30f; }
            else if (pattern == eng::iso2d::ZonePattern::Mottled) { w = tw * 0.58f; h = th * 0.58f; }
            eng::Color c = rgb;
            c.a = std::min(1.f, alpha + 0.12f);
            diamond(g.white, c, eng::iso2d::kBreathEdgeZ, w, h, iso, key, lift);
        };
        mark(look.pattern);
        if (look.secondary && *look.secondary != look.pattern) mark(*look.secondary);

        if (dist == reached && draws_rim(look, t.x, t.y))
            diamond(g.ring, rim_tint(look, breath_band_rgb(look, band), alpha), eng::iso2d::kBreathEdgeZ, tw, th, iso, key, lift);

        if (burst.shape == BreathShape::Line && spine_set &&
            breath_lateral(t, burst.origin, burst.footprint, burst.aim) == spine) {
            eng::Color c = breath_band_rgb(look, 0);
            c.a = std::min(1.f, alpha + 0.22f);
            diamond(g.white, c, eng::iso2d::kBreathEdgeZ, tw * 0.40f, th * 0.40f, iso, key, lift);
        }
    }
}

void paint_breath_overlay(const BreathOverlayGfx& g, const ViewModel& vm) {
    for (const BreathBurstView& burst : vm.breaths) {
        const eng::iso2d::BreathLook& look = eng::iso2d::resolve_breath_look(burst.look_key, burst.damage);
        paint_breath_burst(g, vm, burst, look);
    }
}

} // namespace slice
