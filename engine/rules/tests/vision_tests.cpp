// VERSION_BUMP_BATCH 7.2x: vision. Sim answers EncounterHooks::sight (pure, from the start-of-step state); rules apply
// unseen attackers / targets, the dim-light / light-obscurement Perception penalty, Hide (Stealth vs passive Perception,
// only while unseen; attacking reveals), the guessed tile against a hidden target, and the gaze's sight requirement.
// No hook = everyone sees everyone (goldens unchanged).
#include <doctest/doctest.h>

#include <map>
#include <memory>
#include <utility>
#include "spell_util.hpp"

using namespace enc;

namespace {

using SightMap = std::map<std::pair<CombatantId, CombatantId>, SightFacts>;   // (viewer, subject) -> facts; missing = SightFacts{}

std::function<SightFacts(const EncounterState&, const Combatant&, const Combatant&)> sight_hook(std::shared_ptr<SightMap> m) {
    return [m](const EncounterState&, const Combatant& v, const Combatant& t) {
        auto it = m->find({v.id, t.id});
        return it == m->end() ? SightFacts{} : it->second;
    };
}
SightFacts unseen() { SightFacts f; f.subject.light = Light::Dark; f.distance_ft = 30; return f; }   // in darkness

EncounterState fresh(uint64_t seed, std::shared_ptr<SightMap> m, CombatantId who = 1) {
    auto s = begin_encounter({pc(1, 200), monster(2)}, seed);
    if (m) s.hooks.sight_facts = sight_hook(m);
    end_turns_until(s, who);
    return s;
}
ActionRequest attack(CombatantId a, CombatantId t) { ActionRequest r{a, ActionKind::Attack, t}; r.target_within_5ft = true; return r; }
const Event* first(const std::vector<Event>& ev, EventKind k) {
    for (const auto& e : ev) if (e.kind == k) return &e;
    return nullptr;
}
bool same(const StepResult& a, const StepResult& b) {
    if (a.ok != b.ok || a.events.size() != b.events.size()) return false;
    for (std::size_t i = 0; i < a.events.size(); ++i)
        if (a.events[i].kind != b.events[i].kind || a.events[i].a != b.events[i].a || a.events[i].b != b.events[i].b ||
            a.events[i].c != b.events[i].c) return false;
    return true;
}
}  // namespace

TEST_CASE("vision: defaults; no hook means everyone sees everyone (same events as an all-default answer)") {
    Sight v;
    CHECK(v.can_see); CHECK(v.perceives); CHECK(v.sense == Sense::Sight);
    CHECK(v.light_at_subject == Light::Bright); CHECK(v.light_at_viewer == Light::Bright); CHECK(v.obscured == Obscured::None);
    ActionRequest r; CHECK_FALSE(r.has_guess);
    auto s0 = begin_encounter({pc(1), monster(2)}, 1);
    CHECK(sight(s0, 1, 2) == Sight{});
    CHECK_FALSE(has_hidden_state(s0));
    for (uint64_t seed = 0; seed < 20; ++seed) {
        auto a = fresh(seed, nullptr); auto b = fresh(seed, std::make_shared<SightMap>());
        CHECK(same(step(a, attack(1, 2)), step(b, attack(1, 2))));
    }
}

TEST_CASE("vision: an unseen attacker has advantage (as a hidden one), an unseen target gives disadvantage (as blinded)") {
    auto m = std::make_shared<SightMap>(SightMap{{{2, 1}, unseen()}});   // the monster can't see the pc
    auto n = std::make_shared<SightMap>(SightMap{{{1, 2}, unseen()}});   // the pc can't see the monster
    int differ = 0;
    for (uint64_t seed = 0; seed < 60; ++seed) {
        auto a = fresh(seed, m);
        auto ref = fresh(seed, nullptr); mut(ref, 1).stealth_total = 30;   // legacy hidden attacker: advantage
        auto ra = step(a, attack(1, 2)), rr = step(ref, attack(1, 2));
        CHECK(same(ra, rr));
        auto d = fresh(seed, n);
        auto bl = fresh(seed, nullptr); add_condition(mut(bl, 1), Condition::Blinded);   // blinded attacker: disadvantage
        CHECK(same(step(d, attack(1, 2)), step(bl, attack(1, 2))));
        auto plain = fresh(seed, nullptr);
        differ += int(!same(ra, step(plain, attack(1, 2))));
    }
    CHECK(differ > 0);
}

