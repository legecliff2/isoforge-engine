// Phase 3 SRD 5.1 Bestow Curse (docs/CONTENT_CONVENTIONS.md section 89, provisional): the cast-time curse choice
// (ActionRequest::curse_option, log_hash 0xF0 only when non-zero) and the four printed options, loaded from the specimen
// tests/validate/fixtures/phase3/bestow_curse.json. Remove Curse (D-5), the GM's alternative curse (D-6) and higher-level
// slots (D-7) are deferred; Magic Missile gets no extra damage (deferred, Rules ruling 2026-12-23).
#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <string>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {   // same definition as hash_fold_tests.cpp (ODR)
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
    static std::vector<LogEntry>& log(Combat& c) { return c.log_; }
    static std::vector<Combat::MaterialUse>& materials(Combat& c) { return c.materials_used_; }
};
}  // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::EventKind;
using rules5e::ModStat;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kCaster = "test.character.p3_caster";
const char* kGoblin = "srd51.monster.goblin";
const uint32_t kBc = rules5e::spell_id_of("srd51.spell.bestow_curse");
const uint32_t kSf = rules5e::spell_id_of("srd51.spell.sacred_flame");
const uint32_t kFb = rules5e::spell_id_of("srd51.spell.fireball");
const uint32_t kMm = rules5e::spell_id_of("srd51.spell.magic_missile");
const uint32_t kDm = rules5e::spell_id_of("srd51.spell.dispel_magic");
const uint32_t kBl = rules5e::spell_id_of("srd51.spell.bless");
const uint32_t kAa = rules5e::spell_id_of("srd51.spell.acid_arrow");
const uint32_t kPossess = rules5e::spell_id_of("srd51.monster.ghost#possession");
const char* kGhost = "srd51.monster.ghost";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json specimen() { return load_json("tests/validate/fixtures/phase3/bestow_curse.json"); }

const ContentLibrary& lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        auto e = x.add_spell(specimen());
        REQUIRE_MESSAGE(!e, (e ? *e : ""));
        Json h = load_json("content/packs/srd51.core/characters/cleric_level_5.json");
        h["id"] = kCaster;
        h["spellcasting"]["spells"] = Json::array({"srd51.spell.bestow_curse", "srd51.spell.sacred_flame", "srd51.spell.fireball",
                                                   "srd51.spell.magic_missile", "srd51.spell.dispel_magic", "srd51.spell.bless",
                                                   "srd51.spell.acid_arrow"});
        h["spellcasting"]["slots"] = {{"1", 4}, {"2", 3}, {"3", 2}, {"4", 2}};
        e = x.add(h, "character");
        REQUIRE_MESSAGE(!e, (e ? *e : ""));
        return x;
    }();
    return l;
}

