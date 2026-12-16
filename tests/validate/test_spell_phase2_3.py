"""Phase 2.3 positive specimens (Sleet Storm, Flaming Sphere, Vampiric Touch, Enhance Ability) validate as
one pack, and the Phase 2.3 cross-field rules refuse their negative edits with the loader's wording
(docs/CONTENT_CONVENTIONS.md section 83). Call Lightning and Wind Wall have no specimen (deferred: docs/SRD_SPELLS_DEFERRED.md)."""
from __future__ import annotations

import copy
import json
import tempfile
import unittest
from pathlib import Path

import run_negative as rn

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]

SPELLS = {"sleet_storm", "flaming_sphere", "vampiric_touch", "enhance_ability"}


def docs():
    return {p.stem: json.loads(p.read_text(encoding="utf-8")) for p in sorted((HERE / "fixtures" / "phase2_3").glob("*.json"))}


def validate(d):
    with tempfile.TemporaryDirectory() as tmp:
        return rn.run(rn.make_pack(Path(tmp), "test.neg", d))


class Phase23Specimens(unittest.TestCase):
    def test_specimens_validate(self):
        d = docs()
        self.assertEqual(set(d), SPELLS)
        for k, v in d.items():
            self.assertEqual(v["id"], "srd51.spell." + k)
            self.assertEqual(v["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
        rc, out = validate(d)
        self.assertEqual(rc, 0, out)
        self.assertNotIn("WARN", out)

    def test_srd_numbers(self):   # SRD 5.1 (SRD-OGL_V5.1 PDF), not errata
        d = docs()
        z = d["sleet_storm"]["effects"][0]["zone"]
        self.assertEqual((d["sleet_storm"]["range"]["feet"], z["shape"], z["size_ft"], z["height_ft"], z["flags"]),
                         (150, "cylinder", 40, 20, ["difficult", "heavy_obscured"]))
        self.assertEqual([t["on"] for t in z["triggers"]], ["zone_enter", "zone_start_turn"])
        for t in z["triggers"]:
            self.assertEqual(t["effect"], {"kind": "save", "ability": "dex", "condition": "prone"})
            self.assertNotIn("group", t)   # default group 1: "for the first time on a turn"
        fz = d["flaming_sphere"]["effects"][0]["zone"]
        self.assertEqual((fz["shape"], fz["size_ft"], fz["anchor"], fz["unoccupied"], "move" in fz), ("sphere", 5, "point", True, False))
        self.assertEqual(fz["triggers"], [{"on": "zone_end_turn", "effect": {"kind": "save", "ability": "dex",
                                                                           "damage": {"dice": "2d6", "type": "fire"}, "on_success": "half"}}])
        vt = d["vampiric_touch"]
        self.assertEqual((vt["range"], vt["repeat"]), ({"kind": "self"}, {"action": "action"}))
        self.assertEqual(vt["effects"], [{"kind": "spell_attack", "attack": "melee", "damage": {"dice": "3d6", "type": "necrotic"},
                                          "heal_caster": "half_damage"}])
        ea = d["enhance_ability"]
        self.assertEqual(ea["effects"][0], {"kind": "temp_hp", "dice": "2d6", "if_chosen_ability": "con", "lost_on_end": True})
        self.assertEqual(ea["effects"][1]["modifier"]["ability"], "chosen")
        self.assertEqual(ea["effects"][1]["chosen_fall_guard"], {"ability": "dex", "max_ft": 20})
        self.assertEqual(ea["scaling"], {"upcast": {"targets": 1}})
        for k in ("flaming_sphere", "vampiric_touch"):
            self.assertEqual(d[k]["scaling"], {"upcast": {"dice": 1}})

    def test_negative_edits(self):
        loader = (ROOT / "engine/rules/content/src/spell_loader.cpp").read_text(encoding="utf-8")
        base = docs()
        cases = [
            ("vampiric_touch", lambda v: v["duration"].pop("concentration"), "repeat needs a concentration spell"),
            ("enhance_ability", lambda v: v.update(repeat={"action": "action"}), "repeat needs a spell_attack as the first effect"),
            ("enhance_ability", lambda v: (v["effects"][1]["modifier"].update(ability="con"), v["effects"][1].pop("chosen_fall_guard")),
             "effect if_chosen_ability needs an apply_modifier with modifier ability chosen"),
            ("enhance_ability", lambda v: v["duration"].pop("concentration"), "effect lost_on_end needs a concentration spell"),
            ("enhance_ability", lambda v: (v["effects"][0].pop("if_chosen_ability"), v["effects"][1]["modifier"].update(ability="dex")),
             "effects[1]: effect chosen_fall_guard needs modifier ability chosen"),
            ("vampiric_touch", lambda v: v["effects"].append({"kind": "spell_attack", "attack": "melee", "damage": {"dice": "1d6", "type": "necrotic"},
                                                              "heal_caster": "half_damage"}), "effects[1]: heal_caster is only allowed on the first effect"),
            ("flaming_sphere", lambda v: (v["range"].update(kind="self"), v["range"].pop("feet"), v["effects"][0]["zone"].update(anchor="creature")),
             "zone: unoccupied needs anchor point"),
        ]
        for name, edit, msg in cases:
            with self.subTest(msg=msg):
                d = {name: copy.deepcopy(base[name])}
                edit(d[name])
                rc, out = validate(d)
                self.assertNotEqual(rc, 0, out)
                self.assertIn(msg, out)
                self.assertTrue(msg.split("]: ", 1)[-1] in loader, msg)   # the loader refuses with the same wording


if __name__ == "__main__":
    unittest.main()
