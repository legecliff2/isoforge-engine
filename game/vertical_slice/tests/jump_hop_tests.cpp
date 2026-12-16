// Jump hop presentation. The view reads the committed stream and never writes the sim.
// A long jump arcs along the logged tiles. A high jump arcs in place. A step snaps.
#include <doctest/doctest.h>

#include <fstream>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "assets/pack_set.hpp"
#include "ecs/registry.hpp"
#include "equip_visuals.hpp"
#include "iso2d/altitude.hpp"
#include "iso2d/iso.hpp"
#include "iso2d/jump_hop.hpp"
#include "jump_recover.hpp"
#include "render_null/null_device.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/events.hpp"
#include "slice_view.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace slice;
using rules5e::ActionKind;

namespace {

const RecoveredJump* active_hop(const std::vector<RecoveredJump>& hops, uint32_t id) {
    const RecoveredJump* found = nullptr;
    for (const RecoveredJump& h : hops)
        if (h.actor == id && h.hop.active) found = &h;
    return found;
}

const iso2d::PlacedSprite* find_body(const std::vector<iso2d::PlacedSprite>& s, uint32_t id) {
    const iso2d::PlacedSprite* found = nullptr;
    for (const auto& p : s)
        if (p.key.layer == 1 && p.key.z == kZBody && p.key.entity_id == id) found = &p;
    return found;
}

const iso2d::PlacedSprite* find_ring(const std::vector<iso2d::PlacedSprite>& s, uint32_t id) {
    for (const auto& p : s)
        if (p.key.z == 9 && p.key.entity_id == id) return &p;
    return nullptr;
}

const iso2d::PlacedSprite* find_shadow(const std::vector<iso2d::PlacedSprite>& s) {
    for (const auto& p : s)
        if (p.key.layer == 0 && p.key.z == iso2d::kZoneOverlayZ && p.tint.r < 0.1f && p.tint.a > 0.05f && p.tint.a < 0.7f)
            return &p;
    return nullptr;
}

int shadow_count(const std::vector<iso2d::PlacedSprite>& s) {
    int n = 0;
    for (const auto& p : s)
        if (p.key.layer == 0 && p.key.z == iso2d::kZoneOverlayZ && p.tint.r < 0.1f && p.tint.a > 0.05f && p.tint.a < 0.7f)
            ++n;
    return n;
}

struct Shot {
    std::vector<iso2d::PlacedSprite> world;
};

Shot render_shot(SliceView& view, render::NullDevice& dev, const ViewModel& vm) {
    iso2d::Camera cam;
    cam.viewport_w = 1280;
    cam.viewport_h = 720;
    REQUIRE(dev.begin_frame());
    view.prepare(vm, cam, 1280, 720);
    auto& cl = dev.command_list();
    cl.begin_pass(render::TargetId{}, Color{0, 0, 0, 1});
    view.submit(cl);
    cl.end_pass();
    dev.end_frame();
    CHECK(dev.errors() == 0);
    return {view.world_placed()};
}

ViewModel pawn_at(Vec2i tile, int alt_ft = 0) {
    ViewModel vm;
    vm.sim_live = true;
    ActorView a;
    a.id = 7;
    a.name = "JUMPER";
    a.tile = tile;
    a.hp = 40;
    a.hp_max = 40;
    a.current = true;
    a.alt_ft = alt_ft;
    vm.actors.push_back(a);
    TileView t;
    t.tile = tile;
    t.kind = TileKind::Floor;
    vm.tiles.push_back(t);
    return vm;
}

void add_floor(ViewModel& vm, Vec2i tile) {
    for (const TileView& t : vm.tiles)
        if (t.tile == tile) return;
    TileView t;
    t.tile = tile;
    t.kind = TileKind::Floor;
    vm.tiles.push_back(t);
}

float iso_top_y(float x, float y) {
    return iso2d::IsoProjection{}.to_screen(x, y).y;
}

struct Arena {
    ecs::Registry reg;
    world::Chunk chunk{};
    sim::ContentLibrary lib;
    std::optional<sim::Combat> combat;
    uint32_t me = 0;

