// Batch MISC: SRD 5.1 warhorse skeleton, ogre zombie, homunculus and assassin (content only). The warhorse skeleton is
// hooves only (AC 13 barding scraps via ac_adjust, as skeleton). The ogre zombie's Undead Fortitude is the zombie's
// on_event drop_to_zero set_hp trait. The homunculus bite is a save_condition rider (Con DC 10, poisoned 1 minute); its
// fail-by-5 clause and Telepathic Bond are description only. The assassin has Evasion (evasion kind), the spy's Sneak
// Attack (4d6), and Con DC 15 poison riders on both weapons; Assassinate is description only (no monster key).
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::DamageType;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kSkel = "srd51.monster.warhorse_skeleton";
const char* kOgreZ = "srd51.monster.ogre_zombie";
const char* kHomun = "srd51.monster.homunculus";
const char* kAssassin = "srd51.monster.assassin";
const char* kVictim = "t.misc.victim";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json victim() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = kVictim;
    m["hit_points"]["average"] = 400;   // survives any one MISC hit
    m.erase("behavior");
    return m;
}
ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    if (auto e = l.add(victim(), "monster", "", 5)) FAIL(*e);
    return l;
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
void end_turn(Combat& c) {
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    REQUIRE(c.submit(e).ok);
}
void to_actor(Combat& c, CombatantId who) {
    for (int i = 0; i < 8 && rules5e::current_actor(c.state()) != who; ++i) end_turn(c);
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}
bool last_attack_hit(const Combat& c) {
    int flags = -1;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::AttackResolved) flags = e.rules.c;
    return flags >= 0 && (flags & 1) != 0;
}
// One attack by `who` (spawn 0 at `at`) on the victim (spawn 1 at `prey`). Seeds 1..20 until the attack hits and
// `check(combat, who, prey)` returns true. Returns whether that happened.
template <class F>
bool hit_until(const ContentLibrary& lib, const char* id, Vec2i at, Vec2i prey, const char* attack, F check) {
    for (uint64_t seed = 1; seed <= 20; ++seed) {
        auto ch = arena({{id, at}, {kVictim, prey}});
        ch.spawns[1].overrides_json = R"({"team":"party"})";
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const CombatantId who = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, who);
        const int i = attack_index(*rules5e::find(c->state(), who), attack);
        REQUIRE(i >= 0);
        Command cmd;
        cmd.request = {who, ActionKind::Attack, target, uint8_t(i)};
        const auto res = c->submit(cmd);
        REQUIRE_MESSAGE(res.ok, res.error);
        if (last_attack_hit(*c) && check(*c, who, target)) return true;
    }
    return false;
}

struct Want { const char* id; int to_hit; int reach; bool ranged; int count; int sides; int bonus; DamageType type; };
void check_attack(const rules5e::Combatant& c, const Want& w) {
    const int i = attack_index(c, w.id);
    CAPTURE(w.id);
    REQUIRE(i >= 0);
    const auto& a = c.attacks[std::size_t(i)];
    CHECK(a.to_hit == w.to_hit);
    if (!w.ranged) CHECK(a.reach_or_range_ft == w.reach);
    CHECK(a.ranged == w.ranged);
    CHECK(a.damage.count == w.count);
    CHECK(a.damage.sides == w.sides);
    CHECK(a.damage.bonus == w.bonus);
    CHECK(a.type == w.type);
    CHECK(a.extra_damage.empty());
}
std::vector<uint8_t> option(const rules5e::Combatant& c, std::size_t i) {
    return std::vector<uint8_t>(c.multiattacks[i].attacks.begin(), c.multiattacks[i].attacks.end());
}
}  // namespace

TEST_CASE("MISC warhorse skeleton: hooves only, barding scraps AC 13, skeleton defenses") {
    auto lib = library();
    const auto* a = lib.find(kSkel);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 13);
    CHECK(c.hp_max == 22);
    CHECK(c.speed_ft == 60);
    CHECK(c.darkvision_ft == 60);
    CHECK(c.vulnerabilities == rules5e::bit(DamageType::Bludgeoning));
    CHECK(c.immunities == rules5e::bit(DamageType::Poison));
    CHECK(c.attacks.size() == 1);
    check_attack(c, {"hooves", 6, 5, false, 2, 6, 4, DamageType::Bludgeoning});
    CHECK(c.triggers.empty());   // no Trampling Charge in the print
    CHECK(c.multiattacks.empty());
    CHECK(a->unsupported_features.empty());
}

