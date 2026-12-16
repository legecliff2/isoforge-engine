// Batch DM2: SRD 5.1 marilith, balor, pit fiend, nightmare and magmin (content only). Magic Weapons is magic_weapons,
// Magic Resistance is save_advantage {magical: true}, the qualified resistances are damage_mitigation, marilith and balor
// Teleport is the teleport kind, and the marilith's Tail is the grapple rider (escape DC 19, restrains, exclusive,
// Medium or smaller). Fear Aura (no hostile-only aura filter), Reactive, Death Throes, Fire Aura, the balor whip pull,
// the pit fiend innate list and poison clauses, Ethereal Stride, Confer Fire Resistance, and the magmin's
// Death Burst and Touch ignite are description only. Nightmare Illumination is emits_light and magmin Ignited
// Illumination is a bonus-action toggle (CONTENT_CONVENTIONS §84).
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
using rules5e::DamageType;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kMarilith = "srd51.monster.marilith";
const char* kBalor = "srd51.monster.balor";
const char* kPitFiend = "srd51.monster.pit_fiend";
const char* kNightmare = "srd51.monster.nightmare";
const char* kMagmin = "srd51.monster.magmin";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json swing_action(const char* id, const char* type, int flat) {
    Json dmg = Json::object();
    dmg["flat"] = flat;
    dmg["type"] = type;
    Json act = Json::object();
    act["id"] = id;
    act["name"] = id;
    act["kind"] = "melee_weapon_attack";
    act["to_hit"] = 30;
    act["reach"] = 5;
    act["targets"] = 1;
    act["damage"] = Json::array({dmg});
    return act;
}
Json striker_monster() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "t.dm2.striker";
    m["actions"] = Json::array({swing_action("hack", "slashing", 6), swing_action("burn", "fire", 12)});
    return m;
}
ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    if (auto e = l.add(striker_monster(), "monster", "", 5)) FAIL(*e);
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
rules5e::Combatant* poke(Combat& c, CombatantId id) {
    return const_cast<rules5e::Combatant*>(rules5e::find(c.state(), id));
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
void swing(Combat& c, CombatantId who, CombatantId target, int index) {
    to_actor(c, who);
    Command cmd;
    cmd.request = {who, ActionKind::Attack, target, uint8_t(index)};
    const auto res = c.submit(cmd);
    REQUIRE_MESSAGE(res.ok, res.error);
    REQUIRE(last_attack_hit(c));
}
constexpr uint32_t kBps = rules5e::bit(DamageType::Bludgeoning) | rules5e::bit(DamageType::Piercing) |
                          rules5e::bit(DamageType::Slashing);

struct Want { const char* id; int to_hit; int reach; int count; int sides; int bonus; DamageType type; int extra_sides; int extra_count; DamageType extra_type; };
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
    if (w.extra_sides == 0) {
        CHECK(a.extra_damage.empty());
    } else {
        REQUIRE(a.extra_damage.size() == 1);
        CHECK(a.extra_damage[0].dice.count == w.extra_count);
        CHECK(a.extra_damage[0].dice.sides == w.extra_sides);
        CHECK(a.extra_damage[0].type == w.extra_type);
    }
}
bool magic_resistance(const rules5e::Combatant& c) {
    for (const auto& t : c.roll_traits)
        if (t.roll == rules5e::TraitRoll::Save && t.mode == rules5e::RollMode::Advantage && t.when == rules5e::kWhenSourceMagical) return true;
    return false;
}
std::vector<uint8_t> option(const rules5e::Combatant& c, std::size_t i) {
    return std::vector<uint8_t>(c.multiattacks[i].attacks.begin(), c.multiattacks[i].attacks.end());
}
int teleport_feet_rows(const Archetype& a) {
    int n = 0;
    for (const auto& s : a.save_actions)
        if (s.id == "teleport" && s.teleport) ++n;
    return n;
}
}  // namespace

