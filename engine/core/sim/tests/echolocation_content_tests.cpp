// Echolocation (CONTENT_CONVENTIONS §79; SRD 5.1 bat, giant bat, swarm of bats, darkmantle, killer whale): "The <creature>
// can't use its blindsight while deafened." The open loader kind `echolocation` sets Combatant::echolocation; rules5e
// derive_sight and the sim's per-viewer senses read the creature's blindsight as 0 while it is Deafened. Static data: no
// hash tag, goldens unchanged.
#include <doctest/doctest.h>

#include <fstream>
#include <string>

#include "rules5e/types.hpp"
#include "sample_set.hpp"
#include "sim/content.hpp"
#include "sim/visibility.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::Combatant;
using rules5e::Condition;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
// Every authored SRD 5.1 monster that prints Echolocation, with its blindsight range. Bat (SM1) joins when it lands.
struct Echo { const char* id; uint16_t blindsight; };
const Echo kEcho[] = {{"srd51.monster.giant_bat", 60}, {"srd51.monster.swarm_of_bats", 60},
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
