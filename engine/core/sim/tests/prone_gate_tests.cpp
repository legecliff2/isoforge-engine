// C-PG (CONTENT_CONVENTIONS §75): prone target gate and the hit-position bonus attack
// (Pounce / Trampling Charge, "if the target is prone ... as a bonus action").
// Tests 1-18 and 20. Test 19 replaces C-CHG 28 in charge_straight_tests.cpp.
#include <doctest/doctest.h>

#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "rules5e/encounter.hpp"
#include "sample_set.hpp"
#include "sim/components.hpp"
#include "sim/driver.hpp"
#include "sim/grid.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::EventKind;

namespace eng::sim {
struct CombatTestAccess {
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
    static std::vector<LogEntry>& log(Combat& c) { return c.log_; }
};
}   // namespace eng::sim

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
using CTA = CombatTestAccess;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json sure_hit(const std::string& stem, int hp = 300) {
    Json m = load_json("content/packs/srd51.core/monsters/" + stem + ".json");
    m["id"] = "t." + stem;
    m["hit_points"]["average"] = hp;
    for (auto& a : m["actions"]) if (a.contains("to_hit")) a["to_hit"] = 40;
    return m;
}

void set_save_dc(Json& m, int dc) {
    auto walk = [&](auto& self, Json& j) -> void {
        if (j.is_object()) {
            if (j.contains("save") && j["save"].is_object() && j["save"].contains("dc")) j["save"]["dc"] = dc;
            for (auto& v : j) self(self, v);
        } else if (j.is_array()) {
            for (auto& v : j) self(self, v);
        }
    };
    walk(walk, m);
}

Json dummy(const std::string& id, int hp = 500) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    m["size"] = "medium";
    m["hit_points"]["average"] = hp;
    m["speed"]["walk"] = 30;
    m["traits"] = Json::array();
    m["actions"] = Json::array();
    m.erase("behavior");
    return m;
}

const ContentLibrary& lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        std::vector<Json> docs;
        for (const char* s : {"panther", "lion", "warhorse", "elephant", "triceratops", "mammoth", "gorgon", "elk",
                              "giant_elk", "gnoll"}) {
            Json m = sure_hit(s);
            set_save_dc(m, 30);   // the Str save always fails (dummy Str 10)
            docs.push_back(std::move(m));
        }
        Json pass = sure_hit("panther");
        pass["id"] = "t.panther_pass";
        set_save_dc(pass, 1);   // the Str save always succeeds
        docs.push_back(pass);
        Json epass = sure_hit("elephant");
        epass["id"] = "t.elephant_pass";
        set_save_dc(epass, 1);
        docs.push_back(epass);
        Json both = sure_hit("panther");
        both["id"] = "t.both";
        set_save_dc(both, 30);
        both["traits"].push_back({{"id", "rampage"}, {"name", "Rampage"}, {"description", "test"},
                                  {"effect", {{"kind", "on_event"}, {"on", "reduce_to_zero"},
                                              {"when", Json::array({{{"kind", "weapon"}, {"is", "melee"}}})},
                                              {"effects", Json::array({{{"kind", "bonus_attack"}, {"attack_id", "bite"}}})}}}});
        docs.push_back(both);
        docs.push_back(dummy("t.dummy"));
        docs.push_back(dummy("t.dummy_1hp", 1));
        for (const Json& d : docs) {
            const auto e = x.add(d, "monster", "", 5);
            REQUIRE_MESSAGE(!e, e.value_or(""));
        }
        return x;
    }();
    return l;
}

// The couatl select pool is the sample set alone. Extra test monsters would change membership.
const ContentLibrary& plain_lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        return x;
    }();
    return l;
}

