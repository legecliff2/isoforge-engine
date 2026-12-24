#include "shape_form.hpp"

#include "rules5e/types.hpp"
#include "sim/content.hpp"

namespace slice {

std::string active_shape_id(const rules5e::Combatant& cb, const eng::sim::Archetype* arch) {
    // TODO: switch this helper to Combat::current_shape_id when that accessor lands on main.
    if (!arch) return {};
    if (cb.form != rules5e::FormKind::Shapechanger) return {};
    if (cb.form_archetype == 0) return {};
    const auto it = arch->form_features.find(cb.form_source);
    if (it == arch->form_features.end()) return {};
    const eng::sim::Archetype::FormFeature& ff = it->second;
    if (ff.kind != uint8_t(rules5e::FormKind::Shapechanger)) return {};
    // Classic Shapechanger forms live in shapes[]. Change Shape MERGE stores a pool in
    // forms[] and leaves shapes empty; those stay on the current kit.
    if (ff.shapes.empty()) return {};
    const std::size_t index = std::size_t(cb.form_archetype - 1);
    if (index >= ff.shapes.size()) return {};
    return ff.shapes[index].id;
}

} // namespace slice
