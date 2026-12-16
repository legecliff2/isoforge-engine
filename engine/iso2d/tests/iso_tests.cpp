#include <doctest/doctest.h>

#include "iso2d/altitude.hpp"
#include "iso2d/iso.hpp"
#include "iso2d/jump_hop.hpp"
#include "iso2d/sprite_batch.hpp"

using namespace eng::iso2d;
using eng::Vec2f;

TEST_CASE("iso projection 64x32 round trip") {
    IsoProjection p;
    auto s = p.to_screen(1, 0);
    CHECK(s.x == doctest::Approx(32));
    CHECK(s.y == doctest::Approx(16));
    s = p.to_screen(0, 1);
    CHECK(s.x == doctest::Approx(-32));
    CHECK(s.y == doctest::Approx(16));
    auto i = p.to_iso(p.to_screen(3.5f, -2.f).x, p.to_screen(3.5f, -2.f).y);
    CHECK(i.x == doctest::Approx(3.5));
    CHECK(i.y == doctest::Approx(-2));
}

TEST_CASE("sort key: layer, then x+y, then z, then entity") {
    auto k = [](float x, float y, int layer, int z, uint32_t id) { return make_sort_key({x, y}, layer, z, id); };
    CHECK(k(9, 9, 0, 0, 0) < k(0, 0, 1, 0, 0));  // layer dominates
    CHECK(k(1, 2, 0, 0, 0) < k(2, 2, 0, 0, 0));  // deeper (x+y) draws later
    CHECK(k(3, 0, 0, 0, 0) < k(2, 2, 0, 0, 0));
    CHECK(k(1, 1, 0, 0, 0) < k(1, 1, 0, 1, 0));  // z
    CHECK(k(1, 1, 0, 0, 1) < k(1, 1, 0, 0, 2));  // entity tie-break
    CHECK_FALSE(k(1, 1, 0, 0, 2) < k(1, 1, 0, 0, 2));
    // height_tiles 0 is the same key. No fifth component.
    const SortKey grounded = make_sort_key({5.f, 5.f}, 1, 4, 7);
    const SortKey zero = make_sort_key({5.f, 5.f}, 1, 4, 7, 0.f);
    CHECK(grounded.depth == doctest::Approx(zero.depth));
    CHECK_FALSE(grounded < zero);
    CHECK_FALSE(zero < grounded);
    CHECK(grounded.layer == 1);
    CHECK(grounded.z == 4);
    CHECK(grounded.entity_id == 7);
}

TEST_CASE("altitude lift: 8 px per 5 ft, capped at 60 ft / 96 px") {
    CHECK(kAltPxPer5Ft == 8);
    CHECK(kAltLiftMaxFt == 60);
    CHECK(kAltLiftMaxPx == 96);
    CHECK(altitude_presented_ft(0) == 0);
    CHECK(altitude_presented_ft(-15) == 0);          // swim / burrow: no lift
    CHECK(altitude_lift_px(0) == 0);
    CHECK(altitude_lift_px(-10) == 0);
    CHECK(altitude_sort_tiles(0) == doctest::Approx(0.f));
    CHECK(altitude_presented_ft(5) == 5);
    CHECK(altitude_lift_px(5) == 8);
    CHECK(altitude_sort_tiles(5) == doctest::Approx(1.f));
    CHECK(altitude_presented_ft(7) == 5);            // step down to a multiple of 5
    CHECK(altitude_lift_px(40) == 64);               // Wing Attack rise, under the cap
    CHECK(altitude_sort_tiles(40) == doctest::Approx(8.f));
    CHECK(altitude_lift_px(20) == 32);               // half-speed rise
    CHECK(altitude_presented_ft(60) == 60);
    CHECK(altitude_lift_px(60) == 96);
    CHECK(altitude_sort_tiles(60) == doctest::Approx(12.f));
    CHECK(altitude_presented_ft(65) == 60);
    CHECK(altitude_lift_px(80) == 96);               // past the cap the sprite stops rising
    CHECK(altitude_lift_px(400) == 96);
    CHECK(altitude_sort_tiles(400) == doctest::Approx(12.f));
    CHECK(altitude_lift_px(5) < altitude_lift_px(40));
    CHECK(altitude_lift_px(40) < altitude_lift_px(60));
    CHECK(altitude_lift_px(60) == altitude_lift_px(200));
}

