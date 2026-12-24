// §93 Shapechanger APIs. Fixtures only. Older shapechanger files omit the new keys and still load.
#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <string>

#include "rules5e/damage.hpp"
#include "rules5e/encounter.hpp"
#include "rules5e/spells.hpp"
#include "assets/content_migrations.hpp"
#include "sim/combat.hpp"
#include "sim/events.hpp"
#include "sim/light.hpp"
#include "sim/light_driver.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {
    static CombatOptions& options(Combat& c) { return c.options_; }
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
    static void mark_gone(Combat& c, CombatantId id) {
        for (auto& sl : c.slots_)
            if (sl.id == id) sl.gone = true;
    }
};
}  // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json melee(const char* id, const char* dice, int to_hit) {
    return {{"id", id}, {"name", id}, {"kind", "melee_weapon_attack"}, {"to_hit", to_hit}, {"reach", 5}, {"targets", 1},
            {"damage", Json::array({{{"dice", dice}, {"type", "slashing"}}})}};
}

Json shifter() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "test.monster.shifter";
    m["size"] = "medium";
    m["hit_points"]["average"] = 40;
    m["armor_class"]["value"] = 12;
    m["speed"] = {{"walk", 30}};
    m["shapechanger"] = true;
    m["actions"] = Json::array({melee("bite", "1d6+2", 4)});
    Json shape = {{"id", "shapechanger"}, {"name", "Shapechanger"}, {"description", "x"},
                  {"effect", {{"kind", "shapechanger"},
                              {"refuse_in_sunlight", true},
                              {"zero_hp_form", "mist"},
                              {"forms", Json::array({
                                  {{"id", "hybrid"}, {"name", "Hybrid"}, {"size", "large"}, {"armor_class", 14},
                                   {"actions", Json::array({"bite"})}},
                                  {{"id", "mist"}, {"name", "Mist"},
                                   {"cant_revert_at_zero", true}, {"no_actions", true},
                                   {"immune_nonmagical", true},
                                   {"save_advantage", Json::array({"str", "dex", "con"})}}
                              })}}}};
    m["traits"] = Json::array({shape});
    m.erase("behavior");
    return m;
}

world::Chunk arena() {
    world::Chunk c{};
    c.coord = {6, 6, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    c.spawns.push_back({"test.monster.shifter", {4, 4}, world::spawn_stable_id(c.coord, 0), ""});
    c.spawns.push_back({"srd51.monster.goblin", {8, 4}, world::spawn_stable_id(c.coord, 1), "{\"team\":\"foes\"}"});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

void advance_to(Combat& c, CombatantId who) {
    for (int i = 0; i < 16 && rules5e::current_actor(c.state()) != who; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(c.submit(e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == who);
}
}  // namespace

TEST_CASE("§93 older shapechanger content still loads and the new keys default off") {
    assets::SchemaRegistry reg;
    assets::register_content_schemas(reg);
    Json m = shifter();
    m["traits"][0]["effect"].erase("refuse_in_sunlight");
    m["traits"][0]["effect"].erase("zero_hp_form");
    m["traits"][0]["effect"]["forms"][1].erase("cant_revert_at_zero");
    m["traits"][0]["effect"]["forms"][1].erase("no_actions");
    m["traits"][0]["effect"]["forms"][1].erase("immune_nonmagical");
    m["traits"][0]["effect"]["forms"][1].erase("save_advantage");
    auto r = reg.load(m);
    REQUIRE(r.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(r.data, "monster"));
    const Archetype* a = lib.find("test.monster.shifter");
    REQUIRE(a);
    REQUIRE_FALSE(a->form_features.empty());
    const auto& ff = a->form_features.begin()->second;
    CHECK_FALSE(ff.refuse_in_sunlight);
    CHECK(ff.zero_hp_form.empty());
    CHECK_FALSE(ff.shapes[1].cant_revert_at_zero);
    CHECK_FALSE(ff.shapes[1].no_actions);
    CHECK_FALSE(ff.shapes[1].immune_nonmagical);
    CHECK(ff.shapes[1].save_advantage == 0);
}

TEST_CASE("§93 current_shape_id is the content form id and empty in true form") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    CHECK(combat->in_true_form(self));
    CHECK(combat->current_shape_id(self).empty());
    CHECK(combat->shape_form(self).empty());
    std::string err;
    REQUIRE(combat->force_shape_form(self, "hybrid", &err));
    CHECK_FALSE(combat->in_true_form(self));
    CHECK(combat->current_shape_id(self) == "hybrid");
    CHECK(combat->shape_form(self) == "hybrid");
    const auto* c = rules5e::find(combat->state(), self);
    REQUIRE(c);
    CHECK(c->size == rules5e::Size::Large);
    CHECK(c->ac == 14);
    REQUIRE(combat->force_shape_form(self, "mist", &err));
    CHECK(combat->current_shape_id(self) == "mist");
    CHECK(c->form_no_actions);
    CHECK(c->form_immune_nonmagical);
    CHECK(c->form_save_advantage == 7);
}

TEST_CASE("§93 sunlight refuses Shapechanger and Bright without a sunlight flag does not") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    const CombatantId self = chunk.spawns[0].stable_id;
    const Archetype* arch = nullptr;
    {
        ecs::Registry reg;
        auto plain = Combat::create(reg, chunk, lib, 2);
        REQUIRE(plain);
        CHECK_FALSE(plain->in_sunlight(self));
        arch = lib.find("test.monster.shifter");
        REQUIRE(arch);
        const uint32_t fid = arch->form_features.begin()->first;
        advance_to(*plain, self);
        Command u;
        u.request = {self, ActionKind::UseFeature};
        u.request.feature_id = fid;
        u.request.form_archetype = 1;
        REQUIRE(plain->submit(u).ok);
        CHECK(plain->current_shape_id(self) == "hybrid");
    }
    CombatOptions sun;
    sun.sunlight = true;
    ecs::Registry reg2;
    auto lit = Combat::create(reg2, chunk, lib, 2, sun);
    REQUIRE(lit);
    CHECK(lit->in_sunlight(self));
    const uint32_t fid = lib.find("test.monster.shifter")->form_features.begin()->first;
    advance_to(*lit, self);
    Command u;
    u.request = {self, ActionKind::UseFeature};
    u.request.feature_id = fid;
    u.request.form_archetype = 1;
    auto refused = lit->submit(u);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error.find("sunlight") != std::string::npos);
    CHECK(lit->in_true_form(self));
}

