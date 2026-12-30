// Phase 3 §87: SRD 5.1 Gust of Wind.
#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include "assets/content_migrations.hpp"
#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using rules5e::spell_id_of;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kCaster = "test.character.gust_caster";
const char* kWeak = "test.monster.gust_weak";
const char* kStrong = "test.monster.gust_strong";
const char* kLarge = "test.monster.gust_large";
const char* kHuge = "test.monster.gust_huge";
const char* kGarg = "test.monster.gust_gargantuan";
const uint32_t kGust = spell_id_of("srd51.spell.gust_of_wind");
const uint32_t kFog = spell_id_of("srd51.spell.fog_cloud");
const uint32_t kBolt = spell_id_of("srd51.spell.lightning_bolt");

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

ContentLibrary make_lib(int dc) {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json c = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    c["$schema"] = "character@4";
    c["id"] = kCaster;
    c["hit_points"]["average"] = 80;
    c["spellcasting"] = {{"ability", "int"}, {"caster_level", 5}, {"dc", dc}, {"slots", {{"1", 2}, {"2", 3}, {"3", 2}}},
                         {"spells", {"srd51.spell.gust_of_wind", "srd51.spell.fog_cloud", "srd51.spell.stinking_cloud",
                                     "srd51.spell.darkness", "srd51.spell.lightning_bolt"}}};
    REQUIRE_FALSE(lib.add(c, "character"));
    Json w = load_json("content/packs/srd51.core/monsters/goblin.json");
    w["id"] = kWeak;
    w["hit_points"]["average"] = 40;
    w["abilities"]["str"] = 1;
    REQUIRE_FALSE(lib.add(w, "monster"));
    Json s = w;
    s["id"] = kStrong;
    s["abilities"]["str"] = 30;
    REQUIRE_FALSE(lib.add(s, "monster"));
    Json o = load_json("content/packs/srd51.core/monsters/ogre.json");
    o["id"] = kLarge;
    o["hit_points"]["average"] = 80;
    o["spellcasting"] = {{"ability", "int"}, {"caster_level", 3}, {"dc", dc}, {"slots", {{"2", 3}}},
                         {"spells", {"srd51.spell.gust_of_wind"}}};
    REQUIRE_FALSE(lib.add(o, "monster"));
    Json h = load_json("content/packs/srd51.core/monsters/hill_giant.json");
    h["id"] = kHuge;
    h["hit_points"]["average"] = 80;
    h["spellcasting"] = {{"ability", "int"}, {"caster_level", 3}, {"dc", dc}, {"slots", {{"2", 3}}},
                         {"spells", {"srd51.spell.gust_of_wind"}}};
    REQUIRE_FALSE(lib.add(h, "monster"));
    Json g = load_json("content/packs/srd51.core/monsters/dragon_turtle.json");
    g["id"] = kGarg;
    g["hit_points"]["average"] = 80;
    g["spellcasting"] = {{"ability", "int"}, {"caster_level", 3}, {"dc", dc}, {"slots", {{"2", 3}}},
                         {"spells", {"srd51.spell.gust_of_wind"}}};
    REQUIRE_FALSE(lib.add(g, "monster"));
    return lib;
}

