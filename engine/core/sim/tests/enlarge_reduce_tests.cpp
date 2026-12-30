// Enlarge/Reduce (CONTENT_CONVENTIONS §88, hash 0xEF).
#include <doctest/doctest.h>

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/combat.hpp"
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
using rules5e::Size;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const uint32_t kSpell = rules5e::spell_id_of("srd51.spell.enlarge_reduce");

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json sized(const std::string& size) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@3";
    m["id"] = "test.monster." + size;
    m["size"] = size;
    m["hit_points"]["average"] = 80;
    m["abilities"]["con"] = 1;   // unwilling saves fail against a normal DC more often; tests that need a fail use a fixed seed and check
    return m;
}

const ContentLibrary& lib() {
    static const ContentLibrary l = [] {
        ContentLibrary x;
        REQUIRE(x.load(sample_set()).empty());
        for (const char* s : {"tiny", "small", "medium", "large", "huge", "gargantuan"})
            REQUIRE_FALSE(x.add(sized(s), "monster"));
        Json caster = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
        caster["id"] = "test.character.enlarge_caster";
        caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce", "srd51.spell.sanctuary"});
        caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
        REQUIRE_FALSE(x.add(caster, "character"));
        Json flat = sized("medium");
        flat["$schema"] = "monster@5";
        flat["id"] = "test.monster.flat1";
        flat["actions"] = Json::array({Json{{"id", "tap"}, {"name", "Tap"}, {"kind", "melee_weapon_attack"},
                                            {"to_hit", 20}, {"reach", 5}, {"targets", 1},
                                            {"damage", Json::array({Json{{"flat", 1}, {"type", "bludgeoning"}}})}}});
        REQUIRE_FALSE(x.add(flat, "monster"));
        return x;
    }();
    return l;
}

struct Spawn { std::string archetype; int x, y; std::string team; };
world::Chunk arena(const std::vector<Spawn>& spawns, std::vector<Vec2i> walls = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor", "wall"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : walls) c.layers[2][std::size_t(w.y * 32 + w.x)].flags = world::tile_flags::kBlocksMove;
    for (std::size_t i = 0; i < spawns.size(); ++i)
        c.spawns.push_back({spawns[i].archetype, Vec2i{spawns[i].x, spawns[i].y},
                            world::spawn_stable_id(c.coord, uint32_t(i)),
                            std::string("{\"team\":\"") + spawns[i].team + "\"}"});
    c.content_hash = world::compute_content_hash(c);
    return c;
}

struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    std::optional<Combat> c;
    explicit Fight(std::vector<Spawn> spawns, std::vector<Vec2i> walls = {}, uint64_t seed = 11)
        : chunk(arena(spawns, walls)) {
        c = Combat::create(reg, chunk, lib(), seed);
        REQUIRE(c);
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    rules5e::Combatant& who(std::size_t i) {
        for (auto& k : CombatTestAccess::state(*c).combatants) if (k.id == id(i)) return k;
        FAIL("missing");
        return CombatTestAccess::state(*c).combatants.front();
    }
    SubmitResult settle(SubmitResult r) {
        while (r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void advance_to(CombatantId who) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != who; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(settle(c->submit(e)).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == who);
    }
    SubmitResult cast(std::size_t target, uint8_t choice, bool willing) {
        // Willing counts only for a target on the caster's team. An enemy still saves.
        Command q;
        q.request = {id(0), ActionKind::CastSpell, id(target)};
        q.request.spell_id = kSpell;
        q.request.spell_level = 2;
        q.request.targets = {id(target)};
        q.request.size_choice = choice;
        q.request.target_willing = willing;
        return settle(c->submit(q));
    }
    SubmitResult attack(std::size_t target) {
        Command q;
        q.request = {rules5e::current_actor(c->state()), ActionKind::Attack, id(target)};
        return settle(c->submit(q));
    }
    SubmitResult end_conc() {
        Command q;
        q.request = {id(0), ActionKind::EndConcentration, 0};
        return settle(c->submit(q));
    }
};

int last_damage(const Combat& c, CombatantId target) {
    int dmg = -1;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::DamageDealt && e.rules.target == target)
            dmg = e.rules.a;
    return dmg;
}

int save_rolls(const Combat& c) {
    int n = 0;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::SavingThrowRolled) ++n;
    return n;
}

int str_rows(Fight& f, std::size_t who) {
    int n = 0;
    for (const auto& m : CombatTestAccess::state(*f.c).modifiers) {
        if (m.target != f.id(who) || !m.spec.has_ability || m.spec.ability != rules5e::Ability::Str) continue;
        if (m.spec.stat == rules5e::ModStat::AbilityCheck || m.spec.stat == rules5e::ModStat::Save) ++n;
    }
    return n;
}
}  // namespace