TEST_CASE("§93 mist at 0 HP cannot revert, and nonmagical damage is not taken") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    std::string err;
    REQUIRE(combat->force_shape_form(self, "mist", &err));
    rules5e::EncounterState& st = const_cast<rules5e::EncounterState&>(combat->state());
    rules5e::Combatant* c = nullptr;
    for (auto& k : st.combatants) if (k.id == self) c = &k;
    REQUIRE(c);
    const auto nonmag = rules5e::apply_damage(*c, 9, rules5e::DamageType::Slashing, 0);
    CHECK(nonmag.dealt == 0);
    const auto mag = rules5e::apply_damage(*c, 9, rules5e::DamageType::Slashing, rules5e::kAttackMagical);
    CHECK(mag.dealt == 9);
    advance_to(*combat, self);
    c->hp = 0;
    Command rev;
    rev.request = {self, ActionKind::Revert};
    auto locked = combat->submit(rev);
    CHECK_FALSE(locked.ok);
    CHECK(combat->current_shape_id(self) == "mist");
    c->hp = 10;
    Command rev2;
    rev2.request = {self, ActionKind::Revert};
    auto opened = combat->submit(rev2);
    REQUIRE_MESSAGE(opened.ok, opened.error);
    CHECK(combat->in_true_form(self));
    CHECK(combat->current_shape_id(self).empty());
}

