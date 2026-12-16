// Parry (CONTENT_CONVENTIONS §80). SRD 5.1: the creature adds N to its AC against one melee attack that
// would hit it, if it can see the attacker and is wielding a melee weapon. One reaction per round.
// The bonus is that attack only (not reaction_ac_bonus). BeingHit Auto spends it only when N would
// turn the hit into a miss. No new EventKind, ActionKind, hash tag, or fold.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/events.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::EventKind;
using rules5e::ReactionEffectKind;
using rules5e::ReactionPolicy;
using rules5e::ReactionTrigger;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json parry_reaction(int bonus) {
    return {{"id", "parry"},
            {"name", "Parry"},
            {"description", "Parry."},
            {"window", {{"kind", "being_hit"}, {"melee_only", true}, {"requires_sight", true}}},
            {"effect", {{"kind", "ac_bonus"}, {"bonus", bonus}}}};
}

Json weapon_attack(const char* id, const char* kind, int to_hit) {
    Json act = {{"id", id},
                {"name", id},
                {"kind", kind},
                {"weapon", "srd51.item.scimitar"},
                {"to_hit", to_hit},
                {"targets", 1},
                {"damage", Json::array({{{"dice", "1d4"}, {"type", "slashing"}}})}};
    if (std::string(kind) == "ranged_weapon_attack") act["range"] = Json::array({80, 320});
    else act["reach"] = 5;
    return act;
}

Json monster(const std::string& id, int ac, int hp, std::vector<Json> actions, std::vector<Json> reactions,
             std::vector<Json> traits = {}) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    m["armor_class"]["value"] = ac;
    m["hit_points"]["average"] = hp;
    m["actions"] = Json::array();
    for (const Json& a : actions) m["actions"].push_back(a);
    m["reactions"] = Json::array();
    for (const Json& r : reactions) m["reactions"].push_back(r);
    m["traits"] = Json::array();
    int i = 0;
    for (const Json& t : traits)
        m["traits"].push_back({{"id", "t" + std::to_string(i++)}, {"name", "T"}, {"description", "x"}, {"effect", t}});
    return m;
}

world::Chunk arena(std::vector<std::pair<std::string, Vec2i>> spawns) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)),
                            std::string("{\"team\":\"") + (i == 0 ? "a" : "b") + "\"}"});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Resolved {
    int natural = -1;
    int total = -1;
    bool hit = false;
    int count = 0;
};

Resolved attacks_of(const Combat& c, CombatantId actor) {
    Resolved out;
    for (const auto& e : c.events()) {
        if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::AttackResolved || e.rules.actor != actor) continue;
        out.natural = e.rules.a;
        out.total = e.rules.b;
        out.hit = (e.rules.c & 1) != 0;
        ++out.count;
    }
    return out;
}

int count_kind(const Combat& c, EventKind kind, CombatantId actor) {
    int n = 0;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == kind && e.rules.actor == actor) ++n;
    return n;
}

void to_actor(Combat& c, CombatantId who) {
    for (int i = 0; i < 8 && rules5e::current_actor(c.state()) != who; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(c.submit(e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == who);
}

int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}

ContentLibrary fight_lib() {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json two = {{"kind", "multiattack"}, {"options", Json::array({{{"id", "two"}, {"attacks", Json::array({"hack", "hack"})}}})}};
    REQUIRE_FALSE(lib.add(monster("t.striker", 10, 40, {weapon_attack("hack", "melee_weapon_attack", 0),
                                                        weapon_attack("bow", "ranged_weapon_attack", 0)},
                                  {}, {two}),
                          "monster"));
    REQUIRE_FALSE(lib.add(monster("t.parry", 10, 40, {weapon_attack("blade", "melee_weapon_attack", 4)}, {parry_reaction(2)}),
                          "monster"));
    return lib;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk ch;
    std::optional<Combat> c;
    CombatantId striker = 0, parry = 0;
    Fight(const ContentLibrary& lib, uint64_t seed, int gap) : ch(arena({{"t.striker", {5, 5}}, {"t.parry", {5 + gap, 5}}})) {
        c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        striker = ch.spawns[0].stable_id;
        parry = ch.spawns[1].stable_id;
    }
};

bool flips(const Resolved& r, int bonus) { return r.natural >= 2 && r.natural <= 19 && r.total >= 10 && r.total < 10 + bonus; }
}  // namespace