TEST_CASE("vision: dim light / light obscurement: sight-based Perception at disadvantage, passive -5") {
    Sight v; CHECK(passive_sight_penalty(v) == 0);
    { SightFacts f; f.subject.light = Light::Dim; const Sight d = derive_sight(pc(1), f);   // dim = lightly obscured
      CHECK(d.obscured == Obscured::Light); CHECK(sight_perception_disadvantage(d)); CHECK(passive_sight_penalty(d) == -5); }
    v.light_at_subject = Light::Bright; v.obscured = Obscured::Light; CHECK(passive_sight_penalty(v) == -5);
    v.sense = Sense::Blindsight; CHECK(passive_sight_penalty(v) == 0);   // not a sight-based check
}

TEST_CASE("vision: Hide only while unseen; Stealth vs passive Perception (with the dim-light -5); 0xC5 state") {
    auto m = std::make_shared<SightMap>();
    auto s = fresh(3, m);
    mut(s, 1).abilities.score[size_t(Ability::Dex)] = 30;   // Stealth >= 11
    REQUIRE(step(s, {1, ActionKind::Hide}).ok);   // seen: no hiding
    CHECK(s.hidden.empty()); CHECK(mut(s, 1).stealth_total == 0);
    end_turns_until(s, 2); end_turns_until(s, 1);
    (*m)[{2, 1}] = unseen();
    mut(s, 2).abilities.score[size_t(Ability::Wis)] = 1;   // passive 5
    const uint64_t before = hidden_digest(s);
    REQUIRE(step(s, {1, ActionKind::Hide}).ok);
    REQUIRE(s.hidden.size() == 1);
    CHECK(is_hidden_from(s, 1, 2)); CHECK(has_hidden_state(s)); CHECK(hidden_digest(s) != before);
    CHECK(mut(s, 1).stealth_total == 0);   // the hook path replaces the legacy flag

    auto t = fresh(3, m);   // a passive Perception just above the roll: hidden only without dim light
    mut(t, 1).abilities.score[size_t(Ability::Dex)] = 10;
    mut(t, 2).abilities.score[size_t(Ability::Wis)] = 30;   // passive 20; with dim light 15
    int dim_only = 0;
    for (uint64_t seed = 0; seed < 60; ++seed) {
        auto u = fresh(seed, m); mut(u, 1).abilities.score[size_t(Ability::Dex)] = 10; mut(u, 2).abilities.score[size_t(Ability::Wis)] = 30;
        auto r = step(u, {1, ActionKind::Hide}); REQUIRE(r.ok);
        const int total = first(r.events, EventKind::Hid)->a;
        CHECK(is_hidden_from(u, 1, 2) == (total >= 20));
        SightFacts dim = unseen(); dim.line_of_sight = false; dim.subject.light = Light::Dim;   // behind a wall, dim tile
        auto md = std::make_shared<SightMap>(SightMap{{{2, 1}, dim}});
        auto w = fresh(seed, md); mut(w, 1).abilities.score[size_t(Ability::Dex)] = 10; mut(w, 2).abilities.score[size_t(Ability::Wis)] = 30;
        REQUIRE(step(w, {1, ActionKind::Hide}).ok);
        CHECK(is_hidden_from(w, 1, 2) == (total >= 15));
        dim_only += int(is_hidden_from(w, 1, 2) && !is_hidden_from(u, 1, 2));
    }
    CHECK(dim_only > 0);
}

