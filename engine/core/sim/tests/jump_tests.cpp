// Phase 2 jumping (SRD 5.1 Strength). jump_kind 0 stays the B8 label.
#include <doctest/doctest.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "rules5e/d20.hpp"
#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {   // same definition as hash_fold_tests.cpp (ODR)
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
    static std::vector<LogEntry>& log(Combat& c) { return c.log_; }
    static std::vector<Combat::MaterialUse>& materials(Combat& c) { return c.materials_used_; }
    static std::shared_ptr<const rules5e::SpellBook>& spells(Combat& c) { return c.spells_; }
};
}   // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::EventKind;
namespace tf = world::tile_flags;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json jumper(const std::string& id, int str, int speed, int dex = 10) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["id"] = "test.monster." + id;
    m["abilities"]["str"] = str;
    m["abilities"]["dex"] = dex;
    m["speed"] = {{"walk", speed}};
    m["hit_points"]["average"] = 40;
    m["armor_class"]["value"] = 10;
    return m;
}

struct Cell { Vec2i p; uint8_t flags = 0; bool ground = true; uint8_t elevation = 0; };

world::Chunk arena(const std::string& who, const std::vector<Cell>& cells, bool ground = false,
                   std::optional<Vec2i> foe_at = Vec2i{28, 28}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    c.elevation_is_ground = ground;
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (const Cell& k : cells) {
        auto& t = c.layers[0][std::size_t(k.p.y * 32 + k.p.x)];
        t.flags = k.flags;
        t.elevation = k.elevation;
        if (!k.ground) t.tile = 0;
    }
    c.spawns.push_back({"test.monster." + who, Vec2i{4, 4}, world::spawn_stable_id(c.coord, 0), R"({"team":"a"})"});
    if (foe_at)
        c.spawns.push_back({"test.monster.foe", *foe_at, world::spawn_stable_id(c.coord, 1), R"({"team":"b"})"});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    ContentLibrary l;
    std::optional<Combat> c;
    CombatantId me = 0;
    CombatantId foe = 0;
    Fight(const std::string& who, int str, int speed, const std::vector<Cell>& cells = {}, uint64_t seed = 1,
          bool ground = false, int dex = 10, std::optional<Vec2i> foe_at = Vec2i{28, 28})
        : chunk(arena(who, cells, ground, foe_at)) {
        REQUIRE_FALSE(l.add(jumper(who, str, speed, dex), "monster"));
        REQUIRE_FALSE(l.add(jumper("foe", 10, 30), "monster"));
        c = Combat::create(reg, chunk, l, seed);
        REQUIRE(c);
        me = chunk.spawns[0].stable_id;
        if (foe_at) foe = chunk.spawns[1].stable_id;
        to(me);
    }
    void to(CombatantId id) {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == id);
    }
    SubmitResult go(Vec2i to, uint8_t kind = 0, uint16_t feet = 0) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = to;
        s.request.jump_kind = kind;
        s.request.jump_ft = feet;
        return c->submit(s);
    }
    SubmitResult step(Vec2i to) { return go(to); }
    SubmitResult jump(Vec2i to) { return go(to, 1, 5); }
    SubmitResult high(uint16_t feet) { return go(c->pos(me), 2, feet); }
    // One command naming the landing. A high jump passes the current tile and the feet.
    SubmitResult leap(Vec2i to, uint8_t kind = 1, uint16_t feet = 0) {
        Command s;
        s.kind = CommandKind::Jump;
        s.to = to;
        s.request.jump_kind = kind;
        s.request.jump_ft = feet;
        return c->submit(s);
    }
    int left() const { return c->state().budget.movement_ft; }
    uint16_t runup() const { return c->state().budget.runup_ft; }
    rules5e::Combatant& body() {
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == me) return k;
        REQUIRE(false);
        return CombatTestAccess::state(*c).combatants.front();
    }
    void replay() {
        ecs::Registry r2;
        std::string err;
        auto again = eng::sim::replay(r2, chunk, l, c->seed(), c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
        CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
    }
};

bool moved_jump(const rules5e::Event& e, CombatantId id) {
    return e.kind == EventKind::Moved && e.actor == id && (e.c & kMovedJump) != 0;
}

const rules5e::Event* last_check(const Combat& c) {
    const rules5e::Event* found = nullptr;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::CheckRolled && e.rules.target == 0)
            found = &e.rules;   // Acrobatics is skill 0
    return found;
}

}   // namespace

TEST_CASE("phase 2 jump: halved speed floors, and the grid keeps the last 5 ft") {
    // effective_speed halves exhaustion with s /= 2. That is the helper, and it floors.
    CHECK(rules5e::halved_speed_ft(17) == 8);
    CHECK(rules5e::halved_speed_ft(5) == 2);
    CHECK(rules5e::halved_speed_ft(1) == 0);
    CHECK(rules5e::halved_speed_ft(0) == 0);
    CHECK(rules5e::jump_usable_ft(8) == 5);    // Str 17 standing long jump
    CHECK(rules5e::jump_usable_ft(17) == 15);
    CHECK(rules5e::jump_usable_ft(6) == 5);    // high jump 3 + 3
    CHECK(rules5e::jump_usable_ft(3) == 0);
}

TEST_CASE("phase 2 jump: long jump running and standing, over-limit and over-movement") {
    Fight stand("s", 17, 30);   // standing 8 ft, usable 5
    REQUIRE(stand.jump({5, 4}).ok);
    CHECK(stand.left() == 25);                 // cost is 5, not terrain
    CHECK(stand.jump({6, 4}).error == "jump exceeds long jump distance");
    Fight run("r", 10, 30);     // running 10, standing 5
    REQUIRE(run.step({5, 4}).ok);
    REQUIRE(run.step({6, 4}).ok);              // 10 ft on foot
    CHECK(run.runup() == 10);
    REQUIRE(run.jump({7, 4}).ok);
    REQUIRE(run.jump({8, 4}).ok);              // 10 ft
    CHECK(run.jump({9, 4}).error == "jump exceeds long jump distance");
    Fight poor("p", 10, 30);
    for (int x = 5; x <= 9; ++x) REQUIRE(poor.step({x, 4}).ok);   // 25 ft, 5 left
    REQUIRE(poor.jump({10, 4}).ok);            // spends the last 5
    CHECK(poor.jump({11, 4}).error == "not enough movement");
    // Difficult ground under the jump costs the feet cleared, not double.
    Fight dirt("d", 16, 40, {{{5, 4}, tf::kDifficult}, {{6, 4}, tf::kDifficult}});
    REQUIRE(dirt.step({5, 4}).ok);
    CHECK(dirt.left() == 30);                  // a walk pays 10
    REQUIRE(dirt.step({6, 4}).ok);             // run-up is distance, 10 ft, even on difficult ground
    CHECK(dirt.runup() == 10);
    const int before = dirt.left();
    REQUIRE(dirt.jump({7, 4}).ok);
    CHECK(dirt.left() == before - 5);
}

