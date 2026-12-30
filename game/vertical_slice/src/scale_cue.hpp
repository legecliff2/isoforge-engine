#pragma once
// Enlarge/Reduce scale cue. Presentation only: ActorView size_steps / body_size / size_base /
// footprint in, ring geometry and tints out. No sim types, no SDL, no new art. The diamond is
// the existing footprint ring, scaled. Colours reuse the Grease amber and Fog Cloud cool wash
// from the zone look table, and the sprite-multiply path light_tint already uses.

#include <cstdint>
#include <string>
#include <string_view>

#include "base/math.hpp"
#include "footprint_visuals.hpp"
#include "view_model.hpp"

namespace slice {

inline constexpr float kScaleCueEnlarge = 1.18f;
inline constexpr float kScaleCueReduce = 0.72f;
inline constexpr int32_t kZScaleCue = 9;   // same ground-ring slot as the current-turn ring

inline bool scale_cue_active(const ActorView& a) noexcept {
    return a.size_steps != 0 && !a.dead;
}

inline float scale_cue_factor(int8_t size_steps) noexcept {
    if (size_steps > 0) return kScaleCueEnlarge;
    if (size_steps < 0) return kScaleCueReduce;
    return 1.f;
}

struct ScaleCueRing {
    float w = 0.f, h = 0.f, ax = 0.f, ay = 0.f;
};

// Same diamond as the footprint ring, scaled about the existing anchors so a 2x2 / 3x3 / 4x4
// still covers the live side. size_steps 0 returns the unscaled footprint ring.
inline ScaleCueRing scale_cue_ring(const FootprintGeom& fp, int8_t size_steps) noexcept {
    const float k = scale_cue_factor(size_steps);
    return {fp.ring_w * k, fp.ring_h * k, fp.ring_anchor_x * k, fp.ring_anchor_y * k};
}

// Grease amber (Enlarge) and Fog Cloud cool wash (Reduce). Alpha matches the Faerie Fire outline.
inline eng::Color scale_cue_ring_tint(int8_t size_steps, bool invisible) noexcept {
    const float a = invisible ? 140.f / 255.f : 220.f / 255.f;
    if (size_steps > 0) return {0.86f, 0.68f, 0.16f, a};
    if (size_steps < 0) return {0.55f, 0.64f, 0.82f, a};
    return {1.f, 1.f, 1.f, 0.f};
}

// Light body multiply. Warm for Enlarge, cool for Reduce. Identity when the spell is off.
inline eng::Color scale_cue_body_mul(int8_t size_steps) noexcept {
    if (size_steps > 0) return {1.08f, 1.02f, 0.90f, 1.f};
    if (size_steps < 0) return {0.90f, 0.96f, 1.08f, 1.f};
    return {1.f, 1.f, 1.f, 1.f};
}

inline std::string_view scale_cue_size_short(BodySize s) noexcept {
    switch (s) {
    case BodySize::Tiny: return "TINY";
    case BodySize::Small: return "SM";
    case BodySize::Medium: return "MED";
    case BodySize::Large: return "LRG";
    case BodySize::Huge: return "HUGE";
    case BodySize::Gargantuan: return "GAR";
    }
    return "MED";
}

// "ENL MED>LRG", "ENL MED" when fit or the Gargantuan clamp left size unchanged,
// "RED TINY" when Tiny stays Tiny. Empty when size_steps is 0.
inline std::string scale_cue_badge(const ActorView& a) {
    if (a.size_steps == 0) return {};
    std::string out = a.size_steps > 0 ? "ENL " : "RED ";
    if (a.body_size != a.size_base) {
        out += scale_cue_size_short(a.size_base);
        out += ">";
    }
    out += scale_cue_size_short(a.body_size);
    return out;
}

inline eng::Color scale_cue_badge_tint(int8_t size_steps) noexcept {
    if (size_steps > 0) return eng::Color::rgba8(220, 174, 42);
    if (size_steps < 0) return eng::Color::rgba8(140, 164, 210);
    return eng::Color::rgba8(255, 255, 255);
}

} // namespace slice
