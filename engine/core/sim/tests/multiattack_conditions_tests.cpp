// Phase 2.2: SRD 5.1 Multiattack conditions as rules legality (docs/CONTENT_CONVENTIONS.md section 81), on the pack
// stat blocks. grick: the beak only after a tentacles hit, at that creature. tyrannosaurus rex: bite and tail never at
// the same creature. chimera: Fire Breath, while charged, in place of the bite or the horns. wyvern: claws in place of
// one other attack, only while flying. nalfeshnee: Horror Nimbus first whenever it can be used. Each refused attack is
// also missing from legal_actions, and every fight replays to the same hashes.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::CombatantId;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kFighter = "srd51.character.fighter_1";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json monster(const char* file) { return load_json(std::string("content/packs/srd51.core/monsters/") + file + ".json"); }

ContentLibrary lib() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    Json tank = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    tank["hit_points"]["average"] = 300;   // nobody drops mid-test
    REQUIRE_FALSE(l.add(tank, "character"));
    return l;
}
std::optional<std::string> add_only(const Json& doc) {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    return l.add(doc, "monster");
}

int attack_of(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    FAIL("no attack " << id);
    return -1;
}
uint32_t save_of(const ContentLibrary& l, const char* monster_id, const char* action) {
    const auto* a = l.find(monster_id);
    REQUIRE(a);
    for (const auto& sa : a->save_actions)
        if (sa.id == action) return sa.spell_id;
    FAIL("no save action " << action);
    return 0;
}

struct Fight {
    ContentLibrary l = lib();
    world::Chunk ch{};
    ecs::Registry reg;
    std::optional<Combat> c;
    uint64_t seed = 1;
    CombatantId me = 0;
    std::vector<CombatantId> foes;
    Fight(const char* who, Vec2i at, const std::vector<Vec2i>& fighters, uint64_t s) : seed(s) {
        ch.coord = {5, 5, 0};
        ch.origin = world::Chunk::Origin::Handcrafted;
        ch.palette = {"", "floor"};
        for (auto& cell : ch.layers[0]) cell.tile = 1;
        ch.spawns.push_back({who, at, world::spawn_stable_id(ch.coord, 0), ""});
        for (std::size_t i = 0; i < fighters.size(); ++i)
            ch.spawns.push_back({kFighter, fighters[i], world::spawn_stable_id(ch.coord, uint32_t(i + 1)), ""});
        ch.content_hash = world::compute_content_hash(ch);
        c = Combat::create(reg, ch, l, seed);
        REQUIRE(c);
        me = ch.spawns[0].stable_id;
        for (std::size_t i = 1; i < ch.spawns.size(); ++i) foes.push_back(ch.spawns[i].stable_id);
        to_my_turn();
    }
    void to_my_turn() {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != me; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(c->submit(e).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == me);
    }
    void next_turn() {
        Command e;
        e.request = {me, ActionKind::EndTurn};
        REQUIRE(c->submit(e).ok);
        to_my_turn();
    }
    const rules5e::Combatant& self() const { return *rules5e::find(c->state(), me); }
    int idx(const char* id) const { return attack_of(self(), id); }
    // One attack; *hit is whether it hit. The result carries the refusal.
    SubmitResult attack(CombatantId target, int index, uint8_t multi, bool* hit = nullptr) {
        Command cmd;
        cmd.request = {me, ActionKind::Attack, target, uint8_t(index)};
        cmd.request.multiattack = multi;
        cmd.request.target_within_5ft = true;
        const auto before = c->events().size();
        auto res = c->submit(cmd);
        if (res.ok && res.status == StepStatus::NeedsDecision) res = c->settle(nullptr);
        if (hit) {
            *hit = false;
            for (std::size_t i = before; i < c->events().size(); ++i) {
                const auto& ev = c->events()[i];
                if (ev.kind == SimEvent::Kind::Rules && ev.rules.kind == rules5e::EventKind::AttackResolved && ev.rules.actor == me &&
                    (ev.rules.c & 1))
                    *hit = true;
            }
        }
        return res;
    }
    SubmitResult cast_area(uint32_t spell, Vec2i aim) {
        const auto* def = c->spell_def(spell);
        REQUIRE(def);
        const auto hit = c->area_targets(me, *def, aim);
        REQUIRE_FALSE(hit.empty());
        Command cast;
        cast.request = {me, ActionKind::CastSpell, hit[0]};
        cast.request.spell_id = spell;
        cast.aim = true;
        cast.to = aim;
        auto res = c->submit(cast);
        if (res.ok && res.status == StepStatus::NeedsDecision) res = c->settle(nullptr);
        return res;
    }
    SubmitResult rise(int16_t ft) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = c->pos(me);
        s.request.alt_to = ft;
        return c->submit(s);
    }
    // legal_actions lists Attack (attack_index, target) with multiattack == multi (any when multi is 255).
    bool offered(int index, CombatantId target, uint8_t multi = 255) const {
        for (const auto& q : c->legal_actions())
            if (q.kind == ActionKind::Attack && q.attack_index == uint8_t(index) && q.target == target && q.special == 0 &&
                !q.as_bonus_action && (multi == 255 || q.multiattack == multi))
                return true;
        return false;
    }
    bool lead_expended(uint32_t spell) const {
        const auto* u = rules5e::find_action_use(c->state(), me, spell);
        return u && u->expended;
    }
    void same_replay() const {
        ecs::Registry r2;
        std::string err;
        auto again = replay(r2, ch, l, seed, c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
    }
};
bool has(const SubmitResult& r, const char* text) { return !r.ok && r.error.find(text) != std::string::npos; }
}  // namespace

