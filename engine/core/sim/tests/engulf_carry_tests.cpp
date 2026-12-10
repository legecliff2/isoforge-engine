// E-C1..E-C4: engulf (contain == 1) uses the same T9 carry as swallow. The kind is the rule.
// A gelatinous cube and a shambling mound are the content. No capacity cap, no corpse exit.
#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <string>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
};
}  // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::Condition;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kCube = "srd51.monster.gelatinous_cube";
const char* kMound = "srd51.monster.shambling_mound";
const char* kPrey = "t.engulf.prey";
const char* kShover = "t.engulf.shover";
const uint32_t kEngulf = rules5e::spell_id_of("srd51.monster.gelatinous_cube#engulf");

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json prey_doc() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["id"] = kPrey;
    m["hit_points"]["average"] = 500;   // acid and slams must not drop it before the carry is observed
    m["armor_class"]["value"] = 10;     // mound slam +7 connects on a 3+
    m["abilities"]["dex"] = 1;          // cube Engulf is Dex DC 12; a -5 modifier fails on 16 or less
    m.erase("behavior");
    return m;
}
Json shover_doc() {
    Json m = prey_doc();
    m["id"] = kShover;
    m["size"] = "medium";               // a Medium creature may shove a Large cube
    m["abilities"]["str"] = 20;
    m["abilities"]["dex"] = 14;
    m["hit_points"]["average"] = 40;
    return m;
}
int index_of(const rules5e::Combatant& c, const char* id) {
    for (int i = 0; i < int(c.attacks.size()); ++i) if (c.attacks[i].id == id) return i;
    return -1;
}
world::Chunk flat_chunk(std::vector<std::pair<std::string, Vec2i>> spawns, int party_from = 1) {
    world::Chunk c{};
    c.coord = {0, 0, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        const std::string over = int(i) >= party_from ? std::string("{\"team\":\"party\"}") : std::string();
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), over});
    }
    c.content_hash = world::compute_content_hash(c);
    return c;
}
SubmitResult settled(Combat& c, SubmitResult r) {
    if (r.ok) r = c.settle(nullptr);
    return r;
}
void end_turn(Combat& c) {
    if (c.state().legendary_window.x != 0) {
        Command pass;
        pass.request = {c.state().legendary_window.candidate, ActionKind::LegendaryAction};
        REQUIRE(settled(c, c.submit(pass)).ok);
        return;
    }
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    REQUIRE(settled(c, c.submit(e)).ok);
}
void to_actor(Combat& c, CombatantId who) {
    for (int i = 0; i < 24 && rules5e::current_actor(c.state()) != who && !c.ended(); ++i) end_turn(c);
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
void wake(Combat& c) {
    for (auto& k : CombatTestAccess::state(c).combatants) k.surprised = false;
}
bool engulfed_by(const Combat& c, CombatantId prey, CombatantId box) {
    if (rules5e::container_of(c.state(), prey) != box) return false;
    for (const auto& e : c.state().effects)
        if (e.contain == 1 && e.target == prey && e.caster == box) return true;
    return false;
}
// 1 engulfed, 0 the save succeeded (the action was spent), -1 the cast was refused.
int try_engulf(Combat& c, CombatantId cube, CombatantId prey, std::string& err) {
    Command cast;
    cast.request = {cube, ActionKind::CastSpell, prey};
    cast.request.spell_id = kEngulf;
    auto res = settled(c, c.submit(cast));
    if (!res.ok) { err = res.error; return -1; }
    return engulfed_by(c, prey, cube) ? 1 : 0;
}
bool engulf_soon(Combat& c, CombatantId cube, CombatantId prey, std::string& err) {
    for (int round = 0; round < 8 && !engulfed_by(c, prey, cube); ++round) {
        to_actor(c, cube);
        const int r = try_engulf(c, cube, prey, err);
        if (r < 0) return false;
        if (r == 1) return true;
        end_turn(c);
    }
    return engulfed_by(c, prey, cube);
}
void check_no_tile(const Combat& c, CombatantId box, CombatantId prey, Vec2i spawn) {
    const auto* bp = rules5e::find(c.state(), box);
    const auto* pp = rules5e::find(c.state(), prey);
    REQUIRE(bp);
    REQUIRE(pp);
    CHECK(c.distance_tiles(box, prey) == 0);
    CHECK(c.pos(prey) == c.pos(box));
    CHECK(pp->alt_ft == bp->alt_ft);
    CHECK(c.occupant_at(spawn, 0) == 0);
    CHECK(c.occupant_at(c.pos(prey), box) == 0);
}
void check_query(Combat& c, CombatantId box, CombatantId prey, CombatantId witness) {
    // A 5 ft cube on the far corner of a Large footprint hits the container, not a 1x1 at its anchor.
    rules5e::SpellDef area;
    area.area = rules5e::AreaShape::Cube;
    area.area_size_ft = 5;
    area.range_ft = 30;
    const Vec2i corner{c.pos(box).x + 1, c.pos(box).y + 1};
    const auto hit = c.area_targets(witness, area, corner);
    CHECK(std::find(hit.begin(), hit.end(), prey) != hit.end());
    const auto near = c.within_targets(witness, 15);
    CHECK(std::find(near.begin(), near.end(), prey) != near.end());
}
void step_north(Combat& c, CombatantId box) {
    const Vec2i before = c.pos(box);
    Command step;
    step.kind = CommandKind::Step;
    step.to = {before.x, before.y - 1};
    auto walked = settled(c, c.submit(step));
    REQUIRE_MESSAGE(walked.ok, walked.error);
    CHECK(c.pos(box) == Vec2i{before.x, before.y - 1});
}
ContentLibrary lib_with_prey(bool shover = false) {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    REQUIRE_FALSE(lib.add(prey_doc(), "monster"));
    if (shover) REQUIRE_FALSE(lib.add(shover_doc(), "monster"));
    return lib;
}
bool on_footprint(const Combat& c, CombatantId box, Vec2i p) {
    for (Vec2i t : c.footprint_tiles(box)) if (t.x == p.x && t.y == p.y) return true;
    return false;
}
}  // namespace