TEST_CASE("enlarge medium to large and reduce medium to small") {
    Fight up({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    up.advance_to(up.id(0));
    REQUIRE(up.cast(1, 1, true).ok);
    CHECK(up.who(1).size == Size::Large);
    CHECK(up.who(1).size_steps == 1);
    CHECK(up.c->footprint_size(up.id(1)) == 2);

    Fight down({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    down.advance_to(down.id(0));
    REQUIRE(down.cast(1, 2, true).ok);
    CHECK(down.who(1).size == Size::Small);
    CHECK(down.who(1).size_steps == -1);
    CHECK(down.c->footprint_size(down.id(1)) == 1);
}

TEST_CASE("enlarge large to huge, huge to gargantuan, gargantuan stays") {
    Fight a({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.large", 8, 8, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    a.advance_to(a.id(0));
    REQUIRE(a.cast(1, 1, true).ok);
    CHECK(a.who(1).size == Size::Huge);
    CHECK(a.c->footprint_size(a.id(1)) == 3);

    Fight b({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.huge", 8, 8, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    b.advance_to(b.id(0));
    REQUIRE(b.cast(1, 1, true).ok);
    CHECK(b.who(1).size == Size::Gargantuan);
    CHECK(b.c->footprint_size(b.id(1)) == 4);

    Fight g({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.gargantuan", 8, 8, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    g.advance_to(g.id(0));
    REQUIRE(g.cast(1, 1, true).ok);
    CHECK(g.who(1).size == Size::Gargantuan);
    CHECK(g.who(1).size_steps == 1);
}

TEST_CASE("reduce tiny stays tiny") {
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.tiny", 6, 6, "party"}, {"test.monster.medium", 20, 20, "monsters"}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 2, true).ok);
    CHECK(f.who(1).size == Size::Tiny);
    CHECK(f.who(1).size_steps == -1);
}

TEST_CASE("enlarge no room: wall, adjacent creature, map edge, huge stays huge") {
    // Wall on every side of a medium creature: Large does not fit, size stays Medium, spell still applies.
    std::vector<Vec2i> box;
    for (int y = 5; y <= 7; ++y)
        for (int x = 5; x <= 7; ++x)
            if (!(x == 6 && y == 6)) box.push_back({x, y});
    Fight wall({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}}, box);
    wall.advance_to(wall.id(0));
    REQUIRE(wall.cast(1, 1, true).ok);
    CHECK(wall.who(1).size == Size::Medium);
    CHECK(wall.who(1).size_steps == 1);
    CHECK(wall.c->footprint_size(wall.id(1)) == 1);

    Fight adj({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"},
               {"test.monster.medium", 7, 6, "monsters"}, {"test.monster.medium", 6, 7, "monsters"},
               {"test.monster.medium", 5, 6, "monsters"}, {"test.monster.medium", 6, 5, "monsters"},
               {"test.monster.medium", 7, 7, "monsters"}, {"test.monster.medium", 5, 5, "monsters"},
               {"test.monster.medium", 7, 5, "monsters"}, {"test.monster.medium", 5, 7, "monsters"}});
    adj.advance_to(adj.id(0));
    REQUIRE(adj.cast(1, 1, true).ok);
    CHECK(adj.who(1).size == Size::Medium);

    // Corner tile: every 2x2 that contains (31,31) needs an off-map tile or a walled tile.
    Fight edge({{"test.character.enlarge_caster", 28, 28, "party"}, {"test.monster.medium", 31, 31, "party"}, {"test.monster.tiny", 20, 20, "monsters"}},
               {{30, 30}, {30, 31}, {31, 30}});
    edge.advance_to(edge.id(0));
    REQUIRE(edge.cast(1, 1, true).ok);
    CHECK(edge.who(1).size == Size::Medium);

    // Huge with no room for Gargantuan stays Huge.
    std::vector<Vec2i> huge_box;
    for (int y = 7; y <= 11; ++y)
        for (int x = 7; x <= 11; ++x)
            if (x < 8 || x > 10 || y < 8 || y > 10) huge_box.push_back({x, y});
    Fight huge({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.huge", 8, 8, "party"}, {"test.monster.tiny", 20, 20, "monsters"}}, huge_box);
    huge.advance_to(huge.id(0));
    REQUIRE(huge.cast(1, 1, true).ok);
    CHECK(huge.who(1).size == Size::Huge);
    CHECK(huge.c->footprint_size(huge.id(1)) == 3);
}

TEST_CASE("enlarge wall on +x grows toward -x") {
    // Medium at (6,6). Walls on +x (7,6) and (7,7) block the default +x/+y Large footprint.
    // Room exists on -x, so the anchor moves to (5,6).
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}},
            {{7, 6}, {7, 7}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 1, true).ok);
    CHECK(f.who(1).size == Size::Large);
    CHECK(f.c->pos(f.id(1)) == Vec2i{5, 6});
    CHECK(f.c->footprint_size(f.id(1)) == 2);
}

TEST_CASE("enemy target_willing still rolls a constitution save") {
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"srd51.monster.goblin", 6, 6, "monsters"}}, {}, 11);
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 1, true).ok);
    CHECK(save_rolls(*f.c) == 1);
}

TEST_CASE("unwilling constitution success leaves size unchanged") {
    // High Con and many seeds: find a successful save, or accept a failed save changed size.
    bool saw_success = false, saw_fail = false;
    for (uint64_t seed = 1; seed < 40 && !(saw_success && saw_fail); ++seed) {
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"srd51.monster.goblin", 6, 6, "monsters"}}, {}, seed);
        f.advance_to(f.id(0));
        auto r = f.cast(1, 1, false);
        REQUIRE(r.ok);
        if (f.who(1).size_steps == 0) {
            CHECK(f.who(1).size == Size::Small);
            saw_success = true;
        } else {
            saw_fail = true;
        }
    }
    CHECK(saw_success);
    CHECK(saw_fail);
}

TEST_CASE("concentration end reverts size and footprint") {
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 1, true).ok);
    REQUIRE(f.who(1).size == Size::Large);
    REQUIRE(f.end_conc().ok);
    CHECK(f.who(1).size == Size::Medium);
    CHECK(f.who(1).size_steps == 0);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
}

TEST_CASE("reduce restore blocked reuses polymorph placement") {
    // Reduce Medium to Small (still 1x1). Occupy the restore... Small and Medium are both 1x1, so the
    // footprint does not grow. Use Large reduced to Medium: restore grows 1x1 back to 2x2.
    // After Reduce, park a creature on a tile the Large footprint needs, leaving one free anchor nearby.
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.large", 8, 8, "party"},
             {"test.monster.medium", 10, 8, "monsters"}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 2, true).ok);
    REQUIRE(f.who(1).size == Size::Medium);
    REQUIRE(f.c->footprint_size(f.id(1)) == 1);
    // After Reduce the anchor is still (8,8). Walk the other Medium onto (9,8), a tile the restored 2x2 needs.
    f.advance_to(f.id(2));
    Command step;
    step.kind = CommandKind::Step;
    step.to = {9, 8};
    REQUIRE(f.settle(f.c->submit(step)).ok);
    f.advance_to(f.id(0));
    REQUIRE(f.end_conc().ok);
    CHECK(f.who(1).size == Size::Large);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    // Polymorph placement moves to a free anchor rather than refusing the restore.
    const Vec2i p = f.c->pos(f.id(1));
    CHECK(p != Vec2i{8, 8});
}

