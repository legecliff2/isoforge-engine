// Enlarge/Reduce rules helpers (CONTENT_CONVENTIONS §88).
#include <doctest/doctest.h>

#include "rules5e/encounter.hpp"
#include "rules5e/spells.hpp"

using namespace rules5e;

TEST_CASE("enlarge/reduce: kind value, size step, and weapon d4 floor") {
    CHECK(uint8_t(SpellEffectKind::SizeChange) == 30);
    CHECK(size_step(Size::Medium, 1) == Size::Large);
    CHECK(size_step(Size::Large, 1) == Size::Huge);
    CHECK(size_step(Size::Huge, 1) == Size::Gargantuan);
    CHECK(size_step(Size::Gargantuan, 1) == Size::Gargantuan);
    CHECK(size_step(Size::Medium, -1) == Size::Small);
    CHECK(size_step(Size::Tiny, -1) == Size::Tiny);
    CHECK(size_adjusted_weapon_damage(5, 1, 3) == 8);
    CHECK(size_adjusted_weapon_damage(5, 1, 6) == 11);   // critical: 2d4 already summed
    CHECK(size_adjusted_weapon_damage(5, -1, 3) == 2);
    CHECK(size_adjusted_weapon_damage(2, -1, 4) == 1);
    CHECK(size_adjusted_weapon_damage(1, -1, 8) == 1);   // critical Reduce, floor 1
    CHECK(size_adjusted_weapon_damage(4, 0, 3) == 4);
    CHECK(spell_alters_form(SpellEffectKind::SizeChange));
    CHECK_FALSE(spell_alters_form(SpellEffectKind::Polymorph));
    Combatant golem{};
    CHECK_FALSE(immune_to_form_alteration(golem));
    golem.immutable_form = true;
    CHECK(immune_to_form_alteration(golem));
}
