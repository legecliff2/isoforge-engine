// Phase 2.3 SRD 5.1 spells (docs/CONTENT_CONVENTIONS.md section 83): Vampiric Touch (repeat + heal_caster), Enhance
// Ability (chosen ability without a mark, Bear's Endurance temp HP lost at the end, Cat's Grace fall guard), Flaming Sphere
// (unoccupied anchor) and Sleet Storm (content only), loaded from the specimens in tests/validate/fixtures/phase2_3, plus a
// replay of each flow. Call Lightning and Wind Wall are deferred (docs/SRD_SPELLS_DEFERRED.md).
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

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kCaster = "test.character.p23_caster";
const char* kFighter = "srd51.character.fighter_1";
const char* kGoblin = "srd51.monster.goblin";
const char* kOgre = "srd51.monster.ogre";
const uint32_t kVt = rules5e::spell_id_of("srd51.spell.vampiric_touch");
const uint32_t kEa = rules5e::spell_id_of("srd51.spell.enhance_ability");
const uint32_t kFs = rules5e::spell_id_of("srd51.spell.flaming_sphere");
const uint32_t kSs = rules5e::spell_id_of("srd51.spell.sleet_storm");
constexpr uint8_t kStr = 1, kDex = 2, kCon = 3;   // ActionRequest::mark_ability: 1..6 = Str..Cha

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json specimen(const char* name) { return load_json(std::string("tests/validate/fixtures/phase2_3/") + name + ".json"); }

const ContentLibrary& lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        for (const char* n : {"vampiric_touch", "enhance_ability", "flaming_sphere", "sleet_storm"}) {
            Json spec = specimen(n);
            // Once Tools & Content packs a specimen into srd51.core, the sample set already holds it
            // under the same id; adding the specimen again would be a duplicate spell id.
            if (x.spells() && x.spells()->find(rules5e::spell_id_of(spec.at("id").get<std::string>()))) continue;
            auto e = x.add_spell(spec);
            REQUIRE_MESSAGE(!e, (e ? *e : ""));
        }
        Json h = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
        h["id"] = kCaster;
        h["spellcasting"]["spells"] = Json::array({"srd51.spell.vampiric_touch", "srd51.spell.enhance_ability",
                                                   "srd51.spell.flaming_sphere", "srd51.spell.sleet_storm"});
        h["spellcasting"]["slots"] = {{"1", 4}, {"2", 3}, {"3", 3}, {"4", 2}};
        auto e = x.add(h, "character");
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
    void end_turn() {
        REQUIRE(submit({rules5e::current_actor(c->state()), ActionKind::EndTurn}).ok);
    }
    void advance_to(std::size_t i) {
        for (int k = 0; k < 12 && rules5e::current_actor(c->state()) != id[i]; ++k) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == id[i]);
    }
    void next_turn_of(std::size_t i) {   // end the current turn, then on to spawn i's next turn
        end_turn();
        advance_to(i);
    }
    int count(EventKind k, CombatantId actor = 0) const {
        int n = 0;
        for (const auto& e : c->events())
            n += e.kind == SimEvent::Kind::Rules && e.rules.kind == k && (actor == 0 || e.rules.actor == actor);
        return n;
    }
    rules5e::ActionRequest cast(uint32_t spell, std::size_t target, uint8_t level) const {
        rules5e::ActionRequest q{id[0], ActionKind::CastSpell, id[target]};
        q.spell_id = spell;
        q.spell_level = level;
        q.targets = {id[target]};
        return q;
    }
    rules5e::ActionRequest again(uint32_t spell, std::size_t target) const {   // repeat: sustain, the request's target
        rules5e::ActionRequest q{id[0], ActionKind::CastSpell, id[target]};
        q.spell_id = spell;
        q.sustain = true;
        return q;
    }
    const rules5e::ActiveModifier* row(std::size_t target, rules5e::ModStat stat) {
        for (const auto& m : st().modifiers) if (m.target == id[target] && m.spec.stat == stat) return &m;
        return nullptr;
    }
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
int holders(Fight& f, uint32_t spell) {
    int n = 0;
    for (const auto& e : f.st().effects) n += e.spell_id == spell && e.caster == f.id[0] && e.target == f.id[0] && e.no_condition;
    return n;
}
}  // namespace

