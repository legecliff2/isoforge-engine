// Shapechange B1-B7, sim side (shapechange-contract v0.1 §5). Fixtures only: no pack monster is edited.
// Loader gates, true-form subsets, per-form speed / senses / traits / weapon dice, Moonbeam's 0xEA lock, replay.
#include <doctest/doctest.h>

#include <fstream>
#include <string>

#include "rules5e/encounter.hpp"
#include "rules5e/equipment.hpp"
#include "sim/combat.hpp"
#include "sim/driver.hpp"
#include "sim/equipment.hpp"
#include "sim/events.hpp"
#include "world/chunk_codec.hpp"

using namespace eng;
using namespace eng::sim;
using rules5e::ActionKind;
using rules5e::EventKind;
using rules5e::FormKind;
using rules5e::spell_id_of;
using Json = assets::Json;

namespace {
const std::string kRoot = ENGINE_SOURCE_ROOT;
const char* kLycan = "test.monster.lycan";
const char* kOni = "test.monster.oni_form";
const char* kMage = "test.character.shape_mage";

Json load_json(const std::string& rel) {
    std::ifstream f(kRoot + "/" + rel);
    REQUIRE(f.good());
    return Json::parse(f);
}
Json melee(const char* id, const char* dice, int to_hit, Json extra = Json::object()) {
    Json a = {{"id", id}, {"name", id}, {"kind", "melee_weapon_attack"}, {"to_hit", to_hit}, {"reach", 5}, {"targets", 1},
              {"damage", Json::array({{{"dice", dice}, {"type", "slashing"}}})}};
    for (auto it = extra.begin(); it != extra.end(); ++it) a[it.key()] = it.value();
    return a;
}
Json on_hit_trait(const char* id) {
    return {{"id", id}, {"name", id}, {"description", "x"},
            {"effect", {{"kind", "on_event"}, {"on", "hit"},
                        {"effects", Json::array({{{"kind", "extra_damage"},
                                                   {"damage", Json::array({{{"dice", "1d4"}, {"type", "bludgeoning"}}})}}})}}}};
}
Json lycan() {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@5";
    m["id"] = kLycan;
    m["size"] = "medium";
    m["hit_points"]["average"] = 40;
    m["armor_class"]["value"] = 11;
    m["speed"] = {{"walk", 30}, {"fly", 30}};
    m["abilities"] = {{"str", 17}, {"dex", 12}, {"con", 14}, {"int", 10}, {"wis", 11}, {"cha", 8}};
    m["saving_throws"] = {{"con", 4}};
    m["damage_resistances"] = Json::array({"fire"});
    m["senses"] = {{"passive_perception", 10}};
    m["shapechanger"] = true;
    m["actions"] = Json::array({melee("spear", "1d6+3", 30), melee("bite", "1d8+3", 30), melee("claws", "2d4+3", 30)});
    Json shape = {{"id", "shapechanger"}, {"name", "Shapechanger"}, {"description", "x"},
                  {"effect", {{"kind", "shapechanger"},
                              {"true_form", {{"actions", Json::array({"spear"})},
                                             {"traits", Json::array({"shapechanger"})}}},
                              {"forms", Json::array({
                                  {{"id", "hybrid"}, {"name", "Hybrid"}, {"armor_class", 12},
                                   {"actions", Json::array({"bite", "claws"})},
                                   {"traits", Json::array({"charge", "pounce", "shapechanger"})}},
                                  {{"id", "wolf"}, {"name", "Wolf"}, {"armor_class", 12}, {"speed", {{"walk", 40}}},
                                   {"actions", Json::array({"bite"})}, {"traits", Json::array({"shapechanger"})}},
                                  {{"id", "rat"}, {"name", "Rat"}, {"senses", {{"darkvision", 60}}},
                                   {"actions", Json::array({"bite"})}},
                                  {{"id", "bear"}, {"name", "Bear"}, {"speed", {{"walk", 40}, {"climb", 30}}},
                                   {"actions", Json::array({"bite", "claws"})}},
                                  {{"id", "raven"}, {"name", "Raven"}, {"speed", {{"walk", 20}, {"fly", 60}}},
                                   {"actions", Json::array({"bite"})}},
                                  {{"id", "humanoid"}, {"name", "Humanoid"}, {"speed", {{"walk", 30}, {"fly", 0}}},
                                   {"actions", Json::array({"spear"})}}
                              })}}}};
    m["traits"] = Json::array({on_hit_trait("charge"), on_hit_trait("pounce"), shape});
    m.erase("behavior");
    return m;
}
Json oni() {
    Json m = lycan();
    m["id"] = kOni;
    m.erase("shapechanger");
    m["weapon_dice_multiplier"] = 2;
    m["hit_points"]["average"] = 30;
    m["actions"] = Json::array({
        melee("claw", "1d8+4", 7, {{"natural", {{"dice", "1d8"}, {"ability", "str"}}}}),
        melee("glaive", "2d10+4", 7, {{"weapon", "srd51.item.glaive"}})});
    m["traits"] = Json::array({{{"id", "change"}, {"name", "Change Shape"}, {"description", "x"},
                                {"effect", {{"kind", "shapechanger"}, {"trait", false},
                                            {"forms", Json::array({
                                                {{"id", "medium"}, {"name", "Medium"}, {"size", "medium"},
                                                 {"weapon_dice_multiplier", 1}},
                                                {{"id", "giant"}, {"name", "Giant"}, {"size", "large"}}
                                            })}}}}});
    return m;
}
Json mage() {
    Json c = load_json("content/packs/sample.vertical_slice/characters/fighter_1.json");
    c["$schema"] = "character@4";
    c["id"] = kMage;
    c["hit_points"]["average"] = 40;
    c["spellcasting"] = {{"ability", "int"}, {"caster_level", 9}, {"dc", 30}, {"slots", {{"1", 4}, {"2", 4}, {"4", 2}}},
                         {"spells", Json::array({"test.spell.moonbeam", "test.spell.blast", "test.spell.poly"})}};
    return c;
}
Json moonbeam() {
    Json j = load_json("tests/validate/fixtures/zones/spells/moonbeam.json");
    j["id"] = "test.spell.moonbeam";
    return j;
}
Json blast() {
    return {{"$schema", "spell@1"}, {"id", "test.spell.blast"}, {"name", "Blast"}, {"level", 1}, {"school", "evocation"},
            {"casting_time", {{"kind", "action"}}}, {"range", {{"kind", "ranged"}, {"feet", 60}}},
            {"components", {{"v", true}, {"s", true}}}, {"duration", {{"kind", "instantaneous"}}},
            {"effects", Json::array({{{"kind", "save"}, {"ability", "dex"}, {"on_success", "none"},
                                      {"damage", {{"dice", "1d1+40"}, {"type", "force"}}}}})}};
}
Json poly_spell() {
    return {{"$schema", "spell@1"}, {"id", "test.spell.poly"}, {"name", "Polymorph"}, {"level", 4}, {"school", "transmutation"},
            {"casting_time", {{"kind", "action"}}}, {"range", {{"kind", "ranged"}, {"feet", 60}}},
            {"components", {{"v", true}, {"s", true}}},
            {"duration", {{"kind", "hours"}, {"amount", 1}, {"concentration", true}}},
            {"effects", Json::array({{{"kind", "polymorph"}, {"forms", Json::array({"srd51.monster.wolf"})}}})}};
}

world::Chunk arena(const std::vector<std::pair<std::string, Vec2i>>& spawns) {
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
struct Fight {
    ecs::Registry reg;
    world::Chunk chunk;
    const ContentLibrary* lib;
    uint64_t seed;
    std::optional<Combat> c;
    Fight(const ContentLibrary& l, const std::vector<std::pair<std::string, Vec2i>>& spawns, uint64_t s = 1)
        : lib(&l), seed(s) {
        chunk = arena(spawns);
        std::string err;
        c = Combat::create(reg, chunk, l, s, {}, &err);
        INFO(err);
        REQUIRE(c);
    }
    CombatantId id(std::size_t i) const { return chunk.spawns[i].stable_id; }
    const rules5e::Combatant& who(std::size_t i) const { return *rules5e::find(c->state(), id(i)); }
    SubmitResult settle(SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    }
    void end_turn() {
        Command e;
        e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
        REQUIRE(settle(c->submit(e)).ok);
    }
    void advance_to(CombatantId w) {
        for (int i = 0; i < 16 && rules5e::current_actor(c->state()) != w; ++i) end_turn();
        REQUIRE(rules5e::current_actor(c->state()) == w);
    }
    SubmitResult use(CombatantId a, uint32_t feature, uint8_t form) {
        Command u;
        u.request = {a, ActionKind::UseFeature};
        u.request.feature_id = feature;
        u.request.form_archetype = form;
        return settle(c->submit(u));
    }
    SubmitResult revert(CombatantId a) {
        Command u;
        u.request = {a, ActionKind::Revert};
        return settle(c->submit(u));
    }
    int index_of(EventKind k, int from = 0) const {
        const auto& ev = c->events();
        for (int i = from; i < int(ev.size()); ++i)
            if (ev[std::size_t(i)].kind == SimEvent::Kind::Rules && ev[std::size_t(i)].rules.kind == k) return i;
        return -1;
    }
    void check_replay() {
        ecs::Registry r2;
        std::string err;
        auto again = replay(r2, chunk, *lib, seed, c->log(), &err);
        INFO(err);
        REQUIRE(again);
        CHECK(again->hash() == c->hash());
        CHECK(again->log_hash() == c->log_hash());
        CHECK(event_stream_hash(again->events()) == event_stream_hash(c->events()));
    }
};
bool has_attack(const rules5e::Combatant& c, const char* id) {
    for (const auto& a : c.attacks) if (a.id == id) return true;
    return false;
}
const rules5e::Attack* attack_named(const rules5e::Combatant& c, const char* id) {
    for (const auto& a : c.attacks) if (a.id == id) return &a;
    return nullptr;
}
bool legal_attack(const Fight& f, CombatantId a, const char* id) {
    const auto& me = *rules5e::find(f.c->state(), a);
    for (const auto& r : rules5e::legal_actions(f.c->state())) {
        if (r.actor == a && r.kind == ActionKind::Attack && r.attack_index < me.attacks.size() && me.attacks[r.attack_index].id == id)
            return true;
    }
    return false;
}
uint32_t shape_feature(const Archetype& a) {
    for (std::size_t i = 0; i < a.features.size(); ++i)
        if (a.features[i].kind == "shapechanger") return uint32_t(i + 1);
    return 0;
}
ContentLibrary library() {
    ContentLibrary lib;
    for (const Json& sp : {moonbeam(), blast(), poly_spell()}) {
        auto e = lib.add_spell(sp);
        INFO(e.value_or(""));
        REQUIRE_FALSE(e);
    }
    // Polymorph's form is a beast already in the pack. The wolf has to be loaded before the spell is cast.
    REQUIRE_FALSE(lib.add(load_json("content/packs/srd51.core/monsters/wolf.json"), "monster"));
    for (const Json& m : {lycan(), oni(), mage()}) {
        auto e = lib.add(m, m["id"].get<std::string>().find("character") != std::string::npos ? "character" : "monster");
        INFO(e.value_or(""));
        REQUIRE_FALSE(e);
    }
    return lib;
}

Json old_shape(Json extra_effect = Json::object(), Json form_extra = Json::object()) {
    Json m = load_json("content/packs/srd51.core/monsters/goblin.json");
    m["$schema"] = "monster@4";
    m["id"] = "test.monster.oldshape";
    m["shapechanger"] = true;
    Json form = {{"id", "wolf"}, {"name", "Wolf"}, {"speed", {{"walk", 40}}}};
    for (auto it = form_extra.begin(); it != form_extra.end(); ++it) form[it.key()] = it.value();
    Json effect = {{"kind", "shapechanger"}, {"forms", Json::array({form})}};
    for (auto it = extra_effect.begin(); it != extra_effect.end(); ++it) effect[it.key()] = it.value();
    m["traits"].push_back({{"id", "shape"}, {"name", "Shapechanger"}, {"description", "x"}, {"effect", effect}});
    return m;
}

}  // namespace

TEST_CASE("shapechanger loader: monster@5 keys, and monster@4 / characters keep the old set") {
    auto err_of = [](Json d, const char* type) {
        ContentLibrary l;
        return l.add(d, type).value_or("");
    };
    CHECK(err_of(lycan(), "monster").empty());
    CHECK(err_of(oni(), "monster").empty());
    CHECK(err_of(old_shape(), "monster").empty());   // monster@4 still loads the old key set
    CHECK(err_of(old_shape({}, {{"speed", {{"walk", 40}, {"climb", 30}}}}), "monster").find("speed.climb needs a monster@5 file") != std::string::npos);
    CHECK(err_of(old_shape({{"trait", false}}), "monster").find("trait needs a monster@5 file") != std::string::npos);
    CHECK(err_of(old_shape({{"true_form", {{"actions", Json::array({"scimitar"})}}}}), "monster").find("true_form needs a monster@5 file") != std::string::npos);
    CHECK(err_of(old_shape({}, {{"senses", {{"darkvision", 60}}}}), "monster").find("senses needs a monster@5 file") != std::string::npos);
    CHECK(err_of(old_shape({}, {{"traits", Json::array({"nimble_escape"})}}), "monster").find("traits needs a monster@5 file") != std::string::npos);
    CHECK(err_of(old_shape({}, {{"weapon_dice_multiplier", 1}}), "monster").find("weapon_dice_multiplier needs a monster@5 file") != std::string::npos);
    CHECK(err_of(old_shape({}, {{"speed", {{"walk", -5}}}}), "monster").find("shapechanger bad speed.walk") != std::string::npos);
    Json bad_sense = lycan();
    bad_sense["traits"][2]["effect"]["forms"][0]["senses"] = {{"darkvision", -1}};
    CHECK(err_of(bad_sense, "monster").find("shapechanger bad senses.darkvision") != std::string::npos);
    Json bad_dice = oni();
    bad_dice["traits"][0]["effect"]["forms"][0]["weapon_dice_multiplier"] = 5;
    CHECK(err_of(bad_dice, "monster").find("shapechanger bad weapon_dice_multiplier") != std::string::npos);
    Json bad_trait = oni();
    bad_trait["traits"][0]["effect"]["trait"] = 1;
    CHECK(err_of(bad_trait, "monster").find("shapechanger bad trait") != std::string::npos);
    Json bad_fly = lycan();
    bad_fly["traits"][2]["effect"]["forms"][4]["speed"]["fly"] = 300;
    CHECK(err_of(bad_fly, "monster").find("shapechanger bad speed.fly") != std::string::npos);
    Json unknown_action = lycan();
    unknown_action["traits"][2]["effect"]["forms"][0]["actions"] = Json::array({"howl"});
    CHECK(err_of(unknown_action, "monster").find("names unknown action 'howl'") != std::string::npos);
    Json unknown_trait = lycan();
    unknown_trait["traits"][2]["effect"]["forms"][0]["traits"] = Json::array({"nope"});
    CHECK(err_of(unknown_trait, "monster").find("names unknown trait 'nope'") != std::string::npos);
    Json unknown_true = lycan();
    unknown_true["traits"][2]["effect"]["true_form"]["actions"] = Json::array({"howl"});
    CHECK(err_of(unknown_true, "monster").find("true_form names unknown action 'howl'") != std::string::npos);
    Json character = mage();
    character["shapechanger"] = true;
    character["features"].push_back({{"id", "shape"}, {"name", "Shapechanger"}, {"description", "x"},
                                     {"effect", {{"kind", "shapechanger"}, {"trait", false},
                                                 {"forms", Json::array({{{"id", "wolf"}, {"name", "Wolf"}}})}}}});
    CHECK(err_of(character, "character").find("trait needs a monster@5 file") != std::string::npos);
    Json no_fact = lycan();
    no_fact.erase("shapechanger");
    CHECK(err_of(no_fact, "monster").find("requires shapechanger: true") != std::string::npos);
}

TEST_CASE("shapechanger forms: statistics, true-form attacks, speed, senses, traits, and one-action switch") {
    ContentLibrary lib = library();
    const Archetype& a = *lib.find(kLycan);
    CHECK(a.base.shapechanger);
    const uint32_t fid = shape_feature(a);
    REQUIRE(fid != 0);
    Fight f(lib, {{kLycan, {4, 4}}, {kMage, {5, 4}}});
    const auto& born = f.who(0);
    CHECK(has_attack(born, "spear"));
    CHECK_FALSE(has_attack(born, "bite"));
    CHECK_FALSE(has_attack(born, "claws"));
    CHECK(born.abilities[rules5e::Ability::Str] == 17);
    CHECK((born.save_proficiencies & rules5e::bit(rules5e::Ability::Con)) != 0);
    CHECK((born.resistances & rules5e::bit(rules5e::DamageType::Fire)) != 0);
    CHECK(born.fly_ft == 30);
    CHECK(born.darkvision_ft == 0);
    bool charge = false, pounce = false;
    for (const auto& t : born.triggers) {
        charge = charge || t.owner_id == spell_id_of("charge");
        pounce = pounce || t.owner_id == spell_id_of("pounce");
    }
    CHECK_FALSE(charge);
    CHECK_FALSE(pounce);

    f.advance_to(f.id(0));
    CHECK_FALSE(legal_attack(f, f.id(0), "bite"));
    const int hp = f.who(0).hp;
    REQUIRE(f.use(f.id(0), fid, 1).ok);   // hybrid
    CHECK(f.who(0).form == FormKind::Shapechanger);
    CHECK(f.who(0).ac == 12);
    CHECK(f.who(0).abilities[rules5e::Ability::Str] == 17);
    CHECK(f.who(0).hp == hp);
    CHECK(has_attack(f.who(0), "bite"));
    CHECK(has_attack(f.who(0), "claws"));
    CHECK_FALSE(has_attack(f.who(0), "spear"));
    charge = pounce = false;
    for (const auto& t : f.who(0).triggers) {
        charge = charge || t.owner_id == spell_id_of("charge");
        pounce = pounce || t.owner_id == spell_id_of("pounce");
    }
    CHECK(charge);
    CHECK(pounce);
    f.end_turn();
    f.advance_to(f.id(0));
    CHECK(legal_attack(f, f.id(0), "bite"));
    CHECK_FALSE(legal_attack(f, f.id(0), "spear"));
    Command atk;
    atk.request = {f.id(0), ActionKind::Attack, f.id(1), 0};
    REQUIRE(f.settle(f.c->submit(atk)).ok);
    CHECK(f.index_of(EventKind::FeatureTriggered) >= 0);

    f.end_turn();
    f.advance_to(f.id(0));
    const auto events_before = int(f.c->events().size());
    auto sw = f.use(f.id(0), fid, 2);   // wolf, one action
    REQUIRE(sw.ok);
    const int rev = f.index_of(EventKind::Reverted, events_before);
    const int tr = f.index_of(EventKind::Transformed, events_before);
    REQUIRE(rev >= 0); REQUIRE(tr > rev);
    CHECK(f.c->events()[std::size_t(rev)].rules.b == 3);
    CHECK(has_attack(f.who(0), "bite"));
    CHECK_FALSE(has_attack(f.who(0), "claws"));
    CHECK(f.who(0).speed_ft == 40);
    CHECK(f.who(0).fly_ft == 30);   // omitted fly keeps the true form
    charge = false;
    for (const auto& t : f.who(0).triggers) charge = charge || t.owner_id == spell_id_of("charge");
    CHECK_FALSE(charge);
    CHECK(f.use(f.id(0), fid, 3).error == "no action available");

    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.revert(f.id(0)).ok);
    CHECK(f.who(0).form == FormKind::None);
    CHECK_FALSE(has_attack(f.who(0), "bite"));
    CHECK(has_attack(f.who(0), "spear"));
    CHECK(f.who(0).speed_ft == 30);
    CHECK(f.who(0).fly_ft == 30);
    CHECK_FALSE(f.c->state().budget.action);

    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 3).ok);   // rat: darkvision 60 only here
    CHECK(f.who(0).darkvision_ft == 60);
    rules5e::SightFacts facts;
    facts.distance_ft = 60;
    facts.subject.light = rules5e::Light::Dark;
    auto seen = rules5e::derive_sight(f.who(0), facts);
    CHECK(seen.can_see);
    CHECK(seen.light_at_subject == rules5e::Light::Dim);
    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.revert(f.id(0)).ok);
    CHECK(f.who(0).darkvision_ft == 0);
    facts.distance_ft = 60;
    auto blind = rules5e::derive_sight(f.who(0), facts);
    CHECK(blind.light_at_subject == rules5e::Light::Dark);

    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 4).ok);   // bear: climb 30
    CHECK(f.who(0).speed_ft == 40);
    CHECK(f.who(0).climb_ft == 30);
    CHECK(rules5e::move_allowance(f.c->state(), f.who(0), 3) != -1);
    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.revert(f.id(0)).ok);
    CHECK(f.who(0).climb_ft == 0);

    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 5).ok);   // raven: fly 60
    CHECK(f.who(0).fly_ft == 60);
    CHECK(rules5e::move_allowance(f.c->state(), f.who(0), 1) != -1);
    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 6).ok);   // humanoid: fly 0, a fly move is refused
    CHECK(f.who(0).fly_ft == 0);
    CHECK(rules5e::move_allowance(f.c->state(), f.who(0), 1) == -1);
    f.check_replay();
}

