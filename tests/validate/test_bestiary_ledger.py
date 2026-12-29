#!/usr/bin/env python3
"""Headless tests for the bestiary ledger and the validate bridge.

Run with the validator's unittest runner (same pattern as the other
content_validate_* files; this PR does not register a ctest name):

  python3 tools/validate/run_unittest_file.py tests/validate/test_bestiary_ledger.py

ledger.py and validate_bridge.py must not import Tk. Counts are pinned to the
ledger after the four insect swarms, azer, lemure, barbed devil, bearded devil, erinyes, night hag, the five L1 adult chromatic dragons, the five L2 adult metallic dragons, the five WY1 monsters (four dragon wyrmlings and the half-red dragon veteran), the five L3 ancient chromatic dragons, the GI batch (frost giant, fire giant, cloud giant, storm giant, and treant), the five WY2 metallic dragon wyrmlings (brass, copper, bronze, silver, and gold), the five L4 ancient metallic dragons (ancient brass, ancient copper, ancient bronze, ancient silver, and ancient gold), the GL batch (flesh golem, clay golem, stone golem, iron golem, and flying sword), the L5 tarrasque, and the YD batch (young blue, young green, young red, young bronze, young silver, and young gold), the CE batch (deva, planetar, djinni, and efreeti), the DV batch (bone devil, horned devil, and ice devil), the DM1 batch (dretch, vrock, hezrou, nalfeshnee, and glabrezu), and the DM2 batch (marilith, balor, pit fiend, nightmare, and magmin), and the SM1 batch (bat, lizard, weasel, spider, octopus, and giant rat (diseased)), the MN1 batch (behir, remorhaz, and tyrannosaurus rex), the MNG batch (roc, purple worm, and dragon turtle), and the MISC batch (warhorse skeleton, ogre zombie, homunculus, and assassin): 301 authored, 1 deferred. The mimic, the doppelganger, imp, quasit, and unicorn are authored. Swarms are not parked. The devils, night hag, the half-red dragon veteran, the five ancient chromatic dragons, the base veteran, cloud giant, storm giant, and treant, the five WY2 metallic dragon wyrmlings, the five L4 ancient metallic dragons, the five GL monsters, the L5 tarrasque, young bronze, young silver, and young gold, the four CE monsters, the three DV devils (bone devil, horned devil, ice devil), and dretch, vrock, and glabrezu (DM1) are honest partials. Nalfeshnee is complete since the Phase 2.2 post-merge ledger review. Young blue, young green, and young red are not partial. Hezrou is not partial. Behir is partial for the killed-by-bite swallow limit. Remorhaz is partial; tyrannosaurus rex is complete since the Phase 2.2 post-merge ledger review. Purple worm and dragon turtle are partial; the roc is not. Homunculus and assassin are partial; the warhorse skeleton and ogre zombie are not. Parry is live (CONTENT_CONVENTIONS §80) and the longbow poison is until_cured. Parry was the only gap on noble, bandit captain, gladiator, and erinyes; knight stays partial for Leadership, and marilith stays partial for Reactive and the tail's automatic hit. Partial marks and the partial count 110 stay (124 before the Dec 23 2026 ruling batch). Innate Spellcasting, Night Hag Items, Etherealness, and Nightmare Haunting stay description only. The centipede drop-to-0 sentence and the spider traits stay description only.
"""
from __future__ import annotations

import ast
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "bestiary_editor"))

import ledger  # noqa: E402

EDITOR = ROOT / "tools" / "bestiary_editor"
PACK = ROOT / "content" / "packs" / "srd51.core"
VALIDATOR = ROOT / "tools" / "validate" / "validate_packs.py"

# Deferred table ids after shield guardian left Deferred (## Deferred (1)).
PARKED_IDS = (
    "srd51.monster.mage",
)

_FIXTURE = """\
## Authored (2)
| monster | CR | mechanics carried as data | notes |
|---|---|---|---|
| Wolf | 1/4 | bite | authored |
| Not A Real Monster | 0 | none | **partial**: missing file |

### What the sim plays today (main at `deadbeef`)

| kind | compiles from | applies |
|---|---|---|
| extra_damage | on_hit | Hit |

## Deferred (1)

Prose mentions `srd51.monster.swarm_of_rats` and must not park it.

| monster | CR | blocking mechanic |
|---|---|---|
| Mimic (`srd51.monster.mimic`) | 2 | Shapechanger has no shape. |

### Re-check at `cfb5eed` (2026-10-19)

| landed mechanic | loads from content? | shape | unblocks |
|---|---|---|---|
| Pack Tactics | yes | trait | wolf |
"""