std::vector<Vec2i> expected_gust(Vec2i p, int n, int dx, int dy) {
    std::vector<Vec2i> out;
    const int mid_x = p.x + (n - 1) / 2, mid_y = p.y + (n - 1) / 2;
    auto add = [&](int x, int y) {
        if (x < 0 || y < 0 || x > 31 || y > 31) return;
        if (x >= p.x && x < p.x + n && y >= p.y && y < p.y + n) return;
        out.push_back({x, y});
    };
    if (dx != 0 && dy == 0) {
        for (int k = 0; k < 12; ++k) {
            const int x = dx > 0 ? p.x + n + k : p.x - 1 - k;
            add(x, mid_y);
            add(x, mid_y + 1);
        }
    } else if (dy != 0 && dx == 0) {
        for (int k = 0; k < 12; ++k) {
            const int y = dy > 0 ? p.y + n + k : p.y - 1 - k;
            add(mid_x, y);
            add(mid_x + 1, y);
        }
    } else {
        Vec2i c = p;
        if (dx > 0 && dy < 0) c = {p.x + n - 1, p.y};
        else if (dx > 0 && dy > 0) c = {p.x + n - 1, p.y + n - 1};
        else if (dx < 0 && dy > 0) c = {p.x, p.y + n - 1};
        for (int k = 1; k <= 12; ++k) {
            const Vec2i lead{c.x + k * dx, c.y + k * dy};
            add(lead.x, lead.y);
            add(lead.x - dx, lead.y);
        }
    }
    std::sort(out.begin(), out.end(), [](Vec2i a, Vec2i b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

Vec2i aim_along(Vec2i p, int n, int dx, int dy) {
    if (dx > 0 && dy == 0) return {p.x + n + 6, p.y};
    if (dx < 0 && dy == 0) return {p.x - 7, p.y};
    if (dy > 0 && dx == 0) return {p.x, p.y + n + 6};
    if (dy < 0 && dx == 0) return {p.x, p.y - 7};
    if (dx > 0 && dy < 0) return {p.x + n + 2, p.y - 3};
    if (dx > 0 && dy > 0) return {p.x + n + 2, p.y + n + 2};
    if (dx < 0 && dy > 0) return {p.x - 3, p.y + n + 2};
    return {p.x - 3, p.y - 3};
}

const char* caster_of(int n) {
    if (n == 1) return kCaster;
    if (n == 2) return kLarge;
    if (n == 3) return kHuge;
    return kGarg;
}

world::Chunk arena(const std::vector<std::pair<std::string, Vec2i>>& spawns, const std::vector<Vec2i>& walls = {},
                   const std::vector<Vec2i>& rough = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : walls)
        c.layers[2][std::size_t(w.y * 32 + w.x)].flags = world::tile_flags::kBlocksSight | world::tile_flags::kBlocksMove;
    for (Vec2i r : rough) c.layers[0][std::size_t(r.y * 32 + r.x)].flags |= world::tile_flags::kDifficult;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    const ContentLibrary* lib;
    uint64_t seed;
    std::optional<Combat> c;
    Fight(const ContentLibrary& l, const std::vector<std::pair<std::string, Vec2i>>& spawns, uint64_t s = 3,
          const std::vector<Vec2i>& walls = {}, const std::vector<Vec2i>& rough = {})
        : lib(&l), seed(s) {
        chunk = arena(spawns, walls, rough);
        c = Combat::create(reg, chunk, l, s);
        REQUIRE(c);
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    SubmitResult settle(SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void end_turn() {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        auto r = settle(c->submit(e));
        REQUIRE_MESSAGE(r.ok, r.error);
    }
    void advance_to(CombatantId who) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != who; ++i) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    SubmitResult cast_toward(Vec2i aim, uint32_t spell = kGust, uint8_t level = 2) {
        Command cmd;
        cmd.request = {rules5e::current_actor(c->state()), ActionKind::CastSpell, rules5e::current_actor(c->state())};
        cmd.request.spell_id = spell;
        cmd.request.spell_level = level;
        cmd.request.has_zone_dest = true;
        cmd.request.zone_x = aim.x;
        cmd.request.zone_y = aim.y;
        return settle(c->submit(cmd));
    }
    SubmitResult redirect(Vec2i aim) {
        const rules5e::ActiveZone* z = nullptr;
        for (const auto& zone : c->state().zones) if (zone.spell_id == kGust) z = &zone;
        REQUIRE(z);
        Command cmd;
        cmd.request = {id(0), ActionKind::CastSpell, id(0)};
        cmd.request.spell_id = kGust;
        cmd.request.spell_level = z->slot_level;
        cmd.request.zone_move = z->zone_id;
        cmd.request.has_zone_dest = true;
        cmd.request.zone_x = aim.x;
        cmd.request.zone_y = aim.y;
        return settle(c->submit(cmd));
    }
    SubmitResult step(Vec2i to) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = to;
        return settle(c->submit(s));
    }
    const rules5e::ActiveZone* gust() const {
        for (const auto& z : c->state().zones) if (z.spell_id == kGust) return &z;
        return nullptr;
    }
    bool covers(Vec2i t) const {
        const auto* z = gust();
        return z && c->zone_covers(*z, t);
    }
    void same_replay() {
        ecs::Registry reg2;
        std::string err;
        auto again = replay(reg2, chunk, *lib, seed, c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
    }
};
}  // namespace

TEST_CASE("Gust of Wind loader: SRD line, Strength save, 15 ft line push") {
    ContentLibrary lib = make_lib(30);
    const auto* d = lib.spells()->find(kGust);
    REQUIRE(d);
    CHECK(d->concentration);
    CHECK(d->zone.length_ft == 60);
    CHECK(d->zone.width_ft == 10);
    CHECK(d->zone.anchor == rules5e::ZoneAnchor::Creature);
    CHECK(d->zone.redirect_cost == 2);
    REQUIRE(d->zone.triggers.size() == 1);
    CHECK(d->zone.triggers[0].effect.forced.feet == 15);
    CHECK_FALSE(d->zone.gas_or_vapor);
    const auto* fog = lib.spells()->find(kFog);
    REQUIRE(fog);
    CHECK(fog->zone.gas_or_vapor);
    CHECK_FALSE(fog->zone.strong_wind_after_round);
    const auto* stink = lib.spells()->find(spell_id_of("srd51.spell.stinking_cloud"));
    REQUIRE(stink);
    CHECK(stink->zone.gas_or_vapor);
    CHECK(stink->zone.strong_wind_after_round);
    const auto* dark = lib.spells()->find(spell_id_of("srd51.spell.darkness"));
    REQUIRE(dark);
    CHECK_FALSE(dark->zone.gas_or_vapor);
}

TEST_CASE("Gust of Wind: a failed save pushes 15 ft along the line") {
    ContentLibrary lib = make_lib(30);
    Fight f(lib, {{kCaster, {10, 10}}, {kWeak, {13, 10}}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    const Vec2i before = f.c->pos(f.id(1));
    f.end_turn();
    f.advance_to(f.id(1));
    CHECK(f.c->pos(f.id(1)).x == before.x + 3);
    CHECK(f.c->pos(f.id(1)).y == before.y);
    f.same_replay();
}

TEST_CASE("Gust of Wind: a wall cuts the push short") {
    ContentLibrary lib = make_lib(30);
    Fight f(lib, {{kCaster, {10, 10}}, {kWeak, {13, 10}}}, 3, {{15, 10}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    CHECK(f.c->pos(f.id(1)).x == 14);
    CHECK(f.c->pos(f.id(1)).y == 10);
}

TEST_CASE("Gust of Wind: a successful save does not push") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {13, 10}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    const Vec2i held = f.c->pos(f.id(1));
    f.end_turn();
    f.advance_to(f.id(1));
    CHECK(f.c->pos(f.id(1)) == held);
}

TEST_CASE("Gust of Wind: step cost plain, closer, difficult, and closer through difficult") {
    ContentLibrary lib = make_lib(1);
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {14, 12}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({16, 10}).ok);
        f.advance_to(f.id(1));
        REQUIRE_FALSE(f.covers({14, 12}));
        const int speed = rules5e::find(f.c->state(), f.id(1))->speed_ft;
        REQUIRE(f.step({14, 11}).ok);
        CHECK(f.c->state().budget.movement_ft == speed - 5);
    }
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {14, 10}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({16, 10}).ok);
        f.advance_to(f.id(1));
        const int speed = rules5e::find(f.c->state(), f.id(1))->speed_ft;
        REQUIRE(f.step({13, 10}).ok);
        CHECK(f.c->state().budget.movement_ft == speed - 10);
        REQUIRE(f.step({14, 10}).ok);   // away from the caster, still in the line
        CHECK(f.c->state().budget.movement_ft == speed - 15);
    }
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {14, 12}}}, 5, {}, {{14, 11}});
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({16, 10}).ok);
        f.advance_to(f.id(1));
        const int speed = rules5e::find(f.c->state(), f.id(1))->speed_ft;
        REQUIRE(f.step({14, 11}).ok);
        CHECK(f.c->state().budget.movement_ft == speed - 10);
    }
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {14, 10}}}, 5, {}, {{13, 10}});
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({16, 10}).ok);
        f.advance_to(f.id(1));
        const int speed = rules5e::find(f.c->state(), f.id(1))->speed_ft;
        REQUIRE(f.step({13, 10}).ok);
        CHECK(f.c->state().budget.movement_ft == speed - 15);
    }
}

