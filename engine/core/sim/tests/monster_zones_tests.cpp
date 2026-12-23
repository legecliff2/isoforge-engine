// CONTENT_CONVENTIONS §86. create_zone: Ink Cloud (fixed footprint sphere) and Darkness Aura (creature anchor).
#include <doctest/doctest.h>

#include <fstream>
#include <string>

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/driver.hpp"
#include "sim/light_driver.hpp"
#include "sim/rest.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
    static std::vector<LogEntry>& log(Combat& c) { return c.log_; }
    static std::vector<Combat::MaterialUse>& materials(Combat& c) { return c.materials_used_; }
    static std::shared_ptr<const rules5e::SpellBook>& spells(Combat& c) { return c.spells_; }
};
}  // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::EventKind;
namespace tf = world::tile_flags;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json goblin_base() {
    Json g = load_json("content/packs/srd51.core/monsters/goblin.json");
    g["id"] = "t.zone.gob";
    g["hit_points"]["average"] = 40;
    return g;
}

ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(goblin_base(), "monster"));
    return l;
}

void paint_water(world::Chunk& c, std::initializer_list<Vec2i> tiles) {
    for (Vec2i p : tiles) c.layers[0][std::size_t(p.y * 32 + p.x)].flags = tf::kWater;
}

world::Chunk arena(const std::vector<std::pair<std::string, Vec2i>>& spawns, bool water_at_first) {
    world::Chunk c{};
    c.coord = {0, 0, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    world::Chunk::Light lamp;
    lamp.tile = {2, 2};
    lamp.bright_ft = 60;
    lamp.dim_ft = 60;
    lamp.preset = "srd51.core.light.lantern";
    lamp.stable_id = world::chunk_light_stable_id(c.coord, 0);
    c.lights.push_back(lamp);
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        const char* team = i == 0 ? R"({"team":"monsters"})" : R"({"team":"party"})";
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), team});
    }
    if (water_at_first && !spawns.empty()) {
        const Vec2i a = spawns[0].second;
        const bool large = spawns[0].first.find("giant_octopus") != std::string::npos;
        paint_water(c, {a, {a.x + 1, a.y}, {a.x, a.y + 1}, {a.x + 1, a.y + 1}});
        if (!large) {
            c.layers[0][std::size_t(a.y * 32 + a.x)].flags = tf::kWater;
        }
    }
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    const ContentLibrary* lib;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    Fight(const ContentLibrary& l, world::Chunk ch, bool light, uint64_t seed = 1) : chunk(std::move(ch)), lib(&l) {
        if (light) {
            LightProviderInputs in;
            in.chunks = {&chunk};
            in.incremental = true;
            driver = std::make_unique<LightDriver>(std::move(in));
        }
        c = Combat::create(reg, chunk, l, seed);
        REQUIRE(c);
        if (driver) c->attach_light_driver(driver.get());
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    SubmitResult settle(SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void end_turn() {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(settle(c->submit(e)).ok);
    }
    void advance_to(CombatantId who) {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != who; ++i) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    SubmitResult cast(CombatantId who, uint32_t spell) {
        Command cmd;
        cmd.request = {who, ActionKind::CastSpell, who};
        cmd.request.spell_id = spell;
        return settle(c->submit(cmd));
    }
};

const rules5e::FeatureUses* uses(const Combat& c, CombatantId who, uint32_t spell) {
    for (const auto& f : c.state().features)
        if (f.actor == who && f.feature_id == spell) return &f;
    return nullptr;
}

bool lists_bonus_dash(const rules5e::EncounterState& s) {
    for (const auto& r : rules5e::legal_actions(s))
        if (r.kind == ActionKind::Dash && r.as_bonus_action) return true;
    return false;
}

bool lists_spell(Combat& c, uint32_t spell) {
    // Combat::legal_actions rebinds the hooks. A bare rules query sees an empty underwater hook and lists nothing.
    for (const auto& r : c.legal_actions())
        if (r.kind == ActionKind::CastSpell && r.spell_id == spell) return true;
    return false;
}

bool has_tile(const std::vector<Vec2i>& tiles, Vec2i p) {
    return std::find(tiles.begin(), tiles.end(), p) != tiles.end();
}

Json zone_action(const char* id) {
    return Json{{"id", id},
                {"name", "Cloud"},
                {"kind", "create_zone"},
                {"zone", {{"shape", "sphere"}, {"size_ft", 5}, {"anchor", "point"}, {"footprint_fixed", true},
                          {"flags", Json::array({"heavy_obscured"})}}},
                {"duration_rounds", 10},
                {"usage", {{"kind", "per_rest"}, {"uses", 1}, {"rest", "short"}}},
                {"requires_water", true},
                {"then_bonus_dash", true}};
}
}  // namespace

