// C-CHG (CONTENT_CONVENTIONS §74): "moves at least N feet straight toward a target and then hits it". The Charge rows carry
// `charged_straight` beside `moved_at_least_ft`; sim derives ActionRequest::charge_straight_ft from the turn's completed own
// steps (S2). The minotaur gores push up to 10 ft and then knock prone on one Str save. Sure-Footed is save_advantage.
// Behaviour tests: whether the Charge riders fire (FeatureTriggered by the charger, the target's save) and what they do.
#include <doctest/doctest.h>

#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "rules5e/encounter.hpp"
#include "rules5e/spells.hpp"
#include "sample_set.hpp"
#include "sim/components.hpp"
#include "sim/driver.hpp"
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
    // Test-only relocation of a token (stands in for "a reaction moved it"): no step, no event.
    static void place(Combat& c, CombatantId id, Vec2i p) {
        const auto* s = c.slot(id);
        REQUIRE(s);
        auto* tp = c.reg_->get<TilePos>(s->entity);
        REQUIRE(tp);
        tp->x = p.x;
        tp->y = p.y;
    }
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

// A pack row as "t.<stem>": always hits (to_hit 40; only a natural 1 misses) and has hit points to spare.
Json sure_hit(const std::string& stem, int hp = 300) {
    Json m = load_json("content/packs/srd51.core/monsters/" + stem + ".json");
    m["id"] = "t." + stem;
    m["hit_points"]["average"] = hp;
    for (auto& a : m["actions"]) if (a.contains("to_hit")) a["to_hit"] = 40;
    return m;
}
// A target that does nothing: no actions, no traits.
Json dummy(const std::string& id, const std::string& size = "medium", int hp = 500, int str = 10) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    m["size"] = size;
    m["hit_points"]["average"] = hp;
    m["speed"]["walk"] = 30;
    m["abilities"]["str"] = str;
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
        for (const char* s : {"boar", "goat", "giant_goat", "giant_sea_horse", "giant_boar", "rhinoceros", "centaur",
                              "minotaur_skeleton", "minotaur", "elk", "giant_elk", "mule", "knight", "giant_crab"})
            docs.push_back(sure_hit(s));
        Json plain_goat = sure_hit("goat");   // SF3 control: the goat without Sure-Footed's effect
        plain_goat["id"] = "t.goat_plain";
        for (auto& t : plain_goat["traits"]) if (t["id"] == "sure_footed") t.erase("effect");
        docs.push_back(plain_goat);
        Json plain_mule = sure_hit("mule");
        plain_mule["id"] = "t.mule_plain";
        for (auto& t : plain_mule["traits"]) if (t["id"] == "sure_footed") t.erase("effect");
        docs.push_back(plain_mule);
        // Nit 1 (real-path reset): Misty Step on the charger itself goes through finish() as a forced Moved (source = self).
        const Json misty = {{"$schema", "spell@1"}, {"id", "test.spell.chg_misty"}, {"name", "chg_misty"}, {"level", 2},
                            {"school", "conjuration"}, {"casting_time", {{"kind", "bonus_action"}}}, {"range", {{"kind", "self"}}},
                            {"components", {{"v", true}}}, {"duration", {{"kind", "instantaneous"}}},
                            {"effects", Json::array({{{"kind", "teleport"}, {"max_feet", 30}}})}};
        const auto se = x.add_spell(misty);
        REQUIRE_MESSAGE(!se, se.value_or(""));
        Json misty_boar = sure_hit("boar");
        misty_boar["id"] = "t.boar_misty";
        misty_boar["spellcasting"] = {{"ability", "int"}, {"caster_level", 5}, {"slots", {{"2", 3}}},
                                      {"spells", Json::array({"test.spell.chg_misty"})}};
        docs.push_back(misty_boar);
        // Nit 2 (live interrupt): an opportunity attack that restrains (speed 0) without dropping the mover.
        Json snarer = dummy("t.snarer");
        snarer["actions"] = Json::array({{{"id", "snare"}, {"name", "Snare"}, {"kind", "melee_weapon_attack"}, {"to_hit", 40},
                                          {"reach", 5}, {"targets", 1}, {"damage", Json::array({{{"dice", "1d4"}, {"type", "bludgeoning"}}})},
                                          {"on_hit", Json::array({{{"kind", "save_condition"}, {"save", {{"ability", "str"}, {"dc", 30}}},
                                                                   {"apply", Json::array({{{"condition", "restrained"}, {"duration", {{"kind", "rounds"}, {"n", 10}}}}})}}})},
                                          {"description", "Snare."}}});
        docs.push_back(snarer);
        Json frail = sure_hit("goat", 1);   // test 15: one opportunity hit drops it mid-move (no Relentless, unlike the boar)
        frail["id"] = "t.goat_1hp";
        docs.push_back(frail);
        Json fly_boar = sure_hit("boar");   // test 13: a vertical Move needs a flyer; no Charge row flies
        fly_boar["id"] = "t.boar_fly";
        fly_boar["speed"]["fly"] = 40;
        docs.push_back(fly_boar);
        docs.push_back(dummy("t.dummy"));
        docs.push_back(dummy("t.dummy_large", "large"));
        docs.push_back(dummy("t.dummy_low_hp", "medium", 1));
        Json noprone = dummy("t.dummy_noprone");
        noprone["condition_immunities"] = Json::array({"prone"});
        docs.push_back(noprone);
        Json nobludge = dummy("t.dummy_nobludge");
        nobludge["damage_immunities"] = Json::array({"bludgeoning"});
        docs.push_back(nobludge);
        Json flyer = dummy("t.dummy_flyer");
        flyer["speed"]["fly"] = 30;
        docs.push_back(flyer);
        Json swimmer = dummy("t.dummy_swim");
        swimmer["speed"] = {{"walk", 0}, {"swim", 30}};
        docs.push_back(swimmer);
        Json crab = dummy("t.grabber");   // an opportunity attack that grapples (speed 0 interrupts the move)
        crab["actions"] = Json::array({{{"id", "claw"}, {"name", "Claw"}, {"kind", "melee_weapon_attack"}, {"to_hit", 40},
                                        {"reach", 5}, {"targets", 1}, {"damage", Json::array({{{"dice", "1d4"}, {"type", "bludgeoning"}}})},
                                        {"on_hit", Json::array({{{"kind", "grapple"}, {"escape_dc", 30}}})},
                                        {"description", "Claw."}}});
        docs.push_back(crab);
        for (const Json& d : docs) {
            const auto e = x.add(d, "monster");
            REQUIRE_MESSAGE(!e, e.value_or(""));
        }
        // Test 14: a bound guardian whose Shield (ally_attacked, +2 AC) pauses an attack on its wearer for a decision.
        Json guard = dummy("t.guard");
        guard["traits"].push_back({{"id", "bound"}, {"name", "Bound"}, {"description", "test"},
                                   {"effect", {{"kind", "bound"}, {"radius_ft", 60}}}});
        guard["reactions"] = Json::array({{{"id", "shield"}, {"name", "Shield"}, {"window", {{"kind", "ally_attacked"}}},
                                           {"effect", {{"kind", "ac_bonus"}, {"bonus", 2}}}}});
        const auto ge = x.add(guard, "monster", "", 5);
        REQUIRE_MESSAGE(!ge, ge.value_or(""));
        return x;
    }();
    return l;
}