TEST_CASE("E-C1: a moved gelatinous cube carries the engulfed creature, which has no tile") {
    auto lib = lib_with_prey();
    bool carried = false;
    std::string err;
    for (uint64_t seed = 1; seed < 24 && !carried; ++seed) {
        // Large cube at (8,8) covers (8,8)-(9,9). Prey at (10,8) is 5 ft off that footprint.
        auto ch = flat_chunk({{kCube, {8, 8}}, {kPrey, {10, 8}}, {"srd51.monster.goblin", {12, 9}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, prey = ch.spawns[1].stable_id, witness = ch.spawns[2].stable_id;
        REQUIRE(c->pos(cube) == Vec2i{8, 8});
        const Vec2i spawn = c->pos(prey);
        if (!engulf_soon(*c, cube, prey, err)) continue;
        carried = true;
        check_no_tile(*c, cube, prey, spawn);
        check_query(*c, cube, prey, witness);
        step_north(*c, cube);
        check_no_tile(*c, cube, prey, spawn);
        check_query(*c, cube, prey, witness);
        CHECK(c->occupant_at(Vec2i{8, 8}, cube) == 0);
        ecs::Registry reg2;
        std::string rerr;
        auto again = replay(reg2, ch, lib, seed, c->log(), &rerr, c->surprised_at_start());
        REQUIRE_MESSAGE(again, rerr);
        CHECK(again->hash() == c->hash());
        CHECK(again->pos(prey) == again->pos(cube));
        CHECK(again->distance_tiles(cube, prey) == 0);
    }
    if (err.empty()) err = "never engulfed";
    REQUIRE_MESSAGE(carried, err);
}

TEST_CASE("E-C2: a cube carrying two engulfed creatures moves both; carry adds no cap") {
    auto lib = lib_with_prey();
    bool carried = false;
    std::string err;
    for (uint64_t seed = 1; seed < 40 && !carried; ++seed) {
        auto ch = flat_chunk({{kCube, {8, 8}}, {kPrey, {10, 8}}, {kPrey, {8, 10}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, a = ch.spawns[1].stable_id, b = ch.spawns[2].stable_id;
        const Vec2i spawn_a = c->pos(a), spawn_b = c->pos(b);
        if (!engulf_soon(*c, cube, a, err)) continue;
        end_turn(*c);   // the engulf that landed spent this turn's action
        if (!engulf_soon(*c, cube, b, err)) continue;
        carried = true;
        check_no_tile(*c, cube, a, spawn_a);
        check_no_tile(*c, cube, b, spawn_b);
        step_north(*c, cube);
        check_no_tile(*c, cube, a, spawn_a);
        check_no_tile(*c, cube, b, spawn_b);
        CHECK(c->pos(a) == c->pos(b));
        ecs::Registry reg2;
        std::string rerr;
        auto again = replay(reg2, ch, lib, seed, c->log(), &rerr, c->surprised_at_start());
        REQUIRE_MESSAGE(again, rerr);
        CHECK(again->hash() == c->hash());
        CHECK(again->pos(a) == again->pos(cube));
        CHECK(again->pos(b) == again->pos(cube));
    }
    if (err.empty()) err = "never engulfed";
    REQUIRE_MESSAGE(carried, err);
}

TEST_CASE("E-C1: a moved shambling mound carries the engulfed creature, which has no tile") {
    auto lib = lib_with_prey();
    bool carried = false;
    std::string err;
    for (uint64_t seed = 1; seed < 40 && !carried; ++seed) {
        auto ch = flat_chunk({{kMound, {8, 8}}, {kPrey, {10, 8}}, {"srd51.monster.goblin", {12, 9}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId mound = ch.spawns[0].stable_id, prey = ch.spawns[1].stable_id, witness = ch.spawns[2].stable_id;
        const int slam = index_of(*rules5e::find(c->state(), mound), "slam");
        REQUIRE(slam >= 0);
        const Vec2i spawn = c->pos(prey);
        for (int round = 0; round < 12 && !engulfed_by(*c, prey, mound); ++round) {
            to_actor(*c, mound);
            bool both = true;
            for (int swing = 0; swing < 2; ++swing) {
                Command cmd;
                cmd.request = {mound, ActionKind::Attack, prey, uint8_t(slam)};
                cmd.request.multiattack = 1;
                cmd.request.target_within_5ft = true;
                auto hit = settled(*c, c->submit(cmd));
                if (!hit.ok) { err = hit.error; both = false; break; }
            }
            if (!both) break;
            if (engulfed_by(*c, prey, mound)) break;
            end_turn(*c);
        }
        if (!engulfed_by(*c, prey, mound)) continue;
        carried = true;
        check_no_tile(*c, mound, prey, spawn);
        check_query(*c, mound, prey, witness);
        step_north(*c, mound);
        check_no_tile(*c, mound, prey, spawn);
        check_query(*c, mound, prey, witness);
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Grappled));
        ecs::Registry reg2;
        std::string rerr;
        auto again = replay(reg2, ch, lib, seed, c->log(), &rerr, c->surprised_at_start());
        REQUIRE_MESSAGE(again, rerr);
        CHECK(again->hash() == c->hash());
        CHECK(again->pos(prey) == again->pos(mound));
    }
    if (err.empty()) err = "never engulfed";
    REQUIRE_MESSAGE(carried, err);
}

TEST_CASE("E-C1: a shoved gelatinous cube carries the engulfed creature") {
    auto lib = lib_with_prey(true);
    bool carried = false;
    std::string err;
    for (uint64_t seed = 1; seed < 24 && !carried; ++seed) {
        auto ch = flat_chunk({{kCube, {8, 8}}, {kPrey, {10, 8}}, {kShover, {7, 8}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, prey = ch.spawns[1].stable_id, shover = ch.spawns[2].stable_id;
        const Vec2i spawn = c->pos(prey);
        if (!engulf_soon(*c, cube, prey, err)) continue;
        CHECK(c->pos(prey) == c->pos(cube));
        CHECK(c->occupant_at(spawn, 0) == 0);
        bool pushed = false;
        for (int round = 0; round < 8 && !pushed; ++round) {
            to_actor(*c, shover);
            Command shove;
            shove.request = {shover, ActionKind::Attack, cube};
            shove.request.special = 3;
            auto res = settled(*c, c->submit(shove));
            if (!res.ok) { err = res.error; break; }
            pushed = c->pos(cube) == Vec2i{9, 8};
            if (!pushed) end_turn(*c);
        }
        if (!pushed) continue;
        carried = true;
        CHECK(c->pos(prey) == c->pos(cube));
        CHECK(c->pos(cube) == Vec2i{9, 8});
        CHECK(c->distance_tiles(cube, prey) == 0);
        // The shove lands the cube on the prey's old tile. The prey still has no tile of its own.
        CHECK(c->occupant_at(c->pos(prey), cube) == 0);
        CHECK(rules5e::find(c->state(), prey)->alt_ft == rules5e::find(c->state(), cube)->alt_ft);
        ecs::Registry reg2;
        std::string rerr;
        auto again = replay(reg2, ch, lib, seed, c->log(), &rerr, c->surprised_at_start());
        REQUIRE_MESSAGE(again, rerr);
        CHECK(again->hash() == c->hash());
        CHECK(again->pos(prey) == Vec2i{9, 8});
    }
    if (err.empty()) err = "shove never landed";
    REQUIRE_MESSAGE(carried, err);
}

TEST_CASE("E-C4: the cube's death frees the engulfed creature in place, with no corpse exit") {
    auto lib = lib_with_prey();
    bool freed = false;
    std::string err;
    for (uint64_t seed = 1; seed < 24 && !freed; ++seed) {
        // The extra hostile keeps the fight going after the cube dies, so the prey can still step.
        auto ch = flat_chunk({{kCube, {8, 8}}, {"srd51.monster.goblin", {2, 2}}, {kPrey, {10, 8}}}, 2);
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, prey = ch.spawns[2].stable_id;
        if (!engulf_soon(*c, cube, prey, err)) continue;
        const Vec2i held_at = c->pos(cube);
        CHECK(c->pos(prey) == held_at);
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == cube) { k.hp = 0; k.dead = true; }
        end_turn(*c);
        REQUIRE(rules5e::find(c->state(), cube)->dead);
        CHECK(rules5e::container_of(c->state(), prey) == 0);
        CHECK_FALSE(engulfed_by(*c, prey, cube));
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Restrained));
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Prone));
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Blinded));
        CHECK(c->pos(prey) == held_at);
        CHECK(c->occupant_at(held_at, 0) == prey);
        REQUIRE(c->state().contain_exits.size() == 1);
        CHECK(c->state().contain_exits[0] == rules5e::ContainExit{cube, prey, 2});
        to_actor(*c, prey);
        Command step;
        step.kind = CommandKind::Step;
        step.to = {held_at.x - 1, held_at.y};
        auto walked = settled(*c, c->submit(step));
        REQUIRE_MESSAGE(walked.ok, walked.error);
        CHECK(c->pos(prey) == Vec2i{held_at.x - 1, held_at.y});
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Prone));
        CHECK(rules5e::container_of(c->state(), prey) == 0);
        for (const auto& ex : c->state().contain_exits) CHECK(ex.kind != 4);
        CHECK(c->log().back().step.request.move_ft != 0);
        freed = true;
    }
    if (err.empty()) err = "never engulfed";
    REQUIRE_MESSAGE(freed, err);
}

TEST_CASE("E-C5: a successful Strength escape places the creature outside the cube, within 5 feet") {
    auto lib = lib_with_prey();
    bool escaped = false;
    std::string err;
    for (uint64_t seed = 1; seed < 24 && !escaped; ++seed) {
        auto ch = flat_chunk({{kCube, {8, 8}}, {kPrey, {10, 8}}, {"srd51.monster.goblin", {12, 9}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, prey = ch.spawns[1].stable_id;
        if (!engulf_soon(*c, cube, prey, err)) continue;
        CHECK(c->pos(prey) == c->pos(cube));
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == prey) k.abilities.score[0] = 30;   // Str. A natural 1 can still miss DC 12.
        bool free = false;
        for (int round = 0; round < 6 && !free; ++round) {
            to_actor(*c, prey);
            Command esc;
            esc.request = {prey, ActionKind::Attack};
            esc.request.special = 4;
            auto res = settled(*c, c->submit(esc));
            if (!res.ok) { err = res.error; break; }
            free = !engulfed_by(*c, prey, cube);
            if (!free) end_turn(*c);
        }
        if (!free) continue;
        escaped = true;
        const Vec2i at = c->pos(prey);
        CHECK_FALSE(on_footprint(*c, cube, at));
        CHECK(c->distance_tiles(cube, prey) == 1);
        CHECK(c->occupant_at(at, 0) == prey);
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Restrained));
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Prone));
        CHECK_FALSE(rules5e::find(c->state(), prey)->has(Condition::Blinded));
        REQUIRE(c->state().contain_exits.size() == 1);
        CHECK(c->state().contain_exits[0] == rules5e::ContainExit{cube, prey, 5});
    }
    if (err.empty()) err = "never escaped";
    REQUIRE_MESSAGE(escaped, err);
}

