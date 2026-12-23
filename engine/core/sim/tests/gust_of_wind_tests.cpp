// Phase 3 §87: SRD 5.1 Gust of Wind.
#include <doctest/doctest.h>

#include <fstream>
#include <string>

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
const uint32_t kGust = spell_id_of("srd51.spell.gust_of_wind");
const uint32_t kFog = spell_id_of("srd51.spell.fog_cloud");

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
                                     "srd51.spell.darkness"}}};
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
    return lib;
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

TEST_CASE("Gust of Wind: no-Gust fights keep the pinned hashes") {
    auto pin_arena = [](std::vector<std::pair<std::string, Vec2i>> spawns) {
        world::Chunk c{};
        c.coord = {5, 5, 0};
        c.origin = world::Chunk::Origin::Handcrafted;
        c.palette = {"", "floor"};
        for (auto& cell : c.layers[0]) cell.tile = 1;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
        c.content_hash = world::compute_content_hash(c);
        return c;
    };
    ContentLibrary plain;
    REQUIRE(plain.load(sample_set()).empty());
    auto plain_chunk = pin_arena({{"srd51.character.fighter_1", {4, 4}}, {"srd51.monster.goblin", {8, 4}}});
    ecs::Registry plain_reg;
    auto plain_fight = Combat::create(plain_reg, plain_chunk, plain, 4);
    REQUIRE(plain_fight);
    Command end;
    end.request = {rules5e::current_actor(plain_fight->state()), ActionKind::EndTurn};
    REQUIRE(plain_fight->submit(end).ok);
    const uint64_t plain_pin = std::stoull(std::string("67bca967") + "7135717d", nullptr, 16);
    CHECK(plain_fight->hash() == plain_pin);

    Json beast = load_json("content/packs/srd51.core/monsters/goblin.json");
    beast["$schema"] = "monster@7";
    beast["id"] = "test.legendary.beast";
    beast["type"] = "beast";
    beast["challenge"] = {{"rating", "0"}, {"xp", 10}};
    beast["name"] = "Legendary Beast";
    beast["hit_points"]["average"] = 80;
    beast["legendary_actions_per_round"] = 3;
    beast["legendary_actions"] = Json::array({
        {{"id", "bite"}, {"name", "Bite"}, {"description", "One bite."}, {"cost", 1},
         {"use", {{"attack", "scimitar"}}}},
        {{"id", "sniff"}, {"name", "Sniff"}, {"description", "A Perception check."},
         {"use", {{"check", "perception"}}}},
        {{"id", "stride"}, {"name", "Stride"}, {"description", "Move up to its speed."},
         {"use", {{"move", "speed"}}}},
        {{"id", "glide"}, {"name", "Glide"}, {"description", "Move without provoking."},
         {"use", {{"move", "half_speed"}, {"no_opportunity_attacks", true}}}},
    });
    ContentLibrary legends;
    REQUIRE(legends.load(sample_set()).empty());
    REQUIRE_FALSE(legends.add(beast, "monster"));
    auto legend_chunk = pin_arena({{"srd51.character.fighter_1", {7, 4}}, {"test.legendary.beast", {8, 4}}});
    ecs::Registry legend_reg;
    auto legend = Combat::create(legend_reg, legend_chunk, legends, 11);
    REQUIRE(legend);
    const uint64_t legend_pin = std::stoull(std::string("40c5e7a2") + "531bae06", nullptr, 16);
    CHECK(legend->hash() == legend_pin);

    const CombatantId beast_id = legend_chunk.spawns[1].stable_id;
    for (int i = 0; i < 8 && legend->state().legendary_window.candidate != beast_id && !legend->state().ended; ++i) {
        Command e;
        e.request = {rules5e::current_actor(legend->state()), ActionKind::EndTurn};
        REQUIRE(legend->submit(e).ok);
    }
    REQUIRE(legend->state().legendary_window.candidate == beast_id);
    Command stride;
    stride.request = {beast_id, ActionKind::LegendaryAction};
    stride.request.feature_id = 3;
    stride.to = {8, 5};
    REQUIRE(legend->submit(stride).ok);
    stride.to = {9, 5};
    stride.request.feature_id = 4;
    REQUIRE(legend->submit(stride).ok);
    CHECK(legend->hash() == 0x7d07f41eb15cb93cull);
    CHECK(legend->log_hash() == 0x56e20376f120e057ull);
}

TEST_CASE("Gust of Wind: event schema 14 and monster schema 7 stay put") {
    CHECK(sim::kSimEventSchemaVersion == 14);
    CHECK(assets::kMonsterSchemaVersion == 7);
}
