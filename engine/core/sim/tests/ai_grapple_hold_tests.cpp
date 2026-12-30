// AI must not pick an exclusive-grapple attack against a creature other than the one it holds.
// The rules layer already refuses that request (attack_locked); the built-in chooser used to
// submit it anyway, and run_to_end recovered through the refusal fallback.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
};
}  // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::GrappleRider;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kRoc = "srd51.monster.roc";
const char* kOctopus = "srd51.monster.giant_octopus";
const char* kChuul = "srd51.monster.chuul";
const char* kBehir = "srd51.monster.behir";
const char* kCrocodile = "srd51.monster.crocodile";
const char* kLarge = "t.large";
const char* kTank = "t.tank";
const char* kSmall = "t.small";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

world::Chunk arena_teams(const char* monster, Vec2i mat, const char* pc, const std::vector<Vec2i>& party) {
    world::Chunk c{};
    c.coord = {0, 0, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    c.spawns.push_back({monster, mat, world::spawn_stable_id(c.coord, 0), R"({"team":"monsters"})"});
    for (std::size_t i = 0; i < party.size(); ++i)
        c.spawns.push_back({pc, party[i], world::spawn_stable_id(c.coord, uint32_t(i + 1)), R"({"team":"party"})"});
    c.content_hash = world::compute_content_hash(c);
    return c;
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

ContentLibrary tanks_lib() {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json tank = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    tank["id"] = kTank;
    tank["hit_points"]["average"] = 400;
    REQUIRE_FALSE(lib.add(tank, "character"));
    Json large = tank;
    large["id"] = kLarge;
    large["size"] = "large";
    REQUIRE_FALSE(lib.add(large, "character"));
    Json small = tank;
    small["id"] = kSmall;
    small["size"] = "small";
    REQUIRE_FALSE(lib.add(small, "character"));
    return lib;
}

void end_turn(Combat& c) {
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    auto r = c.submit(e);
    REQUIRE_MESSAGE(r.ok, r.error);
    if (r.needs) REQUIRE(c.settle(nullptr).ok);
}

void to_turn(Combat& c, CombatantId id) {
    for (int i = 0; i < 16 && rules5e::current_actor(c.state()) != id && !c.ended(); ++i) end_turn(c);
    REQUIRE(rules5e::current_actor(c.state()) == id);
}

int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}

void hold_exclusive(Combat& c, CombatantId grappler, CombatantId prey, uint8_t attack, int16_t dc) {
    GrappleRider rider;
    rider.escape_dc = dc;
    rider.restrains = true;
    rider.exclusive = true;
    std::vector<rules5e::Event> ev;
    REQUIRE(rules5e::grapple(CombatTestAccess::state(c), grappler, prey, rider, attack, ev));
    REQUIRE(rules5e::find(c.state(), prey)->has(Condition::Grappled));
    REQUIRE(rules5e::attack_locked(c.state(), grappler, attack, prey) == false);
}

bool holding_attack_vs_other(const Combat& c, const Command& cmd) {
    if (cmd.kind != CommandKind::Rules || cmd.request.kind != ActionKind::Attack || cmd.request.special != 0)
        return false;
    return rules5e::attack_locked(c.state(), cmd.request.actor, cmd.request.attack_index, cmd.request.target);
}

// Drive one actor's turn with next_command, recording a holding attack aimed at the wrong creature.
bool drive_turn_watching(Combat& c, CombatantId self, CombatantId sticky) {
    NearestEnemyPolicy policy;
    const ReactionDeciderFn decider = [&](const Combat& cc, const NeedsDecision& n) {
        return policy.decide_reaction(cc, n);
    };
    bool illegal = false;
    const auto key = c.turn_key();
    for (int i = 0; i < 32 && !c.ended() && c.turn_key() == key; ++i) {
        if (c.state().legendary_window.x != 0) {
            Command pass;
            pass.request = {c.state().legendary_window.candidate, ActionKind::LegendaryAction};
            auto r = c.submit(pass);
            if (r.ok && r.status == StepStatus::NeedsDecision) r = c.settle(decider);
            REQUIRE_MESSAGE(r.ok, r.error);
            continue;
        }
        const Command cmd = next_command(c, sticky);
        if (holding_attack_vs_other(c, cmd)) illegal = true;
        auto r = c.submit(cmd);
        if (r.ok && r.status == StepStatus::NeedsDecision) r = c.settle(decider);
        REQUIRE_MESSAGE(r.ok, r.error);
        (void)self;
    }
    return illegal;
}

RunResult run_fight(const ContentLibrary& lib, const char* monster, Vec2i mat, const char* pc,
                    const std::vector<Vec2i>& party, uint64_t seed) {
    auto ch = arena_teams(monster, mat, pc, party);
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, seed);
    REQUIRE(c);
    NearestEnemyPolicy nearest;
    return run_to_end(*c, [&](CombatantId) -> IActorPolicy* { return &nearest; });
}
}  // namespace

