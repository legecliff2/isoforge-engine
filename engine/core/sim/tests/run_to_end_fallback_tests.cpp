// run_to_end fallback chain (#580 follow-up): a refused policy command, then a legal plain
// attack when one is in reach, else Dodge, else EndTurn. Refusals stay visible, the encounter
// continues, and two identical runs hash the same.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::EventKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kBehir = "srd51.monster.behir";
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

ContentLibrary tanks_lib(bool melee_only) {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json f = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    f["id"] = kTank;
    f["hit_points"]["average"] = 400;
    if (melee_only) {
        f["equipment"] = Json::array({"chain_mail", "shield", "longsword"});
        f["actions"] = Json::array({f["actions"][0]});   // longsword only: fallback cannot shoot across the arena
    }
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

// Submits a shove. once: only the first command is the shove; later commands use next_command.
class RefuseShovePolicy final : public IActorPolicy {
public:
    RefuseShovePolicy(CombatantId foe, bool once) : foe_(foe), once_(once) {}
    std::optional<CombatantId> choose_target(const Combat&, CombatantId) override { return foe_; }
    std::optional<Command> choose_command(const Combat&, CombatantId self, std::optional<CombatantId>) override {
        if (once_ && used_) return std::nullopt;
        used_ = true;
        Command x;
        x.request = {self, ActionKind::Attack, foe_};
        x.request.special = 3;   // shove 5 ft: refused (Huge, or not within 5 ft)
        return x;
    }

private:
    CombatantId foe_ = 0;
    bool once_ = false;
    bool used_ = false;
};

struct Logged {
    ActionKind kind = ActionKind::EndTurn;
    CombatantId target = 0;
    uint8_t special = 0;
};

std::vector<Logged> tank_log(const Combat& c, CombatantId tank) {
    std::vector<Logged> out;
    for (const auto& e : c.log()) {
        if (e.step.request.actor != tank) continue;
        out.push_back({e.step.request.kind, e.step.request.target, e.step.request.special});
    }
    return out;
}

struct Snap {
    RunResult rr;
    uint64_t hash = 0;
    uint64_t log_hash = 0;
    std::vector<Logged> tank;
};

Snap run_once(const ContentLibrary& lib, const world::Chunk& ch, uint64_t seed, bool spend_action_first, bool refuse_once) {
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, seed);
    REQUIRE(c);
    const CombatantId behir = ch.spawns[0].stable_id;
    const CombatantId tank = ch.spawns[1].stable_id;
    to_turn(*c, tank);
    if (spend_action_first) {
        Command d;
        d.request = {tank, ActionKind::Dodge};
        auto r = c->submit(d);
        REQUIRE_MESSAGE(r.ok, r.error);
        REQUIRE_FALSE(c->state().budget.action);
    }
    RefuseShovePolicy refuse{behir, refuse_once};
    NearestEnemyPolicy nearest;
    Snap out;
    out.rr = run_to_end(*c, [&](CombatantId id) -> IActorPolicy* {
        return id == tank ? static_cast<IActorPolicy*>(&refuse) : &nearest;
    });
    out.hash = c->hash();
    out.log_hash = c->log_hash();
    out.tank = tank_log(*c, tank);
    int turns = 0;
    for (const auto& e : c->events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::TurnStarted) ++turns;
    CHECK(turns > 1);   // the encounter continued past the refused command
    return out;
}

void same_run(const Snap& a, const Snap& b) {
    CHECK(b.rr.refusals == a.rr.refusals);
    CHECK(b.rr.first_refusal == a.rr.first_refusal);
    CHECK(b.rr.commands == a.rr.commands);
    CHECK(b.hash == a.hash);
    CHECK(b.log_hash == a.log_hash);
}
}  // namespace

TEST_CASE("run_to_end fallback: refused shove, then a legal plain attack") {
    auto lib = tanks_lib(false);
    // Huge behir at (4,4) occupies 4..6. Tank at (7,5) is adjacent, so the longsword is in reach.
    auto ch = arena({{kBehir, Vec2i{4, 4}}, {kTank, Vec2i{7, 5}}});
    ecs::Registry reg;
    auto probe = Combat::create(reg, ch, lib, 3);
    REQUIRE(probe);
    const CombatantId behir = ch.spawns[0].stable_id;
    const CombatantId tank = ch.spawns[1].stable_id;
    to_turn(*probe, tank);
    REQUIRE(probe->distance_tiles(tank, behir) <= 1);

    const Snap a = run_once(lib, ch, 3, false, true);
    CHECK(a.rr.error.empty());
    CHECK(a.rr.refusals == 1);
    CHECK_FALSE(a.rr.first_refusal.empty());
    REQUIRE_FALSE(a.tank.empty());
    CHECK(a.tank[0].kind == ActionKind::Attack);
    CHECK(a.tank[0].special == 0);
    CHECK(a.tank[0].target == behir);
    CHECK(a.rr.ended);

    const Snap b = run_once(lib, ch, 3, false, true);
    same_run(a, b);
}

TEST_CASE("run_to_end fallback: refused shove, plain attack unavailable, Dodge, then EndTurn") {
    auto lib = tanks_lib(true);
    auto ch = arena({{kBehir, Vec2i{4, 4}}, {kTank, Vec2i{20, 20}}});

    const Snap a = run_once(lib, ch, 3, false, false);
    CHECK(a.rr.error.empty());
    CHECK(a.rr.refusals > 0);
    CHECK_FALSE(a.rr.first_refusal.empty());
    REQUIRE(a.tank.size() >= 2);
    CHECK(a.tank[0].kind == ActionKind::Dodge);
    CHECK(a.tank[1].kind == ActionKind::EndTurn);
    int dodges = 0, ends = 0;
    for (const Logged& q : a.tank) {
        if (q.kind == ActionKind::Dodge) ++dodges;
        if (q.kind == ActionKind::EndTurn) ++ends;
    }
    CHECK(dodges >= 1);
    CHECK(ends >= 1);
    CHECK(a.rr.ended);

    const Snap b = run_once(lib, ch, 3, false, false);
    same_run(a, b);
}

TEST_CASE("run_to_end fallback: action already spent reaches EndTurn") {
    auto lib = tanks_lib(true);
    auto ch = arena({{kBehir, Vec2i{4, 4}}, {kTank, Vec2i{20, 20}}});

    const Snap a = run_once(lib, ch, 3, true, false);
    CHECK(a.rr.error.empty());
    CHECK(a.rr.refusals > 0);
    CHECK_FALSE(a.rr.first_refusal.empty());
    REQUIRE(a.tank.size() >= 2);
    CHECK(a.tank[0].kind == ActionKind::Dodge);     // setup, before run_to_end
    CHECK(a.tank[1].kind == ActionKind::EndTurn);   // fallback: plain attack and Dodge unavailable
    int ends_after_setup = 0;
    for (std::size_t i = 1; i < a.tank.size(); ++i)
        if (a.tank[i].kind == ActionKind::EndTurn) ++ends_after_setup;
    CHECK(ends_after_setup >= 1);
    CHECK(a.rr.ended);

    const Snap b = run_once(lib, ch, 3, true, false);
    same_run(a, b);
}