TEST_CASE("phase 2 jump: high jump spends movement and writes no altitude") {
    Fight hi("h", 16, 30);   // mod +3, running 6 -> 5, standing half of 6 is 3 -> 0
    CHECK(hi.high(5).error == "jump exceeds high jump distance");
    REQUIRE(hi.step({5, 4}).ok);
    REQUIRE(hi.step({6, 4}).ok);
    const int alt = rules5e::find(hi.c->state(), hi.me)->alt_ft;
    const std::size_t n = hi.c->events().size();
    REQUIRE(hi.high(5).ok);
    CHECK(hi.left() == 15);                    // 30 - 10 walk - 5 hop
    CHECK(rules5e::find(hi.c->state(), hi.me)->alt_ft == alt);
    CHECK(hi.c->pos(hi.me) == Vec2i{6, 4});
    for (std::size_t i = n; i < hi.c->events().size(); ++i)
        CHECK(hi.c->events()[i].kind != SimEvent::Kind::AltitudeChanged);
    bool flagged = false;
    for (std::size_t i = n; i < hi.c->events().size(); ++i) {
        const auto& e = hi.c->events()[i];
        if (e.kind == SimEvent::Kind::Rules && moved_jump(e.rules, hi.me)) {
            flagged = true;
            CHECK(e.rules.c == kMovedJump);
            CHECK(e.rules.a == 5);
            CHECK(e.rules.b == 15);            // movement left stays on a jump
        }
    }
    CHECK(flagged);
    CHECK(hi.c->log().back().step.request.jump_kind == 2);
    CHECK(hi.high(5).error == "jump exceeds high jump distance");   // the hop spent the usable 5
}

TEST_CASE("phase 2 jump: prone, and each run-up breaker") {
    Fight prone("p", 16, 30);
    rules5e::add_condition(prone.body(), rules5e::Condition::Prone);
    CHECK(prone.jump({5, 4}).error == "cannot jump while prone");

    auto two_fails = [](Fight& f) {
        auto first = f.jump({f.c->pos(f.me).x + 1, f.c->pos(f.me).y});
        REQUIRE_MESSAGE(first.ok, first.error);
        const Vec2i at = f.c->pos(f.me);
        CHECK(f.jump({at.x + 1, at.y}).error == "jump exceeds long jump distance");
    };
    Fight dash("d", 10, 40);
    REQUIRE(dash.step({5, 4}).ok);
    REQUIRE(dash.step({6, 4}).ok);
    Command act;
    act.request = {dash.me, ActionKind::Dash};
    REQUIRE(dash.c->submit(act).ok);
    CHECK(dash.runup() == 0);
    two_fails(dash);

    Fight bonus("b", 10, 40);   // Nimble Escape: Disengage is a bonus action
    REQUIRE(bonus.step({5, 4}).ok);
    REQUIRE(bonus.step({6, 4}).ok);
    Command dis;
    dis.request = {bonus.me, ActionKind::Disengage};
    dis.request.as_bonus_action = true;
    REQUIRE(bonus.c->submit(dis).ok);
    CHECK(bonus.runup() == 0);
    two_fails(bonus);

    Fight up("u", 10, 40);
    REQUIRE(up.step({5, 4}).ok);
    REQUIRE(up.step({6, 4}).ok);
    rules5e::add_condition(up.body(), rules5e::Condition::Prone);
    CHECK(up.runup() == 10);                   // the condition itself is not a move
    Command stand;
    stand.request = {up.me, ActionKind::StandUp};
    REQUIRE(up.c->submit(stand).ok);
    CHECK(up.runup() == 0);
    two_fails(up);

    Fight crawl("c", 10, 80);   // crawl doubles the step, standing up takes half; 80 leaves a standing jump
    REQUIRE(crawl.step({5, 4}).ok);
    REQUIRE(crawl.step({6, 4}).ok);
    rules5e::add_condition(crawl.body(), rules5e::Condition::Prone);
    REQUIRE(crawl.step({7, 4}).ok);            // crawling
    CHECK(crawl.runup() == 0);
    Command stand2;
    stand2.request = {crawl.me, ActionKind::StandUp};
    REQUIRE(crawl.c->submit(stand2).ok);
    two_fails(crawl);

    Json fly = jumper("flyer", 10, 40);
    fly["speed"]["fly"] = 40;
    Json swim = jumper("swimmer", 10, 40);
    swim["speed"]["swim"] = 30;
    Json climb = jumper("climber", 10, 40);
    climb["speed"]["climb"] = 30;
    auto mode_breaks = [](Json who, const std::vector<Cell>& cells, auto between) {
        ContentLibrary l;
        REQUIRE_FALSE(l.add(who, "monster"));
        REQUIRE_FALSE(l.add(jumper("foe", 10, 30), "monster"));
        world::Chunk ch = arena(who["id"].get<std::string>().substr(std::string("test.monster.").size()), cells);
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, l, 1);
        REQUIRE(c);
        const CombatantId me = ch.spawns[0].stable_id;
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        Command a;
        a.kind = CommandKind::Step;
        a.to = {5, 4};
        REQUIRE(c->submit(a).ok);
        a.to = {6, 4};
        REQUIRE(c->submit(a).ok);
        CHECK(c->state().budget.runup_ft == 10);
        between(*c, me);
        CHECK(c->state().budget.runup_ft == 0);
        c->set_altitude(me, 0, kAltMove);
        a.to = {c->pos(me).x + 1, c->pos(me).y};
        a.request.jump_kind = 1;
        a.request.jump_ft = 5;
        REQUIRE(c->submit(a).ok);
        a.to = {c->pos(me).x + 1, c->pos(me).y};
        CHECK(c->submit(a).error == "jump exceeds long jump distance");
    };
    mode_breaks(fly, {}, [](Combat& c, CombatantId me) {
        c.set_altitude(me, 5, kAltMove);
        Command s;
        s.kind = CommandKind::Step;
        s.to = {7, 4};
        REQUIRE(c.submit(s).ok);
        CHECK(c.log().back().step.request.move_mode == 1);
    });
    mode_breaks(swim, {{{7, 4}, tf::kWater}}, [](Combat& c, CombatantId) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = {7, 4};
        REQUIRE(c.submit(s).ok);
        CHECK(c.log().back().step.request.move_mode == 2);
    });
    mode_breaks(climb, {{{7, 4}, uint8_t(tf::kBlocksMove | tf::kClimbable)}}, [](Combat& c, CombatantId) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = {7, 4};
        REQUIRE(c.submit(s).ok);
        CHECK(c.log().back().step.request.move_mode == 3);
    });
}