TEST_CASE("create_zone loader accepts ink and darkness and rejects bad files") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    const auto* oct = lib.find("srd51.monster.octopus");
    const auto* giant = lib.find("srd51.monster.giant_octopus");
    const auto* mantle = lib.find("srd51.monster.darkmantle");
    REQUIRE(oct);
    REQUIRE(giant);
    REQUIRE(mantle);
    const uint32_t ink = rules5e::spell_id_of("srd51.monster.octopus#ink_cloud");
    const uint32_t gink = rules5e::spell_id_of("srd51.monster.giant_octopus#ink_cloud");
    const uint32_t aura = rules5e::spell_id_of("srd51.monster.darkmantle#darkness_aura");
    const auto* id = lib.spells()->find(ink);
    const auto* gd = lib.spells()->find(gink);
    const auto* ad = lib.spells()->find(aura);
    REQUIRE(id);
    REQUIRE(gd);
    REQUIRE(ad);
    CHECK_FALSE(id->is_spell);
    CHECK(id->kind == rules5e::SpellEffectKind::Zone);
    CHECK(id->zone.shape == rules5e::AreaShape::Sphere);
    CHECK(id->zone.anchor == rules5e::ZoneAnchor::Point);
    CHECK(id->zone.footprint_fixed);
    CHECK(id->zone.size_ft == 5);
    CHECK(id->zone.flags == rules5e::kZoneHeavyObscured);
    CHECK_FALSE(id->concentration);
    CHECK(id->duration_rounds == 10);
    CHECK(id->requires_water);
    CHECK(id->then_bonus_dash);
    CHECK(id->usage_kind == 2);
    CHECK(gd->zone.size_ft == 20);
    CHECK(gd->zone.footprint_fixed);
    CHECK(ad->zone.anchor == rules5e::ZoneAnchor::Creature);
    CHECK_FALSE(ad->zone.footprint_fixed);
    CHECK(ad->zone.size_ft == 15);
    CHECK(ad->zone.flags == (rules5e::kZoneHeavyObscured | rules5e::kZoneMagicalDarkness));
    CHECK(ad->concentration);
    CHECK(ad->duration_rounds == 100);
    CHECK_FALSE(ad->requires_water);
    CHECK_FALSE(ad->then_bonus_dash);
    bool ink_ai = false, aura_ai = false;
    for (const auto& sa : oct->save_actions)
        if (sa.spell_id == ink) ink_ai = sa.create_zone;
    for (const auto& sa : mantle->save_actions)
        if (sa.spell_id == aura) aura_ai = sa.create_zone;
    CHECK(ink_ai);
    CHECK(aura_ai);
    CHECK(giant->footprint == 2);

    auto add = [](Json doc, uint32_t ver = 5) {
        ContentLibrary l;
        REQUIRE(l.load(sample_set()).empty());
        Json base = load_json("content/packs/srd51.core/monsters/goblin.json");
        base["$schema"] = "monster@5";
        base["id"] = "t.zone.bad";
        base["actions"].push_back(std::move(doc));
        return l.add(base, "monster", "", ver);
    };
    Json ok = zone_action("cloud");
    CHECK_FALSE(add(ok));
    Json both = ok;
    both["concentration"] = {{"max_rounds", 4}};
    auto err = add(both);
    REQUIRE(err);
    CHECK(err->find("duration_rounds or concentration") != std::string::npos);
    Json neither = ok;
    neither.erase("duration_rounds");
    err = add(neither);
    REQUIRE(err);
    CHECK(err->find("duration_rounds or concentration") != std::string::npos);
    Json line = ok;
    line["zone"]["shape"] = "line";
    err = add(line);
    REQUIRE(err);
    CHECK(err->find("shape must be sphere") != std::string::npos);
    Json fixed_self = ok;
    fixed_self["zone"]["anchor"] = "self";
    err = add(fixed_self);
    REQUIRE(err);
    CHECK(err->find("footprint_fixed needs a point") != std::string::npos);
    Json fixed_cube = ok;
    fixed_cube["zone"]["shape"] = "cube";
    err = add(fixed_cube);
    REQUIRE(err);
    CHECK(err->find("footprint_fixed needs a point") != std::string::npos);
    Json fixed_cylinder = ok;
    fixed_cylinder["zone"]["shape"] = "cylinder";
    fixed_cylinder["zone"]["anchor"] = "self";
    err = add(fixed_cylinder);
    REQUIRE(err);
    CHECK(err->find("footprint_fixed needs a point") != std::string::npos);
    Json flags = ok;
    flags["zone"]["flags"] = Json::array({"light_obscured", "heavy_obscured"});
    err = add(flags);
    REQUIRE(err);
    CHECK(err->find("exclusive") != std::string::npos);
    Json extra = ok;
    extra["reach"] = 5;
    err = add(extra);
    REQUIRE(err);
    CHECK(err->find("unknown key") != std::string::npos);
    err = add(ok, 4);
    REQUIRE(err);
    CHECK(err->find("needs a monster@5 file") != std::string::npos);
    Json pc = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    pc["id"] = "t.zone.pc";
    pc["actions"].push_back(ok);
    ContentLibrary pcs;
    REQUIRE(pcs.load(sample_set()).empty());
    err = pcs.add(pc, "character");
    REQUIRE(err);
    CHECK((err->find("only valid on monsters") != std::string::npos || err->find("create_zone") != std::string::npos));
}

