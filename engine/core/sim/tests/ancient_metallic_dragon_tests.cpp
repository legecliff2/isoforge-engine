// L4: the five SRD 5.1 ancient metallic dragons (monster@7, Gargantuan).
// Mirrors ancient_chromatic_dragon_tests.cpp (L3) and adult_metallic_dragon_tests.cpp (L2). The second breath
// Change Shape is the live REPLACE trait (CONTENT_CONVENTIONS §92). Silver, brass, bronze, copper, and gold also compile a second cone breath.
#include <doctest/doctest.h>

#include <algorithm>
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
using rules5e::Condition;
using rules5e::EventKind;
using rules5e::LegendaryUse;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

struct Row {
    const char* id;
    int fp_dc;
    int wa_dc;
    int wa_bonus;
    rules5e::Ability breath_ability;
};

const Row kRows[] = {
    {"srd51.monster.ancient_brass_dragon", 18, 22, 8, rules5e::Ability::Dex},
    {"srd51.monster.ancient_copper_dragon", 19, 23, 8, rules5e::Ability::Dex},
    {"srd51.monster.ancient_bronze_dragon", 20, 24, 9, rules5e::Ability::Dex},
    {"srd51.monster.ancient_silver_dragon", 21, 25, 10, rules5e::Ability::Con},
    {"srd51.monster.ancient_gold_dragon", 24, 25, 10, rules5e::Ability::Dex},
};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

struct Spawn { std::string archetype; int x, y; std::string team; };
world::Chunk arena(const std::vector<Spawn>& spawns) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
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
Command end_turn(const Combat& c) {
    Command e;
    e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
    return e;
}
void to_actor(Combat& c, rules5e::CombatantId id) {
    for (int i = 0; i < 48 && (rules5e::current_actor(c.state()) != id || c.state().legendary_window.x != 0) &&
         !c.state().ended;
         ++i) {
        if (c.state().legendary_window.x != 0) {
            Command pass;
            pass.request = {c.state().legendary_window.candidate, ActionKind::LegendaryAction};
            REQUIRE(go(c, pass).ok);
        } else {
            REQUIRE(go(c, end_turn(c)).ok);
        }
    }
    REQUIRE(c.state().legendary_window.x == 0);
    REQUIRE(rules5e::current_actor(c.state()) == id);
}
void offer(Combat& c, rules5e::CombatantId id) {
    for (int i = 0; i < 16 && c.state().legendary_window.candidate != id && !c.state().ended; ++i)
        REQUIRE(go(c, end_turn(c)).ok);
    REQUIRE(c.state().legendary_window.candidate == id);
}

Json victim() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "t.l4.victim";
    m["hit_points"]["average"] = 80;
    m["abilities"]["dex"] = 1;   // Dex save max 15; every ancient Wing Attack DC is 22 or higher
    m["abilities"]["wis"] = 10;
    m.erase("behavior");
    return m;
}

ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(victim(), "monster"));
    return l;
}
}  // namespace

