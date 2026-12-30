// AI must not pick Grapple / Shove against a target more than one size larger (SRD 5.1).
// The rules layer already refuses that request (size_within_one); the built-in chooser used to
// submit it anyway, and run_to_end treated the refusal as fatal.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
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
using rules5e::EventKind;
using rules5e::Size;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kBehir = "srd51.monster.behir";
const char* kOgre = "srd51.monster.ogre";
const char* kTank = "t.fighter.tank";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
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
    Json f = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    f["id"] = kTank;
    f["hit_points"]["average"] = 400;
    REQUIRE_FALSE(lib.add(f, "character"));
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

bool illegal_special(const Combat& c, const Command& cmd) {
    if (cmd.kind != CommandKind::Rules || cmd.request.kind != ActionKind::Attack) return false;
    const auto* a = rules5e::find(c.state(), cmd.request.actor);
    const auto* t = rules5e::find(c.state(), cmd.request.target);
    if (!a || !t) return false;
    if (cmd.request.special >= 1 && cmd.request.special <= 3)
        return !rules5e::size_within_one(a->size, t->size);
    if (cmd.request.grapple_instead) return !rules5e::size_within_one(a->size, t->size);
    return false;
}

// Drive like run_to_end, recording whether any submitted command was an illegal shove / grapple.
struct DriveLog {
    RunResult rr;
    bool illegal = false;
};

DriveLog drive_watching(Combat& c, NearestEnemyPolicy& policy, uint32_t max_commands = 20000) {
    DriveLog out;
    std::optional<Combat::TurnKey> turn;
    std::optional<CombatantId> target;
    const ReactionDeciderFn decider = [&](const Combat& cc, const NeedsDecision& n) {
        return policy.decide_reaction(cc, n);
    };
    while (!c.ended() && out.rr.commands < max_commands) {
        if (c.state().legendary_window.x != 0) {
            Command pass;
            pass.request = {c.state().legendary_window.candidate, ActionKind::LegendaryAction};
            auto r = c.submit(pass);
            if (r.ok && r.status == StepStatus::NeedsDecision) r = c.settle(decider);
            ++out.rr.commands;
            if (!r.ok) { out.rr.error = r.error; return out; }
            continue;
        }
        if (!turn || !(*turn == c.turn_key())) {
            turn = c.turn_key();
            target = policy.choose_target(c, rules5e::turn_body(c.state()));
        }
        const Command cmd = next_command(c, target);
        if (illegal_special(c, cmd)) out.illegal = true;
        if (cmd.kind == CommandKind::Rules && cmd.request.kind == ActionKind::Attack && cmd.request.special == 1) {
            const auto* a = rules5e::find(c.state(), cmd.request.actor);
            const auto* t = rules5e::find(c.state(), cmd.request.target);
            if (!a || !t || !rules5e::size_within_one(a->size, t->size)) out.illegal = true;
        }
        auto r = c.submit(cmd);
        if (r.ok && r.status == StepStatus::NeedsDecision) r = c.settle(decider);
        ++out.rr.commands;
        if (!r.ok) { out.rr.error = r.error; return out; }
    }
    out.rr.ended = c.ended();
    if (!out.rr.ended && out.rr.error.empty()) out.rr.error = "command limit reached";
    return out;
}

void hold(Combat& c, CombatantId grappler, CombatantId prey) {
    std::vector<rules5e::Event> ev;
    REQUIRE(rules5e::apply_sourced_condition(CombatTestAccess::state(c), grappler, prey, Condition::Grappled, 16, ev));
    REQUIRE(rules5e::find(c.state(), prey)->has(Condition::Grappled));
}
}  // namespace