TEST_CASE("parry content: the six SRD rows compile as SelfAc with their own bonus") {
    ContentLibrary pack;
    const auto dir = std::filesystem::path(ENGINE_SOURCE_ROOT) / "content/packs/srd51.core";
    REQUIRE(pack.load_pack(dir.string()).empty());
    const struct { const char* id; int bonus; } rows[] = {
        {"srd51.monster.noble", 2},
        {"srd51.monster.bandit_captain", 2},
        {"srd51.monster.knight", 2},
        {"srd51.monster.gladiator", 3},
        {"srd51.monster.erinyes", 4},
        {"srd51.monster.marilith", 5},
    };
    for (const auto& row : rows) {
        CAPTURE(row.id);
        const Archetype* a = pack.find(row.id);
        REQUIRE(a);
        const rules5e::Reaction* parry = nullptr;
        for (const auto& rx : a->base.reactions)
            if (rx.kind == ReactionEffectKind::SelfAc) parry = &rx;
        REQUIRE(parry);
        CHECK(parry->window == ReactionTrigger::BeingHit);
        CHECK(parry->melee_only);
        CHECK(parry->requires_sight);
        CHECK(parry->ac_bonus == row.bonus);
        CHECK(parry->id == rules5e::spell_id_of(std::string(row.id) + "#parry"));
        CHECK(a->base.reaction_policy[std::size_t(ReactionTrigger::BeingHit)] == ReactionPolicy::Auto);
        bool wields = false;
        for (const auto& at : a->base.attacks)
            if (!at.ranged && at.weapon_dice_base > 0) wields = true;
        CHECK(wields);
        for (const auto& u : a->unsupported_features) CHECK(u.find("parry") == std::string::npos);
    }
    CHECK(uint8_t(ReactionEffectKind::WearerAc) == 5);
    CHECK(uint8_t(ReactionEffectKind::SelfAc) == 6);
    CHECK(kSimEventSchemaVersion == 14);
    std::ifstream src(kRoot + "/engine/core/sim/src/combat.cpp");
    REQUIRE(src.good());
    std::string all((std::istreambuf_iterator<char>(src)), std::istreambuf_iterator<char>());
    CHECK(all.find("byte(0xEC)") == std::string::npos);
}

TEST_CASE("parry fight: a would-hit becomes a miss, and a bonus that cannot flip is not spent") {
    auto lib = fight_lib();
    const int hack = attack_index(lib.find("t.striker")->base, "hack");
    REQUIRE(hack >= 0);
    bool flipped = false, kept = false;
    uint64_t flip_seed = 0;
    for (uint64_t seed = 1; seed < 400 && (!flipped || !kept); ++seed) {
        Fight f(lib, seed, 1);
        to_actor(*f.c, f.striker);
        Command cmd;
        cmd.request = {f.striker, ActionKind::Attack, f.parry, uint8_t(hack)};
        auto r = f.c->submit(cmd);
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK_FALSE(r.needs);   // BeingHit Auto does not pause
        const Resolved hit = attacks_of(*f.c, f.striker);
        if (hit.count != 1) continue;
        const auto* who = rules5e::find(f.c->state(), f.parry);
        REQUIRE(who);
        CHECK(who->reaction_ac_bonus == 0);   // not the Shield spell
        if (flips(hit, 2)) {
            CHECK_FALSE(hit.hit);
            CHECK(who->reaction_used);
            CHECK(who->hp == 40);
            CHECK(count_kind(*f.c, EventKind::ReactionTaken, f.parry) == 1);
            CHECK(count_kind(*f.c, EventKind::AcBonus, f.parry) == 0);
            if (!flipped) {
                flipped = true;
                flip_seed = seed;
                ecs::Registry reg;
                std::string err;
                auto again = replay(reg, f.ch, lib, seed, f.c->log(), &err);
                REQUIRE_MESSAGE(again, err);
                CHECK(again->hash() == f.c->hash());
                CHECK(again->log_hash() == f.c->log_hash());
            }
        } else if (hit.natural >= 2 && hit.natural <= 19 && hit.total >= 12) {
            CHECK(hit.hit);
            CHECK_FALSE(who->reaction_used);
            CHECK(count_kind(*f.c, EventKind::ReactionTaken, f.parry) == 0);
            kept = true;
        }
    }
    CHECK(flipped);
    CHECK(kept);
    CHECK(flip_seed != 0);
}