struct Spawn { std::string archetype; int x, y; };
struct Fight {
    ecs::Registry reg;
    world::Chunk chunk{};
    std::optional<Combat> c;
    std::vector<CombatantId> id;
    uint64_t seed;
    explicit Fight(const std::vector<Spawn>& spawns, uint64_t seed_ = 3) : seed(seed_) {
        chunk.coord = {5, 5, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        for (std::size_t i = 0; i < spawns.size(); ++i)
            chunk.spawns.push_back({spawns[i].archetype, Vec2i{spawns[i].x, spawns[i].y}, world::spawn_stable_id(chunk.coord, uint32_t(i)), ""});
        chunk.content_hash = world::compute_content_hash(chunk);
        c = Combat::create(reg, chunk, lib(), seed);
        REQUIRE(c);
        for (const auto& sp : chunk.spawns) id.push_back(sp.stable_id);
    }
    rules5e::EncounterState& st() { return CombatTestAccess::state(*c); }
    rules5e::Combatant& who(std::size_t i) {
        for (auto& k : st().combatants) if (k.id == id[i]) return k;
        FAIL("no such combatant");
        return st().combatants.front();
    }
    SubmitResult settle(SubmitResult r) {
        while (r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    SubmitResult submit(const rules5e::ActionRequest& q) {
        Command x;
        x.request = q;
        return settle(c->submit(x));
    }
    void end_turn() { REQUIRE(submit({rules5e::current_actor(c->state()), ActionKind::EndTurn}).ok); }
    void advance_to(std::size_t i) {
        for (int k = 0; k < 12 && rules5e::current_actor(c->state()) != id[i]; ++k) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == id[i]);
    }
    void next_turn_of(std::size_t i) { end_turn(); advance_to(i); }
    rules5e::ActionRequest cast(uint32_t spell, std::size_t target, uint8_t level) const {
        rules5e::ActionRequest q{id[0], ActionKind::CastSpell, id[target]};
        q.spell_id = spell;
        q.spell_level = level;
        q.targets = {id[target]};
        return q;
    }
    rules5e::ActionRequest curse(std::size_t target, uint8_t option, uint8_t ability = 0) const {
        auto q = cast(kBc, target, 3);
        q.curse_option = option;
        q.mark_ability = ability;
        return q;
    }
    int rows(std::size_t target) const {
        int n = 0;
        for (const auto& m : c->state().modifiers) n += m.target == id[target] && m.spec.source == kBc;
        return n;
    }
    const rules5e::ActiveModifier* row(std::size_t target, ModStat stat) const {
        for (const auto& m : c->state().modifiers) if (m.target == id[target] && m.spec.stat == stat && m.spec.source == kBc) return &m;
        return nullptr;
    }
    bool cursed(std::size_t target) const { return rows(target) > 0; }
    void same_replay() {
        ecs::Registry reg2;
        std::string err;
        auto again = replay(reg2, chunk, lib(), seed, c->log(), &err);
        REQUIRE_MESSAGE(again, err);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
        CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
    }
};

void curse_lands(Fight& f, uint8_t option, uint8_t ability = 0) {
    f.advance_to(0);
    auto r = f.submit(f.curse(1, option, ability));
    REQUIRE_MESSAGE(r.ok, r.error);
    REQUIRE_MESSAGE(f.cursed(1), "seed " << f.seed << ": the target saved");
}

uint64_t seed_where_cursed(uint8_t option, uint8_t ability = 0) {
    for (uint64_t s = 1; s < 200; ++s) {
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        f.advance_to(0);
        auto r = f.submit(f.curse(1, option, ability));
        if (r.ok && f.cursed(1)) return s;
    }
    FAIL("no seed curses the target");
    return 0;
}

bool wis_save_of(const eng::sim::Combat& c, std::size_t from, CombatantId who, bool& failed) {
    bool seen = false;
    for (std::size_t i = from; i < c.events().size(); ++i) {
        const auto& e = c.events()[i];
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == who &&
            e.rules.target == CombatantId(rules5e::Ability::Wis)) { seen = true; failed = (e.rules.c & 1) == 0; }
    }
    return seen;
}
}  // namespace

// ---------------------------------------------------------------- loader

TEST_CASE("Phase 3 loader: Bestow Curse specimen; curse_options refusals; chosen ability allowed on saves") {
    const auto* bc = lib().spells()->find(kBc);
    REQUIRE(bc);
    CHECK(bc->curse_options);
    CHECK(bc->concentration);
    CHECK(bc->level == 3);
    CHECK(bc->has_modifier_save);
    CHECK(bc->modifier_save == rules5e::Ability::Wis);
    CHECK(bc->duration_rounds == 10);   // concentration, up to 1 minute
    auto bad = [](Json d, const std::string& want) {
        ContentLibrary x;
        auto e = x.add_spell(d);
        REQUIRE(e);
        INFO(*e);
        CHECK(e->find(want) != std::string::npos);
    };
    Json d = specimen();
    d["curse_options"] = false;
    bad(d, "curse_options must be true");
    d = specimen();
    d["duration"].erase("concentration");
    bad(d, "curse_options needs a concentration spell");
    d = specimen();
    d["effects"][0]["save"]["ability"] = "cha";
    bad(d, "curse_options needs save {ability: wis, dc: caster}");
    // C-1: a save modifier may name the chosen ability; other stats still may not
    d = specimen();
    d.erase("curse_options");
    d["effects"][0]["modifier"]["stat"] = "save";
    d["effects"][0]["modifier"]["ability"] = "chosen";
    { ContentLibrary x; auto e = x.add_spell(d); CHECK_MESSAGE(!e, (e ? *e : "")); }
    d["effects"][0]["modifier"]["stat"] = "attack_roll";
    bad(d, "modifier ability chosen: ability_check and save modifiers only");
}

