// Mephit innate casting end to end (Bestiary v0.1): SRD 5.1 "Innate Spellcasting (1/Day)", Charisma, no material
// components. Content loads -> legal_actions lists the innate cast -> the built-in AI picks it -> the use is spent.
#include <doctest/doctest.h>

#include <fstream>
#include <algorithm>
#include <optional>
#include <string>

#include "sample_set.hpp"
#include "rules5e/spells.hpp"
#include "sim/driver.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using Json = assets::Json;
using rules5e::ActionKind;
using rules5e::spell_id_of;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
// listed: rules legal_actions lists the cast; ai: the built-in AI picks it. With fix/rules-legal-actions-spells, Blur (range
// self, modifier) is listed with target = the caster and Heat Metal once per eligible metal item (equip_item set); the AI
// picks both. Fog Cloud (zone) is listed but stays the caller's decision.
// dc: the SRD 5.1 stat block's spell save DC, 0 when it gives none. Only the magma mephit's Heat Metal has one (DC 10);
// Sleep, Blur and Fog Cloud have no saving throw.
struct Mephit { const char* id; const char* spell; int dc; bool listed; bool ai; };
const Mephit kMephits[] = {{"t.dust_mephit", "sleep", 0, true, true}, {"t.ice_mephit", "fog_cloud", 0, true, false},
                           {"t.magma_mephit", "heat_metal", 10, true, true}, {"t.steam_mephit", "blur", 0, true, true}};
constexpr const char* kKitted = "srd51.character.fighter_level_1";   // chain mail, shield, longsword: metal
constexpr const char* kBare = "t.club_wizard";                       // holds a club (wood), no armor: no metal
Json mephit(const Mephit& m) {
    Json d = load_json("content/packs/srd51.core/monsters/goblin.json");
    d["$schema"] = "monster@4";
    d["id"] = m.id;
    Json inn = {{"ability", "cha"}, {"per_day", {{"1", Json::array({std::string("srd51.spell.") + m.spell})}}}};
    Json sc = {{"ability", "cha"}, {"caster_level", 1}, {"innate", inn}};
    if (m.dc) sc["dc"] = m.dc;
    d["spellcasting"] = sc;
    return d;
}
// The sample set (srd51.core items and spells) plus the four mephits and a wizard holding a club (material wood) and wearing no armor.
ContentLibrary& library() {
    static ContentLibrary l;
    static bool ready = false;
    if (ready) return l;
    ready = true;
    REQUIRE(l.load(sample_set()).empty());
    for (const Mephit& m : kMephits) {
        auto err = l.add(mephit(m), "monster");
        REQUIRE_MESSAGE(!err, *err);
    }
    Json w = load_json("content/packs/srd51.core/characters/wizard_level_1.json");
    w["id"] = kBare;
    w["derive"] = false;
    w["equipment"] = Json::array({Json{{"item", "srd51.item.club"}, {"equipped", true}, {"hand", "main"}}, "component_pouch", "spellbook"});
    Json acts = Json::array();
    for (const auto& x : w["actions"]) if (!x.contains("weapon")) acts.push_back(x);
    w["actions"] = acts;
    auto err = l.add(w, "character");
    REQUIRE_MESSAGE(!err, *err);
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
bool listed_cast(const Combat& c, const std::string& spell, CombatantId target) {
    for (const auto& q : c.legal_actions())
        if (q.kind == ActionKind::CastSpell && q.innate && q.spell_id == spell_id_of("srd51.spell." + spell) && q.target == target) return true;
    return false;
}
void to_turn(Combat& c, CombatantId me) {
    for (int i = 0; i < 4 && rules5e::current_actor(c.state()) != me; ++i) {
        Command e; e.request = {rules5e::current_actor(c.state()), ActionKind::EndTurn};
        REQUIRE(c.submit(e).ok);
    }
    REQUIRE(rules5e::current_actor(c.state()) == me);
}
}  // namespace