TEST_CASE("ink cloud: fixed heavy zone, one short-rest use, refused on dry ground, bonus Dash this turn only") {
    auto lib = library();
    const uint32_t ink = rules5e::spell_id_of("srd51.monster.octopus#ink_cloud");
    world::Chunk dry = arena({{"srd51.monster.octopus", {10, 10}}, {"t.zone.gob", {11, 10}}}, false);
    Fight refused(lib, dry, true);
    const CombatantId oct = refused.id(0);
    refused.advance_to(oct);
    CHECK_FALSE(refused.c->underwater(oct));
    CHECK_FALSE(lists_spell(*refused.c, ink));   // dry: submit would refuse, so it is not offered
    const bool action_before = refused.c->state().budget.action;
    auto no = refused.cast(oct, ink);
    CHECK_FALSE(no.ok);
    CHECK(no.error == "not underwater");
    CHECK(refused.c->state().zones.empty());
    CHECK(refused.c->state().budget.action == action_before);
    CHECK_FALSE(refused.c->state().budget.bonus_dash_grant);
    const auto* row = uses(*refused.c, oct, ink);
    REQUIRE(row);
    CHECK(row->used == 0);

    world::Chunk wet = arena({{"srd51.monster.octopus", {10, 10}}, {"t.zone.gob", {11, 10}}}, true);
    Fight f(lib, wet, true, 3);
    const CombatantId who = f.id(0);
    f.advance_to(who);
    CHECK(f.c->underwater(who));
    CHECK(lists_spell(*f.c, ink));
    const uint64_t before = f.c->hash();
    CHECK_FALSE(lists_bonus_dash(f.c->state()));
    auto yes = f.cast(who, ink);
    REQUIRE_MESSAGE(yes.ok, yes.error);
    CHECK(f.c->state().budget.bonus_dash_grant);
    CHECK(f.c->hash() != before);
    CHECK(lists_bonus_dash(f.c->state()));
    REQUIRE(f.c->state().zones.size() == 1);
    const auto& z = f.c->state().zones[0];
    CHECK(z.spell_id == ink);
    CHECK(z.anchor_n == 1);
    CHECK(z.anchor_x == 10);
    CHECK(z.anchor_y == 10);
    CHECK(z.has_anchor_tile);
    CHECK_FALSE(z.concentration);
    CHECK(z.timed.kind == rules5e::Expiry::Rounds);
    CHECK(z.timed.rounds_left == 10);
    CHECK(uses(*f.c, who, ink)->used == 1);
    const auto tiles = f.c->zone_tiles(z);
    CHECK(has_tile(tiles, {10, 10}));
    CHECK(has_tile(tiles, {11, 10}));
    CHECK_FALSE(has_tile(tiles, {12, 10}));
    auto again = f.cast(who, ink);
    CHECK_FALSE(again.ok);
    CHECK(again.error == "no uses left");

    const int move_before = f.c->state().budget.movement_ft;
    Command dash;
    dash.request = {who, ActionKind::Dash};
    dash.request.as_bonus_action = true;
    auto dashed = f.settle(f.c->submit(dash));
    REQUIRE_MESSAGE(dashed.ok, dashed.error);
    CHECK(f.c->state().budget.movement_ft == move_before + 5);
    CHECK(f.c->state().budget.bonus_dash_grant);   // the grant lasts the rest of the turn
    CHECK_FALSE(f.c->state().budget.bonus_action);

    const auto held_tiles = f.c->zone_tiles(f.c->state().zones[0]);
    Command step;
    step.kind = CommandKind::Step;
    step.to = {10, 11};
    REQUIRE(f.settle(f.c->submit(step)).ok);
    CHECK(f.c->pos(who) == Vec2i{10, 11});
    CHECK(f.c->zone_tiles(f.c->state().zones[0]) == held_tiles);   // the cloud stays where it was released

    const int cast_round = f.c->state().round;
    f.end_turn();
    f.advance_to(who);
    CHECK_FALSE(f.c->state().budget.bonus_dash_grant);
    CHECK_FALSE(lists_bonus_dash(f.c->state()));
    Command late;
    late.request = {who, ActionKind::Dash};
    late.request.as_bonus_action = true;
    auto missed = f.settle(f.c->submit(late));
    CHECK_FALSE(missed.ok);
    CHECK(f.c->state().zones.size() == 1);

    while (!f.c->state().zones.empty() && f.c->state().round < cast_round + 12) f.end_turn();
    CHECK(f.c->state().zones.empty());
    CHECK(f.c->state().round == cast_round + 10);

    rules5e::EncounterState roster = f.c->state();
    rng::Rng rest = make_rest_rng(3);
    REQUIRE(short_rest(roster, who, rest, 0).ok);
    const rules5e::FeatureUses* rested = nullptr;
    for (const auto& u : roster.features)
        if (u.actor == who && u.feature_id == ink) rested = &u;
    REQUIRE(rested);
    CHECK(rested->used == 0);
    rested = nullptr;
    rules5e::EncounterState spent = f.c->state();
    for (auto& u : spent.features)
        if (u.actor == who && u.feature_id == ink) u.used = 1;
    REQUIRE(long_rest(spent, who).ok);
    for (const auto& u : spent.features)
        if (u.actor == who && u.feature_id == ink) rested = &u;
    REQUIRE(rested);
    CHECK(rested->used == 0);

    ecs::Registry reg2;
    std::string err;
    auto replayed = replay(reg2, wet, lib, 3, f.c->log(), &err);
    REQUIRE_MESSAGE(replayed, err);
    CHECK(replayed->hash() == f.c->hash());
    CHECK(replayed->state().zones.empty());
}

