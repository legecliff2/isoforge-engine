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

Json jumper(const std::string& id, int str, int speed, int dex = 10, int fly = 0) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["id"] = "test.monster." + id;
    m["abilities"]["str"] = str;
    m["abilities"]["dex"] = dex;
    m["speed"] = {{"walk", speed}};
    if (fly > 0) m["speed"]["fly"] = fly;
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
          bool ground = false, int dex = 10, std::optional<Vec2i> foe_at = Vec2i{28, 28}, int fly = 0)
        : chunk(arena(who, cells, ground, foe_at)) {
        REQUIRE_FALSE(l.add(jumper(who, str, speed, dex, fly), "monster"));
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
    auto over = stand.leap({6, 4});
    CHECK(over.error == "jump exceeds long jump distance");
    CHECK(stand.c->pos(stand.me) == Vec2i{4, 4});
    REQUIRE(stand.jump({5, 4}).ok);
    CHECK(stand.left() == 25);                 // cost is 5, not terrain
    Fight run("r", 10, 30);     // running 10, standing 5
    REQUIRE(run.step({5, 4}).ok);
    REQUIRE(run.step({6, 4}).ok);              // 10 ft on foot
    CHECK(run.runup() == 10);
    CHECK(run.leap({9, 4}).error == "jump exceeds long jump distance");   // 15 ft, refused before any tile
    CHECK(run.c->pos(run.me) == Vec2i{6, 4});
    REQUIRE(run.leap({8, 4}).ok);              // 10 ft, one jump
    CHECK(run.leap({9, 4}).error == "land first");
    Fight poor("p", 10, 30);
    for (int x = 5; x <= 9; ++x) REQUIRE(poor.step({x, 4}).ok);   // 25 ft, 5 left
    CHECK(poor.leap({11, 4}).error == "not enough movement");     // 10 ft, 5 left, nobody moves
    REQUIRE(poor.jump({10, 4}).ok);            // spends the last 5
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
    // The run-up was spent, so this second hop is standing (half of 6 is 3, usable 0).
    // Five feet is over that hop's own limit. It does not spend the movement left.
    CHECK(hi.high(5).error == "jump exceeds high jump distance");
    CHECK(hi.left() == 15);
}

TEST_CASE("phase 2 jump: each high jump is its own hop") {
    // Bulette Standing Leap: 15 ft high, with or without a running start. Walk 40.
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/bulette.json"), "monster"));
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    world::Chunk ch{};
    ch.coord = {4, 4, 0};
    ch.origin = world::Chunk::Origin::Handcrafted;
    ch.palette = {"", "floor"};
    for (auto& cell : ch.layers[0]) cell.tile = 1;
    ch.spawns.push_back({"srd51.monster.bulette", Vec2i{4, 4}, world::spawn_stable_id(ch.coord, 0), R"({"team":"a"})"});
    ch.spawns.push_back({"srd51.monster.goblin", Vec2i{28, 28}, world::spawn_stable_id(ch.coord, 1), R"({"team":"b"})"});
    ch.content_hash = world::compute_content_hash(ch);
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 1);
    REQUIRE(c);
    const CombatantId me = ch.spawns[0].stable_id;
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    const Vec2i at = c->pos(me);
    CHECK(c->state().budget.movement_ft == 40);
    auto hop = [&](uint16_t feet, CommandKind kind) {
        Command s;
        s.kind = kind;
        s.to = at;
        s.request.jump_kind = 2;
        s.request.jump_ft = feet;
        return c->submit(s);
    };
    auto over = hop(20, CommandKind::Jump);
    CHECK(over.error == "jump exceeds high jump distance");
    CHECK(c->state().budget.movement_ft == 40);
    auto first = hop(15, CommandKind::Jump);
    REQUIRE_MESSAGE(first.ok, first.error);
    CHECK(c->pos(me) == at);
    CHECK(rules5e::find(c->state(), me)->alt_ft == 0);
    CHECK(c->state().budget.movement_ft == 25);
    CHECK(c->state().budget.jumped_ft == 15);
    // 20 ft is over this hop's own 15 ft limit, and 25 ft of movement is still left.
    auto too = hop(20, CommandKind::Jump);
    CHECK(too.error == "jump exceeds high jump distance");
    CHECK(c->state().budget.movement_ft == 25);
    auto second = hop(15, CommandKind::Step);
    REQUIRE_MESSAGE(second.ok, second.error);
    CHECK(c->pos(me) == at);
    CHECK(c->state().budget.movement_ft == 10);
    CHECK(c->state().budget.jumped_ft == 30);
    ecs::Registry r2;
    std::string err;
    auto again = eng::sim::replay(r2, ch, lib, c->seed(), c->log(), &err);
    REQUIRE_MESSAGE(again, err);
    CHECK(again->hash() == c->hash());
    CHECK(again->log_hash() == c->log_hash());
    CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
}