TEST_CASE("oni B5/B6: weapon dice follow the form, trait false is not a shapechanger, death restores the glaive") {
    ContentLibrary lib = library();
    const Archetype& a = *lib.find(kOni);
    CHECK_FALSE(a.base.shapechanger);
    const uint32_t fid = shape_feature(a);
    Fight f(lib, {{kOni, {4, 4}}, {kMage, {10, 10}}, {"srd51.monster.wolf", {2, 2}}});
    REQUIRE(attack_named(f.who(0), "glaive"));
    CHECK(attack_named(f.who(0), "glaive")->damage.count == 2);
    CHECK(attack_named(f.who(0), "claw")->damage.count == 1);
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 1).ok);   // medium
    CHECK(f.who(0).form == FormKind::Shapechanger);
    CHECK(attack_named(f.who(0), "glaive")->damage.count == 1);
    CHECK(attack_named(f.who(0), "glaive")->damage.sides == 10);
    CHECK(attack_named(f.who(0), "glaive")->damage.bonus == 4);
    CHECK(attack_named(f.who(0), "claw")->damage.count == 1);
    CHECK(attack_named(f.who(0), "claw")->damage.sides == 8);
    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 2).ok);   // large giant: the monster multiplier is back
    CHECK(attack_named(f.who(0), "glaive")->damage.count == 2);
    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.revert(f.id(0)).ok);
    CHECK(attack_named(f.who(0), "glaive")->damage.count == 2);

    f.end_turn();
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 1).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    Command kill;
    kill.request = {f.id(1), ActionKind::CastSpell, f.id(0)};
    kill.request.spell_id = spell_id_of("test.spell.blast");
    kill.request.spell_level = 1;
    kill.request.targets = {f.id(0)};
    const int mark = int(f.c->events().size());
    auto died = f.settle(f.c->submit(kill));
    REQUIRE(died.ok);
    const int rev = f.index_of(EventKind::Reverted, mark);
    const int dead = f.index_of(EventKind::CombatantDied, mark);
    REQUIRE(rev >= 0); REQUIRE(dead > rev);
    CHECK(f.c->events()[std::size_t(rev)].rules.b == 4);
    CHECK(f.who(0).form == FormKind::None);
    CHECK(attack_named(f.who(0), "glaive")->damage.count == 2);

    // A fresh oni is not refused as a shapechanger. The wolf is a legal beast form.
    Fight g(lib, {{kOni, {4, 4}}, {kMage, {8, 8}}});
    g.advance_to(g.id(1));
    Command poly;
    poly.request = {g.id(1), ActionKind::CastSpell, g.id(0)};
    poly.request.spell_id = spell_id_of("test.spell.poly");
    poly.request.spell_level = 4;
    poly.request.targets = {g.id(0)};
    poly.request.form_archetype = 1;
    auto casted = g.settle(g.c->submit(poly));
    REQUIRE(casted.ok);
    CHECK(g.who(0).form == FormKind::Polymorph);

    // A Large form that does not fit is refused and the action is not spent.
    Fight tight(lib, {{kOni, {1, 1}}, {kMage, {2, 1}}});
    tight.advance_to(tight.id(0));
    const bool could = tight.c->state().budget.action;
    auto refused = tight.use(tight.id(0), fid, 2);
    CHECK_FALSE(refused.ok);
    CHECK(refused.error == "form not available");
    CHECK(tight.who(0).form == FormKind::None);
    CHECK(tight.c->state().budget.action == could);
}