TEST_CASE("vision: attacking reveals; seen at a step's start ends hiding") {
    auto m = std::make_shared<SightMap>(SightMap{{{2, 1}, unseen()}});
    auto s = fresh(4, m);
    s.hidden.push_back({1, 2, 25});
    REQUIRE(step(s, attack(1, 2)).ok);
    CHECK(s.hidden.empty());

    auto t = fresh(4, m);
    t.hidden.push_back({1, 2, 25});
    REQUIRE(step(t, {1, ActionKind::Dodge}).ok);
    CHECK(is_hidden_from(t, 1, 2));   // still unseen
    m->erase({2, 1});                 // now it sees the pc
    REQUIRE(step(t, {1, ActionKind::EndTurn}).ok);
    CHECK_FALSE(is_hidden_from(t, 1, 2));
}

TEST_CASE("vision: an attack on a hidden target needs a guessed tile; a wrong guess misses") {
    auto m = std::make_shared<SightMap>(SightMap{{{1, 2}, unseen()}});
    for (uint64_t seed = 0; seed < 30; ++seed) {
        auto s = fresh(seed, m);
        s.hidden.push_back({2, 1, 25});
        auto no = step(s, attack(1, 2));
        CHECK_FALSE(no.ok);
        CHECK(no.error == "target is hidden: guess its tile (has_guess)");
        s.hooks.guess_correct = [](const EncounterState&, const Combatant&, const Combatant&, int32_t x, int32_t y) { return x == 3 && y == 4; };
        auto wrong = attack(1, 2); wrong.has_guess = true; wrong.guess_x = 9; wrong.guess_y = 9;
        auto w = step(s, wrong);
        REQUIRE(w.ok);
        const Event* e = first(w.events, EventKind::AttackResolved);
        REQUIRE(e); CHECK((e->c & 1) == 0);
        CHECK(first(w.events, EventKind::DamageDealt) == nullptr);
    }
    int hits = 0;
    for (uint64_t seed = 0; seed < 30; ++seed) {
        auto s = fresh(seed, m);
        s.hidden.push_back({2, 1, 25});
        s.hooks.guess_correct = [](const EncounterState&, const Combatant&, const Combatant&, int32_t x, int32_t y) { return x == 3 && y == 4; };
        auto right = attack(1, 2); right.has_guess = true; right.guess_x = 3; right.guess_y = 4;
        auto r = step(s, right);
        REQUIRE(r.ok);
        hits += int((first(r.events, EventKind::AttackResolved)->c & 1) != 0);
    }
    CHECK(hits > 0);
}

TEST_CASE("vision: a gaze needs the actor to see the gazer with sight; the hook replaces gaze_seen") {
    auto book = std::make_shared<SpellBook>(*spell_hooks().spells);
    const uint32_t kGaze = spell_id_of("test.gaze#vision");
    SpellDef b; b.id = kGaze; b.content_id = "test.gaze#vision"; b.is_spell = false; b.range_ft = 30;
    b.kind = SpellEffectKind::Save; b.save_ability = Ability::Con; b.fixed_dc = 30; b.applies_condition = true;
    b.condition = Condition::Restrained;
    REQUIRE(book->add(b));
    for (Sense sense : {Sense::Sight, Sense::Blindsight, Sense::Tremorsense}) {
        auto h = spell_hooks(); h.spells = book;
        auto v = pc(1, 200);
        if (sense == Sense::Blindsight) v.blindsight_ft = 60;
        if (sense == Sense::Tremorsense) v.tremorsense_ft = 60;
        auto g = monster(2); g.hp = g.hp_max = 200; g.gazes = {Combatant::Gaze{kGaze, 30}};
        auto s = begin_encounter({v, g}, 5, nullptr, h);
        end_turns_until(s, 2); end_turns_until(s, 1);
        if (!s.budget.gaze_pending) { end_turns_until(s, 2); end_turns_until(s, 1); }
        REQUIRE(s.budget.gaze_pending);
        auto m = std::make_shared<SightMap>();
        SightFacts f; f.distance_ft = 30; if (sense != Sense::Sight) f.subject.light = Light::Dark; (*m)[{1, 2}] = f;
        s.hooks.sight_facts = sight_hook(m);
        REQUIRE(sight(s, 1, 2).sense == sense);
        ActionRequest r{1, ActionKind::GazeResponse};   // no gaze_seen: the hook decides
        REQUIRE(step(s, r).ok);
        CHECK(find(s, 1)->has(Condition::Restrained) == (sense == Sense::Sight));
    }
}