    explicit Arena(int fly = 0) {
        const std::filesystem::path gob = std::filesystem::path(SLICE_PACK_ROOT) / "srd51.core" / "monsters" / "goblin.json";
        std::ifstream in(gob);
        REQUIRE(in.good());
        assets::Json jumper = assets::Json::parse(in);
        jumper["id"] = "test.jump.jumper";
        jumper["abilities"]["str"] = 16;
        jumper["speed"] = assets::Json{{"walk", 40}};
        if (fly > 0) jumper["speed"]["fly"] = fly;
        jumper["hit_points"]["average"] = 40;
        assets::Json foe = jumper;
        foe["id"] = "test.jump.foe";
        foe["abilities"]["str"] = 10;
        foe["speed"] = assets::Json{{"walk", 30}};
        REQUIRE_FALSE(lib.add(jumper, "monster"));
        REQUIRE_FALSE(lib.add(foe, "monster"));

        chunk.coord = {5, 5, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) {
            cell.tile = 1;
            cell.flags = 0;
            cell.elevation = 0;
        }
        chunk.spawns.push_back({"test.jump.jumper", Vec2i{4, 4}, world::spawn_stable_id(chunk.coord, 0), R"({"team":"a"})"});
        chunk.spawns.push_back({"test.jump.foe", Vec2i{28, 28}, world::spawn_stable_id(chunk.coord, 1), R"({"team":"b"})"});
        chunk.content_hash = world::compute_content_hash(chunk);
        std::string err;
        combat = sim::Combat::create(reg, chunk, lib, 1, &err);
        REQUIRE_MESSAGE(combat, err);
        me = chunk.spawns[0].stable_id;
        for (int i = 0; i < 8 && rules5e::current_actor(combat->state()) != me && !combat->ended(); ++i) {
            sim::Command end;
            end.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
            auto stepped = combat->submit(end);
            REQUIRE_MESSAGE(stepped.ok, stepped.error);
        }
        REQUIRE(rules5e::current_actor(combat->state()) == me);
    }

    sim::SubmitResult step(Vec2i to) {
        sim::Command s;
        s.kind = sim::CommandKind::Step;
        s.to = to;
        return combat->submit(s);
    }

    sim::SubmitResult jump(Vec2i to, uint8_t kind, uint16_t feet) {
        sim::Command s;
        s.kind = sim::CommandKind::Jump;
        s.to = to;
        s.request.jump_kind = kind;
        s.request.jump_ft = feet;
        return combat->submit(s);
    }

    void runup() {
        auto out = step({4, 5});
        REQUIRE_MESSAGE(out.ok, out.error);
        auto back = step({4, 4});
        REQUIRE_MESSAGE(back.ok, back.error);
    }

    std::vector<RecoveredJump> hops() const {
        const HopOrigin origins[] = {{me, Vec2i{4, 4}}, {chunk.spawns[1].stable_id, Vec2i{28, 28}}};
        return recover_jump_hops(combat->events(), combat->log(), origins);
    }
};

} // namespace