TEST_CASE("L4 ancient metallic dragons load Frightful Presence, Wing Attack, Tail Attack, and Legendary Resistance") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    const uint32_t lr = rules5e::spell_id_of("legendary_resistance");
    for (const Row& row : kRows) {
        const auto* arch = lib.find(row.id);
        REQUIRE(arch);
        CHECK(arch->base.la_max == 3);
        CHECK(arch->base.legendary_pool == lr);
        REQUIRE(arch->resources.size() == 1);
        CHECK(arch->resources[0].id == "legendary_resistance");
        CHECK(arch->resources[0].max == 3);
        CHECK(arch->resources[0].pool_id == lr);
        REQUIRE(arch->base.legendary.size() == 3);
        CHECK(arch->base.legendary[0].use == LegendaryUse::Check);
        CHECK(arch->base.legendary[0].cost == 1);
        CHECK(arch->base.legendary[1].use == LegendaryUse::Attack);
        CHECK(arch->base.legendary[1].cost == 1);
        CHECK(arch->base.legendary[2].use == LegendaryUse::Effect);
        CHECK(arch->base.legendary[2].cost == 2);
        REQUIRE(arch->base.multiattacks.size() == 2);
        CHECK(arch->base.multiattacks[0].after_action == 0);
        const auto* fp = lib.spells()->find(rules5e::spell_id_of(std::string(row.id) + "#frightful_presence"));
        REQUIRE(fp);
        CHECK(arch->base.multiattacks[1].after_action == fp->id);
        CHECK(arch->base.multiattacks[1].attacks == arch->base.multiattacks[0].attacks);
        CHECK(fp->within_ft == 120);
        CHECK(fp->total_cover_saves);
        CHECK(fp->chooses_targets);
        CHECK(fp->aware_only);
        CHECK_FALSE(fp->repeat_los_disadvantage);
        CHECK(fp->fixed_dc == row.fp_dc);
        CHECK(fp->save_ability == rules5e::Ability::Wis);
        const auto* wing = lib.spells()->find(arch->base.legendary[2].ref_id);
        REQUIRE(wing);
        CHECK(wing->within_ft == 15);
        CHECK_FALSE(wing->total_cover_saves);
        CHECK_FALSE(wing->chooses_targets);
        CHECK_FALSE(wing->aware_only);
        CHECK(wing->fixed_dc == row.wa_dc);
        CHECK(wing->save_ability == rules5e::Ability::Dex);
        CHECK(wing->on_save == rules5e::OnSave::None);
        CHECK(wing->dice == rules5e::DiceExpr{2, 6, int16_t(row.wa_bonus)});
        CHECK(wing->damage_type == rules5e::DamageType::Bludgeoning);
        CHECK(wing->condition == Condition::Prone);
        CHECK(wing->condition_untracked);
        int breath = 0;
        int alt = 0;   // second cone, not the damage breath: paralyzing, sleep, repulsion, slowing, weakening
        for (const auto& sa : arch->save_actions) {
            const auto* def = lib.spells()->find(sa.spell_id);
            REQUIRE(def);
            if (def->id == fp->id || def->id == wing->id) continue;
            if (def->area == rules5e::AreaShape::None) continue;
            if (def->dice.count == 0 && def->dice.bonus == 0) { ++alt; continue; }
            ++breath;
            CHECK(def->on_save == rules5e::OnSave::Half);
            CHECK(def->save_ability == row.breath_ability);
            CHECK(def->usage_kind == 1);   // recharge
        }
        CHECK(breath == 1);
        const std::string id = row.id;
        const bool two = id.find("brass") != std::string::npos || id.find("silver") != std::string::npos ||
                         id.find("bronze") != std::string::npos || id.find("copper") != std::string::npos ||
                         id.find("gold") != std::string::npos;
        CHECK(alt == (two ? 1 : 0));
    }
}

