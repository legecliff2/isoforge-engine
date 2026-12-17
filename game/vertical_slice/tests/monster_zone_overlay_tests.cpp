// Monster zone overlays. The renderer does not place tiles: Session::view copies Combat::zone_tiles
// and the spell content id, and SliceView paints zone_look_for. These tests drive that read.
// Ink Cloud is a point zone, so the owner's later step leaves the tiles where they were.
// Darkness Aura is a creature zone, so the same step moves the tiles with the footprint.
// ZoneEnded (the ink timer, or EndConcentration on the aura) drops the zone from the view.
#include <doctest/doctest.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "assets/pack_set.hpp"
#include "assets/schema_registry.hpp"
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
using Json = assets::Json;

namespace {
const char* kInk = "srd51.monster.octopus#ink_cloud";
const char* kGiant = "srd51.monster.giant_octopus#ink_cloud";
const char* kAura = "srd51.monster.darkmantle#darkness_aura";
const char* kCaster = "test.overlay.caster";
const char* kLarge = "test.overlay.large";
const char* kFoe = "srd51.monster.goblin";

rules5e::SpellDef zone_spell(const char* id, int size_ft, rules5e::ZoneAnchor anchor, uint8_t flags, bool concentration,
                             int rounds) {
    rules5e::SpellDef d;
    d.content_id = id;
    d.id = spell_id_of(id);
    d.level = 1;
    d.kind = rules5e::SpellEffectKind::Zone;
    d.zone.shape = rules5e::AreaShape::Sphere;
    d.zone.size_ft = uint16_t(size_ft);
    d.zone.anchor = anchor;
    d.zone.flags = flags;
    d.concentration = concentration;
    d.expiry = uint8_t(rules5e::Expiry::Rounds);
    d.duration_rounds = uint16_t(rounds);
    d.range_ft = anchor == rules5e::ZoneAnchor::Point ? 5 : 0;
    d.is_spell = true;
    return d;
}

Json load_json(const std::string& rel) {
    std::ifstream f(std::string(SLICE_PACK_ROOT) + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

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
        REQUIRE(loaded.spells()->add(zone_spell(kInk, 5, rules5e::ZoneAnchor::Point, rules5e::kZoneHeavyObscured, false, 1)));
        // Creature anchor is the footprint measurement zone_tiles already implements (pad past every
        // edge of the owner's rectangle). footprint_fixed is not on ZoneSpec in this rules revision,
        // so a point zone cannot freeze that rectangle yet. The giant ink look is painted from this
        // footprint sphere: 20 ft on a 2x2 is 4 tiles past every edge.
        REQUIRE(loaded.spells()->add(
            zone_spell(kGiant, 20, rules5e::ZoneAnchor::Creature, rules5e::kZoneHeavyObscured, false, 10)));
        REQUIRE(loaded.spells()->add(zone_spell(kAura, 15, rules5e::ZoneAnchor::Creature,
                                                uint8_t(rules5e::kZoneHeavyObscured | rules5e::kZoneMagicalDarkness),
                                                true, 100)));
        auto caster = [&](const char* id, const char* size, std::initializer_list<const char*> spells) {
            Json m = load_json("sample.vertical_slice/characters/fighter_1.json");
            m["$schema"] = "character@4";
            m["id"] = id;
            m["size"] = size;
            m["hit_points"]["average"] = 300;
            m["spellcasting"] = {{"ability", "int"}, {"caster_level", 5}, {"dc", 15}, {"slots", {{"1", 4}}},
                                 {"spells", Json::array()}};
            for (const char* sp : spells) m["spellcasting"]["spells"].push_back(sp);
            const auto err = loaded.add(m, "character");
            REQUIRE_MESSAGE(!err, err.value_or(""));
        };
        caster(kCaster, "medium", {kInk, kAura});
        caster(kLarge, "large", {kGiant});
        return loaded;
    }();
    return lib;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::optional<sim::Combat> c;
    Fight(std::vector<std::pair<const char*, Vec2i>> spawns) {
        chunk.coord = {1, 2, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            chunk.spawns.push_back(
                {spawns[i].first, spawns[i].second, world::spawn_stable_id(chunk.coord, uint32_t(i)), ""});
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

void cast_point(Fight& f, const char* id, Vec2i at) {
    sim::Command cmd;
    cmd.request = {rules5e::current_actor(f.c->state()), ActionKind::CastSpell, rules5e::current_actor(f.c->state())};
    cmd.request.spell_id = spell_id_of(id);
    cmd.request.spell_level = 1;
    cmd.request.has_zone_dest = true;
    cmd.request.zone_x = at.x;
    cmd.request.zone_y = at.y;
    const auto r = f.settle(f.c->submit(cmd));
    REQUIRE_MESSAGE(r.ok, r.error);
}

void cast_aura(Fight& f, const char* id) {
    sim::Command cmd;
    cmd.request = {rules5e::current_actor(f.c->state()), ActionKind::CastSpell, rules5e::current_actor(f.c->state())};
    cmd.request.spell_id = spell_id_of(id);
    cmd.request.spell_level = 1;
    const auto r = f.settle(f.c->submit(cmd));
    REQUIRE_MESSAGE(r.ok, r.error);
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

const ZoneOverlayView* zone_named(const std::vector<ZoneOverlayView>& zones, const char* id) {
    for (const auto& z : zones)
        if (z.content_id == id) return &z;
    return nullptr;
}
} // namespace

TEST_CASE("monster zones: a 5 ft ink cloud matches zone_tiles and stays put when the owner steps") {
    Fight f({{kCaster, {10, 10}}, {kFoe, {24, 24}}});
    const uint32_t me = f.id(0);
    f.advance_to(me);
    CHECK(f.c->footprint_size(me) == 1);
    cast_point(f, kInk, {10, 10});
    REQUIRE(f.count(EventKind::ZoneCreated) == 1);
    const auto expect = sphere_from_footprint({10, 10}, 1, 1);   // 5 ft = 1 tile past the 1x1
    const auto live = f.c->zone_tiles(f.c->state().zones.at(0));
    CHECK(live == expect);
    const auto drawn = overlay_of(*f.c);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].content_id == kInk);
    CHECK(drawn[0].tiles == live);
    CHECK(iso2d::zone_look_for(drawn[0].content_id)->kind == iso2d::ZoneKind::InkCloud);

    // An edge tile gets the Fog Cloud fill and soft rim, and that heavy look replaces the generic haze.
    const Vec2i edge = expect.front();   // (9, 9), a corner
    CHECK(iso2d::zone_tile_is_edge(expect, edge));
    CHECK(sprites_at(drawn[0], edge, true) == 3);
    const Vec2i inside = {10, 10};
    CHECK_FALSE(iso2d::zone_tile_is_edge(expect, inside));
    CHECK(sprites_at(drawn[0], inside, true) == 2);

    REQUIRE(f.step({11, 10}).ok);
    CHECK(f.c->pos(me) == Vec2i{11, 10});
    const auto after = overlay_of(*f.c);
    REQUIRE(zone_named(after, kInk));
    CHECK(zone_named(after, kInk)->tiles == expect);   // point anchor: the cloud did not follow

    const int round = f.c->state().round;
    for (int i = 0; i < 8 && !f.c->state().zones.empty(); ++i) f.end_turn();
    CHECK(f.c->state().round > round);
    CHECK(f.c->state().zones.empty());
    CHECK(f.count(EventKind::ZoneEnded) >= 1);
    CHECK(overlay_of(*f.c).empty());
}

TEST_CASE("monster zones: a 20 ft cloud on a 2x2 footprint is 4 tiles past every edge") {
    Fight f({{kLarge, {8, 8}}, {kFoe, {24, 24}}});
    const uint32_t me = f.id(0);
    f.advance_to(me);
    CHECK(f.c->footprint_size(me) == 2);
    CHECK(f.c->pos(me) == Vec2i{8, 8});
    cast_aura(f, kGiant);
    const auto expect = sphere_from_footprint({8, 8}, 2, 4);
    CHECK(expect.front() == Vec2i{4, 4});
    CHECK(expect.back() == Vec2i{13, 13});
    CHECK(expect.size() == 100);
    const auto live = f.c->zone_tiles(f.c->state().zones.at(0));
    CHECK(live == expect);
    const auto drawn = overlay_of(*f.c);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].content_id == kGiant);
    CHECK(drawn[0].tiles == live);
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{4, 8}) != drawn[0].tiles.end());
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{13, 8}) != drawn[0].tiles.end());
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{3, 8}) == drawn[0].tiles.end());
    CHECK(std::find(drawn[0].tiles.begin(), drawn[0].tiles.end(), Vec2i{14, 8}) == drawn[0].tiles.end());
    CHECK(sprites_at(drawn[0], {4, 4}, true) == 3);   // corner rim, heavy haze not stacked
    CHECK(sprites_at(drawn[0], {8, 8}, true) == 2);   // interior fill, no rim
}

