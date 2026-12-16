// Altitude presentation (phase 1.2c). The view reads Combatant::alt_ft and never writes the sim.
// Wing Attack's flight is not taken (CONTENT_CONVENTIONS §61), so the scenario is the phase 1.2a
// legendary vertical move: in place, alt_to a multiple of 5, AltitudeChanged cause kAltMove.
#include <doctest/doctest.h>

#include <fstream>
#include <filesystem>
#include <string>
#include <vector>

#include "assets/pack_set.hpp"
#include "ecs/registry.hpp"
#include "equip_visuals.hpp"
#include "iso2d/altitude.hpp"
#include "iso2d/zone_look.hpp"
#include "render_null/null_device.hpp"
#include "session.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/events.hpp"
#include "slice_view.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace slice;
using rules5e::ActionKind;

namespace {

uint64_t frame_hash(const render::NullFrameStats& st) {
    uint64_t h = st.upload_hash;
    auto mix = [&](uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            h ^= (v >> (8 * i)) & 0xFF;
            h *= 1099511628211ull;
        }
    };
    mix(st.draw_calls);
    for (const auto& d : st.draws) {
        mix(d.texture.index);
        mix(d.index_count);
        mix(d.first_index);
        mix(uint64_t(uint32_t(d.vertex_offset)));
    }
    return h;
}

struct Shot {
    uint64_t hash = 0;
    std::vector<iso2d::PlacedSprite> world;
    std::vector<iso2d::PlacedSprite> ui;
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
    return {frame_hash(dev.last_frame()), view.world_placed(), view.ui_placed()};
}

ViewModel scene(int alt_ft, int side, int elevation, bool current) {
    ViewModel vm;
    vm.sim_live = true;
    ActorView a;
    a.id = 7;
    a.name = "DRAGON";
    a.tile = {4, 6};
    a.footprint = side;
    a.hp = 200;
    a.hp_max = 200;
    a.current = current;
    a.alt_ft = alt_ft;
    vm.actors.push_back(a);
    const int n = side < 1 ? 1 : side;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            TileView t;
            t.tile = {4 + x, 6 + y};
            t.kind = TileKind::Floor;
            t.elevation = uint8_t(elevation);
            vm.tiles.push_back(t);
        }
    return vm;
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

int shadow_count(const std::vector<iso2d::PlacedSprite>& s) {
    int n = 0;
    for (const auto& p : s)
        if (p.key.layer == 0 && p.key.z == iso2d::kZoneOverlayZ && p.tint.r < 0.1f && p.tint.a > 0.05f && p.tint.a < 0.7f)
            ++n;
    return n;
}

const iso2d::PlacedSprite* find_bar(const std::vector<iso2d::PlacedSprite>& ui) {
    for (const auto& p : ui)
        if (p.h == 5.f) return &p;
    return nullptr;
}

} // namespace

