#include "iso2d/breath_look.hpp"

namespace eng::iso2d {

namespace {

// Neutral placeholder. Grey, not an element colour. Specks and a jagged rim are the
// colour-blind cue on top of the stepped fill. Unknown ids with no damage row land here.
BreathLook make_default() {
    BreathLook d;
    d.slot = BreathSlot::Default;
    d.key = "default";
    d.medium = BreathMedium::Energy;
    d.core = {0.93f, 0.93f, 0.95f, 1.f};
    d.mid = {0.75f, 0.76f, 0.80f, 1.f};
    d.edge_color = {0.58f, 0.60f, 0.66f, 1.f};
    d.alpha_min = 0.18f;
    d.alpha_max = 0.70f;
    d.pattern = ZonePattern::Wash;
    d.secondary = ZonePattern::Specks;
    d.edge = ZoneEdge::Jagged;
    d.motion = BreathMotion::SweepOut;
    d.burst_ms = 280;
    d.fade_ms = 220;
    return d;
}

// Palette B breaths (Art Director, breath palettes v2). RGB is the swatch; alpha lives
// only in alpha_min (rim) and alpha_max (mouth). The sprite batch is alpha blend.
//
// fade_ms is the base. breath_fade_ms adds half again for Gas and Billow, so a gas row
// stores 800 ms and the overlay holds it for 1200 ms. Energy stores 600 ms and holds
// for 600 ms. The burst length is how long the front takes to reach the rim.
constexpr uint16_t kEnergyBurstMs = 360;
constexpr uint16_t kEnergyFadeMs = 600;
constexpr uint16_t kGasBurstMs = 480;
constexpr uint16_t kGasFadeMs = 800;

// One authored look, shared by the action-suffix row and its damage fallback.
struct Spec {
    BreathMedium medium;
    Color core;
    Color mid;
    Color edge_color;
    float alpha_min;
    float alpha_max;
    ZonePattern pattern;
    std::optional<ZonePattern> secondary;
    ZoneEdge edge;
    BreathMotion motion;
    uint16_t burst_ms;
    uint16_t fade_ms;
};

BreathLook from(BreathSlot slot, std::string_view key, std::optional<BreathDamage> damage, const Spec& spec) {
    BreathLook look;
    look.slot = slot;
    look.key = key;
    look.damage = damage;
    look.medium = spec.medium;
    look.core = spec.core;
    look.mid = spec.mid;
    look.edge_color = spec.edge_color;
    look.alpha_min = spec.alpha_min;
    look.alpha_max = spec.alpha_max;
    look.pattern = spec.pattern;
    look.secondary = spec.secondary;
    look.edge = spec.edge;
    look.motion = spec.motion;
    look.burst_ms = spec.burst_ms;
    look.fade_ms = spec.fade_ms;
    return look;
}

// Cold's rim is Jagged (frost shards). Acid keeps a Solid rim. Fire stays Jagged.
// Lightning and repulsion stay Solid. Gases are Soft, except paralyzing which is Jagged
// so it reads apart from sleep. Wash is the stepped core/mid/edge fill. Poison is a
// Mottled fill with no second mark. Sleep is a Specks fill with a Soft rim and no
// second mark. Slowing's fill is Stripes (sluggish bands). Steam stays a Mottled soft
// billow. Weakening stays Specks under Stripes: under Machado 2009 deuteranopia at
// severity 1.0 the CIEDE2000 of the core / mid / edge pairs is 10.488 / 28.725 / 38.109,
// all above the 5.0 threshold for reading alike.
const Spec kFire{BreathMedium::Energy,
                 Color::rgba8(255, 224, 138),
                 Color::rgba8(255, 158, 58),
                 Color::rgba8(216, 69, 30),
                 0.55f,
                 0.90f,
                 ZonePattern::Wash,
                 std::nullopt,
                 ZoneEdge::Jagged,
                 BreathMotion::SweepOut,
                 kEnergyBurstMs,
                 kEnergyFadeMs};
const Spec kCold{BreathMedium::Energy,
                 Color::rgba8(255, 255, 255),
                 Color::rgba8(200, 244, 252),
                 Color::rgba8(108, 200, 228),
                 0.45f,
                 0.80f,
                 ZonePattern::Wash,
                 std::nullopt,
                 ZoneEdge::Jagged,
                 BreathMotion::SweepOut,
                 kEnergyBurstMs,
                 kEnergyFadeMs};
const Spec kLightning{BreathMedium::Energy,
                      Color::rgba8(255, 255, 255),
                      Color::rgba8(140, 200, 255),
                      Color::rgba8(58, 116, 220),
                      0.60f,
                      0.95f,
                      ZonePattern::Wash,
                      std::nullopt,
                      ZoneEdge::Solid,
                      BreathMotion::Flicker,
                      kEnergyBurstMs,
                      kEnergyFadeMs};
const Spec kAcid{BreathMedium::Energy,
                 Color::rgba8(240, 255, 154),
                 Color::rgba8(200, 240, 58),
                 Color::rgba8(124, 196, 42),
                 0.60f,
                 0.90f,
                 ZonePattern::Wash,
                 std::nullopt,
                 ZoneEdge::Solid,
                 BreathMotion::SweepOut,
                 kEnergyBurstMs,
                 kEnergyFadeMs};
const Spec kPoison{BreathMedium::Gas,
                   Color::rgba8(194, 228, 102),
                   Color::rgba8(106, 184, 30),
                   Color::rgba8(58, 104, 16),
                   0.45f,
                   0.75f,
                   ZonePattern::Mottled,
                   std::nullopt,
                   ZoneEdge::Soft,
                   BreathMotion::Billow,
                   kGasBurstMs,
                   kGasFadeMs};
// Sleep core is #FFF8EA (255, 248, 234). The palette json lists a stray 250 in that rgb array.
const Spec kSleep{BreathMedium::Gas,
                  Color::rgba8(255, 248, 234),
                  Color::rgba8(242, 228, 200),
                  Color::rgba8(205, 185, 150),
                  0.40f,
                  0.70f,
                  ZonePattern::Specks,
                  std::nullopt,
                  ZoneEdge::Soft,
                  BreathMotion::Billow,
                  kGasBurstMs,
                  kGasFadeMs};
const Spec kRepulsion{BreathMedium::Force,
                      Color::rgba8(246, 192, 212),
                      Color::rgba8(200, 72, 122),
                      Color::rgba8(126, 42, 80),
                      0.45f,
                      0.75f,
                      ZonePattern::Wash,
                      std::nullopt,
                      ZoneEdge::Solid,
                      BreathMotion::RadialPush,
                      kEnergyBurstMs,
                      kEnergyFadeMs};
const Spec kSlowing{BreathMedium::Gas,
                    Color::rgba8(230, 188, 140),
                    Color::rgba8(168, 104, 46),
                    Color::rgba8(106, 62, 30),
                    0.50f,
                    0.80f,
                    ZonePattern::Stripes,
                    std::nullopt,
                    ZoneEdge::Soft,
                    BreathMotion::Billow,
                    kGasBurstMs,
                    kGasFadeMs};
const Spec kWeakening{BreathMedium::Gas,
                      Color::rgba8(255, 244, 192),
                      Color::rgba8(248, 220, 112),
                      Color::rgba8(200, 160, 48),
                      0.40f,
                      0.65f,
                      ZonePattern::Specks,
                      ZonePattern::Stripes,
                      ZoneEdge::Soft,
                      BreathMotion::Billow,
                      kGasBurstMs,
                      kGasFadeMs};
const Spec kParalyzing{BreathMedium::Gas,
                       Color::rgba8(244, 242, 248),
                       Color::rgba8(184, 178, 196),
                       Color::rgba8(110, 104, 128),
                       0.45f,
                       0.75f,
                       ZonePattern::Specks,
                       std::nullopt,
                       ZoneEdge::Jagged,
                       BreathMotion::Billow,
                       kGasBurstMs,
                       kGasFadeMs};
const Spec kSteam{BreathMedium::Gas,
                  Color::rgba8(246, 251, 252),
                  Color::rgba8(220, 226, 232),
                  Color::rgba8(154, 164, 174),
                  0.35f,
                  0.65f,
                  ZonePattern::Mottled,
                  std::nullopt,
                  ZoneEdge::Soft,
                  BreathMotion::Billow,
                  kGasBurstMs,
                  kGasFadeMs};

} // namespace

// Action suffix first, then the damage type a caller passes when the suffix misses.
// Steam is fire damage, so its suffix row must win over the fire damage fallback.
// Function-local so the rows exist before any other static initializer asks for them.
std::span<const BreathLook> breath_look_rows() noexcept {
    static const BreathLook kRows[] = {
        from(BreathSlot::ActionSuffix, "fire_breath", std::nullopt, kFire),
        from(BreathSlot::ActionSuffix, "cold_breath", std::nullopt, kCold),
        from(BreathSlot::ActionSuffix, "lightning_breath", std::nullopt, kLightning),
        from(BreathSlot::ActionSuffix, "acid_breath", std::nullopt, kAcid),
        from(BreathSlot::ActionSuffix, "poison_breath", std::nullopt, kPoison),
        from(BreathSlot::ActionSuffix, "sleep_breath", std::nullopt, kSleep),
        from(BreathSlot::ActionSuffix, "repulsion_breath", std::nullopt, kRepulsion),
        from(BreathSlot::ActionSuffix, "slowing_breath", std::nullopt, kSlowing),
        from(BreathSlot::ActionSuffix, "weakening_breath", std::nullopt, kWeakening),
        from(BreathSlot::ActionSuffix, "paralyzing_breath", std::nullopt, kParalyzing),
        from(BreathSlot::ActionSuffix, "steam_breath", std::nullopt, kSteam),
        from(BreathSlot::Damage, "acid", BreathDamage::Acid, kAcid),
        from(BreathSlot::Damage, "cold", BreathDamage::Cold, kCold),
        from(BreathSlot::Damage, "fire", BreathDamage::Fire, kFire),
        from(BreathSlot::Damage, "force", BreathDamage::Force, kRepulsion),
        from(BreathSlot::Damage, "lightning", BreathDamage::Lightning, kLightning),
        from(BreathSlot::Damage, "poison", BreathDamage::Poison, kPoison),
    };
    return kRows;
}

const BreathLook& breath_default_look() noexcept {
    static const BreathLook kDefault = make_default();
    return kDefault;
}

} // namespace eng::iso2d