TEST_CASE("strength advantage and disadvantage modifiers") {
    Fight up({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    up.advance_to(up.id(0));
    REQUIRE(up.cast(1, 1, true).ok);
    int adv = 0, dis = 0;
    for (const auto& m : CombatTestAccess::state(*up.c).modifiers) {
        if (m.target != up.id(1) || !m.spec.has_ability || m.spec.ability != rules5e::Ability::Str) continue;
        if (m.spec.stat != rules5e::ModStat::AbilityCheck && m.spec.stat != rules5e::ModStat::Save) continue;
        if (m.spec.mode == rules5e::RollMode::Advantage) ++adv;
        if (m.spec.mode == rules5e::RollMode::Disadvantage) ++dis;
    }
    CHECK(adv == 2);
    CHECK(dis == 0);

    Fight down({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}});
    down.advance_to(down.id(0));
    REQUIRE(down.cast(1, 2, true).ok);
    int dadv = 0, ddis = 0;
    for (const auto& m : CombatTestAccess::state(*down.c).modifiers) {
        if (m.target != down.id(1) || !m.spec.has_ability || m.spec.ability != rules5e::Ability::Str) continue;
        if (m.spec.stat != rules5e::ModStat::AbilityCheck && m.spec.stat != rules5e::ModStat::Save) continue;
        if (m.spec.mode == rules5e::RollMode::Advantage) ++dadv;
        if (m.spec.mode == rules5e::RollMode::Disadvantage) ++ddis;
    }
    CHECK(ddis == 2);
    CHECK(dadv == 0);
}

TEST_CASE("reduce damage minimum 1 and natural weapon counts") {
    Fight flat({{"test.monster.flat1", 4, 4, "party"}, {"test.monster.medium", 5, 4, "monsters"},
                {"test.character.enlarge_caster", 2, 2, "party"}});
    // Caster is spawn 2. Advance to caster, reduce the flat attacker? Reduce the attacker so its hits shrink.
    flat.advance_to(flat.id(2));
    // Cast on the flat monster (ally).
    Command q;
    q.request = {flat.id(2), ActionKind::CastSpell, flat.id(0)};
    q.request.spell_id = kSpell;
    q.request.spell_level = 2;
    q.request.targets = {flat.id(0)};
    q.request.size_choice = 2;
    q.request.target_willing = true;
    REQUIRE(flat.settle(flat.c->submit(q)).ok);
    flat.advance_to(flat.id(0));
    REQUIRE(flat.attack(1).ok);
    const int dmg = last_damage(*flat.c, flat.id(1));
    CHECK(dmg >= 1);

    Fight wolf({{"srd51.monster.wolf", 4, 4, "party"}, {"test.monster.medium", 5, 4, "monsters"},
                {"test.character.enlarge_caster", 2, 2, "party"}}, {}, 3);
    wolf.advance_to(wolf.id(0));
    REQUIRE(wolf.attack(1).ok);
    const int base = last_damage(*wolf.c, wolf.id(1));
    REQUIRE(base > 0);

    Fight wolf2({{"srd51.monster.wolf", 4, 4, "party"}, {"test.monster.medium", 5, 4, "monsters"},
                 {"test.character.enlarge_caster", 2, 2, "party"}}, {}, 3);
    wolf2.advance_to(wolf2.id(2));
    Command c;
    c.request = {wolf2.id(2), ActionKind::CastSpell, wolf2.id(0)};
    c.request.spell_id = kSpell;
    c.request.spell_level = 2;
    c.request.targets = {wolf2.id(0)};
    c.request.size_choice = 1;
    c.request.target_willing = true;
    REQUIRE(wolf2.settle(wolf2.c->submit(c)).ok);
    wolf2.advance_to(wolf2.id(0));
    REQUIRE(wolf2.attack(1).ok);
    const int grown = last_damage(*wolf2.c, wolf2.id(1));
    CHECK(grown >= base + 1);
    CHECK(grown <= base + 4);
}

TEST_CASE("immutable form refuses enlarge and reduce, ally and enemy, with no save") {
    // Iron golem is Large (footprint 2). Trait id immutable_form. Design reading: ruling-iron-golem-immutable-form.md.
    struct Case { const char* team; bool willing; uint8_t choice; };
    const Case cases[] = {{"party", true, 1}, {"party", true, 2}, {"monsters", false, 1}, {"monsters", false, 2}};
    for (const Case& cs : cases) {
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"},
                 {"srd51.monster.iron_golem", 8, 8, cs.team},
                 {"test.monster.medium", 12, 8, std::string(cs.team) == "party" ? "monsters" : "party"}}, {}, 11);
        REQUIRE(f.who(1).immutable_form);
        REQUIRE(f.who(1).size == Size::Large);
        REQUIRE(f.c->footprint_size(f.id(1)) == 2);
        const uint8_t slots_before = f.who(0).spell_slots[2];
        f.advance_to(f.id(0));
        REQUIRE(f.cast(1, cs.choice, cs.willing).ok);
        CHECK(f.who(0).spell_slots[2] == uint8_t(slots_before - 1));
        CHECK(f.who(1).size == Size::Large);
        CHECK(f.who(1).size_steps == 0);
        CHECK(f.c->footprint_size(f.id(1)) == 2);
        CHECK(str_rows(f, 1) == 0);
        CHECK(save_rolls(*f.c) == 0);
        CHECK(f.who(0).concentration_spell == 0);
    }
    // Equivalent no-effect casts: same setup, Enlarge and Reduce both refused, so Combat::hash matches
    // (no 0xEF fold). log_hash still records the choice.
    auto refused = [](uint8_t choice) {
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"},
                 {"srd51.monster.iron_golem", 8, 8, "monsters"},
                 {"test.monster.medium", 12, 8, "party"}}, {}, 11);
        f.advance_to(f.id(0));
        REQUIRE(f.cast(1, choice, false).ok);
        REQUIRE(f.who(1).size_steps == 0);
        return std::pair<uint64_t, uint64_t>{f.c->hash(), f.c->log_hash()};
    };
    const auto no_enlarge = refused(1);
    const auto no_reduce = refused(2);
    CHECK(no_enlarge.first == no_reduce.first);
    CHECK(no_enlarge.second != no_reduce.second);

    // Weapon damage stays the golem's own. Same seed and turns: never-cast versus a refused cast.
    auto golem_hit = [](const char* team, bool willing, uint8_t choice, bool cast) {
        const char* foe = std::string(team) == "party" ? "monsters" : "party";
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"},
                 {"srd51.monster.iron_golem", 8, 8, team},
                 {"test.monster.medium", 10, 8, foe}}, {}, 11);
        f.advance_to(f.id(0));
        if (cast) REQUIRE(f.cast(1, choice, willing).ok);
        else {
            Command end;
            end.request = {f.id(0), ActionKind::EndTurn};
            REQUIRE(f.settle(f.c->submit(end)).ok);
        }
        f.advance_to(f.id(1));
        REQUIRE(f.attack(2).ok);
        return last_damage(*f.c, f.id(2));
    };
    for (const Case& cs : cases) {
        const int plain = golem_hit(cs.team, cs.willing, cs.choice, false);
        const int after = golem_hit(cs.team, cs.willing, cs.choice, true);
        REQUIRE(plain > 0);
        CHECK(after == plain);
    }
}

bool last_crit(const Combat& c) {
    bool crit = false;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::AttackResolved)
            crit = (e.rules.c & 2) != 0;
    return crit;
}

TEST_CASE("critical hit doubles the enlarge and reduce d4") {
    // Same seed and the same caster turn (EndTurn versus the cast). The wolf's attack roll matches,
    // so a crit on the plain hit is a crit after the size change. Enlarge adds 2d4. Reduce subtracts 2d4, floor 1.
    auto hit = [](uint64_t seed, uint8_t choice) {
        Fight f({{"srd51.monster.wolf", 4, 4, "party"}, {"test.monster.medium", 5, 4, "monsters"},
                 {"test.character.enlarge_caster", 2, 2, "party"}}, {}, seed);
        f.advance_to(f.id(2));
        if (choice == 0) {
            Command end;
            end.request = {f.id(2), ActionKind::EndTurn};
            REQUIRE(f.settle(f.c->submit(end)).ok);
        } else {
            Command q;
            q.request = {f.id(2), ActionKind::CastSpell, f.id(0)};
            q.request.spell_id = kSpell;
            q.request.spell_level = 2;
            q.request.targets = {f.id(0)};
            q.request.size_choice = choice;
            q.request.target_willing = true;
            REQUIRE(f.settle(f.c->submit(q)).ok);
        }
        f.advance_to(f.id(0));
        REQUIRE(f.attack(1).ok);
        return std::pair<int, bool>{last_damage(*f.c, f.id(1)), last_crit(*f.c)};
    };
    // Seed 24: the plain wolf crit deals 14. Enlarge adds 2d4 and lands on 21. Reduce subtracts 2d4 and lands on 7.
    const auto plain = hit(24, 0);
    REQUIRE(plain.second);
    CHECK(plain.first == 14);
    const auto up = hit(24, 1);
    REQUIRE(up.second);
    CHECK(up.first == 21);
    const auto down = hit(24, 2);
    REQUIRE(down.second);
    CHECK(down.first == 7);
}

int ward_saves(const Combat& c) {
    int n = 0;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Rules && e.rules.kind == rules5e::EventKind::SavingThrowRolled && (e.rules.c & 4) != 0)
            ++n;
    return n;
}

