"""Phase 3 positive specimen (Bestow Curse) validates as one pack, and the Phase 3 cross-field rules refuse
their negative edits with the loader's wording (docs/CONTENT_CONVENTIONS.md section 89, provisional)."""
from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

import run_negative as rn

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]


def docs():
    return {p.stem: json.loads(p.read_text(encoding="utf-8")) for p in sorted((HERE / "fixtures" / "phase3").glob("*.json"))}


def validate(d):
    with tempfile.TemporaryDirectory() as tmp:
        return rn.run(rn.make_pack(Path(tmp), "test.neg", d))


class Phase3Specimens(unittest.TestCase):
    def test_specimens_validate(self):
        d = docs()
        self.assertEqual(set(d), {"bestow_curse"})
        bc = d["bestow_curse"]
        self.assertEqual(bc["id"], "srd51.spell.bestow_curse")
        self.assertEqual(bc["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
        self.assertEqual((bc["level"], bc["school"], bc["range"]), (3, "necromancy", {"kind": "touch"}))
        self.assertEqual(bc["duration"], {"kind": "minutes", "amount": 1, "concentration": True})
        self.assertIs(bc["curse_options"], True)
        self.assertEqual(bc["effects"][0]["save"], {"ability": "wis", "dc": "caster"})
        rc, out = validate(d)
        self.assertEqual(rc, 0, out)
        self.assertNotIn("WARN", out)

    def test_negative_edits(self):
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        base = docs()
        cases = [
            (lambda v: v.update(curse_options=False), "curse_options"),   # refused by the schema (const true)
            (lambda v: v["duration"].pop("concentration"), "curse_options needs a concentration spell"),
            (lambda v: v["effects"][0]["save"].update(ability="cha"), "curse_options needs save {ability: wis, dc: caster}"),
        ]
        for edit, want in cases:
            d = {k: json.loads(json.dumps(v)) for k, v in base.items()}
            edit(d["bestow_curse"])
            rc, out = validate(d)
            self.assertNotEqual(rc, 0, out)
            self.assertIn(want, out)
            self.assertIn(want, loader)

    def test_chosen_ability_on_save_allowed(self):   # C-1: saving throws made with the chosen ability
        d = docs()
        bc = d["bestow_curse"]
        bc.pop("curse_options")
        bc["effects"][0]["modifier"].update(stat="save", ability="chosen")
        rc, out = validate(d)
        self.assertEqual(rc, 0, out)
        bc["effects"][0]["modifier"].update(stat="damage", mode=None)
        bc["effects"][0]["modifier"].pop("mode")
        bc["effects"][0]["modifier"]["die"] = 4
        rc, out = validate(d)
        self.assertNotEqual(rc, 0, out)
        self.assertIn("'ability' is not one of", out)   # the schema closes ability on damage modifiers


if __name__ == "__main__":
    unittest.main()
