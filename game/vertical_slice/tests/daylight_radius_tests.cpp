// Daylight light-radius overlay. Presentation only: LightView sources, packed samples, and fog.
// Combat fixtures copy the same LightFrame sources Session::view copies. Existing overlay goldens
// stay pinned: a view with no Daylight source draws nothing extra.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "assets/pack_set.hpp"
#include "daylight_radius.hpp"
#include "ecs/registry.hpp"
#include "footprint_visuals.hpp"
#include "iso2d/light_map.hpp"
#include "render_null/null_device.hpp"
#include "rules5e/spells.hpp"
#include "session.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/light.hpp"
#include "sim/light_driver.hpp"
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
    const Vec2f c = view.tile_center_px(8.5f, 8.5f);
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

void maybe_print_golden(const char* label, uint64_t h) {
    bool print = false;
#if defined(_MSC_VER)
    char* buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, "DAYLIGHT_RADIUS_PRINT_GOLDEN") == 0 && buf) {
        print = buf[0] != '\0';
        std::free(buf);
    }
#else
    if (const char* v = std::getenv("DAYLIGHT_RADIUS_PRINT_GOLDEN")) print = v[0] != '\0';
#endif
    if (print) std::printf("%s 0x%016llxull\n", label, (unsigned long long)h);
}

ViewModel floor_map(int n = 17) {
    ViewModel vm;
    vm.sim_live = true;
    vm.light.present = true;
    vm.light.fog = false;
    vm.light.frame = 1;
    LightChunkView ch;
    ch.has_fog = false;
    vm.light.chunks.push_back(ch);
    vm.light.added.push_back({0, 0, 0});
    vm.light.dirty.push_back({{0, 0, 0}, RectI{0, 0, 32, 32}});
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            vm.tiles.push_back(TileView{{x, y}, 0, 0, TileKind::Floor});
    return vm;
}

LightSourceView daylight_at(Vec2i tile, uint16_t bright_ft = 10, uint16_t dim_ft = 10) {
    LightSourceView s;
    s.attached = true;
    s.index = kDaylightLightIdBase + 1;
    s.tile = tile;
    s.bright_ft = bright_ft;
    s.dim_ft = dim_ft;
    s.lit = true;
    s.magical = true;
    s.sunlight = false;
    s.preset = std::string(kDaylightLightPreset);
    return s;
}

void paint_samples(ViewModel& vm, const LightSourceView& src) {
    LightChunkView& ch = vm.light.chunks[0];
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            const DaylightBand band = daylight_band(src, {x, y});
            iso2d::LightLevel lvl = iso2d::LightLevel::Dark;
            if (band == DaylightBand::Bright) lvl = iso2d::LightLevel::Bright;
            else if (band == DaylightBand::Dim) lvl = iso2d::LightLevel::Dim;
            ch.samples[std::size_t(y * 32 + x)] = iso2d::pack_light(lvl, 0);
        }
}

int ring_count_w(const std::vector<iso2d::PlacedSprite>& placed, float want_w) {
    int n = 0;
    for (const auto& p : placed)
        if (p.key.layer == 0 && p.key.z == kDaylightRingZ && std::fabs(p.w - want_w) < 0.05f) ++n;
    return n;
}

bool tint_near(Color a, Color b) {
    return std::fabs(a.r - b.r) < 0.01f && std::fabs(a.g - b.g) < 0.01f && std::fabs(a.b - b.b) < 0.01f &&
           std::fabs(a.a - b.a) < 0.01f;
}

uint32_t tile_key(Vec2i t) { return uint32_t(t.y * 32 + t.x); }

bool fill_on(const std::vector<iso2d::PlacedSprite>& placed, Vec2i t, DaylightBand band) {
    const Color want = daylight_fill_tint(band);
    for (const auto& p : placed)
        if (p.key.layer == 0 && p.key.z == kDaylightFillZ && p.key.entity_id == tile_key(t) && tint_near(p.tint, want))
            return true;
    return false;
}

bool any_fill_on(const std::vector<iso2d::PlacedSprite>& placed, Vec2i t) {
    return fill_on(placed, t, DaylightBand::Bright) || fill_on(placed, t, DaylightBand::Dim);
}

