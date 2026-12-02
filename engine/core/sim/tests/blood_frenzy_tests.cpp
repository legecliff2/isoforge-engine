// Blood Frenzy (CONTENT_CONVENTIONS §78; SRD 5.1 quipper, sahuagin, swarm of quippers, hunter shark, giant shark): "The
// <subject> has advantage on melee attack rolls against any creature that doesn't have all its hit points." The open loader
// kind `blood_frenzy` fills the rules5e roll trait {Attack, Advantage, kWhenTargetDamaged | kWhenMeleeAttack}; rules compares
// hp to effective_hp_max (temporary hit points do not count). Static data: no hash tag, goldens unchanged.
#include <doctest/doctest.h>

#include <fstream>
#include <string>

#include "rules5e/traits.hpp"
#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kFighter = "srd51.character.fighter_1";
const uint16_t kMask = uint16_t(rules5e::kWhenTargetDamaged | rules5e::kWhenMeleeAttack);
const char* kFive[] = {"srd51.monster.quipper", "srd51.monster.sahuagin", "srd51.monster.swarm_of_quippers",
                       "srd51.monster.hunter_shark", "srd51.monster.giant_shark"};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json bf_trait(Json effect = Json({{"kind", "blood_frenzy"}}), const char* id = "blood_frenzy") {
    return {{"id", id},
            {"name", "Blood Frenzy"},
            {"description", "The quipper has advantage on melee attack rolls against any creature that doesn't have all its hit points."},
            {"effect", effect}};
}
// The sample goblin as a test creature, with or without Blood Frenzy.
Json beast(const std::string& id, bool frenzy, const char* schema = "monster@5") {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = schema;
    m["id"] = id;
    m["hit_points"]["average"] = 400;
    if (frenzy) m["traits"].push_back(bf_trait());
    return m;
}
ContentLibrary lib_with(const std::vector<Json>& monsters) {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json tank = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    tank["hit_points"]["average"] = 2000;
    REQUIRE_FALSE(lib.add(tank, "character"));
    for (const Json& d : monsters) { const auto e = lib.add(d, "monster"); REQUIRE_MESSAGE(!e, e.value_or("")); }
    return lib;
}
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
void to_actor(Combat& c, CombatantId who) {
    for (int i = 0; i < 8 && rules5e::current_actor(c.state()) != who; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(c.submit(e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
rules5e::Combatant* poke(Combat& c, CombatantId id) {   // test-only state poke (to-hit / AC / HP), not the trait
    return const_cast<rules5e::Combatant*>(rules5e::find(c.state(), id));
}
int count_bf(const rules5e::Combatant& k) {
    int n = 0;
    for (const auto& t : k.roll_traits)
        if (t.roll == rules5e::TraitRoll::Attack && t.mode == rules5e::RollMode::Advantage && t.when == kMask &&
            t.target_conditions == 0 && t.target_types == 0 && t.save_abilities == 0 && t.save_vs_conditions == 0 &&
            t.save_vs_damage_types == 0)
            ++n;
    return n;
}
int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}
}  // namespace

TEST_CASE("blood_frenzy loader: the five SRD monsters carry exactly the roll trait; absent elsewhere") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    for (const char* id : kFive) {
        const auto* a = lib.find(id);
        REQUIRE_MESSAGE(a, id);
        CHECK_MESSAGE(count_bf(a->base) == 1, id);
        CHECK_MESSAGE(a->base.roll_traits.size() == 1, id);   // none of the five has another roll trait
    }
    for (const char* id : {"srd51.monster.goblin", "srd51.monster.reef_shark", "srd51.monster.wolf"}) {
        const auto* a = lib.find(id);
        REQUIRE_MESSAGE(a, id);
        CHECK_MESSAGE(count_bf(a->base) == 0, id);
    }
}

TEST_CASE("blood_frenzy loader: open kind at @3 / @4 / @5; once per document; unknown key and character refused") {
    auto lib = lib_with({beast("t.plain", false), beast("t.bf", true), beast("t.bf4", true, "monster@4"),
                         beast("t.bf3", true, "monster@3")});
    const auto* plain = lib.find("t.plain");
    REQUIRE(plain);
    CHECK(count_bf(plain->base) == 0);
    const auto* bf = lib.find("t.bf");
    REQUIRE(bf);
    CHECK(count_bf(bf->base) == 1);
    CHECK(bf->unsupported_features.empty());   // a registered kind
    CHECK(count_bf(lib.find("t.bf4")->base) == 1);
    CHECK(count_bf(lib.find("t.bf3")->base) == 1);

    Json twice = beast("t.twice", true);
    twice["traits"].push_back(bf_trait(Json({{"kind", "blood_frenzy"}}), "blood_frenzy_2"));
    REQUIRE_FALSE(lib.add(twice, "monster"));
    CHECK(count_bf(lib.find("t.twice")->base) == 1);

    Json extra = beast("t.extra", false);
    extra["traits"].push_back(bf_trait(Json({{"kind", "blood_frenzy"}, {"note", 1}})));
    const auto e = lib.add(extra, "monster");
    REQUIRE(e);
    CHECK(e->find("unknown key 'note'") != std::string::npos);

    Json ch = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    ch["id"] = "t.bf_pc";
    ch["features"].push_back(bf_trait());
    const auto pc_err = lib.add(ch, "character");
    REQUIRE(pc_err);
    CHECK(pc_err->find("only valid on monsters") != std::string::npos);
}

TEST_CASE("blood_frenzy: real sahuagin melee attacks get it against a damaged target; the thrown spear does not") {
    auto lib = lib_with({});
    auto ch = arena({{"srd51.monster.sahuagin", Vec2i{6, 5}}, {kFighter, Vec2i{5, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 1);
    REQUIRE(c);
    const CombatantId s = ch.spawns[0].stable_id, f = ch.spawns[1].stable_id;
    const auto& sah = *rules5e::find(c->state(), s);
    CHECK(count_bf(sah) == 1);
    auto* fk = poke(*c, f);
    for (const char* w : {"bite", "claws", "spear", "spear_two_handed", "spear_thrown"}) {
        const int i = attack_index(sah, w);
        REQUIRE_MESSAGE(i >= 0, w);
        const bool ranged = sah.attacks[std::size_t(i)].ranged;
        CHECK_MESSAGE(ranged == (std::string(w) == "spear_thrown"), w);
        fk->hp = fk->hp_max;
        CHECK_FALSE(rules5e::attack_trait_modes(sah, *fk, false, ranged).advantage);
        fk->hp = int16_t(fk->hp_max - 1);
        CHECK_MESSAGE(rules5e::attack_trait_modes(sah, *fk, false, ranged).advantage == !ranged, w);
    }
}

// Through Combat::submit with the real content: the attacker needs a natural 20 (to-hit 0 vs AC 21). Against a damaged target a
// melee attack has advantage (~9.75% hits), against a full-HP target it does not (5%). The thrown spear rolls one d20 either
// way, so on the same seeds its outcomes are identical.
namespace {
int hits(const ContentLibrary& lib, const char* who, const char* weapon, bool damaged, Vec2i target_at, int temp_hp = 0) {
    int n = 0;
    for (uint64_t seed = 1; seed <= 400; ++seed) {
        auto ch = arena({{who, Vec2i{5, 5}}, {kFighter, target_at}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const CombatantId a = ch.spawns[0].stable_id, f = ch.spawns[1].stable_id;
        auto* ak = poke(*c, a);
        const int idx = attack_index(*ak, weapon);
        REQUIRE(idx >= 0);
        ak->attacks[std::size_t(idx)].to_hit = 0;
        auto* fk = poke(*c, f);
        fk->ac = 21;
        fk->hp_max = 5000;
        fk->hp = damaged ? 4999 : 5000;
        fk->temp_hp = int16_t(temp_hp);
        const int16_t before = fk->hp;
        to_actor(*c, a);
        Command cmd;
        cmd.request = {a, ActionKind::Attack, f, uint8_t(idx)};
        REQUIRE(c->submit(cmd).ok);
        const auto* after = rules5e::find(c->state(), f);
        n += (after->hp < before || after->temp_hp < temp_hp);
    }
    return n;
}
}  // namespace

TEST_CASE("blood_frenzy combat: melee advantage only against a damaged target; thrown spear unchanged") {
    auto lib = lib_with({});
    const Vec2i adj{6, 5}, far{9, 5};   // 5 ft; 20 ft (inside the spear's 20 ft normal range)
    const int q_dmg = hits(lib, "srd51.monster.quipper", "bite", true, adj);
    const int q_full = hits(lib, "srd51.monster.quipper", "bite", false, adj);
    CHECK(q_dmg > q_full + 8);
    const int q_temp = hits(lib, "srd51.monster.quipper", "bite", false, adj, 50);   // full HP plus temp HP: no frenzy
    CHECK(q_temp == q_full);
    const int s_bite_dmg = hits(lib, "srd51.monster.sahuagin", "bite", true, adj);
    const int s_bite_full = hits(lib, "srd51.monster.sahuagin", "bite", false, adj);
    CHECK(s_bite_dmg > s_bite_full + 8);
    const int s_throw_dmg = hits(lib, "srd51.monster.sahuagin", "spear_thrown", true, far);
    const int s_throw_full = hits(lib, "srd51.monster.sahuagin", "spear_thrown", false, far);
    CHECK(s_throw_dmg == s_throw_full);   // same seeds, one d20 each: identical
}

TEST_CASE("blood_frenzy: a quipper fight replays to the same hashes") {
    auto lib = lib_with({});
    auto ch = arena({{"srd51.monster.quipper", Vec2i{6, 5}}, {kFighter, Vec2i{5, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 11);
    REQUIRE(c);
    const CombatantId a = ch.spawns[0].stable_id, f = ch.spawns[1].stable_id;
    for (int round = 0; round < 4; ++round) {
        to_actor(*c, a);
        Command cmd;
        cmd.request = {a, ActionKind::Attack, f, 0};
        REQUIRE(c->submit(cmd).ok);
        Command e;
        e.request = {a, ActionKind::EndTurn};
        if (rules5e::current_actor(c->state()) == a) REQUIRE(c->submit(e).ok);
    }
    ecs::Registry reg2;
    auto rp = replay(reg2, ch, lib, 11, c->log());
    REQUIRE(rp);
    CHECK(rp->hash() == c->hash());
    CHECK(rp->log_hash() == c->log_hash());
}