TEST_CASE("phase 2 jump: an opportunity attack that does not move the jumper keeps the running start") {
    Fight f("oa", 10, 30, {}, 1, false, 10, Vec2i{4, 5});
    REQUIRE(f.step({5, 4}).ok);                // still adjacent
    auto leave = f.step({6, 4});               // leaves the foe's reach
    REQUIRE(leave.status == StepStatus::NeedsDecision);
    REQUIRE(leave.needs);
    CHECK(leave.needs->trigger == ReactionTrigger::LeavingReach);
    auto taken = f.c->decide({leave.needs->window_seq, true, 0});
    REQUIRE(taken.ok);
    CHECK(f.c->pos(f.me) == Vec2i{6, 4});      // the attack did not move the jumper
    CHECK(f.runup() == 10);
    REQUIRE(f.jump({7, 4}).ok);
    REQUIRE(f.jump({8, 4}).ok);                // running 10; standing would stop at 5
}

TEST_CASE("phase 2 jump: chasm, step-up, drop, and a difficult landing") {
    std::vector<Cell> chasm = {{{7, 4}, tf::kOpenAir, false}, {{8, 4}, tf::kOpenAir, false}};
    Fight gap("g", 16, 40, chasm);             // running 15 ft clears the two-tile chasm
    REQUIRE(gap.step({5, 4}).ok);
    REQUIRE(gap.step({6, 4}).ok);
    REQUIRE(gap.jump({7, 4}).ok);              // over open air
    CHECK(gap.c->pos(gap.me) == Vec2i{7, 4});
    REQUIRE(gap.jump({8, 4}).ok);
    REQUIRE(gap.jump({9, 4}).ok);              // standable landing
    CHECK(gap.c->pos(gap.me) == Vec2i{9, 4});
    CHECK(gap.jump({10, 4}).error == "jump exceeds long jump distance");

    Fight hole("h", 10, 30, {{{5, 4}, tf::kOpenAir, false}});
    CHECK(hole.jump({5, 4}).error == "landing tile is not standable");   // standing 5 ft cannot clear past the hole
    CHECK(hole.step({5, 4}).error == "tile not walkable");                // a walk still cannot enter it

    Fight stepup("su", 20, 30, {{{6, 4}, 0, true, 1}}, 1, true);   // standing 10 ft, two tiles
    REQUIRE(stepup.jump({5, 4}).ok);
    auto rose = stepup.jump({6, 4});
    REQUIRE_MESSAGE(rose.ok, rose.error);     // a 5 ft rise is the walk step-up
    Fight cliff("cl", 16, 30, {{{5, 4}, 0, true, 2}}, 1, true);
    CHECK(cliff.jump({5, 4}).error == "jump cannot step up that far");

    Fight drop("dr", 16, 30, {{{4, 4}, 0, true, 4}}, 1, true);
    const std::size_t n = drop.c->events().size();
    REQUIRE(drop.jump({5, 4}).ok);
    bool fell = false;
    for (std::size_t i = n; i < drop.c->events().size(); ++i) {
        const auto& e = drop.c->events()[i];
        if (e.kind == SimEvent::Kind::AltitudeChanged && e.actor == drop.me && e.rules.b == kAltFall) fell = true;
    }
    CHECK(fell);
    CHECK(drop.body().has(rules5e::Condition::Prone));
    CHECK(drop.jump({6, 4}).error == "cannot jump while prone");

    auto rng_of = [](Combat& c) { return c.state().rng.save(); };
    Fight flat("fl", 16, 30);
    const auto rng0 = rng_of(*flat.c);
    REQUIRE(flat.jump({5, 4}).ok);
    const auto rng1 = rng_of(*flat.c);
    CHECK(rng0.state == rng1.state);
    CHECK(rng0.inc == rng1.inc);
    CHECK(last_check(*flat.c) == nullptr);

    bool saw_pass = false, saw_fail = false;
    for (uint64_t seed = 1; seed < 60 && !(saw_pass && saw_fail); ++seed) {
        Fight hard("dh", 16, 30, {{{5, 4}, tf::kDifficult}}, seed);
        REQUIRE(hard.jump({5, 4}).ok);
        const rules5e::Event* chk = last_check(*hard.c);
        REQUIRE(chk);
        CHECK(chk->target == 0);              // Acrobatics
        if ((chk->c & 1) != 0) {
            CHECK_FALSE(hard.body().has(rules5e::Condition::Prone));
            saw_pass = true;
        } else {
            CHECK(hard.body().has(rules5e::Condition::Prone));
            saw_fail = true;
        }
    }
    CHECK(saw_pass);
    CHECK(saw_fail);
}

TEST_CASE("phase 2 jump: opportunity attack mid-jump, and the Moved flag only on jump steps") {
    Fight f("mid", 16, 30, {}, 1, false, 10, Vec2i{5, 4});
    auto r = f.jump({3, 4});                   // straight away: leaves the adjacent foe
    REQUIRE(r.status == StepStatus::NeedsDecision);
    REQUIRE(r.needs);
    CHECK(r.needs->reactor == f.foe);
    auto done = f.c->decide({r.needs->window_seq, false, 0});
    REQUIRE(done.ok);
    CHECK(f.c->log().back().step.request.jump_kind == 1);
    CHECK(f.c->log().back().step.request.leaves_reach);
    int jump_flags = 0, plain = 0;
    for (const auto& e : f.c->events()) {
        if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::Moved || e.rules.actor != f.me) continue;
        if ((e.rules.c & kMovedJump) != 0) {
            CHECK(e.rules.c == kMovedJump);
            ++jump_flags;
        } else ++plain;
    }
    CHECK(jump_flags == 1);
    CHECK(plain == 0);
    auto walked = f.step({2, 4});
    REQUIRE_MESSAGE(walked.ok, walked.error);
    const rules5e::Event* last_move = nullptr;
    for (const auto& e : f.c->events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::Moved && e.rules.actor == f.me)
            last_move = &e.rules;
    REQUIRE(last_move);
    CHECK(last_move->c == 0);
    CHECK(f.c->log().back().step.request.jump_kind == 0);
}

