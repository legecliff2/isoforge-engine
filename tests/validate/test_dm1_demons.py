#!/usr/bin/env python3
"""DM1 pins: hezrou Stench, nalfeshnee Horror Nimbus / Teleport / Multiattack, glabrezu pincers,
and the description-only vrock and dretch actions (ctest: content_validate_dm1_demons)."""
from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACK = ROOT / "content/packs/srd51.core/monsters"
sys.path.insert(0, str(ROOT / "tools/bestiary_editor"))

import ledger  # noqa: E402


def load(name: str) -> dict:
    return json.loads((PACK / f"{name}.json").read_text(encoding="utf-8"))


def trait(doc: dict, tid: str) -> dict:
    return {t["id"]: t for t in doc["traits"]}[tid]


def act(doc: dict, aid: str) -> dict:
    return {a["id"]: a for a in doc["actions"]}[aid]


class Dm1Demons(unittest.TestCase):
    def test_hezrou_stench_aura(self):
        stench = trait(load("hezrou"), "stench")
        self.assertEqual(stench["effect"], {
            "kind": "aura",
            "radius_ft": 10,
            "on": "start_turn",
            "save": {"ability": "con", "dc": 14},
            "condition": "poisoned",
            "duration": "until_start_of_next_turn",
            "success_immunity_hours": 24,
        })

    def test_nalfeshnee_nimbus_teleport_and_lead_action(self):
        doc = load("nalfeshnee")
        nimbus = act(doc, "horror_nimbus")
        self.assertEqual(nimbus["kind"], "save_effect")
        self.assertEqual(nimbus["save"], {"ability": "wis", "dc": 15})
        self.assertEqual(nimbus["usage"], {"kind": "recharge", "min": 5})
        self.assertEqual(nimbus["immune_on_success"], {"hours": 24, "scope": "same_source"})
        self.assertIs(nimbus["immune_on_end"], True)
        self.assertIs(nimbus["magical"], True)
        self.assertIs(nimbus["target_must_see_source"], True)
        teleport = act(doc, "teleport")
        self.assertEqual(teleport["kind"], "teleport")
        self.assertEqual(teleport["feet"], 120)
        self.assertNotIn("usage", teleport)
        self.assertNotIn("with_attack", teleport)
        option = trait(doc, "multiattack")["effect"]["options"][0]
        self.assertEqual(option["lead_action"], "horror_nimbus")
        self.assertEqual(option["attacks"], ["bite", "claw", "claw"])
        self.assertEqual((nimbus["origin"], nimbus["area"]), ("self", {"shape": "sphere", "size_ft": 15}))
        self.assertEqual(nimbus["apply"], [
            {"condition": "frightened", "duration": {"kind": "rounds", "n": 10}, "repeat_save": "end_of_turn"}])
        # Phase 2.2: "if it can" is lead_required (CONTENT_CONVENTIONS section 81)
        self.assertIs(option["lead_required"], True)
        self.assertIn("while Horror Nimbus can be used, the plain bite and claws option is refused",
                      trait(doc, "multiattack")["description"])
        self.assertTrue(trait(doc, "multiattack")["description"].startswith(
            "The nalfeshnee uses Horror Nimbus if it can."))

    def test_glabrezu_pincer_grapple(self):
        pincer = act(load("glabrezu"), "pincer")
        self.assertEqual(pincer["on_hit"], [{
            "kind": "grapple",
            "escape_dc": 15,
            "max_grapples": 2,
            "max_size": "medium",
        }])

    def test_glabrezu_innate_and_cast_alternative_are_description_only(self):
        doc = load("glabrezu")
        innate = trait(doc, "innate_spellcasting")
        self.assertNotIn("effect", innate)
        self.assertIn("Descriptive only", innate["description"])
        self.assertNotIn("spellcasting", doc)
        multi = trait(doc, "multiattack")
        self.assertIn("Alternatively, it makes two attacks with its pincers and casts one spell.", multi["description"])
        self.assertIn("two-pincers-and-cast-a-spell alternative is description only", multi["description"])
        self.assertEqual(multi["effect"]["options"], [{"id": "pincers_fists", "attacks": ["pincer", "pincer", "fist", "fist"]}])

    def test_description_only_actions_have_no_usage_and_no_effect(self):
        for name, aid in (
            ("vrock", "spores"),
            ("vrock", "stunning_screech"),
            ("dretch", "fetid_cloud"),
        ):
            action = act(load(name), aid)
            self.assertEqual(action["kind"], "special", f"{name}.{aid}")
            self.assertNotIn("usage", action, f"{name}.{aid}")
            self.assertNotIn("effect", action, f"{name}.{aid}")

    def test_nalfeshnee_is_complete(self):
        book = ledger.load_ledger()
        row = {r.monster_id: r for r in book.authored}["srd51.monster.nalfeshnee"]
        self.assertFalse(row.partial)   # Phase 2.2 post-merge ledger review: Horror Nimbus is enforced first and nothing else remains
        self.assertNotIn("**partial**", row.notes)
        self.assertIn("lead_required", row.notes)   # Phase 2.2: "if it can" is enforced


if __name__ == "__main__":
    unittest.main()
