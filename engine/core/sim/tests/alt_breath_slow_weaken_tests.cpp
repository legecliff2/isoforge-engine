// Copper Slowing Breath and gold Weakening Breath: cone save_effects that share the damage breath's recharge.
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
using rules5e::ActionKind;
using rules5e::AreaShape;
using rules5e::EventKind;
using rules5e::ModStat;
using rules5e::RollMode;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

struct Age {
    const char* id;
    const char* leader;
    const char* follower;
    int cone_ft;
    int dc;
    rules5e::Ability save;
    int footprint;
    bool slow;   // false = weakening
};

const Age kAges[] = {
    {"srd51.monster.copper_dragon_wyrmling", "acid_breath", "slowing_breath", 15, 11, rules5e::Ability::Con, 1, true},
    {"srd51.monster.young_copper_dragon", "acid_breath", "slowing_breath", 30, 14, rules5e::Ability::Con, 2, true},
    {"srd51.monster.adult_copper_dragon", "acid_breath", "slowing_breath", 60, 18, rules5e::Ability::Con, 3, true},
    {"srd51.monster.ancient_copper_dragon", "acid_breath", "slowing_breath", 90, 22, rules5e::Ability::Con, 4, true},
    {"srd51.monster.gold_dragon_wyrmling", "fire_breath", "weakening_breath", 15, 13, rules5e::Ability::Str, 1, false},
    {"srd51.monster.young_gold_dragon", "fire_breath", "weakening_breath", 30, 17, rules5e::Ability::Str, 2, false},
    {"srd51.monster.adult_gold_dragon", "fire_breath", "weakening_breath", 60, 21, rules5e::Ability::Str, 3, false},
    {"srd51.monster.ancient_gold_dragon", "fire_breath", "weakening_breath", 90, 24, rules5e::Ability::Str, 4, false},
};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json person(const char* id, int str, int dex, int con, bool magic_resistance) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    m["hit_points"]["average"] = 80;
    m["armor_class"]["value"] = 10;
    m["abilities"]["str"] = str;
    m["abilities"]["dex"] = dex;
    m["abilities"]["con"] = con;
    m["speed"]["fly"] = 60;
    m["actions"][0]["ability"] = "str";
    m["actions"][0]["to_hit"] = 4;
    m["actions"][1]["ability"] = "dex";
    m["actions"][1]["to_hit"] = 4;
    m.erase("behavior");
    m.erase("bonus_actions");
    if (magic_resistance) {
        m["traits"].push_back({{"id", "magic_resistance"}, {"name", "Magic Resistance"},
                               {"description", "Advantage on saves against magic."},
                               {"effect", {{"kind", "save_advantage"}, {"magical", true}}}});
    }
    return m;
}

Json saver() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = "t.alt.saver";
    m["hit_points"]["average"] = 40;
    m.erase("behavior");
    auto puff = [](const char* id, const char* ability) {
        return Json{{"id", id}, {"name", id}, {"kind", "save_effect"},
                    {"save", {{"ability", ability}, {"dc", 11}}}, {"range_ft", 30},
                    {"damage", Json::array({{{"dice", "1d4"}, {"type", "bludgeoning"}}})},
                    {"on_success", "none"}};
    };
    m["actions"] = Json::array({puff("str_puff", "str"), puff("dex_puff", "dex")});
    return m;
}

struct Spawn { std::string archetype; int x, y; std::string team; };
world::Chunk arena(const std::vector<Spawn>& spawns) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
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

void to_actor(Combat& c, rules5e::CombatantId id) {
    for (int i = 0; i < 48 && (rules5e::current_actor(c.state()) != id || c.state().legendary_window.x != 0) &&
         !c.state().ended;
         ++i) {
        if (c.state().legendary_window.x != 0) {
            Command pass;
            pass.request = {c.state().legendary_window.candidate, ActionKind::LegendaryAction};
            REQUIRE(go(c, pass).ok);
        } else {
            Command e;
            e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
            REQUIRE(go(c, e).ok);
        }
    }
    REQUIRE(c.state().legendary_window.x == 0);
    REQUIRE(rules5e::current_actor(c.state()) == id);
}

