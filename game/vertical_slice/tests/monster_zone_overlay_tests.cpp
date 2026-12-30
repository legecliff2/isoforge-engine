// Monster zone overlays. Session::view copies Combat::zone_tiles and the spell content id;
// SliceView paints zone_look_for. These tests cast the loaded create_zone actions and check that read.
// Ink Cloud is footprint_fixed, so the owner's later step leaves the tiles where they were released.
// Darkness Aura is anchored on the darkmantle, so the same step moves the tiles with it.
// ZoneEnded (the ink timer, or EndConcentration on the aura) drops the zone from the view.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "assets/pack_set.hpp"
#include "ecs/registry.hpp"
#include "iso2d/light_map.hpp"
#include "iso2d/zone_look.hpp"
#include "render_null/null_device.hpp"
#include "rules5e/encounter.hpp"
#include "rules5e/spells.hpp"
#include "sim/combat.hpp"
#include "slice_view.hpp"
#include "world/chunk.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace slice;
using rules5e::ActionKind;
using rules5e::EventKind;
using rules5e::spell_id_of;
namespace tf = world::tile_flags;

namespace {
const char* kInk = "srd51.monster.octopus#ink_cloud";
const char* kGiant = "srd51.monster.giant_octopus#ink_cloud";
const char* kAura = "srd51.monster.darkmantle#darkness_aura";
const char* kOctopus = "srd51.monster.octopus";
const char* kGiantOctopus = "srd51.monster.giant_octopus";
const char* kDarkmantle = "srd51.monster.darkmantle";
const char* kFoe = "srd51.monster.goblin";

sim::ContentLibrary& library() {
    static sim::ContentLibrary lib = [] {
        const std::filesystem::path roots[] = {std::filesystem::path(SLICE_PACK_ROOT)};
        const std::string req[] = {SLICE_PACK};
        const assets::PackSet set = assets::PackSet::resolve(roots, req);
        REQUIRE(set.ok());
        sim::ContentLibrary loaded;
        const auto load_err = loaded.load(set);
        const std::string load_why = load_err.empty() ? std::string() : load_err.front();
        REQUIRE_MESSAGE(load_err.empty(), load_why);
        REQUIRE(loaded.spells()->find(spell_id_of(kInk)));
        REQUIRE(loaded.spells()->find(spell_id_of(kGiant)));
        REQUIRE(loaded.spells()->find(spell_id_of(kAura)));
        return loaded;
    }();
    return lib;
}

void paint_water(world::Chunk& c, Vec2i origin, int footprint) {
    for (int y = 0; y < footprint; ++y)
        for (int x = 0; x < footprint; ++x)
            c.layers[0][std::size_t((origin.y + y) * 32 + origin.x + x)].flags = tf::kWater;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::optional<sim::Combat> c;
    Fight(std::vector<std::pair<const char*, Vec2i>> spawns, Vec2i water_at, int water_n) {
        chunk = {};
        chunk.coord = {0, 0, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& layer : chunk.layers)
            for (auto& cell : layer) cell = {};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        if (water_n > 0) paint_water(chunk, water_at, water_n);
        for (std::size_t i = 0; i < spawns.size(); ++i) {
            const char* team = i == 0 ? R"({"team":"monsters"})" : R"({"team":"party"})";
            chunk.spawns.push_back(
                {spawns[i].first, spawns[i].second, world::spawn_stable_id(chunk.coord, uint32_t(i)), team});
        }
        chunk.content_hash = world::compute_content_hash(chunk);
        std::string err;
        c = sim::Combat::create(reg, chunk, library(), 1, &err);
        REQUIRE_MESSAGE(c, err);
    }
    uint32_t id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    sim::SubmitResult settle(sim::SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void end_turn() {
        sim::Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(settle(c->submit(e)).ok);
    }
    void advance_to(uint32_t who) {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != who; ++i) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    sim::SubmitResult step(Vec2i to) {
        sim::Command s;
        s.kind = sim::CommandKind::Step;
        s.to = to;
        return settle(c->submit(s));
    }
    sim::SubmitResult cast(uint32_t who, const char* spell) {
        sim::Command cmd;
        cmd.request = {who, ActionKind::CastSpell, who};
        cmd.request.spell_id = spell_id_of(spell);
        return settle(c->submit(cmd));
    }
    int count(EventKind k) const {
        int n = 0;
        for (const auto& e : c->events())
            n += e.kind == sim::SimEvent::Kind::Rules && e.rules.kind == k;
        return n;
    }
};

// The same read as Session::view: content id from the spell def, tiles from zone_tiles.
std::vector<ZoneOverlayView> overlay_of(const sim::Combat& c) {
    std::vector<ZoneOverlayView> out;
    for (const rules5e::ActiveZone& z : c.state().zones) {
        const rules5e::SpellDef* d = c.spell_def(z.spell_id);
        if (!d || d->content_id.empty()) continue;
        std::vector<Vec2i> tiles = c.zone_tiles(z);
        if (tiles.empty()) continue;
        ZoneOverlayView o;
        o.zone_id = z.zone_id;
        o.spell_id = z.spell_id;
        o.content_id = d->content_id;
        o.tiles = std::move(tiles);
        out.push_back(std::move(o));
    }
    return out;
}

// Chebyshev pad around a footprint rectangle. Row-scan (y, then x), matching zone_tiles.
std::vector<Vec2i> sphere_from_footprint(Vec2i origin, int footprint, int pad) {
    std::vector<Vec2i> tiles;
    for (int y = origin.y - pad; y <= origin.y + footprint - 1 + pad; ++y)
        for (int x = origin.x - pad; x <= origin.x + footprint - 1 + pad; ++x) tiles.push_back({x, y});
    return tiles;
}

uint32_t sprites_at(const ZoneOverlayView& zone, Vec2i tile, bool heavy_bit) {
    ViewModel vm;
    vm.tiles.push_back(TileView{tile, 0, 0, TileKind::Floor});
    vm.zones.push_back(zone);
    vm.light.present = true;
    vm.light.frame = 1;
    LightChunkView ch;
    ch.has_fog = false;
    if (heavy_bit) ch.samples[size_t(tile.y * 32 + tile.x)] = iso2d::pack_light(iso2d::LightLevel::Bright, 8);
    vm.light.chunks.push_back(ch);
    render::NullDevice dev;
    SliceView v(dev, SLICE_EMPTY_EQUIP_KIT);
    iso2d::Camera cam;
    REQUIRE(dev.begin_frame());
    v.prepare(vm, cam, 1280, 720);
    auto& cl = dev.command_list();
    cl.begin_pass(render::TargetId{}, Color{0, 0, 0, 1});
    v.submit(cl);
    cl.end_pass();
    dev.end_frame();
    CHECK(dev.errors() == 0);
    return v.world_sprites();
}
} // namespace

TEST_CASE("monster zones: a 5 ft ink cloud matches zone_tiles and stays put when the owner steps") {
    Fight f({{kOctopus, {10, 10}}, {kFoe, {20, 20}}}, {10, 10}, 1);
    const uint32_t me = f.id(0);
    f.advance_to(me);
    CHECK(f.c->footprint_size(me) == 1);
    const auto cast = f.cast(me, kInk);
    REQUIRE_MESSAGE(cast.ok, cast.error);
    REQUIRE(f.count(EventKind::ZoneCreated) == 1);
    const auto expect = sphere_from_footprint({10, 10}, 1, 1);   // 5 ft = 1 tile past the 1x1
    const auto live = f.c->zone_tiles(f.c->state().zones.at(0));
    CHECK(live == expect);
    const auto drawn = overlay_of(*f.c);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].content_id == kInk);
    CHECK(drawn[0].tiles == live);
    CHECK(iso2d::zone_look_for(drawn[0].content_id)->kind == iso2d::ZoneKind::InkCloud);
    CHECK(iso2d::zone_look_for(kInk)->obscure == iso2d::ZoneObscure::Heavy);

    const Vec2i edge = expect.front();
    CHECK(iso2d::zone_tile_is_edge(expect, edge));
    CHECK(sprites_at(drawn[0], edge, true) == 3);   // Fog Cloud fill and soft rim; heavy haze is not stacked
    CHECK(sprites_at(drawn[0], {10, 10}, true) == 2);

    const auto held = drawn[0].tiles;
    const auto stepped = f.step({10, 11});
    REQUIRE_MESSAGE(stepped.ok, stepped.error);
    CHECK(f.c->pos(me) == Vec2i{10, 11});
    const auto after = overlay_of(*f.c);
    REQUIRE(after.size() == 1);
    CHECK(after[0].tiles == held);

    const int round = f.c->state().round;
    for (int i = 0; i < 24 && !f.c->state().zones.empty(); ++i) f.end_turn();
    CHECK(f.c->state().round == round + 10);
    CHECK(f.c->state().zones.empty());
    CHECK(f.count(EventKind::ZoneEnded) >= 1);
    CHECK(overlay_of(*f.c).empty());
}