TEST_CASE("jump hop: a long jump arcs along the logged tiles and a step snaps") {
    render::NullDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);

    ViewModel snapped = pawn_at({5, 4});
    snapped.frame_ms = 0;
    const Shot at_start = render_shot(view, dev, snapped);
    snapped.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot still = render_shot(view, dev, snapped);
    const iso2d::PlacedSprite* body_a = find_body(at_start.world, 7);
    const iso2d::PlacedSprite* body_b = find_body(still.world, 7);
    REQUIRE(body_a);
    REQUIRE(body_b);
    CHECK(body_a->top_left.y == doctest::Approx(body_b->top_left.y));
    CHECK(body_a->top_left.x == doctest::Approx(body_b->top_left.x));
    CHECK(shadow_count(at_start.world) == 0);

    snapped.actors[0].tile = {8, 4};
    snapped.frame_ms = 1;
    const Shot moved = render_shot(view, dev, snapped);
    render::NullDevice dev_fresh;
    SliceView fresh(dev_fresh, SLICE_EMPTY_EQUIP_KIT);
    const Shot there = render_shot(fresh, dev_fresh, pawn_at({8, 4}));
    const iso2d::PlacedSprite* body_m = find_body(moved.world, 7);
    const iso2d::PlacedSprite* body_t = find_body(there.world, 7);
    REQUIRE(body_m);
    REQUIRE(body_t);
    CHECK(body_m->top_left.x == doctest::Approx(body_t->top_left.x));
    CHECK(body_m->top_left.y == doctest::Approx(body_t->top_left.y));
    CHECK(find_ring(moved.world, 7)->top_left.y == doctest::Approx(find_ring(there.world, 7)->top_left.y));

    ViewModel hop = pawn_at({7, 4});
    hop.actors[0].hop.active = true;
    hop.actors[0].hop.arc_ft = iso2d::kJumpHopArcFt;
    hop.actors[0].hop.stamp = 1;
    hop.actors[0].hop.path = {{4, 4}, {5, 4}, {6, 4}, {7, 4}};
    for (Vec2i t : hop.actors[0].hop.path) add_floor(hop, t);

    render::NullDevice dev_hop;
    SliceView hopping(dev_hop, SLICE_EMPTY_EQUIP_KIT);
    hop.frame_ms = 0;
    const Shot takeoff = render_shot(hopping, dev_hop, hop);
    render::NullDevice dev_ref;
    SliceView ref(dev_ref, SLICE_EMPTY_EQUIP_KIT);
    const Shot ref_take = render_shot(ref, dev_ref, pawn_at({4, 4}));
    const iso2d::PlacedSprite* hop0 = find_body(takeoff.world, 7);
    const iso2d::PlacedSprite* ref0 = find_body(ref_take.world, 7);
    REQUIRE(hop0);
    REQUIRE(ref0);
    CHECK(hop0->top_left.x == doctest::Approx(ref0->top_left.x));
    CHECK(hop0->top_left.y == doctest::Approx(ref0->top_left.y));
    CHECK(shadow_count(takeoff.world) == 0);
    CHECK(find_ring(takeoff.world, 7)->top_left.y == doctest::Approx(find_ring(ref_take.world, 7)->top_left.y));

    hop.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot mid = render_shot(hopping, dev_hop, hop);
    const iso2d::PlacedSprite* hop_m = find_body(mid.world, 7);
    const iso2d::PlacedSprite* ring_m = find_ring(mid.world, 7);
    const iso2d::PlacedSprite* shadow = find_shadow(mid.world);
    REQUIRE(hop_m);
    REQUIRE(ring_m);
    REQUIRE(shadow);
    const float ground_dy = iso_top_y(5.5f, 4.f) - iso_top_y(4.f, 4.f);
    const float lift = float(iso2d::altitude_lift_px(iso2d::kJumpHopArcFt));
    CHECK(hop_m->top_left.y == doctest::Approx(ref0->top_left.y + ground_dy - lift));
    CHECK(ring_m->top_left.y == doctest::Approx(find_ring(ref_take.world, 7)->top_left.y + ground_dy));
    CHECK(shadow_count(mid.world) == 1);
    CHECK(shadow->top_left.y > hop_m->top_left.y);
    CHECK(hop_m->key.depth == doctest::Approx(5.5f + 4.f - iso2d::altitude_sort_tiles(iso2d::kJumpHopArcFt)));

    hop.frame_ms = iso2d::kAltTweenMs;
    const Shot down = render_shot(hopping, dev_hop, hop);
    const Shot ref_land = render_shot(ref, dev_ref, pawn_at({7, 4}));
    const iso2d::PlacedSprite* hop_d = find_body(down.world, 7);
    const iso2d::PlacedSprite* ref_d = find_body(ref_land.world, 7);
    REQUIRE(hop_d);
    REQUIRE(ref_d);
    CHECK(hop_d->top_left.x == doctest::Approx(ref_d->top_left.x));
    CHECK(hop_d->top_left.y == doctest::Approx(ref_d->top_left.y));
    CHECK(shadow_count(down.world) == 0);
    CHECK(find_ring(down.world, 7)->top_left.y == doctest::Approx(find_ring(ref_land.world, 7)->top_left.y));
}