ContentLibrary library() {
    ContentLibrary l;
    REQUIRE(l.load(sample_set()).empty());
    REQUIRE_FALSE(l.add(person("t.alt.target", 10, 10, 10, false), "monster"));
    // High Str and Con so a DC 24 breath can still succeed. The printed DC is unchanged.
    REQUIRE_FALSE(l.add(person("t.alt.sturdy", 20, 10, 20, false), "monster"));
    REQUIRE_FALSE(l.add(person("t.alt.resist", 10, 10, 10, true), "monster"));
    REQUIRE_FALSE(l.add(person("t.alt.bait", 10, 10, 10, false), "monster"));
    REQUIRE_FALSE(l.add(saver(), "monster"));
    return l;
}

const rules5e::SpellDef* spell_of(const ContentLibrary& lib, const char* arch, const char* act) {
    return lib.spells()->find(rules5e::spell_id_of(std::string(arch) + "#" + act));
}

void places(const Age& age, int& sx, int& sy, int& ax, int& ay) {
    sx = 8 + age.footprint;
    sy = 8;
    ax = sx + 1;
    ay = 8;
}

bool slowed_marker(const rules5e::EncounterState& s, rules5e::CombatantId id) {
    for (const auto& m : s.modifiers)
        if (m.target == id && m.spec.stat == ModStat::Slow) return true;
    return false;
}

int count_mods(const rules5e::EncounterState& s, rules5e::CombatantId id) {
    int n = 0;
    for (const auto& m : s.modifiers) n += m.target == id;
    return n;
}

Command cast_at(rules5e::CombatantId dragon, uint32_t spell, Vec2i aim) {
    Command cast;
    cast.aim = true;
    cast.to = aim;
    cast.request = {dragon, ActionKind::CastSpell};
    cast.request.spell_id = spell;
    return cast;
}
}  // namespace