TEST_CASE("Gust of Wind: closer is measured to a Large caster's whole footprint") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {2, 2}}, {kLarge, {8, 10}}, {kStrong, {14, 10}}}, 5);
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    f.advance_to(f.id(2));
    CHECK(f.covers({14, 10}));
    const int before = f.c->step_cost_ft(f.id(2), {14, 10}, {13, 10});
    CHECK(before == 10);
    const int beside = f.c->step_cost_ft(f.id(2), {14, 10}, {14, 11});
    CHECK(beside == 5);
}

TEST_CASE("Gust of Wind: the line follows the caster") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {20, 20}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    CHECK(f.covers({13, 10}));
    CHECK_FALSE(f.covers({13, 14}));
    REQUIRE(f.step({10, 11}).ok);
    CHECK(f.covers({13, 12}));
    CHECK_FALSE(f.covers({13, 8}));
}

TEST_CASE("Gust of Wind: bonus-action redirect changes hash, log hash, and stored direction") {
    ContentLibrary lib = make_lib(30);
    Fight f(lib, {{kCaster, {10, 10}}, {kWeak, {13, 10}}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);
    const uint64_t h0 = f.c->hash();
    const uint64_t l0 = f.c->log_hash();
    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.redirect({10, 16}).ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 0);
    CHECK(f.gust()->dir_y == 1);
    CHECK(h0 == 0x699144a6a299cfc3ull);
    CHECK(l0 == 0x5d0636ac50ba9731ull);
    CHECK(f.c->hash() == 0xde536463157ef1c9ull);
    CHECK(f.c->log_hash() == 0xd91327cbee99d6eaull);
    Command end;
    end.request = {f.id(0), ActionKind::EndConcentration};
    REQUIRE(f.settle(f.c->submit(end)).ok);
    CHECK(f.c->state().zones.empty());
    f.same_replay();
}

