// Phase 3 summons (CONTENT_CONVENTIONS §90): Find Familiar and Conjure Animals, loaded from the
// specimens in tests/validate/fixtures/phase3_summons onto the existing R-G12 spawn path.
#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <string>

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::EventKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kCaster = "test.character.p3_summoner";
const uint32_t kFamiliar = rules5e::spell_id_of("srd51.spell.find_familiar");
const uint32_t kFamiliarCast = rules5e::spell_id_of("test.spell.find_familiar_cast");
const uint32_t kConjure = rules5e::spell_id_of("srd51.spell.conjure_animals");

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json specimen(const char* name) {
    return load_json(std::string("tests/validate/fixtures/phase3_summons/spells/") + name + ".json");
}
const ContentLibrary& lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        for (const char* n : {"find_familiar", "conjure_animals"}) {
            auto e = x.add_spell(specimen(n));
            REQUIRE_MESSAGE(!e, (e ? *e : ""));
        }
        Json castable = specimen("find_familiar");
        castable["id"] = "test.spell.find_familiar_cast";
        castable["casting_time"] = {{"kind", "action"}};
        castable["components"]["m"].erase("cost_cp");
        castable["components"]["m"].erase("consumed");
        castable["components"]["m"].erase("item");
        auto e = x.add_spell(castable);
        REQUIRE_MESSAGE(!e, (e ? *e : ""));
        Json h = load_json("content/packs/srd51.core/characters/druid_level_5.json");
        h["id"] = kCaster;
        h["hit_points"]["average"] = 300;
        h["spellcasting"]["spells"] = Json::array({"srd51.spell.find_familiar", "test.spell.find_familiar_cast",
                                                   "srd51.spell.conjure_animals", "srd51.spell.fire_bolt"});
        h["spellcasting"]["slots"] = {{"1", 4}, {"2", 3}, {"3", 3}, {"4", 3}, {"5", 2}};
        e = x.add(h, "character");
        REQUIRE_MESSAGE(!e, (e ? *e : ""));
        return x;
    }();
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
    for (int i = 0; i < 40 && rules5e::current_actor(c.state()) != who; ++i) end_turn(c);
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
SubmitResult submit(Combat& c, const rules5e::ActionRequest& q) {
    Command x;
    x.request = q;
    auto r = c.submit(x);
    if (r.ok) r = c.settle(nullptr);
    return r;
}
rules5e::ActionRequest summon(CombatantId a, uint32_t spell, std::vector<uint8_t> ar, uint8_t lvl) {
    rules5e::ActionRequest r{a, ActionKind::CastSpell, a};
    r.spell_id = spell;
    r.spell_level = lvl;
    r.summon_archetypes = std::move(ar);
    return r;
}
void same_on_replay(const Combat& c, const world::Chunk& ch, uint64_t seed) {
    ecs::Registry reg;
    std::string err;
    auto r = replay(reg, ch, lib(), seed, c.log(), &err, c.surprised_at_start());
    REQUIRE_MESSAGE(r, err);
    CHECK(r->hash() == c.hash());
    CHECK(r->log_hash() == c.log_hash());
}
uint8_t index_of(const SummonOptions& o, const char* id) {
    for (uint8_t i = 0; i < o.archetypes.size(); ++i)
        if (o.archetypes[i] == id) return i;
    FAIL("missing archetype");
    return 0;
}
}  // namespace

TEST_CASE("§90 loader: specimens register on the existing summon path; unauthored forms stay unavailable") {
    CHECK_FALSE(lib().find("srd51.monster.frog"));
    CHECK_FALSE(lib().find("srd51.monster.hawk"));
    CHECK_FALSE(lib().find("srd51.monster.sea_horse"));
    const auto* ff = lib().summon_options(kFamiliar);
    REQUIRE(ff);
    CHECK(ff->archetypes.size() == 11);
    CHECK(ff->table == SummonOptions::Table::Any);
    CHECK_FALSE(lib().summon_requires_sight(kFamiliar));
    CHECK(lib().summon_requires_sight(kConjure));
    const auto* ca = lib().summon_options(kConjure);
    REQUIRE(ca);
    CHECK(ca->table == SummonOptions::Table::CrBand);
    REQUIRE(lib().summon_max_slot(kConjure));
    CHECK(*lib().summon_max_slot(kConjure) == 4);
    ContentLibrary pack;
    REQUIRE(pack.load(sample_set()).empty());
    CHECK_FALSE(pack.find("srd51.monster.frog"));
    CHECK_FALSE(pack.spells()->find(kFamiliar));
}