TEST_CASE("alt breath: copper and gold compile a second cone that shares the damage breath") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        const auto* arch = lib.find(age.id);
        REQUIRE(arch);
        const auto* lead = spell_of(lib, age.id, age.leader);
        const auto* alt = spell_of(lib, age.id, age.follower);
        REQUIRE(lead);
        REQUIRE(alt);
        CHECK(alt->id == rules5e::spell_id_of(std::string(age.id) + "#" + age.follower));
        CHECK(lead->id != alt->id);
        CHECK(alt->area == AreaShape::Cone);
        CHECK(alt->area_size_ft == age.cone_ft);
        CHECK(alt->save_ability == age.save);
        CHECK(alt->fixed_dc == age.dc);
        CHECK(alt->is_spell == false);
        CHECK_FALSE(alt->magical);
        CHECK_FALSE(alt->applies_condition);
        CHECK(alt->usage_kind == 1);
        CHECK(alt->recharge_min == 5);
        CHECK(alt->usage_key == lead->id);
        CHECK(lead->usage_key == 0);
        CHECK(alt->repeat_save_follows_magical);
        int slow_n = 0, speed_n = 0, atk_n = 0, chk_n = 0, sav_n = 0, ac_n = 0;
        for (const auto& ex : alt->extra_effects) {
            REQUIRE(ex.kind == rules5e::SpellEffectKind::ApplyModifier);
            CHECK(ex.affected_only);
            CHECK(ex.modifier.expiry == uint8_t(rules5e::Expiry::Rounds));
            CHECK(ex.modifier.rounds == 10);
            CHECK_FALSE(ex.modifier.concentration);
            if (ex.modifier.stat == ModStat::Slow) {
                ++slow_n;
                CHECK(ex.modifier.repeat_save == 1);
                CHECK(ex.modifier.repeat_ability == age.save);
            } else if (ex.modifier.stat == ModStat::Speed) {
                ++speed_n;
                CHECK(ex.modifier.speed_num == 1);
                CHECK(ex.modifier.speed_den == 2);
                CHECK(ex.modifier.repeat_save == 0);
            } else if (ex.modifier.stat == ModStat::AttackRoll) {
                ++atk_n;
                CHECK(ex.modifier.mode == RollMode::Disadvantage);
                CHECK(ex.modifier.scope_ability == 1);
                CHECK(ex.modifier.repeat_save == 1);
                CHECK(ex.modifier.repeat_ability == age.save);
            } else if (ex.modifier.stat == ModStat::AbilityCheck) {
                ++chk_n;
                CHECK(ex.modifier.mode == RollMode::Disadvantage);
                CHECK(ex.modifier.has_ability);
                CHECK(ex.modifier.ability == rules5e::Ability::Str);
            } else if (ex.modifier.stat == ModStat::Save) {
                ++sav_n;
                CHECK(ex.modifier.mode == RollMode::Disadvantage);
                CHECK(ex.modifier.has_ability);
                CHECK(ex.modifier.ability == rules5e::Ability::Str);
            } else if (ex.modifier.stat == ModStat::Ac) {
                ++ac_n;
            }
        }
        CHECK(ac_n == 0);
        if (age.slow) {
            CHECK(slow_n == 1);
            CHECK(speed_n == 1);
            CHECK(atk_n == 0);
        } else {
            CHECK(slow_n == 0);
            CHECK(atk_n == 1);
            CHECK(chk_n == 1);
            CHECK(sav_n == 1);
        }
        const Archetype::SaveAction* sa = nullptr;
        for (const auto& row : arch->save_actions)
            if (row.id == age.follower) sa = &row;
        REQUIRE(sa);
        CHECK(sa->recharge_follower);
        CHECK(sa->usage_key == lead->id);
        CHECK(sa->spell_id == alt->id);
    }
}

TEST_CASE("alt breath: fail applies the rows, success applies nothing, and the cone holds the aim tile") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        int sx, sy, ax, ay;
        places(age, sx, sy, ax, ay);
        const auto* alt = spell_of(lib, age.id, age.follower);
        REQUIRE(alt);
        bool saw_fail = false, saw_ok = false;
        for (uint64_t seed = 1; seed < 400 && !(saw_fail && saw_ok); ++seed) {
            auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.sturdy", sx, sy, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
            std::string err;
            auto ids = c->area_targets(dragon, *alt, Vec2i{ax, ay}, &err);
            REQUIRE_MESSAGE(err.empty(), err);
            CHECK(std::find(ids.begin(), ids.end(), target) != ids.end());
            to_actor(*c, dragon);
            const std::size_t ev0 = c->events().size();
            auto used = go(*c, cast_at(dragon, alt->id, {ax, ay}));
            REQUIRE_MESSAGE(used.ok, used.error);
            REQUIRE(c->log().back().to);
            CHECK(*c->log().back().to == Vec2i{ax, ay});
            bool action = false, saved = false, rolled = false;
            for (std::size_t i = ev0; i < c->events().size(); ++i) {
                const auto& e = c->events()[i];
                if (e.kind != SimEvent::Kind::Rules) continue;
                if (e.rules.kind == EventKind::ActionUsed && e.rules.actor == dragon) {
                    action = true;
                    CHECK(e.rules.a == int32_t(alt->id));
                    CHECK(e.rules.b == 0);
                    CHECK(e.rules.c == 1);
                }
                if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == target) {
                    rolled = true;
                    saved = (e.rules.c & 1) != 0;
                    CHECK(e.rules.target == rules5e::CombatantId(age.save));
                }
            }
            CHECK(rolled);
            CHECK(action);
            if (saved) {
                saw_ok = true;
                CHECK(count_mods(c->state(), target) == 0);
            } else {
                saw_fail = true;
                CHECK(count_mods(c->state(), target) == (age.slow ? 2 : 3));
                if (age.slow) CHECK(slowed_marker(c->state(), target));
                for (const auto& m : c->state().modifiers) {
                    if (m.target != target) continue;
                    CHECK(m.timed.kind == rules5e::Expiry::Rounds);
                    CHECK(m.timed.rounds_left == 10);
                    if (m.spec.repeat_save) CHECK(m.spec.repeat_dc == age.dc);
                    const auto* src = c->spell_def(m.spec.source);
                    REQUIRE(src);
                    CHECK_FALSE(src->is_spell);
                }
                const auto* lead = spell_of(lib, age.id, age.leader);
                REQUIRE(rules5e::find_action_use(c->state(), dragon, lead->id));
                CHECK(rules5e::find_action_use(c->state(), dragon, lead->id)->expended);
                CHECK(rules5e::find_action_use(c->state(), dragon, alt->id) == nullptr);
            }
        }
        CHECK(saw_fail);
        CHECK(saw_ok);
    }
}

