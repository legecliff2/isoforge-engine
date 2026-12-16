// Batch MN1: SRD 5.1 behir, remorhaz, and tyrannosaurus rex (content only).
// Behir Constrict is the grapple rider (escape DC 16, restrains, max_grapples 1, max_size large) and the attack's
// target_max_size is large. Swallow is the §62 bite variant (acid, capacity, regurgitate, exit_ft). Lightning Breath
// is the recharge save_effect line. Remorhaz Heated Body is description only (no aura, no on-hit-by row). The
// tyrannosaurus Multiattack is bite then tail with distinct_targets (Phase 2.2, the same-target ban). No Keen trait is printed.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/content.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::DamageType;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kBehir = "srd51.monster.behir";
const char* kRemorhaz = "srd51.monster.remorhaz";
const char* kRex = "srd51.monster.tyrannosaurus_rex";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    return l;
}
int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}
struct Want { const char* id; int to_hit; int reach; int count; int sides; int bonus; DamageType type; int extra_count; int extra_sides; int extra_bonus; DamageType extra_type; };
void check_attack(const rules5e::Combatant& c, const Want& w) {
    const int i = attack_index(c, w.id);
    CAPTURE(w.id);
    REQUIRE(i >= 0);
    const auto& a = c.attacks[std::size_t(i)];
    CHECK(a.to_hit == w.to_hit);
    CHECK(a.reach_or_range_ft == w.reach);
    CHECK_FALSE(a.ranged);
    CHECK(a.damage.count == w.count);
    CHECK(a.damage.sides == w.sides);
    CHECK(a.damage.bonus == w.bonus);
    CHECK(a.type == w.type);
    if (w.extra_sides == 0) {
        CHECK(a.extra_damage.empty());
    } else {
        REQUIRE(a.extra_damage.size() == 1);
        CHECK(a.extra_damage[0].dice.count == w.extra_count);
        CHECK(a.extra_damage[0].dice.sides == w.extra_sides);
        CHECK(a.extra_damage[0].dice.bonus == w.extra_bonus);
        CHECK(a.extra_damage[0].type == w.extra_type);
    }
}
const rules5e::SpellDef* contain_rider(const ContentLibrary& lib, const Archetype& a) {
    const rules5e::SpellDef* rider = nullptr;
    for (uint32_t id : a.trigger_spell_ids) {
        const auto* d = lib.spells()->find(id);
        if (d && d->contain == 2) rider = d;
    }
    return rider;
}
bool trait_kind(const Json& doc, const char* kind) {
    for (const auto& t : doc["traits"])
        if (t.contains("effect") && t["effect"].value("kind", "") == kind) return true;
    return false;
}
}  // namespace

