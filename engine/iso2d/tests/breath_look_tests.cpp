#include <doctest/doctest.h>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include "iso2d/breath_look.hpp"

using namespace eng::iso2d;

using eng::Color;

namespace {

const BreathLook& suffix(std::string_view key) {
    const BreathLook& look = resolve_breath_look(key, std::nullopt);
    REQUIRE(look.slot == BreathSlot::ActionSuffix);
    REQUIRE(look.key == key);
    return look;
}

const BreathLook& damage_row(BreathDamage damage) {
    const BreathLook& look = resolve_breath_look("not_a_breath", damage);
    REQUIRE(look.slot == BreathSlot::Damage);
    REQUIRE(look.damage == damage);
    return look;
}

bool same_rgb(Color a, Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

bool same_ramp(const BreathLook& a, const BreathLook& b) {
    return same_rgb(a.core, b.core) && same_rgb(a.mid, b.mid) && same_rgb(a.edge_color, b.edge_color);
}

void expect_rgb(const BreathLook& look, Color core, Color mid, Color edge) {
    CHECK(same_rgb(look.core, core));
    CHECK(same_rgb(look.mid, mid));
    CHECK(same_rgb(look.edge_color, edge));
    CHECK(look.core.a == 1.f);
    CHECK(look.mid.a == 1.f);
    CHECK(look.edge_color.a == 1.f);
}

void expect_alpha(const BreathLook& look, float rim, float origin) {
    CHECK(look.alpha_min == doctest::Approx(rim));
    CHECK(look.alpha_max == doctest::Approx(origin));
    CHECK(look.alpha_min >= 0.f);
    CHECK(look.alpha_max <= 1.f);
    CHECK(look.alpha_min <= look.alpha_max);
    CHECK(look.alpha_min < look.alpha_max);
}

} // namespace

TEST_CASE("breath palette: every action key resolves off the neutral default") {
    const char* keys[] = {"fire_breath",       "cold_breath",     "lightning_breath", "acid_breath",
                          "poison_breath",     "sleep_breath",    "repulsion_breath", "slowing_breath",
                          "weakening_breath",  "paralyzing_breath", "steam_breath"};
    const BreathLook& def = breath_default_look();
    CHECK(def.key == "default");
    for (const char* key : keys) {
        const BreathLook& look = suffix(key);
        CHECK(&look != &def);
        CHECK_FALSE(same_ramp(look, def));
        const std::string id = std::string("srd51.monster.example#") + key;
        const BreathLook& from_id = resolve_breath_look(id, std::nullopt);
        CHECK(&from_id == &look);
    }
    CHECK(breath_look_rows().size() == 17);
}

TEST_CASE("breath palette: colours and alpha match the accepted swatches") {
    expect_rgb(suffix("fire_breath"), Color::rgba8(255, 224, 138), Color::rgba8(255, 158, 58), Color::rgba8(216, 69, 30));
    expect_alpha(suffix("fire_breath"), 0.55f, 0.90f);
    expect_rgb(suffix("cold_breath"), Color::rgba8(255, 255, 255), Color::rgba8(200, 244, 252),
               Color::rgba8(108, 200, 228));
    expect_alpha(suffix("cold_breath"), 0.45f, 0.80f);
    expect_rgb(suffix("lightning_breath"), Color::rgba8(255, 255, 255), Color::rgba8(140, 200, 255),
               Color::rgba8(58, 116, 220));
    expect_alpha(suffix("lightning_breath"), 0.60f, 0.95f);
    expect_rgb(suffix("acid_breath"), Color::rgba8(240, 255, 154), Color::rgba8(200, 240, 58), Color::rgba8(124, 196, 42));
    expect_alpha(suffix("acid_breath"), 0.60f, 0.90f);
    expect_rgb(suffix("poison_breath"), Color::rgba8(194, 228, 102), Color::rgba8(106, 184, 30),
               Color::rgba8(58, 104, 16));
    expect_alpha(suffix("poison_breath"), 0.45f, 0.75f);
    expect_rgb(suffix("sleep_breath"), Color::rgba8(255, 248, 234), Color::rgba8(242, 228, 200),
               Color::rgba8(205, 185, 150));
    expect_alpha(suffix("sleep_breath"), 0.40f, 0.70f);
    expect_rgb(suffix("repulsion_breath"), Color::rgba8(246, 192, 212), Color::rgba8(200, 72, 122),
               Color::rgba8(126, 42, 80));
    expect_alpha(suffix("repulsion_breath"), 0.45f, 0.75f);
    expect_rgb(suffix("slowing_breath"), Color::rgba8(230, 188, 140), Color::rgba8(168, 104, 46),
               Color::rgba8(106, 62, 30));
    expect_alpha(suffix("slowing_breath"), 0.50f, 0.80f);
    expect_rgb(suffix("weakening_breath"), Color::rgba8(255, 244, 192), Color::rgba8(248, 220, 112),
               Color::rgba8(200, 160, 48));
    expect_alpha(suffix("weakening_breath"), 0.40f, 0.65f);
    expect_rgb(suffix("paralyzing_breath"), Color::rgba8(244, 242, 248), Color::rgba8(184, 178, 196),
               Color::rgba8(110, 104, 128));
    expect_alpha(suffix("paralyzing_breath"), 0.45f, 0.75f);
    expect_rgb(suffix("steam_breath"), Color::rgba8(246, 251, 252), Color::rgba8(220, 226, 232),
               Color::rgba8(154, 164, 174));
    expect_alpha(suffix("steam_breath"), 0.35f, 0.65f);

    for (const BreathLook& look : breath_look_rows()) {
        CHECK(look.alpha_min >= 0.f);
        CHECK(look.alpha_min <= 1.f);
        CHECK(look.alpha_max >= 0.f);
        CHECK(look.alpha_max <= 1.f);
        CHECK(look.alpha_min <= look.alpha_max);
    }
}

TEST_CASE("breath palette: gas billows apart from energy, and the three motions differ") {
    const char* gases[] = {"poison_breath", "sleep_breath", "slowing_breath", "weakening_breath", "paralyzing_breath",
                           "steam_breath"};
    const BreathLook& fire = suffix("fire_breath");
    const BreathLook& cold = suffix("cold_breath");
    const BreathLook& acid = suffix("acid_breath");
    const BreathLook& bolt = suffix("lightning_breath");
    const BreathLook& push = suffix("repulsion_breath");
    CHECK(fire.medium == BreathMedium::Energy);
    CHECK(cold.medium == BreathMedium::Energy);
    CHECK(acid.medium == BreathMedium::Energy);
    CHECK(bolt.medium == BreathMedium::Energy);
    CHECK(fire.motion == BreathMotion::SweepOut);
    CHECK(cold.motion == BreathMotion::SweepOut);
    CHECK(acid.motion == BreathMotion::SweepOut);
    CHECK(bolt.motion == BreathMotion::Flicker);
    CHECK(push.medium == BreathMedium::Force);
    CHECK(push.motion == BreathMotion::RadialPush);
    CHECK(breath_effective_motion(fire) == BreathMotion::SweepOut);
    CHECK(breath_effective_motion(bolt) == BreathMotion::Flicker);
    CHECK(breath_effective_motion(push) == BreathMotion::RadialPush);
    CHECK(fire.pattern == ZonePattern::Wash);
    CHECK(bolt.pattern == ZonePattern::Wash);
    CHECK(push.pattern == ZonePattern::Wash);
    CHECK(breath_fade_ms(fire) == 600);
    CHECK(breath_fade_ms(bolt) == 600);
    CHECK(breath_fade_ms(push) == 600);

    for (const char* key : gases) {
        const BreathLook& gas = suffix(key);
        CHECK(gas.medium == BreathMedium::Gas);
        CHECK(gas.motion == BreathMotion::Billow);
        CHECK(breath_effective_motion(gas) == BreathMotion::Billow);
        if (gas.key == "paralyzing_breath")
            CHECK(gas.edge == ZoneEdge::Jagged);
        else
            CHECK(gas.edge == ZoneEdge::Soft);
        CHECK((gas.pattern == ZonePattern::Mottled || gas.pattern == ZonePattern::Specks ||
               gas.pattern == ZonePattern::Stripes));
        CHECK(gas.pattern != fire.pattern);
        CHECK(gas.medium != fire.medium);
        CHECK(breath_fade_ms(gas) == 1200);
        CHECK(breath_fade_ms(gas) > breath_fade_ms(fire));
        CHECK_FALSE(same_ramp(gas, fire));
        const uint32_t mid = gas.burst_ms / 2;
        CHECK(breath_curve_milli(gas, mid) < breath_curve_milli(fire, fire.burst_ms / 2));
    }

    // Sweep eases out, flicker and the force push are linear, billow eases in.
    const uint32_t sweep = breath_curve_milli(fire, fire.burst_ms / 2);
    const uint32_t flicker = breath_curve_milli(bolt, bolt.burst_ms / 2);
    const uint32_t radial = breath_curve_milli(push, push.burst_ms / 2);
    const BreathLook& poison = suffix("poison_breath");
    const uint32_t billow = breath_curve_milli(poison, poison.burst_ms / 2);
    CHECK(sweep != flicker);
    CHECK(sweep != radial);
    CHECK(flicker == radial);
    CHECK(sweep > flicker);
    CHECK(flicker > billow);
    CHECK(fire.motion != bolt.motion);
    CHECK(bolt.motion != push.motion);
    CHECK(fire.motion != push.motion);
}

TEST_CASE("breath palette: secondary marks and the damage fallbacks") {
    const BreathLook& fire = suffix("fire_breath");
    CHECK(fire.edge == ZoneEdge::Jagged);
    CHECK(fire.pattern == ZonePattern::Wash);
    CHECK_FALSE(fire.secondary);
    const BreathLook& cold = suffix("cold_breath");
    CHECK(cold.edge == ZoneEdge::Jagged);
    CHECK_FALSE(cold.secondary);
    const BreathLook& acid = suffix("acid_breath");
    CHECK(acid.edge == ZoneEdge::Solid);
    CHECK_FALSE(acid.secondary);
    CHECK(acid.motion == cold.motion);
    const BreathLook& poison = suffix("poison_breath");
    CHECK(poison.pattern == ZonePattern::Mottled);
    CHECK_FALSE(poison.secondary);
    const BreathLook& sleep = suffix("sleep_breath");
    CHECK(sleep.pattern == ZonePattern::Specks);
    CHECK_FALSE(sleep.secondary);
    CHECK(sleep.edge == ZoneEdge::Soft);
    CHECK(poison.pattern != sleep.pattern);
    const BreathLook& paralyzing = suffix("paralyzing_breath");
    CHECK(paralyzing.pattern == ZonePattern::Specks);
    CHECK_FALSE(paralyzing.secondary);
    CHECK(paralyzing.edge == ZoneEdge::Jagged);
    CHECK(paralyzing.motion == BreathMotion::Billow);
    CHECK(paralyzing.edge != sleep.edge);
    const BreathLook& slowing = suffix("slowing_breath");
    CHECK(slowing.pattern == ZonePattern::Stripes);
    CHECK_FALSE(slowing.secondary);
    CHECK(suffix("steam_breath").pattern == ZonePattern::Mottled);
    CHECK_FALSE(suffix("steam_breath").secondary);
    CHECK(suffix("steam_breath").edge == ZoneEdge::Soft);
    CHECK(suffix("steam_breath").motion == BreathMotion::Billow);
    CHECK(slowing.pattern != suffix("steam_breath").pattern);
    const BreathLook& weak = suffix("weakening_breath");
    CHECK(weak.pattern == ZonePattern::Specks);
    REQUIRE(weak.secondary);
    CHECK(*weak.secondary == ZonePattern::Stripes);
    CHECK(weak.pattern != *weak.secondary);

    CHECK(same_ramp(damage_row(BreathDamage::Fire), fire));
    CHECK(damage_row(BreathDamage::Fire).motion == fire.motion);
    CHECK(same_ramp(damage_row(BreathDamage::Cold), suffix("cold_breath")));
    CHECK(damage_row(BreathDamage::Cold).edge == ZoneEdge::Jagged);
    CHECK(same_ramp(damage_row(BreathDamage::Lightning), suffix("lightning_breath")));
    CHECK(damage_row(BreathDamage::Lightning).motion == BreathMotion::Flicker);
    CHECK(same_ramp(damage_row(BreathDamage::Acid), suffix("acid_breath")));
    CHECK(same_ramp(damage_row(BreathDamage::Poison), poison));
    CHECK(damage_row(BreathDamage::Poison).pattern == poison.pattern);
    CHECK_FALSE(damage_row(BreathDamage::Poison).secondary);
    CHECK(damage_row(BreathDamage::Poison).medium == BreathMedium::Gas);
    CHECK(same_ramp(damage_row(BreathDamage::Force), suffix("repulsion_breath")));
    CHECK(damage_row(BreathDamage::Force).motion == BreathMotion::RadialPush);

    // Suffix beats a shared damage type: steam is fire damage, and it is not the fire row.
    const BreathLook& steam =
        resolve_breath_look("srd51.monster.dragon_turtle#steam_breath", BreathDamage::Fire);
    CHECK(steam.key == "steam_breath");
    CHECK(steam.medium == BreathMedium::Gas);
    CHECK_FALSE(same_ramp(steam, fire));
    const BreathLook& frost = resolve_breath_look("srd51.monster.ice_mephit#frost_breath", BreathDamage::Cold);
    CHECK(frost.slot == BreathSlot::Damage);
    CHECK(frost.key == "cold");
    CHECK(same_ramp(frost, suffix("cold_breath")));
    CHECK(frost.edge == ZoneEdge::Jagged);
    CHECK(frost.edge == suffix("cold_breath").edge);

    const BreathLook& unknown = resolve_breath_look("srd51.monster.no_such#no_such", std::nullopt);
    CHECK(&unknown == &breath_default_look());
    const BreathLook& bare = resolve_breath_look("", std::nullopt);
    CHECK(&bare == &breath_default_look());
}

TEST_CASE("breath palette: gas rows keep distinct fill, rim, and motion signatures") {
    // Fill is the primary pattern plus the optional second mark. Exception: poison and
    // steam share Mottled fill, Soft rim and Billow motion. They are separated by colour
    // only, and PR #532 accepted that. The poison damage row reuses the poison suffix look.
    const auto rows = breath_look_rows();
    int gases = 0;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const BreathLook& a = rows[i];
        if (a.medium != BreathMedium::Gas) continue;
        ++gases;
        for (std::size_t j = i + 1; j < rows.size(); ++j) {
            const BreathLook& b = rows[j];
            if (b.medium != BreathMedium::Gas) continue;
            const bool same_fill = a.pattern == b.pattern && a.secondary == b.secondary;
            const bool same = same_fill && a.edge == b.edge && a.motion == b.motion;
            const bool poison_fallback =
                (a.key == "poison_breath" && b.key == "poison") || (a.key == "poison" && b.key == "poison_breath");
            const bool poison_steam =
                (a.key == "poison_breath" && b.key == "steam_breath") ||
                (a.key == "steam_breath" && b.key == "poison_breath") ||
                (a.key == "poison" && b.key == "steam_breath") || (a.key == "steam_breath" && b.key == "poison");
            if (poison_fallback || poison_steam) {
                CHECK(same);
                continue;
            }
            CHECK_FALSE(same);
        }
    }
    CHECK(gases == 7);
    CHECK(suffix("poison_breath").pattern == ZonePattern::Mottled);
    CHECK_FALSE(suffix("poison_breath").secondary);
    CHECK(suffix("poison_breath").edge == ZoneEdge::Soft);
    CHECK(suffix("sleep_breath").pattern == ZonePattern::Specks);
    CHECK_FALSE(suffix("sleep_breath").secondary);
    CHECK(suffix("sleep_breath").edge == ZoneEdge::Soft);
    CHECK(suffix("slowing_breath").pattern == ZonePattern::Stripes);
    CHECK(suffix("slowing_breath").edge == ZoneEdge::Soft);
    CHECK(suffix("weakening_breath").pattern == ZonePattern::Specks);
    REQUIRE(suffix("weakening_breath").secondary);
    CHECK(*suffix("weakening_breath").secondary == ZonePattern::Stripes);
    CHECK(suffix("weakening_breath").edge == ZoneEdge::Soft);
    CHECK(suffix("paralyzing_breath").pattern == ZonePattern::Specks);
    CHECK_FALSE(suffix("paralyzing_breath").secondary);
    CHECK(suffix("paralyzing_breath").edge == ZoneEdge::Jagged);
    CHECK(suffix("paralyzing_breath").motion == BreathMotion::Billow);
    CHECK(suffix("steam_breath").pattern == ZonePattern::Mottled);
    CHECK_FALSE(suffix("steam_breath").secondary);
    CHECK(suffix("steam_breath").edge == ZoneEdge::Soft);
}
