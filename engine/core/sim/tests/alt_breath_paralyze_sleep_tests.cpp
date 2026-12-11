// Silver Paralyzing Breath and brass Sleep Breath: cone save_effects that share the damage breath's recharge.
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
using rules5e::Condition;
using rules5e::EventKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;

struct Age {
    const char* id;
    const char* leader;     // damage breath action id
    const char* follower;   // paralyzing_breath or sleep_breath
    int cone_ft;
    int dc;
    int rounds;             // 1 minute = 10, 5 minutes = 50, 10 minutes = 100
    int footprint;          // medium 1, large 2, huge 3, gargantuan 4
    bool sleep;             // false = paralyzed
};

const Age kAges[] = {
    {"srd51.monster.silver_dragon_wyrmling", "cold_breath", "paralyzing_breath", 15, 13, 10, 1, false},
    {"srd51.monster.young_silver_dragon", "cold_breath", "paralyzing_breath", 30, 17, 10, 2, false},
    {"srd51.monster.adult_silver_dragon", "cold_breath", "paralyzing_breath", 60, 20, 10, 3, false},
    {"srd51.monster.ancient_silver_dragon", "cold_breath", "paralyzing_breath", 90, 24, 10, 4, false},
    {"srd51.monster.brass_dragon_wyrmling", "fire_breath", "sleep_breath", 15, 11, 10, 1, true},
    {"srd51.monster.young_brass_dragon", "fire_breath", "sleep_breath", 30, 14, 50, 2, true},
    {"srd51.monster.adult_brass_dragon", "fire_breath", "sleep_breath", 60, 18, 100, 3, true},
    {"srd51.monster.ancient_brass_dragon", "fire_breath", "sleep_breath", 90, 21, 100, 4, true},
};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json person(const char* id, int con, bool magic_resistance) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    m["hit_points"]["average"] = 40;
    m["armor_class"]["value"] = 10;
    m["abilities"]["con"] = con;
    m["abilities"]["str"] = 10;
    m["abilities"]["dex"] = 10;
    m.erase("behavior");
    m.erase("bonus_actions");
    if (magic_resistance) {
        m["traits"] = Json::array({{{"id", "magic_resistance"}, {"name", "Magic Resistance"},
                                    {"description", "Advantage on saves against magic."},
                                    {"effect", {{"kind", "save_advantage"}, {"magical", true}}}}});
    }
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
    REQUIRE_FALSE(l.add(person("t.alt.sleeper", 18, false), "monster"));
    REQUIRE_FALSE(l.add(person("t.alt.waker", 30, false), "monster"));
    REQUIRE_FALSE(l.add(person("t.alt.resist", 10, true), "monster"));
    REQUIRE_FALSE(l.add(person("t.alt.plain", 10, false), "monster"));
    return l;
}

const rules5e::SpellDef* spell_of(const ContentLibrary& lib, const char* arch, const char* act) {
    return lib.spells()->find(rules5e::spell_id_of(std::string(arch) + "#" + act));
}

Condition held(const Age& age) { return age.sleep ? Condition::Unconscious : Condition::Paralyzed; }

// Dragon anchored at (8, 8). Two tiles just east of the footprint, both inside a cone of at least 15 ft.
void places(const Age& age, int& sx, int& sy, int& wx, int& wy, int& ax, int& ay) {
    sx = 8 + age.footprint;
    sy = 8;
    wx = sx + 1;
    wy = 8;
    ax = wx;
    ay = 8;
}
}  // namespace