TEST_CASE("Phase 2.2 content: the five stat blocks compile their Multiattack conditions") {
    auto l = lib();
    const auto& grick = l.find("srd51.monster.grick")->base;
    REQUIRE(grick.multiattacks.size() == 1);
    CHECK(grick.multiattacks[0].hit_gate == 0b10u);   // the beak, second
    CHECK_FALSE(grick.multiattacks[0].distinct_targets);
    const auto& rex = l.find("srd51.monster.tyrannosaurus_rex")->base;
    REQUIRE(rex.multiattacks.size() == 1);
    CHECK(rex.multiattacks[0].distinct_targets);
    CHECK(rex.multiattacks[0].hit_gate == 0u);
    const auto& wyv = l.find("srd51.monster.wyvern")->base;
    REQUIRE(wyv.multiattacks.size() == 1);
    CHECK(wyv.multiattacks[0].one_alternate);
    REQUIRE(wyv.multiattacks[0].alternates.size() == 2);   // claws for the bite or for the stinger
    for (const auto& alt : wyv.multiattacks[0].alternates) {
        CHECK(alt.while_flying);
        CHECK(alt.instead == uint8_t(attack_of(wyv, "claws")));
    }
    const auto& chim = l.find("srd51.monster.chimera")->base;
    REQUIRE(chim.multiattacks.size() == 2);   // the plain option and the Fire Breath copy
    CHECK(chim.multiattacks[0].after_action == 0);
    CHECK(chim.multiattacks[0].alternates.empty());
    CHECK(chim.multiattacks[1].after_action == save_of(l, "srd51.monster.chimera", "fire_breath"));
    CHECK(std::vector<uint8_t>(chim.multiattacks[1].attacks.begin(), chim.multiattacks[1].attacks.end()) ==
          std::vector<uint8_t>{uint8_t(attack_of(chim, "horns")), uint8_t(attack_of(chim, "claws"))});
    REQUIRE(chim.multiattacks[1].alternates.size() == 1);
    CHECK(chim.multiattacks[1].alternates[0].slot == uint8_t(attack_of(chim, "horns")));
    CHECK(chim.multiattacks[1].alternates[0].instead == uint8_t(attack_of(chim, "bite")));
    CHECK_FALSE(chim.multiattacks[1].alternates[0].while_flying);
    const auto& nalf = l.find("srd51.monster.nalfeshnee")->base;
    REQUIRE(nalf.multiattacks.size() == 2);
    CHECK(nalf.multiattacks[0].lead_required == save_of(l, "srd51.monster.nalfeshnee", "horror_nimbus"));
    CHECK(nalf.multiattacks[1].lead_required == 0);
    CHECK(nalf.multiattacks[1].after_action == save_of(l, "srd51.monster.nalfeshnee", "horror_nimbus"));
}