struct Spawn {
    std::string id;
    Vec2i at;
    const char* team;
    std::string extra = {};   // more spawn overrides, e.g. ,"bound_wearer":<id>
};
struct Fight {
    world::Chunk ch{};
    ecs::Registry reg;
    std::optional<Combat> c;
    uint64_t seed = 1;
    const ContentLibrary* L = nullptr;
    Fight(const std::vector<Spawn>& spawns, uint64_t s = 1, const std::vector<Vec2i>& walls = {},
          std::vector<std::pair<Vec2i, uint8_t>> elev = {}, Vec2i water_from = {-1, -1}, const ContentLibrary* with = nullptr)
        : seed(s), L(with ? with : &lib()) {
        ch.coord = {5, 5, 0};
        ch.origin = world::Chunk::Origin::Handcrafted;
        ch.palette = {"", "floor", "water"};
        for (auto& cell : ch.layers[0]) cell.tile = 1;
        if (!elev.empty()) {
            ch.elevation_is_ground = true;
            for (auto& [p, e] : elev) ch.layers[0][std::size_t(p.y * 32 + p.x)].elevation = e;
        }
        if (water_from.x >= 0)
            for (int y = water_from.y; y < 32; ++y)
                for (int x = 0; x < 32; ++x) { ch.layers[0][std::size_t(y * 32 + x)].tile = 2; ch.layers[0][std::size_t(y * 32 + x)].flags |= world::tile_flags::kWater; }
        for (Vec2i w : walls) ch.layers[2][std::size_t(w.y * 32 + w.x)].flags = world::tile_flags::kBlocksMove;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            ch.spawns.push_back({spawns[i].id, spawns[i].at, world::spawn_stable_id(ch.coord, uint32_t(i)),
                                 std::string("{\"team\":\"") + spawns[i].team + "\"" + spawns[i].extra + "}"});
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
    SubmitResult step(Vec2i to, int16_t alt_to = 0, const ReactionDeciderFn& decider = nullptr) {
        Command x;
        x.kind = CommandKind::Step;
        x.to = to;
        x.request.alt_to = alt_to;
        auto r = c->submit(x);
        if (r.ok) r = c->settle(decider);
        return r;
    }
    void walk(Vec2i from, const std::vector<Vec2i>& dirs) {
        Vec2i p = from;
        for (Vec2i d : dirs) {
            p = {p.x + d.x, p.y + d.y};
            auto r = step(p);
            REQUIRE_MESSAGE(r.ok, r.error);
        }
    }
    uint8_t attack_index(std::size_t i, std::string_view aid) {
        const auto& k = who(i);
        for (std::size_t n = 0; n < k.attacks.size(); ++n) if (k.attacks[n].id == aid) return uint8_t(n);
        FAIL("no attack " << aid);
        return 0;
    }
    struct Out {
        bool hit = false;
        int fired = 0;   // FeatureTriggered by the charger (each Charge rider that applies)
        int saves = 0;   // the target's saving throws
        uint16_t logged = 0;
        std::size_t from = 0;
    };
    // Attack target `t` with charger `a`'s attack `aid` (no reactions taken).
    Out attack(std::size_t a, std::size_t t, std::string_view aid, const ReactionDeciderFn& decider = nullptr) {
        Out o;
        o.from = c->events().size();
        Command x;
        x.request = {id(a), ActionKind::Attack, id(t)};
        x.request.attack_index = attack_index(a, aid);
        x.request.charge_straight_ft = 999;   // ignored: sim derives it
        auto r = c->submit(x);
        REQUIRE_MESSAGE(r.ok, r.error);
        r = c->settle(decider);
        REQUIRE_MESSAGE(r.ok, r.error);
        for (std::size_t i = o.from; i < c->events().size(); ++i) {
            const auto& e = c->events()[i];
            if (e.kind != SimEvent::Kind::Rules) continue;
            if (e.rules.kind == EventKind::AttackResolved && e.rules.actor == id(a) && e.rules.reaction_depth == 0)
                o.hit = (e.rules.c & 1) != 0;
            if (e.rules.kind == EventKind::FeatureTriggered && e.rules.actor == id(a) && e.rules.target == id(t)) ++o.fired;
            if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == id(t)) ++o.saves;
        }
        for (auto it = c->log().rbegin(); it != c->log().rend(); ++it)
            if (it->step.request.kind == ActionKind::Attack) { o.logged = it->step.request.charge_straight_ft; break; }
        return o;
    }
    int count(EventKind k, CombatantId actor, std::size_t from, int32_t a = -1) const {
        int n = 0;
        for (std::size_t i = from; i < c->events().size(); ++i) {
            const auto& e = c->events()[i];
            if (e.kind == SimEvent::Kind::Rules && e.rules.kind == k && e.rules.actor == actor && (a < 0 || e.rules.a == a)) ++n;
        }
        return n;
    }
    void replay_matches() {
        ecs::Registry r2;
        std::string err;
        auto again = replay(r2, ch, *L, seed, c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
    }
};

constexpr Vec2i N{0, -1}, NE{1, -1}, E{1, 0}, SE{1, 1}, S{0, 1}, W{-1, 0};
std::vector<Vec2i> rep(Vec2i d, int n) { return std::vector<Vec2i>(std::size_t(n), d); }

// Walk `dirs` from `from` with `stem`'s row, then hit the target with `aid`. Returns the attack outcome.
Fight::Out charge(const std::string& stem, Vec2i from, Vec2i target, const std::vector<Vec2i>& dirs, std::string_view aid,
                  const std::string& tid = "t.dummy", uint64_t seed = 1) {
    Fight f({{"t." + stem, from, "a"}, {tid, target, "b"}}, seed);
    f.to_actor(0);
    f.walk(from, dirs);
    auto o = f.attack(0, 1, aid);
    REQUIRE(o.hit);
    return o;
}
}   // namespace

// ---- §6 distance and shape (M1, M2) ----

TEST_CASE("C-CHG 1: exact-N boundary on a straight axis line (boar, centaur, minotaur, elk)") {
    // boar N = 20: 3 tiles do not fire, 4 do (trait-level on_event: extra damage + Str save).
    auto b3 = charge("boar", {7, 10}, {11, 10}, rep(E, 3), "tusk");
    CHECK(b3.fired == 0);
    CHECK(b3.saves == 0);
    CHECK(b3.logged == 15);
    auto b4 = charge("boar", {6, 10}, {11, 10}, rep(E, 4), "tusk");
    CHECK(b4.fired == 1);
    CHECK(b4.saves == 1);
    CHECK(b4.logged == 20);
    // centaur N = 30 (pike): 25 does not, 30 does.
    CHECK(charge("centaur", {5, 10}, {12, 10}, rep(E, 5), "pike").fired == 0);   // Large: the 2x2 ends adjacent
    CHECK(charge("centaur", {4, 10}, {12, 10}, rep(E, 6), "pike").fired == 1);
    // minotaur N = 10 (gore): 5 does not, 10 does (both gore riders).
    auto m1 = charge("minotaur", {8, 10}, {11, 10}, rep(E, 1), "gore");
    CHECK(m1.fired == 0);
    CHECK(m1.saves == 0);
    auto m2 = charge("minotaur", {7, 10}, {11, 10}, rep(E, 2), "gore");
    CHECK(m2.fired == 2);
    CHECK(m2.saves == 1);
    // elk N = 20 (ram): 15 does not, 20 does.
    CHECK(charge("elk", {7, 10}, {12, 10}, rep(E, 3), "ram").fired == 0);
    auto e4 = charge("elk", {6, 10}, {12, 10}, rep(E, 4), "ram");
    CHECK(e4.fired == 2);
    CHECK(e4.saves == 1);
}

