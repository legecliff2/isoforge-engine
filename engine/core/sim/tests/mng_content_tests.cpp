// Batch MNG: SRD 5.1 roc, purple worm and dragon turtle (content only), all Gargantuan (4x4 footprint, CONTENT_CONVENTIONS
// §61 L3; no visual key, so bin_of resolves standin.gargantuan, #484). The roc's Talons are the grapple rider (escape DC 19,
// restrains, exclusive) and Keen Sight is keen_senses sight. The worm's Tail Stinger is a save_condition rider and both of
// its attacks keep the printed +9 (attack_bonus). The dragon turtle's Tail is one Strength DC 20 save on a forced_move
// rider (push up to 10 ft, then prone) and Steam Breath is a recharge save_effect cone. The worm's swallow and Tunneler,
// Amphibious, and the steam's underwater sentence are description only: none of them compiles to a row.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::DamageType;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kRoc = "srd51.monster.roc";
const char* kWorm = "srd51.monster.purple_worm";
const char* kTurtle = "srd51.monster.dragon_turtle";
const char* kVictim = "t.mng.victim";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json victim() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = kVictim;
    m["hit_points"]["average"] = 400;   // survives any one MNG hit
    m.erase("behavior");
    return m;
}
ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    if (auto e = l.add(victim(), "monster", "", 5)) FAIL(*e);
    return l;
}
world::Chunk arena(std::vector<std::pair<std::string, Vec2i>> spawns) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}
void end_turn(Combat& c) {
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    REQUIRE(c.submit(e).ok);
}
void to_actor(Combat& c, CombatantId who) {
    for (int i = 0; i < 8 && rules5e::current_actor(c.state()) != who; ++i) end_turn(c);
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
int attack_index(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}
bool last_attack_hit(const Combat& c) {
    int flags = -1;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::AttackResolved) flags = e.rules.c;
    return flags >= 0 && (flags & 1) != 0;
}
// One attack by `who` (spawn 0 at `at`) on the victim (spawn 1 at `prey`). Seeds 1..20 until the attack hits and
// `check(combat, who, prey)` returns true. Returns whether that happened.
template <class F>
bool hit_until(const ContentLibrary& lib, const char* id, Vec2i at, Vec2i prey, const char* attack, F check) {
    for (uint64_t seed = 1; seed <= 20; ++seed) {
        auto ch = arena({{id, at}, {kVictim, prey}});
        ch.spawns[1].overrides_json = R"({"team":"party"})";
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const CombatantId who = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, who);
        const int i = attack_index(*rules5e::find(c->state(), who), attack);
        REQUIRE(i >= 0);
        Command cmd;
        cmd.request = {who, ActionKind::Attack, target, uint8_t(i)};
        const auto res = c->submit(cmd);
        REQUIRE_MESSAGE(res.ok, res.error);
        if (last_attack_hit(*c) && check(*c, who, target)) return true;
    }
    return false;
}

struct Want { const char* id; int to_hit; int reach; int count; int sides; int bonus; DamageType type; };
void check_attack(const rules5e::Combatant& c, const Want& w) {
    const int i = attack_index(c, w.id);
    CAPTURE(w.id);
    REQUIRE(i >= 0);
    const auto& a = c.attacks[std::size_t(i)];
    CHECK(a.to_hit == w.to_hit);
    CHECK(a.reach_or_range_ft == w.reach);
    CHECK_FALSE(a.ranged);
    CHECK(a.damage.count == w.count);
    CHECK(a.damage.sides == w.sides);
    CHECK(a.damage.bonus == w.bonus);
    CHECK(a.type == w.type);
    CHECK(a.extra_damage.empty());
}
std::vector<uint8_t> option(const rules5e::Combatant& c, std::size_t i) {
    return std::vector<uint8_t>(c.multiattacks[i].attacks.begin(), c.multiattacks[i].attacks.end());
}
}  // namespace