TEST_CASE("MN1 behir: constrict grapple, lightning line, and one-at-a-time swallow") {
    auto lib = library();
    const auto* a = lib.find(kBehir);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Huge);
    CHECK(c.ac == 17);
    CHECK(c.hp_max == 168);
    CHECK(c.speed_ft == 50);
    CHECK(c.climb_ft == 40);
    CHECK(c.burrow_ft == 0);
    CHECK(c.darkvision_ft == 90);
    CHECK(c.tremorsense_ft == 0);
    CHECK(c.immunities == rules5e::bit(DamageType::Lightning));
    check_attack(c, {"bite", 10, 10, 3, 10, 6, DamageType::Piercing, 0, 0, 0, DamageType::Piercing});
    check_attack(c, {"constrict", 10, 5, 2, 10, 6, DamageType::Bludgeoning, 2, 10, 6, DamageType::Slashing});
    const int bite = attack_index(c, "bite"), constrict = attack_index(c, "constrict"), swallow = attack_index(c, "swallow");
    REQUIRE(bite >= 0);
    REQUIRE(constrict >= 0);
    REQUIRE(swallow >= 0);
    CHECK(c.attacks[std::size_t(constrict)].target_max_size == int8_t(rules5e::Size::Large));
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(std::vector<uint8_t>(c.multiattacks[0].attacks.begin(), c.multiattacks[0].attacks.end()) ==
          std::vector<uint8_t>{uint8_t(bite), uint8_t(constrict)});
    CHECK(c.multiattacks[0].alternates.empty());   // Swallow is its own action, not an instead
    REQUIRE(a->grapple_on_hit.count(uint8_t(constrict)) == 1);
    const auto& g = a->grapple_on_hit.at(uint8_t(constrict));
    CHECK(g.escape_dc == 16);
    // (a) restrains is the flag grapple() reads. It adds Restrained and sets owns_restrained
    // (engine/rules/src/encounter.cpp, the restrains branch). release_grapple_restraint clears that
    // Restrained when the grapple ends and no other restraint holds.
    CHECK(g.restrains);
    CHECK_FALSE(g.exclusive);
    CHECK(g.max_grapples == 1);
    CHECK(g.max_size == int8_t(rules5e::Size::Large));
    CHECK(a->grapple_on_hit.count(uint8_t(bite)) == 0);
    CHECK(a->grapple_on_hit.count(uint8_t(swallow)) == 0);
    const auto& sw = c.attacks[std::size_t(swallow)];
    CHECK(sw.to_hit == 10);
    CHECK(sw.reach_or_range_ft == 10);
    CHECK(sw.damage.count == 3);
    CHECK(sw.damage.sides == 10);
    CHECK(sw.damage.bonus == 6);
    // (b) Attack refuses this row before the roll: target_gate_refusal
    // ("target must be grappled by the user") and target_too_large ("target is too large").
    // legal_actions omits a row either refusal would reject.
    CHECK(sw.target_requires_any == rules5e::kTargetGateGrappledBySelf);
    CHECK(sw.target_max_size == int8_t(rules5e::Size::Medium));
    const auto* rider = contain_rider(lib, *a);
    REQUIRE(rider);
    CHECK(rider->condition == rules5e::Condition::Restrained);
    CHECK(rider->contain_dice.count == 6);
    CHECK(rider->contain_dice.sides == 6);
    CHECK(rider->contain_damage_type == DamageType::Acid);
    CHECK_FALSE(rider->contain_unlimited);
    CHECK(rider->regurgitate_dc == 14);
    CHECK(rider->regurgitate_damage == 30);
    CHECK_FALSE(rider->regurgitate_all);
    CHECK(rider->contain_exit_ft == 15);
    CHECK(rider->contain_ends_grapple);
    const auto* breath = lib.spells()->find(rules5e::spell_id_of(std::string(kBehir) + "#lightning_breath"));
    REQUIRE(breath);
    CHECK(breath->area == rules5e::AreaShape::Line);
    CHECK(breath->area_size_ft == 20);
    CHECK(breath->area_width_ft == 5);
    CHECK(breath->fixed_dc == 16);
    CHECK(breath->save_ability == rules5e::Ability::Dex);
    CHECK(breath->on_save == rules5e::OnSave::Half);
    CHECK(breath->dice == rules5e::DiceExpr{12, 10, 0});
    CHECK(breath->damage_type == DamageType::Lightning);
    CHECK(breath->usage_kind == 1);
    CHECK(breath->recharge_min == 5);
    const Json doc = load_json("content/packs/srd51.core/monsters/behir.json");
    CHECK_FALSE(trait_kind(doc, "keen_senses"));
}