TEST_CASE("alt breath: slowing halves walk and fly speed") {
    auto lib = library();
    const Age& age = kAges[0];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    bool saw = false;
    for (uint64_t seed = 1; seed < 80 && !saw; ++seed) {
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
        if (!slowed_marker(c->state(), target)) continue;
        const auto* who = rules5e::find(c->state(), target);
        REQUIRE(who);
        CHECK(rules5e::modified_speed(c->state(), *who) == 15);
        CHECK(rules5e::mode_speed(c->state(), *who, 1) == 30);
        to_actor(*c, target);
        CHECK(c->state().budget.movement_ft == 15);
        saw = true;
    }
    CHECK(saw);
}

TEST_CASE("alt breath: slowing allows one attack, then refuses another") {
    auto lib = library();
    const Age& age = kAges[0];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    bool saw = false;
    for (uint64_t seed = 1; seed < 80 && !saw; ++seed) {
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
        if (!slowed_marker(c->state(), target)) continue;
        to_actor(*c, target);
        Command atk;
        atk.request = {target, ActionKind::Attack, dragon, 0};
        auto first = go(*c, atk);
        REQUIRE_MESSAGE(first.ok, first.error);
        CHECK(c->state().budget.slow_attacked);
        auto second = c->submit(atk);
        CHECK_FALSE(second.ok);
        CHECK(second.error == "slowed: one attack per turn");
        saw = true;
    }
    CHECK(saw);
}

TEST_CASE("alt breath: slowing allows an action or a bonus action, not both") {
    auto lib = library();
    const Age& age = kAges[0];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    bool saw_action = false, saw_bonus = false;
    for (uint64_t seed = 1; seed < 80 && !(saw_action && saw_bonus); ++seed) {
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
        if (!slowed_marker(c->state(), target)) continue;
        to_actor(*c, target);
        if (!saw_action) {
            Command atk;
            atk.request = {target, ActionKind::Attack, dragon, 0};
            REQUIRE(go(*c, atk).ok);
            Command bonus;
            bonus.request = {target, ActionKind::Disengage};
            bonus.request.as_bonus_action = true;
            auto denied = c->submit(bonus);
            CHECK_FALSE(denied.ok);
            // The action was spent, so Slow cleared the bonus too. spend_action reports that as no action left.
            CHECK_FALSE(c->state().budget.bonus_action);
            saw_action = true;
            continue;
        }
        Command bonus;
        bonus.request = {target, ActionKind::Disengage};
        bonus.request.as_bonus_action = true;
        auto took = go(*c, bonus);
        REQUIRE_MESSAGE(took.ok, took.error);
        CHECK_FALSE(c->state().budget.action);
        Command atk;
        atk.request = {target, ActionKind::Attack, dragon, 0};
        auto denied = c->submit(atk);
        CHECK_FALSE(denied.ok);
        CHECK(denied.error == "no action available");
        saw_bonus = true;
    }
    CHECK(saw_action);
    CHECK(saw_bonus);
}