TEST_CASE("Gust of Wind: the bonus-action redirect is allowed on the turn the spell is cast") {
    ContentLibrary lib = make_lib(30);
    Fight f(lib, {{kCaster, {10, 10}}, {kWeak, {13, 10}}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);
    CHECK(f.c->state().budget.bonus_action);
    REQUIRE(f.redirect({10, 16}).ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 0);
    CHECK(f.gust()->dir_y == 1);
    CHECK_FALSE(f.c->state().budget.bonus_action);
    CHECK(rules5e::current_actor(f.c->state()) == f.id(0));
    f.same_replay();
}

TEST_CASE("Gust of Wind: an aim off the eight grid rays is refused") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {20, 4}}}, 5);
    f.advance_to(f.id(0));
    auto bad = f.cast_toward({16, 11});
    CHECK_FALSE(bad.ok);
    CHECK(f.c->state().zones.empty());
}

TEST_CASE("Gust of Wind: the line disperses an overlapping Fog Cloud and leaves Darkness") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 16}}, {kCaster, {10, 10}}, {kStrong, {20, 20}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({14, 10}, kFog, 1).ok);
    REQUIRE(f.c->state().zones.size() == 1);
    f.end_turn();
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    bool fog_left = false;
    for (const auto& z : f.c->state().zones) fog_left = fog_left || z.spell_id == kFog;
    CHECK_FALSE(fog_left);
    CHECK(f.gust());
    f.same_replay();

    Fight dark(lib, {{kCaster, {10, 16}}, {kCaster, {10, 10}}, {kStrong, {20, 20}}}, 5);
    dark.advance_to(dark.id(0));
    REQUIRE(dark.cast_toward({14, 10}, spell_id_of("srd51.spell.darkness"), 2).ok);
    dark.end_turn();
    dark.advance_to(dark.id(1));
    REQUIRE(dark.cast_toward({16, 10}).ok);
    bool darkness_left = false;
    for (const auto& z : dark.c->state().zones) darkness_left = darkness_left || z.spell_id == spell_id_of("srd51.spell.darkness");
    CHECK(darkness_left);
    dark.same_replay();
}

TEST_CASE("Gust of Wind: Stinking Cloud stays for the rest of the round, then disperses") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 16}}, {kCaster, {10, 10}}, {kStrong, {20, 20}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({14, 10}, spell_id_of("srd51.spell.stinking_cloud"), 3).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    bool still = false;
    for (const auto& z : f.c->state().zones) still = still || z.spell_id == spell_id_of("srd51.spell.stinking_cloud");
    CHECK(still);
    const uint16_t round = f.c->state().round;
    for (int i = 0; i < 8 && f.c->state().round == round; ++i) f.end_turn();
    REQUIRE(f.c->state().round > round);
    f.advance_to(f.id(1));
    still = false;
    for (const auto& z : f.c->state().zones) still = still || z.spell_id == spell_id_of("srd51.spell.stinking_cloud");
    CHECK_FALSE(still);
    f.same_replay();
}

TEST_CASE("Gust of Wind: moving the caster pushes from the new line") {
    ContentLibrary lib = make_lib(30);
    Fight f(lib, {{kCaster, {10, 10}}, {kWeak, {13, 12}}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 10}).ok);
    CHECK_FALSE(f.covers({13, 12}));
    REQUIRE(f.step({10, 11}).ok);
    REQUIRE(f.covers({13, 12}));
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);
    f.end_turn();
    f.advance_to(f.id(1));
    CHECK(f.c->pos(f.id(1)) == Vec2i{16, 12});
    f.same_replay();
}

TEST_CASE("Gust of Wind: a Large caster pushes 3 tiles along the stored ray") {
    ContentLibrary lib = make_lib(30);
    Fight f(lib, {{kCaster, {2, 2}}, {kLarge, {8, 10}}, {kWeak, {14, 10}}});
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);
    f.end_turn();
    f.advance_to(f.id(2));
    CHECK(f.c->pos(f.id(2)) == Vec2i{17, 10});
    f.same_replay();
}

TEST_CASE("Gust of Wind: a Large caster aiming east from its footprint stores that ray") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {2, 2}}, {kLarge, {8, 10}}, {kStrong, {20, 20}}});
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);

    Fight south(lib, {{kCaster, {2, 2}}, {kLarge, {8, 10}}, {kStrong, {20, 20}}});
    south.advance_to(south.id(1));
    // {16, 11} is due east of the footprint tiles on y = 11, so it is a ray from the footprint.
    auto aimed = south.cast_toward({16, 11});
    INFO(aimed.error);
    REQUIRE(aimed.ok);
    REQUIRE(south.gust());
    CHECK(south.gust()->dir_x == 1);
    CHECK(south.gust()->dir_y == 0);
}