TEST_CASE("altitude view: lift, ground shadow, grounded ring, labels, frame hash") {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);

    ViewModel vm = scene(0, 1, 0, true);
    const Shot ground = render_shot(view, dev, vm);
    const iso2d::PlacedSprite* body0 = find_body(ground.world, 7);
    const iso2d::PlacedSprite* ring0 = find_ring(ground.world, 7);
    const iso2d::PlacedSprite* bar0 = find_bar(ground.ui);
    REQUIRE(body0);
    REQUIRE(ring0);
    REQUIRE(bar0);
    CHECK(shadow_count(ground.world) == 0);
    CHECK(body0->key.depth == doctest::Approx(10.f));   // tile (4, 6), no height term

    // The change arrives with the snapshot. At elapsed 0 the sprite has not risen yet.
    vm.actors[0].alt_ft = 40;
    vm.frame_ms = 0;
    const Shot start = render_shot(view, dev, vm);
    const iso2d::PlacedSprite* body_s = find_body(start.world, 7);
    REQUIRE(body_s);
    CHECK(body_s->top_left.y == doctest::Approx(body0->top_left.y));
    CHECK(shadow_count(start.world) == 0);
    CHECK(find_ring(start.world, 7)->top_left.y == doctest::Approx(ring0->top_left.y));

    vm.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot mid = render_shot(view, dev, vm);
    const iso2d::PlacedSprite* body_m = find_body(mid.world, 7);
    REQUIRE(body_m);
    CHECK(body0->top_left.y - body_m->top_left.y == doctest::Approx(float(iso2d::altitude_lift_px(20))));
    CHECK(shadow_count(mid.world) == 1);
    CHECK(find_ring(mid.world, 7)->top_left.y == doctest::Approx(ring0->top_left.y));
    CHECK(find_bar(mid.ui)->top_left.y == doctest::Approx(bar0->top_left.y - float(iso2d::altitude_lift_px(20))));
    CHECK(body_m->key.depth == doctest::Approx(10.f - iso2d::altitude_sort_tiles(20)));

    vm.frame_ms = iso2d::kAltTweenMs;
    const Shot full = render_shot(view, dev, vm);
    const iso2d::PlacedSprite* body_f = find_body(full.world, 7);
    REQUIRE(body_f);
    CHECK(body0->top_left.y - body_f->top_left.y == doctest::Approx(float(iso2d::altitude_lift_px(40))));
    CHECK(shadow_count(full.world) == 1);
    CHECK(find_ring(full.world, 7)->top_left.y == doctest::Approx(ring0->top_left.y));
    CHECK(find_bar(full.ui)->top_left.y == doctest::Approx(bar0->top_left.y - 64.f));
    const iso2d::AltitudeShadow sh40 = iso2d::altitude_shadow(40);
    const iso2d::AltitudeShadow sh20 = iso2d::altitude_shadow(20);
    float alpha40 = 0.f, alpha20 = 0.f;
    for (const auto& p : full.world)
        if (p.tint.r < 0.1f && p.tint.a < 0.7f) alpha40 = p.tint.a;
    for (const auto& p : mid.world)
        if (p.tint.r < 0.1f && p.tint.a < 0.7f) alpha20 = p.tint.a;
    CHECK(alpha40 == doctest::Approx(sh40.alpha));
    CHECK(alpha20 == doctest::Approx(sh20.alpha));
    CHECK(alpha40 < alpha20);   // the shadow fades as the creature rises

    // A second view, same frames, same hashes. The settled frame matches a fresh snap to 40 ft.
    render::NullDevice dev2;
    dev2.set_hash_uploads(true);
    SliceView again(dev2, SLICE_EMPTY_EQUIP_KIT);
    ViewModel replay = scene(0, 1, 0, true);
    CHECK(render_shot(again, dev2, replay).hash == ground.hash);
    replay.actors[0].alt_ft = 40;
    replay.frame_ms = 0;
    CHECK(render_shot(again, dev2, replay).hash == start.hash);
    replay.frame_ms = iso2d::kAltTweenMs / 2;
    CHECK(render_shot(again, dev2, replay).hash == mid.hash);
    replay.frame_ms = iso2d::kAltTweenMs;
    CHECK(render_shot(again, dev2, replay).hash == full.hash);

    render::NullDevice dev3;
    dev3.set_hash_uploads(true);
    SliceView snapped(dev3, SLICE_EMPTY_EQUIP_KIT);
    CHECK(render_shot(snapped, dev3, scene(40, 1, 0, true)).hash == full.hash);

    // Huge and gargantuan footprints: one shadow diamond per tile, and the cap still lifts the body.
    for (int side : {3, 4}) {
        CAPTURE(side);
        render::NullDevice dn;
        dn.set_hash_uploads(true);
        SliceView vn(dn, SLICE_EMPTY_EQUIP_KIT);
        const Shot up = render_shot(vn, dn, scene(40, side, 0, false));
        CHECK(shadow_count(up.world) == side * side);
        const iso2d::PlacedSprite* body = find_body(up.world, 7);
        const iso2d::PlacedSprite* ring = find_ring(up.world, 7);
        REQUIRE(body);
        REQUIRE(ring);
        render::NullDevice dg;
        dg.set_hash_uploads(true);
        SliceView vg(dg, SLICE_EMPTY_EQUIP_KIT);
        const Shot down = render_shot(vg, dg, scene(0, side, 0, false));
        const iso2d::PlacedSprite* body_g = find_body(down.world, 7);
        REQUIRE(body_g);
        CHECK(shadow_count(down.world) == 0);
        CHECK(body_g->top_left.y - body->top_left.y == doctest::Approx(64.f));
        CHECK(find_ring(down.world, 7)->top_left.y == doctest::Approx(ring->top_left.y));
        CHECK(up.hash != down.hash);
    }

    // The shadow sits on the tile's elevation. The body lift is altitude only, so a raised
    // floor does not move a grounded token (that draw never included elevation).
    render::NullDevice de;
    de.set_hash_uploads(true);
    SliceView ve(de, SLICE_EMPTY_EQUIP_KIT);
    const Shot raised = render_shot(ve, de, scene(40, 1, 2, true));
    const iso2d::PlacedSprite* raised_body = find_body(raised.world, 7);
    REQUIRE(raised_body);
    CHECK(raised_body->top_left.y == doctest::Approx(body_f->top_left.y));
    const iso2d::PlacedSprite* sh_flat = nullptr;
    const iso2d::PlacedSprite* sh_raised = nullptr;
    for (const auto& p : full.world)
        if (p.tint.r < 0.1f && p.tint.a < 0.7f) sh_flat = &p;
    for (const auto& p : raised.world)
        if (p.tint.r < 0.1f && p.tint.a < 0.7f) sh_raised = &p;
    REQUIRE(sh_flat);
    REQUIRE(sh_raised);
    CHECK(sh_flat->top_left.y - sh_raised->top_left.y == doctest::Approx(float(2 * iso2d::kAltPxPer5Ft)));
}