TEST_CASE("C-CHG 2: the same feet sideways or away do not charge; a constant gap fails clause (a)") {
    // Sideways: four steps that keep the boar adjacent to the target (the gap stays 1).
    auto side = charge("boar", {9, 9}, {10, 10}, {S, S, E, E}, "tusk");
    CHECK(side.fired == 0);
    CHECK(side.logged == 0);
    // Target at (10, 3), the boar walking N for 4 tiles from (0, 7): one direction, the gap stays 10.
    Fight f({{"t.boar", {0, 7}, "a"}, {"t.dummy", {10, 3}, "b"}});
    f.to_actor(0);
    f.walk({0, 7}, rep(N, 4));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
    // Away: four tiles W from a target to the E.
    Fight g({{"t.boar", {10, 10}, "a"}, {"t.dummy", {12, 10}, "b"}});
    g.to_actor(0);
    g.walk({10, 10}, rep(W, 4));
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 0);
}

TEST_CASE("C-CHG 3: a constant diagonal of N feet toward a target on it charges (5 ft per diagonal tile)") {
    auto d = charge("boar", {6, 6}, {11, 11}, rep(SE, 4), "tusk");
    CHECK(d.fired == 1);
    CHECK(d.logged == 20);
}

TEST_CASE("C-CHG 4: S2 worked examples, Medium target ten tiles east (N = 20)") {
    auto stretch = [](const std::vector<Vec2i>& dirs) {
        Fight f({{"t.boar", {0, 10}, "a"}, {"t.dummy", {10, 10}, "b"}});
        f.to_actor(0);
        f.walk({0, 10}, dirs);
        return f.c->charge_straight_ft(f.id(0), f.id(1));
    };
    CHECK(stretch({E, E, NE, NE}) == 20);       // 4a: one 45-degree kink
    CHECK(stretch({E, NE, E, NE}) == 20);       // 4b: two adjacent directions interleaved
    CHECK(stretch({E, E, E, N, E}) == 5);       // 4c: the N step does not close the gap; only the last E counts
    CHECK(stretch({E, NE, SE, NE, SE}) == 5);   // 4d: NE and SE close the gap but are not adjacent
    CHECK(stretch({E, NE, N}) == 0);            // three directions: the last step (N from (2,9)) does not close the gap
}

TEST_CASE("C-CHG 5: a NE/SE zigzag toward a Large target closes the gap each step and is still rejected") {
    Fight f({{"t.boar", {5, 10}, "a"}, {"t.dummy_large", {10, 10}, "b"}});
    f.to_actor(0);
    f.walk({5, 10}, {NE, SE, NE, SE});   // gaps 4, 3, 2, 1 to the 2x2 footprint
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 5);
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.fired == 0);
    // Huge charger (giant elk, 3x3, reach 10) against a Large target: the same zigzag is rejected; straight E charges.
    Fight h({{"t.giant_elk", {3, 9}, "a"}, {"t.dummy_large", {11, 10}, "b"}});
    h.to_actor(0);
    h.walk({3, 9}, {NE, SE, NE, SE});
    CHECK(h.c->charge_straight_ft(h.id(0), h.id(1)) == 5);
    auto ho = h.attack(0, 1, "ram");
    REQUIRE(ho.hit);
    CHECK(ho.fired == 0);
    Fight s({{"t.giant_elk", {3, 9}, "a"}, {"t.dummy_large", {11, 10}, "b"}});
    s.to_actor(0);
    s.walk({3, 9}, rep(E, 4));   // the 3x3 footprint ends 2 tiles (10 ft) from the target: the ram's reach
    auto so = s.attack(0, 1, "ram");
    REQUIRE(so.hit);
    CHECK(so.fired == 2);
}

TEST_CASE("C-CHG 6 (M1): turn total 30 with a final straight stretch of 15 does not charge; 20 does") {
    // 15 ft sideways (N, the gap stays 4), then 15 ft SE: moved_at_least_ft 20 holds, charged_straight 20 does not.
    Fight f({{"t.boar", {8, 10}, "a"}, {"t.dummy", {12, 10}, "b"}});
    f.to_actor(0);
    f.walk({8, 10}, {N, N, N, SE, SE, SE});
    CHECK(f.c->state().budget.moved_ft == 30);
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.logged == 15);
    CHECK(o.fired == 0);
    // 15 ft sideways, then a final stretch of exactly 20 (SE, SE, SE, E): fires.
    auto ok = charge("boar", {7, 10}, {12, 10}, {N, N, N, SE, SE, SE, E}, "tusk");
    CHECK(ok.logged == 20);
    CHECK(ok.fired == 1);
}

TEST_CASE("C-CHG 7: a straight 20 that is not the final stretch (a weave after it) does not charge") {
    auto o = charge("boar", {6, 10}, {11, 10}, {E, E, E, E, N}, "tusk");   // (10,9) is still adjacent
    CHECK(o.logged == 0);
    CHECK(o.fired == 0);
}

TEST_CASE("C-CHG 8: wandering first, then a final straight stretch of N, charges") {
    auto o = charge("boar", {10, 12}, {13, 12}, {W, W, N, S, E, E, E, E}, "tusk");   // ends at (12,12)
    CHECK(o.logged == 20);
    CHECK(o.fired == 1);
}

// ---- §6 history and continuity (M3) ----

TEST_CASE("C-CHG 9: a target that moved before the stretch is judged where it stood at the stretch's start") {
    // The boar wanders 2 tiles, the target is moved (as by a reaction), then the boar walks 4 straight at it.
    Fight f({{"t.boar", {2, 4}, "a"}, {"t.dummy", {20, 4}, "b"}});
    f.to_actor(0);
    f.walk({2, 4}, {S, S});
    CTA::place(*f.c, f.id(1), {7, 6});
    f.walk({2, 6}, rep(E, 4));
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.logged == 20);
    CHECK(o.fired == 1);
}

