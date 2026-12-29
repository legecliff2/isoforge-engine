// run_to_end fallback chain (#580 follow-up): a refused policy command, then a plain-attack
// fallback that is unavailable, then Dodge, then EndTurn. Refusals stay visible, the encounter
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

ContentLibrary tanks_lib() {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json f = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    f["id"] = kTank;
    f["hit_points"]["average"] = 400;
    f["equipment"] = Json::array({"chain_mail", "shield", "longsword"});
    f["actions"] = Json::array({f["actions"][0]});   // longsword only: fallback cannot shoot across the arena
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

// Always submits a shove. The shove is not a plain Attack, so fallback tries a plain attack next.
class RefuseShovePolicy final : public IActorPolicy {
public:
    explicit RefuseShovePolicy(CombatantId foe) : foe_(foe) {}
    std::optional<CombatantId> choose_target(const Combat&, CombatantId) override { return foe_; }
    std::optional<Command> choose_command(const Combat&, CombatantId self, std::optional<CombatantId>) override {
        Command x;
        x.request = {self, ActionKind::Attack, foe_};
        x.request.special = 3;   // shove 5 ft: refused (Huge, and not within 5 ft)
        return x;
    }

private:
    CombatantId foe_ = 0;
};

bool saw_kind(const Combat& c, EventKind k) {
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == k) return true;
    return false;
}

struct Snap {
    RunResult rr;
    uint64_t hash = 0;
    uint64_t log_hash = 0;
    bool dodged = false;
    bool tank_dodged = false;
    bool tank_ended = false;
    uint32_t commands_after = 0;
};

Snap run_once(const ContentLibrary& lib, const world::Chunk& ch, uint64_t seed, bool spend_action_first) {
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, seed);
    REQUIRE(c);
    const CombatantId behir = ch.spawns[0].stable_id;
    const CombatantId tank = ch.spawns[1].stable_id;
    to_turn(*c, tank);
    REQUIRE(c->distance_tiles(tank, behir) > 1);
    if (spend_action_first) {
        Command d;
        d.request = {tank, ActionKind::Dodge};
        auto r = c->submit(d);
        REQUIRE_MESSAGE(r.ok, r.error);
        REQUIRE_FALSE(c->state().budget.action);
    }
    RefuseShovePolicy refuse{behir};
    NearestEnemyPolicy nearest;
    Snap out;
    out.rr = run_to_end(*c, [&](CombatantId id) -> IActorPolicy* {
        return id == tank ? static_cast<IActorPolicy*>(&refuse) : &nearest;
    });
    out.hash = c->hash();
    out.log_hash = c->log_hash();
    out.dodged = saw_kind(*c, EventKind::Dodged);
    for (const auto& e : c->log()) {
        if (e.step.request.actor != tank) continue;
        if (e.step.request.kind == ActionKind::Dodge) out.tank_dodged = true;
        if (e.step.request.kind == ActionKind::EndTurn) out.tank_ended = true;
    }
    out.commands_after = out.rr.commands;
    int turns = 0;
    for (const auto& e : c->events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::TurnStarted) ++turns;
    CHECK(turns > 1);   // the encounter continued past the refused command
    return out;
}
}  // namespace

TEST_CASE("run_to_end fallback: refused shove, plain attack unavailable, Dodge, then EndTurn") {
    auto lib = tanks_lib();
    auto ch = arena({{kBehir, Vec2i{4, 4}}, {kTank, Vec2i{20, 20}}});

    const Snap a = run_once(lib, ch, 3, false);
    CHECK(a.rr.error.empty());
    CHECK(a.rr.refusals > 0);
    CHECK_FALSE(a.rr.first_refusal.empty());
    CHECK(a.dodged);
    CHECK(a.tank_dodged);
    CHECK(a.tank_ended);
    CHECK(a.rr.ended);
    CHECK(a.rr.commands > 2);   // refused command, Dodge, EndTurn, then the fight continues

    const Snap b = run_once(lib, ch, 3, false);
    CHECK(b.rr.refusals == a.rr.refusals);
    CHECK(b.rr.first_refusal == a.rr.first_refusal);
    CHECK(b.rr.commands == a.rr.commands);
    CHECK(b.hash == a.hash);
    CHECK(b.log_hash == a.log_hash);
}

TEST_CASE("run_to_end fallback: action already spent reaches EndTurn") {
    auto lib = tanks_lib();
    auto ch = arena({{kBehir, Vec2i{4, 4}}, {kTank, Vec2i{20, 20}}});

    const Snap a = run_once(lib, ch, 3, true);
    CHECK(a.rr.error.empty());
    CHECK(a.rr.refusals > 0);
    CHECK_FALSE(a.rr.first_refusal.empty());
    CHECK(a.dodged);   // the setup Dodge
    CHECK(a.tank_ended);
    CHECK(a.rr.ended);
    CHECK(a.rr.commands > 1);

    const Snap b = run_once(lib, ch, 3, true);
    CHECK(b.rr.refusals == a.rr.refusals);
    CHECK(b.rr.first_refusal == a.rr.first_refusal);
    CHECK(b.hash == a.hash);
    CHECK(b.log_hash == a.log_hash);
}