TEST_CASE("Phase 2.2 loader: a dishonest condition is a load error") {
    auto first = monster("grick");
    first["id"] = "t.grick_first";
    first["traits"][2]["effect"]["options"][0]["after_hit_same_target"] = Json::array({"tentacles"});
    auto e = add_only(first);
    REQUIRE(e);
    CHECK(e->find("after_hit_same_target can't gate the first attack") != std::string::npos);

    auto stray = monster("grick");
    stray["id"] = "t.grick_stray";
    stray["traits"][2]["effect"]["options"][0]["after_hit_same_target"] = Json::array({"claws"});
    e = add_only(stray);
    REQUIRE(e);
    CHECK(e->find("after_hit_same_target names no attack of this option") != std::string::npos);

    auto swim = monster("wyvern");
    swim["id"] = "t.wyvern_swim";
    for (auto& t : swim["traits"])
        if (t["id"] == "multiattack") t["effect"]["options"][0]["in_place_of_one"]["while"] = "swimming";
    e = add_only(swim);
    REQUIRE(e);
    CHECK(e->find("in_place_of_one while must be flying") != std::string::npos);

    auto inside = monster("wyvern");
    inside["id"] = "t.wyvern_inside";
    for (auto& t : inside["traits"])
        if (t["id"] == "multiattack") t["effect"]["options"][0]["in_place_of_one"]["attack"] = "bite";
    e = add_only(inside);
    REQUIRE(e);
    CHECK(e->find("in_place_of_one names an attack of this option") != std::string::npos);

    auto leadless = monster("tyrannosaurus_rex");
    leadless["id"] = "t.rex_leadless";
    leadless["traits"][0]["effect"]["options"][0]["lead_required"] = true;
    e = add_only(leadless);
    REQUIRE(e);
    CHECK(e->find("need a lead_action") != std::string::npos);

    auto one = monster("chimera");
    one["id"] = "t.chimera_one";
    for (auto& t : one["traits"])
        if (t["id"] == "multiattack") t["effect"]["options"][0]["lead_in_place_of"] = Json::array({"bite", "bite"});
    e = add_only(one);
    REQUIRE(e);
    CHECK(e->find("lead_in_place_of names two different attacks") != std::string::npos);

    auto lone = monster("tyrannosaurus_rex");
    lone["id"] = "t.rex_lone";
    lone["traits"][0]["effect"]["options"][0]["attacks"] = Json::array({"bite"});
    e = add_only(lone);
    REQUIRE(e);
    CHECK(e->find("distinct_targets needs 2..8 attacks") != std::string::npos);
}

TEST_CASE("Phase 2.2 grick: the beak only after a tentacles hit, and only at that creature") {
    bool saw_hit = false, saw_miss = false;
    for (uint64_t seed = 1; seed < 80 && !(saw_hit && saw_miss); ++seed) {
        Fight f("srd51.monster.grick", {6, 5}, {{5, 5}, {7, 5}}, seed);
        const int tent = f.idx("tentacles"), beak = f.idx("beak");
        const CombatantId a = f.foes[0], b = f.foes[1];
        CHECK(has(f.attack(a, beak, 1), "attack out of multiattack sequence"));   // the beak never opens
        bool hit = false;
        REQUIRE(f.attack(a, tent, 1, &hit).ok);
        if (hit) {
            if (saw_hit) continue;
            saw_hit = true;
            CHECK(f.offered(beak, a));
            CHECK_FALSE(f.offered(beak, b));
            CHECK(has(f.attack(b, beak, 0), "only after the previous attack hits, and only against that target"));
            CHECK(f.attack(a, beak, 0).ok);
        } else {
            if (saw_miss) continue;
            saw_miss = true;
            CHECK_FALSE(f.offered(beak, a));
            CHECK_FALSE(f.offered(beak, b));
            CHECK(has(f.attack(a, beak, 0), "only after the previous attack hits, and only against that target"));
            CHECK(has(f.attack(b, beak, 0), "only after the previous attack hits, and only against that target"));
            // the built-in policy stops the sequence instead of sending the refused beak
            CHECK(next_command(*f.c, a).request.kind == ActionKind::EndTurn);
        }
        f.same_replay();
    }
    CHECK(saw_hit);
    CHECK(saw_miss);
}