TEST_CASE("vision senses: darkvision (dim -> bright, dark -> dim within range)") {
    Combatant v = pc(1); v.darkvision_ft = 60;
    SightFacts f; f.distance_ft = 60; f.subject.light = Light::Dim;
    auto r = derive_sight(v, f);
    CHECK(r.sense == Sense::Sight); CHECK(r.light_at_subject == Light::Bright); CHECK(passive_sight_penalty(r) == 0);
    f.subject.light = Light::Dark; r = derive_sight(v, f);
    CHECK(r.can_see); CHECK(r.light_at_subject == Light::Dim); CHECK(passive_sight_penalty(r) == -5);
    f.distance_ft = 65; r = derive_sight(v, f);   // out of range: darkness
    CHECK_FALSE(r.can_see); CHECK(r.sense == Sense::None); CHECK(r.perceives);   // still hears it
    Combatant n = pc(2); f.distance_ft = 10; f.subject.light = Light::Dim;   // no darkvision: dim stays dim
    r = derive_sight(n, f); CHECK(r.can_see); CHECK(passive_sight_penalty(r) == -5);
    f.subject.light = Light::Bright; f.viewer.light = Light::Dark;   // a lit subject seen from darkness
    r = derive_sight(n, f); CHECK(r.sense == Sense::Sight); CHECK(r.light_at_viewer == Light::Dark);
}

TEST_CASE("vision senses: normal sight blocked by Blinded, line of sight, heavy obscurement, invisibility; light obscurement penalty") {
    Combatant v = pc(1); SightFacts f; f.distance_ft = 10;
    CHECK(derive_sight(v, f) == Sight{});
    { SightFacts g = f; g.line_of_sight = false; CHECK_FALSE(derive_sight(v, g).can_see); }
    { SightFacts g = f; g.subject.obscured = Obscured::Heavy; CHECK_FALSE(derive_sight(v, g).can_see); }
    { SightFacts g = f; g.subject_invisible = true; CHECK_FALSE(derive_sight(v, g).can_see); CHECK(derive_sight(v, g).perceives); }
    { SightFacts g = f; g.subject.obscured = Obscured::Light; auto r = derive_sight(v, g); CHECK(r.can_see); CHECK(passive_sight_penalty(r) == -5); }
    Combatant b = v; add_condition(b, Condition::Blinded);
    CHECK_FALSE(derive_sight(b, f).can_see);
    Combatant d = b; add_condition(d, Condition::Deafened);
    CHECK_FALSE(derive_sight(d, f).perceives);
    SightFacts quiet = f; quiet.audible = false; CHECK_FALSE(derive_sight(b, quiet).perceives);
}

TEST_CASE("vision senses: truesight (darkness, invisible; not Blinded, needs line of sight, range)") {
    Combatant v = pc(1); v.truesight_ft = 120;
    SightFacts f; f.distance_ft = 100; f.subject.light = Light::Dark; f.subject_invisible = true;
    CHECK(derive_sight(v, f).sense == Sense::Truesight);
    f.distance_ft = 130; CHECK(derive_sight(v, f).sense == Sense::None);
    f.distance_ft = 100; f.line_of_sight = false; CHECK(derive_sight(v, f).sense == Sense::None);
    f.line_of_sight = true; add_condition(v, Condition::Blinded); CHECK(derive_sight(v, f).sense == Sense::None);
}

