// monster@7 shares_recharge_with: two recharge breaths, one ActionUse row (the leader).
// Synthetic only. No dragon content JSON.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "sim/events.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::EventKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kFighter = "srd51.character.fighter_1";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json breath(const char* id, const char* name, const char* type, int min, Json extra = Json::object()) {
    Json a = {{"kind", "save_effect"}, {"id", id}, {"name", name},
              {"save", {{"ability", "dex"}, {"dc", 10}}}, {"range_ft", 30},
              {"damage", Json::array({{{"dice", "1d2"}, {"type", type}}})}, {"on_success", "half"},
              {"usage", {{"kind", "recharge"}, {"min", min}}}};
    for (auto& [k, v] : extra.items()) a[k] = v;
    return a;
}

Json drake(const std::string& id, Json actions, const char* schema = "monster@7") {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = schema;
    m["id"] = id;
    m["hit_points"]["average"] = 200;
    for (auto& a : actions) m["actions"].push_back(std::move(a));
    return m;
}

Json pair_actions(int min = 5) {
    // The follower is first. The built-in AI would take it if the skip flag were absent.
    return Json::array({
        breath("sleep_breath", "Sleep Breath", "poison", min, {{"shares_recharge_with", "fire_breath"}}),
        breath("fire_breath", "Fire Breath", "fire", min),
    });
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

ContentLibrary sample_lib() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    return l;
}

void advance_to(Combat& c, CombatantId who) {
    for (int i = 0; i < 8 && rules5e::current_actor(c.state()) != who; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        auto r = c.submit(e);
        while (r.needs) r = c.decide({r.needs->window_seq, false, 0});
        REQUIRE(r.ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == who);
}

SubmitResult cast_at(Combat& c, CombatantId who, CombatantId target, uint32_t spell) {
    Command cmd;
    cmd.request = {who, ActionKind::CastSpell, target};
    cmd.request.spell_id = spell;
    cmd.request.spell_level = 0;
    auto r = c.submit(cmd);
    while (r.needs) r = c.decide({r.needs->window_seq, false, 0});
    return r;
}

struct Used {
    bool found = false;
    int32_t a = -1, b = -1, c = -1;
};

Used action_used(const Combat& c, std::size_t from, CombatantId who) {
    Used u;
    for (std::size_t i = from; i < c.events().size(); ++i) {
        const auto& e = c.events()[i];
        if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::ActionUsed || e.rules.actor != who) continue;
        u.found = true;
        u.a = e.rules.a;
        u.b = e.rules.b;
        u.c = e.rules.c;
    }
    return u;
}
}  // namespace

