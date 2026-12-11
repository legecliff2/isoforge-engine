#include <doctest/doctest.h>

#include <optional>
#include <string_view>

#include "iso2d/breath_look.hpp"

using namespace eng::iso2d;

namespace {

BreathLook row(BreathSlot slot, std::string_view key, std::optional<BreathDamage> damage, BreathMedium medium) {
    BreathLook look = breath_default_look();
    look.slot = slot;
    look.key = key;
    look.damage = damage;
    look.medium = medium;
    return look;
}

const BreathLook kRows[] = {
    row(BreathSlot::ContentId, "srd51.monster.adult_red_dragon#fire_breath", std::nullopt, BreathMedium::Energy),
    row(BreathSlot::ActionSuffix, "sleep_breath", std::nullopt, BreathMedium::Gas),
    row(BreathSlot::ActionSuffix, "fire_breath", std::nullopt, BreathMedium::Energy),
    row(BreathSlot::Damage, "fire", BreathDamage::Fire, BreathMedium::Energy),
    row(BreathSlot::Damage, "acid", BreathDamage::Acid, BreathMedium::Energy),
    row(BreathSlot::Damage, "force", BreathDamage::Force, BreathMedium::Force),
};

const BreathLook& resolved(std::string_view id, std::optional<BreathDamage> damage) {
    return resolve_breath_look(id, damage, kRows);
}

} // namespace

TEST_CASE("breath look: exact content id beats the action suffix and the damage type") {
    const BreathLook& hit = resolved("srd51.monster.adult_red_dragon#fire_breath", BreathDamage::Fire);
    CHECK(hit.slot == BreathSlot::ContentId);
    CHECK(hit.key == "srd51.monster.adult_red_dragon#fire_breath");
    const BreathLook& other = resolved("srd51.monster.young_red_dragon#fire_breath", BreathDamage::Fire);
    CHECK(other.slot == BreathSlot::ActionSuffix);
    CHECK(other.key == "fire_breath");
}

TEST_CASE("breath look: action-id suffix beats damage, including a breath with no damage type") {
    const BreathLook& sleep = resolved("srd51.monster.young_brass_dragon#sleep_breath", std::nullopt);
    CHECK(sleep.slot == BreathSlot::ActionSuffix);
    CHECK(sleep.key == "sleep_breath");
    CHECK(sleep.medium == BreathMedium::Gas);
    const BreathLook& sleep_force = resolved("srd51.monster.young_brass_dragon#sleep_breath", BreathDamage::Force);
    CHECK(sleep_force.key == "sleep_breath");
    const BreathLook& bare = resolved("sleep_breath", std::nullopt);
    CHECK(bare.key == "sleep_breath");
    const BreathLook& repulsion = resolved("srd51.monster.young_bronze_dragon#repulsion_breath", BreathDamage::Force);
    CHECK(repulsion.slot == BreathSlot::Damage);
    CHECK(repulsion.damage == BreathDamage::Force);
}

TEST_CASE("breath look: damage type beats the neutral default, and an unknown id is the default") {
    const BreathLook& acid = resolved("srd51.monster.black_dragon_wyrmling#acid_breath", BreathDamage::Acid);
    CHECK(acid.slot == BreathSlot::Damage);
    CHECK(acid.damage == BreathDamage::Acid);
    const BreathLook& unknown = resolved("srd51.monster.no_such#no_such", std::nullopt);
    CHECK(unknown.slot == BreathSlot::Default);
    CHECK(unknown.key == "default");
    const BreathLook& poison = resolved("srd51.monster.green_dragon_wyrmling#poison_breath", BreathDamage::Poison);
    CHECK(poison.key == "default");
}

TEST_CASE("breath look: the neutral default stays grey, and an unknown id with no damage uses it") {
    const BreathLook& def = breath_default_look();
    CHECK(def.slot == BreathSlot::Default);
    CHECK(def.key == "default");
    CHECK(def.medium == BreathMedium::Energy);
    CHECK(def.motion == BreathMotion::SweepOut);
    CHECK(def.pattern == ZonePattern::Wash);
    REQUIRE(def.secondary);
    CHECK(*def.secondary == ZonePattern::Specks);
    CHECK(def.edge == ZoneEdge::Jagged);
    CHECK(def.alpha_min < def.alpha_max);
    CHECK(def.burst_ms > 0);
    CHECK(def.fade_ms > 0);
    // The palette owns the authored rows. An id with no suffix and no damage is still this grey.
    CHECK_FALSE(breath_look_rows().empty());
    const BreathLook& unknown = resolve_breath_look("srd51.monster.no_such#no_such", std::nullopt);
    CHECK(&unknown == &def);
    const BreathLook& empty = resolve_breath_look("", std::nullopt);
    CHECK(&empty == &def);
    const BreathLook& fire = resolve_breath_look("srd51.monster.adult_red_dragon#fire_breath", BreathDamage::Fire);
    CHECK(&fire != &def);
}

TEST_CASE("breath look: gas billows slower and fades longer than the energy sweep") {
    BreathLook gas = breath_default_look();
    gas.medium = BreathMedium::Gas;
    gas.motion = BreathMotion::SweepOut;
    const BreathLook& energy = breath_default_look();
    CHECK(breath_effective_motion(gas) == BreathMotion::Billow);
    CHECK(breath_effective_motion(energy) == BreathMotion::SweepOut);
    const uint32_t mid = energy.burst_ms / 2;
    CHECK(breath_curve_milli(gas, mid) < breath_curve_milli(energy, mid));
    CHECK(breath_fade_ms(gas) > breath_fade_ms(energy));
    CHECK(breath_span_ms(gas) > breath_span_ms(energy));
    BreathLook bolt = energy;
    bolt.motion = BreathMotion::Flicker;
    CHECK(breath_effective_motion(bolt) == BreathMotion::Flicker);
    CHECK(breath_curve_milli(bolt, mid) == mid * 1000u / bolt.burst_ms);
    BreathLook push = energy;
    push.medium = BreathMedium::Force;
    CHECK(breath_effective_motion(push) == BreathMotion::RadialPush);
}