TEST_CASE("E-C5: no free tile within 5 ft, so the escape fails and the prey stays engulfed") {
    auto lib = lib_with_prey();
    bool boxed = false;
    std::string err;
    // Ring around the Large cube at (8,8), except the prey's tile (10,8). A mover at (11,8)
    // (10 ft from the footprint) steps onto (10,8) after the engulf, so every 5 ft tile is taken
    // and (11,8) stays free. The old kind-2 search would place on that 10 ft tile.
    const Vec2i ring[] = {{7, 7}, {8, 7}, {9, 7}, {10, 7}, {7, 8}, {7, 9}, {10, 9}, {7, 10}, {8, 10}, {9, 10}, {10, 10}};
    for (uint64_t seed = 1; seed < 24 && !boxed; ++seed) {
        std::vector<std::pair<std::string, Vec2i>> spawns{{kCube, {8, 8}}, {kPrey, {10, 8}}};
        for (Vec2i t : ring) spawns.push_back({"srd51.monster.goblin", t});
        spawns.push_back({kPrey, {11, 8}});
        auto ch = flat_chunk(spawns, 1);
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, prey = ch.spawns[1].stable_id;
        const CombatantId mover = ch.spawns.back().stable_id;
        if (!engulf_soon(*c, cube, prey, err)) continue;
        CHECK(c->pos(prey) == c->pos(cube));
        to_actor(*c, mover);
        Command step;
        step.kind = CommandKind::Step;
        step.to = {10, 8};
        auto walked = settled(*c, c->submit(step));
        if (!walked.ok) { err = walked.error; continue; }
        CHECK(c->pos(mover) == Vec2i{10, 8});
        CHECK(c->occupant_at(Vec2i{11, 8}, 0) == 0);
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == prey) k.abilities.score[0] = 40;
        to_actor(*c, prey);
        const Vec2i held_at = c->pos(prey);
        Command esc;
        esc.request = {prey, ActionKind::Attack};
        esc.request.special = 4;
        auto res = settled(*c, c->submit(esc));
        if (!res.ok) { err = res.error; break; }
        boxed = true;
        CHECK(engulfed_by(*c, prey, cube));
        CHECK(c->pos(prey) == held_at);
        CHECK(c->pos(prey) == c->pos(cube));
        CHECK(c->distance_tiles(cube, prey) == 0);
        CHECK(c->occupant_at(held_at, cube) == 0);
        CHECK(rules5e::find(c->state(), prey)->has(Condition::Restrained));
        REQUIRE(c->state().contain_exits.size() == 1);
        CHECK(c->state().contain_exits[0] == rules5e::ContainExit{cube, prey, 5});
    }
    if (err.empty()) err = "never boxed";
    REQUIRE_MESSAGE(boxed, err);
}

