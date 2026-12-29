// B1 / B4 content: Steam, Ice and Magma Mephit Death Burst as a death-event area_save, Dust Mephit
// Death Burst as a blinded-only area_save, and Ankheg bite grapple max_size large. No new hash tag.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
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

struct BurstRun {
    bool dead = false, fired = false, saw_save = false, success = false;
    int dealt = 0;       // DamageDealt to the adjacent fighter by the burst (0 when no packet)
    int hp_loss = 0;
    bool far_saw_save = false; int far_dealt = 0, far_hp_loss = 0;   // the fighter 20 ft away
};

// Kills a 1-HP copy of the mephit with the adjacent fighter. `dex` overrides the fighter's Dexterity
// before its turn (30: +10, saves even on a 1; -12: -11, fails even on a 20), so the same seed rolls the same dice.
// A second fighter stands 4 tiles (20 ft) away, outside the 5 ft sphere.
BurstRun run_burst(ContentLibrary& lib, const BurstWant& w, uint64_t seed, int dex) {
    BurstRun out;
    auto ch = arena({{w.test_id, Vec2i{5, 5}}, {kFighter, Vec2i{6, 5}}, {kFighter, Vec2i{5, 9}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, seed);
    REQUIRE(c);
    const CombatantId meph = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id, far = ch.spawns[2].stable_id;
    for (auto& k : CombatTestAccess::state(*c).combatants)
        if (k.id == foe || k.id == far) k.abilities.score[std::size_t(Ability::Dex)] = int8_t(dex);
    const int hp0 = rules5e::find(c->state(), foe)->hp;
    const int far_hp0 = rules5e::find(c->state(), far)->hp;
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
    out.dead = rules5e::find(c->state(), meph)->dead;
    bool burst_seen = false;
    for (const auto& e : c->events()) {
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::FeatureTriggered && e.rules.actor == meph &&
            e.rules.b == int32_t(TriggerOn::Death)) {
            out.fired = true;
            burst_seen = true;
        }
        if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == foe &&
                e.rules.target == CombatantId(Ability::Dex)) {
            out.saw_save = true;
            out.success = (e.rules.c & 1) != 0;
        }
        if (burst_seen && e.rules.kind == EventKind::DamageDealt && e.rules.target == foe) out.dealt = e.rules.a;
    }
    out.hp_loss = hp0 - rules5e::find(c->state(), foe)->hp;
    for (const auto& e : c->events()) {
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == far) out.far_saw_save = true;
        if (e.rules.kind == EventKind::DamageDealt && e.rules.target == far) out.far_dealt += e.rules.a;
    }
    out.far_hp_loss = far_hp0 - rules5e::find(c->state(), far)->hp;
    if (out.dead) CHECK(rules5e::find(c->state(), meph)->death_triggers_done);
    return out;
}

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

    int failed = 0, saved = 0, halved_nonzero = 0;
    for (uint64_t seed = 0; seed < 40; ++seed) {
        // Natural outcome: the fighter rolls its own save.
        const BurstRun nat = run_burst(lib, w, seed, 14);
        REQUIRE(nat.dead);
        CHECK(nat.fired);
        CHECK(nat.saw_save);
        // Same seed, forced failure and forced success: the damage roll is shared.
        const BurstRun fail = run_burst(lib, w, seed, -12);
        const BurstRun save = run_burst(lib, w, seed, 30);
        REQUIRE(fail.dead);
        REQUIRE(save.dead);
        CHECK(fail.saw_save);
        CHECK(save.saw_save);
        CHECK_FALSE(fail.success);
        CHECK(save.success);
        CHECK(fail.dealt > 0);
        CHECK(fail.hp_loss == fail.dealt);   // the mephit only ends its turns, so the burst is the sole HP loss
        ++failed;
        ++saved;
        if (w.on_save == OnSave::None) {
            CHECK(save.dealt == 0);
            CHECK(save.hp_loss == 0);
        } else {
            // Half as much damage on a successful save (rounded down).
            CHECK(save.dealt == fail.dealt / 2);
            CHECK(save.hp_loss == fail.dealt / 2);
            if (save.dealt > 0) ++halved_nonzero;
        }
        if (nat.saw_save) {
            if (!nat.success) CHECK(nat.hp_loss == fail.dealt);
            else if (w.on_save == OnSave::None) CHECK(nat.hp_loss == 0);
            else CHECK(nat.hp_loss == fail.dealt / 2);
            if (nat.success) {
                if (w.on_save == OnSave::None) CHECK(nat.dealt == 0);
                else CHECK(nat.dealt == fail.dealt / 2);
            } else {
                CHECK(nat.dealt == fail.dealt);
            }
        }
    }
    CHECK(failed > 0);
    CHECK(saved > 0);   // at least one seed saves (forced), and the natural saves are checked above
    if (w.on_save == OnSave::Half) CHECK(halved_nonzero > 0);

    // Outside the 5 ft sphere: a second fighter 4 tiles (20 ft) away makes no save and takes no damage.
    for (uint64_t seed = 0; seed < 5; ++seed) {
        const BurstRun r = run_burst(lib, w, seed, 14);
        REQUIRE(r.dead);
        CHECK(r.fired);
        CHECK(r.saw_save);   // the adjacent fighter is inside the sphere
        CHECK_FALSE(r.far_saw_save);
        CHECK(r.far_dealt == 0);
        CHECK(r.far_hp_loss == 0);
    }
}
}  // namespace