TEST_CASE("DM2 marilith: six longswords and a grappling tail, Teleport 120 ft, Magic Weapons, no Reactive row") {
    auto lib = library();
    const auto* a = lib.find(kMarilith);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 18);
    CHECK(c.hp_max == 189);
    CHECK(c.speed_ft == 40);
    CHECK(c.fly_ft == 0);
    CHECK(c.truesight_ft == 120);
    CHECK(a->magic_weapons);
    CHECK(magic_resistance(c));
    CHECK(c.resist_qualified.nonmagical == kBps);
    CHECK(c.resist_qualified.nonmagical_not_silvered == 0u);
    CHECK(c.resistances == (rules5e::bit(DamageType::Cold) | rules5e::bit(DamageType::Fire) | rules5e::bit(DamageType::Lightning)));
    CHECK(c.immunities == rules5e::bit(DamageType::Poison));
    check_attack(c, {"longsword", 9, 5, 2, 8, 4, DamageType::Slashing, 0, 0, DamageType::Slashing});
    check_attack(c, {"tail", 9, 10, 2, 10, 4, DamageType::Bludgeoning, 0, 0, DamageType::Bludgeoning});
    const int ls = attack_index(c, "longsword"), tail = attack_index(c, "tail");
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(ls), uint8_t(ls), uint8_t(ls), uint8_t(ls), uint8_t(ls), uint8_t(ls),
                                               uint8_t(tail)});
    REQUIRE(a->grapple_on_hit.count(uint8_t(tail)) == 1);
    const auto& g = a->grapple_on_hit.at(uint8_t(tail));
    CHECK(g.escape_dc == 19);
    CHECK(g.restrains);
    CHECK(g.exclusive);
    CHECK(g.max_size == int8_t(rules5e::Size::Medium));
    CHECK_FALSE(g.no_damage);
    CHECK(a->grapple_on_hit.count(uint8_t(ls)) == 0);
    CHECK(teleport_feet_rows(*a) == 1);
}

TEST_CASE("DM2 balor: longsword and whip with fire and lightning lines, Teleport, no aura, Death Throes or pull rows") {
    auto lib = library();
    const auto* a = lib.find(kBalor);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Huge);
    CHECK(c.ac == 19);
    CHECK(c.hp_max == 262);
    CHECK(c.speed_ft == 40);
    CHECK(c.fly_ft == 80);
    CHECK(c.truesight_ft == 120);
    CHECK(a->magic_weapons);
    CHECK(magic_resistance(c));
    CHECK(c.resist_qualified.nonmagical == kBps);
    CHECK(c.resistances == (rules5e::bit(DamageType::Cold) | rules5e::bit(DamageType::Lightning)));
    CHECK(c.immunities == (rules5e::bit(DamageType::Fire) | rules5e::bit(DamageType::Poison)));
    check_attack(c, {"longsword", 14, 10, 3, 8, 8, DamageType::Slashing, 8, 3, DamageType::Lightning});
    check_attack(c, {"whip", 14, 30, 2, 6, 8, DamageType::Slashing, 6, 3, DamageType::Fire});
    const int ls = attack_index(c, "longsword"), whip = attack_index(c, "whip");
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(ls), uint8_t(whip)});
    CHECK(a->grapple_on_hit.empty());
    CHECK(a->aura_defs.empty());          // Fire Aura is description only
    CHECK(a->trigger_spell_ids.empty());  // the whip's Strength save and pull are description only
    CHECK(teleport_feet_rows(*a) == 1);
}

TEST_CASE("DM2 pit fiend: four attacks, the poisoning bite, silvered-only resistance, and no Fear Aura row") {
    auto lib = library();
    const auto* a = lib.find(kPitFiend);
    REQUIRE(a);
    const auto& c = a->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 19);
    CHECK(c.hp_max == 300);
    CHECK(c.speed_ft == 30);
    CHECK(c.fly_ft == 60);
    CHECK(c.truesight_ft == 120);
    CHECK(a->magic_weapons);
    CHECK(magic_resistance(c));
    CHECK(c.resist_qualified.nonmagical_not_silvered == kBps);
    CHECK(c.resist_qualified.nonmagical == 0u);
    CHECK(c.resistances == rules5e::bit(DamageType::Cold));
    CHECK(c.immunities == (rules5e::bit(DamageType::Fire) | rules5e::bit(DamageType::Poison)));
    check_attack(c, {"bite", 14, 5, 4, 6, 8, DamageType::Piercing, 0, 0, DamageType::Piercing});
    check_attack(c, {"claw", 14, 10, 2, 8, 8, DamageType::Slashing, 0, 0, DamageType::Slashing});
    check_attack(c, {"mace", 14, 10, 2, 6, 8, DamageType::Bludgeoning, 6, 6, DamageType::Fire});
    check_attack(c, {"tail", 14, 10, 3, 10, 8, DamageType::Bludgeoning, 0, 0, DamageType::Bludgeoning});
    const int bite = attack_index(c, "bite"), claw = attack_index(c, "claw"), mace = attack_index(c, "mace"),
              tail = attack_index(c, "tail");
    REQUIRE(c.multiattacks.size() == 1);
    CHECK(option(c, 0) == std::vector<uint8_t>{uint8_t(bite), uint8_t(claw), uint8_t(mace), uint8_t(tail)});
    CHECK(a->trigger_spell_ids.size() == 1);   // the Con DC 21 poisoned rider rides on the Bite only
    CHECK(a->aura_defs.empty());               // Fear Aura: no hostile-only filter, description only
    CHECK(a->save_actions.empty());            // the innate list compiles no row
    CHECK(c.spells_known.empty());
}