// ---------------------------------------------------------------- chooser

TEST_CASE("Phase 3 chooser: the curse option is required and validated before anything is spent") {
    Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}});
    f.advance_to(0);
    const int slots = f.who(0).spell_slots[3];
    auto r = f.submit(f.curse(1, 0));
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("curse_option: 1..4") != std::string::npos);
    r = f.submit(f.curse(1, 5));
    CHECK_FALSE(r.ok);
    r = f.submit(f.curse(1, 1, 0));   // option 1 names an ability score
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("mark_ability") != std::string::npos);
    r = f.submit(f.curse(1, 1, 7));
    CHECK_FALSE(r.ok);
    r = f.submit(f.curse(1, 2, 2));   // other options take no ability
    CHECK_FALSE(r.ok);
    auto up = f.curse(1, 2);          // D-7: only a 3rd-level slot
    up.spell_level = 4;
    r = f.submit(up);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("higher-level slots are not available") != std::string::npos);
    auto other = f.cast(kBl, 0, 1);   // curse_option on a spell without curse options
    other.curse_option = 2;
    r = f.submit(other);
    CHECK_FALSE(r.ok);
    CHECK(r.error.find("no curse options") != std::string::npos);
    CHECK(f.who(0).spell_slots[3] == slots);
    CHECK(f.who(0).spell_slots[1] == 4);
    CHECK_FALSE(f.cursed(1));
}