TEST_CASE("giant octopus ink is measured from the 2x2 footprint and does not move") {
    auto lib = library();
    world::Chunk wet = arena({{"srd51.monster.giant_octopus", {10, 10}}, {"t.zone.gob", {20, 20}}}, true);
    Fight f(lib, wet, true, 5);
    const CombatantId who = f.id(0);
    f.advance_to(who);
    CHECK(f.c->footprint_size(who) == 2);
    CHECK(f.c->underwater(who));
    world::Chunk hole = wet;
    hole.layers[0][std::size_t(11 * 32 + 11)].flags = 0;
    hole.content_hash = world::compute_content_hash(hole);
    Fight dry_corner(lib, hole, false, 5);
    dry_corner.advance_to(dry_corner.id(0));
    CHECK_FALSE(dry_corner.c->underwater(dry_corner.id(0)));

    const uint32_t ink = rules5e::spell_id_of("srd51.monster.giant_octopus#ink_cloud");
    REQUIRE(f.cast(who, ink).ok);
    REQUIRE(f.c->state().zones.size() == 1);
    const auto& z = f.c->state().zones[0];
    CHECK(z.anchor_n == 2);
    CHECK(z.anchor_x == 10);
    CHECK(z.anchor_y == 10);
    const auto tiles = f.c->zone_tiles(z);
    CHECK(has_tile(tiles, {10, 10}));
    CHECK(has_tile(tiles, {6, 10}));    // 4 tiles past the left edge
    CHECK_FALSE(has_tile(tiles, {5, 10}));
    CHECK(has_tile(tiles, {15, 11}));   // 4 tiles past the right edge of the 2x2
    CHECK_FALSE(has_tile(tiles, {16, 11}));
    CHECK(has_tile(tiles, {10, 6}));    // 4 tiles past the top edge
    CHECK_FALSE(has_tile(tiles, {10, 5}));
    CHECK(has_tile(tiles, {11, 15}));   // 4 tiles past the bottom edge
    CHECK_FALSE(has_tile(tiles, {11, 16}));
    int covered = 0;
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
            if (f.c->zone_covers(z, {x, y})) ++covered;
    CHECK(covered == 10 * 10);          // x and y each run 6..15 inclusive
    Command step;
    step.kind = CommandKind::Step;
    step.to = {11, 10};
    REQUIRE(f.settle(f.c->submit(step)).ok);
    CHECK(f.c->pos(who) == Vec2i{11, 10});
    CHECK(f.c->zone_tiles(f.c->state().zones[0]) == tiles);

    for (auto& k : CombatTestAccess::state(*f.c).combatants)
        if (k.id == who) k.size = rules5e::Size::Huge;   // Enlarge: Large 2x2 grows to Huge 3x3
    CHECK(f.c->footprint_size(who) == 3);
    CHECK(f.c->state().zones[0].anchor_n == 2);
    CHECK(f.c->state().zones[0].anchor_x == 10);
    CHECK(f.c->state().zones[0].anchor_y == 10);
    CHECK(f.c->zone_tiles(f.c->state().zones[0]) == tiles);
    const uint64_t before_grow_move = f.c->hash();
    Command again;
    again.kind = CommandKind::Step;
    again.to = {12, 10};
    REQUIRE(f.settle(f.c->submit(again)).ok);
    CHECK(f.c->pos(who) == Vec2i{12, 10});
    CHECK(f.c->footprint_size(who) == 3);
    CHECK(f.c->state().zones[0].anchor_n == 2);
    CHECK(f.c->state().zones[0].anchor_x == 10);
    CHECK(f.c->state().zones[0].anchor_y == 10);
    CHECK(f.c->zone_tiles(f.c->state().zones[0]) == tiles);
    CHECK(f.c->hash() != before_grow_move);   // the creature moved; the cloud's anchor_n did not
}

