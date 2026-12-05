// L5: the SRD 5.1 tarrasque (monster@7, Gargantuan). C-T Swallow (CONTENT_CONVENTIONS §62) as the bite variant,
// the five-attack Multiattack with Frightful Presence as lead and Swallow instead of the bite, and the R3 legendary
// splits (Attack: claw or tail; Chomp: bite or Swallow) as separate same-cost options. Reflective Carapace and Siege
// Monster are description only. Mirrors ancient_metallic_dragon_tests.cpp (L4) for the Gargantuan shape.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::EventKind;
using rules5e::LegendaryUse;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kId = "srd51.monster.tarrasque";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

struct Spawn { std::string archetype; int x, y; std::string team; };
world::Chunk arena(const std::vector<Spawn>& spawns) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        std::string ov = spawns[i].team.empty() ? "" : std::string("{\"team\":\"") + spawns[i].team + "\"}";
        c.spawns.push_back({spawns[i].archetype, Vec2i{spawns[i].x, spawns[i].y},
                            world::spawn_stable_id(c.coord, uint32_t(i)), ov});
    }
    c.content_hash = world::compute_content_hash(c);
    return c;
}

SubmitResult go(Combat& c, Command cmd) {
    auto r = c.submit(cmd);
    while (r.needs) r = c.decide(rules5e::ReactionDecision{r.needs->window_seq, false, 0});
    return r;
}
Command end_turn(const Combat& c) {
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    return e;
}
void to_actor(Combat& c, rules5e::CombatantId id) {
    for (int i = 0; i < 48 && (rules5e::current_actor(c.state()) != id || c.state().legendary_window.x != 0) &&
         !c.state().ended;
         ++i) {
        if (c.state().legendary_window.x != 0) {
            Command pass;
            pass.request = {c.state().legendary_window.candidate, ActionKind::LegendaryAction};
            REQUIRE(go(c, pass).ok);
        } else {
            REQUIRE(go(c, end_turn(c)).ok);
        }
    }
    REQUIRE(c.state().legendary_window.x == 0);
    REQUIRE(rules5e::current_actor(c.state()) == id);
}
void offer(Combat& c, rules5e::CombatantId id) {
    for (int i = 0; i < 16 && c.state().legendary_window.candidate != id && !c.state().ended; ++i)
        REQUIRE(go(c, end_turn(c)).ok);
    REQUIRE(c.state().legendary_window.candidate == id);
}

Json victim() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "t.l5.victim";
    m["hit_points"]["average"] = 400;   // survives a bite plus a Swallow bite (max 58 each)
    m["abilities"]["wis"] = 10;
    m.erase("behavior");
    return m;
}

ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(victim(), "monster"));
    return l;
}

int index_of(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i)
        if (c.attacks[std::size_t(i)].id == id) return i;
    return -1;
}
}  // namespace