TEST_CASE("AI legality: Medium vs Huge shove/grapple refused; Medium vs Large allowed") {
    auto lib = tanks_lib();
    CHECK(lib.find(kBehir)->base.size == Size::Huge);
    CHECK(lib.find(kOgre)->base.size == Size::Large);
    CHECK(lib.find(kTank)->base.size == Size::Medium);
    CHECK_FALSE(rules5e::size_within_one(Size::Medium, Size::Huge));
    CHECK(rules5e::size_within_one(Size::Medium, Size::Large));

    {   // Huge behir holds one Medium ally; the free Medium fighter is adjacent.
        auto ch = arena({{kBehir, Vec2i{5, 5}}, {kTank, Vec2i{8, 5}}, {kTank, Vec2i{8, 6}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const CombatantId behir = ch.spawns[0].stable_id;
        const CombatantId free = ch.spawns[1].stable_id;
        const CombatantId held = ch.spawns[2].stable_id;
        hold(*c, behir, held);
        to_turn(*c, free);
        REQUIRE(c->distance_tiles(free, behir) <= 1);
        const Command cmd = next_command(*c, behir);
        const bool picked_special = cmd.request.kind == ActionKind::Attack && cmd.request.special >= 1 &&
                                    cmd.request.special <= 3;
        CHECK_FALSE(picked_special);
        CHECK_FALSE(cmd.request.grapple_instead);
        CHECK_FALSE(illegal_special(*c, cmd));
        Command shove;
        shove.request = {free, ActionKind::Attack, behir};
        shove.request.special = 3;
        auto refused = c->submit(shove);
        CHECK_FALSE(refused.ok);
        CHECK(refused.error.find("more than one size larger") != std::string::npos);
        Command grapple;
        grapple.request = {free, ActionKind::Attack, behir};
        grapple.request.special = 1;
        auto gref = c->submit(grapple);
        CHECK_FALSE(gref.ok);
        CHECK(gref.error.find("more than one size larger") != std::string::npos);
    }

    {   // Large ogre holds one Medium ally; Medium vs Large shove stays legal and is chosen.
        auto ch = arena({{kOgre, Vec2i{5, 5}}, {kTank, Vec2i{7, 5}}, {kTank, Vec2i{7, 6}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const CombatantId ogre = ch.spawns[0].stable_id;
        const CombatantId free = ch.spawns[1].stable_id;
        const CombatantId held = ch.spawns[2].stable_id;
        hold(*c, ogre, held);
        to_turn(*c, free);
        REQUIRE(c->distance_tiles(free, ogre) <= 1);
        const Command cmd = next_command(*c, ogre);
        CHECK(cmd.request.kind == ActionKind::Attack);
        CHECK(cmd.request.special == 3);
        CHECK(cmd.request.target == ogre);
        auto ok = c->submit(cmd);
        if (ok.needs) ok = c->settle(nullptr);
        CHECK_MESSAGE(ok.ok, ok.error);
    }
}

TEST_CASE("regression: behir vs three Medium 400 HP fighters seed 3 runs to completion") {
    auto lib = tanks_lib();
    auto ch = arena({{kBehir, Vec2i{4, 4}}, {kTank, Vec2i{12, 6}}, {kTank, Vec2i{12, 7}}, {kTank, Vec2i{13, 6}}});
    NearestEnemyPolicy nearest;

    {
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const DriveLog watched = drive_watching(*c, nearest);
        REQUIRE_MESSAGE(watched.rr.ended, watched.rr.error);
        CHECK_FALSE(watched.illegal);
        bool saw_grapple = false;
        for (const auto& e : c->events())
            if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::ConditionAdded &&
                e.rules.a == int32_t(Condition::Grappled))
                saw_grapple = true;
        CHECK(saw_grapple);
        for (const auto& e : c->log()) {
            const auto& q = e.step.request;
            if (q.kind != ActionKind::Attack) continue;
            if (q.special < 1 || q.special > 3) {
                if (!q.grapple_instead) continue;
            }
            const auto* a = rules5e::find(c->state(), q.actor);
            const auto* t = rules5e::find(c->state(), q.target);
            if (!a || !t) continue;
            CHECK(rules5e::size_within_one(a->size, t->size));
        }
    }

    {
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const RunResult rr = run_to_end(*c, [&](CombatantId) -> IActorPolicy* { return &nearest; });
        REQUIRE_MESSAGE(rr.ended, rr.error);
        CHECK(rr.ended);
        CHECK(rr.error.empty());
        CHECK(rr.refusals == 0);
        CHECK(rr.first_refusal.empty());
    }
}

TEST_CASE("driver fallback: a refused shove does not abort run_to_end") {
    auto lib = tanks_lib();
    auto ch = arena({{kBehir, Vec2i{5, 5}}, {kTank, Vec2i{8, 5}}, {kTank, Vec2i{8, 6}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const CombatantId behir = ch.spawns[0].stable_id;
    const CombatantId free = ch.spawns[1].stable_id;
    const CombatantId held = ch.spawns[2].stable_id;
    hold(*c, behir, held);
    to_turn(*c, free);
    Command shove;
    shove.request = {free, ActionKind::Attack, behir};
    shove.request.special = 3;
    auto refused = c->submit(shove);
    REQUIRE_FALSE(refused.ok);
    REQUIRE(refused.error.find("more than one size larger") != std::string::npos);
    NearestEnemyPolicy nearest;
    const RunResult rr = run_to_end(*c, [&](CombatantId) -> IActorPolicy* { return &nearest; });
    REQUIRE_MESSAGE(rr.ended, rr.error);
    CHECK(rr.ended);
}