def _imports_tk(path: Path) -> list[str]:
    tree = ast.parse(path.read_text(encoding="utf-8"))
    hits: list[str] = []
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            for alias in node.names:
                if alias.name.split(".")[0] == "tkinter":
                    hits.append(alias.name)
        elif isinstance(node, ast.ImportFrom) and node.module:
            if node.module.split(".")[0] == "tkinter":
                hits.append(node.module)
    return hits


class LedgerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.book = ledger.load_ledger()

    def test_modules_under_test_do_not_import_tkinter(self):
        for name in ("ledger.py", "validate_bridge.py"):
            self.assertEqual(_imports_tk(EDITOR / name), [], name)

    def test_counts_match_headings_301_and_1(self):
        book = self.book
        self.assertEqual(book.authored_expected, 301)
        self.assertEqual(len(book.authored), 301)
        self.assertEqual(book.parked_expected, 1)
        self.assertEqual(len(book.parked), 1)
        self.assertEqual(len(book.partial), 110)   # 110: 107, plus imp, quasit, and unicorn (authored as honest partials). Prior: 107: 105, plus the mimic and the doppelganger (authored as honest partials). Prior: 105: 124 after the octopus ledger flip after #544, minus the 20 rows flipped by the Dec 23 2026 ruling batch, plus Animated Armor (back to partial for the dispel magic Constitution save). Prior: 124: 126 after the post-#537 ledger review in #543, minus the giant octopus and the octopus (octopus ledger flip after #544; Ink Cloud is create_zone since #544, §86, and was the only partial reason on both rows). Prior: 126: 127 after the bone devil flip, minus the lemure (post-#537 ledger review in #543; §2.16 accept-as-final on Hellish Rejuvenation, Zach, Dec 1 2026). Prior: 127: 128 after the post-jump ledger review, minus the bone devil (post-#537 ledger review after Devil's Sight; Devil's Sight was its only partial reason). Prior: 128: 132 after the Phase 2.2 post-merge ledger review, minus giant toad, giant frog, lion and bulette (post-jump ledger review after #536, Rules' ruling on the jumping ledger as relayed by Producer). Prior: 132: 134 after the Phase 2.2 post-merge ledger review, minus grick and chimera (Rules ruling 6370577911). Prior: 134: 137 after the Parry ledger flip, minus wyvern, nalfeshnee, and tyrannosaurus rex (Phase 2.2 post-merge ledger review after #534). Prior: 137: 141 after the Phase 1.3 flip 2, minus noble, bandit captain, gladiator, and erinyes (Parry ledger flip after #533). Prior: 141: 147 after the Phase 1.3 flip 1, minus copper, bronze and gold dragon wyrmling and young copper, young bronze and young gold dragon (Phase 1.3 flip 2). Prior: 147: 151 after the MNG batch, plus homunculus and assassin (MISC), minus silver dragon wyrmling, young silver dragon, brass dragon wyrmling and young brass dragon (Phase 1.3 ledger flip). Prior: 151 after the MNG batch, plus homunculus and assassin (MISC). The warhorse skeleton and ogre zombie are not partial. Prior: 149 after the MN1 batch, plus purple worm and dragon turtle (MNG). The roc is not partial. Prior: 147: 146 after remorhaz and tyrannosaurus rex, plus behir (the killed-by-bite swallow limit). Prior: 144 after the SM1 batch, plus remorhaz and tyrannosaurus rex (MN1). Prior: 142 after the DM2 batch, plus octopus and giant rat (diseased) (SM1). Prior: 137 after the DM1 batch, plus marilith, balor, pit fiend, nightmare, and magmin (DM2). Prior: 133 after the DV batch, plus dretch, vrock, glabrezu, and nalfeshnee (DM1). Hezrou is not partial. Prior: 130 after the CE batch, plus the three DV devils (bone devil, horned devil, and ice devil). Prior: 126 after the YD batch, plus the four CE monsters (deva, planetar, djinni, and efreeti). Prior: 123 after the L5 tarrasque, plus young bronze, young silver, and young gold (YD). Young blue, young green, and young red are not partial
        self.assertEqual(book.count_errors(), ())
        partial_ids = {row.monster_id for row in book.partial}
        for mid in ("srd51.monster.panther", "srd51.monster.tiger", "srd51.monster.saber_toothed_tiger",
                    "srd51.monster.warhorse", "srd51.monster.elephant", "srd51.monster.triceratops",
                    "srd51.monster.mammoth"):
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.grimlock",
                    "srd51.monster.cloud_giant", "srd51.monster.storm_giant", "srd51.monster.treant",
                    "srd51.monster.ancient_brass_dragon", "srd51.monster.ancient_copper_dragon",
                    "srd51.monster.ancient_bronze_dragon", "srd51.monster.ancient_silver_dragon",
                    "srd51.monster.ancient_gold_dragon",
                    "srd51.monster.flesh_golem", "srd51.monster.clay_golem", "srd51.monster.stone_golem",
                    "srd51.monster.flying_sword",
                    "srd51.monster.tarrasque",
                    "srd51.monster.deva", "srd51.monster.planetar", "srd51.monster.djinni", "srd51.monster.efreeti",
                    "srd51.monster.horned_devil", "srd51.monster.ice_devil",
                    "srd51.monster.dretch", "srd51.monster.vrock", "srd51.monster.glabrezu",
                    "srd51.monster.marilith", "srd51.monster.balor", "srd51.monster.pit_fiend",
                    "srd51.monster.nightmare", "srd51.monster.magmin"):
            self.assertIn(mid, partial_ids)
        self.assertIn("srd51.monster.giant_rat_diseased", partial_ids)   # SM1: the disease is description only
        for mid in ("srd51.monster.octopus", "srd51.monster.giant_octopus"):   # octopus ledger flip after #544: Ink Cloud is create_zone since #544 (§86) and was the only partial reason
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.remorhaz",):   # MN1: Heated Body. Behir is complete since the Dec 23 2026 ruling batch (bite-kill swallow limit engine-wide, disclosed). Tyrannosaurus rex is complete since the Phase 2.2 post-merge ledger review
            self.assertIn(mid, partial_ids)
        for mid in ("srd51.monster.purple_worm",):   # MNG: the swallow and Tunneler are description only. Dragon turtle is complete since the Dec 23 2026 ruling batch
            self.assertIn(mid, partial_ids)
        self.assertNotIn("srd51.monster.roc", partial_ids)   # MNG: the roc is fully authored
        for mid in ("srd51.monster.homunculus", "srd51.monster.assassin"):   # MISC: the fail-by-5 clause and Telepathic Bond, and Assassinate, are description only
            self.assertIn(mid, partial_ids)
        for mid in ("srd51.monster.warhorse_skeleton", "srd51.monster.ogre_zombie"):   # MISC: fully authored
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.silver_dragon_wyrmling", "srd51.monster.young_silver_dragon"):   # Phase 1.3: Paralyzing Breath is mechanical; nothing remains
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.brass_dragon_wyrmling", "srd51.monster.young_brass_dragon"):   # Phase 1.3, Rules ruling (b): complete, with the Sleep prone/drop engine-wide limit label kept
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.adult_silver_dragon",):   # Phase 1.3: stays partial. Adult brass is complete since the Dec 23 2026 ruling batch
            self.assertIn(mid, partial_ids)
        for mid in ("srd51.monster.copper_dragon_wyrmling", "srd51.monster.young_copper_dragon"):   # Phase 1.3 flip 2: Slowing Breath is mechanical (#530); nothing remains
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.bronze_dragon_wyrmling", "srd51.monster.young_bronze_dragon"):   # Phase 1.3 flip 2: Repulsion Breath is mechanical (#529); Amphibious stays descriptive as on the complete black and green wyrmling rows
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.gold_dragon_wyrmling", "srd51.monster.young_gold_dragon"):   # Phase 1.3 flip 2: Weakening Breath is mechanical (#530); Amphibious stays descriptive as on the complete black and green wyrmling rows
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.adult_bronze_dragon", "srd51.monster.adult_gold_dragon"):   # Phase 1.3 flip 2: stay partial (Change Shape). Adult copper is complete since the Dec 23 2026 ruling batch
            self.assertIn(mid, partial_ids)
        for mid in ("srd51.monster.noble", "srd51.monster.bandit_captain", "srd51.monster.gladiator", "srd51.monster.erinyes"):   # Parry ledger flip after #533: Parry is live and nothing else remains
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.knight", "srd51.monster.marilith"):   # Parry is live (#533); knight stays partial for Leadership, marilith for Reactive and the tail's automatic hit
            self.assertIn(mid, partial_ids)
        for mid in ("srd51.monster.wyvern", "srd51.monster.nalfeshnee", "srd51.monster.tyrannosaurus_rex"):   # Phase 2.2 post-merge ledger review after #534: the Multiattack condition is enforced and nothing else remains
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.grick", "srd51.monster.chimera"):   # Rules ruling 6370577911: grick's Stone Camouflage is descriptive as on the grimlock, stone giant and xorn; the chimera's lead-first order is an engine-wide limit (§81 Order). Both complete
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.giant_toad", "srd51.monster.giant_frog", "srd51.monster.lion", "srd51.monster.bulette"):   # post-jump ledger review after #536: the leap is carried as data by the `leap` trait (§82); Rules' ruling on the jumping ledger as relayed by Producer. Amphibious stays descriptive; the AI notes are not partial reasons
            self.assertNotIn(mid, partial_ids)
        self.assertNotIn("srd51.monster.bone_devil", partial_ids)   # post-#537 ledger review: Devil's Sight is engine data since #537 (§85) and was the bone devil's only partial reason
        for mid in ("srd51.monster.adult_white_dragon", "srd51.monster.adult_black_dragon", "srd51.monster.adult_green_dragon",
                    "srd51.monster.adult_blue_dragon", "srd51.monster.adult_red_dragon", "srd51.monster.adult_brass_dragon",
                    "srd51.monster.adult_copper_dragon", "srd51.monster.ancient_white_dragon", "srd51.monster.ancient_black_dragon",
                    "srd51.monster.ancient_green_dragon", "srd51.monster.ancient_blue_dragon", "srd51.monster.ancient_red_dragon",
                    "srd51.monster.dragon_turtle", "srd51.monster.behir", "srd51.monster.iron_golem", "srd51.monster.gorgon",
                    "srd51.monster.veteran", "srd51.monster.half_red_dragon_veteran", "srd51.monster.elk", "srd51.monster.giant_elk"):
            # Dec 23 2026 ruling batch
            self.assertNotIn(mid, partial_ids)
        for mid in ("srd51.monster.ancient_brass_dragon", "srd51.monster.basilisk", "srd51.monster.medusa", "srd51.monster.flesh_golem",
                    "srd51.monster.clay_golem", "srd51.monster.stone_golem", "srd51.monster.flying_sword", "srd51.monster.darkmantle"):
            self.assertIn(mid, partial_ids)   # Dec 23 2026 ruling batch: other gaps remain
        for mid in ("srd51.monster.barbed_devil", "srd51.monster.bearded_devil", "srd51.monster.horned_devil", "srd51.monster.ice_devil"):   # post-#537 ledger review: Devil's Sight is engine data since #537, but other SRD mechanics remain unmodelled
            self.assertIn(mid, partial_ids)
        self.assertNotIn("srd51.monster.lemure", partial_ids)   # post-#537 ledger review in #543: Devil's Sight is engine data since #537 and was the lemure's only other gap; Hellish Rejuvenation is the §2.16 accept-as-final (Zach, Dec 1 2026), an accepted description-only clause
        for mid in ("srd51.monster.young_blue_dragon", "srd51.monster.young_green_dragon",
                    "srd51.monster.young_red_dragon",
                    "srd51.monster.hezrou"):
            self.assertNotIn(mid, partial_ids)

    def test_partial_is_subset_of_authored(self):
        authored_ids = [row.monster_id for row in self.book.authored]
        partial_ids = [row.monster_id for row in self.book.partial]
        self.assertEqual(len(authored_ids), len(set(authored_ids)))
        self.assertTrue(set(partial_ids) < set(authored_ids))
        self.assertIn("srd51.monster.drow", partial_ids)
        self.assertNotIn("srd51.monster.kobold", partial_ids)   # Sunlight Sensitivity wired (CONTENT_CONVENTIONS §73)
        self.assertNotIn("srd51.monster.wight", partial_ids)    # accepted as final: zombie rising is out-of-encounter text
        for cleared in ("quipper", "swarm_of_quippers", "hunter_shark", "giant_shark"):   # Blood Frenzy wired (CONTENT_CONVENTIONS §78)
            self.assertNotIn(f"srd51.monster.{cleared}", partial_ids)
        self.assertIn("srd51.monster.sahuagin", partial_ids)   # Shark Telepathy and Limited Amphibiousness stay descriptive
        self.assertNotIn("srd51.monster.wolf", partial_ids)
        for row in self.book.authored:
            self.assertEqual(row.partial, ledger.PARTIAL_MARK in row.notes)

    def test_demo_rows(self):
        by_id = {row.monster_id: row for row in self.book.authored}
        wolf = by_id["srd51.monster.wolf"]
        self.assertEqual(wolf.name, "Wolf")
        self.assertFalse(wolf.partial)
        self.assertEqual(wolf.path, ledger.DEFAULT_MONSTERS_DIR / "wolf.json")
        self.assertTrue(wolf.path.is_file())
        kobold = by_id["srd51.monster.kobold"]
        self.assertFalse(kobold.partial)
        roper = by_id["srd51.monster.roper"]
        self.assertTrue(roper.partial)
        self.assertEqual(roper.path, ledger.DEFAULT_MONSTERS_DIR / "roper.json")
        mound = by_id["srd51.monster.shambling_mound"]
        self.assertTrue(mound.partial)
        self.assertEqual(mound.name, "Shambling Mound")
        self.assertEqual(mound.path, ledger.DEFAULT_MONSTERS_DIR / "shambling_mound.json")
        stalker = by_id["srd51.monster.invisible_stalker"]
        self.assertTrue(stalker.partial)
        self.assertEqual(stalker.name, "Invisible Stalker")
        self.assertEqual(stalker.path, ledger.DEFAULT_MONSTERS_DIR / "invisible_stalker.json")
        hag = by_id["srd51.monster.sea_hag"]
        self.assertTrue(hag.partial)
        self.assertEqual(hag.name, "Sea Hag")
        self.assertEqual(hag.path, ledger.DEFAULT_MONSTERS_DIR / "sea_hag.json")
        water = by_id["srd51.monster.water_elemental"]
        self.assertTrue(water.partial)
        self.assertEqual(water.name, "Water Elemental")
        self.assertEqual(water.path, ledger.DEFAULT_MONSTERS_DIR / "water_elemental.json")
        green = by_id["srd51.monster.green_hag"]
        self.assertTrue(green.partial)
        self.assertEqual(green.name, "Green Hag")
        self.assertEqual(green.path, ledger.DEFAULT_MONSTERS_DIR / "green_hag.json")
        self.assertEqual(kobold.path, ledger.DEFAULT_MONSTERS_DIR / "kobold.json")
        weasel = by_id["srd51.monster.weasel"]
        self.assertEqual(weasel.name, "Weasel")
        self.assertFalse(weasel.partial)
        self.assertIn("keen_senses", weasel.notes)
        self.assertIn("one target", weasel.notes)
        self.assertIn("one creature", weasel.notes)
        self.assertEqual(weasel.path, ledger.DEFAULT_MONSTERS_DIR / "weasel.json")
        bite = next(a for a in json.loads(weasel.path.read_text(encoding="utf-8"))["actions"] if a["id"] == "bite")
        self.assertIn("one target", bite["description"])
        self.assertNotIn("one creature", bite["description"])
        will = by_id["srd51.monster.will_o_wisp"]
        self.assertEqual(will.name, "Will-o'-Wisp")
        self.assertTrue(will.path.is_file())
        parked = {row.monster_id: row for row in self.book.parked}
        self.assertNotIn("srd51.monster.roper", parked)
        self.assertNotIn("srd51.monster.shambling_mound", parked)
        self.assertNotIn("srd51.monster.invisible_stalker", parked)
        self.assertNotIn("srd51.monster.sea_hag", parked)
        self.assertNotIn("srd51.monster.water_elemental", parked)
        self.assertNotIn("srd51.monster.green_hag", parked)
        succ = by_id["srd51.monster.succubus"]
        self.assertTrue(succ.partial)
        self.assertEqual(succ.name, "Succubus")
        self.assertEqual(succ.path, ledger.DEFAULT_MONSTERS_DIR / "succubus.json")
        self.assertNotIn("srd51.monster.succubus", parked)
        ghost = by_id["srd51.monster.ghost"]
        self.assertTrue(ghost.partial)
        self.assertEqual(ghost.name, "Ghost")
        self.assertEqual(ghost.path, ledger.DEFAULT_MONSTERS_DIR / "ghost.json")
        self.assertNotIn("srd51.monster.ghost", parked)
        guardian = by_id["srd51.monster.shield_guardian"]
        self.assertTrue(guardian.partial)
        self.assertEqual(guardian.name, "Shield Guardian")
        self.assertEqual(guardian.path, ledger.DEFAULT_MONSTERS_DIR / "shield_guardian.json")
        self.assertNotIn("srd51.monster.shield_guardian", parked)
        for mid, name, stem in (
            ("srd51.monster.azer", "Azer", "azer.json"),
            ("srd51.monster.barbed_devil", "Barbed Devil", "barbed_devil.json"),
            ("srd51.monster.bearded_devil", "Bearded Devil", "bearded_devil.json"),
            ("srd51.monster.night_hag", "Night Hag", "night_hag.json"),
        ):
            row = by_id[mid]
            self.assertTrue(row.partial, mid)
            self.assertEqual(row.name, name)
            self.assertEqual(row.path, ledger.DEFAULT_MONSTERS_DIR / stem)
            self.assertNotIn(mid, parked)
        lemure = by_id["srd51.monster.lemure"]   # post-#537 ledger review in #543: Devil's Sight is engine data since #537; Hellish Rejuvenation is the §2.16 accept-as-final (Zach, Dec 1 2026)
        self.assertFalse(lemure.partial)
        self.assertEqual(lemure.name, "Lemure")
        self.assertEqual(lemure.path, ledger.DEFAULT_MONSTERS_DIR / "lemure.json")
        self.assertNotIn("srd51.monster.lemure", parked)
        erinyes = by_id["srd51.monster.erinyes"]   # Parry ledger flip after #533: Parry is live and nothing else remains
        self.assertFalse(erinyes.partial)
        self.assertEqual(erinyes.name, "Erinyes")
        self.assertEqual(erinyes.path, ledger.DEFAULT_MONSTERS_DIR / "erinyes.json")
        self.assertNotIn("srd51.monster.erinyes", parked)
        for mid, name, stem in (("srd51.monster.mimic", "Mimic", "mimic.json"),
                                ("srd51.monster.doppelganger", "Doppelganger", "doppelganger.json"),
                                ("srd51.monster.imp", "Imp", "imp.json"),
                                ("srd51.monster.quasit", "Quasit", "quasit.json"),
                                ("srd51.monster.unicorn", "Unicorn", "unicorn.json")):
            row = by_id[mid]
            self.assertTrue(row.partial, mid)   # Shapechanger (coming Shapechanger engine) and the other named gaps
            self.assertEqual(row.name, name)
            self.assertEqual(row.path, ledger.DEFAULT_MONSTERS_DIR / stem)
            self.assertNotIn(mid, parked)

    def test_parked_ids_are_the_deferred_table(self):
        self.assertEqual(tuple(row.monster_id for row in self.book.parked), PARKED_IDS)
        authored = {row.monster_id for row in self.book.authored}
        self.assertTrue(authored.isdisjoint(PARKED_IDS))
        # The Deferred prose names an authored monster; it must not become parked.
        self.assertIn("srd51.monster.swarm_of_rats", authored)
        self.assertNotIn("srd51.monster.goblin", authored)
        names = {row.name for row in self.book.authored}
        self.assertNotIn("extra_damage", names)
        self.assertNotIn("set_hp", names)
        parked_names = {row.name for row in self.book.parked}
        self.assertNotIn("Pack Tactics", parked_names)
        self.assertNotIn("Undead Fortitude", parked_names)

    def test_real_ledger_has_no_unmapped_names(self):
        self.assertEqual(self.book.warnings, ())
        for row in self.book.authored:
            self.assertIsNotNone(row.path, row.name)
            self.assertTrue(row.path.is_file())

    def test_fixture_skips_subsections_and_does_not_guess(self):
        with tempfile.TemporaryDirectory() as tmp:
            monsters = Path(tmp)
            (monsters / "wolf.json").write_text("{}\n", encoding="utf-8")
            book = ledger.parse_ledger(_FIXTURE, monsters, source=Path("fixture.md"))
        self.assertEqual(book.count_errors(), ())
        self.assertEqual(len(book.authored), 2)
        self.assertEqual(len(book.parked), 1)
        self.assertEqual(book.authored[0].monster_id, "srd51.monster.wolf")
        self.assertIsNotNone(book.authored[0].path)
        missing = book.authored[1]
        self.assertTrue(missing.partial)
        self.assertIsNone(missing.path)
        self.assertEqual(missing.monster_id, "srd51.monster.not_a_real_monster")
        self.assertEqual(book.parked[0].monster_id, "srd51.monster.mimic")
        self.assertTrue(any("unmapped authored name" in warning for warning in book.warnings))
        self.assertNotIn("srd51.monster.swarm_of_rats", {row.monster_id for row in book.parked})
        self.assertNotIn("extra_damage", {row.name for row in book.authored})
        self.assertNotIn("Pack Tactics", {row.name for row in book.parked})

    def test_heading_mismatch_fails_the_self_check(self):
        text = _FIXTURE.replace("## Authored (2)", "## Authored (9)", 1)
        book = ledger.parse_ledger(text, Path("."), source=Path("fixture.md"))
        self.assertIn("authored rows 2 != heading 9", book.count_errors())


