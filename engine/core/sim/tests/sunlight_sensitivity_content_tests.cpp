// Sunlight Sensitivity content (CONTENT_CONVENTIONS §73): monster@5 trait `sunlight_sensitivity` sets
// Combatant::sunlight_sensitive (kobold and wight; drow, duergar, specter, wraith and drider in P0.3). SRD 5.1: "While in sunlight, the <monster> has disadvantage on attack
// rolls, as well as on Wisdom (Perception) checks that rely on sight." The creature itself in sunlight, never its target.
// No SIM_EVENTS tag. The flag is static content, copied at spawn, not hashed.
#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/light_driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const Json kSun = {{"kind", "sunlight_sensitivity"}};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json creature(const std::string& id, std::vector<Json> effects) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    int i = 0;
    for (Json& e : effects)
        m["traits"].push_back({{"id", "sun_" + std::to_string(i++)}, {"name", "Sunlight Sensitivity"},
                               {"description", "test"}, {"effect", std::move(e)}});
    return m;
}
std::optional<std::string> add(ContentLibrary& lib, const Json& m, int version = 5) { return lib.add(m, "monster", "", version); }

world::Chunk arena(std::vector<std::pair<std::string, Vec2i>> spawns) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}
rules5e::Combatant* poke(Combat& c, CombatantId id) {
    return const_cast<rules5e::Combatant*>(rules5e::find(c.state(), id));
}
int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}

// A bright arena (sunlight, or the same brightness with no sunlight). The creature under test is spawn 0 (monster team), the
// target spawn 1 (a goblin on the party team).
struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    Fight(const ContentLibrary& lib, const char* who, bool sunlit, uint64_t seed) {
        chunk = arena({{who, Vec2i{5, 5}}, {"srd51.monster.goblin", Vec2i{6, 5}}});
        chunk.spawns[1].overrides_json = R"({"team":"party"})";
        c = Combat::create(reg, chunk, lib, seed);
        REQUIRE(c);
        LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = rules5e_ambient(sunlit);
        driver = std::make_unique<LightDriver>(std::move(in));
        c->attach_light_driver(driver.get());
        REQUIRE(driver->latest());
    }
    static Ambient rules5e_ambient(bool sunlit) { return Ambient{sunlit ? AmbientKind::Sun : AmbientKind::None, Light::Bright}; }
    CombatantId me() const { return chunk.spawns[0].stable_id; }
    CombatantId foe() const { return chunk.spawns[1].stable_id; }
    void to_me() {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me(); ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == me());
    }
    // The rules events of the step that `cmd` runs, as (kind, a, b, c).
    std::vector<std::tuple<int, int, int, int>> run(Command cmd) {
        const std::size_t before = c->events().size();
        const auto res = c->submit(cmd);
        REQUIRE_MESSAGE(res.ok, res.error);
        std::vector<std::tuple<int, int, int, int>> out;
        for (std::size_t i = before; i < c->events().size(); ++i) {
            const auto& e = c->events()[i];
            if (e.kind == SimEvent::Kind::Rules)
                out.emplace_back(int(e.rules.kind), int(e.rules.a), int(e.rules.b), int(e.rules.c));
        }
        return out;
    }
};

using Events = std::vector<std::tuple<int, int, int, int>>;

Events attack_events(const ContentLibrary& lib, const char* who, const char* weapon, bool sunlit, bool sensitive,
                     bool poisoned, uint64_t seed) {
    Fight f(lib, who, sunlit, seed);
    poke(*f.c, f.me())->sunlight_sensitive = sensitive;
    if (poisoned) poke(*f.c, f.me())->conditions |= rules5e::bit(Condition::Poisoned);   // attack rolls at disadvantage
    f.to_me();
    const int idx = attack_index(*poke(*f.c, f.me()), weapon);
    REQUIRE(idx >= 0);
    Command cmd;
    cmd.request = {f.me(), ActionKind::Attack, f.foe(), uint8_t(idx)};
    return f.run(cmd);
}

Events perception_events(const ContentLibrary& lib, const char* who, bool sunlit, bool sensitive, uint8_t senses,
                         CombatantId target, rules5e::RollMode mode, uint64_t seed) {
    Fight f(lib, who, sunlit, seed);
    poke(*f.c, f.me())->sunlight_sensitive = sensitive;
    f.to_me();
    Command cmd;
    cmd.request = {f.me(), ActionKind::AbilityCheck};
    cmd.request.skill = rules5e::Skill::Perception;
    cmd.request.dc = 15;
    cmd.request.check_mode = mode;
    cmd.request.perception_senses = senses;
    cmd.request.target = target ? f.foe() : 0;
    return f.run(cmd);
}
}  // namespace