TEST_CASE("Phase 3 chooser: curse_option is folded into log_hash only when non-zero") {
    const uint64_t s = seed_where_cursed(2);
    Fight a({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
    Fight b({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
    curse_lands(a, 2);
    curse_lands(b, 3);
    CHECK(a.c->log_hash() != b.c->log_hash());   // the choice is part of the log
    a.same_replay();
    b.same_replay();
    Fight g({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
    g.advance_to(0);
    REQUIRE(g.submit(g.cast(kSf, 1, 0)).ok);
    for (const auto& e : CombatTestAccess::log(*g.c)) CHECK(e.step.request.curse_option == 0);
    g.same_replay();
}

// ---------------------------------------------------------------- option 1

TEST_CASE("Phase 3 option 1: disadvantage on ability checks and saving throws made with the chosen ability") {
    for (uint8_t ab = 1; ab <= 6; ++ab) {
        const uint64_t s = seed_where_cursed(1, ab);
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        curse_lands(f, 1, ab);
        const auto* chk = f.row(1, ModStat::AbilityCheck);
        const auto* sav = f.row(1, ModStat::Save);
        REQUIRE(chk);
        REQUIRE(sav);
        CHECK(chk->spec.mode == rules5e::RollMode::Disadvantage);
        CHECK(sav->spec.mode == rules5e::RollMode::Disadvantage);
        CHECK(chk->spec.has_ability);
        CHECK(sav->spec.has_ability);
        CHECK(int(chk->spec.ability) == ab - 1);
        CHECK(int(sav->spec.ability) == ab - 1);
        CHECK(chk->spec.concentration);
        CHECK(sav->spec.concentration);
        CHECK(f.rows(1) == 2);
        f.same_replay();
    }
}

// ---------------------------------------------------------------- option 2

TEST_CASE("Phase 3 option 2: disadvantage on the target's attack rolls against the caster only") {
    const uint64_t s = seed_where_cursed(2);
    Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 12, 10}}, s);
    curse_lands(f, 2);
    const auto* m = f.row(1, ModStat::AttackRoll);
    REQUIRE(m);
    CHECK(m->spec.mode == rules5e::RollMode::Disadvantage);
    REQUIRE(m->spec.when.size() == 1);
    CHECK(m->spec.when[0].kind == rules5e::PredicateKind::SubjectIsCaster);
    CHECK(m->caster == f.id[0]);
    f.next_turn_of(1);
    rules5e::ActionRequest atk{f.id[1], ActionKind::Attack, f.id[0]};
    atk.attack_index = 0;
    auto r = f.submit(atk);
    CHECK_MESSAGE(r.ok, r.error);
    CHECK(f.cursed(1));
    f.same_replay();
}

// ---------------------------------------------------------------- option 3

TEST_CASE("Phase 3 option 3: start-of-turn Wisdom save; a failure wastes the action, a success keeps the curse") {
    int seen_fail = 0, seen_success = 0;
    for (uint64_t s = 1; s < 80 && (seen_fail < 2 || seen_success < 2); ++s) {
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        f.advance_to(0);
        auto r = f.submit(f.curse(1, 3));
        if (!r.ok || !f.cursed(1)) continue;
        REQUIRE(f.row(1, ModStat::CurseWastedAction));
        const std::size_t before = f.c->events().size();
        f.next_turn_of(1);
        bool failed = false;
        const bool saved = wis_save_of(*f.c, before, f.id[1], failed);
        CHECK(saved);
        CHECK(f.cursed(1));                                   // neither result ends the curse
        CHECK(f.who(0).concentration_spell == kBc);
        if (saved && failed) {
            ++seen_fail;
            CHECK_FALSE(f.st().budget.action);
            CHECK(f.st().budget.action_lost);
            CHECK(f.st().budget.bonus_action);
            CHECK(f.st().budget.movement_ft > 0);
            auto dodge = f.submit({f.id[1], ActionKind::Dodge});
            CHECK_FALSE(dodge.ok);                            // no action this turn
        } else if (saved) {
            ++seen_success;
            CHECK(f.st().budget.action);
            CHECK_FALSE(f.st().budget.action_lost);
        }
        const std::size_t b2 = f.c->events().size();
        f.next_turn_of(1);
        bool failed2 = false;
        wis_save_of(*f.c, b2, f.id[1], failed2);
        CHECK(f.st().budget.action == !failed2);              // back next turn unless it fails again
        CHECK(f.cursed(1));
        f.same_replay();
    }
    CHECK(seen_fail >= 1);
    CHECK(seen_success >= 1);
}

// ---------------------------------------------------------------- duration and ending

TEST_CASE("Phase 3: the curse ends with concentration, with Dispel Magic, and after 1 minute") {
    const uint64_t s = seed_where_cursed(1, 2);
    {   // a new concentration spell ends it
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        curse_lands(f, 1, 2);
        f.next_turn_of(0);
        REQUIRE(f.submit(f.cast(kBl, 0, 1)).ok);
        CHECK_FALSE(f.cursed(1));
        f.same_replay();
    }
    {   // Dispel Magic ends it
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        curse_lands(f, 1, 2);
        f.next_turn_of(0);
        auto r = f.submit(f.cast(kDm, 1, 3));
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK_FALSE(f.cursed(1));
        CHECK(f.who(0).concentration_spell != kBc);
        f.same_replay();
    }
    {   // concentration, up to 1 minute
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        curse_lands(f, 1, 2);
        const int start = f.st().round;
        int steps = 0;
        while (f.cursed(1) && steps < 80) { f.end_turn(); ++steps; }
        CHECK_FALSE(f.cursed(1));
        MESSAGE("curse ended after ", f.st().round - start, " rounds");
        CHECK(f.st().round - start >= 9);
        CHECK(f.st().round - start <= 11);
        CHECK(f.who(0).concentration_spell != kBc);
        f.same_replay();
    }
}

// ---------------------------------------------------------------- option 4

namespace {
struct Hit { int dealt = 0; bool saved = false; bool save_seen = false; bool attack_hit = false; };
using Tweak = void (*)(rules5e::Combatant&);   // a change to the cursed goblin just before the follow-up
Hit damage_to(const Combat& c, std::size_t from, CombatantId who) {
    Hit h;
    for (std::size_t i = from; i < c.events().size(); ++i) {
        const auto& e = c.events()[i];
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::DamageDealt && e.rules.target == who) h.dealt += e.rules.a;
        if (e.rules.kind == EventKind::AttackResolved && e.rules.target == who) h.attack_hit = (e.rules.c & 1) != 0;
        if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == who) { h.save_seen = true; h.saved = (e.rules.c & 1) != 0; }
    }
    return h;
}
const uint32_t kNecrotic = rules5e::bit(rules5e::DamageType::Necrotic);
// The extra 1d8 is necrotic and the follow-up damage is not, so the same fight with the target immune to necrotic
// loses exactly the extra. Both fights share the seed and the same curse cast, so every other roll matches.
Hit follow_up(Fight& f, uint32_t spell, uint8_t level, bool attack = false, Tweak tweak = nullptr) {
    f.next_turn_of(0);
    f.who(1).hp = f.who(1).hp_max = 500;
    f.who(1).ac = 1;
    if (tweak) tweak(f.who(1));
    const std::size_t before = f.c->events().size();
    if (attack) {
        rules5e::ActionRequest q{f.id[0], ActionKind::Attack, f.id[1]};
        q.attack_index = 0;
        auto r = f.submit(q);
        REQUIRE_MESSAGE(r.ok, r.error);
    } else {
        auto r = f.submit(f.cast(spell, 1, level));
        REQUIRE_MESSAGE(r.ok, r.error);
    }
    return damage_to(*f.c, before, f.id[1]);
}
// Runs the cursed fight twice (necrotic immune / not). Returns false when the curse did not land.
bool cursed_pair(uint64_t s, uint8_t option, Hit& immune, Hit& normal, uint32_t spell, uint8_t level, bool attack = false,
                 Tweak tweak = nullptr) {
    Hit out[2];
    for (int k = 0; k < 2; ++k) {
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        f.advance_to(0);
        auto r = f.submit(f.curse(1, option));
        if (!r.ok || !f.cursed(1)) return false;
        if (k == 0) f.who(1).immunities |= kNecrotic;
        out[k] = follow_up(f, spell, level, attack, tweak);
    }
    immune = out[0];
    normal = out[1];
    return true;
}
}  // namespace

TEST_CASE("Phase 3 option 4: the caster's save spells deal an extra 1d8 necrotic; halved on a save for half, none on a save for none") {
    int half_seen = 0, fail_seen = 0, none_seen = 0, sf_fail = 0, half_max = 0;
    for (uint64_t s = 1; s < 60; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, kFb, 3)) continue;
        REQUIRE(im.save_seen);
        CHECK(im.saved == no.saved);
        const int extra = no.dealt - im.dealt;
        INFO("seed " << s << " saved " << im.saved << " immune " << im.dealt << " normal " << no.dealt);
        if (im.saved) {   // half damage: the extra is halved too (Design ruling)
            ++half_seen;
            CHECK(extra >= 0);
            CHECK(extra <= 4);   // 1d8 halved, rounded down
            half_max = std::max(half_max, extra);
        } else {
            ++fail_seen;
            CHECK(extra >= 1);
            CHECK(extra <= 8);
        }
    }
    CHECK(half_seen >= 1);
    CHECK(half_max >= 2);   // halved, not dropped
    CHECK(fail_seen >= 1);
    for (uint64_t s = 1; s < 60; ++s) {   // Sacred Flame: Dex save, no damage on a success
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, kSf, 0)) continue;
        if (!im.save_seen) continue;
        const int extra = no.dealt - im.dealt;
        INFO("seed " << s << " saved " << im.saved << " immune " << im.dealt << " normal " << no.dealt);
        if (im.saved) { ++none_seen; CHECK(im.dealt == 0); CHECK(no.dealt == 0); }
        else { ++sf_fail; CHECK(extra >= 1); CHECK(extra <= 8); }
    }
    CHECK(none_seen >= 1);
    CHECK(sf_fail >= 1);
}

