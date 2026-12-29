#!/usr/bin/env python3
"""MN1 pins: behir constrict and swallow, remorhaz heated body and swallow, tyrannosaurus same-target ban
(ctest: content_validate_mn1_swallow)."""
from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACK = ROOT / "content/packs/srd51.core/monsters"
sys.path.insert(0, str(ROOT / "tools/bestiary_editor"))
sys.path.insert(0, str(ROOT / "tests/validate"))

import ledger  # noqa: E402
from test_srd51_monsters import DEVIATIONS  # noqa: E402

KILL_LIMIT = "no exception for a target the bite kills"


def load(name: str) -> dict:
    return json.loads((PACK / f"{name}.json").read_text(encoding="utf-8"))


def trait(doc: dict, tid: str) -> dict:
    return {t["id"]: t for t in doc["traits"]}[tid]


def act(doc: dict, aid: str) -> dict:
    return {a["id"]: a for a in doc["actions"]}[aid]


def kinds(doc: dict) -> set[str]:
    return {t.get("effect", {}).get("kind") for t in doc.get("traits", []) if "effect" in t}


class Mn1Swallow(unittest.TestCase):
    def test_behir_constrict_breath_and_swallow(self):
        doc = load("behir")
        self.assertEqual(doc["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(doc["armor_class"]["value"], 17)
        self.assertEqual(doc["senses"], {"darkvision": 90, "passive_perception": 16})
        self.assertEqual(doc["damage_immunities"], ["lightning"])
        self.assertNotIn("keen_senses", kinds(doc))
        self.assertEqual(trait(doc, "multiattack")["effect"]["options"],
                         [{"id": "bite_constrict", "attacks": ["bite", "constrict"]}])
        self.assertNotIn("instead", trait(doc, "multiattack")["effect"]["options"][0])
        constrict = act(doc, "constrict")
        self.assertEqual(constrict["target_max_size"], "large")
        self.assertEqual(constrict["on_hit"], [{
            "kind": "grapple",
            "escape_dc": 16,
            "restrains": True,
            "max_grapples": 1,
            "max_size": "large",
        }])
        self.assertNotIn("exclusive", constrict["on_hit"][0])
        self.assertIn("20 feet long and 5 feet wide", act(doc, "lightning_breath")["description"])
        self.assertEqual(act(doc, "lightning_breath")["area"], {"shape": "line", "size_ft": 20, "width_ft": 5})
        self.assertEqual(act(doc, "lightning_breath")["usage"], {"kind": "recharge", "min": 5})
        self.assertEqual(act(doc, "lightning_breath")["save"], {"ability": "dex", "dc": 16})
        self.assertEqual(act(doc, "lightning_breath")["on_success"], "half")
        swallow = act(doc, "swallow")
        self.assertEqual(swallow["variant_of"], "bite")
        self.assertEqual(swallow["target_requires_any"], ["grappled_by_self"])
        self.assertEqual(swallow["target_max_size"], "medium")
        self.assertNotIn("to_hit", swallow)
        self.assertNotIn("damage", swallow)
        self.assertEqual(swallow["on_hit"], [{
            "kind": "swallow",
            "damage": {"dice": "6d6", "type": "acid"},
            "capacity": "one",
            "regurgitate": {"dc": 14, "damage": 30},
            "exit_ft": 15,
        }])
        self.assertIn("within 10 feet of the behir", swallow["description"])
        self.assertIn("15 feet of movement", swallow["description"])

    def test_remorhaz_heated_body_and_swallow(self):
        doc = load("remorhaz")
        self.assertEqual(doc["senses"], {"darkvision": 60, "tremorsense": 60, "passive_perception": 10})
        self.assertEqual(doc["damage_immunities"], ["cold", "fire"])
        self.assertNotIn("keen_senses", kinds(doc))
        heated = trait(doc, "heated_body")
        self.assertNotIn("effect", heated)
        self.assertIn("Descriptive only", heated["description"])
        self.assertIn("3d6", heated["description"])
        self.assertNotIn("heated_weapons", {t["id"] for t in doc["traits"]})
        bite = act(doc, "bite")
        self.assertEqual(bite["on_hit"], [{
            "kind": "grapple", "escape_dc": 17, "restrains": True, "exclusive": True,
        }])
        self.assertNotIn("max_size", bite["on_hit"][0])
        self.assertNotIn("target_max_size", bite)
        swallow = act(doc, "swallow")
        self.assertEqual(swallow["variant_of"], "bite")
        self.assertEqual(swallow["target_max_size"], "medium")
        self.assertEqual(swallow["on_hit"], [{
            "kind": "swallow",
            "damage": {"dice": "6d6", "type": "acid"},
            "capacity": "unlimited",
            "regurgitate": {"dc": 15, "damage": 30, "all": True},
            "exit_ft": 15,
        }])
        self.assertIn("regurgitate all swallowed creatures", swallow["description"])
        self.assertIn("using 15 feet of movement", swallow["description"])

    def test_tyrannosaurus_same_target_is_distinct_targets(self):
        doc = load("tyrannosaurus_rex")
        self.assertEqual(doc["senses"], {"passive_perception": 14})
        self.assertNotIn("darkvision", doc["senses"])
        self.assertNotIn("tremorsense", doc["senses"])
        self.assertNotIn("damage_immunities", doc)
        self.assertNotIn("keen_senses", kinds(doc))
        multi = trait(doc, "multiattack")
        self.assertEqual(multi["effect"]["options"],
                         [{"id": "bite_tail", "attacks": ["bite", "tail"], "distinct_targets": True}])   # Phase 2.2
        self.assertIn("can't make both attacks against the same target", multi["description"])
        self.assertEqual(act(doc, "bite")["on_hit"], [{
            "kind": "grapple",
            "escape_dc": 17,
            "restrains": True,
            "exclusive": True,
            "max_size": "medium",
        }])
        self.assertNotIn("on_hit", act(doc, "tail"))
        self.assertNotIn("target_max_size", act(doc, "bite"))

    def test_rulings_gates_and_killed_target_deviation(self):
        # (a) Constrict restrains while grappled. The flag is what grapple() reads
        # (engine/rules/src/encounter.cpp, the restrains branch that adds Restrained and owns_restrained).
        self.assertIs(act(load("behir"), "constrict")["on_hit"][0]["restrains"], True)
        # (b) Both Swallows name the two gates the Attack step refuses before the roll:
        # target_gate_refusal ("target must be grappled by the user") and target_too_large ("target is too large").
        for name in ("behir", "remorhaz"):
            swallow = act(load(name), "swallow")
            self.assertEqual(swallow["target_requires_any"], ["grappled_by_self"], name)
            self.assertEqual(swallow["target_max_size"], "medium", name)
            self.assertNotIn("instead", trait(load(name), "multiattack")["effect"]["options"][0]
                             if name == "behir" else {})
        # (c)(d) The rider carries the trigger the rules already implement. Placement within 10 ft
        # is Combat::place_regurgitated (kind 2, distance <= 2 tiles). The corpse Move must spend exit_ft
        # and then adds Prone (ActionKind::Move when contain_exit_ft is set).
        for name, dc, all_flag in (("behir", 14, None), ("remorhaz", 15, True)):
            rider = act(load(name), "swallow")["on_hit"][0]
            self.assertEqual(rider["exit_ft"], 15, name)
            self.assertEqual(rider["regurgitate"]["dc"], dc, name)
            self.assertEqual(rider["regurgitate"]["damage"], 30, name)
            if all_flag is None:
                self.assertNotIn("all", rider["regurgitate"])
            else:
                self.assertIs(rider["regurgitate"]["all"], True)
        book = ledger.load_ledger()
        by_id = {row.monster_id: row for row in book.authored}
        behir = by_id["srd51.monster.behir"]
        rem = by_id["srd51.monster.remorhaz"]
        self.assertFalse(behir.partial)   # Dec 23 2026 ruling batch: Design released the #512 override; the bite-kill swallow limit is engine-wide and disclosed
        self.assertTrue(rem.partial)       # still Heated Body only
        self.assertNotIn("**partial**", behir.notes)
        self.assertIn("Engine-wide limit, disclosed", behir.notes)
        self.assertIn("CONTENT_CONVENTIONS §62", behir.notes)
        self.assertIn("a target the bite kills is not swallowed", behir.notes)
        self.assertIn(
            "a target the bite kills is not swallowed: the swallow rider runs only on a live target.",
            act(load("behir"), "swallow")["description"])
        self.assertIn(
            "Engine-wide limit, disclosed (bite-kill swallow limit, all swallowers; CONTENT_CONVENTIONS §62)",
            act(load("behir"), "swallow")["description"])
        self.assertIn(
            "A target the bite kills is not swallowed: the swallow rider runs only on a live target.",
            act(load("remorhaz"), "swallow")["description"])
        self.assertIn("not a second partial reason", rem.notes)
        for row in (behir, rem):
            self.assertIn("T&C ruling 4", row.notes)
            self.assertIn("t.dead", row.notes)
        self.assertIn(KILL_LIMIT, DEVIATIONS["behir"])
        self.assertIn(KILL_LIMIT, DEVIATIONS["remorhaz"])
        self.assertIn("also swallowed", DEVIATIONS["behir"])
        self.assertIn("takes the bite's damage and is swallowed", DEVIATIONS["remorhaz"])


if __name__ == "__main__":
    unittest.main()