TEST_CASE("AI chooser: exclusive talons never target a creature other than the one held") {
    auto lib = tanks_lib();
    // Roc is 4x4 at (2,2); adjacent tiles include (6,3) and (6,4).
    auto ch = arena({{kRoc, Vec2i{2, 2}}, {kLarge, Vec2i{6, 3}}, {kLarge, Vec2i{6, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const CombatantId roc = ch.spawns[0].stable_id;
    const CombatantId held = ch.spawns[1].stable_id;
    const CombatantId free = ch.spawns[2].stable_id;
    const auto* me = rules5e::find(c->state(), roc);
    REQUIRE(me);
    const int talons = attack_index(*me, "talons");
    REQUIRE(talons >= 0);
    hold_exclusive(*c, roc, held, uint8_t(talons), 19);
    CHECK(rules5e::attack_locked(c->state(), roc, uint8_t(talons), free));
    CHECK_FALSE(rules5e::attack_locked(c->state(), roc, uint8_t(talons), held));
    to_turn(*c, roc);

    // Sticky target is the free fighter: talons must not be aimed at that creature.
    const Command first = next_command(*c, free);
    CHECK_FALSE(holding_attack_vs_other(*c, first));
    REQUIRE(first.kind == CommandKind::Rules);
    REQUIRE(first.request.kind == ActionKind::Attack);
    const bool talons_ok = first.request.attack_index != uint8_t(talons) || first.request.target == held;
    CHECK(talons_ok);

    // Walk the turn and require every talons swing lands on the held fighter.
    bool saw_talons = false;
    NearestEnemyPolicy policy;
    const ReactionDeciderFn decider = [&](const Combat& cc, const NeedsDecision& n) {
        return policy.decide_reaction(cc, n);
    };
    const auto key = c->turn_key();
    for (int i = 0; i < 32 && !c->ended() && c->turn_key() == key; ++i) {
        const Command cmd = next_command(*c, free);
        CHECK_FALSE(holding_attack_vs_other(*c, cmd));
        if (cmd.kind == CommandKind::Rules && cmd.request.kind == ActionKind::Attack &&
            cmd.request.special == 0 && cmd.request.attack_index == uint8_t(talons)) {
            saw_talons = true;
            CHECK(cmd.request.target == held);
        }
        auto r = c->submit(cmd);
        if (r.ok && r.status == StepStatus::NeedsDecision) r = c->settle(decider);
        REQUIRE_MESSAGE(r.ok, r.error);
    }
    CHECK(saw_talons);
}

TEST_CASE("AI chooser: after the exclusive grapple ends, talons may target the free fighter") {
    auto lib = tanks_lib();
    auto ch = arena({{kRoc, Vec2i{2, 2}}, {kLarge, Vec2i{6, 3}}, {kLarge, Vec2i{6, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const CombatantId roc = ch.spawns[0].stable_id;
    const CombatantId held = ch.spawns[1].stable_id;
    const CombatantId free = ch.spawns[2].stable_id;
    const auto* me = rules5e::find(c->state(), roc);
    REQUIRE(me);
    const int talons = attack_index(*me, "talons");
    REQUIRE(talons >= 0);
    hold_exclusive(*c, roc, held, uint8_t(talons), 19);
    auto& st = CombatTestAccess::state(*c);
    std::erase_if(st.sourced, [&](const rules5e::SourcedCondition& e) {
        return e.condition == Condition::Grappled && e.source == roc && e.target == held;
    });
    for (auto& k : st.combatants) {
        if (k.id != held) continue;
        rules5e::remove_condition(k, Condition::Grappled);
        rules5e::remove_condition(k, Condition::Restrained);
    }
    CHECK_FALSE(rules5e::find(c->state(), held)->has(Condition::Grappled));
    CHECK_FALSE(rules5e::attack_locked(c->state(), roc, uint8_t(talons), free));
    to_turn(*c, roc);
    // Multiattack opens with the beak; continue until the talons slot, which may now name the free fighter.
    NearestEnemyPolicy policy;
    const ReactionDeciderFn decider = [&](const Combat& cc, const NeedsDecision& n) {
        return policy.decide_reaction(cc, n);
    };
    bool talons_at_free = false;
    const auto key = c->turn_key();
    for (int i = 0; i < 8 && !c->ended() && c->turn_key() == key; ++i) {
        const Command cmd = next_command(*c, free);
        CHECK_FALSE(holding_attack_vs_other(*c, cmd));
        if (cmd.kind == CommandKind::Rules && cmd.request.kind == ActionKind::Attack &&
            cmd.request.attack_index == uint8_t(talons) && cmd.request.target == free)
            talons_at_free = true;
        auto r = c->submit(cmd);
        if (r.ok && r.status == StepStatus::NeedsDecision) r = c->settle(decider);
        REQUIRE_MESSAGE(r.ok, r.error);
        if (talons_at_free) break;
    }
    CHECK(talons_at_free);
}

TEST_CASE("AI chooser: giant octopus tentacles stay on the held creature") {
    auto lib = tanks_lib();
    auto ch = arena({{kOctopus, Vec2i{5, 5}}, {kTank, Vec2i{7, 5}}, {kTank, Vec2i{7, 6}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const CombatantId oct = ch.spawns[0].stable_id;
    const CombatantId held = ch.spawns[1].stable_id;
    const CombatantId free = ch.spawns[2].stable_id;
    const auto* me = rules5e::find(c->state(), oct);
    REQUIRE(me);
    const int tentacles = attack_index(*me, "tentacles");
    REQUIRE(tentacles >= 0);
    hold_exclusive(*c, oct, held, uint8_t(tentacles), 16);
    CHECK(rules5e::attack_locked(c->state(), oct, uint8_t(tentacles), free));
    to_turn(*c, oct);
    const Command cmd = next_command(*c, free);
    CHECK_FALSE(holding_attack_vs_other(*c, cmd));
    REQUIRE(cmd.kind == CommandKind::Rules);
    REQUIRE(cmd.request.kind == ActionKind::Attack);
    CHECK(cmd.request.special == 0);
    CHECK(cmd.request.attack_index == uint8_t(tentacles));
    CHECK(cmd.request.target == held);
    CHECK_FALSE(drive_turn_watching(*c, oct, free));
}

TEST_CASE("AI chooser: a held charmer is not the retarget of a locked tentacles attack") {
    auto lib = tanks_lib();
    auto ch = arena({{kOctopus, Vec2i{5, 5}}, {kTank, Vec2i{7, 5}}, {kTank, Vec2i{7, 6}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const CombatantId oct = ch.spawns[0].stable_id;
    const CombatantId held = ch.spawns[1].stable_id;
    const CombatantId free = ch.spawns[2].stable_id;
    const auto* me = rules5e::find(c->state(), oct);
    REQUIRE(me);
    const int tentacles = attack_index(*me, "tentacles");
    REQUIRE(tentacles >= 0);
    hold_exclusive(*c, oct, held, uint8_t(tentacles), 16);
    std::vector<rules5e::Event> ev;
    REQUIRE(rules5e::apply_sourced_condition(CombatTestAccess::state(*c), held, oct, Condition::Charmed, 0, ev));
    REQUIRE(rules5e::charmed_by(c->state(), oct, held));
    to_turn(*c, oct);
    const Command cmd = next_command(*c, free);
    CHECK_FALSE(holding_attack_vs_other(*c, cmd));
    if (cmd.kind == CommandKind::Rules && cmd.request.kind == ActionKind::Attack && cmd.request.special == 0)
        CHECK(cmd.request.target != held);
    if (cmd.kind == CommandKind::Rules && cmd.request.kind == ActionKind::Attack) {
        auto refused = c->submit(cmd);
        CHECK_MESSAGE(refused.ok, refused.error);
    }
}

TEST_CASE("regression: roc vs three Large 400 HP fighters seeds 3, 1, 7 refusals == 0") {
    auto lib = tanks_lib();
    const std::vector<Vec2i> party{{12, 8}, {12, 10}, {14, 8}};
    for (uint64_t seed : {3ull, 1ull, 7ull}) {
        CAPTURE(seed);
        const RunResult rr = run_fight(lib, kRoc, {2, 2}, kLarge, party, seed);
        REQUIRE_MESSAGE(rr.ended, rr.error);
        CHECK(rr.error.empty());
        CHECK(rr.refusals == 0);
        CHECK(rr.first_refusal.empty());
    }
}

TEST_CASE("regression: other grapple holders seeds 3, 1, 7 refusals == 0") {
    auto lib = tanks_lib();
    const std::vector<Vec2i> close{{12, 6}, {12, 7}, {13, 6}};
    const std::vector<Vec2i> roc_party{{12, 8}, {12, 10}, {14, 8}};
    struct Row { const char* monster; Vec2i at; const char* pc; const std::vector<Vec2i>* party; };
    const Row rows[] = {
        {kChuul, {4, 4}, kSmall, &close},
        {kChuul, {4, 4}, kTank, &close},
        {kBehir, {4, 4}, kTank, &close},
        {kOctopus, {4, 4}, kTank, &close},
        {kOctopus, {4, 4}, kLarge, &roc_party},
        {kCrocodile, {4, 4}, kTank, &close},
    };
    for (const Row& row : rows) {
        for (uint64_t seed : {3ull, 1ull, 7ull}) {
            CAPTURE(row.monster);
            CAPTURE(seed);
            const RunResult rr = run_fight(lib, row.monster, row.at, row.pc, *row.party, seed);
            REQUIRE_MESSAGE(rr.ended, rr.error);
            CHECK(rr.refusals == 0);
            CHECK(rr.first_refusal.empty());
        }
    }
}
