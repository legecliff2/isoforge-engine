// Dragon Change Shape REPLACE (CONTENT_CONVENTIONS §92). Reuses FormKind::Shapechanger.
// No new kind and no hash byte. Pins stay byte-identical. A REPLACE transformation changes Combat::hash.
#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

#include "assets/content_migrations.hpp"

#include "sample_set.hpp"
#include "sim/combat.hpp"
#include "sim/driver.hpp"
#include "sim/events.hpp"
#include "world/chunk_codec.hpp"

namespace eng::sim {
struct CombatTestAccess {
    static rules5e::EncounterState& state(Combat& c) { return c.state_; }
};
}  // namespace eng::sim

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using rules5e::FormKind;

namespace {

world::Chunk arena(std::vector<std::pair<std::string, Vec2i>> spawns, std::vector<std::string> teams = {}) {
    world::Chunk c{};
    c.coord = {3, 3, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (std::size_t i = 0; i < spawns.size(); ++i) {
        std::string ov;
        if (i < teams.size() && !teams[i].empty()) ov = std::string("{\"team\":\"") + teams[i] + "\"}";
        c.spawns.push_back({spawns[i].first, spawns[i].second, world::spawn_stable_id(c.coord, uint32_t(i)), ov});
    }
    c.content_hash = world::compute_content_hash(c);
    return c;
}

const Archetype::FormFeature* replace_feature(const Archetype& a, uint32_t& fid) {
    for (const auto& [id, ff] : a.form_features)
        if (ff.sub_kind == Archetype::FormSubKind::ChangeShapeReplace) {
            fid = id;
            return &ff;
        }
    return nullptr;
}

uint8_t form_index(const Archetype::FormFeature& ff, const char* id) {
    for (std::size_t i = 0; i < ff.forms.size(); ++i)
        if (ff.forms[i] == id) return uint8_t(i + 1);
    return 0;
}

void advance_to(Combat& c, CombatantId who) {
    for (int i = 0; i < 12 && rules5e::current_actor(c.state()) != who; ++i) {
        Command e;
        e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(c.submit(e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == who);
}

}  // namespace

TEST_CASE("Dragon REPLACE pools stay off the couatl list, and each dragon pins its pool count") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    const Archetype* couatl = lib.find("srd51.monster.couatl");
    REQUIRE(couatl);
    const Archetype::FormFeature* merge = nullptr;
    for (const auto& [id, ff] : couatl->form_features)
        if (ff.sub_kind == Archetype::FormSubKind::ChangeShapeMerge) merge = &ff;
    REQUIRE(merge);
    CHECK(merge->forms.size() == 42);
    CHECK(merge->forms.front() == "srd51.monster.ape");
    CHECK(merge->forms.back() == "srd51.monster.warhorse");

    // Pool ids are the srd51.core humanoid-or-beast pool at each dragon's CR after the REPLACE filter.
    // Adult bronze through ancient gold share one ceiling: every authored humanoid and beast is CR 8 or lower.
    const char* rows[] = {
        "srd51.monster.adult_bronze_dragon",
        "srd51.monster.adult_silver_dragon",
        "srd51.monster.adult_gold_dragon",
        "srd51.monster.ancient_brass_dragon",
        "srd51.monster.ancient_copper_dragon",
        "srd51.monster.ancient_bronze_dragon",
        "srd51.monster.ancient_silver_dragon",
        "srd51.monster.ancient_gold_dragon",
    };
    std::size_t seen = 0;
    uint64_t pool_digest = 0;
    for (const char* row : rows) {
        const Archetype* d = lib.find(row);
        REQUIRE(d);
        uint32_t fid = 0;
        const auto* ff = replace_feature(*d, fid);
        REQUIRE(ff);
        CHECK(ff->select_pool);
        CHECK(ff->forms.size() != merge->forms.size());   // the dragon filter is not the couatl filter
        CHECK(std::find(ff->forms.begin(), ff->forms.end(), "srd51.monster.commoner") != ff->forms.end());
        CHECK(std::find(ff->forms.begin(), ff->forms.end(), "srd51.monster.goblin") == ff->forms.end());
        CHECK(std::find(ff->forms.begin(), ff->forms.end(), "srd51.monster.acolyte") == ff->forms.end());
        CHECK(std::find(ff->forms.begin(), ff->forms.end(), "srd51.monster.werewolf") == ff->forms.end());
        CHECK(std::find(ff->forms.begin(), ff->forms.end(), "srd51.monster.swarm_of_rats") == ff->forms.end());
        uint64_t digest = 0xcbf29ce484222325ull;
        for (const auto& id : ff->forms)
            for (unsigned char ch : id) { digest ^= ch; digest *= 0x100000001b3ull; }
        if (seen == 0) { seen = ff->forms.size(); pool_digest = digest; }
        CHECK(ff->forms.size() == seen);
        CHECK(digest == pool_digest);
    }
    CHECK(seen == 103);
    CHECK(pool_digest == 0x4afd90a79d4b8a0dull);   // FNV-1a of the 103 form ids, in pool order
}

TEST_CASE("Dragon REPLACE keeps HP, mental scores, proficiencies, and Legendary Resistance, and drops legendary actions") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    auto chunk = arena({{"srd51.monster.adult_bronze_dragon", {8, 8}}, {"srd51.monster.goblin", {2, 2}}}, {"", "foes"});
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 7);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    const Archetype* arch = lib.find("srd51.monster.adult_bronze_dragon");
    REQUIRE(arch);
    uint32_t fid = 0;
    const auto* ff = replace_feature(*arch, fid);
    REQUIRE(ff);
    const uint8_t idx = form_index(*ff, "srd51.monster.commoner");
    REQUIRE(idx != 0);
    advance_to(*combat, self);
    const auto* before = rules5e::find(combat->state(), self);
    REQUIRE(before);
    const int hp = before->hp;
    const int intel = before->abilities.score[std::size_t(rules5e::Ability::Int)];
    const int pb = before->proficiency_bonus;
    const uint32_t saves = before->save_proficiencies;
    const uint32_t skills = before->skill_proficiencies;
    const uint32_t lr = before->legendary_pool;
    const uint8_t la = before->la_max;
    REQUIRE(la == 3);
    const uint64_t hash_before = combat->hash();
    const uint64_t log_before = combat->log_hash();
    REQUIRE(lr != 0);