TEST_CASE("§93 dropping to 0 HP assumes the zero_hp_form unless the creature is in sunlight") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    world::Chunk chunk{};
    chunk.coord = {7, 7, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"test.monster.shifter", {4, 4}, world::spawn_stable_id(chunk.coord, 0), ""});
    chunk.spawns.push_back({"srd51.monster.goblin", {5, 4}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"foes\"}"});
    chunk.spawns.push_back({"srd51.monster.goblin", {6, 4}, world::spawn_stable_id(chunk.coord, 2), "{\"team\":\"foes\"}"});
    chunk.content_hash = world::compute_content_hash(chunk);
    const CombatantId self = chunk.spawns[0].stable_id;
    const CombatantId foe = chunk.spawns[1].stable_id;

    auto drop = [&](CombatOptions opt, bool expect_mist) {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2, opt);
        REQUIRE(combat);
        rules5e::EncounterState& st = const_cast<rules5e::EncounterState&>(combat->state());
        for (auto& k : st.combatants) if (k.id == self) k.hp = 1;
        advance_to(*combat, foe);
        bool hit = false;
        for (int i = 0; i < 12 && !hit; ++i) {
            Command atk;
            atk.request = {foe, ActionKind::Attack};
            atk.request.target = self;
            atk.request.attack_index = 0;
            auto r = combat->submit(atk);
            if (!r.ok) {
                Command end;
                end.request = {foe, ActionKind::EndTurn};
                REQUIRE(combat->submit(end).ok);
                advance_to(*combat, foe);
                continue;
            }
            const auto* c = rules5e::find(combat->state(), self);
            REQUIRE(c);
            if (c->hp <= 0 || c->dead) hit = true;
            else {
                Command end;
                end.request = {foe, ActionKind::EndTurn};
                REQUIRE(combat->submit(end).ok);
                advance_to(*combat, foe);
            }
        }
        REQUIRE(hit);
        if (expect_mist) {
            CHECK_FALSE(rules5e::find(combat->state(), self)->dead);
            CHECK(combat->current_shape_id(self) == "mist");
        } else {
            CHECK(rules5e::find(combat->state(), self)->dead);
            CHECK(combat->current_shape_id(self).empty());
        }
    };
    drop({}, true);
    CombatOptions sun;
    sun.sunlight = true;
    drop(sun, false);
}

TEST_CASE("§93 mist refuses every action except Move, Revert, and EndTurn") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    std::string err;
    REQUIRE(combat->force_shape_form(self, "mist", &err));
    advance_to(*combat, self);
    const ActionKind refused[] = {ActionKind::Attack, ActionKind::Dash, ActionKind::Disengage, ActionKind::Dodge,
                                  ActionKind::Help, ActionKind::Hide, ActionKind::Ready, ActionKind::UseObject,
                                  ActionKind::Stabilize, ActionKind::CastSpell, ActionKind::UseFeature,
                                  ActionKind::FlexibleCasting};
    for (ActionKind k : refused) {
        Command c;
        c.request = {self, k};
        auto r = combat->submit(c);
        CHECK_FALSE(r.ok);
    }
    for (const auto& row : combat->legal_actions()) {
        CHECK((row.kind == ActionKind::Move || row.kind == ActionKind::Revert || row.kind == ActionKind::EndTurn));
    }
    Command step;
    step.kind = CommandKind::Step;
    step.to = {5, 4};
    auto moved = combat->submit(step);
    REQUIRE_MESSAGE(moved.ok, moved.error);
    CHECK(combat->pos(self) == Vec2i{5, 4});
}

TEST_CASE("§93 mist at 0 HP can move and still cannot revert") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    std::string err;
    REQUIRE(combat->force_shape_form(self, "mist", &err));
    advance_to(*combat, self);
    rules5e::EncounterState& st = const_cast<rules5e::EncounterState&>(combat->state());
    for (auto& k : st.combatants) if (k.id == self) k.hp = 0;
    // The turn budget was filled while HP was positive. A later turn start refills movement for mist at 0.
    Command end;
    end.request = {self, ActionKind::EndTurn};
    REQUIRE(combat->submit(end).ok);
    advance_to(*combat, self);
    Command rev;
    rev.request = {self, ActionKind::Revert};
    CHECK_FALSE(combat->submit(rev).ok);
    CHECK(combat->current_shape_id(self) == "mist");
    Command step;
    step.kind = CommandKind::Step;
    step.to = {5, 4};
    auto moved = combat->submit(step);
    REQUIRE_MESSAGE(moved.ok, moved.error);
    CHECK(combat->pos(self) == Vec2i{5, 4});
    CHECK_FALSE(combat->submit(rev).ok);
}

TEST_CASE("§93 sunlight refuses a Shapechanger revert") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    std::string err;
    REQUIRE(combat->force_shape_form(self, "hybrid", &err));
    CombatTestAccess::options(*combat).sunlight = true;
    CHECK_FALSE(combat->force_shape_form(self, "mist", &err));
    CHECK(err.find("sunlight") != std::string::npos);
    CHECK(combat->current_shape_id(self) == "hybrid");
    advance_to(*combat, self);
    for (const auto& row : combat->legal_actions()) CHECK(row.kind != ActionKind::Revert);
    Command rev;
    rev.request = {self, ActionKind::Revert};
    auto refused = combat->submit(rev);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error.find("sunlight") != std::string::npos);
    CHECK(combat->current_shape_id(self) == "hybrid");
}