TEST_CASE("MNG roc: beak and grappling talons, Keen Sight, Gargantuan, no save rows") {
    auto lib = library();
    const auto* a = lib.find(kRoc);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Gargantuan);
    CHECK(c.ac == 15);
    CHECK(c.hp_max == 248);
    CHECK(c.speed_ft == 20);
    CHECK(c.fly_ft == 120);
    CHECK(c.darkvision_ft == 0);
    CHECK(c.keen_senses == uint8_t(rules5e::kKeenSight));
    check_attack(c, {"beak", 13, 10, 4, 8, 9, DamageType::Piercing});
    check_attack(c, {"talons", 13, 5, 4, 6, 9, DamageType::Slashing});
    const int beak = attack_index(c, "beak"), talons = attack_index(c, "talons");
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(beak), uint8_t(talons)});
    REQUIRE(a->grapple_on_hit.count(uint8_t(talons)) == 1);
    const auto& g = a->grapple_on_hit.at(uint8_t(talons));
    CHECK(g.escape_dc == 19);
    CHECK(g.restrains);
    CHECK(g.exclusive);
    CHECK(g.max_size == -1);   // the print states no size cap
    CHECK(a->grapple_on_hit.count(uint8_t(beak)) == 0);
    CHECK(a->trigger_spell_ids.empty());
    CHECK(a->save_actions.empty());
}

TEST_CASE("MNG purple worm: printed +9 bite and stinger, poison save rider, no swallow or Tunneler rows") {
    auto lib = library();
    const auto* a = lib.find(kWorm);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Gargantuan);
    CHECK(c.ac == 18);
    CHECK(c.hp_max == 247);
    CHECK(c.speed_ft == 50);
    CHECK(c.burrow_ft == 30);
    CHECK(c.blindsight_ft == 30);
    CHECK(c.tremorsense_ft == 60);
    CHECK(c.keen_senses == 0);
    check_attack(c, {"bite", 9, 10, 3, 8, 9, DamageType::Piercing});
    check_attack(c, {"tail_stinger", 9, 10, 3, 6, 9, DamageType::Piercing});
    const int bite = attack_index(c, "bite"), sting = attack_index(c, "tail_stinger");
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(bite), uint8_t(sting)});
    CHECK(c.attacks.size() == 2);   // no Swallow row
    CHECK(a->grapple_on_hit.empty());
    REQUIRE(a->trigger_spell_ids.size() == 1);   // the stinger's Con DC 19 poison only
    const auto* d = lib.spells()->find(a->trigger_spell_ids[0]);
    REQUIRE(d);
    CHECK(d->contain == 0);   // the bite's swallow is description only
    CHECK(d->save_ability == rules5e::Ability::Con);
    CHECK(d->fixed_dc == 19);
    CHECK(d->on_save == rules5e::OnSave::Half);
    CHECK(d->dice == rules5e::DiceExpr{12, 6, 0});
    CHECK(d->damage_type == DamageType::Poison);
    CHECK(a->save_actions.empty());
}

