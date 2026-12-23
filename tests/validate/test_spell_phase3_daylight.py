"""Phase 3 Daylight specimen validates, and the description is the a6212be SRD 5.1 text."""
from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import run_negative as rn

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
SPELL = HERE / "fixtures" / "phase3_daylight" / "daylight.json"

SRD = (
    "A 60-foot-radius sphere of light spreads out from a point you choose within range. "
    "The sphere is bright light and sheds dim light for an additional 60 feet. "
    "If you chose a point on an object you are holding or one that isn't being worn or carried, "
    "the light shines from the object and moves with it. Completely covering the affected object "
    "with an opaque object, such as a bowl or a helm, blocks the light. "
    "If any of this spell's area overlaps with an area of darkness created by a spell of 3rd level "
    "or lower, the spell that created the darkness is dispelled."
)


def validate(d):
    with tempfile.TemporaryDirectory() as tmp:
        return rn.run(rn.make_pack(Path(tmp), "test.neg", {"daylight": d}))


class DaylightSpecimen(unittest.TestCase):
    def test_specimen_validates(self):
        d = json.loads(SPELL.read_text(encoding="utf-8"))
        self.assertEqual(d["id"], "srd51.spell.daylight")
        self.assertEqual(d["description"], SRD)
        self.assertEqual(d["duration"], {"kind": "hours", "amount": 1})
        self.assertNotIn("concentration", d["duration"])
        z = d["effects"][0]["zone"]
        self.assertEqual((d["range"]["feet"], z["shape"], z["size_ft"], z["anchor"], z["flags"]),
                         (60, "sphere", 60, "point", ["daylight"]))
        rc, out = validate(d)
        self.assertEqual(rc, 0, out)


if __name__ == "__main__":
    unittest.main()