struct Spawn { std::string id; Vec2i at; const char* team; };
struct Fight {
    world::Chunk ch{};
    ecs::Registry reg;
    std::optional<Combat> c;
    uint64_t seed = 1;
    const ContentLibrary* L = nullptr;
    Fight(const std::vector<Spawn>& spawns, uint64_t s = 1, const ContentLibrary* with = nullptr)
        : seed(s), L(with ? with : &lib()) {
        ch.coord = {5, 5, 0};
        ch.origin = world::Chunk::Origin::Handcrafted;
        ch.palette = {"", "floor"};
        for (auto& cell : ch.layers[0]) cell.tile = 1;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            ch.spawns.push_back({spawns[i].id, spawns[i].at, world::spawn_stable_id(ch.coord, uint32_t(i)),
                                 std::string("{\"team\":\"") + spawns[i].team + "\"}"});
        ch.content_hash = world::compute_content_hash(ch);
        std::string err;
        c = Combat::create(reg, ch, *L, seed, {}, &err);
        REQUIRE_MESSAGE(c, err);
    }
    CombatantId id(std::size_t i) const { return ch.spawns[i].stable_id; }
    rules5e::Combatant& who(std::size_t i) {
        for (auto& k : CTA::state(*c).combatants) if (k.id == id(i)) return k;
        REQUIRE(false);
        return CTA::state(*c).combatants.front();
    }
    void end_turn() {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        auto r = c->submit(e);
        REQUIRE_MESSAGE(r.ok, r.error);
        c->settle(nullptr);
    }
    void to_actor(std::size_t i) {
        for (int n = 0; n < 16 && rules5e::current_actor(c->state()) != id(i); ++n) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == id(i));
    }
    void step(Vec2i to) {
        Command x;
        x.kind = CommandKind::Step;
        x.to = to;
        auto r = c->submit(x);
        REQUIRE_MESSAGE(r.ok, r.error);
        if (r.status == StepStatus::NeedsDecision)
            r = c->settle([](const Combat&, const NeedsDecision& n) { return ReactionDecision{n.window_seq, false, 0}; });
        REQUIRE_MESSAGE(r.ok, r.error);
    }
    void walk(Vec2i from, const std::vector<Vec2i>& dirs) {
        Vec2i p = from;
        for (Vec2i d : dirs) {
            p = {p.x + d.x, p.y + d.y};
            step(p);
        }
    }
    uint8_t attack_index(std::size_t i, std::string_view aid) {
        const auto& k = who(i);
        for (std::size_t n = 0; n < k.attacks.size(); ++n) if (k.attacks[n].id == aid) return uint8_t(n);
        FAIL("no attack " << aid);
        return 0;
    }
    struct Out { bool hit = false; int saves = 0; int fired = 0; };
    Out attack(std::size_t a, std::size_t t, std::string_view aid) {
        Out o;
        const std::size_t from = c->events().size();
        Command x;
        x.request = {id(a), ActionKind::Attack, id(t)};
        x.request.attack_index = attack_index(a, aid);
        auto r = c->submit(x);
        REQUIRE_MESSAGE(r.ok, r.error);
        r = c->settle(nullptr);
        REQUIRE_MESSAGE(r.ok, r.error);
        for (std::size_t i = from; i < c->events().size(); ++i) {
            const auto& e = c->events()[i];
            if (e.kind != SimEvent::Kind::Rules) continue;
            if (e.rules.kind == EventKind::AttackResolved && e.rules.actor == id(a) && e.rules.reaction_depth == 0)
                o.hit = (e.rules.c & 1) != 0;
            if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == id(t)) ++o.saves;
            if (e.rules.kind == EventKind::FeatureTriggered && e.rules.actor == id(a) && e.rules.c == 1) ++o.fired;
        }
        return o;
    }
    SubmitResult bonus(std::size_t a, std::size_t t, std::string_view aid) {
        Command x;
        x.request = {id(a), ActionKind::Attack, id(t)};
        x.request.attack_index = attack_index(a, aid);
        x.request.as_bonus_action = true;
        auto r = c->submit(x);
        if (r.ok && r.status == StepStatus::NeedsDecision) r = c->settle(nullptr);
        return r;
    }
    void prone(std::size_t i) { who(i).conditions |= rules5e::bit(Condition::Prone); }
    void stand(std::size_t i) { who(i).conditions &= ~rules5e::bit(Condition::Prone); }
    int offers(std::size_t attacker, std::string_view aid, std::size_t target) {
        const uint8_t ix = attack_index(attacker, aid);
        int n = 0;
        for (const auto& q : c->legal_actions())
            if (q.kind == ActionKind::Attack && q.attack_index == ix && q.target == id(target) && !q.as_bonus_action) ++n;
        return n;
    }
};

constexpr Vec2i E{1, 0}, S{0, 1};
std::vector<Vec2i> rep(Vec2i d, int n) { return std::vector<Vec2i>(std::size_t(n), d); }

const char* kPool42[] = {
    "srd51.monster.ape", "srd51.monster.axe_beak", "srd51.monster.bandit", "srd51.monster.blood_hawk",
    "srd51.monster.bugbear", "srd51.monster.cat", "srd51.monster.commoner", "srd51.monster.crab",
    "srd51.monster.cultist", "srd51.monster.draft_horse", "srd51.monster.eagle", "srd51.monster.elephant",
    "srd51.monster.elk", "srd51.monster.giant_crab", "srd51.monster.giant_eagle", "srd51.monster.giant_elk",
    "srd51.monster.giant_goat", "srd51.monster.giant_owl", "srd51.monster.giant_scorpion",
    "srd51.monster.giant_sea_horse", "srd51.monster.giant_vulture", "srd51.monster.giant_wasp",
    "srd51.monster.goat", "srd51.monster.grimlock", "srd51.monster.guard", "srd51.monster.hobgoblin",
    "srd51.monster.kobold", "srd51.monster.merfolk", "srd51.monster.mule", "srd51.monster.owl",
    "srd51.monster.pony", "srd51.monster.raven", "srd51.monster.rhinoceros", "srd51.monster.riding_horse",
    "srd51.monster.scorpion", "srd51.monster.scout", "srd51.monster.stirge", "srd51.monster.thug",
    "srd51.monster.tribal_warrior", "srd51.monster.veteran", "srd51.monster.vulture", "srd51.monster.warhorse",
};
}   // namespace