TEST_CASE("phase 2 jump: leap traits, and a scripted lion Pounce after Running Leap") {
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/bulette.json"), "monster"));
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/giant_toad.json"), "monster"));
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/giant_frog.json"), "monster"));
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/lion.json"), "monster"));
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    CHECK(lib.find("srd51.monster.bulette")->base.leap.long_ft == 30);
    CHECK(lib.find("srd51.monster.bulette")->base.leap.high_ft == 15);
    CHECK_FALSE(lib.find("srd51.monster.bulette")->base.leap.needs_run);
    CHECK(lib.find("srd51.monster.giant_toad")->base.leap.long_ft == 20);
    CHECK(lib.find("srd51.monster.giant_toad")->base.leap.high_ft == 10);
    CHECK(lib.find("srd51.monster.giant_frog")->base.leap.long_ft == 20);
    CHECK(lib.find("srd51.monster.giant_frog")->base.leap.high_ft == 10);
    CHECK(lib.find("srd51.monster.lion")->base.leap.long_ft == 25);
    CHECK(lib.find("srd51.monster.lion")->base.leap.high_ft == 0);
    CHECK(lib.find("srd51.monster.lion")->base.leap.needs_run);
    CHECK(lib.find("srd51.monster.goblin")->base.leap.long_ft == 0);

    auto leap_of = [&](const char* id, int tiles_without_run, const char* expect) {
        world::Chunk ch{};
        ch.coord = {2, 2, 0};
        ch.origin = world::Chunk::Origin::Handcrafted;
        ch.palette = {"", "floor"};
        for (auto& cell : ch.layers[0]) cell.tile = 1;
        ch.spawns.push_back({id, Vec2i{2, 8}, world::spawn_stable_id(ch.coord, 0), R"({"team":"a"})"});
        ch.spawns.push_back({"srd51.monster.goblin", Vec2i{28, 28}, world::spawn_stable_id(ch.coord, 1), R"({"team":"b"})"});
        ch.content_hash = world::compute_content_hash(ch);
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const CombatantId me = ch.spawns[0].stable_id;
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        for (int i = 0; i < tiles_without_run; ++i) {
            Command s;
            s.kind = CommandKind::Step;
            s.to = {3 + i, 8};
            s.request.jump_kind = 1;
            s.request.jump_ft = 5;
            auto r = c->submit(s);
            REQUIRE_MESSAGE(r.ok, r.error);
        }
        Command too_far;
        too_far.kind = CommandKind::Step;
        too_far.to = {3 + tiles_without_run, 8};
        too_far.request.jump_kind = 1;
        too_far.request.jump_ft = 5;
        CHECK(c->submit(too_far).error == expect);
    };
    leap_of("srd51.monster.bulette", 6, "jump exceeds long jump distance");   // 30 ft, no run-up; Str 19 standing is one tile
    leap_of("srd51.monster.giant_toad", 4, "not enough movement");            // speed 20 spends the 20 ft trait
    leap_of("srd51.monster.giant_frog", 4, "jump exceeds long jump distance");

    // Lion: standing long jump is Strength (17 -> 8 -> 5). Running long jump is 25. High jump stays Strength.
    world::Chunk lion{};
    lion.coord = {3, 3, 0};
    lion.origin = world::Chunk::Origin::Handcrafted;
    lion.palette = {"", "floor"};
    for (auto& cell : lion.layers[0]) cell.tile = 1;
    lion.spawns.push_back({"srd51.monster.lion", Vec2i{2, 10}, world::spawn_stable_id(lion.coord, 0), R"({"team":"a"})"});
    lion.spawns.push_back({"srd51.monster.goblin", Vec2i{11, 10}, world::spawn_stable_id(lion.coord, 1), R"({"team":"b"})"});
    lion.content_hash = world::compute_content_hash(lion);
    ecs::Registry reg;
    auto c = Combat::create(reg, lion, lib, 1);
    REQUIRE(c);
    const CombatantId me = lion.spawns[0].stable_id, prey = lion.spawns[1].stable_id;
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    for (auto& k : CombatTestAccess::state(*c).combatants)
        if (k.id == prey) k.ac = 5;
    Command one;
    one.kind = CommandKind::Step;
    one.to = {3, 10};
    one.request.jump_kind = 1;
    one.request.jump_ft = 5;
    REQUIRE(c->submit(one).ok);
    one.to = {4, 10};
    CHECK(c->submit(one).error == "jump exceeds long jump distance");
    Command back;
    back.kind = CommandKind::Step;
    back.to = {2, 10};
    REQUIRE(c->submit(back).ok);
    Command hop;
    hop.kind = CommandKind::Step;
    hop.to = c->pos(me);
    hop.request.jump_kind = 2;
    hop.request.jump_ft = 5;
    CHECK(c->submit(hop).error == "jump exceeds high jump distance");   // standing high jump of 6 is 3 ft
    Command end;
    end.request = {me, ActionKind::EndTurn};
    auto ended = c->submit(end);
    REQUIRE_MESSAGE(ended.ok, ended.error);
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me; ++i) {
        end.request.actor = rules5e::current_actor(c->state());
        auto turn = c->submit(end);
        REQUIRE_MESSAGE(turn.ok, turn.error);
    }
    // 10 ft on foot, then five jump tiles (25 ft). A sixth jump tile is over the trait. Movement is left, so the refusal is the distance.
    const Vec2i start = c->pos(me);
    for (int i = 1; i <= 2; ++i) {
        Command w;
        w.kind = CommandKind::Step;
        w.to = {start.x + i, start.y};
        REQUIRE(c->submit(w).ok);
    }
    for (int i = 3; i <= 7; ++i) {
        Command j;
        j.kind = CommandKind::Step;
        j.to = {start.x + i, start.y};
        j.request.jump_kind = 1;
        j.request.jump_ft = 5;
        auto r = c->submit(j);
        REQUIRE_MESSAGE(r.ok, r.error);
    }
    CHECK(c->submit([&] {
        Command j;
        j.kind = CommandKind::Step;
        j.to = {start.x + 8, start.y};
        j.request.jump_kind = 1;
        j.request.jump_ft = 5;
        return j;
    }()).error == "jump exceeds long jump distance");
    // Pounce: the same straight Running Leap, then the claw. The prey stands one tile past the landing.
    bool pounce = false;
    for (uint64_t seed = 1; seed < 30 && !pounce; ++seed) {
        ecs::Registry reg2;
        auto c2 = Combat::create(reg2, lion, lib, seed);
        REQUIRE(c2);
        for (int i = 0; i < 8 && rules5e::current_actor(c2->state()) != me; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c2->state()), ActionKind::EndTurn};
            REQUIRE(c2->submit(e).ok);
        }
        for (auto& k : CombatTestAccess::state(*c2).combatants)
            if (k.id == prey) { k.ac = 5; k.hp = 40; }
        const Vec2i s0 = c2->pos(me);
        bool moved = true;
        for (int i = 1; i <= 2 && moved; ++i) {
            Command w;
            w.kind = CommandKind::Step;
            w.to = {s0.x + i, s0.y};
            moved = c2->submit(w).ok;
        }
        for (int i = 3; i <= 7 && moved; ++i) {
            Command j;
            j.kind = CommandKind::Step;
            j.to = {s0.x + i, s0.y};
            j.request.jump_kind = 1;
            j.request.jump_ft = 5;
            moved = c2->submit(j).ok;
        }
        if (!moved) continue;
        const std::size_t from = c2->events().size();
        Command claw;
        claw.request = {me, ActionKind::Attack, prey, 1};
        auto hit = c2->submit(claw);
        if (!hit.ok) continue;
        c2->settle(nullptr);
        for (std::size_t i = from; i < c2->events().size(); ++i) {
            const auto& e = c2->events()[i];
            if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == prey)
                pounce = true;
        }
    }
    CHECK(pounce);

    Fight lion_hi("lh", 17, 50);
    // The fixture above is the real lion. This Str 17 body has no trait, so a running high jump is 5 ft.
    REQUIRE(lion_hi.step({5, 4}).ok);
    REQUIRE(lion_hi.step({6, 4}).ok);
    REQUIRE(lion_hi.high(5).ok);
    CHECK(lion_hi.high(5).error == "jump exceeds high jump distance");
}