TEST_CASE("Gust of Wind: a Huge caster aiming east from its footprint stores that ray") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {2, 2}}, {kHuge, {8, 10}}, {kStrong, {24, 24}}});
    f.advance_to(f.id(1));
    // The Huge footprint is 3x3 at (8, 10). {16, 11} is due east of the middle row.
    auto aimed = f.cast_toward({16, 11});
    INFO(aimed.error);
    REQUIRE(aimed.ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);

    Fight near(lib, {{kCaster, {2, 2}}, {kHuge, {8, 10}}, {kStrong, {24, 24}}});
    near.advance_to(near.id(1));
    // One step north of the footprint. The north-row tiles name north, northeast, and northwest.
    auto refused = near.cast_toward({9, 9});
    CHECK_FALSE(refused.ok);
    CHECK(near.c->state().zones.empty());
}

TEST_CASE("Gust of Wind: a Gargantuan caster aiming east from its footprint stores that ray") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {2, 2}}, {kGarg, {8, 10}}, {kStrong, {28, 28}}});
    f.advance_to(f.id(1));
    auto aimed = f.cast_toward({20, 10});
    INFO(aimed.error);
    REQUIRE(aimed.ok);
    REQUIRE(f.gust());
    CHECK(f.gust()->dir_x == 1);
    CHECK(f.gust()->dir_y == 0);
    int dir_x = 0, dir_y = 0;
    REQUIRE(f.c->blast_line_aim(f.id(1), {20, 11}, dir_x, dir_y));
    CHECK(dir_x == 1);
    CHECK(dir_y == 0);
}

TEST_CASE("Gust of Wind: near-footprint aims that name two rays are refused") {
    ContentLibrary lib = make_lib(1);
    auto refused_near = [&](const char* who, int n) {
        Fight f(lib, {{kCaster, {1, 1}}, {who, {8, 10}}, {kStrong, {28, 28}}});
        f.advance_to(f.id(1));
        int refused = 0;
        for (int ay = -1; ay <= n; ++ay) {
            for (int ax = -1; ax <= n; ++ax) {
                const int dx0 = ax < 0 ? -ax : (ax >= n ? ax - (n - 1) : 0);
                const int dy0 = ay < 0 ? -ay : (ay >= n ? ay - (n - 1) : 0);
                if (std::max(dx0, dy0) != 1) continue;
                int dir_x = 0, dir_y = 0;
                if (!f.c->blast_line_aim(f.id(1), {8 + ax, 10 + ay}, dir_x, dir_y)) ++refused;
            }
        }
        return refused;
    };
    CHECK(refused_near(kLarge, 2) == 8);
    CHECK(refused_near(kHuge, 3) == 12);
    CHECK(refused_near(kGarg, 4) == 16);
}

TEST_CASE("Gust of Wind: exact raster for every footprint and direction") {
    ContentLibrary lib = make_lib(1);
    const int dirs[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, -1}, {1, 1}, {-1, 1}, {-1, -1}};
    for (int n = 1; n <= 4; ++n) {
        for (auto d : dirs) {
            Fight f(lib, n == 1 ? std::vector<std::pair<std::string, Vec2i>>{{kCaster, {16, 16}}, {kStrong, {2, 2}}}
                                : std::vector<std::pair<std::string, Vec2i>>{{caster_of(n), {16, 16}}, {kCaster, {2, 2}}}, 5);
            f.advance_to(f.id(0));
            const Vec2i aim = aim_along({16, 16}, n, d[0], d[1]);
            auto cast = f.cast_toward(aim);
            INFO("n=", n, " dir=", d[0], ",", d[1], " aim=", aim.x, ",", aim.y, " ", cast.error);
            REQUIRE(cast.ok);
            REQUIRE(f.gust());
            CHECK(f.gust()->dir_x == d[0]);
            CHECK(f.gust()->dir_y == d[1]);
            auto got = f.c->zone_tiles(*f.gust());
            std::sort(got.begin(), got.end(), [](Vec2i a, Vec2i b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
            const auto exp = expected_gust({16, 16}, n, d[0], d[1]);
            CHECK(got == exp);
            CHECK(got.size() == 24);
        }
    }
}

TEST_CASE("Gust of Wind: worked diagonal examples") {
    ContentLibrary lib = make_lib(1);
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {2, 2}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({16, 4}).ok);
        REQUIRE(f.gust());
        CHECK(f.gust()->dir_x == 1);
        CHECK(f.gust()->dir_y == -1);
        // L = (11,9)..(22,-2), R = (10,9)..(21,-2). Off-map tiles clip and do not shift the rest.
        for (int k = 1; k <= 12; ++k) {
            const Vec2i lead{10 + k, 10 - k};
            const Vec2i side{lead.x - 1, lead.y};
            if (lead.y >= 0) CHECK(f.covers(lead));
            if (side.y >= 0) CHECK(f.covers(side));
        }
        CHECK(f.covers({11, 9}));
        CHECK(f.covers({10, 9}));
        CHECK_FALSE(f.covers({11, 10}));
        auto got = f.c->zone_tiles(*f.gust());
        std::sort(got.begin(), got.end(), [](Vec2i a, Vec2i b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
        CHECK(got == expected_gust({10, 10}, 1, 1, -1));
    }
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {2, 2}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({4, 16}).ok);
        REQUIRE(f.gust());
        CHECK(f.gust()->dir_x == -1);
        CHECK(f.gust()->dir_y == 1);
        // L = (9,11)..(-2,22), R = (10,11)..(-1,22).
        for (int k = 1; k <= 12; ++k) {
            const Vec2i lead{10 - k, 10 + k};
            const Vec2i side{lead.x + 1, lead.y};
            if (lead.x >= 0) CHECK(f.covers(lead));
            if (side.x >= 0 && side.y <= 31) CHECK(f.covers(side));
        }
        CHECK(f.covers({9, 11}));
        CHECK(f.covers({10, 11}));
        CHECK_FALSE(f.covers({9, 10}));
    }
}