bool rim_on(const std::vector<iso2d::PlacedSprite>& placed, Vec2i t, DaylightBand band) {
    const Color want = daylight_rim_tint(band);
    for (const auto& p : placed)
        if (p.key.layer == 0 && p.key.z == kDaylightRimZ && p.key.entity_id == tile_key(t) && tint_near(p.tint, want))
            return true;
    return false;
}

int daylight_mark_count(const std::vector<iso2d::PlacedSprite>& placed) {
    int n = 0;
    for (const auto& p : placed)
        if (p.key.layer == 0 && (p.key.z == kDaylightFillZ || p.key.z == kDaylightRimZ || p.key.z == kDaylightRingZ)) ++n;
    return n;
}

void mark_seen(LightChunkView& ch, Vec2i t) {
    const int bit = t.y * 32 + t.x;
    ch.seen_now[std::size_t(bit / 64)] |= 1ull << (bit % 64);
    ch.explored[std::size_t(bit / 64)] |= 1ull << (bit % 64);
}

bool magical_dark_at(const LightView& L, Vec2i t) {
    const LightChunkView* c = L.chunk_of_tile(t);
    REQUIRE(c);
    return (c->samples[std::size_t((t.y - c->cy * 32) * 32 + (t.x - c->cx * 32))] & iso2d::light_bits::kMagicalDark) != 0;
}

iso2d::LightLevel published_level(const LightView& L, Vec2i t) {
    const LightChunkView* c = L.chunk_of_tile(t);
    REQUIRE(c);
    const int lx = t.x - c->cx * 32, ly = t.y - c->cy * 32;
    return iso2d::light_level(c->samples[std::size_t(ly * 32 + lx)]);
}