TEST_CASE("monster zones: Darkness Aura follows its anchor and clears on ZoneEnded") {
    Fight f({{kCaster, {10, 10}}, {kFoe, {24, 24}}});
    const uint32_t me = f.id(0);
    f.advance_to(me);
    cast_aura(f, kAura);
    REQUIRE(f.count(EventKind::ZoneCreated) == 1);
    const auto before = sphere_from_footprint({10, 10}, 1, 3);   // 15 ft = 3 tiles past the 1x1
    const auto drawn = overlay_of(*f.c);
    REQUIRE(drawn.size() == 1);
    CHECK(drawn[0].content_id == kAura);
    CHECK(drawn[0].tiles == before);
    CHECK(drawn[0].tiles == f.c->zone_tiles(f.c->state().zones.at(0)));
    CHECK(iso2d::zone_look_for(kAura)->kind == iso2d::ZoneKind::DarknessAura);
    CHECK(sprites_at(drawn[0], before.front(), true) == 3);

    REQUIRE(f.step({11, 10}).ok);
    CHECK(f.c->pos(me) == Vec2i{11, 10});
    const auto moved = sphere_from_footprint({11, 10}, 1, 3);
    const auto followed = overlay_of(*f.c);
    REQUIRE(zone_named(followed, kAura));
    CHECK(zone_named(followed, kAura)->tiles == moved);
    CHECK(zone_named(followed, kAura)->tiles == f.c->zone_tiles(f.c->state().zones.at(0)));
    CHECK(std::find(moved.begin(), moved.end(), Vec2i{7, 10}) == moved.end());
    CHECK(std::find(moved.begin(), moved.end(), Vec2i{8, 10}) != moved.end());

    sim::Command drop;
    drop.request = {me, ActionKind::EndConcentration};
    const auto ended = f.settle(f.c->submit(drop));
    REQUIRE_MESSAGE(ended.ok, ended.error);
    CHECK(f.count(EventKind::ZoneEnded) >= 1);
    CHECK(f.c->state().zones.empty());
    CHECK(overlay_of(*f.c).empty());
    // The floor under the old aura draws no Darkness fill once the zone is gone.
    ZoneOverlayView gone = drawn[0];
    gone.tiles.clear();
    ViewModel vm;
    vm.tiles.push_back(TileView{before.front(), 0, 0, TileKind::Floor});
    CHECK(sprites_at(gone, before.front(), false) == 1);
}