TEST_CASE("alt breath: silver and brass compile a second cone that shares the damage breath") {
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
        CHECK(alt->save_ability == rules5e::Ability::Con);
        CHECK(alt->fixed_dc == age.dc);
        CHECK(alt->is_spell == false);
        CHECK_FALSE(alt->magical);
        CHECK(alt->applies_condition);
        CHECK(alt->condition == held(age));
        CHECK(alt->expiry == uint8_t(rules5e::Expiry::Rounds));
        CHECK(alt->duration_rounds == age.rounds);
        CHECK(alt->usage_kind == 1);
        CHECK(alt->recharge_min == 5);
        CHECK(alt->usage_key == lead->id);
        CHECK(lead->usage_key == 0);
        CHECK(alt->repeat_save_follows_magical);
        CHECK_FALSE(lead->repeat_save_follows_magical);
        if (age.sleep) {
            CHECK(alt->repeat_save == rules5e::RepeatSave::None);
            CHECK((alt->ends_on & rules5e::kEndsOnDamage) != 0);
        } else {
            CHECK(alt->repeat_save == rules5e::RepeatSave::EndOfTurn);
            CHECK((alt->ends_on & rules5e::kEndsOnDamage) == 0);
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

TEST_CASE("alt breath: fail applies the condition, success applies nothing, and the cone holds the aim tile") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        int sx, sy, wx, wy, ax, ay;
        places(age, sx, sy, wx, wy, ax, ay);
        const auto* alt = spell_of(lib, age.id, age.follower);
        REQUIRE(alt);
        bool saw_fail = false, saw_ok = false;
        for (uint64_t seed = 1; seed < 240 && !(saw_fail && saw_ok); ++seed) {
            auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.sleeper", sx, sy, "foes"}, {"t.alt.waker", wx, wy, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, sleeper = ch.spawns[1].stable_id;
            std::string err;
            auto ids = c->area_targets(dragon, *alt, Vec2i{ax, ay}, &err);
            REQUIRE_MESSAGE(err.empty(), err);
            CHECK(std::find(ids.begin(), ids.end(), sleeper) != ids.end());
            to_actor(*c, dragon);
            Command cast;
            cast.aim = true;
            cast.to = {ax, ay};
            cast.request = {dragon, ActionKind::CastSpell};
            cast.request.spell_id = alt->id;
            const std::size_t ev0 = c->events().size();
            auto used = go(*c, cast);
            REQUIRE_MESSAGE(used.ok, used.error);
            REQUIRE(c->log().back().to);
            CHECK(*c->log().back().to == Vec2i{ax, ay});
            bool action = false;
            bool saved = false;
            bool rolled = false;
            for (std::size_t i = ev0; i < c->events().size(); ++i) {
                const auto& e = c->events()[i];
                if (e.kind != SimEvent::Kind::Rules) continue;
                if (e.rules.kind == EventKind::ActionUsed && e.rules.actor == dragon) {
                    action = true;
                    CHECK(e.rules.a == int32_t(alt->id));
                    CHECK(e.rules.b == 0);
                    CHECK(e.rules.c == 1);
                }
                if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == sleeper) {
                    rolled = true;
                    saved = (e.rules.c & 1) != 0;
                }
            }
            CHECK(rolled);
            CHECK(action);
            const bool has = rules5e::find(c->state(), sleeper)->has(held(age));
            if (saved) {
                saw_ok = true;
                CHECK_FALSE(has);
            } else {
                saw_fail = true;
                CHECK(has);
                CHECK_FALSE(rules5e::find(c->state(), sleeper)->has(Condition::Prone));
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

TEST_CASE("alt breath: a failed paralyzing save ends on the repeat, and sleep ends on damage or Wake") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        int sx, sy, wx, wy, ax, ay;
        places(age, sx, sy, wx, wy, ax, ay);
        const auto* alt = spell_of(lib, age.id, age.follower);
        REQUIRE(alt);
        bool ended = false;
        for (uint64_t seed = 1; seed < 280 && !ended; ++seed) {
            auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.sleeper", sx, sy, "foes"}, {"t.alt.waker", wx, wy, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, sleeper = ch.spawns[1].stable_id, waker = ch.spawns[2].stable_id;
            to_actor(*c, dragon);
            Command cast;
            cast.aim = true;
            cast.to = {ax, ay};
            cast.request = {dragon, ActionKind::CastSpell};
            cast.request.spell_id = alt->id;
            REQUIRE(go(*c, cast).ok);
            if (!rules5e::find(c->state(), sleeper)->has(held(age))) continue;
            if (age.sleep) {
                if (rules5e::find(c->state(), waker)->has(Condition::Unconscious)) continue;
                to_actor(*c, waker);
                Command wake;
                wake.request = {waker, ActionKind::Attack, sleeper};
                wake.request.special = 5;
                auto woke = go(*c, wake);
                REQUIRE_MESSAGE(woke.ok, woke.error);
                CHECK_FALSE(rules5e::find(c->state(), sleeper)->has(Condition::Unconscious));
                ended = true;
            } else {
                to_actor(*c, sleeper);
                Command end;
                end.request = {sleeper, ActionKind::EndTurn};
                REQUIRE(go(*c, end).ok);
                if (!rules5e::find(c->state(), sleeper)->has(Condition::Paralyzed)) ended = true;
            }
        }
        CHECK(ended);
        if (!age.sleep) continue;
        bool damaged = false;
        for (uint64_t seed = 1; seed < 80 && !damaged; ++seed) {
            // A conscious foe outside the cone keeps the encounter open after the sleeper drops.
            auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.sleeper", sx, sy, "foes"}, {"t.alt.plain", 1, 1, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, sleeper = ch.spawns[1].stable_id;
            to_actor(*c, dragon);
            Command cast;
            cast.aim = true;
            cast.to = {ax, ay};
            cast.request = {dragon, ActionKind::CastSpell};
            cast.request.spell_id = alt->id;
            REQUIRE(go(*c, cast).ok);
            if (!rules5e::find(c->state(), sleeper)->has(Condition::Unconscious)) continue;
            Command end_cast;
            end_cast.request = {dragon, ActionKind::EndTurn};
            auto ended_turn = go(*c, end_cast);
            REQUIRE_MESSAGE(ended_turn.ok, ended_turn.error);
            to_actor(*c, dragon);
            for (int n = 0; n < 8 && rules5e::find(c->state(), sleeper)->has(Condition::Unconscious); ++n) {
                Command bite;
                bite.request = {dragon, ActionKind::Attack, sleeper, 0};
                auto hit = go(*c, bite);
                REQUIRE_MESSAGE(hit.ok, hit.error);
                if (rules5e::find(c->state(), sleeper)->has(Condition::Unconscious)) {
                    Command end;
                    end.request = {dragon, ActionKind::EndTurn};
                    REQUIRE(go(*c, end).ok);
                    to_actor(*c, dragon);
                }
            }
            CHECK_FALSE(rules5e::find(c->state(), sleeper)->has(Condition::Unconscious));
            damaged = true;
        }
        CHECK(damaged);
    }
}

TEST_CASE("alt breath: the built-in AI never picks the second breath") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        int sx, sy, wx, wy, ax, ay;
        places(age, sx, sy, wx, wy, ax, ay);
        (void)wx; (void)wy; (void)ax; (void)ay;
        const auto* alt = spell_of(lib, age.id, age.follower);
        REQUIRE(alt);
        auto ch = arena({{age.id, 8, 8, ""}, {"t.alt.sleeper", sx, sy, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 4);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, sleeper = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        const Command ai = next_command(*c, sleeper);
        if (ai.request.kind == ActionKind::CastSpell) CHECK(ai.request.spell_id != alt->id);
    }
}

TEST_CASE("alt breath: a non-magical paralyzing repeat save does not gain Magic Resistance") {
    auto lib = library();
    const char* id = "srd51.monster.silver_dragon_wyrmling";
    const auto* alt = spell_of(lib, id, "paralyzing_breath");
    REQUIRE(alt);
    auto passes = [&](const char* who) {
        int n = 0, trials = 0;
        for (uint64_t seed = 1; seed < 220; ++seed) {
            auto ch = arena({{id, 8, 8, ""}, {who, 9, 8, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, sleeper = ch.spawns[1].stable_id;
            to_actor(*c, dragon);
            Command cast;
            cast.aim = true;
            cast.to = {9, 8};
            cast.request = {dragon, ActionKind::CastSpell};
            cast.request.spell_id = alt->id;
            REQUIRE(go(*c, cast).ok);
            if (!rules5e::find(c->state(), sleeper)->has(Condition::Paralyzed)) continue;
            REQUIRE_FALSE(c->state().effects.empty());
            bool flagged = false;
            for (const auto& e : c->state().effects)
                if (e.target == sleeper && e.condition == Condition::Paralyzed) {
                    flagged = true;
                    CHECK_FALSE(e.repeat_save_magical);
                }
            CHECK(flagged);
            to_actor(*c, sleeper);
            Command end;
            end.request = {sleeper, ActionKind::EndTurn};
            REQUIRE(go(*c, end).ok);
            ++trials;
            if (!rules5e::find(c->state(), sleeper)->has(Condition::Paralyzed)) ++n;
        }
        CHECK(trials > 40);
        return n;
    };
    const int plain = passes("t.alt.plain");
    const int resist = passes("t.alt.resist");
    // DC 13, Con 10 (+0): about 40% either way. Advantage would lift the resist count well above plain.
    CHECK(resist < plain + 12);
}