TEST_CASE("vision senses: blindsight (ignores light, obscurement, invisibility and Blinded; range); not sight-based Perception") {
    Combatant v = pc(1); v.blindsight_ft = 10; add_condition(v, Condition::Blinded);
    SightFacts f; f.distance_ft = 10; f.subject.light = Light::Dim; f.subject.obscured = Obscured::Heavy; f.subject_invisible = true;
    auto r = derive_sight(v, f);
    CHECK(r.sense == Sense::Blindsight); CHECK(r.can_see); CHECK(passive_sight_penalty(r) == 0);
    f.distance_ft = 15; CHECK(derive_sight(v, f).sense == Sense::None);
}

TEST_CASE("vision senses: tremorsense (range, the subject touching the same surface)") {
    Combatant v = pc(1); v.tremorsense_ft = 60;
    SightFacts f; f.distance_ft = 40; f.line_of_sight = false;
    CHECK(derive_sight(v, f).sense == Sense::Tremorsense);
    f.subject_grounded = false; CHECK(derive_sight(v, f).sense == Sense::None);   // flying
    f.subject_grounded = true; f.distance_ft = 70; CHECK(derive_sight(v, f).sense == Sense::None);
    f.distance_ft = 40; f.line_of_sight = true; CHECK(derive_sight(v, f).sense == Sense::Sight);   // sight first
}

TEST_CASE("vision senses: the derived answer drives attacks (darkvision sees a creature in darkness: no disadvantage)") {
    auto m = std::make_shared<SightMap>(SightMap{{{1, 2}, unseen()}});
    for (uint64_t seed = 0; seed < 30; ++seed) {
        auto dv = fresh(seed, m); mut(dv, 1).darkvision_ft = 60;
        auto plain = fresh(seed, nullptr);
        CHECK(same(step(dv, attack(1, 2)), step(plain, attack(1, 2))));
    }
}

TEST_CASE("vision lighting: magical darkness defeats darkvision, not truesight / blindsight; obscured = max(light, zones)") {
    Combatant v = pc(1); v.darkvision_ft = 60;
    SightFacts f; f.distance_ft = 20; f.subject.light = Light::Dark; f.subject.magical_darkness = true;
    auto r = derive_sight(v, f);
    CHECK_FALSE(r.can_see); CHECK(r.light_at_subject == Light::Dark); CHECK(r.obscured == Obscured::Heavy);
    Combatant t = v; t.truesight_ft = 30; CHECK(derive_sight(t, f).sense == Sense::Truesight); CHECK(derive_sight(t, f).obscured == Obscured::None);
    Combatant b = v; b.blindsight_ft = 30; CHECK(derive_sight(b, f).sense == Sense::Blindsight);
    SightFacts g; g.distance_ft = 20;   // bright tile inside a fog cloud: heavily obscured, light level unchanged
    g.subject.obscured = Obscured::Heavy;
    r = derive_sight(v, g); CHECK_FALSE(r.can_see); CHECK(r.light_at_subject == Light::Bright); CHECK(r.obscured == Obscured::Heavy);
    g.subject.obscured = Obscured::None; g.between = Obscured::Light;   // light fog on the line
    r = derive_sight(v, g); CHECK(r.can_see); CHECK(r.obscured == Obscured::Light); CHECK(passive_sight_penalty(r) == -5);
    g.between = Obscured::None; g.subject.light = Light::Dim;   // dim = lightly obscured (darkvision lifts it to bright)
    CHECK(derive_sight(pc(2), g).obscured == Obscured::Light);
    CHECK(derive_sight(v, g).obscured == Obscured::None);
}

