#pragma once
// One-shot presentation for an area breath (cone or line). The sim still owns the spell,
// the tiles, and the dice. This table only decides how that burst reads. No gameplay
// state is read back from these colours, and nothing here is a sim, golden, or replay input.
//
// Resolution order (first hit wins):
//   1. exact content id ("srd51.monster.adult_red_dragon#fire_breath")
//   2. action id after '#' ("sleep_breath", "fire_breath", ...)
//   3. damage type
//   4. the neutral default
// Metallic breaths are still kind "special" and have no area, so they emit nothing. The
// suffix step is already here so a later rules change does not need a renderer edit.
// PR B fills breath_look_rows() with the palette. This header and the resolver stay put.
//
// Draw bursts at layer 0, z = 5 (fill) and z = 6 (rim, spine, pattern marks): above zones
// (z = 1), the area-spell preview (z = 2..4) and the unseen marker (z = 4); below glows
// (z = 8) and footprints (z = 9). The sprite batch is alpha blend only.
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "iso2d/zone_look.hpp"

namespace eng::iso2d {

inline constexpr int32_t kBreathLayer = 0;
inline constexpr int32_t kBreathFillZ = 5;
inline constexpr int32_t kBreathEdgeZ = 6;

// Presentation copy of rules5e::DamageType. The numeric order matches that enum
// (Acid .. Thunder). iso2d does not include rules. The game layer static_asserts them.
enum class BreathDamage : uint8_t {
    Acid, Bludgeoning, Cold, Fire, Force, Lightning,
    Necrotic, Piercing, Poison, Psychic, Radiant, Slashing, Thunder
};

enum class BreathMedium : uint8_t { Energy, Gas, Force };

// SweepOut: a front that runs out from the mouth. Flicker: lightning. Billow: a slow gas.
// RadialPush: a force ring. Gas with SweepOut still billows; Force with SweepOut still pushes.
enum class BreathMotion : uint8_t { SweepOut, Flicker, Billow, RadialPush };

// Which row a BreathLook is. PR B sets this per entry. The resolver does not care about order
// inside one slot; the first matching row in the span wins.
enum class BreathSlot : uint8_t { ContentId, ActionSuffix, Damage, Default };

struct BreathLook {
    BreathSlot slot = BreathSlot::Default;
    std::string_view key;                         // content id, action suffix, damage name, or "default"
    std::optional<BreathDamage> damage;           // Damage rows. Ignored for the other slots.
    BreathMedium medium = BreathMedium::Energy;
    Color core{1.f, 1.f, 1.f, 1.f};
    Color mid{0.82f, 0.82f, 0.84f, 1.f};
    Color edge_color{0.62f, 0.62f, 0.66f, 1.f};
    float alpha_min = 0.16f;                      // rim (normalised distance 1)
    float alpha_max = 0.72f;                      // mouth (normalised distance 0)
    ZonePattern pattern = ZonePattern::Wash;      // fill cue. Wash is a flat step of core/mid/edge.
    std::optional<ZonePattern> secondary;         // colour-blind mark drawn on top of the stepped colour
    ZoneEdge edge = ZoneEdge::Soft;
    BreathMotion motion = BreathMotion::SweepOut;
    uint16_t burst_ms = 280;                      // front runs mouth -> rim across this long
    uint16_t fade_ms = 220;                       // then alpha falls. Gas / Billow hold it longer.
};

// Action id of "archetype#fire_breath", or the whole string when there is no '#'.
constexpr std::string_view breath_action_suffix(std::string_view content_id) noexcept {
    const auto hash = content_id.rfind('#');
    if (hash == std::string_view::npos) return content_id;
    if (hash + 1 >= content_id.size()) return {};
    return content_id.substr(hash + 1);
}

constexpr bool breath_id_ends_with_breath(std::string_view content_id) noexcept {
    const std::string_view action = breath_action_suffix(content_id);
    constexpr std::string_view kTail = "_breath";
    return action.size() >= kTail.size() && action.substr(action.size() - kTail.size()) == kTail;
}

// Rows PR B owns. Empty in this PR. A reference returned from a row is valid while the span is.
std::span<const BreathLook> breath_look_rows() noexcept;

// Neutral placeholder. Unknown ids, and every breath until PR B adds a row, land here.
const BreathLook& breath_default_look() noexcept;

// `rows` is searched, then breath_default_look() when that span has no Default row.
// The returned row is either inside `rows` or the static default.
const BreathLook& resolve_breath_look(std::string_view content_id, std::optional<BreathDamage> damage,
                                      std::span<const BreathLook> rows) noexcept;

const BreathLook& resolve_breath_look(std::string_view content_id, std::optional<BreathDamage> damage) noexcept;

// SweepOut stays a sweep for Energy. Gas billows and Force pushes unless the row names a
// more specific motion (Flicker, Billow, RadialPush).
constexpr BreathMotion breath_effective_motion(const BreathLook& look) noexcept {
    if (look.motion != BreathMotion::SweepOut) return look.motion;
    if (look.medium == BreathMedium::Gas) return BreathMotion::Billow;
    if (look.medium == BreathMedium::Force) return BreathMotion::RadialPush;
    return BreathMotion::SweepOut;
}

// Gas and Billow hold the fade. The row's fade_ms is the base; this is the time the overlay uses.
constexpr uint32_t breath_fade_ms(const BreathLook& look) noexcept {
    uint32_t fade = look.fade_ms;
    if (look.medium == BreathMedium::Gas || breath_effective_motion(look) == BreathMotion::Billow)
        fade += fade / 2;
    return fade;
}

constexpr uint32_t breath_span_ms(const BreathLook& look) noexcept {
    return uint32_t(look.burst_ms) + breath_fade_ms(look);
}

// 0 at the start, 1000 when the front has reached the rim. Billow eases in (slow). SweepOut
// eases out (the front gets out fast). Flicker and RadialPush are linear.
constexpr uint32_t breath_curve_milli(const BreathLook& look, uint32_t age_ms) noexcept {
    const uint32_t burst = look.burst_ms;
    if (burst == 0 || age_ms >= burst) return 1000;
    const uint32_t s = uint32_t((uint64_t(age_ms) * 1000u) / burst);
    switch (breath_effective_motion(look)) {
    case BreathMotion::Billow:
        return uint32_t((uint64_t(s) * s) / 1000u);
    case BreathMotion::SweepOut: {
        const uint32_t s2 = uint32_t((uint64_t(s) * s) / 1000u);
        const uint32_t out = s * 2u - s2;
        return out > 1000u ? 1000u : out;
    }
    case BreathMotion::Flicker:
    case BreathMotion::RadialPush:
        return s;
    }
    return s;
}

} // namespace eng::iso2d
