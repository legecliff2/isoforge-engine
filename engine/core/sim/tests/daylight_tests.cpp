// Daylight (CONTENT_CONVENTIONS §91): 60 ft sphere, bright 60 / dim +60 magical sunlight, 1 hour, no concentration.
// Overlap dispels a Darkness spell of slot level 3 or lower. No new hash tag. Pins stay put.
#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <string>

#include "assets/content_migrations.hpp"
#include "sim/combat.hpp"
#include "sim/events.hpp"
#include "sim/light_driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using rules5e::EventKind;
using rules5e::spell_id_of;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kCaster = "test.dl.caster";
const char* kGob = "test.dl.gob";
const char* kDay = "srd51.spell.daylight";
const char* kDark = "srd51.spell.darkness";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

ContentLibrary make_lib() {
    ContentLibrary lib;
    auto day = lib.add_spell(load_json("tests/validate/fixtures/phase3_daylight/daylight.json"));
    INFO(day.value_or(""));
    REQUIRE_FALSE(day);
    auto dark = lib.add_spell(load_json("content/packs/srd51.core/spells/darkness.json"));
    INFO(dark.value_or(""));
    REQUIRE_FALSE(dark);
    Json c = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
    c["$schema"] = "character@5";
    c["id"] = kCaster;
    c["hit_points"]["average"] = 200;
    c["spellcasting"]["caster_level"] = 7;
    c["spellcasting"]["slots"] = {{"1", 4}, {"2", 3}, {"3", 3}, {"4", 1}};
    c["spellcasting"]["spells"] = Json::array({kDay, kDark});
    REQUIRE_FALSE(lib.add(c, "character"));
    Json g = load_json("content/packs/srd51.core/monsters/goblin.json");
    g["id"] = kGob;
    g["hit_points"]["average"] = 400;
    REQUIRE_FALSE(lib.add(g, "monster"));
    return lib;
}

