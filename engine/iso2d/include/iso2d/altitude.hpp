#pragma once
// Presentation-only altitude. Feet above the creature's own floor (Combatant::alt_ft), not
// absolute height. No sim types, no clock, no SDL. The pixel lift and the sort term share one
// clamped height so a sprite that has stopped rising on screen does not keep sorting further
// back than it is drawn.
//
// 8 px per 5 ft matches the slice tile step (kElevPx): one elevation step is 5 ft and 8 px.
// The on-screen cap is 60 ft, 96 px. A legendary Wing Attack rise is 40 ft, or 20 ft at half
// speed, so it reads in full. There is no SRD altitude ceiling; past 60 ft the lift and the
// sort term both hold. 96 px keeps a Gargantuan body (four times a 44 px pawn, about 176 px)
// inside a 720 px view when the camera frames the lifted sprite.
#include <cstdint>

namespace eng::iso2d {

inline constexpr int kAltStepFt = 5;
inline constexpr int kAltPxPer5Ft = 8;
inline constexpr int kAltLiftMaxFt = 60;
inline constexpr int kAltLiftMaxPx = kAltLiftMaxFt / kAltStepFt * kAltPxPer5Ft; // 96
// Short presentation tween. About ten frames at 60 Hz. The caller supplies elapsed
// milliseconds from the frame clock. This does not read or write the sim.
inline constexpr uint32_t kAltTweenMs = 160;

// Non-positive feet (ground, swim, burrow) present as 0: no lift, no shadow, no sort change.
// Other values step down to a multiple of 5 ft, then stop at kAltLiftMaxFt.
inline int altitude_presented_ft(int alt_ft) noexcept {
    if (alt_ft <= 0) return 0;
    const int stepped = alt_ft / kAltStepFt * kAltStepFt;
    return stepped > kAltLiftMaxFt ? kAltLiftMaxFt : stepped;
}

inline int altitude_lift_px(int alt_ft) noexcept {
    return altitude_presented_ft(alt_ft) / kAltStepFt * kAltPxPer5Ft;
}

// Tiles subtracted from sort depth inside make_sort_key. Same presented feet as the pixel lift.
inline float altitude_sort_tiles(int alt_ft) noexcept {
    return float(altitude_presented_ft(alt_ft)) / float(kAltStepFt);
}

// Linear tween from `from_ft` to `to_ft`. elapsed 0 stays at from_ft; elapsed >= kAltTweenMs
// snaps to to_ft. Integer arithmetic, so the same inputs always return the same feet.
inline int altitude_displayed_ft(int from_ft, int to_ft, uint32_t elapsed_ms) noexcept {
    if (from_ft == to_ft || elapsed_ms >= kAltTweenMs) return to_ft;
    const int delta = to_ft - from_ft;
    return from_ft + int(static_cast<int64_t>(delta) * static_cast<int64_t>(elapsed_ms) / static_cast<int64_t>(kAltTweenMs));
}

// Ground shadow on one footprint tile. `draw` is false at 0 ft. Scale and alpha both fall as
// the creature rises: just off the floor the diamond is large and dark, and at the cap it is
// small and faint. Softness is this alpha, not a blur.
struct AltitudeShadow {
    float scale = 0.f;
    float alpha = 0.f;
    bool draw = false;
};

inline AltitudeShadow altitude_shadow(int displayed_ft) noexcept {
    const int ft = altitude_presented_ft(displayed_ft);
    if (ft <= 0) return {};
    const float t = float(ft) / float(kAltLiftMaxFt);
    AltitudeShadow s;
    s.scale = 0.92f - 0.55f * t;
    s.alpha = 0.55f - 0.40f * t;
    s.draw = true;
    return s;
}

// Screen placement of that diamond. The iso point is the tile's top vertex, the same point a
// floor sprite uses. `floor_lift_px` is the tile's elevation lift (elevation * px per step).
// Scale 1 sits on the full tile; a smaller scale shrinks toward the tile centre.
struct AltitudeShadowSprite {
    float w = 0.f, h = 0.f;
    float anchor_x = 0.f, anchor_y = 0.f;
    float alpha = 0.f;
    bool draw = false;
};

inline AltitudeShadowSprite altitude_shadow_sprite(int displayed_ft, float tile_w, float tile_h,
                                                   float floor_lift_px) noexcept {
    const AltitudeShadow s = altitude_shadow(displayed_ft);
    AltitudeShadowSprite out;
    out.draw = s.draw;
    if (!s.draw) return out;
    out.w = tile_w * s.scale;
    out.h = tile_h * s.scale;
    out.anchor_x = out.w * 0.5f;
    out.anchor_y = floor_lift_px - tile_h * 0.5f + out.h * 0.5f;
    out.alpha = s.alpha;
    return out;
}

} // namespace eng::iso2d
