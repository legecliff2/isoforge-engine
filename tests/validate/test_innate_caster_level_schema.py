"""common@2 spellcasting: caster_level and spells are optional only on an innate-only block.

A block with slots, pact, or a non-empty prepared `spells` list still requires
caster_level and spells. monster@7 and the common@2 def stay on the current versions.
"""
from __future__ import annotations

import json
import unittest
from pathlib import Path

from jsonschema import Draft202012Validator
from referencing import Registry, Resource

import v4_helpers as h

ROOT = Path(__file__).resolve().parents[2]
SCHEMAS = ROOT / "schemas"
WOLF = ROOT / "content" / "packs" / "srd51.core" / "monsters" / "wolf.json"
WYRM = ROOT / "content" / "packs" / "srd51.core" / "monsters" / "silver_dragon_wyrmling.json"


def load(rel):
    return json.loads((SCHEMAS / rel).read_text(encoding="utf-8"))


def spellcasting_validator():
    c1 = load("common/v1.schema.json")
    c2 = load("common/v2.schema.json")
    reg = Registry().with_resources([
        (c1["$id"], Resource.from_contents(c1)),
        (c2["$id"], Resource.from_contents(c2)),
    ])
    return Draft202012Validator({"$ref": c2["$id"] + "#/$defs/spellcasting"}, registry=reg)


INNATE = {"ability": "cha", "at_will": ["srd51.spell.fire_bolt"]}


class InnateCasterLevelSchema(unittest.TestCase):
    def test_common2_innate_only_may_omit_caster_level_and_spells(self):
        v = spellcasting_validator()
        block = {"ability": "cha", "innate": INNATE}
        self.assertTrue(v.is_valid(block), list(v.iter_errors(block)))

    def test_common2_innate_only_may_omit_caster_level_with_empty_spells(self):
        v = spellcasting_validator()
        block = {"ability": "cha", "spells": [], "innate": INNATE}
        self.assertTrue(v.is_valid(block), list(v.iter_errors(block)))

    def test_common2_innate_only_may_still_author_caster_level(self):
        v = spellcasting_validator()
        block = {"ability": "cha", "caster_level": 3, "innate": INNATE}
        self.assertTrue(v.is_valid(block), list(v.iter_errors(block)))

    def test_common2_slot_caster_requires_caster_level_and_spells(self):
        v = spellcasting_validator()
        missing_level = {"ability": "int", "spells": ["srd51.spell.magic_missile"], "slots": {"1": 2}}
        self.assertFalse(v.is_valid(missing_level))
        missing_spells = {"ability": "int", "caster_level": 5, "slots": {"1": 2}}
        self.assertFalse(v.is_valid(missing_spells))
        with_both = {**missing_level, "caster_level": 5}
        self.assertTrue(v.is_valid(with_both), list(v.iter_errors(with_both)))

    def test_common2_prepared_spells_require_caster_level(self):
        v = spellcasting_validator()
        block = {"ability": "int", "spells": ["srd51.spell.fire_bolt"]}
        self.assertFalse(v.is_valid(block))

    def test_common2_mixed_innate_and_prepared_requires_caster_level(self):
        v = spellcasting_validator()
        block = {"ability": "cha", "spells": ["srd51.spell.fire_bolt"], "innate": INNATE}
        self.assertFalse(v.is_valid(block))

    def test_common2_pact_caster_requires_caster_level(self):
        v = spellcasting_validator()
        block = {"ability": "cha", "spells": [], "pact": {"level": 1, "slots": 1}}
        self.assertFalse(v.is_valid(block))
        with_level = {**block, "caster_level": 3}
        self.assertTrue(v.is_valid(with_level), list(v.iter_errors(with_level)))

    def test_common2_authored_caster_level_still_1_to_20(self):
        v = spellcasting_validator()
        base = {"ability": "int", "spells": ["srd51.spell.fire_bolt"]}
        self.assertFalse(v.is_valid({**base, "caster_level": 0}))
        self.assertFalse(v.is_valid({**base, "caster_level": 21}))
        self.assertTrue(v.is_valid({**base, "caster_level": 1}))

    def test_monster5_innate_only_omits_caster_level_and_spells(self):
        doc = json.loads(WOLF.read_text(encoding="utf-8"))
        self.assertEqual(doc["$schema"], "monster@5")
        doc["id"] = "test.v4.monster.innate_wolf"
        doc["spellcasting"] = {"ability": "cha", "innate": INNATE}
        errs, _warns = h.validate_in_memory(doc)
        self.assertEqual(errs, [], errs)

    def test_monster7_innate_only_omits_caster_level_and_spells(self):
        doc = json.loads(WYRM.read_text(encoding="utf-8"))
        self.assertEqual(doc["$schema"], "monster@7")
        doc["id"] = "test.v4.monster.innate_wyrm"
        doc["spellcasting"] = {"ability": "cha", "innate": INNATE}
        errs, _warns = h.validate_in_memory(doc)
        self.assertEqual(errs, [], errs)

    def test_monster_document_slot_caster_missing_caster_level_fails(self):
        doc = json.loads(WOLF.read_text(encoding="utf-8"))
        doc["id"] = "test.v4.monster.slot_wolf"
        doc["spellcasting"] = {"ability": "int", "spells": ["srd51.spell.magic_missile"], "slots": {"1": 1}}
        errs, _warns = h.validate_in_memory(doc)
        self.assertTrue(any("caster_level" in e for e in errs), errs)


