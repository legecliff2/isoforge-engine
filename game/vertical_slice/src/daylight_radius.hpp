#pragma once
// Daylight light-radius overlay. Presentation only: LightView sources and packed samples in,
// band fills and ring() diamonds out. No sim types, no SDL, no new art. Radii are the published
// bright_ft / dim_ft. Distance is Chebyshev tiles (5 ft), matching the light driver.

#include <cstdint>
#include <string_view>

#include "base/math.hpp"
#include "iso2d/sprite_batch.hpp"
#include "render/device.hpp"
#include "view_model.hpp"

namespace slice {

inline constexpr std::string_view kDaylightLightPreset = "srd51.core.light.daylight";
inline constexpr uint32_t kDaylightLightIdBase = 0x30000000u;
inline constexpr uint32_t kInterimLightIdFloor = 0x40000000u;
inline constexpr int32_t kDaylightFillZ = 2;
inline constexpr int32_t kDaylightRimZ = 3;
inline constexpr int32_t kDaylightRingZ = 4;

inline constexpr int kDaylightFeetPerTile = 5;

enum class DaylightBand : uint8_t { None = 0, Bright, Dim };

inline bool daylight_source(const LightSourceView& s) noexcept {
    if (!s.lit) return false;
    if (s.bright_ft == 0 && s.dim_ft == 0) return false;
    if (s.preset == kDaylightLightPreset) return true;
    if (!s.preset.empty()) return false;
    return s.attached && s.index >= kDaylightLightIdBase && s.index < kInterimLightIdFloor;
}

inline int daylight_chebyshev(eng::Vec2i a, eng::Vec2i b) noexcept {
    const int dx = a.x > b.x ? a.x - b.x : b.x - a.x;
    const int dy = a.y > b.y ? a.y - b.y : b.y - a.y;
    return dx > dy ? dx : dy;
}

inline int daylight_tiles(uint16_t feet) noexcept { return int(feet) / kDaylightFeetPerTile; }

inline int daylight_bright_tiles(const LightSourceView& s) noexcept { return daylight_tiles(s.bright_ft); }

inline int daylight_dim_outer_tiles(const LightSourceView& s) noexcept {
    return daylight_tiles(uint16_t(s.bright_ft + s.dim_ft));
}

inline DaylightBand daylight_band(const LightSourceView& s, eng::Vec2i tile) noexcept {
    const int d = daylight_chebyshev(s.tile, tile);
    const int bright = daylight_bright_tiles(s);
    const int dim_outer = daylight_dim_outer_tiles(s);
    if (d <= bright && bright > 0) return DaylightBand::Bright;
    if (d <= dim_outer && dim_outer > bright) return DaylightBand::Dim;
    if (d == 0 && bright == 0 && dim_outer > 0) return DaylightBand::Dim;
    return DaylightBand::None;
}

inline bool daylight_band_edge(const LightSourceView& s, eng::Vec2i tile, DaylightBand band) noexcept {
    if (band == DaylightBand::None) return false;
    const int d = daylight_chebyshev(s.tile, tile);
    if (band == DaylightBand::Bright) return d == daylight_bright_tiles(s);
    return d == daylight_dim_outer_tiles(s);
}

eng::Color daylight_fill_tint(DaylightBand band) noexcept;
eng::Color daylight_rim_tint(DaylightBand band) noexcept;
eng::Color daylight_ring_tint(DaylightBand band) noexcept;

// Centre the overlay uses: published tile, or the live footprint centre for a creature carrier.
eng::Vec2i daylight_centre(const ViewModel& vm, const LightSourceView& s) noexcept;

bool daylight_any(const LightView& light) noexcept;

struct DaylightRadiusGfx {
    eng::iso2d::SpriteBatch& world;
    eng::render::TextureId floor;
    eng::render::TextureId ring;
    int tile_w = 64;
    int tile_h = 32;
    int elev_px = 8;
};

void paint_daylight_radius(const DaylightRadiusGfx& g, const ViewModel& vm);

} // namespace slice