TEST_CASE("monster zones: a 20 ft cloud on a 2x2 footprint is 4 tiles past every edge") {
    Fight f({{kGiantOctopus, {10, 10}}, {kFoe, {24, 24}}}, {10, 10}, 2);
    const uint32_t me = f.id(0);
    f.advance_to(me);
    CHECK(f.c->footprint_size(me) == 2);
    CHECK(f.c->pos(me) == Vec2i{10, 10});
    const auto cast = f.cast(me, kGiant);
    REQUIRE_MESSAGE(cast.ok, cast.error);
    const auto expect = sphere_from_footprint({10, 10}, 2, 4);
    CHECK(expect.front() == Vec2i{6, 6});
    CHECK(expect.back() == Vec2i{15, 15});
    CHECK(expect.size() == 100);
    const auto live = f.c->zone_tiles(f.c->state().zones.at(0));
    CHECK(live == expect);
    CHECK(f.c->state().zones[0].anchor_n == 2);
    const auto drawn = overlay_of(*f.c);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].content_id == kGiant);
    CHECK(drawn[0].tiles == live);
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{6, 10}) != drawn[0].tiles.end());
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{15, 11}) != drawn[0].tiles.end());
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{5, 10}) == drawn[0].tiles.end());
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{16, 11}) == drawn[0].tiles.end());
    CHECK(sprites_at(drawn[0], {6, 6}, true) == 3);
    CHECK(sprites_at(drawn[0], {10, 10}, true) == 2);

    const auto held = drawn[0].tiles;
    const auto stepped = f.step({11, 10});
    REQUIRE_MESSAGE(stepped.ok, stepped.error);
    CHECK(f.c->pos(me) == Vec2i{11, 10});
    const auto after = overlay_of(*f.c);
    REQUIRE(after.size() == 1);
    CHECK(after[0].tiles == held);   // footprint_fixed: the cloud does not follow
}

