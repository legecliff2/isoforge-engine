// Bronze Repulsion Breath: a cone save_effect that shares lightning_breath's recharge and pushes
// on a failed Strength save. The push is the existing ForcedMove walk (8 directions, stops at
// walls and creatures). No new event, action kind, or hash tag.
#include <doctest/doctest.h>

#include <fstream>
#include <string>
#include <vector>

#include "sample_set.hpp"
#include "sim/driver.hpp"
#include "sim/events.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::AreaShape;
using rules5e::EventKind;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
constexpr int kAnchorX = 6;
constexpr int kAnchorY = 14;

struct Age {
    const char* id;
    int push_ft;
    int dc;
};

const Age kAges[] = {
    {"srd51.monster.bronze_dragon_wyrmling", 30, 12},
    {"srd51.monster.young_bronze_dragon", 40, 15},
    {"srd51.monster.adult_bronze_dragon", 60, 19},
    {"srd51.monster.ancient_bronze_dragon", 60, 23},
};

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}

Json person(const char* id, int str) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = id;
    m["hit_points"]["average"] = 80;
    m["armor_class"]["value"] = 10;
    m["abilities"]["str"] = str;
    m["abilities"]["dex"] = 10;
    m["abilities"]["con"] = 10;
    m.erase("behavior");
    m.erase("bonus_actions");
    return m;
}

struct Spawn {
    std::string archetype;
    int x, y;
    std::string team;
};

world::Chunk arena(const std::vector<Spawn>& spawns, std::vector<Vec2i> walls = {}) {
    world::Chunk c{};
    c.coord = {5, 5, 0};
    c.origin = world::Chunk::Origin::Handcrafted;
    c.palette = {"", "floor"};
    for (auto& cell : c.layers[0]) cell.tile = 1;
    for (Vec2i w : walls) c.layers[0][std::size_t(w.y * 32 + w.x)].tile = 0;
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
    REQUIRE_FALSE(l.add(person("t.rep.weak", 1), "monster"));
    REQUIRE_FALSE(l.add(person("t.rep.strong", 30), "monster"));
    return l;
}

const rules5e::SpellDef* spell_of(const ContentLibrary& lib, const char* arch, const char* act) {
    return lib.spells()->find(rules5e::spell_id_of(std::string(arch) + "#" + act));
}

int axis_term(int p, int n) { return 2 * p + n; }

Vec2i away_dir(int sx, int sy, int sn, int tx, int ty) {
    const int dx2 = axis_term(tx, 1) - axis_term(sx, sn);
    const int dy2 = axis_term(ty, 1) - axis_term(sy, sn);
    Vec2i d{(dx2 > 0) - (dx2 < 0), (dy2 > 0) - (dy2 < 0)};
    if (d.x == 0 && d.y == 0) d = {1, 0};
    return d;
}

Vec2i stepped(Vec2i from, Vec2i dir, int tiles) { return {from.x + dir.x * tiles, from.y + dir.y * tiles}; }

bool in_bounds(Vec2i t) { return t.x >= 0 && t.y >= 0 && t.x < 32 && t.y < 32; }

// East of the footprint. want_diagonal picks a row whose 8-direction push is diagonal.
// An even footprint has no cardinal away-direction against a medium creature; that call
// falls back to the diagonal the existing walk actually uses.
Vec2i east_tile(int sn, Vec2i* dir_out, bool want_diagonal) {
    const int tx = kAnchorX + sn;
    int any_y = -1;
    Vec2i any_dir{};
    for (int y = 8; y <= 22; ++y) {
        const Vec2i d = away_dir(kAnchorX, kAnchorY, sn, tx, y);
        if (d.x != 1) continue;
        if (!in_bounds(stepped({tx, y}, d, 12)) || !in_bounds(stepped({tx, y}, d, 2))) continue;
        if (any_y < 0) { any_y = y; any_dir = d; }
        if ((d.y != 0) != want_diagonal) continue;
        if (dir_out) *dir_out = d;
        return {tx, y};
    }
    REQUIRE_FALSE(want_diagonal);
    REQUIRE(any_y >= 0);
    if (dir_out) *dir_out = any_dir;
    return {tx, any_y};
}