TEST_CASE("altitude focus includes the lifted body") {
    render::NullDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    const float grounded = view.actors_focus_px(scene(0, 1, 0, true)).y;
    const float risen = view.actors_focus_px(scene(40, 1, 0, true)).y;
    CHECK(grounded - risen == doctest::Approx(32.f));
    const float garg = view.actors_focus_px(scene(0, 4, 0, false)).y;
    const float garg_up = view.actors_focus_px(scene(60, 4, 0, false)).y;
    CHECK(garg - garg_up == doctest::Approx(float(iso2d::kAltLiftMaxPx) * 0.5f));
}

// Two same-size tokens. A at (4, 6) is higher on screen than B at (4, 10).
// Both grounded, the focus y is 194. Each flyer's lift applies only to that body top.
TEST_CASE("altitude focus lifts each actor on its own") {
    render::NullDevice dev;
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    auto pair = [](int alt_a, int alt_b) {
        ViewModel vm = scene(alt_a, 1, 0, true);
        ActorView b = vm.actors[0];
        b.id = 8;
        b.name = "WYRM";
        b.tile = {4, 10};
        b.current = false;
        b.alt_ft = alt_b;
        vm.actors.push_back(b);
        return vm;
    };
    const float both_down = view.actors_focus_px(pair(0, 0)).y;
    CHECK(both_down == doctest::Approx(194.f));
    const float both_up = view.actors_focus_px(pair(40, 40)).y;
    CHECK(both_down - both_up == doctest::Approx(32.f));
    const float only_b = view.actors_focus_px(pair(0, 40)).y;
    CHECK(both_down - only_b == doctest::Approx(0.f));
}