TEST_CASE("sight: ink and darkness with a light driver, blindsight, and no driver") {
    auto lib = library();
    world::Chunk wet = arena({{"srd51.monster.octopus", {10, 10}}, {"t.zone.gob", {11, 10}},
                              {"srd51.monster.darkmantle", {8, 10}}}, true);
    Fight bare(lib, wet, false, 2);
    const CombatantId oct = bare.id(0), gob = bare.id(1);
    bare.advance_to(oct);
    const uint32_t ink = rules5e::spell_id_of("srd51.monster.octopus#ink_cloud");
    REQUIRE(bare.cast(oct, ink).ok);
    const auto clear = bare.c->sight_facts_of(gob, oct);
    CHECK(clear.subject.obscured == rules5e::Obscured::None);
    CHECK(clear.subject.light == rules5e::Light::Bright);
    CHECK(rules5e::derive_sight(*rules5e::find(bare.c->state(), gob), clear).can_see);

    Fight lit(lib, wet, true, 2);
    const CombatantId o2 = lit.id(0), g2 = lit.id(1), m2 = lit.id(2);
    lit.advance_to(o2);
    REQUIRE(lit.cast(o2, ink).ok);
    const auto blocked = lit.c->sight_facts_of(g2, o2);
    CHECK(blocked.subject.obscured == rules5e::Obscured::Heavy);
    CHECK_FALSE(blocked.subject.magical_darkness);
    const auto gob_sight = rules5e::derive_sight(*rules5e::find(lit.c->state(), g2), blocked);
    CHECK_FALSE(gob_sight.can_see);
    const auto blind = lit.c->sight_facts_of(m2, o2);
    const auto mantle_sight = rules5e::derive_sight(*rules5e::find(lit.c->state(), m2), blind);
    CHECK(rules5e::find(lit.c->state(), m2)->blindsight_ft == 60);
    CHECK(mantle_sight.can_see);
    CHECK(mantle_sight.sense == rules5e::Sense::Blindsight);

    world::Chunk aura_map = arena({{"srd51.monster.darkmantle", {8, 10}}, {"t.zone.gob", {10, 10}}}, false);
    Fight dark(lib, aura_map, true, 4);
    const CombatantId dm = dark.id(0), victim = dark.id(1);
    dark.advance_to(dm);
    const uint32_t aura = rules5e::spell_id_of("srd51.monster.darkmantle#darkness_aura");
    REQUIRE(dark.cast(dm, aura).ok);
    const auto dv = dark.c->sight_facts_of(victim, dm);
    CHECK(dv.subject.magical_darkness);
    CHECK(dv.subject.obscured == rules5e::Obscured::Heavy);
    CHECK(rules5e::find(dark.c->state(), victim)->darkvision_ft == 60);
    CHECK_FALSE(rules5e::derive_sight(*rules5e::find(dark.c->state(), victim), dv).can_see);
    const auto self = dark.c->sight_facts_of(dm, victim);
    const auto own = rules5e::derive_sight(*rules5e::find(dark.c->state(), dm), self);
    CHECK(own.can_see);
    CHECK(own.sense == rules5e::Sense::Blindsight);
}