TEST_CASE("jump hop: a high jump lifts in place") {
    ViewModel hop = pawn_at({4, 4});
    hop.actors[0].hop.active = true;
    hop.actors[0].hop.high = true;
    hop.actors[0].hop.arc_ft = 5;
    hop.actors[0].hop.stamp = 3;
    hop.actors[0].hop.path = {{4, 4}};

    render::NullDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    render::NullDevice dev_g;
    SliceView ground(dev_g, SLICE_EMPTY_EQUIP_KIT);
    const Shot stood = render_shot(ground, dev_g, pawn_at({4, 4}));
    const iso2d::PlacedSprite* body_g = find_body(stood.world, 7);
    const iso2d::PlacedSprite* ring_g = find_ring(stood.world, 7);
    REQUIRE(body_g);
    REQUIRE(ring_g);

    hop.frame_ms = 0;
    const Shot start = render_shot(view, dev, hop);
    CHECK(find_body(start.world, 7)->top_left.y == doctest::Approx(body_g->top_left.y));
    CHECK(shadow_count(start.world) == 0);
    CHECK(find_ring(start.world, 7)->top_left.y == doctest::Approx(ring_g->top_left.y));

    hop.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot mid = render_shot(view, dev, hop);
    const iso2d::PlacedSprite* body = find_body(mid.world, 7);
    REQUIRE(body);
    CHECK(body_g->top_left.y - body->top_left.y == doctest::Approx(float(iso2d::altitude_lift_px(5))));
    CHECK(body->top_left.x == doctest::Approx(body_g->top_left.x));
    CHECK(find_ring(mid.world, 7)->top_left.y == doctest::Approx(ring_g->top_left.y));
    CHECK(shadow_count(mid.world) == 1);
    CHECK(find_shadow(mid.world)->top_left.y > body->top_left.y);
    CHECK(body->key.depth == doctest::Approx(8.f - iso2d::altitude_sort_tiles(5)));

    hop.frame_ms = iso2d::kAltTweenMs;
    const Shot back = render_shot(view, dev, hop);
    CHECK(find_body(back.world, 7)->top_left.y == doctest::Approx(body_g->top_left.y));
    CHECK(shadow_count(back.world) == 0);
    CHECK(find_ring(back.world, 7)->top_left.x == doctest::Approx(ring_g->top_left.x));
}

