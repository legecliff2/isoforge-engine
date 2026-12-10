// Wave 1 batch SM1: SRD 5.1 bat, lizard, weasel, spider, octopus and the diseased giant rat variant (content only).
// Flat 1-damage bites carry their printed to-hit (rat shape). Keen Hearing / Keen Hearing and Smell / Keen Smell are
// keen_senses. Echolocation is the §79 `echolocation` kind (echolocation_content_tests.cpp). Spider Climb, Web Sense, Web Walker, Hold Breath, Underwater Camouflage, Water Breathing,
// Ink Cloud and the diseased rat's disease are description only: no engine state.
#include <doctest/doctest.h>

#include <string>

#include "sample_set.hpp"
#include "sim/content.hpp"

using namespace eng;
using namespace eng::sim;
using rules5e::DamageType;

namespace {
ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    return l;
}
const Archetype* arch_of(ContentLibrary& lib, const std::string& id) {
    const auto* a = lib.find("srd51.monster." + id);
    REQUIRE(a);
    return a;
}
int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}
const rules5e::Attack& bite_of(const rules5e::Combatant& c, const char* id, int to_hit, int reach, int count, int sides,
                               int bonus, DamageType type) {
    const int i = attack_index(c, id);
    REQUIRE(i >= 0);
    const auto& a = c.attacks[std::size_t(i)];
    CHECK(a.to_hit == to_hit);
    CHECK(a.reach_or_range_ft == reach);
    CHECK_FALSE(a.ranged);
    CHECK(a.damage.count == count);
    CHECK(a.damage.sides == sides);
    CHECK(a.damage.bonus == bonus);
    CHECK(a.type == type);
    CHECK(a.extra_damage.empty());
    return a;
}
}  // namespace

TEST_CASE("SM1 bat loads a +0 flat bite, blindsight 60, and Keen Hearing only") {
    auto lib = library();
    const auto& arch = *arch_of(lib, "bat");
    const auto& c = arch.base;
    CHECK(c.size == rules5e::Size::Tiny);
    CHECK(c.ac == 12);
    CHECK(c.hp_max == 1);
    CHECK(c.speed_ft == 5);
    CHECK(c.fly_ft == 30);
    CHECK(c.blindsight_ft == 60);
    CHECK(c.darkvision_ft == 0);
    CHECK(c.keen_senses == uint8_t(rules5e::kKeenHearing));
    CHECK(c.echolocation);   // §79: no blindsight while deafened
    REQUIRE(c.attacks.size() == 1);
    bite_of(c, "bite", 0, 5, 0, 0, 1, DamageType::Piercing);
    CHECK(c.multiattacks.empty());
    CHECK(arch.trigger_spell_ids.empty());
    CHECK(arch.grapple_on_hit.empty());
}

TEST_CASE("SM1 lizard loads a +0 flat bite and climb 20, with no keen sense") {
    auto lib = library();
    const auto& arch = *arch_of(lib, "lizard");
    const auto& c = arch.base;
    CHECK(c.size == rules5e::Size::Tiny);
    CHECK(c.ac == 10);
    CHECK(c.hp_max == 2);
    CHECK(c.speed_ft == 20);
    CHECK(c.climb_ft == 20);
    CHECK(c.darkvision_ft == 30);
    CHECK(c.keen_senses == 0);
    REQUIRE(c.attacks.size() == 1);
    bite_of(c, "bite", 0, 5, 0, 0, 1, DamageType::Piercing);
    CHECK(arch.trigger_spell_ids.empty());
}

TEST_CASE("SM1 weasel loads a +5 flat bite and Keen Hearing and Smell") {
    auto lib = library();
    const auto& arch = *arch_of(lib, "weasel");
    const auto& c = arch.base;
    CHECK(c.size == rules5e::Size::Tiny);
    CHECK(c.ac == 13);
    CHECK(c.hp_max == 1);
    CHECK(c.speed_ft == 30);
    CHECK(c.keen_senses == uint8_t(rules5e::kKeenHearing | rules5e::kKeenSmell));
    REQUIRE(c.attacks.size() == 1);
    bite_of(c, "bite", 5, 5, 0, 0, 1, DamageType::Piercing);
    CHECK(arch.trigger_spell_ids.empty());
}

