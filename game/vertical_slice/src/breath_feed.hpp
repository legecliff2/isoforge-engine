#pragma once
// One-shot breath bursts from committed sim events. Presentation only: reads the event
// stream, the replay log, spell_def, and area_preview. Never writes sim state and never
// changes a sim, golden, or replay digest.
//
// A burst is an ActionUsed with b == 0 (not a spell) whose SpellDef is a cone or a line
// and whose action id ends in "_breath". The aim tile is LogEntry::to when that cast
// used the aim flag (the log records it). Otherwise the first SpellTarget tile. No aim,
// or a SpellDef with no cone/line area: no burst and no invented geometry. A cone or
// line whose id ends in _breath, including copper Slowing and gold Weakening, emits one.
#include <cstdint>
#include <optional>
#include <span>

#include "rules5e/spells.hpp"
#include "sim/combat.hpp"
#include "view_model.hpp"

namespace slice {

struct BreathFeedState {
    std::vector<BreathBurstView> live;
    uint32_t now_ms = 0;   // frame clock. Not a sim step.
};

// Cone or line only. AreaShape::None (and cube / sphere / cylinder) returns nullopt.
std::optional<BreathShape> breath_burst_shape(const rules5e::SpellDef& def) noexcept;

// Damage for resolve_breath_look. nullopt when the spell deals no dice (a future
// condition breath still resolves by its action-id suffix).
std::optional<eng::iso2d::BreathDamage> breath_damage_of(const rules5e::SpellDef& def) noexcept;

void breath_set_clock(BreathFeedState& st, uint32_t now_ms);

// Newly committed events and the log entries committed with them.
void breath_note_committed(BreathFeedState& st, const eng::sim::Combat& combat,
                           std::span<const eng::sim::SimEvent> events,
                           std::span<const eng::sim::LogEntry> log);

void breath_copy(const BreathFeedState& st, ViewModel& vm);

} // namespace slice