TEST_CASE("§93 forcing hybrid then mist emits Reverted with no overflow, then Transformed") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    std::string err;
    REQUIRE(combat->force_shape_form(self, "hybrid", &err));
    const auto* before = rules5e::find(combat->state(), self);
    REQUIRE(before);
    const uint32_t source = before->form_source;
    const std::size_t ev0 = combat->events().size();
    REQUIRE(combat->force_shape_form(self, "mist", &err));
    const rules5e::Event* reverted = nullptr;
    const rules5e::Event* transformed = nullptr;
    for (std::size_t i = ev0; i < combat->events().size(); ++i) {
        const auto& se = combat->events()[i];
        if (se.kind != SimEvent::Kind::Rules) continue;
        if (se.rules.kind == rules5e::EventKind::Reverted && !reverted) reverted = &se.rules;
        if (se.rules.kind == rules5e::EventKind::Transformed && reverted && !transformed) transformed = &se.rules;
    }
    REQUIRE(reverted);
    REQUIRE(transformed);
    CHECK(reverted->a == int32_t(source));
    CHECK(reverted->b == 3);
    CHECK(reverted->c == 0);
    CHECK(transformed->c == int32_t(rules5e::FormKind::Shapechanger));
}

TEST_CASE("§93 mist cannot take an opportunity attack") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    world::Chunk chunk{};
    chunk.coord = {6, 6, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"test.monster.shifter", {5, 5}, world::spawn_stable_id(chunk.coord, 0), ""});
    chunk.spawns.push_back({"srd51.monster.goblin", {6, 5}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"foes\"}"});
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 7);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    const CombatantId goblin = chunk.spawns[1].stable_id;
    std::string err;
    REQUIRE(combat->force_shape_form(self, "mist", &err));
    advance_to(*combat, goblin);
    Command step;
    step.kind = CommandKind::Step;
    step.to = {7, 5};
    auto moved = combat->submit(step);
    REQUIRE_MESSAGE(moved.ok, moved.error);
    CHECK(moved.status != StepStatus::NeedsDecision);
    CHECK(combat->pos(goblin) == Vec2i{7, 5});
}

TEST_CASE("§93 form flags fold in 0xAF only while one is set") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    auto hash_of = [&](const char* form) {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        const CombatantId self = chunk.spawns[0].stable_id;
        if (form) {
            std::string err;
            REQUIRE(combat->force_shape_form(self, form, &err));
        }
        return combat->hash();
    };
    const uint64_t plain = hash_of(nullptr);
    const uint64_t hybrid = hash_of("hybrid");
    CHECK(plain == 0xd6d6d1a20c871437ull);    // no form, no §93 flags
    CHECK(hybrid == 0x0c6bdd57a35cb695ull);   // hybrid form, flags still clear
    ecs::Registry reg_flag;
    auto flagged = Combat::create(reg_flag, chunk, lib, 2);
    REQUIRE(flagged);
    const CombatantId self_flag = chunk.spawns[0].stable_id;
    std::string err;
    REQUIRE(flagged->force_shape_form(self_flag, "hybrid", &err));
    rules5e::EncounterState& st = const_cast<rules5e::EncounterState&>(flagged->state());
    for (auto& k : st.combatants) if (k.id == self_flag) k.form_no_actions = true;
    CHECK(flagged->hash() != hybrid);   // same form, only form_no_actions differs
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 2);
    REQUIRE(combat);
    CHECK_FALSE(combat->in_true_form(0));
    CHECK(combat->in_true_form(chunk.spawns[0].stable_id));
}

TEST_CASE("§93 new shapechanger keys need a monster@5 file") {
    Json m = shifter();
    m["$schema"] = "monster@4";
    ContentLibrary lib;
    const auto err = lib.add(m, "monster");
    REQUIRE(err);
    CHECK(err->find("monster@5") != std::string::npos);
}

TEST_CASE("§93 a classic shapechanger transform leaves the hash pins' schema versions") {
    CHECK(assets::kMonsterSchemaVersion == 7);
    CHECK(kSimEventSchemaVersion == 14);
}

namespace {
Json saver_goblin() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "test.monster.saver";
    m["hit_points"]["average"] = 40;
    const char* abilities[] = {"str", "dex", "con", "int", "wis", "cha"};
    for (const char* ab : abilities) {
        m["actions"].push_back({{"kind", "save_effect"},
                                {"id", std::string(ab) + "_gaze"},
                                {"name", std::string(ab) + " gaze"},
                                {"range_ft", 30},
                                {"save", {{"ability", ab}, {"dc", 10}}},
                                {"apply", Json::array({{{"condition", "prone"}}})}});
    }
    return m;
}

