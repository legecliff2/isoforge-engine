// Creature lights (CONTENT_CONVENTIONS §83): emits_light is loaded, the light driver attaches one source per living
// carrier, and ignited_illumination toggles as a bonus action. 0xEC folds only while ablaze.
#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <string>

#include "assets/content_migrations.hpp"
#include "sim/combat.hpp"
#include "sim/light_driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using rules5e::Condition;
using rules5e::EventKind;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json monster_file(const char* name) { return load_json(std::string("content/packs/srd51.core/monsters/") + name + ".json"); }

world::Chunk arena(std::vector<std::pair<std::string, Vec2i>> spawns, std::vector<Vec2i> walls = {}) {
    world::Chunk c{};
    c.coord = {0, 0, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : walls) {
        c.layers[0][std::size_t(w.y * 32 + w.x)].tile = 2;
        c.layers[2][std::size_t(w.y * 32 + w.x)].flags = world::tile_flags::kBlocksSight | world::tile_flags::kBlocksMove;
    }
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ""});
    c.content_hash = world::compute_content_hash(c);
    return c;
}
void advance_to(Combat& c, CombatantId who) {
    for (int i = 0; i < 8 && rules5e::current_actor(c.state()) != who; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(c.submit(e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
rules5e::Combatant* poke(Combat& c, CombatantId id) {
    return const_cast<rules5e::Combatant*>(rules5e::find(c.state(), id));
}
uint32_t feature_of(const Archetype& a, const char* kind) {
    for (const auto& f : a.active)
        if (f.kind == kind) return f.feature_id;
    return 0;
}
SubmitResult use(Combat& c, CombatantId id, uint32_t fid) {
    Command u;
    u.request = {id, ActionKind::UseFeature};
    u.request.feature_id = fid;
    return c.submit(u);
}
LightSample sample_at(const LightFrame& frame, Vec2i tile) {
    const int cs = world::kChunkSize;
    const int cx = tile.x >= 0 ? tile.x / cs : -((-tile.x + cs - 1) / cs);
    const int cy = tile.y >= 0 ? tile.y / cs : -((-tile.y + cs - 1) / cs);
    for (const auto& ch : frame.chunks)
        if (ch.coord.x == cx && ch.coord.y == cy) {
            const int lx = tile.x - cx * cs, ly = tile.y - cy * cs;
            return ch.samples[std::size_t(ly * cs + lx)];
        }
    LightSample dark;
    return dark;
}
const Combat::CreatureLightSource* light_of(const std::vector<Combat::CreatureLightSource>& lights, CombatantId id) {
    for (const auto& L : lights)
        if (L.carrier == id) return &L;
    return nullptr;
}

struct LitFight {
    ContentLibrary lib;
    ecs::Registry reg;
    world::Chunk chunk;
    std::unique_ptr<LightDriver> driver;
    std::optional<Combat> c;
    explicit LitFight(ContentLibrary library, std::vector<std::pair<std::string, Vec2i>> spawns, std::vector<Vec2i> walls = {})
        : lib(std::move(library)) {
        chunk = arena(std::move(spawns), std::move(walls));
        if (chunk.spawns.size() > 1) chunk.spawns[0].overrides_json = R"({"team":"party"})";
        chunk.content_hash = world::compute_content_hash(chunk);
        c = Combat::create(reg, chunk, lib, 11);
        REQUIRE(c);
        LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = Ambient{AmbientKind::None, Light::Dark};
        driver = std::make_unique<LightDriver>(std::move(in));
        c->attach_light_driver(driver.get());
    }
};
}  // namespace

TEST_CASE("creature lights: loader reads emits_light, presets, and refuses bad radii") {
    CHECK(kSimEventSchemaVersion == 14);
    CHECK(assets::kMonsterSchemaVersion == 7);
    ContentLibrary lib;
    for (const char* name : {"nightmare", "azer", "giant_fire_beetle", "magmin", "goblin"}) {
        auto err = lib.add(monster_file(name), "monster");
        REQUIRE_MESSAGE(!err, err.value_or(""));
    }
    const Archetype* night = lib.find("srd51.monster.nightmare");
    const Archetype* azer = lib.find("srd51.monster.azer");
    const Archetype* beetle = lib.find("srd51.monster.giant_fire_beetle");
    const Archetype* magmin = lib.find("srd51.monster.magmin");
    const Archetype* gob = lib.find("srd51.monster.goblin");
    REQUIRE(night);
    REQUIRE(azer);
    REQUIRE(beetle);
    REQUIRE(magmin);
    REQUIRE(gob);
    CHECK(night->creature_light.always_on);
    CHECK(night->creature_light.bright_ft == 10);
    CHECK(night->creature_light.dim_ft == 10);
    CHECK(night->creature_light.preset == "nightmare");
    CHECK_FALSE(night->creature_light.toggle);
    CHECK(azer->creature_light.always_on);
    CHECK(azer->creature_light.preset == "azer");
    CHECK(azer->creature_light.bright_ft == 10);
    CHECK(beetle->creature_light.preset == "giant_fire_beetle");
    CHECK(beetle->creature_light.bright_ft == 10);
    CHECK(beetle->creature_light.dim_ft == 10);
    CHECK(magmin->creature_light.toggle);
    CHECK_FALSE(magmin->creature_light.always_on);
    CHECK(magmin->creature_light.bright_ft == 10);
    CHECK(magmin->creature_light.dim_ft == 10);
    CHECK(magmin->creature_light.preset == "magmin");
    CHECK(feature_of(*magmin, "ignited_illumination") != 0);
    CHECK_FALSE(gob->creature_light.always_on);
    CHECK_FALSE(gob->creature_light.toggle);

    Json bad = monster_file("goblin");
    bad["$schema"] = "monster@5";
    bad["id"] = "t.bad_light";
    bad["emits_light"] = {{"bright_ft", 7}, {"dim_ft", 10}};
    auto e = lib.add(bad, "monster");
    REQUIRE(e);
    CHECK(e->find("multiple of 5") != std::string::npos);
    bad["emits_light"] = {{"bright_ft", 60}, {"dim_ft", 65}};
    e = lib.add(bad, "monster");
    REQUIRE(e);
    CHECK(e->find("exceeds 120") != std::string::npos);
    bad["$schema"] = "monster@4";
    bad["emits_light"] = {{"bright_ft", 10}, {"dim_ft", 10}};
    e = lib.add(bad, "monster", "", 4);
    REQUIRE(e);
    CHECK(e->find("emits_light needs a monster@5 file") != std::string::npos);

    Json both = monster_file("magmin");
    both["id"] = "t.both";
    both["emits_light"] = {{"bright_ft", 10}, {"dim_ft", 10}};
    e = lib.add(both, "monster");
    REQUIRE(e);
    CHECK(e->find("emits_light together with ignited_illumination") != std::string::npos);

    Json ch = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    ch["id"] = "t.pc_light";
    ch["traits"] = Json::array({{{"id", "ig"}, {"name", "Ignited Illumination"}, {"description", "x"},
                                 {"effect", {{"kind", "ignited_illumination"}, {"bright_ft", 10}, {"dim_ft", 10}}}}});
    e = lib.add(ch, "character");
    REQUIRE(e);
    CHECK(e->find("only valid on monsters") != std::string::npos);

    Json unknown = monster_file("goblin");
    unknown["$schema"] = "monster@5";
    unknown["id"] = "t.glowbug";
    unknown["emits_light"] = {{"bright_ft", 10}, {"dim_ft", 10}};
    REQUIRE_FALSE(lib.add(unknown, "monster"));
    CHECK(lib.find("t.glowbug")->creature_light.preset == "srd51.core.light.torch");
}

TEST_CASE("creature lights: nightmare radius, centre, movement, walls, and nonmagical darkness") {
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(monster_file("nightmare"), "monster"));
    REQUIRE_FALSE(lib.add(monster_file("goblin"), "monster"));
    LitFight f(std::move(lib), {{"srd51.monster.goblin", {12, 10}}, {"srd51.monster.nightmare", {10, 10}}});
    const CombatantId gob = f.chunk.spawns[0].stable_id;
    const CombatantId night = f.chunk.spawns[1].stable_id;
    const auto lights = f.c->creature_lights();
    const auto* src = light_of(lights, night);
    REQUIRE(src);
    CHECK(src->id == kCreatureLightIdBase + 1);
    CHECK(src->bright_ft == 10);
    CHECK(src->dim_ft == 10);
    CHECK(src->preset == "nightmare");
    CHECK(src->tile == carrier_centre(f.c->pos(night), f.c->footprint_size(night)));
    CHECK(f.c->footprint_size(night) == 2);
    CHECK(src->tile == Vec2i{10, 10});
    auto frame = f.driver->latest();
    REQUIRE(frame);
    CHECK(sample_at(*frame, {10, 10}).level == Light::Bright);   // 0 ft
    CHECK(sample_at(*frame, {12, 10}).level == Light::Bright);   // 10 ft
    CHECK(sample_at(*frame, {13, 10}).level == Light::Dim);      // 15 ft
    CHECK(sample_at(*frame, {14, 10}).level == Light::Dim);      // 20 ft
    CHECK(sample_at(*frame, {15, 10}).level == Light::Dark);     // 25 ft
    CHECK_FALSE(light_of(f.c->creature_lights(), gob));

    advance_to(*f.c, night);
    Command step;
    step.kind = CommandKind::Step;
    step.to = {11, 10};
    REQUIRE(f.c->submit(step).ok);
    CHECK(light_of(f.c->creature_lights(), night)->tile == Vec2i{11, 10});

    ContentLibrary wlib;
    REQUIRE_FALSE(wlib.add(monster_file("nightmare"), "monster"));
    REQUIRE_FALSE(wlib.add(monster_file("goblin"), "monster"));
    std::vector<Vec2i> wall;
    for (int x = 6; x <= 14; ++x) wall.push_back({x, 8});
    LitFight walled(std::move(wlib), {{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.nightmare", {10, 10}}}, wall);
    auto wframe = walled.driver->latest();
    REQUIRE(wframe);
    CHECK(sample_at(*wframe, {10, 6}).level == Light::Dark);   // 20 ft, but the wall blocks the trace

    LightWorld world;
    world.ambient = Ambient{AmbientKind::None, Light::Dark};
    AttachedLight mundane;
    mundane.id = kCreatureLightIdBase;
    mundane.carrier = Carrier::Creature;
    mundane.bright_ft = 10;
    mundane.dim_ft = 10;
    mundane.flags = light_src::kLit;
    world.sources.push_back(attached_source(mundane, {10, 10}, "nightmare"));
    CHECK((world.sources[0].flags & light_src::kMagical) == 0);
    LightZone darkness;
    darkness.zone_id = 1;
    darkness.flags = rules5e::kZoneMagicalDarkness | rules5e::kZoneHeavyObscured;
    darkness.spell_level = 2;
    darkness.tiles = {{10, 10}};
    world.zones.push_back(darkness);
    world.normalise();
    const LightSample inside = light_at(world, {10, 10});
    CHECK(inside.level == Light::Dark);
    CHECK((inside.flags & light_flags::kMagicalDark) != 0);
}

TEST_CASE("creature lights: a creature with no darkvision sees by the nightmare, and fog agrees") {
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(monster_file("nightmare"), "monster"));
    Json fighter = load_json("content/packs/srd51.core/characters/fighter_level_5.json");
    fighter["id"] = "t.human";
    fighter["senses"] = {{"passive_perception", 10}};
    REQUIRE_FALSE(lib.add(fighter, "character"));
    LitFight f(std::move(lib), {{"t.human", {12, 10}}, {"srd51.monster.nightmare", {10, 10}}});
    const CombatantId human = f.chunk.spawns[0].stable_id;
    const CombatantId night = f.chunk.spawns[1].stable_id;
    const auto* viewer = rules5e::find(f.c->state(), human);
    REQUIRE(viewer);
    CHECK(viewer->darkvision_ft == 0);
    const rules5e::Sight near = rules5e::derive_sight(*viewer, f.c->sight_facts_of(human, night));
    CHECK(near.can_see);   // bright light: the unseen-target disadvantage, which keys off !can_see, does not apply
    CHECK(near.obscured == rules5e::Obscured::None);
    const auto* tv = [&]() -> const TeamVisibility* {
        for (const auto& t : f.driver->visibility().teams())
            if (t.team == viewer->team) return &t;
        return nullptr;
    }();
    REQUIRE(tv);
    bool sees_source = false;
    for (const auto& ch : tv->chunks)
        if (ch.coord == f.chunk.coord) sees_source = ch.seen_now.test(10, 10);
    CHECK(sees_source);

    ContentLibrary dark;
    Json g = monster_file("goblin");
    g["id"] = "t.dark";
    g["senses"] = {{"passive_perception", 10}};
    REQUIRE_FALSE(dark.add(g, "monster"));
    Json foe = monster_file("goblin");
    foe["id"] = "t.foe";
    REQUIRE_FALSE(dark.add(foe, "monster"));
    LitFight unlit(std::move(dark), {{"t.dark", {12, 10}}, {"t.foe", {10, 10}}});
    const auto* dv = rules5e::find(unlit.c->state(), unlit.chunk.spawns[0].stable_id);
    REQUIRE(dv);
    CHECK(dv->darkvision_ft == 0);
    const rules5e::Sight blind =
        rules5e::derive_sight(*dv, unlit.c->sight_facts_of(unlit.chunk.spawns[0].stable_id, unlit.chunk.spawns[1].stable_id));
    CHECK_FALSE(blind.can_see);
}

TEST_CASE("creature lights: magmin starts dark, toggles, dies dark, stays lit while unconscious") {
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(monster_file("magmin"), "monster"));
    REQUIRE_FALSE(lib.add(monster_file("goblin"), "monster"));
    LitFight f(std::move(lib), {{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.magmin", {10, 10}}});
    const CombatantId mag = f.chunk.spawns[1].stable_id;
    const uint32_t fid = feature_of(*f.lib.find("srd51.monster.magmin"), "ignited_illumination");
    REQUIRE(fid != 0);
    CHECK_FALSE(f.c->ignited(mag));
    CHECK_FALSE(light_of(f.c->creature_lights(), mag));

    advance_to(*f.c, mag);
    const uint64_t before = f.c->hash();
    auto on = use(*f.c, mag, fid);
    REQUIRE_MESSAGE(on.ok, on.error);
    CHECK(f.c->ignited(mag));
    CHECK_FALSE(f.c->state().budget.bonus_action);
    CHECK(f.c->state().budget.action);
    // creature_lights() returns by value. Keep the vector alive: a pointer into the temporary
    // is dangling, and MSVC debug fills that heap with 0xDD (bright_ft read back as 56797).
    const auto lights_on = f.c->creature_lights();
    const auto* src = light_of(lights_on, mag);
    REQUIRE(src);
    CHECK(src->bright_ft == 10);
    CHECK(src->dim_ft == 10);
    CHECK(src->preset == "magmin");
    CHECK(src->from_toggle);
    CHECK(f.c->hash() != before);
    bool used = false;
    for (const auto& e : f.c->events())
        used |= e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::FeatureUsed && e.rules.actor == mag &&
                e.rules.a == int(fid) && e.rules.b == 1;
    CHECK(used);
    auto again = use(*f.c, mag, fid);
    CHECK_FALSE(again.ok);
    CHECK(again.error.find("bonus action") != std::string::npos);
    CHECK(f.c->ignited(mag));

    ecs::Registry reg2;
    std::string err;
    auto rep = replay(reg2, f.chunk, f.lib, 11, f.c->log(), &err);
    REQUIRE_MESSAGE(rep, err);
    CHECK(rep->ignited(mag));
    CHECK(rep->hash() == f.c->hash());

    rules5e::add_condition(*poke(*f.c, mag), Condition::Unconscious);
    CHECK(f.c->ignited(mag));
    CHECK(light_of(f.c->creature_lights(), mag));
    auto while_down = use(*f.c, mag, fid);
    CHECK_FALSE(while_down.ok);
    CHECK(f.c->ignited(mag));
    poke(*f.c, mag)->conditions &= ~rules5e::bit(Condition::Unconscious);

    Command end;
    end.request = {mag, ActionKind::EndTurn};
    REQUIRE(f.c->submit(end).ok);
    advance_to(*f.c, mag);
    auto off = use(*f.c, mag, fid);
    REQUIRE_MESSAGE(off.ok, off.error);
    CHECK_FALSE(f.c->ignited(mag));
    CHECK_FALSE(light_of(f.c->creature_lights(), mag));
    REQUIRE(f.c->submit(end).ok);
    advance_to(*f.c, mag);
    CHECK_FALSE(f.c->ignited(mag));
    CHECK(f.c->hash() != before);
    ecs::Registry reg_off;
    auto rep_off = replay(reg_off, f.chunk, f.lib, 11, f.c->log(), &err);
    REQUIRE_MESSAGE(rep_off, err);
    CHECK_FALSE(rep_off->ignited(mag));
    CHECK(rep_off->hash() == f.c->hash());

    ContentLibrary lib3;
    REQUIRE_FALSE(lib3.add(monster_file("magmin"), "monster"));
    REQUIRE_FALSE(lib3.add(monster_file("goblin"), "monster"));
    LitFight lit_then_dead(std::move(lib3), {{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.magmin", {10, 10}}});
    const CombatantId burning = lit_then_dead.chunk.spawns[1].stable_id;
    const uint32_t burn_id = feature_of(*lit_then_dead.lib.find("srd51.monster.magmin"), "ignited_illumination");
    advance_to(*lit_then_dead.c, burning);
    REQUIRE(use(*lit_then_dead.c, burning, burn_id).ok);
    CHECK(lit_then_dead.c->ignited(burning));
    poke(*lit_then_dead.c, burning)->hp = 0;
    poke(*lit_then_dead.c, burning)->dead = true;
    Command dead_end;
    dead_end.request = {burning, ActionKind::EndTurn};
    REQUIRE(lit_then_dead.c->submit(dead_end).ok);
    CHECK_FALSE(lit_then_dead.c->ignited(burning));
    CHECK_FALSE(light_of(lit_then_dead.c->creature_lights(), burning));
}

TEST_CASE("creature lights: incapacitated refuses the toggle, and overrides.ablaze starts it lit") {
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(monster_file("magmin"), "monster"));
    REQUIRE_FALSE(lib.add(monster_file("goblin"), "monster"));
    LitFight f(std::move(lib), {{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.magmin", {8, 8}}});
    const CombatantId mag = f.chunk.spawns[1].stable_id;
    const uint32_t fid = feature_of(*f.lib.find("srd51.monster.magmin"), "ignited_illumination");
    advance_to(*f.c, mag);
    rules5e::add_condition(*poke(*f.c, mag), Condition::Incapacitated);
    auto refused = use(*f.c, mag, fid);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error == "incapacitated");
    CHECK_FALSE(f.c->ignited(mag));
    CHECK_FALSE(f.c->can_use_feature(mag, fid));

    ContentLibrary lit;
    REQUIRE_FALSE(lit.add(monster_file("magmin"), "monster"));
    REQUIRE_FALSE(lit.add(monster_file("goblin"), "monster"));
    ecs::Registry reg;
    world::Chunk ch = arena({{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.magmin", {8, 8}}});
    ch.spawns[0].overrides_json = R"({"team":"party"})";
    ch.spawns[1].overrides_json = R"({"ablaze":true})";
    ch.content_hash = world::compute_content_hash(ch);
    auto c = Combat::create(reg, ch, lit, 3);
    REQUIRE(c);
    CHECK(c->ignited(ch.spawns[1].stable_id));
    CHECK(light_of(c->creature_lights(), ch.spawns[1].stable_id));
    ContentLibrary darklib;
    REQUIRE_FALSE(darklib.add(monster_file("magmin"), "monster"));
    REQUIRE_FALSE(darklib.add(monster_file("goblin"), "monster"));
    ecs::Registry regd;
    world::Chunk dark = arena({{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.magmin", {8, 8}}});
    dark.spawns[0].overrides_json = R"({"team":"party"})";
    dark.content_hash = world::compute_content_hash(dark);
    auto quiet = Combat::create(regd, dark, darklib, 3);
    REQUIRE(quiet);
    CHECK(c->hash() != quiet->hash());   // same events; the difference is the 0xEC fold
    poke(*c, ch.spawns[1].stable_id)->dead = true;
    poke(*quiet, dark.spawns[1].stable_id)->dead = true;
    CHECK_FALSE(light_of(c->creature_lights(), ch.spawns[1].stable_id));
    CHECK(c->hash() == quiet->hash());   // a dead carrier is not folded

    world::Chunk bad = arena({{"srd51.monster.goblin", {4, 4}}, {"srd51.monster.magmin", {8, 8}}});
    bad.spawns[1].overrides_json = R"({"ablaze":true})";
    ContentLibrary only_gob;
    REQUIRE_FALSE(only_gob.add(monster_file("goblin"), "monster"));
    bad.spawns[0].archetype = "srd51.monster.goblin";
    bad.spawns[1].archetype = "srd51.monster.goblin";
    ecs::Registry regb;
    std::string err;
    CHECK_FALSE(Combat::create(regb, bad, only_gob, 3, &err));
    CHECK(err.find("needs ignited_illumination") != std::string::npos);

    world::Chunk typo = arena({{"srd51.monster.goblin", {2, 2}}, {"srd51.monster.magmin", {6, 6}}});
    typo.spawns[1].overrides_json = R"({"ablaze":"yes"})";
    ContentLibrary both;
    REQUIRE_FALSE(both.add(monster_file("goblin"), "monster"));
    REQUIRE_FALSE(both.add(monster_file("magmin"), "monster"));
    ecs::Registry regt;
    err.clear();
    CHECK_FALSE(Combat::create(regt, typo, both, 3, &err));
    CHECK(err.find("must be a boolean") != std::string::npos);
}

TEST_CASE("creature lights: pins, wyrmling digest, and the slow replay pin stay put") {
    {
        std::ifstream g(kRoot + "/scenarios/wyrmling_breath/golden.txt");
        REQUIRE(g.good());
        std::string all((std::istreambuf_iterator<char>(g)), std::istreambuf_iterator<char>());
        CHECK(all.find("digest e3a911c69efcd4bc") != std::string::npos);
    }
    auto contains = [](const std::string& rel, const char* needle) {
        std::ifstream in(kRoot + "/" + rel);
        REQUIRE(in.good());
        std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return all.find(needle) != std::string::npos;
    };
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", "0x7d07f41eb15cb93c"));
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", "0x56e20376f120e057"));
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", "0xbe39aaf00a82fb29"));
    const std::string pin_suspended = std::string("0x40c5e7a2") + "531bae06";
    const std::string pin_plain = std::string("0x67bca967") + "7135717d";
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", pin_suspended.c_str()));
    CHECK(contains("engine/core/sim/tests/legendary_actions_tests.cpp", pin_plain.c_str()));
    CHECK(contains("engine/rules/tests/spell_batch_zg_tests.cpp", "0x2d92e256d65f9a70"));
    CHECK(kSimEventSchemaVersion == 14);
}