class MephitInnateContent(unittest.TestCase):
    # SRD 5.1 print, pp. 331-332: Innate Spellcasting (1/Day), Charisma, no material components.
    CASES = {
        "steam_mephit": ("blur", None, {"v": True},
                         "The mephit can innately cast blur, requiring no material components. Its innate spellcasting ability is Charisma."),
        "ice_mephit": ("fog_cloud", None, {"v": True, "s": True},
                       "The mephit can innately cast fog cloud, requiring no material components. Its innate spellcasting ability is Charisma."),
        "magma_mephit": ("heat_metal", 10, {"v": True, "s": True, "m": {"text": "a piece of iron and a flame"}},
                         "The mephit can innately cast heat metal (spell save DC 10), requiring no material components. Its innate spellcasting ability is Charisma."),
    }
    PACK = ROOT / "content" / "packs" / "srd51.core"

    def monster(self, name):
        return json.loads((self.PACK / "monsters" / (name + ".json")).read_text(encoding="utf-8"))

    def test_mephits_follow_the_printed_innate_spellcasting(self):
        v = spellcasting_validator()
        for name, (spell, dc, _, printed) in self.CASES.items():
            with self.subTest(monster=name):
                doc = self.monster(name)
                expected = {"ability": "cha"}
                if dc is not None:
                    expected["dc"] = dc
                expected["innate"] = {"ability": "cha", "components": "as_listed",
                                      "per_day": {"1": ["srd51.spell." + spell]}}
                self.assertEqual(doc["spellcasting"], expected)
                for key in ("caster_level", "slots", "pact", "spells"):
                    self.assertNotIn(key, doc["spellcasting"])
                self.assertTrue(v.is_valid(doc["spellcasting"]), list(v.iter_errors(doc["spellcasting"])))
                errs, _ = h.validate_in_memory(doc)
                self.assertEqual(errs, [], errs)
                trait = next(t for t in doc["traits"] if t["id"] == "innate_spellcasting")
                self.assertTrue(trait["description"].startswith(printed))
                self.assertNotIn("Descriptive only", trait["description"])

    def test_mephit_innate_spells_exist_and_keep_their_components(self):
        for name, (spell, dc, components, _) in self.CASES.items():
            with self.subTest(monster=name):
                d = json.loads((self.PACK / "spells" / (spell + ".json")).read_text(encoding="utf-8"))
                self.assertEqual(d["id"], "srd51.spell." + spell)
                self.assertEqual(d["components"], components)
                self.assertFalse(any(e.get("kind") == "descriptive" for e in d["effects"]))
                if dc is not None:
                    cha = self.monster(name)["abilities"]["cha"]
                    self.assertEqual(dc, 8 + self.monster(name)["proficiency_bonus"] + (cha - 10) // 2)

    def test_mephit_innate_blocks_reject_invalid_changes(self):
        def slots(sc):
            sc["slots"] = {"1": 1}
        def pact(sc):
            sc["pact"] = {"level": 1, "slots": 1}
        def prepared(sc):
            sc["spells"] = ["srd51.spell.magic_missile"]
        def zero(sc):
            sc["innate"]["per_day"] = {"0": sc["innate"]["per_day"]["1"]}
        def components(sc):
            sc["innate"]["components"] = "no_material"
        def ability(sc):
            del sc["innate"]["ability"]
        v = spellcasting_validator()
        for name in self.CASES:
            for change in (slots, pact, prepared, zero, components, ability):
                with self.subTest(monster=name, change=change.__name__):
                    doc = self.monster(name)
                    change(doc["spellcasting"])
                    self.assertFalse(v.is_valid(doc["spellcasting"]))
                    errs, _ = h.validate_in_memory(doc)
                    self.assertTrue(errs)


if __name__ == "__main__":
    unittest.main()