class SoftBlockTests(unittest.TestCase):
    """Parked ids are warned out of playable scenario rosters. Partials are not."""

    @classmethod
    def setUpClass(cls):
        cls.book = ledger.load_ledger()

    def _lines(self, doc: dict, book: ledger.Ledger | None = None) -> list[str]:
        blocks = ledger.soft_blocks_for_scenario(doc, self.book if book is None else book)
        return [block.line() for block in blocks]

    def test_shipped_scenarios_have_no_parked_roster_ids(self):
        root = ROOT / "scenarios"
        found = sorted(root.glob("*/scenario.json"))
        self.assertGreaterEqual(len(found), 1)
        for path in found:
            doc = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(self._lines(doc), [], path.name)

    def test_parked_mage_is_soft_blocked_on_either_roster_side(self):
        doc = {
            "party": [
                {"id": "fighter", "archetype": "srd51.character.fighter_1"},
                {"id": "hidden", "archetype": "srd51.monster.mage"},
            ],
            "monsters": [
                "not-an-actor",
                {"id": "also", "archetype": "srd51.monster.mage"},
                {"id": "blank"},
            ],
        }
        lines = self._lines(doc)
        self.assertEqual(len(lines), 2)
        self.assertIn("party[1]", lines[0])
        self.assertIn("monsters[1]", lines[1])
        for line in lines:
            self.assertIn("'srd51.monster.mage'", line)
            self.assertIn("Mage", line)
            self.assertIn("Suggestion", line)
            self.assertIn("soft-blocked from this playable encounter", line)
            self.assertNotIn("stat block", line)

    def test_authored_partial_goblin_and_troll_are_playable(self):
        doc = {
            "monsters": [
                {"archetype": "srd51.monster.wolf"},
                {"archetype": "srd51.monster.kobold"},
                {"archetype": "srd51.monster.goblin"},
                {"archetype": "srd51.monster.troll"},
                {"archetype": 12},
            ]
        }
        self.assertEqual(self._lines(doc), [])
        self.assertIn("srd51.monster.drow", {row.monster_id for row in self.book.partial})
        self.assertIn("srd51.monster.troll", {row.monster_id for row in self.book.authored})
        self.assertNotIn("srd51.monster.troll", {row.monster_id for row in self.book.parked})

    def test_every_deferred_id_soft_blocks_and_prose_ids_do_not(self):
        for monster_id in PARKED_IDS:
            doc = {"monsters": [{"archetype": monster_id}]}
            lines = self._lines(doc)
            self.assertEqual(len(lines), 1, monster_id)
            self.assertIn(monster_id, lines[0])
        with tempfile.TemporaryDirectory() as tmp:
            book = ledger.parse_ledger(_FIXTURE, Path(tmp), source=Path("fixture.md"))
        # The fixture's Deferred prose names an authored id. It must not block.
        prose = {"monsters": [{"archetype": "srd51.monster.swarm_of_rats"}]}
        self.assertEqual(self._lines(prose, book), [])
        partial = {"monsters": [{"archetype": "srd51.monster.not_a_real_monster"}]}
        self.assertEqual(self._lines(partial, book), [])
        parked = {"party": [{"archetype": "srd51.monster.mimic"}]}
        lines = self._lines(parked, book)
        self.assertEqual(len(lines), 1)
        self.assertIn("party[0]", lines[0])
        self.assertIn("Shapechanger has no shape", lines[0])

    def test_non_document_and_note(self):
        self.assertEqual(ledger.soft_blocks_for_scenario([], self.book), ())  # type: ignore[arg-type]
        self.assertIn("scenario@1", ledger.SOFT_BLOCK_NOTE)
        self.assertIn("does not invent a stat block", ledger.SOFT_BLOCK_NOTE)
        editor = (EDITOR / "bestiary_editor.py").read_text(encoding="utf-8")
        self.assertIn("ledger.SOFT_BLOCK_NOTE", editor)


class BridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        import validate_bridge
        cls.vb = validate_bridge
        cls.code, cls.out = validate_bridge.validate_pack_output(PACK)
        proc = subprocess.run(
            [sys.executable, str(VALIDATOR), str(PACK)],
            cwd=ROOT,
            capture_output=True,
            text=True,
            check=False,
        )
        cls.cli_code = proc.returncode
        cls.cli_out = proc.stdout
        cls.cli_err = proc.stderr

    def test_pack_output_matches_cli(self):
        self.assertEqual(self.cli_err, "")
        self.assertEqual(self.code, self.cli_code)
        self.assertEqual(self.out, self.cli_out)
        self.assertEqual(self.code, 0)
        self.assertIn("ok   content/packs/srd51.core\n", self.out)
        self.assertIn("packs valid", self.out)

    def test_unedited_wolf_round_trip_matches_pack_output(self):
        rel = "monsters/wolf.json"
        doc = json.loads((PACK / rel).read_text(encoding="utf-8"))
        text = self.vb.canonical_json(doc)
        self.assertEqual(json.loads(text), doc)
        self.assertTrue(text.endswith("\n"))
        code, out = self.vb.validate_documents(PACK, {rel: doc})
        self.assertEqual(code, self.code)
        self.assertEqual(out, self.out)

    def test_edited_wolf_fails_with_derive_error(self):
        rel = "monsters/wolf.json"
        doc = json.loads((PACK / rel).read_text(encoding="utf-8"))
        doc["armor_class"]["value"] = 1
        code, out = self.vb.validate_documents(PACK, {rel: doc})
        self.assertNotEqual(code, 0)
        self.assertIn("FAIL content/packs/srd51.core\n", out)
        self.assertIn("monsters/wolf.json:", out)
        self.assertIn("derived AC", out)
        self.assertNotIn("FAIL content/packs/srd51.core", self.out)

    def test_check_monster_derive_for_derive_true(self):
        wolf = json.loads((PACK / "monsters" / "wolf.json").read_text(encoding="utf-8"))
        kobold = json.loads((PACK / "monsters" / "kobold.json").read_text(encoding="utf-8"))
        self.assertIs(wolf.get("derive"), True)
        self.assertIs(kobold.get("derive"), True)
        self.assertEqual(self.vb.monster_derive(PACK, wolf), ([], []))
        self.assertEqual(self.vb.monster_derive(PACK, kobold), ([], []))
        plain = dict(wolf)
        plain["derive"] = False
        self.assertEqual(self.vb.monster_derive(PACK, plain), ([], []))
        broken = json.loads(json.dumps(wolf))
        broken["armor_class"] = dict(broken["armor_class"], value=1)
        errs, warns = self.vb.monster_derive(PACK, broken)
        self.assertTrue(any("derived AC" in err for err in errs), errs)
        self.assertEqual(warns, [])


if __name__ == "__main__":
    unittest.main()