TEST_CASE("Phase 3 option 4: Acid Arrow's half damage on a miss halves the extra") {
    int misses = 0, most = 0;
    for (uint64_t s = 1; s < 60; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, kAa, 2, false, [](rules5e::Combatant& t) { t.ac = 40; })) continue;
        if (no.attack_hit) continue;   // a natural 20
        ++misses;
        const int extra = no.dealt - im.dealt;
        INFO("seed " << s << " immune " << im.dealt << " normal " << no.dealt);
        CHECK(im.dealt >= 2);   // half of 4d4
        CHECK(im.dealt <= 8);
        CHECK(extra >= 0);
        CHECK(extra <= 4);
        most = std::max(most, extra);
    }
    CHECK(misses >= 1);
    CHECK(most >= 2);
}

TEST_CASE("Phase 3 option 4: an Acid Arrow hit adds the extra once, not again on the delayed damage") {
    int hits = 0;
    for (uint64_t s = 1; s < 60 && hits < 3; ++s) {
        Hit on_hit[2], tick[2];
        bool landed = true;
        for (int k = 0; k < 2 && landed; ++k) {
            Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
            f.advance_to(0);
            auto r = f.submit(f.curse(1, 4));
            if (!r.ok || !f.cursed(1)) { landed = false; break; }
            if (k == 0) f.who(1).immunities |= kNecrotic;
            on_hit[k] = follow_up(f, kAa, 2);
            if (!on_hit[k].attack_hit) { landed = false; break; }   // a natural 1
            const std::size_t mark = f.c->events().size();
            f.advance_to(1);
            f.end_turn();   // the end of the target's next turn: the delayed acid lands
            tick[k] = damage_to(*f.c, mark, f.id[1]);
            CHECK(f.cursed(1));   // still cursed when the delayed damage landed
        }
        if (!landed) continue;
        ++hits;
        INFO("seed " << s << " hit " << on_hit[0].dealt << "/" << on_hit[1].dealt << " tick " << tick[0].dealt << "/" << tick[1].dealt);
        CHECK(on_hit[1].dealt - on_hit[0].dealt >= 1);    // 1d8, doubled on a critical hit
        CHECK(on_hit[1].dealt - on_hit[0].dealt <= 16);
        CHECK(tick[0].dealt >= 2);                        // 2d4 acid
        CHECK(tick[1].dealt == tick[0].dealt);            // no extra on the tick
    }
    CHECK(hits >= 1);
}

