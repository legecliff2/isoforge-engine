// Wave 1 batch GL: SRD 5.1 flesh, clay, stone and iron golems and the flying sword (content only).
// The golems' qualified immunity is damage_mitigation immunities.nonmagical_not_adamantine, the absorptions are
// `absorb` (CONTENT_CONVENTIONS 43), and iron golem Poison Breath is a recharge 6 cone save_effect.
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
const char* kFlesh = "srd51.monster.flesh_golem";
const char* kClay = "srd51.monster.clay_golem";
const char* kStone = "srd51.monster.stone_golem";
const char* kIron = "srd51.monster.iron_golem";
const char* kSword = "srd51.monster.flying_sword";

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
    m["id"] = "t.gl.striker";
    m["actions"] = Json::array({swing_action("hack", "slashing", 6), swing_action("bolt", "fire", 13)});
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
}  // namespace

TEST_CASE("GL golems load the qualified immunity, absorb, and Magic Weapons; the flying sword has none") {
    auto lib = library();
    const std::vector<std::pair<const char*, uint32_t>> golems = {
        {kFlesh, rules5e::bit(DamageType::Lightning)},
        {kClay, rules5e::bit(DamageType::Acid)},
        {kStone, 0u},
        {kIron, rules5e::bit(DamageType::Fire)},
    };
    for (const auto& [id, absorb] : golems) {
        CAPTURE(id);
        const auto* a = lib.find(id);
        REQUIRE(a);
        CHECK(a->base.immune_qualified.nonmagical_not_adamantine == kBps);
        CHECK(a->base.immune_qualified.nonmagical == 0u);
        CHECK(a->base.immune_qualified.nonmagical_not_silvered == 0u);
        CHECK((a->base.immunities & kBps) == 0u);
        CHECK((a->base.immunities & rules5e::bit(DamageType::Poison)) != 0u);
        CHECK(a->base.absorb == absorb);
        if (absorb != 0u) CHECK((a->base.immunities & absorb) == absorb);   // the printed immunity stays (§43)
        CHECK(a->magic_weapons);
    }
    const auto* s = lib.find(kSword);
    REQUIRE(s);
    CHECK(s->base.immune_qualified.nonmagical_not_adamantine == 0u);
    CHECK(s->base.absorb == 0u);
    CHECK_FALSE(s->magic_weapons);
    CHECK(s->fly_ft == 50);
}

TEST_CASE("GL iron golem Poison Breath is a recharge 6 cone Constitution save for half") {
    auto lib = library();
    const auto* arch = lib.find(kIron);
    REQUIRE(arch);
    const uint32_t sid = rules5e::spell_id_of(std::string(kIron) + "#poison_breath");
    const auto* def = lib.spells()->find(sid);
    REQUIRE(def);
    CHECK(def->area == rules5e::AreaShape::Cone);
    CHECK(def->area_size_ft == 15);
    CHECK(def->usage_kind == 1);
    CHECK(def->recharge_min == 6);
    CHECK(def->fixed_dc == 19);
    CHECK(def->save_ability == rules5e::Ability::Con);
    CHECK(def->on_save == rules5e::OnSave::Half);
    CHECK(def->dice == rules5e::DiceExpr{10, 8, 0});
    CHECK(def->damage_type == DamageType::Poison);
    bool row = false;
    for (const auto& sa : arch->save_actions)
        if (sa.spell_id == sid) row = sa.area && sa.usage_kind == 1;
    CHECK(row);
}

TEST_CASE("GL stone golem takes no nonmagical slashing; a fire hit heals the iron golem") {
    auto lib = library();
    const auto* striker_arch = lib.find("t.gl.striker");
    REQUIRE(striker_arch);
    const int hack = attack_index(striker_arch->base, "hack");
    const int bolt = attack_index(striker_arch->base, "bolt");
    REQUIRE(hack >= 0);
    REQUIRE(bolt >= 0);

    {
        auto ch = arena({{"t.gl.striker", Vec2i{5, 5}}, {kStone, Vec2i{6, 5}}});
        ch.spawns[0].overrides_json = R"({"team":"party"})";
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 11);
        REQUIRE(c);
        const CombatantId striker = ch.spawns[0].stable_id, golem = ch.spawns[1].stable_id;
        REQUIRE(poke(*c, golem)->hp == 178);
        swing(*c, striker, golem, hack);
        CHECK(poke(*c, golem)->hp == 178);   // immune: nonmagical slashing that isn't adamantine
    }
    {
        auto ch = arena({{"t.gl.striker", Vec2i{5, 5}}, {kIron, Vec2i{6, 5}}});
        ch.spawns[0].overrides_json = R"({"team":"party"})";
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 11);
        REQUIRE(c);
        const CombatantId striker = ch.spawns[0].stable_id, golem = ch.spawns[1].stable_id;
        REQUIRE(poke(*c, golem)->hp == 210);
        swing(*c, striker, golem, hack);
        CHECK(poke(*c, golem)->hp == 210);   // immune: nonmagical slashing that isn't adamantine
        poke(*c, golem)->hp = 190;
        end_turn(*c);
        swing(*c, striker, golem, bolt);
        CHECK(poke(*c, golem)->hp == 203);   // Fire Absorption: takes no fire damage and regains 13
    }
}
