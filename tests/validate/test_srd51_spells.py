#!/usr/bin/env python3
"""srd51.core spell@1 batch (spells refresh) vs the 5e-database table (ctest: content_validate_srd51_spells).

`data/srd51_spells_5e_database_a6212be.json` holds fields copied from 5e-bits/5e-database commit a6212be
(src/2014/en/5e-SRD-Spells.json; SRD 5.1, CC-BY-4.0). The hunters-mark entry is removed: Hunter's Mark is PHB-only and
not in SRD 5.1. The rest of the file matches a6212be. For every spell in the table this asserts level, school, classes, casting time, range,
components, duration / concentration, damage dice and type at the base level, upcast / cantrip scaling, the save, the
attack type and the area. The mechanics the loaders read (forced_move push, teleport, timed modifiers) are pinned in
test_mechanics. docs/SRD_SPELLS_DEFERRED.md lists the authored / deferred split.
"""
from __future__ import annotations

import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACK = ROOT / "content/packs/srd51.core"
TABLE = json.loads((Path(__file__).parent / "data/srd51_spells_5e_database_a6212be.json").read_text(encoding="utf-8"))["spells"]
CAST = {"1 action": "action", "1 bonus action": "bonus_action", "1 reaction": "reaction"}


def load(idx):
    return json.loads((PACK / "spells" / f"{idx.replace('-', '_')}.json").read_text(encoding="utf-8"))


def dice_count(d):
    return int(re.match(r"(\d+)d", d).group(1))


AREA_FROM_TEXT = {"hypnotic-pattern": {"shape": "cube", "size_ft": 30}}


DESCRIPTIVE = ("light", "thaumaturgy", "dancing-lights", "minor-illusion")   # §28 text-only cantrips