TEST_CASE("Moonbeam B7 through content: reason 6, the lock, 0xEA only while locked, replay") {
    ContentLibrary lib = library();
    const uint32_t fid = shape_feature(*lib.find(kLycan));
    Fight f(lib, {{kLycan, {4, 4}}, {kMage, {2, 2}}, {kOni, {6, 6}}});
    f.advance_to(f.id(0));
    REQUIRE(f.use(f.id(0), fid, 1).ok);
    f.end_turn();
    f.advance_to(f.id(2));
    const uint32_t oni_fid = shape_feature(*lib.find(kOni));
    REQUIRE(f.use(f.id(2), oni_fid, 1).ok);
    f.end_turn();
    f.advance_to(f.id(1));
    const uint64_t before = f.c->hash();
    Command beam;
    beam.request = {f.id(1), ActionKind::CastSpell, f.id(1)};
    beam.request.spell_id = spell_id_of("test.spell.moonbeam");
    beam.request.spell_level = 2;
    beam.request.has_zone_dest = true;
    beam.request.zone_x = 8;
    beam.request.zone_y = 4;
    REQUIRE(f.settle(f.c->submit(beam)).ok);
    CHECK(f.who(0).form_lock_zones.empty());
    CHECK(f.c->hash() != before);   // the zone itself folds under 0xAB; the lock does not
    f.end_turn();
    f.advance_to(f.id(0));
    const int mark = int(f.c->events().size());
    // size 5 ft covers Chebyshev 1 around (8, 4). (7, 4) is inside; (6, 4) is not.
    for (int x : {5, 6, 7}) {
        Command step;
        step.kind = CommandKind::Step;
        step.to = {x, 4};
        REQUIRE(f.settle(f.c->submit(step)).ok);
    }
    const int rev = f.index_of(EventKind::Reverted, mark);
    REQUIRE(rev >= 0);
    CHECK(f.c->events()[std::size_t(rev)].rules.b == 6);
    CHECK(f.who(0).form == FormKind::None);
    REQUIRE_FALSE(f.who(0).form_lock_zones.empty());
    const uint64_t locked = f.c->hash();
    auto& st = const_cast<rules5e::EncounterState&>(f.c->state());
    for (auto& c : st.combatants) if (c.id == f.id(0)) {
        const auto zones = c.form_lock_zones;
        c.form_lock_zones.clear();
        CHECK(f.c->hash() != locked);   // 0xEA is absent once nothing is locked
        c.form_lock_zones = zones;
        CHECK(f.c->hash() == locked);
    }
    CHECK(f.use(f.id(0), fid, 2).error == "can't assume a different form until you leave the light");
    CHECK(f.c->hash() == locked);
    Command out;
    out.kind = CommandKind::Step;
    out.to = {6, 4};
    REQUIRE(f.settle(f.c->submit(out)).ok);
    CHECK(f.who(0).form_lock_zones.empty());
    CHECK(f.c->hash() != locked);
    REQUIRE(f.use(f.id(0), fid, 2).ok);

    // The oni (trait false) walks into the same light and is not reverted or locked.
    f.end_turn();
    f.advance_to(f.id(2));
    for (Vec2i to : {Vec2i{7, 6}, Vec2i{8, 5}, Vec2i{8, 4}}) {
        Command step;
        step.kind = CommandKind::Step;
        step.to = to;
        auto r = f.settle(f.c->submit(step));
        REQUIRE(r.ok);
    }
    CHECK(f.who(2).form == FormKind::Shapechanger);
    CHECK(f.who(2).form_lock_zones.empty());
    f.check_replay();
}

