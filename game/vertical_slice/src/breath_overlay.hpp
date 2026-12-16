#pragma once
// Area-breath burst drawing. Presentation only: ViewModel::breaths in, sprites out.
// No sim, no SDL. The sprite batch stays alpha blend (iso2d's sprite pipeline is Blend::Alpha).
// There is no additive pass.
//
// Colour is hard-stepped, not a gradient. Normalised distance from the mouth (0) to the
// far rim (1) is split into thirds: core, then mid, then edge. Alpha interpolates from
// BreathLook::alpha_max at the mouth to alpha_min at the rim.
//
// A secondary ZonePattern (Mottled blobs, Specks, Stripes), and a Jagged rim, are drawn
// on top of that fill so the shape is readable without the hue. Look data comes from
// resolve_breath_look. Tiles come from the burst; an empty list draws nothing.
//
// Depth: layer 0, fill z = 5, marks and rim z = 6.
// A lifted creature's breath burst, like the AoE preview, is drawn on the floor tiles the sim resolves: the area is a 2D tile set, and zones cover every altitude.
#include <cstdint>

#include "aoe_overlay.hpp"
#include "iso2d/breath_look.hpp"
#include "iso2d/sprite_batch.hpp"
#include "render/device.hpp"
#include "view_model.hpp"

namespace slice {

struct BreathOverlayGfx {
    eng::iso2d::SpriteBatch& world;
    eng::render::TextureId floor;
    eng::render::TextureId ring;
    eng::render::TextureId white;
    int tile_w = 64;
    int tile_h = 32;
    int elev_px = 8;
};

// Chebyshev steps outside the caster footprint. 0 on the mouth.
int breath_mouth_distance(eng::Vec2i tile, eng::Vec2i origin, int footprint) noexcept;

// 0 core, 1 mid, 2 edge. Thirds of (dist - near) / (far - near). A single rank is all core.
int breath_colour_band(int dist, int near, int far) noexcept;

eng::Color breath_band_rgb(const eng::iso2d::BreathLook& look, int band) noexcept;

// Distance alpha, then fade, then flicker. Not a colour blend.
float breath_tile_alpha(const eng::iso2d::BreathLook& look, int dist, int near, int far, uint32_t age_ms) noexcept;

// True when this pattern paints a mark on the tile. Mottled is the blob (not the hole),
// Specks are sparse, Stripes are every other band. Other patterns paint no mark.
bool breath_pattern_mark(eng::iso2d::ZonePattern pattern, int tile_x, int tile_y, uint32_t age_ms) noexcept;

// Jagged rim cadence, the same skip zone_look uses: (abs x * 3 + abs y) % 3 == 0.
bool breath_jagged_gap(int tile_x, int tile_y) noexcept;

// Absolute cross-product against the aim axis. The bright spine is the minimum.
int64_t breath_lateral(eng::Vec2i tile, eng::Vec2i origin, int footprint, eng::Vec2i aim) noexcept;

void paint_breath_burst(const BreathOverlayGfx& g, const ViewModel& vm, const BreathBurstView& burst,
                        const eng::iso2d::BreathLook& look);

// Resolves each burst through the breath_look API, then paints it.
void paint_breath_overlay(const BreathOverlayGfx& g, const ViewModel& vm);

} // namespace slice