TEST_CASE("L5 tarrasque loads the printed attacks, Swallow rider, Multiattack, Frightful Presence and legendary splits") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    const auto* arch = lib.find(kId);
    REQUIRE(arch);
    const auto& c = arch->base;
    CHECK(c.size == rules5e::Size::Gargantuan);
    CHECK(c.ac == 25);
    CHECK(c.hp_max == 676);
    CHECK(c.speed_ft == 40);
    const int bite = index_of(c, "bite"), claw = index_of(c, "claw"), horns = index_of(c, "horns"),
              tail = index_of(c, "tail"), swallow = index_of(c, "swallow");
    REQUIRE(bite >= 0);
    REQUIRE(claw >= 0);
    REQUIRE(horns >= 0);
    REQUIRE(tail >= 0);
    REQUIRE(swallow >= 0);
    struct Want { int idx; int reach; int sides; rules5e::DamageType type; };
    const Want wants[] = {{bite, 10, 12, rules5e::DamageType::Piercing},
                          {claw, 15, 8, rules5e::DamageType::Slashing},
                          {horns, 10, 10, rules5e::DamageType::Piercing},
                          {tail, 20, 6, rules5e::DamageType::Bludgeoning}};
    for (const Want& w : wants) {
        const auto& a = c.attacks[std::size_t(w.idx)];
        CAPTURE(a.id);
        CHECK(a.to_hit == 19);   // Str +10, PB +9 (CR 30)
        CHECK(a.reach_or_range_ft == w.reach);
        CHECK_FALSE(a.ranged);
        CHECK(a.damage.count == 4);
        CHECK(a.damage.sides == w.sides);
        CHECK(a.damage.bonus == 10);
        CHECK(a.type == w.type);
        CHECK(a.target_max_size == -1);
    }
    // Swallow copies the bite (variant_of) and adds the grappled_by_self gate and the Large size cap.
    const auto& sw = c.attacks[std::size_t(swallow)];
    CHECK(sw.to_hit == 19);
    CHECK(sw.reach_or_range_ft == 10);
    CHECK(sw.damage.count == 4);
    CHECK(sw.damage.sides == 12);
    CHECK(sw.damage.bonus == 10);
    CHECK(sw.type == rules5e::DamageType::Piercing);
    CHECK(sw.target_requires_any == rules5e::kTargetGateGrappledBySelf);
    CHECK(sw.target_max_size == int8_t(rules5e::Size::Large));
    CHECK(arch->grapple_on_hit.count(uint8_t(bite)) == 1);
    CHECK(arch->grapple_on_hit.count(uint8_t(swallow)) == 0);
    const rules5e::SpellDef* rider = nullptr;
    for (uint32_t id : arch->trigger_spell_ids) {
        const auto* d = lib.spells()->find(id);
        if (d && d->contain == 2) rider = d;
    }
    REQUIRE(rider);
    CHECK(rider->condition == Condition::Restrained);
    CHECK(rider->contain_dice.count == 16);
    CHECK(rider->contain_dice.sides == 6);
    CHECK(rider->contain_damage_type == rules5e::DamageType::Acid);
    CHECK(rider->contain_unlimited);   // the tarrasque prints no one-at-a-time sentence
    CHECK(rider->regurgitate_dc == 20);
    CHECK(rider->regurgitate_damage == 60);
    CHECK(rider->regurgitate_all);
    CHECK(rider->contain_exit_ft == 30);
    CHECK(rider->contain_ends_grapple);

    // Multiattack: five attacks, Swallow instead of the bite, and the Frightful Presence lead copy.
    const uint32_t fp_id = rules5e::spell_id_of(std::string(kId) + "#frightful_presence");
    const auto* fp = lib.spells()->find(fp_id);
    REQUIRE(fp);
    REQUIRE(c.multiattacks.size() == 2);
    const std::vector<uint8_t> five = {uint8_t(bite), uint8_t(claw), uint8_t(claw), uint8_t(horns), uint8_t(tail)};
    CHECK(c.multiattacks[0].after_action == 0);
    CHECK(c.multiattacks[1].after_action == fp->id);
    for (const auto& m : c.multiattacks) {
        CHECK(std::vector<uint8_t>(m.attacks.begin(), m.attacks.end()) == five);
        REQUIRE(m.alternates.size() == 1);
        CHECK(m.alternates[0].slot == uint8_t(bite));
        CHECK(m.alternates[0].instead == uint8_t(swallow));
    }
    CHECK(fp->within_ft == 120);
    CHECK(fp->total_cover_saves);
    CHECK(fp->chooses_targets);
    CHECK(fp->aware_only);
    CHECK(fp->repeat_los_disadvantage);   // D4: the tarrasque prints "with disadvantage if ... within line of sight"
    CHECK(fp->fixed_dc == 17);
    CHECK(fp->save_ability == rules5e::Ability::Wis);

    // Legendary: Attack (Claw), Attack (Tail), Move half speed, Chomp: Bite, Chomp: Swallow (R3 splits).
    const uint32_t lr = rules5e::spell_id_of("legendary_resistance");
    CHECK(c.la_max == 3);
    CHECK(c.legendary_pool == lr);
    REQUIRE(arch->resources.size() == 1);
    CHECK(arch->resources[0].max == 3);
    REQUIRE(c.legendary.size() == 5);
    CHECK(c.legendary[0].use == LegendaryUse::Attack);
    CHECK(c.legendary[0].cost == 1);
    CHECK(c.legendary[0].attack_index == uint8_t(claw));
    CHECK(c.legendary[1].use == LegendaryUse::Attack);
    CHECK(c.legendary[1].cost == 1);
    CHECK(c.legendary[1].attack_index == uint8_t(tail));
    CHECK(c.legendary[2].use == LegendaryUse::Move);
    CHECK(c.legendary[2].cost == 1);
    CHECK(c.legendary[2].half_speed);
    CHECK(c.legendary[3].use == LegendaryUse::Attack);
    CHECK(c.legendary[3].cost == 2);
    CHECK(c.legendary[3].attack_index == uint8_t(bite));
    CHECK(c.legendary[4].use == LegendaryUse::Attack);
    CHECK(c.legendary[4].cost == 2);
    CHECK(c.legendary[4].attack_index == uint8_t(swallow));
}

