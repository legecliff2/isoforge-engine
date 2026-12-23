// Enlarge/Reduce scale cue. Presentation only: ViewModel size_steps, live size, size_base,
// and footprint. Combat fixtures copy those fields the same way Session::view does.
// Existing overlay goldens stay pinned: size_steps 0 draws nothing extra.
#include <doctest/doctest.h>

#include <cmath>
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
#include "footprint_visuals.hpp"
#include "render_null/null_device.hpp"
#include "rules5e/spells.hpp"
#include "scale_cue.hpp"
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
using rules5e::Size;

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
    uint32_t ui = 0;
    std::vector<iso2d::PlacedSprite> placed;
};

Frame render_frame(const ViewModel& vm) {
    render::NullDevice dev;
    dev.set_hash_uploads(true);
    SliceView view(dev, SLICE_EMPTY_EQUIP_KIT);
    iso2d::Camera cam;
    const Vec2f c = view.tile_center_px(4.5f, 4.5f);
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
    return {frame_hash(dev.last_frame()), view.world_sprites(), view.ui_sprites(), view.world_placed()};
}

ViewModel floors_and_actor(int footprint, Vec2i tile = {4, 4}) {
    ViewModel vm;
    vm.sim_live = true;
    vm.light.fog = false;
    const int n = footprint < 1 ? 1 : footprint;
    for (int y = 0; y < n + 6; ++y)
        for (int x = 0; x < n + 6; ++x)
            vm.tiles.push_back(TileView{{x, y}, 0, 0, TileKind::Floor});
    ActorView a;
    a.id = 7;
    a.name = "OGRE";
    a.tile = tile;
    a.footprint = n;
    a.hp = a.hp_max = 20;
    a.body_size = n >= 4 ? BodySize::Gargantuan : n == 3 ? BodySize::Huge : n == 2 ? BodySize::Large : BodySize::Medium;
    a.size_base = a.body_size;
    vm.actors.push_back(a);
    return vm;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.05f; }

const iso2d::PlacedSprite* cue_ring(const std::vector<iso2d::PlacedSprite>& placed, uint32_t id, float want_w) {
    for (const auto& p : placed) {
        if (p.key.layer == 0 && p.key.z == kZScaleCue && p.key.entity_id == id && near(p.w, want_w)) return &p;
    }
    return nullptr;
}

int cue_ring_count(const std::vector<iso2d::PlacedSprite>& placed, uint32_t id, int footprint, int8_t steps) {
    if (steps == 0) return 0;
    const FootprintGeom fp = footprint_geom({0, 0}, footprint, 64.f, 32.f);
    const float want = scale_cue_ring(fp, steps).w;
    int n = 0;
    for (const auto& p : placed)
        if (p.key.layer == 0 && p.key.z == kZScaleCue && p.key.entity_id == id && near(p.w, want)) ++n;
    return n;
}

void maybe_print_golden(const char* label, uint64_t h) {
    bool print = false;
#if defined(_MSC_VER)
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, "SCALE_CUE_PRINT_GOLDEN") == 0 && buf) {
        print = buf[0] != '\0';
        std::free(buf);
    }
#else
    if (const char* v = std::getenv("SCALE_CUE_PRINT_GOLDEN")) print = v[0] != '\0';
#endif
    if (print) std::printf("%s 0x%016llxull\n", label, (unsigned long long)h);
}