TEST_CASE("alt breath: a slowed creature is not offered an opportunity attack") {
    auto lib = library();
    const Age& age = kAges[0];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    {   // the same step offers the attack when the creature is not slowed
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}, {"t.alt.bait", 10, 9, ""}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 3);
        REQUIRE(c);
        const auto target = ch.spawns[1].stable_id, bait = ch.spawns[2].stable_id;
        to_actor(*c, bait);
        Command step;
        step.kind = CommandKind::Step;
        step.to = {10, 10};
        auto r = c->submit(step);
        REQUIRE_MESSAGE(r.ok, r.error);
        CHECK(r.status == StepStatus::NeedsDecision);
        REQUIRE(r.needs);
        CHECK(r.needs->reactor == target);
        CHECK(r.needs->trigger == rules5e::ReactionTrigger::LeavingReach);
    }
    bool saw = false;
    for (uint64_t seed = 1; seed < 80 && !saw; ++seed) {
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}, {"t.alt.bait", 10, 9, ""}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id, bait = ch.spawns[2].stable_id;
        to_actor(*c, dragon);
        REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
        if (!slowed_marker(c->state(), target)) continue;
        to_actor(*c, bait);
        Command step;
        step.kind = CommandKind::Step;
        step.to = {10, 10};
        auto r = c->submit(step);
        REQUIRE_MESSAGE(r.ok, r.error);
        const bool asked = r.status == StepStatus::NeedsDecision && r.needs && r.needs->reactor == target;
        CHECK_FALSE(asked);
        saw = true;
    }
    CHECK(saw);
}

TEST_CASE("alt breath: the slowing repeat save ends every row of that breath") {
    auto lib = library();
    const Age& age = kAges[0];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    bool ended = false, held = false;
    for (uint64_t seed = 1; seed < 160 && !(ended && held); ++seed) {
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
        if (!slowed_marker(c->state(), target)) continue;
        to_actor(*c, target);
        const std::size_t ev0 = c->events().size();
        Command end;
        end.request = {target, ActionKind::EndTurn};
        REQUIRE(go(*c, end).ok);
        bool repeat = false;
        for (std::size_t i = ev0; i < c->events().size(); ++i) {
            const auto& e = c->events()[i];
            if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::SavingThrowRolled) continue;
            if (e.rules.actor != target) continue;
            repeat = true;
            CHECK(e.rules.target == rules5e::CombatantId(rules5e::Ability::Con));
            if ((e.rules.c & 1) != 0) {
                ended = true;
                CHECK(count_mods(c->state(), target) == 0);
            } else {
                held = true;
                CHECK(slowed_marker(c->state(), target));
                CHECK(count_mods(c->state(), target) == 2);
            }
        }
        CHECK(repeat);
    }
    CHECK(ended);
    CHECK(held);
}

