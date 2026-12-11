"""monster@7 shares_recharge_with: schema and the cross-action checks. No dragon content."""
import json
import unittest
from pathlib import Path

import v4_helpers as h

CORE = Path(__file__).resolve().parents[2] / "content" / "packs" / "srd51.core"


def goblin():
    doc = json.loads((CORE / "monsters" / "goblin.json").read_text(encoding="utf-8"))
    doc["$schema"] = "monster@7"
    doc["id"] = "test.v4.shared"
    return doc


def breath(aid, damage_type, minimum=5, **extra):
    row = {
        "kind": "save_effect",
        "id": aid,
        "name": aid.replace("_", " "),
        "save": {"ability": "dex", "dc": 12},
        "range_ft": 30,
        "damage": [{"dice": "2d6", "type": damage_type}],
        "on_success": "half",
        "usage": {"kind": "recharge", "min": minimum},
    }
    row.update(extra)
    return row


def cone(aid, damage_type, **extra):
    row = {
        "kind": "area_effect",
        "id": aid,
        "name": aid.replace("_", " "),
        "save": {"ability": "dex", "dc": 12},
        "area": {"shape": "cone", "size_ft": 15},
        "origin": "self",
        "damage": [{"dice": "2d6", "type": damage_type}],
        "on_success": "half",
        "usage": {"kind": "recharge", "min": 5},
    }
    row.update(extra)
    return row


class SharedRechargeSchema(unittest.TestCase):
    def test_two_save_breaths_and_an_area_follower(self):
        doc = goblin()
        doc["actions"].append(breath("fire_breath", "fire"))
        doc["actions"].append(breath("sleep_breath", "poison", shares_recharge_with="fire_breath"))
        errs, _warns = h.validate_in_memory(doc)
        self.assertEqual(errs, [], errs)

        area = goblin()
        area["actions"].append(cone("fire_breath", "fire"))
        area["actions"].append(cone("sleep_breath", "poison", shares_recharge_with="fire_breath"))
        errs, _warns = h.validate_in_memory(area)
        self.assertEqual(errs, [], errs)

    def test_missing_target_different_min_and_a_follower_chain(self):
        missing = goblin()
        missing["actions"].append(breath("sleep_breath", "poison", shares_recharge_with="no_such"))
        errs, _warns = h.validate_in_memory(missing)
        self.assertTrue(any("is not an action of this creature" in e for e in errs), errs)

        mins = goblin()
        mins["actions"].append(breath("fire_breath", "fire", 5))
        mins["actions"].append(breath("sleep_breath", "poison", 6, shares_recharge_with="fire_breath"))
        errs, _warns = h.validate_in_memory(mins)
        self.assertTrue(any("must have the same recharge" in e for e in errs), errs)

        chain = goblin()
        chain["actions"].append(breath("fire_breath", "fire"))
        chain["actions"].append(breath("slow_breath", "cold", shares_recharge_with="fire_breath"))
        chain["actions"].append(breath("sleep_breath", "poison", shares_recharge_with="slow_breath"))
        errs, _warns = h.validate_in_memory(chain)
        self.assertTrue(any("is itself a follower" in e for e in errs), errs)

    def test_schema_rejects_the_wrong_kind_a_legendary_body_and_monster_at_5(self):
        melee = goblin()
        for act in melee["actions"]:
            if act.get("id") == "scimitar":
                act["shares_recharge_with"] = "scimitar"
        errs, _warns = h.validate_in_memory(melee)
        self.assertTrue(errs, errs)

        legend = goblin()
        legend["legendary_actions_per_round"] = 1
        legend["legendary_actions"] = [{
            "id": "puff",
            "name": "Puff",
            "description": "A breath.",
            "effect": breath("puff", "fire", shares_recharge_with="scimitar"),
        }]
        errs, _warns = h.validate_in_memory(legend)
        self.assertTrue(any("shares_recharge_with" in e for e in errs), errs)

        old = goblin()
        old["$schema"] = "monster@5"
        old["actions"].append(breath("sleep_breath", "poison", shares_recharge_with="fire_breath"))
        errs, _warns = h.validate_in_memory(old)
        self.assertTrue(any("shares_recharge_with" in e for e in errs), errs)

    def test_self_reference_per_day_leader_and_follower_listed_first(self):
        self_ref = goblin()
        self_ref["actions"].append(breath("fire_breath", "fire", shares_recharge_with="fire_breath"))
        errs, _warns = h.validate_in_memory(self_ref)
        self.assertTrue(any("is itself a follower" in e for e in errs), errs)

        day = goblin()
        leader = breath("fire_breath", "fire")
        leader["usage"] = {"kind": "per_day", "uses": 1}
        day["actions"].append(leader)
        day["actions"].append(breath("sleep_breath", "poison", shares_recharge_with="fire_breath"))
        errs, _warns = h.validate_in_memory(day)
        self.assertTrue(any("must have the same recharge" in e for e in errs), errs)

        first = goblin()
        first["actions"].append(breath("sleep_breath", "poison", shares_recharge_with="fire_breath"))
        first["actions"].append(breath("fire_breath", "fire"))
        errs, _warns = h.validate_in_memory(first)
        self.assertEqual(errs, [], errs)


if __name__ == "__main__":
    unittest.main()