TEST_CASE("Gust of Wind: length stops at 12 tiles on a cardinal and a diagonal") {
    ContentLibrary lib = make_lib(1);
    {
        Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {2, 2}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({16, 10}).ok);
        CHECK(f.covers({22, 10}));    // 12th tile east
        CHECK(f.covers({22, 11}));
        CHECK_FALSE(f.covers({23, 10}));
        CHECK_FALSE(f.covers({23, 11}));
    }
    {
        Fight f(lib, {{kCaster, {16, 16}}, {kStrong, {2, 2}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({20, 12}).ok);
        CHECK(f.covers({28, 4}));     // k=12 NE leading tile
        CHECK(f.covers({27, 4}));     // its R partner
        CHECK_FALSE(f.covers({29, 3}));
        CHECK_FALSE(f.covers({28, 3}));
    }
}

TEST_CASE("Gust of Wind: cross-axis boundary for n=1 and n=3") {
    ContentLibrary lib = make_lib(1);
    {
        Fight f(lib, {{kCaster, {16, 16}}, {kStrong, {2, 2}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({10, 16}).ok);   // west, n=1, band y=16 and y=17
        CHECK(f.covers({10, 16}));
        CHECK(f.covers({10, 17}));
        CHECK_FALSE(f.covers({10, 15}));
        CHECK_FALSE(f.covers({10, 18}));
    }
    {
        Fight f(lib, {{kHuge, {16, 16}}, {kCaster, {2, 2}}}, 5);
        f.advance_to(f.id(0));
        REQUIRE(f.cast_toward({17, 24}).ok);   // south, n=3, mid=17, band x=17 and x=18
        REQUIRE(f.gust());
        CHECK(f.gust()->dir_x == 0);
        CHECK(f.gust()->dir_y == 1);
        CHECK(f.covers({17, 22}));
        CHECK(f.covers({18, 22}));
        CHECK_FALSE(f.covers({16, 22}));
        CHECK_FALSE(f.covers({19, 22}));
    }
}

TEST_CASE("Gust of Wind: a 2x2 target touching only the second chain is hit once") {
    ContentLibrary lib = make_lib(1);
    // Caster (16,16) aims NE. R includes (16,15). The 2x2 at (15,14) touches only that tile.
    Fight f(lib, {{kCaster, {16, 16}}, {kLarge, {15, 14}}, {kStrong, {2, 2}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({20, 12}).ok);
    int hits = 0;
    for (int y = 0; y < 2; ++y)
        for (int x = 0; x < 2; ++x)
            if (f.covers({15 + x, 14 + y})) ++hits;
    CHECK(hits == 1);
    CHECK(f.covers({16, 15}));
    CHECK_FALSE(f.covers({18, 16}));
    CHECK(f.c->zone_holds(*f.gust(), f.id(1), {f.c->pos(f.id(1)), 2}, false));
}

TEST_CASE("Gust of Wind: map-edge clipping drops tiles and does not shift the band") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {16, 2}}, {kStrong, {2, 20}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 0}).ok);
    auto got = f.c->zone_tiles(*f.gust());
    std::sort(got.begin(), got.end(), [](Vec2i a, Vec2i b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
    const auto exp = expected_gust({16, 2}, 1, 0, -1);
    CHECK(got == exp);
    CHECK(got.size() == 4);   // y=1 and y=0, x=16 and x=17
    CHECK(f.covers({16, 1}));
    CHECK(f.covers({17, 0}));
    CHECK_FALSE(f.covers({15, 1}));
    CHECK_FALSE(f.covers({18, 0}));
}

TEST_CASE("Gust of Wind: Lightning Bolt line tiles stay the ordinary line template") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 10}}, {kStrong, {20, 20}}}, 5);
    const auto* bolt = lib.spells()->find(kBolt);
    REQUIRE(bolt);
    const auto tiles = f.c->area_preview(f.id(0), *bolt, {16, 10});
    std::vector<Vec2i> exp;
    for (int x = 11; x <= 30; ++x) exp.push_back({x, 10});
    CHECK(tiles == exp);
}