TEST_CASE("MISC ogre zombie: Large morningstar 2d8 and the zombie's Undead Fortitude") {
    auto lib = library();
    const auto* a = lib.find(kOgreZ);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 8);
    CHECK(c.hp_max == 85);
    CHECK(c.speed_ft == 30);
    CHECK(c.immunities == rules5e::bit(DamageType::Poison));
    check_attack(c, {"morningstar", 6, 5, false, 2, 8, 4, DamageType::Bludgeoning});
    REQUIRE(c.triggers.size() == 1);
    const auto& t = c.triggers[0];
    CHECK(t.on == rules5e::TriggerOn::DropToZero);
    REQUIRE(t.when.size() == 3);
    CHECK(t.when[0].kind == rules5e::PredicateKind::DamageTypeNot);
    CHECK(t.when[0].mask == rules5e::bit(DamageType::Radiant));
    CHECK(t.when[1].kind == rules5e::PredicateKind::NotCrit);
    CHECK(t.when[2].kind == rules5e::PredicateKind::Save);
    CHECK(t.when[2].a == int16_t(rules5e::Ability::Con));
    CHECK(t.when[2].b == 5);
    CHECK((t.when[2].mask & 1u) == 1u);   // DC = 5 + damage taken
    REQUIRE(t.effects.size() == 1);
    CHECK(t.effects[0].kind == rules5e::RiderKind::SetHp);
    CHECK(t.effects[0].value == 1);
    // same compiled trigger as the zombie
    const auto* z = lib.find("srd51.monster.zombie");
    REQUIRE(z);
    REQUIRE(z->base.triggers.size() == 1);
    CHECK(z->base.triggers[0].when.size() == t.when.size());
    CHECK(a->unsupported_features.empty());
}

TEST_CASE("MISC homunculus: flat 1 bite with a Con DC 10 one-minute poison rider, no unconscious, no telepathy row") {
    auto lib = library();
    const auto* a = lib.find(kHomun);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Tiny);
    CHECK(c.ac == 13);
    CHECK(c.hp_max == 5);
    CHECK(c.speed_ft == 20);
    CHECK(c.fly_ft == 40);
    CHECK(c.immunities == rules5e::bit(DamageType::Poison));
    check_attack(c, {"bite", 4, 5, false, 0, 0, 1, DamageType::Piercing});
    REQUIRE(a->trigger_spell_ids.size() == 1);
    const auto* d = lib.spells()->find(a->trigger_spell_ids[0]);
    REQUIRE(d);
    CHECK(d->save_ability == rules5e::Ability::Con);
    CHECK(d->fixed_dc == 10);
    CHECK(d->condition == Condition::Poisoned);
    CHECK(d->expiry == uint8_t(rules5e::Expiry::Rounds));
    CHECK(d->duration_rounds == 10);
    CHECK(d->extra_effects.empty());   // the fail-by-5 unconscious clause is description only
    CHECK(a->unsupported_features == std::vector<std::string>{"telepathic_bond (no effect)"});   // description only
    // a bitten goblin that fails is poisoned and stays conscious, whatever the margin
    CHECK(hit_until(lib, kHomun, {4, 4}, {5, 4}, "bite", [](Combat& cb, CombatantId, CombatantId v) {
        const auto* prey = rules5e::find(cb.state(), v);
        if (!prey->has(Condition::Poisoned)) return false;
        CHECK_FALSE(prey->has(Condition::Unconscious));
        CHECK(prey->hp == 399);
        return true;
    }));
}

TEST_CASE("MISC assassin: Evasion, 4d6 Sneak Attack, two shortswords, Con DC 15 poison on both weapons, no Assassinate row") {
    auto lib = library();
    const auto* a = lib.find(kAssassin);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Medium);
    CHECK(c.ac == 15);
    CHECK(c.hp_max == 78);
    CHECK(c.speed_ft == 30);
    CHECK(c.resistances == rules5e::bit(DamageType::Poison));
    CHECK(c.evasion);
    check_attack(c, {"shortsword", 6, 5, false, 1, 6, 3, DamageType::Piercing});
    check_attack(c, {"light_crossbow", 6, 0, true, 1, 8, 3, DamageType::Piercing});
    const int ss = attack_index(c, "shortsword");
    const auto& xb = c.attacks[std::size_t(attack_index(c, "light_crossbow"))];
    CHECK(xb.range_ft == 80);
    CHECK(xb.long_range_ft == 320);
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(ss), uint8_t(ss)});
    int sneak = 0, poison = 0;
    for (const auto& t : c.triggers) {
        REQUIRE(t.effects.size() == 1);
        if (t.effects[0].kind == rules5e::RiderKind::ExtraDamage) {
            ++sneak;
            CHECK(t.on == rules5e::TriggerOn::Hit);
            CHECK(t.limit == rules5e::TriggerLimit::OncePerTurn);
            REQUIRE(t.when.size() == 1);
            CHECK(t.when[0].kind == rules5e::PredicateKind::AdvantageOrAllyAdjacent);
            CHECK(t.effects[0].same_as_weapon);
            CHECK(t.effects[0].dice == rules5e::DiceExpr{4, 6, 0});
        } else {
            ++poison;
            CHECK(t.effects[0].kind == rules5e::RiderKind::SaveCondition);
        }
    }
    CHECK(sneak == 1);
    CHECK(poison == 2);
    REQUIRE(a->trigger_spell_ids.size() == 2);   // the two weapons' poison saves; nothing for Assassinate
    for (auto id : a->trigger_spell_ids) {
        const auto* d = lib.spells()->find(id);
        REQUIRE(d);
        CHECK(d->save_ability == rules5e::Ability::Con);
        CHECK(d->fixed_dc == 15);   // the print (the formula gives 13)
        CHECK(d->on_save == rules5e::OnSave::Half);
        CHECK(d->dice == rules5e::DiceExpr{7, 6, 0});
        CHECK(d->damage_type == DamageType::Poison);
    }
    CHECK(c.crit_min == 20);   // Assassinate's auto-crit is description only
    CHECK(a->unsupported_features == std::vector<std::string>{"assassinate (no effect)"});   // description only: no monster key
}