TEST_CASE("altitude shadow shrinks and fades, and is absent on the ground") {
    const AltitudeShadow ground = altitude_shadow(0);
    CHECK_FALSE(ground.draw);
    CHECK(altitude_shadow(-5).draw == false);
    const AltitudeShadow just = altitude_shadow(5);
    const AltitudeShadow mid = altitude_shadow(40);
    const AltitudeShadow cap = altitude_shadow(60);
    const AltitudeShadow over = altitude_shadow(200);
    CHECK(just.draw);
    CHECK(mid.draw);
    CHECK(cap.draw);
    CHECK(just.scale > mid.scale);
    CHECK(mid.scale > cap.scale);
    CHECK(just.alpha > mid.alpha);
    CHECK(mid.alpha > cap.alpha);
    CHECK(cap.scale == doctest::Approx(over.scale));
    CHECK(cap.alpha == doctest::Approx(over.alpha));
    CHECK(just.scale < 1.f);
    CHECK(cap.scale > 0.f);
    CHECK(cap.alpha > 0.f);
    const AltitudeShadowSprite sprite = altitude_shadow_sprite(40, 64.f, 32.f, 16.f);
    CHECK(sprite.draw);
    CHECK(sprite.w == doctest::Approx(64.f * mid.scale));
    CHECK(sprite.h == doctest::Approx(32.f * mid.scale));
    CHECK(sprite.anchor_x == doctest::Approx(sprite.w * 0.5f));
    // Full-tile anchor_y would be the floor lift. A smaller diamond stays centred on the tile.
    const float full_anchor_y = 16.f;
    CHECK(sprite.anchor_y == doctest::Approx(full_anchor_y - 32.f * 0.5f + sprite.h * 0.5f));
    CHECK_FALSE(altitude_shadow_sprite(0, 64.f, 32.f, 8.f).draw);
}

TEST_CASE("altitude tween is linear on the frame clock and snaps at the ends") {
    CHECK(kAltTweenMs == 160);
    CHECK(altitude_displayed_ft(0, 40, 0) == 0);
    CHECK(altitude_displayed_ft(0, 40, kAltTweenMs / 2) == 20);
    CHECK(altitude_displayed_ft(0, 40, kAltTweenMs) == 40);
    CHECK(altitude_displayed_ft(0, 40, kAltTweenMs + 90) == 40);
    CHECK(altitude_displayed_ft(40, 0, kAltTweenMs / 2) == 20);
    CHECK(altitude_displayed_ft(10, 10, 0) == 10);
    CHECK(altitude_displayed_ft(0, 15, 1) == 0);   // integer step, not a float creep
}

// Centre of an NxN footprint. Side 1 is the anchor tile. Matches slice::footprint_geom.
Vec2f footprint_centre(int ax, int ay, int n) {
    const float back = float(n - 1) * 0.5f;
    return {float(ax) + back, float(ay) + back};
}

TEST_CASE("airborne sort: further back than the ground, still behind a creature in front") {
    // 1x1 at (5, 5). 10 ft is 2 tiles. A neighbour one tile behind shares that reduced depth
    // only when the rise is taller than the gap.
    const Vec2f tile = footprint_centre(5, 5, 1);
    const SortKey flyer = make_sort_key(tile, 1, 4, 1, altitude_sort_tiles(10));
    const SortKey self = make_sort_key(tile, 1, 4, 1, 0.f);
    CHECK(flyer.depth == doctest::Approx(self.depth - 2.f));
    CHECK(flyer < self);   // the same creature, airborne, draws earlier than it did on the ground

    const SortKey front = make_sort_key({6.f, 6.f}, 1, 4, 2);   // depth 12
    const SortKey behind = make_sort_key({4.f, 4.f}, 1, 4, 3);  // depth 8
    CHECK(flyer < front);     // 10 ft is still behind the creature in front
    const SortKey low = make_sort_key(tile, 1, 4, 1, altitude_sort_tiles(5));
    CHECK(low.depth == doctest::Approx(9.f));
    CHECK(behind < low);      // 5 ft does not yet pass the creature one tile behind
    CHECK(low < front);
    const SortKey high = make_sort_key(tile, 1, 4, 1, altitude_sort_tiles(15));
    CHECK(high.depth == doctest::Approx(7.f));
    CHECK(high < behind);     // 15 ft sorts further back than the creature behind
    CHECK(high < front);
}