TEST_CASE("jump hop: a flying altitude lift stays and the hop adds above it") {
    // The sim refuses a jump while alt_ft != 0. A hop can still be on screen while the
    // altitude tween is showing a flyer, including one who has just reached the ground.
    // The arc is added to that lift. It does not replace it, and the shadow stays down.
    ViewModel fly = pawn_at({4, 4}, 20);
    render::NullDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    fly.frame_ms = 0;
    const Shot aloft = render_shot(view, dev, fly);
    const iso2d::PlacedSprite* up = find_body(aloft.world, 7);
    const iso2d::PlacedSprite* shadow0 = find_shadow(aloft.world);
    REQUIRE(up);
    REQUIRE(shadow0);
    CHECK(shadow_count(aloft.world) == 1);

    fly.actors[0].tile = {7, 4};
    fly.actors[0].alt_ft = 20;
    fly.actors[0].hop.active = true;
    fly.actors[0].hop.arc_ft = iso2d::kJumpHopArcFt;
    fly.actors[0].hop.stamp = 9;
    fly.actors[0].hop.path = {{4, 4}, {5, 4}, {6, 4}, {7, 4}};
    for (Vec2i t : fly.actors[0].hop.path) add_floor(fly, t);
    fly.frame_ms = 0;
    const Shot takeoff = render_shot(view, dev, fly);
    const iso2d::PlacedSprite* hop0 = find_body(takeoff.world, 7);
    REQUIRE(hop0);
    CHECK(hop0->top_left.y == doctest::Approx(up->top_left.y));
    CHECK(shadow_count(takeoff.world) == 1);

    fly.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot mid = render_shot(view, dev, fly);
    const iso2d::PlacedSprite* body = find_body(mid.world, 7);
    const iso2d::PlacedSprite* shadow = find_shadow(mid.world);
    REQUIRE(body);
    REQUIRE(shadow);
    const float ground_dy = iso_top_y(5.5f, 4.f) - iso_top_y(4.f, 4.f);
    const float hop_lift = float(iso2d::altitude_lift_px(iso2d::kJumpHopArcFt));
    CHECK(body->top_left.y == doctest::Approx(up->top_left.y + ground_dy - hop_lift));
    CHECK(find_ring(mid.world, 7)->top_left.y ==
          doctest::Approx(find_ring(takeoff.world, 7)->top_left.y + ground_dy));
    CHECK(shadow->top_left.y > body->top_left.y);
    const iso2d::AltitudeShadowSprite sh30 =
        iso2d::altitude_shadow_sprite(30, 64.f, 32.f, 0.f);
    CHECK(shadow->top_left.y == doctest::Approx(iso_top_y(5.5f, 4.f) - sh30.anchor_y));
    CHECK(shadow0->top_left.y ==
          doctest::Approx(iso_top_y(4.f, 4.f) - iso2d::altitude_shadow_sprite(20, 64.f, 32.f, 0.f).anchor_y));
    CHECK(body->key.depth ==
          doctest::Approx(5.5f + 4.f - iso2d::altitude_sort_tiles(20) - iso2d::altitude_sort_tiles(iso2d::kJumpHopArcFt)));
}

