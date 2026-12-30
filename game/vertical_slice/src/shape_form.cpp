#include "shape_form.hpp"

#include "rules5e/types.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"

namespace slice {

std::string active_shape_id(const eng::sim::Combat& combat, uint32_t id) {
    const std::string_view shape = combat.current_shape_id(id);
    if (shape.empty()) return {};
    const auto* cb = rules5e::find(combat.state(), id);
    const eng::sim::Archetype* arch = combat.archetype(id);
    if (!cb || !arch) return {};
    const auto it = arch->form_features.find(cb->form_source);
    // Change Shape MERGE stores the pool in forms[] and leaves shapes empty.
    // current_shape_id then returns that pool entry's archetype id. Kit lookup
    // stays on the creature's current kit, matching the pre-#560 behavior.
    if (it == arch->form_features.end() || it->second.shapes.empty()) return {};
    return std::string(shape);
}

} // namespace slice