    Command u;
    u.request = {self, ActionKind::UseFeature};
    u.request.feature_id = fid;
    u.request.form_archetype = idx;
    auto tr = combat->submit(u);
    REQUIRE_MESSAGE(tr.ok, tr.error);
    const auto* me = rules5e::find(combat->state(), self);
    REQUIRE(me);
    CHECK(me->form == FormKind::Shapechanger);
    CHECK(me->hp == hp);
    CHECK(me->abilities.score[std::size_t(rules5e::Ability::Int)] == intel);
    CHECK(me->proficiency_bonus == pb);
    CHECK(me->save_proficiencies == saves);
    CHECK(me->skill_proficiencies == skills);
    CHECK(me->legendary_pool == lr);
    CHECK(me->la_max == 0);
    CHECK(me->legendary.empty());
    CHECK(me->la_actions_dropped);
    CHECK(me->size == rules5e::Size::Medium);
    CHECK(combat->footprint_size(self) == 1);
    CHECK(me->creature_type == rules5e::CreatureType::Humanoid);
    const Archetype* commoner = lib.find("srd51.monster.commoner");
    REQUIRE(commoner);
    CHECK(me->abilities.score[std::size_t(rules5e::Ability::Str)] ==
          commoner->base.abilities.score[std::size_t(rules5e::Ability::Str)]);
    REQUIRE_FALSE(me->attacks.empty());
    CHECK(me->attacks[0].to_hit == commoner->base.attacks[0].to_hit);
    CHECK(combat->hash() != hash_before);   // REPLACE transformation changes Combat::hash (0xAF form_archetype)
    CHECK(combat->log_hash() != log_before);   // 0xBD folds the form choice

    Command end_turn;
    end_turn.request = {self, ActionKind::EndTurn};
    REQUIRE(combat->submit(end_turn).ok);
    advance_to(*combat, self);
    Command rev;
    rev.request = {self, ActionKind::Revert};
    auto reverted = combat->submit(rev);
    REQUIRE_MESSAGE(reverted.ok, reverted.error);
    me = rules5e::find(combat->state(), self);
    REQUIRE(me);
    CHECK(me->form == FormKind::None);
    CHECK(me->la_max == 3);
    CHECK(me->legendary.size() == 3);
    CHECK(me->legendary_pool == lr);
    CHECK_FALSE(me->la_actions_dropped);
    CHECK(me->size == rules5e::Size::Huge);
}

