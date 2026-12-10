#include "iso2d/breath_look.hpp"

namespace eng::iso2d {

namespace {

const BreathLook* find_slot(std::span<const BreathLook> rows, BreathSlot slot, std::string_view key,
                            std::optional<BreathDamage> damage) noexcept {
    for (const BreathLook& row : rows) {
        if (row.slot != slot) continue;
        if (slot == BreathSlot::Damage) {
            if (damage && row.damage && *row.damage == *damage) return &row;
            continue;
        }
        if (slot == BreathSlot::Default) return &row;
        if (row.key == key) return &row;
    }
    return nullptr;
}

} // namespace

const BreathLook& resolve_breath_look(std::string_view content_id, std::optional<BreathDamage> damage,
                                      std::span<const BreathLook> rows) noexcept {
    if (!content_id.empty())
        if (const BreathLook* row = find_slot(rows, BreathSlot::ContentId, content_id, std::nullopt))
            return *row;
    const std::string_view suffix = breath_action_suffix(content_id);
    if (!suffix.empty())
        if (const BreathLook* row = find_slot(rows, BreathSlot::ActionSuffix, suffix, std::nullopt))
            return *row;
    if (damage)
        if (const BreathLook* row = find_slot(rows, BreathSlot::Damage, {}, damage)) return *row;
    if (const BreathLook* row = find_slot(rows, BreathSlot::Default, {}, std::nullopt)) return *row;
    return breath_default_look();
}

const BreathLook& resolve_breath_look(std::string_view content_id, std::optional<BreathDamage> damage) noexcept {
    return resolve_breath_look(content_id, damage, breath_look_rows());
}

} // namespace eng::iso2d