TEST_CASE("E-C5: the only free tile within 5 ft wins over an earlier tile at 10 ft") {
    auto lib = lib_with_prey();
    bool placed = false;
    std::string err;
    for (uint64_t seed = 1; seed < 24 && !placed; ++seed) {
        auto ch = flat_chunk({{kCube, {8, 8}}, {kPrey, {10, 10}}});
        // Every other tile within 5 ft of the Large footprint is a wall. (7,6) is free and earlier
        // in the row scan, and it is 10 ft from the footprint.
        const Vec2i ring[] = {{7, 7}, {8, 7}, {9, 7}, {10, 7}, {7, 8}, {10, 8}, {7, 9}, {10, 9}, {7, 10}, {8, 10}, {9, 10}};
        for (Vec2i t : ring) ch.layers[0][std::size_t(t.y * 32 + t.x)].flags |= world::tile_flags::kBlocksMove;
        ch.content_hash = world::compute_content_hash(ch);
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, prey = ch.spawns[1].stable_id;
        if (!engulf_soon(*c, cube, prey, err)) continue;
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == prey) k.abilities.score[0] = 40;
        to_actor(*c, prey);
        Command esc;
        esc.request = {prey, ActionKind::Attack};
        esc.request.special = 4;
        auto res = settled(*c, c->submit(esc));
        if (!res.ok) { err = res.error; break; }
        if (engulfed_by(*c, prey, cube)) continue;
        placed = true;
        CHECK(c->pos(prey) == Vec2i{10, 10});
        CHECK_FALSE(on_footprint(*c, cube, c->pos(prey)));
        CHECK(c->distance_tiles(cube, prey) == 1);
        CHECK(c->occupant_at(c->pos(prey), 0) == prey);
        CHECK(c->occupant_at(Vec2i{7, 6}, 0) == 0);
    }
    if (err.empty()) err = "never placed";
    REQUIRE_MESSAGE(placed, err);
}