Json load_json(const std::string& rel) {
    std::ifstream f(std::string(SLICE_PACK_ROOT) + "/../" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json sized(const std::string& size) {
    Json m = load_json("packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@3";
    m["id"] = "test.monster." + size;
    m["size"] = size;
    m["hit_points"]["average"] = 80;
    m["abilities"]["con"] = 1;
    return m;
}

sim::ContentLibrary& cue_lib() {
    static sim::ContentLibrary lib = [] {
        const std::filesystem::path roots[] = {std::filesystem::path(SLICE_PACK_ROOT)};
        const std::string req[] = {SLICE_PACK};
        const assets::PackSet set = assets::PackSet::resolve(roots, req);
        REQUIRE(set.ok());
        sim::ContentLibrary loaded;
        REQUIRE(loaded.load(set).empty());
        for (const char* s : {"tiny", "small", "medium", "large", "huge", "gargantuan"})
            REQUIRE_FALSE(loaded.add(sized(s), "monster"));
        Json caster = load_json("packs/srd51.core/characters/cleric_level_2.json");
        caster["id"] = "test.character.enlarge_caster";
        caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce"});
        caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
        REQUIRE_FALSE(loaded.add(caster, "character"));
        return loaded;
    }();
    return lib;
}

struct Spawn { std::string archetype; int x, y; std::string team; };

world::Chunk arena(const std::vector<Spawn>& spawns, std::vector<Vec2i> walls = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : walls) c.layers[2][std::size_t(w.y * 32 + w.x)].flags = world::tile_flags::kBlocksMove;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].archetype, Vec2i{spawns[i].x, spawns[i].y},
                            world::spawn_stable_id(c.coord, uint32_t(i)),
                            std::string("{\"team\":\"") + spawns[i].team + "\"}"});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::optional<sim::Combat> c;
    explicit Fight(std::vector<Spawn> spawns, std::vector<Vec2i> walls = {}, uint64_t seed = 11)
        : chunk(arena(spawns, walls)) {
        std::string err;
        c = sim::Combat::create(reg, chunk, cue_lib(), seed, &err);
        REQUIRE_MESSAGE(c, err);
    }
    sim::CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    const rules5e::Combatant& who(std::size_t i) const {
        for (const auto& k : c->state().combatants)
            if (k.id == id(i)) return k;
        FAIL("missing");
        return c->state().combatants.front();
    }
    sim::SubmitResult settle(sim::SubmitResult r) {
        while (r.needs) r = c->decide({r.needs->window_seq, false, 0});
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
    sim::SubmitResult cast(std::size_t target, uint8_t choice) {
        sim::Command q;
        q.request = {id(0), ActionKind::CastSpell, id(target)};
        q.request.spell_id = rules5e::spell_id_of("srd51.spell.enlarge_reduce");
        q.request.spell_level = 2;
        q.request.targets = {id(target)};
        q.request.size_choice = choice;
        q.request.target_willing = true;
        return settle(c->submit(q));
    }
    sim::SubmitResult end_conc() {
        sim::Command q;
        q.request = {id(0), ActionKind::EndConcentration, 0};
        return settle(c->submit(q));
    }
};

BodySize body_size_from(uint8_t raw) { return static_cast<BodySize>(raw); }

// Same fields Session::view copies. Read-only over Combat.
ActorView copy_actor(const sim::Combat& c, const rules5e::Combatant& cb) {
    ActorView a;
    a.id = cb.id;
    a.tile = c.pos(cb.id);
    a.footprint = c.footprint_size(cb.id);
    a.hp = cb.hp;
    a.hp_max = cb.hp_max;
    a.body_size = body_size_from(static_cast<uint8_t>(cb.size));
    a.size_steps = cb.size_steps;
    a.size_base = body_size_from(static_cast<uint8_t>(cb.size_base));
    a.dead = cb.dead;
    return a;
}

ViewModel view_from(const Fight& f) {
    ViewModel vm;
    vm.sim_live = true;
    vm.light.fog = false;
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x)
            vm.tiles.push_back(TileView{{x, y}, 0, 0, TileKind::Floor});
    for (const auto& cb : f.c->state().combatants) vm.actors.push_back(copy_actor(*f.c, cb));
    return vm;
}

} // namespace

TEST_CASE("scale cue geom: enlarge grows the live footprint ring; reduce shrinks it") {
    for (int n : {1, 2, 3, 4}) {
        CAPTURE(n);
        const FootprintGeom fp = footprint_geom({3, 5}, n, 64.f, 32.f);
        const ScaleCueRing up = scale_cue_ring(fp, 1);
        const ScaleCueRing down = scale_cue_ring(fp, -1);
        const ScaleCueRing off = scale_cue_ring(fp, 0);
        CHECK(up.w == fp.ring_w * kScaleCueEnlarge);
        CHECK(up.h == fp.ring_h * kScaleCueEnlarge);
        CHECK(down.w == fp.ring_w * kScaleCueReduce);
        CHECK(down.h == fp.ring_h * kScaleCueReduce);
        CHECK(off.w == fp.ring_w);
        CHECK(up.w > fp.ring_w);
        CHECK(down.w < fp.ring_w);
        CHECK(fp.ring_w == 64.f * float(n));
        CHECK(fp.ring_h == 32.f * float(n));
    }
}

TEST_CASE("scale cue badge: live size, base>live, and clamps") {
    ActorView a;
    CHECK(scale_cue_badge(a).empty());
    a.size_steps = 1;
    a.size_base = BodySize::Medium;
    a.body_size = BodySize::Large;
    CHECK(scale_cue_badge(a) == "ENL MED>LRG");
    a.body_size = BodySize::Medium;   // no-room fit
    CHECK(scale_cue_badge(a) == "ENL MED");
    a.size_base = BodySize::Gargantuan;
    a.body_size = BodySize::Gargantuan;
    CHECK(scale_cue_badge(a) == "ENL GAR");
    a.size_steps = -1;
    a.size_base = BodySize::Tiny;
    a.body_size = BodySize::Tiny;
    CHECK(scale_cue_badge(a) == "RED TINY");
    a.size_base = BodySize::Large;
    a.body_size = BodySize::Medium;
    CHECK(scale_cue_badge(a) == "RED LRG>MED");
}