// ---------------------------------------------------------------- loader

TEST_CASE("Phase 2.3 loader: the specimens map to the SRD 5.1 numbers") {
    const auto* vt = lib().spells()->find(kVt);
    REQUIRE(vt);
    CHECK(vt->repeat_action);
    CHECK(vt->heal_caster_half);
    CHECK(vt->concentration);
    CHECK(vt->melee);
    CHECK(vt->range_ft == 5);   // range self, "a creature within your reach": touch reach
    CHECK(vt->upcast_dice == 1);
    const auto* ea = lib().spells()->find(kEa);
    REQUIRE(ea);
    CHECK(ea->kind == rules5e::SpellEffectKind::TempHp);
    CHECK(ea->temp_hp.only_if_chosen);
    CHECK(ea->temp_hp.chosen == rules5e::Ability::Con);
    CHECK(ea->temp_hp.lost_on_end);
    REQUIRE(ea->extra_effects.size() == 1);
    CHECK(ea->extra_effects[0].modifier.chosen_ability);
    CHECK(ea->extra_effects[0].modifier.mark_scope == 0);
    CHECK(ea->extra_effects[0].modifier.fall_guard_ft == 20);
    CHECK(ea->extra_effects[0].modifier.fall_guard_ability == rules5e::Ability::Dex);
    CHECK(ea->upcast_targets == 1);
    const auto* fs = lib().spells()->find(kFs);
    REQUIRE(fs);
    CHECK(fs->zone.unoccupied);
    CHECK(fs->zone.move_cost == 0);   // the bonus-action move is deferred
    const auto* ss = lib().spells()->find(kSs);
    REQUIRE(ss);
    CHECK(ss->zone.shape == rules5e::AreaShape::Cylinder);
    CHECK(ss->zone.size_ft == 40);
    CHECK(ss->zone.height_ft == 20);
}

TEST_CASE("Phase 2.3 loader: refusals share the validator's wording") {
    auto bad = [](Json d, const std::string& want) {
        ContentLibrary x;
        auto e = x.add_spell(d);
        REQUIRE(e);
        INFO(*e);
        CHECK(e->find(want) != std::string::npos);
    };
    Json d = specimen("vampiric_touch");
    d["duration"].erase("concentration");
    bad(d, "repeat needs a concentration spell");
    d = specimen("enhance_ability");
    d["repeat"] = {{"action", "action"}};
    bad(d, "repeat needs a spell_attack as the first effect");
    d = specimen("enhance_ability");
    d["effects"][1]["modifier"]["ability"] = "con";
    d["effects"][1].erase("chosen_fall_guard");
    bad(d, "effect if_chosen_ability needs an apply_modifier with modifier ability chosen");
    d = specimen("enhance_ability");
    d["duration"].erase("concentration");
    bad(d, "effect lost_on_end needs a concentration spell");
    d = specimen("enhance_ability");
    d["effects"][0].erase("if_chosen_ability");
    d["effects"][1]["modifier"]["ability"] = "dex";
    bad(d, "effects[1]: effect chosen_fall_guard needs modifier ability chosen");
    d = specimen("vampiric_touch");
    d["effects"].push_back(d["effects"][0]);
    bad(d, "effects[1]: heal_caster is only allowed on the first effect");
    d = specimen("flaming_sphere");
    d["range"] = {{"kind", "self"}};
    d["effects"][0]["zone"]["anchor"] = "creature";
    bad(d, "zone: unoccupied needs anchor point");
}

// ---------------------------------------------------------------- Vampiric Touch

TEST_CASE("Vampiric Touch: a melee spell attack in reach; the caster heals half the necrotic damage dealt") {
    Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}, {kGoblin, 14, 10}});
    f.who(1).hp = f.who(1).hp_max = 200;   // takes every point of the 3d6
    f.who(1).ac = 1;
    f.who(0).hp = 1;                       // room to heal
    f.advance_to(0);
    auto far = f.submit(f.cast(kVt, 2, 3));
    CHECK_FALSE(far.ok);                   // 20 ft away: not within reach
    const int slots = f.who(0).spell_slots[3];
    auto r = f.submit(f.cast(kVt, 1, 3));
    REQUIRE_MESSAGE(r.ok, r.error);
    CHECK(f.who(0).spell_slots[3] == slots - 1);
    CHECK(f.who(0).concentration_spell == kVt);
    CHECK(holders(f, kVt) == 1);
    CHECK(f.count(EventKind::SpellCast, f.id[0]) == 1);
    const int dealt = 200 - f.who(1).hp;
    REQUIRE(dealt > 0);   // seed 3: the attack hits (AC 1)
    CHECK(f.who(0).hp == std::min<int>(f.who(0).hp_max, 1 + dealt / 2));
    CHECK(f.count(EventKind::Healed, f.id[0]) == (dealt / 2 > 0 ? 1 : 0));
    // The same turn: the action is spent.
    CHECK_FALSE(f.submit(f.again(kVt, 1)).ok);
}

