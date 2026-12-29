"""Phase 3 summon specimens (Find Familiar, Conjure Animals) validate with srd51.core.
docs/CONTENT_CONVENTIONS.md section 90."""
from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import run_negative as rn

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
FIX = HERE / "fixtures" / "phase3_summons"
SRD = ROOT / "content" / "packs" / "srd51.core"

FAMILIAR_FORMS = [
    "srd51.monster.bat", "srd51.monster.cat", "srd51.monster.crab", "srd51.monster.lizard",
    "srd51.monster.owl", "srd51.monster.poisonous_snake", "srd51.monster.quipper",
    "srd51.monster.rat", "srd51.monster.raven", "srd51.monster.spider", "srd51.monster.weasel",
]


def spells():
    return {p.stem: json.loads(p.read_text(encoding="utf-8")) for p in sorted((FIX / "spells").glob("*.json"))}


def make_pack(root: Path) -> Path:
    docs = spells()
    pack = root / "test.phase3"
    (pack / "spells").mkdir(parents=True)
    contents = []
    for name, doc in docs.items():
        (pack / "spells" / f"{name}.json").write_text(json.dumps(doc, indent=2), encoding="utf-8")
        contents.append(f"spells/{name}.json")
    manifest = {
        "$schema": "manifest@1", "id": "test.phase3", "name": "phase3 summons", "version": "1.0.0",
        "engine_min": "0.1.0", "feature_level": 1, "api_level": 1, "rules_profile": "srd51",
        "requires": [], "optional": [],
        "depends": [{"id": "srd51.core", "version": "^1.0"}],
        "attribution": rn.ATTRIBUTION, "contents": sorted(contents),
    }
    (pack / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    return pack


class Phase3SummonSpecimens(unittest.TestCase):
    def test_specimens_validate(self):
        docs = spells()
        self.assertEqual(set(docs), {"find_familiar", "conjure_animals"})
        with tempfile.TemporaryDirectory() as tmp:
            pack = make_pack(Path(tmp))
            rc, out = rn.run(SRD, pack)
            self.assertEqual(rc, 0, out)
            self.assertNotIn("WARN", out)

    def test_srd_shape(self):
        docs = spells()
        ff = docs["find_familiar"]
        self.assertEqual(ff["casting_time"], {"kind": "hour", "amount": 1})
        self.assertTrue(ff["ritual"])
        self.assertEqual(ff["effects"][0]["archetypes"], FAMILIAR_FORMS)
        self.assertIs(ff["effects"][0]["requires_sight"], False)
        self.assertIn("you use your attack modifier for the roll", ff["description"])
        self.assertNotIn("action modifier", ff["description"])
        for missing in ("frog", "hawk", "sea_horse", "octopus"):
            self.assertNotIn("srd51.monster." + missing, ff["effects"][0]["archetypes"])
        ca = docs["conjure_animals"]
        self.assertEqual(ca["effects"][0]["max_slot"], 4)
        self.assertEqual([o["count"] for o in ca["effects"][0]["options"]], [1, 2, 4, 8])
        self.assertIn("four times as many with a 9th-level slot", ca["description"])

    def test_unauthored_forms_stay_out_of_the_pack(self):
        for name in ("frog", "hawk", "sea_horse"):
            self.assertFalse((SRD / "monsters" / f"{name}.json").exists())
            self.assertFalse((FIX / "monsters" / f"{name}.json").exists())


if __name__ == "__main__":
    unittest.main()