TEST_CASE("sanctuary allows enlarge and meets reduce") {
    const uint32_t sanct = rules5e::spell_id_of("srd51.spell.sanctuary");
    auto ward_then = [&](uint8_t choice) {
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"},
                 {"test.monster.tiny", 20, 20, "monsters"}}, {}, 11);
        f.advance_to(f.id(0));
        Command w;
        w.request = {f.id(0), ActionKind::CastSpell, f.id(1)};
        w.request.spell_id = sanct;
        w.request.spell_level = 1;
        w.request.targets = {f.id(1)};
        REQUIRE(f.settle(f.c->submit(w)).ok);
        f.advance_to(f.id(0));
        auto r = f.cast(1, choice, true);
        return std::pair<SubmitResult, int>{r, ward_saves(*f.c)};
    };
    auto up = ward_then(1);
    REQUIRE(up.first.ok);
    CHECK(up.second == 0);

    Fight grown({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"},
                 {"test.monster.tiny", 20, 20, "monsters"}}, {}, 11);
    grown.advance_to(grown.id(0));
    Command w;
    w.request = {grown.id(0), ActionKind::CastSpell, grown.id(1)};
    w.request.spell_id = sanct;
    w.request.spell_level = 1;
    w.request.targets = {grown.id(1)};
    REQUIRE(grown.settle(grown.c->submit(w)).ok);
    grown.advance_to(grown.id(0));
    REQUIRE(grown.cast(1, 1, true).ok);
    CHECK(grown.who(1).size == Size::Large);
    CHECK(ward_saves(*grown.c) == 0);

    auto down = ward_then(2);
    REQUIRE(down.first.ok);
    CHECK(down.second == 1);
}

TEST_CASE("squeezing large enlarged to huge uses the unsqueezed footprint") {
    // Walls leave a 1-tile gap. The Large squeezes to side 1, but its size is still Large (side 2).
    // A wall on the +x edge of that 2x2 blocks Huge if placement contains the unsqueezed footprint,
    // and would not block a Huge that only had to contain the squeezed 1x1.
    std::vector<Vec2i> walls{{6, 3}, {6, 5}, {7, 4}, {7, 5}};
    Fight f({{"test.character.enlarge_caster", 1, 1, "party"}, {"test.monster.large", 4, 4, "party"},
             {"test.monster.tiny", 20, 20, "monsters"}}, walls);
    f.advance_to(f.id(1));
    Command sq;
    sq.kind = CommandKind::Step;
    sq.to = {5, 4};
    sq.request.squeeze = 1;
    REQUIRE(f.settle(f.c->submit(sq)).ok);
    REQUIRE(f.who(1).squeezing);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
    CHECK(f.c->natural_footprint(f.id(1)) == 2);
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 1, true).ok);
    CHECK(f.who(1).size_steps == 1);
    // Unsqueezed Large occupies x 5..6. Huge must contain that square, so the wall at (7,4) matters.
    // A squeezed-side placement could slide the 3x3 left and miss the wall.
    const Vec2i p = f.c->pos(f.id(1));
    const int side = f.c->footprint_size(f.id(1));
    const bool covers_wall = p.x <= 7 && 7 < p.x + side && p.y <= 4 && 4 < p.y + side;
    CHECK_FALSE(covers_wall);
    if (f.who(1).size == Size::Huge) {
        CHECK(p.x <= 5);
        CHECK(p.x + side > 6);
    } else {
        CHECK(f.who(1).size == Size::Large);
    }
}

TEST_CASE("enlarge/reduce pins: never-cast stays put, casts change and match pins") {
    auto run = [](uint8_t choice) {
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"}, {"test.monster.tiny", 20, 20, "monsters"}}, {}, 11);
        f.advance_to(f.id(0));
        if (choice != 0) REQUIRE(f.cast(1, choice, true).ok);
        return std::pair<uint64_t, uint64_t>{f.c->hash(), f.c->log_hash()};
    };
    const auto base = run(0);
    const auto enlarged = run(1);
    const auto reduced = run(2);
    CHECK(enlarged.first != base.first);
    CHECK(enlarged.second != base.second);
    CHECK(reduced.first != base.first);
    CHECK(reduced.second != base.second);
    // Filled after the first green measurement. A mismatch means the fold moved.
    CHECK(enlarged.first == 0x635ddd84af4ee588ull);
    CHECK(enlarged.second == 0x51c4330fb23401bbull);
    CHECK(reduced.first == 0x42bfaffea64841c3ull);
    CHECK(reduced.second == 0x5da3d76ca7c05563ull);

    // Existing pins stay byte-identical when the spell is never cast.
    // Runtime equality is asserted by legendary_actions_tests, the wyrmling golden, and the slow replay pin.
    // The source grep stays because those literals must remain in those files.
    CHECK(base.first == 0xa2b8e7775ea0efebull);
    CHECK(base.second == 0x8c0414201f902295ull);
    std::ifstream pins(kRoot + "/engine/core/sim/tests/legendary_actions_tests.cpp");
    REQUIRE(pins.good());
    std::string pin_src((std::istreambuf_iterator<char>(pins)), std::istreambuf_iterator<char>());
    CHECK(pin_src.find(std::string("0x40c5e7a2") + "531bae06") != std::string::npos);
    CHECK(pin_src.find(std::string("0x67bca967") + "7135717d") != std::string::npos);
    CHECK(pin_src.find(std::string("0x7d07f41e") + "b15cb93c") != std::string::npos);
    CHECK(pin_src.find(std::string("0x56e20376") + "f120e057") != std::string::npos);
    CHECK(pin_src.find(std::string("0xbe39aaf0") + "0a82fb29") != std::string::npos);
    std::ifstream golden(kRoot + "/scenarios/wyrmling_breath/golden.txt");
    REQUIRE(golden.good());
    std::string g((std::istreambuf_iterator<char>(golden)), std::istreambuf_iterator<char>());
    CHECK(g.find("digest e3a911c69efcd4bc") != std::string::npos);
    std::ifstream slow(kRoot + "/engine/rules/tests/spell_batch_zg_tests.cpp");
    REQUIRE(slow.good());
    std::string s((std::istreambuf_iterator<char>(slow)), std::istreambuf_iterator<char>());
    CHECK(s.find("0x2d92e256d65f9a70") != std::string::npos);
    CHECK(sim::kSimEventSchemaVersion == 14);
}

namespace {
Json size_shifter() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "test.monster.size_shifter";
    m["size"] = "medium";
    m["hit_points"]["average"] = 40;
    m["shapechanger"] = true;
    m["traits"] = Json::array({Json{{"id", "shapechanger"}, {"name", "Shapechanger"}, {"description", "x"},
        {"effect", Json{{"kind", "shapechanger"},
                        {"forms", Json::array({Json{{"id", "hybrid"}, {"name", "Hybrid"}, {"size", "large"}}})}}}}});
    m.erase("behavior");
    return m;
}