TEST_CASE("Vampiric Touch: the attack again on a later turn as an action, no slot, no SpellCast; refused without the spell") {
    Fight f({{kCaster, 10, 10}, {kOgre, 11, 10}, {kGoblin, 20, 20}});   // the ogre outlasts three hits
    f.advance_to(0);
    CHECK_FALSE(f.submit(f.again(kVt, 1)).ok);   // not concentrating on it yet
    REQUIRE(f.submit(f.cast(kVt, 1, 4)).ok);     // a 4th-level slot: 4d6
    const int slots3 = f.who(0).spell_slots[3];
    f.next_turn_of(0);
    const int attacks = f.count(EventKind::AttackResolved, f.id[0]);
    auto r = f.submit(f.again(kVt, 1));
    REQUIRE_MESSAGE(r.ok, r.error);
    CHECK(f.count(EventKind::AttackResolved, f.id[0]) == attacks + 1);
    CHECK(f.count(EventKind::SpellCast, f.id[0]) == 1);   // the cast's only
    CHECK(f.who(0).spell_slots[3] == slots3);
    CHECK_FALSE(f.c->state().budget.action);
    CHECK(f.who(0).concentration_spell == kVt);
    rules5e::ActionRequest lvl = f.again(kVt, 1);
    lvl.spell_level = 3;   // not the cast's slot level
    f.next_turn_of(0);
    CHECK_FALSE(f.submit(lvl).ok);
    lvl.spell_level = 4;
    CHECK(f.submit(lvl).ok);
    f.same_replay();
}

// ---------------------------------------------------------------- Enhance Ability

TEST_CASE("Enhance Ability: Bear's Endurance: advantage on Con checks and 2d6 temporary hit points, lost when the spell ends") {
    Fight f({{kCaster, 10, 10}, {kFighter, 11, 10}, {kGoblin, 25, 25}});
    f.advance_to(0);
    auto q = f.cast(kEa, 1, 2);
    q.mark_ability = kCon;
    auto r = f.submit(q);
    REQUIRE_MESSAGE(r.ok, r.error);
    CHECK(f.who(1).temp_hp >= 2);
    CHECK(f.who(1).temp_hp <= 12);
    const auto* th = f.row(1, rules5e::ModStat::TempHp);
    REQUIRE(th);
    CHECK(th->spec.lost_on_end);
    const auto* chk = f.row(1, rules5e::ModStat::AbilityCheck);
    REQUIRE(chk);
    CHECK(chk->spec.has_ability);
    CHECK(chk->spec.ability == rules5e::Ability::Con);
    CHECK(chk->spec.fall_guard_ft == 0);   // only Cat's Grace keeps the guard
    CHECK(f.who(0).concentration_spell == kEa);
    // A new concentration spell ends it: the pool goes with it.
    f.next_turn_of(0);
    auto s = f.cast(kSs, 0, 3);   // a zone names its caster
    s.has_zone_dest = true; s.zone_x = 25; s.zone_y = 25;   // far from both
    auto r2 = f.submit(s);
    REQUIRE_MESSAGE(r2.ok, r2.error);
    CHECK(f.who(0).concentration_spell == kSs);
    CHECK(f.who(1).temp_hp == 0);
    CHECK(f.row(1, rules5e::ModStat::TempHp) == nullptr);
    f.same_replay();
}