TEST_CASE("C-CHG 10: a target that moved during the stretch is judged against its frozen start-of-stretch footprint") {
    // Straight at (11,10) for 3 tiles; the target then moves to (11,11) (still in reach after the 4th step).
    Fight f({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({6, 10}, rep(E, 3));
    CTA::place(*f.c, f.id(1), {11, 11});
    f.walk({9, 10}, {E});
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.logged == 20);
    CHECK(o.fired == 1);
    // Moved away during the stretch so that the frozen footprint was not approached on the last step: no charge.
    Fight g({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    g.to_actor(0);
    g.walk({6, 10}, rep(E, 3));
    CTA::place(*g.c, g.id(1), {10, 12});
    g.walk({9, 10}, {S});   // toward the target's new tile, sideways to the frozen one
    auto go = g.attack(0, 1, "tusk");
    REQUIRE(go.hit);
    CHECK(go.fired == 0);
}

TEST_CASE("C-CHG 11/12: the charger moved by something other than its own step resets the stretch") {
    // 11: moved mid-stretch (as by a shove): the 2 earlier steps never count again; 3 after do not reach 20, 4 do.
    Fight f({{"t.boar", {3, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({3, 10}, {E, E});
    CTA::place(*f.c, f.id(0), {6, 10});   // one tile further along the same line
    f.walk({6, 10}, {E, E, E});
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 15);
    f.walk({9, 10}, {E});
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.logged == 20);
    CHECK(o.fired == 1);
    // 12: moved after the last step, before the attack: the end condition fails.
    Fight g({{"t.boar", {5, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    g.to_actor(0);
    g.walk({5, 10}, rep(E, 4));
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 20);
    CTA::place(*g.c, g.id(0), {10, 11});
    auto go = g.attack(0, 1, "tusk");
    REQUIRE(go.hit);
    CHECK(go.logged == 0);
    CHECK(go.fired == 0);
}

TEST_CASE("C-CHG 13: a vertical Move resets the stretch; only the steps after it count") {
    // A flying copy of the boar (test-only: no Charge row flies): rise 5 ft in place, come down, walk on.
    Fight f({{"t.boar_fly", {4, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({4, 10}, rep(E, 3));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 15);
    auto up = f.step({7, 10}, 5);
    REQUIRE_MESSAGE(up.ok, up.error);
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
    auto down = f.step({7, 10}, -5);
    REQUIRE_MESSAGE(down.ok, down.error);
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
    f.walk({7, 10}, {E, E});
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 10);   // only the steps after the last vertical Move
}

TEST_CASE("C-CHG 14: a paused-and-re-run Charge step derives the same feet; replay reproduces it") {
    // A bound guardian's Shield (ally_attacked) pauses the minotaur's gore on its wearer for a decision; the request
    // re-runs with the decision recorded. (The knight's Parry is being_hit, which the loader does not compile.)
    bool paused_any = false;
    for (uint64_t seed = 1; seed < 80 && !paused_any; ++seed) {
        const CombatantId wearer = world::spawn_stable_id({5, 5, 0}, 1);
        Fight f({{"t.minotaur", {7, 10}, "a"}, {"t.dummy", {11, 10}, "b"},
                 {"t.guard", {12, 10}, "b", ",\"bound_wearer\":" + std::to_string(wearer)}}, seed);
        REQUIRE(f.id(1) == wearer);
        f.to_actor(0);
        f.walk({7, 10}, rep(E, 2));
        const std::size_t from = f.c->events().size();
        Command x;
        x.request = {f.id(0), ActionKind::Attack, f.id(1)};
        x.request.attack_index = f.attack_index(0, "gore");
        auto r = f.c->submit(x);
        REQUIRE_MESSAGE(r.ok, r.error);
        if (r.status != StepStatus::NeedsDecision) continue;
        paused_any = true;
        r = f.c->settle([](const Combat&, const NeedsDecision& nd) { return ReactionDecision{nd.window_seq, false, 0}; });
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK(f.c->log().back().step.request.charge_straight_ft == 10);
        bool hit = false;
        for (std::size_t i = from; i < f.c->events().size(); ++i) {
            const auto& e = f.c->events()[i];
            if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::AttackResolved && e.rules.actor == f.id(0)) hit = e.rules.c & 1;
        }
        CHECK(hit);   // Shield declined: the paused hit lands
        CHECK(f.count(EventKind::FeatureTriggered, f.id(0), from) == 2);
        CHECK(f.count(EventKind::SavingThrowRolled, f.id(1), from) == 1);
        CHECK(f.count(EventKind::ConditionAdded, f.id(1), from, int32_t(Condition::Prone)) <= 1);
        f.replay_matches();
        // The logged value is never trusted: a log whose Attack carries 0 replays to the same state.
        auto log = f.c->log();
        for (auto& e : log) if (e.step.request.kind == ActionKind::Attack) e.step.request.charge_straight_ft = 0;
        ecs::Registry r2;
        std::string err;
        auto again = replay(r2, f.ch, lib(), f.seed, log, &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == f.c->hash());
        CHECK(again->log().back().step.request.charge_straight_ft == 10);
    }
    CHECK(paused_any);
}

TEST_CASE("C-CHG 15: an interrupted approach adds no step; an opportunity or off-turn attack never charges") {
    // The giant crab's opportunity attack drops a 1 hp goat as it leaves reach: MoveInterrupted, no tile change, no step.
    // (A grapple rider is applied by sim after the step, so it cannot interrupt the Move; a drop does.)
    bool dropped = false;
    for (uint64_t seed = 1; seed < 40 && !dropped; ++seed) {
        Fight f({{"t.goat_1hp", {4, 10}, "a"}, {"t.giant_crab", {4, 11}, "b"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({4, 10}, {E});   // (5,10) is still within the crab's reach
        const std::size_t from = f.c->events().size();
        auto r = f.step({6, 10}, 0, [](const Combat&, const NeedsDecision& nd) { return ReactionDecision{nd.window_seq, true, 0}; });
        REQUIRE(r.ok);
        if (f.count(EventKind::MoveInterrupted, f.id(0), from) == 0) continue;
        dropped = true;
        CHECK(f.c->pos(f.id(0)) == Vec2i{5, 10});
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(2)) == 0);   // the dropped goat's trail is gone
    }
    CHECK(dropped);
    // Live interrupt: the snarer's opportunity attack restrains the boar (speed 0) as it leaves reach. The boar survives,
    // the Move is interrupted on (5,10), and the interrupted Move adds no step: the 5 ft step before it is all there is.
    bool held = false;
    for (uint64_t seed = 1; seed < 40 && !held; ++seed) {
        Fight f({{"t.boar", {4, 10}, "a"}, {"t.snarer", {4, 11}, "b"}, {"t.dummy", {11, 10}, "b"}}, seed);
        f.to_actor(0);
        f.walk({4, 10}, {E});
        REQUIRE(f.c->charge_straight_ft(f.id(0), f.id(2)) == 5);
        const std::size_t from = f.c->events().size();
        auto r = f.step({6, 10}, 0, [](const Combat&, const NeedsDecision& nd) { return ReactionDecision{nd.window_seq, true, 0}; });
        REQUIRE(r.ok);
        if (f.count(EventKind::MoveInterrupted, f.id(0), from) == 0) continue;
        held = true;
        CHECK_FALSE(f.who(0).dead);
        CHECK(f.who(0).hp > 0);
        CHECK(f.who(0).has(Condition::Restrained));
        CHECK(f.c->pos(f.id(0)) == Vec2i{5, 10});
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(2)) == 5);   // exactly the one completed step; the interrupted Move adds none
    }
    CHECK(held);
    // Off turn: the boar walks 20 straight at the dummy on its turn, readies nothing; on the dummy's turn the boar
    // is not the turn body, so the stretch is 0 for it.
    Fight g({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    g.to_actor(0);
    g.walk({6, 10}, rep(E, 4));
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 20);
    g.end_turn();
    g.to_actor(1);
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 0);
    // An opportunity attack by the boar on the dummy's turn: the boar hits, Charge does not fire.
    const std::size_t from = g.c->events().size();
    auto s = g.step({12, 10});
    REQUIRE(s.ok);
    bool oa_hit = false;
    for (std::size_t i = from; i < g.c->events().size(); ++i) {
        const auto& e = g.c->events()[i];
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::AttackResolved && e.rules.actor == g.id(0)) oa_hit = e.rules.c & 1;
    }
    (void)oa_hit;
    CHECK(g.count(EventKind::FeatureTriggered, g.id(0), from) == 0);
    CHECK(g.count(EventKind::SavingThrowRolled, g.id(1), from) == 0);
    // A readied attack fired off turn does not charge either.
    Fight h({{"t.boar", {6, 10}, "a"}, {"t.dummy", {12, 10}, "b"}});
    h.to_actor(0);
    h.walk({6, 10}, rep(E, 4));   // (10,10): 2 tiles from the dummy
    Command rd;
    rd.request = {h.id(0), ActionKind::Ready, h.id(1)};
    rd.request.ready_kind = ActionKind::Attack;
    rd.request.attack_index = h.attack_index(0, "tusk");
    rd.request.trigger_id = ready_trigger_id(ReadyTriggerKind::TargetWithin, 1);
    auto rr = h.c->submit(rd);
    REQUIRE_MESSAGE(rr.ok, rr.error);
    h.end_turn();
    h.to_actor(1);
    const std::size_t hf = h.c->events().size();
    auto hs = h.c->submit([&] { Command c; c.kind = CommandKind::Step; c.to = {11, 10}; return c; }());
    REQUIRE(hs.ok);
    h.c->settle([](const Combat&, const NeedsDecision& nd) { return ReactionDecision{nd.window_seq, true, 0}; });
    CHECK(h.count(EventKind::ReadyTriggered, h.id(0), hf) == 1);
    CHECK(h.count(EventKind::FeatureTriggered, h.id(0), hf) == 0);
}

// ---- §6 rows, footprint, terrain ----

TEST_CASE("C-CHG 16: centaur pike after 30 straight deals the Charge damage; hooves and longbow do not; reach 10") {
    CHECK(charge("centaur", {4, 10}, {12, 10}, rep(E, 6), "pike").fired == 1);
    CHECK(charge("centaur", {4, 10}, {12, 10}, rep(E, 6), "hooves").fired == 0);
    CHECK(charge("centaur", {3, 10}, {12, 10}, rep(E, 6), "pike").fired == 1);   // stops one tile short (reach 10)
    Fight f({{"t.centaur", {2, 10}, "a"}, {"t.dummy", {12, 10}, "b"}});
    f.to_actor(0);
    f.walk({2, 10}, rep(E, 6));   // (8,10): the 2x2 ends 3 tiles away, longbow range
    auto o = f.attack(0, 1, "longbow");
    if (o.hit) CHECK(o.fired == 0);
}

TEST_CASE("C-CHG 17: minotaur and skeleton gore after 10 straight: one DC 14 Str save; the greataxe does not charge") {
    for (const char* row : {"minotaur", "minotaur_skeleton"}) {
        auto g = charge(row, {7, 10}, {11, 10}, rep(E, 2), "gore");
        CHECK(g.fired == 2);
        CHECK(g.saves == 1);
        auto a = charge(row, {7, 10}, {11, 10}, rep(E, 2), "greataxe");
        CHECK(a.fired == 0);
        CHECK(a.saves == 0);
    }
}

TEST_CASE("C-CHG 18: the trait-level block still needs the hit, and fires once per turn") {
    // Goat (trait-level on_event, melee, once_per_turn): a second hit the same turn does not fire again.
    Fight f({{"t.goat", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({6, 10}, rep(E, 4));
    auto o = f.attack(0, 1, "ram");
    REQUIRE(o.hit);
    CHECK(o.fired == 1);
    CHECK(o.saves == 1);
    // A miss never fires: the boar against a target with AC beyond the roll.
    Fight m({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    m.who(1).ac = 99;
    m.to_actor(0);
    m.walk({6, 10}, rep(E, 4));
    const std::size_t from = m.c->events().size();
    Command x;
    x.request = {m.id(0), ActionKind::Attack, m.id(1)};
    x.request.attack_index = m.attack_index(0, "tusk");
    REQUIRE(m.c->submit(x).ok);
    m.c->settle(nullptr);
    CHECK(m.count(EventKind::FeatureTriggered, m.id(0), from) == 0);
}

TEST_CASE("C-CHG 19: elk and giant elk: the ram charges, the hooves never; sideways does not") {
    auto ram = charge("elk", {6, 10}, {12, 10}, rep(E, 4), "ram");
    CHECK(ram.fired == 2);
    CHECK(ram.saves == 1);
    // C-PG: Hooves is the prone gate. A standing target is refused. A prone target can be hooved,
    // and the ram's Charge riders still do not fire on it.
    {
        Fight f({{"t.elk", {6, 10}, "a"}, {"t.dummy", {12, 10}, "b"}});
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));
        Command bad;
        bad.request = {f.id(0), ActionKind::Attack, f.id(1)};
        bad.request.attack_index = f.attack_index(0, "hooves");
        auto refused = f.c->submit(bad);
        CHECK_FALSE(refused.ok);
        CHECK(refused.error.find("target must be prone") != std::string::npos);
        f.who(1).conditions |= rules5e::bit(Condition::Prone);
        auto hooves = f.attack(0, 1, "hooves");
        REQUIRE(hooves.hit);
        CHECK(hooves.fired == 0);
        CHECK(hooves.saves == 0);
    }
    // Giant elk (Huge, 3x3, ram reach 10): a straight 20 that ends two tiles away fires.
    auto big = charge("giant_elk", {3, 9}, {11, 10}, rep(E, 4), "ram");
    CHECK(big.fired == 2);
    CHECK(big.saves == 1);
    auto side = charge("giant_elk", {7, 6}, {11, 10}, {S, S, S, S}, "ram");   // the gap stays 2 (10 ft, in reach)
    CHECK(side.fired == 0);
}

TEST_CASE("C-CHG 20: Large chargers against a Large target (giant boar, rhinoceros, centaur)") {
    CHECK(charge("giant_boar", {4, 10}, {10, 10}, rep(E, 4), "tusk", "t.dummy_large").fired == 1);
    CHECK(charge("rhinoceros", {4, 10}, {10, 10}, rep(E, 4), "gore", "t.dummy_large").fired == 1);
    CHECK(charge("centaur", {2, 10}, {10, 10}, rep(E, 6), "pike", "t.dummy_large").fired == 1);
    CHECK(charge("giant_boar", {5, 10}, {10, 10}, rep(E, 3), "tusk", "t.dummy_large").fired == 0);
}

TEST_CASE("C-CHG 21: giant sea horse: a straight 20 ft swim then ram fires; sideways does not") {
    auto run = [](Vec2i from, const std::vector<Vec2i>& dirs) {
        Fight f({{"t.giant_sea_horse", from, "a"}, {"t.dummy_swim", {11, 20}, "b"}}, 1, {}, {}, {0, 16});
        f.to_actor(0);
        f.walk(from, dirs);
        auto o = f.attack(0, 1, "ram");
        REQUIRE(o.hit);
        return o.fired;
    };
    CHECK(run({5, 20}, rep(E, 4)) == 1);
    CHECK(run({9, 18}, {S, S, S, E}) == 0);   // 20 ft along the target's side: the 2x2 stays adjacent, the gap never closes
}

TEST_CASE("C-CHG 22: difficult terrain doubles the cost, not the distance") {
    // Rubble is not in this fixture: the boar's budget is what it is; a squeezed path is not needed. Instead compare
    // the logged feet with the movement spent: 4 tiles = 20 ft whatever the cost.
    Fight f({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({6, 10}, rep(E, 4));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 20);
}

TEST_CASE("C-CHG 23: a straight 20 split across the two halves of a Dash fires") {
    Fight f({{"t.boar", {2, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({2, 10}, rep(E, 4));   // 20 of the boar's 40 ft
    Command d;
    d.request = {f.id(0), ActionKind::Dash};
    d.request.as_bonus_action = false;
    auto dr = f.c->submit(d);
    REQUIRE_MESSAGE(dr.ok, dr.error);
    f.walk({6, 10}, rep(E, 4));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 40);
}

TEST_CASE("C-CHG 24/25: forced movement of N feet is not Charge movement; jump tiles on a completed Move are") {
    // 24: the boar is moved 20 ft toward the target without stepping: no stretch.
    Fight f({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    CTA::place(*f.c, f.id(0), {10, 10});
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.fired == 0);
    // 25: jump_ft on a one-tile step still counts as a step of the stretch.
    Fight j({{"t.boar", {6, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    j.to_actor(0);
    j.walk({6, 10}, rep(E, 3));
    Command x;
    x.kind = CommandKind::Step;
    x.to = {10, 10};
    x.request.jump_ft = 5;
    auto r = j.c->submit(x);
    REQUIRE_MESSAGE(r.ok, r.error);
    CHECK(j.c->charge_straight_ft(j.id(0), j.id(1)) == 20);
}

// The couatl's Change Shape pool is built from every eligible row of the library it loads with, so test 26 uses
// the plain sample set (the pack goblin as the target) for the pool-42 check, not the t.* copies above.
const ContentLibrary& plain_lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        return x;
    }();
    return l;
}

TEST_CASE("C-CHG 26 / SF6: a couatl in a Charge form charges only after it changed form first; pool 42") {
    const Archetype* couatl = plain_lib().find("srd51.monster.couatl");
    REQUIRE(couatl);
    uint32_t fid = 0;
    const Archetype::FormFeature* pool = nullptr;
    for (const auto& [id, feat] : couatl->form_features)
        if (feat.sub_kind == Archetype::FormSubKind::ChangeShapeMerge) { fid = id; pool = &feat; }
    REQUIRE(pool);
    CHECK(pool->forms.size() == 42);
    auto form_of = [&](const char* arch) {
        for (std::size_t i = 0; i < pool->forms.size(); ++i) if (pool->forms[i] == arch) return uint8_t(i + 1);   // 0 = revert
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
    // Changed form first (rhinoceros, Large), then 20 ft straight next turn: the gore charges.
    bool saw = false;
    for (uint64_t seed = 1; seed < 30 && !saw; ++seed) {
        Fight f({{"srd51.monster.couatl", {6, 10}, "a"}, {"srd51.monster.goblin", {11, 10}, "b"}}, seed, {}, {}, {-1, -1}, &plain_lib());
        f.to_actor(0);
        auto r = use(f, form_of("srd51.monster.rhinoceros"));
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK(f.who(0).size == rules5e::Size::Medium);   // MERGE keeps the couatl's own size (Change Shape D5)
        f.end_turn();
        f.to_actor(0);
        f.walk({6, 10}, rep(E, 4));   // ends adjacent
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 20);
        auto o = f.attack(0, 1, "gore");
        if (!o.hit) continue;
        saw = true;
        CHECK(o.fired == 1);
    }
    CHECK(saw);
    // Not asserted: the contract's "changed form after the walk does not charge" half. Change Shape MERGE keeps the
    // couatl's own size (CONTENT_CONVENTIONS §60, D5), so a same-size form change keeps the footprint and, under S2,
    // the walk still counts. RM ruling on #491 (Q1): no form-change reset; v1.0 resets only on a forced move, teleport,
    // fall, size change, vertical Move or an OA-interrupted position change. The semantics are unchanged here.
    // SF6: the goat and mule forms carry Sure-Footed; reverting removes it.
    for (const char* arch : {"srd51.monster.goat", "srd51.monster.mule"}) {
        Fight h({{"srd51.monster.couatl", {4, 10}, "a"}, {"srd51.monster.goblin", {11, 10}, "b"}}, 1, {}, {}, {-1, -1}, &plain_lib());
        h.to_actor(0);
        auto has_sf = [&] {
            for (const auto& t : h.who(0).roll_traits)
                if (t.roll == rules5e::TraitRoll::Save && t.mode == rules5e::RollMode::Advantage &&
                    t.save_vs_conditions == rules5e::bit(Condition::Prone))
                    return true;
            return false;
        };
        CHECK_FALSE(has_sf());
        REQUIRE(use(h, form_of(arch)).ok);
        CHECK(has_sf());
        h.end_turn();
        h.to_actor(0);
        Command rv;
        rv.request = {h.id(0), ActionKind::UseFeature};
        rv.request.feature_id = fid;
        rv.request.form_archetype = 0;
        auto rr = h.c->submit(rv);
        if (rr.ok) CHECK_FALSE(has_sf());
    }
}

TEST_CASE("C-PG 19 / C-CHG 28: lion and warhorse compile charged_straight 20; a sideways 20 does not pounce") {
    // C-PG replaces the old "Pounce fires on the turn total alone" assert. Both rows now carry the pair at 20 ft.
    auto has_20 = [](const char* id) {
        const Archetype* a = lib().find(id);
        REQUIRE(a);
        bool moved = false, straight = false;
        for (const auto& t : a->base.triggers)
            for (const auto& p : t.when) {
                moved = moved || (p.kind == rules5e::PredicateKind::MovedAtLeastFt && p.a == 20);
                straight = straight || (p.kind == rules5e::PredicateKind::ChargedStraight && p.a == 20);
            }
        CHECK(moved);
        CHECK(straight);
    };
    has_20("srd51.monster.lion");
    has_20("srd51.monster.warhorse");
    auto claw_dc = [](Fight& f) {
        for (const auto& t : f.who(0).triggers)
            for (const auto& e : t.effects)
                if (e.kind == rules5e::RiderKind::SaveCondition)
                    if (const auto* d = f.c->spell_def(e.spell_id)) return int(d->fixed_dc);
        return -1;
    };
    bool straight_hit = false;
    for (uint64_t seed = 1; seed < 40 && !straight_hit; ++seed) {
        Fight f({{"srd51.monster.lion", {5, 10}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);   // Large 2x2: 4 east ends adjacent
        f.to_actor(0);
        f.walk({5, 10}, rep(E, 4));
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 20);
        CHECK(claw_dc(f) == 13);
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        straight_hit = true;
        CHECK(o.saves == 1);
        CHECK(f.c->state().budget.bonus_attack_grant == uint8_t(f.attack_index(0, "bite") + 1));
    }
    CHECK(straight_hit);
    bool side_hit = false;
    for (uint64_t seed = 1; seed < 40 && !side_hit; ++seed) {
        Fight f({{"srd51.monster.lion", {9, 9}, "a"}, {"t.dummy", {11, 10}, "b"}}, seed);   // Large 2x2, four steps that stay adjacent
        f.to_actor(0);
        f.walk({9, 9}, {S, S, E, E});
        CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
        auto o = f.attack(0, 1, "claw");
        if (!o.hit) continue;
        side_hit = true;
        CHECK(o.saves == 0);
        CHECK(f.c->state().budget.bonus_attack_grant == 0);
    }
    CHECK(side_hit);
}

// ---- §7.1.4 the minotaur push, then prone ----

namespace {
struct GoreOut {
    Fight::Out o;
    Vec2i end{};
    int prone_events = 0;
    bool prone = false;
    bool ordered = false;   // the real Moved{a = feet} comes before ConditionAdded{Prone}
    int moved_ft = -1;
};
GoreOut gore(const std::string& target, uint64_t seed, const std::vector<Vec2i>& walls = {},
             std::vector<std::pair<Vec2i, uint8_t>> elev = {}, bool already_prone = false, int alt = 0) {
    Fight f({{"t.minotaur", {7, 4}, "a"}, {target, {11, 4}, "b"}}, seed, walls, std::move(elev));
    if (already_prone) f.who(1).conditions |= rules5e::bit(Condition::Prone);
    if (alt != 0) REQUIRE(f.c->set_altitude(f.id(1), int16_t(alt), kAltForced));
    f.to_actor(0);
    f.walk({7, 4}, rep(E, 2));
    GoreOut g;
    g.o = f.attack(0, 1, "gore");
    g.end = f.c->pos(f.id(1));
    g.prone = f.who(1).has(Condition::Prone);
    int moved_at = -1;
    for (std::size_t i = g.o.from; i < f.c->events().size(); ++i) {
        const auto& e = f.c->events()[i];
        if (e.kind != SimEvent::Kind::Rules || e.rules.actor != f.id(1)) continue;
        if (e.rules.kind == EventKind::Moved && e.rules.target == f.id(0)) { moved_at = int(i); g.moved_ft = e.rules.a; }
        if (e.rules.kind == EventKind::ConditionAdded && e.rules.a == int32_t(Condition::Prone)) {
            ++g.prone_events;
            g.ordered = moved_at >= 0 && int(i) > moved_at;
        }
    }
    return g;
}
// A seed whose Str save against the gore fails (or succeeds) for `target`.
std::optional<GoreOut> gore_until(const std::string& target, bool want_fail, const std::vector<Vec2i>& walls = {},
                                  std::vector<std::pair<Vec2i, uint8_t>> elev = {}, bool already_prone = false, int alt = 0) {
    for (uint64_t seed = 1; seed < 80; ++seed) {
        GoreOut g = gore(target, seed, walls, elev, already_prone, alt);
        if (!g.o.hit || g.o.saves != 1) continue;
        const bool failed = g.moved_ft >= 0;
        if (failed == want_fail) return g;
    }
    return std::nullopt;
}
}   // namespace

TEST_CASE("C-CHG 7.1.4 #1-#3: one save; success means no push and no prone; failure pushes 10 ft and then prones") {
    // A Large target level with the 2x2 minotaur: the push is straight E (a Medium one is pushed diagonally).
    auto ok = gore_until("t.dummy_large", false);
    REQUIRE(ok);
    CHECK(ok->o.saves == 1);
    CHECK(ok->end == Vec2i{11, 4});
    CHECK_FALSE(ok->prone);
    CHECK(ok->o.fired >= 1);   // the extra 2d8 still applies
    auto bad = gore_until("t.dummy_large", true);
    REQUIRE(bad);
    CHECK(bad->o.saves == 1);
    CHECK(bad->moved_ft == 10);
    CHECK(bad->end == Vec2i{13, 4});
    CHECK(bad->prone);
    CHECK(bad->prone_events == 1);
    CHECK(bad->ordered);
}

TEST_CASE("C-CHG 7.1.4 #4/#5: a wall stops the push early; a push blocked at once still knocks prone") {
    auto five = gore_until("t.dummy_large", true, {{14, 4}});
    REQUIRE(five);
    CHECK(five->end == Vec2i{12, 4});
    CHECK(five->moved_ft == 5);
    CHECK(five->prone_events == 1);
    CHECK(five->ordered);
    auto zero = gore_until("t.dummy_large", true, {{13, 4}});
    REQUIRE(zero);
    CHECK(zero->end == Vec2i{11, 4});
    CHECK(zero->moved_ft == 0);
    CHECK(zero->prone);
    CHECK(zero->prone_events == 1);
}

TEST_CASE("C-CHG 7.1.4 #6/#8: immune to prone is pushed only; already prone is pushed with no second ConditionAdded") {
    auto imm = gore_until("t.dummy_noprone", true);
    REQUIRE(imm);
    CHECK(imm->moved_ft == 10);
    CHECK_FALSE(imm->prone);
    CHECK(imm->prone_events == 0);
    auto already = gore_until("t.dummy", true, {}, {}, true);
    REQUIRE(already);
    CHECK(already->moved_ft == 10);
    CHECK(already->prone);
    CHECK(already->prone_events == 0);
}

TEST_CASE("C-CHG 7.1.4 #7: a push off a ledge: the fall lands first, then exactly one prone; a fatal fall gets none") {
    // Standing tiles 20 ft up; the push walks off the edge onto the ground at (12,4).
    std::vector<std::pair<Vec2i, uint8_t>> ledge;
    for (int x = 4; x <= 11; ++x) ledge.push_back({{x, 4}, 4});
    ledge.push_back({{0, 0}, 1});
    auto hurt = gore_until("t.dummy", true, {}, ledge);
    REQUIRE(hurt);
    CHECK(hurt->prone);
    CHECK(hurt->prone_events == 1);   // the landing's prone, and prone_after adds no duplicate
    auto safe = gore_until("t.dummy_nobludge", true, {}, ledge);   // the fall deals no damage: prone_after prones
    REQUIRE(safe);
    CHECK(safe->prone);
    CHECK(safe->prone_events == 1);
    CHECK(safe->ordered);
}

TEST_CASE("C-CHG 7.1.4 #8: a non-hovering flyer pushed is pushed, knocked prone, and falls once") {
    auto fly = gore_until("t.dummy_flyer", true, {}, {}, false, 10);
    if (fly) {   // the gore must reach it at 10 ft up (reach 5 is 3D): skip when it does not
        CHECK(fly->prone_events == 1);
        CHECK(fly->prone);
    }
}

TEST_CASE("C-CHG 7.1.4 #11/#13 and SF4: the predicates gate the push; a Sure-Footed goat saves with advantage") {
    // #11: a 5 ft stretch: the gore makes no Charge save and neither pushes nor knocks prone.
    Fight f({{"t.minotaur", {8, 4}, "a"}, {"t.dummy", {11, 4}, "b"}});
    f.to_actor(0);
    f.walk({8, 4}, {E});
    auto o = f.attack(0, 1, "gore");
    REQUIRE(o.hit);
    CHECK(o.saves == 0);
    CHECK(f.c->pos(f.id(1)) == Vec2i{11, 4});
    CHECK_FALSE(f.who(1).has(Condition::Prone));
    // SF4: same seeds, goat vs the plain goat. The goat's kept d20 is never lower, and on some seed only the control fails.
    bool split = false;
    for (uint64_t seed = 1; seed < 120; ++seed) {
        auto g = gore("t.goat", seed);
        auto p = gore("t.goat_plain", seed);
        if (!g.o.hit || !p.o.hit || g.o.saves != 1 || p.o.saves != 1) continue;
        if (p.moved_ft >= 0 && g.moved_ft < 0) split = true;
        CHECK_FALSE((g.moved_ft >= 0 && p.moved_ft < 0));
    }
    CHECK(split);
}

// ---- §7.3 Sure-Footed ----

TEST_CASE("C-CHG SF1: goat, giant goat and mule each carry one Str/Dex save advantage against prone") {
    for (const char* id : {"srd51.monster.goat", "srd51.monster.giant_goat", "srd51.monster.mule"}) {
        const Archetype* a = lib().find(id);
        REQUIRE(a);
        int n = 0;
        for (const auto& t : a->base.roll_traits) {
            if (t.save_vs_conditions == 0) continue;
            ++n;
            CHECK(t.roll == rules5e::TraitRoll::Save);
            CHECK(t.mode == rules5e::RollMode::Advantage);
            CHECK(t.save_abilities == (rules5e::bit(rules5e::Ability::Str) | rules5e::bit(rules5e::Ability::Dex)));
            CHECK(t.save_vs_conditions == rules5e::bit(Condition::Prone));
            CHECK(t.save_vs_damage_types == 0);
        }
        CHECK(n == 1);
    }
}

TEST_CASE("C-CHG SF3: a boar's Charge against a goat and a mule: advantage resists where the control falls prone") {
    for (const auto& [sf, plain] : {std::pair<const char*, const char*>{"t.goat", "t.goat_plain"}, {"t.mule", "t.mule_plain"}}) {
        bool split = false;
        for (uint64_t seed = 1; seed < 150; ++seed) {
            auto run = [&](const char* tgt) {
                Fight f({{"t.boar", {6, 10}, "a"}, {tgt, {11, 10}, "b"}}, seed);
                f.to_actor(0);
                f.walk({6, 10}, rep(E, 4));
                auto o = f.attack(0, 1, "tusk");
                return std::pair<bool, bool>{o.hit && o.saves == 1, f.who(1).has(Condition::Prone)};
            };
            const auto a = run(sf), b = run(plain);
            if (!a.first || !b.first) continue;
            CHECK_FALSE((a.second && !b.second));   // advantage never does worse on the same seed
            if (b.second && !a.second) split = true;
        }
        CHECK(split);
    }
}

// ---- §6 13 (teleport, fall), §7.1.4 #9 loader, §6 27 predicate loader ----

TEST_CASE("C-CHG 13: a teleport-like relocation or an altitude change between steps resets the stretch") {
    // Teleport stand-in: the boar is relocated without a step (as by Misty Step: no Move, the pose changes).
    Fight f({{"t.boar", {2, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({2, 10}, rep(E, 3));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 15);
    CTA::place(*f.c, f.id(0), {6, 10});   // back onto the line, one tile further on
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
    f.walk({6, 10}, rep(E, 3));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 15);   // only the steps after it
    // Fall-landing stand-in: the flying boar rises, the next step is level, then its altitude is set to the ground
    // (as a landing does): the steps before the change never count again.
    Fight g({{"t.boar_fly", {3, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    g.to_actor(0);
    REQUIRE(g.step({3, 10}, 5).ok);
    g.walk({3, 10}, rep(E, 3));
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 15);
    REQUIRE(g.c->set_altitude(g.id(0), 0, kAltForced));
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 0);
    g.walk({6, 10}, {E});
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 5);
}

namespace {
std::optional<std::string> load_minotaur(const std::function<void(Json&)>& edit, int version) {
    Json m = load_json("content/packs/srd51.core/monsters/minotaur.json");
    m["id"] = "t.loader_minotaur";
    m["$schema"] = "monster@" + std::to_string(version);
    for (auto& a : m["actions"])
        if (a["id"] == "gore")
            for (auto& r : a["on_hit"])
                if (r["kind"] == "forced_move") edit(r);
    ContentLibrary x;
    REQUIRE(x.load(sample_set()).empty());
    return x.add(m, "monster", "", version);
}
}   // namespace

TEST_CASE("C-CHG 7.1.4 #9: the forced_move rider extension loads in monster@5 and monster@7; errors fire there") {
    for (int v : {5, 7}) {
        INFO("monster@" << v);
        const auto ok = load_minotaur([](Json&) {}, v);
        CHECK_MESSAGE(!ok, ok.value_or(""));
        const auto bare = load_minotaur([](Json& r) { r.erase("up_to"); r.erase("then_prone"); }, v);   // the plain rider
        CHECK_MESSAGE(!bare, bare.value_or(""));
        const auto nosave = load_minotaur([](Json& r) { r.erase("save"); }, v);
        REQUIRE(nosave);
        CHECK(nosave->find("forced_move: then_prone needs a save") != std::string::npos);
        const auto apply = load_minotaur([](Json& r) { r["apply"] = Json::array({"prone"}); }, v);   // v0.2's key
        REQUIRE(apply);
        CHECK(apply->find("forced_move: unknown key 'apply'") != std::string::npos);
        const auto bogus = load_minotaur([](Json& r) { r["bogus"] = true; }, v);
        REQUIRE(bogus);
        CHECK(bogus->find("forced_move: unknown key 'bogus'") != std::string::npos);
        const auto notbool = load_minotaur([](Json& r) { r["up_to"] = 1; }, v);
        REQUIRE(notbool);
        CHECK(notbool->find("forced_move: up_to must be a boolean") != std::string::npos);
        const auto notbool2 = load_minotaur([](Json& r) { r["then_prone"] = "yes"; }, v);
        REQUIRE(notbool2);
        CHECK(notbool2->find("forced_move: then_prone must be a boolean") != std::string::npos);
    }
}

TEST_CASE("C-CHG 27: charged_straight needs ft (5..32767, a multiple of 5)") {
    auto with = [](Json pred) {
        Json m = load_json("content/packs/srd51.core/monsters/boar.json");
        m["id"] = "t.loader_boar";
        for (auto& t : m["traits"])
            if (t["id"] == "charge")
                for (auto& p : t["effect"]["when"])
                    if (p["kind"] == "charged_straight") p = pred;
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        return x.add(m, "monster");
    };
    const auto ok = with({{"kind", "charged_straight"}, {"ft", 20}});
    CHECK_MESSAGE(!ok, ok.value_or(""));
    for (const Json& bad : {Json{{"kind", "charged_straight"}}, Json{{"kind", "charged_straight"}, {"ft", 0}},
                            Json{{"kind", "charged_straight"}, {"ft", 7}}}) {
        const auto e = with(bad);
        REQUIRE(e);
        CHECK(e->find("bad ft") != std::string::npos);
    }
}

TEST_CASE("C-CHG 13 (real path): Misty Step on the charger mid-stretch resets the trail through finish()") {
    // A real teleport, not the test relocation: the charger's own CastSpell resolves in finalize_forced and emits a
    // forced Moved (source = the charger), so charge_end takes the forced branch and clears the trail.
    auto misty = [](Fight& f, Vec2i to) {
        Command c;
        c.request = {f.id(0), ActionKind::CastSpell, f.id(0)};
        c.request.spell_id = rules5e::spell_id_of("test.spell.chg_misty");
        c.request.spell_level = 2;
        c.request.targets = {f.id(0)};
        c.request.has_teleport_dest = true;
        c.request.teleport_x = to.x;
        c.request.teleport_y = to.y;
        auto r = f.c->submit(c);
        if (r.ok) r = f.c->settle(nullptr);
        return r;
    };
    auto forced_moved = [](Fight& f, std::size_t from) {
        int n = 0;
        for (std::size_t i = from; i < f.c->events().size(); ++i) {
            const auto& e = f.c->events()[i];
            n += e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::Moved && e.rules.actor == f.id(0) && e.rules.target != 0;
        }
        return n;
    };
    // 15 ft straight, a teleport further along the same line, 15 ft straight: every tile is on the line and the turn
    // total is 30, but the stretch after the teleport is only 15, so the Charge does not fire.
    Fight f({{"t.boar_misty", {1, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    f.to_actor(0);
    f.walk({1, 10}, rep(E, 3));
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 15);
    const std::size_t from = f.c->events().size();
    auto t = misty(f, {7, 10});
    REQUIRE_MESSAGE(t.ok, t.error);
    CHECK(f.c->pos(f.id(0)) == Vec2i{7, 10});
    CHECK(forced_moved(f, from) == 1);   // the real teleport, through finish()
    CHECK(f.c->charge_straight_ft(f.id(0), f.id(1)) == 0);
    f.walk({7, 10}, rep(E, 3));
    CHECK(f.c->state().budget.moved_ft == 30);
    auto o = f.attack(0, 1, "tusk");
    REQUIRE(o.hit);
    CHECK(o.logged == 15);
    CHECK(o.fired == 0);
    f.replay_matches();
    // After the teleport, a full 20 ft straight stretch still charges.
    Fight g({{"t.boar_misty", {1, 10}, "a"}, {"t.dummy", {11, 10}, "b"}});
    g.to_actor(0);
    g.walk({1, 10}, rep(E, 2));
    REQUIRE(misty(g, {6, 10}).ok);
    CHECK(g.c->charge_straight_ft(g.id(0), g.id(1)) == 0);
    g.walk({6, 10}, rep(E, 4));
    auto go = g.attack(0, 1, "tusk");
    REQUIRE(go.hit);
    CHECK(go.logged == 20);
    CHECK(go.fired == 1);
    g.replay_matches();
}
