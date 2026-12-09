// Wave 1 batch DV: SRD 5.1 bone devil, horned devil and ice devil (content only). Qualified resistance is
// damage_mitigation resistances.nonmagical_not_silvered (barbed / bearded devil shape), Magic Resistance is
// save_advantage {magical: true}, and the ice devil's cold immunity is the SRD print (a6212be omits it).
// Devil's Sight, Infernal Wound and Wall of Ice are description only: no engine state.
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
const char* kBone = "srd51.monster.bone_devil";
const char* kHorned = "srd51.monster.horned_devil";
const char* kIce = "srd51.monster.ice_devil";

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
    m["id"] = "t.dv.striker";
    m["actions"] = Json::array({swing_action("hack", "slashing", 6), swing_action("burn", "fire", 12),
                                swing_action("frost", "cold", 12)});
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
void check_defenses(const rules5e::Combatant& c, uint32_t resist, uint32_t immune) {
    CHECK(c.resistances == resist);
    CHECK(c.immunities == immune);
    CHECK(c.resist_qualified.nonmagical_not_silvered == kBps);
    CHECK(c.resist_qualified.nonmagical == 0u);
    CHECK(c.resist_qualified.nonmagical_not_adamantine == 0u);
    CHECK(c.immune_qualified.nonmagical == 0u);
    CHECK((c.condition_immunities & rules5e::bit(rules5e::Condition::Poisoned)) != 0u);
    REQUIRE(c.roll_traits.size() == 1);   // Magic Resistance only: Devil's Sight adds none
    CHECK(c.roll_traits[0].roll == rules5e::TraitRoll::Save);
    CHECK(c.roll_traits[0].mode == rules5e::RollMode::Advantage);
    CHECK(c.roll_traits[0].when == rules5e::kWhenSourceMagical);
}
}  // namespace

TEST_CASE("DV bone devil loads Claw, the poisoning Sting, and one Multiattack") {
    auto lib = library();
    const auto* arch = lib.find(kBone);
    REQUIRE(arch);
    const auto& c = arch->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 19);
    CHECK(c.hp_max == 142);
    CHECK(c.speed_ft == 40);
    CHECK(c.fly_ft == 40);
    CHECK(c.darkvision_ft == 120);
    check_defenses(c, rules5e::bit(DamageType::Cold), rules5e::bit(DamageType::Fire) | rules5e::bit(DamageType::Poison));
    check_attack(c, {"claw", 8, 10, 1, 8, 4, DamageType::Slashing, 0, 0, DamageType::Slashing});
    check_attack(c, {"sting", 8, 10, 2, 8, 4, DamageType::Piercing, 6, 5, DamageType::Poison});
    REQUIRE(c.multiattacks.size() == 1);
    const int claw = attack_index(c, "claw"), sting = attack_index(c, "sting");
    CHECK(std::vector<uint8_t>(c.multiattacks[0].attacks.begin(), c.multiattacks[0].attacks.end()) ==
          std::vector<uint8_t>{uint8_t(claw), uint8_t(claw), uint8_t(sting)});
    // The Con DC 14 poisoned rider rides on the Sting only. SRD: poisoned for 1 minute,
    // repeat the saving throw at the end of each of its turns.
    REQUIRE(arch->trigger_spell_ids.size() == 1);
    const auto* sting_save = lib.spells()->find(arch->trigger_spell_ids[0]);
    REQUIRE(sting_save);
    CHECK(sting_save->save_ability == rules5e::Ability::Con);
    CHECK(sting_save->fixed_dc == 14);
    CHECK(sting_save->condition == rules5e::Condition::Poisoned);
    CHECK(sting_save->expiry == uint8_t(rules5e::Expiry::Rounds));
    CHECK(sting_save->duration_rounds == 10);
    CHECK(sting_save->repeat_save == rules5e::RepeatSave::EndOfTurn);
}