const rules5e::Event* last_save(const Combat& c, std::size_t from, CombatantId who) {
    const rules5e::Event* found = nullptr;
    for (std::size_t i = from; i < c.events().size(); ++i) {
        const auto& se = c.events()[i];
        if (se.kind == SimEvent::Kind::Rules && se.rules.kind == rules5e::EventKind::SavingThrowRolled &&
            se.rules.actor == who)
            found = &se.rules;
    }
    return found;
}

bool saw_form_event(const Combat& c, std::size_t from) {
    for (std::size_t i = from; i < c.events().size(); ++i) {
        const auto& se = c.events()[i];
        if (se.kind != SimEvent::Kind::Rules) continue;
        if (se.rules.kind == rules5e::EventKind::Transformed || se.rules.kind == rules5e::EventKind::Reverted)
            return true;
    }
    return false;
}

LightSample sample_at(const LightDriver& d, Vec2i tile) {
    const auto frame = d.latest();
    REQUIRE(frame);
    const int cs = world::kChunkSize;
    const int cx = tile.x >= 0 ? tile.x / cs : -((-tile.x + cs - 1) / cs);
    const int cy = tile.y >= 0 ? tile.y / cs : -((-tile.y + cs - 1) / cs);
    for (const auto& ch : frame->chunks)
        if (ch.coord.x == cx && ch.coord.y == cy) {
            const int lx = tile.x - cx * cs, ly = tile.y - cy * cs;
            return ch.samples[std::size_t(ly * cs + lx)];
        }
    return {};
}
}  // namespace

TEST_CASE("§93 save_advantage on a form gives advantage on a real save roll") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(saver_goblin(), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));

    auto run_save = [&](uint64_t seed, const char* form, const char* ability, bool expect_adv) {
        world::Chunk chunk{};
        chunk.coord = {6, 6, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) cell.tile = 1;
        chunk.spawns.push_back({"test.monster.shifter", {4, 4}, world::spawn_stable_id(chunk.coord, 0), ""});
        chunk.spawns.push_back({"test.monster.saver", {8, 4}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"foes\"}"});
        chunk.content_hash = world::compute_content_hash(chunk);
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, seed);
        REQUIRE(combat);
        const CombatantId self = chunk.spawns[0].stable_id;
        const CombatantId foe = chunk.spawns[1].stable_id;
        if (form) {
            std::string err;
            REQUIRE(combat->force_shape_form(self, form, &err));
        }
        advance_to(*combat, foe);
        rng::Rng peek = combat->state().rng;
        const int first = peek.d(20);
        const int second = peek.d(20);
        const auto rng_before = combat->state().rng.save();
        const std::size_t ev0 = combat->events().size();
        Command cast;
        cast.request = {foe, ActionKind::CastSpell};
        cast.request.spell_id = rules5e::spell_id_of(std::string("test.monster.saver#") + ability + "_gaze");
        cast.request.target = self;
        auto r = combat->submit(cast);
        REQUIRE_MESSAGE(r.ok, r.error);
        const auto* sv = last_save(*combat, ev0, self);
        REQUIRE(sv);
        if (expect_adv) {
            CHECK(sv->a == std::max(first, second));
            rng::Rng after = combat->state().rng;
            rng::Rng expect = combat->state().rng;
            expect.load(rng_before);
            expect.d(20);
            expect.d(20);
            CHECK(after.save().state == expect.save().state);
        } else {
            CHECK(sv->a == first);
            rng::Rng after = combat->state().rng;
            rng::Rng expect = combat->state().rng;
            expect.load(rng_before);
            expect.d(20);
            CHECK(after.save().state == expect.save().state);
        }
        return std::pair<int, int>{first, second};
    };

    bool saw_split = false;
    for (uint64_t seed = 1; seed <= 40 && !saw_split; ++seed) {
        const auto dice = run_save(seed, "mist", "str", true);
        if (dice.first != dice.second) saw_split = true;
        run_save(seed, "mist", "dex", true);
        run_save(seed, "mist", "con", true);
        run_save(seed, "mist", "int", false);
        run_save(seed, "mist", "wis", false);
        run_save(seed, "mist", "cha", false);
        run_save(seed, nullptr, "str", false);
        run_save(seed, "hybrid", "str", false);
    }
    CHECK(saw_split);
}