TEST_CASE("jump hop: recovery reads the stream and does not mutate the sim") {
    Arena long_jump;
    long_jump.runup();
    const uint64_t hash_before_steps = long_jump.combat->hash();
    CHECK(long_jump.hops().empty());
    auto leaped = long_jump.jump({7, 4}, 1, 0);
    REQUIRE_MESSAGE(leaped.ok, leaped.error);
    CHECK(long_jump.combat->pos(long_jump.me) == Vec2i{7, 4});

    const uint64_t hash = long_jump.combat->hash();
    const uint64_t log = long_jump.combat->log_hash();
    const uint64_t stream = sim::event_stream_hash(long_jump.combat->events());
    const std::size_t n_events = long_jump.combat->events().size();
    const int alt = rules5e::find(long_jump.combat->state(), long_jump.me)->alt_ft;

    const std::vector<RecoveredJump> hops = long_jump.hops();
    const RecoveredJump* hop = active_hop(hops, long_jump.me);
    REQUIRE(hop);
    CHECK_FALSE(hop->hop.high);
    CHECK(hop->hop.arc_ft == iso2d::kJumpHopArcFt);
    REQUIRE(hop->hop.path.size() == 4);
    CHECK(hop->hop.path[0] == Vec2i{4, 4});
    CHECK(hop->hop.path[1] == Vec2i{5, 4});
    CHECK(hop->hop.path[2] == Vec2i{6, 4});
    CHECK(hop->hop.path[3] == Vec2i{7, 4});

    ViewModel vm = pawn_at({7, 4});
    vm.actors[0].id = long_jump.me;
    vm.actors[0].hop = hop->hop;
    for (Vec2i t : hop->hop.path) add_floor(vm, t);
    render::NullDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    vm.frame_ms = 0;
    const Shot takeoff = render_shot(view, dev, vm);
    vm.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot mid = render_shot(view, dev, vm);
    vm.frame_ms = iso2d::kAltTweenMs;
    const Shot landed = render_shot(view, dev, vm);
    CHECK(find_body(takeoff.world, long_jump.me)->top_left.y !=
          doctest::Approx(find_body(landed.world, long_jump.me)->top_left.y));
    CHECK(shadow_count(takeoff.world) == 0);
    CHECK(shadow_count(mid.world) == 1);
    CHECK(shadow_count(landed.world) == 0);
    CHECK(find_shadow(mid.world)->top_left.y > find_body(mid.world, long_jump.me)->top_left.y);

    CHECK(long_jump.combat->hash() == hash);
    CHECK(long_jump.combat->log_hash() == log);
    CHECK(sim::event_stream_hash(long_jump.combat->events()) == stream);
    CHECK(long_jump.combat->events().size() == n_events);
    CHECK(long_jump.combat->pos(long_jump.me) == Vec2i{7, 4});
    CHECK(rules5e::find(long_jump.combat->state(), long_jump.me)->alt_ft == alt);
    CHECK(hash != hash_before_steps);

    Arena high;
    high.runup();
    auto hopped = high.jump(high.combat->pos(high.me), 2, 5);
    REQUIRE_MESSAGE(hopped.ok, hopped.error);
    CHECK(high.combat->pos(high.me) == Vec2i{4, 4});
    const uint64_t h2 = high.combat->hash();
    const uint64_t l2 = high.combat->log_hash();
    const uint64_t s2 = sim::event_stream_hash(high.combat->events());
    const std::vector<RecoveredJump> high_hops = high.hops();
    const RecoveredJump* up = active_hop(high_hops, high.me);
    REQUIRE(up);
    CHECK(up->hop.high);
    CHECK(up->hop.arc_ft == 5);
    REQUIRE(up->hop.path.size() == 1);
    CHECK(up->hop.path[0] == Vec2i{4, 4});
    int jump_moved = 0;
    for (const sim::SimEvent& e : high.combat->events()) {
        if (e.kind == sim::SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::Moved &&
            e.rules.actor == high.me && (e.rules.c & sim::kMovedJump) != 0) {
            ++jump_moved;
            CHECK(e.rules.a == 5);
        }
    }
    CHECK(jump_moved == 1);
    CHECK(high.combat->hash() == h2);
    CHECK(high.combat->log_hash() == l2);
    CHECK(sim::event_stream_hash(high.combat->events()) == s2);

    Arena split;
    split.runup();
    auto first = split.jump({7, 4}, 1, 0);
    REQUIRE_MESSAGE(first.ok, first.error);
    sim::Command dodge;
    dodge.request = {split.me, ActionKind::Dodge};
    auto dodged = split.combat->submit(dodge);
    REQUIRE_MESSAGE(dodged.ok, dodged.error);
    auto second = split.jump({8, 4}, 1, 0);
    REQUIRE_MESSAGE(second.ok, second.error);
    const std::vector<RecoveredJump> runs = split.hops();
    int mine = 0;
    const RecoveredJump* showing = nullptr;
    for (const RecoveredJump& h : runs) {
        if (h.actor != split.me) continue;
        ++mine;
        if (!h.hop.active) {
            REQUIRE(h.hop.path.size() == 4);
            CHECK(h.hop.path.front() == Vec2i{4, 4});
            CHECK(h.hop.path.back() == Vec2i{7, 4});
        } else {
            showing = &h;
        }
    }
    CHECK(mine == 2);
    REQUIRE(showing);
    REQUIRE(showing->hop.path.size() == 2);
    CHECK(showing->hop.path.front() == Vec2i{7, 4});
    CHECK(showing->hop.path.back() == Vec2i{8, 4});
    CHECK_FALSE(showing->hop.high);
}