TEST_CASE("DV horned devil loads Fork, Tail, the 150 ft Hurl Flame, and the six Multiattack options") {
    auto lib = library();
    const auto* arch = lib.find(kHorned);
    REQUIRE(arch);
    const auto& c = arch->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 18);
    CHECK(c.hp_max == 178);
    CHECK(c.speed_ft == 20);
    CHECK(c.fly_ft == 60);
    CHECK(c.darkvision_ft == 120);
    check_defenses(c, rules5e::bit(DamageType::Cold), rules5e::bit(DamageType::Fire) | rules5e::bit(DamageType::Poison));
    check_attack(c, {"fork", 10, 10, 2, 8, 6, DamageType::Piercing, 0, 0, DamageType::Piercing});
    check_attack(c, {"tail", 10, 10, 1, 8, 6, DamageType::Piercing, 0, 0, DamageType::Piercing});
    const int fork = attack_index(c, "fork"), tail = attack_index(c, "tail"), flame = attack_index(c, "hurl_flame");
    REQUIRE(flame >= 0);
    const auto& hf = c.attacks[std::size_t(flame)];
    CHECK(hf.ranged);
    CHECK(hf.to_hit == 7);   // Cha +3 + PB 4, printed; not Str +10
    CHECK(hf.damage.count == 4);
    CHECK(hf.damage.sides == 6);
    CHECK(hf.damage.bonus == 0);
    CHECK(hf.type == DamageType::Fire);
    CHECK(arch->normal_range_ft[std::size_t(flame)] == 150);
    CHECK(arch->long_range_ft[std::size_t(flame)] == 150);
    const std::vector<std::vector<uint8_t>> want = {
        {uint8_t(fork), uint8_t(fork), uint8_t(tail)},  {uint8_t(fork), uint8_t(fork), uint8_t(flame)},
        {uint8_t(fork), uint8_t(tail), uint8_t(flame)}, {uint8_t(fork), uint8_t(flame), uint8_t(flame)},
        {uint8_t(tail), uint8_t(flame), uint8_t(flame)}, {uint8_t(flame), uint8_t(flame), uint8_t(flame)}};
    REQUIRE(c.multiattacks.size() == want.size());
    for (std::size_t i = 0; i < want.size(); ++i)
        CHECK(std::vector<uint8_t>(c.multiattacks[i].attacks.begin(), c.multiattacks[i].attacks.end()) == want[i]);
    CHECK(arch->trigger_spell_ids.empty());   // Infernal Wound is deferred: the Tail has no rider
}

TEST_CASE("DV ice devil loads cold on every line, the printed cold immunity, and no Wall of Ice action") {
    auto lib = library();
    const auto* arch = lib.find(kIce);
    REQUIRE(arch);
    const auto& c = arch->base;
    CHECK(c.size == rules5e::Size::Large);
    CHECK(c.ac == 18);
    CHECK(c.hp_max == 180);
    CHECK(c.speed_ft == 40);
    CHECK(c.fly_ft == 0);
    CHECK(c.blindsight_ft == 60);
    CHECK(c.darkvision_ft == 120);
    check_defenses(c, 0u, rules5e::bit(DamageType::Cold) | rules5e::bit(DamageType::Fire) | rules5e::bit(DamageType::Poison));
    check_attack(c, {"bite", 10, 5, 2, 6, 5, DamageType::Piercing, 6, 3, DamageType::Cold});
    check_attack(c, {"claws", 10, 5, 2, 4, 5, DamageType::Slashing, 6, 3, DamageType::Cold});
    check_attack(c, {"tail", 10, 10, 2, 6, 5, DamageType::Bludgeoning, 6, 3, DamageType::Cold});
    REQUIRE(c.multiattacks.size() == 1);
    const int bite = attack_index(c, "bite"), claws = attack_index(c, "claws"), tail = attack_index(c, "tail");
    CHECK(std::vector<uint8_t>(c.multiattacks[0].attacks.begin(), c.multiattacks[0].attacks.end()) ==
          std::vector<uint8_t>{uint8_t(bite), uint8_t(claws), uint8_t(tail)});
    CHECK(attack_index(c, "wall_of_ice") == -1);
    CHECK(lib.spells()->find(rules5e::spell_id_of(std::string(kIce) + "#wall_of_ice")) == nullptr);
}

TEST_CASE("DV devils halve nonmagical slashing and ignore fire; only the ice devil ignores cold") {
    auto lib = library();
    const auto* striker_arch = lib.find("t.dv.striker");
    REQUIRE(striker_arch);
    const int hack = attack_index(striker_arch->base, "hack");
    const int burn = attack_index(striker_arch->base, "burn");
    const int frost = attack_index(striker_arch->base, "frost");
    REQUIRE(hack >= 0);
    REQUIRE(burn >= 0);
    REQUIRE(frost >= 0);
    struct Row { const char* id; int hp; int cold_taken; };
    // cold: bone and horned resist (12 -> 6); the ice devil is immune (0).
    for (const Row& r : {Row{kBone, 142, 6}, Row{kHorned, 178, 6}, Row{kIce, 180, 0}}) {
        CAPTURE(r.id);
        auto ch = arena({{"t.dv.striker", Vec2i{5, 5}}, {r.id, Vec2i{6, 5}}});
        ch.spawns[0].overrides_json = R"({"team":"party"})";
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 11);
        REQUIRE(c);
        const CombatantId striker = ch.spawns[0].stable_id, devil = ch.spawns[1].stable_id;
        REQUIRE(poke(*c, devil)->hp == r.hp);
        swing(*c, striker, devil, hack);
        CHECK(poke(*c, devil)->hp == r.hp - 3);   // 6 nonmagical slashing, not silvered: resisted
        end_turn(*c);
        swing(*c, striker, devil, burn);
        CHECK(poke(*c, devil)->hp == r.hp - 3);   // fire immunity
        end_turn(*c);
        swing(*c, striker, devil, frost);
        CHECK(poke(*c, devil)->hp == r.hp - 3 - r.cold_taken);
    }
}