TEST_CASE("Gust of Wind: walking the line onto Fog Cloud disperses it after the move commits") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 16}}, {kCaster, {10, 10}}, {kStrong, {28, 28}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({16, 16}, kFog, 1).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    bool fog_left = false;
    for (const auto& z : f.c->state().zones) fog_left = fog_left || z.spell_id == kFog;
    CHECK(fog_left);   // east band is y=10 and y=11; the fog starts at y=12
    REQUIRE(f.step({10, 11}).ok);
    REQUIRE(f.step({10, 12}).ok);
    fog_left = false;
    for (const auto& z : f.c->state().zones) fog_left = fog_left || z.spell_id == kFog;
    CHECK_FALSE(fog_left);
    f.same_replay();
}

TEST_CASE("Gust of Wind: walking the line off Stinking Cloud clears the exposure round") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 16}}, {kCaster, {10, 10}}, {kStrong, {28, 28}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({14, 10}, spell_id_of("srd51.spell.stinking_cloud"), 3).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    const rules5e::ActiveZone* stink = nullptr;
    for (const auto& z : f.c->state().zones) if (z.spell_id == spell_id_of("srd51.spell.stinking_cloud")) stink = &z;
    REQUIRE(stink);
    CHECK(stink->gust_round != 0);
    for (int y = 11; y <= 15; ++y) REQUIRE(f.step({10, y}).ok);   // band ends at y=15 and y=16, past the cloud
    stink = nullptr;
    for (const auto& z : f.c->state().zones) if (z.spell_id == spell_id_of("srd51.spell.stinking_cloud")) stink = &z;
    REQUIRE(stink);
    CHECK(stink->gust_round == 0);
    f.same_replay();
}