TEST_CASE("alt breath: weakening disadvantages Strength attacks and checks, not Dexterity") {
    auto lib = library();
    const Age& age = kAges[4];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    auto tally = [&](bool weakened, int attack_index, rules5e::Skill skill, int tx, int ty) {
        int n = 0, trials = 0;
        for (uint64_t seed = 1; seed < 80; ++seed) {
            auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", tx, ty, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
            to_actor(*c, dragon);
            if (weakened) {
                REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
                if (count_mods(c->state(), target) != 3) continue;
                to_actor(*c, target);
            } else {
                to_actor(*c, target);
            }
            const std::size_t ev0 = c->events().size();
            if (attack_index >= 0) {
                Command atk;
                atk.request = {target, ActionKind::Attack, dragon, uint8_t(attack_index)};
                auto hit = go(*c, atk);
                REQUIRE_MESSAGE(hit.ok, hit.error);
                ++trials;
                for (std::size_t i = ev0; i < c->events().size(); ++i) {
                    const auto& e = c->events()[i];
                    if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::AttackResolved &&
                        e.rules.actor == target && (e.rules.c & 1) != 0)
                        ++n;
                }
            } else {
                Command chk;
                chk.request = {target, ActionKind::AbilityCheck};
                chk.request.skill = skill;
                chk.request.dc = 10;
                auto rolled = go(*c, chk);
                REQUIRE_MESSAGE(rolled.ok, rolled.error);
                ++trials;
                for (std::size_t i = ev0; i < c->events().size(); ++i) {
                    const auto& e = c->events()[i];
                    if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::CheckRolled &&
                        e.rules.actor == target && (e.rules.c & 1) != 0)
                        ++n;
                }
            }
        }
        CHECK(trials > 40);
        return n;
    };
    // scope_ability: a non-finesse melee attack is Strength; a ranged attack is Dexterity.
    // The bow is fired from 10 ft, inside the cone and outside the within-5 ranged penalty.
    const int plain_melee = tally(false, 0, rules5e::Skill::Athletics, sx, sy);
    const int weak_melee = tally(true, 0, rules5e::Skill::Athletics, sx, sy);
    const int plain_bow = tally(false, 1, rules5e::Skill::Acrobatics, ax, ay);
    const int weak_bow = tally(true, 1, rules5e::Skill::Acrobatics, ax, ay);
    const int str_chk = tally(true, -1, rules5e::Skill::Athletics, sx, sy);
    const int dex_chk = tally(true, -1, rules5e::Skill::Acrobatics, sx, sy);
    CHECK(weak_melee + 8 < plain_melee);
    CHECK(weak_bow + 6 > plain_bow - 6);
    CHECK(str_chk + 8 < dex_chk);
}

TEST_CASE("alt breath: weakening disadvantages Strength saves, not Dexterity saves") {
    auto lib = library();
    const Age& age = kAges[4];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    const auto* str_puff = spell_of(lib, "t.alt.saver", "str_puff");
    const auto* dex_puff = spell_of(lib, "t.alt.saver", "dex_puff");
    REQUIRE(str_puff);
    REQUIRE(dex_puff);
    auto passes = [&](bool str) {
        int n = 0, trials = 0;
        const auto* puff = str ? str_puff : dex_puff;
        for (uint64_t seed = 1; seed < 90; ++seed) {
            auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}, {"t.alt.saver", sx, sy + 4, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id, who = ch.spawns[2].stable_id;
            to_actor(*c, dragon);
            REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
            if (count_mods(c->state(), target) != 3) continue;
            to_actor(*c, who);
            Command cast;
            cast.request = {who, ActionKind::CastSpell, target};
            cast.request.spell_id = puff->id;
            const std::size_t ev0 = c->events().size();
            auto used = go(*c, cast);
            REQUIRE_MESSAGE(used.ok, used.error);
            ++trials;
            for (std::size_t i = ev0; i < c->events().size(); ++i) {
                const auto& e = c->events()[i];
                if (e.kind == SimEvent::Kind::Rules && e.rules.kind == EventKind::SavingThrowRolled &&
                    e.rules.actor == target && (e.rules.c & 1) != 0)
                    ++n;
            }
        }
        CHECK(trials > 40);
        return n;
    };
    const int str_ok = passes(true);
    const int dex_ok = passes(false);
    CHECK(str_ok + 8 < dex_ok);
}

TEST_CASE("alt breath: the weakening repeat save ends the Strength rows") {
    auto lib = library();
    const Age& age = kAges[4];
    int sx, sy, ax, ay;
    places(age, sx, sy, ax, ay);
    const auto* alt = spell_of(lib, age.id, age.follower);
    bool ended = false;
    for (uint64_t seed = 1; seed < 200 && !ended; ++seed) {
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, seed);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
        if (count_mods(c->state(), target) != 3) continue;
        to_actor(*c, target);
        Command end;
        end.request = {target, ActionKind::EndTurn};
        REQUIRE(go(*c, end).ok);
        if (count_mods(c->state(), target) == 0) ended = true;
    }
    CHECK(ended);
}

