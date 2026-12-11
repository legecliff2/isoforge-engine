#include "breath_feed.hpp"

#include <utility>

#include "iso2d/breath_look.hpp"

namespace slice {

namespace {

static_assert(uint8_t(eng::iso2d::BreathDamage::Acid) == uint8_t(rules5e::DamageType::Acid));
static_assert(uint8_t(eng::iso2d::BreathDamage::Bludgeoning) == uint8_t(rules5e::DamageType::Bludgeoning));
static_assert(uint8_t(eng::iso2d::BreathDamage::Cold) == uint8_t(rules5e::DamageType::Cold));
static_assert(uint8_t(eng::iso2d::BreathDamage::Fire) == uint8_t(rules5e::DamageType::Fire));
static_assert(uint8_t(eng::iso2d::BreathDamage::Force) == uint8_t(rules5e::DamageType::Force));
static_assert(uint8_t(eng::iso2d::BreathDamage::Lightning) == uint8_t(rules5e::DamageType::Lightning));
static_assert(uint8_t(eng::iso2d::BreathDamage::Necrotic) == uint8_t(rules5e::DamageType::Necrotic));
static_assert(uint8_t(eng::iso2d::BreathDamage::Piercing) == uint8_t(rules5e::DamageType::Piercing));
static_assert(uint8_t(eng::iso2d::BreathDamage::Poison) == uint8_t(rules5e::DamageType::Poison));
static_assert(uint8_t(eng::iso2d::BreathDamage::Psychic) == uint8_t(rules5e::DamageType::Psychic));
static_assert(uint8_t(eng::iso2d::BreathDamage::Radiant) == uint8_t(rules5e::DamageType::Radiant));
static_assert(uint8_t(eng::iso2d::BreathDamage::Slashing) == uint8_t(rules5e::DamageType::Slashing));
static_assert(uint8_t(eng::iso2d::BreathDamage::Thunder) == uint8_t(rules5e::DamageType::Thunder));

void age(BreathFeedState& st) {
    std::vector<BreathBurstView> keep;
    keep.reserve(st.live.size());
    for (BreathBurstView& b : st.live) {
        const eng::iso2d::BreathLook& look = eng::iso2d::resolve_breath_look(b.look_key, b.damage);
        if (st.now_ms - b.start_ms >= eng::iso2d::breath_span_ms(look)) continue;
        keep.push_back(std::move(b));
    }
    st.live = std::move(keep);
}

} // namespace

std::optional<BreathShape> breath_burst_shape(const rules5e::SpellDef& def) noexcept {
    if (def.is_spell) return std::nullopt;
    if (!eng::iso2d::breath_id_ends_with_breath(def.content_id)) return std::nullopt;
    if (def.area == rules5e::AreaShape::Cone) return BreathShape::Cone;
    if (def.area == rules5e::AreaShape::Line) return BreathShape::Line;
    // No area, or a shape this overlay does not draw. Do not invent a cone or a line.
    return std::nullopt;
}

std::optional<eng::iso2d::BreathDamage> breath_damage_of(const rules5e::SpellDef& def) noexcept {
    if (def.dice.count == 0 && def.dice.sides == 0 && def.dice.bonus == 0) return std::nullopt;
    return eng::iso2d::BreathDamage(uint8_t(def.damage_type));
}

void breath_set_clock(BreathFeedState& st, uint32_t now_ms) {
    st.now_ms = now_ms;
    age(st);
}

void breath_note_committed(BreathFeedState& st, const eng::sim::Combat& combat,
                           std::span<const eng::sim::SimEvent> events, std::span<const eng::sim::LogEntry> log) {
    std::vector<uint8_t> used(log.size(), 0);
    for (size_t i = 0; i < events.size(); ++i) {
        const eng::sim::SimEvent& e = events[i];
        if (e.kind != eng::sim::SimEvent::Kind::Rules || e.rules.kind != rules5e::EventKind::ActionUsed) continue;
        if (e.rules.b != 0) continue;   // b = is_spell. A spell cone is not a breath.
        const uint32_t spell_id = uint32_t(e.rules.a);
        const rules5e::SpellDef* def = combat.spell_def(spell_id);
        if (!def) continue;
        const std::optional<BreathShape> shape = breath_burst_shape(*def);
        if (!shape) continue;
        const uint32_t actor = e.rules.actor;

        std::optional<eng::Vec2i> aim;
        for (size_t li = 0; li < log.size(); ++li) {
            if (used[li]) continue;
            const eng::sim::LogEntry& entry = log[li];
            const rules5e::ActionRequest& q = entry.step.request;
            if (q.kind != rules5e::ActionKind::CastSpell || q.actor != actor || q.spell_id != spell_id) continue;
            if (!entry.to) continue;   // aim flag: finish() stores the aim tile on LogEntry::to
            used[li] = 1;
            aim = *entry.to;
            break;
        }
        if (!aim) {
            for (size_t j = i + 1; j < events.size(); ++j) {
                const eng::sim::SimEvent& s = events[j];
                if (s.kind == eng::sim::SimEvent::Kind::Rules && s.rules.kind == rules5e::EventKind::ActionUsed) break;
                if (s.kind == eng::sim::SimEvent::Kind::SpellTarget && s.actor == actor && uint32_t(s.rules.a) == spell_id) {
                    aim = s.tile;
                    break;
                }
            }
        }
        if (!aim) continue;

        // Read-only. The tile list is the same template area_targets resolves. An empty
        // list draws nothing; it is not a reason to invent tiles.
        std::string preview_error;
        std::vector<eng::Vec2i> tiles = combat.area_preview(actor, *def, *aim, &preview_error);
        BreathBurstView burst;
        burst.look_key = def->content_id;
        burst.shape = *shape;
        burst.damage = breath_damage_of(*def);
        burst.origin = combat.pos(actor);
        const int foot = combat.footprint_size(actor);
        burst.footprint = foot > 0 ? foot : 1;
        burst.aim = *aim;
        burst.tiles = std::move(tiles);
        burst.start_ms = st.now_ms;
        st.live.push_back(std::move(burst));
    }
}

void breath_copy(const BreathFeedState& st, ViewModel& vm) {
    vm.frame_ms = st.now_ms;
    vm.breaths = st.live;
}

} // namespace slice