struct ShapeFight {
    ContentLibrary lib;
    world::Chunk chunk{};
    ecs::Registry reg;
    std::optional<Combat> c;
    ShapeFight() {
        REQUIRE(lib.load(sample_set()).empty());
        Json caster = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
        caster["id"] = "test.character.enlarge_caster";
        caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce"});
        caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
        REQUIRE_FALSE(lib.add(caster, "character"));
        REQUIRE_FALSE(lib.add(size_shifter(), "monster"));
        chunk.coord = {5, 5, 0};
        chunk.origin = world::Chunk::Origin::Handcrafted;
        chunk.palette = {"", "floor"};
        for (auto& cell : chunk.layers[0]) { cell.tile = 1; cell.flags = 0; }
        chunk.spawns.push_back({"test.character.enlarge_caster", {2, 2}, world::spawn_stable_id(chunk.coord, 0), "{\"team\":\"party\"}"});
        chunk.spawns.push_back({"test.monster.size_shifter", {6, 6}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"party\"}"});
        chunk.spawns.push_back({"test.monster.size_shifter", {22, 22}, world::spawn_stable_id(chunk.coord, 2), "{\"team\":\"monsters\"}"});
        chunk.content_hash = world::compute_content_hash(chunk);
        c = Combat::create(reg, chunk, lib, 11);
        REQUIRE(c);
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    rules5e::Combatant& who() {
        for (auto& k : CombatTestAccess::state(*c).combatants) if (k.id == id(1)) return k;
        FAIL("missing");
        return CombatTestAccess::state(*c).combatants.front();
    }
    SubmitResult settle(SubmitResult r) {
        while (r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void advance_to(CombatantId actor) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != actor; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(settle(c->submit(e)).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == actor);
    }
    void cast(uint8_t choice) {
        advance_to(id(0));
        Command q;
        q.request = {id(0), ActionKind::CastSpell, id(1)};
        q.request.spell_id = kSpell;
        q.request.spell_level = 2;
        q.request.targets = {id(1)};
        q.request.size_choice = choice;
        q.request.target_willing = true;
        const SubmitResult r = settle(c->submit(q));
        REQUIRE(r.ok);
    }
    void shape(const char* form) {
        std::string err;
        const bool ok = c->force_shape_form(id(1), form, &err);
        INFO(err);
        REQUIRE(ok);
    }
    void revert_shape() {
        advance_to(id(1));
        Command q;
        q.request = {id(1), ActionKind::Revert};
        REQUIRE(settle(c->submit(q)).ok);
    }
    void end_spell() {
        advance_to(id(0));
        Command q;
        q.request = {id(0), ActionKind::EndConcentration, 0};
        REQUIRE(settle(c->submit(q)).ok);
    }
};
}  // namespace

TEST_CASE("enlarged shapechanger transform and revert keep size stepped to the form") {
    ShapeFight f;
    f.cast(1);
    CHECK(f.who().size == Size::Large);
    CHECK(f.who().size_base == Size::Medium);
    CHECK(f.who().size_steps == 1);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    const uint64_t before = f.c->hash();
    f.shape("hybrid");
    CHECK(f.who().size_base == Size::Large);
    CHECK(f.who().size == Size::Huge);
    CHECK(f.who().size_steps == 1);
    CHECK(f.c->footprint_size(f.id(1)) == 3);
    CHECK(f.c->hash() != before);
    f.revert_shape();
    CHECK(f.who().size_base == Size::Medium);
    CHECK(f.who().size == Size::Large);
    CHECK(f.who().size_steps == 1);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
}

TEST_CASE("enlarged form that writes its own size steps from the form size") {
    ShapeFight f;
    f.cast(1);
    REQUIRE(f.who().size == Size::Large);
    REQUIRE(f.who().size_base == Size::Medium);
    rules5e::Combatant& c = f.who();
    rules5e::FormStats form;
    form.abilities = c.abilities;
    form.ac = c.ac;
    form.speed_ft = c.speed_ft;
    form.attacks = c.attacks;
    form.size = Size::Large;          // the form writes its own size
    form.own_actions_gate = true;     // REPLACE sets this too; it must not keep the creature's size
    form.keep_own_size = false;
    REQUIRE(rules5e::apply_form(c, rules5e::FormKind::Shapechanger, form));
    CHECK(c.size_base == Size::Large);
    CHECK(c.size == Size::Huge);
    CHECK(c.size_steps == 1);
    REQUIRE(rules5e::revert_form(c));
    CHECK(c.size_base == Size::Medium);
    CHECK(c.size == Size::Large);
    CHECK(c.size_steps == 1);

    rules5e::FormStats merge = form;
    merge.keep_own_size = true;       // MERGE keeps the creature's own size
    REQUIRE(rules5e::apply_form(c, rules5e::FormKind::Shapechanger, merge));
    CHECK(c.size_base == Size::Medium);
    CHECK(c.size == Size::Large);
    CHECK(c.size_steps == 1);
    REQUIRE(rules5e::revert_form(c));
    CHECK(c.size_base == Size::Medium);
    CHECK(c.size == Size::Large);
}

TEST_CASE("reduced shapechanger transform and revert keep size stepped to the form") {
    ShapeFight f;
    f.cast(2);
    CHECK(f.who().size == Size::Small);
    CHECK(f.who().size_base == Size::Medium);
    CHECK(f.who().size_steps == -1);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
    f.shape("hybrid");
    CHECK(f.who().size_base == Size::Large);
    CHECK(f.who().size == Size::Medium);
    CHECK(f.who().size_steps == -1);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
    f.revert_shape();
    CHECK(f.who().size_base == Size::Medium);
    CHECK(f.who().size == Size::Small);
    CHECK(f.who().size_steps == -1);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
}

TEST_CASE("enlarge opens the shove and grapple size gate against a huge target") {
    auto attempt = [](bool enlarge, uint8_t special) {
        Fight f({{"test.character.enlarge_caster", 2, 2, "party"},
                 {"test.monster.medium", 6, 6, "party"},
                 {"test.monster.huge", 7, 6, "monsters"}});
        if (enlarge) {
            f.advance_to(f.id(0));
            REQUIRE(f.cast(1, 1, true).ok);
            REQUIRE(f.who(1).size == Size::Large);
        } else {
            REQUIRE(f.who(1).size == Size::Medium);
        }
        f.advance_to(f.id(1));
        Command q;
        q.request = {f.id(1), ActionKind::Attack, f.id(2)};
        q.request.special = special;
        return f.settle(f.c->submit(q));
    };
    const SubmitResult plain_shove = attempt(false, 2);
    CHECK_FALSE(plain_shove.ok);
    CHECK(plain_shove.error.find("more than one size larger") != std::string::npos);
    const SubmitResult plain_grapple = attempt(false, 1);
    CHECK_FALSE(plain_grapple.ok);
    CHECK(plain_grapple.error.find("more than one size larger") != std::string::npos);
    CHECK(attempt(true, 2).ok);
    CHECK(attempt(true, 1).ok);
    CHECK(rules5e::size_within_one(Size::Large, Size::Huge));
    CHECK_FALSE(rules5e::size_within_one(Size::Medium, Size::Huge));
}

namespace {
int footprint_events(const Combat& c, CombatantId id) {
    int n = 0;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Footprint && e.actor == id) ++n;
    return n;
}
}  // namespace

