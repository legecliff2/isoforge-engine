// Echolocation (CONTENT_CONVENTIONS §79; SRD 5.1 bat, giant bat, swarm of bats, darkmantle, killer whale): "The <creature>
// can't use its blindsight while deafened." The open loader kind `echolocation` sets Combatant::echolocation; rules5e
// derive_sight and the sim's per-viewer senses read the creature's blindsight as 0 while it is Deafened. Static data: no
// hash tag, goldens unchanged.
#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "rules5e/types.hpp"
#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/light_driver.hpp"
#include "sim/visibility.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::Combatant;
using rules5e::Condition;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
// The five SRD 5.1 monsters that print Echolocation (all carry the kind), with blindsight range.
struct Echo { const char* id; uint16_t blindsight; };
const Echo kEcho[] = {{"srd51.monster.bat", 60}, {"srd51.monster.giant_bat", 60}, {"srd51.monster.swarm_of_bats", 60},
                      {"srd51.monster.darkmantle", 60}, {"srd51.monster.killer_whale", 120}};
// Blindsight without Echolocation: it keeps working while deafened.
const Echo kControl[] = {{"srd51.monster.hunter_shark", 30}, {"srd51.monster.shrieker", 30}, {"srd51.monster.grimlock", 30},
                         {"srd51.monster.shambling_mound", 60}};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json trait(Json effect = Json({{"kind", "echolocation"}}), const char* id = "echolocation") {
    return {{"id", id}, {"name", "Echolocation"}, {"description", "The bat can't use its blindsight while deafened."}, {"effect", effect}};
}
Json beast(const std::string& id, bool echo, const char* schema = "monster@5") {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = schema;
    m["id"] = id;
    m["senses"]["blindsight"] = 60;
    if (echo) m["traits"].push_back(trait());
    return m;
}
}  // namespace

TEST_CASE("echolocation loader: the authored Echolocation monsters are flagged; other blindsight is not") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const Echo& e : kEcho) {
        const auto* a = lib.find(e.id);
        REQUIRE_MESSAGE(a, e.id);
        CHECK_MESSAGE(a->base.echolocation, e.id);
        CHECK_MESSAGE(a->base.blindsight_ft == e.blindsight, e.id);
        for (const auto& u : a->unsupported_features)   // other traits may be descriptive; echolocation is a registered kind
            CHECK_MESSAGE(u.find("(echolocation)") == std::string::npos, u);
    }
    for (const Echo& e : kControl) {
        const auto* a = lib.find(e.id);
        REQUIRE_MESSAGE(a, e.id);
        CHECK_MESSAGE(!a->base.echolocation, e.id);
        CHECK_MESSAGE(a->base.blindsight_ft == e.blindsight, e.id);
    }
}

TEST_CASE("echolocation content: blindsight is off while Deafened and back when it ends; the control keeps it") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const Echo& e : kEcho) {
        Combatant c = lib.find(e.id)->base;
        CHECK_MESSAGE(c.blindsight_in_use_ft() == e.blindsight, e.id);
        CHECK_MESSAGE(senses_of(c).blindsight_ft == e.blindsight, e.id);
        rules5e::add_condition(c, Condition::Deafened);
        CHECK_MESSAGE(c.blindsight_in_use_ft() == 0, e.id);
        CHECK_MESSAGE(senses_of(c).blindsight_ft == 0, e.id);
        CHECK_MESSAGE(c.blindsight_ft == e.blindsight, e.id);   // the stat block is unchanged
        rules5e::remove_condition(c, Condition::Deafened);
        CHECK_MESSAGE(c.blindsight_in_use_ft() == e.blindsight, e.id);
        CHECK_MESSAGE(senses_of(c).blindsight_ft == e.blindsight, e.id);
    }
    for (const Echo& e : kControl) {
        Combatant c = lib.find(e.id)->base;
        rules5e::add_condition(c, Condition::Deafened);
        CHECK_MESSAGE(c.blindsight_in_use_ft() == e.blindsight, e.id);
        CHECK_MESSAGE(senses_of(c).blindsight_ft == e.blindsight, e.id);
    }
}