TEST_CASE("devil's sight sees normally inside Darkness Aura within its range") {
    auto lib = library();
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/lemure.json"), "monster"));
    world::Chunk map = arena({{"srd51.monster.darkmantle", {8, 10}}, {"srd51.monster.lemure", {9, 10}},
                              {"t.zone.gob", {10, 10}}}, false);
    Fight f(lib, map, true, 5);
    const CombatantId dm = f.id(0), lemure = f.id(1), gob = f.id(2);
    f.advance_to(dm);
    const uint32_t aura = rules5e::spell_id_of("srd51.monster.darkmantle#darkness_aura");
    REQUIRE(f.cast(dm, aura).ok);
    REQUIRE(f.c->state().zones.size() == 1);
    CHECK(f.c->zone_covers(f.c->state().zones[0], f.c->pos(lemure)));
    CHECK(f.c->distance_tiles(lemure, gob) * 5 <= 120);
    const auto* seer = rules5e::find(f.c->state(), lemure);
    REQUIRE(seer);
    CHECK(seer->devils_sight);
    const auto facts = f.c->sight_facts_of(lemure, gob);
    CHECK(facts.subject.magical_darkness);
    CHECK(facts.distance_ft <= seer->darkvision_ft);
    const auto sees = rules5e::derive_sight(*seer, facts);
    CHECK(sees.can_see);
    CHECK(sees.sense == rules5e::Sense::Sight);
    const auto blocked = rules5e::derive_sight(*rules5e::find(f.c->state(), gob), f.c->sight_facts_of(gob, lemure));
    CHECK_FALSE(blocked.can_see);
}