TEST_CASE("phase 2 jump: replay, old content, and a legacy jump_ft label") {
    Fight f("rep", 16, 40, {{{8, 4}, tf::kOpenAir, false}});
    REQUIRE(f.step({5, 4}).ok);
    REQUIRE(f.step({6, 4}).ok);
    REQUIRE(f.jump({7, 4}).ok);
    REQUIRE(f.jump({8, 4}).ok);
    REQUIRE(f.jump({9, 4}).ok);
    f.replay();

    ContentLibrary old;
    Json g = load_json("content/packs/srd51.core/monsters/goblin.json");
    REQUIRE_FALSE(old.add(g, "monster"));
    CHECK(old.find("srd51.monster.goblin")->base.leap.long_ft == 0);
    g["$schema"] = "monster@1";
    g["id"] = "test.monster.old";
    REQUIRE_FALSE(old.add(g, "monster"));
    CHECK(old.find("test.monster.old")->base.leap.high_ft == 0);

    Fight legacy("leg", 8, 30);               // Strength 8 standing would allow 5 ft. The label does not check.
    for (int x = 5; x <= 7; ++x) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = {x, 4};
        s.request.jump_ft = 5;
        REQUIRE(legacy.c->submit(s).ok);
        CHECK(legacy.c->log().back().step.request.jump_kind == 0);
    }
    CHECK(legacy.c->state().budget.jumped_ft == 15);
    for (const auto& e : legacy.c->events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::Moved && e.rules.actor == legacy.me)
            CHECK(e.rules.c == 0);
    legacy.replay();
}