namespace {
// Wisdom (Perception) check of creature 1 (Sunlight Sensitivity set when `sensitive`) at a fixed seed; the senses it relies
// on and its subject (0 = none) as given. `mode` is the caller's own roll mode.
StepResult perception(uint64_t seed, bool sensitive, std::shared_ptr<SightMap> m, uint8_t senses, CombatantId target,
                      RollMode mode = RollMode::Normal) {
    auto s = fresh(seed, m);
    mut(s, 1).sunlight_sensitive = sensitive;
    ActionRequest r{1, ActionKind::AbilityCheck};
    r.skill = Skill::Perception;
    r.dc = 15;
    r.check_mode = mode;
    r.perception_senses = senses;
    r.target = target;
    return step(s, r);
}
}  // namespace

TEST_CASE("vision lighting: Sunlight Sensitivity (SRD 5.1: the creature itself in sunlight; never its target)") {
    SightFacts f; f.distance_ft = 5; f.viewer.sunlight = true;
    Combatant drow = pc(1); drow.sunlight_sensitive = true;
    auto r = derive_sight(drow, f);
    CHECK(r.viewer_in_sunlight); CHECK_FALSE(r.subject_in_sunlight);
    CHECK(sunlight_disadvantage(true, r)); CHECK_FALSE(sunlight_disadvantage(false, r));
    CHECK(passive_sight_penalty(r, true) == -5); CHECK(passive_sight_penalty(r, false) == 0);
    SightFacts g; g.subject.sunlight = true;   // only the target is in sunlight: not the creature
    const auto rg = derive_sight(drow, g);
    CHECK(rg.subject_in_sunlight); CHECK_FALSE(rg.viewer_in_sunlight);
    CHECK_FALSE(sunlight_disadvantage(true, rg)); CHECK(passive_sight_penalty(rg, true) == 0);
    Combatant bs = drow; bs.blindsight_ft = 30;
    SightFacts dark = f; dark.subject.light = Light::Dark;   // perceived by blindsight only: not sight-based
    CHECK(derive_sight(bs, dark).sense == Sense::Blindsight); CHECK(passive_sight_penalty(derive_sight(bs, dark), true) == 0);
}

TEST_CASE("vision lighting: Sunlight Sensitivity attack rolls (disadvantage only while the attacker is in sunlight)") {
    // (a) creature in sunlight, target in darkness. Darkvision keeps the target visible, so the only
    // attack-roll disadvantage is Sunlight Sensitivity (dim light does not impose it).
    SightFacts in_sun; in_sun.distance_ft = 5;
    in_sun.viewer.sunlight = true;  in_sun.viewer.light = Light::Bright;
    in_sun.subject.sunlight = false; in_sun.subject.light = Light::Dark;
    // (b) creature in darkness, target in sunlight. The target is visible (bright); no disadvantage.
    SightFacts target_sun; target_sun.distance_ft = 5;
    target_sun.viewer.sunlight = false; target_sun.viewer.light = Light::Dark;
    target_sun.subject.sunlight = true;  target_sun.subject.light = Light::Bright;
    {
        Combatant dv = pc(1); dv.sunlight_sensitive = true; dv.darkvision_ft = 60;
        const auto a = derive_sight(dv, in_sun);
        CHECK(a.viewer_in_sunlight); CHECK_FALSE(a.subject_in_sunlight);
        CHECK(a.can_see); CHECK(sunlight_disadvantage(true, a));
        const auto b = derive_sight(dv, target_sun);
        CHECK_FALSE(b.viewer_in_sunlight); CHECK(b.subject_in_sunlight);
        CHECK(b.can_see); CHECK_FALSE(sunlight_disadvantage(true, b));
    }
    auto m = std::make_shared<SightMap>(SightMap{{{1, 2}, in_sun}});
    auto t = std::make_shared<SightMap>(SightMap{{{1, 2}, target_sun}});
    // One attack by creature 1 at a fixed seed (a fresh encounter each time: a step changes the state).
    auto swing = [&](uint64_t seed, std::shared_ptr<SightMap> facts, bool sensitive, bool blinded = false) {
        auto s = fresh(seed, facts);
        mut(s, 1).sunlight_sensitive = sensitive;
        mut(s, 1).darkvision_ft = 60;   // see the (a) target in darkness
        if (blinded) add_condition(mut(s, 1), Condition::Blinded);   // attacks at disadvantage from another source
        return step(s, attack(1, 2));
    };
    int differ = 0;
    for (uint64_t seed = 0; seed < 60; ++seed) {
        const auto plain = swing(seed, nullptr, false);
        CHECK(same(swing(seed, m, true), swing(seed, nullptr, false, true)));   // in sunlight: the same disadvantage as a blinded attacker
        differ += int(!same(swing(seed, m, true), plain));
        CHECK(same(swing(seed, m, false), plain));       // not sensitive: unaffected in sunlight
        CHECK(same(swing(seed, t, true), plain));        // the target in sunlight, the attacker not: a normal roll
        CHECK(same(swing(seed, nullptr, true), plain));  // no sight hook: no sunlight facts, a normal roll
    }
    CHECK(differ > 0);
}

