#pragma once
// Presentation-only jump hop. The sim has already landed the creature. This samples the
// logged path and a visual arc over the same 160 ms clock as altitude.hpp. No sim types,
// no SDL. Ordinary moves are not passed here: the caller snaps those.
//
// A long jump's Moved.a is the horizontal feet of that step, not a height, so the stream
// has no arc. The visual peak is kJumpHopArcFt (10 ft, 16 px): two steps of the altitude
// scale. One step (5 ft, 8 px) reaches a non-zero lift only on the single frame where the
// integer tween hits 5, so the rise and the fall would not both draw. Ten feet is the
// smallest peak whose linear tween (altitude_displayed_ft over kAltTweenMs) is on screen
// at 5 ft on the way up and again on the way down.
//
// A high jump's peak is the feet the stream already logged (Moved.a). The caller passes
// that in as arc_ft. This header does not read the stream.
#include <cstddef>
#include <cstdint>
#include <span>

#include "base/math.hpp"
#include "iso2d/altitude.hpp"

namespace eng::iso2d {

inline constexpr int kJumpHopArcFt = 10;

// Triangle over kAltTweenMs: 0 at the ends, `arc_ft` at the midpoint. Each half is
// altitude_displayed_ft, so a 10 ft peak is 5 ft at 40 ms and at 120 ms, and 10 ft at 80 ms.
inline int jump_hop_lift_ft(int arc_ft, uint32_t elapsed_ms) noexcept {
    const int peak = altitude_presented_ft(arc_ft);
    if (peak <= 0 || elapsed_ms >= kAltTweenMs) return 0;
    const uint32_t half = kAltTweenMs / 2;
    if (elapsed_ms <= half)
        return altitude_displayed_ft(0, peak, elapsed_ms * 2);
    return altitude_displayed_ft(peak, 0, (elapsed_ms - half) * 2);
}

// Anchor tile along `path` (take-off, crossed tiles, landing). Equal time per step.
// One point stays put (a high jump). Elapsed 0 is the take-off. Elapsed >= kAltTweenMs
// is the landing.
struct JumpHopSample {
    float tile_x = 0.f;
    float tile_y = 0.f;
    int lift_ft = 0;
};

inline JumpHopSample jump_hop_sample(std::span<const Vec2i> path, int arc_ft, uint32_t elapsed_ms) noexcept {
    JumpHopSample s;
    if (path.empty()) return s;
    if (path.size() == 1 || elapsed_ms == 0 || elapsed_ms >= kAltTweenMs) {
        const Vec2i at = elapsed_ms == 0 ? path.front() : path.back();
        s.tile_x = float(at.x);
        s.tile_y = float(at.y);
        s.lift_ft = elapsed_ms == 0 || elapsed_ms >= kAltTweenMs ? 0 : jump_hop_lift_ft(arc_ft, elapsed_ms);
        return s;
    }
    const uint32_t steps = uint32_t(path.size() - 1);
    const uint64_t numer = uint64_t(elapsed_ms) * uint64_t(steps);
    const uint32_t idx = uint32_t(numer / kAltTweenMs);
    const uint32_t frac = uint32_t(numer % kAltTweenMs);
    const size_t i = idx < steps ? size_t(idx) : size_t(steps - 1);
    const Vec2i a = path[i];
    const Vec2i b = path[i + 1];
    const float t = float(frac) / float(kAltTweenMs);
    s.tile_x = float(a.x) + float(b.x - a.x) * t;
    s.tile_y = float(a.y) + float(b.y - a.y) * t;
    s.lift_ft = jump_hop_lift_ft(arc_ft, elapsed_ms);
    return s;
}

} // namespace eng::iso2d
