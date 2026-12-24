#pragma once
// Active Shapechanger form id for stand-in kit lookup. Read-only over sim state.
#include <string>

namespace rules5e { struct Combatant; }
namespace eng::sim { struct Archetype; }

namespace slice {

// Shape::id of the live Shapechanger form ("hybrid", "mist", "small_humanoid").
// Empty when the creature is in its true form, or when the live form is Wild Shape,
// Polymorph, or Change Shape MERGE (those keep the current kit). Reads
// Combatant::form, form_source, and form_archetype, then the feature's shapes[].
// TODO: switch this helper to Combat::current_shape_id when that accessor lands on main.
std::string active_shape_id(const rules5e::Combatant& cb, const eng::sim::Archetype* arch);

} // namespace slice
