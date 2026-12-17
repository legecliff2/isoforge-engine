// Sim-level Devil's Sight (CONTENT_CONVENTIONS §85). An authored lemure is spawned through Combat::create.
// Fog Cloud and Darkness are the pack spells, cast as zone spells. Sight facts and the team mask are read
// back from that cast. Nothing here assigns obscurement, magical darkness, or the Devil's Sight flag.
#include <doctest/doctest.h>

#include <algorithm>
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
using rules5e::Obscured;
using rules5e::Sense;
using rules5e::spell_id_of;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kLemure = "srd51.monster.lemure";
const char* kGob = "srd51.monster.goblin";
const char* kNear = "t.ds.sim.near";
const char* kFar = "t.ds.sim.far";
const char* kFog = "srd51.spell.fog_cloud";
const char* kDark = "srd51.spell.darkness";
const Vec2i kLemureAt{4, 16};
const Vec2i kCloseAt{5, 16};    // in the cloud with the lemure (5 ft)
const Vec2i kEdgeAt{28, 16};    // 120 ft: Devil's Sight range, inside the far Darkness
const Vec2i kPastAt{29, 16};    // 125 ft: past darkvision, inside the same Darkness

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json caster(const char* id) {
    Json m = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    m["$schema"] = "character@4";
    m["id"] = id;
    m["hit_points"]["average"] = 40;
    m["spellcasting"] = {{"ability", "int"},
                         {"caster_level", 5},
                         {"dc", 15},
                         {"slots", {{"1", 2}, {"2", 2}}},
                         {"spells", {kFog, kDark}}};
    return m;
}