TEST_CASE("§93 in_sunlight reads a light_flags::kSunlight sample on the creature's tile") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    const CombatantId self = chunk.spawns[0].stable_id;
    const Vec2i self_tile{4, 4};
    const Vec2i other_tile{20, 20};

    {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = Ambient{AmbientKind::Sun, Light::Bright};
        LightDriver driver(std::move(in));
        combat->attach_light_driver(&driver);
        REQUIRE(driver.latest());
        CHECK((sample_at(driver, self_tile).flags & light_flags::kSunlight) != 0);
        CHECK(combat->in_sunlight(self));
    }
    {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        LightProviderInputs in;
        in.chunks = {&chunk};
        in.ambient = Ambient{AmbientKind::None, Light::Bright};
        LightDriver driver(std::move(in));
        combat->attach_light_driver(&driver);
        REQUIRE(driver.latest());
        CHECK(sample_at(driver, self_tile).level == Light::Bright);
        CHECK((sample_at(driver, self_tile).flags & light_flags::kSunlight) == 0);
        CHECK_FALSE(combat->in_sunlight(self));
    }
    {
        auto lit = chunk;
        world::Chunk::Light lamp;
        lamp.tile = {20, 20};
        lamp.bright_ft = 10;
        lamp.dim_ft = 10;
        lamp.flags = uint8_t(light_src::kMagical | light_src::kSunlight);
        lamp.stable_id = world::chunk_light_stable_id(lit.coord, 0);
        lit.lights.push_back(lamp);
        lit.content_hash = world::compute_content_hash(lit);
        ecs::Registry reg;
        auto combat = Combat::create(reg, lit, lib, 2);
        REQUIRE(combat);
        LightProviderInputs in;
        in.chunks = {&lit};
        in.ambient = Ambient{AmbientKind::None, Light::Dark};
        LightDriver driver(std::move(in));
        combat->attach_light_driver(&driver);
        REQUIRE(driver.latest());
        CHECK((sample_at(driver, other_tile).flags & light_flags::kSunlight) != 0);
        CHECK((sample_at(driver, self_tile).flags & light_flags::kSunlight) == 0);
        CHECK_FALSE(combat->in_sunlight(self));
    }
}

TEST_CASE("§93 force_shape_form refuses dead, removed, locked, and unknown forms without events or RNG") {
    assets::SchemaRegistry sreg;
    assets::register_content_schemas(sreg);
    auto loaded = sreg.load(shifter());
    REQUIRE(loaded.ok);
    ContentLibrary lib;
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/goblin.json"), "monster"));
    REQUIRE_FALSE(lib.add(loaded.data, "monster"));
    auto chunk = arena();
    const CombatantId self = chunk.spawns[0].stable_id;
    const CombatantId goblin = chunk.spawns[1].stable_id;

    auto refuse = [&](Combat& combat, CombatantId id, const char* form, const char* needle) {
        const auto rng = combat.state().rng.save();
        const std::size_t ev0 = combat.events().size();
        const auto hash = combat.hash();
        std::string err;
        CHECK_FALSE(combat.force_shape_form(id, form, &err));
        CHECK(err.find(needle) != std::string::npos);
        CHECK(combat.state().rng.save().state == rng.state);
        CHECK(combat.state().rng.save().inc == rng.inc);
        CHECK_FALSE(saw_form_event(combat, ev0));
        CHECK(combat.hash() == hash);
        std::string err2;
        CHECK_FALSE(combat.force_shape_form(id, form, &err2));
        CHECK(err2 == err);
    };

    {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        for (auto& k : CombatTestAccess::state(*combat).combatants)
            if (k.id == self) k.dead = true;
        refuse(*combat, self, "hybrid", "dead");
        CHECK(combat->in_true_form(self));
    }
    {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        CombatTestAccess::mark_gone(*combat, self);
        refuse(*combat, self, "hybrid", "removed");
        CHECK(combat->in_true_form(self));
    }
    {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        std::string err;
        REQUIRE(combat->force_shape_form(self, "mist", &err));
        for (auto& k : CombatTestAccess::state(*combat).combatants)
            if (k.id == self) k.hp = 0;
        refuse(*combat, self, "hybrid", "0 hit points");
        refuse(*combat, self, "mist", "0 hit points");
        CHECK(combat->current_shape_id(self) == "mist");
    }
    {
        ecs::Registry reg;
        auto combat = Combat::create(reg, chunk, lib, 2);
        REQUIRE(combat);
        refuse(*combat, self, "wolf", "unknown form");
        refuse(*combat, goblin, "hybrid", "no shapechanger trait");
        CHECK(combat->in_true_form(self));
        CHECK(combat->in_true_form(goblin));
    }
}
