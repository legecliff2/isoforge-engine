#pragma once
// Multi-tile creature presentation (Large 2x2, Huge 3x3, Gargantuan 4x4, and any larger side
// the sim reports). Pure view math: no sim types, no RNG, no SDL. SliceView reads
// ActorView::tile (the anchor, min-x / min-y) and ActorView::footprint (the side). It does not
// consume SimEvent::Kind::Footprint; that event is a log, and the snapshot copies the live side.
//
// Depth. SpriteBatch::draw can project one iso point and sort by another. sort_iso is the
// front-most footprint tile (maximum x+y). Ground rings are drawn and sorted there, so a
// layer-0 decal paints after every floor of the footprint and before a tile strictly past
// that corner. A sprite authored on the anchor tile's top is shifted by centre_anchor_y —
// screen y only, because the centre and the front tile share x-y — so the art still sits on
// the footprint centre.
//
// The creature volume (body, equipment, outline) is drawn on that same anchor and sorted at
// centre_iso (actor_sort_iso). That is the reference a 1x1 already uses: its tile. A neighbour
// whose tile sum is past the centre draws over the whole volume, including one who is still
// behind the front corner. Side 1: centre_iso == sort_iso and the slide is 0, so the key and
// the pixels match the old 1x1 draw.
//
// One sprite still has one depth. Someone in front of the centre covers the whole quad, and
// someone behind it is covered by the whole quad, even where the quad sticks the other way.
// Slicing the body per tile is not done here. Altitude does not move this anchor: the body
// draw passes iso2d::altitude_sort_tiles into make_sort_key, and the pixel lift is added to
// the sprite anchor by SliceView. Ground rings stay on sort_iso with no height term.

#include <algorithm>

#include "base/math.hpp"
#include "base/present_math.hpp"

namespace slice {

inline int footprint_side(int n) noexcept { return n < 1 ? 1 : n; }

struct FootprintGeom {
    int n = 1;
    eng::Vec2f sort_iso{};        // front tile; ground rings sort at x + y
    eng::Vec2f centre_iso{};      // iso point the 1x1 pawn anchor treats as the tile top
    float centre_anchor_y = 0.f;  // added to anchor_y when the sprite is drawn at sort_iso
    eng::Vec2i centre_tile{};     // integer light sample: anchor + (n - 1) / 2
    float pawn_scale = 1.f;       // placeholder body grows with the side; 1 leaves a 1x1 pawn
    // Added to anchor_y of a scaled sprite (place_on_footprint grow=true) so the body grows up
    // from the feet. The feet stay on the footprint centre; side 1 is 0.
    float grow_lift = 0.f;
    float ring_w = 0.f, ring_h = 0.f;
    float ring_anchor_x = 0.f, ring_anchor_y = 0.f;   // diamond top on the anchor tile's top
};

// Sort sample for the creature volume. Ground decals stay on sort_iso. Side 1 returns the tile.
inline eng::Vec2f actor_sort_iso(const FootprintGeom& g) noexcept { return g.centre_iso; }

inline FootprintGeom footprint_geom(eng::Vec2i anchor, int side, float tile_w, float tile_h) noexcept {
    FootprintGeom g;
    g.n = footprint_side(side);
    const float back = float(g.n - 1);
    g.sort_iso = {float(anchor.x) + back, float(anchor.y) + back};
    g.centre_iso = {float(anchor.x) + back * 0.5f, float(anchor.y) + back * 0.5f};
    g.centre_anchor_y = back * tile_h * 0.5f;
    g.centre_tile = {anchor.x + (g.n - 1) / 2, anchor.y + (g.n - 1) / 2};
    g.pawn_scale = float(g.n);
    g.grow_lift = tile_h * 0.5f * (g.pawn_scale - 1.f);
    g.ring_w = tile_w * float(g.n);
    g.ring_h = tile_h * float(g.n);
    g.ring_anchor_x = g.ring_w * 0.5f;
    g.ring_anchor_y = back * tile_h;
    return g;
}

// A sprite authored for a 1x1 token (its iso point is the anchor tile's top vertex). grow
// scales it with the body, about the feet, so the ground contact stays on the footprint
// centre; otherwise only the centre slide is applied (a cue mark, or a stand-in canvas
// drawn 1:1). Side 1 leaves w, h and both anchors unchanged: centre_anchor_y, pawn_scale's
// effect and grow_lift are all 0.
inline void place_on_footprint(float& w, float& h, float& ax, float& ay, const FootprintGeom& g, bool grow) noexcept {
    const float s = grow ? g.pawn_scale : 1.f;
    w *= s;
    h *= s;
    ax *= s;
    ay = ay * s + g.centre_anchor_y + (grow ? g.grow_lift : 0.f);
}

// World px of the name / HP anchor: the footprint centre, one body-height above the feet,
// pulled down 4px. pawn_h is the unscaled body height. scale is pawn_scale for a placeholder
// pawn and 1 for a stand-in canvas drawn 1:1. Side 1 is centre.y - (pawn_h - 4) for either scale.
inline eng::Vec2f footprint_head_px(eng::Vec2f centre_px, float pawn_h, float scale) noexcept {
    return {centre_px.x, centre_px.y - (pawn_h - 4.f) * scale};
}

// Name / HP / camera height. When the stand-in canvas is the body, height is that canvas and
// scale is 1. When the draw falls back to the grown pawn (missing kit, or a bin with no canvas),
// height is the pawn and scale is pawn_scale, so the bar sits above the pawn that is drawn.
struct LabelBodyAnchor {
    float body_h = 0.f;
    float scale = 1.f;
};
inline LabelBodyAnchor label_body_anchor(bool standin_drawn, float canvas_h, float pawn_h,
                                         float pawn_scale) noexcept {
    if (standin_drawn && canvas_h > 0.f) return {canvas_h, 1.f};
    return {pawn_h, pawn_scale};
}

// Body sprite anchor_y before place_on_footprint.
// Pawn: height - tile_h/2 - 4. Stand-in: pivot_y - tile_h/2 (feet pivot, half a tile above the anchor).
inline float pawn_body_anchor_y(float pawn_h, float tile_h) noexcept { return pawn_h - tile_h * 0.5f - 4.f; }
inline float standin_body_anchor_y(float pivot_y, float tile_h) noexcept { return pivot_y - tile_h * 0.5f; }

// Unseen-attacker pip anchor_y before place_on_footprint. The quad stays 5x9 with ax -8.
// anchor_y is px down from the sprite's top-left, so body_pay + 2 puts the pip top 2px above
// the body top. A 44px pawn on a 32px tile has body_pay 24, so the pip stays at 26.
inline float unseen_attacker_pip_ay(float body_pay) noexcept { return body_pay + 2.f; }

// Union a creature's screen bounds into the focus box. centre_px is the footprint centre
// (tile centre of centre_iso). scale matches footprint_head_px: pawn_scale for a pawn, 1
// for a 1:1 stand-in. The ring stays footprint-wide. Side 1 is one tile wide and pawn_h
// above that centre.
inline void include_actor_bounds(float& x0, float& y0, float& x1, float& y1, eng::Vec2f centre_px,
                                 const FootprintGeom& g, float pawn_h, float scale) noexcept {
    const float hw = g.ring_w * 0.5f, hh = g.ring_h * 0.5f;
    x0 = std::min(x0, centre_px.x - hw);
    x1 = std::max(x1, centre_px.x + hw);
    y0 = std::min(y0, centre_px.y - pawn_h * scale);
    y1 = std::max(y1, centre_px.y + hh);
}

} // namespace slice