TEST_CASE("Phase 3 option 4: Acid Arrow's delayed tick gets the extra if the curse landed after the hit") {
    int hits = 0;
    for (uint64_t s = 1; s < 80 && hits < 3; ++s) {
        Hit on_hit[2], tick[2];
        bool landed = true;
        for (int k = 0; k < 2 && landed; ++k) {
            Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
            f.advance_to(0);
            f.who(1).hp = f.who(1).hp_max = 500;
            f.who(1).ac = 1;
            if (k == 0) f.who(1).immunities |= kNecrotic;
            const std::size_t before = f.c->events().size();
            auto r = f.submit(f.cast(kAa, 1, 2));
            if (!r.ok) { landed = false; break; }
            on_hit[k] = damage_to(*f.c, before, f.id[1]);
            if (!on_hit[k].attack_hit) { landed = false; break; }   // a natural 1
            CHECK_FALSE(f.cursed(1));
            f.st().budget.extra_actions = 1;   // Action Surge window: curse after the hit, before the delayed tick
            auto c = f.submit(f.curse(1, 4));
            if (!c.ok || !f.cursed(1)) { landed = false; break; }
            const std::size_t mark = f.c->events().size();
            f.advance_to(1);
            f.end_turn();   // the end of the target's next turn: the delayed acid lands
            tick[k] = damage_to(*f.c, mark, f.id[1]);
            CHECK(f.cursed(1));
        }
        if (!landed) continue;
        ++hits;
        INFO("seed " << s << " hit " << on_hit[0].dealt << "/" << on_hit[1].dealt << " tick " << tick[0].dealt << "/" << tick[1].dealt);
        CHECK(on_hit[1].dealt == on_hit[0].dealt);          // hit was before the curse: no extra
        CHECK(tick[0].dealt >= 2);                         // 2d4 acid
        CHECK(tick[1].dealt - tick[0].dealt >= 1);         // extra 1d8 on the first cursed instance
        CHECK(tick[1].dealt - tick[0].dealt <= 8);
    }
    CHECK(hits >= 1);
}