TEST_CASE("vision lighting: Sunlight Sensitivity Wisdom (Perception) checks that rely on sight") {
    SightFacts in_sun; in_sun.distance_ft = 5; in_sun.viewer.sunlight = true;
    SightFacts target_sun; target_sun.distance_ft = 5; target_sun.subject.sunlight = true;
    SightFacts shade; shade.distance_ft = 5;
    auto viewer_sun = std::make_shared<SightMap>(SightMap{{{1, 2}, in_sun}, {{1, 1}, in_sun}});
    auto subject_sun = std::make_shared<SightMap>(SightMap{{{1, 2}, target_sun}, {{1, 1}, shade}});
    auto none = std::make_shared<SightMap>(SightMap{{{1, 2}, shade}, {{1, 1}, shade}});
    int differ = 0;
    for (uint64_t seed = 0; seed < 60; ++seed) {
        const auto normal = perception(seed, false, nullptr, kKeenSight, 2);
        const auto dis = perception(seed, false, nullptr, kKeenSight, 2, RollMode::Disadvantage);
        differ += int(!same(normal, dis));
        // (c) sight-based Wisdom (Perception): disadvantage while the creature is in sunlight, none when it isn't.
        CHECK(same(perception(seed, true, viewer_sun, kKeenSight, 2), dis));
        // ... and with no subject: the creature's own tile still says it is in sunlight.
        CHECK(same(perception(seed, true, viewer_sun, kKeenSight, 0), dis));
        // A creature without the trait is unaffected by the same sunlight.
        CHECK(same(perception(seed, false, viewer_sun, kKeenSight, 2), normal));
        CHECK(same(perception(seed, false, viewer_sun, kKeenSight, 0), normal));
        // Not in sunlight: no disadvantage, whether or not the subject is in sunlight.
        CHECK(same(perception(seed, true, none, kKeenSight, 2), normal));
        CHECK(same(perception(seed, true, none, kKeenSight, 0), normal));
        CHECK(same(perception(seed, true, subject_sun, kKeenSight, 2), normal));
        CHECK(same(perception(seed, true, subject_sun, kKeenSight, 0), normal));
        // A check that does not rely on sight (hearing only) is unaffected even in sunlight.
        CHECK(same(perception(seed, true, viewer_sun, kKeenHearing, 2), perception(seed, false, viewer_sun, kKeenHearing, 2)));
        CHECK(same(perception(seed, true, viewer_sun, kKeenHearing, 0), perception(seed, false, viewer_sun, kKeenHearing, 0)));
        // No hook: no sunlight facts, normal.
        CHECK(same(perception(seed, true, nullptr, kKeenSight, 2), normal));
        CHECK(same(perception(seed, true, nullptr, kKeenSight, 0), normal));
    }
    CHECK(differ > 0);
}