TEST_CASE("sunlight sensitivity loader: the flag on kobold and wight, an identical second declaration, refusals") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const char* id : {"srd51.monster.kobold", "srd51.monster.wight", "srd51.monster.drow", "srd51.monster.duergar",
                           "srd51.monster.specter", "srd51.monster.wraith", "srd51.monster.drider"}) {
        const auto* a = lib.find(id);
        REQUIRE(a);
        CHECK(a->base.sunlight_sensitive);
    }
    const auto* gob = lib.find("srd51.monster.goblin");
    REQUIRE(gob);
    CHECK_FALSE(gob->base.sunlight_sensitive);
    // Not this kind: shadow's Sunlight Weakness is a wider trait (attack rolls, ability checks and saving throws).
    CHECK_FALSE(lib.find("srd51.monster.shadow")->base.sunlight_sensitive);

    REQUIRE_FALSE(add(lib, creature("t.sun_twice", {kSun, kSun})));
    const auto* twice = lib.find("t.sun_twice");
    REQUIRE(twice);
    CHECK(twice->base.sunlight_sensitive);

    auto err = [&](const char* id, Json e, int v = 5) {
        const auto r = add(lib, creature(id, {std::move(e)}), v);
        REQUIRE(r);
        return *r;
    };
    CHECK(err("t.e_key", {{"kind", "sunlight_sensitivity"}, {"note", 1}}).find("unknown key 'note'") != std::string::npos);
    CHECK(err("t.e_ver", kSun, 4).find("needs a monster@5 file") != std::string::npos);

    Json ch = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    ch["id"] = "t.sun_pc";
    ch["features"].push_back({{"id", "sun"}, {"name", "Sunlight Sensitivity"}, {"description", "test"}, {"effect", kSun}});
    ContentLibrary pcs;
    REQUIRE(pcs.load(sample_set()).empty());
    const auto pc_err = pcs.add(ch, "character");
    REQUIRE(pc_err);
    CHECK(pc_err->find("only valid on monsters") != std::string::npos);
}

TEST_CASE("sunlight sensitivity: the flag is not in Combat::hash") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    auto ch = arena({{"srd51.monster.kobold", Vec2i{5, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 11);
    REQUIRE(c);
    const CombatantId id = ch.spawns[0].stable_id;
    const uint64_t h0 = c->hash();
    const uint64_t l0 = c->log_hash();
    rules5e::Combatant* k = poke(*c, id);
    REQUIRE(k->sunlight_sensitive);
    k->sunlight_sensitive = false;
    CHECK(c->hash() == h0);
    CHECK(c->log_hash() == l0);
}

TEST_CASE("sunlight sensitivity: the sim reports the creature's own tile as sunlit (viewer), the target's as subject") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Fight sun(lib, "srd51.monster.kobold", true, 1);
    const auto sf = sun.c->sight_facts_of(sun.me(), sun.foe());
    CHECK(sf.viewer.sunlight);
    CHECK(sf.subject.sunlight);
    Fight shade(lib, "srd51.monster.kobold", false, 1);
    const auto nf = shade.c->sight_facts_of(shade.me(), shade.foe());
    CHECK_FALSE(nf.viewer.sunlight);
    CHECK_FALSE(nf.subject.sunlight);
}

TEST_CASE("sunlight sensitivity: kobold and wight attack at disadvantage in sunlight, normally out of it") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const auto& [who, weapon] : {std::pair<const char*, const char*>{"srd51.monster.kobold", "dagger"},
                                      std::pair<const char*, const char*>{"srd51.monster.wight", "longsword"}}) {
        int differ = 0;
        for (uint64_t seed = 1; seed <= 40; ++seed) {
            INFO(who << " seed " << seed);
            const Events plain = attack_events(lib, who, weapon, false, true, false, seed);
            // In sunlight: the same rolls as an attacker with disadvantage from any other source.
            CHECK(attack_events(lib, who, weapon, true, true, false, seed) == attack_events(lib, who, weapon, false, true, true, seed));
            differ += int(attack_events(lib, who, weapon, true, true, false, seed) != plain);
            // Not in sunlight: unchanged. The flag off in sunlight: unchanged (the flag is what does it).
            CHECK(attack_events(lib, who, weapon, false, true, false, seed) == plain);
            CHECK(attack_events(lib, who, weapon, true, false, false, seed) == plain);
        }
        CHECK(differ > 0);
    }
    // A creature without the trait is unaffected by sunlight.
    for (uint64_t seed = 1; seed <= 40; ++seed)
        CHECK(attack_events(lib, "srd51.monster.goblin", "scimitar", true, false, false, seed) ==
              attack_events(lib, "srd51.monster.goblin", "scimitar", false, false, false, seed));
}

TEST_CASE("sunlight sensitivity: Wisdom (Perception) checks that rely on sight are at disadvantage in sunlight") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    using rules5e::RollMode;
    int differ = 0;
    for (uint64_t seed = 1; seed <= 40; ++seed) {
        INFO("seed " << seed);
        for (const char* who : {"srd51.monster.kobold", "srd51.monster.wight"}) {
            for (CombatantId target : {CombatantId(1), CombatantId(0)}) {   // 1 = the goblin, 0 = no subject
                const Events normal = perception_events(lib, who, false, true, rules5e::kKeenSight, target, RollMode::Normal, seed);
                const Events dis = perception_events(lib, who, false, true, rules5e::kKeenSight, target, RollMode::Disadvantage, seed);
                differ += int(normal != dis);
                CHECK(perception_events(lib, who, true, true, rules5e::kKeenSight, target, RollMode::Normal, seed) == dis);
                // Not in sunlight, or without the trait: a normal roll.
                CHECK(perception_events(lib, who, false, true, rules5e::kKeenSight, target, RollMode::Normal, seed) == normal);
                CHECK(perception_events(lib, who, true, false, rules5e::kKeenSight, target, RollMode::Normal, seed) == normal);
                // A check that does not rely on sight is unaffected in sunlight.
                CHECK(perception_events(lib, who, true, true, rules5e::kKeenHearing, target, RollMode::Normal, seed) ==
                      perception_events(lib, who, true, false, rules5e::kKeenHearing, target, RollMode::Normal, seed));
            }
        }
    }
    CHECK(differ > 0);
}