TEST_CASE("Phase 2.2 tyrannosaurus rex: the bite and the tail can't be made against the same target") {
    for (uint64_t seed = 1; seed < 4; ++seed) {
        Fight f("srd51.monster.tyrannosaurus_rex", {6, 5}, {{5, 5}, {5, 6}}, seed);
        const int bite = f.idx("bite"), tail = f.idx("tail");
        const CombatantId a = f.foes[0], b = f.foes[1];
        REQUIRE(f.attack(a, bite, 1).ok);
        CHECK_FALSE(f.offered(tail, a));
        CHECK(f.offered(tail, b));
        CHECK(has(f.attack(a, tail, 0), "these attacks can't be made against the same target"));
        // the built-in policy turns the tail on the other fighter
        const Command ai = next_command(*f.c, a);
        CHECK(ai.request.kind == ActionKind::Attack);
        CHECK(ai.request.target == b);
        CHECK(ai.request.attack_index == uint8_t(tail));
        CHECK(f.attack(b, tail, 0).ok);
        f.same_replay();
        // next turn, the other way round (a bite that grappled the first fighter can only bite it again)
        f.next_turn();
        const bool held = rules5e::find(f.c->state(), a)->has(rules5e::Condition::Grappled);
        const CombatantId bitten = held ? a : b, other = held ? b : a;
        REQUIRE(f.attack(bitten, bite, 1).ok);
        CHECK(has(f.attack(bitten, tail, 0), "these attacks can't be made against the same target"));
        CHECK(f.attack(other, tail, 0).ok);
        f.same_replay();
    }
    // one fighter: the tail has no legal target after the bite, and the policy ends the turn
    Fight f("srd51.monster.tyrannosaurus_rex", {6, 5}, {{5, 5}}, 2);
    REQUIRE(f.attack(f.foes[0], f.idx("bite"), 1).ok);
    CHECK(next_command(*f.c, f.foes[0]).request.kind == ActionKind::EndTurn);
    f.same_replay();
}

TEST_CASE("Phase 2.2 chimera: Fire Breath in place of the bite or the horns, only when charged") {
    bool saw_uncharged = false;
    for (uint64_t seed = 1; seed < 40; ++seed) {
        Fight f("srd51.monster.chimera", {6, 5}, {{5, 5}, {5, 6}}, seed);
        const int bite = f.idx("bite"), horns = f.idx("horns"), claws = f.idx("claws");
        const uint32_t breath = save_of(f.l, "srd51.monster.chimera", "fire_breath");
        const CombatantId a = f.foes[0];
        REQUIRE_FALSE(f.lead_expended(breath));
        REQUIRE(f.cast_area(breath, f.c->pos(a)).ok);   // the breath fills the bite or the horns slot
        CHECK(f.offered(horns, a));
        CHECK(f.offered(bite, a));
        CHECK_FALSE(f.offered(claws, a));
        CHECK(has(f.attack(a, claws, 0), "attack out of multiattack sequence"));
        const bool bite_first = seed % 2 == 0;   // either one of them, never both
        REQUIRE(f.attack(a, bite_first ? bite : horns, 0).ok);
        CHECK(has(f.attack(a, bite_first ? horns : bite, 0), "attack out of multiattack sequence"));
        CHECK(f.attack(a, claws, 0).ok);
        CHECK_FALSE(f.attack(a, horns, 0).ok);   // three uses: breath and two attacks
        f.same_replay();
        f.next_turn();
        if (!f.lead_expended(breath)) continue;   // recharged on 5-6
        saw_uncharged = true;
        const auto* def = f.c->spell_def(breath);
        REQUIRE(def);
        CHECK(has(f.cast_area(breath, f.c->pos(a)), "action has not recharged"));
        CHECK(f.attack(a, bite, 1).ok);   // the plain bite, horns, claws
        CHECK(f.attack(a, horns, 0).ok);
        CHECK(f.attack(a, claws, 0).ok);
        f.same_replay();
        break;
    }
    CHECK(saw_uncharged);
}