TEST_CASE("alt breath: the built-in AI never picks the second breath") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        int sx, sy, ax, ay;
        places(age, sx, sy, ax, ay);
        (void)ax; (void)ay;
        const auto* alt = spell_of(lib, age.id, age.follower);
        REQUIRE(alt);
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.target", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 4);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        const Command ai = next_command(*c, target);
        if (ai.request.kind == ActionKind::CastSpell) CHECK(ai.request.spell_id != alt->id);
    }
}

TEST_CASE("alt breath: a non-magical slowing or weakening repeat save does not gain Magic Resistance") {
    auto lib = library();
    for (const Age& age : {kAges[0], kAges[4]}) {
        INFO(age.id);
        int sx, sy, ax, ay;
        places(age, sx, sy, ax, ay);
        const auto* alt = spell_of(lib, age.id, age.follower);
        auto passes = [&](const char* who) {
            int n = 0, trials = 0;
            for (uint64_t seed = 1; seed < 180; ++seed) {
                auto ch = arena({{age.id, 8, 8, ""}, {who, sx, sy, "foes"}});
                ecs::Registry reg;
                auto c = Combat::create(reg, ch, lib, seed);
                REQUIRE(c);
                const auto dragon = ch.spawns[0].stable_id, target = ch.spawns[1].stable_id;
                to_actor(*c, dragon);
                REQUIRE(go(*c, cast_at(dragon, alt->id, {ax, ay})).ok);
                if (count_mods(c->state(), target) == 0) continue;
                to_actor(*c, target);
                Command end;
                end.request = {target, ActionKind::EndTurn};
                REQUIRE(go(*c, end).ok);
                ++trials;
                if (count_mods(c->state(), target) == 0) ++n;
            }
            CHECK(trials > 40);
            return n;
        };
        const int plain = passes("t.alt.target");
        const int resist = passes("t.alt.resist");
        CHECK(resist < plain + 12);
    }
}

TEST_CASE("slow and weaken: loader rejects monster@4/5/6, a non-save, and a mixed effect") {
    auto base = [](const char* schema) {
        Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
        m["$schema"] = schema;
        m["id"] = "t.alt.gate";
        m["hit_points"]["average"] = 40;
        return m;
    };
    Json breath = {{"kind", "save_effect"}, {"id", "slowing_breath"}, {"name", "Slowing Breath"},
                   {"save", {{"ability", "con"}, {"dc", 11}}}, {"origin", "self"},
                   {"area", {{"shape", "cone"}, {"size_ft", 15}}}, {"slow", true},
                   {"usage", {{"kind", "recharge"}, {"min", 5}}}};
    auto add = [&](Json m) {
        ContentLibrary lib;
        return lib.add(std::move(m), "monster");
    };
    for (const char* schema : {"monster@4", "monster@5", "monster@6"}) {
        INFO(schema);
        Json m = base(schema);
        m["actions"].push_back(breath);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("slow needs a monster@7 file") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json special = {{"id", "preen"}, {"name", "Preen"}, {"kind", "special"}, {"description", "x"}, {"weaken", true}};
        m["actions"].push_back(special);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("weaken is a save_effect key") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = breath;
        act["slow"] = false;
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("slow must be true") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = breath;
        act["id"] = "weakening_breath";
        act.erase("slow");
        act["weaken"] = true;
        act["damage"] = Json::array({{{"dice", "1d4"}, {"type", "fire"}}});
        act["on_success"] = "none";
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("weaken takes no damage") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        m["actions"].push_back(breath);
        auto err = add(std::move(m));
        CHECK_FALSE(err);
    }
}