TEST_CASE("legendary vertical move: the lift and shadow appear and the sim digest is unchanged") {
    const std::filesystem::path roots[] = {std::filesystem::path(SLICE_PACK_ROOT)};
    const std::string req[] = {"sample.vertical_slice"};
    const assets::PackSet packs = assets::PackSet::resolve(roots, req);
    REQUIRE(packs.ok());
    sim::ContentLibrary lib;
    REQUIRE(lib.load(packs).empty());

    std::ifstream in(std::filesystem::path(SLICE_PACK_ROOT) / "srd51.core" / "monsters" / "goblin.json");
    REQUIRE(in.good());
    assets::Json flyer = assets::Json::parse(in);
    flyer["$schema"] = "monster@7";
    flyer["id"] = "test.altitude.flyer";
    flyer["name"] = "Flyer";
    flyer["size"] = "huge";
    flyer["hit_points"]["average"] = 80;
    flyer["speed"] = assets::Json{{"walk", 40}, {"fly", 80}};
    flyer["legendary_actions_per_round"] = 3;
    flyer["legendary_actions"] = assets::Json::array({
        {{"id", "stride"}, {"name", "Stride"}, {"description", "Move up to its speed."},
         {"use", {{"move", "speed"}}}},
    });
    assets::Json foe = flyer;
    foe["id"] = "test.altitude.foe";
    foe["name"] = "Foe";
    foe["size"] = "medium";
    foe.erase("legendary_actions");
    foe.erase("legendary_actions_per_round");
    foe["speed"] = assets::Json{{"walk", 30}};
    REQUIRE_FALSE(lib.add(flyer, "monster"));
    REQUIRE_FALSE(lib.add(foe, "monster"));

    world::Chunk ch{};
    ch.coord = {5, 5, 0};
    ch.origin = world::Chunk::Origin::Handcrafted;
    ch.palette = {"", "floor"};
    for (auto& cell : ch.layers[0]) cell.tile = 1;
    const Vec2i at{4, 4};
    ch.spawns.push_back({"test.altitude.flyer", at, world::spawn_stable_id(ch.coord, 0), R"({"team":"a"})"});
    ch.spawns.push_back({"test.altitude.foe", Vec2i{28, 28}, world::spawn_stable_id(ch.coord, 1), R"({"team":"b"})"});
    ch.content_hash = world::compute_content_hash(ch);

    ecs::Registry reg;
    std::string err;
    auto combat = sim::Combat::create(reg, ch, lib, 1, &err);
    REQUIRE_MESSAGE(combat, err);
    const uint32_t me = ch.spawns[0].stable_id;
    for (int i = 0; i < 8 && combat->state().legendary_window.candidate != me && !combat->state().ended; ++i) {
        sim::Command end;
        end.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
        auto stepped = combat->submit(end);
        REQUIRE_MESSAGE(stepped.ok, stepped.error);
    }
    REQUIRE(combat->state().legendary_window.candidate == me);
    CHECK(rules5e::find(combat->state(), me)->alt_ft == 0);

    sim::Command up;
    up.request = {me, ActionKind::LegendaryAction};
    up.request.feature_id = 1;
    up.request.alt_to = 20;
    up.to = combat->pos(me);
    auto flew = combat->submit(up);
    if (flew.ok && flew.status == sim::StepStatus::NeedsDecision && flew.needs)
        flew = combat->decide({flew.needs->window_seq, false, 0});
    REQUIRE_MESSAGE(flew.ok, flew.error);
    CHECK(rules5e::find(combat->state(), me)->alt_ft == 20);
    CHECK(combat->pos(me) == at);
    CHECK(combat->abs_height_ft(me) == 20);
    int changes = 0;
    for (const sim::SimEvent& e : combat->events()) {
        if (e.kind != sim::SimEvent::Kind::AltitudeChanged || e.actor != me) continue;
        ++changes;
        CHECK(e.tile == at);
        CHECK(int(int16_t(uint16_t(e.rules.a))) == 20);
        CHECK(e.rules.b == sim::kAltMove);
    }
    CHECK(changes == 1);

    const uint64_t hash = combat->hash();
    const uint64_t log = combat->log_hash();
    const uint64_t stream = sim::event_stream_hash(combat->events());

    ViewModel vm;
    vm.sim_live = true;
    ActorView actor;
    actor.id = me;
    actor.name = "FLYER";
    actor.tile = combat->pos(me);
    actor.footprint = combat->footprint_size(me);
    actor.alt_ft = int(rules5e::find(combat->state(), me)->alt_ft);   // the same read as Session::view
    actor.hp = 80;
    actor.hp_max = 80;
    vm.actors.push_back(actor);
    CHECK(actor.footprint == 3);   // Huge
    for (int y = 0; y < actor.footprint; ++y)
        for (int x = 0; x < actor.footprint; ++x) {
            TileView t;
            t.tile = {at.x + x, at.y + y};
            t.kind = TileKind::Floor;
            vm.tiles.push_back(t);
        }

    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    const Shot up_shot = render_shot(view, dev, vm);
    CHECK(shadow_count(up_shot.world) == 9);
    const iso2d::PlacedSprite* body = find_body(up_shot.world, me);
    REQUIRE(body);
    CHECK(body->key.depth == doctest::Approx(float(at.x + 1) + float(at.y + 1) - iso2d::altitude_sort_tiles(20)));

    render::NullDevice dev_g;
    dev_g.set_hash_uploads(true);
    SliceView view_g(dev_g, SLICE_EMPTY_EQUIP_KIT);
    ViewModel grounded = vm;
    grounded.actors[0].alt_ft = 0;
    const Shot down_shot = render_shot(view_g, dev_g, grounded);
    CHECK(shadow_count(down_shot.world) == 0);
    const iso2d::PlacedSprite* body_g = find_body(down_shot.world, me);
    REQUIRE(body_g);
    CHECK(body_g->top_left.y - body->top_left.y == doctest::Approx(float(iso2d::altitude_lift_px(20))));
    CHECK(up_shot.hash != down_shot.hash);

    CHECK(combat->hash() == hash);
    CHECK(combat->log_hash() == log);
    CHECK(sim::event_stream_hash(combat->events()) == stream);
    CHECK(rules5e::find(combat->state(), me)->alt_ft == 20);

    std::string serr;
    auto session = Session::open({{SLICE_PACK_ROOT}, {SLICE_PACK}, 1, true}, &serr);
    REQUIRE_MESSAGE(session, serr);
    const uint64_t before = session->combat_hash();
    const uint64_t before_log = session->combat_log_hash();
    const ViewModel live = session->view();
    CHECK(session->combat_hash() == before);
    CHECK(session->combat_log_hash() == before_log);
    CHECK(session->view().frame_ms == 0);
    for (const ActorView& a : live.actors) CHECK(a.alt_ft == 0);
}