TEST_CASE("shapechange without enlarge emits one Footprint for the change") {
    ShapeFight f;
    const int before = footprint_events(*f.c, f.id(1));
    f.shape("hybrid");
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    CHECK(footprint_events(*f.c, f.id(1)) == before + 1);
    f.revert_shape();
    CHECK(f.c->footprint_size(f.id(1)) == 1);
    CHECK(footprint_events(*f.c, f.id(1)) == before + 2);
    const auto& ev = f.c->events();
    int reverted = -1, foot = -1;
    for (int i = int(ev.size()) - 1; i >= 0; --i) {
        if (foot < 0 && ev[std::size_t(i)].kind == SimEvent::Kind::Footprint && ev[std::size_t(i)].actor == f.id(1)) foot = i;
        if (reverted < 0 && ev[std::size_t(i)].kind == SimEvent::Kind::Rules &&
            ev[std::size_t(i)].rules.kind == rules5e::EventKind::Reverted && ev[std::size_t(i)].rules.actor == f.id(1))
            reverted = i;
        if (foot >= 0 && reverted >= 0) break;
    }
    REQUIRE(reverted >= 0);
    REQUIRE(foot >= 0);
    CHECK(foot > reverted);
}

TEST_CASE("squeeze without enlarge emits the same Footprint count as the move path") {
    // Main emits one opening Footprint for the Large creature, one on the squeeze step, none while the
    // squeezed side stays 1, and one when the full footprint fits again (squeeze flag 2).
    Fight f({{"test.monster.large", 4, 4, "monsters"}, {"test.monster.medium", 20, 20, "party"}}, {{6, 3}, {6, 5}});
    const CombatantId L = f.id(0);
    CHECK(footprint_events(*f.c, L) == 1);
    CHECK(f.c->events().back().rules.a == 2);
    f.advance_to(L);
    Command squeeze;
    squeeze.kind = CommandKind::Step;
    squeeze.to = {5, 4};
    squeeze.request.squeeze = 1;
    REQUIRE(f.settle(f.c->submit(squeeze)).ok);
    CHECK(f.c->footprint_size(L) == 1);
    CHECK(footprint_events(*f.c, L) == 2);
    int squeezed_side = -1;
    for (const auto& e : f.c->events())
        if (e.kind == SimEvent::Kind::Footprint && e.actor == L) squeezed_side = e.rules.a;
    CHECK(squeezed_side == 1);
    Command through;
    through.kind = CommandKind::Step;
    through.to = {6, 4};
    REQUIRE(f.settle(f.c->submit(through)).ok);
    CHECK(f.c->footprint_size(L) == 1);
    CHECK(footprint_events(*f.c, L) == 2);
    Command out;
    out.kind = CommandKind::Step;
    out.to = {7, 4};
    REQUIRE(f.settle(f.c->submit(out)).ok);
    CHECK(f.c->footprint_size(L) == 2);
    CHECK(footprint_events(*f.c, L) == 3);
    int open_side = -1;
    for (const auto& e : f.c->events())
        if (e.kind == SimEvent::Kind::Footprint && e.actor == L) open_side = e.rules.a;
    CHECK(open_side == 2);
}

TEST_CASE("enlarge emits one Footprint and the return to steps 0 emits one") {
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"},
             {"test.monster.tiny", 20, 20, "monsters"}});
    f.advance_to(f.id(0));
    const int before = footprint_events(*f.c, f.id(1));
    REQUIRE(f.cast(1, 1, true).ok);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    CHECK(footprint_events(*f.c, f.id(1)) == before + 1);
    REQUIRE(f.end_conc().ok);
    CHECK(f.who(1).size_steps == 0);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
    CHECK(footprint_events(*f.c, f.id(1)) == before + 2);
}

TEST_CASE("enlarge then shapechange emits one Footprint per footprint change") {
    ShapeFight f;
    f.cast(1);
    REQUIRE(f.c->footprint_size(f.id(1)) == 2);
    const int after_enlarge = footprint_events(*f.c, f.id(1));
    CHECK(after_enlarge == 1);
    f.shape("hybrid");
    CHECK(f.who().size == Size::Huge);
    CHECK(f.c->footprint_size(f.id(1)) == 3);
    CHECK(footprint_events(*f.c, f.id(1)) == after_enlarge + 1);
    f.revert_shape();
    CHECK(f.who().size == Size::Large);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    CHECK(footprint_events(*f.c, f.id(1)) == after_enlarge + 2);
}

namespace {
std::vector<int> footprint_sides(const Combat& c, CombatantId id) {
    std::vector<int> sides;
    for (const auto& e : c.events())
        if (e.kind == SimEvent::Kind::Footprint && e.actor == id) sides.push_back(e.rules.a);
    return sides;
}
}  // namespace

TEST_CASE("reverting a form after enlarge emits the live footprint side") {
    ShapeFight f;
    f.shape("hybrid");
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    f.cast(1);
    CHECK(f.who().size == Size::Huge);
    CHECK(f.c->footprint_size(f.id(1)) == 3);
    const std::size_t before = f.c->events().size();
    f.revert_shape();
    CHECK(f.who().size == Size::Large);
    CHECK(f.who().size_steps == 1);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    int added = 0;
    int side = -1;
    for (std::size_t i = before; i < f.c->events().size(); ++i) {
        const auto& e = f.c->events()[i];
        if (e.kind == SimEvent::Kind::Footprint && e.actor == f.id(1)) { ++added; side = e.rules.a; }
    }
    CHECK(added == 1);
    CHECK(side == 2);
}

TEST_CASE("reduce ending emits one Footprint with the restored side") {
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.large", 8, 8, "party"},
             {"test.monster.tiny", 20, 20, "monsters"}});
    f.advance_to(f.id(0));
    REQUIRE(f.cast(1, 2, true).ok);
    CHECK(f.c->footprint_size(f.id(1)) == 1);
    const auto reduced = footprint_sides(*f.c, f.id(1));
    REQUIRE(reduced.size() == 2);   // opening Large side, then Reduce
    CHECK(reduced[0] == 2);
    CHECK(reduced[1] == 1);
    REQUIRE(f.end_conc().ok);
    CHECK(f.who(1).size_steps == 0);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    const auto restored = footprint_sides(*f.c, f.id(1));
    REQUIRE(restored.size() == 3);
    CHECK(restored[2] == 2);
}

TEST_CASE("enlarge after a transform emits the enlarged live side") {
    ShapeFight f;
    f.shape("hybrid");
    CHECK(footprint_sides(*f.c, f.id(1)) == std::vector<int>{2});
    f.cast(1);
    CHECK(f.c->footprint_size(f.id(1)) == 3);
    CHECK(footprint_sides(*f.c, f.id(1)) == std::vector<int>{2, 3});
}

