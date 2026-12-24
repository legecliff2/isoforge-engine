// B1 / B4 content: Steam, Ice and Magma Mephit Death Burst as a death-event area_save, and Ankheg
// bite grapple max_size large. Dust Mephit stays descriptive (blinded-only burst). No new hash tag.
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
using rules5e::Ability;
using rules5e::ActionKind;
using rules5e::AreaShape;
using rules5e::Condition;
using rules5e::DamageType;
using rules5e::EventKind;
using rules5e::OnSave;
using rules5e::RiderKind;
using rules5e::Size;
using rules5e::TriggerOn;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kFighter = "srd51.character.fighter_1";
const char* kSteam = "srd51.monster.steam_mephit";
const char* kIce = "srd51.monster.ice_mephit";
const char* kMagma = "srd51.monster.magma_mephit";
const char* kDust = "srd51.monster.dust_mephit";
const char* kAnkheg = "srd51.monster.ankheg";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
world::Chunk arena(std::vector<std::pair<std::string, Vec2i>> spawns, const char* team1 = "") {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        std::string ov;
        if (i == 1 && team1[0]) ov = std::string("{\"team\":\"") + team1 + "\"}";
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ov});
    }
    c.content_hash = world::compute_content_hash(c);
    return c;
}
void end_turn(Combat& c) {
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    REQUIRE(c.submit(e).ok);
}
void to_turn(Combat& c, CombatantId id) {
    for (int i = 0; i < 12 && rules5e::current_actor(c.state()) != id; ++i) end_turn(c);
    REQUIRE(rules5e::current_actor(c.state()) == id);
}
bool has(const Combat& c, CombatantId id, Condition k) { return rules5e::find(c.state(), id)->conditions & rules5e::bit(k); }
ContentLibrary pack_lib() {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    return lib;
}
const rules5e::SpellDef* burst_of(const ContentLibrary& lib, const char* id) {
    const auto* a = lib.find(id);
    REQUIRE(a);
    REQUIRE(a->base.triggers.size() == 1);
    CHECK(a->base.triggers[0].on == TriggerOn::Death);
    REQUIRE(a->base.triggers[0].effects.size() == 1);
    CHECK(a->base.triggers[0].effects[0].kind == RiderKind::AreaSave);
    REQUIRE(a->trigger_spell_ids.size() == 1);
    const auto* d = lib.spells()->find(a->trigger_spell_ids[0]);
    REQUIRE(d);
    CHECK(d->kind == rules5e::SpellEffectKind::Save);
    CHECK_FALSE(d->is_spell);
    CHECK(d->area == AreaShape::Sphere);
    CHECK(d->area_size_ft == 5);
    CHECK(d->range_ft == 0);
    CHECK(d->save_ability == Ability::Dex);
    return d;
}
Json one_hp(const char* file, const char* id) {
    Json m = load_json(std::string("content/packs/srd51.core/monsters/") + file);
    m["id"] = id;
    m["hit_points"]["average"] = 1;
    return m;
}
Json always_hit_ankheg() {
    Json m = load_json("content/packs/srd51.core/monsters/ankheg.json");
    m["id"] = "t.ankheg";
    m["hit_points"]["average"] = 400;
    m["actions"][0]["to_hit"] = 40;
    return m;
}
Json tank(const char* file, const char* id) {
    Json m = load_json(std::string("content/packs/srd51.core/monsters/") + file);
    m["id"] = id;
    m["hit_points"]["average"] = 400;
    return m;
}

struct BurstWant {
    const char* pack_id;
    const char* file;
    const char* test_id;
    int dc;
    int dice_count;
    int dice_sides;
    DamageType type;
    OnSave on_save;
};

