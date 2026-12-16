#pragma once
// Read-only recovery of a jump hop from the committed stream and the log.
// docs/SIM_EVENTS.md: a run of depth-0 Moved events with kMovedJump, ended by another
// logged request of that actor. No new tag, no new event, nothing written back.
#include <cstdint>
#include <span>
#include <vector>

#include "base/math.hpp"
#include "sim/combat.hpp"
#include "view_model.hpp"

namespace slice {

struct HopOrigin {
    uint32_t id = 0;
    eng::Vec2i tile{};
};

struct RecoveredJump {
    uint32_t actor = 0;
    JumpHopView hop;
};

// `origins` are spawn tiles (and any caller-known start). TokenSpawned fills a summon
// the caller did not list. The returned hops are every completed run. `hop.active` is
// set only on a run that is still that actor's latest logged request, so a later Dodge
// or step does not replay it.
std::vector<RecoveredJump> recover_jump_hops(std::span<const eng::sim::SimEvent> events,
                                             std::span<const eng::sim::LogEntry> log,
                                             std::span<const HopOrigin> origins);

} // namespace slice