TEST_CASE("forced switch to an enlarged small form reports the final side") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json caster = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
    caster["id"] = "test.character.enlarge_caster";
    caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce"});
    caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
    REQUIRE_FALSE(lib.add(caster, "character"));
    REQUIRE_FALSE(lib.add(sized("medium"), "monster"));
    Json shifter = size_shifter();
    shifter["traits"][0]["effect"]["forms"] = Json::array({
        Json{{"id", "hybrid"}, {"name", "Hybrid"}, {"size", "large"}},
        Json{{"id", "small"}, {"name", "Small"}, {"size", "small"}}});
    REQUIRE_FALSE(lib.add(shifter, "monster"));
    world::Chunk chunk{};
    chunk.coord = {5, 5, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"test.character.enlarge_caster", {2, 2}, world::spawn_stable_id(chunk.coord, 0), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.size_shifter", {6, 6}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.medium", {22, 22}, world::spawn_stable_id(chunk.coord, 2), "{\"team\":\"monsters\"}"});
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 11);
    REQUIRE(combat);
    const CombatantId caster_id = chunk.spawns[0].stable_id;
    const CombatantId shifter_id = chunk.spawns[1].stable_id;
    auto settle = [&](SubmitResult r) {
        while (r.needs) r = combat->decide({r.needs->window_seq, false, 0});
        return r;
    };
    for (int i = 0; i < 8 && rules5e::current_actor(combat->state()) != caster_id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
        const SubmitResult ended = settle(combat->submit(e));
        REQUIRE_MESSAGE(ended.ok, ended.error);
    }
    Command cast;
    cast.request = {caster_id, ActionKind::CastSpell, shifter_id};
    cast.request.spell_id = kSpell;
    cast.request.spell_level = 2;
    cast.request.targets = {shifter_id};
    cast.request.size_choice = 1;
    cast.request.target_willing = true;
    REQUIRE(settle(combat->submit(cast)).ok);
    std::string err;
    const bool hybrid = combat->force_shape_form(shifter_id, "hybrid", &err);
    INFO(err);
    REQUIRE(hybrid);
    CHECK(combat->footprint_size(shifter_id) == 3);
    err.clear();
    const bool small = combat->force_shape_form(shifter_id, "small", &err);
    INFO(err);
    REQUIRE(small);
    CHECK(combat->footprint_size(shifter_id) == 1);
    const auto sides = footprint_sides(*combat, shifter_id);
    // Opening none (Medium). Enlarge reports 2, hybrid reports 3, the switch revert reports 2, the Small form reports 1.
    REQUIRE(sides.size() == 4);
    CHECK(sides[0] == 2);
    CHECK(sides[1] == 3);
    CHECK(sides[2] == 2);
    CHECK(sides[3] == 1);
}

TEST_CASE("teardown revert while enlarged in a form emits the live side after Reverted") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json caster = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
    caster["id"] = "test.character.enlarge_caster";
    caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce"});
    caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
    REQUIRE_FALSE(lib.add(caster, "character"));
    REQUIRE_FALSE(lib.add(size_shifter(), "monster"));
    Json prey = sized("medium");
    prey["id"] = "test.monster.prey";
    prey["hit_points"]["average"] = 1;
    prey["armor_class"]["value"] = 1;
    REQUIRE_FALSE(lib.add(prey, "monster"));
    world::Chunk chunk{};
    chunk.coord = {5, 5, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"test.character.enlarge_caster", {2, 2}, world::spawn_stable_id(chunk.coord, 0), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.size_shifter", {6, 6}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.prey", {3, 2}, world::spawn_stable_id(chunk.coord, 2), "{\"team\":\"monsters\"}"});
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 11);
    REQUIRE(combat);
    const CombatantId caster_id = chunk.spawns[0].stable_id;
    const CombatantId shifter_id = chunk.spawns[1].stable_id;
    const CombatantId prey_id = chunk.spawns[2].stable_id;
    auto settle = [&](SubmitResult r) {
        while (r.needs) r = combat->decide({r.needs->window_seq, false, 0});
        return r;
    };
    auto advance = [&](CombatantId who) {
        for (int i = 0; i < 12 && rules5e::current_actor(combat->state()) != who && !combat->ended(); ++i) {
            Command e;
            e.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
            REQUIRE(settle(combat->submit(e)).ok);
        }
    };
    std::string err;
    const bool shaped = combat->force_shape_form(shifter_id, "hybrid", &err);
    INFO(err);
    REQUIRE(shaped);
    advance(caster_id);
    Command cast;
    cast.request = {caster_id, ActionKind::CastSpell, shifter_id};
    cast.request.spell_id = kSpell;
    cast.request.spell_level = 2;
    cast.request.targets = {shifter_id};
    cast.request.size_choice = 1;
    cast.request.target_willing = true;
    REQUIRE(settle(combat->submit(cast)).ok);
    REQUIRE(combat->footprint_size(shifter_id) == 3);
    {
        Command e;
        e.request = {caster_id, ActionKind::EndTurn};
        REQUIRE(settle(combat->submit(e)).ok);
    }
    for (int n = 0; n < 8 && !combat->ended(); ++n) {
        advance(caster_id);
        if (combat->ended()) break;
        Command hit;
        hit.request = {caster_id, ActionKind::Attack, prey_id};
        const SubmitResult struck = settle(combat->submit(hit));
        REQUIRE_MESSAGE(struck.ok, struck.error);
        if (!combat->ended()) {
            Command e;
            e.request = {caster_id, ActionKind::EndTurn};
            REQUIRE(settle(combat->submit(e)).ok);
        }
    }
    REQUIRE(combat->ended());
    const auto& ev = combat->events();
    int reverted = -1, foot = -1;
    for (int i = 0; i < int(ev.size()); ++i) {
        if (ev[std::size_t(i)].kind == SimEvent::Kind::Rules && ev[std::size_t(i)].rules.kind == rules5e::EventKind::Reverted &&
            ev[std::size_t(i)].rules.actor == shifter_id)
            reverted = i;
        if (reverted >= 0 && ev[std::size_t(i)].kind == SimEvent::Kind::Footprint && ev[std::size_t(i)].actor == shifter_id) {
            foot = i;
            CHECK(ev[std::size_t(i)].rules.a == 2);
        }
    }
    REQUIRE(reverted >= 0);
    REQUIRE(foot >= 0);
    CHECK(foot == reverted + 1);
    int teardown_feet = 0;
    for (int i = reverted; i < int(ev.size()); ++i)
        if (ev[std::size_t(i)].kind == SimEvent::Kind::Footprint && ev[std::size_t(i)].actor == shifter_id) ++teardown_feet;
    CHECK(teardown_feet == 1);
    CHECK(event_stream_version(ev) >= 10);
}