TEST_CASE("L5 tarrasque loads Gargantuan with a 4x4 footprint and the default gargantuan stand-in kit (bin_of)") {
    auto lib = library();
    const auto* arch = lib.find(kId);
    REQUIRE(arch);
    CHECK(arch->visual.kind == VisualKind::Standin);
    CHECK(arch->visual.standin_bin == "gargantuan");  // bin_of(Gargantuan), #484
    CHECK(arch->visual.kit == "standin.gargantuan");
    auto ch = arena({{kId, 6, 6, ""}});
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

TEST_CASE("L5 Frightful Presence is the Multiattack lead, then five attacks remain") {
    auto lib = library();
    const auto* arch = lib.find(kId);
    REQUIRE(arch);
    const uint32_t fp = rules5e::spell_id_of(std::string(kId) + "#frightful_presence");
    auto ch = arena({{kId, 4, 4, ""}, {"t.l5.victim", 8, 5, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, v = ch.spawns[1].stable_id;
    to_actor(*c, d);
    Command cast;
    cast.request = {d, ActionKind::CastSpell};
    cast.request.spell_id = fp;
    auto used = go(*c, cast);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK_FALSE(c->state().budget.action);
    CHECK(c->state().budget.sequence == 2);
    CHECK(c->state().budget.attacks_remaining == 5);
    Command bite;
    bite.request = {d, ActionKind::Attack, v, arch->base.multiattacks[1].attacks[0]};
    auto hit = go(*c, bite);
    REQUIRE_MESSAGE(hit.ok, hit.error);
    CHECK(c->state().budget.attacks_remaining == 4);
}

TEST_CASE("L5 Chomp: Swallow is refused without the tarrasque's grapple and swallows a creature its bite holds") {
    auto lib = library();
    bool swallowed_once = false;
    for (uint64_t seed = 1; seed <= 12 && !swallowed_once; ++seed) {
        auto ch = arena({{kId, 4, 4, ""}, {"t.l5.victim", 8, 5, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto d = ch.spawns[0].stable_id, v = ch.spawns[1].stable_id;
        const int bite = index_of(*rules5e::find(c->state(), d), "bite");
        REQUIRE(bite >= 0);
        REQUIRE(c->distance_tiles(d, v) == 1);
        // Not grappled: the Swallow option (feature 5) is refused and spends nothing.
        offer(*c, d);
        const int la = rules5e::find(c->state(), d)->la_cur;
        Command early;
        early.request = {d, ActionKind::LegendaryAction, v};
        early.request.feature_id = 5;
        CHECK_FALSE(go(*c, early).ok);
        CHECK(rules5e::find(c->state(), d)->la_cur == la);
        // The bite on the tarrasque's own turn grapples (escape DC 20) and restrains.
        to_actor(*c, d);
        Command b;
        b.request = {d, ActionKind::Attack, v, uint8_t(bite)};
        REQUIRE(go(*c, b).ok);
        if (!rules5e::find(c->state(), v)->has(Condition::Grappled)) continue;   // natural 1
        CHECK(rules5e::find(c->state(), v)->has(Condition::Restrained));
        REQUIRE(go(*c, end_turn(*c)).ok);
        offer(*c, d);
        const int la2 = rules5e::find(c->state(), d)->la_cur;
        Command chomp;
        chomp.request = {d, ActionKind::LegendaryAction, v};
        chomp.request.feature_id = 5;
        auto used = go(*c, chomp);
        REQUIRE_MESSAGE(used.ok, used.error);
        CHECK(rules5e::find(c->state(), d)->la_cur == la2 - 2);
        if (rules5e::container_of(c->state(), v) != d) continue;   // the Swallow bite missed
        const auto* prey = rules5e::find(c->state(), v);
        CHECK(prey->has(Condition::Blinded));
        CHECK(prey->has(Condition::Restrained));
        CHECK_FALSE(prey->has(Condition::Grappled));   // the grapple ends
        swallowed_once = true;
    }
    CHECK(swallowed_once);
}

TEST_CASE("L5 reach is measured from the edge of the 4x4 body: Tail 20 ft and Claw 15 ft legendary attacks") {
    auto lib = library();
    // Tarrasque covers x 4..7. (11,5) is 4 tiles (20 ft) past the right edge; (12,9) is 5 tiles (25 ft).
    auto ch = arena({{kId, 4, 4, ""}, {"t.l5.victim", 11, 5, "foes"}, {"t.l5.victim", 12, 9, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 8);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, in = ch.spawns[1].stable_id, out = ch.spawns[2].stable_id;
    REQUIRE(c->distance_tiles(d, in) == 4);
    REQUIRE(c->distance_tiles(d, out) == 5);
    offer(*c, d);
    const int la = rules5e::find(c->state(), d)->la_cur;
    Command claw_far;   // Attack (Claw), feature 1: reach 15 ft is 3 tiles, so 4 tiles is refused
    claw_far.request = {d, ActionKind::LegendaryAction, in};
    claw_far.request.feature_id = 1;
    CHECK_FALSE(go(*c, claw_far).ok);
    Command tail_far;   // Attack (Tail), feature 2: 5 tiles is refused
    tail_far.request = {d, ActionKind::LegendaryAction, out};
    tail_far.request.feature_id = 2;
    CHECK_FALSE(go(*c, tail_far).ok);
    CHECK(rules5e::find(c->state(), d)->la_cur == la);
    Command tail_near;
    tail_near.request = {d, ActionKind::LegendaryAction, in};
    tail_near.request.feature_id = 2;
    const std::size_t ev0 = c->events().size();
    auto used = go(*c, tail_near);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK(rules5e::find(c->state(), d)->la_cur == la - 1);
    bool rolled = false;
    for (std::size_t i = ev0; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::AttackResolved && e.rules.actor == d &&
            e.rules.target == in)
            rolled = true;
    }
    CHECK(rolled);
}