TEST_CASE("DM2 nightmare and magmin: one attack each, fire immunity, no Ethereal Stride, Death Burst or ignite rows") {
    auto lib = library();
    const auto* nm = lib.find(kNightmare);
    REQUIRE(nm);
    CHECK(nm->base.size == rules5e::Size::Large);
    CHECK(nm->base.ac == 13);
    CHECK(nm->base.hp_max == 68);
    CHECK(nm->base.speed_ft == 60);
    CHECK(nm->base.fly_ft == 90);
    CHECK_FALSE(nm->magic_weapons);
    CHECK(nm->base.immunities == rules5e::bit(DamageType::Fire));
    CHECK(nm->base.resistances == 0u);
    check_attack(nm->base, {"hooves", 6, 5, 2, 8, 4, DamageType::Bludgeoning, 6, 2, DamageType::Fire});
    CHECK(nm->base.attacks.size() == 1);
    CHECK(nm->save_actions.empty());   // Ethereal Stride is kind special: no etherealness row
    CHECK(nm->trigger_spell_ids.empty());

    const auto* mg = lib.find(kMagmin);
    REQUIRE(mg);
    CHECK(mg->base.size == rules5e::Size::Small);
    CHECK(mg->base.ac == 14);
    CHECK(mg->base.hp_max == 9);
    CHECK(mg->base.darkvision_ft == 60);
    CHECK_FALSE(mg->magic_weapons);
    CHECK(mg->base.resist_qualified.nonmagical == kBps);
    CHECK(mg->base.immunities == rules5e::bit(DamageType::Fire));
    check_attack(mg->base, {"touch", 4, 5, 2, 6, 0, DamageType::Fire, 0, 0, DamageType::Fire});
    CHECK(mg->trigger_spell_ids.empty());   // ignite until doused is description only
    CHECK(mg->aura_spell_ids.empty());      // Death Burst is description only
}

TEST_CASE("DM2 qualified resistance halves nonmagical slashing; fire immunity where printed") {
    auto lib = library();
    const auto* striker_arch = lib.find("t.dm2.striker");
    REQUIRE(striker_arch);
    const int hack = attack_index(striker_arch->base, "hack");
    const int burn = attack_index(striker_arch->base, "burn");
    REQUIRE(hack >= 0);
    REQUIRE(burn >= 0);
    struct Row { const char* id; int hp; int hack_taken; int burn_taken; };
    // marilith resists fire (12 -> 6); balor, pit fiend, nightmare and magmin are immune. Nightmare has no slashing resistance.
    for (const Row& r : {Row{kMarilith, 189, 3, 6}, Row{kBalor, 262, 3, 0}, Row{kPitFiend, 300, 3, 0},
                         Row{kNightmare, 68, 6, 0}, Row{kMagmin, 9, 3, 0}}) {
        CAPTURE(r.id);
        auto ch = arena({{"t.dm2.striker", Vec2i{5, 5}}, {r.id, Vec2i{6, 5}}});
        ch.spawns[0].overrides_json = R"({"team":"party"})";
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 11);
        REQUIRE(c);
        const CombatantId striker = ch.spawns[0].stable_id, fiend = ch.spawns[1].stable_id;
        REQUIRE(poke(*c, fiend)->hp == r.hp);
        swing(*c, striker, fiend, hack);
        CHECK(poke(*c, fiend)->hp == r.hp - r.hack_taken);
        end_turn(*c);
        swing(*c, striker, fiend, burn);
        CHECK(poke(*c, fiend)->hp == r.hp - r.hack_taken - r.burn_taken);
    }
}