TEST_CASE("darkness aura moves with the darkmantle, ends on concentration or at 10 minutes, once a day") {
    auto lib = library();
    world::Chunk map = arena({{"srd51.monster.darkmantle", {8, 10}}, {"t.zone.gob", {16, 10}}}, false);
    Fight f(lib, map, true, 6);
    const CombatantId dm = f.id(0);
    f.advance_to(dm);
    const uint32_t aura = rules5e::spell_id_of("srd51.monster.darkmantle#darkness_aura");
    REQUIRE(f.cast(dm, aura).ok);
    REQUIRE(f.c->state().zones.size() == 1);
    CHECK(f.c->state().zones[0].concentration);
    CHECK(f.c->state().zones[0].timed.rounds_left == 100);
    CHECK(f.c->state().zones[0].anchor_n == 0);
    CHECK(rules5e::find(f.c->state(), dm)->concentration_spell == aura);
    const auto before = f.c->zone_tiles(f.c->state().zones[0]);
    CHECK(has_tile(before, {8, 10}));
    CHECK(has_tile(before, {5, 10}));
    CHECK_FALSE(has_tile(before, {4, 10}));
    Command step;
    step.kind = CommandKind::Step;
    step.to = {9, 10};
    REQUIRE(f.settle(f.c->submit(step)).ok);
    const auto after = f.c->zone_tiles(f.c->state().zones[0]);
    CHECK(has_tile(after, {9, 10}));
    CHECK(has_tile(after, {6, 10}));
    CHECK_FALSE(has_tile(after, {5, 10}));
    CHECK(after != before);
    Command drop;
    drop.request = {dm, ActionKind::EndConcentration};
    REQUIRE(f.settle(f.c->submit(drop)).ok);
    CHECK(f.c->state().zones.empty());
    CHECK(rules5e::find(f.c->state(), dm)->concentration_spell == 0);

    f.end_turn();
    f.advance_to(dm);
    auto second = f.cast(dm, aura);
    CHECK_FALSE(second.ok);
    CHECK(second.error == "no uses left");
    rules5e::EncounterState short_roster = f.c->state();
    rng::Rng rest = make_rest_rng(6);
    REQUIRE(short_rest(short_roster, dm, rest, 0).ok);
    for (const auto& u : short_roster.features)
        if (u.actor == dm && u.feature_id == aura) CHECK(u.used == 1);
    rules5e::EncounterState long_roster = f.c->state();
    REQUIRE(long_rest(long_roster, dm).ok);
    for (const auto& u : long_roster.features)
        if (u.actor == dm && u.feature_id == aura) CHECK(u.used == 0);

    Fight timer(lib, map, true, 8);
    const CombatantId caster = timer.id(0);
    timer.advance_to(caster);
    REQUIRE(timer.cast(caster, aura).ok);
    const int cast_round = timer.c->state().round;
    while (!timer.c->state().zones.empty() && timer.c->state().round < cast_round + 110) timer.end_turn();
    CHECK(timer.c->state().zones.empty());
    CHECK(timer.c->state().round == cast_round + 100);

    const Command ai = next_command(*timer.c, timer.id(1));
    CHECK(ai.request.spell_id != aura);
}

