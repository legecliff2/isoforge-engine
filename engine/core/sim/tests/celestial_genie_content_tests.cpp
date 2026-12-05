// Batch CE: SRD 5.1 deva, planetar, djinni and efreeti (content only).
// Angelic Weapons is magic_weapons with the extra radiant as a second damage entry (erinyes shape), the angels'
// qualified resistance is damage_mitigation resistances.nonmagical, Magic Resistance is save_advantage magical, and
// efreeti Hurl Flame is the barbed devil spell-attack shape. Healing Touch, Change Shape, Create Whirlwind, Elemental
// Demise, Divine Awareness and the innate lists are description only: none of them compiles to a row.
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
const char* kDeva = "srd51.monster.deva";
const char* kPlanetar = "srd51.monster.planetar";
const char* kDjinni = "srd51.monster.djinni";
const char* kEfreeti = "srd51.monster.efreeti";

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
    m["id"] = "t.ce.striker";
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
const rules5e::Attack* find_attack(const rules5e::Combatant& c, const char* id) {
    const int i = attack_index(c, id);
    return i < 0 ? nullptr : &c.attacks[std::size_t(i)];
}
bool magic_resistance(const rules5e::Combatant& c) {
    for (const auto& t : c.roll_traits)
        if (t.roll == rules5e::TraitRoll::Save && t.mode == rules5e::RollMode::Advantage && t.when == rules5e::kWhenSourceMagical) return true;
    return false;
}
}  // namespace

TEST_CASE("CE angels: Angelic Weapons, the qualified resistance, Magic Resistance; Healing Touch compiles no row") {
    auto lib = library();
    struct Row { const char* id; const char* weapon; rules5e::DiceExpr base; DamageType type; rules5e::DiceExpr radiant; int to_hit; };
    const std::vector<Row> rows = {
        {kDeva, "mace", {1, 6, 4}, DamageType::Bludgeoning, {4, 8, 0}, 8},
        {kPlanetar, "greatsword", {4, 6, 7}, DamageType::Slashing, {5, 8, 0}, 12},
    };
    for (const auto& r : rows) {
        CAPTURE(r.id);
        const auto* a = lib.find(r.id);
        REQUIRE(a);
        CHECK(a->magic_weapons);
        CHECK(a->base.resist_qualified.nonmagical == kBps);
        CHECK(a->base.resist_qualified.nonmagical_not_silvered == 0u);
        CHECK(a->base.immune_qualified.nonmagical == 0u);
        CHECK((a->base.resistances & kBps) == 0u);
        CHECK((a->base.resistances & rules5e::bit(DamageType::Radiant)) != 0u);
        CHECK(magic_resistance(a->base));
        CHECK(a->save_actions.empty());   // Healing Touch compiles no save row
        const auto* w = find_attack(a->base, r.weapon);
        REQUIRE(w);
        CHECK(int(w->to_hit) == r.to_hit);
        CHECK(w->damage == r.base);
        CHECK(w->type == r.type);
        REQUIRE(w->extra_damage.size() == 1);
        CHECK(w->extra_damage[0].dice == r.radiant);
        CHECK(w->extra_damage[0].type == DamageType::Radiant);
        for (const auto& sa : a->save_actions) {
            CAPTURE(sa.id);
            CHECK_FALSE(sa.healing_touch);   // §56 is the unicorn's 2d8 + 2, 3/Day: not this sentence
            CHECK(sa.id != "healing_touch");
            CHECK(sa.id != "change_shape");
        }
    }
    CHECK(lib.find(kDeva)->base.darkvision_ft == 120);
    CHECK(lib.find(kPlanetar)->base.truesight_ft == 120);
    CHECK(lib.find(kDeva)->fly_ft == 90);
    CHECK(lib.find(kPlanetar)->fly_ft == 120);
}

TEST_CASE("CE genies: djinni Scimitar is the slashing line only; efreeti Hurl Flame is the barbed devil spell-attack shape") {
    auto lib = library();
    const auto* dj = lib.find(kDjinni);
    REQUIRE(dj);
    CHECK_FALSE(dj->magic_weapons);
    CHECK_FALSE(magic_resistance(dj->base));
    CHECK((dj->base.immunities & (rules5e::bit(DamageType::Lightning) | rules5e::bit(DamageType::Thunder))) ==
          (rules5e::bit(DamageType::Lightning) | rules5e::bit(DamageType::Thunder)));
    const auto* ds = find_attack(dj->base, "scimitar");
    REQUIRE(ds);
    CHECK(int(ds->to_hit) == 9);
    CHECK(ds->damage == rules5e::DiceExpr{2, 6, 5});
    CHECK(ds->type == DamageType::Slashing);
    CHECK(ds->extra_damage.empty());   // the 1d6 lightning or thunder (djinni's choice) is description only
    CHECK(find_attack(dj->base, "create_whirlwind") == nullptr);
    CHECK(dj->save_actions.empty());

    const auto* ef = lib.find(kEfreeti);
    REQUIRE(ef);
    CHECK_FALSE(ef->magic_weapons);
    CHECK((ef->base.immunities & rules5e::bit(DamageType::Fire)) != 0u);
    const auto* es = find_attack(ef->base, "scimitar");
    REQUIRE(es);
    CHECK(int(es->to_hit) == 10);
    CHECK(es->damage == rules5e::DiceExpr{2, 6, 6});
    REQUIRE(es->extra_damage.size() == 1);
    CHECK(es->extra_damage[0].dice == rules5e::DiceExpr{2, 6, 0});
    CHECK(es->extra_damage[0].type == DamageType::Fire);
    const auto* hf = find_attack(ef->base, "hurl_flame");
    REQUIRE(hf);
    CHECK(hf->ranged);
    CHECK(int(hf->to_hit) == 7);
    CHECK(hf->damage == rules5e::DiceExpr{5, 6, 0});
    CHECK(hf->type == DamageType::Fire);
    CHECK(hf->extra_damage.empty());
    CHECK(ef->save_actions.empty());

    // Same shape as the barbed devil: one range, no Dex or Str on damage.
    const auto* bd = lib.find("srd51.monster.barbed_devil");
    REQUIRE(bd);
    const auto* bhf = find_attack(bd->base, "hurl_flame");
    REQUIRE(bhf);
    CHECK(hf->ranged == bhf->ranged);
    CHECK((hf->range_ft == hf->long_range_ft) == (bhf->range_ft == bhf->long_range_ft));
    CHECK(hf->damage.bonus == 0);
    CHECK(bhf->damage.bonus == 0);
}

TEST_CASE("CE deva takes half damage from a nonmagical slash") {
    auto lib = library();
    const auto* striker_arch = lib.find("t.ce.striker");
    REQUIRE(striker_arch);
    const int hack = attack_index(striker_arch->base, "hack");
    REQUIRE(hack >= 0);
    auto ch = arena({{"t.ce.striker", Vec2i{5, 5}}, {kDeva, Vec2i{6, 5}}});
    ch.spawns[0].overrides_json = R"({"team":"party"})";
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 11);
    REQUIRE(c);
    const CombatantId striker = ch.spawns[0].stable_id, deva = ch.spawns[1].stable_id;
    REQUIRE(poke(*c, deva)->hp == 136);
    swing(*c, striker, deva, hack);
    CHECK(poke(*c, deva)->hp == 133);   // resistant: 6 nonmagical slashing -> 3
}