TEST_CASE("L4 Frightful Presence is the Multiattack lead and does not spend a second action") {
    auto lib = library();
    const char* id = "srd51.monster.ancient_brass_dragon";
    const auto* arch = lib.find(id);
    REQUIRE(arch);
    const uint32_t fp = rules5e::spell_id_of(std::string(id) + "#frightful_presence");
    auto ch = arena({{id, 4, 4, ""}, {"t.l4.victim", 9, 5, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 3);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, v = ch.spawns[1].stable_id;
    to_actor(*c, d);
    bool plain = false, lead_listed = false, fp_listed = false;
    for (const auto& q : c->legal_actions()) {
        if (q.kind == ActionKind::Attack && q.multiattack == 1) plain = true;
        if (q.kind == ActionKind::Attack && q.multiattack == 2) lead_listed = true;
        if (q.kind == ActionKind::CastSpell && q.spell_id == fp) fp_listed = true;
    }
    CHECK(plain);
    CHECK_FALSE(lead_listed);
    CHECK(fp_listed);
    Command direct;
    direct.request = {d, ActionKind::Attack, v, arch->base.multiattacks[1].attacks[0]};
    direct.request.multiattack = 2;
    auto no = go(*c, direct);
    CHECK_FALSE(no.ok);
    CHECK(c->state().budget.action);
    Command cast;
    cast.request = {d, ActionKind::CastSpell};
    cast.request.spell_id = fp;
    auto used = go(*c, cast);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK_FALSE(c->state().budget.action);
    CHECK(c->state().budget.sequence == 2);
    CHECK(c->state().budget.attacks_remaining == 3);
    Command bite;
    bite.request = {d, ActionKind::Attack, v, arch->base.multiattacks[1].attacks[0]};
    REQUIRE(go(*c, bite).ok);
    CHECK(c->state().budget.attacks_remaining == 2);
}

TEST_CASE("L4 Wing Attack saves, damages, knocks prone, and the dragon does not fly") {
    auto lib = library();
    const char* id = "srd51.monster.ancient_gold_dragon";
    auto ch = arena({{id, 4, 4, ""}, {"t.l4.victim", 9, 5, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 4);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, v = ch.spawns[1].stable_id;
    const Vec2i before = c->pos(d);
    const int alt = rules5e::find(c->state(), d)->alt_ft;
    offer(*c, d);
    CHECK(rules5e::find(c->state(), d)->la_cur == 3);
    Command w;
    w.request = {d, ActionKind::LegendaryAction};
    w.request.feature_id = 3;
    const std::size_t ev0 = c->events().size();
    auto used = go(*c, w);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK(c->pos(d) == before);
    CHECK(rules5e::find(c->state(), d)->alt_ft == alt);
    CHECK(rules5e::find(c->state(), v)->has(Condition::Prone));
    CHECK(rules5e::find(c->state(), d)->la_cur == 1);
    bool saved = false, damaged = false, effect = false;
    for (std::size_t i = ev0; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == v) {
            saved = true;
            CHECK((e.rules.c & 1) == 0);   // Dex 1 cannot beat DC 25
        }
        if (e.rules.kind == EventKind::DamageDealt && e.rules.target == v) {
            damaged = true;
            CHECK(e.rules.a > 0);
        }
    }
    for (const auto& e : c->state().effects)
        if (e.target == v) effect = true;
    CHECK(saved);
    CHECK(damaged);
    CHECK_FALSE(effect);   // untimed prone: no effect entry
}

TEST_CASE("L4 Tail Attack is a legendary weapon attack") {
    auto lib = library();
    const char* id = "srd51.monster.ancient_bronze_dragon";
    auto ch = arena({{id, 4, 4, ""}, {"t.l4.victim", 9, 5, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 5);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, v = ch.spawns[1].stable_id;
    offer(*c, d);
    const int la = rules5e::find(c->state(), d)->la_cur;
    bool listed = false;
    for (const auto& q : c->legal_actions())
        if (q.kind == ActionKind::LegendaryAction && q.feature_id == 2 && q.target == v) listed = true;
    CHECK(listed);
    Command tail;
    tail.request = {d, ActionKind::LegendaryAction, v};
    tail.request.feature_id = 2;
    const std::size_t ev0 = c->events().size();
    auto used = go(*c, tail);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK(rules5e::find(c->state(), d)->la_cur == la - 1);
    bool rolled = false, used_event = false;
    for (std::size_t i = ev0; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::AttackResolved && e.rules.actor == d && e.rules.target == v) rolled = true;
        if (e.rules.kind == EventKind::LegendaryActionUsed && e.rules.a == 2 && e.rules.b == 1) used_event = true;
    }
    CHECK(rolled);
    CHECK(used_event);
}

TEST_CASE("L4 Legendary Resistance spends the pool and turns a failed save into a success") {
    auto lib = library();
    Json zap = {{"$schema", "spell@1"}, {"id", "test.spell.lrzap"}, {"name", "zap"}, {"level", 0},
                {"school", "evocation"}, {"casting_time", {{"kind", "action"}}},
                {"range", {{"kind", "ranged"}, {"feet", 120}}}, {"components", {{"v", true}, {"s", true}}},
                {"duration", {{"kind", "instantaneous"}}},
                {"effects", Json::array({{{"kind", "save"}, {"ability", "wis"}, {"on_success", "none"},
                                          {"damage", {{"dice", "8d8"}, {"type", "force"}}}}})}};
    REQUIRE_FALSE(lib.add_spell(zap));
    Json wiz = load_json("content/packs/srd51.core/characters/wizard_level_1.json");
    wiz["id"] = "test.character.lrzap";
    wiz["spellcasting"]["dc"] = 30;   // ancient brass Wisdom save +8 cannot succeed
    wiz["spellcasting"]["spells"].push_back("test.spell.lrzap");
    REQUIRE_FALSE(lib.add(wiz, "character"));

    const char* id = "srd51.monster.ancient_brass_dragon";
    const uint32_t lr = rules5e::spell_id_of("legendary_resistance");
    auto ch = arena({{"test.character.lrzap", 10, 10, ""}, {id, 4, 4, ""}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 6);
    REQUIRE(c);
    const auto wiz_id = ch.spawns[0].stable_id, d = ch.spawns[1].stable_id;
    REQUIRE(rules5e::find(c->state(), d)->legendary_pool == lr);
    REQUIRE(rules5e::find_pool(c->state(), d, lr)->cur == 3);
    const int hp = rules5e::find(c->state(), d)->hp;
    to_actor(*c, wiz_id);
    Command cast;
    cast.request = {wiz_id, ActionKind::CastSpell, d};
    cast.request.spell_id = rules5e::spell_id_of("test.spell.lrzap");
    cast.request.targets = {d};
    auto used = go(*c, cast);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK(rules5e::find_pool(c->state(), d, lr)->cur == 2);
    CHECK(rules5e::find(c->state(), d)->hp == hp);
    bool spent = false, succeeded = false;
    for (const auto& e : c->events()) {
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::ResourceSpent && e.rules.actor == d && e.rules.a == int32_t(lr)) {
            spent = true;
            CHECK(e.rules.b == 1);
            CHECK(e.rules.c == 2);
        }
        if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == d) {
            succeeded = true;
            CHECK((e.rules.c & 1) == 1);
        }
    }
    CHECK(spent);
    CHECK(succeeded);
}

// ---- Gargantuan (as L3). The dragon at anchor (x, y) covers x..x+3, y..y+3. Distances are
// rect_distance tiles from the nearest tile of the 4x4 body (1 tile = 5 ft, adjacent = 1).

TEST_CASE("L4 ancient metallic dragons load Gargantuan with a 4x4 footprint and the default gargantuan stand-in kit (bin_of)") {
    auto lib = library();
    for (const Row& row : kRows) {
        const auto* arch = lib.find(row.id);
        REQUIRE(arch);
        CHECK(arch->visual.kind == VisualKind::Standin);
        CHECK(arch->visual.standin_bin == "gargantuan");  // bin_of(Gargantuan), #484
        CHECK(arch->visual.kit == "standin.gargantuan");
        auto ch = arena({{row.id, 6, 6, ""}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 7);
        REQUIRE(c);
        const auto d = ch.spawns[0].stable_id;
        CHECK(c->footprint_size(d) == 4);
        std::vector<Vec2i> want;
        for (int y = 6; y < 10; ++y)
            for (int x = 6; x < 10; ++x) want.push_back({x, y});
        CHECK(c->footprint_tiles(d) == want);
    }
}

TEST_CASE("L4 Wing Attack reaches 15 ft from the edge of the 4x4 body, not 20 ft") {
    auto lib = library();
    const char* id = "srd51.monster.ancient_copper_dragon";
    // Dragon covers x 4..7. (10,5) is 3 tiles (15 ft) past the right edge; (11,9) is 4 tiles (20 ft).
    auto ch = arena({{id, 4, 4, ""}, {"t.l4.victim", 10, 5, "foes"}, {"t.l4.victim", 11, 9, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 4);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, near = ch.spawns[1].stable_id, far = ch.spawns[2].stable_id;
    REQUIRE(c->distance_tiles(d, near) == 3);
    REQUIRE(c->distance_tiles(d, far) == 4);
    offer(*c, d);
    Command w;
    w.request = {d, ActionKind::LegendaryAction};
    w.request.feature_id = 3;
    const int far_hp = rules5e::find(c->state(), far)->hp;
    const std::size_t ev0 = c->events().size();
    auto used = go(*c, w);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK(rules5e::find(c->state(), near)->has(Condition::Prone));
    CHECK_FALSE(rules5e::find(c->state(), far)->has(Condition::Prone));
    CHECK(rules5e::find(c->state(), far)->hp == far_hp);
    bool near_saved = false, far_saved = false;
    for (std::size_t i = ev0; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::SavingThrowRolled) continue;
        if (e.rules.actor == near) near_saved = true;
        if (e.rules.actor == far) far_saved = true;
    }
    CHECK(near_saved);
    CHECK_FALSE(far_saved);
}

TEST_CASE("L4 Tail reach is 20 ft from the edge: Tail and Tail Attack hit at 4 tiles, refuse at 5") {
    auto lib = library();
    const char* id = "srd51.monster.ancient_silver_dragon";
    const auto* arch = lib.find(id);
    REQUIRE(arch);
    int tail = -1;
    for (std::size_t i = 0; i < arch->base.attacks.size(); ++i)
        if (arch->base.attacks[i].id == "tail") tail = int(i);
    REQUIRE(tail >= 0);
    CHECK(arch->base.attacks[std::size_t(tail)].reach_or_range_ft == 20);
    // Dragon covers x 4..7. (11,5) is 4 tiles (20 ft) past the right edge; (12,9) is 5 tiles (25 ft).
    auto ch = arena({{id, 4, 4, ""}, {"t.l4.victim", 11, 5, "foes"}, {"t.l4.victim", 12, 9, "foes"}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, lib, 8);
    REQUIRE(c);
    const auto d = ch.spawns[0].stable_id, in = ch.spawns[1].stable_id, out = ch.spawns[2].stable_id;
    REQUIRE(c->distance_tiles(d, in) == 4);
    REQUIRE(c->distance_tiles(d, out) == 5);

    // Legendary Tail Attack (feature 2) at the end of another creature's turn.
    offer(*c, d);
    bool listed_in = false, listed_out = false;
    for (const auto& q : c->legal_actions()) {
        if (q.kind != ActionKind::LegendaryAction || q.feature_id != 2) continue;
        if (q.target == in) listed_in = true;
        if (q.target == out) listed_out = true;
    }
    CHECK(listed_in);
    // legal_actions lists every hostile for a legendary use.attack (encounter.cpp, the D7 refusals only); reach
    // is enforced sim-side at submit (combat.cpp), which the refusal below asserts. Not new in L3 or L4.
    (void)listed_out;
    Command far_tail;
    far_tail.request = {d, ActionKind::LegendaryAction, out};
    far_tail.request.feature_id = 2;
    const int la = rules5e::find(c->state(), d)->la_cur;
    CHECK_FALSE(go(*c, far_tail).ok);
    CHECK(rules5e::find(c->state(), d)->la_cur == la);
    Command near_tail;
    near_tail.request = {d, ActionKind::LegendaryAction, in};
    near_tail.request.feature_id = 2;
    auto used = go(*c, near_tail);
    REQUIRE_MESSAGE(used.ok, used.error);
    CHECK(rules5e::find(c->state(), d)->la_cur == la - 1);

    // The Tail action on the dragon's own turn.
    to_actor(*c, d);
    Command far_hit;
    far_hit.request = {d, ActionKind::Attack, out, uint8_t(tail)};
    CHECK_FALSE(go(*c, far_hit).ok);
    Command near_hit;
    near_hit.request = {d, ActionKind::Attack, in, uint8_t(tail)};
    const std::size_t ev0 = c->events().size();
    auto hit = go(*c, near_hit);
    REQUIRE_MESSAGE(hit.ok, hit.error);
    bool rolled = false;
    for (std::size_t i = ev0; i < c->events().size(); ++i) {
        const auto& e = c->events()[i];
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::AttackResolved && e.rules.actor == d &&
            e.rules.target == in)
            rolled = true;
    }
    CHECK(rolled);
}

namespace {
// Breath targets for an aim tile, from the dragon's own save action (Combat::area_targets).
std::vector<rules5e::CombatantId> breath_hits(const ContentLibrary& lib, const char* id, const Combat& c,
                                              rules5e::CombatantId d, Vec2i aim) {
    const auto* arch = lib.find(id);
    REQUIRE(arch);
    const rules5e::SpellDef* breath = nullptr;
    for (const auto& sa : arch->save_actions) {
        const auto* def = lib.spells()->find(sa.spell_id);
        REQUIRE(def);
        if (def->area != rules5e::AreaShape::None && (def->dice.count > 0 || def->dice.bonus > 0)) breath = def;
    }
    REQUIRE(breath);
    std::string err;
    auto ids = c.area_targets(d, *breath, aim, &err);
    CHECK_MESSAGE(err.empty(), err);
    return ids;
}
bool has_id(const std::vector<rules5e::CombatantId>& v, rules5e::CombatantId id) {
    return std::find(v.begin(), v.end(), id) != v.end();
}
}  // namespace

TEST_CASE("L4 breath from a 4x4 body: the cone and the line reach a creature in front and miss one past the length") {
    // Dragon anchored (2,10) covers x 2..5, y 10..13. Aim east on the lower middle row (y 11), as
    // area_footprint_tests.cpp does for an even footprint. An even footprint's centre sits between tiles, so a
    // row-11 aim is half a tile off the centre and the template leans north by that half tile over the aim
    // distance. The cones aim at (6,11). The 10-ft-wide lines aim far down row 11 so the line stays on rows
    // 10..12 out to the "in" creature. Cone and line length is measured from the
    // footprint centre (docs/proposals/AOE_MONSTER_ABILITIES.md, "Centre origin shortens reach"), so the
    // "in" creature is well inside the printed length and the "out" creature is past the printed length
    // measured from the body's edge.
    auto lib = library();
    struct Case { const char* id; int in_x; int out_x; int aim_x; };
    const Case cases[] = {
        {"srd51.monster.ancient_silver_dragon", 15, 25, 6},   // cone 90 ft: 10 tiles past the edge in, 20 tiles (100 ft) out
        {"srd51.monster.ancient_gold_dragon", 15, 25, 6},
        {"srd51.monster.ancient_brass_dragon", 15, 25, 29},   // line 90 x 10 ft
        {"srd51.monster.ancient_copper_dragon", 15, 25, 29},
        {"srd51.monster.ancient_bronze_dragon", 20, 31, 31},  // line 120 x 10 ft: 26 tiles (130 ft) past the edge out
    };
    for (const Case& k : cases) {
        INFO(std::string(k.id));
        auto ch = arena({{k.id, 2, 10, ""}, {"t.l4.victim", k.in_x, 11, "foes"}, {"t.l4.victim", k.out_x, 11, "foes"},
                         {"t.l4.victim", 0, 11, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 9);
        REQUIRE(c);
        const auto d = ch.spawns[0].stable_id, in = ch.spawns[1].stable_id, out = ch.spawns[2].stable_id,
                   behind = ch.spawns[3].stable_id;
        const auto ids = breath_hits(lib, k.id, *c, d, {k.aim_x, 11});
        CHECK(has_id(ids, in));
        CHECK_FALSE(has_id(ids, out));
        CHECK_FALSE(has_id(ids, behind));
        CHECK_FALSE(has_id(ids, d));
    }
}