TEST_CASE("C-PG 1: prone gate; elk and giant elk Hooves and elephant Stomp") {
    Fight f({{"t.elk", {5, 10}, "a"}, {"t.dummy", {7, 10}, "b"}}, 1);   // Large 2x2 ends adjacent to (7, 10)
    auto& elk = f.who(0);
    auto& foe = f.who(1);
    const auto& st = f.c->state();
    CHECK(elk.attacks[f.attack_index(0, "hooves")].target_requires_any == rules5e::kTargetGateProne);
    CHECK(rules5e::target_gate_reason(st, elk, foe, rules5e::kTargetGateProne, false) == "target must be prone");
    foe.conditions |= rules5e::bit(Condition::Prone);
    CHECK(rules5e::target_gate_reason(st, elk, foe, rules5e::kTargetGateProne, false).empty());
    foe.conditions &= ~rules5e::bit(Condition::Prone);
    const uint8_t either = uint8_t(rules5e::kTargetGateWilling | rules5e::kTargetGateProne);
    CHECK(rules5e::target_gate_reason(st, elk, foe, either, false) ==
          "target must be willing, grappled by the attacker, incapacitated, restrained, or prone");
    foe.conditions |= rules5e::bit(Condition::Prone);
    CHECK(rules5e::target_gate_reason(st, elk, foe, either, false).empty());   // OR: prone is enough
    foe.conditions &= ~rules5e::bit(Condition::Prone);
    // Willing ally, standing: the other half of the OR.
    Fight w({{"t.elk", {5, 10}, "a"}, {"t.dummy", {7, 10}, "a"}}, 1);   // outside the 2x2 footprint
    CHECK(rules5e::target_gate_reason(w.c->state(), w.who(0), w.who(1), either, true).empty());

    f.to_actor(0);
    CHECK(f.offers(0, "hooves", 1) == 0);
    Command bad;
    bad.request = {f.id(0), ActionKind::Attack, f.id(1)};
    bad.request.attack_index = f.attack_index(0, "hooves");
    auto r = f.c->submit(bad);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("target must be prone") != std::string::npos);
    f.prone(1);
    CHECK(f.offers(0, "hooves", 1) > 0);
    auto ok = f.attack(0, 1, "hooves");
    CHECK(ok.hit);

    Fight g({{"t.giant_elk", {8, 10}, "a"}, {"t.dummy", {12, 10}, "b"}}, 1);
    g.to_actor(0);
    CHECK(g.offers(0, "hooves", 1) == 0);
    g.prone(1);
    CHECK(g.offers(0, "hooves", 1) > 0);

    // Huge elephant, ordinary Action Stomp (not the bonus). Anchor (2,14) is a 3x3; (6,14) is adjacent.
    Fight e({{"t.elephant", {2, 14}, "a"}, {"t.dummy", {5, 14}, "b"}}, 1);
    CHECK(e.c->footprint_size(e.id(0)) == 3);
    CHECK(e.c->distance_tiles(e.id(0), e.id(1)) == 1);
    e.to_actor(0);
    CHECK(e.offers(0, "stomp", 1) == 0);
    Command es;
    es.request = {e.id(0), ActionKind::Attack, e.id(1)};
    es.request.attack_index = e.attack_index(0, "stomp");
    auto er = e.c->submit(es);
    CHECK_FALSE(er.ok);
    CHECK(er.error.find("target must be prone") != std::string::npos);
    e.prone(1);
    CHECK(e.offers(0, "stomp", 1) > 0);
    CHECK(e.attack(0, 1, "stomp").hit);
}