world::Chunk arena() {
    world::Chunk c{};
    c.coord = {0, 0, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    c.spawns.push_back({kCaster, {2, 2}, world::spawn_stable_id(c.coord, 0), ""});
    c.spawns.push_back({kGob, {28, 28}, world::spawn_stable_id(c.coord, 1), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

LightSample sample_at(const LightFrame& f, Vec2i tile) {
    REQUIRE_FALSE(f.chunks.empty());
    const auto& ch = f.chunks[0];
    REQUIRE(tile.x >= 0);
    REQUIRE(tile.x < 32);
    REQUIRE(tile.y >= 0);
    REQUIRE(tile.y < 32);
    return ch.samples[std::size_t(tile.y * 32 + tile.x)];
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    const ContentLibrary* lib;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    Fight(const ContentLibrary& l, uint64_t seed = 1) : lib(&l) {
        chunk = arena();
        LightProviderInputs in;
        in.chunks = {&chunk};
        driver = std::make_unique<LightDriver>(std::move(in));
        c = Combat::create(reg, chunk, l, seed);
        REQUIRE(c);
        c->attach_light_driver(driver.get());
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    SubmitResult settle(SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void end_turn() {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(settle(c->submit(e)).ok);
    }
    void advance_to(CombatantId who) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != who; ++i) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    Command zone_at(const char* sp, uint8_t level, Vec2i t) const {
        Command cmd;
        cmd.request = {rules5e::current_actor(c->state()), ActionKind::CastSpell, rules5e::current_actor(c->state())};
        cmd.request.spell_id = spell_id_of(sp);
        cmd.request.spell_level = level;
        cmd.request.has_zone_dest = true;
        cmd.request.zone_x = t.x;
        cmd.request.zone_y = t.y;
        return cmd;
    }
};

bool has_zone_spell(const Combat& c, uint32_t spell) {
    for (const auto& z : c.state().zones)
        if (z.spell_id == spell) return true;
    return false;
}
}  // namespace

TEST_CASE("daylight: specimen loads as a 60 ft zone, 1 hour, no concentration") {
    const auto lib = make_lib();
    const rules5e::SpellDef* d = lib.spells()->find(spell_id_of(kDay));
    REQUIRE(d);
    CHECK(d->level == 3);
    CHECK(d->range_ft == 60);
    CHECK_FALSE(d->concentration);
    CHECK(d->duration_rounds == 600);
    CHECK(d->kind == rules5e::SpellEffectKind::Zone);
    CHECK(d->zone.size_ft == 60);
    CHECK(d->zone.flags == rules5e::kZoneDaylight);
}

TEST_CASE("daylight: bright 60 ft, dim for an additional 60 ft, not sunlight, and the source ends with the zone") {
    const auto lib = make_lib();
    Fight f(lib);
    const CombatantId me = f.id(0);
    f.advance_to(me);
    REQUIRE(f.settle(f.c->submit(f.zone_at(kDay, 3, {4, 4}))).ok);
    REQUIRE(f.c->daylight_lights().size() == 1);
    CHECK(f.c->daylight_lights()[0].bright_ft == 60);
    CHECK(f.c->daylight_lights()[0].dim_ft == 60);
    CHECK(f.c->daylight_lights()[0].tile == Vec2i{4, 4});
    auto fr = f.driver->latest();
    REQUIRE(fr);
    const LightSample bright = sample_at(*fr, {4, 16});   // 12 tiles = 60 ft
    CHECK(bright.level == Light::Bright);
    CHECK((bright.flags & light_flags::kSunlight) == 0);
    const LightSample dim = sample_at(*fr, {4, 17});      // 13 tiles = 65 ft
    CHECK(dim.level == Light::Dim);
    CHECK((dim.flags & light_flags::kSunlight) == 0);
    const LightSample edge = sample_at(*fr, {4, 28});     // 24 tiles = 120 ft
    CHECK(edge.level == Light::Dim);
    const LightSample past = sample_at(*fr, {4, 29});     // 25 tiles = 125 ft
    CHECK(past.level == Light::Dark);
    CHECK_FALSE(f.c->state().combatants[0].concentration_spell);
}

TEST_CASE("daylight: range 60 refuses a farther point; a later spell does not end it") {
    const auto lib = make_lib();
    Fight f(lib);
    const CombatantId me = f.id(0);
    f.advance_to(me);
    auto far = f.settle(f.c->submit(f.zone_at(kDay, 3, {16, 2})));   // 14 tiles = 70 ft from (2, 2)
    CHECK_FALSE(far.ok);
    REQUIRE(f.settle(f.c->submit(f.zone_at(kDay, 3, {4, 4}))).ok);
    f.end_turn();
    f.advance_to(me);
    REQUIRE(f.settle(f.c->submit(f.zone_at(kDark, 2, {12, 2}))).ok);   // 10 tiles = 50 ft, outside the Daylight sphere
    CHECK(has_zone_spell(*f.c, spell_id_of(kDay)));
}

TEST_CASE("daylight: overlapping Darkness of 2nd level is dispelled; a 4th-level slot is not") {
    const auto lib = make_lib();
    {
        Fight f(lib);
        const CombatantId me = f.id(0);
        f.advance_to(me);
        REQUIRE(f.settle(f.c->submit(f.zone_at(kDark, 2, {10, 10}))).ok);
        CHECK(has_zone_spell(*f.c, spell_id_of(kDark)));
        f.end_turn();
        f.advance_to(me);
        REQUIRE(f.settle(f.c->submit(f.zone_at(kDay, 3, {10, 10}))).ok);
        CHECK_FALSE(has_zone_spell(*f.c, spell_id_of(kDark)));
        CHECK(has_zone_spell(*f.c, spell_id_of(kDay)));
        auto fr = f.driver->latest();
        REQUIRE(fr);
        CHECK(sample_at(*fr, {10, 10}).level == Light::Bright);
        CHECK((sample_at(*fr, {10, 10}).flags & light_flags::kMagicalDark) == 0);
    }
    {
        Fight f(lib, 2);
        const CombatantId me = f.id(0);
        f.advance_to(me);
        REQUIRE(f.settle(f.c->submit(f.zone_at(kDay, 3, {8, 8}))).ok);
        f.end_turn();
        f.advance_to(me);
        // Darkness cast onto the Daylight sphere is dispelled too.
        REQUIRE(f.settle(f.c->submit(f.zone_at(kDark, 2, {8, 8}))).ok);
        CHECK_FALSE(has_zone_spell(*f.c, spell_id_of(kDark)));
        CHECK(has_zone_spell(*f.c, spell_id_of(kDay)));
    }
    {
        Fight f(lib, 3);
        const CombatantId me = f.id(0);
        f.advance_to(me);
        REQUIRE(f.settle(f.c->submit(f.zone_at(kDark, 4, {10, 10}))).ok);
        f.end_turn();
        f.advance_to(me);
        REQUIRE(f.settle(f.c->submit(f.zone_at(kDay, 3, {10, 10}))).ok);
        CHECK(has_zone_spell(*f.c, spell_id_of(kDark)));
        auto fr = f.driver->latest();
        REQUIRE(fr);
        CHECK((sample_at(*fr, {10, 10}).flags & light_flags::kMagicalDark) != 0);
        CHECK(sample_at(*fr, {10, 10}).level == Light::Dark);   // slot 3 light is not above slot 4 darkness
    }
}

TEST_CASE("daylight: dim ring is not the spell's area, so Darkness there is not dispelled") {
    ContentLibrary lib = make_lib();
    world::Chunk chunk = arena();
    // Second caster stands in the dim ring so Darkness can be placed outside the bright sphere.
    chunk.spawns.push_back({kCaster, {4, 28}, world::spawn_stable_id(chunk.coord, 2), R"({"team":"party"})"});
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    LightProviderInputs in;
    in.chunks = {&chunk};
    LightDriver driver(std::move(in));
    auto c = Combat::create(reg, chunk, lib, 4);
    REQUIRE(c);
    c->attach_light_driver(&driver);
    const CombatantId a = chunk.spawns[0].stable_id;
    const CombatantId b = chunk.spawns[2].stable_id;
    auto settle = [&](SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    };
    auto advance = [&](CombatantId who) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != who; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(settle(c->submit(e)).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == who);
    };
    auto cast_at = [&](CombatantId who, const char* sp, uint8_t level, Vec2i t) {
        Command cmd;
        cmd.request = {who, ActionKind::CastSpell, who};
        cmd.request.spell_id = spell_id_of(sp);
        cmd.request.spell_level = level;
        cmd.request.has_zone_dest = true;
        cmd.request.zone_x = t.x;
        cmd.request.zone_y = t.y;
        return settle(c->submit(cmd));
    };
    advance(a);
    REQUIRE(cast_at(a, kDay, 3, {4, 4}).ok);
    // Bright sphere is Chebyshev 12 from (4, 4): y = 16 is the bright edge. Darkness at (4, 20) covers y = 17..23.
    advance(b);
    REQUIRE(cast_at(b, kDark, 2, {4, 20}).ok);
    CHECK(has_zone_spell(*c, spell_id_of(kDark)));
    CHECK(has_zone_spell(*c, spell_id_of(kDay)));
}

TEST_CASE("daylight: a Sunlight Sensitive kobold in Daylight bright light is not in sunlight") {
    ContentLibrary lib = make_lib();
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/kobold.json"), "monster"));
    world::Chunk chunk = arena();
    chunk.spawns[1] = {"srd51.monster.kobold", {5, 5}, world::spawn_stable_id(chunk.coord, 1), R"({"team":"monsters"})"};
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    LightProviderInputs in;
    in.chunks = {&chunk};
    LightDriver driver(std::move(in));
    auto c = Combat::create(reg, chunk, lib, 5);
    REQUIRE(c);
    c->attach_light_driver(&driver);
    const CombatantId caster = chunk.spawns[0].stable_id;
    const CombatantId kobold = chunk.spawns[1].stable_id;
    for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != caster; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    Command cast;
    cast.request = {caster, ActionKind::CastSpell, caster};
    cast.request.spell_id = spell_id_of(kDay);
    cast.request.spell_level = 3;
    cast.request.has_zone_dest = true;
    cast.request.zone_x = 5;
    cast.request.zone_y = 5;
    auto r = c->submit(cast);
    while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
    REQUIRE_MESSAGE(r.ok, r.error);
    auto fr = driver.latest();
    REQUIRE(fr);
    const LightSample at = sample_at(*fr, {5, 5});
    CHECK(at.level == Light::Bright);
    CHECK((at.flags & light_flags::kSunlight) == 0);
    const auto* k = rules5e::find(c->state(), kobold);
    REQUIRE(k);
    CHECK(k->sunlight_sensitive);
    const rules5e::SightFacts facts = c->sight_facts_of(kobold, caster);
    CHECK_FALSE(facts.viewer.sunlight);
    const rules5e::Sight sight = rules5e::derive_sight(*k, facts);
    CHECK_FALSE(sight.viewer_in_sunlight);
    CHECK_FALSE(rules5e::sunlight_disadvantage(k->sunlight_sensitive, sight));
}

TEST_CASE("daylight: replay matches, pins stay, schema 14, monster 7, no 0xF3 fold") {
    const auto lib = make_lib();
    Fight f(lib, 7);
    const CombatantId me = f.id(0);
    f.advance_to(me);
    REQUIRE(f.settle(f.c->submit(f.zone_at(kDay, 3, {6, 6}))).ok);
    const uint64_t h = f.c->hash();
    ecs::Registry reg2;
    auto replayed = replay(reg2, f.chunk, lib, 7, f.c->log());
    REQUIRE(replayed);
    CHECK(replayed->hash() == h);
    CHECK(replayed->daylight_lights().size() == 1);

    auto contains = [](const std::string& rel, const char* needle) {
        std::ifstream in(kRoot + "/" + rel);
        REQUIRE(in.good());
        std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return all.find(needle) != std::string::npos;
    };
    const std::string pin_suspended = std::string("0x40c5e7a2") + "531bae06";
    const std::string pin_plain = std::string("0x67bca967") + "7135717d";
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", pin_suspended.c_str()));
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", pin_plain.c_str()));
    CHECK(contains("engine/rules/tests/spell_batch_zg_tests.cpp", "0x2d92e256d65f9a70"));
    {
        std::ifstream g(kRoot + "/scenarios/wyrmling_breath/golden.txt");
        REQUIRE(g.good());
        std::string all((std::istreambuf_iterator<char>(g)), std::istreambuf_iterator<char>());
        CHECK(all.find("digest e3a911c69efcd4bc") != std::string::npos);
    }
    CHECK(kSimEventSchemaVersion == 14);
    CHECK(assets::kMonsterSchemaVersion == 7);
    CHECK_FALSE(contains("engine/core/sim/src/combat.cpp", "byte(0xF3)"));
    CHECK_FALSE(contains("engine/core/sim/src/combat.cpp", "byte(0xF2)"));
}