TEST_CASE("Gust of Wind: ending the gust clears Stinking Cloud exposure so a recast does not disperse it") {
    ContentLibrary lib = make_lib(1);
    Fight f(lib, {{kCaster, {10, 16}}, {kCaster, {10, 10}}, {kStrong, {28, 28}}}, 5);
    f.advance_to(f.id(0));
    REQUIRE(f.cast_toward({14, 10}, spell_id_of("srd51.spell.stinking_cloud"), 3).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    const auto stink_zone = [&]() -> const rules5e::ActiveZone* {
        for (const auto& z : f.c->state().zones) if (z.spell_id == spell_id_of("srd51.spell.stinking_cloud")) return &z;
        return nullptr;
    };
    REQUIRE(stink_zone());
    CHECK(stink_zone()->gust_round != 0);
    Command end;
    end.request = {f.id(1), ActionKind::EndConcentration};
    REQUIRE(f.settle(f.c->submit(end)).ok);
    CHECK_FALSE(f.gust());
    REQUIRE(stink_zone());
    CHECK(stink_zone()->gust_round == 0);
    f.end_turn();
    f.advance_to(f.id(1));
    REQUIRE(f.cast_toward({16, 10}).ok);
    REQUIRE(stink_zone());
    CHECK(stink_zone()->gust_round == f.c->state().round);
    f.same_replay();
}

TEST_CASE("Gust of Wind: a Large caster at a negative anchor keeps the exact 24-tile raster") {
    ContentLibrary lib = make_lib(1);
    auto open_chunk = [](world::ChunkCoord coord, const std::vector<std::pair<std::string, Vec2i>>& spawns) {
        world::Chunk c{};
        c.coord = coord;
        c.origin = world::Chunk::Origin::Handcrafted;
        c.palette = {"", "floor"};
        for (auto& cell : c.layers[0]) cell.tile = 1;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
        c.content_hash = world::compute_content_hash(c);
        return c;
    };
    // Chunk (-1,-1) is world x,y in [-32,-1]. Local (22,22) is world (-10,-10). Chunk (0,-1) holds the east ray.
    world::Chunk sw = open_chunk({-1, -1, 0}, {{kLarge, {22, 22}}, {kCaster, {12, 12}}});
    world::Chunk se = open_chunk({0, -1, 0}, {});
    const world::Chunk* chunks[] = {&sw, &se};
    ecs::Registry reg;
    std::string err;
    auto combat = Combat::create(reg, std::span<const world::Chunk* const>(chunks), lib, 5, &err);
    REQUIRE_MESSAGE(combat, err);
    CombatantId large = 0, other = 0;
    for (const auto& k : combat->state().combatants) {
        if (combat->pos(k.id) == Vec2i{-10, -10}) large = k.id;
        else other = k.id;
    }
    REQUIRE(large != 0);
    REQUIRE(combat->pos(large) == Vec2i{-10, -10});
    auto settle = [&](SubmitResult r) {
        while (r.ok && r.needs) r = combat->decide({r.needs->window_seq, false, 0});
        return r;
    };
    auto end_turn = [&] {
        Command e;
        e.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
        auto r = settle(combat->submit(e));
        REQUIRE_MESSAGE(r.ok, r.error);
    };
    for (int i = 0; i < 16 && rules5e::current_actor(combat->state()) != large; ++i) end_turn();
    REQUIRE(rules5e::current_actor(combat->state()) == large);

    auto expected_open = [](Vec2i p, int n, int dx, int dy) {
        std::vector<Vec2i> out;
        const int mid_y = p.y + (n - 1) / 2;
        auto add = [&](int x, int y) {
            if (x >= p.x && x < p.x + n && y >= p.y && y < p.y + n) return;
            out.push_back({x, y});
        };
        if (dx != 0 && dy == 0) {
            for (int k = 0; k < 12; ++k) {
                const int x = dx > 0 ? p.x + n + k : p.x - 1 - k;
                add(x, mid_y);
                add(x, mid_y + 1);
            }
        } else {
            Vec2i c{p.x + n - 1, p.y};   // NE front corner
            for (int k = 1; k <= 12; ++k) {
                const Vec2i lead{c.x + k * dx, c.y + k * dy};
                add(lead.x, lead.y);
                add(lead.x - dx, lead.y);
            }
        }
        std::sort(out.begin(), out.end(), [](Vec2i a, Vec2i b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    };
    auto covered = [&](const rules5e::ActiveZone& z) {
        std::vector<Vec2i> got;
        for (int y = -32; y <= 0; ++y)
            for (int x = -32; x <= 8; ++x)
                if (combat->zone_covers(z, {x, y})) got.push_back({x, y});
        std::sort(got.begin(), got.end(), [](Vec2i a, Vec2i b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
        return got;
    };
    auto cast = [&](Vec2i aim) {
        Command cmd;
        cmd.request = {large, ActionKind::CastSpell, large};
        cmd.request.spell_id = kGust;
        cmd.request.spell_level = 2;
        cmd.request.has_zone_dest = true;
        cmd.request.zone_x = aim.x;
        cmd.request.zone_y = aim.y;
        return settle(combat->submit(cmd));
    };

    auto east = cast({-2, -10});
    INFO(east.error);
    REQUIRE(east.ok);
    const rules5e::ActiveZone* gust = nullptr;
    for (const auto& z : combat->state().zones) if (z.spell_id == kGust) gust = &z;
    REQUIRE(gust);
    CHECK(gust->dir_x == 1);
    CHECK(gust->dir_y == 0);
    const auto east_exp = expected_open({-10, -10}, 2, 1, 0);
    CHECK(east_exp.size() == 24);
    CHECK(covered(*gust) == east_exp);
    CHECK(combat->zone_covers(*gust, {-8, -10}));
    CHECK_FALSE(combat->zone_covers(*gust, {-8, -11}));
    CHECK_FALSE(combat->zone_covers(*gust, {4, -10}));

    Command redirect;
    redirect.request = {large, ActionKind::CastSpell, large};
    redirect.request.spell_id = kGust;
    redirect.request.spell_level = gust->slot_level;
    redirect.request.zone_move = gust->zone_id;
    redirect.request.has_zone_dest = true;
    redirect.request.zone_x = -6;
    redirect.request.zone_y = -13;
    auto turned = settle(combat->submit(redirect));
    INFO(turned.error);
    REQUIRE(turned.ok);
    gust = nullptr;
    for (const auto& z : combat->state().zones) if (z.spell_id == kGust) gust = &z;
    REQUIRE(gust);
    CHECK(gust->dir_x == 1);
    CHECK(gust->dir_y == -1);
    const auto ne_exp = expected_open({-10, -10}, 2, 1, -1);
    CHECK(ne_exp.size() == 24);
    CHECK(covered(*gust) == ne_exp);
    CHECK(combat->zone_covers(*gust, {-8, -11}));
    CHECK(combat->zone_covers(*gust, {-9, -11}));
    CHECK_FALSE(combat->zone_covers(*gust, {-10, -10}));
    (void)other;
}

TEST_CASE("Gust of Wind: event schema 14 and monster schema 7 stay put") {
    CHECK(sim::kSimEventSchemaVersion == 14);
    CHECK(assets::kMonsterSchemaVersion == 7);
}
