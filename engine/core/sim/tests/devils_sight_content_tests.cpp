// Devil's Sight content and the shared sight / fog guard (CONTENT_CONVENTIONS §81).
#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <string>

#include "rules5e_content/spell_loader.hpp"
#include "sim/combat.hpp"
#include "sim/light_driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using rules5e::spell_id_of;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kMage = "t.ds.mage";
const char* kDevil = "t.ds.devil";
const char* kWatch = "t.ds.watcher";
const char* kNear = "t.ds.near";
const char* kFar = "t.ds.far";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json monster_file(const char* name) { return load_json(std::string("content/packs/srd51.core/monsters/") + name + ".json"); }

ContentLibrary make_lib() {
    ContentLibrary lib;
    Json spell = load_json("tests/validate/fixtures/zones/spells/darkness.json");
    spell["id"] = "t.ds.spell.darkness";
    auto se = lib.add_spell(spell);
    REQUIRE_MESSAGE(!se, se.value_or(""));
    Json mage = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    mage["$schema"] = "character@4";
    mage["id"] = kMage;
    mage["hit_points"]["average"] = 40;
    mage["spellcasting"] = {{"ability", "int"}, {"caster_level", 5}, {"dc", 15}, {"slots", {{"2", 2}}},
                            {"spells", {"t.ds.spell.darkness"}}};
    REQUIRE_FALSE(lib.add(mage, "character"));
    Json base = monster_file("goblin");
    base["$schema"] = "monster@5";
    auto add_m = [&](const char* id, bool devil, int dv) {
        Json m = base;
        m["id"] = id;
        m["senses"] = {{"darkvision", dv}, {"passive_perception", 10}};
        if (devil) {
            m["traits"].push_back({{"id", "devils_sight"},
                                   {"name", "Devil's Sight"},
                                   {"description", "test"},
                                   {"effect", {{"kind", "devils_sight"}}}});
        }
        auto e = lib.add(m, "monster");
        REQUIRE_MESSAGE(!e, e.value_or(""));
    };
    add_m(kDevil, true, 120);
    add_m(kWatch, false, 120);
    add_m(kNear, false, 0);
    add_m(kFar, false, 0);
    return lib;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    explicit Fight(const ContentLibrary& lib) {
        chunk = {};   // TileCell has no default initialiser; a default-initialised chunk has garbage sight flags
        chunk.coord = {0, 0, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        struct Sp { const char* id; Vec2i at; const char* team; };
        const Sp sps[] = {{kMage, {20, 16}, "party"}, {kDevil, {1, 16}, "devils"}, {kWatch, {1, 17}, "watchers"},
                          {kNear, {25, 16}, "foes"}, {kFar, {26, 16}, "foes"}};
        for (std::size_t i = 0; i < 5; ++i) {
            chunk.spawns.push_back({sps[i].id, sps[i].at, world::spawn_stable_id(chunk.coord, uint32_t(i)),
                                    std::string("{\"team\":\"") + sps[i].team + "\"}"});
        }
        chunk.content_hash = world::compute_content_hash(chunk);
        c = Combat::create(reg, chunk, lib, 11);
        REQUIRE(c);
        LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = Ambient{AmbientKind::None, Light::Dark};
        driver = std::make_unique<LightDriver>(std::move(in));
        c->attach_light_driver(driver.get());
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    void advance_to(CombatantId who) {
        for (int i = 0; i < 12 && rules5e::current_actor(c->state()) != who; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            auto r = c->submit(e);
            while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
            REQUIRE(r.ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
};

bool seen(const LightDriver& d, uint8_t team, int x, int y) {
    for (const auto& tv : d.visibility().teams()) {
        if (tv.team != team) continue;
        for (const auto& ch : tv.chunks)
            if (ch.coord == world::ChunkCoord{0, 0, 0}) return ch.seen_now.test(x, y);
    }
    return false;
}
}  // namespace

TEST_CASE("devil's sight: the six authored devils are flagged and old content is not") {
    ContentLibrary lib;
    for (const char* name : {"barbed_devil", "bearded_devil", "bone_devil", "horned_devil", "ice_devil", "lemure", "goblin"}) {
        auto e = lib.add(monster_file(name), "monster");
        REQUIRE_MESSAGE(!e, e.value_or(""));
        const bool devil = std::string(name) != "goblin";
        CHECK(lib.find(std::string("srd51.monster.") + name)->base.devils_sight == devil);
        CHECK(lib.find(std::string("srd51.monster.") + name)->base.darkvision_ft == (devil ? 120 : 60));
    }
    Json bad = monster_file("goblin");
    bad["id"] = "t.ds.old";
    bad["$schema"] = "monster@4";
    bad["traits"].push_back({{"id", "devils_sight"}, {"name", "Devil's Sight"}, {"description", "x"},
                             {"effect", {{"kind", "devils_sight"}}}});
    auto e = lib.add(bad, "monster", "", 4);
    REQUIRE(e);
    CHECK(e->find("needs a monster@5 file") != std::string::npos);
    Json pc = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    pc["id"] = "t.ds.pc";
    pc["traits"] = Json::array({{{"id", "devils_sight"}, {"name", "Devil's Sight"}, {"description", "x"},
                                 {"effect", {{"kind", "devils_sight"}}}}});
    e = lib.add(pc, "character");
    REQUIRE(e);
    CHECK(e->find("only valid on monsters") != std::string::npos);
}

TEST_CASE("devil's sight: 120 ft sees through magical darkness, 125 ft does not; fog agrees") {
    ContentLibrary lib = make_lib();
    Fight f(lib);
    const CombatantId mage = f.id(0), devil = f.id(1), watch = f.id(2), near = f.id(3), far = f.id(4);
    CHECK(f.c->distance_tiles(devil, near) * 5 == 120);
    CHECK(f.c->distance_tiles(devil, far) * 5 == 125);
    CHECK(f.c->distance_tiles(watch, near) * 5 == 120);
    CHECK(f.c->distance_tiles(watch, far) * 5 == 125);
    f.advance_to(mage);
    Command cast;
    cast.request = {mage, ActionKind::CastSpell, mage};
    cast.request.spell_id = spell_id_of("t.ds.spell.darkness");
    cast.request.spell_level = 2;
    cast.request.has_zone_dest = true;
    cast.request.zone_x = 24;   // empty tile; the 15 ft sphere still covers (25,16) and (26,16)
    cast.request.zone_y = 16;
    auto r = f.c->submit(cast);
    while (r.ok && r.needs) r = f.c->decide({r.needs->window_seq, false, 0});
    REQUIRE_MESSAGE(r.ok, r.error);

    const auto* dv = rules5e::find(f.c->state(), devil);
    const auto* wv = rules5e::find(f.c->state(), watch);
    REQUIRE(dv);
    REQUIRE(wv);
    const rules5e::Sight devil_near = rules5e::derive_sight(*dv, f.c->sight_facts_of(devil, near));
    CHECK(devil_near.can_see);
    CHECK(devil_near.obscured == rules5e::Obscured::Light);
    CHECK(rules5e::passive_sight_penalty(devil_near) == -5);
    const rules5e::Sight devil_far = rules5e::derive_sight(*dv, f.c->sight_facts_of(devil, far));
    CHECK_FALSE(devil_far.can_see);
    const rules5e::Sight watch_near = rules5e::derive_sight(*wv, f.c->sight_facts_of(watch, near));
    CHECK_FALSE(watch_near.can_see);

    CHECK(seen(*f.driver, dv->team, 25, 16));
    CHECK_FALSE(seen(*f.driver, dv->team, 26, 16));
    CHECK_FALSE(seen(*f.driver, wv->team, 25, 16));

    LightSample magical;
    magical.level = Light::Dark;
    magical.flags = light_flags::kMagicalDark;
    LightSample mundane;
    mundane.level = Light::Dark;
    const SenseRanges devil_s = senses_of(*dv);
    const SenseRanges watch_s = senses_of(*wv);
    CHECK(devil_s.devils_sight);
    CHECK_FALSE(watch_s.devils_sight);
    CHECK(perceived_light(magical, devil_s, 120) == Light::Dim);
    CHECK(perceived_light(magical, devil_s, 125) == Light::Dark);
    CHECK(perceived_light(magical, watch_s, 120) == Light::Dark);
    CHECK(perceived_light(mundane, devil_s, 120) == perceived_light(mundane, watch_s, 120));
    CHECK(perceived_light(mundane, devil_s, 120) == Light::Dim);
}