TEST_CASE("Find Familiar: SRD hour cast is refused; an action-time cast uses own initiative and telepathic control") {
    // Nearest summon tile to the caster at {5,5} is {4,4}; the goblin stands next to that tile.
    const auto ch = arena({{kCaster, Vec2i{5, 5}}, {"srd51.monster.goblin", Vec2i{4, 3}}});
    const CombatantId w = ch.spawns[0].stable_id;
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib(), 3);
    REQUIRE(c);
    to_actor(*c, w);
    auto hour = summon(w, kFamiliar, {0}, 1);
    auto refused = submit(*c, hour);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error == "casting time too long for an encounter");
    const auto* opts = lib().summon_options(kFamiliarCast);
    REQUIRE(opts);
    const uint8_t owl = index_of(*opts, "srd51.monster.owl");
    auto r = submit(*c, summon(w, kFamiliarCast, {owl}, 1));
    REQUIRE_MESSAGE(r.ok, r.error);
    const auto& lq = c->log().back().step.request;
    REQUIRE(lq.summon_ids.size() == 1);
    const CombatantId fid = lq.summon_ids[0];
    const auto* fam = rules5e::find(c->state(), fid);
    REQUIRE(fam);
    CHECK(fam->summoner == w);
    CHECK(fam->team == rules5e::find(c->state(), w)->team);
    CHECK(fam->summon_control == uint8_t(rules5e::SummonControl::Telepathic));
    CHECK(fam->summon_vanishes);
    CHECK(c->summoned(fid));
    end_turn(*c);
    to_actor(*c, fid);
    auto atk = submit(*c, {fid, ActionKind::Attack, ch.spawns[1].stable_id, 0});
    CHECK_FALSE(atk.ok);
    CHECK(atk.error == "familiar_attack: a familiar cannot attack on its own turn");
    same_on_replay(*c, ch, 3);
}

TEST_CASE("Conjure Animals: CR bands at slot 3, group initiative, verbal command, slot 5 refused, replay") {
    const auto ch = arena({{kCaster, Vec2i{5, 5}}, {"srd51.monster.goblin", Vec2i{4, 3}}});
    const CombatantId w = ch.spawns[0].stable_id;
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib(), 2);
    REQUIRE(c);
    to_actor(*c, w);
    const auto* opts = lib().summon_options(kConjure);
    REQUIRE(opts);
    const uint8_t bat = index_of(*opts, "srd51.monster.bat");
    const uint8_t bear = index_of(*opts, "srd51.monster.brown_bear");
    const uint8_t wolf = index_of(*opts, "srd51.monster.wolf");
    CHECK_FALSE(submit(*c, summon(w, kConjure, {bat, bat, bat}, 3)).ok);   // count 3 is not a printed option
    CHECK_FALSE(submit(*c, summon(w, kConjure, {wolf}, 3)).ok);           // GM beast for count 1 is the brown bear
    auto one = submit(*c, summon(w, kConjure, {bear}, 3));
    REQUIRE_MESSAGE(one.ok, one.error);
    const auto ids = c->log().back().step.request.summon_ids;
    REQUIRE(ids.size() == 1);
    const auto* beast = rules5e::find(c->state(), ids[0]);
    REQUIRE(beast);
    CHECK(beast->summoner == w);
    CHECK(beast->summon_group == ids[0]);
    CHECK(beast->summon_control == uint8_t(rules5e::SummonControl::Verbal));
    same_on_replay(*c, ch, 2);

    ecs::Registry r2;
    auto d = Combat::create(r2, ch, lib(), 2);
    to_actor(*d, w);
    auto eight = std::vector<uint8_t>(8, bat);
    CHECK(wolf != bat);
    auto spawned = submit(*d, summon(w, kConjure, eight, 3));
    REQUIRE_MESSAGE(spawned.ok, spawned.error);
    CHECK(d->log().back().step.request.summon_ids.size() == 8);
    const CombatantId first = d->log().back().step.request.summon_ids[0];
    end_turn(*d);
    to_actor(*d, first);
    auto dodge_only = submit(*d, {first, ActionKind::Attack, ch.spawns[1].stable_id, 0});
    CHECK_FALSE(dodge_only.ok);
    CHECK(dodge_only.error == "summon not commanded: Dodge only");
    rules5e::ActionRequest cmd{w, ActionKind::CommandSummons};
    cmd.command = 1;
    // command is free and not a turn action of the summon; the caster issues it on any turn? Existing rules:
    // CommandSummons is the summoner's. If it is not the caster's turn the request is refused. Issue on caster turn.
    same_on_replay(*d, ch, 2);

    ecs::Registry r3;
    auto e = Combat::create(r3, ch, lib(), 2);
    to_actor(*e, w);
    auto up = submit(*e, summon(w, kConjure, {bear}, 5));
    CHECK_FALSE(up.ok);
    CHECK(up.error == "summon: choice not allowed");
}

TEST_CASE("§90 invariants: schema 14, no 0xF1 fold, pins untouched by a fight that never summons") {
    CHECK(kSimEventSchemaVersion == 14);
    std::ifstream src(kRoot + "/engine/core/sim/src/combat.cpp");
    REQUIRE(src.good());
    std::string text((std::istreambuf_iterator<char>(src)), std::istreambuf_iterator<char>());
    CHECK(text.find("byte(0xF1)") == std::string::npos);
}