TEST_CASE("airborne sort: huge and gargantuan footprints") {
    // Huge 3x3 anchor (4, 5), centre (5, 6), ground depth 11.
    // Gargantuan 4x4 anchor (4, 5), centre (5.5, 6.5), ground depth 12.
    const Vec2f huge = footprint_centre(4, 5, 3);
    const Vec2f garg = footprint_centre(4, 5, 4);
    CHECK(huge.x + huge.y == doctest::Approx(11.f));
    CHECK(garg.x + garg.y == doctest::Approx(12.f));

    const SortKey huge_ground = make_sort_key(huge, 1, 4, 10);
    const SortKey garg_ground = make_sort_key(garg, 1, 4, 11);
    // 20 ft on a Huge body: depth 11 - 4 = 7. The tile west of the anchor is depth 8.
    const SortKey huge_air = make_sort_key(huge, 1, 4, 10, altitude_sort_tiles(20));
    const SortKey huge_behind = make_sort_key({3.f, 5.f}, 1, 4, 20);
    const SortKey huge_front = make_sort_key({7.f, 5.f}, 1, 4, 21);
    CHECK(huge_behind.depth == doctest::Approx(8.f));
    CHECK(huge_front.depth == doctest::Approx(12.f));
    CHECK(huge_air.depth == doctest::Approx(7.f));
    CHECK(huge_air < huge_ground);
    CHECK(huge_air < huge_behind);   // sorts further back than the ground creature behind the anchor
    CHECK(huge_air < huge_front);    // the creature in front still draws later
    // A single step (5 ft) does not pass that behind neighbour.
    const SortKey huge_low = make_sort_key(huge, 1, 4, 10, altitude_sort_tiles(5));
    CHECK(huge_behind < huge_low);
    CHECK(huge_low < huge_front);

    // 25 ft on a Gargantuan body: depth 12 - 5 = 7. Same behind neighbour, front is the tile
    // past the 4-wide side.
    const SortKey garg_air = make_sort_key(garg, 1, 4, 11, altitude_sort_tiles(25));
    const SortKey garg_behind = make_sort_key({3.f, 5.f}, 1, 4, 30);
    const SortKey garg_front = make_sort_key({8.f, 5.f}, 1, 4, 31);
    CHECK(garg_front.depth == doctest::Approx(13.f));
    CHECK(garg_air.depth == doctest::Approx(7.f));
    CHECK(garg_air < garg_ground);
    CHECK(garg_air < garg_behind);
    CHECK(garg_air < garg_front);
    CHECK(garg_behind < make_sort_key(garg, 1, 4, 11, altitude_sort_tiles(5)));
}

TEST_CASE("jump hop: the arc peaks at mid tween and the path is the logged tiles") {
    CHECK(kJumpHopArcFt == 10);
    CHECK(jump_hop_lift_ft(kJumpHopArcFt, 0) == 0);
    CHECK(jump_hop_lift_ft(kJumpHopArcFt, 40) == 5);
    CHECK(jump_hop_lift_ft(kJumpHopArcFt, kAltTweenMs / 2) == 10);
    CHECK(jump_hop_lift_ft(kJumpHopArcFt, 120) == 5);
    CHECK(jump_hop_lift_ft(kJumpHopArcFt, kAltTweenMs) == 0);
    CHECK(jump_hop_lift_ft(5, kAltTweenMs / 2) == 5);   // a logged 5 ft high jump

    const eng::Vec2i path[] = {{4, 4}, {5, 4}, {6, 4}, {7, 4}};
    const JumpHopSample start = jump_hop_sample(path, kJumpHopArcFt, 0);
    CHECK(start.tile_x == doctest::Approx(4.f));
    CHECK(start.tile_y == doctest::Approx(4.f));
    CHECK(start.lift_ft == 0);
    const JumpHopSample mid = jump_hop_sample(path, kJumpHopArcFt, kAltTweenMs / 2);
    CHECK(mid.tile_x == doctest::Approx(5.5f));
    CHECK(mid.tile_y == doctest::Approx(4.f));
    CHECK(mid.lift_ft == 10);
    const JumpHopSample landed = jump_hop_sample(path, kJumpHopArcFt, kAltTweenMs);
    CHECK(landed.tile_x == doctest::Approx(7.f));
    CHECK(landed.tile_y == doctest::Approx(4.f));
    CHECK(landed.lift_ft == 0);

    const eng::Vec2i high[] = {{4, 4}};
    const JumpHopSample up = jump_hop_sample(high, 5, kAltTweenMs / 2);
    CHECK(up.tile_x == doctest::Approx(4.f));
    CHECK(up.tile_y == doctest::Approx(4.f));
    CHECK(up.lift_ft == 5);
    CHECK(jump_hop_sample(high, 5, kAltTweenMs).lift_ft == 0);
}

TEST_CASE("camera zoom: world <-> screen round trip") {
    eng::iso2d::Camera cam{{100, 50}, 800, 600, 2.f};
    auto s = cam.world_to_screen({110, 60});
    CHECK(s.x == doctest::Approx(20));
    CHECK(s.y == doctest::Approx(20));
    auto w = cam.screen_to_world(s);
    CHECK(w.x == doctest::Approx(110));
    CHECK(w.y == doctest::Approx(60));
}