TEST_CASE("Enhance Ability: another ability grants no temporary hit points; a larger pool from elsewhere is not taken") {
    Fight f({{kCaster, 10, 10}, {kFighter, 11, 10}, {kFighter, 10, 11}, {kGoblin, 25, 25}});
    f.advance_to(0);
    auto q = f.cast(kEa, 1, 3);   // 3rd level: one more target
    q.targets = {f.id[1], f.id[2]};
    q.mark_ability = kStr;
    REQUIRE(f.submit(q).ok);
    CHECK(f.who(1).temp_hp == 0);
    CHECK(f.who(2).temp_hp == 0);
    CHECK(f.row(1, rules5e::ModStat::AbilityCheck));
    CHECK(f.row(2, rules5e::ModStat::AbilityCheck));
    // Bear's Endurance on a creature, then a larger pool from another source (a direct grant): the spell's row goes.
    Fight g({{kCaster, 10, 10}, {kFighter, 11, 10}, {kGoblin, 25, 25}});
    g.advance_to(0);
    auto b = g.cast(kEa, 1, 2);
    b.mark_ability = kCon;
    REQUIRE(g.submit(b).ok);
    rules5e::ModifierSpec big;
    big.id = 0xABCD; big.source = 0xABCD; big.stat = rules5e::ModStat::TempHp; big.bonus = 40;
    std::vector<rules5e::Event> ev;
    REQUIRE(rules5e::apply_modifier(g.st(), g.id[0], g.id[1], big, ev));
    CHECK(g.who(1).temp_hp == 40);
    CHECK(g.row(1, rules5e::ModStat::TempHp) == nullptr);   // the 2d6 pool was replaced (ModifierExpired reason 2)
}

TEST_CASE("Enhance Ability: Cat's Grace: no damage from falling 20 feet or less unless incapacitated") {
    Fight f({{kCaster, 10, 10}, {kFighter, 11, 10}, {kFighter, 10, 11}, {kGoblin, 25, 25}});
    f.advance_to(0);
    auto q = f.cast(kEa, 1, 2);
    q.mark_ability = kDex;
    REQUIRE(f.submit(q).ok);
    CHECK(f.who(1).temp_hp == 0);
    const auto* chk = f.row(1, rules5e::ModStat::AbilityCheck);
    REQUIRE(chk);
    CHECK(chk->spec.ability == rules5e::Ability::Dex);
    CHECK(chk->spec.fall_guard_ft == 20);
    std::vector<rules5e::Event> ev;
    const int hp = f.who(1).hp;
    rules5e::fall(f.st(), f.id[1], 20, ev);
    CHECK(f.who(1).hp == hp);
    CHECK_FALSE(f.who(1).has(rules5e::Condition::Prone));
    rules5e::fall(f.st(), f.id[2], 20, ev);   // no spell on this one: 2d6
    CHECK(f.who(2).hp < f.who(2).hp_max);
    f.who(1).hp = f.who(1).hp_max = 500;
    rules5e::fall(f.st(), f.id[1], 30, ev);   // farther than 20 ft: 3d6
    CHECK(f.who(1).hp < 500);
    const int hp2 = f.who(1).hp;
    f.who(1).conditions |= rules5e::bit(rules5e::Condition::Stunned);
    rules5e::fall(f.st(), f.id[1], 10, ev);   // incapacitated: 1d6
    CHECK(f.who(1).hp < hp2);
}

// ---------------------------------------------------------------- Flaming Sphere / Sleet Storm

TEST_CASE("Flaming Sphere: an unoccupied space; a creature ending its turn within 5 feet saves against 2d6 fire") {
    Fight f({{kCaster, 10, 10}, {kGoblin, 14, 10}});
    const auto* fs = lib().spells()->find(kFs);
    REQUIRE(fs);
    const auto tiles = f.c->legal_zone_tiles(f.id[0], *fs);
    auto has = [&](int x, int y) { return std::find(tiles.begin(), tiles.end(), Vec2i{x, y}) != tiles.end(); };
    CHECK_FALSE(has(14, 10));   // the goblin's space
    CHECK_FALSE(has(10, 10));   // the caster's
    CHECK(has(13, 10));
    f.advance_to(0);
    auto q = f.cast(kFs, 0, 2);   // a zone names its caster
    q.has_zone_dest = true; q.zone_x = 14; q.zone_y = 10;
    CHECK_FALSE(f.submit(q).ok);
    q.zone_x = 13;
    auto r = f.submit(q);
    REQUIRE_MESSAGE(r.ok, r.error);
    CHECK(f.who(0).concentration_spell == kFs);
    const int saves = f.count(EventKind::SavingThrowRolled, f.id[1]);
    f.advance_to(1);
    f.end_turn();   // the goblin ends its turn next to the sphere
    CHECK(f.count(EventKind::SavingThrowRolled, f.id[1]) == saves + 1);
    f.same_replay();
}