struct Cast {
    bool ok = false;
    bool saved = false;
    bool saw_action = false;
    bool saw_save = false;
};

Cast breath_at(Combat& c, rules5e::CombatantId dragon, rules5e::CombatantId who, const rules5e::SpellDef* alt, Vec2i aim) {
    to_actor(c, dragon);
    Command cast;
    cast.aim = true;
    cast.to = aim;
    cast.request = {dragon, ActionKind::CastSpell};
    cast.request.spell_id = alt->id;
    const std::size_t ev0 = c.events().size();
    auto used = go(c, cast);
    Cast out;
    if (!used.ok) return out;
    out.ok = true;
    REQUIRE(c.log().back().to);
    CHECK(*c.log().back().to == aim);
    for (std::size_t i = ev0; i < c.events().size(); ++i) {
        const auto& e = c.events()[i];
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::ActionUsed && e.rules.actor == dragon) {
            out.saw_action = true;
            CHECK(e.rules.a == int32_t(alt->id));
            CHECK(e.rules.b == 0);
            CHECK(e.rules.c == 1);
        }
        if (e.rules.kind == EventKind::SavingThrowRolled && e.rules.actor == who) {
            out.saw_save = true;
            out.saved = (e.rules.c & 1) != 0;
        }
    }
    return out;
}

const rules5e::Event* forced_move_of(const Combat& c, rules5e::CombatantId who, std::size_t from) {
    const rules5e::Event* hit = nullptr;
    for (std::size_t i = from; i < c.events().size(); ++i) {
        const auto& e = c.events()[i];
        if (e.kind != SimEvent::Kind::Rules) continue;
        if (e.rules.kind == EventKind::Moved && e.rules.actor == who && (e.rules.c & kMovedForced)) hit = &e.rules;
    }
    return hit;
}
}  // namespace

TEST_CASE("repulsion breath: each age compiles a 30-foot cone that shares lightning_breath") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        const auto* arch = lib.find(age.id);
        REQUIRE(arch);
        const auto* lead = spell_of(lib, age.id, "lightning_breath");
        const auto* alt = spell_of(lib, age.id, "repulsion_breath");
        REQUIRE(lead);
        REQUIRE(alt);
        CHECK(alt->id == rules5e::spell_id_of(std::string(age.id) + "#repulsion_breath"));
        CHECK(lead->id != alt->id);
        CHECK(alt->content_id == std::string(age.id) + "#repulsion_breath");
        CHECK(alt->area == AreaShape::Cone);
        CHECK(alt->area_size_ft == 30);
        CHECK(alt->save_ability == rules5e::Ability::Str);
        CHECK(alt->fixed_dc == age.dc);
        CHECK(alt->is_spell == false);
        CHECK_FALSE(alt->magical);
        CHECK_FALSE(alt->applies_condition);
        CHECK(alt->dice.count == 0);
        CHECK(alt->dice.bonus == 0);
        CHECK(alt->on_save == rules5e::OnSave::None);
        CHECK(alt->usage_kind == 1);
        CHECK(alt->recharge_min == 5);
        CHECK(alt->usage_key == lead->id);
        CHECK(lead->usage_key == 0);
        REQUIRE(alt->extra_effects.size() == 1);
        CHECK(alt->extra_effects[0].kind == rules5e::SpellEffectKind::ForcedMove);
        CHECK(alt->extra_effects[0].affected_only);
        CHECK(alt->extra_effects[0].forced.mode == 1);
        CHECK(alt->extra_effects[0].forced.feet == age.push_ft);
        CHECK_FALSE(alt->extra_effects[0].forced.up_to);
        const Archetype::SaveAction* sa = nullptr;
        for (const auto& row : arch->save_actions)
            if (row.id == "repulsion_breath") sa = &row;
        REQUIRE(sa);
        CHECK(sa->recharge_follower);
        CHECK(sa->usage_key == lead->id);
        CHECK(sa->spell_id == alt->id);
    }
}