TEST_CASE("C-PG 2-5: panther pounce grant, save, already prone, no retarget") {
    bool hit = false;
    for (uint64_t seed = 1; seed < 20 && !hit; ++seed) {
        Fight f({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}, {"t.dummy", {11, 11}, "b"}}, seed);
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 20);
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        hit = true;
        CHECK(o.saves == 1);
        CHECK(f.who(1).has(Condition::Prone));
        const uint8_t bite = f.attack_index(0, "bite");
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(bite + 1));
        CHECK(f.c->state().budget.bonus_attack_target == f.id(1));
        f.prone(2);
        auto wrong = f.bonus(0, 2, "bite");
        CHECK_FALSE(wrong.ok);
        CHECK(wrong.error.find("against the creature just hit") != std::string::npos);
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(bite + 1));   // refusal keeps the grant
        auto good = f.bonus(0, 1, "bite");
        REQUIRE_MESSAGE(good.ok, good.error);
        CHECK_FALSE(f.c->state().budget.bonus_action);
        CHECK(f.c->state().budget.bonus_attack_grant == 0);
        CHECK(f.c->state().budget.bonus_attack_target == 0);
        auto again = f.bonus(0, 1, "bite");
        CHECK_FALSE(again.ok);
        CHECK(again.error.find("attack is not a bonus action") != std::string::npos);
    }
    CHECK(hit);

    bool passed = false;
    for (uint64_t seed = 1; seed < 20 && !passed; ++seed) {
        Fight f({{"t.panther_pass", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        passed = true;
        CHECK(o.saves == 1);
        CHECK_FALSE(f.who(1).has(Condition::Prone));
        CHECK(f.c->state().budget.bonus_attack_grant != 0);
        auto r = f.bonus(0, 1, "bite");
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("needs a prone target") != std::string::npos);
        CHECK(f.c->state().budget.bonus_attack_grant != 0);
        f.end_turn();
        f.to_actor(0);
        CHECK(f.c->state().budget.bonus_attack_grant == 0);
        CHECK(f.c->state().budget.bonus_attack_target == 0);
    }
    CHECK(passed);

    for (const char* id : {"t.panther", "t.panther_pass"}) {
        bool saw = false;
        for (uint64_t seed = 1; seed < 20 && !saw; ++seed) {
            Fight f({{id, {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
            f.prone(1);
            f.to_actor(0);
            f.walk({6, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "claw");
            if (!o.hit) continue;
            saw = true;
            CHECK(f.who(1).has(Condition::Prone));
            auto r = f.bonus(0, 1, "bite");
            REQUIRE_MESSAGE(r.ok, r.error);
        }
        CHECK(saw);
    }
}

TEST_CASE("C-PG 6-7: sideways and an opportunity attack do not grant; a spent bonus action does not") {
    bool side = false;
    for (uint64_t seed = 1; seed < 20 && !side; ++seed) {
        Fight f({{"t.panther", {9, 9}, "a"}, {"t.dummy", {10, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({9, 9}, {S, S, E, E});
        CHECK(f.c->state().budget.moved_ft == 20);
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        side = true;
        CHECK(o.saves == 0);
        CHECK(f.c->state().budget.bonus_attack_grant == 0);
        auto r = f.bonus(0, 1, "bite");
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("attack is not a bonus action") != std::string::npos);
    }
    CHECK(side);

    bool oa_hit = false;
    for (uint64_t seed = 1; seed < 20 && !oa_hit; ++seed) {
        Fight oa({{"t.panther", {5, 10}, "a"}, {"t.dummy", {6, 10}, "b"}}, seed);
        oa.to_actor(1);
        Command step;
        step.kind = CommandKind::Step;
        step.to = {7, 10};
        auto left = oa.c->submit(step);
        REQUIRE(left.status == StepStatus::NeedsDecision);
        left = oa.c->settle([](const Combat&, const NeedsDecision& n) {
            return ReactionDecision{n.window_seq, true, 1};   // claw, the second melee option
        });
        REQUIRE_MESSAGE(left.ok, left.error);
        bool hit = false;
        int saves = 0, fired = 0;
        for (const auto& e : oa.c->events()) {
            if (e.kind != SimEvent::Kind::Rules) continue;
            if (e.rules.kind == EventKind::AttackResolved && e.rules.actor == oa.id(0)) hit = (e.rules.c & 1) != 0;
            if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == oa.id(1)) ++saves;
            if (e.rules.kind == EventKind::FeatureTriggered && e.rules.actor == oa.id(0) && e.rules.c == 1) ++fired;
        }
        if (!hit) continue;
        oa_hit = true;
        // A reaction on the mover's turn. MovedAtLeastFt and ChargedStraight both require the
        // owner to be the turn body, so the pounce rider does not run. The prone save does not
        // fire, FeatureTriggered does not apply, and the grant stays unset. A rider that started
        // would fail one of these.
        CHECK(saves == 0);
        CHECK(fired == 0);
        CHECK_FALSE(oa.who(1).has(Condition::Prone));
        CHECK(oa.c->state().budget.bonus_attack_grant == 0);
    }
    CHECK(oa_hit);

    bool spent = false;
    for (uint64_t seed = 1; seed < 20 && !spent; ++seed) {
        Fight f({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        CTA::state(*f.c).budget.bonus_action = false;
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        spent = true;
        CHECK(o.saves == 1);   // the prone rider still fires
        CHECK(f.c->state().budget.bonus_attack_grant == 0);
    }
    CHECK(spent);
}

TEST_CASE("C-PG 8-11: warhorse, gorgon, elephant, triceratops, mammoth") {
    bool horse = false;
    for (uint64_t seed = 1; seed < 20 && !horse; ++seed) {
        Fight f({{"t.warhorse", {5, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({5, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "hooves");
        if (!o.hit) continue;
        horse = true;
        CHECK(f.who(0).size == rules5e::Size::Large);
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(f.attack_index(0, "hooves") + 1));
        CHECK(f.who(1).has(Condition::Prone));
        const std::size_t before = f.c->events().size();
        auto b = f.bonus(0, 1, "hooves");
        REQUIRE_MESSAGE(b.ok, b.error);
        CHECK_FALSE(f.c->state().budget.bonus_action);
        CHECK(f.c->state().budget.bonus_attack_grant == 0);
        int trait = 0;
        const uint32_t tid = rules5e::spell_id_of("t.warhorse#trampling_charge#0");
        for (const auto& e : f.c->events())
            if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::FeatureTriggered && e.rules.a == int32_t(tid) &&
                e.rules.c == 1)
                ++trait;
        CHECK(trait == 1);
        int bonus_trait = 0;
        for (std::size_t i = before; i < f.c->events().size(); ++i)
            if (f.c->events()[i].kind == SimEvent::Kind::Rules && f.c->events()[i].rules.kind == EventKind::FeatureTriggered &&
                f.c->events()[i].rules.a == int32_t(tid))
                ++bonus_trait;
        CHECK(bonus_trait == 0);
    }
    CHECK(horse);

    bool gorgon = false;
    for (uint64_t seed = 1; seed < 20 && !gorgon; ++seed) {
        Fight f({{"t.gorgon", {5, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({5, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "gore");
        if (!o.hit) continue;
        gorgon = true;
        CHECK(f.attack_index(0, "hooves") == 1);
        CHECK(f.c->state().budget.bonus_attack_grant == 2);
        auto b = f.bonus(0, 1, "hooves");
        REQUIRE_MESSAGE(b.ok, b.error);
    }
    CHECK(gorgon);

    for (const char* id : {"t.elephant", "t.triceratops"}) {
        bool saw = false;
        for (uint64_t seed = 1; seed < 20 && !saw; ++seed) {
            Fight f({{id, {1, 10}, "a"}, {"t.dummy", {8, 10}, "b"}}, seed);   // Huge 3x3 ends adjacent
            f.to_actor(0);
            f.walk({1, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "gore");
            if (!o.hit) continue;
            saw = true;
            CHECK(f.c->footprint_size(f.id(0)) == 3);
            CHECK(f.c->distance_tiles(f.id(0), f.id(1)) == 1);
            CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(f.attack_index(0, "stomp") + 1));
            auto b = f.bonus(0, 1, "stomp");
            REQUIRE_MESSAGE(b.ok, b.error);
        }
        CHECK(saw);
    }
    bool mammoth_near = false, mammoth_gap = false;
    for (uint64_t seed = 1; seed < 20 && (!mammoth_near || !mammoth_gap); ++seed) {
        if (!mammoth_near) {
            Fight f({{"t.mammoth", {1, 10}, "a"}, {"t.dummy", {8, 10}, "b"}}, seed);
            f.to_actor(0);
            f.walk({1, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "gore");
            if (o.hit) {
                mammoth_near = true;
                CHECK(f.c->distance_tiles(f.id(0), f.id(1)) == 1);
                auto b = f.bonus(0, 1, "stomp");
                REQUIRE_MESSAGE(b.ok, b.error);
            }
        }
        if (!mammoth_gap) {
            Fight f({{"t.mammoth", {1, 10}, "a"}, {"t.dummy", {9, 10}, "b"}}, seed);   // ends at gap 2: Gore 10, Stomp 5
            f.to_actor(0);
            f.walk({1, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "gore");
            if (o.hit) {
                mammoth_gap = true;
                CHECK(f.c->distance_tiles(f.id(0), f.id(1)) == 2);
                CHECK(f.who(0).attacks[f.attack_index(0, "gore")].reach_or_range_ft == 10);
                CHECK(f.who(0).attacks[f.attack_index(0, "stomp")].reach_or_range_ft == 5);
                auto far = f.bonus(0, 1, "stomp");
                CHECK_FALSE(far.ok);
                CHECK(far.error.find("out of reach") != std::string::npos);
                CHECK(f.c->state().budget.bonus_attack_grant != 0);
                f.step({6, 10});
                CHECK(f.c->distance_tiles(f.id(0), f.id(1)) == 1);
                auto near = f.bonus(0, 1, "stomp");
                REQUIRE_MESSAGE(near.ok, near.error);
            }
        }
    }
    CHECK(mammoth_near);
    CHECK(mammoth_gap);
}

TEST_CASE("C-PG 12: Rampage stays unbound, and a Rampage grant clears a pounce binding") {
    bool killed = false;
    for (uint64_t seed = 1; seed < 20 && !killed; ++seed) {
        Fight f({{"t.gnoll", {6, 10}, "a"}, {"t.dummy_1hp", {7, 10}, "b"}}, seed);
        f.to_actor(0);
        auto o = f.attack(0, 1, "bite");
        if (!o.hit || !f.who(1).dead) continue;
        killed = true;
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(f.attack_index(0, "bite") + 1));
        CHECK(f.c->state().budget.bonus_attack_target == 0);
    }
    CHECK(killed);
    bool cleared = false;
    for (uint64_t seed = 1; seed < 20 && !cleared; ++seed) {
        Fight f({{"t.both", {6, 10}, "a"}, {"t.dummy_1hp", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "claw");
        if (!o.hit || !f.who(1).dead) continue;
        cleared = true;
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(f.attack_index(0, "bite") + 1));
        CHECK(f.c->state().budget.bonus_attack_target == 0);
    }
    CHECK(cleared);
}

TEST_CASE("C-PG 13: loader refuses a hit bonus_attack without the key, and the prone gate's edges") {
    auto add = [](Json m, uint32_t ver) {
        ContentLibrary x;
        return x.add(m, "monster", "", ver);
    };
    Json base = load_json("content/packs/srd51.core/monsters/panther.json");
    base["id"] = "t.loader";
    {
        Json m = base;
        m["actions"][1]["on_hit"][1].erase("if_target_prone");
        auto e = add(m, 5);
        REQUIRE(e);
        CHECK(e->find("bonus_attack on a hit trigger needs if_target_prone") != std::string::npos);
    }
    {
        Json m = base;
        m["actions"][1]["on_hit"][1]["attack_id"] = "nope";
        auto e = add(m, 5);
        REQUIRE(e);
        CHECK(e->find("unknown attack_id") != std::string::npos);
    }
    auto trait = [](const char* on, bool flag) {
        Json effect = {{"kind", "on_event"}, {"on", on},
                       {"effects", Json::array({{{"kind", "bonus_attack"}, {"attack_id", "bite"}}})}};
        if (flag) effect["effects"][0]["if_target_prone"] = true;
        return Json{{"id", "bad"}, {"name", "Bad"}, {"description", "x"}, {"effect", effect}};
    };
    for (const char* on : {"reduce_to_zero", "damage_dealt", "crit"}) {
        Json m = base;
        m["id"] = std::string("t.bad.") + on;
        m["traits"].push_back(trait(on, true));
        auto e = add(m, 5);
        REQUIRE(e);
        CHECK(e->find("if_target_prone is a hit-trigger key") != std::string::npos);
    }
    {
        Json m = base;
        m["id"] = "t.bad.critplain";
        m["traits"].push_back(trait("crit", false));
        auto e = add(m, 5);
        REQUIRE(e);
        CHECK(e->find("bonus_attack on a crit trigger is refused") != std::string::npos);
    }
    {
        Json m = base;
        m["id"] = "t.gate.ok";
        m["actions"][0]["target_requires_any"] = Json::array({"prone"});
        ContentLibrary x;
        auto e = x.add(m, "monster", "", 5);
        REQUIRE_MESSAGE(!e, e.value_or(""));
        const Archetype* a = x.find("t.gate.ok");
        REQUIRE(a);
        CHECK(a->base.attacks[0].target_requires_any == rules5e::kTargetGateProne);
    }
    {
        Json m = base;
        m["id"] = "t.gate.dup";
        m["actions"][0]["target_requires_any"] = Json::array({"prone", "prone"});
        auto e = add(m, 5);
        REQUIRE(e);
        CHECK(e->find("duplicate gate") != std::string::npos);
    }
    {
        Json m = base;
        m["id"] = "t.gate.save";
        m["actions"].push_back({{"id", "puff"}, {"name", "Puff"}, {"kind", "save_effect"}, {"description", "Puff."},
                                {"save", {{"ability", "con"}, {"dc", 10}}},
                                {"apply", Json::array({{{"condition", "prone"}}})},
                                {"target_requires_any", Json::array({"prone"})}});
        auto e = add(m, 5);
        REQUIRE(e);
        CHECK(e->find("save_effect") != std::string::npos);
    }
    {
        Json m = base;
        m["$schema"] = "monster@4";
        m["id"] = "t.gate.m4";
        m.erase("derive");
        m["actions"] = Json::array({m["actions"][0]});
        m["actions"][0].erase("on_hit");
        m["actions"][0].erase("natural");
        m["actions"][0].erase("ability");
        m["actions"][0]["target_requires_any"] = Json::array({"prone"});
        auto e = add(m, 4);
        REQUIRE(e);
        CHECK(e->find("needs a monster@5 file") != std::string::npos);
    }
    {
        Json m = base;
        m["id"] = "t.gate.var";
        m["actions"].push_back({{"id", "stomp"}, {"name", "Stomp"}, {"kind", "melee_weapon_attack"}, {"variant_of", "bite"},
                                {"target_requires_any", Json::array({"prone"})}, {"description", "Stomp."}});
        ContentLibrary x;
        auto e = x.add(m, "monster", "", 5);
        REQUIRE_MESSAGE(!e, e.value_or(""));
        const Archetype* a = x.find("t.gate.var");
        REQUIRE(a);
        bool found = false;
        for (const auto& at : a->base.attacks)
            if (at.id == "stomp") { found = true; CHECK(at.target_requires_any == rules5e::kTargetGateProne); }
        CHECK(found);
        m["id"] = "t.gate.vardup";
        m["actions"].back()["target_requires_any"] = Json::array({"prone", "prone"});
        auto bad = add(m, 5);
        REQUIRE(bad);
        CHECK(bad->find("duplicate gate") != std::string::npos);
    }
}

TEST_CASE("C-PG 14: a pounce and an elephant stomp replay with the binding rebuilt") {
    auto replay_eq = [](Fight& f) {
        ecs::Registry r2;
        std::string err;
        auto again = replay(r2, f.ch, *f.L, f.seed, f.c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == f.c->hash());
        CHECK(CTA::state(*again).budget.bonus_attack_grant == f.c->state().budget.bonus_attack_grant);
        CHECK(CTA::state(*again).budget.bonus_attack_target == f.c->state().budget.bonus_attack_target);
    };
    bool cat = false, el = false;
    for (uint64_t seed = 1; seed < 20 && (!cat || !el); ++seed) {
        if (!cat) {
            Fight f({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
            f.to_actor(0);
            f.walk({6, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "claw");
            if (o.hit) {
                cat = true;
                CHECK(f.c->state().budget.bonus_attack_target == f.id(1));
                replay_eq(f);
                REQUIRE(f.bonus(0, 1, "bite").ok);
                replay_eq(f);
            }
        }
        if (!el) {
            Fight f({{"t.elephant", {1, 10}, "a"}, {"t.dummy", {8, 10}, "b"}}, seed);
            f.to_actor(0);
            f.walk({1, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "gore");
            if (o.hit) {
                el = true;
                CHECK(f.c->state().budget.bonus_attack_target == f.id(1));
                replay_eq(f);
                REQUIRE(f.bonus(0, 1, "stomp").ok);
                replay_eq(f);
            }
        }
    }
    CHECK(cat);
    CHECK(el);
}

TEST_CASE("C-PG 15: Slow clears the grant and the binding") {
    bool saw = false;
    for (uint64_t seed = 1; seed < 20 && !saw; ++seed) {
        Fight plain({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        plain.to_actor(0);
        plain.walk({6, 10}, rep(E, 4));
        auto o = plain.attack(0, 1, "claw");
        if (!o.hit) continue;
        saw = true;
        CHECK(plain.c->state().budget.bonus_attack_grant != 0);
        Fight slow({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        slow.to_actor(0);
        slow.walk({6, 10}, rep(E, 4));
        rules5e::ActiveModifier mark;
        mark.target = slow.id(0);
        mark.spec.stat = rules5e::ModStat::Slow;
        CTA::state(*slow.c).modifiers.push_back(mark);
        auto s = slow.attack(0, 1, "claw");
        REQUIRE(s.hit);
        CHECK(slow.c->state().budget.bonus_attack_grant == 0);
        CHECK(slow.c->state().budget.bonus_attack_target == 0);
    }
    CHECK(saw);
}

TEST_CASE("C-PG 16: couatl pool stays 42; warhorse, elephant and elk forms") {
    const Archetype* couatl = plain_lib().find("srd51.monster.couatl");
    REQUIRE(couatl);
    const Archetype::FormFeature* pool = nullptr;
    uint32_t fid = 0;
    for (const auto& [id, feat] : couatl->form_features)
        if (feat.sub_kind == Archetype::FormSubKind::ChangeShapeMerge) { fid = id; pool = &feat; }
    REQUIRE(pool);
    REQUIRE(pool->forms.size() == 42);
    for (std::size_t i = 0; i < 42; ++i) CHECK(pool->forms[i] == kPool42[i]);
    auto form_of = [&](const char* arch) {
        for (std::size_t i = 0; i < pool->forms.size(); ++i) if (pool->forms[i] == arch) return uint8_t(i + 1);
        FAIL("not in the pool");
        return uint8_t(0);
    };
    auto use = [&](Fight& f, uint8_t form) {
        Command u;
        u.request = {f.id(0), ActionKind::UseFeature};
        u.request.feature_id = fid;
        u.request.form_archetype = form;
        return f.c->submit(u);
    };
    auto soften = [](Fight& f) {
        f.who(1).ac = 5;
        f.who(1).hp = 400;
        f.who(1).abilities.score[std::size_t(rules5e::Ability::Str)] = 1;
    };
    bool horse = false;
    for (uint64_t seed = 1; seed < 40 && !horse; ++seed) {
        Fight f({{"srd51.monster.couatl", {6, 10}, "a"}, {"srd51.monster.goblin", {11, 10}, "b"}}, seed, &plain_lib());
        f.to_actor(0);
        auto ch = use(f, form_of("srd51.monster.warhorse"));
        REQUIRE_MESSAGE(ch.ok, ch.error);
        CHECK(f.who(0).size == rules5e::Size::Medium);
        CHECK(f.who(0).attacks[0].id == "hooves");
        f.end_turn();
        f.to_actor(0);
        soften(f);
        f.walk({6, 10}, rep(E, 4));
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 20);
        auto o = f.attack(0, 1, "hooves");
        if (!o.hit || !f.who(1).has(Condition::Prone)) continue;
        horse = true;
        CHECK(f.c->state().budget.bonus_attack_grant == 1);
        CHECK(f.c->state().budget.bonus_attack_target == f.id(1));
        auto b = f.bonus(0, 1, "hooves");
        REQUIRE_MESSAGE(b.ok, b.error);
    }
    CHECK(horse);
    bool el = false;
    for (uint64_t seed = 1; seed < 40 && !el; ++seed) {
        Fight f({{"srd51.monster.couatl", {6, 10}, "a"}, {"srd51.monster.goblin", {11, 10}, "b"}}, seed, &plain_lib());
        f.to_actor(0);
        REQUIRE(use(f, form_of("srd51.monster.elephant")).ok);
        CHECK(f.who(0).size == rules5e::Size::Medium);
        CHECK(f.c->footprint_size(f.id(0)) == 1);
        f.end_turn();
        f.to_actor(0);
        soften(f);
        f.walk({6, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "gore");
        if (!o.hit || !f.who(1).has(Condition::Prone)) continue;
        el = true;
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(f.attack_index(0, "stomp") + 1));
        auto b = f.bonus(0, 1, "stomp");
        REQUIRE_MESSAGE(b.ok, b.error);
    }
    CHECK(el);
    {
        Fight f({{"srd51.monster.couatl", {6, 10}, "a"}, {"srd51.monster.goblin", {7, 10}, "b"}}, 1, &plain_lib());
        f.to_actor(0);
        REQUIRE(use(f, form_of("srd51.monster.elk")).ok);
        f.end_turn();
        f.to_actor(0);
        CHECK(f.offers(0, "hooves", 1) == 0);
        Command h;
        h.request = {f.id(0), ActionKind::Attack, f.id(1)};
        h.request.attack_index = f.attack_index(0, "hooves");
        auto r = f.c->submit(h);
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("target must be prone") != std::string::npos);
        f.end_turn();
        f.to_actor(0);
        Command rv;
        rv.request = {f.id(0), ActionKind::Revert};
        auto back = f.c->submit(rv);
        REQUIRE_MESSAGE(back.ok, back.error);
        CHECK(f.who(0).attacks[0].id == "bite");
        CHECK(f.who(0).attacks[1].id == "constrict");
        CHECK(pool->forms.size() == 42);
    }
}

TEST_CASE("C-PG 17: the AI spends a bound stomp, skips a standing target, and a panther still bites") {
    bool stomp = false, standing = false;
    for (uint64_t seed = 1; seed < 20 && (!stomp || !standing); ++seed) {
        if (!stomp) {
            Fight f({{"t.elephant", {1, 10}, "a"}, {"t.dummy", {8, 10}, "b"}}, seed);
            f.to_actor(0);
            f.walk({1, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "gore");
            if (!o.hit) continue;
            stomp = true;
            REQUIRE(f.who(1).has(Condition::Prone));
            const Command cmd = next_command(*f.c, f.id(1));
            CHECK(cmd.request.as_bonus_action);
            CHECK(cmd.request.attack_index == f.attack_index(0, "stomp"));
            CHECK(cmd.request.target == f.id(1));
            auto r = f.c->submit(cmd);
            REQUIRE_MESSAGE(r.ok, r.error);
        }
        if (!standing) {
            Fight f({{"t.elephant_pass", {1, 10}, "a"}, {"t.dummy", {8, 10}, "b"}}, seed);
            f.to_actor(0);
            f.walk({1, 10}, rep(E, 4));
            auto o = f.attack(0, 1, "gore");
            if (!o.hit) continue;
            standing = true;
            CHECK_FALSE(f.who(1).has(Condition::Prone));
            CHECK(f.c->state().budget.bonus_attack_grant != 0);
            const Command cmd = next_command(*f.c, f.id(1));
            CHECK_FALSE(cmd.request.as_bonus_action);
            if (cmd.kind == CommandKind::Rules) {
                auto r = f.c->submit(cmd);
                if (r.ok && r.status == StepStatus::NeedsDecision)
                    r = f.c->settle([](const Combat&, const NeedsDecision& n) { return ReactionDecision{n.window_seq, false, 0}; });
                CHECK_MESSAGE(r.ok, r.error);
            }
        }
    }
    CHECK(stomp);
    CHECK(standing);
    bool dead_bound = false;
    for (uint64_t seed = 1; seed < 20 && !dead_bound; ++seed) {
        Fight f({{"t.elephant", {1, 10}, "a"}, {"t.dummy_1hp", {8, 10}, "b"}, {"t.dummy", {8, 11}, "b"}}, seed);
        f.to_actor(0);
        f.walk({1, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "gore");
        if (!(o.hit && f.c->state().budget.bonus_attack_grant != 0)) continue;
        dead_bound = true;
        f.who(1).hp = 0;
        f.who(1).dead = true;
        f.prone(2);
        const Command sticky = next_command(*f.c, f.id(1));
        const Command open = next_command(*f.c, std::nullopt);
        CHECK_FALSE(sticky.request.as_bonus_action);
        CHECK_FALSE(open.request.as_bonus_action);
        CHECK(f.c->state().budget.bonus_attack_grant != 0);   // unused, not retargeted
    }
    CHECK(dead_bound);
    Fight p({{"t.panther", {10, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, 1);
    p.to_actor(0);
    const Command bite = next_command(*p.c, p.id(1));
    CHECK(bite.request.kind == ActionKind::Attack);
    CHECK(bite.request.attack_index == p.attack_index(0, "bite"));
    CHECK_FALSE(bite.request.as_bonus_action);
}

TEST_CASE("C-PG 18: a Huge elephant's stomp reach is the footprint distance") {
    bool saw = false;
    for (uint64_t seed = 1; seed < 20 && !saw; ++seed) {
        Fight f({{"t.elephant", {1, 10}, "a"}, {"t.dummy", {8, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({1, 10}, rep(E, 4));
        CHECK(f.c->footprint_size(f.id(0)) == 3);
        CHECK(f.c->footprint_size(f.id(1)) == 1);
        const int d = rect_distance(f.c->pos(f.id(0)), f.c->footprint_size(f.id(0)), f.c->pos(f.id(1)), 1);
        CHECK(d == 1);
        CHECK(f.c->distance_tiles(f.id(0), f.id(1)) == d);
        auto o = f.attack(0, 1, "gore");
        if (!o.hit) continue;
        saw = true;
        auto b = f.bonus(0, 1, "stomp");
        REQUIRE_MESSAGE(b.ok, b.error);
    }
    CHECK(saw);
}

// Spend time reads has(Prone), not the save result. Standing up after the grant, or a prone immunity
// that blocks the condition even when the save fails, refuses the bonus attack and leaves the grant.
// A Sure-Footed pass is the same outcome: the save succeeds and the target has no Prone (C-PG 2-5).
TEST_CASE("C-PG 20: the spend-time prone check is has(Prone)") {
    bool stood = false;
    for (uint64_t seed = 1; seed < 20 && !stood; ++seed) {
        Fight f({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        stood = true;
        CHECK(o.saves == 1);
        CHECK(f.who(1).has(Condition::Prone));
        const auto& b = f.c->state().budget;
        const uint8_t grant = b.bonus_attack_grant;
        const auto bound = b.bonus_attack_target;
        CHECK(grant == uint8_t(f.attack_index(0, "bite") + 1));
        CHECK(bound == f.id(1));
        CHECK(b.bonus_action);
        f.stand(1);
        CHECK_FALSE(f.who(1).has(Condition::Prone));
        auto r = f.bonus(0, 1, "bite");
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("needs a prone target") != std::string::npos);
        CHECK(f.c->state().budget.bonus_attack_grant == grant);
        CHECK(f.c->state().budget.bonus_attack_target == bound);
        CHECK(f.c->state().budget.bonus_action);
    }
    CHECK(stood);

    bool immune = false;
    for (uint64_t seed = 1; seed < 20 && !immune; ++seed) {
        Fight f({{"t.panther", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.who(1).condition_immunities |= rules5e::bit(Condition::Prone);
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        auto o = f.attack(0, 1, "claw");
        if (!o.hit || o.saves != 1) continue;
        int failed = 0, passed = 0;
        for (const auto& e : f.c->events()) {
            if (e.kind != SimEvent::Kind::Rules) continue;
            if (e.rules.kind != EventKind::SavingThrowRolled || e.rules.actor != f.id(1)) continue;
            if ((e.rules.c & 1) == 0) ++failed;
            else ++passed;
        }
        if (failed != 1 || passed != 0) continue;   // immunity, not a successful save, is what blocks Prone
        immune = true;
        CHECK(failed == 1);
        CHECK(passed == 0);
        CHECK_FALSE(f.who(1).has(Condition::Prone));
        const uint8_t grant = f.c->state().budget.bonus_attack_grant;
        CHECK(grant != 0);
        CHECK(f.c->state().budget.bonus_action);
        auto r = f.bonus(0, 1, "bite");
        CHECK_FALSE(r.ok);
        CHECK(r.error.find("needs a prone target") != std::string::npos);
        CHECK(f.c->state().budget.bonus_attack_grant == grant);
        CHECK(f.c->state().budget.bonus_attack_target == f.id(1));
        CHECK(f.c->state().budget.bonus_action);
    }
    CHECK(immune);
}