class SpellTable(unittest.TestCase):
    def test_every_spell_matches_the_table(self):
        for idx, t in TABLE.items():
            with self.subTest(spell=idx):
                d = load(idx)
                self.assertEqual(d["$schema"], "spell@1")
                self.assertEqual(d["id"], "srd51.spell." + idx.replace("-", "_"))
                self.assertEqual((d["name"].casefold(), d["level"], d["school"]), (t["name"].casefold(), t["level"], t["school"]))   # the mirror spells it "Protection From Energy"
                self.assertEqual(d["classes"], t["classes"])
                self.assertEqual(d["casting_time"]["kind"], CAST[t["casting_time"]])
                rng = d["range"]
                if t["range"] in ("Self", "Touch"):
                    self.assertEqual(rng, {"kind": t["range"].lower()})
                else:
                    self.assertEqual(rng, {"kind": "ranged", "feet": int(t["range"].split()[0])})
                comp = {k.upper() for k in ("v", "s", "m") if k in d["components"]}
                self.assertEqual(comp, set(t["components"]))
                if "material" in t:
                    self.assertEqual(d["components"]["m"]["text"].lower(), t["material"].rstrip(".").lower())
                du = d["duration"]
                self.assertEqual(du.get("concentration", False), t["concentration"])
                if t["duration"] == "Instantaneous":
                    self.assertEqual(du, {"kind": "instantaneous"})
                else:
                    n, unit = t["duration"].replace("Up to ", "").split()
                    self.assertEqual((du["kind"], du["amount"]), (unit.rstrip("s") + "s", int(n)))
                eff = d["effects"][0]
                if eff["kind"] == "descriptive":   # CONTENT_CONVENTIONS §28: text only (Light's Dex save is in the text, not modelled)
                    self.assertIn(idx, DESCRIPTIVE)
                    self.assertEqual(d["effects"], [{"kind": "descriptive"}])
                    self.assertNotIn("scaling", d)
                    self.assertNotIn("area", d)
                    continue
                self.assertNotIn(idx, DESCRIPTIVE)
                zone = eff.get("zone") if eff["kind"] == "zone" else None
                if zone is not None:   # zone spells: the save sits in the triggers, the area is the zone's shape
                    if "dc" in t:
                        saves = {tr["effect"]["ability"] for tr in zone["triggers"] if tr["effect"]["kind"] == "save"}
                        self.assertEqual(saves, {t["dc"]["ability"]})
                    if "area_of_effect" in t:
                        a = t["area_of_effect"]
                        self.assertEqual((zone["shape"], zone["size_ft"]), (a["type"], a["size"]))
                    self.assertNotIn("area", d)
                    continue
                if "damage_type" in t:
                    lv = t["damage_at"]
                    base = lv[str(min(int(k) for k in lv))]
                    if eff["kind"] == "apply_modifier":   # a damage rider (Divine Favor): no upcast in the SRD
                        m = eff["modifier"]
                        self.assertEqual((m["stat"], m["die"], m["damage_type"]), ("damage", base, t["damage_type"]))
                        self.assertNotIn("scaling", d)
                        continue
                    self.assertEqual(eff["damage"], {"dice": base, "type": t["damage_type"]})
                    if d["level"] == 0:
                        self.assertEqual(d["scaling"]["cantrip"], {"levels": [int(k) for k in sorted(lv, key=int)][1:], "adds": "dice"})
                    else:
                        step = dice_count(lv[str(d["level"] + 1)]) - dice_count(base)
                        self.assertEqual(d["scaling"]["upcast"], {"dice": step})
                if "dc" in t and eff["kind"] == "apply_modifier":   # 7.2ze Bane: the save gates the modifier (no damage, none on success)
                    self.assertEqual((eff["save"]["ability"], eff["save"]["dc"], t["dc"]["success"]), (t["dc"]["ability"], "caster", "none"))
                elif "dc" in t and eff["kind"] == "spell_attack":   # 7.2zi Ray of Enfeeblement: the rider's repeat save ends it
                    self.assertEqual((eff.get("hit_only"), d["effects"][1]["repeat_save"], t["dc"]["success"]), (True, {"ability": t["dc"]["ability"]}, "none"))
                elif "dc" in t:
                    self.assertEqual((eff["kind"], eff["ability"], eff.get("on_success", "none")), ("save", t["dc"]["ability"], t["dc"]["success"]))   # none: the default (condition / control saves)
                if "attack_type" in t:
                    self.assertEqual((eff["kind"], eff["attack"]), ("spell_attack", t["attack_type"]))
                if "area_of_effect" in t:
                    a = t["area_of_effect"]
                    self.assertEqual((d["area"]["shape"], d["area"]["size_ft"]), (a["type"], a["size"]))
                elif idx in AREA_FROM_TEXT:   # the mirror has no area_of_effect; the SRD text gives it
                    self.assertEqual(d["area"], AREA_FROM_TEXT[idx])
                else:
                    self.assertNotIn("area", d)

    def test_manifest(self):
        man = json.loads((PACK / "manifest.json").read_text(encoding="utf-8"))
        for idx in TABLE:
            self.assertIn(f"spells/{idx.replace('-', '_')}.json", man["contents"])

    def test_batch_3_mechanics(self):
        # Mage Armor: base AC 13 + Dex (ac_floor), 8 hours = 4800 rounds
        self.assertEqual(load("mage-armor")["effects"][0]["modifier"], {"stat": "ac", "ac_floor": 13, "ac_floor_dex": True,
                                                                     "applies_to": "target", "duration": {"kind": "rounds", "n": 4800}})
        # Divine Favor: weapon attacks only
        self.assertEqual(load("divine-favor")["effects"][0]["modifier"]["when"], [{"kind": "weapon_attack"}])
        # Moonbeam: Enter + StartTurn (one per turn, default group), shapechanger disadvantage, movable 60 ft for an action
        z = load("moonbeam")["effects"][0]["zone"]
        self.assertEqual((z["anchor"], z["height_ft"], z["move"]), ("point", 40, {"cost": "action", "feet": 60}))
        self.assertEqual([(tr["on"], tr["shapechanger_disadvantage"]) for tr in z["triggers"]],
                         [("zone_enter", True), ("zone_start_turn", True)])
        # Sleep: 5d8 pool (+2d8 per slot), unconscious, wakes on damage, undead skipped
        sl = load("sleep")
        self.assertEqual(sl["effects"], [{"kind": "hp_pool", "dice": "5d8", "condition": "unconscious", "ends_on_damage": True,
                                          "excludes_creature_type": ["undead"]}])
        self.assertEqual(sl["scaling"], {"upcast": {"dice": 2}})

    def test_mechanics(self):
        # Thunderwave: push 10 ft, failed saves only (R-G9 forced_move rider)
        self.assertEqual(load("thunderwave")["effects"][1], {"kind": "forced_move", "applies_to": "affected", "mode": "push", "feet": 10})
        self.assertEqual(load("lightning-bolt")["area"], {"shape": "line", "size_ft": 100, "width_ft": 5})
        self.assertEqual(load("misty-step")["effects"], [{"kind": "teleport", "max_feet": 30}])
        # Ray of Frost: -10 ft speed until the start of the caster's next turn, only on a hit
        rf = load("ray-of-frost")["effects"][1]
        self.assertEqual(rf["applies_to"], "affected")
        self.assertEqual(rf["modifier"], {"stat": "speed", "speed_scale": {"num": 1, "den": 1}, "speed_sub": 10, "applies_to": "target",
                                          "duration": {"kind": "until_start_of_caster_turn"}})
        self.assertEqual(load("shield-of-faith")["effects"][0]["modifier"],
                         {"stat": "ac", "bonus": 2, "applies_to": "target", "duration": {"kind": "concentration"}})
        self.assertEqual(load("barkskin")["effects"][0]["modifier"],
                         {"stat": "ac", "ac_floor": 16, "applies_to": "target", "duration": {"kind": "concentration"}})

    def test_next_roll_riders(self):
        # Rules #183 (7.2u): duration kinds 3 / 4, no_reactions / no_healing markers, subject_is_caster / owner_creature_type
        self.assertEqual(load("guiding-bolt")["effects"][1]["modifier"],
                         {"stat": "attacks_against", "mode": "advantage", "consume": "next_attack_against", "applies_to": "target",
                          "duration": {"kind": "until_end_of_caster_next_turn"}})
        self.assertEqual(load("vicious-mockery")["effects"][1]["modifier"],
                         {"stat": "attack_roll", "mode": "disadvantage", "consume": "next_attack", "applies_to": "target",
                          "duration": {"kind": "until_end_of_target_turn"}})
        self.assertEqual(load("shocking-grasp")["effects"][1]["modifier"],
                         {"stat": "no_reactions", "applies_to": "target", "duration": {"kind": "until_start_of_target_turn"}})
        ct = load("chill-touch")["effects"]
        self.assertEqual(ct[1]["modifier"], {"stat": "no_healing", "applies_to": "target", "duration": {"kind": "until_start_of_caster_turn"}})
        self.assertEqual(ct[2]["modifier"]["duration"], {"kind": "until_end_of_caster_next_turn"})
        self.assertEqual(ct[2]["modifier"]["when"], [{"kind": "owner_creature_type", "creature_types": ["undead"]}, {"kind": "subject_is_caster"}])
        for idx in ("guiding-bolt", "vicious-mockery", "shocking-grasp", "chill-touch"):
            self.assertTrue(all(e["applies_to"] == "affected" for e in load(idx)["effects"][1:]), idx)

    def test_control_spells(self):
        # Rules #188 (7.2v): control saves (Command word chosen at cast, Fear, Hideous Laughter)
        self.assertEqual(load("command")["effects"], [{"kind": "save", "ability": "wis", "control": "command",
                                                       "control_excludes_creature_types": ["undead"]}])
        self.assertEqual(load("command")["targets"], {"count": 1, "max_spread_ft": 30})
        self.assertEqual(load("command")["scaling"], {"upcast": {"targets": 1}})
        self.assertEqual(load("fear")["effects"], [{"kind": "save", "ability": "wis", "condition": "frightened", "control": "fear",
                                                    "repeat_save": "end_of_turn_unseen"}])
        self.assertEqual(load("hideous-laughter")["effects"], [{"kind": "save", "ability": "wis", "condition": "prone", "control": "laughter",
                                                                "control_min_int": 4, "repeat_save": "end_of_turn_or_damage_advantage"}])

    def test_spell_batch2(self):
        # Rules #228 (7.2zd): Sanctuary ward, Protection from Evil and Good attackers / condition_immunity_from, Aid max_hp_bonus
        self.assertEqual(load("sanctuary")["effects"], [{"kind": "apply_condition", "condition": "warded",
                                                         "ward": {"save": "wis", "on_fail": "retarget_or_lose"},
                                                         "ends_on": ["attack", "harmful_cast"]}])
        types = ["aberration", "celestial", "elemental", "fey", "fiend", "undead"]
        pfeg = load("protection-from-evil-and-good")
        self.assertEqual(pfeg["effects"][0], {"kind": "apply_modifier", "scope": {"from_types": types},
                                              "modifier": {"stat": "attack_roll", "mode": "disadvantage", "applies_to": "attackers",
                                                           "duration": {"kind": "concentration"}}})
        self.assertEqual(pfeg["effects"][1], {"kind": "condition_immunity_from", "conditions": ["charmed", "frightened"], "types": types, "possession": True})
        self.assertTrue(pfeg["components"]["m"]["consumed"])   # consumed with no cost_cp (#234): nothing is checked or removed
        self.assertNotIn("cost_cp", pfeg["components"]["m"])
        aid = load("aid")
        self.assertEqual(aid["effects"], [{"kind": "max_hp_bonus", "flat": 5, "per_slot_above": 5}])
        self.assertEqual(aid["targets"], {"count": 3})

    def test_spell_batch3(self):
        # Rules #237 (7.2ze): Bless / Bane sign + applies_to rolls (Bane's Cha save gate), Blindness/Deafness condition chosen
        for idx, sign in (("bless", "plus"), ("bane", "minus")):
            d = load(idx)
            self.assertEqual(d["effects"][0]["modifier"], {"stat": "attack_roll", "die": "1d4", "sign": sign, "applies_to": ["attack", "save"],
                                                           "duration": {"kind": "concentration"}})
            self.assertEqual((d["targets"], d["scaling"]), ({"count": 3}, {"upcast": {"targets": 1}}))
        self.assertEqual(load("bane")["effects"][0]["save"], {"ability": "cha", "dc": "caster"})
        self.assertNotIn("save", load("bless")["effects"][0])
        bd = load("blindness-deafness")
        self.assertEqual(bd["effects"], [{"kind": "save", "ability": "con", "condition": "chosen", "choices": ["blinded", "deafened"],
                                          "repeat_save": "end_of_turn"}])
        self.assertEqual(bd["scaling"], {"upcast": {"targets": 1}})

    def test_spell_imbue_mirror(self):
        # Rules #257 (7.2zf): weapon_imbue (Shillelagh, Magic Weapon) and duplicates (Mirror Image)
        self.assertEqual(load("shillelagh")["effects"], [{"kind": "weapon_imbue", "weapons": ["srd51.item.club", "srd51.item.quarterstaff"],
                                                         "ability": "spellcasting", "die": 8, "magical": True, "ends_on_release": True}])
        for item in ("club", "quarterstaff"):
            self.assertTrue((PACK / "items" / f"{item}.json").is_file())
        mw = load("magic-weapon")
        self.assertEqual(mw["effects"], [{"kind": "weapon_imbue", "magical": True, "magic_bonus": {"base": 1, "at_slot": [[4, 2], [6, 3]]},
                                          "requires_nonmagical": True}])
        self.assertEqual(mw["duration"], {"kind": "hours", "amount": 1, "concentration": True})
        self.assertNotIn("scaling", mw)   # the at_slot table is the upcast
        mi = load("mirror-image")
        e = dict(mi["effects"][0]); e.pop("description")
        self.assertEqual(e, {"kind": "duplicates", "count": 3, "thresholds": [11, 8, 6], "ac": {"base": 10, "ability": "dex"},
                             "exempt_senses": ["blindsight", "truesight"]})
        self.assertEqual((mi["range"], mi["duration"]), ({"kind": "self"}, {"kind": "minutes", "amount": 1}))
        for word in ("blind", "blindsight", "truesight", "exempt_senses", "dismiss"):
            self.assertIn(word, mi["effects"][0]["description"])
        # the negative-case strings are the loader's (rules5e_content spell_loader.cpp), verbatim
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        for msg in ("effect duplicates thresholds must not increase with the remaining count", "effect weapon_imbue at_slot slot levels must ascend",
                    "effect die must be one of 4, 6, 8, 10, 12", "effect weapon_imbue needs ability, die, magical or magic_bonus",
                    "effect weapon_imbue needs concentration or a rounds, minutes or hours duration",
                    "effect duplicates needs a rounds, minutes or hours duration", "effect duplicates is self only",
                    "effect thresholds must be exactly 3 integers 2..20", "magic_weapon: the weapon is already magical"):
            src = loader if msg != "magic_weapon: the weapon is already magical" else (ROOT / "engine/rules/src/encounter.cpp").read_text(encoding="utf-8")
            self.assertIn(f'"{msg}"', src, msg)
        for case in sorted((Path(__file__).parent / "cases").glob("*.expect")):
            if case.stem.startswith(("weapon_imbue_", "duplicates_")) and not case.read_text(encoding="utf-8").startswith("/"):
                self.assertIn(case.read_text(encoding="utf-8").strip(), loader, case.name)

    def test_spell_batch_zg(self):
        # Rules #263 (7.2zg): haste / slow, summon_weapon, temp_hp, spell_attack on_miss
        self.assertEqual(load("haste")["effects"], [{"kind": "haste"}])
        sl = load("slow")
        self.assertEqual(sl["effects"], [{"kind": "slow", "ability": "wis"}])
        self.assertEqual((sl["targets"], sl["area"]), ({"count": 6}, {"shape": "cube", "size_ft": 40}))
        for idx in ("haste", "slow", "heroism"):
            self.assertTrue(load(idx)["duration"]["concentration"])
        sw = load("spiritual-weapon")
        self.assertEqual(sw["effects"], [{"kind": "summon_weapon", "damage": {"dice": "1d8", "type": "force"}, "add_spellcasting_modifier": True,
                                          "upcast_every": 2, "reach_ft": 5, "move_ft": 20}])
        self.assertEqual((sw["casting_time"], sw["duration"], sw["scaling"]),
                         ({"kind": "bonus_action"}, {"kind": "minutes", "amount": 1}, {"upcast": {"dice": 1}}))
        self.assertEqual(load("false-life")["effects"], [{"kind": "temp_hp", "dice": "1d4+4", "per_slot_above": 5}])
        he = load("heroism")
        self.assertEqual(he["effects"], [{"kind": "temp_hp", "ability": "spellcasting", "per_turn": True, "condition_immunity": ["frightened"]}])
        self.assertEqual(he["scaling"], {"upcast": {"targets": 1}})
        aa = load("acid-arrow")
        self.assertEqual(aa["effects"][0]["on_miss"], "half")
        self.assertEqual(aa["effects"][1], {"kind": "delayed_damage", "applies_to": "affected", "damage": {"dice": "2d4", "type": "acid"},
                                            "expiry": {"kind": "until_end_of_target_next_turn"}})
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        for msg in ("effect haste needs concentration", "effect slow needs ability", "effect haste takes no ability",   # built as "effect " + kind
                    "effect on_miss must be half", "on_miss is only allowed on the first effect", "effect upcast_every must be an integer 1..9",
                    "effect reach_ft must be a positive multiple of 5", "effect move_ft must be a positive multiple of 5",
                    "effect summon_weapon needs concentration or a rounds, minutes or hours duration",
                    "effect temp_hp needs exactly one of dice or ability", "effect dice invalid", "effect ability must be spellcasting",
                    "effect per_slot_above must be an integer 1..50", "effect per_turn must be a boolean",
                    "effect condition_immunity must be a non-empty list of conditions", "effect condition_immunity items must be unique",
                    "effect temp_hp per_turn or condition_immunity needs concentration or a rounds, minutes or hours duration"):
            if msg == "effect haste needs concentration":
                self.assertIn('"effect " + kind + " needs concentration"', loader)
            else:
                self.assertIn(msg, loader, msg)

    def test_spell_batch_zg_rest(self):
        # Rules #263 (7.2zg) groups 5-9: the pack files carry the same mechanics as Rules' positive specimens
        fx = ROOT / "tests/validate/fixtures/spell_batch_zg"
        for idx in ("acid-arrow", "hellish-rebuke", "protection-from-energy", "blur", "faerie-fire", "hypnotic-pattern"):
            with self.subTest(spell=idx):
                d, f = load(idx), json.loads((fx / (idx.replace("-", "_") + ".json")).read_text(encoding="utf-8"))
                for k in ("casting_time", "range", "duration", "area", "targets", "scaling"):
                    self.assertEqual(d.get(k), f.get(k), k)
                strip = lambda effs: [{k: v for k, v in e.items() if k != "description"} for e in effs]
                self.assertEqual(strip(d["effects"]), strip(f["effects"]))
        self.assertEqual(load("acid-arrow")["scaling"], {"upcast": {"dice": 1}})   # slot 3: 5d4 up front, 3d4 later (Rules' C++ slot-3 test)
        self.assertEqual(load("hellish-rebuke")["casting_time"], {"kind": "reaction", "trigger": {"kind": "damaged", "requires_sight": True}})
        self.assertEqual(load("protection-from-energy")["effects"][0]["damage_type_choices"], ["acid", "cold", "fire", "lightning", "thunder"])
        self.assertEqual(load("blur")["effects"][0]["exempt_senses"], ["blindsight", "truesight"])
        self.assertEqual(load("faerie-fire")["effects"][0]["modifier"]["stat"], "outlined")
        hp = load("hypnotic-pattern")
        self.assertEqual([(e["kind"], e["condition"], e["ends_on"]) for e in hp["effects"]],
                         [("save", "charmed", ["damage", "shake_awake"]), ("apply_condition", "incapacitated", ["damage", "shake_awake"])])
        self.assertNotIn("Not modelled", hp["description"])   # speed 0 is modelled upstream (302f92f)
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        for msg in ("casting_time.trigger.kind must be being_hit, spell_cast or damaged",
                    "effect ends_on must be a non-empty list of attack, cast, harmful_cast, damage, shake_awake"):
            self.assertIn(msg, loader, msg)


    def test_spell_batch_zh(self):
        # Rules #276 (7.2zh): weapon_smite (Branding Smite), sustained_damage held_object (Heat Metal), summon_weapon.held (Flame Blade)
        bs = load("branding-smite")
        self.assertEqual(bs["effects"], [{"kind": "weapon_smite", "damage": {"dice": "2d6", "type": "radiant"},
                                          "reveal_invisible": True, "light": {"dim_ft": 5}}])
        self.assertEqual((bs["casting_time"], bs["range"], bs["duration"], bs["scaling"]),
                         ({"kind": "bonus_action"}, {"kind": "self"},
                          {"kind": "minutes", "amount": 1, "concentration": True}, {"upcast": {"dice": 1}}))
        hm = load("heat-metal")
        self.assertEqual(hm["effects"], [{"kind": "sustained_damage", "damage": {"dice": "2d8", "type": "fire"},
                                          "held_object": {"save": "con", "on_fail": "drop",
                                                          "while_held": {"disadvantage": ["attack_rolls", "ability_checks"],
                                                                         "until": "start_of_caster_next_turn"}}}])
        self.assertEqual((hm["casting_time"], hm["range"], hm["duration"], hm["scaling"]),
                         ({"kind": "action"}, {"kind": "ranged", "feet": 60},
                          {"kind": "minutes", "amount": 1, "concentration": True}, {"upcast": {"dice": 1}}))
        for word in ("weapon", "armor", "shield",
                     "absent material falls back to the category rule",
                     "any weapon, armor, or shield counts as metal",
                     "wood, leather, hide, cloth, or rope"):
            self.assertIn(word, hm["description"])
        fb = load("flame-blade")
        self.assertEqual(fb["effects"], [{"kind": "summon_weapon", "damage": {"dice": "3d6", "type": "fire"},
                                          "upcast_every": 2, "reach_ft": 5, "held": True,
                                          "light": {"bright_ft": 10, "dim_ft": 10}}])
        self.assertEqual((fb["casting_time"], fb["range"], fb["duration"], fb["scaling"]),
                         ({"kind": "bonus_action"}, {"kind": "self"},
                          {"kind": "minutes", "amount": 10, "concentration": True}, {"upcast": {"dice": 1}}))
        self.assertNotIn("move_ft", fb["effects"][0])
        self.assertNotIn("add_spellcasting_modifier", fb["effects"][0])
        # loader strings (spell_loader.cpp) and runtime refusals (encounter.cpp), verbatim
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        encounter = (ROOT / "engine/rules/src/encounter.cpp").read_text(encoding="utf-8")
        for msg in ("weapon_smite: needs concentration or a rounds, minutes or hours duration",
                    "effect weapon_smite light.dim_ft must be a positive multiple of 5",
                    "effect reveal_invisible must be a boolean",
                    "effect damage invalid",
                    "effect held_object must be {save: con, on_fail: drop, while_held: {disadvantage: [attack_rolls, ability_checks], until: start_of_caster_next_turn}}",
                    "effect held_object is only for sustained_damage",
                    "summon_weapon: held needs no move_ft",
                    "summon_weapon: held takes no add_spellcasting_modifier",
                    "effect summon_weapon held must be a boolean",
                    "effect summon_weapon light.bright_ft and dim_ft must be positive multiples of 5"):
            self.assertIn(f'"{msg}"', loader, msg)
        self.assertIn("is only allowed as the first effect", loader)  # effects[i]: <kind> is only allowed as the first effect
        self.assertIn('" needs a rounds, minutes or hours duration"', loader)  # kind + fragment (sustained_damage, ...)
        for msg in ("weapon_smite: self only",
                    "weapon_smite: primary effect only",
                    "heat_metal: equipment required",
                    "heat_metal: no metal object",
                    "summon_weapon: held already active",
                    "summon_weapon: held is self only",
                    "summon_weapon: held needs a free hand",
                    "summon_weapon: held does not move"):
            self.assertIn(f'"{msg}"', encounter, msg)
        for case in sorted((Path(__file__).parent / "cases").glob("*.expect")):
            msg = case.read_text(encoding="utf-8").strip()
            if case.stem.startswith(("weapon_smite_", "summon_weapon_held_", "held_object_")) and not msg.startswith("/"):
                if "is only allowed as the first effect" in msg:
                    self.assertIn("is only allowed as the first effect", loader, case.name)
                else:
                    self.assertIn(f'"{msg}"', loader, case.name)
        # ZH_KEYS (checks_v4.py) match spell_keys_zh.hpp
        keys_hpp = (ROOT / "engine/rules/content/src/spell_keys_zh.hpp").read_text(encoding="utf-8")
        checks = (ROOT / "tools/validate/checks_v4.py").read_text(encoding="utf-8")
        for val in ("weapon_smite", "reveal_invisible", "light", "dim_ft", "bright_ft", "held_object", "held",
                    "save", "on_fail", "while_held", "disadvantage", "until"):
            self.assertIn(f'"{val}"', keys_hpp, val)
            self.assertIn(f'"{val}"', checks, val)

    def test_spell_batch_zi_packs(self):
        # Rules #283 (7.2zi): the srd51 packs carry the specimens' mechanics (tests/validate/fixtures/spell_batch_zi)
        fx = ROOT / "tests/validate/fixtures/spell_batch_zi"
        for idx in ("spare-the-dying", "true-strike", "expeditious-retreat", "protection-from-poison",
                    "ray-of-enfeeblement", "beacon-of-hope", "warding-bond"):
            with self.subTest(spell=idx):
                spec = json.loads((fx / f"{idx.replace('-', '_')}.json").read_text(encoding="utf-8"))
                d = load(idx)
                self.assertEqual(d["effects"], spec["effects"])
                self.assertEqual((d["casting_time"], d["range"], d["duration"], d.get("targets")),
                                 (spec["casting_time"], spec["range"], spec["duration"], spec.get("targets")))
        self.assertEqual(load("spare-the-dying")["effects"], [{"kind": "stabilize", "excludes_creature_type": ["undead", "construct"]}])
        ts = load("true-strike")["effects"][0]
        self.assertEqual((ts["on_next_turn"], ts["scope"], ts["modifier"]["consume"], ts["modifier"]["duration"]),
                         (True, {"target": "marked"}, "next_attack", {"kind": "until_end_of_caster_next_turn"}))
        pp = load("protection-from-poison")
        self.assertEqual(pp["effects"][0], {"kind": "end_condition", "conditions": ["poisoned"]})
        self.assertEqual((pp["effects"][1]["modifier"]["damage_type"], pp["effects"][2]["save_vs_conditions"]), ("poison", ["poisoned"]))
        self.assertEqual({e["modifier"]["duration"]["n"] for e in pp["effects"][1:]}, {600})
        ray = load("ray-of-enfeeblement")
        self.assertEqual(ray["effects"][0], {"kind": "spell_attack", "attack": "ranged", "hit_only": True})
        self.assertEqual((ray["effects"][1]["modifier"]["stat"], ray["effects"][1]["modifier"]["ability"]), ("halve_weapon_damage", "str"))
        bh = load("beacon-of-hope")
        self.assertEqual((bh["targets"], bh["effects"][0]["death_saves"], bh["effects"][0]["heal_maximum"],
                          bh["effects"][0]["modifier"]["ability"]), ({"count": 255}, True, True, "wis"))
        wb = load("warding-bond")
        self.assertEqual([e["modifier"]["stat"] for e in wb["effects"]], ["ac", "save", "resistance", "share_damage"])
        self.assertEqual((wb["effects"][3]["end_beyond_ft"], wb["effects"][3]["end_at_zero"]), (60, "caster"))
        self.assertFalse(wb["components"]["m"]["consumed"])
        self.assertNotIn("concentration", wb["duration"])
        self.assertIn("dismissing the spell as an action", wb["description"])   # not modelled; said in the pack
        # Expeditious Retreat (Rules #285): dash_on_cast is the Dash on the cast; bonus_dash covers later turns
        er = load("expeditious-retreat")
        self.assertEqual(er["effects"], [{"kind": "apply_modifier", "dash_on_cast": True,
                                          "modifier": {"stat": "bonus_dash", "applies_to": "self",
                                                       "duration": {"kind": "rounds", "n": 600}}}])
        self.assertEqual(er["classes"], ["sorcerer", "warlock", "wizard"])

    def test_spell_batch_zj_packs(self):
        # 7.2zj: Charm Person, Calm Emotions, Suggestion, and Fly in srd51.core equal the specimens
        # (tests/validate/fixtures/spell_batch_zj). Level 4-5 specimens stay unpackaged.
        fx = ROOT / "tests/validate/fixtures/spell_batch_zj"
        keys = ("effects", "casting_time", "range", "duration", "targets", "scaling",
                "components", "classes", "level", "school")
        for idx in ("charm-person", "calm-emotions", "suggestion", "fly"):
            with self.subTest(spell=idx):
                spec = json.loads((fx / f"{idx.replace('-', '_')}.json").read_text(encoding="utf-8"))
                d = load(idx)
                for k in keys:
                    self.assertEqual(d.get(k), spec.get(k), k)
                self.assertEqual(d["$schema"], "spell@1")
                self.assertEqual(d["id"], "srd51.spell." + idx.replace("-", "_"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
        charm = load("charm-person")
        self.assertEqual(charm["effects"][0], {"kind": "save", "ability": "wis", "condition": "charmed",
                                                "hostile_save_advantage": True, "ends_on_ally_harm": True,
                                                "caster_sees_target": True})
        self.assertIn("knows you charmed it", charm["description"])
        calm = load("calm-emotions")
        self.assertEqual(calm["effects"][0]["suppress_conditions"], ["charmed", "frightened"])
        self.assertEqual((calm["area"], calm["targets"]["count"]), ({"shape": "sphere", "size_ft": 20}, 255))
        self.assertIn("Indifference", calm["description"])
        self.assertIn("voluntary failed save", calm["description"])
        sug = load("suggestion")
        self.assertTrue(sug["effects"][0]["charm_immune"])
        self.assertTrue(sug["effects"][0]["requires_hearing"])
        self.assertIn("course of action", sug["description"])
        self.assertEqual(sug["classes"], ["bard", "sorcerer", "warlock", "wizard"])
        fly = load("fly")
        self.assertEqual(fly["effects"], [{"kind": "grant_fly", "fly_ft": 60}])
        self.assertIn("caster's team", fly["description"])
        for left_out in ("geas", "cone_of_cold", "ice_storm", "greater_invisibility",
                         "greater_restoration", "dispel_evil_and_good"):
            self.assertFalse((PACK / "spells" / f"{left_out}.json").exists(), left_out)

    def test_spell_batch_zi(self):
        # Rules 7.2zi: mechanics only. Content packs are T&C; specimens live in tests/validate/fixtures/spell_batch_zi.
        fx = ROOT / "tests/validate/fixtures/spell_batch_zi"
        spare = json.loads((fx / "spare_the_dying.json").read_text(encoding="utf-8"))
        strike = json.loads((fx / "true_strike.json").read_text(encoding="utf-8"))
        retreat = json.loads((fx / "expeditious_retreat.json").read_text(encoding="utf-8"))
        poison = json.loads((fx / "protection_from_poison.json").read_text(encoding="utf-8"))
        ray = json.loads((fx / "ray_of_enfeeblement.json").read_text(encoding="utf-8"))
        beacon = json.loads((fx / "beacon_of_hope.json").read_text(encoding="utf-8"))
        bond = json.loads((fx / "warding_bond.json").read_text(encoding="utf-8"))
        self.assertEqual(spare["effects"], [{"kind": "stabilize", "excludes_creature_type": ["undead", "construct"]}])
        self.assertEqual(strike["effects"][0]["on_next_turn"], True)
        self.assertEqual(strike["effects"][0]["scope"], {"target": "marked"})
        self.assertEqual(strike["effects"][0]["modifier"]["stat"], "attack_roll")
        self.assertEqual(strike["effects"][0]["modifier"]["applies_to"], "self")
        self.assertEqual(retreat["effects"][0]["modifier"]["stat"], "bonus_dash")
        self.assertEqual(retreat["effects"][0]["dash_on_cast"], True)
        self.assertEqual(retreat["effects"][0]["modifier"]["applies_to"], "self")
        self.assertEqual(retreat["classes"], ["sorcerer", "warlock", "wizard"])
        self.assertEqual(retreat["casting_time"], {"kind": "bonus_action"})
        self.assertEqual(poison["effects"][0], {"kind": "end_condition", "conditions": ["poisoned"]})
        self.assertEqual(poison["effects"][2]["save_vs_conditions"], ["poisoned"])
        self.assertNotIn("concentration", poison["duration"])
        self.assertEqual(ray["effects"][0], {"kind": "spell_attack", "attack": "ranged", "hit_only": True})
        self.assertEqual(ray["effects"][1]["modifier"]["stat"], "halve_weapon_damage")
        self.assertEqual(ray["effects"][1]["repeat_save"], {"ability": "con"})
        self.assertEqual(beacon["targets"], {"count": 255})
        self.assertTrue(beacon["effects"][0]["death_saves"])
        self.assertTrue(beacon["effects"][0]["heal_maximum"])
        self.assertEqual(bond["effects"][2]["modifier"]["all_damage"], True)
        self.assertEqual(bond["effects"][3]["end_at_zero"], "caster")
        self.assertEqual(bond["effects"][3]["end_beyond_ft"], 60)
        self.assertNotIn("concentration", bond["duration"])
        self.assertEqual(bond["components"]["m"]["text"], "a pair of platinum rings")
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        encounter = (ROOT / "engine/rules/src/encounter.cpp").read_text(encoding="utf-8")
        for msg in ("effect hit_only must be true",
                    "effect hit_only and damage together",
                    "effect on_next_turn must be true",
                    "effect on_next_turn needs an attack_roll modifier",
                    "effect dash_on_cast must be true",
                    "effect dash_on_cast needs a bonus_dash modifier on self",
                    "effect save_vs_conditions needs a save modifier with a mode",
                    "effect save_vs_conditions must be a non-empty list of conditions",
                    "effect save_vs_conditions items must be unique",
                    "effect death_saves must be true",
                    "effect heal_maximum must be true",
                    "effect repeat_save must be {ability: <ability>}",
                    "effect end_beyond_ft must be a positive multiple of 5",
                    "effect end_at_zero must be caster",
                    "modifier all_damage must be true on a resistance modifier",
                    "modifier all_damage and damage_type together",
                    "halve_weapon_damage needs ability str"):
            self.assertIn(f'"{msg}"', loader, msg)
        self.assertIn("is only allowed as the first effect", loader)
        for msg in ("stabilize: one living creature",
                    "stabilize: touch range",
                    "stabilize: no effect on undead or constructs",
                    "stabilize: target is not dying",
                    "stabilize: primary effect only"):
            self.assertIn(f'"{msg}"', encounter, msg)
        keys_hpp = (ROOT / "engine/rules/content/src/spell_keys_zi.hpp").read_text(encoding="utf-8")
        checks = (ROOT / "tools/validate/checks_v4.py").read_text(encoding="utf-8")
        for val in ("stabilize", "hit_only", "on_next_turn", "bonus_dash", "dash_on_cast", "save_vs_conditions",
                    "halve_weapon_damage", "death_saves", "heal_maximum", "share_damage", "all_damage",
                    "end_beyond_ft", "end_at_zero", "caster"):
            self.assertIn(f'"{val}"', keys_hpp, val)
            self.assertIn(f'"{val}"', checks, val)
        for case in sorted((Path(__file__).parent / "cases").glob("zi_*.expect")):
            msg = case.read_text(encoding="utf-8").strip()
            if "is only allowed as the first effect" in msg:
                self.assertIn("is only allowed as the first effect", loader, case.name)
            else:
                # parse_modifier returns the tail and spell_from_json prefixes "effect ".
                needle = msg[len("effect "):] if msg.startswith("effect ") and f'"{msg}"' not in loader else msg
                self.assertIn(f'"{needle}"', loader, case.name)

    def test_zone_and_kind_spells(self):
        self.assertEqual(load("silence")["effects"][0]["zone"]["flags"], ["silence"])
        self.assertEqual(load("spirit-guardians")["effects"][0]["zone"]["anchor"], "creature")
        self.assertEqual(load("dispel-magic")["effects"], [{"kind": "dispel", "check": {"ability": "spellcasting", "dc_base": 10, "plus": "spell_level"}}])
        self.assertEqual(load("revivify")["effects"], [{"kind": "revive", "within_rounds": 10}])
        self.assertEqual(load("revivify")["components"]["m"]["cost_cp"], 30000)
        self.assertEqual(load("lesser-restoration")["effects"][0]["conditions"], ["blinded", "deafened", "paralyzed", "poisoned"])
        # Fog Cloud / Darkness / Color Spray: pack files match the fixtures (zones + spell_kinds)
        fx_root = ROOT / "tests/validate/fixtures"
        for idx, fx_dir in (("fog-cloud", "zones/spells"), ("darkness", "zones/spells"), ("color-spray", "spell_kinds/spells")):
            with self.subTest(spell=idx):
                d = load(idx)
                f = json.loads((fx_root / fx_dir / (idx.replace("-", "_") + ".json")).read_text(encoding="utf-8"))
                for k in ("casting_time", "range", "duration", "area", "scaling"):
                    self.assertEqual(d.get(k), f.get(k), k)
                strip = lambda effs: [{k: v for k, v in e.items() if k != "description"} for e in effs]
                self.assertEqual(strip(d["effects"]), strip(f["effects"]))
        self.assertEqual(load("fog-cloud")["effects"][0]["zone"]["flags"], ["heavy_obscured"])
        self.assertEqual(load("fog-cloud")["effects"][0]["zone"]["upcast_size_ft"], 20)
        self.assertEqual(load("darkness")["effects"][0]["zone"]["flags"], ["heavy_obscured", "magical_darkness"])
        cs = load("color-spray")
        self.assertEqual(cs["effects"], [{"kind": "hp_pool", "dice": "6d10", "condition": "blinded"}])
        self.assertEqual(cs["scaling"], {"upcast": {"dice": 2}})
        self.assertEqual(cs["area"], {"shape": "cone", "size_ft": 15})
        # Entangle: pack file matches the zone fixture (Rules #277); SRD 20-ft square = point cube 20
        fx = ROOT / "tests/validate/fixtures/zones/spells/entangle.json"
        d, f = load("entangle"), json.loads(fx.read_text(encoding="utf-8"))
        for k in ("casting_time", "range", "duration", "components", "level", "school", "classes"):
            self.assertEqual(d.get(k), f.get(k), k)
        strip = lambda effs: [{k: v for k, v in e.items() if k != "description"} for e in effs]
        self.assertEqual(strip(d["effects"]), strip(f["effects"]))
        z = d["effects"][0]["zone"]
        self.assertEqual((z["shape"], z["size_ft"], z["anchor"], z["flags"]), ("cube", 20, "point", ["difficult"]))
        self.assertEqual(z["triggers"], [{"on": "zone_appear", "while_in_zone": True,
                                          "effect": {"kind": "save", "ability": "str", "condition": "restrained"}}])


    def test_pack_pending_spells(self):
        # Phase 2.3 (#538) and Phase 3 Daylight (#547) specimens packed into srd51.core.
        # Each pack file equals its specimen; the table rows above check the SRD 5.1 fields.
        cases = {
            "daylight": "tests/validate/fixtures/phase3_daylight/daylight.json",
            "enhance-ability": "tests/validate/fixtures/phase2_3/enhance_ability.json",
            "flaming-sphere": "tests/validate/fixtures/phase2_3/flaming_sphere.json",
            "sleet-storm": "tests/validate/fixtures/phase2_3/sleet_storm.json",
            "vampiric-touch": "tests/validate/fixtures/phase2_3/vampiric_touch.json",
        }
        man = json.loads((PACK / "manifest.json").read_text(encoding="utf-8"))
        for idx, rel in cases.items():
            with self.subTest(spell=idx):
                spec = json.loads((ROOT / rel).read_text(encoding="utf-8"))
                d = load(idx)
                self.assertEqual(d, spec)
                self.assertEqual(d["$schema"], "spell@1")
                self.assertEqual(d["id"], "srd51.spell." + idx.replace("-", "_"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertIn(f"spells/{idx.replace('-', '_')}.json", man["contents"])
        # SRD 5.1 mechanics the specimens model
        z = load("daylight")["effects"][0]["zone"]
        self.assertEqual((z["shape"], z["size_ft"], z["anchor"], z["flags"]), ("sphere", 60, "point", ["daylight"]))
        self.assertEqual(load("daylight")["duration"], {"kind": "hours", "amount": 1})
        ea = load("enhance-ability")
        self.assertEqual(ea["effects"][0], {"kind": "temp_hp", "dice": "2d6", "if_chosen_ability": "con", "lost_on_end": True})
        self.assertEqual(ea["effects"][1]["chosen_fall_guard"], {"ability": "dex", "max_ft": 20})
        self.assertEqual(ea["scaling"], {"upcast": {"targets": 1}})
        fs = load("flaming-sphere")["effects"][0]["zone"]
        self.assertEqual((fs["shape"], fs["size_ft"], fs["anchor"], fs["unoccupied"]), ("sphere", 5, "point", True))
        self.assertEqual(fs["triggers"], [{"on": "zone_end_turn", "effect": {"kind": "save", "ability": "dex",
                                                                            "damage": {"dice": "2d6", "type": "fire"}, "on_success": "half"}}])
        self.assertEqual(load("flaming-sphere")["scaling"], {"upcast": {"dice": 1}})
        ss = load("sleet-storm")["effects"][0]["zone"]
        self.assertEqual((ss["shape"], ss["size_ft"], ss["height_ft"], ss["flags"]), ("cylinder", 40, 20, ["difficult", "heavy_obscured"]))
        self.assertEqual([t["on"] for t in ss["triggers"]], ["zone_enter", "zone_start_turn"])
        vt = load("vampiric-touch")
        self.assertEqual(vt["repeat"], {"action": "action"})
        self.assertEqual(vt["effects"], [{"kind": "spell_attack", "attack": "melee", "damage": {"dice": "3d6", "type": "necrotic"},
                                          "heal_caster": "half_damage"}])
        self.assertEqual(vt["scaling"], {"upcast": {"dice": 1}})
        # Gust of Wind is packed. Bestow Curse stays out until its rules merge.
        self.assertTrue((PACK / "spells" / "gust_of_wind.json").exists(), "gust_of_wind")
        self.assertFalse((PACK / "spells" / "bestow_curse.json").exists(), "bestow_curse")


if __name__ == "__main__":
    unittest.main()
