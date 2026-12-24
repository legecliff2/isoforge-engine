#pragma once
// Gust of Wind line overlay. Presentation only: ZoneOverlayView tiles, stored direction,
// and caster footprint in, sprites out. No sim types, no SDL, no new art.
//
// Fill and rim reuse the #315 zone diamond and the #270 sprite-multiply tint. The spine
// chevrons reuse the breath line mark. Tiles come from the sim list; an empty list, a
// missing ray, or a content id other than Gust of Wind draws nothing.
//
// Depth: fill and rim at the zone overlay slot (layer 0, z = 1). Chevrons at z = 2.
#include <cstdint>

#include "iso2d/sprite_batch.hpp"
#include "render/device.hpp"
#include "view_model.hpp"

namespace slice {

inline constexpr int32_t kGustFillZ = 1;
inline constexpr int32_t kGustChevronZ = 2;
inline constexpr const char* kGustContentId = "srd51.spell.gust_of_wind";

struct GustOverlayGfx {
    eng::iso2d::SpriteBatch& world;
    eng::render::TextureId floor;
    eng::render::TextureId ring;
    eng::render::TextureId white;
    int tile_w = 64;
    int tile_h = 32;
    int elev_px = 8;
};

// True when this zone is a live Gust strip the overlay should paint.
bool gust_line_active(const ZoneOverlayView& z) noexcept;

// Absolute cross product against the stored ray, from the caster footprint centre.
int64_t gust_lateral(eng::Vec2i tile, eng::Vec2i owner_tile, int footprint, int dir_x, int dir_y) noexcept;

// Chebyshev steps outside the caster footprint. 0 on a footprint tile.
int gust_along(eng::Vec2i tile, eng::Vec2i owner_tile, int footprint) noexcept;

void paint_gust_overlay(const GustOverlayGfx& g, const ViewModel& vm);

} // namespace slice