TEST_CASE("Moonbeam B7: a failed save in the true form locks, and 0xEA is absent after leaving") {
    ContentLibrary lib = library();
    const uint32_t fid = shape_feature(*lib.find(kLycan));
    Fight f(lib, {{kLycan, {4, 4}}, {kMage, {2, 2}}});
    f.advance_to(f.id(1));
    Command beam;
    beam.request = {f.id(1), ActionKind::CastSpell, f.id(1)};
    beam.request.spell_id = spell_id_of("test.spell.moonbeam");
    beam.request.spell_level = 2;
    beam.request.has_zone_dest = true;
    beam.request.zone_x = 8;
    beam.request.zone_y = 4;
    REQUIRE(f.settle(f.c->submit(beam)).ok);
    f.end_turn();
    f.advance_to(f.id(0));
    CHECK(f.who(0).form == FormKind::None);
    const int mark = int(f.c->events().size());
    for (int x : {5, 6, 7}) {
        Command step;
        step.kind = CommandKind::Step;
        step.to = {x, 4};
        REQUIRE(f.settle(f.c->submit(step)).ok);
    }
    CHECK(f.index_of(EventKind::Reverted, mark) < 0);
    CHECK(f.who(0).form == FormKind::None);
    REQUIRE_FALSE(f.who(0).form_lock_zones.empty());
    const uint64_t locked = f.c->hash();
    auto& st = const_cast<rules5e::EncounterState&>(f.c->state());
    for (auto& c : st.combatants) if (c.id == f.id(0)) {
        const auto zones = c.form_lock_zones;
        c.form_lock_zones.clear();
        CHECK(f.c->hash() != locked);
        c.form_lock_zones = zones;
        CHECK(f.c->hash() == locked);
    }
    CHECK(f.use(f.id(0), fid, 1).error == "can't assume a different form until you leave the light");
    CHECK(f.c->hash() == locked);
    Command out;
    out.kind = CommandKind::Step;
    out.to = {6, 4};
    REQUIRE(f.settle(f.c->submit(out)).ok);
    CHECK(f.who(0).form_lock_zones.empty());
    CHECK(f.c->hash() != locked);
    REQUIRE(f.use(f.id(0), fid, 1).ok);
    f.check_replay();
}