TEST_CASE("Sleet Storm: a creature starting its turn in the area makes a Dexterity save (prone on a failure)") {
    Fight f({{kCaster, 2, 2}, {kGoblin, 26, 10}});
    f.advance_to(0);
    auto q = f.cast(kSs, 0, 3);
    q.has_zone_dest = true; q.zone_x = 26; q.zone_y = 10;
    auto r = f.submit(q);
    REQUIRE_MESSAGE(r.ok, r.error);
    const int saves = f.count(EventKind::SavingThrowRolled, f.id[1]);
    f.advance_to(1);
    CHECK(f.count(EventKind::SavingThrowRolled, f.id[1]) >= saves + 1);
    f.same_replay();
}

TEST_CASE("Vampiric Touch: overkill heals half the necrotic damage dealt, not half the hit points the target lost") {
    // Rules review 6366569190: a target at 3 HP hit for 12 necrotic heals the caster 6, not 1.
    int fixed = 0, twelve = 0, halved = 0, nulled = 0;
    for (uint64_t seed = 1; seed <= 600 && (fixed < 2 || twelve < 1 || halved < 1 || nulled < 1); ++seed) {
        for (int mode = 0; mode < 3; ++mode) {
            if (mode == 0 && fixed >= 2 && twelve >= 1) continue;
            if (mode == 1 && halved >= 1) continue;
            if (mode == 2 && nulled >= 1) continue;
            Fight f({{kCaster, 10, 10}, {kGoblin, 11, 10}}, seed);
            if (f.who(0).id > f.who(1).id && rules5e::current_actor(f.c->state()) != f.id[0]) continue;   // caster acts first
            f.advance_to(0);
            f.who(1).hp = 3; f.who(1).hp_max = 200; f.who(1).ac = 1;
            if (mode == 1) f.who(1).resistances |= rules5e::bit(rules5e::DamageType::Necrotic);
            if (mode == 2) f.who(1).immunities |= rules5e::bit(rules5e::DamageType::Necrotic);
            f.who(0).hp = 1;
            const std::size_t from = f.c->events().size();
            auto r = f.submit(f.cast(kVt, 1, 3));
            if (!r.ok) continue;
            bool hit = false, crit = false, duplicate = false;
            int dealt = 0, healed = 0;
            const auto& evs = f.c->events();
            for (std::size_t i = from; i < evs.size(); ++i) {
                if (evs[i].kind != SimEvent::Kind::Rules) continue;
                const auto& e = evs[i].rules;
                if (e.kind == EventKind::AttackResolved && e.actor == f.id[0]) { hit = (e.c & 1) != 0; crit = (e.c & 2) != 0; duplicate = (e.c & 4) != 0; }
                if (e.kind == EventKind::DamageDealt && e.target == f.id[1]) dealt += e.a;
                if (e.kind == EventKind::Healed && e.actor == f.id[0] && e.target == f.id[0]) healed += e.a;
            }
            if (!hit || crit || duplicate) continue;
            const int room = f.who(0).hp_max - 1;
            if (mode == 2) {
                CHECK(dealt == 0);
                CHECK(healed == 0);
                ++nulled;
                continue;
            }
            if (dealt <= 3 || dealt / 2 > room) continue;   // overkill, and the caster has room for the whole heal
            CHECK(healed == dealt / 2);
            CHECK(f.who(0).hp == 1 + dealt / 2);
            if (mode == 0) {
                if (dealt == 12) { CHECK(healed == 6); ++twelve; ++fixed; }
                else ++fixed;   // any overkill hit: half the damage dealt
            } else {
                ++halved;
            }
        }
    }
    CHECK(fixed >= 2);
    CHECK_MESSAGE(twelve >= 1, "a 12-necrotic overkill hit: caster heals 6");
    CHECK(halved >= 1);
    CHECK(nulled >= 1);
}