TEST_CASE("phase 2 jump: invariants stay byte-identical") {
    CHECK(kSimEventSchemaVersion == 14);
    {
        std::ifstream g(kRoot + "/scenarios/wyrmling_breath/golden.txt");
        REQUIRE(g.good());
        std::string all((std::istreambuf_iterator<char>(g)), std::istreambuf_iterator<char>());
        CHECK(all.find("digest e3a911c69efcd4bc") != std::string::npos);
    }
    std::ifstream combat(kRoot + "/engine/core/sim/src/combat.cpp");
    std::string src((std::istreambuf_iterator<char>(combat)), std::istreambuf_iterator<char>());
    CHECK(src.find("byte(0xEC)") == std::string::npos);

    Json beast = load_json("content/packs/srd51.core/monsters/goblin.json");
    beast["$schema"] = "monster@7";
    beast["id"] = "test.legendary.beast";
    beast["type"] = "beast";
    beast["challenge"] = {{"rating", "0"}, {"xp", 10}};
    beast["name"] = "Legendary Beast";
    beast["hit_points"]["average"] = 80;
    beast["legendary_actions_per_round"] = 3;
    beast["legendary_actions"] = Json::array({
        {{"id", "bite"}, {"name", "Bite"}, {"description", "One bite."}, {"cost", 1},
         {"use", {{"attack", "scimitar"}}}},
        {{"id", "sniff"}, {"name", "Sniff"}, {"description", "A Perception check."},
         {"use", {{"check", "perception"}}}},
        {{"id", "stride"}, {"name", "Stride"}, {"description", "Move up to its speed."},
         {"use", {{"move", "speed"}}}},
        {{"id", "glide"}, {"name", "Glide"}, {"description", "Move without provoking."},
         {"use", {{"move", "half_speed"}, {"no_opportunity_attacks", true}}}},
    });
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(beast, "monster"));
    auto make = [](std::vector<std::pair<std::string, Vec2i>> spawns) {
        world::Chunk c{};
        c.coord = {5, 5, 0};
        c.origin = world::Chunk::Origin::Handcrafted;
        c.palette = {"", "floor"};
        for (auto& cell : c.layers[0]) cell.tile = 1;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
        c.content_hash = world::compute_content_hash(c);
        return c;
    };
    std::ifstream pin_file(kRoot + "/engine/core/sim/tests/legendary_actions_tests.cpp");
    REQUIRE(pin_file.good());
    const std::string pins((std::istreambuf_iterator<char>(pin_file)), std::istreambuf_iterator<char>());
    auto pinned = [&](uint64_t h) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%llx", static_cast<unsigned long long>(h));
        CHECK(pins.find(buf) != std::string::npos);
    };
    auto ch = make({{"srd51.character.fighter_1", {7, 4}}, {"test.legendary.beast", {8, 4}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, l, 11);
    REQUIRE(c);
    pinned(c->hash());
    const auto id = ch.spawns[1].stable_id;
    for (int i = 0; i < 8 && c->state().legendary_window.candidate != id && !c->state().ended; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    REQUIRE(c->state().legendary_window.candidate == id);
    auto stride = [&](Vec2i to, uint32_t option) {
        Command m;
        m.request = {id, ActionKind::LegendaryAction};
        m.request.feature_id = option;
        m.to = to;
        return m;
    };
    REQUIRE(c->submit(stride({8, 5}, 3)).ok);
    REQUIRE(c->submit(stride({9, 5}, 4)).ok);
    pinned(c->hash());
    pinned(c->log_hash());
    pinned(event_stream_hash(c->events()));

    ContentLibrary plain;
    REQUIRE(plain.load(sample_set()).empty());
    auto ch2 = make({{"srd51.character.fighter_1", {4, 4}}, {"srd51.monster.goblin", {8, 4}}});
    ecs::Registry reg2;
    auto plain_fight = Combat::create(reg2, ch2, plain, 4);
    REQUIRE(plain_fight);
    Command end;
    end.request = {rules5e::current_actor(plain_fight->state()), ActionKind::EndTurn};
    REQUIRE(plain_fight->submit(end).ok);
    pinned(plain_fight->hash());
}

// Recover take-off and landing the way R&P does: a run of jump Moved events, the tile before the
// first TileMoved of the run, and the last TileMoved. No new tag.
struct HopSpan { Vec2i takeoff{}; Vec2i landing{}; bool found = false; };
HopSpan recover_hop(const Combat& c, CombatantId id, Vec2i spawn) {
    HopSpan hop;
    Vec2i at = spawn;
    bool in = false;
    for (const auto& e : c.events()) {
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::Moved && e.rules.actor == id &&
            e.rules.reaction_depth == 0) {
            if ((e.rules.c & kMovedJump) != 0) {
                if (!in) { hop.takeoff = at; hop.found = true; in = true; }
            } else if (in) {
                break;
            }
        }
        if (e.kind == SimEvent::Kind::TileMoved && e.actor == id) {
            at = e.tile;
            if (in) hop.landing = e.tile;
        }
    }
    if (hop.found && hop.landing == Vec2i{}) hop.landing = hop.takeoff;   // high jump: no TileMoved
    return hop;
}

TEST_CASE("phase 2 jump: a flyer at altitude 0 over open air can end its turn") {
    Fight f("fly", 10, 30, {{{5, 4}, tf::kOpenAir, false}});
    f.body().fly_ft = 30;
    auto onto = f.step({5, 4});
    REQUIRE_MESSAGE(onto.ok, onto.error);
    CHECK(f.c->pos(f.me) == Vec2i{5, 4});
    CHECK(f.body().alt_ft == 0);
    CHECK(f.c->state().budget.jump_leg == 0);
    Command end;
    end.request = {f.me, ActionKind::EndTurn};
    auto done = f.c->submit(end);
    CHECK_MESSAGE(done.ok, done.error);
}

TEST_CASE("phase 2 jump: a checked long jump cannot cross a climbable wall") {
    Fight wall("wall", 16, 30, {{{5, 4}, tf::kClimbable, false}});
    CHECK(wall.jump({5, 4}).error == "tile not walkable");
    CHECK(wall.leap({5, 4}).error == "tile not walkable");
    auto legacy = wall.go({5, 4}, 0, 5);   // jump_kind 0 still uses enterable, which includes climbable
    CHECK(legacy.error != "tile not walkable");
    CHECK(legacy.ok);
}

TEST_CASE("phase 2 jump: Heal, AbilityCheck and turn-start answers keep the run-up") {
    auto still = [](Fight& f) {
        CHECK(f.runup() >= 10);
        REQUIRE(f.jump({5, 4}).ok);
        REQUIRE(f.jump({6, 4}).ok);   // Str 10 running is 10 ft; a broken run-up stops at 5
    };
    Fight heal("heal", 10, 30);
    REQUIRE(heal.step({5, 4}).ok);
    REQUIRE(heal.step({4, 4}).ok);
    Command h;
    h.request = {heal.me, ActionKind::Heal, heal.me};
    h.request.amount = 1;
    REQUIRE(heal.c->submit(h).ok);
    still(heal);

    Fight check("chk", 10, 30);
    REQUIRE(check.step({5, 4}).ok);
    REQUIRE(check.step({4, 4}).ok);
    Command ac;
    ac.request = {check.me, ActionKind::AbilityCheck};
    ac.request.skill = rules5e::Skill::Acrobatics;
    ac.request.dc = 10;
    REQUIRE(check.c->submit(ac).ok);
    still(check);

    Fight gaze("gaze", 10, 30);
    REQUIRE(gaze.step({5, 4}).ok);
    REQUIRE(gaze.step({4, 4}).ok);
    CombatTestAccess::state(*gaze.c).budget.gaze_pending = true;
    Command gz;
    gz.request = {gaze.me, ActionKind::GazeResponse};
    REQUIRE(gaze.c->submit(gz).ok);
    still(gaze);

    Fight look("look", 10, 30);
    REQUIRE(look.step({5, 4}).ok);
    REQUIRE(look.step({4, 4}).ok);
    CombatTestAccess::state(*look.c).budget.appearance_pending = true;
    Command ap;
    ap.request = {look.me, ActionKind::AppearanceResponse};
    REQUIRE(look.c->submit(ap).ok);
    still(look);
}

TEST_CASE("phase 2 jump: forced movement breaks the run-up") {
    bool broke = false;
    Json foe = jumper("shover", 18, 30);
    foe["$schema"] = "monster@5";   // on_hit riders load at monster@4 and later
    foe["actions"][0]["to_hit"] = 19;
    foe["actions"][0]["on_hit"] = Json::array({{{"kind", "forced_move"}, {"mode", "push"}, {"feet", 5}}});
    Json me = jumper("pushed", 10, 30);
    me["armor_class"]["value"] = 5;
    for (uint64_t seed = 1; seed < 30 && !broke; ++seed) {
        world::Chunk ch = arena("pushed", {}, false, std::nullopt);
        ch.spawns.push_back({"test.monster.shover", Vec2i{5, 4}, world::spawn_stable_id(ch.coord, 1), R"({"team":"b"})"});
        ch.content_hash = world::compute_content_hash(ch);
        ContentLibrary l;
        REQUIRE_FALSE(l.add(me, "monster"));
        REQUIRE_FALSE(l.add(foe, "monster"));
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, l, seed);
        REQUIRE(c);
        const CombatantId id = ch.spawns[0].stable_id;
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        Command w;
        w.kind = CommandKind::Step;
        w.to = {4, 5};   // still adjacent to (5,4)
        REQUIRE(c->submit(w).ok);
        w.to = {4, 6};   // leaves reach
        auto leave = c->submit(w);
        if (leave.status == StepStatus::NeedsDecision)
            leave = c->settle([](const Combat&, const NeedsDecision& nd) {
                return ReactionDecision{nd.window_seq, true, 0};
            });
        REQUIRE(leave.ok);
        bool pushed = false;
        for (const auto& e : c->events())
            pushed = pushed || (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::Moved &&
                                e.rules.actor == id && (e.rules.c & kMovedForced) != 0);
        if (!pushed) continue;
        const int runup_before = c->state().budget.runup_ft;
        const int leg_before = c->state().budget.jump_leg;
        const Vec2i at = c->pos(id);
        Command j;
        j.kind = CommandKind::Jump;
        j.to = {at.x + 2, at.y};   // 10 ft, past the standing limit
        j.request.jump_kind = 1;
        auto hop = c->submit(j);
        if (hop.status == StepStatus::NeedsDecision) hop = c->settle(nullptr);   // decline the attack; the limit is the question
        CHECK(runup_before < 10);
        CHECK(leg_before == 0);
        CHECK(hop.error == "jump exceeds long jump distance");
        broke = true;
    }
    REQUIRE(broke);
}

