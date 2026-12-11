#include "iso2d/breath_look.hpp"

namespace eng::iso2d {

namespace {

// Neutral placeholder. Grey, not an element colour: PR B adds the palette rows.
// Specks and a jagged rim are the colour-blind cue on top of the stepped fill.
// Replace nothing else in this file to add a row; leave this default as the last resort.
BreathLook make_default() {
    BreathLook d;
    d.slot = BreathSlot::Default;
    d.key = "default";
    d.medium = BreathMedium::Energy;
    d.core = {0.93f, 0.93f, 0.95f, 1.f};
    d.mid = {0.75f, 0.76f, 0.80f, 1.f};
    d.edge_color = {0.58f, 0.60f, 0.66f, 1.f};
    d.alpha_min = 0.18f;
    d.alpha_max = 0.70f;
    d.pattern = ZonePattern::Wash;
    d.secondary = ZonePattern::Specks;
    d.edge = ZoneEdge::Jagged;
    d.motion = BreathMotion::SweepOut;
    d.burst_ms = 280;
    d.fade_ms = 220;
    return d;
}

} // namespace

// PR B: return the authored rows here. Each row is one slot:
//   ContentId     key = full content id ("srd51.monster.adult_red_dragon#fire_breath")
//   ActionSuffix  key = action id ("sleep_breath", "repulsion_breath", "fire_breath", ...)
//   Damage        damage = BreathDamage, key = a readable name ("fire")
// Empty until then. resolve_breath_look falls through to breath_default_look().
std::span<const BreathLook> breath_look_rows() noexcept { return {}; }

const BreathLook& breath_default_look() noexcept {
    static const BreathLook kDefault = make_default();
    return kDefault;
}

} // namespace eng::iso2d
