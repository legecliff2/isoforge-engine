#pragma once
// Active Shapechanger form id for stand-in kit lookup. Read-only over sim state.
#include <cstdint>
#include <string>

namespace eng::sim { class Combat; }

namespace slice {

// Shape::id of the live fixed Shapechanger form ("hybrid", "mist", "small_humanoid").
// Empty when the creature is in its true form, or when the live form is Wild Shape,
// Polymorph, or Change Shape MERGE. MERGE keeps the current kit: Combat::current_shape_id
// returns the pool form's archetype id there, and that string is not a form-kit slug.
// Reads Combat::current_shape_id. Does not write sim state.
std::string active_shape_id(const eng::sim::Combat& combat, uint32_t id);

} // namespace slice
