// Gust of Wind line overlay. Presentation only: ViewModel zone tiles, stored direction,
// caster footprint, and the spell's length and width. Combat fixtures copy those fields
// the same way Session::view does. Existing overlay goldens stay pinned: a fight with no
// Gust draws nothing extra.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "assets/pack_set.hpp"
#include "ecs/registry.hpp"
#include "gust_overlay.hpp"
#include "render_null/null_device.hpp"
#include "rules5e/spells.hpp"
#include "session.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "slice_view.hpp"
#include "world/chunk.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace slice;
using assets::Json;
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

#ifndef SLICE_EMPTY_EQUIP_KIT
#define SLICE_EMPTY_EQUIP_KIT ""
#endif

struct Frame {
    uint64_t hash = 0;
    uint32_t world = 0;
    std::vector<iso2d::PlacedSprite> placed;
};

Frame render_frame(const ViewModel& vm) {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    iso2d::Camera cam;
    const Vec2f c = view.tile_center_px(8.f, 8.f);
    cam.position = {c.x - 320.f, c.y - 180.f};
    cam.viewport_w = 640;
    cam.viewport_h = 360;
    REQUIRE(dev.begin_frame());
    view.prepare(vm, cam, 640, 360);
    auto& cl = dev.command_list();
    cl.begin_pass(render::TargetId{}, Color{0, 0, 0, 1});
    view.submit(cl);
    cl.end_pass();
    dev.end_frame();
    CHECK(dev.errors() == 0);
    return {frame_hash(dev.last_frame()), view.world_sprites(), view.world_placed()};
}

ViewModel floors(int x0, int y0, int x1, int y1) {
    ViewModel vm;
    vm.sim_live = true;
    vm.light.fog = false;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            vm.tiles.push_back(TileView{{x, y}, 0, 0, TileKind::Floor});
    return vm;
}

ZoneOverlayView gust_zone(std::vector<Vec2i> tiles, int dir_x, int dir_y, Vec2i owner = {4, 8}, int footprint = 1) {
    ZoneOverlayView z;
    z.zone_id = 1;
    z.content_id = kGustContentId;
    z.tiles = std::move(tiles);
    z.dir_x = int8_t(dir_x);
    z.dir_y = int8_t(dir_y);
    z.owner = 7;
    z.owner_tile = owner;
    z.owner_footprint = footprint;
    z.length_ft = 60;
    z.width_ft = 10;
    return z;
}

int fill_count(const std::vector<iso2d::PlacedSprite>& placed) {
    int n = 0;
    for (const auto& p : placed)
        if (p.key.layer == 0 && p.key.z == kGustFillZ && p.tint.a > 0.05f && p.tint.b > p.tint.r) ++n;
    return n;
}

int chevron_count(const std::vector<iso2d::PlacedSprite>& placed) {
    int n = 0;
    for (const auto& p : placed)
        if (p.key.layer == 0 && p.key.z == kGustChevronZ) ++n;
    return n;
}

void maybe_print_golden(const char* label, uint64_t h) {
    bool print = false;
#if defined(_MSC_VER)
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, "GUST_LINE_PRINT_GOLDEN") == 0 && buf) {
        print = buf[0] != '\0';
        std::free(buf);
    }
#else
    if (const char* v = std::getenv("GUST_LINE_PRINT_GOLDEN")) print = v[0] != '\0';
#endif
    if (print) std::printf("%s 0x%016llxull\n", label, (unsigned long long)h);
}