TEST_CASE("Phase 3 option 4: under Evasion a failed save halves the extra and a success drops it") {
    int saved_seen = 0, failed_seen = 0, most = 0;
    for (uint64_t s = 1; s < 60; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, kFb, 3, false, [](rules5e::Combatant& t) { t.evasion = true; })) continue;
        REQUIRE(im.save_seen);
        CHECK(im.saved == no.saved);
        const int extra = no.dealt - im.dealt;
        INFO("seed " << s << " saved " << im.saved << " immune " << im.dealt << " normal " << no.dealt);
        if (no.saved) {
            ++saved_seen;
            CHECK(im.dealt == 0);
            CHECK(no.dealt == 0);
        } else {
            ++failed_seen;
            CHECK(extra >= 0);
            CHECK(extra <= 4);
            most = std::max(most, extra);
        }
    }
    CHECK(saved_seen >= 1);
    CHECK(failed_seen >= 1);
    CHECK(most >= 2);
}

TEST_CASE("Phase 3 option 3: a cursed possessor still saves at the start of its turn") {
    int failed_seen = 0, passed_seen = 0;
    for (uint64_t s = 1; s < 120 && (failed_seen < 1 || passed_seen < 1); ++s) {
        Fight f({{kCaster, 10, 10}, {kGhost, 11, 10}, {kGoblin, 11, 11}, {kGoblin, 25, 25}}, s);
        f.advance_to(0);
        auto r = f.submit(f.curse(1, 3));
        if (!r.ok || !f.cursed(1)) continue;
        std::vector<rules5e::Event> ev;
        REQUIRE(rules5e::begin_possession(f.st(), f.id[1], f.id[2], kPossess, 24, 1, ev).empty());
        REQUIRE(f.cursed(1));
        const std::size_t before = f.c->events().size();
        f.advance_to(1);
        bool failed = false;
        REQUIRE(wis_save_of(*f.c, before, f.id[1], failed));
        INFO("seed " << s << " failed " << failed);
        CHECK(f.c->state().budget.action == !failed);
        CHECK(f.c->state().budget.action_lost == failed);
        if (!failed) { ++passed_seen; continue; }
        ++failed_seen;
        rules5e::end_possession(f.st(), f.id[1], 2, ev, false);
        CHECK_FALSE(f.c->state().budget.action);   // ending the link does not give the wasted action back
    }
    CHECK(failed_seen >= 1);
    CHECK(passed_seen >= 1);
}

TEST_CASE("Phase 3 option 4: a non-damaging spell gets no extra") {
    for (uint64_t s = 1; s < 30; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, kBl, 1)) continue;
        CHECK(im.dealt == 0);
        CHECK(no.dealt == 0);
        break;
    }
}

TEST_CASE("Phase 3 option 4: Magic Missile gets no extra damage (deferred)") {
    for (uint64_t s = 1; s < 30; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, kMm, 1)) continue;
        CHECK(no.dealt > 0);
        CHECK(no.dealt == im.dealt);
        break;
    }
}

TEST_CASE("Phase 3 option 4: the caster's weapon hit deals an extra 1d8 necrotic") {
    int hits = 0;
    for (uint64_t s = 1; s < 30 && hits < 3; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 4, im, no, 0, 0, true)) continue;
        INFO("seed " << s << " immune " << im.dealt << " normal " << no.dealt);
        if (im.dealt == 0 && no.dealt == 0) continue;   // miss
        ++hits;
        CHECK(no.dealt - im.dealt >= 1);
        CHECK(no.dealt - im.dealt <= 16);
    }
    CHECK(hits >= 1);
}

TEST_CASE("Phase 3 option 4: another option's curse adds no extra damage") {
    for (uint64_t s = 1; s < 30; ++s) {
        Hit im, no;
        if (!cursed_pair(s, 2, im, no, kFb, 3)) continue;
        CHECK(no.dealt == im.dealt);
        break;
    }
}

TEST_CASE("Phase 3 option 4: replay reproduces the cursed fight without test pokes") {
    for (uint64_t s = 1; s < 30; ++s) {
        Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 25, 25}}, s);
        f.advance_to(0);
        auto r = f.submit(f.curse(1, 4));
        if (!r.ok || !f.cursed(1)) continue;
        f.next_turn_of(0);
        REQUIRE(f.submit(f.cast(kFb, 1, 3)).ok);
        f.next_turn_of(0);
        rules5e::ActionRequest q{f.id[0], ActionKind::Attack, f.id[1]};
        f.submit(q);
        f.same_replay();
        break;
    }
}
