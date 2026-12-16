// Session feed for area breaths. The wyrmling scenario is driven the way encounter_runner
// drives it. Noting a burst only reads spell_def and area_preview, so the sim digest stays
// the checked-in golden.
#include <doctest/doctest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "assets/schema_registry.hpp"
#include "breath_feed.hpp"
#include "ecs/registry.hpp"
#include "rules5e/spells.hpp"
#include "session.hpp"
#include "sim/combat.hpp"
#include "sim/content.hpp"
#include "sim/driver.hpp"
#include "world/chunk.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace slice;
using assets::Json;

namespace {

std::filesystem::path repo_root() {
    return std::filesystem::path(SLICE_PACK_ROOT).parent_path().parent_path();
}

std::string slurp(const std::filesystem::path& path) {
    std::ifstream in(path);
    REQUIRE(in.good());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

world::Chunk open_map() {
    world::Chunk chunk{};
    chunk.format_version = world::kChunkFormatVersion;
    chunk.coord = {0, 0, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "tiles.dungeon.floor_01", "tiles.dungeon.wall_01"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    return chunk;
}

void place(world::Chunk& chunk, const std::string& archetype, Vec2i tile, const char* team) {
    world::EntitySpawn spawn;
    spawn.archetype = archetype;
    spawn.tile = tile;
    spawn.stable_id = world::spawn_stable_id(chunk.coord, uint32_t(chunk.spawns.size()));
    spawn.overrides_json = std::string("{\"team\":\"") + team + "\"}";
    chunk.spawns.push_back(std::move(spawn));
}

std::optional<sim::Combat> make_fight(ecs::Registry& reg, world::Chunk& chunk, sim::ContentLibrary& lib, uint64_t seed,
                                    const std::vector<std::tuple<std::string, Vec2i, const char*>>& actors, std::string& err) {
    chunk = open_map();
    for (const auto& [arch, tile, team] : actors) place(chunk, arch, tile, team);
    return sim::Combat::create(reg, chunk, lib, seed, &err);
}

// encounter_runner's loop, one command at a time, so the feed sees each committed suffix.
// No light driver and no session torches: those are not part of the scenario digest.
uint32_t step_scenario(sim::Combat& combat, BreathFeedState& feed, bool* saw_line) {
    sim::NearestEnemyPolicy policy;
    std::optional<sim::Combat::TurnKey> turn;
    std::optional<uint32_t> target;
    const sim::ReactionDeciderFn decider = [&](const sim::Combat& cc, const sim::NeedsDecision& n) {
        return policy.decide_reaction(cc, n);
    };
    uint32_t commands = 0;
    size_t events_seen = combat.events().size();
    size_t log_seen = combat.log().size();
    auto note = [&] {
        const uint64_t before = combat.hash();
        const size_t ev_n = combat.events().size();
        breath_note_committed(feed, combat, std::span<const sim::SimEvent>(combat.events()).subspan(events_seen),
                              std::span<const sim::LogEntry>(combat.log()).subspan(log_seen));
        CHECK(combat.hash() == before);
        CHECK(combat.events().size() == ev_n);
        events_seen = combat.events().size();
        log_seen = combat.log().size();
        if (saw_line && !*saw_line) {
            for (const BreathBurstView& b : feed.live) {
                if (b.shape != BreathShape::Line) continue;
                uint32_t caster = 0;
                const rules5e::SpellDef* def = nullptr;
                for (const rules5e::Combatant& cb : combat.state().combatants) {
                    const sim::Archetype* a = combat.archetype(cb.id);
                    if (!a) continue;
                    if (b.look_key.size() <= a->id.size() || b.look_key[a->id.size()] != '#') continue;
                    if (b.look_key.compare(0, a->id.size(), a->id) != 0) continue;
                    caster = cb.id;
                    def = combat.spell_def(rules5e::spell_id_of(b.look_key));
                    break;
                }
                REQUIRE(caster != 0);
                REQUIRE(def);
                CHECK(b.origin == combat.pos(caster));
                CHECK(b.tiles == combat.area_preview(caster, *def, b.aim));
                CHECK_FALSE(b.tiles.empty());
                CHECK(def->area == rules5e::AreaShape::Line);
                *saw_line = true;
            }
        }
    };
    while (!combat.ended() && commands < 20000) {
        if (combat.state().legendary_window.x != 0) {
            sim::Command pass;
            pass.request = {combat.state().legendary_window.candidate, rules5e::ActionKind::LegendaryAction};
            auto r = combat.submit(pass);
            if (r.ok && r.status == sim::StepStatus::NeedsDecision) r = combat.settle(decider);
            ++commands;
            REQUIRE_MESSAGE(r.ok, r.error);
            note();
            continue;
        }
        if (!turn || !(*turn == combat.turn_key())) {
            turn = combat.turn_key();
            target = policy.choose_target(combat, rules5e::turn_body(combat.state()));
        }
        const sim::Command cmd = sim::next_command(combat, target);
        auto r = combat.submit(cmd);
        if (r.ok && r.status == sim::StepStatus::NeedsDecision) r = combat.settle(decider);
        ++commands;
        REQUIRE_MESSAGE(r.ok, r.error);
        note();
    }
    return commands;
}

uint32_t id_of(const sim::Combat& combat, const std::string& archetype) {
    for (const rules5e::Combatant& cb : combat.state().combatants) {
        const sim::Archetype* a = combat.archetype(cb.id);
        if (a && a->id == archetype) return cb.id;
    }
    return 0;
}

} // namespace

TEST_CASE("breath shape: no area draws nothing, and only a non-spell cone or line whose id ends in _breath") {
    rules5e::SpellDef def;
    def.content_id = "srd51.monster.young_gold_dragon#weakening_breath";
    def.is_spell = false;
    def.area = rules5e::AreaShape::None;
    CHECK_FALSE(breath_burst_shape(def));
    def.area = rules5e::AreaShape::Sphere;
    CHECK_FALSE(breath_burst_shape(def));
    def.area = rules5e::AreaShape::Cube;
    CHECK_FALSE(breath_burst_shape(def));
    def.area = rules5e::AreaShape::Cylinder;
    CHECK_FALSE(breath_burst_shape(def));
    def.area = rules5e::AreaShape::Cone;
    CHECK(breath_burst_shape(def) == BreathShape::Cone);
    def.area = rules5e::AreaShape::Line;
    CHECK(breath_burst_shape(def) == BreathShape::Line);
    def.is_spell = true;
    CHECK_FALSE(breath_burst_shape(def));
    def.is_spell = false;
    def.content_id = "srd51.monster.black_dragon_wyrmling#bite";
    CHECK_FALSE(breath_burst_shape(def));
    def.dice = {0, 0, 0};
    CHECK_FALSE(breath_damage_of(def));
    def.dice = {5, 8, 0};
    def.damage_type = rules5e::DamageType::Acid;
    CHECK(breath_damage_of(def) == eng::iso2d::BreathDamage::Acid);
}

TEST_CASE("wyrmling breath: a line burst matches area_preview, expires, and the digest is unchanged") {
    const auto root = repo_root();
    const Json doc = Json::parse(slurp(root / "scenarios/wyrmling_breath/scenario.json"));
    REQUIRE(doc["id"] == "sample.wyrmling_breath");
    const uint64_t seed = doc["seed"].get<uint64_t>();
    const int cap = doc["round_cap"].get<int>();
    REQUIRE(doc["party"].size() == 1);
    REQUIRE(doc["monsters"].size() == 1);
    const auto tile_of = [](const Json& actor) {
        return Vec2i{actor["tile"]["x"].get<int>(), actor["tile"]["y"].get<int>()};
    };
    const std::string fighter_arch = doc["party"][0]["archetype"].get<std::string>();
    const std::string dragon_arch = doc["monsters"][0]["archetype"].get<std::string>();

    sim::ContentLibrary lib;
    REQUIRE(lib.load_pack((std::filesystem::path(SLICE_PACK_ROOT) / SLICE_PACK).string()).empty());
    ecs::Registry reg;
    world::Chunk chunk;
    std::string err;
    auto combat = make_fight(reg, chunk, lib, seed,
                             {{fighter_arch, tile_of(doc["party"][0]), "party"},
                              {dragon_arch, tile_of(doc["monsters"][0]), "monsters"}},
                             err);
    REQUIRE_MESSAGE(combat, err);
    for (const auto& spawn : chunk.spawns) CHECK(combat->grid().walkable(spawn.tile));
    combat->set_scenario_end(sim::ScenarioEnd{sim::ScenarioEndKind::Teams, uint16_t(cap)});

    BreathFeedState feed;
    bool saw = false;
    const uint32_t commands = step_scenario(*combat, feed, &saw);
    CHECK(commands == 17);
    CHECK(combat->ended());
    CHECK(combat->hash() == 0xe3a911c69efcd4bcull);
    const std::string golden = slurp(root / "scenarios/wyrmling_breath/golden.txt");
    CHECK(golden.find("digest e3a911c69efcd4bc") != std::string::npos);
    REQUIRE(saw);

    const uint64_t after = combat->hash();
    const auto* def = combat->spell_def(rules5e::spell_id_of(dragon_arch + "#acid_breath"));
    REQUIRE(def);
    breath_set_clock(feed, eng::iso2d::breath_span_ms(eng::iso2d::resolve_breath_look(def->content_id, eng::iso2d::BreathDamage::Acid)));
    CHECK(feed.live.empty());
    CHECK(combat->hash() == after);
}

TEST_CASE("breath feed: cone tiles, aim fallback, a spell with no area, and the session clock") {
    sim::ContentLibrary lib;
    REQUIRE(lib.load_pack((std::filesystem::path(SLICE_PACK_ROOT) / SLICE_PACK).string()).empty());
    const std::string dragon_arch = "srd51.monster.red_dragon_wyrmling";
    const std::string fighter_arch = "srd51.character.fighter_1";
    ecs::Registry reg;
    world::Chunk chunk;
    std::string err;
    auto made = make_fight(reg, chunk, lib, 3,
                           {{fighter_arch, {8, 8}, "party"}, {dragon_arch, {10, 8}, "monsters"}}, err);
    REQUIRE_MESSAGE(made, err);
    sim::Combat& combat = *made;
    const uint32_t dragon = id_of(combat, dragon_arch);
    const uint32_t fighter = id_of(combat, fighter_arch);
    REQUIRE(dragon != 0);
    REQUIRE(fighter != 0);
    const auto* def = combat.spell_def(rules5e::spell_id_of(dragon_arch + "#fire_breath"));
    REQUIRE(def);
    CHECK(def->area == rules5e::AreaShape::Cone);

    sim::NearestEnemyPolicy policy;
    const sim::ReactionDeciderFn decider = [&](const sim::Combat& cc, const sim::NeedsDecision& n) {
        return policy.decide_reaction(cc, n);
    };
    for (int i = 0; i < 8 && rules5e::current_actor(combat.state()) != dragon; ++i) {
        sim::Command end;
        end.request = {rules5e::current_actor(combat.state()), rules5e::ActionKind::EndTurn};
        auto r = combat.submit(end);
        while (r.needs) r = combat.decide({r.needs->window_seq, false, 0});
        REQUIRE(r.ok);
    }
    REQUIRE(rules5e::current_actor(combat.state()) == dragon);

    const size_t ev0 = combat.events().size();
    const size_t log0 = combat.log().size();
    sim::Command cast;
    cast.aim = true;
    cast.to = combat.pos(fighter);
    cast.request = {dragon, rules5e::ActionKind::CastSpell};
    cast.request.spell_id = def->id;
    cast.request.spell_level = 0;
    auto r = combat.submit(cast);
    if (r.ok && r.status == sim::StepStatus::NeedsDecision) r = combat.settle(decider);
    REQUIRE_MESSAGE(r.ok, r.error);

    const uint64_t hashed = combat.hash();
    BreathFeedState feed;
    auto events = std::span<const sim::SimEvent>(combat.events()).subspan(ev0);
    auto logged = std::span<const sim::LogEntry>(combat.log()).subspan(log0);
    breath_note_committed(feed, combat, events, logged);
    CHECK(combat.hash() == hashed);
    REQUIRE(feed.live.size() == 1);
    CHECK(feed.live[0].shape == BreathShape::Cone);
    CHECK(feed.live[0].look_key == def->content_id);
    CHECK(feed.live[0].aim == combat.pos(fighter));
    CHECK(feed.live[0].tiles == combat.area_preview(dragon, *def, feed.live[0].aim));
    CHECK_FALSE(feed.live[0].tiles.empty());
    CHECK(feed.live[0].origin == combat.pos(dragon));

    std::vector<sim::LogEntry> stripped(logged.begin(), logged.end());
    for (sim::LogEntry& entry : stripped) entry.to.reset();
    BreathFeedState fallback;
    breath_note_committed(fallback, combat, events, stripped);
    REQUIRE(fallback.live.size() == 1);
    CHECK(fallback.live[0].tiles == combat.area_preview(dragon, *def, fallback.live[0].aim));
    CHECK(combat.hash() == hashed);

    // Weakening Breath is a cone save_effect. The suffix look is the gas row from the breath-look table.
    // A separate no-area id keeps the "draws nothing" check; the real breath is not that id.
    const std::string gold_arch = "srd51.monster.young_gold_dragon";
    const std::string weaken_key = gold_arch + "#weakening_breath";
    ecs::Registry gold_reg;
    world::Chunk gold_chunk;
    std::string gold_err;
    auto gold_made = make_fight(gold_reg, gold_chunk, lib, 5,
                                {{fighter_arch, {2, 2}, "party"}, {gold_arch, {12, 2}, "monsters"}}, gold_err);
    REQUIRE_MESSAGE(gold_made, gold_err);
    sim::Combat& gold = *gold_made;
    const uint32_t gold_id = id_of(gold, gold_arch);
    REQUIRE(gold_id != 0);
    REQUIRE(lib.spells());
    const uint32_t weaken_spell = rules5e::spell_id_of(weaken_key);
    const rules5e::SpellDef* weaken = gold.spell_def(weaken_spell);
    REQUIRE(weaken);
    CHECK(weaken->content_id == weaken_key);
    CHECK(weaken->area == rules5e::AreaShape::Cone);
    CHECK(breath_burst_shape(*weaken) == BreathShape::Cone);
    const eng::iso2d::BreathLook& weaken_look = eng::iso2d::resolve_breath_look(weaken_key, std::nullopt);
    CHECK(weaken_look.key == "weakening_breath");
    CHECK(weaken_look.medium == eng::iso2d::BreathMedium::Gas);
    CHECK(weaken_look.pattern == eng::iso2d::ZonePattern::Specks);
    CHECK(weaken_look.secondary == eng::iso2d::ZonePattern::Stripes);
    const std::string none_key = gold_arch + "#placeholder_breath";
    const uint32_t none_spell = rules5e::spell_id_of(none_key);
    if (!gold.spell_def(none_spell)) {
        rules5e::SpellDef recorded;
        recorded.content_id = none_key;
        recorded.id = none_spell;
        recorded.is_spell = false;
        recorded.area = rules5e::AreaShape::None;
        REQUIRE(lib.spells()->add(std::move(recorded)));
    }
    const rules5e::SpellDef* none_def = gold.spell_def(none_spell);
    REQUIRE(none_def);
    CHECK_FALSE(breath_burst_shape(*none_def));

    const uint64_t gold_hash = gold.hash();
    sim::SimEvent noted[2];
    noted[0].kind = sim::SimEvent::Kind::Rules;
    noted[0].rules.kind = rules5e::EventKind::ActionUsed;
    noted[0].rules.actor = gold_id;
    noted[0].rules.a = int32_t(none_spell);
    noted[0].rules.b = 0;
    noted[1].kind = sim::SimEvent::Kind::SpellTarget;
    noted[1].actor = gold_id;
    noted[1].rules.a = int32_t(none_spell);
    noted[1].tile = gold.pos(id_of(gold, fighter_arch));
    BreathFeedState none;
    breath_note_committed(none, gold, std::span<const sim::SimEvent>(noted, 2), {});
    CHECK(none.live.empty());
    CHECK(gold.hash() == gold_hash);

    // A spell id with no SpellDef is skipped the same way: the aim is present, and nothing is drawn.
    const uint32_t missing_spell = rules5e::spell_id_of(gold_arch + "#no_such_breath");
    CHECK_FALSE(gold.spell_def(missing_spell));
    sim::SimEvent missing[2];
    missing[0].kind = sim::SimEvent::Kind::Rules;
    missing[0].rules.kind = rules5e::EventKind::ActionUsed;
    missing[0].rules.actor = gold_id;
    missing[0].rules.a = int32_t(missing_spell);
    missing[0].rules.b = 0;
    missing[1].kind = sim::SimEvent::Kind::SpellTarget;
    missing[1].actor = gold_id;
    missing[1].rules.a = int32_t(missing_spell);
    missing[1].tile = gold.pos(id_of(gold, fighter_arch));
    BreathFeedState gone;
    breath_note_committed(gone, gold, std::span<const sim::SimEvent>(missing, 2), {});
    CHECK(gone.live.empty());
    CHECK(gold.hash() == gold_hash);

    std::string session_err;
    auto session = Session::open({{SLICE_PACK_ROOT}, {SLICE_PACK}, 1, true}, &session_err);
    REQUIRE_MESSAGE(session, session_err);
    const uint64_t session_hash = session->combat_hash();
    session->set_frame_ms(5000);
    CHECK(session->combat_hash() == session_hash);
    CHECK(session_hash != 0);
    const ViewModel vm = session->view();
    CHECK(vm.frame_ms == 5000);
    CHECK(vm.breaths.empty());
    CHECK(session->combat_hash() == session_hash);
}