TEST_CASE("MNG dragon turtle: bite with claws or tail, the pushing tail rider, recharge Steam Breath, fire resistance") {
    auto lib = library();
    const auto* a = lib.find(kTurtle);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Gargantuan);
    CHECK(c.ac == 20);
    CHECK(c.hp_max == 341);
    CHECK(c.speed_ft == 20);
    CHECK(c.swim_ft == 40);
    CHECK(c.darkvision_ft == 120);
    CHECK(c.keen_senses == 0);
    CHECK(c.resistances == rules5e::bit(DamageType::Fire));
    CHECK(c.immunities == 0u);
    check_attack(c, {"bite", 13, 15, 3, 12, 7, DamageType::Piercing});
    check_attack(c, {"claw", 13, 10, 2, 8, 7, DamageType::Slashing});
    check_attack(c, {"tail", 13, 15, 3, 12, 7, DamageType::Bludgeoning});
    const int bite = attack_index(c, "bite"), claw = attack_index(c, "claw"), tail = attack_index(c, "tail");
    REQUIRE(c.multiattacks.size() == 2);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(bite), uint8_t(claw), uint8_t(claw)});
    CHECK(option(c, 1) == std::vector<uint8_t>{uint8_t(bite), uint8_t(tail)});
    CHECK(a->grapple_on_hit.empty());   // the dragon turtle prints no grapple
    REQUIRE(a->trigger_spell_ids.size() == 1);
    const auto* push = lib.spells()->find(a->trigger_spell_ids[0]);
    REQUIRE(push);
    CHECK(push->save_ability == rules5e::Ability::Str);
    CHECK(push->fixed_dc == 20);
    CHECK(push->on_save == rules5e::OnSave::None);
    REQUIRE(push->extra_effects.size() == 1);   // the push rides on the failed save (affected_only)
    const auto& fm = push->extra_effects[0];
    CHECK(fm.kind == rules5e::SpellEffectKind::ForcedMove);
    CHECK(fm.affected_only);
    CHECK(fm.forced.mode == 1);
    CHECK(fm.forced.feet == 10);
    CHECK(fm.forced.up_to);
    CHECK(fm.forced.then_prone);
    CHECK(fm.forced.max_size == -1);
    REQUIRE(a->save_actions.size() == 1);
    const auto& sa = a->save_actions[0];
    CHECK(sa.id == "steam_breath");
    CHECK(sa.usage_kind == 1);   // recharge
    const auto* steam = lib.spells()->find(sa.spell_id);
    REQUIRE(steam);
    CHECK(steam->area == rules5e::AreaShape::Cone);
    CHECK(steam->area_size_ft == 60);
    CHECK(steam->save_ability == rules5e::Ability::Con);
    CHECK(steam->fixed_dc == 18);
    CHECK(steam->on_save == rules5e::OnSave::Half);
    CHECK(steam->dice == rules5e::DiceExpr{15, 6, 0});
    CHECK(steam->damage_type == DamageType::Fire);
}

TEST_CASE("MNG roc, purple worm and dragon turtle load Gargantuan with a 4x4 footprint and the gargantuan stand-in kit") {
    auto lib = library();
    for (const char* id : {kRoc, kWorm, kTurtle}) {
        CAPTURE(id);
        const auto* arch = lib.find(id);
        REQUIRE(arch);
        CHECK(arch->visual.kind == VisualKind::Standin);
        CHECK(arch->visual.standin_bin == "gargantuan");   // bin_of(Gargantuan), #484
        CHECK(arch->visual.kit == "standin.gargantuan");
        auto ch = arena({{id, Vec2i{6, 6}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 7);
        REQUIRE(c);
        const auto d = ch.spawns[0].stable_id;
        CHECK(c->footprint_size(d) == 4);
        std::vector<Vec2i> want;
        for (int y = 6; y < 10; ++y)
            for (int x = 6; x < 10; ++x) want.push_back({x, y});
        CHECK(c->footprint_tiles(d) == want);
    }
}

TEST_CASE("MNG roc talons grapple and restrain from the 4x4 body; the purple worm bite deals damage and swallows nobody") {
    auto lib = library();
    // one tile off the footprint's east edge: reach 5
    CHECK(hit_until(lib, kRoc, {4, 4}, {8, 5}, "talons", [](Combat& c, CombatantId, CombatantId v) {
        const auto* prey = rules5e::find(c.state(), v);
        CHECK(prey->has(Condition::Grappled));
        CHECK(prey->has(Condition::Restrained));
        CHECK(prey->hp < 400);
        return true;
    }));
    // two tiles off: reach 10
    CHECK(hit_until(lib, kWorm, {4, 4}, {9, 5}, "bite", [](Combat& c, CombatantId w, CombatantId v) {
        const auto* prey = rules5e::find(c.state(), v);
        CHECK(prey->hp < 400);
        CHECK(rules5e::container_of(c.state(), v) != w);
        CHECK_FALSE(prey->has(Condition::Restrained));
        CHECK_FALSE(prey->has(Condition::Blinded));
        return true;
    }));
}

TEST_CASE("MNG dragon turtle tail: a failed Strength save pushes 10 feet from the 4x4 body and knocks prone") {
    auto lib = library();
    // two tiles off the east edge: reach 15. A seed whose DC 20 save the goblin makes is skipped.
    CHECK(hit_until(lib, kTurtle, {4, 4}, {9, 5}, "tail", [](Combat& c, CombatantId t, CombatantId v) {
        if (!rules5e::find(c.state(), v)->has(Condition::Prone)) return false;
        CHECK(c.distance_tiles(t, v) == 4);
        return true;
    }));
}