TEST_CASE("altitude tween: an actor that leaves the view is dropped, and a return snaps") {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);

    ViewModel vm = scene(0, 1, 0, true);
    const Shot ground = render_shot(view, dev, vm);
    const iso2d::PlacedSprite* body0 = find_body(ground.world, 7);
    REQUIRE(body0);

    vm.actors[0].alt_ft = 40;
    vm.frame_ms = 0;
    const Shot rising = render_shot(view, dev, vm);
    const iso2d::PlacedSprite* body_r = find_body(rising.world, 7);
    REQUIRE(body_r);
    CHECK(body_r->top_left.y == doctest::Approx(body0->top_left.y));   // the rise has just started

    ViewModel gone = scene(0, 1, 0, false);
    gone.actors[0].id = 8;
    gone.actors[0].name = "STAYER";
    gone.frame_ms = 0;
    render_shot(view, dev, gone);   // actor 7 is absent, so its tween is dropped

    ViewModel back = scene(40, 1, 0, true);
    back.frame_ms = 0;
    const Shot snapped = render_shot(view, dev, back);
    const iso2d::PlacedSprite* body_b = find_body(snapped.world, 7);
    REQUIRE(body_b);
    CHECK(body0->top_left.y - body_b->top_left.y == doctest::Approx(float(iso2d::altitude_lift_px(40))));

    render::NullDevice fresh_dev;
    fresh_dev.set_hash_uploads(true);
    SliceView fresh(fresh_dev, SLICE_EMPTY_EQUIP_KIT);
    CHECK(render_shot(fresh, fresh_dev, back).hash == snapped.hash);

    // A neighbour leaving does not reset an actor who stayed. Halfway is still halfway.
    render::NullDevice dev2;
    dev2.set_hash_uploads(true);
    SliceView stay(dev2, SLICE_EMPTY_EQUIP_KIT);
    ViewModel both = scene(0, 1, 0, true);
    ActorView other = both.actors[0];
    other.id = 9;
    other.name = "OTHER";
    other.current = false;
    other.tile = {8, 6};
    other.alt_ft = 20;
    both.actors.push_back(other);
    both.frame_ms = 0;
    render_shot(stay, dev2, both);
    both.actors[0].alt_ft = 40;
    both.frame_ms = 0;
    const Shot start = render_shot(stay, dev2, both);
    const iso2d::PlacedSprite* stay_start = find_body(start.world, 7);
    REQUIRE(stay_start);
    both.actors.pop_back();
    both.frame_ms = iso2d::kAltTweenMs / 2;
    const Shot mid = render_shot(stay, dev2, both);
    const iso2d::PlacedSprite* stay_mid = find_body(mid.world, 7);
    REQUIRE(stay_mid);
    CHECK(stay_start->top_left.y - stay_mid->top_left.y == doctest::Approx(float(iso2d::altitude_lift_px(20))));
}