TEST_CASE("MN1 remorhaz: exclusive bite, unlimited swallow, heated body is not a row") {
    auto lib = library();
    const auto* a = lib.find(kRemorhaz);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Huge);
    CHECK(c.ac == 17);
    CHECK(c.hp_max == 195);
    CHECK(c.speed_ft == 30);
    CHECK(c.burrow_ft == 20);
    CHECK(c.darkvision_ft == 60);
    CHECK(c.tremorsense_ft == 60);
    CHECK(c.immunities == (rules5e::bit(DamageType::Cold) | rules5e::bit(DamageType::Fire)));
    CHECK(c.multiattacks.empty());
    check_attack(c, {"bite", 11, 10, 6, 10, 7, DamageType::Piercing, 3, 6, 0, DamageType::Fire});
    const int bite = attack_index(c, "bite"), swallow = attack_index(c, "swallow");
    REQUIRE(bite >= 0);
    REQUIRE(swallow >= 0);
    CHECK(c.attacks[std::size_t(bite)].target_max_size == -1);
    REQUIRE(a->grapple_on_hit.count(uint8_t(bite)) == 1);
    const auto& g = a->grapple_on_hit.at(uint8_t(bite));
    CHECK(g.escape_dc == 17);
    CHECK(g.restrains);
    CHECK(g.exclusive);
    CHECK(g.max_grapples == 0);
    CHECK(g.max_size == -1);
    const auto& sw = c.attacks[std::size_t(swallow)];
    CHECK(sw.to_hit == 11);
    // Same Attack refusals as the behir: already grappled by this remorhaz, and Medium or smaller.
    CHECK(sw.target_requires_any == rules5e::kTargetGateGrappledBySelf);
    CHECK(sw.target_max_size == int8_t(rules5e::Size::Medium));
    const auto* rider = contain_rider(lib, *a);
    REQUIRE(rider);
    CHECK(rider->condition == rules5e::Condition::Restrained);
    CHECK(rider->contain_dice.count == 6);
    CHECK(rider->contain_dice.sides == 6);
    CHECK(rider->contain_damage_type == DamageType::Acid);
    CHECK(rider->contain_unlimited);
    CHECK(rider->regurgitate_dc == 15);
    CHECK(rider->regurgitate_damage == 30);
    CHECK(rider->regurgitate_all);
    CHECK(rider->contain_exit_ft == 15);
    CHECK(rider->contain_ends_grapple);
    CHECK(a->aura_defs.empty());
    const Json doc = load_json("content/packs/srd51.core/monsters/remorhaz.json");
    CHECK_FALSE(trait_kind(doc, "keen_senses"));
    const auto& heated = doc["traits"][0];
    CHECK(heated["id"] == "heated_body");
    CHECK_FALSE(heated.contains("effect"));
    CHECK(heated["description"].get<std::string>().find("3d6") != std::string::npos);
    CHECK(heated["description"].get<std::string>().find("Descriptive only") != std::string::npos);
}

TEST_CASE("MN1 tyrannosaurus rex: bite grapple, tail, and the same-target ban") {
    auto lib = library();
    const auto* a = lib.find(kRex);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Huge);
    CHECK(c.ac == 13);
    CHECK(c.hp_max == 136);
    CHECK(c.speed_ft == 50);
    CHECK(c.darkvision_ft == 0);
    CHECK(c.tremorsense_ft == 0);
    CHECK(c.immunities == 0u);
    check_attack(c, {"bite", 10, 10, 4, 12, 7, DamageType::Piercing, 0, 0, 0, DamageType::Piercing});
    check_attack(c, {"tail", 10, 10, 3, 8, 7, DamageType::Bludgeoning, 0, 0, 0, DamageType::Bludgeoning});
    const int bite = attack_index(c, "bite"), tail = attack_index(c, "tail");
    REQUIRE(bite >= 0);
    REQUIRE(tail >= 0);
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(std::vector<uint8_t>(c.multiattacks[0].attacks.begin(), c.multiattacks[0].attacks.end()) ==
          std::vector<uint8_t>{uint8_t(bite), uint8_t(tail)});
    CHECK(c.multiattacks[0].alternates.empty());
    CHECK(c.multiattacks[0].distinct_targets);   // Phase 2.2: multiattack_conditions_tests.cpp plays it
    REQUIRE(a->grapple_on_hit.count(uint8_t(bite)) == 1);
    const auto& g = a->grapple_on_hit.at(uint8_t(bite));
    CHECK(g.escape_dc == 17);
    CHECK(g.restrains);
    CHECK(g.exclusive);
    CHECK(g.max_size == int8_t(rules5e::Size::Medium));
    CHECK(a->grapple_on_hit.count(uint8_t(tail)) == 0);
    CHECK(c.attacks[std::size_t(bite)].target_max_size == -1);
    const Json doc = load_json("content/packs/srd51.core/monsters/tyrannosaurus_rex.json");
    CHECK_FALSE(trait_kind(doc, "keen_senses"));
    const auto& multi = doc["traits"][0];
    CHECK(multi["description"].get<std::string>().find("can't make both attacks against the same target") != std::string::npos);
    CHECK(multi["effect"]["options"][0]["distinct_targets"] == true);
}