TEST_CASE("monster zones: Darkness Aura follows its anchor and clears on ZoneEnded") {
    Fight f({{kDarkmantle, {8, 10}}, {kFoe, {20, 20}}}, {}, 0);
    const uint32_t me = f.id(0);
    f.advance_to(me);
    const auto cast = f.cast(me, kAura);
    REQUIRE_MESSAGE(cast.ok, cast.error);
    REQUIRE(f.count(EventKind::ZoneCreated) == 1);
    const auto before = sphere_from_footprint({8, 10}, 1, 3);   // 15 ft = 3 tiles past the 1x1
    const auto drawn = overlay_of(*f.c);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].content_id == kAura);
    CHECK(drawn[0].tiles == before);
    CHECK(drawn[0].tiles == f.c->zone_tiles(f.c->state().zones.at(0)));
    CHECK(iso2d::zone_look_for(kAura)->kind == iso2d::ZoneKind::DarknessAura);
    CHECK(sprites_at(drawn[0], before.front(), true) == 3);

    const auto stepped = f.step({9, 10});
    REQUIRE_MESSAGE(stepped.ok, stepped.error);
    CHECK(f.c->pos(me) == Vec2i{9, 10});
    const auto moved = sphere_from_footprint({9, 10}, 1, 3);
    const auto followed = overlay_of(*f.c);
    REQUIRE(followed.size() == 1);
    CHECK(followed[0].tiles == moved);
    CHECK(followed[0].tiles == f.c->zone_tiles(f.c->state().zones.at(0)));
    CHECK(std::find(moved.begin(), moved.end(), Vec2i{5, 10}) == moved.end());
    CHECK(std::find(moved.begin(), moved.end(), Vec2i{6, 10}) != moved.end());

    sim::Command drop;
    drop.request = {me, ActionKind::EndConcentration};
    const auto ended = f.settle(f.c->submit(drop));
    REQUIRE_MESSAGE(ended.ok, ended.error);
    CHECK(f.count(EventKind::ZoneEnded) >= 1);
    CHECK(f.c->state().zones.empty());
    CHECK(overlay_of(*f.c).empty());
}
