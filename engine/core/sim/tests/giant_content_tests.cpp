// Wave 1 batch GI: SRD 5.1 frost, fire, cloud and storm giants and the treant (content only).
// Storm giant Lightning Strike is a monster@5 area_effect at a point (CONTENT_CONVENTIONS 29), and a Huge
// giant's reach 10 is measured edge to edge from its 3x3 body.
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
using rules5e::AreaShape;
using rules5e::EventKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kStorm = "srd51.monster.storm_giant";
const char* kFrost = "srd51.monster.frost_giant";
const char* kVictim = "t.gi.victim";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json victim() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = kVictim;
    m["hit_points"]["average"] = 200;   // survives 12d8 (at most 96)
    m.erase("behavior");
    return m;
}

ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(victim(), "monster"));
    return l;
}

struct Spawn { std::string archetype; int x, y; std::string team; };
world::Chunk arena(const std::vector<Spawn>& spawns, const std::vector<Vec2i>& sight_walls = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : sight_walls) c.layers[2][std::size_t(w.y * world::kChunkSize + w.x)].flags = world::tile_flags::kBlocksSight;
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
void to_actor(Combat& c, rules5e::CombatantId id) {
    for (int i = 0; i < 16 && rules5e::current_actor(c.state()) != id && !c.state().ended; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(go(c, e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == id);
}
Command strike(rules5e::CombatantId g, Vec2i aim) {
    Command cmd;
    cmd.aim = true;
    cmd.to = aim;
    cmd.request = {g, ActionKind::CastSpell};
    cmd.request.spell_id = rules5e::spell_id_of(std::string(kStorm) + "#lightning_strike");
    return cmd;
}
uint8_t attack_index(const Archetype& a, std::string_view id) {
    for (std::size_t i = 0; i < a.base.attacks.size(); ++i)
        if (a.base.attacks[i].id == id) return uint8_t(i);
    FAIL("no attack ", std::string(id));
    return 0;
}
}  // namespace

TEST_CASE("GI storm giant Lightning Strike is a magical recharge 5 sphere at a point within 500 ft") {
    auto lib = library();
    const auto* arch = lib.find(kStorm);
    REQUIRE(arch);
    const uint32_t sid = rules5e::spell_id_of(std::string(kStorm) + "#lightning_strike");
    const auto* def = lib.spells()->find(sid);
    REQUIRE(def);
    CHECK(def->area == AreaShape::Sphere);
    CHECK(def->area_size_ft == 10);
    CHECK(def->range_ft == 500);
    CHECK(def->magical);
    CHECK(def->usage_kind == 1);
    CHECK(def->recharge_min == 5);
    CHECK(def->fixed_dc == 17);
    CHECK(def->save_ability == rules5e::Ability::Dex);
    CHECK(def->on_save == rules5e::OnSave::Half);
    CHECK(def->dice == rules5e::DiceExpr{12, 8, 0});
    CHECK(def->damage_type == rules5e::DamageType::Lightning);
    bool row = false;
    for (const auto& sa : arch->save_actions)
        if (sa.spell_id == sid) row = sa.area && sa.usage_kind == 1;
    CHECK(row);

    // The 3x3 body is x 1..3, y 10..12. The aim (23,11) is 20 tiles (100 ft) from its edge. Victims at 0 and 2
    // tiles (10 ft) of the aim are in the sphere; the one at 3 tiles (15 ft) is not.
    auto ch = arena({{kStorm, 1, 10, ""}, {kVictim, 23, 11, "foes"}, {kVictim, 25, 11, "foes"}, {kVictim, 26, 11, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 7);
    REQUIRE(c);
    const auto g = ch.spawns[0].stable_id, a = ch.spawns[1].stable_id, b = ch.spawns[2].stable_id, out = ch.spawns[3].stable_id;
    REQUIRE(rules5e::find_action_use(c->state(), g, sid));
    to_actor(*c, g);
    const std::size_t from = c->events().size();
    auto r = go(*c, strike(g, {23, 11}));
    REQUIRE_MESSAGE(r.ok, r.error);
    CHECK(rules5e::find_action_use(c->state(), g, sid)->expended);
    int saves_a = 0, saves_b = 0, saves_out = 0, dmg_a = 0, dmg_b = 0, dmg_out = 0;
    for (std::size_t i = from; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::SavingThrowRolled) {
            if (e.rules.actor == a) ++saves_a;
            if (e.rules.actor == b) ++saves_b;
            if (e.rules.actor == out) ++saves_out;
        }
        if (e.rules.kind == EventKind::DamageDealt) {
            if (e.rules.target == a) dmg_a += e.rules.a;
            if (e.rules.target == b) dmg_b += e.rules.a;
            if (e.rules.target == out) dmg_out += e.rules.a;
        }
    }
    CHECK(saves_a == 1);
    CHECK(saves_b == 1);
    CHECK(saves_out == 0);
    CHECK(dmg_a > 0);
    CHECK(dmg_b > 0);
    CHECK(dmg_out == 0);

    // A sight wall across the whole x = 12 column hides the aim from every body tile: the aim is refused and the
    // recharge row is not spent.
    std::vector<Vec2i> wall;
    for (int y = 0; y < world::kChunkSize; ++y) wall.push_back({12, y});
    auto ch2 = arena({{kStorm, 1, 10, ""}, {kVictim, 23, 11, "foes"}}, wall);
    ecs::Registry reg2;
    auto c2 = Combat::create(reg2, ch2, lib, 7);
    REQUIRE(c2);
    const auto g2 = ch2.spawns[0].stable_id;
    to_actor(*c2, g2);
    auto no = go(*c2, strike(g2, {23, 11}));
    CHECK_FALSE(no.ok);
    CHECK(no.error.find("line of sight") != std::string::npos);
    CHECK_FALSE(rules5e::find_action_use(c2->state(), g2, sid)->expended);
}

TEST_CASE("GI Huge giant reach 10 is measured from the edge of its 3x3 body") {
    auto lib = library();
    const auto* arch = lib.find(kFrost);
    REQUIRE(arch);
    const uint8_t axe = attack_index(*arch, "greataxe");
    CHECK(arch->base.attacks[axe].reach_or_range_ft == 10);
    CHECK_FALSE(arch->base.attacks[axe].ranged);
    // Body x 5..7, y 5..7. A victim at x 9 is 2 tiles (10 ft) from the edge; at x 10 it is 3 tiles (15 ft).
    for (const int x : {9, 10}) {
        auto ch = arena({{kFrost, 5, 5, ""}, {kVictim, x, 6, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 11);
        REQUIRE(c);
        const auto g = ch.spawns[0].stable_id, v = ch.spawns[1].stable_id;
        CHECK(c->distance_tiles(g, v) == x - 7);
        to_actor(*c, g);
        Command cmd;
        cmd.request = {g, ActionKind::Attack, v, axe};
        const std::size_t from = c->events().size();
        auto r = go(*c, cmd);
        bool resolved = false;
        for (std::size_t i = from; i < c->events().size(); ++i) {
            const auto& e = c->events()[i];
            if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::AttackResolved && e.rules.actor == g &&
                e.rules.target == v)
                resolved = true;
        }
        if (x == 9) {
            CHECK_MESSAGE(r.ok, r.error);
            CHECK(resolved);
        } else {
            CHECK_FALSE(r.ok);
            CHECK_FALSE(resolved);
        }
    }
}