TEST_CASE("mephit innate 1/day: loads, is legal, the AI casts it, the use is spent, replay matches") {
    for (const Mephit& m : kMephits) {
        CAPTURE(m.id);
        const std::string spell = m.spell;
        auto ch = arena({{m.id, Vec2i{5, 5}}, {kKitted, Vec2i{7, 5}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, library(), 4, CombatOptions{true});
        REQUIRE(c);
        const CombatantId me = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
        to_turn(*c, me);
        const auto* a = rules5e::find(c->state(), me);
        REQUIRE(a->innate.size() == 1);
        CHECK(a->innate[0].uses_left == 1);
        CHECK(a->spell_dc_override == m.dc);
        bool legal = false;
        for (const auto& q : c->legal_actions())
            legal = legal || (q.kind == ActionKind::CastSpell && q.innate && q.spell_id == spell_id_of("srd51.spell." + spell));
        CHECK(legal == m.listed);
        if (spell == "blur") CHECK(listed_cast(*c, spell, me));       // self range: target = the caster
        if (spell == "heat_metal") CHECK(listed_cast(*c, spell, foe));
        const Command cmd = next_command(*c, foe);
        const bool ai_casts = cmd.request.kind == ActionKind::CastSpell && cmd.request.innate;
        CHECK(ai_casts == m.ai);
        if (!m.ai) continue;
        CHECK(cmd.request.spell_id == spell_id_of("srd51.spell." + spell));
        if (spell == "blur") { CHECK(cmd.request.target == me); CHECK(cmd.request.targets == std::vector<CombatantId>{me}); }
        if (spell == "heat_metal") { CHECK(cmd.request.target == foe); CHECK(cmd.request.equip_item != 0); }
        auto r = c->submit(cmd);
        REQUIRE_MESSAGE(r.ok, r.error);
        c->settle(nullptr);
        CHECK(rules5e::find(c->state(), me)->innate[0].uses_left == 0);
        CHECK(c->log().back().step.request.innate);
        if (spell == "blur") {
            bool on_self = false;
            for (const auto& mod : c->state().modifiers)
                on_self = on_self || (mod.target == me && mod.spec.source == spell_id_of("srd51.spell.blur"));
            CHECK(on_self);
        }
        // spent: no longer listed, and the AI falls back to its attack plan
        bool again = false;
        for (const auto& q : c->legal_actions()) again = again || (q.kind == ActionKind::CastSpell && q.innate);
        CHECK_FALSE(again);
        const Command after = next_command(*c, foe);
        CHECK_FALSE((after.request.kind == ActionKind::CastSpell && after.request.innate));
        ecs::Registry reg2;
        std::string rerr;
        auto rep = replay(reg2, ch, library(), 4, CombatOptions{true}, c->log(), &rerr);
        REQUIRE_MESSAGE(rep, rerr);
        CHECK(rep->hash() == c->hash());
        CHECK(rep->log_hash() == c->log_hash());
    }
}

TEST_CASE("magma mephit: target holds only a wooden club -> Heat Metal is not listed and the AI does not cast it") {
    const Mephit& m = kMephits[2];
    auto ch = arena({{m.id, Vec2i{5, 5}}, {kBare, Vec2i{7, 5}}});
    ecs::Registry reg;
    auto c = Combat::create(reg, ch, library(), 4, CombatOptions{true});
    REQUIRE(c);
    const CombatantId me = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
    to_turn(*c, me);
    REQUIRE(rules5e::find(c->state(), me)->innate[0].uses_left == 1);
    for (const auto& q : c->legal_actions())
        CHECK_FALSE((q.kind == ActionKind::CastSpell && q.spell_id == spell_id_of("srd51.spell.heat_metal")));
    const Command cmd = next_command(*c, foe);
    CHECK_FALSE((cmd.request.kind == ActionKind::CastSpell && cmd.request.innate));
}

TEST_CASE("authored SRD mephits cast their innate spell once per day without an authored caster level") {
    struct Authored { const char* id; const char* spell; int dc; };
    const Authored cases[] = {{"srd51.monster.steam_mephit", "blur", 0},
                              {"srd51.monster.ice_mephit", "fog_cloud", 0},
                              {"srd51.monster.magma_mephit", "heat_metal", 10}};
    for (const Authored& m : cases) {
        CAPTURE(m.id);
        const std::string spell = m.spell;
        const uint32_t sid = spell_id_of("srd51.spell." + spell);
        auto ch = arena({{m.id, Vec2i{5, 5}}, {kKitted, Vec2i{7, 5}}});
        ecs::Registry reg;
        auto c = Combat::create(reg, ch, library(), 4, CombatOptions{true});
        REQUIRE(c);
        const CombatantId me = ch.spawns[0].stable_id, foe = ch.spawns[1].stable_id;
        to_turn(*c, me);
        const auto* a = rules5e::find(c->state(), me);
        REQUIRE(a);
        REQUIRE(a->innate.size() == 1);
        CHECK(a->innate[0].spell_id == sid);
        CHECK(a->innate[0].uses_max == 1);
        CHECK(a->innate[0].uses_left == 1);
        CHECK(a->innate[0].has_ability);
        CHECK(a->innate[0].ability == rules5e::Ability::Cha);
        CHECK(a->innate[0].as_listed);
        CHECK(a->caster_level == 0);   // #556: floor(CR 1/4 or 1/2)
        CHECK(a->spell_dc_override == m.dc);
        CHECK(library().find(m.id)->spell_ids.empty());   // innate spell is not also authored as a prepared spell
        CHECK(std::find(a->spells_known.begin(), a->spells_known.end(), sid) == a->spells_known.end());

        std::optional<Command> chosen;
        for (const auto& q : c->legal_actions()) {
            if (q.kind != ActionKind::CastSpell || !q.innate || q.spell_id != sid) continue;
            if (spell == "blur" && q.target != me) continue;
            if (spell == "heat_metal" && (q.target != foe || q.equip_item == 0)) continue;
            Command cmd;
            cmd.request = q;
            chosen = cmd;
            break;
        }
        REQUIRE(chosen.has_value());
        Command cmd = *chosen;
        if (spell == "fog_cloud" && !cmd.request.has_zone_dest) {
            const Vec2i at = c->pos(foe);
            cmd.request.has_zone_dest = true;
            cmd.request.zone_x = at.x;
            cmd.request.zone_y = at.y;
        }
        const auto slots = a->spell_slots;
        auto r = c->submit(cmd);
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        REQUIRE_MESSAGE(r.ok, r.error);
        c->settle(nullptr);

        a = rules5e::find(c->state(), me);
        REQUIRE(a);
        REQUIRE(a->innate.size() == 1);
        CHECK(a->innate[0].uses_left == 0);
        CHECK(a->spell_slots == slots);
        CHECK(a->concentration_spell == sid);
        if (spell == "blur") {
            bool on_self = false;
            for (const auto& mod : c->state().modifiers)
                on_self = on_self || (mod.target == me && mod.spec.source == sid);
            CHECK(on_self);
        } else if (spell == "fog_cloud") {
            bool fog = false;
            for (const auto& z : c->state().zones)
                if (z.spell_id == sid && z.owner == me) {
                    fog = true;
                    CHECK(z.size_ft == 20);
                }
            CHECK(fog);
        } else if (spell == "heat_metal") {
            bool heated = false;
            for (const auto& e : c->state().effects)
                if (e.spell_id == sid && e.caster == me && e.target == foe && e.damage_when == 2) {
                    heated = true;
                    const auto* hdef = library().spells()->find(sid);   // Heat Metal saves with the caster's spell DC
                    REQUIRE(hdef);
                    CHECK(rules5e::spell_save_dc(*a, *hdef) == 10);
                }
            CHECK(heated);
        }

        // On the next turn the daily use is still spent and a second cast is refused.
        Command end;
        end.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(c->submit(end).ok);
        to_turn(*c, me);
        for (const auto& q : c->legal_actions())
            CHECK_FALSE((q.kind == ActionKind::CastSpell && q.innate && q.spell_id == sid));
        const auto again = c->submit(cmd);
        CHECK_FALSE(again.ok);

        ecs::Registry reg2;
        std::string rerr;
        auto rep = replay(reg2, ch, library(), 4, CombatOptions{true}, c->log(), &rerr);
        REQUIRE_MESSAGE(rep, rerr);
        CHECK(rep->hash() == c->hash());
    }
}
