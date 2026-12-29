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


if __name__ == "__main__":
    unittest.main()