TEST_CASE("shapechanger: a form keeps each loadout attack link on its attack id") {
    ContentLibrary lib = library();
    auto item = lib.add_item(load_json("content/packs/srd51.core/items/spear.json"));
    INFO(item.value_or(""));
    REQUIRE_FALSE(item);
    Json m = lycan();
    m["id"] = "test.monster.lycan_gear";
    m["actions"][0]["weapon"] = "srd51.item.spear";
    m["equipment"] = Json::array({{{"item", "srd51.item.spear"}, {"equipped", true}}});
    auto added = lib.add(m, "monster");
    INFO(added.value_or(""));
    REQUIRE_FALSE(added);
    const uint32_t fid = shape_feature(*lib.find("test.monster.lycan_gear"));
    world::Chunk chunk = arena({{"test.monster.lycan_gear", {4, 4}}, {kMage, {8, 8}}});
    ecs::Registry reg;
    std::string err;
    auto c = Combat::create(reg, chunk, lib, 1, CombatOptions{true}, &err);
    INFO(err);
    REQUIRE(c);
    const CombatantId me = chunk.spawns[0].stable_id;
    const rules5e::ItemDef* spear_def = c->item_defs()->find("srd51.item.spear");
    REQUIRE(spear_def);
    const uint32_t spear = spear_def->id;
    const rules5e::Loadout* born = c->loadout(me);
    REQUIRE(born);
    REQUIRE(born->view.attacks.size() == 1);
    CHECK(born->view.attacks[0].def == spear);
    REQUIRE_FALSE(born->hit_adjust.empty());
    const int8_t hit = born->hit_adjust[0];
    auto settle = [&](SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    };
    auto advance = [&](CombatantId w) {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != w; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(settle(c->submit(e)).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == w);
    };
    advance(me);
    Command use;
    use.request = {me, ActionKind::UseFeature};
    use.request.feature_id = fid;
    use.request.form_archetype = 1;
    REQUIRE(settle(c->submit(use)).ok);
    CHECK(rules5e::find(c->state(), me)->attacks[0].id == "bite");
    const rules5e::Loadout* mid = c->loadout(me);
    REQUIRE(mid);
    CHECK(mid->view.attacks.empty());
    bool remembered = false;
    for (const auto& row : mid->attack_rows)
        remembered = remembered || (row.id == "spear" && row.link.def == spear && row.hit == hit);
    CHECK(remembered);
    Command done;
    done.request = {me, ActionKind::EndTurn};
    REQUIRE(settle(c->submit(done)).ok);
    advance(me);
    Command back;
    back.request = {me, ActionKind::Revert};
    REQUIRE(settle(c->submit(back)).ok);
    const rules5e::Loadout* restored = c->loadout(me);
    REQUIRE(restored);
    REQUIRE(restored->view.attacks.size() == 1);
    CHECK(restored->view.attacks[0].def == spear);
    REQUIRE_FALSE(restored->hit_adjust.empty());
    CHECK(restored->hit_adjust[0] == hit);
    CHECK(rules5e::find(c->state(), me)->attacks[0].id == "spear");
}

ContentLibrary pack_lib() {
    ContentLibrary lib;
    for (const char* m : {"werewolf", "wererat", "wereboar", "weretiger", "werebear", "succubus", "oni", "mimic"}) {
        auto e = lib.add(load_json(std::string("content/packs/srd51.core/monsters/") + m + ".json"), "monster");
        INFO(m);
        INFO(e.value_or(""));
        REQUIRE_FALSE(e);
    }
    auto foe = lib.add(load_json("content/packs/sample.vertical_slice/characters/fighter_1.json"), "character");
    INFO(foe.value_or(""));
    REQUIRE_FALSE(foe);
    auto spear = lib.add_item(load_json("content/packs/srd51.core/items/spear.json"));
    INFO(spear.value_or(""));
    REQUIRE_FALSE(spear);
    return lib;
}
bool legal_multi(const Fight& f, CombatantId a) {
    for (const auto& r : rules5e::legal_actions(f.c->state()))
        if (r.actor == a && r.kind == ActionKind::Attack && r.multiattack != 0) return true;
    return false;
}
bool trigger_owned(const rules5e::Combatant& c, const char* owner) {
    const uint32_t id = spell_id_of(owner);
    for (const auto& t : c.triggers) if (t.owner_id == id) return true;
    return false;
}
void set_ac(Fight& f, CombatantId id, int ac) {
    auto& st = const_cast<rules5e::EncounterState&>(f.c->state());
    for (auto& c : st.combatants) if (c.id == id) c.ac = int8_t(ac);
}
// Five feet away, then five feet back: 30 ft moved, adjacent again, enough for a 15 ft charge.
int attack_fires(Fight& f, CombatantId me, CombatantId foe, const char* attack) {
    int x = 7;
    for (int step_x : {6, 5, 4, 5, 6, 7}) {
        Command step;
        step.kind = CommandKind::Step;
        step.to = {step_x, 4};
        auto r = f.settle(f.c->submit(step));
        if (!r.ok) return -2;
        x = step_x;
    }
    (void)x;
    const int idx = [&] {
        const auto& c = *rules5e::find(f.c->state(), me);
        for (int i = 0; i < int(c.attacks.size()); ++i) if (c.attacks[i].id == attack) return i;
        return -1;
    }();
    if (idx < 0) return -2;
    const int mark = int(f.c->events().size());
    Command atk;
    atk.request = {me, ActionKind::Attack, foe, uint8_t(idx)};
    auto r = f.settle(f.c->submit(atk));
    if (!r.ok) return -2;
    bool hit = false;
    int fires = 0;
    const auto& ev = f.c->events();
    for (int i = mark; i < int(ev.size()); ++i) {
        const auto& e = ev[std::size_t(i)];
        if (e.kind != SimEvent::Kind::Rules || e.rules.actor != me) continue;
        if (e.rules.kind == EventKind::AttackResolved && (e.rules.c & 1)) hit = true;
        if (e.rules.kind == EventKind::FeatureTriggered) ++fires;
    }
    return hit ? fires : -1;
}

TEST_CASE("n9: a shape's AC stands while the form is active and comes back on revert") {
    ContentLibrary lib = pack_lib();
    const uint32_t fid = shape_feature(*lib.find("srd51.monster.werewolf"));
    REQUIRE(fid != 0);
    world::Chunk chunk = arena({{"srd51.monster.werewolf", {4, 4}}, {"srd51.character.fighter_1", {8, 8}}});
    ecs::Registry reg;
    std::string err;
    auto c = Combat::create(reg, chunk, lib, 1, CombatOptions{true}, &err);
    INFO(err);
    REQUIRE(c);
    const CombatantId me = chunk.spawns[0].stable_id;
    CHECK(rules5e::find(c->state(), me)->ac == 11);
    auto settle = [&](SubmitResult r) {
        while (r.ok && r.needs) r = c->decide({r.needs->window_seq, false, 0});
        return r;
    };
    auto advance = [&](CombatantId w) {
        for (int i = 0; i < 8 && rules5e::current_actor(c->state()) != w; ++i) {
            Command e;
            e.request = {rules5e::current_actor(c->state()), ActionKind::EndTurn};
            REQUIRE(settle(c->submit(e)).ok);
        }
        REQUIRE(rules5e::current_actor(c->state()) == w);
    };
    advance(me);
    Command use;
    use.request = {me, ActionKind::UseFeature};
    use.request.feature_id = fid;
    use.request.form_archetype = 1;   // hybrid, printed AC 12
    auto used = settle(c->submit(use));
    INFO(used.error);
    REQUIRE(used.ok);
    CHECK(rules5e::find(c->state(), me)->form == FormKind::Shapechanger);
    CHECK(rules5e::find(c->state(), me)->ac == 12);
    const rules5e::Loadout* lo = c->loadout(me);
    REQUIRE(lo);
    REQUIRE(lo->view.main.instance != 0);
    Command stow;
    stow.request = {me, ActionKind::UseObject};
    stow.request.equip_op = uint8_t(rules5e::EquipOp::Stow);
    stow.request.equip_item = lo->view.main.instance;
    auto stowed = settle(c->submit(stow));
    INFO(stowed.error);
    REQUIRE(stowed.ok);   // apply_equip calls recompute_derived
    CHECK(rules5e::find(c->state(), me)->ac == 12);
    auto& st = const_cast<rules5e::EncounterState&>(c->state());
    recompute_derived(st, me, *c->item_defs());
    CHECK(rules5e::find(c->state(), me)->form == FormKind::Shapechanger);
    CHECK(rules5e::find(c->state(), me)->ac == 12);
    Command done;
    done.request = {me, ActionKind::EndTurn};
    REQUIRE(settle(c->submit(done)).ok);
    advance(me);
    Command back;
    back.request = {me, ActionKind::Revert};
    REQUIRE(settle(c->submit(back)).ok);
    CHECK(rules5e::find(c->state(), me)->form == FormKind::None);
    CHECK(rules5e::find(c->state(), me)->ac == 11);
    recompute_derived(st, me, *c->item_defs());
    CHECK(rules5e::find(c->state(), me)->ac == 11);
}