TEST_CASE("echolocation loader: open kind at @3 / @4 / @5; once per document; unknown key and character refused") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const auto& m : {beast("t.plain", false), beast("t.ec", true), beast("t.ec4", true, "monster@4"),
                          beast("t.ec3", true, "monster@3")}) {
        const auto e = lib.add(m, "monster");
        REQUIRE_MESSAGE(!e, e.value_or(""));
    }
    CHECK_FALSE(lib.find("t.plain")->base.echolocation);   // blindsight 60 and no trait: not gated
    CHECK(lib.find("t.plain")->base.blindsight_ft == 60);
    CHECK(lib.find("t.ec")->base.echolocation);
    CHECK(lib.find("t.ec")->unsupported_features.empty());   // a registered kind
    CHECK(lib.find("t.ec4")->base.echolocation);
    CHECK(lib.find("t.ec3")->base.echolocation);

    Json twice = beast("t.twice", true);
    twice["traits"].push_back(trait(Json({{"kind", "echolocation"}}), "echolocation_2"));
    REQUIRE_FALSE(lib.add(twice, "monster"));
    CHECK(lib.find("t.twice")->base.echolocation);

    Json extra = beast("t.extra", false);
    extra["traits"].push_back(trait(Json({{"kind", "echolocation"}, {"note", 1}})));
    const auto e = lib.add(extra, "monster");
    REQUIRE(e);
    CHECK(e->find("unknown key 'note'") != std::string::npos);

    Json ch = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    ch["id"] = "t.ec_pc";
    ch["features"].push_back(trait());
    const auto pc_err = lib.add(ch, "character");
    REQUIRE(pc_err);
    CHECK(pc_err->find("only valid on monsters") != std::string::npos);
}

// End to end through a real Combat (sim positions, LightDriver, the sight_facts_of facts fed to derive_sight): an invisible goblin 25 ft away.
// Blindsight sees through invisibility; a deafened echolocator is back to hearing alone (Deafened: it cannot hear, so it does
// not perceive the goblin at all), and recovers when Deafened ends. A control with blindsight and no Echolocation still sees it.
namespace {
rules5e::Combatant* poke(Combat& c, CombatantId id) {
    return const_cast<rules5e::Combatant*>(rules5e::find(c.state(), id));
}
struct Arena {
    ecs::Registry reg;
    world::Chunk chunk;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    Arena(const ContentLibrary& lib, const char* who) {
        chunk = world::Chunk{};   // value-initialised: the other layers are empty
        chunk.coord = {5, 5, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        const std::pair<const char*, Vec2i> spawns[] = {{who, Vec2i{5, 5}}, {"srd51.monster.goblin", Vec2i{10, 5}}};  // clear of the Large / Huge footprints
        for (std::size_t i = 0; i < 2; ++i)
            chunk.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(chunk.coord, uint32_t(i)), ""});
        chunk.spawns[1].overrides_json = R"({"team":"party"})";
        chunk.content_hash = world::compute_content_hash(chunk);
        std::string err;
        c = Combat::create(reg, chunk, lib, 1, &err);
        REQUIRE_MESSAGE(c, who << ": " << err);
        LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = Ambient{AmbientKind::None, Light::Bright};
        driver = std::make_unique<LightDriver>(std::move(in));
        c->attach_light_driver(driver.get());
        REQUIRE(driver->latest());
    }
    CombatantId me() const { return chunk.spawns[0].stable_id; }
    CombatantId foe() const { return chunk.spawns[1].stable_id; }
};
rules5e::Sight look(const Arena& a) {
    return rules5e::derive_sight(*rules5e::find(a.c->state(), a.me()), a.c->sight_facts_of(a.me(), a.foe()));
}
}  // namespace

TEST_CASE("echolocation end to end: a deafened echolocator loses blindsight through Combat; the control keeps it") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const Echo& e : kEcho) {
        INFO(e.id);
        Arena a(lib, e.id);
        poke(*a.c, a.foe())->conditions |= rules5e::bit(Condition::Invisible);
        CHECK(a.c->sight_facts_of(a.me(), a.foe()).subject_invisible);
        auto s = look(a);
        CHECK(s.can_see);
        CHECK(s.sense == rules5e::Sense::Blindsight);
        poke(*a.c, a.me())->conditions |= rules5e::bit(Condition::Deafened);
        s = look(a);
        CHECK_FALSE(s.can_see);
        CHECK_FALSE(s.perceives);
        CHECK(s.sense == rules5e::Sense::None);
        poke(*a.c, a.me())->conditions &= ~rules5e::bit(Condition::Deafened);
        s = look(a);
        CHECK(s.can_see);
        CHECK(s.sense == rules5e::Sense::Blindsight);
    }
    for (const Echo& e : kControl) {
        INFO(e.id);
        Arena a(lib, e.id);
        poke(*a.c, a.foe())->conditions |= rules5e::bit(Condition::Invisible);
        poke(*a.c, a.me())->conditions |= rules5e::bit(Condition::Deafened);
        const auto s = look(a);
        CHECK(s.can_see);
        CHECK(s.sense == rules5e::Sense::Blindsight);
    }
}