TEST_CASE("scale cue overlay: enlarge on 1x1, 2x2 and 4x4; reduce; clear restores the frame") {
    auto check_side = [](int n) {
        CAPTURE(n);
        ViewModel bare = floors_and_actor(n);
        const Frame plain = render_frame(bare);

        ViewModel up = bare;
        up.actors[0].size_steps = 1;
        const Frame enlarged = render_frame(up);
        CHECK(enlarged.hash == render_frame(up).hash);
        CHECK(enlarged.hash != plain.hash);
        CHECK(enlarged.world == plain.world + 1);
        CHECK(enlarged.ui > plain.ui);
        const FootprintGeom fp = footprint_geom(bare.actors[0].tile, n, 64.f, 32.f);
        const ScaleCueRing want = scale_cue_ring(fp, 1);
        REQUIRE(cue_ring(enlarged.placed, 7, want.w));
        CHECK(cue_ring(enlarged.placed, 7, want.w)->h == doctest::Approx(want.h));

        ViewModel down = bare;
        down.actors[0].size_steps = -1;
        const Frame reduced = render_frame(down);
        CHECK(reduced.hash != plain.hash);
        CHECK(reduced.hash != enlarged.hash);
        CHECK(reduced.world == plain.world + 1);
        const ScaleCueRing small = scale_cue_ring(fp, -1);
        REQUIRE(cue_ring(reduced.placed, 7, small.w));
        CHECK(cue_ring(reduced.placed, 7, small.w)->w == doctest::Approx(small.w));

        ViewModel cleared = up;
        cleared.actors[0].size_steps = 0;
        const Frame off = render_frame(cleared);
        CHECK(off.hash == plain.hash);
        CHECK(off.world == plain.world);
        CHECK(cue_ring_count(off.placed, 7, n, 0) == 0);
    };
    check_side(1);
    check_side(2);
    check_side(4);
}

TEST_CASE("scale cue overlay: dead actors draw no cue") {
    ViewModel vm = floors_and_actor(2);
    vm.actors[0].size_steps = 1;
    vm.actors[0].dead = true;
    const Frame dead = render_frame(vm);
    CHECK(cue_ring_count(dead.placed, 7, 2, 1) == 0);
}

TEST_CASE("scale cue goldens: enlarge and reduce frames stay pinned") {
    ViewModel up = floors_and_actor(2);
    up.actors[0].size_steps = 1;
    up.actors[0].size_base = BodySize::Medium;
    up.actors[0].body_size = BodySize::Large;
    const Frame fo = render_frame(up);
    maybe_print_golden("enlarge", fo.hash);

    ViewModel down = floors_and_actor(1);
    down.actors[0].size_steps = -1;
    down.actors[0].size_base = BodySize::Medium;
    down.actors[0].body_size = BodySize::Small;
    const Frame fr = render_frame(down);
    maybe_print_golden("reduce", fr.hash);

    ViewModel gar = floors_and_actor(4);
    gar.actors[0].size_steps = 1;
    gar.actors[0].size_base = BodySize::Gargantuan;
    gar.actors[0].body_size = BodySize::Gargantuan;
    const Frame fg = render_frame(gar);
    maybe_print_golden("gargantuan-enlarge", fg.hash);

    CHECK(fo.hash == 0xfd93a9da7efcb582ull);
    CHECK(fr.hash == 0x9c0595cee7ce8f61ull);
    CHECK(fg.hash == 0x0d6bfd5fb13f844eull);
}

TEST_CASE("scale cue session view: size_steps defaults to 0 and view() does not move Combat hashes") {
    Session::Options o{{SLICE_PACK_ROOT}, {SLICE_PACK}, 1, true};
    std::string err;
    auto s = Session::open(o, &err);
    REQUIRE_MESSAGE(s, err);
    const uint64_t h = s->combat_hash();
    const uint64_t lh = s->combat_log_hash();
    const ViewModel vm = s->view();
    REQUIRE_FALSE(vm.actors.empty());
    for (const ActorView& a : vm.actors) {
        CHECK(a.size_steps == 0);
        CHECK(a.size_base == BodySize::Medium);
    }
    CHECK(s->combat_hash() == h);
    CHECK(s->combat_log_hash() == lh);
}