TEST_CASE("B1 mephit Death Burst: steam, ice and magma compile the printed area_save; dust compiles blinded apply") {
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
    const auto* dust_arch = lib.find(kDust);
    REQUIRE(dust_arch);
    REQUIRE(dust_arch->base.triggers.size() == 1);
    CHECK(dust_arch->base.triggers[0].on == TriggerOn::Death);
    REQUIRE(dust_arch->trigger_spell_ids.size() == 1);
    const auto* dust = lib.spells()->find(dust_arch->trigger_spell_ids[0]);
    REQUIRE(dust);
    CHECK(dust->kind == rules5e::SpellEffectKind::Save);
    CHECK_FALSE(dust->is_spell);
    CHECK(dust->area == AreaShape::Sphere);
    CHECK(dust->area_size_ft == 5);
    CHECK(dust->save_ability == Ability::Con);
    CHECK(dust->fixed_dc == 10);
    CHECK(dust->dice.count == 0);
    CHECK(dust->dice.bonus == 0);
    CHECK(dust->applies_condition);
    CHECK(dust->condition == Condition::Blinded);
    CHECK(dust->repeat_save == rules5e::RepeatSave::StartOfTurn);
    CHECK(dust->duration_rounds == 10);
    REQUIRE(dust_arch->base.innate.size() == 1);
    CHECK(dust_arch->base.innate[0].spell_id == rules5e::spell_id_of("srd51.spell.sleep"));
    CHECK(dust_arch->base.innate[0].uses_max == 1);
    CHECK(dust_arch->base.caster_level == 0);   // CR 1/2 floors to 0; no authored caster_level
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

TEST_CASE("B2 dust mephit Death Burst: failed Con save blinds, success does not, outside 5 ft is untouched, repeat save ends it, no damage") {
    ContentLibrary lib = pack_lib();
    REQUIRE_FALSE(lib.add(one_hp("dust_mephit.json", "t.dust_burst"), "monster"));
    Json fighter = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    fighter["hit_points"]["average"] = 2000;
    REQUIRE_FALSE(lib.add(fighter, "character"));

    auto run = [&](uint64_t seed, int con) {
        struct Out {
            bool dead = false, fired = false, saw_save = false, success = false, blinded = false;
            bool far_saw_save = false, far_blinded = false;
            int hp_loss = 0, far_hp_loss = 0, dealt = 0;
        } out;
        auto ch = arena({{"t.dust_burst", Vec2i{5, 5}}, {kFighter, Vec2i{6, 5}}, {kFighter, Vec2i{5, 9}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const CombatantId meph = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id, far = ch.spawns[2].stable_id;
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == foe || k.id == far) k.abilities.score[std::size_t(Ability::Con)] = int8_t(con);
        const int hp0 = rules5e::find(c->state(), foe)->hp;
        const int far_hp0 = rules5e::find(c->state(), far)->hp;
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
        out.dead = rules5e::find(c->state(), meph)->dead;
        bool burst_seen = false;
        for (const auto& e : c->events()) {
            if (e.kind != SimEvent::Kind::Rules) continue;
            if (e.rules.kind == EventKind::FeatureTriggered && e.rules.actor == meph &&
                e.rules.b == int32_t(TriggerOn::Death)) {
                out.fired = true;
                burst_seen = true;
            }
            if (!out.saw_save && burst_seen && e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == foe &&
                    e.rules.target == CombatantId(Ability::Con)) {
                out.saw_save = true;
                out.success = (e.rules.c & 1) != 0;
            }
            if (burst_seen && e.rules.kind == EventKind::DamageDealt && e.rules.target == foe) out.dealt += e.rules.a;
            if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == far) out.far_saw_save = true;
        }
        out.blinded = has(*c, foe, Condition::Blinded);
        out.far_blinded = has(*c, far, Condition::Blinded);
        out.hp_loss = hp0 - rules5e::find(c->state(), foe)->hp;
        out.far_hp_loss = far_hp0 - rules5e::find(c->state(), far)->hp;
        return out;
    };

    for (uint64_t seed = 0; seed < 8; ++seed) {
        const auto fail = run(seed, -20);   // Con save proficient: -20 keeps 20 + mod + PB below DC 10
        REQUIRE(fail.dead);
        CHECK(fail.fired);
        CHECK(fail.saw_save);
        CHECK_FALSE(fail.success);
        CHECK(fail.blinded);
        CHECK(fail.dealt == 0);
        CHECK(fail.hp_loss == 0);
        CHECK_FALSE(fail.far_saw_save);
        CHECK_FALSE(fail.far_blinded);
        CHECK(fail.far_hp_loss == 0);

        const auto save = run(seed, 30);
        REQUIRE(save.dead);
        CHECK(save.fired);
        CHECK(save.saw_save);
        CHECK(save.success);
        CHECK_FALSE(save.blinded);
        CHECK(save.dealt == 0);
        CHECK(save.hp_loss == 0);
        CHECK_FALSE(save.far_blinded);
    }

    // Repeat save at the start of the blinded fighter's next turn ends the effect on a success.
    {
        // A living goblin keeps the encounter open after the mephit dies, so the blinded fighter gets another turn.
        auto ch = arena({{"t.dust_burst", Vec2i{5, 5}}, {kFighter, Vec2i{6, 5}}, {"srd51.monster.goblin", Vec2i{8, 8}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 4);
        REQUIRE(c);
        const CombatantId meph = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == foe) k.abilities.score[std::size_t(Ability::Con)] = int8_t(-20);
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
        REQUIRE(has(*c, foe, Condition::Blinded));
        const int hp_after_burst = rules5e::find(c->state(), foe)->hp;
        CHECK(hp_after_burst == rules5e::find(c->state(), foe)->hp_max);
        for (auto& e : CombatTestAccess::state(*c).effects)
            if (e.target == foe) e.dc = 1;
        for (auto& k : CombatTestAccess::state(*c).combatants)
            if (k.id == foe) k.abilities.score[std::size_t(Ability::Con)] = 30;
        if (rules5e::current_actor(c->state()) == foe) end_turn(*c);
        to_turn(*c, foe);
        CHECK_FALSE(has(*c, foe, Condition::Blinded));
        CHECK(hp_after_burst == rules5e::find(c->state(), foe)->hp_max);
    }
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