TEST_CASE("SM1 spider loads a +4 flat bite with the DC 9 Constitution poison save, and no half on a success") {
    auto lib = library();
    const auto& arch = *arch_of(lib, "spider");
    const auto& c = arch.base;
    CHECK(c.size == rules5e::Size::Tiny);
    CHECK(c.ac == 12);
    CHECK(c.hp_max == 1);
    CHECK(c.speed_ft == 20);
    CHECK(c.climb_ft == 20);
    CHECK(c.darkvision_ft == 30);
    CHECK(c.keen_senses == 0);   // no Keen sense is printed
    REQUIRE(c.attacks.size() == 1);
    bite_of(c, "bite", 4, 5, 0, 0, 1, DamageType::Piercing);
    REQUIRE(arch.trigger_spell_ids.size() == 1);
    const auto* save = lib.spells()->find(arch.trigger_spell_ids[0]);
    REQUIRE(save);
    CHECK(save->save_ability == rules5e::Ability::Con);
    CHECK(save->fixed_dc == 9);
    CHECK(save->dice.count == 1);
    CHECK(save->dice.sides == 4);
    CHECK(save->damage_type == DamageType::Poison);
    CHECK(save->on_save == rules5e::OnSave::None);
    CHECK(arch.grapple_on_hit.empty());
}

TEST_CASE("SM1 octopus loads a +4 flat grappling Tentacles (DC 10, exclusive, no restrain) and no Ink Cloud action") {
    auto lib = library();
    const auto& arch = *arch_of(lib, "octopus");
    const auto& c = arch.base;
    CHECK(c.size == rules5e::Size::Small);
    CHECK(c.ac == 12);
    CHECK(c.hp_max == 3);
    CHECK(c.speed_ft == 5);
    CHECK(c.swim_ft == 30);
    CHECK(c.darkvision_ft == 30);
    CHECK(c.keen_senses == 0);
    REQUIRE(c.attacks.size() == 1);   // Ink Cloud is a description-only special action, not an attack
    bite_of(c, "tentacles", 4, 5, 0, 0, 1, DamageType::Bludgeoning);
    CHECK(attack_index(c, "ink_cloud") == -1);
    REQUIRE(arch.grapple_on_hit.size() == 1);
    const auto& rider = arch.grapple_on_hit.begin()->second;
    CHECK(arch.grapple_on_hit.begin()->first == uint8_t(attack_index(c, "tentacles")));
    CHECK(rider.escape_dc == 10);
    CHECK_FALSE(rider.restrains);
    CHECK(rider.exclusive);
    CHECK(arch.trigger_spell_ids.empty());
}

TEST_CASE("SM1 diseased giant rat is the Giant Rat with CR 1/8 and a bite that carries no disease rider") {
    auto lib = library();
    const auto& arch = *arch_of(lib, "giant_rat_diseased");
    const auto& base = *arch_of(lib, "giant_rat");
    const auto& c = arch.base;
    CHECK(c.size == rules5e::Size::Small);
    CHECK(c.ac == 12);
    CHECK(c.hp_max == 7);
    CHECK(c.speed_ft == 30);
    CHECK(c.darkvision_ft == 60);
    CHECK(c.keen_senses == uint8_t(rules5e::kKeenSmell));
    CHECK(c.keen_senses == base.base.keen_senses);
    REQUIRE(c.attacks.size() == 1);
    const auto& bite = bite_of(c, "bite", 4, 5, 1, 4, 2, DamageType::Piercing);
    CHECK(bite.curse_no_regain_dc == 0);   // description only: not mummy rot, and the clause allows magical healing
    // No Con save rider and no §36 disease: nothing is attached to the bite.
    CHECK(arch.trigger_spell_ids.empty());
    CHECK(arch.grapple_on_hit.empty());
    CHECK(base.trigger_spell_ids.empty());
}

TEST_CASE("SM1 hawk, frog and sea horse stay unauthored (couatl Change Shape pool stays 42)") {
    auto lib = library();
    for (const char* id : {"hawk", "frog", "sea_horse"}) {
        CAPTURE(id);
        CHECK(lib.find(std::string("srd51.monster.") + id) == nullptr);
    }
}