TEST_CASE("shared recharge: one row, either breath expends it, one roll restores both") {
    auto lib = sample_lib();
    REQUIRE_FALSE(lib.add(drake("t.pair", pair_actions()), "monster"));
    const Archetype* arch = lib.find("t.pair");
    REQUIRE(arch);
    const uint32_t fire = rules5e::spell_id_of("t.pair#fire_breath");
    const uint32_t sleep = rules5e::spell_id_of("t.pair#sleep_breath");
    CHECK(fire != sleep);
    const rules5e::SpellDef* fire_def = lib.spells()->find(fire);
    const rules5e::SpellDef* sleep_def = lib.spells()->find(sleep);
    REQUIRE(fire_def);
    REQUIRE(sleep_def);
    CHECK(fire_def->id == fire);
    CHECK(sleep_def->id == sleep);
    CHECK(fire_def->usage_key == 0);
    CHECK(sleep_def->usage_key == fire);
    CHECK(rules5e::usage_key_of(*fire_def) == fire);
    CHECK(rules5e::usage_key_of(*sleep_def) == fire);
    CHECK(fire_def->usage_kind == 1);
    CHECK(sleep_def->usage_kind == 1);
    CHECK(fire_def->recharge_min == 5);
    CHECK(sleep_def->recharge_min == 5);
    const Archetype::SaveAction* fire_sa = nullptr;
    const Archetype::SaveAction* sleep_sa = nullptr;
    for (const auto& sa : arch->save_actions) {
        if (sa.id == "fire_breath") fire_sa = &sa;
        if (sa.id == "sleep_breath") sleep_sa = &sa;
    }
    REQUIRE(fire_sa);
    REQUIRE(sleep_sa);
    CHECK(fire_sa->spell_id == fire);
    CHECK(sleep_sa->spell_id == sleep);
    CHECK_FALSE(fire_sa->recharge_follower);
    CHECK(fire_sa->usage_key == 0);
    CHECK(sleep_sa->recharge_follower);
    CHECK(sleep_sa->usage_key == fire);

    auto ch = arena({{kFighter, {5, 5}}, {"t.pair", {8, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 11);
    REQUIRE(c);
    const CombatantId f = ch.spawns[0].stable_id, g = ch.spawns[1].stable_id;
    REQUIRE(c->state().action_uses.size() == 1);
    CHECK(c->state().action_uses[0].actor == g);
    CHECK(c->state().action_uses[0].spell_id == fire);
    CHECK_FALSE(c->state().action_uses[0].expended);
    CHECK(rules5e::find_action_use(c->state(), g, sleep) == nullptr);

    advance_to(*c, g);
    const std::size_t from_fire = c->events().size();
    auto used_fire = cast_at(*c, g, f, fire);
    REQUIRE_MESSAGE(used_fire.ok, used_fire.error);
    CHECK(rules5e::find_action_use(c->state(), g, fire)->expended);
    auto denied = cast_at(*c, g, f, sleep);
    CHECK_FALSE(denied.ok);
    CHECK(denied.error.find("action has not recharged") != std::string::npos);
    CHECK(rules5e::find_action_use(c->state(), g, fire)->expended);
    const Used fire_ev = action_used(*c, from_fire, g);
    CHECK(fire_ev.found);
    CHECK(fire_ev.a == int32_t(fire));
    CHECK(fire_ev.b == 0);
    CHECK(fire_ev.c == 1);

    const std::size_t from_roll = c->events().size();
    Command end;
    end.request = {g, ActionKind::EndTurn};
    auto ended = c->submit(end);
    while (ended.needs) ended = c->decide({ended.needs->window_seq, false, 0});
    REQUIRE(ended.ok);
    advance_to(*c, g);
    int rolls = 0;
    int32_t rolled_a = -1;
    for (std::size_t i = from_roll; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::RechargeRolled || e.rules.actor != g) continue;
        ++rolls;
        rolled_a = e.rules.a;
        CHECK(e.rules.b >= 1);
        CHECK(e.rules.b <= 6);
        CHECK(e.rules.c >= 0);
        CHECK(e.rules.c <= 1);
    }
    CHECK(rolls == 1);
    CHECK(rolled_a == int32_t(fire));

    bool restored = !rules5e::find_action_use(c->state(), g, fire)->expended;
    for (int n = 0; n < 80 && !restored; ++n) {
        Command turn;
        turn.request = {g, ActionKind::EndTurn};
        auto r = c->submit(turn);
        while (r.needs) r = c->decide({r.needs->window_seq, false, 0});
        REQUIRE(r.ok);
        advance_to(*c, g);
        restored = !rules5e::find_action_use(c->state(), g, fire)->expended;
    }
    REQUIRE(restored);
    CHECK(c->state().action_uses.size() == 1);

    const std::size_t from_sleep = c->events().size();
    auto used_sleep = cast_at(*c, g, f, sleep);
    REQUIRE_MESSAGE(used_sleep.ok, used_sleep.error);
    CHECK(rules5e::find_action_use(c->state(), g, fire)->expended);
    auto denied_fire = cast_at(*c, g, f, fire);
    CHECK_FALSE(denied_fire.ok);
    CHECK(denied_fire.error.find("action has not recharged") != std::string::npos);
    const Used sleep_ev = action_used(*c, from_sleep, g);
    CHECK(sleep_ev.found);
    CHECK(sleep_ev.a == int32_t(sleep));
    CHECK(sleep_ev.b == 0);
    CHECK(sleep_ev.c == 1);
}

TEST_CASE("shared recharge: the built-in AI never picks the follower; a player request still can") {
    auto lib = sample_lib();
    Json actions = Json::array({
        breath("sleep_breath", "Sleep Breath", "poison", 5, {{"shares_recharge_with", "fire_breath"}}),
        {{"kind", "area_effect"}, {"id", "fire_breath"}, {"name", "Fire Breath"},
         {"save", {{"ability", "dex"}, {"dc", 10}}},
         {"area", {{"shape", "cone"}, {"size_ft", 15}}}, {"origin", "self"},
         {"damage", Json::array({{{"dice", "1d2"}, {"type", "fire"}}})}, {"on_success", "half"},
         {"usage", {{"kind", "recharge"}, {"min", 5}}}},
    });
    REQUIRE_FALSE(lib.add(drake("t.ai", std::move(actions)), "monster"));
    const uint32_t fire = rules5e::spell_id_of("t.ai#fire_breath");
    const uint32_t sleep = rules5e::spell_id_of("t.ai#sleep_breath");
    CHECK(lib.spells()->find(sleep)->usage_key == fire);
    auto ch = arena({{kFighter, {5, 5}}, {"t.ai", {8, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const CombatantId f = ch.spawns[0].stable_id, g = ch.spawns[1].stable_id;
    REQUIRE(c->state().action_uses.size() == 1);
    CHECK(c->state().action_uses[0].spell_id == fire);
    advance_to(*c, g);
    const Command ai = next_command(*c, f);
    CHECK(ai.request.spell_id != sleep);
    if (ai.request.kind == ActionKind::CastSpell) CHECK(ai.request.spell_id == fire);
    auto played = cast_at(*c, g, f, sleep);
    REQUIRE_MESSAGE(played.ok, played.error);
    CHECK(rules5e::find_action_use(c->state(), g, fire)->expended);
    const Command after = next_command(*c, f);
    CHECK(after.request.spell_id != sleep);
}

TEST_CASE("shared recharge: the loader rejects a bad shares_recharge_with") {
    auto lib = sample_lib();
    auto err = lib.add(drake("t.old", pair_actions(), "monster@5"), "monster");
    REQUIRE(err);
    CHECK(err->find("shares_recharge_with needs a monster@7 file") != std::string::npos);
    CHECK_FALSE(lib.find("t.old"));

    Json missing = pair_actions();
    missing[0]["shares_recharge_with"] = "no_such";
    err = lib.add(drake("t.missing", missing), "monster");
    REQUIRE(err);
    CHECK(err->find("is not an action of this creature") != std::string::npos);

    Json mins = pair_actions();
    mins[0]["usage"]["min"] = 6;
    err = lib.add(drake("t.mins", mins), "monster");
    REQUIRE(err);
    CHECK(err->find("must have the same recharge") != std::string::npos);

    Json chain = Json::array({
        breath("sleep_breath", "Sleep Breath", "poison", 5, {{"shares_recharge_with", "slow_breath"}}),
        breath("slow_breath", "Slow Breath", "cold", 5, {{"shares_recharge_with", "fire_breath"}}),
        breath("fire_breath", "Fire Breath", "fire", 5),
    });
    err = lib.add(drake("t.chain", chain), "monster");
    REQUIRE(err);
    CHECK(err->find("is itself a follower") != std::string::npos);

    Json self = pair_actions();
    self[1]["shares_recharge_with"] = "fire_breath";
    err = lib.add(drake("t.self", self), "monster");
    REQUIRE(err);
    CHECK(err->find("is itself a follower") != std::string::npos);

    Json named = pair_actions();
    named[0]["shares_recharge_with"] = 5;
    err = lib.add(drake("t.num", named), "monster");
    REQUIRE(err);
    CHECK(err->find("must name an action") != std::string::npos);

    Json day = pair_actions();
    day[0]["usage"] = {{"kind", "per_day"}, {"uses", 1}};
    err = lib.add(drake("t.day", day), "monster");
    REQUIRE(err);
    CHECK(err->find("must have the same recharge") != std::string::npos);

    Json legend = drake("t.legend", pair_actions());
    legend["legendary_actions_per_round"] = 1;
    legend["legendary_actions"] = Json::array({{{"id", "puff"}, {"name", "Puff"}, {"description", "A breath."},
                                                 {"effect", {{"kind", "save_effect"}, {"shares_recharge_with", "fire_breath"}}}}});
    err = lib.add(legend, "monster");
    REQUIRE(err);
    CHECK(err->find("shares_recharge_with is an action key") != std::string::npos);

    Json two = Json::array({
        breath("sleep_breath", "Sleep Breath", "poison", 5, {{"shares_recharge_with", "fire_breath"}}),
        breath("slow_breath", "Slow Breath", "cold", 5, {{"shares_recharge_with", "fire_breath"}}),
        breath("fire_breath", "Fire Breath", "fire", 5),
    });
    REQUIRE_FALSE(lib.add(drake("t.two", two), "monster"));
    const uint32_t lead = rules5e::spell_id_of("t.two#fire_breath");
    int followers = 0;
    for (const auto& sa : lib.find("t.two")->save_actions) {
        if (!sa.recharge_follower) continue;
        ++followers;
        CHECK(sa.usage_key == lead);
    }
    CHECK(followers == 2);
}

TEST_CASE("shared recharge invariants: schema 14, wyrmling digest, pins, hash tags") {
    CHECK(kSimEventSchemaVersion == 14);
    {
        std::ifstream g(kRoot + "/scenarios/wyrmling_breath/golden.txt");
        REQUIRE(g.good());
        std::string all((std::istreambuf_iterator<char>(g)), std::istreambuf_iterator<char>());
        CHECK(all.find("digest e3a911c69efcd4bc") != std::string::npos);
    }
    std::ifstream combat(kRoot + "/engine/core/sim/src/combat.cpp");
    std::string src((std::istreambuf_iterator<char>(combat)), std::istreambuf_iterator<char>());
    CHECK(src.find("byte(0xEC)") != std::string::npos);   // creature lights claim 0xEC
    CHECK(src.find("byte(0xED)") != std::string::npos);   // §86 bonus Dash grant, folded only while held
    CHECK(src.find("byte(0xEE)") != std::string::npos);   // §87 blast direction, folded only while set
    std::ifstream pins(kRoot + "/engine/core/sim/tests/legendary_actions_tests.cpp");
    REQUIRE(pins.good());
    std::string pin_src((std::istreambuf_iterator<char>(pins)), std::istreambuf_iterator<char>());
    const std::string pin_suspended = std::string("0x40c5e7a2") + "531bae06";
    const std::string pin_plain = std::string("0x67bca967") + "7135717d";
    CHECK(pin_src.find(pin_suspended) != std::string::npos);
    CHECK(pin_src.find(pin_plain) != std::string::npos);
}