TEST_CASE("phase 2 jump: prone, and each run-up breaker") {
    Fight prone("p", 16, 30);
    rules5e::add_condition(prone.body(), rules5e::Condition::Prone);
    CHECK(prone.jump({5, 4}).error == "cannot jump while prone");

    auto two_fails = [](Fight& f) {
        // Standing limit is 5 ft. A 10 ft jump is refused whole: nobody moves.
        const Vec2i at = f.c->pos(f.me);
        auto far = f.leap({at.x + 2, at.y});
        CHECK(far.error == "jump exceeds long jump distance");
        CHECK(f.c->pos(f.me) == at);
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
        a.kind = CommandKind::Jump;
        a.to = {c->pos(me).x + 2, c->pos(me).y};
        a.request.jump_kind = 1;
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
    REQUIRE(f.leap({8, 4}).ok);                // running 10, one jump; standing would stop at 5
}

TEST_CASE("phase 2 jump: chasm, step-up, drop, and a difficult landing") {
    std::vector<Cell> chasm = {{{7, 4}, tf::kOpenAir, false}, {{8, 4}, tf::kOpenAir, false}};
    Fight gap("g", 16, 40, chasm);             // running 15 ft clears the two-tile chasm
    REQUIRE(gap.step({5, 4}).ok);
    REQUIRE(gap.step({6, 4}).ok);
    CHECK(gap.leap({10, 4}).error == "jump exceeds long jump distance");   // 20 ft, refused whole
    CHECK(gap.c->pos(gap.me) == Vec2i{6, 4});
    REQUIRE(gap.leap({9, 4}).ok);              // 15 ft, open air in the middle, standable landing
    CHECK(gap.c->pos(gap.me) == Vec2i{9, 4});

    Fight hole("h", 10, 30, {{{5, 4}, tf::kOpenAir, false}});
    CHECK(hole.jump({5, 4}).error == "landing tile is not standable");   // standing 5 ft cannot clear past the hole
    CHECK(hole.step({5, 4}).error == "tile not walkable");                // a walk still cannot enter it

    Fight stepup("su", 20, 30, {{{6, 4}, 0, true, 1}}, 1, true);   // standing 10 ft, two tiles
    auto rose = stepup.leap({6, 4});
    REQUIRE_MESSAGE(rose.ok, rose.error);     // a 5 ft rise on the landing is the walk step-up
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
        Command too_far;
        too_far.kind = CommandKind::Jump;
        too_far.to = {2 + tiles_without_run + 1, 8};
        too_far.request.jump_kind = 1;
        auto refused = c->submit(too_far);
        CHECK(refused.error == std::string(expect));   // refused whole: the longer jump moves nobody
        CHECK(c->pos(me) == Vec2i{2, 8});
        Command s;
        s.kind = CommandKind::Jump;
        s.to = {2 + tiles_without_run, 8};
        s.request.jump_kind = 1;
        auto r = c->submit(s);
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK(c->pos(me) == Vec2i{2 + tiles_without_run, 8});
    };
    leap_of("srd51.monster.bulette", 6, "jump exceeds long jump distance");   // 30 ft, no run-up; Str 19 standing is one tile
    leap_of("srd51.monster.giant_toad", 4, "jump exceeds long jump distance");   // 25 ft is over the 20 ft trait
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
    one.kind = CommandKind::Jump;
    one.to = {4, 10};   // 10 ft; standing Strength 17 clears 5
    one.request.jump_kind = 1;
    CHECK(c->submit(one).error == "jump exceeds long jump distance");
    CHECK(c->pos(me) == Vec2i{2, 10});
    one.to = {3, 10};
    REQUIRE(c->submit(one).ok);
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
    Command too_long;
    too_long.kind = CommandKind::Jump;
    too_long.to = {start.x + 8, start.y};   // 30 ft; Running Leap is 25, and a refusal moves nobody
    too_long.request.jump_kind = 1;
    CHECK(c->submit(too_long).error == "jump exceeds long jump distance");
    CHECK(c->pos(me) == Vec2i{start.x + 2, start.y});
    Command leap25;
    leap25.kind = CommandKind::Jump;
    leap25.to = {start.x + 7, start.y};
    leap25.request.jump_kind = 1;
    auto ran = c->submit(leap25);
    REQUIRE_MESSAGE(ran.ok, ran.error);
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
        if (moved) {
            Command j;
            j.kind = CommandKind::Jump;
            j.to = {s0.x + 7, s0.y};
            j.request.jump_kind = 1;
            auto hopped = c2->submit(j);
            if (hopped.status == StepStatus::NeedsDecision)
                hopped = c2->settle([](const Combat&, const NeedsDecision&) { return ReactionDecision{}; });
            moved = hopped.ok && c2->pos(me) == Vec2i{s0.x + 7, s0.y};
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
    REQUIRE(f.leap({9, 4}).ok);   // crosses the open-air tile and lands beyond it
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
    CHECK(src.find("byte(0xEC)") != std::string::npos);          // creature lights claim 0xEC
    CHECK(src.find("0xEC (creature lights") != std::string::npos);   // the fold is the ablaze bit
    CHECK(src.find("ablaze") != std::string::npos);
    CHECK(src.find("byte(0xED)") != std::string::npos);   // §86 bonus Dash grant, folded only while held
    CHECK(src.find("byte(0xEE)") != std::string::npos);   // §87 blast direction, folded only while set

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
        const Vec2i at = f.c->pos(f.me);
        REQUIRE(f.leap({at.x + 2, at.y}).ok);   // Str 10 running is 10 ft; a broken run-up stops at 5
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
    who["hit_points"]["average"] = 1;
    who["armor_class"]["value"] = 5;
    Json opp = jumper("foe", 10, 30);
    opp["actions"][0]["to_hit"] = 19;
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
        const CombatantId id = ch.spawns[0].stable_id;
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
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
        ecs::Registry r2;
        std::string err;
        auto again = eng::sim::replay(r2, ch, l, seed, c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
        CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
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

    // The jumper is Small (goblin). Large is two sizes up. Anchor (5,4) covers (5,4)-(6,5), not the landing (7,4).
    Fight through("thru", 16, 40, {}, 1, false, 10, Vec2i{5, 4});
    for (auto& k : CombatTestAccess::state(*through.c).combatants)
        if (k.id == through.foe) k.size = rules5e::Size::Large;
    REQUIRE(through.step({4, 5}).ok);
    REQUIRE(through.step({4, 4}).ok);
    auto yes = through.leap({7, 4});
    REQUIRE_MESSAGE(yes.ok, yes.error);
    CHECK(through.c->pos(through.me) == Vec2i{7, 4});
}

TEST_CASE("phase 2 jump: a one-tile step cannot land on open air") {
    Fight f("open", 16, 40, {{{5, 4}, tf::kOpenAir, false}, {{6, 4}, 0, true}});
    REQUIRE(f.step({4, 5}).ok);
    REQUIRE(f.step({4, 4}).ok);
    auto onto = f.jump({5, 4});   // a Step is one complete jump; the hole is not a landing
    CHECK(onto.error == "landing tile is not standable");
    CHECK(f.c->pos(f.me) == Vec2i{4, 4});
    CHECK(f.c->state().budget.movement_ft == 30);
    Command end;
    end.request = {f.me, ActionKind::EndTurn};
    CHECK(f.c->submit(end).ok);
    Fight across("across", 16, 40, {{{5, 4}, tf::kOpenAir, false}, {{6, 4}, 0, true}});
    REQUIRE(across.step({4, 5}).ok);
    REQUIRE(across.step({4, 4}).ok);
    auto hop = across.leap({6, 4});
    REQUIRE_MESSAGE(hop.ok, hop.error);
    CHECK(across.c->pos(across.me) == Vec2i{6, 4});
    across.replay();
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

TEST_CASE("phase 2 jump: land first, and a refused jump commits nothing") {
    // PA: a second jump after a difficult landing is refused. Replay rolls only the one landing.
    Fight pa("pa", 20, 40, {{{5, 4}, tf::kDifficult}});
    REQUIRE(pa.step({4, 5}).ok);
    REQUIRE(pa.step({4, 4}).ok);
    auto first = pa.jump({5, 4});
    REQUIRE_MESSAGE(first.ok, first.error);
    auto second = pa.leap({6, 4});
    CHECK(second.error == "land first");
    CHECK(pa.c->pos(pa.me) == Vec2i{5, 4});
    pa.replay();

    // PB: a wall on the named landing refuses the whole line. The difficult middle is never entered.
    Fight pb("pb", 16, 40, {{{5, 4}, tf::kDifficult}, {{6, 4}, tf::kClimbable, false}});
    REQUIRE(pb.step({4, 5}).ok);
    REQUIRE(pb.step({4, 4}).ok);
    const int left = pb.left();
    auto wall = pb.leap({6, 4});
    CHECK(wall.error == "tile not walkable");
    CHECK(pb.c->pos(pb.me) == Vec2i{4, 4});
    CHECK(pb.left() == left);
    CHECK(last_check(*pb.c) == nullptr);
    pb.replay();

    // PB2: open air then a wall. The jumper is not left over the hole, and the turn can end.
    Fight pb2("pb2", 16, 40, {{{5, 4}, tf::kOpenAir, false}, {{6, 4}, tf::kClimbable, false}});
    REQUIRE(pb2.step({4, 5}).ok);
    REQUIRE(pb2.step({4, 4}).ok);
    auto hole = pb2.leap({6, 4});
    CHECK(hole.error == "tile not walkable");
    CHECK(pb2.c->pos(pb2.me) == Vec2i{4, 4});
    Command end;
    end.request = {pb2.me, ActionKind::EndTurn};
    CHECK(pb2.c->submit(end).ok);
    pb2.replay();

    // PD: two lone Steps. The second is land first, so the difficult tile is a landing in live play and in replay.
    Fight pd("pd", 16, 40, {{{5, 4}, tf::kDifficult}});
    REQUIRE(pd.step({4, 5}).ok);
    REQUIRE(pd.step({4, 4}).ok);
    REQUIRE(pd.jump({5, 4}).ok);
    CHECK(pd.jump({6, 4}).error == "land first");
    CHECK(last_check(*pd.c) != nullptr);
    pd.replay();
}

TEST_CASE("phase 2 jump: a one-tile step onto a lower chasm does not wedge the turn") {
    std::vector<Cell> gap = {
        {{4, 4}, 0, true, 4}, {{4, 5}, 0, true, 4},
        {{5, 4}, tf::kOpenAir, false, 0}, {{6, 4}, tf::kOpenAir, false, 0},
        {{7, 4}, 0, true, 4},
    };
    Fight f("pc", 16, 40, gap, 1, true);
    REQUIRE(f.step({4, 5}).ok);
    REQUIRE(f.step({4, 4}).ok);
    const int left = f.left();
    auto onto = f.jump({5, 4});
    CHECK(onto.error == "landing tile is not standable");
    CHECK(f.c->pos(f.me) == Vec2i{4, 4});
    CHECK(f.left() == left);
    CHECK_FALSE(f.body().has(rules5e::Condition::Prone));
    Command end;
    end.request = {f.me, ActionKind::EndTurn};
    CHECK(f.c->submit(end).ok);
    f.replay();
}

TEST_CASE("phase 2 jump: after landing, a flyer at altitude 0 over open air can end the turn") {
    Fight f("n1", 16, 40, {{{6, 4}, tf::kOpenAir, false}}, 1, false, 10, Vec2i{28, 28}, 30);
    REQUIRE(f.step({4, 5}).ok);
    REQUIRE(f.step({4, 4}).ok);
    REQUIRE(f.leap({5, 4}).ok);                 // landed; the leg is still the last request
    auto fly = f.step({6, 4});
    REQUIRE_MESSAGE(fly.ok, fly.error);
    CHECK(f.c->pos(f.me) == Vec2i{6, 4});
    CHECK(f.body().alt_ft == 0);
    CHECK(f.c->state().budget.jump_leg == 0);   // the fly is not a jump, so the landed leg does not trap the turn
    Command end;
    end.request = {f.me, ActionKind::EndTurn};
    auto done = f.c->submit(end);
    CHECK_MESSAGE(done.ok, done.error);
    f.replay();
}

TEST_CASE("phase 2 jump: land first stays shut across a logged non-action") {
    // A multi-tile jump is still one leg. The second and third tiles are not a new jump.
    Fight span("span", 20, 40);
    REQUIRE(span.step({5, 4}).ok);
    REQUIRE(span.step({6, 4}).ok);
    REQUIRE(span.leap({9, 4}).ok);             // 15 ft, three tiles, one command
    CHECK(span.c->pos(span.me) == Vec2i{9, 4});
    CHECK(span.c->state().budget.jump_leg == 1);
    CHECK(span.leap({10, 4}).error == "land first");
    span.replay();

    auto logged = [](Fight& f, const Command& quiet) {
        const Vec2i at = f.c->pos(f.me);
        const int left = f.left();
        REQUIRE(f.c->submit(quiet).ok);
        CHECK(f.c->state().budget.jump_leg == 1);   // the logged request left the leg open
        auto again = f.leap({at.x + 3, at.y});      // 15 ft, no new run-up
        CHECK(again.error == "land first");
        CHECK(f.c->pos(f.me) == at);
        CHECK(f.left() == left);
        REQUIRE(f.step({at.x + 1, at.y}).ok);       // a walk closes the leg
        CHECK(f.c->state().budget.jump_leg == 0);
        CHECK(f.leap({at.x + 4, at.y}).error == "jump exceeds long jump distance");   // standing 10, not the running 20
        REQUIRE(f.leap({at.x + 3, at.y}).ok);       // standing 10 is the limit
        f.replay();
    };
    Fight check("chk2", 20, 40);
    REQUIRE(check.step({5, 4}).ok);
    REQUIRE(check.step({6, 4}).ok);                // 10 ft on foot
    REQUIRE(check.jump({7, 4}).ok);                // running 5 ft
    Command ac;
    ac.request = {check.me, ActionKind::AbilityCheck};
    ac.request.skill = rules5e::Skill::Acrobatics;
    ac.request.dc = 10;
    logged(check, ac);

    Fight heal("heal2", 20, 40);
    REQUIRE(heal.step({5, 4}).ok);
    REQUIRE(heal.step({6, 4}).ok);
    REQUIRE(heal.jump({7, 4}).ok);
    Command h;
    h.request = {heal.me, ActionKind::Heal, heal.me};
    h.request.amount = 1;
    logged(heal, h);

    // Standing 10, then AbilityCheck, then a walk, then another standing 10.
    Fight stand("st2", 20, 40);
    REQUIRE(stand.leap({6, 4}).ok);
    Command ac2;
    ac2.request = {stand.me, ActionKind::AbilityCheck};
    ac2.request.skill = rules5e::Skill::Acrobatics;
    ac2.request.dc = 10;
    REQUIRE(stand.c->submit(ac2).ok);
    const int stood = stand.left();
    CHECK(stand.leap({8, 4}).error == "land first");
    CHECK(stand.c->pos(stand.me) == Vec2i{6, 4});
    CHECK(stand.left() == stood);
    REQUIRE(stand.step({7, 4}).ok);
    REQUIRE(stand.leap({9, 4}).ok);
    stand.replay();

    // EndConcentration is logged and is not an action, so it does not close the leg either.
    Json strike = load_json("tests/validate/fixtures/v4/extra/true_strike.json");
    strike["id"] = "test.spell.jump_true_strike";
    Json me = jumper("conc", 20, 40);
    me["spellcasting"] = {{"ability", "int"}, {"caster_level", 1}, {"dc", 10},
                          {"spells", Json::array({"test.spell.jump_true_strike"})}};
    world::Chunk ch = arena("conc", {});
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add_spell(strike));
    REQUIRE_FALSE(lib.add(me, "monster"));
    REQUIRE_FALSE(lib.add(jumper("foe", 10, 30), "monster"));
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 1);
    REQUIRE(c);
    const CombatantId id = ch.spawns[0].stable_id;
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    Command cast;
    cast.request = {id, ActionKind::CastSpell, id};
    cast.request.spell_id = rules5e::spell_id_of("test.spell.jump_true_strike");
    cast.request.spell_level = 0;
    cast.request.targets = {id};
    auto placed = c->submit(cast);
    REQUIRE_MESSAGE(placed.ok, placed.error);
    Command w;
    w.kind = CommandKind::Step;
    w.to = {5, 4};
    REQUIRE(c->submit(w).ok);
    w.to = {6, 4};
    REQUIRE(c->submit(w).ok);
    Command hop;
    hop.kind = CommandKind::Jump;
    hop.to = {7, 4};
    hop.request.jump_kind = 1;
    REQUIRE(c->submit(hop).ok);
    Command drop;
    drop.request = {id, ActionKind::EndConcentration};
    REQUIRE(c->submit(drop).ok);
    CHECK(c->state().budget.jump_leg == 1);
    const int left = c->state().budget.movement_ft;
    hop.to = {10, 4};
    auto refused = c->submit(hop);
    CHECK(refused.error == "land first");
    CHECK(c->pos(id) == Vec2i{7, 4});
    CHECK(c->state().budget.movement_ft == left);
    ecs::Registry r2;
    std::string err;
    auto again = eng::sim::replay(r2, ch, lib, c->seed(), c->log(), &err);
    REQUIRE_MESSAGE(again, err);
    CHECK(again->hash() == c->hash());
    CHECK(again->log_hash() == c->log_hash());
    CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
}

TEST_CASE("phase 2 jump: a jump that stops on a reached tile replays as that landing") {
    Json spike = load_json("tests/validate/fixtures/zones/spells/spike_growth.json");
    spike["id"] = "test.spell.jump_spike";
    spike["components"] = {{"v", true}, {"s", true}};
    spike["effects"][0]["zone"]["size_ft"] = 5;
    Json me = jumper("zoned", 20, 40);
    me["hit_points"]["average"] = 1;
    me["spellcasting"] = {{"ability", "int"}, {"caster_level", 3}, {"dc", 10}, {"slots", {{"2", 1}}},
                          {"spells", Json::array({"test.spell.jump_spike"})}};
    world::Chunk ch = arena("zoned", {}, false, Vec2i{28, 28});
    ch.spawns.push_back({"test.monster.zoned", Vec2i{20, 20}, world::spawn_stable_id(ch.coord, 2), R"({"team":"a"})"});
    ch.content_hash = world::compute_content_hash(ch);
    ContentLibrary l;
    REQUIRE_FALSE(l.add_spell(spike));
    REQUIRE_FALSE(l.add(me, "monster"));
    REQUIRE_FALSE(l.add(jumper("foe", 10, 30), "monster"));
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, l, 1);
    REQUIRE(c);
    const CombatantId id = ch.spawns[0].stable_id;
    for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
    }
    Command cast;
    cast.request = {id, ActionKind::CastSpell, id};
    cast.request.spell_id = rules5e::spell_id_of("test.spell.jump_spike");
    cast.request.spell_level = 2;
    cast.request.targets = {id};
    cast.request.has_zone_dest = true;
    cast.request.zone_x = 5;
    cast.request.zone_y = 4;
    auto placed = c->submit(cast);
    REQUIRE_MESSAGE(placed.ok, placed.error);
    Command hop;
    hop.kind = CommandKind::Jump;
    hop.to = {6, 4};
    hop.request.jump_kind = 1;
    auto jumped = c->submit(hop);
    if (jumped.status == StepStatus::NeedsDecision) jumped = c->settle(nullptr);
    REQUIRE_MESSAGE(jumped.ok, jumped.error);
    CHECK(c->pos(id) == Vec2i{5, 4});          // stopped on the reached middle tile
    CHECK(rules5e::find(c->state(), id)->hp <= 0);
    bool interrupted = false;
    for (const auto& e : c->events())
        interrupted = interrupted || (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::MoveInterrupted &&
                                      e.rules.actor == id);
    CHECK_FALSE(interrupted);
    ecs::Registry r2;
    std::string err;
    auto again = eng::sim::replay(r2, ch, l, 1, c->log(), &err);
    REQUIRE_MESSAGE(again, err);
    CHECK(again->hash() == c->hash());
    CHECK(again->log_hash() == c->log_hash());
    CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
    CHECK(again->pos(id) == Vec2i{5, 4});
}