void kill_and_check_burst(const BurstWant& w) {
    ContentLibrary lib = pack_lib();
    REQUIRE_FALSE(lib.add(one_hp(w.file, w.test_id), "monster"));
    Json fighter = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    fighter["hit_points"]["average"] = 2000;
    REQUIRE_FALSE(lib.add(fighter, "character"));
    const auto* compiled = burst_of(lib, w.test_id);
    CHECK(compiled->fixed_dc == w.dc);
    CHECK(compiled->dice.count == w.dice_count);
    CHECK(compiled->dice.sides == w.dice_sides);
    CHECK(compiled->damage_type == w.type);
    CHECK(compiled->on_save == w.on_save);

    int done = 0, failed = 0, saved = 0;
    for (uint64_t seed = 0; seed < 40; ++seed) {
        auto ch = arena({{w.test_id, Vec2i{5, 5}}, {kFighter, Vec2i{6, 5}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const CombatantId meph = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
        for (int i = 0; i < 40 && !rules5e::find(c->state(), meph)->dead; ++i) {
            if (rules5e::current_actor(c->state()) == foe) {
                Command a;
                a.request = {foe, ActionKind::Attack, meph};
                a.request.attack_index = 0;
                REQUIRE(c->submit(a).ok);
                c->settle(nullptr);
                if (rules5e::find(c->state(), meph)->dead) break;
            }
            end_turn(*c);
        }
        REQUIRE(rules5e::find(c->state(), meph)->dead);
        bool fired = false, saw_save = false;
        int dealt = -1;
        bool success = false;
        for (const auto& e : c->events()) {
            if (e.kind != SimEvent::Kind::Rules) continue;
            if (e.rules.kind == EventKind::FeatureTriggered && e.rules.actor == meph &&
                e.rules.b == int32_t(TriggerOn::Death))
                fired = true;
            if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == foe &&
                e.rules.target == CombatantId(Ability::Dex)) {
                saw_save = true;
                success = (e.rules.c & 1) != 0;
            }
            if (e.rules.kind == EventKind::DamageDealt && e.rules.target == foe) dealt = e.rules.a;
        }
        CHECK(fired);
        CHECK(saw_save);
        if (!saw_save) continue;
        ++done;
        if (success) {
            ++saved;
            if (w.on_save == OnSave::None) CHECK(dealt <= 0);
            else CHECK(dealt >= -1);   // half of 1 is 0, and a 0-damage save may emit no DamageDealt
        } else {
            ++failed;
            CHECK(dealt > 0);
            CHECK(rules5e::find(c->state(), foe)->hp < rules5e::find(c->state(), foe)->hp_max);
        }
        CHECK(rules5e::find(c->state(), meph)->death_triggers_done);
    }
    CHECK(done > 0);
    CHECK(failed > 0);
    (void)saved;
}
}  // namespace

TEST_CASE("B1 mephit Death Burst: steam, ice and magma compile the printed area_save; dust stays descriptive") {
    auto lib = pack_lib();
    const auto* steam = burst_of(lib, kSteam);
    CHECK(steam->fixed_dc == 10);
    CHECK(steam->dice == rules5e::DiceExpr{1, 8, 0});
    CHECK(steam->damage_type == DamageType::Fire);
    CHECK(steam->on_save == OnSave::None);
    const auto* ice = burst_of(lib, kIce);
    CHECK(ice->fixed_dc == 10);
    CHECK(ice->dice == rules5e::DiceExpr{1, 8, 0});
    CHECK(ice->damage_type == DamageType::Slashing);
    CHECK(ice->on_save == OnSave::Half);
    const auto* magma = burst_of(lib, kMagma);
    CHECK(magma->fixed_dc == 11);
    CHECK(magma->dice == rules5e::DiceExpr{2, 6, 0});
    CHECK(magma->damage_type == DamageType::Fire);
    CHECK(magma->on_save == OnSave::Half);
    const auto* dust = lib.find(kDust);
    REQUIRE(dust);
    CHECK(dust->base.triggers.empty());
    CHECK(dust->trigger_spell_ids.empty());
}

TEST_CASE("B1 steam mephit Death Burst fires on death: Dex DC 10, 1d8 fire, no half on success") {
    kill_and_check_burst({kSteam, "steam_mephit.json", "t.steam_burst", 10, 1, 8, DamageType::Fire, OnSave::None});
}

TEST_CASE("B1 ice mephit Death Burst fires on death: Dex DC 10, 1d8 slashing, half on success") {
    kill_and_check_burst({kIce, "ice_mephit.json", "t.ice_burst", 10, 1, 8, DamageType::Slashing, OnSave::Half});
}

TEST_CASE("B1 magma mephit Death Burst fires on death: Dex DC 11, 2d6 fire, half on success") {
    kill_and_check_burst({kMagma, "magma_mephit.json", "t.magma_burst", 11, 2, 6, DamageType::Fire, OnSave::Half});
}

TEST_CASE("B4 ankheg grapple: max_size large accepts a Large target and rejects a Huge one") {
    auto lib = pack_lib();
    const auto* pack = lib.find(kAnkheg);
    REQUIRE(pack);
    REQUIRE(pack->grapple_on_hit.count(0) == 1);
    CHECK(pack->grapple_on_hit.at(0).escape_dc == 13);
    CHECK(pack->grapple_on_hit.at(0).exclusive);
    CHECK_FALSE(pack->grapple_on_hit.at(0).restrains);
    CHECK(pack->grapple_on_hit.at(0).max_size == int8_t(Size::Large));

    REQUIRE_FALSE(lib.add(always_hit_ankheg(), "monster"));
    REQUIRE_FALSE(lib.add(tank("ogre.json", "t.ogre"), "monster"));
    REQUIRE_FALSE(lib.add(tank("hill_giant.json", "t.hill"), "monster"));
    const auto& g = lib.find("t.ankheg")->grapple_on_hit.at(0);
    CHECK(g.max_size == int8_t(Size::Large));

    {
        auto ch = arena({{"t.ankheg", Vec2i{4, 4}}, {"t.ogre", Vec2i{6, 4}}}, "prey");
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const CombatantId ank = ch.spawns[0].stable_id, ogre = ch.spawns[1].stable_id;
        to_turn(*c, ank);
        const int hp = rules5e::find(c->state(), ogre)->hp;
        Command bite;
        bite.request = {ank, ActionKind::Attack, ogre};
        bite.request.attack_index = 0;
        bite.request.target_within_5ft = true;
        const auto br = c->submit(bite);
        REQUIRE_MESSAGE(br.ok, br.error);
        c->settle(nullptr);
        CHECK(rules5e::find(c->state(), ogre)->hp < hp);
        CHECK(has(*c, ogre, Condition::Grappled));
    }
    {
        auto ch = arena({{"t.ankheg", Vec2i{4, 4}}, {"t.hill", Vec2i{6, 4}}}, "prey");
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const CombatantId ank = ch.spawns[0].stable_id, hill = ch.spawns[1].stable_id;
        to_turn(*c, ank);
        const int hp = rules5e::find(c->state(), hill)->hp;
        Command bite;
        bite.request = {ank, ActionKind::Attack, hill};
        bite.request.attack_index = 0;
        bite.request.target_within_5ft = true;
        const auto br = c->submit(bite);
        REQUIRE_MESSAGE(br.ok, br.error);
        c->settle(nullptr);
        CHECK(rules5e::find(c->state(), hill)->hp < hp);
        CHECK_FALSE(has(*c, hill, Condition::Grappled));
    }
}