TEST_CASE("parry fight: blinded, unseen, disarmed, and ranged do not spend it") {
    auto lib = fight_lib();
    const int hack = attack_index(lib.find("t.striker")->base, "hack");
    const int bow = attack_index(lib.find("t.striker")->base, "bow");
    REQUIRE(hack >= 0);
    REQUIRE(bow >= 0);

    auto swing = [&](Fight& f, int index) {
        to_actor(*f.c, f.striker);
        Command cmd;
        cmd.request = {f.striker, ActionKind::Attack, f.parry, uint8_t(index)};
        auto r = f.c->submit(cmd);
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK_FALSE(r.needs);
        return attacks_of(*f.c, f.striker);
    };

    bool blind = false, unseen = false, disarmed = false, ranged = false;
    for (uint64_t seed = 1; seed < 400 && (!blind || !unseen || !disarmed || !ranged); ++seed) {
        if (!blind) {
            Fight f(lib, seed, 1);
            rules5e::add_condition(*const_cast<rules5e::Combatant*>(rules5e::find(f.c->state(), f.parry)), Condition::Blinded);
            const Resolved hit = swing(f, hack);
            if (flips(hit, 2)) {
                CHECK(hit.hit);
                CHECK_FALSE(rules5e::find(f.c->state(), f.parry)->reaction_used);
                CHECK(count_kind(*f.c, EventKind::ReactionTaken, f.parry) == 0);
                blind = true;
            }
        }
        if (!unseen) {
            Fight f(lib, seed, 1);
            rules5e::add_condition(*const_cast<rules5e::Combatant*>(rules5e::find(f.c->state(), f.striker)), Condition::Invisible);
            const Resolved hit = swing(f, hack);
            if (flips(hit, 2)) {
                CHECK(hit.hit);
                CHECK_FALSE(rules5e::find(f.c->state(), f.parry)->reaction_used);
                unseen = true;
            }
        }
        if (!disarmed) {
            Fight f(lib, seed, 1);
            auto* who = const_cast<rules5e::Combatant*>(rules5e::find(f.c->state(), f.parry));
            for (auto& at : who->attacks) at.weapon_dice_base = 0;
            const Resolved hit = swing(f, hack);
            if (flips(hit, 2)) {
                CHECK(hit.hit);
                CHECK_FALSE(who->reaction_used);
                disarmed = true;
            }
        }
        if (!ranged) {
            Fight f(lib, seed, 6);   // 30 ft: in the bow's normal range, not within 5 ft
            const Resolved hit = swing(f, bow);
            if (flips(hit, 2)) {
                CHECK(hit.hit);
                CHECK_FALSE(rules5e::find(f.c->state(), f.parry)->reaction_used);
                CHECK(count_kind(*f.c, EventKind::ReactionTaken, f.parry) == 0);
                ranged = true;
            }
        }
    }
    CHECK(blind);
    CHECK(unseen);
    CHECK(disarmed);
    CHECK(ranged);
}

TEST_CASE("parry fight: one reaction per round, then it is free again on the parrier's turn") {
    auto lib = fight_lib();
    const int hack = attack_index(lib.find("t.striker")->base, "hack");
    REQUIRE(hack >= 0);
    bool found = false;
    for (uint64_t seed = 1; seed < 800 && !found; ++seed) {
        Fight f(lib, seed, 1);
        to_actor(*f.c, f.striker);
        Command first;
        first.request = {f.striker, ActionKind::Attack, f.parry, uint8_t(hack)};
        first.request.multiattack = 1;
        auto a = f.c->submit(first);
        REQUIRE_MESSAGE(a.ok, a.error);
        Resolved one = attacks_of(*f.c, f.striker);
        if (!flips(one, 2) || one.hit) continue;
        Command second;
        second.request = {f.striker, ActionKind::Attack, f.parry, uint8_t(hack)};
        auto b = f.c->submit(second);
        REQUIRE_MESSAGE(b.ok, b.error);
        Resolved both = attacks_of(*f.c, f.striker);
        if (both.count != 2) continue;
        Resolved second_only;
        int seen = 0;
        for (const auto& e : f.c->events()) {
            if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::AttackResolved || e.rules.actor != f.striker) continue;
            if (++seen == 2) {
                second_only.natural = e.rules.a;
                second_only.total = e.rules.b;
                second_only.hit = (e.rules.c & 1) != 0;
            }
        }
        if (!flips(second_only, 2)) continue;
        CHECK(second_only.hit);   // the reaction is already spent, so the second attack lands
        CHECK(count_kind(*f.c, EventKind::ReactionTaken, f.parry) == 1);
        CHECK(rules5e::find(f.c->state(), f.parry)->reaction_used);
        Command end;
        end.request = {f.striker, ActionKind::EndTurn};
        REQUIRE(f.c->submit(end).ok);
        to_actor(*f.c, f.parry);
        CHECK_FALSE(rules5e::find(f.c->state(), f.parry)->reaction_used);
        ecs::Registry reg;
        std::string err;
        auto again = replay(reg, f.ch, lib, seed, f.c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == f.c->hash());
        CHECK(again->log_hash() == f.c->log_hash());
        found = true;
    }
    CHECK(found);
}