TEST_CASE("shapechanger pack: werewolf, werebear, succubus, and oni forms") {
    ContentLibrary lib = pack_lib();
    Fight wolf(lib, {{"srd51.monster.werewolf", {4, 4}}, {"srd51.character.fighter_1", {8, 8}}});
    const uint32_t wfid = shape_feature(*lib.find("srd51.monster.werewolf"));
    wolf.advance_to(wolf.id(0));
    CHECK(legal_attack(wolf, wolf.id(0), "spear"));
    CHECK(legal_multi(wolf, wolf.id(0)));   // SRD: one with its bite and one with its claws or spear
    CHECK(wolf.who(0).multiattacks.size() == 3);
    CHECK_FALSE(legal_attack(wolf, wolf.id(0), "bite"));
    CHECK_FALSE(has_attack(wolf.who(0), "bite"));
    CHECK(wolf.who(0).ac == 11);
    CHECK(wolf.who(0).speed_ft == 30);
    REQUIRE(wolf.use(wolf.id(0), wfid, 1).ok);
    CHECK(has_attack(wolf.who(0), "bite"));
    CHECK(has_attack(wolf.who(0), "claws"));
    CHECK_FALSE(has_attack(wolf.who(0), "spear"));
    CHECK(wolf.who(0).ac == 12);
    CHECK(wolf.who(0).multiattacks.size() == 2);   // bite then claws, and claws then bite
    wolf.end_turn();
    wolf.advance_to(wolf.id(0));
    CHECK(legal_attack(wolf, wolf.id(0), "bite"));
    CHECK(legal_attack(wolf, wolf.id(0), "claws"));
    CHECK(legal_multi(wolf, wolf.id(0)));
    CHECK_FALSE(legal_attack(wolf, wolf.id(0), "spear"));
    REQUIRE(wolf.use(wolf.id(0), wfid, 2).ok);
    CHECK(has_attack(wolf.who(0), "bite"));
    CHECK_FALSE(has_attack(wolf.who(0), "claws"));
    CHECK_FALSE(has_attack(wolf.who(0), "spear"));
    CHECK(wolf.who(0).multiattacks.empty());
    CHECK(wolf.who(0).ac == 12);
    CHECK(wolf.who(0).speed_ft == 40);
    wolf.end_turn();
    wolf.advance_to(wolf.id(0));
    CHECK(legal_attack(wolf, wolf.id(0), "bite"));
    CHECK_FALSE(legal_attack(wolf, wolf.id(0), "claws"));
    CHECK_FALSE(legal_multi(wolf, wolf.id(0)));

    Fight bear(lib, {{"srd51.monster.werebear", {4, 4}}, {"srd51.character.fighter_1", {10, 10}}});
    const uint32_t bfid = shape_feature(*lib.find("srd51.monster.werebear"));
    CHECK(bear.who(0).climb_ft == 0);
    CHECK(bear.who(0).speed_ft == 30);
    bear.advance_to(bear.id(0));
    REQUIRE(bear.use(bear.id(0), bfid, 1).ok);   // hybrid
    CHECK(bear.who(0).climb_ft == 30);
    CHECK(bear.who(0).speed_ft == 40);
    CHECK(bear.who(0).ac == 11);
    CHECK(bear.who(0).size == rules5e::Size::Large);
    bear.end_turn();
    bear.advance_to(bear.id(0));
    REQUIRE(bear.use(bear.id(0), bfid, 2).ok);   // bear
    CHECK(bear.who(0).climb_ft == 30);
    CHECK(bear.who(0).speed_ft == 40);

    Fight succ(lib, {{"srd51.monster.succubus", {4, 4}}, {"srd51.character.fighter_1", {8, 8}}});
    const uint32_t sfid = shape_feature(*lib.find("srd51.monster.succubus"));
    CHECK(succ.who(0).shapechanger);
    CHECK(succ.who(0).fly_ft == 60);
    CHECK(has_attack(succ.who(0), "claw"));
    succ.advance_to(succ.id(0));
    REQUIRE(succ.use(succ.id(0), sfid, 1).ok);
    CHECK(succ.who(0).fly_ft == 0);
    CHECK(succ.who(0).speed_ft == 30);
    CHECK(succ.who(0).size == rules5e::Size::Small);
    CHECK_FALSE(has_attack(succ.who(0), "claw"));
    succ.end_turn();
    succ.advance_to(succ.id(0));
    REQUIRE(succ.use(succ.id(0), sfid, 2).ok);
    CHECK(succ.who(0).fly_ft == 0);
    CHECK(succ.who(0).size == rules5e::Size::Medium);
    CHECK_FALSE(has_attack(succ.who(0), "claw"));

    Fight oni(lib, {{"srd51.monster.oni", {4, 4}}, {"srd51.character.fighter_1", {10, 10}}});
    const uint32_t ofid = shape_feature(*lib.find("srd51.monster.oni"));
    CHECK_FALSE(oni.who(0).shapechanger);
    const auto* born = attack_named(oni.who(0), "glaive");
    REQUIRE(born);
    CHECK(born->damage == rules5e::DiceExpr{2, 10, 4});
    CHECK(has_attack(oni.who(0), "claw"));
    oni.advance_to(oni.id(0));
    REQUIRE(oni.use(oni.id(0), ofid, 2).ok);   // medium
    const auto* mid = attack_named(oni.who(0), "glaive");
    REQUIRE(mid);
    CHECK(mid->damage == rules5e::DiceExpr{1, 10, 4});
    CHECK_FALSE(has_attack(oni.who(0), "claw"));
    CHECK(oni.who(0).size == rules5e::Size::Medium);
    oni.end_turn();
    oni.advance_to(oni.id(0));
    REQUIRE(oni.use(oni.id(0), ofid, 3).ok);   // large giant
    const auto* giant = attack_named(oni.who(0), "glaive");
    REQUIRE(giant);
    CHECK(giant->damage == rules5e::DiceExpr{2, 10, 4});
    CHECK_FALSE(has_attack(oni.who(0), "claw"));
    oni.end_turn();
    oni.advance_to(oni.id(0));
    REQUIRE(oni.revert(oni.id(0)).ok);
    const auto* back = attack_named(oni.who(0), "glaive");
    REQUIRE(back);
    CHECK(back->damage == rules5e::DiceExpr{2, 10, 4});
    CHECK(has_attack(oni.who(0), "claw"));
}