TEST_CASE("underwater: a flyer above the water is dry, and below the surface is wet") {
    auto lib = library();
    world::Chunk wet = arena({{"srd51.monster.giant_eagle", {10, 10}}, {"t.zone.gob", {20, 20}}}, false);
    paint_water(wet, {{10, 10}, {11, 10}, {10, 11}, {11, 11}});
    wet.content_hash = world::compute_content_hash(wet);
    Fight f(lib, wet, false, 8);
    const CombatantId bird = f.id(0);
    CHECK(f.c->footprint_size(bird) == 2);
    CHECK(f.c->abs_height_ft(bird) == 0);
    CHECK(f.c->underwater(bird));
    REQUIRE(f.c->set_altitude(bird, 5, 0));
    CHECK(f.c->abs_height_ft(bird) > 0);
    CHECK_FALSE(f.c->underwater(bird));
    REQUIRE(f.c->set_altitude(bird, -5, 0));
    CHECK(f.c->abs_height_ft(bird) < 0);
    CHECK(f.c->underwater(bird));
}

TEST_CASE("legendary create_zone refuses dry land and snapshots the footprint when wet") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json beast = load_json("content/packs/srd51.core/monsters/goblin.json");
    beast["$schema"] = "monster@7";
    beast["id"] = "t.zone.legend";
    beast["hit_points"]["average"] = 40;
    beast["legendary_actions_per_round"] = 3;
    beast["actions"].push_back(zone_action("ink"));
    beast["legendary_actions"] = Json::array({
        {{"id", "ink"}, {"name", "Ink"}, {"description", "Release the ink."}, {"cost", 1},
         {"use", {{"action", "ink"}}}},
    });
    REQUIRE_FALSE(lib.add(beast, "monster"));
    REQUIRE_FALSE(lib.add(goblin_base(), "monster"));
    const uint32_t ink = rules5e::spell_id_of("t.zone.legend#ink");

    auto offer_ink = [&](Fight& f, CombatantId who) {
        for (int i = 0; i < 8 && f.c->state().legendary_window.candidate != who && !f.c->state().ended; ++i) f.end_turn();
        REQUIRE(f.c->state().legendary_window.candidate == who);
        Command use;
        use.request = {who, ActionKind::LegendaryAction, who};
        use.request.feature_id = 1;
        return f.settle(f.c->submit(use));
    };

    world::Chunk dry = arena({{"t.zone.legend", {10, 10}}, {"t.zone.gob", {20, 20}}}, false);
    Fight dry_fight(lib, dry, false, 2);
    const CombatantId dry_id = dry_fight.id(0);
    const uint8_t dry_pool = rules5e::find(dry_fight.c->state(), dry_id)->la_cur;
    auto refused = offer_ink(dry_fight, dry_id);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error == "not underwater");
    CHECK(dry_fight.c->state().zones.empty());
    CHECK(rules5e::find(dry_fight.c->state(), dry_id)->la_cur == dry_pool);

    world::Chunk wet = arena({{"t.zone.legend", {10, 10}}, {"t.zone.gob", {20, 20}}}, false);
    paint_water(wet, {{10, 10}});
    wet.content_hash = world::compute_content_hash(wet);
    Fight wet_fight(lib, wet, false, 2);
    const CombatantId wet_id = wet_fight.id(0);
    auto placed = offer_ink(wet_fight, wet_id);
    REQUIRE_MESSAGE(placed.ok, placed.error);
    REQUIRE(wet_fight.c->state().zones.size() == 1);
    CHECK(wet_fight.c->state().zones[0].anchor_n == 1);
    CHECK(wet_fight.c->state().zones[0].anchor_x == 10);
    CHECK(wet_fight.c->state().zones[0].anchor_y == 10);
    CHECK(wet_fight.c->state().zones[0].has_anchor_tile);
    CHECK(wet_fight.c->state().zones[0].spell_id == ink);
}

TEST_CASE("schema 14 and the wyrmling digest stay put") {
    CHECK(kSimEventSchemaVersion == 14);
    std::ifstream g(kRoot + "/scenarios/wyrmling_breath/golden.txt");
    REQUIRE(g.good());
    std::string all((std::istreambuf_iterator<char>(g)), std::istreambuf_iterator<char>());
    CHECK(all.find("digest e3a911c69efcd4bc") != std::string::npos);
}