TEST_CASE("Gargantuan REPLACE revert in a cramped space uses the nearest free anchor") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    // Ancient brass spawns as 4x4 at (4,4). After REPLACE into a commoner it is 1x1. A goblin
    // standing on a tile that 4x4 needs makes the revert unable to grow in place, so
    // form_footprint relocates to the nearest free anchor.
    auto chunk = arena({{"srd51.monster.ancient_brass_dragon", {4, 4}}, {"srd51.monster.goblin", {8, 4}}}, {"", "foes"});
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 3);
    REQUIRE(combat);
    const CombatantId self = chunk.spawns[0].stable_id;
    const CombatantId foe = chunk.spawns[1].stable_id;
    const Archetype* arch = lib.find("srd51.monster.ancient_brass_dragon");
    REQUIRE(arch);
    uint32_t fid = 0;
    const auto* ff = replace_feature(*arch, fid);
    REQUIRE(ff);
    const uint8_t idx = form_index(*ff, "srd51.monster.commoner");
    REQUIRE(idx != 0);
    CHECK(combat->footprint_size(self) == 4);
    advance_to(*combat, self);
    Command u;
    u.request = {self, ActionKind::UseFeature};
    u.request.feature_id = fid;
    u.request.form_archetype = idx;
    REQUIRE(combat->submit(u).ok);
    CHECK(combat->footprint_size(self) == 1);
    // Walk the commoner onto (7,4), beside the goblin at (8,4). A 4x4 anchored at (7,4) covers the goblin.
    auto step_to = [&](Vec2i to) {
        Command s;
        s.kind = CommandKind::Step;
        s.to = to;
        auto r = combat->submit(s);
        REQUIRE_MESSAGE(r.ok, r.error);
    };
    for (int x = 5; x <= 7; ++x) step_to({x, 4});
    CHECK(combat->pos(self) == Vec2i{7, 4});
    CHECK(combat->pos(foe) == Vec2i{8, 4});
    Command end_turn;
    end_turn.request = {self, ActionKind::EndTurn};
    REQUIRE(combat->submit(end_turn).ok);
    advance_to(*combat, self);
    Command rev;
    rev.request = {self, ActionKind::Revert};
    auto rr = combat->submit(rev);
    REQUIRE_MESSAGE(rr.ok, rr.error);
    CHECK(combat->footprint_size(self) == 4);
    const Vec2i at = combat->pos(self);
    CHECK((at.x != 7 || at.y != 4));
    CHECK_FALSE(combat->overlaps_other(self, at, 4));
}

TEST_CASE("REPLACE hash stays put when the dragon does not change shape") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    auto chunk = arena({{"srd51.monster.adult_bronze_dragon", {8, 8}}, {"srd51.monster.goblin", {2, 2}}}, {"", "foes"});
    ecs::Registry reg_a;
    ecs::Registry reg_b;
    auto a = Combat::create(reg_a, chunk, lib, 7);
    auto b = Combat::create(reg_b, chunk, lib, 7);
    REQUIRE(a);
    REQUIRE(b);
    CHECK(a->hash() == b->hash());
    CHECK(a->log_hash() == b->log_hash());
    CHECK(a->hash() == 0x659c9c77026e7255ull);       // same fight on main, dragon still in true form
    CHECK(a->log_hash() == 0x48b2c92616fc193dull);
    const CombatantId self = chunk.spawns[0].stable_id;
    advance_to(*a, self);
    advance_to(*b, self);
    Command end_a;
    end_a.request = {self, ActionKind::EndTurn};
    Command end_b = end_a;
    REQUIRE(a->submit(end_a).ok);
    REQUIRE(b->submit(end_b).ok);
    CHECK(a->hash() == b->hash());
    CHECK(a->log_hash() == b->log_hash());
    CHECK(a->hash() == 0x972f1c510305e9c9ull);
    CHECK(a->log_hash() == 0x82252c1c72162948ull);
    const auto* me = rules5e::find(a->state(), self);
    REQUIRE(me);
    CHECK(me->form == FormKind::None);
}

TEST_CASE("REPLACE leaves the schema versions and does not rewrite the pin sources") {
    // The legendary pins live in legendary_actions_tests.cpp and are recomputed there.
    // This case only checks that a library with the eight REPLACE dragons still loads,
    // and that the schema versions those pins assume have not moved.
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    REQUIRE(lib.find("srd51.monster.adult_bronze_dragon"));
    REQUIRE(lib.find("srd51.monster.couatl"));
    CHECK(assets::kMonsterSchemaVersion == 7);
    CHECK(kSimEventSchemaVersion == 14);
}