Json load_json_under_content(const std::string& rel) {
    std::ifstream f(std::string(SLICE_PACK_ROOT) + "/../" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json load_json_under_root(const std::string& rel) {
    std::ifstream f(std::string(SLICE_PACK_ROOT) + "/../../" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

sim::ContentLibrary& day_lib() {
    static sim::ContentLibrary lib = [] {
        sim::ContentLibrary loaded;
        auto day = loaded.add_spell(load_json_under_root("tests/validate/fixtures/phase3_daylight/daylight.json"));
        INFO(day.value_or(""));
        REQUIRE_FALSE(day);
        auto dark = loaded.add_spell(load_json_under_content("packs/srd51.core/spells/darkness.json"));
        INFO(dark.value_or(""));
        REQUIRE_FALSE(dark);
        Json c = load_json_under_content("packs/srd51.core/characters/cleric_level_2.json");
        c["$schema"] = "character@5";
        c["id"] = "test.dl.caster";
        c["hit_points"]["average"] = 200;
        c["spellcasting"]["caster_level"] = 7;
        c["spellcasting"]["slots"] = {{"1", 4}, {"2", 3}, {"3", 3}, {"4", 1}};
        c["spellcasting"]["spells"] = Json::array({"srd51.spell.daylight", "srd51.spell.darkness"});
        REQUIRE_FALSE(loaded.add(c, "character"));
        Json g = load_json_under_content("packs/srd51.core/monsters/goblin.json");
        g["id"] = "test.dl.gob";
        g["hit_points"]["average"] = 400;
        REQUIRE_FALSE(loaded.add(g, "monster"));
        Json large = g;
        large["id"] = "test.dl.large";
        large["size"] = "large";
        REQUIRE_FALSE(loaded.add(large, "monster"));
        Json huge = g;
        huge["id"] = "test.dl.huge";
        huge["size"] = "huge";
        REQUIRE_FALSE(loaded.add(huge, "monster"));
        Json gar = g;
        gar["id"] = "test.dl.gar";
        gar["size"] = "gargantuan";
        REQUIRE_FALSE(loaded.add(gar, "monster"));
        return loaded;
    }();
    return lib;
}

world::Chunk arena(std::string foe = "test.dl.gob", Vec2i foe_at = {14, 14}, int wall_x = -1) {
    world::Chunk c{};
    c.coord = {0, 0, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    if (wall_x >= 0) {
        for (int y = 0; y < 32; ++y)
            c.layers[2][std::size_t(y * 32 + wall_x)].flags =
                world::tile_flags::kBlocksSight | world::tile_flags::kBlocksMove;
    }
    c.spawns.push_back({"test.dl.caster", {2, 2}, world::spawn_stable_id(c.coord, 0), ""});
    c.spawns.push_back({std::move(foe), foe_at, world::spawn_stable_id(c.coord, 1), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::unique_ptr<sim::LightDriver> driver;
    std::optional<sim::Combat> c;
    explicit Fight(std::string foe = "test.dl.gob", Vec2i foe_at = {14, 14}, uint64_t seed = 1, int wall_x = -1,
                   sim::Ambient ambient = {})
        : chunk(arena(std::move(foe), foe_at, wall_x)) {
        sim::LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = ambient;
        driver = std::make_unique<sim::LightDriver>(std::move(in));
        std::string err;
        c = sim::Combat::create(reg, chunk, day_lib(), seed, &err);
        REQUIRE_MESSAGE(c, err);
        c->attach_light_driver(driver.get());
    }
    sim::CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    sim::SubmitResult settle(sim::SubmitResult r) {
        while (r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void end_turn() {
        sim::Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(settle(c->submit(e)).ok);
    }
    void advance_to(sim::CombatantId who) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != who; ++i) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    void next_turn(sim::CombatantId who) {
        end_turn();
        advance_to(who);
    }
    sim::SubmitResult cast_at(const char* sp, uint8_t level, Vec2i t) {
        sim::Command q;
        q.request = {rules5e::current_actor(c->state()), ActionKind::CastSpell, rules5e::current_actor(c->state())};
        q.request.spell_id = rules5e::spell_id_of(sp);
        q.request.spell_level = level;
        q.request.has_zone_dest = true;
        q.request.zone_x = t.x;
        q.request.zone_y = t.y;
        auto r = settle(c->submit(q));
        INFO(r.error);
        return r;
    }
};

void copy_light_frame(const sim::LightFrame& f, LightView& L) {
    L = {};
    L.present = true;
    L.frame = f.step;
    L.fog = false;
    for (const sim::ChunkLightMap& m : f.chunks) {
        LightChunkView c;
        c.cx = m.coord.x;
        c.cy = m.coord.y;
        c.level = m.coord.level;
        for (size_t i = 0; i < m.samples.size(); ++i)
            c.samples[i] = uint8_t((uint8_t(m.samples[i].level) & 3u) | ((m.samples[i].flags & 0x0Fu) << 2));
        L.chunks.push_back(c);
    }
    for (const sim::LightSource& s : f.sources) {
        LightSourceView v;
        v.attached = s.id.kind == sim::LightKind::Attached;
        v.cx = s.id.cx;
        v.cy = s.id.cy;
        v.level = s.id.level;
        v.index = s.id.index;
        v.tile = s.tile;
        v.carrier = s.carrier == sim::Carrier::Creature ? 1 : s.carrier == sim::Carrier::Item ? 2 : 0;
        v.carrier_id = s.carrier_id;
        v.bright_ft = s.bright_ft;
        v.dim_ft = s.dim_ft;
        v.lit = s.lit;
        v.magical = (s.flags & sim::light_src::kMagical) != 0;
        v.sunlight = (s.flags & sim::light_src::kSunlight) != 0;
        v.preset = s.preset;
        L.sources.push_back(std::move(v));
    }
}

ViewModel view_from(Fight& f) {
    ViewModel vm;
    vm.sim_live = true;
    vm.light.fog = false;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            vm.tiles.push_back(TileView{{x, y}, 0, 0, TileKind::Floor});
    for (const auto& cb : f.c->state().combatants) {
        ActorView a;
        a.id = cb.id;
        a.tile = f.c->pos(cb.id);
        a.footprint = f.c->footprint_size(cb.id);
        a.hp = cb.hp;
        a.hp_max = cb.hp_max;
        vm.actors.push_back(a);
    }
    auto fr = f.driver->latest();
    REQUIRE(fr);
    copy_light_frame(*fr, vm.light);
    vm.light.added.push_back({0, 0, 0});
    vm.light.dirty.push_back({{0, 0, 0}, RectI{0, 0, 32, 32}});
    return vm;
}

const LightSourceView* daylight_in(const LightView& L) {
    for (const LightSourceView& s : L.sources)
        if (daylight_source(s)) return &s;
    return nullptr;
}

} // namespace

TEST_CASE("daylight radius geom: Chebyshev bright and dim bands match published feet") {
    LightSourceView s = daylight_at({8, 8}, 60, 60);
    CHECK(daylight_bright_tiles(s) == 12);
    CHECK(daylight_dim_outer_tiles(s) == 24);
    CHECK(daylight_band(s, {8, 8}) == DaylightBand::Bright);
    CHECK(daylight_band(s, {8, 20}) == DaylightBand::Bright);   // 12 tiles = 60 ft
    CHECK(daylight_band(s, {8, 21}) == DaylightBand::Dim);      // 13 tiles
    CHECK(daylight_band(s, {8, 32}) == DaylightBand::Dim);      // 24 tiles = 120 ft
    CHECK(daylight_band(s, {8, 33}) == DaylightBand::None);
    CHECK(daylight_band_edge(s, {8, 20}, DaylightBand::Bright));
    CHECK(daylight_band_edge(s, {8, 32}, DaylightBand::Dim));
    CHECK_FALSE(daylight_source(LightSourceView{}));
    LightSourceView torch = daylight_at({1, 1}, 20, 20);
    torch.preset = "srd51.core.light.torch";
    torch.index = 1;
    CHECK_FALSE(daylight_source(torch));

    LightSourceView ranged = daylight_at({1, 1}, 20, 20);
    ranged.index = kDaylightLightIdBase + 3;
    ranged.preset = "srd51.core.light.torch";
    CHECK_FALSE(daylight_source(ranged));
    ranged.preset.clear();
    CHECK(daylight_source(ranged));
}

TEST_CASE("daylight radius overlay: bright and dim rings draw; clearing the source restores the frame") {
    ViewModel bare = floor_map();
    const Frame plain = render_frame(bare);

    ViewModel lit = bare;
    LightSourceView src = daylight_at({8, 8}, 10, 10);
    paint_samples(lit, src);
    lit.light.sources.push_back(src);
    const Frame on = render_frame(lit);
    CHECK(on.hash == render_frame(lit).hash);
    CHECK(on.hash != plain.hash);
    CHECK(on.world > plain.world);
    const float bright_w = 64.f * float(2 * daylight_bright_tiles(src) + 1);
    const float dim_w = 64.f * float(2 * daylight_dim_outer_tiles(src) + 1);
    CHECK(ring_count_w(on.placed, bright_w) == 1);
    CHECK(ring_count_w(on.placed, dim_w) == 1);

    ViewModel moved = lit;
    moved.light.sources[0].tile = {9, 8};
    paint_samples(moved, moved.light.sources[0]);
    const Frame shifted = render_frame(moved);
    CHECK(shifted.hash != on.hash);
    CHECK(ring_count_w(shifted.placed, bright_w) == 1);

    CHECK(fill_on(on.placed, {8, 8}, DaylightBand::Bright));
    CHECK(fill_on(on.placed, {8, 11}, DaylightBand::Dim));   // bright 2 tiles, dim outer 4
    CHECK(rim_on(on.placed, {8, 10}, DaylightBand::Bright));
    CHECK(rim_on(on.placed, {8, 12}, DaylightBand::Dim));
    CHECK(daylight_mark_count(plain.placed) == 0);
}

TEST_CASE("daylight radius overlay: magical darkness keeps the dark tile; unseen tiles stay bare") {
    ViewModel vm = floor_map();
    LightSourceView src = daylight_at({8, 8}, 10, 10);
    paint_samples(vm, src);
    vm.light.chunks[0].samples[std::size_t(8 * 32 + 8)] =
        iso2d::pack_light(iso2d::LightLevel::Dark, 1);   // sim kMagicalDark
    vm.light.sources.push_back(src);
    const Frame dark = render_frame(vm);
    CHECK_FALSE(any_fill_on(dark.placed, {8, 8}));
    CHECK(fill_on(dark.placed, {9, 8}, DaylightBand::Bright));
    CHECK(fill_on(dark.placed, {8, 11}, DaylightBand::Dim));
    CHECK(ring_count_w(dark.placed, 64.f * float(2 * daylight_bright_tiles(src) + 1)) == 1);
    CHECK(ring_count_w(dark.placed, 64.f * float(2 * daylight_dim_outer_tiles(src) + 1)) == 1);

    ViewModel fogged = vm;
    fogged.light.fog = true;
    fogged.light.chunks[0].has_fog = true;
    mark_seen(fogged.light.chunks[0], {9, 8});
    mark_seen(fogged.light.chunks[0], {8, 11});
    const Frame partial = render_frame(fogged);
    CHECK(fill_on(partial.placed, {9, 8}, DaylightBand::Bright));
    CHECK(fill_on(partial.placed, {8, 11}, DaylightBand::Dim));
    CHECK_FALSE(any_fill_on(partial.placed, {8, 8}));
    CHECK_FALSE(any_fill_on(partial.placed, {7, 8}));
    CHECK(ring_count_w(partial.placed, 64.f * float(2 * daylight_bright_tiles(src) + 1)) == 0);   // source tile unseen

    fogged.light.chunks[0].seen_now = {};
    fogged.light.chunks[0].explored = {};
    const Frame hidden = render_frame(fogged);
    CHECK_FALSE(any_fill_on(hidden.placed, {9, 8}));
    CHECK_FALSE(any_fill_on(hidden.placed, {8, 11}));
    CHECK(ring_count_w(hidden.placed, 64.f * float(2 * daylight_bright_tiles(src) + 1)) == 0);
    CHECK(ring_count_w(hidden.placed, 64.f * float(2 * daylight_dim_outer_tiles(src) + 1)) == 0);
}

TEST_CASE("daylight radius overlay: creature carrier uses the live footprint centre") {
    for (int n : {2, 3, 4}) {
        CAPTURE(n);
        ViewModel vm = floor_map(20);
        ActorView a;
        a.id = 7;
        a.tile = {6, 6};
        a.footprint = n;
        a.hp = a.hp_max = 20;
        vm.actors.push_back(a);
        LightSourceView src = daylight_at({6, 6}, 10, 10);
        src.carrier = 1;
        src.carrier_id = 7;
        const Vec2i centre = daylight_centre(vm, src);
        CHECK(centre == footprint_geom(a.tile, n, 64.f, 32.f).centre_tile);
        src.tile = centre;
        paint_samples(vm, src);
        vm.light.sources.push_back(src);
        const Frame fr = render_frame(vm);
        CHECK(ring_count_w(fr.placed, 64.f * float(2 * daylight_bright_tiles(src) + 1)) == 1);
    }
}

TEST_CASE("daylight radius goldens: bright, dim, and magical-dark frames stay pinned") {
    ViewModel bright = floor_map();
    LightSourceView src = daylight_at({8, 8}, 10, 10);
    paint_samples(bright, src);
    bright.light.sources.push_back(src);
    const Frame fb = render_frame(bright);
    maybe_print_golden("bright-dim", fb.hash);

    ViewModel full = floor_map(32);
    LightSourceView day = daylight_at({8, 8}, 60, 60);
    paint_samples(full, day);
    full.light.sources.push_back(day);
    const Frame ff = render_frame(full);
    maybe_print_golden("daylight-60", ff.hash);

    ViewModel dark = bright;
    dark.light.chunks[0].samples[std::size_t(8 * 32 + 8)] = iso2d::pack_light(iso2d::LightLevel::Dark, 1);
    const Frame fd = render_frame(dark);
    maybe_print_golden("magical-dark", fd.hash);

    CHECK(fb.hash == 0xc699ee054bf60f07ull);
    CHECK(ff.hash == 0xeebb7bfea282bafcull);
    CHECK(fd.hash == 0x4582c8aa268cbf10ull);
}

TEST_CASE("daylight radius session view: default slice has no Daylight source and view() does not move hashes") {
    Session::Options o{{SLICE_PACK_ROOT}, {SLICE_PACK}, 1, true};
    std::string err;
    auto s = Session::open(o, &err);
    REQUIRE_MESSAGE(s, err);
    const uint64_t h = s->combat_hash();
    const uint64_t lh = s->combat_log_hash();
    const ViewModel vm = s->view();
    CHECK_FALSE(daylight_any(vm.light));
    CHECK(s->combat_hash() == h);
    CHECK(s->combat_log_hash() == lh);
}

TEST_CASE("daylight radius combat copy: cast publishes 60/60; 4th-level Darkness stays dark") {
    Fight f;
    const uint64_t before = f.c->hash();
    f.advance_to(f.id(0));
    REQUIRE(f.cast_at("srd51.spell.daylight", 3, {8, 8}).ok);
    REQUIRE(f.c->daylight_lights().size() == 1);
    CHECK(f.c->daylight_lights()[0].bright_ft == 60);
    CHECK(f.c->daylight_lights()[0].dim_ft == 60);
    ViewModel vm = view_from(f);
    const LightSourceView* src = daylight_in(vm.light);
    REQUIRE(src);
    CHECK(src->bright_ft == 60);
    CHECK(src->dim_ft == 60);
    CHECK(src->tile == Vec2i{8, 8});
    CHECK_FALSE(src->sunlight);
    CHECK(src->preset == kDaylightLightPreset);
    const Frame on = render_frame(vm);
    CHECK(ring_count_w(on.placed, 64.f * 25.f) == 1);   // bright 12 tiles -> side 25
    CHECK(ring_count_w(on.placed, 64.f * 49.f) == 1);   // dim outer 24 tiles -> side 49
    const uint64_t after_view = f.c->hash();
    (void)view_from(f);
    CHECK(f.c->hash() == after_view);
    CHECK(before != after_view);

    Fight dark;
    dark.advance_to(dark.id(0));
    REQUIRE(dark.cast_at("srd51.spell.darkness", 4, {10, 10}).ok);
    dark.next_turn(dark.id(0));
    REQUIRE(dark.cast_at("srd51.spell.daylight", 3, {10, 10}).ok);
    ViewModel dv = view_from(dark);
    REQUIRE(daylight_in(dv.light));
    const LightChunkView* ch = dv.light.chunk_of_tile({10, 10});
    REQUIRE(ch);
    CHECK((ch->samples[std::size_t(10 * 32 + 10)] & iso2d::light_bits::kMagicalDark) != 0);
    const Frame df = render_frame(dv);
    CHECK_FALSE(any_fill_on(df.placed, {10, 10}));
    CHECK(fill_on(df.placed, {10, 14}, DaylightBand::Bright));   // outside the 15 ft Darkness sphere
    CHECK(fill_on(df.placed, {10, 23}, DaylightBand::Dim));      // Daylight dim ring, still outside Darkness
    CHECK(ring_count_w(df.placed, 64.f * 25.f) == 1);
    CHECK(ring_count_w(df.placed, 64.f * 49.f) == 1);
}

TEST_CASE("daylight radius combat copy: slot-3 Darkness is dispelled and the Daylight fill returns") {
    Fight f;
    f.advance_to(f.id(0));
    REQUIRE(f.cast_at("srd51.spell.darkness", 3, {10, 10}).ok);
    ViewModel before = view_from(f);
    CHECK(magical_dark_at(before.light, {10, 10}));
    CHECK_FALSE(daylight_in(before.light));
    f.next_turn(f.id(0));
    REQUIRE(f.cast_at("srd51.spell.daylight", 3, {10, 10}).ok);
    ViewModel after = view_from(f);
    REQUIRE(daylight_in(after.light));
    CHECK_FALSE(magical_dark_at(after.light, {10, 10}));
    CHECK_FALSE(magical_dark_at(after.light, {10, 12}));
    CHECK(published_level(after.light, {10, 10}) == iso2d::LightLevel::Bright);
    const Frame fr = render_frame(after);
    CHECK(fill_on(fr.placed, {10, 10}, DaylightBand::Bright));
    CHECK(fill_on(fr.placed, {10, 23}, DaylightBand::Dim));
    CHECK(ring_count_w(fr.placed, 64.f * 25.f) == 1);
    CHECK(ring_count_w(fr.placed, 64.f * 49.f) == 1);
}

TEST_CASE("daylight radius combat copy: Daylight expiry drops the published source and the overlay") {
    Fight f;
    f.advance_to(f.id(0));
    REQUIRE(f.cast_at("srd51.spell.daylight", 3, {8, 8}).ok);
    ViewModel lit = view_from(f);
    REQUIRE(daylight_in(lit.light));
    const Frame on = render_frame(lit);
    CHECK(fill_on(on.placed, {8, 8}, DaylightBand::Bright));
    CHECK(ring_count_w(on.placed, 64.f * 25.f) == 1);
    CHECK(ring_count_w(on.placed, 64.f * 49.f) == 1);

    const int start = f.c->state().round;
    for (int i = 0; i < 1400 && daylight_in(view_from(f).light); ++i) f.end_turn();
    CHECK(f.c->state().round >= start + 600);
    ViewModel ended = view_from(f);
    CHECK_FALSE(daylight_in(ended.light));
    CHECK_FALSE(daylight_any(ended.light));
    CHECK(f.c->daylight_lights().empty());
    const Frame off = render_frame(ended);
    CHECK(daylight_mark_count(off.placed) == 0);
    CHECK_FALSE(any_fill_on(off.placed, {8, 8}));
    CHECK(ring_count_w(off.placed, 64.f * 25.f) == 0);
    CHECK(ring_count_w(off.placed, 64.f * 49.f) == 0);
}

TEST_CASE("daylight radius overlay: wall-blocked Dark tile gets no fill; Dim sample inside bright band gets Dim fill") {
    const Vec2i src_at{8, 8};
    const Vec2i edge{20, 8};   // Chebyshev 12: geometric bright edge
    auto mark_wall = [](ViewModel& vm, int wall_x) {
        for (TileView& tv : vm.tiles)
            if (tv.tile.x == wall_x) tv.kind = TileKind::Wall;
    };

    Fight dark("test.dl.gob", {14, 14}, 1, 11, sim::Ambient{sim::AmbientKind::None, sim::Light::Dark});
    dark.advance_to(dark.id(0));
    REQUIRE(dark.cast_at("srd51.spell.daylight", 3, src_at).ok);
    ViewModel dark_vm = view_from(dark);
    mark_wall(dark_vm, 11);
    const LightSourceView* dark_src = daylight_in(dark_vm.light);
    REQUIRE(dark_src);
    CHECK(daylight_band(*dark_src, edge) == DaylightBand::Bright);
    CHECK(daylight_band_edge(*dark_src, edge, DaylightBand::Bright));
    CHECK(published_level(dark_vm.light, edge) == iso2d::LightLevel::Dark);
    const Frame dark_fr = render_frame(dark_vm);
    CHECK_FALSE(any_fill_on(dark_fr.placed, edge));
    CHECK(rim_on(dark_fr.placed, edge, DaylightBand::Bright));
    CHECK(ring_count_w(dark_fr.placed, 64.f * 25.f) == 1);

    Fight dim("test.dl.gob", {14, 14}, 1, 11, sim::Ambient{sim::AmbientKind::None, sim::Light::Dim});
    dim.advance_to(dim.id(0));
    REQUIRE(dim.cast_at("srd51.spell.daylight", 3, src_at).ok);
    ViewModel dim_vm = view_from(dim);
    mark_wall(dim_vm, 11);
    const LightSourceView* dim_src = daylight_in(dim_vm.light);
    REQUIRE(dim_src);
    CHECK(daylight_band(*dim_src, edge) == DaylightBand::Bright);
    CHECK(published_level(dim_vm.light, edge) == iso2d::LightLevel::Dim);
    const Frame dim_fr = render_frame(dim_vm);
    CHECK(fill_on(dim_fr.placed, edge, DaylightBand::Dim));
    CHECK_FALSE(fill_on(dim_fr.placed, edge, DaylightBand::Bright));
    CHECK(rim_on(dim_fr.placed, edge, DaylightBand::Bright));
}

TEST_CASE("daylight radius combat copy: Large, Huge, and Gargantuan keep a centre-tied source") {
    struct Row { const char* id; Vec2i at; int n; };
    for (Row row : {Row{"test.dl.large", {12, 12}, 2}, Row{"test.dl.huge", {12, 12}, 3}, Row{"test.dl.gar", {10, 10}, 4}}) {
        CAPTURE(row.id);
        Fight f(row.id, row.at, 3);
        CHECK(f.c->footprint_size(f.id(1)) == row.n);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_at("srd51.spell.daylight", 3, {4, 4}).ok);
        ViewModel vm = view_from(f);
        REQUIRE(daylight_in(vm.light));
        const Frame fr = render_frame(vm);
        CHECK(ring_count_w(fr.placed, 64.f * 25.f) == 1);
        const ActorView* body = nullptr;
        for (const ActorView& a : vm.actors)
            if (a.id == f.id(1)) body = &a;
        REQUIRE(body);
        CHECK(body->footprint == row.n);
    }
}
