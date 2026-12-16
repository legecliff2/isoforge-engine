#include "jump_recover.hpp"

#include <map>
#include <utility>

#include "iso2d/jump_hop.hpp"
#include "sim/events.hpp"

namespace slice {
namespace {

using rules5e::ActionKind;
using rules5e::EventKind;

bool trailing_kind(EventKind k) noexcept {
    switch (k) {
    case EventKind::CheckRolled:
    case EventKind::ConditionAdded:
    case EventKind::ConditionRemoved:
    case EventKind::SavingThrowRolled:
    case EventKind::DamageDealt:
    case EventKind::SpellResolved:
        return true;
    default:
        return false;
    }
}

// The first depth-0 rules event that opens this logged request. Later effects of the
// same request (a landing check, a condition) are not markers, so they stay in its span.
bool is_marker(const eng::sim::SimEvent& e, const eng::sim::LogEntry& entry) noexcept {
    if (e.kind != eng::sim::SimEvent::Kind::Rules || e.rules.reaction_depth != 0) return false;
    const auto actor = entry.step.request.actor;
    const EventKind ek = e.rules.kind;
    const bool mine = e.rules.actor == actor;
    switch (entry.step.request.kind) {
    case ActionKind::Move:
        return mine && (ek == EventKind::Moved || ek == EventKind::MoveInterrupted);
    case ActionKind::Dodge: return mine && ek == EventKind::Dodged;
    case ActionKind::Dash: return mine && ek == EventKind::Dashed;
    case ActionKind::Disengage: return mine && ek == EventKind::Disengaged;
    case ActionKind::StandUp: return mine && ek == EventKind::StoodUp;
    case ActionKind::EndTurn: return mine && ek == EventKind::TurnEnded;
    case ActionKind::Attack:
    case ActionKind::OpportunityAttack:
        return mine && ek == EventKind::AttackResolved;
    case ActionKind::CastSpell:
        return mine && (ek == EventKind::SpellCast || ek == EventKind::ActionUsed);
    case ActionKind::Heal: return mine && ek == EventKind::Healed;
    case ActionKind::AbilityCheck: return mine && ek == EventKind::CheckRolled;
    case ActionKind::Help: return mine && ek == EventKind::Helped;
    case ActionKind::Hide: return mine && ek == EventKind::Hid;
    case ActionKind::Ready: return mine && ek == EventKind::Readied;
    case ActionKind::UseFeature: return mine && ek == EventKind::FeatureUsed;
    case ActionKind::LegendaryAction: return mine && ek == EventKind::LegendaryActionUsed;
    case ActionKind::EndConcentration: return mine && ek == EventKind::ConcentrationEnded;
    case ActionKind::CommandSummons: return mine && ek == EventKind::Commanded;
    case ActionKind::Revert: return mine && ek == EventKind::Reverted;
    default:
        return mine && !trailing_kind(ek);
    }
}

std::size_t find_marker(std::span<const eng::sim::SimEvent> events, std::size_t from,
                        const eng::sim::LogEntry& entry) {
    for (std::size_t i = from; i < events.size(); ++i)
        if (is_marker(events[i], entry)) return i;
    return events.size();
}

struct Built {
    uint32_t actor = 0;
    JumpHopView hop;
    std::size_t log_index = 0;
};

} // namespace

std::vector<RecoveredJump> recover_jump_hops(std::span<const eng::sim::SimEvent> events,
                                             std::span<const eng::sim::LogEntry> log,
                                             std::span<const HopOrigin> origins) {
    std::map<uint32_t, eng::Vec2i> pos;
    for (const HopOrigin& o : origins) pos[o.id] = o.tile;

    auto place = [&](const eng::sim::SimEvent& e) {
        if (e.kind == eng::sim::SimEvent::Kind::TokenSpawned && pos.find(e.actor) == pos.end())
            pos[e.actor] = e.tile;
        if (e.kind == eng::sim::SimEvent::Kind::TileMoved) pos[e.actor] = e.tile;
    };

    std::vector<std::size_t> begin(log.size());
    std::size_t cursor = 0;
    for (std::size_t i = 0; i < log.size(); ++i) {
        begin[i] = find_marker(events, cursor, log[i]);
        if (begin[i] < events.size()) cursor = begin[i] + 1;
    }

    const std::size_t prefix = log.empty() ? events.size() : begin[0];
    for (std::size_t i = 0; i < prefix && i < events.size(); ++i) place(events[i]);

    std::map<uint32_t, Built> open;
    std::vector<Built> done;

    auto finish = [&](uint32_t id) {
        auto it = open.find(id);
        if (it == open.end()) return;
        done.push_back(std::move(it->second));
        open.erase(it);
    };

    for (std::size_t i = 0; i < log.size(); ++i) {
        const eng::sim::LogEntry& entry = log[i];
        const uint32_t actor = entry.step.request.actor;
        if (begin[i] >= events.size()) {
            finish(actor);
            continue;
        }
        std::size_t end = events.size();
        if (i + 1 < log.size() && begin[i + 1] > begin[i] && begin[i + 1] <= events.size())
            end = begin[i + 1];

        for (std::size_t e = begin[i]; e < end; ++e) {
            const eng::sim::SimEvent& ev = events[e];
            if (ev.kind == eng::sim::SimEvent::Kind::Rules && ev.rules.reaction_depth == 0 &&
                ev.rules.kind == EventKind::Moved && (ev.rules.c & eng::sim::kMovedJump) == 0)
                finish(ev.rules.actor);
        }

        const uint8_t kind = entry.step.request.jump_kind;
        const bool jump_req = entry.step.request.kind == ActionKind::Move && (kind == 1 || kind == 2);
        int moved_a = 0;
        std::size_t moved_at = begin[i];
        bool saw = false;
        std::vector<eng::Vec2i> tiles;
        for (std::size_t e = begin[i]; e < end; ++e) {
            const eng::sim::SimEvent& ev = events[e];
            if (ev.kind == eng::sim::SimEvent::Kind::TokenSpawned && pos.find(ev.actor) == pos.end())
                pos[ev.actor] = ev.tile;
            if (ev.kind == eng::sim::SimEvent::Kind::Rules && ev.rules.reaction_depth == 0 &&
                ev.rules.kind == EventKind::Moved && ev.rules.actor == actor &&
                (ev.rules.c & eng::sim::kMovedJump) != 0) {
                saw = true;
                moved_a = ev.rules.a;
                moved_at = e;
            }
            if (ev.kind == eng::sim::SimEvent::Kind::TileMoved && ev.actor == actor)
                tiles.push_back(ev.tile);
            else if (ev.kind == eng::sim::SimEvent::Kind::TileMoved)
                pos[ev.actor] = ev.tile;
        }

        if (jump_req && saw && tiles.empty() && kind == 2) {
            finish(actor);
            auto at = pos.find(actor);
            if (at == pos.end()) continue;
            Built b;
            b.actor = actor;
            b.log_index = i;
            b.hop.high = true;
            b.hop.path.push_back(at->second);
            b.hop.arc_ft = eng::iso2d::altitude_presented_ft(moved_a);
            if (b.hop.arc_ft <= 0) b.hop.arc_ft = eng::iso2d::kJumpHopArcFt;
            b.hop.stamp = uint32_t(moved_at + 1);
            done.push_back(std::move(b));
            continue;
        }
        if (jump_req && saw && !tiles.empty()) {
            auto at = pos.find(actor);
            if (at == pos.end()) continue;
            Built& run = open[actor];
            if (run.hop.path.empty()) {
                run.actor = actor;
                run.hop.path.push_back(at->second);
                run.hop.arc_ft = eng::iso2d::kJumpHopArcFt;
                run.hop.high = false;
            }
            for (const eng::Vec2i t : tiles) {
                run.hop.path.push_back(t);
                at->second = t;
            }
            run.log_index = i;
            run.hop.stamp = uint32_t(moved_at + 1);
            continue;
        }

        finish(actor);
        for (std::size_t e = begin[i]; e < end; ++e) place(events[e]);
    }
    for (auto it = open.begin(); it != open.end();) {
        done.push_back(std::move(it->second));
        it = open.erase(it);
    }

    std::map<uint32_t, std::size_t> last;
    for (std::size_t i = 0; i < log.size(); ++i) last[log[i].step.request.actor] = i;

    std::vector<RecoveredJump> out;
    out.reserve(done.size());
    for (Built& b : done) {
        if (b.hop.path.empty()) continue;
        auto it = last.find(b.actor);
        b.hop.active = it != last.end() && it->second == b.log_index;
        RecoveredJump r;
        r.actor = b.actor;
        r.hop = std::move(b.hop);
        out.push_back(std::move(r));
    }
    return out;
}

} // namespace slice