TEST_CASE("E-C4: two engulfed creatures freed by the cube's death take distinct tiles") {
    auto lib = lib_with_prey();
    bool freed = false;
    std::string err;
    for (uint64_t seed = 1; seed < 40 && !freed; ++seed) {
        // The extra hostile keeps the fight going after the cube dies.
        auto ch = flat_chunk({{kCube, {8, 8}}, {"srd51.monster.goblin", {2, 2}}, {kPrey, {10, 8}}, {kPrey, {8, 10}}}, 2);
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        wake(*c);
        const CombatantId cube = ch.spawns[0].stable_id, a = ch.spawns[2].stable_id, b = ch.spawns[3].stable_id;
        if (!engulf_soon(*c, cube, a, err)) continue;
        end_turn(*c);
        if (!engulf_soon(*c, cube, b, err)) continue;
        const Vec2i held_at = c->pos(cube);
        CHECK(c->pos(a) == held_at);
        CHECK(c->pos(b) == held_at);
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == cube) { k.hp = 0; k.dead = true; }
        end_turn(*c);
        REQUIRE(rules5e::find(c->state(), cube)->dead);
        CHECK_FALSE(engulfed_by(*c, a, cube));
        CHECK_FALSE(engulfed_by(*c, b, cube));
        CHECK(c->pos(a) != c->pos(b));
        CHECK(c->occupant_at(c->pos(a), 0) == a);
        CHECK(c->occupant_at(c->pos(b), 0) == b);
        CHECK_FALSE(rules5e::find(c->state(), a)->has(Condition::Prone));
        CHECK_FALSE(rules5e::find(c->state(), b)->has(Condition::Prone));
        REQUIRE(c->state().contain_exits.size() == 2);
        CHECK(c->state().contain_exits[0] == rules5e::ContainExit{cube, a, 2});
        CHECK(c->state().contain_exits[1] == rules5e::ContainExit{cube, b, 2});
        for (const auto& ex : c->state().contain_exits) CHECK(ex.kind != 4);
        freed = true;
    }
    if (err.empty()) err = "never engulfed";
    REQUIRE_MESSAGE(freed, err);
}