ContentLibrary make_lib() {
    ContentLibrary lib;
    for (const char* spell : {kFog, kDark}) {
        auto e = lib.add_spell(load_json(std::string("content/packs/srd51.core/spells/") +
                                         (std::string(spell) == kFog ? "fog_cloud.json" : "darkness.json")));
        REQUIRE_MESSAGE(!e, e.value_or(""));
    }
    for (const char* id : {kNear, kFar}) {
        auto e = lib.add(caster(id), "character");
        REQUIRE_MESSAGE(!e, e.value_or(""));
    }
    for (const char* name : {"lemure", "goblin"}) {
        auto e = lib.add(load_json(std::string("content/packs/srd51.core/monsters/") + name + ".json"), "monster");
        REQUIRE_MESSAGE(!e, e.value_or(""));
    }
    return lib;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    explicit Fight(const ContentLibrary& lib) {
        chunk = {};
        chunk.coord = {0, 0, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        struct Sp {
            const char* id;
            Vec2i at;
            const char* team;
        };
        const Sp sps[] = {{kLemure, kLemureAt, "lemures"}, {kGob, kCloseAt, "foes"}, {kGob, kEdgeAt, "foes"},
                          {kGob, kPastAt, "foes"},          {kNear, {4, 8}, "party"}, {kFar, {28, 8}, "party"}};
        for (std::size_t i = 0; i < 6; ++i) {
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
    void cast_zone(const char* spell, uint8_t level, Vec2i at) {
        Command cmd;
        cmd.request = {rules5e::current_actor(c->state()), ActionKind::CastSpell, rules5e::current_actor(c->state())};
        cmd.request.spell_id = spell_id_of(spell);
        cmd.request.spell_level = level;
        cmd.request.has_zone_dest = true;
        cmd.request.zone_x = at.x;
        cmd.request.zone_y = at.y;
        auto r = settle(c->submit(cmd));
        REQUIRE_MESSAGE(r.ok, r.error);
    }
};

rules5e::Sight look(const Fight& f, CombatantId viewer, CombatantId subject) {
    const auto* v = rules5e::find(f.c->state(), viewer);
    REQUIRE(v);
    return rules5e::derive_sight(*v, f.c->sight_facts_of(viewer, subject));
}

bool seen(const LightDriver& d, uint8_t team, Vec2i t) {
    for (const auto& tv : d.visibility().teams()) {
        if (tv.team != team) continue;
        for (const auto& ch : tv.chunks)
            if (ch.coord == world::ChunkCoord{0, 0, 0}) return ch.seen_now.test(t.x, t.y);
    }
    return false;
}

bool zone_covers(const Combat& c, const rules5e::ActiveZone& z, Vec2i t) {
    const std::vector<Vec2i> tiles = c.zone_tiles(z);
    return std::find(tiles.begin(), tiles.end(), t) != tiles.end();
}
}  // namespace

TEST_CASE("devil's sight: an authored lemure sees through cast Darkness and not through cast Fog Cloud") {
    const ContentLibrary lib = make_lib();
    Fight f(lib);
    const CombatantId lemure = f.id(0), close = f.id(1), edge = f.id(2), past = f.id(3);
    const CombatantId near = f.id(4), far = f.id(5);
    CHECK(f.c->distance_tiles(lemure, close) * 5 == 5);
    CHECK(f.c->distance_tiles(lemure, edge) * 5 == 120);
    CHECK(f.c->distance_tiles(lemure, past) * 5 == 125);

    const auto* spawned = rules5e::find(f.c->state(), lemure);
    REQUIRE(spawned);
    CHECK(spawned->devils_sight);
    CHECK(spawned->darkvision_ft == 120);
    const uint8_t team = spawned->team;

    // No zone yet: darkvision sees the neighbor in mundane darkness. The casts below are what change that.
    CHECK(look(f, lemure, close).can_see);

    f.advance_to(near);
    f.cast_zone(kFog, 1, kLemureAt);   // pack Fog Cloud, 20 ft sphere on the lemure
    REQUIRE(f.c->state().zones.size() == 1);
    CHECK(f.c->state().zones[0].spell_id == spell_id_of(kFog));
    CHECK(zone_covers(*f.c, f.c->state().zones[0], kLemureAt));
    CHECK(zone_covers(*f.c, f.c->state().zones[0], kCloseAt));
    CHECK_FALSE(zone_covers(*f.c, f.c->state().zones[0], kEdgeAt));
    {
        const rules5e::SightFacts facts = f.c->sight_facts_of(lemure, close);
        CHECK(facts.subject.obscured == Obscured::Heavy);
        CHECK_FALSE(facts.subject.magical_darkness);   // fog, not the Darkness spell
        const rules5e::Sight blocked = look(f, lemure, close);
        CHECK_FALSE(blocked.can_see);
        CHECK(blocked.sense == Sense::None);
        CHECK_FALSE(seen(*f.driver, team, kCloseAt));
        // The 120 ft goblin stands in clear tiles. The line still crosses the cloud, so the lemure cannot see through it.
        const rules5e::SightFacts through = f.c->sight_facts_of(lemure, edge);
        CHECK(through.between == Obscured::Heavy);
        CHECK_FALSE(through.between_heavy_only_magical);
        CHECK_FALSE(look(f, lemure, edge).can_see);
    }

    f.end_turn();
    f.advance_to(near);
    f.cast_zone(kDark, 2, kLemureAt);   // concentration: this Darkness replaces the Fog Cloud
    REQUIRE(f.c->state().zones.size() == 1);
    CHECK(f.c->state().zones[0].spell_id == spell_id_of(kDark));
    CHECK(zone_covers(*f.c, f.c->state().zones[0], kLemureAt));
    CHECK(zone_covers(*f.c, f.c->state().zones[0], kCloseAt));
    {
        const rules5e::SightFacts facts = f.c->sight_facts_of(lemure, close);
        CHECK(facts.subject.magical_darkness);
        CHECK(facts.subject.obscured == Obscured::Heavy);   // the spell's own heavy flag; Devil's Sight lifts it
        const rules5e::Sight sees = look(f, lemure, close);
        CHECK(sees.can_see);
        CHECK(sees.sense == Sense::Sight);
        CHECK(sees.obscured == Obscured::Light);   // dim light inside darkvision, not blindness
        CHECK(rules5e::passive_sight_penalty(sees) == -5);
        CHECK(seen(*f.driver, team, kCloseAt));
    }

    f.advance_to(far);
    f.cast_zone(kDark, 2, kEdgeAt);   // a second caster's Darkness, covering the 120 ft and 125 ft tiles
    REQUIRE(f.c->state().zones.size() == 2);
    const rules5e::ActiveZone* far_zone = nullptr;
    for (const auto& z : f.c->state().zones)
        if (zone_covers(*f.c, z, kEdgeAt)) far_zone = &z;
    REQUIRE(far_zone);
    CHECK(far_zone->spell_id == spell_id_of(kDark));
    CHECK(zone_covers(*f.c, *far_zone, kPastAt));
    CHECK_FALSE(zone_covers(*f.c, *far_zone, kLemureAt));
    {
        const rules5e::SightFacts at_range = f.c->sight_facts_of(lemure, edge);
        CHECK(at_range.subject.magical_darkness);
        CHECK(at_range.distance_ft == 120);
        const rules5e::Sight sees = look(f, lemure, edge);
        CHECK(sees.can_see);
        CHECK(sees.obscured == Obscured::Light);
        CHECK(seen(*f.driver, team, kEdgeAt));

        const rules5e::SightFacts too_far = f.c->sight_facts_of(lemure, past);
        CHECK(too_far.subject.magical_darkness);
        CHECK(too_far.distance_ft == 125);
        CHECK_FALSE(look(f, lemure, past).can_see);
        CHECK_FALSE(seen(*f.driver, team, kPastAt));
    }
}