TEST_CASE("shapechanger pack: mimic object form keeps the same statistics") {
    ContentLibrary lib = pack_lib();
    const Archetype& arch = *lib.find("srd51.monster.mimic");
    const uint32_t fid = shape_feature(arch);
    REQUIRE(fid != 0);
    Fight f(lib, {{"srd51.monster.mimic", {4, 4}}, {"srd51.character.fighter_1", {5, 4}}});
    CHECK(f.c->in_true_form(f.id(0)));
    CHECK(f.c->current_shape_id(f.id(0)).empty());
    CHECK(f.who(0).form == FormKind::None);
    CHECK(f.who(0).shapechanger);

    auto same_stats = [](const rules5e::Combatant& c) {
        CHECK(c.size == rules5e::Size::Medium);
        CHECK(c.creature_type == rules5e::CreatureType::Monstrosity);
        CHECK(c.ac == 12);
        CHECK(c.speed_ft == 15);
        CHECK(c.abilities[rules5e::Ability::Str] == 17);
        CHECK(c.abilities[rules5e::Ability::Dex] == 12);
        CHECK(c.abilities[rules5e::Ability::Con] == 15);
        CHECK(c.abilities[rules5e::Ability::Int] == 5);
        CHECK(c.abilities[rules5e::Ability::Wis] == 13);
        CHECK(c.abilities[rules5e::Ability::Cha] == 8);
        CHECK((c.immunities & rules5e::bit(rules5e::DamageType::Acid)) != 0);
        CHECK((c.condition_immunities & rules5e::bit(rules5e::Condition::Prone)) != 0);
        const auto* pseudo = attack_named(c, "pseudopod");
        REQUIRE(pseudo);
        CHECK(pseudo->to_hit == 5);
        CHECK(pseudo->damage == rules5e::DiceExpr{1, 8, 3});
        CHECK(pseudo->type == rules5e::DamageType::Bludgeoning);
        CHECK(pseudo->extra_damage.empty());
        const auto* bite = attack_named(c, "bite");
        REQUIRE(bite);
        CHECK(bite->to_hit == 5);
        CHECK(bite->damage == rules5e::DiceExpr{1, 8, 3});
        CHECK(bite->type == rules5e::DamageType::Piercing);
        REQUIRE(bite->extra_damage.size() == 1);
        CHECK(bite->extra_damage[0].dice == rules5e::DiceExpr{1, 8, 0});
        CHECK(bite->extra_damage[0].type == rules5e::DamageType::Acid);
        CHECK(c.hp_max == 58);
    };
    same_stats(f.who(0));
    CHECK(f.who(0).hp == 58);

    f.advance_to(f.id(0));
    CHECK(f.c->state().budget.action);
    REQUIRE(f.use(f.id(0), fid, 1).ok);
    CHECK_FALSE(f.c->state().budget.action);
    CHECK_FALSE(f.c->in_true_form(f.id(0)));
    CHECK(f.c->current_shape_id(f.id(0)) == "object");
    CHECK(f.who(0).form == FormKind::Shapechanger);
    same_stats(f.who(0));
    CHECK(f.who(0).hp == 58);

    // Adhesive is description only, so a Pseudopod hit in object form does not grapple.
    f.end_turn();
    f.advance_to(f.id(0));
    const int foe_hp = f.who(1).hp;
    bool pseudo_hit = false;
    for (int turn = 0; turn < 40 && !pseudo_hit; ++turn) {
        if (turn != 0) {
            f.end_turn();
            f.advance_to(f.id(0));
        }
        const int idx = [&] {
            const auto& me = f.who(0);
            for (int i = 0; i < int(me.attacks.size()); ++i)
                if (me.attacks[std::size_t(i)].id == "pseudopod") return i;
            return -1;
        }();
        REQUIRE(idx >= 0);
        Command atk;
        atk.request = {f.id(0), ActionKind::Attack, f.id(1), uint8_t(idx)};
        REQUIRE(f.settle(f.c->submit(atk)).ok);
        pseudo_hit = f.who(1).hp < foe_hp;
        if (!pseudo_hit) f.end_turn();
    }
    REQUIRE(pseudo_hit);
    REQUIRE(f.who(1).hp < foe_hp);
    CHECK(f.c->current_shape_id(f.id(0)) == "object");
    CHECK_FALSE(f.who(1).has(rules5e::Condition::Grappled));

    f.end_turn();
    f.advance_to(f.id(1));
    const int hp_before = f.who(0).hp;
    bool hit = false;
    for (int turn = 0; turn < 12 && !hit; ++turn) {
        if (turn != 0) {
            f.end_turn();
            f.advance_to(f.id(1));
        }
        const int idx = [&] {
            const auto& foe = f.who(1);
            for (int i = 0; i < int(foe.attacks.size()); ++i)
                if (foe.attacks[std::size_t(i)].id == "longsword") return i;
            return -1;
        }();
        REQUIRE(idx >= 0);
        Command atk;
        atk.request = {f.id(1), ActionKind::Attack, f.id(0), uint8_t(idx)};
        REQUIRE(f.settle(f.c->submit(atk)).ok);
        hit = f.who(0).hp < hp_before;
        if (!hit) f.end_turn();
    }
    REQUIRE(hit);
    const int wounded = f.who(0).hp;
    CHECK(wounded < 58);
    CHECK(f.who(0).hp_max == 58);
    CHECK(f.c->current_shape_id(f.id(0)) == "object");

    f.end_turn();
    f.advance_to(f.id(0));
    auto same = f.use(f.id(0), fid, 1);
    CHECK_FALSE(same.ok);
    CHECK(same.error == "already in that form");
    CHECK(f.c->state().budget.action);
    CHECK(f.c->current_shape_id(f.id(0)) == "object");

    CHECK(f.c->state().budget.action);
    REQUIRE(f.revert(f.id(0)).ok);
    CHECK_FALSE(f.c->state().budget.action);
    CHECK(f.c->in_true_form(f.id(0)));
    CHECK(f.c->current_shape_id(f.id(0)).empty());
    CHECK(f.who(0).form == FormKind::None);
    same_stats(f.who(0));
    CHECK(f.who(0).hp == wounded);
    CHECK(f.who(0).hp_max == 58);
    f.check_replay();

    Fight death(lib, {{"srd51.monster.mimic", {4, 4}}, {"srd51.character.fighter_1", {5, 4}}}, 2);
    death.advance_to(death.id(0));
    REQUIRE(death.use(death.id(0), fid, 1).ok);
    CHECK(death.c->current_shape_id(death.id(0)) == "object");
    death.end_turn();
    death.advance_to(death.id(1));
    const int mark = int(death.c->events().size());
    bool died = false;
    for (int turn = 0; turn < 24 && !died; ++turn) {
        if (turn != 0) {
            death.end_turn();
            death.advance_to(death.id(1));
        }
        const int idx = [&] {
            const auto& foe = death.who(1);
            for (int i = 0; i < int(foe.attacks.size()); ++i)
                if (foe.attacks[std::size_t(i)].id == "longsword") return i;
            return -1;
        }();
        REQUIRE(idx >= 0);
        Command atk;
        atk.request = {death.id(1), ActionKind::Attack, death.id(0), uint8_t(idx)};
        REQUIRE(death.settle(death.c->submit(atk)).ok);
        died = death.who(0).dead || death.who(0).hp <= 0;
        if (!died) death.end_turn();
    }
    REQUIRE(died);
    const int rev = death.index_of(EventKind::Reverted, mark);
    const int dead = death.index_of(EventKind::CombatantDied, mark);
    REQUIRE(rev >= 0);
    REQUIRE(dead > rev);
    CHECK(death.c->events()[std::size_t(rev)].rules.b == 4);
    CHECK(death.who(0).form == FormKind::None);
    death.check_replay();
}