Json load_json(const std::string& rel) {
    std::ifstream f(std::string(SLICE_PACK_ROOT) + "/../" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

sim::ContentLibrary& gust_lib() {
    static sim::ContentLibrary lib = [] {
        const std::filesystem::path roots[] = {std::filesystem::path(SLICE_PACK_ROOT)};
        const std::string req[] = {SLICE_PACK};
        const assets::PackSet set = assets::PackSet::resolve(roots, req);
        REQUIRE(set.ok());
        sim::ContentLibrary loaded;
        REQUIRE(loaded.load(set).empty());
        Json caster = load_json("packs/sample.vertical_slice/characters/fighter_1.json");
        caster["$schema"] = "character@4";
        caster["id"] = "test.character.gust_caster";
        caster["hit_points"]["average"] = 80;
        caster["spellcasting"] = {{"ability", "int"}, {"caster_level", 5}, {"dc", 30},
                                  {"slots", {{"1", 2}, {"2", 3}, {"3", 2}}},
                                  {"spells", {"srd51.spell.gust_of_wind"}}};
        REQUIRE_FALSE(loaded.add(caster, "character"));
        Json weak = load_json("packs/srd51.core/monsters/goblin.json");
        weak["id"] = "test.monster.gust_weak";
        weak["hit_points"]["average"] = 40;
        weak["abilities"]["str"] = 1;
        REQUIRE_FALSE(loaded.add(weak, "monster"));
        Json large = load_json("packs/srd51.core/monsters/ogre.json");
        large["id"] = "test.monster.gust_large";
        large["hit_points"]["average"] = 80;
        large["spellcasting"] = {{"ability", "int"}, {"caster_level", 3}, {"dc", 30}, {"slots", {{"2", 3}}},
                                 {"spells", {"srd51.spell.gust_of_wind"}}};
        REQUIRE_FALSE(loaded.add(large, "monster"));
        Json huge = large;
        huge["id"] = "test.monster.gust_huge";
        huge["size"] = "huge";
        REQUIRE_FALSE(loaded.add(huge, "monster"));
        return loaded;
    }();
    return lib;
}

struct Spawn { std::string archetype; int x, y; };

world::Chunk arena(const std::vector<Spawn>& spawns, std::vector<Vec2i> walls = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : walls)
        c.layers[2][std::size_t(w.y * 32 + w.x)].flags = world::tile_flags::kBlocksSight | world::tile_flags::kBlocksMove;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].archetype, Vec2i{spawns[i].x, spawns[i].y},
                            world::spawn_stable_id(c.coord, uint32_t(i)), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::optional<sim::Combat> c;
    explicit Fight(std::vector<Spawn> spawns, std::vector<Vec2i> walls = {}, uint64_t seed = 3)
        : chunk(arena(spawns, walls)) {
        std::string err;
        c = sim::Combat::create(reg, chunk, gust_lib(), seed, &err);
        REQUIRE_MESSAGE(c, err);
    }
    sim::CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    sim::SubmitResult settle(sim::SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void advance_to(sim::CombatantId who) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != who; ++i) {
            sim::Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(settle(c->submit(e)).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    sim::SubmitResult cast_toward(Vec2i aim) {
        sim::Command q;
        q.request = {rules5e::current_actor(c->state()), ActionKind::CastSpell, rules5e::current_actor(c->state())};
        q.request.spell_id = rules5e::spell_id_of("srd51.spell.gust_of_wind");
        q.request.spell_level = 2;
        q.request.has_zone_dest = true;
        q.request.zone_x = aim.x;
        q.request.zone_y = aim.y;
        auto r = settle(c->submit(q));
        INFO(r.error);
        return r;
    }
    sim::SubmitResult redirect(Vec2i aim) {
        const rules5e::ActiveZone* z = gust();
        REQUIRE(z);
        sim::Command q;
        q.request = {id(0), ActionKind::CastSpell, id(0)};
        q.request.spell_id = rules5e::spell_id_of("srd51.spell.gust_of_wind");
        q.request.spell_level = z->slot_level;
        q.request.zone_move = z->zone_id;
        q.request.has_zone_dest = true;
        q.request.zone_x = aim.x;
        q.request.zone_y = aim.y;
        return settle(c->submit(q));
    }
    sim::SubmitResult end_conc() {
        sim::Command q;
        q.request = {id(0), ActionKind::EndConcentration, 0};
        return settle(c->submit(q));
    }
    const rules5e::ActiveZone* gust() const {
        const uint32_t id = rules5e::spell_id_of("srd51.spell.gust_of_wind");
        for (const auto& z : c->state().zones)
            if (z.spell_id == id) return &z;
        return nullptr;
    }
};

// Same fields Session::view copies. Read-only over Combat.
ZoneOverlayView copy_gust(const sim::Combat& c) {
    ZoneOverlayView o;
    const uint32_t spell = rules5e::spell_id_of("srd51.spell.gust_of_wind");
    for (const auto& z : c.state().zones) {
        if (z.spell_id != spell) continue;
        const rules5e::SpellDef* d = c.spell_def(z.spell_id);
        REQUIRE(d);
        o.zone_id = z.zone_id;
        o.spell_id = z.spell_id;
        o.content_id = d->content_id;
        o.tiles = c.zone_tiles(z);
        o.dir_x = z.dir_x;
        o.dir_y = z.dir_y;
        o.owner = z.owner;
        o.length_ft = d->zone.length_ft;
        o.width_ft = d->zone.width_ft;
        if (rules5e::find(c.state(), z.owner)) {
            o.owner_tile = c.pos(z.owner);
            o.owner_footprint = c.footprint_size(z.owner);
        }
        return o;
    }
    return o;
}

ViewModel view_from(const Fight& f, int x0 = 0, int y0 = 0, int x1 = 31, int y1 = 31) {
    ViewModel vm = floors(x0, y0, x1, y1);
    ZoneOverlayView g = copy_gust(*f.c);
    if (!g.tiles.empty()) vm.zones.push_back(std::move(g));
    for (const auto& cb : f.c->state().combatants) {
        ActorView a;
        a.id = cb.id;
        a.tile = f.c->pos(cb.id);
        a.footprint = f.c->footprint_size(cb.id);
        a.hp = cb.hp;
        a.hp_max = cb.hp_max;
        a.dead = cb.dead;
        vm.actors.push_back(a);
    }
    return vm;
}

bool has_tile(const std::vector<Vec2i>& tiles, Vec2i t) {
    return std::find(tiles.begin(), tiles.end(), t) != tiles.end();
}

} // namespace

TEST_CASE("gust line geom: stored ray, footprint along-distance, and inactive zones") {
    ZoneOverlayView off;
    CHECK_FALSE(gust_line_active(off));
    ZoneOverlayView z = gust_zone({{5, 8}, {6, 8}}, 1, 0);
    CHECK(gust_line_active(z));
    z.dir_x = 0;
    CHECK_FALSE(gust_line_active(z));
    CHECK(gust_along({4, 8}, {4, 8}, 1) == 0);
    CHECK(gust_along({7, 8}, {4, 8}, 1) == 3);
    CHECK(gust_along({8, 10}, {8, 10}, 2) == 0);
    CHECK(gust_along({11, 10}, {8, 10}, 2) == 2);
    CHECK(gust_lateral({7, 8}, {4, 8}, 1, 1, 0) < gust_lateral({7, 9}, {4, 8}, 1, 1, 0));
    CHECK(gust_lateral({7, 11}, {4, 8}, 1, 1, 1) <= gust_lateral({7, 10}, {4, 8}, 1, 1, 1));
}

TEST_CASE("gust line overlay: east strip, diagonal, clear restores the frame") {
    ViewModel bare = floors(0, 0, 20, 16);
    const Frame plain = render_frame(bare);

    ViewModel east = bare;
    std::vector<Vec2i> east_tiles;
    for (int x = 5; x <= 16; ++x) {
        east_tiles.push_back({x, 8});
        east_tiles.push_back({x, 9});
    }
    east.zones.push_back(gust_zone(east_tiles, 1, 0, {4, 8}));
    const Frame east_frame = render_frame(east);
    CHECK(east_frame.hash == render_frame(east).hash);
    CHECK(east_frame.hash != plain.hash);
    CHECK(east_frame.world > plain.world);
    CHECK(fill_count(east_frame.placed) > 0);
    CHECK(chevron_count(east_frame.placed) > 0);

    ViewModel diag = bare;
    std::vector<Vec2i> diag_tiles;
    for (int i = 1; i <= 8; ++i) {
        diag_tiles.push_back({4 + i, 8 + i});
        diag_tiles.push_back({5 + i, 8 + i});
    }
    diag.zones.push_back(gust_zone(diag_tiles, 1, 1, {4, 8}));
    const Frame diag_frame = render_frame(diag);
    CHECK(diag_frame.hash != plain.hash);
    CHECK(diag_frame.hash != east_frame.hash);
    CHECK(chevron_count(diag_frame.placed) > 0);

    ViewModel cleared = east;
    cleared.zones.clear();
    const Frame off = render_frame(cleared);
    CHECK(off.hash == plain.hash);
    CHECK(off.world == plain.world);
    CHECK(chevron_count(off.placed) == 0);
}

TEST_CASE("gust line overlay: walls, missing floors, and unseen tiles stay bare") {
    ViewModel vm = floors(0, 0, 16, 12);
    vm.tiles.push_back(TileView{{8, 8}, 2, 0, TileKind::Wall});
    std::vector<Vec2i> tiles{{5, 8}, {6, 8}, {7, 8}, {8, 8}, {9, 8}, {18, 8}};
    vm.zones.push_back(gust_zone(tiles, 1, 0, {4, 8}));
    const Frame f = render_frame(vm);
    CHECK(fill_count(f.placed) > 0);
    // Wall tile {8,8} and off-map tile {18,8} must not add gust sprites. The floor count
    // is the painted set: 5,6,7,9 on y=8.
    CHECK(fill_count(f.placed) >= 4);

    ViewModel fog = floors(0, 0, 12, 12);
    fog.light.present = true;
    fog.light.fog = true;
    LightChunkView ch;
    ch.has_fog = true;
    fog.light.chunks.push_back(ch);
    fog.zones.push_back(gust_zone({{5, 8}, {6, 8}}, 1, 0, {4, 8}));
    const Frame hidden = render_frame(fog);
    CHECK(chevron_count(hidden.placed) == 0);
}

TEST_CASE("gust line goldens: east, diagonal, and large caster frames stay pinned") {
    ViewModel east = floors(0, 0, 20, 16);
    std::vector<Vec2i> east_tiles;
    for (int x = 5; x <= 16; ++x) {
        east_tiles.push_back({x, 8});
        east_tiles.push_back({x, 9});
    }
    east.zones.push_back(gust_zone(east_tiles, 1, 0, {4, 8}));
    const Frame fe = render_frame(east);
    maybe_print_golden("east", fe.hash);

    ViewModel diag = floors(0, 0, 20, 16);
    std::vector<Vec2i> diag_tiles;
    for (int i = 1; i <= 8; ++i) {
        diag_tiles.push_back({4 + i, 8 + i});
        diag_tiles.push_back({5 + i, 8 + i});
    }
    diag.zones.push_back(gust_zone(diag_tiles, 1, 1, {4, 8}));
    const Frame fd = render_frame(diag);
    maybe_print_golden("diagonal", fd.hash);

    ViewModel large = floors(0, 0, 24, 16);
    std::vector<Vec2i> large_tiles;
    for (int x = 10; x <= 21; ++x) {
        large_tiles.push_back({x, 10});
        large_tiles.push_back({x, 11});
    }
    large.zones.push_back(gust_zone(large_tiles, 1, 0, {8, 10}, 2));
    const Frame fl = render_frame(large);
    maybe_print_golden("large", fl.hash);

    CHECK(fe.hash == 0xd7ae09f361514c63ull);
    CHECK(fd.hash == 0x168a304eb545a1e2ull);
    CHECK(fl.hash == 0x17c07f580db52b36ull);
}

TEST_CASE("gust line session view: no Gust leaves zones empty of the strip and view() does not move hashes") {
    Session::Options o{{SLICE_PACK_ROOT}, {SLICE_PACK}, 1, true};
    std::string err;
    auto s = Session::open(o, &err);
    REQUIRE_MESSAGE(s, err);
    const uint64_t h = s->combat_hash();
    const uint64_t lh = s->combat_log_hash();
    const ViewModel vm = s->view();
    for (const ZoneOverlayView& z : vm.zones) {
        CHECK(z.content_id != kGustContentId);
        CHECK(z.dir_x == 0);
        CHECK(z.dir_y == 0);
    }
    CHECK(s->combat_hash() == h);
    CHECK(s->combat_log_hash() == lh);
}

TEST_CASE("gust line combat copy: east, diagonal, wall clip, map edge, large caster, large target, redirect, concentration") {
    Fight east({{"test.character.gust_caster", 10, 10}, {"test.monster.gust_weak", 20, 20}});
    const uint64_t before = east.c->hash();
    east.advance_to(east.id(0));
    REQUIRE(east.cast_toward({16, 10}).ok);
    REQUIRE(east.gust());
    CHECK(east.gust()->dir_x == 1);
    CHECK(east.gust()->dir_y == 0);
    ZoneOverlayView eg = copy_gust(*east.c);
    CHECK(eg.content_id == kGustContentId);
    CHECK(eg.length_ft == 60);
    CHECK(eg.width_ft == 10);
    CHECK(eg.owner_footprint == 1);
    CHECK(has_tile(eg.tiles, {13, 10}));
    CHECK_FALSE(has_tile(eg.tiles, {10, 10}));
    ViewModel ev = view_from(east);
    const Frame ef = render_frame(ev);
    CHECK(fill_count(ef.placed) > 0);
    CHECK(chevron_count(ef.placed) > 0);
    const uint64_t after_view = east.c->hash();
    (void)view_from(east);
    CHECK(east.c->hash() == after_view);
    CHECK(before != after_view);

    Fight diag({{"test.character.gust_caster", 10, 10}, {"test.monster.gust_weak", 20, 20}});
    diag.advance_to(diag.id(0));
    REQUIRE(diag.cast_toward({16, 16}).ok);
    REQUIRE(diag.gust());
    CHECK(diag.gust()->dir_x == 1);
    CHECK(diag.gust()->dir_y == 1);
    ZoneOverlayView dg = copy_gust(*diag.c);
    CHECK(has_tile(dg.tiles, {13, 13}));
    CHECK(chevron_count(render_frame(view_from(diag)).placed) > 0);

    Fight wall({{"test.character.gust_caster", 10, 10}, {"test.monster.gust_weak", 20, 20}}, {{14, 10}, {14, 11}});
    wall.advance_to(wall.id(0));
    REQUIRE(wall.cast_toward({16, 10}).ok);
    ZoneOverlayView wg = copy_gust(*wall.c);
    CHECK(has_tile(wg.tiles, {13, 10}));
    CHECK_FALSE(has_tile(wg.tiles, {15, 10}));
    ViewModel wv = view_from(wall);
    for (auto& t : wv.tiles)
        if (t.tile.x == 14 && (t.tile.y == 10 || t.tile.y == 11)) t.kind = TileKind::Wall;
    CHECK(fill_count(render_frame(wv).placed) > 0);

    Fight edge({{"test.character.gust_caster", 28, 10}, {"test.monster.gust_weak", 4, 4}});
    edge.advance_to(edge.id(0));
    REQUIRE(edge.cast_toward({31, 10}).ok);
    ZoneOverlayView mg = copy_gust(*edge.c);
    CHECK(mg.dir_x == 1);
    ViewModel mv = view_from(edge);
    const Frame mf = render_frame(mv);
    CHECK(fill_count(mf.placed) > 0);
    CHECK(mf.hash == render_frame(mv).hash);

    Fight large({{"test.character.gust_caster", 2, 2}, {"test.monster.gust_large", 8, 10}, {"test.monster.gust_weak", 20, 20}});
    large.advance_to(large.id(1));
    REQUIRE(large.cast_toward({16, 10}).ok);
    REQUIRE(large.gust());
    CHECK(large.gust()->dir_x == 1);
    CHECK(large.c->footprint_size(large.id(1)) == 2);
    ZoneOverlayView lg = copy_gust(*large.c);
    CHECK(lg.owner_footprint == 2);
    CHECK_FALSE(has_tile(lg.tiles, {8, 10}));
    CHECK_FALSE(has_tile(lg.tiles, {9, 11}));
    CHECK(has_tile(lg.tiles, {12, 10}));
    CHECK(chevron_count(render_frame(view_from(large)).placed) > 0);

    Fight target({{"test.character.gust_caster", 4, 10}, {"test.monster.gust_large", 10, 10}});
    target.advance_to(target.id(0));
    REQUIRE(target.cast_toward({16, 10}).ok);
    ZoneOverlayView tg = copy_gust(*target.c);
    CHECK(has_tile(tg.tiles, {10, 10}));
    CHECK(has_tile(tg.tiles, {11, 10}));
    CHECK(target.c->footprint_size(target.id(1)) == 2);

    Fight huge({{"test.character.gust_caster", 4, 10}, {"test.monster.gust_huge", 10, 10}});
    huge.advance_to(huge.id(0));
    REQUIRE(huge.cast_toward({20, 10}).ok);
    ZoneOverlayView hg = copy_gust(*huge.c);
    CHECK(huge.c->footprint_size(huge.id(1)) == 3);
    CHECK(has_tile(hg.tiles, {10, 10}));
    CHECK(has_tile(hg.tiles, {12, 10}));

    Fight reaim({{"test.character.gust_caster", 10, 10}, {"test.monster.gust_weak", 20, 20}});
    reaim.advance_to(reaim.id(0));
    REQUIRE(reaim.cast_toward({16, 10}).ok);
    const Frame before_reaim = render_frame(view_from(reaim));
    REQUIRE(reaim.redirect({10, 16}).ok);
    REQUIRE(reaim.gust());
    CHECK(reaim.gust()->dir_x == 0);
    CHECK(reaim.gust()->dir_y == 1);
    ZoneOverlayView rg = copy_gust(*reaim.c);
    CHECK(rg.dir_y == 1);
    CHECK(has_tile(rg.tiles, {10, 13}));
    CHECK_FALSE(has_tile(rg.tiles, {13, 10}));
    const Frame after_reaim = render_frame(view_from(reaim));
    CHECK(after_reaim.hash != before_reaim.hash);
    CHECK(chevron_count(after_reaim.placed) > 0);

    Fight ender({{"test.character.gust_caster", 10, 10}, {"test.monster.gust_weak", 20, 20}});
    ender.advance_to(ender.id(0));
    REQUIRE(ender.cast_toward({16, 10}).ok);
    REQUIRE(ender.end_conc().ok);
    CHECK(ender.gust() == nullptr);
    ZoneOverlayView gone = copy_gust(*ender.c);
    CHECK(gone.tiles.empty());
    ViewModel endv = view_from(ender);
    CHECK(endv.zones.empty());
    CHECK(chevron_count(render_frame(endv).placed) == 0);
}