TEST_CASE("phase 2 jump: a drag of the turn body breaks the run-up") {
    Json me = jumper("dragged", 10, 30);
    Json beast = jumper("dragger", 16, 30);
    beast["$schema"] = "monster@7";
    beast["legendary_actions_per_round"] = 3;   // one stride must not close the window and advance the turn
    beast["legendary_actions"] = Json::array({
        {{"id", "stride"}, {"name", "Stride"}, {"description", "Move."}, {"cost", 1},
         {"use", {{"move", "speed"}}}},
    });
    world::Chunk ch = arena("dragged", {}, false, std::nullopt);
    ch.spawns.push_back({"test.monster.dragger", Vec2i{12, 12}, world::spawn_stable_id(ch.coord, 1), R"({"team":"b"})"});
    ch.content_hash = world::compute_content_hash(ch);
    ContentLibrary l;
    REQUIRE_FALSE(l.add(me, "monster"));
    REQUIRE_FALSE(l.add(beast, "monster"));
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, l, 1);
    REQUIRE(c);
    const CombatantId id = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    Command w;
    w.kind = CommandKind::Step;
    w.to = {5, 4};
    auto first = c->submit(w);
    REQUIRE_MESSAGE(first.ok, first.error);
    w.to = {4, 4};
    auto back = c->submit(w);
    REQUIRE_MESSAGE(back.ok, back.error);
    CHECK(c->state().budget.runup_ft == 10);
    std::vector<rules5e::Event> gev;
    REQUIRE(rules5e::apply_sourced_condition(CombatTestAccess::state(*c), foe, id, rules5e::Condition::Grappled, 10, gev));
    Command end;
    end.request = {id, ActionKind::EndTurn};
    auto closed = c->submit(end);
    REQUIRE_MESSAGE(closed.ok, closed.error);
    REQUIRE(c->state().legendary_window.candidate == foe);
    CHECK(c->state().budget.runup_ft == 10);   // the window has not replaced the budget yet
    Command stride;
    stride.request = {foe, ActionKind::LegendaryAction};
    stride.request.feature_id = 1;
    stride.to = {12, 13};
    auto moved = c->submit(stride);
    REQUIRE_MESSAGE(moved.ok, moved.error);
    bool dragged = false;
    for (const auto& e : c->events())
        dragged = dragged || (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::Moved &&
                              e.rules.actor == id && (e.rules.c & kMovedDrag) != 0);
    CHECK(dragged);
    CHECK(rules5e::current_actor(c->state()) == id);   // the window is still this turn
    CHECK(c->state().budget.runup_ft == 0);
    CHECK(c->state().runup_broken);
}

TEST_CASE("phase 2 jump: a chunk@3 chasm lower than the edge is crossed without falling") {
    std::vector<Cell> gap = {
        {{4, 4}, 0, true, 4}, {{4, 5}, 0, true, 4},
        {{5, 4}, tf::kOpenAir, false, 0}, {{6, 4}, tf::kOpenAir, false, 0},
        {{7, 4}, 0, true, 4},
    };
    Fight f("chasm", 16, 40, gap, 1, true);
    REQUIRE(f.step({4, 5}).ok);
    REQUIRE(f.step({4, 4}).ok);   // 10 ft along the ledge, back on the take-off
    CHECK(f.runup() == 10);
    const std::size_t n = f.c->events().size();
    auto hop = f.leap({7, 4});
    REQUIRE_MESSAGE(hop.ok, hop.error);
    CHECK(f.c->pos(f.me) == Vec2i{7, 4});
    CHECK_FALSE(f.body().has(rules5e::Condition::Prone));
    for (std::size_t i = n; i < f.c->events().size(); ++i) {
        const auto& e = f.c->events()[i];
        const bool fell = e.kind == SimEvent::Kind::AltitudeChanged && e.rules.b == kAltFall;
        CHECK_FALSE(fell);
    }
    auto span = recover_hop(*f.c, f.me, {4, 4});
    CHECK(span.found);
    CHECK(span.takeoff == Vec2i{4, 4});
    CHECK(span.landing == Vec2i{7, 4});
    f.replay();
}

TEST_CASE("phase 2 jump: the landing check rolls only on the landing tile") {
    std::vector<Cell> ground = {
        {{5, 4}, tf::kDifficult, true}, {{6, 4}, tf::kDifficult, true}, {{7, 4}, 0, true},
    };
    Fight clear("mid", 16, 40, ground);
    REQUIRE(clear.step({4, 5}).ok);
    REQUIRE(clear.step({4, 4}).ok);
    auto hop = clear.leap({7, 4});
    REQUIRE_MESSAGE(hop.ok, hop.error);
    CHECK(clear.c->pos(clear.me) == Vec2i{7, 4});
    CHECK(last_check(*clear.c) == nullptr);   // difficult middles, normal landing: no roll

    std::vector<Cell> land = {
        {{5, 4}, 0, true}, {{6, 4}, 0, true}, {{7, 4}, tf::kDifficult, true},
    };
    int rolls = 0;
    Fight hard("land", 16, 40, land, 1, false, 10);
    REQUIRE(hard.step({4, 5}).ok);
    REQUIRE(hard.step({4, 4}).ok);
    auto landed = hard.leap({7, 4});
    REQUIRE_MESSAGE(landed.ok, landed.error);
    for (const auto& e : hard.c->events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::CheckRolled) ++rolls;
    CHECK(rolls == 1);
    hard.replay();
}