TEST_CASE("scale cue combat copy: enlarge, reduce, clamps, no-room, and concentration end") {
    Fight up({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "monsters"}});
    const uint64_t before = up.c->hash();
    up.advance_to(up.id(0));
    REQUIRE(up.cast(1, 1).ok);
    CHECK(up.who(1).size == Size::Large);
    CHECK(up.who(1).size_steps == 1);
    CHECK(up.c->footprint_size(up.id(1)) == 2);
    ViewModel grown = view_from(up);
    const ActorView* g = nullptr;
    for (const ActorView& a : grown.actors)
        if (a.id == up.id(1)) g = &a;
    REQUIRE(g);
    CHECK(g->size_steps == 1);
    CHECK(g->body_size == BodySize::Large);
    CHECK(g->size_base == BodySize::Medium);
    CHECK(g->footprint == 2);
    CHECK(scale_cue_badge(*g) == "ENL MED>LRG");
    const Frame gf = render_frame(grown);
    CHECK(cue_ring_count(gf.placed, up.id(1), 2, 1) == 1);
    const uint64_t after_view = up.c->hash();
    (void)view_from(up);
    CHECK(up.c->hash() == after_view);
    CHECK(before != after_view);

    Fight down({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "monsters"}});
    down.advance_to(down.id(0));
    REQUIRE(down.cast(1, 2).ok);
    CHECK(down.who(1).size_steps == -1);
    CHECK(down.c->footprint_size(down.id(1)) == 1);
    ViewModel shrunk = view_from(down);
    const ActorView* r = nullptr;
    for (const ActorView& a : shrunk.actors)
        if (a.id == down.id(1)) r = &a;
    REQUIRE(r);
    CHECK(scale_cue_badge(*r) == "RED MED>SM");
    CHECK(cue_ring_count(render_frame(shrunk).placed, down.id(1), 1, -1) == 1);

    Fight tiny({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.tiny", 6, 6, "monsters"}});
    tiny.advance_to(tiny.id(0));
    REQUIRE(tiny.cast(1, 2).ok);
    CHECK(tiny.who(1).size == Size::Tiny);
    CHECK(tiny.who(1).size_steps == -1);
    ViewModel tv = view_from(tiny);
    const ActorView* t = nullptr;
    for (const ActorView& a : tv.actors)
        if (a.id == tiny.id(1)) t = &a;
    REQUIRE(t);
    CHECK(t->footprint == 1);
    CHECK(scale_cue_badge(*t) == "RED TINY");
    CHECK(cue_ring_count(render_frame(tv).placed, tiny.id(1), 1, -1) == 1);

    Fight gar({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.gargantuan", 8, 8, "monsters"}});
    gar.advance_to(gar.id(0));
    REQUIRE(gar.cast(1, 1).ok);
    CHECK(gar.who(1).size == Size::Gargantuan);
    CHECK(gar.who(1).size_steps == 1);
    CHECK(gar.c->footprint_size(gar.id(1)) == 4);
    ViewModel gv = view_from(gar);
    const ActorView* gg = nullptr;
    for (const ActorView& a : gv.actors)
        if (a.id == gar.id(1)) gg = &a;
    REQUIRE(gg);
    CHECK(gg->footprint == 4);
    CHECK(scale_cue_badge(*gg) == "ENL GAR");
    const Frame g4 = render_frame(gv);
    const FootprintGeom gfp = footprint_geom(gg->tile, 4, 64.f, 32.f);
    REQUIRE(cue_ring(g4.placed, gar.id(1), scale_cue_ring(gfp, 1).w));
    CHECK(cue_ring(g4.placed, gar.id(1), scale_cue_ring(gfp, 1).w)->w == doctest::Approx(scale_cue_ring(gfp, 1).w));

    std::vector<Vec2i> box;
    for (int y = 5; y <= 7; ++y)
        for (int x = 5; x <= 7; ++x)
            if (!(x == 6 && y == 6)) box.push_back({x, y});
    Fight wall({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "monsters"}}, box);
    wall.advance_to(wall.id(0));
    REQUIRE(wall.cast(1, 1).ok);
    CHECK(wall.who(1).size == Size::Medium);
    CHECK(wall.who(1).size_steps == 1);
    CHECK(wall.c->footprint_size(wall.id(1)) == 1);
    ViewModel wv = view_from(wall);
    const ActorView* w = nullptr;
    for (const ActorView& a : wv.actors)
        if (a.id == wall.id(1)) w = &a;
    REQUIRE(w);
    CHECK(scale_cue_badge(*w) == "ENL MED");
    CHECK(cue_ring_count(render_frame(wv).placed, wall.id(1), 1, 1) == 1);

    Fight ender({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "monsters"}});
    ender.advance_to(ender.id(0));
    REQUIRE(ender.cast(1, 1).ok);
    REQUIRE(ender.end_conc().ok);
    CHECK(ender.who(1).size_steps == 0);
    CHECK(ender.who(1).size == Size::Medium);
    ViewModel ev = view_from(ender);
    const ActorView* e = nullptr;
    for (const ActorView& a : ev.actors)
        if (a.id == ender.id(1)) e = &a;
    REQUIRE(e);
    CHECK(e->size_steps == 0);
    CHECK(e->footprint == 1);
    CHECK(scale_cue_badge(*e).empty());
    CHECK(cue_ring_count(render_frame(ev).placed, ender.id(1), 1, 0) == 0);
}