TEST_CASE("shapechanger pack: wereboar Charge and weretiger Pounce fire only in the proper forms") {
    ContentLibrary lib = pack_lib();
    auto run = [&](const char* monster, uint8_t form, const char* attack, bool expect_rider, bool expect_fire) {
        Fight f(lib, {{monster, {7, 4}}, {"srd51.character.fighter_1", {8, 4}}});
        set_ac(f, f.id(1), 0);
        const uint32_t fid = shape_feature(*lib.find(monster));
        f.advance_to(f.id(0));
        if (form != 0) REQUIRE(f.use(f.id(0), fid, form).ok);
        f.end_turn();
        f.advance_to(f.id(0));
        CHECK(trigger_owned(f.who(0), attack) == expect_rider);
        bool saw_hit = false;
        int fires = 0;
        for (int turn = 0; turn < 8 && !saw_hit; ++turn) {
            if (turn != 0) f.advance_to(f.id(0));
            const int n = attack_fires(f, f.id(0), f.id(1), attack);
            REQUIRE(n != -2);
            if (n >= 0) { saw_hit = true; fires = n; break; }
            if (f.c->state().ended) break;
            f.end_turn();
        }
        REQUIRE(saw_hit);
        if (expect_fire) CHECK(fires > 0);
        else CHECK(fires == 0);
    };
    run("srd51.monster.wereboar", 0, "maul", false, false);     // true form: no tusks, no Charge
    run("srd51.monster.wereboar", 1, "maul", false, false);     // hybrid maul does not charge
    run("srd51.monster.wereboar", 1, "tusks", true, true);      // hybrid tusks
    run("srd51.monster.wereboar", 2, "tusks", true, true);      // boar
    run("srd51.monster.weretiger", 0, "scimitar", false, false);
    run("srd51.monster.weretiger", 1, "claw", true, true);      // hybrid
    Fight tiger(lib, {{"srd51.monster.weretiger", {4, 4}}, {"srd51.character.fighter_1", {10, 4}}});
    const uint32_t tfid = shape_feature(*lib.find("srd51.monster.weretiger"));
    CHECK_FALSE(trigger_owned(tiger.who(0), "claw"));
    tiger.advance_to(tiger.id(0));
    REQUIRE(tiger.use(tiger.id(0), tfid, 2).ok);   // Large tiger: the rider is on, and the form fits
    CHECK(trigger_owned(tiger.who(0), "claw"));
    CHECK_FALSE(has_attack(tiger.who(0), "scimitar"));
    CHECK(tiger.who(0).speed_ft == 40);
    CHECK(tiger.who(0).size == rules5e::Size::Large);
}

std::vector<std::string> option_attacks(const rules5e::Combatant& c, const char* id) {
    std::vector<std::string> out;
    for (const auto& m : c.multiattacks) if (m.id == id)
        for (uint8_t i : m.attacks) out.emplace_back(c.attacks[i].id);
    return out;
}

TEST_CASE("versatile grip is the spear's attack id, so the true-form subset still links two hands") {
    // The pack werewolf's 1d6 spear is the one-hand row, so it does not carry properties versatile.
    // This fixture is the attack-id regression: bite and claws precede the versatile spear, and true_form keeps only the spear.
    ContentLibrary lib = pack_lib();
    const Archetype* wolf = lib.find("srd51.monster.werewolf");
    REQUIRE(wolf);
    CHECK(wolf->two_handed_grip.empty());
    Json m = lycan();
    m["id"] = "test.monster.grip";
    m["actions"] = Json::array({
        melee("bite", "1d4+1", 3),
        melee("claws", "1d4+1", 3),
        melee("spear", "1d8+3", 5, {{"weapon", "srd51.item.spear"}, {"properties", Json::array({"versatile"})}})});
    m.erase("equipment");
    if (m.contains("armor_class") && m["armor_class"].is_object()) m["armor_class"].erase("note");
    m["equipment"] = Json::array({{{"item", "srd51.item.spear"}, {"equipped", true}}});
    auto added = lib.add(m, "monster");
    INFO(added.value_or(""));
    REQUIRE_FALSE(added);
    const Archetype* grip = lib.find("test.monster.grip");
    REQUIRE(grip);
    CHECK(grip->two_handed_grip == std::vector<std::string>{"spear"});
    world::Chunk gchunk = arena({{"test.monster.grip", {4, 4}}, {"srd51.character.fighter_1", {5, 4}}});
    ecs::Registry greg;
    std::string err;
    auto g = Combat::create(greg, gchunk, lib, 1, CombatOptions{true}, &err);
    INFO(err);
    REQUIRE(g);
    const CombatantId gid = gchunk.spawns[0].stable_id;
    const auto& gborn = *rules5e::find(g->state(), gid);
    const rules5e::Loadout* glo = g->loadout(gid);
    REQUIRE(glo);
    REQUIRE(gborn.attacks.size() == 1);
    CHECK(gborn.attacks[0].id == "spear");
    CHECK(glo->view.attacks[0].use == rules5e::WeaponUse::TwoHands);
    Command gcmd = next_command(*g, gchunk.spawns[1].stable_id);
    CHECK(gcmd.request.kind == ActionKind::Attack);
    CHECK(gborn.attacks[gcmd.request.attack_index].id == "spear");
    CHECK(gcmd.request.two_handed_grip);
}

TEST_CASE("shapechanger pack: wererat darkvision is the rat form only, and both one-of-each orders are legal") {
    ContentLibrary lib = pack_lib();
    const uint32_t fid = shape_feature(*lib.find("srd51.monster.wererat"));
    REQUIRE(fid != 0);
    Fight rat(lib, {{"srd51.monster.wererat", {4, 4}}, {"srd51.character.fighter_1", {8, 8}}});
    CHECK(rat.who(0).darkvision_ft == 0);
    CHECK(option_attacks(rat.who(0), "shortsword_hand_crossbow") == std::vector<std::string>{"shortsword", "hand_crossbow"});
    CHECK(option_attacks(rat.who(0), "hand_crossbow_shortsword") == std::vector<std::string>{"hand_crossbow", "shortsword"});
    CHECK(option_attacks(rat.who(0), "bite_shortsword").empty());
    rat.advance_to(rat.id(0));
    REQUIRE(rat.use(rat.id(0), fid, 1).ok);   // hybrid: still no darkvision
    CHECK(rat.who(0).darkvision_ft == 0);
    CHECK(rat.who(0).size == rules5e::Size::Medium);
    CHECK(option_attacks(rat.who(0), "hand_crossbow_shortsword") == std::vector<std::string>{"hand_crossbow", "shortsword"});
    CHECK(option_attacks(rat.who(0), "bite_shortsword") == std::vector<std::string>{"bite", "shortsword"});
    rat.end_turn();
    rat.advance_to(rat.id(0));
    REQUIRE(rat.use(rat.id(0), fid, 2).ok);   // rat
    CHECK(rat.who(0).darkvision_ft == 60);
    CHECK(rat.who(0).size == rules5e::Size::Small);
    CHECK(rat.who(0).multiattacks.empty());
    rat.end_turn();
    rat.advance_to(rat.id(0));
    REQUIRE(rat.revert(rat.id(0)).ok);
    CHECK(rat.who(0).darkvision_ft == 0);
}

TEST_CASE("shapechanger pack: werewolf humanoid is two spears, hybrid is bite and claws, wolf has no Multiattack") {
    ContentLibrary lib = pack_lib();
    Fight wolf(lib, {{"srd51.monster.werewolf", {4, 4}}, {"srd51.character.fighter_1", {8, 8}}});
    CHECK(option_attacks(wolf.who(0), "spear_x2") == std::vector<std::string>{"spear", "spear"});
    CHECK(option_attacks(wolf.who(0), "spear_two_handed_x2") == std::vector<std::string>{"spear_two_handed", "spear_two_handed"});
    CHECK(option_attacks(wolf.who(0), "spear_thrown_x2") == std::vector<std::string>{"spear_thrown", "spear_thrown"});
    CHECK(option_attacks(wolf.who(0), "bite_claws").empty());
    const uint32_t fid = shape_feature(*lib.find("srd51.monster.werewolf"));
    wolf.advance_to(wolf.id(0));
    REQUIRE(wolf.use(wolf.id(0), fid, 1).ok);
    CHECK(option_attacks(wolf.who(0), "bite_claws") == std::vector<std::string>{"bite", "claws"});
    CHECK(option_attacks(wolf.who(0), "claws_bite") == std::vector<std::string>{"claws", "bite"});
    CHECK(option_attacks(wolf.who(0), "spear_x2").empty());
    for (const auto& a : wolf.who(0).attacks) CHECK(std::string(a.id).rfind("spear", 0) != 0);
    wolf.end_turn();
    wolf.advance_to(wolf.id(0));
    REQUIRE(wolf.use(wolf.id(0), fid, 2).ok);
    CHECK(wolf.who(0).multiattacks.empty());
    CHECK_FALSE(legal_multi(wolf, wolf.id(0)));
}