TEST_CASE("phase 2 jump: an opportunity attack that downs the jumper over a lower chasm falls, and the turn can end") {
    std::vector<Cell> gap = {
        {{4, 4}, 0, true, 4}, {{4, 3}, 0, true, 4},
        {{5, 4}, tf::kOpenAir, false, 0}, {{6, 4}, tf::kOpenAir, false, 0},
        {{7, 4}, 0, true, 4},
        {{6, 5}, 0, true, 0},
    };
    bool fell = false;
    Json who = jumper("down", 16, 40);
    Json opp = jumper("foe", 10, 30);
    for (uint64_t seed = 1; seed < 40 && !fell; ++seed) {
        // A second ally keeps the encounter open after the jumper is dropped, so EndTurn is still a request.
        world::Chunk ch = arena("down", gap, true, Vec2i{6, 5});
        ch.spawns.push_back({"test.monster.down", Vec2i{20, 20}, world::spawn_stable_id(ch.coord, 2), R"({"team":"a"})"});
        ch.content_hash = world::compute_content_hash(ch);
        ContentLibrary l;
        REQUIRE_FALSE(l.add(who, "monster"));
        REQUIRE_FALSE(l.add(opp, "monster"));
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, l, seed);
        REQUIRE(c);
        const CombatantId id = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        for (auto& k : CombatTestAccess::state(*c).combatants) {
            if (k.id == id) { k.hp = 1; k.ac = 5; }
            if (k.id == foe && !k.attacks.empty()) k.attacks[0].to_hit = 19;
        }
        Command w;
        w.kind = CommandKind::Step;
        w.to = {4, 3};
        REQUIRE(c->submit(w).ok);
        w.to = {4, 4};
        REQUIRE(c->submit(w).ok);
        Command hop;
        hop.kind = CommandKind::Jump;
        hop.to = {7, 4};
        hop.request.jump_kind = 1;
        auto res = c->submit(hop);
        if (res.status == StepStatus::NeedsDecision)
            res = c->settle([](const Combat&, const NeedsDecision& nd) {
                return ReactionDecision{nd.window_seq, true, 0};
            });
        if (!res.ok) continue;
        const auto* body = rules5e::find(c->state(), id);
        if (!body || body->hp > 0) continue;
        bool drop = false;
        for (const auto& e : c->events())
            drop = drop || (e.kind == SimEvent::Kind::AltitudeChanged && e.actor == id && e.rules.b == kAltFall);
        if (!drop) continue;
        CHECK(c->state().budget.jump_leg == 0);
        Command end;
        end.request = {id, ActionKind::EndTurn};
        auto done = c->submit(end);
        CHECK_MESSAGE(done.ok, done.error);
        fell = true;
    }
    REQUIRE(fell);
}

TEST_CASE("phase 2 jump: a checked jump passes a hostile only when two sizes apart") {
    Fight blocked("blk", 16, 40, {}, 1, false, 10, Vec2i{5, 4});
    REQUIRE(blocked.step({4, 5}).ok);
    REQUIRE(blocked.step({4, 4}).ok);
    auto no = blocked.leap({7, 4});
    CHECK(no.error == "tile occupied");
    CHECK(blocked.c->pos(blocked.me) == Vec2i{4, 4});

    Fight through("thru", 16, 40, {}, 1, false, 10, Vec2i{6, 4});
    for (auto& k : CombatTestAccess::state(*through.c).combatants)
        if (k.id == through.foe) k.size = rules5e::Size::Huge;   // Medium vs Huge is two sizes
    REQUIRE(through.step({4, 5}).ok);
    REQUIRE(through.step({4, 4}).ok);
    auto yes = through.leap({7, 4});
    REQUIRE_MESSAGE(yes.ok, yes.error);
    CHECK(through.c->pos(through.me) == Vec2i{7, 4});
}

TEST_CASE("phase 2 jump: the jumper cannot act while a jump is open over open air") {
    Fight f("open", 16, 40, {{{5, 4}, tf::kOpenAir, false}, {{6, 4}, 0, true}});
    REQUIRE(f.step({4, 5}).ok);
    REQUIRE(f.step({4, 4}).ok);
    REQUIRE(f.jump({5, 4}).ok);   // onto the hole, with another tile of jump left
    CHECK(f.c->pos(f.me) == Vec2i{5, 4});
    CHECK(f.c->state().budget.jump_leg == 1);
    Command atk;
    atk.request = {f.me, ActionKind::Attack, f.foe};
    auto refused = f.c->submit(atk);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error == "cannot act while jumping over open air");
    Command end;
    end.request = {f.me, ActionKind::EndTurn};
    CHECK(f.c->submit(end).error == "landing tile is not standable");
    auto out = f.jump({6, 4});
    REQUIRE_MESSAGE(out.ok, out.error);
    CHECK(f.c->pos(f.me) == Vec2i{6, 4});
}

TEST_CASE("phase 2 jump: a high jump counts toward Deadly Leap for the height cleared") {
    Json m = jumper("leaper", 10, 40);
    m["traits"] = Json::array({{{"id", "leap"}, {"name", "Standing Leap"}, {"description", "15 ft."},
                                {"leap", {{"long_ft", 30}, {"high_ft", 15}, {"needs_run", false}}}}});
    m["actions"].push_back({{"id", "deadly_leap"}, {"name", "Deadly Leap"}, {"kind", "deadly_leap"}, {"jump_ft", 15},
                            {"save", {{"ability", "str"}, {"dc", 10}}}, {"save_alt", "dex"}, {"push_ft", 5},
                            {"damage", Json::array({{{"dice", "1d4"}, {"type", "bludgeoning"}}})}});
    world::Chunk ch = arena("leaper", {}, false, Vec2i{5, 4});
    ContentLibrary l;
    REQUIRE_FALSE(l.add(m, "monster"));
    REQUIRE_FALSE(l.add(jumper("foe", 10, 30), "monster"));
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, l, 1);
    REQUIRE(c);
    const CombatantId id = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    Command hi;
    hi.kind = CommandKind::Jump;
    hi.to = c->pos(id);
    hi.request.jump_kind = 2;
    hi.request.jump_ft = 10;   // under the 15 ft trait, so only 10 counts
    REQUIRE(c->submit(hi).ok);
    CHECK(c->state().budget.jumped_ft == 10);
    Command over = hi;
    over.request.jump_ft = 20;
    auto too = c->submit(over);
    CHECK(too.error == "jump exceeds high jump distance");
    CHECK(c->state().budget.jumped_ft == 10);
    Command rest = hi;
    rest.request.jump_ft = 5;   // 10 + 5 = 15, the gate
    auto more = c->submit(rest);
    REQUIRE_MESSAGE(more.ok, more.error);
    CHECK(c->state().budget.jumped_ft == 15);
    Command cast;
    cast.request = {id, ActionKind::CastSpell, foe};
    cast.request.spell_id = rules5e::spell_id_of("test.monster.leaper#deadly_leap");
    cast.request.targets = {foe};
    auto leap = c->submit(cast);
    if (!leap.ok) CHECK(leap.error != "has not jumped far enough");
    else c->settle(nullptr);
}

TEST_CASE("phase 2 jump: Step still refuses a non-adjacent destination") {
    Fight f("adj", 20, 30);   // standing long jump is 10 ft, two tiles
    auto far = f.leap({6, 4});
    REQUIRE_MESSAGE(far.ok, far.error);          // the jump command may name it
    Fight step("stp", 16, 30);
    CHECK(step.go({6, 4}, 1, 10).error == "step must be to an adjacent tile");
}
