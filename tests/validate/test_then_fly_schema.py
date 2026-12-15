"""monster@7 legendary `then_fly` (Phase 1.2b, Wing Attack's optional flight): only "half_fly_speed",
only on an `effect` option of a creature with a fly speed. No schema version bump."""
import json
import unittest
from pathlib import Path

import v4_helpers as h

MONSTERS = Path(__file__).resolve().parents[2] / "content" / "packs" / "srd51.core" / "monsters"
DRAGONS = sorted(p for p in MONSTERS.glob("*_dragon.json")
                 if p.stem.startswith(("adult_", "ancient_")))


def dragon(name="adult_red_dragon"):
    doc = json.loads((MONSTERS / f"{name}.json").read_text(encoding="utf-8"))
    doc["id"] = "test.v4.then_fly"
    return doc


def wing(doc):
    for opt in doc["legendary_actions"]:
        if opt.get("id") == "wing_attack":
            return opt
    raise AssertionError("no wing_attack")


class ThenFlySchema(unittest.TestCase):
    def test_authored_dragons_set_half_fly_speed(self):
        self.assertEqual(len(DRAGONS), 20)
        for p in DRAGONS:
            doc = json.loads(p.read_text(encoding="utf-8"))
            self.assertEqual(doc["$schema"], "monster@7", p.name)
            self.assertEqual(wing(doc).get("then_fly"), "half_fly_speed", p.name)
            self.assertNotIn("flight is not taken", wing(doc)["description"], p.name)
            errs, _warns = h.validate_in_memory(doc)
            self.assertEqual(errs, [], (p.name, errs))

    def test_absent_is_valid(self):
        doc = dragon()
        wing(doc).pop("then_fly")
        errs, _warns = h.validate_in_memory(doc)
        self.assertEqual(errs, [], errs)

    def test_rejects_any_other_value(self):
        for bad in ("half_speed", "speed", "fly", "", True, 1, None, ["half_fly_speed"]):
            doc = dragon()
            wing(doc)["then_fly"] = bad
            errs, _warns = h.validate_in_memory(doc)
            self.assertTrue(any("then_fly" in e for e in errs), (bad, errs))

    def test_rejects_creature_with_no_fly_speed(self):
        doc = dragon()
        doc["speed"].pop("fly", None)
        errs, _warns = h.validate_in_memory(doc)
        self.assertTrue(any("then_fly" in e and "fly speed" in e for e in errs), errs)

        zero = dragon()
        zero["speed"]["fly"] = 0
        errs, _warns = h.validate_in_memory(zero)
        self.assertTrue(any("then_fly" in e and "fly speed" in e for e in errs), errs)

    def test_rejects_use_option(self):
        doc = dragon()
        doc["legendary_actions"][1]["then_fly"] = "half_fly_speed"
        errs, _warns = h.validate_in_memory(doc)
        self.assertTrue(any("then_fly" in e for e in errs), errs)


if __name__ == "__main__":
    unittest.main()