TEST_CASE("Phase 2.2 wyvern: claws in place of one other attack, only while flying") {
    Fight f("srd51.monster.wyvern", {6, 5}, {{5, 5}}, 3);
    const int bite = f.idx("bite"), claws = f.idx("claws"), stinger = f.idx("stinger");
    const CombatantId a = f.foes[0];
    CHECK_FALSE(f.offered(claws, a, 1));   // on the ground
    CHECK(has(f.attack(a, claws, 1), "that attack replaces another only while flying"));
    REQUIRE(f.attack(a, bite, 1).ok);
    CHECK_FALSE(f.offered(claws, a, 1));
    CHECK(has(f.attack(a, claws, 0), "that attack replaces another only while flying"));
    CHECK(f.attack(a, stinger, 0).ok);
    f.next_turn();
    REQUIRE(f.rise(5).ok);
    REQUIRE(f.self().alt_ft == 5);
    // aloft: claws for the bite, then the stinger
    CHECK(f.offered(claws, a, 1));
    REQUIRE(f.attack(a, claws, 1).ok);
    CHECK_FALSE(f.offered(claws, a));   // only one replaced
    CHECK(has(f.attack(a, claws, 0), "only one attack can be replaced"));
    CHECK(f.attack(a, stinger, 0).ok);
    f.next_turn();
    REQUIRE(f.self().alt_ft == 5);
    // aloft: the bite, then claws for the stinger
    REQUIRE(f.attack(a, bite, 1).ok);
    CHECK(f.offered(claws, a));
    CHECK(f.attack(a, claws, 0).ok);
    CHECK_FALSE(f.attack(a, stinger, 0).ok);   // two attacks in all
    f.same_replay();
}

TEST_CASE("Phase 2.2 nalfeshnee: Horror Nimbus first whenever it can be used") {
    bool saw_spent = false;
    for (uint64_t seed = 1; seed < 40 && !saw_spent; ++seed) {
        Fight f("srd51.monster.nalfeshnee", {6, 5}, {{5, 5}}, seed);
        const int bite = f.idx("bite"), claw = f.idx("claw");
        const uint32_t nimbus = save_of(f.l, "srd51.monster.nalfeshnee", "horror_nimbus");
        const CombatantId a = f.foes[0];
        REQUIRE_FALSE(f.lead_expended(nimbus));
        CHECK_FALSE(f.offered(bite, a, 1));
        CHECK(has(f.attack(a, bite, 1), "its lead action comes first while it can be used"));
        // the built-in policy uses Horror Nimbus, even with one hostile in reach
        const Command ai = next_command(*f.c, a);
        CHECK(ai.request.kind == ActionKind::CastSpell);
        CHECK(ai.request.spell_id == nimbus);
        REQUIRE(f.cast_area(nimbus, f.c->pos(a)).ok);
        CHECK(f.lead_expended(nimbus));
        CHECK(f.attack(a, bite, 0).ok);
        CHECK(f.attack(a, claw, 0).ok);
        CHECK(f.attack(a, claw, 0).ok);
        f.same_replay();
        f.next_turn();
        if (!f.lead_expended(nimbus)) continue;   // recharged on 5-6
        saw_spent = true;
        CHECK(f.offered(bite, a, 1));   // it can't use Horror Nimbus: the plain option
        CHECK(f.attack(a, bite, 1).ok);
        CHECK(f.attack(a, claw, 0).ok);
        CHECK(f.attack(a, claw, 0).ok);
        f.same_replay();
    }
    CHECK(saw_spent);
}