TEST_CASE("vision lighting: dispels_light (SRD Darkness / Daylight level comparison)") {
    CHECK(dispels_light(2, 0));    // non-magical light
    CHECK(dispels_light(2, 1));    // Light (cantrip 0 / 1st)
    CHECK(dispels_light(2, 2));
    CHECK_FALSE(dispels_light(2, 3));   // Daylight is not dispelled by Darkness
    CHECK(dispels_light(3, 2));    // mirror: Daylight (3) dispels Darkness (2)
    CHECK_FALSE(dispels_light(3, 4));
}

TEST_CASE("Echolocation (§79): blindsight is off while Deafened and returns when it ends; other blindsight is untouched") {
    SightFacts dark; dark.distance_ft = 30; dark.subject.light = Light::Dark;   // sight fails; only blindsight perceives
    Combatant bat = monster(1); bat.blindsight_ft = 60; bat.echolocation = true;
    CHECK(bat.blindsight_in_use_ft() == 60);
    CHECK(derive_sight(bat, dark).sense == Sense::Blindsight);
    add_condition(bat, Condition::Deafened);
    CHECK(bat.blindsight_in_use_ft() == 0);
    CHECK(bat.blindsight_ft == 60);   // the stat itself is not rewritten
    Sight deaf = derive_sight(bat, dark);
    CHECK(deaf.sense == Sense::None); CHECK_FALSE(deaf.can_see); CHECK_FALSE(deaf.perceives);
    remove_condition(bat, Condition::Deafened);   // Deafened ends: the range is back
    CHECK(bat.blindsight_in_use_ft() == 60);
    CHECK(derive_sight(bat, dark).sense == Sense::Blindsight);

    // Control: blindsight with no Echolocation (shrieker, hunter shark, dragons) keeps working while Deafened.
    Combatant shark = monster(2); shark.blindsight_ft = 60;
    add_condition(shark, Condition::Deafened);
    CHECK(shark.blindsight_in_use_ft() == 60);
    CHECK(derive_sight(shark, dark).sense == Sense::Blindsight);
    CHECK(derive_sight(shark, dark).can_see);

    // Only blindsight is gated. A deafened echolocator keeps tremorsense, truesight and plain sight, and still loses nothing
    // while Blinded (Blinded does not touch blindsight).
    Combatant mixed = monster(3); mixed.blindsight_ft = 60; mixed.tremorsense_ft = 60; mixed.echolocation = true;
    add_condition(mixed, Condition::Deafened);
    CHECK(derive_sight(mixed, dark).sense == Sense::Tremorsense);   // tremorsense is a different sense: unchanged
    SightFacts airborne = dark; airborne.subject_grounded = false;
    CHECK(derive_sight(mixed, airborne).sense == Sense::None);      // and blindsight does not come back
    Combatant lit = monster(4); lit.blindsight_ft = 60; lit.echolocation = true; add_condition(lit, Condition::Deafened);
    SightFacts bright; bright.distance_ft = 30;
    CHECK(derive_sight(lit, bright).sense == Sense::Sight);
    Combatant blind_bat = monster(5); blind_bat.blindsight_ft = 60; blind_bat.echolocation = true;
    add_condition(blind_bat, Condition::Blinded);
    CHECK(derive_sight(blind_bat, dark).sense == Sense::Blindsight);

    // Range: blindsight clears obscurement inside it, so the dim-light penalty also follows the gate.
    SightFacts hazy; hazy.distance_ft = 30; hazy.subject.obscured = Obscured::Light;
    Combatant echo = monster(6); echo.blindsight_ft = 60; echo.echolocation = true;
    CHECK(passive_sight_penalty(derive_sight(echo, hazy)) == 0);
    add_condition(echo, Condition::Deafened);
    CHECK(passive_sight_penalty(derive_sight(echo, hazy)) == -5);
    remove_condition(echo, Condition::Deafened);
    CHECK(passive_sight_penalty(derive_sight(echo, hazy)) == 0);
}