TEST_CASE("repulsion breath: a failed save pushes the printed distance, a success does not") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        const auto* arch = lib.find(age.id);
        REQUIRE(arch);
        const auto* alt = spell_of(lib, age.id, "repulsion_breath");
        REQUIRE(alt);
        Vec2i dir{};
        const Vec2i at = east_tile(arch->footprint, &dir, false);
        const int steps = age.push_ft / 5;
        bool saw_fail = false, saw_ok = false;
        for (uint64_t seed = 1; seed < 80 && !saw_fail; ++seed) {
            auto ch = arena({{age.id, kAnchorX, kAnchorY, ""}, {"t.rep.weak", at.x, at.y, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, weak = ch.spawns[1].stable_id;
            std::string err;
            auto ids = c->area_targets(dragon, *alt, at, &err);
            REQUIRE_MESSAGE(err.empty(), err);
            CHECK(std::find(ids.begin(), ids.end(), weak) != ids.end());
            auto preview = c->area_preview(dragon, *alt, at, &err);
            REQUIRE(err.empty());
            CHECK(std::find(preview.begin(), preview.end(), Vec2i{30, at.y}) == preview.end());
            const std::size_t ev0 = c->events().size();
            const Cast cast = breath_at(*c, dragon, weak, alt, at);
            REQUIRE(cast.ok);
            CHECK(cast.saw_action);
            CHECK(cast.saw_save);
            if (cast.saved) continue;
            saw_fail = true;
            CHECK(c->pos(weak) == stepped(at, dir, steps));
            const auto* mv = forced_move_of(*c, weak, ev0);
            REQUIRE(mv);
            CHECK(mv->target == dragon);
            CHECK(mv->a == age.push_ft);
            CHECK(mv->b == 0);
            CHECK(mv->c == kMovedForced);
            CHECK_FALSE(rules5e::find(c->state(), weak)->has(rules5e::Condition::Prone));
        }
        CHECK(saw_fail);
        for (uint64_t seed = 1; seed < 80 && !saw_ok; ++seed) {
            auto ch = arena({{age.id, kAnchorX, kAnchorY, ""}, {"t.rep.strong", at.x, at.y, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, strong = ch.spawns[1].stable_id;
            const Cast cast = breath_at(*c, dragon, strong, alt, at);
            REQUIRE(cast.ok);
            if (!cast.saved) continue;
            saw_ok = true;
            CHECK(c->pos(strong) == at);
            CHECK(forced_move_of(*c, strong, 0) == nullptr);
        }
        CHECK(saw_ok);
    }
}

TEST_CASE("repulsion breath: the push is 8-direction, and it stops at a wall and at a creature") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        const auto* arch = lib.find(age.id);
        REQUIRE(arch);
        const auto* alt = spell_of(lib, age.id, "repulsion_breath");
        REQUIRE(alt);
        Vec2i dir{};
        const Vec2i at = east_tile(arch->footprint, &dir, true);
        CHECK(dir.x != 0);
        CHECK(dir.y != 0);
        const int steps = age.push_ft / 5;
        bool saw_diag = false;
        for (uint64_t seed = 1; seed < 80 && !saw_diag; ++seed) {
            auto ch = arena({{age.id, kAnchorX, kAnchorY, ""}, {"t.rep.weak", at.x, at.y, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, weak = ch.spawns[1].stable_id;
            const Cast cast = breath_at(*c, dragon, weak, alt, at);
            REQUIRE(cast.ok);
            if (cast.saved) continue;
            saw_diag = true;
            CHECK(c->pos(weak) == stepped(at, dir, steps));
        }
        CHECK(saw_diag);

        const Vec2i block = stepped(at, dir, 2);
        bool saw_wall = false;
        for (uint64_t seed = 1; seed < 80 && !saw_wall; ++seed) {
            auto ch = arena({{age.id, kAnchorX, kAnchorY, ""}, {"t.rep.weak", at.x, at.y, "foes"}}, {block});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, weak = ch.spawns[1].stable_id;
            const std::size_t ev0 = c->events().size();
            const Cast cast = breath_at(*c, dragon, weak, alt, at);
            REQUIRE(cast.ok);
            if (cast.saved) continue;
            saw_wall = true;
            CHECK(c->pos(weak) == stepped(at, dir, 1));
            const auto* mv = forced_move_of(*c, weak, ev0);
            REQUIRE(mv);
            CHECK(mv->a == 5);
            CHECK(mv->b == 0);
            CHECK(mv->c == kMovedForced);
            CHECK(mv->target == dragon);
        }
        CHECK(saw_wall);

        bool saw_body = false;
        for (uint64_t seed = 1; seed < 120 && !saw_body; ++seed) {
            auto ch = arena({{age.id, kAnchorX, kAnchorY, ""},
                             {"t.rep.weak", at.x, at.y, "foes"},
                             {"t.rep.strong", block.x, block.y, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, seed);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id, weak = ch.spawns[1].stable_id, strong = ch.spawns[2].stable_id;
            to_actor(*c, dragon);
            Command cast;
            cast.aim = true;
            cast.to = at;
            cast.request = {dragon, ActionKind::CastSpell};
            cast.request.spell_id = alt->id;
            const std::size_t ev0 = c->events().size();
            REQUIRE(go(*c, cast).ok);
            bool weak_saved = true, strong_saved = false, saw_weak = false, saw_strong = false;
            for (std::size_t i = ev0; i < c->events().size(); ++i) {
                const auto& e = c->events()[i];
                if (e.kind != SimEvent::Kind::Rules || e.rules.kind != EventKind::SavingThrowRolled) continue;
                if (e.rules.actor == weak) { saw_weak = true; weak_saved = (e.rules.c & 1) != 0; }
                if (e.rules.actor == strong) { saw_strong = true; strong_saved = (e.rules.c & 1) != 0; }
            }
            if (!saw_weak || !saw_strong || weak_saved || !strong_saved) continue;
            saw_body = true;
            CHECK(c->pos(strong) == block);
            CHECK(c->pos(weak) == stepped(at, dir, 1));
            const auto* mv = forced_move_of(*c, weak, ev0);
            REQUIRE(mv);
            CHECK(mv->a == 5);
            CHECK(mv->b == 0);
            CHECK(mv->c == kMovedForced);
        }
        CHECK(saw_body);
    }
}

TEST_CASE("repulsion breath: either breath spends the one shared recharge, and the AI skips it") {
    auto lib = library();
    for (const Age& age : kAges) {
        INFO(age.id);
        const auto* lead = spell_of(lib, age.id, "lightning_breath");
        const auto* alt = spell_of(lib, age.id, "repulsion_breath");
        REQUIRE(lead);
        REQUIRE(alt);
        const auto* arch = lib.find(age.id);
        REQUIRE(arch);
        Vec2i dir{};
        const Vec2i cone_at = east_tile(arch->footprint, &dir, false);
        // A line starts at the front edge on the cube centre row, so the victim stands on that first tile.
        const int mid_y = kAnchorY + (arch->footprint - 1) / 2;
        const Vec2i line_at{kAnchorX + arch->footprint, mid_y};
        for (const rules5e::SpellDef* which : {lead, alt}) {
            const Vec2i at = which == lead ? line_at : cone_at;
            auto ch = arena({{age.id, kAnchorX, kAnchorY, ""}, {"t.rep.weak", at.x, at.y, "foes"}});
            ecs::Registry reg;
            auto c = Combat::create(reg, ch, lib, 1);
            REQUIRE(c);
            const auto dragon = ch.spawns[0].stable_id;
            to_actor(*c, dragon);
            Command cast;
            cast.aim = true;
            cast.to = at;
            cast.request = {dragon, ActionKind::CastSpell};
            cast.request.spell_id = which->id;
            REQUIRE(go(*c, cast).ok);
            REQUIRE(rules5e::find_action_use(c->state(), dragon, lead->id));
            CHECK(rules5e::find_action_use(c->state(), dragon, lead->id)->expended);
            CHECK(rules5e::find_action_use(c->state(), dragon, alt->id) == nullptr);
        }
        auto ch = arena({{age.id, kAnchorX, kAnchorY, ""}, {"t.rep.weak", cone_at.x, cone_at.y, "foes"}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, lib, 4);
        REQUIRE(c);
        const auto dragon = ch.spawns[0].stable_id, weak = ch.spawns[1].stable_id;
        to_actor(*c, dragon);
        const Command ai = next_command(*c, weak);
        CHECK(ai.request.spell_id != alt->id);
    }
}

TEST_CASE("ends_on_damage: loader rejects a non-save, a false, a conditionless save, and monster@4/5/6") {
    auto base = [](const char* schema) {
        Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
        m["$schema"] = schema;
        m["id"] = "t.ends";
        m["hit_points"]["average"] = 40;
        return m;
    };
    Json tracked = {{"kind", "save_effect"}, {"id", "sleep_breath"}, {"name", "Sleep Breath"},
                    {"save", {{"ability", "con"}, {"dc", 11}}}, {"range_ft", 15},
                    {"apply", Json::array({{{"condition", "unconscious"}, {"duration", {{"kind", "rounds"}, {"n", 10}}}}})},
                    {"ends_on_damage", true}};
    auto add = [&](Json m) {
        ContentLibrary lib;
        return lib.add(std::move(m), "monster");
    };
    {
        Json m = base("monster@7");
        Json bite = m["actions"][0];
        bite["ends_on_damage"] = true;
        m["actions"].push_back(bite);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("ends_on_damage is a save_effect key") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = tracked;
        act["ends_on_damage"] = false;
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("ends_on_damage must be true") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = {{"kind", "save_effect"}, {"id", "puff"}, {"name", "Puff"},
                    {"save", {{"ability", "dex"}, {"dc", 12}}}, {"range_ft", 15},
                    {"damage", Json::array({{{"dice", "1d4"}, {"type", "fire"}}})}, {"on_success", "half"},
                    {"ends_on_damage", true}};
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("ends_on_damage needs a tracked primary condition") != std::string::npos);
    }
    for (const char* schema : {"monster@4", "monster@5", "monster@6"}) {
        INFO(schema);
        Json m = base(schema);
        m["actions"].push_back(tracked);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("ends_on_damage needs a monster@7 file") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = tracked;
        act["id"] = "shove";
        act["name"] = "Shove";
        act.erase("apply");
        act.erase("ends_on_damage");
        act["forced_move"] = {{"feet", 65}};
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("feet must be 5..60") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json special = {{"id", "preen"}, {"name", "Preen"}, {"kind", "special"}, {"description", "x"},
                        {"forced_move", {{"feet", 30}}}};
        m["actions"].push_back(special);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("forced_move is a save_effect key") != std::string::npos);
    }
}

TEST_CASE("forced_move: loader rejects monster@4/5/6, an unknown key, and a non-integer feet") {
    auto base = [](const char* schema) {
        Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
        m["$schema"] = schema;
        m["id"] = "t.push";
        m["hit_points"]["average"] = 40;
        return m;
    };
    Json push = {{"kind", "save_effect"}, {"id", "repulsion_breath"}, {"name", "Repulsion Breath"},
                 {"save", {{"ability", "str"}, {"dc", 12}}}, {"range_ft", 15},
                 {"forced_move", {{"feet", 30}}}};
    auto add = [&](Json m) {
        ContentLibrary lib;
        return lib.add(std::move(m), "monster");
    };
    for (const char* schema : {"monster@4", "monster@5", "monster@6"}) {
        INFO(schema);
        Json m = base(schema);
        m["actions"].push_back(push);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("forced_move needs a monster@7 file") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = push;
        act["forced_move"]["mode"] = "push";
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("forced_move: unknown key 'mode'") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = push;
        act["forced_move"]["feet"] = Json::parse("30.5");
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("feet must be 5..60") != std::string::npos);
    }
    {
        Json m = base("monster@7");
        Json act = push;
        act["forced_move"]["feet"] = "30";
        m["actions"].push_back(act);
        auto err = add(std::move(m));
        REQUIRE(err);
        CHECK(err->find("feet must be 5..60") != std::string::npos);
    }
}
