// Devil's Sight (CONTENT_CONVENTIONS §85). Magical darkness does not block darkvision inside its range.
// The creature sees as in dim light: it can see, and sight-based Perception has disadvantage. It is not blindness.
#include <doctest/doctest.h>

#include "rules5e/encounter.hpp"

using namespace rules5e;

namespace {
Combatant eye(bool devil, uint16_t darkvision) {
    Combatant c{};
    c.id = 1;
    c.darkvision_ft = darkvision;
    c.devils_sight = devil;
    return c;
}
SightFacts tile(int dist, bool magical, Light level = Light::Dark, Obscured extra = Obscured::None) {
    SightFacts f;
    f.distance_ft = uint16_t(dist);
    f.line_of_sight = true;
    f.subject.light = level;
    f.subject.magical_darkness = magical;
    f.subject.obscured = extra;
    return f;
}
}  // namespace

TEST_CASE("devil's sight: magical darkness is dim light inside darkvision and blocked past it") {
    const Combatant devil = eye(true, 120);
    const Combatant other = eye(false, 120);
    // The Darkness spell sets heavy_obscured on the same tile. That flag is the darkness.
    const Sight in_range = derive_sight(devil, tile(120, true, Light::Dark, Obscured::Heavy));
    CHECK(in_range.can_see);
    CHECK(in_range.sense == Sense::Sight);
    CHECK(in_range.obscured == Obscured::Light);
    CHECK(in_range.light_at_subject == Light::Dim);
    CHECK(passive_sight_penalty(in_range) == -5);   // disadvantage on sight-based Perception, not blindness

    const Sight too_far = derive_sight(devil, tile(125, true, Light::Dark, Obscured::Heavy));
    CHECK_FALSE(too_far.can_see);
    CHECK(too_far.obscured == Obscured::Heavy);

    const Sight blocked = derive_sight(other, tile(120, true, Light::Dark, Obscured::Heavy));
    CHECK_FALSE(blocked.can_see);
    CHECK(blocked.sense == Sense::None);

    const Sight devil_mundane = derive_sight(devil, tile(120, false));
    const Sight other_mundane = derive_sight(other, tile(120, false));
    CHECK(devil_mundane.can_see);
    CHECK(devil_mundane.obscured == Obscured::Light);
    CHECK(devil_mundane == other_mundane);   // mundane darkness is ordinary darkvision

    const Sight fog = derive_sight(devil, tile(20, false, Light::Bright, Obscured::Heavy));
    CHECK_FALSE(fog.can_see);   // fog: heavy obscurement that is not magical darkness

    SightFacts through = tile(20, true, Light::Bright);
    through.between = Obscured::Heavy;
    through.between_heavy_only_magical = true;
    CHECK(derive_sight(devil, through).can_see);   // the line's heavy flag is the darkness
    through.between_heavy_only_magical = false;
    CHECK_FALSE(derive_sight(devil, through).can_see);   // fog on the line still blocks

    const Sight no_dv = derive_sight(eye(true, 0), tile(20, true));
    CHECK_FALSE(no_dv.can_see);
}