TEST_CASE("death in an enlarged form emits the live footprint side") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json caster = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
    caster["id"] = "test.character.enlarge_caster";
    caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce"});
    caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
    REQUIRE_FALSE(lib.add(caster, "character"));
    Json shifter = size_shifter();
    shifter["hit_points"]["average"] = 1;
    shifter["armor_class"]["value"] = 1;
    shifter["abilities"]["con"] = 1;
    REQUIRE_FALSE(lib.add(shifter, "monster"));
    world::Chunk chunk{};
    chunk.coord = {5, 5, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"test.character.enlarge_caster", {2, 2}, world::spawn_stable_id(chunk.coord, 0), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.size_shifter", {3, 2}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"monsters\"}"});
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 11);
    REQUIRE(combat);
    const CombatantId caster_id = chunk.spawns[0].stable_id;
    const CombatantId shifter_id = chunk.spawns[1].stable_id;
    auto settle = [&](SubmitResult r) {
        while (r.needs) r = combat->decide({r.needs->window_seq, false, 0});
        return r;
    };
    std::string err;
    const bool shaped = combat->force_shape_form(shifter_id, "hybrid", &err);
    INFO(err);
    REQUIRE(shaped);
    for (int i = 0; i < 8 && rules5e::current_actor(combat->state()) != caster_id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
        REQUIRE(settle(combat->submit(e)).ok);
    }
    Command cast;
    cast.request = {caster_id, ActionKind::CastSpell, shifter_id};
    cast.request.spell_id = kSpell;
    cast.request.spell_level = 2;
    cast.request.targets = {shifter_id};
    cast.request.size_choice = 1;
    REQUIRE(settle(combat->submit(cast)).ok);
    REQUIRE(combat->footprint_size(shifter_id) == 3);
    {
        Command e;
        e.request = {caster_id, ActionKind::EndTurn};
        REQUIRE(settle(combat->submit(e)).ok);
    }
    for (int i = 0; i < 8 && rules5e::current_actor(combat->state()) != caster_id && !combat->ended(); ++i) {
        Command e;
        e.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
        REQUIRE(settle(combat->submit(e)).ok);
    }
    const std::size_t before = combat->events().size();
    Command hit;
    hit.request = {caster_id, ActionKind::Attack, shifter_id};
    const SubmitResult struck = settle(combat->submit(hit));
    REQUIRE_MESSAGE(struck.ok, struck.error);
    int added = 0, side = -1;
    for (std::size_t i = before; i < combat->events().size(); ++i) {
        const auto& e = combat->events()[i];
        if (e.kind == SimEvent::Kind::Footprint && e.actor == shifter_id) { ++added; side = e.rules.a; }
    }
    CHECK(added == 1);
    CHECK(side == 2);
    const auto* dead = rules5e::find(combat->state(), shifter_id);
    REQUIRE(dead);
    CHECK(dead->dead);
    CHECK(dead->form == rules5e::FormKind::None);
}

TEST_CASE("forced switch back to the start size reports the final live side") {
    ContentLibrary lib;
    REQUIRE(lib.load(sample_set()).empty());
    Json caster = load_json("content/packs/srd51.core/characters/cleric_level_2.json");
    caster["id"] = "test.character.enlarge_caster";
    caster["spellcasting"]["spells"] = Json::array({"srd51.spell.enlarge_reduce"});
    caster["spellcasting"]["slots"] = {{"1", 4}, {"2", 4}, {"3", 2}};
    REQUIRE_FALSE(lib.add(caster, "character"));
    REQUIRE_FALSE(lib.add(sized("medium"), "monster"));
    Json shifter = size_shifter();
    shifter["size"] = "large";
    shifter["traits"][0]["effect"]["forms"] = Json::array({
        Json{{"id", "medium"}, {"name", "Medium"}, {"size", "medium"}},
        Json{{"id", "other"}, {"name", "Other"}, {"size", "medium"}}});
    REQUIRE_FALSE(lib.add(shifter, "monster"));
    world::Chunk chunk{};
    chunk.coord = {5, 5, 0};
    chunk.origin = world::Chunk::Origin::Handcrafted;
    chunk.palette = {"", "floor"};
    for (auto& cell : chunk.layers[0]) cell.tile = 1;
    chunk.spawns.push_back({"test.character.enlarge_caster", {2, 2}, world::spawn_stable_id(chunk.coord, 0), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.size_shifter", {6, 6}, world::spawn_stable_id(chunk.coord, 1), "{\"team\":\"party\"}"});
    chunk.spawns.push_back({"test.monster.medium", {22, 22}, world::spawn_stable_id(chunk.coord, 2), "{\"team\":\"monsters\"}"});
    chunk.content_hash = world::compute_content_hash(chunk);
    ecs::Registry reg;
    auto combat = Combat::create(reg, chunk, lib, 11);
    REQUIRE(combat);
    const CombatantId caster_id = chunk.spawns[0].stable_id;
    const CombatantId shifter_id = chunk.spawns[1].stable_id;
    auto settle = [&](SubmitResult r) {
        while (r.needs) r = combat->decide({r.needs->window_seq, false, 0});
        return r;
    };
    std::string err;
    const bool medium = combat->force_shape_form(shifter_id, "medium", &err);
    INFO(err);
    REQUIRE(medium);
    CHECK(combat->footprint_size(shifter_id) == 1);
    for (int i = 0; i < 8 && rules5e::current_actor(combat->state()) != caster_id; ++i) {
        Command e;
        e.request = {rules5e::current_actor(combat->state()), ActionKind::EndTurn};
        REQUIRE(settle(combat->submit(e)).ok);
    }
    Command cast;
    cast.request = {caster_id, ActionKind::CastSpell, shifter_id};
    cast.request.spell_id = kSpell;
    cast.request.spell_level = 2;
    cast.request.targets = {shifter_id};
    cast.request.size_choice = 1;
    cast.request.target_willing = true;
    REQUIRE(settle(combat->submit(cast)).ok);
    REQUIRE(combat->footprint_size(shifter_id) == 2);
    const std::size_t before = combat->events().size();
    err.clear();
    const bool other = combat->force_shape_form(shifter_id, "other", &err);
    INFO(err);
    REQUIRE(other);
    CHECK(combat->footprint_size(shifter_id) == 2);
    std::vector<int> sides;
    for (std::size_t i = before; i < combat->events().size(); ++i) {
        const auto& e = combat->events()[i];
        if (e.kind == SimEvent::Kind::Footprint && e.actor == shifter_id) sides.push_back(e.rules.a);
    }
    REQUIRE_FALSE(sides.empty());
    CHECK(sides.back() == 2);
}

TEST_CASE("a size shift is emitted when the spell starts and ends before the flush") {
    Fight f({{"test.character.enlarge_caster", 2, 2, "party"}, {"test.monster.medium", 6, 6, "party"},
             {"test.monster.tiny", 20, 20, "monsters"}},
            {{7, 6}, {7, 7}});
    f.advance_to(f.id(0));
    auto& state = CombatTestAccess::state(*f.c);
    REQUIRE(state.hooks.size_place);
    const rules5e::SizePlace grown = state.hooks.size_place(state, f.id(1), Size::Large, false);
    REQUIRE(grown.placed);
    REQUIRE(grown.moved);
    f.who(1).size = Size::Large;
    const rules5e::SizePlace back = state.hooks.size_place(state, f.id(1), Size::Medium, true);
    REQUIRE(back.placed);
    f.who(1).size = Size::Medium;
    f.who(1).size_steps = 0;
    Command end;
    end.request = {f.id(0), ActionKind::EndTurn};
    REQUIRE(f.settle(f.c->submit(end)).ok);
    int moves = 0;
    for (const auto& e : f.c->events())
        if (e.kind == SimEvent::Kind::TileMoved && e.actor == f.id(1)) ++moves;
    CHECK(moves >= 1);
}

TEST_CASE("ending enlarge while shapechanged returns the current form natural size") {
    ShapeFight f;
    f.cast(1);
    REQUIRE(f.who().size == Size::Large);
    REQUIRE(f.who().size_steps == 1);
    REQUIRE(f.c->footprint_size(f.id(1)) == 2);
    f.shape("hybrid");
    REQUIRE(f.who().size == Size::Huge);
    REQUIRE(f.who().size_base == Size::Large);
    f.end_spell();
    CHECK(f.who().size == Size::Large);
    CHECK(f.who().size_steps == 0);
    CHECK(f.c->footprint_size(f.id(1)) == 2);
    CHECK(f.who().form == rules5e::FormKind::Shapechanger);
}
