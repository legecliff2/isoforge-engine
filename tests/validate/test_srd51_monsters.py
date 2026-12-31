#!/usr/bin/env python3
"""Key stats of the srd51.core monster@4 batch vs the 5e-database table (ctest: content_validate_srd51_monsters).

`data/srd51_monsters_5e_database_a6212be.json` holds fields copied verbatim from 5e-bits/5e-database commit
a6212be (src/2014/en/5e-SRD-Monsters.json). For every authored monster this asserts AC, HP (average and
formula), CR / XP, size, creature type, speed, abilities, defenses and every attack (to-hit and damage dice).
Deviations from the table are listed in DEVIATIONS below with the reason.

Also pins the authored/deferred split (docs/SRD_MONSTERS_DEFERRED.md) and the mechanics that are data, not text.
"""
from __future__ import annotations

import json
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACK = ROOT / "content/packs/srd51.core"
TABLE = json.loads((Path(__file__).parent / "data/srd51_monsters_5e_database_a6212be.json").read_text(encoding="utf-8"))["monsters"]

CR = {"0": 0, "1/8": 0.125, "1/4": 0.25, "1/2": 0.5}
# Authored in this batch (monster@4, converted to monster@5 with derive: true). The goblin stays monster@3 (not part of this batch).
AUTHORED = sorted(TABLE)
# Deferred (docs/SRD_MONSTERS_DEFERRED.md "Deferred", 301 authored / 1 deferred): batch 3 and tier-A triage (mimic and doppelganger; green hag left when the stat block was authored). Quipper left the deferred list (Blood Frenzy is `blood_frenzy`, CONTENT_CONVENTIONS §78, also on swarm of quippers; swim-only walk 0). Giant Crab left once max_grapples landed (Druid gap G). Constrictor Snake and Elk left in CR 0.25 batch B. Giant Frog left in batch A (Swallow pattern); it stays authored and is not restored from batch B's stale deferred row. Giant Goat, Giant Sea Horse and Warhorse left in CR 1/2 batch D. CR 1/2 batch E (ice mephit, dust mephit, magma mephit, cockatrice, sahuagin) is authored; Cockatrice petrify stays partial; Sahuagin stays partial only for Shark Telepathy and Limited Amphibiousness (Blood Frenzy is `blood_frenzy`, §78), not new deferred monsters. Crocodile and Rust Monster left in CR 1/2 batch F (explicit partials, not a silent re-defer). Lion and tiger left in CR 1 batch G. C-PG clears panther and tiger; lion was partial for Running Leap only (complete since the post-jump ledger review after #536). Giant eagle, giant vulture and hippogriff are authored in that batch; none of them has Flyby on the SRD block. Duergar left in CR 1 batch H (Enlarge, Invisibility, and Duergar Resilience stay partials on the authored monster). CR 2 batch I authored polar bear, giant boar, giant elk, rhinoceros, saber-toothed tiger and hunter shark; polar bear is complete; giant boar and rhinoceros are complete (Charge is `charged_straight`, CONTENT_CONVENTIONS §74). Giant elk stays partial for the untyped extra 2d6 only (Hooves is the prone gate, C-PG; Charge is `charged_straight`). Saber-toothed tiger clears (Pounce is `charged_straight` plus the prone-bound bonus bite, C-PG). Hunter shark is complete (Blood Frenzy is `blood_frenzy`, §78). CR 2 batch J authored centaur, griffon, pegasus, ankheg, giant constrictor snake and minotaur skeleton; Centaur Charge is pike on_hit only (not a melee on_event). Minotaur Skeleton's 10-foot push is the gore `on_hit` `forced_move` (`up_to`, `then_prone`) with `moved_at_least_ft` 10 and `charged_straight` 10 (CONTENT_CONVENTIONS §74). CR 2 batch K authored druid, priest, merrow and wererat (druid's four missing spells stay in the trait text only; priest Divine Eminence is text only and Religion +4 is the printed total; merrow Pull is text only; wererat is the humanoid form, with shapechange, bite and the curse as text). Sea hag is a new deferral. Mimic is now authored as a partial (mimic/doppelganger batch). CR 2 batch L authored grick, swarm of poisonous snakes, gibbering mouther, will-o'-wisp and ochre jelly. Grick's beak-if-tentacles-hit gate is the Multiattack after_hit_same_target key (Phase 2.2). Gibbering Mouther Blinding Spittle is a point-origin sphere save_effect (recharge 5-6). Will-o'-wisp Consume Life, Ephemeral, Incorporeal Movement, Variable Illumination and Invisibility stay description only on the authored monster. Ochre Jelly Split stays a description-only trait. CR 3 batch M authored giant scorpion, minotaur, hell hound and winter wolf (no new deferrals). Minotaur has no Multiattack (one greataxe or one gore). CR 3 batch N authored manticore, werewolf and phase spider. Manticore Tail Spike Regrowth spike count is description only and the row stays green. Werewolf is the humanoid form (a6212be werewolf-human); hybrid/wolf AC 12, wolf speed 40, bite, claws and the lycanthropy curse stay description only. Phase spider Ethereal Jaunt stays description only (no Ethereal Plane). Stealth +6 is expertise (Dex +2 and 2×PB). CR 4 batch O authored black pudding, elephant and ettin. Black Pudding Corrosive Form contact acid, weapon and armor corrosion, and Split stay description only; condition immunities follow the SRD line (deafened) over a6212be. Elephant Stomp is a prone-gated action (C-PG). Ettin battleaxe and morningstar are naturals at the printed 2d8. Chuul and ghost are new deferrals. CR 4 batch P authored wereboar, weretiger, lamia and couatl. Wereboar and weretiger are the humanoid forms (a6212be wereboar-human / weretiger-human); hybrid and animal forms, tusks, bite, claws, lycanthropy and Charge/Pounce stay description only. Wereboar Relentless is live (damage_at_most 14, per_rest short) and keeps the SRD recharge name (a6212be omits it from the trait text, as giant boar). Lamia Innate Spellcasting and Intoxicating Touch stay description only (claws + dagger is the authored multiattack). Couatl Magic Weapons is {kind: magic_weapons}. Bite poisoned 24 hours (14400 rounds) is a save_condition; unconscious-while-poisoned and the wake action stay description only (no zero_hp.while). Constrict grapple restrains and is exclusive; the Medium-or-smaller gate stays in the text. Change Shape does not set shapechanger. Succubus is parked. CR 5 batch Q authored triceratops, giant crocodile and giant shark. Triceratops Stomp is a prone-gated action (C-PG). Giant crocodile Tail's not-grappled gate stays in the text. Giant shark Blood Frenzy is `blood_frenzy` (§78, as hunter shark). Troll, bulette and otyugh are new deferrals. CR 5 batch R authored earth elemental, fire elemental, salamander and xorn. Earth Glide and Siege Monster stay description only. Fire Form contact fire, Ignite, Illumination and Water Susceptibility stay description only (not emits_light). Salamander Heated Body and the tail's automatic hit stay description only; the spear is srd51.item.spear with weapon_dice_multiplier 2 and a printed extra 1d6 fire, and the tail grapple restrains and is exclusive. Xorn Earth Glide, Treasure Sense and Stone Camouflage stay descriptive and the row stays green. Xorn Claw is the printed 1d6 + 3. Air elemental and water elemental are parked. CR 5 batch S authored werebear and wraith. Werebear is the humanoid form (a6212be werebear-human); hybrid and bear forms, bite, claw, the lycanthropy curse, and Keen Smell stay description only. Wraith Create Specter stays a description-only special (no spawn construct). Gorgon, shambling mound, roper and unicorn are new deferrals. CR 6 batch T authored young white dragon, young brass dragon, chimera and wyvern (no new parks). Young white dragon is green (Ice Walk descriptive). Young brass Sleep Breath is a cone save_effect that shares Fire Breath's recharge (CONTENT_CONVENTIONS 29); the Unconscious prone and drop-held-items limit stays. Chimera's breath in place of bite or horns and wyvern's claws-while-flying substitution were description only on Multiattack when authored; claws is a standalone action. Since Phase 2.2 (#534) both are enforced by Multiattack condition keys (CONTENT_CONVENTIONS section 81). CR 6 batch U, merged onto Batch T (tip caab78fe, 186/16), authored mammoth and drider. Mammoth follows elephant / triceratops: Gore on_hit save_condition Str DC 18 with charged_straight 20, Stomp a prone-gated action (C-PG). Drider Multiattack is exactly four options (longsword x3, longsword x2 + bite, longbow x3, longbow x2 + bite; no mixed sword and bow). The two-handed longsword is the versatile action, not a fifth option. Innate Spellcasting (Wisdom DC 13), Sunlight Sensitivity, and the sleep clause stay description only. Perception +5 is proficiency; Stealth +9 is expertise. Invisible stalker and mage are new deferrals. CR 7 batch V, from tip 5ccd71cc (188/18), authored young black dragon and young copper dragon (Elf LOCK Option A, 190/18). Young black is green (Amphibious descriptive, black wyrmling; no partial flag). Young copper Slowing Breath and the shared recharge stay description only (young brass Sleep Breath; no mechanical Slow, no apply, no second recharge). Acid Breath is the mechanical save_effect line. No new parks. CR 7 batch W, merged onto Batch V (tip 1ed0dfa, 190/18), authored oni and parked shield guardian. Oni Multiattack is exactly two options (claw x2 or glaive x2; the SRD line is either/or, so the mixed glaive-and-claw option in a6212be action_options is not authored). Chain mail is srd51.item.chain_mail (AC 16). Glaive is srd51.item.glaive with weapon_dice_multiplier 2 (reach 10, +7 / 2d10+4). Claw is natural 1d8 Str (+7 / 1d8+4). Magic Weapons is {kind: magic_weapons}. Fly 30 is on speed. Arcana +5 and Perception +4 are proficiency; Deception +8 is expertise. Innate Spellcasting (Charisma DC 13), Change Shape, and Regeneration stay description only. Shield guardian is a new deferral (Bound and Spell Storing). Troll left the deferred list when regen content shipped (Phase B after the #383 loader): Keen Smell is keen_senses smell and Regeneration is regen amount 10 suppressed by acid and fire (test_troll_regen_content). Unicorn and mage stay deferred. Mimic and doppelganger are now authored as partials (mimic/doppelganger batch). Shambling mound left Deferred when the stat block was authored (test_shambling_mound). Roper left Deferred when the stat block was authored (test_roper). Bulette left Deferred when the stat block was authored (test_bulette). Gorgon left Deferred in B4 (area save_effect escalates). Chuul left Deferred in B3b (tentacles free rider). Otyugh left Deferred when the stat block was authored (test_otyugh). Air elemental left Deferred when the stat block was authored (test_air_elemental): air_form, whirlwind, multiattack slam x2. The 1-inch gap stays description only. The built-in AI does not use Whirlwind. Water elemental stays deferred. Invisible stalker left Deferred when the stat block was authored (test_invisible_stalker): innate_invisibility, multiattack slam x2, slam natural 2d6 Str. Faultless Tracker stays description only (not innate_invisibility, and not a tracking mechanic). See Invisibility, Faerie Fire outlined, and Branding Smite reveal_invisible versus a permanent holder stay open. Built-in AI targeting is unchanged.  Whether Invisible needs a Combat::hash tag stays open. Sea hag left Deferred when the stat block was authored (test_sea_hag): horrific_appearance, Death Glare drop_to_zero, claws natural 2d6 Str. There is no Multiattack. Amphibious stays descriptive. Illusory Appearance stays description only (not a disguise mechanic, no Investigation DC, no sudden-revelation flag). Water elemental left Deferred when the stat block was authored (test_water_elemental): water_form, freeze, whelm, multiattack slam x2, slam natural 2d8 Str. The 1-inch gap stays description only. Unable to breathe unless it can breathe water stays unmodelled. An ally's DC 14 Strength check to pull a creature or object out stays unmodelled. The built-in AI does not use Whelm. Green hag left Deferred when the stat block was authored (test_green_hag): illusory_appearance dc 20, invisible_passage, claws natural 2d8 Str. There is no Multiattack. Amphibious stays descriptive. Innate Spellcasting stays description only (the three at-will spells are in the pack; a6212be prints no caster level, so there is no innate block and no fake slots). Mimicry stays description only (as raven; the DC 14 Wisdom (Insight) check is not a check). The equipment sentence and which magic tracks stay escalated. A start while a figure is up is refused and the action is not spent. Discernment persists. Body art stays the true form (Art HOLD; no art assets). The built-in AI does not use either action. No new hash tag. Succubus left Deferred when the stat block was authored (test_succubus): charm_command, drain_max_hp, claw natural 1d6 Dex. Shapechanger, Etherealness, and Telepathic Bond stay description only. Etherealness is not the ghost §51 action. No new hash tag. Ghost left Deferred when the stat block was authored (test_ghost): horrifying_visage, etherealness, withering touch printed +5 / 4d6+3. Possession is a live save_effect (CONTENT_CONVENTIONS §59, #441): Recharge 6, DC 13 Charisma, possess: true, 24-hour same_source immunity. Ethereal Sight and Incorporeal Movement stay description only. Greater restoration does not reverse aging. aged_years is not hashed. Deep Ethereal is not a plane. No new hash tag. Shield guardian left Deferred when the stat block was authored (test_shield_guardian): bound radius 60, Shield ally_attacked ac_bonus 2, regain amount 10, multiattack fist x2, fist natural 2d6 Str reach 5. Spell Storing stays description only (HOLD). Same plane, the telepathic call, and the distance and direction stay descriptive. No amulet item. No new hash tag. Insect swarm variants are authored as separate ids (swarm of beetles, centipedes, spiders, wasps): beetles burrow 5, wasps walk 5 and fly 30 with no climb, spiders add description-only Spider Climb / Web Sense / Web Walker, and the centipede drop-to-0 sentence stays description only (no on_hit, no zero_hp). They are not parked. No new hash tag. The devil batch authored azer, lemure, barbed devil, and bearded devil as honest partials (test_devil_batch). Heated Body, Hellish Rejuvenation, Barbed Hide, Hurl Flame's flammable-object clause, Steadfast, the beard's can't-regain clause, and Infernal Wound stay description only on those rows. Devil's Sight is descriptive only (no engine flag). Night hag is an honest partial (test_night_hag). Change Shape is live (CONTENT_CONVENTIONS §58, trait: false; the type line has no (shapechanger) tag). Innate Spellcasting, Night Hag Items, Etherealness, and Nightmare Haunting stay description only. Etherealness is kind special, not the ghost §51 action. The heartstone gate is unbuilt. No new hash tag. Erinyes was authored as an honest partial (test_erinyes); it is complete since the Parry ledger flip (#539), because Parry is live and no other gap remains. Hellish Weapons is {kind: magic_weapons} and the printed extra 3d8 poison is on every weapon line. Magic Resistance is save_advantage magical true. The qualified resistance is resistances.nonmagical_not_silvered; SRD 5.1 says nonmagical attacks that aren't silvered, and a6212be says weapons. Multiattack is every count mix of longsword and longbow, with the two-handed longsword as its own grip (swords then bows). The longbow's Con DC 14 poisoned rider is until_cured (the SRD sentence is "removed by the lesser restoration spell or similar magic"; no timer and no repeat save). Parry is being_hit and ac_bonus 4 and is compiled since #533 (CONTENT_CONVENTIONS §80). There is no rope of entanglement. No new hash tag. 0xED is the bonus Dash grant (§86). 0xEE is Gust of Wind (§87). Unicorn and mage stay deferred. Mimic and doppelganger are now authored as partials (mimic/doppelganger batch). L1 authors five adult chromatic dragons at monster@7. Wing Attack's flight is then_fly (Phase 1.2b). Lair actions and regional effects are not authored. L2 authors five adult metallic dragons at monster@7 (adult brass, adult copper, adult bronze, adult silver, and adult gold). Adult brass Sleep Breath and adult silver Paralyzing Breath share the damage breath's recharge. Slowing Breath, Repulsion Breath, and Weakening Breath stay kind special until later Phase 1.1 PRs. Change Shape on adult bronze, silver, and gold stays description only. Amphibious on adult bronze and adult gold stays description only. YD authors six young dragons. Young silver and young brass are monster@7 (Paralyzing Breath and Sleep Breath share the damage breath's recharge). Young bronze Repulsion Breath and young gold Weakening Breath stay kind special until later Phase 1.1 PRs. Young blue, young green, and young red are not partial. Change Shape is not printed on these young blocks. No new parks.
DEFERRED: list[str] = ["mage"]   # docs/SRD_MONSTERS_DEFERRED.md: 301 / 1
# L1 adult chromatic dragons. monster@7. The other authored monsters stay monster@5.
ADULT_CHROMATIC = {
    "adult-white-dragon",
    "adult-black-dragon",
    "adult-green-dragon",
    "adult-blue-dragon",
    "adult-red-dragon",
}
# L2 adult metallic dragons. monster@7. The other authored monsters stay monster@5.
ADULT_METALLIC = {
    "adult-brass-dragon",
    "adult-copper-dragon",
    "adult-bronze-dragon",
    "adult-silver-dragon",
    "adult-gold-dragon",
}
# L3 ancient chromatic dragons. monster@7, Gargantuan. No visual key: bin_of resolves size to standin.gargantuan (#484).
ANCIENT_CHROMATIC = {
    "ancient-white-dragon",
    "ancient-black-dragon",
    "ancient-green-dragon",
    "ancient-blue-dragon",
    "ancient-red-dragon",
}
# L4 ancient metallic dragons. monster@7, Gargantuan. No visual key: bin_of resolves size to standin.gargantuan (#484).
ANCIENT_METALLIC = {
    "ancient-brass-dragon",
    "ancient-copper-dragon",
    "ancient-bronze-dragon",
    "ancient-silver-dragon",
    "ancient-gold-dragon",
}
# L5 tarrasque. monster@7, Gargantuan. No visual key: bin_of resolves size to standin.gargantuan (#484).
TARRASQUE = {"tarrasque"}
# Unicorn. monster@7 for legendary actions. The other authored monsters stay monster@5.
UNICORN = {"unicorn"}
# Phase 1.1: silver, brass, bronze, copper, and gold second breaths are monster@7 save_effects (shares_recharge_with).
SHARED_BREATH = {
    "silver-dragon-wyrmling",
    "brass-dragon-wyrmling",
    "bronze-dragon-wyrmling",
    "copper-dragon-wyrmling",
    "gold-dragon-wyrmling",
    "young-silver-dragon",
    "young-brass-dragon",
    "young-bronze-dragon",
    "young-copper-dragon",
    "young-gold-dragon",
}
# Authored attacks with no table damage option: the table copies one damage line per attack, the SRD text has a second.
EXTRA_ATTACKS = {
    ("bugbear", "javelin_thrown"): "SRD: 5 (1d6 + 2) piercing damage at range; the table lists only the melee 2d6 + 2.",
    # a6212be pins the humanoid form. These are the SRD 5.1 form attacks (checked in test_shapechanger_forms).
    ("wererat", "bite"): "Rat or hybrid only. +4 / 1d4 + 2 piercing. The lycanthropy curse stays description-only.",
    ("werewolf", "bite"): "Wolf or hybrid only. +4 / 1d8 + 2 piercing. The lycanthropy curse stays description-only.",
    ("werewolf", "claws"): "Hybrid only. +4 / 2d4 + 2 slashing.",
    ("wereboar", "tusks"): "Boar or hybrid only. +5 / 2d6 + 3 slashing. Charge is the on_hit. The curse stays description-only.",
    ("weretiger", "bite"): "Tiger or hybrid only. +5 / 1d10 + 3 piercing. The lycanthropy curse stays description-only.",
    ("weretiger", "claw"): "Tiger or hybrid only. +5 / 1d8 + 3 slashing. Pounce is the on_hit.",
    ("werebear", "bite"): "Bear or hybrid only. +7 / 2d10 + 4 piercing. The lycanthropy curse stays description-only.",
    ("werebear", "claw"): "Bear or hybrid only. +7 / 2d8 + 4 slashing.",
}
# Table attacks kept verbatim that are not weapon actions. C-PG moved Stomp onto the action list
# (a prone-gated weapon attack), so this set is empty. Hold rows are not added here.
DESCRIPTION_ONLY_ATTACKS = {
}
# Documented deviations: monster -> why the content differs from the raw table.
DEVIATIONS = {
    "lizardfolk": "AC: the table lists 13 (natural armor) and 15 (with shield); the SRD line is 15 and the Spiked Shield attack needs the shield.",
    "cult-fanatic": "HP: the a6212be mirror lists 22 (6d8-5), a mirror error; the SRD 5.1 block prints 33 (6d8 + 6), which Con 12 (+1 x 6 HD) gives. Authored as 33 (6d8+6) per Elf's ruling (HP_ERRATA).",
    "black-bear": "skills: the table omits Perception +3 although passive Perception is 13 (SRD block); the validator requires 10 + skill.",
    "gargoyle": "damage_resistances stays empty: the qualified resistance lives in the damage_mitigation trait effect.",
    "riding-horse": "xp: the table lists 25 XP; SRD 5.1 prints Challenge 1/4 (50 XP), and the SRD is authoritative (CR 1/4 = 50 XP).",
    "wight": "damage_resistances lists necrotic only: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (as gargoyle).",
    "vampire-spawn": "damage_resistances lists necrotic only: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (as gargoyle).",
    "mummy": "damage_resistances is empty: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (as gargoyle).",
    "shadow": "damage_resistances lists the five plain types: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (as gargoyle).",
    "specter": "damage_resistances lists the five plain types: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (as shadow). speed.hover is the printed fly hover flag.",
    "violet-fungus": "condition_immunities: the table lists blinded twice and omits deafened; the SRD line is blinded, deafened, frightened (as shrieker). Rotting Touch to_hit: the SRD prints +2 (the table agrees); the derivation gives -2 (Str 3 -4, PB +2). Carried as an approved attack_bonus override of +2 (printed value wins).",
    "shrieker": "condition_immunities: the table lists blinded twice and omits deafened; the SRD line is blinded, deafened, frightened.",
    "ghast": "Bite to_hit: the SRD prints +3 (the table agrees); the derivation gives +5 (Dex 17 +3, PB +2). Carried as an approved attack_bonus override of +3 (printed value wins).",
    "gladiator": "Spear (thrown) damage: the SRD prints one line for both uses, 11 (2d6 + 4); the derivation gives a thrown use no Brute die (1d6 + 4). Carried as an approved damage_override of 2d6+4 (CONTENT_CONVENTIONS 21; printed value wins).",
    "mule": "Hooves to_hit: the SRD prints +2 (the table agrees); the derivation gives +4 (Str 14 +2, PB +2). Carried as an approved attack_bonus override of +2 (printed value wins).",
    "swarm-of-rats": "type: the table says 'swarm of Tiny beasts', not in the creature_type enum; convention is beast + tag swarm (T&C-G15, sim #172).",
    "swarm-of-bats": "type: as swarm-of-rats (beast + tag swarm). Speed is walk 0 and fly 30, the printed line.",
    "swarm-of-ravens": "type: as swarm-of-rats (beast + tag swarm). skills: a6212be lists no proficiencies, but passive Perception is 15 and the SRD 5.1 block prints Perception +5 (Wis +1 and expertise). Authored as perception 5 (as black bear: the validator requires 10 + skill).",
    "panther": "One SRD 5.1 stat block. Leopard and Cougar are aliases of srd51.monster.panther, not separate documents.",
    "giant-wasp": "speed: a6212be lists walk 10 ft., fly 50 ft., and swim 50 ft. SRD 5.1 prints 10 ft., fly 50 ft. and no swim. Authored without swim (the SRD is authoritative, as riding-horse XP).",
    "swarm-of-insects": "type: as swarm-of-rats (beast + tag swarm). The base block is bites only (no poison). The four SRD 5.1 variant swarms are separate documents.",
    "swarm-of-beetles": "type: as swarm-of-rats (beast + tag swarm). speed.burrow 5 is the SRD variant (a6212be walk 20, burrow 5, climb 20). Walk and climb stay.",
    "swarm-of-centipedes": "type: as swarm-of-rats (beast + tag swarm). The drop-to-0 sentence is on Bites and is not a rider (no on_hit, no zero_hp).",
    "swarm-of-spiders": "type: as swarm-of-rats (beast + tag swarm). condition_immunities: a6212be omits grappled; the SRD variant does not drop the base swarm immunity, so content keeps grappled (as swarm of insects). Spider Climb, Web Sense, and Web Walker are description only.",
    "swarm-of-wasps": "type: as swarm-of-rats (beast + tag swarm). speed is walk 5 and fly 30. Climb is absent.",
    "swarm-of-quippers": "type: as swarm-of-rats (beast + tag swarm).",
    "crocodile": "speed: a6212be lists walk 20 ft. and swim 20 ft. SRD 5.1 prints 20 ft., swim 30 ft. Authored as swim 30 (the SRD is authoritative, as giant-wasp).",
    "deep-gnome": "xp: the table lists 50 XP; SRD 5.1 prints Challenge 1/2 (100 XP), and the SRD is authoritative (CR 1/2 = 100 XP, as riding-horse). One stat block: the a6212be index is deep-gnome-svirfneblin; Svirfneblin is an alias of srd51.monster.deep_gnome, not a separate document.",
    "polar-bear": "One SRD 5.1 stat block. Cave Bear is an alias of srd51.monster.polar_bear, not a separate document.",
    "saber-toothed-tiger": "Bite and Claw damage: the SRD prints +5 (1d10 + 5 / 2d6 + 5); Str 18 derives +4. Carried as an approved damage_override (CONTENT_CONVENTIONS 21; printed value wins). To-hit +6 derives (Str +4 and PB +2) and needs no attack_bonus.",
    "wererat": "damage_immunities stays empty: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (immunities.nonmagical_not_silvered, CONTENT_EFFECTS werewolf example; as gargoyle, but an immunity). The pin is the humanoid form (a6212be wererat-human). Bite is an EXTRA_ATTACKS form attack, not a row of that pin.",
    "priest": "skills.religion is the SRD print +4. Int 13 (+1) with PB 2 is proficiency +3 or expertise +5; neither matches. validate_packs.PRINTED_SKILL_TOTALS allowlists this one printed total. Medicine +7 is expertise and Persuasion +3 is proficiency.",
    "grick": "damage_resistances stays empty: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (as specter).",
    "will-o-wisp": "damage_resistances lists the five plain types: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (as specter). speed.hover is the printed fly hover flag. Shock to_hit: the SRD prints +4 (the table agrees); Dex 28 + PB 2 = +11. Carried as an approved attack_bonus override of +4 (printed value wins).",
    "ochre-jelly": "condition_immunities: the table lists blinded twice and omits deafened; the SRD line is blinded, charmed, deafened, exhaustion, frightened, prone (as gray ooze / gelatinous cube; same mirror shape as shrieker).",
    "werewolf": "damage_immunities stays empty: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (immunities.nonmagical_not_silvered, as wererat). The pin is the humanoid form (a6212be werewolf-human). Bite and claws are EXTRA_ATTACKS form attacks, not rows of that pin.",
    "wereboar": "damage_immunities stays empty: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (immunities.nonmagical_not_silvered, as wererat). The pin is the humanoid form (a6212be wereboar-human). Tusks are an EXTRA_ATTACKS form attack, not a row of that pin.",
    "weretiger": "damage_immunities stays empty: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (immunities.nonmagical_not_silvered, as wererat). The pin is the humanoid form (a6212be weretiger-human). Bite and claw are EXTRA_ATTACKS form attacks, not rows of that pin.",
    "couatl": "damage_immunities lists psychic only: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (immunities.nonmagical, the mummy/specter qualifier, as an immunity). Bite to_hit: the SRD prints +8 (the table agrees); Dex 20 (+5) + PB 2 = +7. Constrict to_hit: the SRD prints +6 (the table agrees); Str 16 (+3) + PB 2 = +5. Both are approved attack_bonus overrides (printed value wins).",
    "earth-elemental": "damage_resistances stays empty: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as grick).",
    "fire-elemental": "damage_resistances stays empty: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as grick).",
    "air-elemental": "damage_resistances lists lightning and thunder: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as fire elemental). speed has no walk key (fly 90 ft., hover); content walk is 0. Whirlwind is not an attack.",
    "water-elemental": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index water-elemental (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists acid: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as air elemental). Whelm is not an attack.",
    "salamander": "damage_resistances stays empty: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as grick).",
    "xorn": "damage_resistances stays empty: the qualified 'nonmagical weapons that aren't adamantine' entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_adamantine on piercing and slashing only, the gargoyle qualifier). Bludgeoning is not in that line.",
    "black-pudding": "condition_immunities: the table omits deafened; the SRD line is blinded, charmed, deafened, exhaustion, frightened, prone (as ochre jelly / gray ooze / gelatinous cube). a6212be drops deafened rather than listing blinded twice (the ochre-jelly mirror shape).",
    "werebear": "damage_immunities stays empty: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (immunities.nonmagical_not_silvered, as wererat). The pin is the humanoid form (a6212be werebear-human). Bite and claw are EXTRA_ATTACKS form attacks, not rows of that pin.",
    "wraith": "damage_resistances lists the five plain types: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as wight). speed.hover is the printed fly hover flag. Create Specter is not an attack.",
    "shambling-mound": "condition_immunities: the table lists blinded twice and omits deafened; the SRD line is blinded, deafened, exhaustion (as ochre jelly / shrieker). senses.blindsight is the integer 60; the printed parenthetical 'blind beyond this radius' has no separate key (as gray ooze). Engulf is not a weapon attack: both-hits contain is engulf_both_hits on Multiattack (CONTENT_CONVENTIONS §37).",
    "invisible-stalker": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index invisible-stalker (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances stays empty: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as air elemental).",
    "succubus": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index succubus-incubus (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. One stat block: the content id is srd51.monster.succubus. damage_resistances lists cold, fire, lightning, and poison: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as specter). Charm, Draining Kiss, and Etherealness are not attacks.",
    "ghost": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index ghost (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists acid, fire, lightning, and thunder: the qualified 'nonmagical weapons' entry lives in the damage_mitigation trait effect (resistances.nonmagical, as specter). Cold is an immunity, not a resistance. Withering Touch prints +5 / 4d6+3; Dex derives +3 / 4d6+1 and Str derives +0 / 4d6-2. Cha 17 would derive the print, and natural.ability is str or dex only, so attack_bonus and damage_override carry the printed totals and action ability is none. Etherealness, Horrifying Visage, and Possession are not attacks.",
    "shield-guardian": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index shield-guardian (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Regeneration's a6212be desc prints '1 hit. point.'; that period is a mirror typo and the authored sentence is 'at least 1 hit point.' Fist prints +7 / 2d6+4 and reach 5 ft.; Str 18 and PB 3 derive the totals, so there is no attack_bonus and no damage_override. Spell Storing, Bound's call, and Shield are not attacks.",
    "azer": "AC: the table lists 15 (natural armor) and 17 (with shield); the SRD line is 17 and the shield is equipped (as lizardfolk). Warhammer's second damage option is the versatile 1d10 + 3 line from the attack text, plus the same 1d6 fire (as salamander Spear).",
    "barbed-devil": "damage_resistances lists cold only: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as wraith). a6212be says 'nonmagical weapons'; the SRD 5.1 sentence is 'nonmagical attacks that aren't silvered.' Hurl Flame is a ranged spell attack with one range, so range is 150/150.",
    "bearded-devil": "damage_resistances lists cold only: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as wraith). a6212be says 'nonmagical weapons'; the SRD 5.1 sentence is 'nonmagical attacks that aren't silvered.' Beard damage is the printed 1d8 + 2 (Str derives 1d8 + 3).",
    "bone-devil": "The fixture row was absent. Appended at authoring (DV) from 5e-database a6212be index bone-devil (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold only: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as barbed-devil). a6212be says 'nonmagical weapons that aren't silvered'; SRD 5.1 prints 'nonmagical attacks that aren't silvered'. Sting prints +8 / 2d8+4 piercing plus 5d6 poison; Str 18 and PB 4 derive both, so there is no attack_bonus and no damage_override. The poison save is the on_hit save_condition (Con DC 14, poisoned 10 rounds, repeat_save end_of_turn, from the 1 minute print). Devil's Sight is engine data since #537: the trait carries `effect` `{\"kind\": \"devils_sight\"}` (CONTENT_CONVENTIONS §85). Verbatim grammar: none.",
    "horned-devil": "The fixture row was absent. Appended at authoring (DV) from 5e-database a6212be index horned-devil (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold only: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as barbed-devil). a6212be says 'nonmagical weapons that aren't silvered'; SRD 5.1 prints 'nonmagical attacks not made with silvered weapons'. The trait description uses the PDF wording. Fork and Tail derive +10 from Str 22 and PB 4 (no override). Hurl Flame prints +7 / 4d6: Str 22 would derive +10 and Dex 17 derives +7 only because Dex +3 equals Cha +3, so there is no attack_bonus (the override would not be needed) and ability none carries the Cha attack (barbed-devil Hurl Flame shape, range 150/150, one range). A Dex change would match a new derived to-hit; ability none keeps a Strength or Dexterity drain from recomputing it. Multiattack prints 'two with its fork and one with its tail' and Hurl Flame in place of any melee attack: the six multisets are the options (erinyes). Infernal Wound (tail) is deferred entirely: no on_hit and no stub (bearded-devil Glaive). Devil's Sight is engine data since #537: the trait carries `effect` `{\"kind\": \"devils_sight\"}` (CONTENT_CONVENTIONS §85). Verbatim grammar: none.",
    "ice-devil": "The fixture row was absent. Appended at authoring (DV) from 5e-database a6212be index ice-devil (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists nothing (the DB's resistance list is only the qualified entry): the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as barbed-devil). a6212be says 'nonmagical weapons that aren't silvered'; SRD 5.1 prints 'nonmagical attacks that aren't silvered'. damage_immunities: a6212be lists fire and poison; SRD 5.1 prints cold, fire, and poison (a wrong value: corrected, and the pinned row stays verbatim, IMMUNITY_ERRATA). Wall of Ice: SRD 5.1 prints 'Wall of Ice (Recharge 6)'; a6212be names it 'Wall of Ice' and has no usage key. The authored special action keeps the printed name and has no usage key (description only; clay-golem Haste). Bite, Claws, and Tail derive +10 from Str 21 and PB 5 (no override); each also deals 3d6 cold on its own damage line. Multiattack is one option (bite, claws, tail). Devil's Sight is engine data since #537: the trait carries `effect` `{\"kind\": \"devils_sight\"}` (CONTENT_CONVENTIONS §85). Verbatim grammar: none.",
    "dretch": "The fixture row was absent. Appended at authoring (DM1) from 5e-database a6212be index dretch (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. xp: the table lists 25; SRD 5.1 prints Challenge 1/4 (50 XP), and the SRD is authoritative (CR 1/4 = 50 XP, as riding-horse). The pinned xp stays 25. The SRD prints no nonmagical bludgeoning, piercing, and slashing line and no Magic Resistance, so neither is authored. Bite and Claws print +2 / 1d6 and +2 / 2d4; Str 11 derives both (modifier +0), so there is no attack_bonus and no damage_override. Fetid Cloud is not an attack. Verbatim grammar: none.",
    "glabrezu": "The fixture row was absent. Appended at authoring (DM1) from 5e-database a6212be index glabrezu (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold, fire, and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical, as deva). a6212be says 'nonmagical weapons'; SRD 5.1 prints 'nonmagical attacks'. Fist prints +9 / 2d4+2; Str 20 and PB 4 derive +9 / 2d4+5, so damage_override carries the printed 2d4+2 (a6212be stores the same dice; the print wins over the derived modifier, as bearded-devil Beard). Pincer derives +9 / 2d10+5. Innate Spellcasting and the two-pincers-and-cast-a-spell Multiattack alternative are not attacks. Verbatim grammar: none.",
    "hezrou": "The fixture row was absent. Appended at authoring (DM1) from 5e-database a6212be index hezrou (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold, fire, and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical, as deva). a6212be says 'nonmagical weapons'; SRD 5.1 prints 'nonmagical attacks'. The claw action is named Claws in a6212be; SRD 5.1 prints Claw, and the authored name is Claw. Bite and Claw derive +7 from Str 19 and PB 3 (no override). Stench is not an attack. Verbatim grammar: none.",
    "nalfeshnee": "The fixture row was absent. Appended at authoring (DM1) from 5e-database a6212be index nalfeshnee (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold, fire, and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical, as deva). a6212be says 'nonmagical weapons'; SRD 5.1 prints 'nonmagical attacks'. Bite and Claw derive +10 from Str 21 and PB 5 (no override). Horror Nimbus: SRD 5.1 prints 'Horror Nimbus (Recharge 5-6)'; a6212be names it 'Horror Nimbus' with the recharge in usage. The authored name has no recharge suffix and the recharge is usage {recharge, min 5} (storm-giant Lightning Strike). Horror Nimbus and Teleport are not attacks. Verbatim grammar: none.",
    "vrock": "The fixture row was absent. Appended at authoring (DM1) from 5e-database a6212be index vrock (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold, fire, and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical, as deva). a6212be says 'nonmagical weapons'; SRD 5.1 prints 'nonmagical attacks'. Beak and Talons derive +6 from Str 17 and PB 3 (no override). Spores: SRD 5.1 prints 'Spores (Recharge 6)'; a6212be names it 'Spores' with the recharge in usage. The authored special action keeps the printed name and has no usage key (description only; clay-golem Haste). Stunning Screech: SRD 5.1 prints 'Stunning Screech (1/Day)' and 'until the end of the vrock's next turn.'; a6212be names it 'Stunning Screech', stores per day 1, and prints 'next turn .' with a space before the period. The authored special action keeps the printed name and the PDF sentence (no space before the period) and has no usage key (description only; an ungated screech would stun other demons and ignore can-hear). Spores and Stunning Screech are not attacks. Verbatim grammar: none.",
    "marilith": "The fixture row was absent. Appended at authoring (DM2) from 5e-database a6212be index marilith (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold, fire and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical, as grick). a6212be says 'nonmagical weapons'; the SRD 5.1 sentence is 'nonmagical attacks.' Multiattack: a6212be writes 'The marilith can make seven attacks'; SRD 5.1 p.272 prints 'The marilith makes seven attacks'. Reactive: a6212be writes 'in combat'; SRD 5.1 prints 'in a combat'. The descriptions use the PDF wording.",
    "balor": "The fixture row was absent. Appended at authoring (DM2) from 5e-database a6212be index balor (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical, as grick). a6212be says 'nonmagical weapons'; the SRD 5.1 sentence is 'nonmagical attacks.' Whip is a natural attack (2d6 + 8): the whip item is 1d4, and weapon_dice_multiplier 3 would make 3d4.",
    "pit-fiend": "The fixture row was absent. Appended at authoring (DM2) from 5e-database a6212be index pit-fiend (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold only: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as the DV devils). a6212be says 'nonmagical weapons that aren't silvered'; the SRD 5.1 sentence is 'nonmagical attacks that aren't silvered.' Mace: a6212be's damage list has 2d6+8 bludgeoning only (its description text still says plus 21 (6d6) fire damage); SRD 5.1 p.279 prints 15 (2d6 + 8) bludgeoning damage plus 21 (6d6) fire damage. This records a DB-vs-PDF gap where the print wins, not SRD errata: authored as printed (keyed in ATTACK_DAMAGE_DB_PDF_GAP), and the pinned mirror row stays verbatim.",
    "nightmare": "The fixture row was absent. Appended at authoring (DM2) from 5e-database a6212be index nightmare (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object.",
    "magmin": "The fixture row was absent. Appended at authoring (DM2) from 5e-database a6212be index magmin (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances is empty: the only resistance is the qualified entry in the damage_mitigation trait effect (resistances.nonmagical, as grick). a6212be says 'nonmagical weapons'; the SRD 5.1 sentence is 'nonmagical attacks.' Death Burst and Ignited Illumination: a6212be writes '10 ft.'; SRD 5.1 p.329 prints '10 feet'. Touch: a6212be writes 'Until a target takes an action'; SRD 5.1 prints 'Until a creature takes an action'. The descriptions use the PDF wording.",
    "bat": "The fixture row was absent. Appended at authoring (SM1) from 5e-database a6212be index bat (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Bite prints +0 / 1 piercing (one creature): a flat attack with the printed to-hit, as rat (no natural block). Echolocation is descriptive only. Keen Hearing is keen_senses (hearing). Verbatim grammar: none.",
    "lizard": "The fixture row was absent. Appended at authoring (SM1) from 5e-database a6212be index lizard (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Bite prints +0 / 1 piercing: a flat attack, as rat. No traits. Verbatim grammar: none.",
    "weasel": "The fixture row was absent. Appended at authoring (SM1) from 5e-database a6212be index weasel (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Bite prints +5 / 1 piercing: a flat attack with the printed to-hit. Keen Hearing and Smell is keen_senses (hearing, smell). Perception +3 and Stealth +5 are the printed skills (Dex +3, PB 2; Perception is proficient). a6212be's bite desc says 'one creature'; the SRD 5.1 print says 'one target' and the authored description follows the print. Verbatim grammar: none.",
    "spider": "The fixture row was absent. Appended at authoring (SM1) from 5e-database a6212be index spider (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. passive Perception: a6212be lists 12; SRD 5.1 prints 10 (Wis 10 and no Perception skill), a wrong value, corrected to the print (the reduced fixture row carries no senses). Bite prints +4 / 1 piercing plus a DC 9 Constitution save or 2 (1d4) poison (no half on a success): the damage is flat 1 with an on_hit save_condition (on_success none). Spider Climb, Web Sense, and Web Walker are descriptive only (as giant-spider). Verbatim grammar: none.",
    "octopus": "The fixture row was absent. Appended at authoring (SM1) from 5e-database a6212be index octopus (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Tentacles prints +4 / 1 bludgeoning plus a grapple (escape DC 10, exclusive); a flat attack with the printed to-hit and an on_hit grapple (no restrain: the octopus block prints no restrained clause, unlike giant-octopus). Ink Cloud is create_zone (CONTENT_CONVENTIONS §86): a fixed 5-foot heavy_obscured sphere, per_rest short, requires_water, then_bonus_dash. Hold Breath, Underwater Camouflage, and Water Breathing are descriptive only. a6212be lists Ink Cloud with attack_bonus 0; it is not an attack and the reduced row omits it. Verbatim grammar: none.",
    "giant-rat-diseased": "The fixture row was absent. Appended at authoring (SM1) from 5e-database a6212be index giant-rat-diseased (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Variant of Giant Rat: the same statistics, traits (Keen Smell as keen_senses, Pack Tactics), CR 1/8 (25 XP), and the printed Bite +4 / 1d4+2 (Dex derives both, no override). a6212be prints the bite average as '3 (1d4 + 2)'; SRD 5.1 prints '4 (1d4 + 2)': a wrong number, corrected in the description (the dice and bonus are unchanged). The disease is description only: the print (Con DC 10, no hit point regain except by magical means, maximum -3 (1d6) every 24 hours, death at 0) is not the CONTENT_CONVENTIONS 36 schedule (poisoned, repeat saves, cure on success) and not mummy curse.no_regain_hp (which would also block magical healing). No on_hit, no curse, no save. Verbatim grammar: none.",
    "night-hag": "The fixture row was absent. Appended at authoring from 5e-database a6212be index night-hag (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold and fire: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as barbed devil). a6212be says 'nonmagical weapons that aren't silvered'; the SRD 5.1 line is 'Damage Resistances cold, fire; bludgeoning, piercing, and slashing from nonmagical attacks not made with silvered weapons.' Deception +7, Insight +6, Perception +6, and Stealth +6 are printed totals (each ability modifier + PB + 1). validate_packs.PRINTED_SKILL_TOTALS allowlists them (as priest Religion). Change Shape, Etherealness, and Nightmare Haunting are not attacks.",
    "erinyes": "The fixture row was absent (the index was not in the table). Appended at authoring from 5e-database a6212be index erinyes (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. damage_resistances lists cold: the qualified 'nonmagical weapons that aren't silvered' entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered, as wight). SRD 5.1 prints 'nonmagical attacks that aren't silvered'; the authored sentence follows the SRD. Longsword and Longbow each carry the printed extra 3d8 poison. Parry is not an attack. There is no rope of entanglement on this block.",
    "adult-brass-dragon": "speed.burrow: a6212be lists burrow 40 ft. SRD 5.1 prints burrow 30 ft. Authored as burrow 30 (the SRD is authoritative, as crocodile). The pinned speed stays the mirror value.",
    "adult-silver-dragon": "Wing Attack DC: a6212be's legendary text says DC 22. SRD 5.1 p.303 prints DC 21. Authored as DC 21. The reduced fixture does not store legendary actions.",
    "ancient-white-dragon": "Cold Breath: a6212be tags success_type none; the SRD 5.1 action text says 'or half as much damage on a successful one'. Authored on_success half (as adult red Fire Breath, L1). Ice Walk: the SRD 5.1 PDF prints 'doesn't cost it extra moment', a print typo; a6212be reads 'extra movement'. Authored 'extra movement', the same sentence as the adult and young white dragon files. Wing Attack: a6212be writes 'within 15 ft.'; the PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-black-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-green-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording. Claw is 22 (4d6 + 8) as printed (PDF and a6212be agree), not the 2d6 of the other ancients.",
    "ancient-blue-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-red-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-brass-dragon": "Fire Breath: SRD 5.1 p.290 and a6212be both print 'an 90-foot line'. Authored 'a 90-foot line' (the young and adult brass convention). Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-copper-dragon": "Acid Breath: SRD 5.1 p.295 and a6212be both print 'an 90-foot line'. Authored 'a 90-foot line' (the young and adult copper convention). Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-bronze-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-silver-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "ancient-gold-dragon": "Wing Attack: a6212be writes 'within 15 ft.'; the SRD 5.1 PDF prints 'within 15 feet', and the description uses the PDF wording.",
    "white-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index white-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be names the action Cold Breath and carries Recharge 5-6 in usage; authored the same way (name without the suffix, usage recharge min 5, as black dragon wyrmling). Cold Breath is not an attack row.",
    "blue-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index blue-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be names the action Lightning Breath and carries Recharge 5-6 in usage; authored the same way (as black dragon wyrmling). Lightning Breath is not an attack row.",
    "green-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index green-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be tags Poison Breath success_type none; the SRD 5.1 sentence (and the a6212be desc) says 'or half as much damage on a successful one', so on_success is half (the print wins, as adult red Fire Breath). a6212be names the action Poison Breath and carries Recharge 5-6 in usage (as black dragon wyrmling). Amphibious is description-only (as black dragon wyrmling). Poison Breath is not an attack row.",
    "red-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index red-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be names the action Fire Breath and carries Recharge 5-6 in usage; authored the same way (as black dragon wyrmling). Fire Breath is not an attack row.",
    "half-red-dragon-veteran": "The fixture row was absent. Appended at authoring from 5e-database a6212be index half-red-dragon-veteran (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Longsword (both grips) and Shortsword print +5 and Heavy Crossbow prints +3 (the table agrees); the derivation at CR 5 (PB +3) gives +6, +6 and +4. Carried as attack_bonus overrides with reasons (printed value wins, as black bear, ghoul and mule). Athletics +5 and Perception +2 are the SRD 5.1 print; a6212be lists no skill proficiencies at all. Neither total is mod + PB (+6, +3) or expertise (+9, +6); validate_packs.PRINTED_SKILL_TOTALS allowlists both (as priest Religion and night hag). passive Perception 12 = 10 + 2. a6212be names the action Fire Breath and carries Recharge 5-6 in usage (as black dragon wyrmling). Multiattack and Fire Breath are not attack rows.",
    "frost-giant": "AC: a6212be and SRD 5.1 both print 15 (patchwork armor). Patchwork armor is not an item@1 armor, so the file authors no armor item and derives 15 = 10 + Dex -1 + ac_adjust 6 (skeleton armor scraps precedent; Call B, approved by Producer).",
    "cloud-giant": "Alignment: a6212be and SRD 5.1 both print 'neutral good (50%) or neutral evil (50%)'. That exact string was added to the common@1 alignment enum (Call A = A1, Producer); the sim does not read alignment.",
    "storm-giant": "Lightning Strike: SRD 5.1 prints 'Lightning Strike (Recharge 5-6)'; a6212be names it 'Lightning Strike' with the recharge in usage. The authored name has no recharge suffix (black wyrmling convention) and the recharge is usage {recharge, min 5}. It is not an attack row in the table (save, no attack bonus).",
    "treant": "Animate Trees: SRD 5.1 prints 'Animate Trees (1/Day)'; a6212be names it 'Animate Trees' with usage per day 1. The authored special action keeps the printed name, with no usage key (description only; knight Leadership has none).",
    "brass-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index brass-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. xp: the table lists 100 XP; SRD 5.1 prints Challenge 1 (200 XP), and the SRD is authoritative (CR 1 = 200 XP, as riding-horse). a6212be nests Fire Breath and Sleep Breath under one Breath Weapons action. Authored Fire Breath as the mechanical save_effect (name without the wrapper, usage recharge min 5, on_success half; a6212be success_type half agrees) and Sleep Breath as a cone save_effect that shares Fire Breath's recharge (CONTENT_CONVENTIONS 29). The Unconscious prone and drop-held-items limit is the Sleep spell's. SRD and a6212be print 'an 20-foot line'; the authored sentence keeps that wording. Fire Breath and Sleep Breath are not attack rows.",
    "copper-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index copper-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Acid Breath and Slowing Breath under one Breath Weapons action. Authored Acid Breath as the mechanical save_effect (usage recharge min 5, on_success half; a6212be success_type half agrees) and Slowing Breath as a cone save_effect that shares that recharge (CONTENT_CONVENTIONS 29). SRD and a6212be print 'an 20-foot line'; the authored sentence keeps that wording. Acid Breath and Slowing Breath are not attack rows.",
    "bronze-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index bronze-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Lightning Breath and Repulsion Breath under one Breath Weapons action. Authored Lightning Breath as the mechanical save_effect (usage recharge min 5, on_success half; a6212be success_type half agrees) and Repulsion Breath as description-only (CONTENT_CONVENTIONS 29, as adult bronze). Amphibious is description-only (as black dragon wyrmling). Lightning Breath and Repulsion Breath are not attack rows.",
    "silver-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index silver-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Cold Breath and Paralyzing Breath under one Breath Weapons action. Authored Cold Breath as the mechanical save_effect (usage recharge min 5, on_success half; a6212be success_type half agrees) and Paralyzing Breath as a cone save_effect that shares Cold Breath's recharge (CONTENT_CONVENTIONS 29). Cold Breath and Paralyzing Breath are not attack rows.",
    "tarrasque": "The fixture row was absent. Appended at authoring (L5) from 5e-database a6212be index tarrasque (src/2014/en/5e-SRD-Monsters.json). damage_immunities lists fire and poison only: the qualified entry lives in the damage_mitigation trait effect (immunities.nonmagical, the couatl pattern). a6212be writes it as 'bludgeoning, piercing, and slashing from nonmagical weapons'; SRD 5.1 p.350 prints 'from nonmagical attacks', and the trait description uses the PDF wording. Legendary actions: a6212be and the PDF print Attack (claw or tail) and Chomp (bite or Swallow) as one option each; the authored file splits each into two same-cost options (R3 ruling, exact).",
    "roc": "The fixture row was absent. Appended at authoring (MNG) from 5e-database a6212be index roc (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Gargantuan (4x4 footprint, CONTENT_CONVENTIONS §61 L3). The Talons grapple has no size cap (the print states none).",
    "purple-worm": "The fixture row was absent. Appended at authoring (MNG) from 5e-database a6212be index purple-worm (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Print vs formula (not errata): SRD 5.1 p.341 prints +9 to hit on the Bite and the Tail Stinger, and a6212be agrees; Str 28 (+9) + PB 5 gives +14. The print wins (attack_bonus 9, as mule Hooves), so the table match is +9. Swallow gap (T&C ruling: description only, partial): the Bite's DC 19 Dexterity save, swallow, 6d6 acid, DC 21 regurgitation and 20-foot corpse exit have no row; the bite damage is live. CONTENT_CONVENTIONS §62 does not fit: its swallow rider takes no saving throw, and its target_max_size would refuse the whole bite against a Huge or Gargantuan target, where the print only skips the swallow. The 7.2w save_condition contain path does not fit: it holds one creature at a time, regurgitates only that one, and frees the creature instantly when the worm dies; the print has no one-at-a-time limit, regurgitates all swallowed creatures, and needs 20 feet of movement to leave the corpse.",
    "dragon-turtle": "The fixture row was absent. Appended at authoring (MNG) from 5e-database a6212be index dragon-turtle (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be's Multiattack option names 'Claws'; the action and the SRD 5.1 p.304 line are 'Claw', which the content uses. Print vs formula (not errata): the Tail prints DC 20 (8 + PB 6 + Str 7 gives 21) and Steam Breath prints DC 18 (8 + PB 6 + Con 5 gives 19); fixed DCs, the print wins, and a6212be agrees. The descriptions use the PDF wording.",
    "warhorse-skeleton": "The fixture row was absent. Appended at authoring (MISC) from 5e-database a6212be index warhorse-skeleton (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. AC 13 'barding scraps' is ac_adjust +2 (10 + Dex 1 + 2), as skeleton 'armor scraps'. The print has no Trampling Charge.",
    "ogre-zombie": "The fixture row was absent. Appended at authoring (MISC) from 5e-database a6212be index ogre-zombie (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Undead Fortitude is the zombie's on_event drop_to_zero set_hp effect verbatim. a6212be writes 'a DC of 5+the damage taken'; the description uses the PDF's '5 + the damage taken'. Morningstar is the item with weapon_dice_multiplier 2 (2d8 + 4), as ogre.",
    "homunculus": "The fixture row was absent. Appended at authoring (MISC) from 5e-database a6212be index homunculus (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. The Bite's fail-by-5 clause (instead poisoned for 1d10 minutes and unconscious) is description only: CONTENT_CONVENTIONS §26 also_on_fail_by is save_effect-only and adds rather than replaces, so the print does not fit it (engine limit; partial). Telepathic Bond is description only. The descriptions use the PDF wording.",
    "mimic": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index mimic (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Print vs DB: a6212be Shapechanger writes 'isn 't' with a stray space; the description uses the SRD 5.1 PDF wording 'isn't'. Shapechanger is CONTENT_CONVENTIONS §58: one generic object form with the same statistics and no size, type, AC, speed, or action overrides. Arbitrary objects, Adhesive, Grappler, False Appearance, and the Pseudopod adhesive clause stay description only. Partial.",
    "doppelganger": "The fixture row was absent while deferred (tests asserted the index was not in the table). Appended at authoring from 5e-database a6212be index doppelganger (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Print vs DB: a6212be alignment is unaligned; SRD 5.1 p.279 prints neutral. The print wins. Surprise Attack is the bugbear target_surprised rider (3d6). Shapechanger (coming Shapechanger engine, ECM), Ambusher and Read Thoughts are description only. Partial.",
    "assassin": "The fixture row was absent. Appended at authoring (MISC) from 5e-database a6212be index assassin (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Shortsword and Light Crossbow: a6212be lists the 7d6 poison as a second hit-damage entry; SRD 5.1 p.396 prints it as a Con DC 15 save for half, so the content carries it as a save_condition rider and the table match is the piercing component alone (ATTACK_DAMAGE_DB_PDF_GAP; the print wins). DC 15 is the print (print-vs-formula note, not errata: 8 + PB 3 + Con 2 derives 13). Sneak Attack: a6212be names it 'Sneak Attack (1/Turn)' and writes 'The assassin deals an extra 13 (4d6) damage' and 'within 5 ft.'; SRD 5.1 p.396 prints 'Sneak Attack.' with 'Once per turn, the assassin deals an extra 14 (4d6) damage' and 'within 5 feet', which the content uses (the dice are 4d6 either way). Assassinate is description only (no monster key for the first-turn advantage or the crit against a surprised creature; engine limit; partial). Evasion compiles as the evasion trait kind.",
    "gold-dragon-wyrmling": "The fixture row was absent. Appended at authoring from 5e-database a6212be index gold-dragon-wyrmling (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Fire Breath and Weakening Breath under one Breath Weapons action. Authored Fire Breath as the mechanical save_effect (usage recharge min 5, on_success half; a6212be success_type half agrees) and Weakening Breath as a cone save_effect that shares that recharge (CONTENT_CONVENTIONS 29). Amphibious is description-only (as black dragon wyrmling). Fire Breath and Weakening Breath are not attack rows.",
    "flesh-golem": "Qualified immunity: SRD 5.1 prints 'bludgeoning, piercing, and slashing from nonmagical attacks that aren't adamantine'; a6212be says 'nonmagical weapons'. It is the damage_mitigation trait immunities.nonmagical_not_adamantine (werebear / couatl shape), not a damage_immunities string. Lightning Absorption is absorb by lightning beside the printed lightning immunity (shambling mound, CONTENT_CONVENTIONS 43).",
    "clay-golem": "Qualified immunity: SRD 5.1 prints 'bludgeoning, piercing, and slashing from nonmagical attacks that aren't adamantine'; a6212be says 'nonmagical weapons'. It is the damage_mitigation trait immunities.nonmagical_not_adamantine (werebear / couatl shape), not a damage_immunities string. Slam: a6212be and SRD 5.1 both print +8; Str 20 (+5) and PB 4 derive +9, so the printed value is an attack_bonus override. Haste: SRD 5.1 prints 'Haste (Recharge 5–6)'; a6212be names it 'Haste' with the recharge in usage. The authored special action keeps the printed name, with no usage key (description only; treant Animate Trees).",
    "stone-golem": "Qualified immunity: SRD 5.1 prints 'bludgeoning, piercing, and slashing from nonmagical attacks that aren't adamantine'; a6212be says 'nonmagical weapons'. It is the damage_mitigation trait immunities.nonmagical_not_adamantine (werebear / couatl shape), not a damage_immunities string. Slow: SRD 5.1 prints 'Slow (Recharge 5–6)'; a6212be names it 'Slow' with the recharge in usage. The authored special action keeps the printed name, with no usage key (description only; treant Animate Trees).",
    "iron-golem": "Qualified immunity: SRD 5.1 prints 'bludgeoning, piercing, and slashing from nonmagical attacks that aren't adamantine'; a6212be says 'nonmagical weapons'. It is the damage_mitigation trait immunities.nonmagical_not_adamantine (werebear / couatl shape), not a damage_immunities string. Slam and Sword: a6212be and SRD 5.1 both print +13; Str 24 (+7) and PB 5 derive +12, so the printed value is an attack_bonus override on both. Poison Breath: SRD 5.1 prints 'Poison Breath (Recharge 6)'; the authored name has no recharge suffix and the recharge is usage {recharge, min 6} (wyrmling convention).",
    "flying-sword": "Condition immunities: a6212be lists blinded twice and omits deafened. SRD 5.1 prints blinded, charmed, deafened, frightened, paralyzed, petrified, poisoned; the content follows the SRD line (shambling mound).",
    "young-blue-dragon": "The fixture row was absent. Appended at authoring (YD) from 5e-database a6212be index young-blue-dragon (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Lightning Breath: a6212be prints 'a 60-foot line'. SRD 5.1 p.284 prints 'an 60-foot line'. Authored the PDF wording (as the brass dragon wyrmling keeps 'an 20-foot line'). Lightning Breath is not an attack row.",
    "young-green-dragon": "The fixture row was absent. Appended at authoring (YD) from 5e-database a6212be index young-green-dragon (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Poison Breath is not an attack row. Amphibious is description-only (as young black). Change Shape is not on the SRD 5.1 young block.",
    "young-red-dragon": "The fixture row was absent. Appended at authoring (YD) from 5e-database a6212be index young-red-dragon (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Fire Breath is not an attack row. Change Shape is not on the SRD 5.1 young block.",
    "young-bronze-dragon": "The fixture row was absent. Appended at authoring (YD) from 5e-database a6212be index young-bronze-dragon (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Lightning Breath and Repulsion Breath under one Breath Weapons action. Authored Lightning Breath as the mechanical save_effect (usage recharge min 5, on_success half) and Repulsion Breath as description-only (CONTENT_CONVENTIONS 29, as young brass). Amphibious is description-only (as young black). Change Shape is not on the SRD 5.1 young block (p.295) and is not in that object's action list. Lightning Breath and Repulsion Breath are not attack rows.",
    "young-silver-dragon": "The fixture row was absent. Appended at authoring (YD) from 5e-database a6212be index young-silver-dragon (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Cold Breath and Paralyzing Breath under one Breath Weapons action. Authored Cold Breath as the mechanical save_effect (usage recharge min 5, on_success half) and Paralyzing Breath as a cone save_effect that shares Cold Breath's recharge (CONTENT_CONVENTIONS 29). Change Shape is not on the SRD 5.1 young block (p.303) and is not in that object's action list. Cold Breath and Paralyzing Breath are not attack rows.",
    "young-gold-dragon": "The fixture row was absent. Appended at authoring (YD) from 5e-database a6212be index young-gold-dragon (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. a6212be nests Fire Breath and Weakening Breath under one Breath Weapons action. Authored Fire Breath as the mechanical save_effect (usage recharge min 5, on_success half) and Weakening Breath as a cone save_effect that shares that recharge (CONTENT_CONVENTIONS 29). Amphibious is description-only (as young black). Change Shape is not on the SRD 5.1 young block (p.300) and is not in that object's action list. Fire Breath and Weakening Breath are not attack rows.",
    "deva": "The fixture row was absent. Appended at authoring (CE) from 5e-database a6212be index deva (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Qualified resistance: SRD 5.1 prints 'bludgeoning, piercing, and slashing from nonmagical attacks'; a6212be says 'nonmagical weapons'. It is the damage_mitigation trait resistances.nonmagical (as grick); damage_resistances lists radiant only.",
    "planetar": "The fixture row was absent. Appended at authoring (CE) from 5e-database a6212be index planetar (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Qualified resistance: SRD 5.1 prints 'bludgeoning, piercing, and slashing from nonmagical attacks'; a6212be says 'nonmagical weapons'. It is the damage_mitigation trait resistances.nonmagical (as grick); damage_resistances lists radiant only.",
    "djinni": "The fixture row was absent. Appended at authoring (CE) from 5e-database a6212be index djinni (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Scimitar: a6212be stores the extra 1d6 as a choose-one damage entry (lightning or thunder) with no fixed damage_dice, so the reduced row pins the fixed 2d6+5 slashing entry only. The content authors 2d6 + 5 slashing; the 1d6 lightning-or-thunder (djinni's choice) is description only.",
    "efreeti": "The fixture row was absent. Appended at authoring (CE) from 5e-database a6212be index efreeti (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Elemental Demise: a6212be says 'equipment the djinni was wearing or carrying'; SRD 5.1 p.310 prints 'the efreeti'. Innate Spellcasting: a6212be writes 'innate spell casting ability'; SRD 5.1 prints 'innate spellcasting ability'. The descriptions use the PDF wording. Hurl Flame is a ranged spell attack with one range, so range is 120/120 (barbed devil).",
    "behir": "The fixture row was absent. Appended at authoring (MN1) from 5e-database a6212be index behir (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Lightning Breath: a6212be writes '20 ft. long and 5 ft. wide'; SRD 5.1 pp.265-266 prints '20 feet long and 5 feet wide'. Swallow: a6212be writes '10 ft.' and '15 ft.'; the PDF prints '10 feet' and '15 feet'. The descriptions use the PDF wording. Lightning Breath and Swallow are not attack rows. Constrict, the bite, the abilities, AC, HP, speeds, and the lightning immunity agree. Verbatim grammar: none beyond those two abbreviations. Engine limit (T&C ruling 4), not a DB-vs-PDF gap: SRD 5.1 prints 'If the attack hits, the target is also swallowed, and the grapple ends' with no exception for a target the bite kills. do_attack in engine/rules/src/encounter.cpp runs the swallow after-riders only while the target is not dead (the riders.after loop breaks on t.dead before resolve_spell). A creature that uses death saves is not dead at 0 HP (drop_to_zero_hp); a monster with no death saves is killed at 0 HP, so that hit does not swallow it. Same limit as the giant toad. The row was partial for this limit. It is complete since the Dec 23 2026 ruling batch (Design released the #512 override, Dec 23 2026, 1:06 PM CT): the bite-kill swallow limit is engine-wide for all swallowers (CONTENT_CONVENTIONS §62) and is disclosed, not a partial reason. Giant toad and giant frog name this limit as not a partial reason, and both are complete since the post-jump ledger review (#541).",
    "remorhaz": "The fixture row was absent. Appended at authoring (MN1) from 5e-database a6212be index remorhaz (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Heated Body, Bite, and Swallow agree with SRD 5.1 pp.341-342, including 'feet' in both the PDF and a6212be. Swallow is not an attack row. The print has no Heated Weapons trait and no Keen trait. Verbatim grammar: none. Engine limit (T&C ruling 4), not a DB-vs-PDF gap: SRD 5.1 prints 'If the attack hits, that creature takes the bite's damage and is swallowed, and the grapple ends' with no exception for a target the bite kills. do_attack in engine/rules/src/encounter.cpp runs the swallow after-riders only while the target is not dead (the riders.after loop breaks on t.dead before resolve_spell). A creature that uses death saves is not dead at 0 HP (drop_to_zero_hp); a monster with no death saves is killed at 0 HP, so that hit does not swallow it. Same limit as the giant toad. The row stays partial for Heated Body only; this sentence is not a second partial reason.",
    "tyrannosaurus-rex": "The fixture row was absent. Appended at authoring (MN1) from 5e-database a6212be index tyrannosaurus-rex (src/2014/en/5e-SRD-Monsters.json, a6212beb4b27), reduced like the other rows; the pinned fields match that object. Multiattack, Bite, and Tail agree with SRD 5.1 p.279, including 'It can't make both attacks against the same target.' The same-target ban is `distinct_targets` (Phase 2.2); the authored option is still bite then tail. No Keen trait is printed. Verbatim grammar: none.",
    "imp": "The fixture row was absent. Appended at authoring from 5e-database a6212be index imp, reduced like the other rows; the pinned fields match that object. damage_resistances lists cold only: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical_not_silvered). a6212be says 'nonmagical weapons that aren't silvered'; SRD 5.1 prints 'nonmagical attacks that aren't silvered'. The type line keeps the print's shapechanger tag; a6212be subtype is devil only. Sting prints +5 / 1d4+3; Dex 17 and PB 2 derive both. The poison is a Con DC 11 save for half. The print keeps 'must make on a DC 11'. Shapechanger, Devil's Sight, Magic Resistance, and Invisibility are not attack rows.",
    "quasit": "The fixture row was absent. Appended at authoring from 5e-database a6212be index quasit, reduced like the other rows; the pinned fields match that object. damage_resistances lists cold, fire, and lightning: the qualified entry lives in the damage_mitigation trait effect (resistances.nonmagical). a6212be says 'nonmagical weapons'; SRD 5.1 prints 'nonmagical attacks'. The type line keeps the print's shapechanger tag; a6212be subtype is demon only. The pinned attack name stays the mirror's 'Claw (Bite in Beast Form)'; SRD 5.1 prints 'Claws (Bite in Beast Form)', and the content uses the print. Claws prints +4 / 1d4+3; Dex 17 and PB 2 derive +5, so attack_bonus carries the print. The poison is a Con DC 10 save: 2d4 poison and poisoned 10 rounds, repeat at end of turn, on_success none. Shapechanger, Magic Resistance, Scare, and Invisibility are not attack rows.",
    "unicorn": "The fixture row was absent while deferred. Appended at authoring from 5e-database a6212be index unicorn, reduced like the other rows; the pinned fields match that object. Hooves and Horn print +7; Str 18 and PB 3 derive both. Charge, Innate Spellcasting, Magic Resistance, Magic Weapons, Multiattack, Healing Touch, Teleport, and legendary actions are not attack rows.",
}
# Mirror errors in hit points: monster -> (average, formula) as printed in the SRD 5.1 block (DEVIATIONS).
HP_ERRATA = {"cult-fanatic": (33, "6d8+6")}

# Mirror errors in damage immunities: monster -> list as printed in the SRD 5.1 block (DEVIATIONS).
IMMUNITY_ERRATA = {"ice-devil": ["cold", "fire", "poison"]}

# Mirror gaps in attack damage (a6212be DB vs SRD 5.1 PDF; the print wins, not SRD errata): (monster, table attack name) -> damage_options as printed in the SRD 5.1 block (DEVIATIONS).
ATTACK_DAMAGE_DB_PDF_GAP = {("pit-fiend", "Mace"): [[["2d6+8", "bludgeoning"], ["6d6", "fire"]]],
                           # the assassin's 7d6 poison is a Con DC 15 save for half (a save_condition rider), not hit damage (DEVIATIONS)
                           ("assassin", "Shortsword"): [[["1d6+3", "piercing"]]],
                           ("assassin", "Light Crossbow"): [[["1d8+3", "piercing"]]]}

QUALIFIED_RESISTANCES = ("gargoyle", "wight", "vampire-spawn", "shadow", "mummy", "specter", "grick", "will-o-wisp", "earth-elemental", "fire-elemental", "salamander", "xorn", "wraith", "air-elemental", "invisible-stalker", "water-elemental", "succubus", "ghost", "barbed-devil", "bearded-devil", "night-hag", "erinyes", "deva", "planetar", "bone-devil", "horned-devil", "ice-devil", "glabrezu", "hezrou", "nalfeshnee", "vrock", "marilith", "balor", "pit-fiend", "magmin", "imp", "quasit")
QUALIFIED_IMMUNITIES = ("wererat", "werewolf", "wereboar", "weretiger", "couatl", "werebear", "flesh-golem", "clay-golem", "stone-golem", "iron-golem", "tarrasque")


def load(idx):
    return json.loads((PACK / "monsters" / f"{idx.replace('-', '_')}.json").read_text(encoding="utf-8"))


def dmg(x, y):
    """A bare integer in the table ('Hit: 1 piercing damage') is a flat component (CONTENT_CONVENTIONS 19)."""
    return {"flat": int(x), "type": y} if x.isdigit() else {"dice": x, "type": y}


def num(s):
    return int(str(s).split()[0])


class MonsterTable(unittest.TestCase):
    def test_every_monster_matches_the_table(self):
        for idx in AUTHORED:
            with self.subTest(monster=idx):
                t, d = TABLE[idx], load(idx)
                self.assertEqual(d["$schema"], "monster@7" if idx in ADULT_CHROMATIC or idx in ADULT_METALLIC or idx in ANCIENT_CHROMATIC or idx in ANCIENT_METALLIC or idx in TARRASQUE or idx in SHARED_BREATH or idx in UNICORN else "monster@5")   # EQUIPMENT 7.2: converted with derive on (PR B); L1 and L2 adults, the L3 and L4 ancients, the L5 tarrasque, the shared-recharge second breaths, and the unicorn are monster@7
                self.assertEqual(d["id"], "srd51.monster." + idx.replace("-", "_"))
                self.assertEqual(d["name"], t["name"])
                self.assertEqual(d["size"], t["size"].lower())
                if idx in ("swarm-of-rats", "swarm-of-bats", "swarm-of-ravens", "swarm-of-insects", "swarm-of-beetles", "swarm-of-centipedes", "swarm-of-spiders", "swarm-of-wasps", "swarm-of-quippers", "swarm-of-poisonous-snakes"):
                    self.assertEqual((d["type"], d["tags"]), ("beast", ["swarm"]))
                else:
                    self.assertEqual(d["type"], t["type"])
                self.assertIn(d["armor_class"]["value"], t["ac"])
                if idx not in ("lizardfolk", "azer"):
                    self.assertEqual(d["armor_class"]["value"], t["ac"][0])
                if idx in HP_ERRATA:
                    self.assertEqual((t["hp"], t["hp_roll"]), (22, "6d8-5"))   # the pinned mirror value stays verbatim
                    hp, roll = HP_ERRATA[idx]
                    self.assertEqual(d["hit_points"], {"average": hp, "formula": roll})
                else:
                    self.assertEqual(d["hit_points"], {"average": t["hp"], "formula": t["hp_roll"]})
                if idx == "deep-gnome":
                    self.assertEqual(t["xp"], 50)   # the pinned mirror value stays verbatim (DEVIATIONS)
                if idx == "brass-dragon-wyrmling":
                    self.assertEqual(t["xp"], 100)   # a6212be lists 100 XP; SRD 5.1 prints 200 (DEVIATIONS)
                if idx == "dretch":
                    self.assertEqual(t["xp"], 25)   # a6212be lists 25 XP; SRD 5.1 prints Challenge 1/4 (50 XP) (DEVIATIONS)
                self.assertEqual(d["challenge"]["xp"], 50 if idx in ("dretch", "riding-horse") else 200 if idx == "brass-dragon-wyrmling" else 100 if idx == "deep-gnome" else t["xp"])
                rating = d["challenge"]["rating"]
                self.assertEqual(CR[rating] if rating in CR else int(rating), t["cr"])
                if idx == "giant-wasp":
                    # a6212be lists swim 50 ft.; SRD 5.1 prints walk 10 / fly 50 only (DEVIATIONS).
                    self.assertEqual(t["speed"], {"walk": "10 ft.", "fly": "50 ft.", "swim": "50 ft."})
                    self.assertEqual(d["speed"], {"walk": 10, "fly": 50})
                elif idx == "crocodile":
                    # a6212be lists swim 20 ft.; SRD 5.1 prints walk 20 / swim 30 (DEVIATIONS).
                    self.assertEqual(t["speed"], {"walk": "20 ft.", "swim": "20 ft."})
                    self.assertEqual(d["speed"], {"walk": 20, "swim": 30})
                elif idx == "adult-brass-dragon":
                    # a6212be lists burrow 40 ft.; SRD 5.1 prints burrow 30 ft. (DEVIATIONS).
                    self.assertEqual(t["speed"], {"walk": "40 ft.", "burrow": "40 ft.", "fly": "80 ft."})
                    self.assertEqual(d["speed"], {"walk": 40, "burrow": 30, "fly": 80})
                else:
                    speed = {}
                    for k, v in t["speed"].items():
                        speed[k] = v if isinstance(v, bool) else num(v)   # specter: speed.hover true
                    speed.setdefault("walk", 0)   # the table has no walk key for swim-only creatures (reef shark: swim 40 ft.)
                    self.assertEqual(speed, d["speed"])
                self.assertEqual([d["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")], t["abilities"])
                self.assertEqual(d.get("damage_vulnerabilities", []), t["damage_vulnerabilities"])
                if idx in QUALIFIED_IMMUNITIES:   # the qualified "nonmagical weapons" entry is a damage_mitigation immunity (DEVIATIONS)
                    self.assertEqual(d.get("damage_immunities", []), [r for r in t["damage_immunities"] if "nonmagical" not in r])
                elif idx in IMMUNITY_ERRATA:
                    self.assertEqual(t["damage_immunities"], ["fire", "poison"])   # the pinned mirror value stays verbatim (DEVIATIONS)
                    self.assertEqual(d.get("damage_immunities", []), IMMUNITY_ERRATA[idx])
                else:
                    self.assertEqual(d.get("damage_immunities", []), t["damage_immunities"])
                if idx in QUALIFIED_RESISTANCES:   # the qualified "nonmagical weapons" entry is a damage_mitigation trait (DEVIATIONS)
                    self.assertEqual(d.get("damage_resistances", []), [r for r in t["damage_resistances"] if "nonmagical" not in r])
                else:
                    self.assertEqual(d.get("damage_resistances", []), t["damage_resistances"])
                if idx in ("shrieker", "violet-fungus"):
                    self.assertEqual(d["condition_immunities"], ["blinded", "deafened", "frightened"])
                elif idx == "ochre-jelly":
                    self.assertEqual(t["condition_immunities"], ["blinded", "charmed", "blinded", "exhaustion", "frightened", "prone"])
                    self.assertEqual(d["condition_immunities"], ["blinded", "charmed", "deafened", "exhaustion", "frightened", "prone"])
                elif idx == "black-pudding":
                    self.assertEqual(t["condition_immunities"], ["blinded", "charmed", "exhaustion", "frightened", "prone"])
                    self.assertEqual(d["condition_immunities"], ["blinded", "charmed", "deafened", "exhaustion", "frightened", "prone"])
                elif idx == "shambling-mound":
                    self.assertEqual(t["condition_immunities"], ["blinded", "blinded", "exhaustion"])
                    self.assertEqual(d["condition_immunities"], ["blinded", "deafened", "exhaustion"])
                elif idx == "flying-sword":
                    # a6212be lists blinded twice and omits deafened; SRD 5.1 prints deafened (DEVIATIONS).
                    self.assertEqual(t["condition_immunities"], ["blinded", "charmed", "blinded", "frightened", "paralyzed", "petrified", "poisoned"])
                    self.assertEqual(d["condition_immunities"], ["blinded", "charmed", "deafened", "frightened", "paralyzed", "petrified", "poisoned"])
                elif idx == "swarm-of-spiders":
                    # a6212be omits grappled. The SRD variant does not drop the base swarm immunity (DEVIATIONS).
                    self.assertEqual(t["condition_immunities"], ["charmed", "frightened", "paralyzed", "petrified", "prone", "restrained", "stunned"])
                    self.assertEqual(d["condition_immunities"], ["charmed", "frightened", "grappled", "paralyzed", "petrified", "prone", "restrained", "stunned"])
                else:
                    self.assertEqual(d.get("condition_immunities", []), t["condition_immunities"])
                self.assertEqual(d["proficiency_bonus"], 2 if t["cr"] <= 4 else 2 + (int(t["cr"]) - 1) // 4)   # SRD: CR 0-4 +2, CR 5-8 +3, CR 9-12 +4 (erinyes)

    def test_every_attack_matches_the_table(self):
        for idx in AUTHORED:
            t, d = TABLE[idx], load(idx)
            attacks = [a for a in d["actions"] if a["kind"] in ("melee_weapon_attack", "ranged_weapon_attack")]
            for ta in t["attacks"]:
                if (idx, ta["name"]) in DESCRIPTION_ONLY_ATTACKS:
                    continue
                if not ta["damage_options"]:
                    # Damageless weapon attack (roper Tendril): B5 no_damage grapple, no damage array.
                    with self.subTest(monster=idx, attack=ta["name"], damage=()):
                        self.assertTrue(
                            any(a["to_hit"] == ta["attack_bonus"] and "damage" not in a
                                and any(isinstance(r, dict) and r.get("kind") == "grapple" and r.get("no_damage") is True
                                        for r in a.get("on_hit") or [])
                                for a in attacks),
                            f"no damageless action with to_hit {ta['attack_bonus']}")
                    continue
                for opt in ATTACK_DAMAGE_DB_PDF_GAP.get((idx, ta["name"]), ta["damage_options"]):
                    with self.subTest(monster=idx, attack=ta["name"], damage=opt):
                        want = [dmg(x, y) for x, y in opt]
                        self.assertTrue(
                            any(a["to_hit"] == ta["attack_bonus"] and a["damage"] == want for a in attacks),
                            f"no action with to_hit {ta['attack_bonus']} and damage {want}")
            # no invented attack: every authored attack action matches some table option.
            # A variant_of row copies to_hit and damage from the named attack (§62), so the table
            # match is that source, not a second line on the variant.
            known = [(ta["attack_bonus"], [dmg(x, y) for x, y in opt]) for ta in t["attacks"]
                     for opt in ATTACK_DAMAGE_DB_PDF_GAP.get((idx, ta["name"]), ta["damage_options"])]
            by_id = {a["id"]: a for a in attacks}
            for a in attacks:
                if (idx, a["id"]) in EXTRA_ATTACKS:
                    continue
                if a.get("variant_of"):
                    src = by_id.get(a["variant_of"])
                    with self.subTest(monster=idx, action=a["id"]):
                        self.assertIsNotNone(src, a["variant_of"])
                        self.assertIn((src["to_hit"], src["damage"]), known)
                    continue
                if "damage" not in a:
                    with self.subTest(monster=idx, action=a["id"]):
                        self.assertTrue(
                            any(ta["attack_bonus"] == a["to_hit"] and not ta["damage_options"]
                                for ta in t["attacks"]
                                if (idx, ta["name"]) not in DESCRIPTION_ONLY_ATTACKS),
                            "damageless attack is not in the table")
                    continue
                with self.subTest(monster=idx, action=a["id"]):
                    self.assertIn((a["to_hit"], a["damage"]), known)

    def test_attack_shapes(self):
        for idx in AUTHORED:
            actions = load(idx)["actions"]
            by_id = {a["id"]: a for a in actions}
            for a in actions:
                with self.subTest(monster=idx, action=a["id"]):
                    if a.get("variant_of"):
                        src = by_id.get(a["variant_of"])
                        self.assertIsNotNone(src, a["variant_of"])
                        self.assertEqual(src["kind"], a["kind"])
                        if a["kind"] == "melee_weapon_attack":
                            self.assertIn("reach", src)
                        if a["kind"] == "ranged_weapon_attack":
                            self.assertIn("range", src)
                        continue
                    if a["kind"] == "melee_weapon_attack":
                        self.assertIn("reach", a)
                    if a["kind"] == "ranged_weapon_attack":
                        n, lng = a["range"]
                        if (idx, a["id"]) in (("barbed-devil", "hurl_flame"), ("horned-devil", "hurl_flame")):
                            # SRD spell attack: one range. The loader allows long == normal (no long-range band).
                            self.assertEqual((n, lng), (150, 150))
                        elif (idx, a["id"]) == ("efreeti", "hurl_flame"):
                            # SRD spell attack: one range, the barbed devil shape (range 120 ft.).
                            self.assertEqual((n, lng), (120, 120))
                        else:
                            self.assertLess(n, lng)

    def test_multiattack_names_real_attack_actions(self):
        for idx in AUTHORED:
            d = load(idx)
            ids = {a["id"] for a in d["actions"] if a["kind"] in ("melee_weapon_attack", "ranged_weapon_attack")}
            for tr in d.get("traits", []):
                e = tr.get("effect", {})
                if e.get("kind") == "multiattack":
                    for opt in e["options"]:
                        with self.subTest(monster=idx, option=opt["id"]):
                            self.assertTrue(set(opt["attacks"]) <= ids)

    def test_multiattack_shapes(self):
        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}
        self.assertEqual(opts("black-bear"), {"bite_claws": ["bite", "claws"]})
        self.assertEqual(opts("polar-bear"), {"bite_claws": ["bite", "claws"]})
        self.assertEqual(opts("giant-badger"), {"bite_claws": ["bite", "claws"]})
        self.assertEqual(opts("giant-eagle"), {"beak_talons": ["beak", "talons"]})
        self.assertEqual(opts("giant-vulture"), {"beak_talons": ["beak", "talons"]})
        self.assertEqual(opts("hippogriff"), {"beak_claws": ["beak", "claws"]})
        self.assertEqual(opts("centaur"), {"pike_hooves": ["pike", "hooves"], "longbow_x2": ["longbow", "longbow"]})
        self.assertEqual(opts("griffon"), {"beak_claws": ["beak", "claws"]})
        self.assertEqual(opts("gargoyle"), {"bite_claws": ["bite", "claws"]})
        self.assertEqual(opts("animated-armor"), {"slam_slam": ["slam", "slam"]})
        self.assertEqual(opts("scout"), {"melee": ["shortsword"] * 2, "ranged": ["longbow"] * 2})
        self.assertEqual(opts("spy"), {"shortsword_x2": ["shortsword"] * 2})
        self.assertEqual(opts("thug"), {"mace_x2": ["mace"] * 2})
        self.assertEqual(opts("bandit-captain"), {"melee": ["scimitar", "scimitar", "dagger"], "ranged": ["dagger_thrown"] * 2})
        self.assertEqual(opts("veteran"), {"longsword_shortsword": ["longsword", "longsword", "shortsword"],
                                           "longsword_two_handed": ["longsword_two_handed"] * 2})
        self.assertEqual(opts("knight"), {"greatsword_x2": ["greatsword"] * 2})
        self.assertEqual(opts("erinyes"), {
            "longsword_x3": ["longsword"] * 3,
            "longsword_x2_longbow": ["longsword", "longsword", "longbow"],
            "longsword_longbow_x2": ["longsword", "longbow", "longbow"],
            "longbow_x3": ["longbow"] * 3,
            "longsword_two_handed_x3": ["longsword_two_handed"] * 3,
            "longsword_two_handed_x2_longbow": ["longsword_two_handed", "longsword_two_handed", "longbow"],
            "longsword_two_handed_longbow_x2": ["longsword_two_handed", "longbow", "longbow"],
        })
        self.assertEqual(len(opts("gladiator")), 5)   # three melee attacks (any mix of spear and shield bash) or two thrown spears
        self.assertEqual(opts("gladiator")["ranged"], ["spear_thrown"] * 2)
        # Batch 3b: Life Drain in place of one longsword; only one bite; 1d4 touches (count_dice); two bites
        self.assertEqual(opts("wight"), {"longsword_x2": ["longsword"] * 2, "longsword_two_handed_x2": ["longsword_two_handed"] * 2,
                                         "longbow_x2": ["longbow"] * 2, "life_drain_longsword": ["life_drain", "longsword"],
                                         "life_drain_longsword_two_handed": ["life_drain", "longsword_two_handed"]})
        self.assertEqual(opts("vampire-spawn"), {"claws_x2": ["claws"] * 2, "claws_bite": ["claws", "bite"], "bite_claws": ["bite", "claws"]})
        self.assertEqual(opts("violet-fungus"), {"rotting_touch_1d4": ["rotting_touch"]})
        self.assertEqual(opts("death-dog"), {"bite_x2": ["bite"] * 2})
        lf = opts("lizardfolk")
        self.assertEqual(len(lf), 6)   # every unordered pair of the four melee weapons ("each one with a different weapon")
        self.assertTrue(all(len(set(v)) == 2 for v in lf.values()))

    def test_mechanics_are_data(self):
        z = {t["id"]: t["effect"] for t in load("zombie")["traits"] if "effect" in t}["undead_fortitude"]
        self.assertEqual((z["kind"], z["on"]), ("on_event", "drop_to_zero"))
        self.assertIn({"kind": "save", "ability": "con", "dc_from_damage": True, "base": 5}, z["when"])
        self.assertEqual(z["effects"], [{"kind": "set_hp", "value": 1}])
        garg = {t["id"]: t["effect"] for t in load("gargoyle")["traits"] if "effect" in t}["damage_resistances_nonmagical"]
        self.assertEqual(garg["resistances"], {"nonmagical_not_adamantine": ["bludgeoning", "piercing", "slashing"]})
        breath = [a for a in load("black-dragon-wyrmling")["actions"] if a["kind"] == "save_effect"][0]
        self.assertEqual(breath["save"], {"ability": "dex", "dc": 11})
        self.assertEqual(breath["damage"], [{"dice": "5d8", "type": "acid"}])
        self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))
        self.assertEqual(breath["area"], {"shape": "line", "size_ft": 15, "width_ft": 5})
        bite = load("giant-poisonous-snake")["actions"][0]
        self.assertEqual(bite["reach"], 10)
        self.assertEqual(bite["on_hit"][0]["damage"], [{"dice": "3d6", "type": "poison"}])
        self.assertEqual((bite["on_hit"][0]["save"], bite["on_hit"][0]["on_success"]), ({"ability": "con", "dc": 11}, "half"))
        self.assertEqual(load("skeleton")["damage_vulnerabilities"], ["bludgeoning"])
        # Pack Tactics (common@1 open kind pack_tactics, sim #127): one declaration, no fields.
        # Wolf, dire wolf, blood hawk, jackal, and vulture also stamp keen_senses (CONTENT_CONVENTIONS §30) in trait order.
        # Lion's and tiger's Keen Smell are pinned in test_cr1_batch_g. The others stay description-only.
        for idx in ("kobold", "hyena", "tribal-warrior"):
            with self.subTest(monster=idx):
                effs = [t["effect"] for t in load(idx)["traits"] if "effect" in t]
                if idx == "kobold":   # Sunlight Sensitivity is wired (CONTENT_CONVENTIONS §73)
                    self.assertEqual(effs, [{"kind": "sunlight_sensitivity"}, {"kind": "pack_tactics"}])
                else:
                    self.assertEqual(effs, [{"kind": "pack_tactics"}])
        self.assertEqual([t["effect"] for t in load("wolf")["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["hearing", "smell"]}, {"kind": "pack_tactics"}])
        self.assertEqual([t["effect"] for t in load("dire-wolf")["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["hearing", "smell"]}, {"kind": "pack_tactics"}])
        self.assertEqual([t["effect"] for t in load("blood-hawk")["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["sight"]}, {"kind": "pack_tactics"}])
        self.assertEqual([t["effect"] for t in load("jackal")["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["hearing", "smell"]}, {"kind": "pack_tactics"}])
        self.assertEqual([t["effect"] for t in load("vulture")["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["sight", "smell"]}, {"kind": "pack_tactics"}])
        # bite knock-prone rider (sim #133): on_hit save_condition, Str DC 11 / 13, prone untimed (ends when the target
        # stands up; applied untracked like Shove)
        for idx, dc in (("wolf", 11), ("dire-wolf", 13), ("mastiff", 11)):
            with self.subTest(monster=idx):
                bite = load(idx)["actions"][0]
                self.assertEqual(bite["on_hit"], [{"kind": "save_condition", "save": {"ability": "str", "dc": dc},
                                                   "apply": [{"condition": "prone"}]}])
                self.assertIn("knocked prone", bite["description"])
        # Aggressive / Reckless (common@1 open kinds aggressive / reckless_attack, sim #129): one declaration, no fields
        for idx, kind in (("orc", "aggressive"), ("berserker", "reckless_attack")):
            with self.subTest(monster=idx):
                self.assertEqual([t["effect"] for t in load(idx)["traits"] if "effect" in t], [{"kind": kind}])
        # sim #158 predicates / on_event usage
        eff = lambda idx, tid: {t["id"]: t.get("effect") for t in load(idx)["traits"]}[tid]
        sa = eff("bugbear", "surprise_attack")
        self.assertEqual((sa["on"], sa["when"]), ("hit", [{"kind": "target_surprised"}]))
        self.assertEqual(sa["effects"], [{"kind": "extra_damage", "damage": [{"dice": "2d6", "type": "same_as_weapon"}]}])
        self.assertEqual(eff("bugbear", "brute"), {"kind": "weapon_extra_dice", "dice": 1, "melee_only": True})   # read only by derive; the printed dice stay baked
        ma = eff("hobgoblin", "martial_advantage")
        self.assertEqual((ma["on"], ma["limit"]), ("hit", "once_per_turn"))
        self.assertEqual(ma["when"], [{"kind": "weapon_attack"}, {"kind": "ally_near_target"}])
        rl = eff("boar", "relentless")
        self.assertEqual((rl["on"], rl["when"]), ("drop_to_zero", [{"kind": "damage_at_most", "amount": 7}]))
        self.assertEqual((rl["usage"], rl["effects"]), ({"kind": "per_rest", "uses": 1, "rest": "short"}, [{"kind": "set_hp", "value": 1}]))
        ch = eff("boar", "charge")
        self.assertEqual(ch["when"], [{"kind": "weapon", "is": "melee"}, {"kind": "moved_at_least_ft", "ft": 20},
                                      {"kind": "charged_straight", "ft": 20}])   # C-CHG §74: the straight stretch beside the turn total
        self.assertEqual(ch["effects"][1], {"kind": "save_condition", "save": {"ability": "str", "dc": 11}, "apply": [{"condition": "prone"}]})
        # sim #170: ghoul claws (rider when[]: undead and elves exempt; a half-elf race has no "elf" tag), giant spider Web
        claws = {a["id"]: a for a in load("ghoul")["actions"]}["claws"]["on_hit"]
        self.assertEqual(claws, [{"kind": "save_condition", "save": {"ability": "con", "dc": 10},
                                  "apply": [{"condition": "paralyzed", "duration": {"kind": "rounds", "n": 10}, "repeat_save": "end_of_turn"}],
                                  "when": [{"kind": "not_creature_type", "creature_types": ["undead"]}, {"kind": "not_target_tag", "tag": "elf"}]}])
        web = {a["id"]: a for a in load("giant-spider")["actions"]}["web"]
        self.assertEqual((web["kind"], web["attack"], web["to_hit"], web["range_ft"], web["long_range_ft"]),
                         ("attack_effect", "ranged", 5, 30, 60))   # sim #174: Web 30/60
        # sim #174: the webbing is a destructible object (AC 10; hp 5; vulnerable fire; immune bludgeoning, poison, psychic)
        self.assertEqual(web["apply"], [{"condition": "restrained", "escape": {"ability": "str", "dc": 12},
                                         "object": {"ac": 10, "hp": 5, "vulnerable": ["fire"],
                                                    "immune": ["bludgeoning", "poison", "psychic"]}}])
        self.assertEqual(web["usage"], {"kind": "recharge", "min": 5})
        sbite = {a["id"]: a for a in load("giant-spider")["actions"]}["bite"]["on_hit"]
        self.assertEqual(sbite, [{"kind": "save_condition", "save": {"ability": "con", "dc": 11},
                                  "damage": [{"dice": "2d8", "type": "poison"}], "on_success": "half",
                                  # sim #174: 0 HP from the poison -> stable, poisoned 1 hour (600 rounds), paralyzed while poisoned
                                  "zero_hp": {"condition": "poisoned", "while": "paralyzed", "duration": {"kind": "rounds", "n": 600}}}])
        # sim #172: swarm of rats: tag swarm (shared spaces, no healing / temp HP), bites 2d6 or 1d6 at half HP or fewer
        rats = load("swarm-of-rats")
        self.assertEqual(rats["tags"], ["swarm"])
        bites = rats["actions"][0]
        self.assertEqual((bites["id"], bites["reach"], bites["damage"], bites["half_hp_damage"]),
                         ("bites", 0, [{"dice": "2d6", "type": "piercing"}], "1d6"))
        self.assertNotIn("effect", {t["id"]: t for t in rats["traits"]}["swarm"])   # the tag carries the trait
        # Petrifying Gaze (common@2 gaze arm, 7.2p, sim #153): basilisk DC 12 Con, medusa DC 14 Con with the 5-point instant
        # petrification margin; both restrained, repeat save at the end of the turn, petrified on a failed repeat save.
        for idx, dc, margin in (("basilisk", 12, 0), ("medusa", 14, 5)):
            with self.subTest(monster=idx):
                g = {t["id"]: t for t in load(idx)["traits"]}["petrifying_gaze"]
                self.assertEqual(g["effect"], {"kind": "gaze", "range_ft": 30, "save": {"ability": "con", "dc": dc},
                                               "condition": "restrained", "repeat_save": "end_of_turn", "escalates": True,
                                               "escalate_to": "petrified", "escalate_margin": margin})
                self.assertIn(f"DC {dc} Constitution saving throw", g["description"])
        med = {t["id"]: t for t in load("medusa")["traits"]}["multiattack"]["effect"]
        self.assertEqual(med["options"], [{"id": "melee", "attacks": ["snake_hair", "shortsword", "shortsword"]},
                                          {"id": "ranged", "attacks": ["longbow", "longbow"]}])
        # Noble Parry (reactions[], R-G7): +2 AC against one melee attack it sees
        self.assertEqual(load("noble")["reactions"][0]["window"], {"kind": "being_hit", "melee_only": True, "requires_sight": True})
        self.assertEqual(load("noble")["reactions"][0]["effect"], {"kind": "ac_bonus", "bonus": 2})
        # Cultist Dark Devotion: save_advantage vs charmed / frightened, the cult fanatic shape
        self.assertEqual({t["id"]: t for t in load("cultist")["traits"]}["dark_devotion"]["effect"],
                         {"kind": "save_advantage", "save_vs_conditions": ["charmed", "frightened"]})
        # Batch 2: Parry (bandit captain / knight +2), goat Charge
        for idx, b in (("bandit-captain", 2), ("knight", 2), ("gladiator", 3)):
            self.assertEqual(load(idx)["reactions"][0]["effect"], {"kind": "ac_bonus", "bonus": b})
        goat = {t["id"]: t for t in load("goat")["traits"]}
        self.assertEqual(goat["charge"]["effect"]["effects"][1], {"kind": "save_condition", "save": {"ability": "str", "dc": 10}, "apply": [{"condition": "prone"}]})
        self.assertEqual(load("giant-fire-beetle")["emits_light"], {"bright_ft": 10, "dim_ft": 10})
        # partial, description only: Brave, Leadership, Shriek, Mimicry; Blood Frenzy is blood_frenzy (§78). Flyby is live (id-only trait; the no-effect asserts below still hold).
        self.assertEqual(goat["sure_footed"]["effect"], {"kind": "save_advantage", "abilities": ["str", "dex"], "save_vs_conditions": ["prone"]})   # C-CHG §7.3 (Q13)
        for idx in ("knight", "gladiator"):   # P0.3: Brave is the cultist Dark Devotion shape, frightened only
            brave = {t["id"]: t for t in load(idx)["traits"]}["brave"]
            self.assertEqual(brave["effect"], {"kind": "save_advantage", "save_vs_conditions": ["frightened"]})
            self.assertEqual(brave["description"], f"The {idx} has advantage on saving throws against being frightened.")
        self.assertNotIn("effect", {t["id"]: t for t in load("owl")["traits"]}["flyby"])
        self.assertNotIn("effect", {t["id"]: t for t in load("flying-snake")["traits"]}["flyby"])
        self.assertNotIn("effect", {t["id"]: t for t in load("giant-owl")["traits"]}["flyby"])
        self.assertEqual({t["id"]: t for t in load("giant-owl")["traits"]}["keen_hearing_and_sight"]["effect"],
                         {"kind": "keen_senses", "senses": ["hearing", "sight"]})
        self.assertEqual(load("giant-owl")["skills"], {"perception": 5, "stealth": 4})
        self.assertEqual(load("giant-owl")["languages"],
                         ["Giant Owl", "understands Common, Elvish, and Sylvan but can't speak"])
        self.assertEqual({t["id"]: t for t in load("giant-bat")["traits"]}["echolocation"]["effect"], {"kind": "echolocation"})   # §79
        self.assertEqual({t["id"]: t for t in load("giant-bat")["traits"]}["keen_hearing"]["effect"],
                         {"kind": "keen_senses", "senses": ["hearing"]})
        self.assertEqual(load("giant-bat")["actions"][0]["natural"]["ability"], "str")
        self.assertEqual({t["id"]: t for t in load("giant-badger")["traits"]}["keen_smell"]["effect"],
                         {"kind": "keen_senses", "senses": ["smell"]})
        self.assertNotIn("effect", {t["id"]: t for t in load("giant-frog")["traits"]}["amphibious"])
        self.assertNotIn("effect", {t["id"]: t for t in load("giant-frog")["traits"]}["standing_leap"])
        self.assertEqual({t["id"]: t for t in load("giant-frog")["traits"]}["standing_leap"]["leap"],
                         {"long_ft": 20, "high_ft": 10, "needs_run": False})
        self.assertEqual({t["id"]: t for t in load("giant-toad")["traits"]}["standing_leap"]["leap"],
                         {"long_ft": 20, "high_ft": 10, "needs_run": False})
        # Flying Snake: automatic poison is a second damage component, not a save (SRD: no save)
        fsb = load("flying-snake")["actions"][0]
        self.assertEqual(fsb["damage"], [{"flat": 1, "type": "piercing"}, {"dice": "3d4", "type": "poison"}])
        self.assertNotIn("on_hit", fsb)
        # Giant Crab: grappled only, two claws (max_grapples 2). Do not set restrains (unlike giant toad).
        claw = load("giant-crab")["actions"][0]
        self.assertEqual(claw["on_hit"], [{"kind": "grapple", "escape_dc": 11, "max_grapples": 2}])
        self.assertNotIn("restrains", claw["on_hit"][0])
        self.assertNotIn("effect", {t["id"]: t for t in load("giant-crab")["traits"]}["amphibious"])
        # Stirge: the attack is data; attach / ongoing drain / detach stay in the description (no attach effect)
        drain = load("stirge")["actions"][0]
        self.assertEqual((drain["id"], drain["to_hit"], drain["damage"]),
                         ("blood_drain", 5, [{"dice": "1d4+3", "type": "piercing"}]))
        self.assertNotIn("on_hit", drain)
        self.assertNotIn("effect", drain)
        self.assertEqual({t["id"]: t for t in load("quipper")["traits"]}["blood_frenzy"]["effect"], {"kind": "blood_frenzy"})   # §78
        self.assertNotIn("effect", {t["id"]: t for t in load("raven")["traits"]}["mimicry"])
        # Gladiator (CONTENT_CONVENTIONS 21): Shield Bash size-gated prone rider, thrown spear damage_override, Brute melee only
        gl = {a["id"]: a for a in load("gladiator")["actions"]}
        self.assertEqual(gl["shield_bash"]["on_hit"], [{"kind": "save_condition", "save": {"ability": "str", "dc": 15}, "apply": [{"condition": "prone", "max_size": "medium"}]}])
        self.assertEqual(gl["spear_thrown"]["damage_override"]["dice"], "2d6+4")
        self.assertEqual({t["id"]: t for t in load("gladiator")["traits"]}["brute"]["effect"], {"kind": "weapon_extra_dice", "dice": 1, "melee_only": True})
        self.assertEqual({t["id"]: t for t in load("mule")["traits"]}["sure_footed"]["effect"], {"kind": "save_advantage", "abilities": ["str", "dex"], "save_vs_conditions": ["prone"]})   # C-CHG §7.3 (Q14)
        # Mule: approved attack_bonus override, printed +2 over the derived +4 (DEVIATIONS)
        self.assertEqual({a["id"]: a for a in load("mule")["actions"]}["hooves"]["attack_bonus"]["value"], 2)
        self.assertEqual({a["id"]: a for a in load("knight")["actions"]}["leadership"]["kind"], "special")
        self.assertNotIn("effect", {t["id"]: t for t in load("shrieker")["traits"]}["shriek"])
        # Flat damage (CONTENT_CONVENTIONS 19): rat bite, scorpion sting (+ Con DC 9 1d8 poison rider, half)
        self.assertEqual(load("rat")["actions"][0]["damage"], [{"flat": 1, "type": "piercing"}])
        sting = load("scorpion")["actions"][0]
        self.assertEqual(sting["damage"], [{"flat": 1, "type": "piercing"}])
        self.assertEqual(sting["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 9},
                                            "damage": [{"dice": "1d8", "type": "poison"}], "on_success": "half"}])
        # Batch 3: ghast claws paralysis (undead exempt, no elf clause), approved bite override; Stench / Turning Defiance / Magic Resistance text only
        gh = {a["id"]: a for a in load("ghast")["actions"]}
        self.assertEqual(gh["bite"]["attack_bonus"]["value"], 3)
        self.assertEqual(gh["claws"]["on_hit"][0]["when"], [{"kind": "not_creature_type", "creature_types": ["undead"]}])
        self.assertEqual(gh["claws"]["on_hit"][0]["apply"][0]["condition"], "paralyzed")
        self.assertEqual({t["id"]: t for t in load("ghast")["traits"]}["stench"]["effect"], {"kind": "aura", "radius_ft": 5, "on": "start_turn", "save": {"ability": "con", "dc": 10},
                         "condition": "poisoned", "duration": "until_start_of_next_turn", "success_immunity_hours": 24})
        for idx, tid in (("ghast", "turn_defiance"),):
            self.assertNotIn("effect", {t["id"]: t for t in load(idx)["traits"]}[tid])
        # Batch 3b riders (feat/monster-batch3-riders, feat/monster-strength-drain)
        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]
        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]
        # CR 0.25 batch B. Constrictor: giant-toad grapple (restrains + exclusive). Str/Dex tie, explicit str.
        constrict = act("constrictor-snake", "constrict")
        self.assertEqual(constrict["on_hit"], [{"kind": "grapple", "escape_dc": 14, "restrains": True, "exclusive": True}])
        self.assertEqual(act("constrictor-snake", "bite").get("ability"), "str")
        self.assertEqual(constrict.get("ability"), "str")
        # Elk: Charge is the ram's on_hit only (a melee on_event would also fire on hooves).
        # Hooves is the prone gate (C-PG). The untyped extra damage stays the partial.
        self.assertNotIn("effect", trait("elk", "charge"))
        self.assertEqual(act("elk", "ram")["on_hit"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d6", "type": "bludgeoning"}],
             "when": [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]},
            {"kind": "save_condition", "save": {"ability": "str", "dc": 13}, "apply": [{"condition": "prone"}],
             "when": [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]}])
        hooves = act("elk", "hooves")
        self.assertNotIn("on_hit", hooves)
        self.assertEqual(hooves["target_requires_any"], ["prone"])
        self.assertIn("one prone creature", hooves["description"])
        # Panther: one slug (Leopard / Cougar are aliases, not documents). Pounce is the claw's
        # charge pair plus the prone-bound bonus bite (C-PG).
        self.assertEqual(load("panther")["id"], "srd51.monster.panther")
        self.assertFalse((PACK / "monsters" / "leopard.json").exists())
        self.assertFalse((PACK / "monsters" / "cougar.json").exists())
        self.assertNotIn("effect", trait("panther", "pounce"))
        self.assertEqual(trait("panther", "keen_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["smell"]})
        self.assertIn("bonus action", trait("panther", "pounce")["description"])
        pounce_when = [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        self.assertEqual(act("panther", "claw")["on_hit"], [
            {"kind": "save_condition", "save": {"ability": "str", "dc": 12}, "apply": [{"condition": "prone"}],
             "when": pounce_when},
            {"kind": "bonus_attack", "attack_id": "bite", "if_target_prone": True, "when": pounce_when}])
        self.assertNotIn("on_hit", act("panther", "bite"))
        self.assertNotIn("target_requires_any", act("panther", "bite"))
        # Flying swarms: swarm tag + printed fly (not a walk stand-in). Half-HP dice. Reach as printed (bats 0, ravens 5).
        bats = load("swarm-of-bats")
        self.assertEqual((bats["tags"], bats["speed"]), (["swarm"], {"walk": 0, "fly": 30}))
        self.assertEqual(act("swarm-of-bats", "bites")["natural"]["damage_ability"], "none")
        self.assertEqual((act("swarm-of-bats", "bites")["reach"], act("swarm-of-bats", "bites")["half_hp_damage"]), (0, "1d4"))
        self.assertNotIn("effect", trait("swarm-of-bats", "swarm"))
        self.assertEqual(trait("swarm-of-bats", "echolocation")["effect"], {"kind": "echolocation"})   # §79
        self.assertEqual(trait("swarm-of-bats", "keen_hearing")["effect"],
                         {"kind": "keen_senses", "senses": ["hearing"]})
        ravens = load("swarm-of-ravens")
        self.assertEqual((ravens["tags"], ravens["speed"], ravens["skills"]["perception"]), (["swarm"], {"walk": 10, "fly": 50}, 5))
        self.assertEqual(act("swarm-of-ravens", "beaks")["natural"]["damage_ability"], "none")
        self.assertEqual((act("swarm-of-ravens", "beaks")["reach"], act("swarm-of-ravens", "beaks")["half_hp_damage"]), (5, "1d6"))
        self.assertNotIn("effect", trait("swarm-of-ravens", "swarm"))
        self.assertEqual(trait("satyr", "magic_resistance")["effect"], {"kind": "save_advantage", "magical": True})
        self.assertEqual(trait("death-dog", "two_headed")["effect"], {"kind": "save_advantage", "save_vs_conditions":
                         ["blinded", "charmed", "deafened", "frightened", "stunned", "unconscious"]})
        self.assertEqual(act("death-dog", "bite")["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 12},
                         "apply": [{"condition": "poisoned", "duration": {"kind": "until_cured"}}]}])
        # P0.3: the death dog print has no "cured on a success" clause (the otyugh print does), and CONTENT_CONVENTIONS 36 `disease`
        # cures on a successful repeat save, so the schedule stays description only: no `disease` key, the limit named in the note.
        bite_desc = act("death-dog", "bite")["description"]
        self.assertIn("reducing its hit point maximum by 5 (1d10) on a failure", bite_desc)
        self.assertIn("The print has no \"cured on a success\" clause", bite_desc)
        self.assertEqual(act("otyugh", "bite")["on_hit"][0]["disease"], {"every_hours": 24, "hp_max": "1d10"})
        self.assertEqual(act("wight", "life_drain")["drain"], {"max_hp": True, "save": {"ability": "con", "dc": 13}})
        vb = act("vampire-spawn", "bite")
        self.assertEqual(vb["drain"], {"max_hp": True, "damage_type": "necrotic", "heal_self": True})
        self.assertEqual(vb["target_requires_any"], ["willing", "grappled_by_self", "incapacitated", "restrained"])
        self.assertEqual(act("vampire-spawn", "claws")["on_hit"],
                         [{"kind": "grapple", "escape_dc": 13, "instead_of_damage": True}])   # grapple-instead (§27)
        self.assertEqual(act("shadow", "strength_drain")["ability_drain"], {"ability": "str", "dice": "1d4"})
        self.assertEqual(act("violet-fungus", "rotting_touch")["attack_bonus"]["value"], 2)
        for idx, tid in (("vampire-spawn", "regeneration"), ("vampire-spawn", "vampire_weaknesses"),
                         ("shadow", "shadow_stealth"), ("shadow", "sunlight_weakness")):
            self.assertNotIn("effect", trait(idx, tid))
        # Sunlight Sensitivity (CONTENT_CONVENTIONS 73): the printed SRD sentence, wired through the trait kind
        # (kobold and wight; drow, duergar, specter, wraith and drider in P0.3). The shadow's Sunlight Weakness is not this kind.
        for idx in ("kobold", "wight", "drow", "duergar", "specter", "wraith", "drider"):
            sun = trait(idx, "sunlight_sensitivity")
            self.assertEqual(sun["effect"], {"kind": "sunlight_sensitivity"})
            self.assertEqual(sun["description"], f"While in sunlight, the {idx} has disadvantage on attack rolls, as well as on Wisdom (Perception) checks that rely on sight.")
        # CONTENT_CONVENTIONS 23: Str/Dex ties carry an explicit ability (thrown uses Str; a non-finesse longbow uses Dex)
        for idx, aid, ab in (("black-dragon-wyrmling", "bite", "str"), ("bugbear", "morningstar", "str"), ("bugbear", "javelin", "str"),
                             ("bugbear", "javelin_thrown", "str"), ("commoner", "club", "str"), ("guard", "spear", "str"),
                             ("guard", "spear_two_handed", "str"), ("guard", "spear_thrown", "str"), ("hobgoblin", "longsword", "str"),
                             ("hobgoblin", "longsword_two_handed", "str"), ("hobgoblin", "longbow", "dex"),
                             ("wight", "life_drain", "str"), ("wight", "longsword", "str"), ("wight", "longsword_two_handed", "str"),
                             ("wight", "longbow", "dex"), ("vampire-spawn", "bite", "str"), ("vampire-spawn", "claws", "str"),
                             ("death-dog", "bite", "str"),
                             ("constrictor-snake", "bite", "str"), ("constrictor-snake", "constrict", "str"),
                             ("panther", "bite", "str"), ("panther", "claw", "str"),
                             ("giant-eagle", "beak", "str"), ("giant-eagle", "talons", "str"),
                             ("rust-monster", "bite", "str"),
                             ("deep-gnome", "war_pick", "str"), ("deep-gnome", "poisoned_dart", "dex")):
            self.assertEqual(act(idx, aid).get("ability"), ab, (idx, aid))

    def test_keen_senses_batch_1(self):
        # Batch 1 stamps keen_senses on the existing Keen trait. Senses follow the SRD sentence.
        want = {
            "badger": ("keen_smell", ["smell"]),
            "black-bear": ("keen_smell", ["smell"]),
            "blink-dog": ("keen_hearing_and_smell", ["hearing", "smell"]),
            "brown-bear": ("keen_smell", ["smell"]),
            "cat": ("keen_smell", ["smell"]),
            "eagle": ("keen_sight", ["sight"]),
        }
        for idx, (tid, senses) in want.items():
            with self.subTest(monster=idx):
                trait = {t["id"]: t for t in load(idx)["traits"]}[tid]
                self.assertEqual(trait["effect"], {"kind": "keen_senses", "senses": senses})

    def test_blink_dog_passive_perception_is_srd_print_13(self):
        # SRD 5.1 print: "Skills Perception +3, Stealth +5" / "Senses passive Perception 13".
        # 10 + printed Perception +3 is 13, so the validator refuses passive_perception_reason.
        dog = load("blink-dog")
        self.assertEqual(dog["skills"], {"perception": 3, "stealth": 5})
        self.assertEqual(dog["senses"], {"passive_perception": 13})
        self.assertNotIn("passive_perception_reason", dog)

    def test_echolocation_stamp_matches_srd_print(self):
        # CONTENT_CONVENTIONS §79. SRD 5.1 prints "The <creature> can't use its blindsight while deafened." on bat (p.367),
        # giant bat (p.373), swarm of bats (p.389), darkmantle (p.270) and killer whale (p.383); all five carry the `echolocation`
        # kind and nothing else does. Blindsight from any other source (shrieker, hunter shark, grimlock,
        # shambling mound, dragons) has none, so it keeps working while deafened.
        want = {"bat": "bat", "giant-bat": "bat", "swarm-of-bats": "swarm", "darkmantle": "darkmantle", "killer-whale": "whale"}
        for idx, subject in want.items():
            with self.subTest(monster=idx):
                tr = {t["id"]: t for t in load(idx)["traits"]}["echolocation"]
                self.assertEqual(tr["effect"], {"kind": "echolocation"})
                self.assertEqual(tr["description"], f"The {subject} can't use its blindsight while deafened.")
                self.assertGreater(load(idx)["senses"]["blindsight"], 0)
        stamped = set()
        for path in sorted((ROOT / "content" / "packs" / "srd51.core" / "monsters").glob("*.json")):
            doc = json.loads(path.read_text(encoding="utf-8"))
            if any((t.get("effect") or {}).get("kind") == "echolocation" for t in doc.get("traits", [])):
                stamped.add(path.stem.replace("_", "-"))
        self.assertEqual(stamped, set(want))
        for idx in ("shrieker", "hunter-shark", "grimlock", "shambling-mound"):
            with self.subTest(control=idx):
                self.assertGreater(load(idx)["senses"]["blindsight"], 0)
                self.assertNotIn(idx, stamped)

    def test_keen_senses_batch_2(self):
        # Batch 2 stamps keen_senses on the existing Keen trait. Senses follow the SRD sentence.
        # Grimlock's blindsight stays the integer 30; the deafened clause stays on Blind Senses.
        want = {
            "killer-whale": ("keen_hearing", ["hearing"]),
            "giant-rat": ("keen_smell", ["smell"]),
            "giant-weasel": ("keen_hearing_and_smell", ["hearing", "smell"]),
            "grimlock": ("keen_hearing_and_smell", ["hearing", "smell"]),
            "mastiff": ("keen_hearing_and_smell", ["hearing", "smell"]),
            "owl": ("keen_hearing_and_sight", ["hearing", "sight"]),
            "owlbear": ("keen_sight_and_smell", ["sight", "smell"]),
        }
        for idx, (tid, senses) in want.items():
            with self.subTest(monster=idx):
                trait = {t["id"]: t for t in load(idx)["traits"]}[tid]
                self.assertEqual(trait["effect"], {"kind": "keen_senses", "senses": senses})
        grim = load("grimlock")
        self.assertEqual(grim["senses"]["blindsight"], 30)
        self.assertNotIn("effect", {t["id"]: t for t in grim["traits"]}["blind_senses"])

    def test_keen_senses_batch_3(self):
        # Batch 3 stamps keen_senses on the existing Keen trait. Senses follow the SRD sentence.
        # The other batch-3 monsters are pinned in their existing tests.
        want = {
            "rat": ("keen_smell", ["smell"]),
            "scout": ("keen_hearing_and_sight", ["hearing", "sight"]),
            "swarm-of-rats": ("keen_smell", ["smell"]),
            "worg": ("keen_hearing_and_smell", ["hearing", "smell"]),
        }
        for idx, (tid, senses) in want.items():
            with self.subTest(monster=idx):
                trait = {t["id"]: t for t in load(idx)["traits"]}[tid]
                self.assertEqual(trait["effect"], {"kind": "keen_senses", "senses": senses})

    def test_cr_quarter_batch_c(self):
        # Bestiary v0.1 CR 1/4 batch C. Poison fail-by-5 / result-5 unconscious stays in the description:
        # also_on_fail_by is save_effect-only (CONTENT_CONVENTIONS 26). Innate casting is not a slot spellcasting entry.
        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        hour = {"condition": "poisoned", "duration": {"kind": "rounds", "n": 600}}
        minute = {"condition": "poisoned", "duration": {"kind": "rounds", "n": 10}}
        drow = load("drow")
        self.assertEqual(drow["tags"], ["elf"])
        self.assertEqual(drow["senses"]["darkvision"], 120)
        self.assertNotIn("spellcasting", drow)
        self.assertEqual(trait("drow", "fey_ancestry")["effect"],
                         {"kind": "save_advantage", "save_vs_conditions": ["charmed"]})
        self.assertEqual(trait("drow", "sunlight_sensitivity")["effect"], {"kind": "sunlight_sensitivity"})   # P0.3
        self.assertNotIn("effect", trait("drow", "innate_spellcasting"))
        hx = act("drow", "hand_crossbow")
        self.assertEqual((hx["weapon"], hx["range"]), ("srd51.item.crossbow_hand", [30, 120]))
        self.assertEqual(hx["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 13}, "apply": [hour]}])
        self.assertNotIn("also_on_fail_by", hx)
        self.assertNotIn("also_on_fail_by", hx["on_hit"][0])
        self.assertEqual(load("pseudodragon")["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(load("pseudodragon")["hands"], 0)
        self.assertEqual(trait("pseudodragon", "magic_resistance")["effect"], {"kind": "save_advantage", "magical": True})
        self.assertEqual(trait("pseudodragon", "keen_senses")["effect"],
                         {"kind": "keen_senses", "senses": ["sight", "hearing", "smell"]})
        self.assertNotIn("effect", trait("pseudodragon", "limited_telepathy"))
        sting = act("pseudodragon", "sting")
        self.assertEqual(sting["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 11}, "apply": [hour]}])
        self.assertNotIn("also_on_fail_by", sting["on_hit"][0])
        self.assertEqual(act("sprite", "longsword")["attack_bonus"]["value"], 2)
        self.assertEqual(act("sprite", "longsword")["natural"], {"flat": 1, "ability": "str"})
        self.assertNotIn("weapon", act("sprite", "longsword"))
        bow = act("sprite", "shortbow")
        self.assertEqual(bow["natural"], {"flat": 1, "ability": "dex"})
        self.assertEqual(bow["range"], [40, 160])
        self.assertNotIn("weapon", bow)
        self.assertEqual(bow["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 10}, "apply": [minute]}])
        self.assertNotIn("also_on_fail_by", bow["on_hit"][0])
        self.assertEqual(act("sprite", "heart_sight")["kind"], "special")
        self.assertNotIn("effect", act("sprite", "heart_sight"))
        self.assertEqual(act("sprite", "invisibility")["kind"], "special")
        self.assertNotIn("effect", act("sprite", "invisibility"))
        self.assertNotIn("spellcasting", load("sprite"))
        meph = load("steam-mephit")
        self.assertEqual(meph["hands"], 0)
        self.assertNotIn("spellcasting", meph)
        self.assertEqual(trait("steam-mephit", "death_burst")["effect"], {
            "kind": "on_event", "on": "death",
            "effects": [{"kind": "area_save", "area": {"shape": "sphere", "size_ft": 5},
                         "save": {"ability": "dex", "dc": 10},
                         "damage": [{"dice": "1d8", "type": "fire"}], "on_success": "none"}]})
        self.assertNotIn("effect", trait("steam-mephit", "innate_spellcasting"))
        claws = act("steam-mephit", "claws")
        self.assertEqual(claws["natural"], {"dice": "1d4", "ability": "dex", "damage_ability": "none"})
        self.assertEqual(claws["ability"], "dex")
        breath = act("steam-mephit", "steam_breath")
        self.assertEqual((breath["kind"], breath["save"], breath["on_success"], breath["usage"]),
                         ("save_effect", {"ability": "dex", "dc": 10}, "half", {"kind": "recharge", "min": 6}))
        self.assertEqual(breath["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(breath["damage"], [{"dice": "1d8", "type": "fire"}])

    def test_cr_half_batch_e(self):
        # Bestiary v0.1 CR 1/2 batch E. Ice and magma Death Burst are death area_save riders.
        # Dust Death Burst stays descriptive (blinded-only; area_save requires damage). Innate stays descriptive.
        # Dust Blinding Breath is a real save_effect apply (no damage). Cockatrice petrify is not an on_hit
        # stand-in: escalates is gaze-only. Sahuagin Blood Frenzy is blood_frenzy (§78, as quipper).

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        minute = {"condition": "blinded", "duration": {"kind": "rounds", "n": 10}, "repeat_save": "end_of_turn"}
        for idx in ("ice-mephit", "dust-mephit", "magma-mephit"):
            meph = load(idx)
            self.assertEqual(meph["hands"], 0)
            self.assertNotIn("spellcasting", meph)
            self.assertNotIn("effect", trait(idx, "innate_spellcasting"))
        self.assertEqual(trait("ice-mephit", "death_burst")["effect"], {
            "kind": "on_event", "on": "death",
            "effects": [{"kind": "area_save", "area": {"shape": "sphere", "size_ft": 5},
                         "save": {"ability": "dex", "dc": 10},
                         "damage": [{"dice": "1d8", "type": "slashing"}], "on_success": "half"}]})
        self.assertEqual(trait("magma-mephit", "death_burst")["effect"], {
            "kind": "on_event", "on": "death",
            "effects": [{"kind": "area_save", "area": {"shape": "sphere", "size_ft": 5},
                         "save": {"ability": "dex", "dc": 11},
                         "damage": [{"dice": "2d6", "type": "fire"}], "on_success": "half"}]})
        self.assertNotIn("effect", trait("dust-mephit", "death_burst"))
        self.assertNotIn("effect", trait("ice-mephit", "false_appearance"))
        self.assertNotIn("effect", trait("magma-mephit", "false_appearance"))
        self.assertNotIn("false_appearance", {t["id"] for t in load("dust-mephit")["traits"]})
        self.assertEqual(act("ice-mephit", "claws")["natural"],
                         {"dice": "1d4", "ability": "dex", "damage_ability": "dex"})
        self.assertEqual(act("dust-mephit", "claws")["natural"],
                         {"dice": "1d4", "ability": "dex", "damage_ability": "dex"})
        self.assertEqual(act("magma-mephit", "claws")["natural"],
                         {"dice": "1d4", "ability": "dex", "damage_ability": "dex"})
        frost = act("ice-mephit", "frost_breath")
        self.assertEqual((frost["kind"], frost["save"], frost["on_success"], frost["usage"]),
                         ("save_effect", {"ability": "dex", "dc": 10}, "half", {"kind": "recharge", "min": 6}))
        self.assertEqual(frost["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(frost["damage"], [{"dice": "2d4", "type": "cold"}])
        self.assertNotIn("apply", frost)
        blind = act("dust-mephit", "blinding_breath")
        self.assertEqual((blind["kind"], blind["save"], blind["usage"]),
                         ("save_effect", {"ability": "dex", "dc": 10}, {"kind": "recharge", "min": 6}))
        self.assertEqual(blind["area"], {"shape": "cone", "size_ft": 15})
        self.assertNotIn("damage", blind)
        self.assertNotIn("on_success", blind)
        self.assertEqual(blind["apply"], [minute])
        fire = act("magma-mephit", "fire_breath")
        self.assertEqual((fire["kind"], fire["save"], fire["on_success"], fire["usage"]),
                         ("save_effect", {"ability": "dex", "dc": 11}, "half", {"kind": "recharge", "min": 6}))
        self.assertEqual(fire["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(fire["damage"], [{"dice": "2d6", "type": "fire"}])
        bite = act("cockatrice", "bite")
        self.assertEqual(bite["natural"], {"dice": "1d4", "ability": "dex"})
        self.assertEqual(bite["damage"], [{"dice": "1d4+1", "type": "piercing"}])
        self.assertNotIn("on_hit", bite)
        self.assertEqual(load("cockatrice")["speed"], {"walk": 20, "fly": 40})
        self.assertIn("petrified for 24 hours", bite["description"])
        sah = load("sahuagin")
        self.assertEqual((sah["tags"], sah["speed"], sah["natural_armor"]),
                         (["sahuagin"], {"walk": 30, "swim": 40}, {"base": 12, "dex": True}))
        self.assertEqual(trait("sahuagin", "blood_frenzy")["effect"], {"kind": "blood_frenzy"})   # §78
        self.assertNotIn("effect", trait("sahuagin", "limited_amphibiousness"))
        self.assertNotIn("effect", trait("sahuagin", "shark_telepathy"))
        self.assertIn("4 hours", trait("sahuagin", "limited_amphibiousness")["description"])
        self.assertNotIn("pack_tactics", [t.get("effect", {}).get("kind") for t in sah["traits"]])
        opts = {o["id"]: o["attacks"] for t in sah["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                for o in t["effect"]["options"]}
        self.assertEqual(opts, {"bite_claws": ["bite", "claws"], "bite_spear": ["bite", "spear"]})
        self.assertEqual(act("sahuagin", "spear")["weapon"], "srd51.item.spear")
        self.assertEqual(act("sahuagin", "spear_two_handed")["use"], "two_hands")
        self.assertEqual(act("sahuagin", "spear_thrown")["range"], [20, 60])

    def test_cr_half_batch_d(self):
        # CR 1/2 batch D. Charge is the goat trait on_event (not elk's ram on_hit). Warhorse is that shape
        # with the prone save only. Wasp poison is the giant spider bite rider. Insects is bites only.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        when = [{"kind": "weapon", "is": "melee"}, {"kind": "moved_at_least_ft", "ft": 20},
                {"kind": "charged_straight", "ft": 20}]   # C-PG: warhorse Trampling Charge adopted the pair
        charge_when = when   # C-CHG §74 Charge rows, and C-PG warhorse, share this conjunct
        goat = trait("giant-goat", "charge")["effect"]
        self.assertEqual((goat["kind"], goat["on"], goat["limit"], goat["when"]), ("on_event", "hit", "once_per_turn", charge_when))
        self.assertEqual(goat["effects"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d4", "type": "bludgeoning"}]},
            {"kind": "save_condition", "save": {"ability": "str", "dc": 13}, "apply": [{"condition": "prone"}]}])
        self.assertEqual(trait("giant-goat", "sure_footed")["effect"], {"kind": "save_advantage", "abilities": ["str", "dex"], "save_vs_conditions": ["prone"]})   # C-CHG §7.3 (Q13)
        self.assertEqual(act("giant-goat", "ram")["natural"], {"dice": "2d4", "ability": "str"})
        self.assertNotIn("on_hit", act("giant-goat", "ram"))
        sea = trait("giant-sea-horse", "charge")["effect"]
        self.assertEqual((sea["kind"], sea["on"], sea["limit"], sea["when"]), ("on_event", "hit", "once_per_turn", charge_when))
        self.assertEqual(sea["effects"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d6", "type": "bludgeoning"}]},
            {"kind": "save_condition", "save": {"ability": "str", "dc": 11}, "apply": [{"condition": "prone"}]}])
        self.assertEqual(load("giant-sea-horse")["speed"], {"walk": 0, "swim": 40})
        self.assertNotIn("effect", trait("giant-sea-horse", "water_breathing"))
        sting = act("giant-wasp", "sting")
        self.assertEqual(sting["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 11},
                                            "damage": [{"dice": "3d6", "type": "poison"}], "on_success": "half",
                                            "zero_hp": {"condition": "poisoned", "while": "paralyzed",
                                                        "duration": {"kind": "rounds", "n": 600}}}])
        self.assertEqual(load("giant-wasp")["speed"], {"walk": 10, "fly": 50})
        self.assertNotIn("swim", load("giant-wasp")["speed"])
        insects = load("swarm-of-insects")
        self.assertEqual((insects["tags"], insects["speed"]), (["swarm"], {"walk": 20, "climb": 20}))
        bites = act("swarm-of-insects", "bites")
        self.assertEqual(bites["natural"], {"dice": "4d4", "ability": "dex", "damage_ability": "none"})
        self.assertEqual((bites["reach"], bites["half_hp_damage"], bites["damage"]),
                         (0, "2d4", [{"dice": "4d4", "type": "piercing"}]))
        self.assertNotIn("on_hit", bites)
        self.assertNotIn("effect", trait("swarm-of-insects", "swarm"))
        self.assertEqual([t["id"] for t in insects["traits"]], ["swarm"])
        # The four SRD 5.1 variants are separate ids (test_insect_swarm_variants), not this document.
        horse = trait("warhorse", "trampling_charge")["effect"]
        self.assertEqual((horse["kind"], horse["on"], horse["limit"], horse["when"]), ("on_event", "hit", "once_per_turn", when))
        self.assertEqual(horse["effects"], [
            {"kind": "save_condition", "save": {"ability": "str", "dc": 14}, "apply": [{"condition": "prone"}]},
            {"kind": "bonus_attack", "attack_id": "hooves", "if_target_prone": True}])
        self.assertNotIn("extra_damage", str(horse["effects"]))
        self.assertIn("bonus action", trait("warhorse", "trampling_charge")["description"])
        self.assertNotIn("on_hit", act("warhorse", "hooves"))
        self.assertNotIn("target_requires_any", act("warhorse", "hooves"))
        self.assertEqual(act("warhorse", "hooves")["natural"], {"dice": "2d6", "ability": "str"})

    def test_insect_swarm_variants(self):
        # SRD 5.1 Variant: Insect Swarms. Each id is swarm of insects plus one sidebar delta.
        # The centipede drop-to-0 sentence is descriptive only. Spider traits have no effect.
        sentence = ("A creature reduced to 0 hit points by a swarm of centipedes is stable but poisoned for 1 hour, "
                    "even after regaining hit points, and paralyzed while poisoned in this way.")
        base_ci = ["charmed", "frightened", "grappled", "paralyzed", "petrified", "prone", "restrained", "stunned"]
        bites = {
            "dice": "4d4",
            "ability": "dex",
            "damage_ability": "none",
        }

        def traits(idx):
            return {t["id"]: t for t in load(idx)["traits"]}

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        for idx, speed in (
            ("swarm-of-beetles", {"walk": 20, "burrow": 5, "climb": 20}),
            ("swarm-of-centipedes", {"walk": 20, "climb": 20}),
            ("swarm-of-spiders", {"walk": 20, "climb": 20}),
            ("swarm-of-wasps", {"walk": 5, "fly": 30}),
        ):
            doc = load(idx)
            self.assertEqual(doc["id"], "srd51.monster." + idx.replace("-", "_"))
            self.assertEqual((doc["tags"], doc["hands"], doc["type"], doc["size"]), (["swarm"], 0, "beast", "medium"))
            self.assertEqual(doc["condition_immunities"], base_ci)
            self.assertEqual(doc["speed"], speed)
            attack = act(idx, "bites")
            self.assertEqual(attack["natural"], bites)
            self.assertEqual((attack["reach"], attack["half_hp_damage"], attack["to_hit"]), (0, "2d4", 3))
            self.assertNotIn("on_hit", attack)
            self.assertNotIn("zero_hp", attack)
            self.assertNotIn("effect", traits(idx)["swarm"])
            self.assertIn("Tiny insect", traits(idx)["swarm"]["description"])

        self.assertEqual(load("swarm-of-beetles")["speed"]["burrow"], 5)
        self.assertNotIn("fly", load("swarm-of-beetles")["speed"])
        cent = act("swarm-of-centipedes", "bites")
        self.assertIn(sentence, cent["description"])
        self.assertIn("Descriptive only", cent["description"])
        self.assertNotIn("on_hit", cent)
        self.assertEqual([t["id"] for t in load("swarm-of-centipedes")["traits"]], ["swarm"])
        spiders = traits("swarm-of-spiders")
        self.assertEqual(list(spiders), ["swarm", "spider_climb", "web_sense", "web_walker"])
        self.assertEqual(spiders["spider_climb"]["description"],
                         "The swarm can climb difficult surfaces, including upside down on ceilings, without needing to make an ability check.")
        self.assertEqual(spiders["web_sense"]["description"],
                         "While in contact with a web, the swarm knows the exact location of any other creature in contact with the same web.")
        self.assertEqual(spiders["web_walker"]["description"],
                         "The swarm ignores movement restrictions caused by webbing.")
        for tid in ("spider_climb", "web_sense", "web_walker"):
            self.assertEqual(set(spiders[tid]), {"id", "name", "description"})
            self.assertNotIn("effect", spiders[tid])
        self.assertNotIn("climb", load("swarm-of-wasps")["speed"])
        self.assertNotIn("burrow", load("swarm-of-wasps")["speed"])
        self.assertEqual(load("swarm-of-wasps")["speed"], {"walk": 5, "fly": 30})

    def test_cr_half_batch_f(self):
        # CR 1/2 batch F. Crocodile is the constrictor-snake grapple. Darkmantle attach stays text
        # (no attach construct). Darkness Aura is create_zone (§86); dispelling light spells of 2nd level or lower stays deferred.
        # Rust Metal / Antennae / Corrode Metal stay text: the
        # manufactured_metal predicate is for when item degradation lands, and is not wired here.
        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        self.assertNotIn("effect", trait("crocodile", "hold_breath"))
        self.assertEqual(act("crocodile", "bite")["on_hit"],
                         [{"kind": "grapple", "escape_dc": 12, "restrains": True, "exclusive": True}])
        self.assertEqual(act("crocodile", "bite")["natural"], {"dice": "1d10", "ability": "str"})
        self.assertEqual(load("darkmantle")["speed"], {"walk": 10, "fly": 30})
        self.assertEqual(load("darkmantle")["senses"]["blindsight"], 60)
        crush = act("darkmantle", "crush")
        self.assertEqual(crush["natural"], {"dice": "1d6", "ability": "str"})
        self.assertEqual(crush["damage"], [{"dice": "1d6+3", "type": "bludgeoning"}])
        self.assertNotIn("on_hit", crush)
        self.assertEqual(trait("darkmantle", "echolocation")["effect"], {"kind": "echolocation"})   # §79
        self.assertNotIn("effect", trait("darkmantle", "false_appearance"))
        aura = act("darkmantle", "darkness_aura")
        self.assertEqual(aura["kind"], "create_zone")
        self.assertEqual(aura["name"], "Darkness Aura (1/Day)")
        self.assertEqual(aura["zone"], {
            "shape": "sphere", "size_ft": 15, "anchor": "self",
            "flags": ["heavy_obscured", "magical_darkness"]})
        self.assertEqual(aura["concentration"], {"max_rounds": 100})
        self.assertEqual(aura["usage"], {"kind": "per_day", "uses": 1})
        self.assertNotIn("duration_rounds", aura)
        self.assertNotIn("footprint_fixed", aura["zone"])
        self.assertIn("15-foot radius of magical darkness", aura["description"])
        self.assertNotIn("Descriptive only", aura["description"])
        self.assertEqual(act("rust-monster", "bite")["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(act("rust-monster", "bite")["ability"], "str")
        self.assertEqual(act("rust-monster", "antennae")["kind"], "special")
        self.assertNotIn("effect", act("rust-monster", "antennae"))
        self.assertEqual(set(act("rust-monster", "antennae")), {"id", "name", "kind", "description"})
        self.assertNotIn("effect", trait("rust-monster", "rust_metal"))
        self.assertNotIn("effect", trait("rust-monster", "iron_scent"))
        ooze = load("gray-ooze")
        self.assertEqual(ooze["speed"], {"walk": 10, "climb": 10})
        self.assertEqual(ooze["senses"]["blindsight"], 60)
        self.assertEqual(ooze["condition_immunities"],
                         ["blinded", "charmed", "deafened", "exhaustion", "frightened", "prone"])
        self.assertEqual(ooze["damage_resistances"], ["acid", "cold", "fire"])
        pod = act("gray-ooze", "pseudopod")
        self.assertEqual(pod["natural"], {"dice": "1d6", "ability": "str"})
        self.assertEqual(pod["damage"], [{"dice": "1d6+1", "type": "bludgeoning"}, {"dice": "2d6", "type": "acid"}])
        self.assertNotIn("on_hit", pod)
        self.assertNotIn("effect", trait("gray-ooze", "corrode_metal"))
        self.assertNotIn("effect", trait("gray-ooze", "amorphous"))
        self.assertNotIn("effect", trait("gray-ooze", "false_appearance"))
        self.assertNotIn("engulf", {a["id"] for a in ooze["actions"]})
        self.assertNotIn("transparent", {t["id"] for t in ooze["traits"]})
        gnome = load("deep-gnome")
        self.assertEqual(gnome["tags"], ["gnome"])
        self.assertEqual(gnome["senses"]["darkvision"], 120)
        self.assertEqual([e["item"] for e in gnome["equipment"]], ["srd51.item.chain_shirt", "srd51.item.war_pick"])
        self.assertNotIn("spellcasting", gnome)
        self.assertNotIn("effect", trait("deep-gnome", "stone_camouflage"))
        self.assertNotIn("effect", trait("deep-gnome", "innate_spellcasting"))
        self.assertEqual(trait("deep-gnome", "gnome_cunning")["effect"],
                         {"kind": "save_advantage", "magical": True, "abilities": ["int", "wis", "cha"]})
        self.assertEqual(act("deep-gnome", "war_pick")["weapon"], "srd51.item.war_pick")
        dart = act("deep-gnome", "poisoned_dart")
        self.assertEqual(dart["natural"], {"dice": "1d4", "ability": "dex"})
        self.assertEqual(dart["range"], [30, 120])
        self.assertNotIn("weapon", dart)
        self.assertEqual(dart["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 12},
                                           "apply": [{"condition": "poisoned", "duration": {"kind": "rounds", "n": 10},
                                                      "repeat_save": "end_of_turn"}]}])

    def test_cr1_batch_h(self):
        # CR 1 batch H. Green attacks are data. Luring Song, Fey Charm, Enlarge, and Invisibility stay
        # description-only specials. Giant octopus Ink Cloud is create_zone (§86).
        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def plain_special(action):
            self.assertEqual(action["kind"], "special")
            self.assertEqual(set(action), {"id", "name", "kind", "description"})

        harpy = load("harpy")
        self.assertEqual(harpy["speed"], {"walk": 20, "fly": 40})
        opts = {o["id"]: o["attacks"] for t in harpy["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                for o in t["effect"]["options"]}
        self.assertEqual(opts, {"claws_club": ["claws", "club"]})
        self.assertEqual(act("harpy", "claws")["natural"], {"dice": "2d4", "ability": "str"})
        self.assertEqual(act("harpy", "claws")["ability"], "str")
        self.assertEqual(act("harpy", "club")["weapon"], "srd51.item.club")
        self.assertEqual(act("harpy", "club")["damage"], [{"dice": "1d4+1", "type": "bludgeoning"}])
        plain_special(act("harpy", "luring_song"))
        self.assertNotIn("save_effect", {a["kind"] for a in harpy["actions"]})

        dryad = load("dryad")
        self.assertEqual(dryad["armor_class"]["value"], 11)
        self.assertNotIn("natural_armor", dryad)
        self.assertEqual(act("dryad", "club")["weapon"], "srd51.item.club")
        self.assertEqual(act("dryad", "club")["ability"], "str")
        self.assertEqual((act("dryad", "club")["to_hit"], act("dryad", "club")["damage"]),
                         (2, [{"dice": "1d4", "type": "bludgeoning"}]))
        self.assertNotIn("spellcasting", dryad)
        self.assertNotIn("effect", trait("dryad", "innate_spellcasting"))
        self.assertNotIn("effect", trait("dryad", "speak_with_beasts_and_plants"))
        self.assertNotIn("effect", trait("dryad", "tree_stride"))
        self.assertEqual(trait("dryad", "magic_resistance")["effect"], {"kind": "save_advantage", "magical": True})
        plain_special(act("dryad", "fey_charm"))
        self.assertNotIn("save_effect", {a["kind"] for a in dryad["actions"]})

        due = load("duergar")
        self.assertEqual(due["tags"], ["dwarf"])
        self.assertEqual(due["senses"]["darkvision"], 120)
        self.assertEqual(due["damage_resistances"], ["poison"])
        self.assertEqual([e["item"] for e in due["equipment"]],
                         ["srd51.item.scale_mail", "srd51.item.shield", "srd51.item.war_pick", "srd51.item.javelin"])
        self.assertEqual(act("duergar", "war_pick")["damage"], [{"dice": "1d8+2", "type": "piercing"}])
        self.assertEqual(act("duergar", "javelin")["damage"], [{"dice": "1d6+2", "type": "piercing"}])
        self.assertEqual(act("duergar", "javelin_thrown")["use"], "thrown")
        self.assertEqual(act("duergar", "javelin_thrown")["range"], [30, 120])
        self.assertEqual(act("duergar", "javelin_thrown")["damage"], [{"dice": "1d6+2", "type": "piercing"}])
        for a in due["actions"]:
            for comp in a.get("damage") or []:
                self.assertNotIn(comp.get("dice", ""), ("2d8+2", "2d6+2"))
        self.assertNotIn("effect", trait("duergar", "duergar_resilience"))
        self.assertEqual(trait("duergar", "sunlight_sensitivity")["effect"], {"kind": "sunlight_sensitivity"})   # P0.3
        plain_special(act("duergar", "enlarge"))
        plain_special(act("duergar", "invisibility"))
        self.assertNotIn("spellcasting", due)

        spec = load("specter")
        self.assertEqual(spec["speed"], {"walk": 0, "fly": 50, "hover": True})
        self.assertEqual(spec["damage_resistances"], ["acid", "cold", "fire", "lightning", "thunder"])
        self.assertEqual(spec["damage_immunities"], ["necrotic", "poison"])
        self.assertEqual(spec["condition_immunities"],
                         ["charmed", "exhaustion", "grappled", "paralyzed", "petrified", "poisoned", "prone",
                          "restrained", "unconscious"])
        self.assertEqual(trait("specter", "damage_resistances_nonmagical")["effect"],
                         {"kind": "damage_mitigation", "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]}})
        self.assertNotIn("effect", trait("specter", "incorporeal_movement"))
        self.assertEqual(trait("specter", "sunlight_sensitivity")["effect"], {"kind": "sunlight_sensitivity"})   # P0.3
        drain = act("specter", "life_drain")
        self.assertEqual(drain["kind"], "melee_weapon_attack")
        self.assertEqual(drain["natural"], {"dice": "3d6", "ability": "dex", "damage_ability": "none"})
        self.assertEqual(drain["damage"], [{"dice": "3d6", "type": "necrotic"}])
        self.assertEqual(drain["drain"], {"max_hp": True, "save": {"ability": "con", "dc": 10}})
        self.assertNotIn("ethereal", {t["id"] for t in spec["traits"]} | {a["id"] for a in spec["actions"]})

        octo = load("giant-octopus")
        self.assertEqual(octo["speed"], {"walk": 10, "swim": 60})
        self.assertEqual(octo["skills"], {"perception": 4, "stealth": 5})
        tent = act("giant-octopus", "tentacles")
        self.assertEqual(tent["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((tent["to_hit"], tent["reach"]), (5, 15))
        self.assertEqual(tent["on_hit"], [{"kind": "grapple", "escape_dc": 16, "restrains": True, "exclusive": True}])
        self.assertNotIn("effect", trait("giant-octopus", "hold_breath"))
        self.assertNotIn("effect", trait("giant-octopus", "underwater_camouflage"))
        self.assertNotIn("effect", trait("giant-octopus", "water_breathing"))
        ink = act("giant-octopus", "ink_cloud")
        self.assertEqual(ink["kind"], "create_zone")
        self.assertEqual(ink["zone"], {
            "shape": "sphere", "size_ft": 20, "anchor": "point", "footprint_fixed": True,
            "flags": ["heavy_obscured"]})
        self.assertEqual(ink["duration_rounds"], 10)
        self.assertEqual(ink["usage"], {"kind": "per_rest", "uses": 1, "rest": "short"})
        self.assertTrue(ink["requires_water"])
        self.assertTrue(ink["then_bonus_dash"])
        self.assertNotIn("concentration", ink)
        self.assertIn("20-foot-radius", ink["description"])
        self.assertNotIn("Descriptive only", ink["description"])
        self.assertNotIn("save_effect", {a["kind"] for a in octo["actions"]})

        swarm = load("swarm-of-quippers")
        self.assertEqual((swarm["type"], swarm["tags"], swarm["speed"]),
                         ("beast", ["swarm"], {"walk": 0, "swim": 40}))
        self.assertEqual(swarm["damage_resistances"], ["bludgeoning", "piercing", "slashing"])
        self.assertEqual(swarm["condition_immunities"],
                         ["charmed", "frightened", "grappled", "paralyzed", "petrified", "prone", "restrained", "stunned"])
        bites = act("swarm-of-quippers", "bites")
        self.assertEqual(bites["natural"], {"dice": "4d6", "ability": "dex", "damage_ability": "none"})
        self.assertEqual((bites["to_hit"], bites["reach"], bites["half_hp_damage"]), (5, 0, "2d6"))
        self.assertEqual(bites["damage"], [{"dice": "4d6", "type": "piercing"}])
        self.assertEqual(trait("swarm-of-quippers", "blood_frenzy")["effect"], {"kind": "blood_frenzy"})   # §78
        self.assertNotIn("effect", trait("swarm-of-quippers", "swarm"))
        self.assertNotIn("effect", trait("swarm-of-quippers", "water_breathing"))

    def test_cr1_batch_g(self):
        # CR 1 batch G. Pounce is the panther claw shape (Str DC 13, the charge pair, prone-bound bonus bite).
        # Flyby is not on these SRD blocks, so it is not a trait. Giant eagle is the only Str/Dex tie (both +3).
        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        pounce_when = [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        pounce = [{"kind": "save_condition", "save": {"ability": "str", "dc": 13}, "apply": [{"condition": "prone"}],
                   "when": pounce_when},
                  {"kind": "bonus_attack", "attack_id": "bite", "if_target_prone": True, "when": pounce_when}]
        for idx, bite_dice, claw_dice in (("lion", "1d8", "1d6"), ("tiger", "1d10", "1d8")):
            self.assertEqual(act(idx, "bite")["natural"], {"dice": bite_dice, "ability": "str"})
            self.assertEqual(act(idx, "claw")["natural"], {"dice": claw_dice, "ability": "str"})
            self.assertEqual((act(idx, "bite")["to_hit"], act(idx, "claw")["to_hit"]), (5, 5))
            self.assertNotIn("ability", act(idx, "bite"))
            self.assertNotIn("ability", act(idx, "claw"))
            self.assertNotIn("on_hit", act(idx, "bite"))
            self.assertEqual(act(idx, "claw")["on_hit"], pounce)
            self.assertNotIn("effect", trait(idx, "pounce"))
            self.assertIn("bonus action", trait(idx, "pounce")["description"])
            self.assertNotIn("bonus_actions", load(idx))
            self.assertNotIn("target_requires_any", act(idx, "bite"))
            self.assertEqual(load(idx)["skills"], {"perception": 3, "stealth": 6})
        self.assertEqual(trait("tiger", "keen_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["smell"]})
        self.assertEqual(trait("lion", "keen_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["smell"]})
        self.assertEqual([t["effect"] for t in load("lion")["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["smell"]}, {"kind": "pack_tactics"}])
        self.assertNotIn("effect", trait("lion", "running_leap"))
        self.assertEqual(trait("lion", "running_leap")["leap"], {"long_ft": 25, "needs_run": True})
        self.assertNotIn("darkvision", load("lion")["senses"])
        self.assertNotIn("pack_tactics", {t["id"] for t in load("tiger")["traits"]})
        self.assertEqual(load("tiger")["senses"]["darkvision"], 60)
        self.assertNotIn("flyby", {t["id"] for t in load("lion")["traits"]})
        self.assertNotIn("flyby", {t["id"] for t in load("tiger")["traits"]})
        self.assertNotIn("flyby", {t["id"] for t in load("giant-vulture")["traits"]})
        self.assertEqual(trait("giant-vulture", "keen_sight_and_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["sight", "smell"]})
        self.assertNotIn("flyby", {t["id"] for t in load("hippogriff")["traits"]})
        self.assertEqual(trait("hippogriff", "keen_sight")["effect"],
                         {"kind": "keen_senses", "senses": ["sight"]})
        self.assertNotIn("flyby", {t["id"] for t in load("giant-eagle")["traits"]})
        self.assertEqual(trait("giant-eagle", "keen_sight")["effect"],
                         {"kind": "keen_senses", "senses": ["sight"]})
        self.assertEqual(load("giant-eagle")["speed"], {"walk": 10, "fly": 80})
        self.assertEqual(load("giant-eagle")["languages"],
                         ["Giant Eagle", "understands Common and Auran but can't speak"])
        self.assertEqual(act("giant-eagle", "beak")["ability"], "str")
        self.assertEqual(act("giant-eagle", "talons")["ability"], "str")
        self.assertEqual(act("giant-eagle", "beak")["natural"], {"dice": "1d6", "ability": "str"})
        self.assertEqual(act("giant-eagle", "talons")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(load("giant-vulture")["speed"], {"walk": 10, "fly": 60})
        self.assertEqual(load("giant-vulture")["languages"], ["understands Common but can't speak"])
        self.assertEqual(trait("giant-vulture", "pack_tactics")["effect"], {"kind": "pack_tactics"})
        self.assertNotIn("ability", act("giant-vulture", "beak"))
        self.assertNotIn("ability", act("giant-vulture", "talons"))
        self.assertEqual(act("giant-vulture", "beak")["damage"], [{"dice": "2d4+2", "type": "piercing"}])
        self.assertEqual(act("giant-vulture", "talons")["damage"], [{"dice": "2d6+2", "type": "slashing"}])
        self.assertEqual(load("hippogriff")["speed"], {"walk": 40, "fly": 60})
        self.assertEqual(load("hippogriff")["type"], "monstrosity")
        self.assertEqual(load("hippogriff")["skills"], {"perception": 5})
        self.assertEqual(load("hippogriff")["languages"], [])
        self.assertNotIn("ability", act("hippogriff", "beak"))
        self.assertNotIn("ability", act("hippogriff", "claws"))
        self.assertEqual(act("hippogriff", "beak")["natural"], {"dice": "1d10", "ability": "str"})
        self.assertEqual(act("hippogriff", "claws")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(len(trait("giant-eagle", "multiattack")["effect"]["options"]), 1)
        self.assertEqual(len(trait("giant-vulture", "multiattack")["effect"]["options"]), 1)
        self.assertEqual(len(trait("hippogriff", "multiattack")["effect"]["options"]), 1)

    def test_engulf_swallow_transparent(self):
        # Rules 7.2w (#189): Engulf (save_effect + contain engulf, Str DC 12 escape, Large or smaller), Transparent DC 15
        cube = load("gelatinous-cube")
        en = {a["id"]: a for a in cube["actions"]}["engulf"]
        self.assertEqual((en["kind"], en["save"], en["damage"], en["on_success"]),
                         ("save_effect", {"ability": "dex", "dc": 12}, [{"dice": "3d6", "type": "acid"}], "none"))
        self.assertEqual(en["apply"], [{"condition": "restrained", "escape": {"ability": "str", "dc": 12}, "max_size": "large",
                                        "contain": {"kind": "engulf", "damage": {"dice": "6d6", "type": "acid"}}}])
        self.assertEqual({t["id"]: t.get("effect") for t in cube["traits"]},
                         {"ooze_cube": None, "transparent": {"kind": "transparent", "dc": 15}})
        # Swallow is the bite's weapon-attack variant (§62). The bite still grapples (escape DC 13).
        toad = {a["id"]: a for a in load("giant-toad")["actions"]}
        self.assertEqual(toad["bite"]["on_hit"], [{"kind": "grapple", "escape_dc": 13, "restrains": True, "exclusive": True}])
        sw = toad["swallow"]
        self.assertEqual(sw["kind"], "melee_weapon_attack")
        self.assertEqual(sw["variant_of"], "bite")
        self.assertEqual(sw["target_requires_any"], ["grappled_by_self"])
        self.assertEqual(sw["target_max_size"], "medium")
        self.assertNotIn("to_hit", sw)
        self.assertNotIn("damage", sw)
        self.assertNotIn("apply", sw)
        self.assertEqual(sw["on_hit"], [{"kind": "swallow", "damage": {"dice": "3d6", "type": "acid"},
                                         "capacity": "one", "exit_ft": 5}])
        # Giant Frog: the same variant, Small or smaller, 5 (2d4) acid, bite grapple DC 11.
        frog = {a["id"]: a for a in load("giant-frog")["actions"]}
        self.assertEqual(frog["bite"]["on_hit"], [{"kind": "grapple", "escape_dc": 11, "restrains": True, "exclusive": True}])
        fr = frog["swallow"]
        self.assertEqual(fr["kind"], "melee_weapon_attack")
        self.assertEqual(fr["variant_of"], "bite")
        self.assertEqual(fr["target_requires_any"], ["grappled_by_self"])
        self.assertEqual(fr["target_max_size"], "small")
        self.assertNotIn("to_hit", fr)
        self.assertNotIn("damage", fr)
        self.assertNotIn("apply", fr)
        self.assertEqual(fr["on_hit"], [{"kind": "swallow", "damage": {"dice": "2d4", "type": "acid"},
                                         "capacity": "one", "exit_ft": 5}])

    def test_cr2_batch_j(self):
        # CR 2 batch J. Centaur Charge is pike on_hit only (extra 3d6 piercing after 30 ft; no prone, no melee
        # on_event). Minotaur Skeleton Charge is gore on_hit (extra 2d8 piercing, Str DC 14 prone); the 10 ft push
        # stays in the trait text. Ankheg Acid Spray is the wyrmling line. Mimic is now authored as a partial (mimic/doppelganger batch).
        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        cen = load("centaur")
        self.assertEqual(cen["speed"], {"walk": 50})
        self.assertEqual([e["item"] for e in cen["equipment"]], ["srd51.item.pike", "srd51.item.longbow"])
        self.assertEqual(cen["hands"], 2)
        self.assertNotIn("effect", trait("centaur", "charge"))
        self.assertNotIn("on_event", json.dumps(trait("centaur", "charge")))
        pike = act("centaur", "pike")
        self.assertEqual(pike["weapon"], "srd51.item.pike")
        self.assertEqual(pike["use"], "two_hands")
        self.assertEqual((pike["to_hit"], pike["reach"]), (6, 10))
        self.assertEqual(pike["damage"], [{"dice": "1d10+4", "type": "piercing"}])
        self.assertEqual(pike["on_hit"], [{"kind": "extra_damage", "damage": [{"dice": "3d6", "type": "piercing"}],
                                           "when": [{"kind": "moved_at_least_ft", "ft": 30}, {"kind": "charged_straight", "ft": 30}]}])
        self.assertNotIn("save_condition", json.dumps(pike))
        self.assertNotIn("prone", json.dumps(pike))
        self.assertNotIn("on_hit", act("centaur", "hooves"))
        self.assertEqual(act("centaur", "hooves")["natural"], {"dice": "2d6", "ability": "str"})
        bow = act("centaur", "longbow")
        self.assertEqual(bow["weapon"], "srd51.item.longbow")
        self.assertEqual((bow["to_hit"], bow["range"]), (4, [150, 600]))
        self.assertNotIn("natural", bow)

        gr = load("griffon")
        self.assertEqual(gr["speed"], {"walk": 30, "fly": 80})
        self.assertEqual(gr["skills"], {"perception": 5})
        self.assertEqual(gr["senses"]["darkvision"], 60)
        self.assertEqual(trait("griffon", "keen_sight")["effect"],
                         {"kind": "keen_senses", "senses": ["sight"]})
        self.assertEqual(act("griffon", "beak")["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(act("griffon", "claws")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertNotIn("ability", act("griffon", "beak"))
        self.assertNotIn("ability", act("griffon", "claws"))
        self.assertEqual(len(trait("griffon", "multiattack")["effect"]["options"]), 1)

        peg = load("pegasus")
        self.assertEqual((peg["type"], peg["speed"], peg["hands"]),
                         ("celestial", {"walk": 60, "fly": 90}, 0))
        self.assertEqual(peg["saving_throws"], {"dex": 4, "wis": 4, "cha": 3})
        self.assertEqual(peg["skills"], {"perception": 6})
        self.assertEqual(act("pegasus", "hooves")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertNotIn("traits", peg)
        self.assertNotIn("weapon", act("pegasus", "hooves"))

        ank = load("ankheg")
        self.assertEqual(ank["speed"], {"walk": 30, "burrow": 10})
        self.assertEqual(ank["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(ank["senses"]["darkvision"], 60)
        self.assertEqual(ank["senses"]["tremorsense"], 60)
        bite = act("ankheg", "bite")
        self.assertEqual(bite["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(bite["damage"], [{"dice": "2d6+3", "type": "slashing"}, {"dice": "1d6", "type": "acid"}])
        self.assertEqual(bite["on_hit"], [{"kind": "grapple", "escape_dc": 13, "exclusive": True, "max_size": "large"}])
        self.assertNotIn("restrains", bite["on_hit"][0])
        self.assertIn("advantage", bite["description"])
        self.assertIn("Large or smaller", bite["description"])
        spray = act("ankheg", "acid_spray")
        self.assertEqual(spray["kind"], "save_effect")
        self.assertEqual(spray["save"], {"ability": "dex", "dc": 13})
        self.assertEqual(spray["area"], {"shape": "line", "size_ft": 30, "width_ft": 5})
        self.assertEqual(spray["damage"], [{"dice": "3d6", "type": "acid"}])
        self.assertEqual((spray["on_success"], spray["usage"]), ("half", {"kind": "recharge", "min": 6}))
        self.assertIn("no creature grappled", spray["description"])
        self.assertNotIn("when", spray)
        self.assertIn("11 while prone", ank["armor_class"]["note"])

        snake = load("giant-constrictor-snake")
        self.assertEqual((snake["size"], snake["speed"], snake["hands"]),
                         ("huge", {"walk": 30, "swim": 30}, 0))
        self.assertEqual(snake["senses"]["blindsight"], 10)
        self.assertEqual(act("giant-constrictor-snake", "bite")["reach"], 10)
        self.assertNotIn("on_hit", act("giant-constrictor-snake", "bite"))
        con = act("giant-constrictor-snake", "constrict")
        self.assertEqual(con["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(con["on_hit"], [{"kind": "grapple", "escape_dc": 16, "restrains": True, "exclusive": True}])

        sk = load("minotaur-skeleton")
        self.assertEqual(sk["damage_vulnerabilities"], ["bludgeoning"])
        self.assertEqual(sk["damage_immunities"], ["poison"])
        self.assertEqual(sk["condition_immunities"], ["poisoned", "exhaustion"])
        self.assertEqual(sk["hands"], 2)
        self.assertEqual(sk["weapon_dice_multiplier"], 2)
        self.assertEqual([e["item"] for e in sk["equipment"]], ["srd51.item.greataxe"])
        axe = act("minotaur-skeleton", "greataxe")
        self.assertEqual(axe["weapon"], "srd51.item.greataxe")
        self.assertEqual(axe["use"], "two_hands")
        self.assertNotIn("natural", axe)
        self.assertEqual(axe["damage"], [{"dice": "2d12+4", "type": "slashing"}])
        self.assertNotIn("effect", trait("minotaur-skeleton", "charge"))
        self.assertIn("pushed up to 10 feet", trait("minotaur-skeleton", "charge")["description"])
        gore = act("minotaur-skeleton", "gore")
        self.assertEqual(gore["natural"], {"dice": "2d8", "ability": "str"})
        charge10 = [{"kind": "moved_at_least_ft", "ft": 10}, {"kind": "charged_straight", "ft": 10}]
        self.assertEqual(gore["on_hit"], [   # C-CHG §7.1.3: one Str save, pushed up to 10 ft and then knocked prone
            {"kind": "extra_damage", "damage": [{"dice": "2d8", "type": "piercing"}], "when": charge10},
            {"kind": "forced_move", "save": {"ability": "str", "dc": 14}, "mode": "push", "feet": 10,
             "up_to": True, "then_prone": True, "when": charge10},
        ])
        self.assertNotIn("save_condition", json.dumps(gore))

    def test_cr2_batch_i(self):
        # CR 2 batch I. Polar bear is the brown-bear multiattack (printed +7 derives; Keen Smell is `keen_senses`;
        # Cave Bear is an alias, not a file). Giant boar and rhinoceros are the boar/goat trait-level Charge.
        # Giant elk is the elk ram on_hit (not a trait on_event, so hooves do not charge). Saber-toothed tiger
        # is the tiger claw Pounce; printed damage +5 is a damage_override over Str 18. Hunter shark is the
        # quipper Blood Frenzy (blood_frenzy, §78) with reef-shark swim-only speed and no Pack Tactics.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        when = [{"kind": "weapon", "is": "melee"}, {"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        moved = [{"kind": "moved_at_least_ft", "ft": 20}]
        charge_moved = moved + [{"kind": "charged_straight", "ft": 20}]   # C-CHG §74: the giant elk ram; Pounce keeps `moved`

        bear = load("polar-bear")
        self.assertEqual(bear["speed"], {"walk": 40, "swim": 30})
        self.assertEqual(bear["skills"], {"perception": 3})
        self.assertEqual(bear["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual((act("polar-bear", "bite")["to_hit"], act("polar-bear", "claws")["to_hit"]), (7, 7))
        self.assertEqual(act("polar-bear", "bite")["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(act("polar-bear", "claws")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(act("polar-bear", "bite")["damage"], [{"dice": "1d8+5", "type": "piercing"}])
        self.assertEqual(act("polar-bear", "claws")["damage"], [{"dice": "2d6+5", "type": "slashing"}])
        self.assertNotIn("attack_bonus", act("polar-bear", "bite"))
        self.assertNotIn("attack_bonus", act("polar-bear", "claws"))
        self.assertEqual(trait("polar-bear", "keen_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["smell"]})
        self.assertEqual([t["id"] for t in bear["traits"] if "effect" in t], ["multiattack", "keen_smell"])
        self.assertFalse((PACK / "monsters" / "cave_bear.json").exists())

        boar = trait("giant-boar", "charge")["effect"]
        self.assertEqual((boar["kind"], boar["on"], boar["limit"], boar["when"]), ("on_event", "hit", "once_per_turn", when))
        self.assertEqual(boar["effects"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d6", "type": "slashing"}]},
            {"kind": "save_condition", "save": {"ability": "str", "dc": 13}, "apply": [{"condition": "prone"}]}])
        rel = trait("giant-boar", "relentless")["effect"]
        self.assertEqual((rel["on"], rel["when"]), ("drop_to_zero", [{"kind": "damage_at_most", "amount": 10}]))
        self.assertEqual((rel["usage"], rel["effects"]),
                         ({"kind": "per_rest", "uses": 1, "rest": "short"}, [{"kind": "set_hp", "value": 1}]))
        self.assertIn("Recharges", trait("giant-boar", "relentless")["name"])
        self.assertEqual(act("giant-boar", "tusk")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((act("giant-boar", "tusk")["to_hit"], act("giant-boar", "tusk")["damage"]),
                         (5, [{"dice": "2d6+3", "type": "slashing"}]))
        self.assertEqual(load("giant-boar")["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(load("giant-boar")["speed"], {"walk": 40})

        self.assertNotIn("effect", trait("giant-elk", "charge"))
        ram = act("giant-elk", "ram")
        self.assertEqual(ram["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((ram["to_hit"], ram["reach"]), (6, 10))
        self.assertEqual(ram["on_hit"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d6", "type": "bludgeoning"}], "when": charge_moved},
            {"kind": "save_condition", "save": {"ability": "str", "dc": 14}, "apply": [{"condition": "prone"}], "when": charge_moved}])
        hooves = act("giant-elk", "hooves")
        self.assertEqual(hooves["natural"], {"dice": "4d8", "ability": "str"})
        self.assertEqual((hooves["to_hit"], hooves["reach"]), (6, 5))
        self.assertNotIn("on_hit", hooves)
        self.assertEqual(hooves["target_requires_any"], ["prone"])
        self.assertIn("one prone creature", hooves["description"])
        self.assertEqual(load("giant-elk")["speed"], {"walk": 60})
        self.assertEqual(load("giant-elk")["skills"], {"perception": 4})
        self.assertEqual(load("giant-elk")["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(load("giant-elk")["languages"],
                         ["Giant Elk", "understands Common, Elvish, and Sylvan but can't speak"])

        rhino = trait("rhinoceros", "charge")["effect"]
        self.assertEqual((rhino["kind"], rhino["on"], rhino["limit"], rhino["when"]), ("on_event", "hit", "once_per_turn", when))
        self.assertEqual(rhino["effects"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d8", "type": "bludgeoning"}]},
            {"kind": "save_condition", "save": {"ability": "str", "dc": 15}, "apply": [{"condition": "prone"}]}])
        self.assertEqual(act("rhinoceros", "gore")["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual((act("rhinoceros", "gore")["to_hit"], act("rhinoceros", "gore")["damage"]),
                         (7, [{"dice": "2d8+5", "type": "bludgeoning"}]))
        self.assertEqual(load("rhinoceros")["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(load("rhinoceros")["armor_class"], {"value": 11, "note": "natural armor"})

        pounce = [{"kind": "save_condition", "save": {"ability": "str", "dc": 14}, "apply": [{"condition": "prone"}],
                   "when": charge_moved},
                  {"kind": "bonus_attack", "attack_id": "bite", "if_target_prone": True, "when": charge_moved}]
        tiger = load("saber-toothed-tiger")
        self.assertEqual(tiger["skills"], {"perception": 3, "stealth": 6})
        self.assertNotIn("darkvision", tiger["senses"])
        self.assertNotIn("natural_armor", tiger)
        self.assertEqual(act("saber-toothed-tiger", "bite")["natural"], {"dice": "1d10", "ability": "str"})
        self.assertEqual(act("saber-toothed-tiger", "claw")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((act("saber-toothed-tiger", "bite")["to_hit"], act("saber-toothed-tiger", "claw")["to_hit"]), (6, 6))
        self.assertNotIn("attack_bonus", act("saber-toothed-tiger", "bite"))
        self.assertNotIn("attack_bonus", act("saber-toothed-tiger", "claw"))
        self.assertEqual(act("saber-toothed-tiger", "bite")["damage_override"]["dice"], "1d10+5")
        self.assertEqual(act("saber-toothed-tiger", "claw")["damage_override"]["dice"], "2d6+5")
        self.assertEqual(act("saber-toothed-tiger", "bite")["damage"], [{"dice": "1d10+5", "type": "piercing"}])
        self.assertEqual(act("saber-toothed-tiger", "claw")["damage"], [{"dice": "2d6+5", "type": "slashing"}])
        self.assertNotIn("on_hit", act("saber-toothed-tiger", "bite"))
        self.assertEqual(act("saber-toothed-tiger", "claw")["on_hit"], pounce)
        self.assertNotIn("effect", trait("saber-toothed-tiger", "pounce"))
        self.assertEqual(trait("saber-toothed-tiger", "keen_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["smell"]})
        self.assertIn("bonus action", trait("saber-toothed-tiger", "pounce")["description"])
        self.assertNotIn("bonus_actions", tiger)
        self.assertNotIn("target_requires_any", act("saber-toothed-tiger", "bite"))
        self.assertNotIn("pack_tactics", {t["id"] for t in tiger["traits"]})

        shark = load("hunter-shark")
        self.assertEqual(shark["speed"], {"walk": 0, "swim": 40})
        self.assertEqual(shark["senses"]["blindsight"], 30)   # SRD 5.1 print p.382; a6212be lists darkvision
        self.assertEqual(shark["skills"], {"perception": 2})
        self.assertEqual(shark["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(act("hunter-shark", "bite")["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual((act("hunter-shark", "bite")["to_hit"], act("hunter-shark", "bite")["damage"]),
                         (6, [{"dice": "2d8+4", "type": "piercing"}]))
        self.assertEqual(trait("hunter-shark", "blood_frenzy")["effect"], {"kind": "blood_frenzy"})   # §78
        self.assertNotIn("effect", trait("hunter-shark", "water_breathing"))
        self.assertNotIn("pack_tactics", {t["id"] for t in shark["traits"]})

    def test_cr2_batch_k(self):
        # CR 2 batch K. Druid spellcasting lists only pack-present spells; the trait text keeps the four
        # missing names, and barkskin / shillelagh stay off the numbers (as dryad). Priest Divine Eminence
        # is text only. Merrow's harpoon is natural (no item) and the pull stays text. Wererat is the
        # humanoid form; shapechange, bite and the curse stay text. Sea hag is parked. Mimic is now authored as a partial (mimic/doppelganger batch).

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        druid = load("druid")
        self.assertEqual(druid["armor_class"], {"value": 11})
        self.assertNotIn("natural_armor", druid)
        self.assertEqual(druid["skills"], {"medicine": 4, "nature": 3, "perception": 4})
        self.assertEqual(druid["spellcasting"]["ability"], "wis")
        self.assertEqual(druid["spellcasting"]["caster_level"], 4)
        self.assertEqual(druid["spellcasting"]["slots"], {"1": 4, "2": 3})
        self.assertEqual((druid["spellcasting"]["dc"], druid["spellcasting"]["attack_bonus"]), (12, 4))
        self.assertEqual(druid["spellcasting"]["spells"], [
            "srd51.spell.produce_flame", "srd51.spell.shillelagh", "srd51.spell.entangle",
            "srd51.spell.thunderwave", "srd51.spell.barkskin"])
        spell_text = trait("druid", "spellcasting")["description"]
        for missing in ("druidcraft", "longstrider", "speak with animals", "animal messenger"):
            self.assertIn(missing, spell_text)
        self.assertNotIn("effect", trait("druid", "spellcasting"))
        self.assertNotIn("srd51.spell.druidcraft", json.dumps(druid))
        staff = act("druid", "quarterstaff")
        staff2 = act("druid", "quarterstaff_two_handed")
        self.assertEqual(staff["weapon"], "srd51.item.quarterstaff")
        self.assertEqual(staff2["use"], "two_hands")
        self.assertEqual((staff["to_hit"], staff["damage"]), (2, [{"dice": "1d6", "type": "bludgeoning"}]))
        self.assertEqual((staff2["to_hit"], staff2["damage"]), (2, [{"dice": "1d8", "type": "bludgeoning"}]))
        self.assertIn("shillelagh", staff["description"])
        self.assertNotIn("1d8+2", json.dumps(staff["damage"]))
        self.assertFalse((PACK / "spells" / "druidcraft.json").exists())

        priest = load("priest")
        self.assertEqual(priest["armor_class"], {"value": 13, "note": "chain shirt"})
        self.assertEqual(priest["speed"], {"walk": 25})
        self.assertEqual([e["item"] for e in priest["equipment"]], ["srd51.item.chain_shirt", "srd51.item.mace"])
        self.assertEqual(priest["skills"], {"medicine": 7, "persuasion": 3, "religion": 4})
        self.assertEqual(priest["spellcasting"]["caster_level"], 5)
        self.assertEqual(priest["spellcasting"]["slots"], {"1": 4, "2": 3, "3": 2})
        self.assertEqual((priest["spellcasting"]["dc"], priest["spellcasting"]["attack_bonus"]), (13, 5))
        self.assertEqual(priest["spellcasting"]["spells"], [
            "srd51.spell.light", "srd51.spell.sacred_flame", "srd51.spell.thaumaturgy",
            "srd51.spell.cure_wounds", "srd51.spell.guiding_bolt", "srd51.spell.sanctuary",
            "srd51.spell.lesser_restoration", "srd51.spell.spiritual_weapon",
            "srd51.spell.dispel_magic", "srd51.spell.spirit_guardians"])
        self.assertNotIn("effect", trait("priest", "divine_eminence"))
        self.assertNotIn("bonus_actions", priest)
        self.assertIn("spell slot", trait("priest", "divine_eminence")["description"])
        mace = act("priest", "mace")
        self.assertEqual(mace["weapon"], "srd51.item.mace")
        self.assertEqual(mace["ability"], "str")
        self.assertEqual((mace["to_hit"], mace["damage"]), (2, [{"dice": "1d6", "type": "bludgeoning"}]))

        merrow = load("merrow")
        self.assertEqual((merrow["size"], merrow["type"], merrow["hands"]), ("large", "monstrosity", 0))
        self.assertEqual(merrow["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(merrow["speed"], {"walk": 10, "swim": 40})
        self.assertEqual(merrow["senses"]["darkvision"], 60)
        self.assertNotIn("effect", trait("merrow", "amphibious"))
        self.assertEqual(opts("merrow"), {
            "bite_claws": ["bite", "claws"],
            "bite_harpoon": ["bite", "harpoon"],
            "bite_harpoon_thrown": ["bite", "harpoon_thrown"],
        })
        self.assertEqual(act("merrow", "bite")["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(act("merrow", "claws")["natural"], {"dice": "2d4", "ability": "str"})
        self.assertEqual(act("merrow", "harpoon")["natural"], {"dice": "2d6", "ability": "str"})
        thrown = act("merrow", "harpoon_thrown")
        self.assertEqual(thrown["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(thrown["range"], [20, 60])
        self.assertNotIn("weapon", thrown)
        self.assertNotIn("use", thrown)
        self.assertIn("pulled up to 20 feet", thrown["description"])
        self.assertNotIn("forced_move", json.dumps(merrow))
        self.assertFalse((PACK / "items" / "harpoon.json").exists())

        rat = load("wererat")
        self.assertIs(rat["shapechanger"], True)
        self.assertEqual((rat["armor_class"]["value"], rat["speed"]), (12, {"walk": 30}))
        self.assertEqual(rat["skills"], {"perception": 2, "stealth": 4})
        self.assertNotIn("darkvision", rat["senses"])
        self.assertNotIn("damage_immunities", rat)
        self.assertEqual(trait("wererat", "damage_immunities_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "immunities": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertEqual(trait("wererat", "shapechanger")["effect"]["kind"], "shapechanger")
        self.assertEqual(opts("wererat"), {
            "shortsword_x2": ["shortsword", "shortsword"],
            "hand_crossbow_x2": ["hand_crossbow", "hand_crossbow"],
            "shortsword_hand_crossbow": ["shortsword", "hand_crossbow"],
            "hand_crossbow_shortsword": ["hand_crossbow", "shortsword"],
            "shortsword_bite": ["shortsword", "bite"],
            "bite_shortsword": ["bite", "shortsword"],
            "hand_crossbow_bite": ["hand_crossbow", "bite"],
            "bite_hand_crossbow": ["bite", "hand_crossbow"],
        })
        bite = act("wererat", "bite")
        self.assertEqual(bite["kind"], "melee_weapon_attack")
        self.assertEqual(bite["natural"], {"dice": "1d4", "ability": "dex"})
        self.assertEqual((bite["to_hit"], bite["damage"]), (4, [{"dice": "1d4+2", "type": "piercing"}]))
        self.assertIn("lycanthropy", bite["description"])
        self.assertNotIn("save", bite)
        sword = act("wererat", "shortsword")
        bow = act("wererat", "hand_crossbow")
        self.assertEqual(sword["weapon"], "srd51.item.shortsword")
        self.assertEqual(bow["weapon"], "srd51.item.crossbow_hand")
        self.assertEqual((sword["to_hit"], sword["damage"]), (4, [{"dice": "1d6+2", "type": "piercing"}]))
        self.assertEqual((bow["to_hit"], bow["range"], bow["damage"]),
                         (4, [30, 120], [{"dice": "1d6+2", "type": "piercing"}]))

    def test_cr2_batch_l(self):
        # CR 2 batch L. Grick's multiattack is unconditional; the hit-gate stays text. Swarm poison
        # rides the same Bites as half_hp_damage. Blinding Spittle is a point sphere, recharge 5.
        # Will-o'-wisp's other actions stay text. Ochre Jelly Split is a trait, not a spawn.
        # Mimic and doppelganger are now authored as partials (mimic/doppelganger batch). Sea hag and green hag left when their stat blocks were authored.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        grick = load("grick")
        self.assertEqual(grick["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(grick["speed"], {"walk": 30, "climb": 30})
        self.assertNotIn("damage_resistances", grick)
        self.assertEqual(trait("grick", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertNotIn("effect", trait("grick", "stone_camouflage"))
        self.assertEqual(opts("grick"), {"tentacles_beak": ["tentacles", "beak"]})
        self.assertIn("If that attack hits, the grick can make one beak attack against the same target.",
                      trait("grick", "multiattack")["description"])
        self.assertNotIn("when", json.dumps(trait("grick", "multiattack")["effect"]))
        # Phase 2.2: the hit gate is a rules legality key (CONTENT_CONVENTIONS section 81)
        self.assertEqual(trait("grick", "multiattack")["effect"]["options"][0]["after_hit_same_target"], ["beak"])
        self.assertEqual(act("grick", "tentacles")["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(act("grick", "beak")["natural"], {"dice": "1d6", "ability": "str"})
        self.assertEqual((act("grick", "beak")["to_hit"], act("grick", "beak")["damage"]),
                         (4, [{"dice": "1d6+2", "type": "piercing"}]))

        snakes = load("swarm-of-poisonous-snakes")
        self.assertEqual((snakes["type"], snakes["tags"]), ("beast", ["swarm"]))
        self.assertEqual(snakes["speed"], {"walk": 30, "swim": 30})
        self.assertEqual(snakes["damage_resistances"], ["bludgeoning", "piercing", "slashing"])
        self.assertEqual(len(snakes["condition_immunities"]), 8)
        bites = act("swarm-of-poisonous-snakes", "bites")
        self.assertEqual(bites["natural"], {"dice": "2d6", "ability": "dex", "damage_ability": "none"})
        self.assertEqual(bites["reach"], 0)
        self.assertEqual(bites["half_hp_damage"], "1d6")
        self.assertEqual(bites["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 10},
            "damage": [{"dice": "4d6", "type": "poison"}],
            "on_success": "half",
        }])
        self.assertNotIn("zero_hp", bites["on_hit"][0])

        mouther = load("gibbering-mouther")
        self.assertEqual((mouther["type"], mouther["armor_class"]), ("aberration", {"value": 9}))
        self.assertEqual(mouther["speed"], {"walk": 10, "swim": 10})
        self.assertEqual(mouther["condition_immunities"], ["prone"])
        self.assertNotIn("effect", trait("gibbering-mouther", "aberrant_ground"))
        self.assertNotIn("effect", trait("gibbering-mouther", "gibbering"))
        self.assertNotIn("effect", trait("gibbering-mouther", "multiattack"))
        self.assertIn("Blinding Spittle", trait("gibbering-mouther", "multiattack")["description"])
        mb = act("gibbering-mouther", "bites")
        self.assertEqual(mb["natural"], {"dice": "5d6", "ability": "str"})
        self.assertEqual(mb["on_hit"][0]["apply"], [{"condition": "prone", "max_size": "medium"}])
        self.assertIn("absorbed", mb["description"])
        spit = act("gibbering-mouther", "blinding_spittle")
        self.assertEqual(spit["kind"], "save_effect")
        self.assertEqual(spit["origin"], "point")
        self.assertEqual(spit["range_ft"], 15)
        self.assertEqual(spit["area"], {"shape": "sphere", "size_ft": 5})
        self.assertEqual(spit["save"], {"ability": "dex", "dc": 13})
        self.assertEqual(spit["apply"], [{
            "condition": "blinded",
            "duration": {"kind": "until_end_of_caster_next_turn"},
        }])
        self.assertEqual(spit["usage"], {"kind": "recharge", "min": 5})
        self.assertNotIn("cone", json.dumps(spit["area"]))

        wisp = load("will-o-wisp")
        self.assertEqual(wisp["speed"], {"walk": 0, "fly": 50, "hover": True})
        self.assertEqual(wisp["armor_class"], {"value": 19})
        self.assertEqual(wisp["damage_resistances"], ["acid", "cold", "fire", "necrotic", "thunder"])
        self.assertEqual(wisp["damage_immunities"], ["lightning", "poison"])
        self.assertEqual(trait("will-o-wisp", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        for tid in ("consume_life", "ephemeral", "incorporeal_movement", "variable_illumination"):
            self.assertNotIn("effect", trait("will-o-wisp", tid))
        self.assertNotIn("bonus_actions", wisp)
        self.assertNotIn("emits_light", wisp)
        shock = act("will-o-wisp", "shock")
        self.assertEqual(shock["kind"], "melee_weapon_attack")
        self.assertEqual(shock["natural"], {"dice": "2d8", "ability": "dex", "damage_ability": "none"})
        self.assertEqual(shock["attack_bonus"]["value"], 4)
        self.assertEqual((shock["to_hit"], shock["damage"]), (4, [{"dice": "2d8", "type": "lightning"}]))
        self.assertIn("Melee Spell Attack", shock["description"])
        self.assertEqual(act("will-o-wisp", "invisibility")["kind"], "special")
        self.assertNotIn("effect", act("will-o-wisp", "invisibility"))

        jelly = load("ochre-jelly")
        self.assertEqual((jelly["size"], jelly["type"]), ("large", "ooze"))
        self.assertEqual(jelly["damage_resistances"], ["acid"])
        self.assertEqual(jelly["damage_immunities"], ["lightning", "slashing"])
        self.assertEqual(jelly["condition_immunities"],
                         ["blinded", "charmed", "deafened", "exhaustion", "frightened", "prone"])
        self.assertEqual(jelly["senses"]["blindsight"], 60)
        self.assertNotIn("effect", trait("ochre-jelly", "amorphous"))
        self.assertNotIn("effect", trait("ochre-jelly", "spider_climb"))
        self.assertNotIn("effect", trait("ochre-jelly", "split"))
        self.assertIn("no creature-spawn", trait("ochre-jelly", "split")["description"])
        self.assertNotIn("reactions", jelly)
        pod = act("ochre-jelly", "pseudopod")
        self.assertEqual(pod["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(pod["damage"], [
            {"dice": "2d6+2", "type": "bludgeoning"},
            {"dice": "1d6", "type": "acid"},
        ])
    def test_cr3_batch_m(self):
        # CR 3 batch M. Giant scorpion is the giant-crab grapple (max_grapples 2, no restrain)
        # plus the scorpion / giant-spider poison rider (no zero_hp), with claw repeated in Multiattack.
        # Minotaur has no Multiattack: one greataxe or one gore. Charge copies the minotaur-skeleton
        # gore on_hit; the push stays text. Reckless is the berserker reckless_attack.
        # Hell hound and winter wolf breaths are the mephit cone with the wyrmling recharge (min 5).
        # Printed Perception is expertise (Wis mod + 2*PB), so it is not a PRINTED_SKILL_TOTALS entry
        # (unlike priest Religion). Mimic and doppelganger are now authored as partials (mimic/doppelganger batch). Sea hag and green hag left when their stat blocks were authored.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        moved = [{"kind": "moved_at_least_ft", "ft": 10}, {"kind": "charged_straight", "ft": 10}]   # C-CHG §74

        scorp = load("giant-scorpion")
        self.assertEqual((scorp["size"], scorp["type"], scorp["hands"]), ("large", "beast", 0))
        self.assertEqual(scorp["armor_class"]["value"], 15)
        self.assertEqual(scorp["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(scorp["hit_points"], {"average": 52, "formula": "7d10+14"})
        self.assertEqual(scorp["speed"], {"walk": 40})
        self.assertEqual(scorp["senses"], {"blindsight": 60, "passive_perception": 9})
        self.assertNotIn("skills", scorp)
        self.assertEqual(opts("giant-scorpion"), {"claws_sting": ["claw", "claw", "sting"]})
        claw = act("giant-scorpion", "claw")
        self.assertEqual(claw["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual((claw["to_hit"], claw["damage"]), (4, [{"dice": "1d8+2", "type": "bludgeoning"}]))
        self.assertEqual(claw["on_hit"], [{"kind": "grapple", "escape_dc": 12, "max_grapples": 2}])
        self.assertNotIn("restrains", claw["on_hit"][0])
        self.assertNotIn("attack_bonus", claw)
        sting = act("giant-scorpion", "sting")
        self.assertEqual(sting["natural"], {"dice": "1d10", "ability": "str"})
        self.assertEqual((sting["to_hit"], sting["damage"]), (4, [{"dice": "1d10+2", "type": "piercing"}]))
        self.assertEqual(sting["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 12},
            "damage": [{"dice": "4d10", "type": "poison"}],
            "on_success": "half",
        }])
        self.assertNotIn("zero_hp", sting["on_hit"][0])

        mino = load("minotaur")
        self.assertEqual((mino["size"], mino["type"]), ("large", "monstrosity"))
        self.assertEqual(mino["armor_class"]["value"], 14)
        self.assertEqual(mino["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(mino["hit_points"], {"average": 76, "formula": "9d10+27"})
        self.assertEqual(mino["skills"], {"perception": 7})
        self.assertEqual(mino["senses"], {"darkvision": 60, "passive_perception": 17})
        self.assertNotIn("passive_perception_reason", mino)
        self.assertEqual(mino["hands"], 2)
        self.assertEqual(mino["weapon_dice_multiplier"], 2)
        self.assertEqual([e["item"] for e in mino["equipment"]], ["srd51.item.greataxe"])
        self.assertNotIn("multiattack", {t["id"] for t in mino["traits"]})
        self.assertEqual([a["id"] for a in mino["actions"]], ["greataxe", "gore"])
        self.assertEqual([t["effect"] for t in mino["traits"] if "effect" in t], [{"kind": "reckless_attack"}])
        self.assertNotIn("effect", trait("minotaur", "charge"))
        self.assertNotIn("effect", trait("minotaur", "labyrinthine_recall"))
        self.assertIn("straight toward", trait("minotaur", "charge")["description"])
        self.assertIn("pushed up to 10 ft.", trait("minotaur", "charge")["description"])
        axe = act("minotaur", "greataxe")
        self.assertEqual(axe["weapon"], "srd51.item.greataxe")
        self.assertEqual(axe["use"], "two_hands")
        self.assertNotIn("natural", axe)
        self.assertEqual((axe["to_hit"], axe["damage"]), (6, [{"dice": "2d12+4", "type": "slashing"}]))
        self.assertNotIn("attack_bonus", axe)
        gore = act("minotaur", "gore")
        self.assertEqual(gore["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual((gore["to_hit"], gore["damage"]), (6, [{"dice": "2d8+4", "type": "piercing"}]))
        self.assertEqual(gore["on_hit"], act("minotaur-skeleton", "gore")["on_hit"])
        self.assertEqual(gore["on_hit"], [
            {"kind": "extra_damage", "damage": [{"dice": "2d8", "type": "piercing"}], "when": moved},
            {"kind": "forced_move", "save": {"ability": "str", "dc": 14}, "mode": "push", "feet": 10,
             "up_to": True, "then_prone": True, "when": moved},
        ])
        self.assertNotIn("save_condition", json.dumps(gore))

        hound = load("hell-hound")
        self.assertEqual((hound["size"], hound["type"]), ("medium", "fiend"))
        self.assertEqual(hound["armor_class"]["value"], 15)
        self.assertEqual(hound["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(hound["hit_points"], {"average": 45, "formula": "7d8+14"})
        self.assertEqual(hound["speed"], {"walk": 50})
        self.assertEqual(hound["skills"], {"perception": 5})
        self.assertEqual(hound["damage_immunities"], ["fire"])
        self.assertEqual(hound["senses"], {"darkvision": 60, "passive_perception": 15})
        self.assertNotIn("passive_perception_reason", hound)
        self.assertEqual(trait("hell-hound", "keen_hearing_and_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["hearing", "smell"]})
        self.assertEqual([t["effect"] for t in hound["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["hearing", "smell"]}, {"kind": "pack_tactics"}])
        bite = act("hell-hound", "bite")
        self.assertEqual(bite["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual((bite["to_hit"], bite["damage"]), (5, [
            {"dice": "1d8+3", "type": "piercing"},
            {"dice": "2d6", "type": "fire"},
        ]))
        self.assertNotIn("attack_bonus", bite)
        self.assertNotIn("on_hit", bite)
        breath = act("hell-hound", "fire_breath")
        self.assertEqual((breath["kind"], breath["origin"]), ("save_effect", "self"))
        self.assertEqual(breath["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(breath["save"], {"ability": "dex", "dc": 12})
        self.assertEqual(breath["damage"], [{"dice": "6d6", "type": "fire"}])
        self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))

        wolf = load("winter-wolf")
        self.assertEqual((wolf["size"], wolf["type"]), ("large", "monstrosity"))
        self.assertEqual(wolf["armor_class"]["value"], 13)
        self.assertEqual(wolf["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(wolf["hit_points"], {"average": 75, "formula": "10d10+20"})
        self.assertEqual(wolf["speed"], {"walk": 50})
        self.assertEqual(wolf["skills"], {"perception": 5, "stealth": 3})
        self.assertEqual(wolf["damage_immunities"], ["cold"])
        self.assertEqual(wolf["senses"], {"passive_perception": 15})
        self.assertNotIn("darkvision", wolf["senses"])
        self.assertNotIn("passive_perception_reason", wolf)
        self.assertEqual(trait("winter-wolf", "keen_hearing_and_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["hearing", "smell"]})
        self.assertNotIn("effect", trait("winter-wolf", "snow_camouflage"))
        self.assertEqual([t["effect"] for t in wolf["traits"] if "effect" in t],
                         [{"kind": "keen_senses", "senses": ["hearing", "smell"]}, {"kind": "pack_tactics"}])
        wb = act("winter-wolf", "bite")
        self.assertEqual(wb["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((wb["to_hit"], wb["damage"]), (6, [{"dice": "2d6+4", "type": "piercing"}]))
        self.assertEqual(wb["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "str", "dc": 14},
            "apply": [{"condition": "prone"}],
        }])
        cold = act("winter-wolf", "cold_breath")
        self.assertEqual((cold["kind"], cold["origin"]), ("save_effect", "self"))
        self.assertEqual(cold["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(cold["save"], {"ability": "dex", "dc": 12})
        self.assertEqual(cold["damage"], [{"dice": "4d8", "type": "cold"}])
        self.assertEqual((cold["on_success"], cold["usage"]), ("half", {"kind": "recharge", "min": 5}))

    def test_cr3_batch_n(self):
        # CR 3 batch N. Manticore is green: Tail Spike Regrowth's 24-spike count is text only.
        # Werewolf is the humanoid form (wererat pattern). Phase spider Ethereal Jaunt is text only.
        # Mimic and doppelganger are now authored as partials (mimic/doppelganger batch). Sea hag and green hag left when their stat blocks were authored.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        manticore = load("manticore")
        self.assertEqual((manticore["size"], manticore["type"], manticore["hands"]), ("large", "monstrosity", 0))
        self.assertEqual(manticore["alignment"], "lawful evil")
        self.assertEqual(manticore["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(manticore["armor_class"]["value"], 14)
        self.assertEqual(manticore["speed"], {"walk": 30, "fly": 50})
        self.assertNotIn("hover", manticore["speed"])
        self.assertEqual(manticore["senses"], {"darkvision": 60, "passive_perception": 11})
        self.assertEqual(manticore["languages"], [])
        self.assertNotIn("skills", manticore)
        self.assertNotIn("effect", trait("manticore", "tail_spike_regrowth"))
        self.assertIn("unlimited", trait("manticore", "tail_spike_regrowth")["description"])
        self.assertEqual(opts("manticore"), {
            "bite_claws": ["bite", "claw", "claw"],
            "tail_spikes": ["tail_spike", "tail_spike", "tail_spike"],
        })
        self.assertEqual(act("manticore", "bite")["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(act("manticore", "claw")["natural"], {"dice": "1d6", "ability": "str"})
        spike = act("manticore", "tail_spike")
        self.assertEqual(spike["kind"], "ranged_weapon_attack")
        self.assertEqual(spike["natural"], {"dice": "1d8", "ability": "dex"})
        self.assertEqual((spike["to_hit"], spike["range"], spike["damage"]),
                         (5, [100, 200], [{"dice": "1d8+3", "type": "piercing"}]))
        self.assertNotIn("weapon", spike)
        self.assertNotIn("usage", json.dumps(manticore))

        wolf = load("werewolf")
        self.assertIs(wolf["shapechanger"], True)
        self.assertEqual((wolf["size"], wolf["type"], wolf["tags"]), ("medium", "humanoid", ["human", "shapechanger"]))
        self.assertEqual(wolf["alignment"], "chaotic evil")
        self.assertEqual((wolf["armor_class"], wolf["hands"], wolf["speed"]), ({"value": 11}, 2, {"walk": 30}))
        self.assertNotIn("natural_armor", wolf)
        self.assertEqual(wolf["equipment"], [{"item": "srd51.item.spear", "equipped": True}])
        self.assertEqual(wolf["skills"], {"perception": 4})
        self.assertEqual(wolf["senses"], {"passive_perception": 14})
        self.assertNotIn("darkvision", wolf["senses"])
        self.assertEqual(wolf["languages"], ["Common"])
        self.assertNotIn("damage_immunities", wolf)
        self.assertEqual(trait("werewolf", "damage_immunities_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "immunities": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertEqual(trait("werewolf", "shapechanger")["effect"]["kind"], "shapechanger")
        self.assertIn("walk 40", trait("werewolf", "shapechanger")["description"])
        self.assertIn("AC 12", trait("werewolf", "shapechanger")["description"])
        self.assertNotIn("effect", trait("werewolf", "keen_hearing_and_smell"))
        self.assertEqual(trait("werewolf", "multiattack")["name"], "Multiattack (Humanoid or Hybrid Form Only)")
        self.assertEqual(trait("werewolf", "multiattack")["description"],
                         "The werewolf makes two attacks: one with its bite and one with its claws or spear.")
        self.assertEqual(opts("werewolf"), {
            "spear_x2": ["spear", "spear"],
            "spear_two_handed_x2": ["spear_two_handed", "spear_two_handed"],
            "spear_thrown_x2": ["spear_thrown", "spear_thrown"],
            "bite_claws": ["bite", "claws"],
            "claws_bite": ["claws", "bite"],
        })
        for sid in ("spear", "spear_two_handed", "spear_thrown"):
            self.assertTrue(act("werewolf", sid)["description"].startswith("Spear (Humanoid Form Only). "))
        self.assertNotIn("properties", act("werewolf", "spear"))
        bite = act("werewolf", "bite")
        self.assertEqual(bite["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual((bite["to_hit"], bite["damage"]), (4, [{"dice": "1d8+2", "type": "piercing"}]))
        self.assertIn("lycanthropy", bite["description"])
        self.assertNotIn("save", bite)
        claws = act("werewolf", "claws")
        self.assertEqual(claws["natural"], {"dice": "2d4", "ability": "str"})
        self.assertEqual((claws["to_hit"], claws["damage"]), (4, [{"dice": "2d4+2", "type": "slashing"}]))
        spear = act("werewolf", "spear")
        two = act("werewolf", "spear_two_handed")
        thrown = act("werewolf", "spear_thrown")
        self.assertEqual(spear["weapon"], "srd51.item.spear")
        self.assertEqual(spear["ability"], "str")
        self.assertEqual((spear["to_hit"], spear["damage"]), (4, [{"dice": "1d6+2", "type": "piercing"}]))
        self.assertEqual((two["use"], two["to_hit"], two["damage"]),
                         ("two_hands", 4, [{"dice": "1d8+2", "type": "piercing"}]))
        self.assertEqual((thrown["use"], thrown["range"], thrown["damage"]),
                         ("thrown", [20, 60], [{"dice": "1d6+2", "type": "piercing"}]))

        spider = load("phase-spider")
        self.assertEqual((spider["size"], spider["type"], spider["alignment"], spider["hands"]),
                         ("large", "monstrosity", "unaligned", 0))
        self.assertEqual(spider["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(spider["armor_class"]["value"], 13)
        self.assertEqual(spider["speed"], {"walk": 30, "climb": 30})
        self.assertEqual(spider["skills"], {"stealth": 6})
        self.assertNotIn("passive_perception_reason", spider)
        self.assertEqual(spider["senses"], {"darkvision": 60, "passive_perception": 10})
        self.assertEqual(spider["languages"], [])
        self.assertNotIn("effect", trait("phase-spider", "ethereal_jaunt"))
        self.assertIn("no Ethereal Plane", trait("phase-spider", "ethereal_jaunt")["description"])
        self.assertNotIn("effect", trait("phase-spider", "spider_climb"))
        self.assertNotIn("effect", trait("phase-spider", "web_walker"))
        self.assertNotIn("web_sense", {t["id"] for t in spider["traits"]})
        self.assertNotIn("bonus_actions", spider)
        self.assertEqual([a["id"] for a in spider["actions"]], ["bite"])
        bite = act("phase-spider", "bite")
        self.assertEqual(bite["natural"], {"dice": "1d10", "ability": "str"})
        self.assertEqual((bite["to_hit"], bite["damage"]), (4, [{"dice": "1d10+2", "type": "piercing"}]))
        self.assertIn("one creature", bite["description"])
        self.assertEqual(bite["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 11},
            "damage": [{"dice": "4d8", "type": "poison"}],
            "on_success": "half",
            "zero_hp": {
                "condition": "poisoned",
                "while": "paralyzed",
                "duration": {"kind": "rounds", "n": 600},
            },
        }])
    def test_cr4_batch_o(self):
        # CR 4 batch O. Black Pudding is an honest partial (ochre jelly / gray ooze): Split, Amorphous,
        # Spider Climb, Corrosive Form contact acid, and armor/weapon corrosion stay description only.
        # Deafened follows the SRD line; a6212be omits it. Elephant Stomp is description only.
        # Trampling Charge is the gore's on_hit (lion / elk), not any melee hit. Ettin weapons are naturals.
        # Chuul and ghost were new deferrals. Ghost left when the stat block was authored (test_ghost). The standing two stay deferred.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        pudding = load("black-pudding")
        self.assertEqual((pudding["size"], pudding["type"], pudding["alignment"], pudding["hands"]),
                         ("large", "ooze", "unaligned", 0))
        self.assertEqual(pudding["armor_class"], {"value": 7})
        self.assertNotIn("natural_armor", pudding)
        self.assertEqual(pudding["speed"], {"walk": 20, "climb": 20})
        self.assertEqual(pudding["damage_immunities"], ["acid", "cold", "lightning", "slashing"])
        self.assertNotIn("damage_resistances", pudding)
        self.assertEqual(pudding["senses"], {"blindsight": 60, "passive_perception": 8})
        self.assertIsInstance(pudding["senses"]["blindsight"], int)
        self.assertEqual(pudding["languages"], [])
        self.assertNotIn("reactions", pudding)
        for tid in ("amorphous", "corrosive_form", "spider_climb", "split"):
            self.assertNotIn("effect", trait("black-pudding", tid))
        self.assertIn("1d8", trait("black-pudding", "corrosive_form")["description"])
        self.assertIn("Descriptive only", trait("black-pudding", "corrosive_form")["description"])
        self.assertIn("no creature-spawn", trait("black-pudding", "split")["description"])
        self.assertEqual([a["id"] for a in pudding["actions"]], ["pseudopod"])
        pod = act("black-pudding", "pseudopod")
        self.assertEqual(pod["natural"], {"dice": "1d6", "ability": "str"})
        self.assertNotIn("attack_bonus", pod)
        self.assertEqual((pod["to_hit"], pod["damage"]), (5, [
            {"dice": "1d6+3", "type": "bludgeoning"},
            {"dice": "4d8", "type": "acid"},
        ]))
        self.assertIn("armor", pod["description"])
        self.assertIn("descriptive only", pod["description"])

        elephant = load("elephant")
        self.assertEqual((elephant["size"], elephant["type"], elephant["alignment"], elephant["hands"]),
                         ("huge", "beast", "unaligned", 0))
        self.assertEqual(elephant["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(elephant["armor_class"]["value"], 12)
        self.assertEqual(elephant["speed"], {"walk": 40})
        self.assertEqual(elephant["senses"], {"passive_perception": 10})
        self.assertEqual(elephant["languages"], [])
        self.assertNotIn("skills", elephant)
        self.assertNotIn("effect", trait("elephant", "trampling_charge"))
        charge = trait("elephant", "trampling_charge")["description"]
        self.assertIn("straight toward", charge)
        self.assertIn("gore", charge)
        self.assertIn("3d10 + 6", charge)
        self.assertNotIn("not an action", charge)
        self.assertNotIn("Descriptive only", charge)
        self.assertNotIn("extra_damage", json.dumps(elephant))
        self.assertEqual([a["id"] for a in elephant["actions"]], ["gore", "stomp"])
        gore = act("elephant", "gore")
        self.assertEqual(gore["natural"], {"dice": "3d8", "ability": "str"})
        self.assertEqual((gore["to_hit"], gore["damage"]), (8, [{"dice": "3d8+6", "type": "piercing"}]))
        self.assertNotIn("attack_bonus", gore)
        w20 = [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        self.assertEqual(gore["on_hit"], [
            {"kind": "save_condition", "save": {"ability": "str", "dc": 12}, "apply": [{"condition": "prone"}], "when": w20},
            {"kind": "bonus_attack", "attack_id": "stomp", "if_target_prone": True, "when": w20}])
        stomp = act("elephant", "stomp")
        self.assertEqual(stomp["target_requires_any"], ["prone"])
        self.assertEqual((stomp["to_hit"], stomp["reach"], stomp["damage"]),
                         (8, 5, [{"dice": "3d10+6", "type": "bludgeoning"}]))
        self.assertEqual([a["name"] for a in TABLE["elephant"]["attacks"]], ["Gore", "Stomp"])

        ettin = load("ettin")
        self.assertEqual((ettin["size"], ettin["type"], ettin["alignment"], ettin["hands"]),
                         ("large", "giant", "chaotic evil", 0))
        self.assertEqual(ettin["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(ettin["armor_class"]["value"], 12)
        self.assertEqual(ettin["speed"], {"walk": 40})
        self.assertEqual(ettin["skills"], {"perception": 4})
        self.assertNotIn("passive_perception_reason", ettin)
        self.assertEqual(ettin["senses"], {"darkvision": 60, "passive_perception": 14})
        self.assertEqual(ettin["languages"], ["Giant", "Orc"])
        self.assertNotIn("equipment", ettin)
        self.assertEqual(trait("ettin", "two_heads")["effect"], {
            "kind": "save_advantage",
            "save_vs_conditions": ["blinded", "charmed", "deafened", "frightened", "stunned", "unconscious"],
        })
        self.assertIn("Perception", trait("ettin", "two_heads")["description"])
        self.assertNotIn("effect", trait("ettin", "wakeful"))
        self.assertEqual(opts("ettin"), {"battleaxe_morningstar": ["battleaxe", "morningstar"]})
        axe = act("ettin", "battleaxe")
        star = act("ettin", "morningstar")
        self.assertEqual(axe["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(star["natural"], {"dice": "2d8", "ability": "str"})
        self.assertNotIn("weapon", axe)
        self.assertNotIn("weapon", star)
        self.assertEqual((axe["to_hit"], axe["damage"]), (7, [{"dice": "2d8+5", "type": "slashing"}]))
        self.assertEqual((star["to_hit"], star["damage"]), (7, [{"dice": "2d8+5", "type": "piercing"}]))

    def test_cr4_batch_p(self):
        # CR 4 batch P. Wereboar and weretiger are the humanoid forms (wererat / werewolf pattern).
        # Lamia intoxicating touch and innate spells are text only. Couatl Magic Weapons is live.
        # Succubus left when the stat block was authored (test_succubus). Mimic and doppelganger are now authored as partials (mimic/doppelganger batch). Sea hag and green hag left when their stat blocks were authored.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        boar = load("wereboar")
        self.assertIs(boar["shapechanger"], True)
        self.assertEqual((boar["size"], boar["type"], boar["tags"], boar["alignment"]),
                         ("medium", "humanoid", ["human", "shapechanger"], "neutral evil"))
        self.assertEqual((boar["armor_class"], boar["hands"], boar["speed"]), ({"value": 10}, 2, {"walk": 30}))
        self.assertNotIn("natural_armor", boar)
        self.assertEqual(boar["equipment"], [{"item": "srd51.item.maul", "equipped": True}])
        self.assertEqual(boar["hit_points"], {"average": 78, "formula": "12d8+24"})
        self.assertEqual(boar["skills"], {"perception": 2})
        self.assertEqual(boar["senses"], {"passive_perception": 12})
        self.assertNotIn("darkvision", boar["senses"])
        self.assertNotIn("damage_immunities", boar)
        self.assertEqual(trait("wereboar", "damage_immunities_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "immunities": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertEqual(trait("wereboar", "shapechanger")["effect"]["kind"], "shapechanger")
        self.assertIn("walk 40", trait("wereboar", "shapechanger")["description"])
        self.assertIn("AC 11", trait("wereboar", "shapechanger")["description"])
        self.assertNotIn("effect", trait("wereboar", "charge"))
        self.assertIn("15 feet", trait("wereboar", "charge")["description"])
        rel = trait("wereboar", "relentless")
        self.assertEqual(rel["name"], "Relentless (Recharges after a Short or Long Rest)")
        self.assertEqual(rel["effect"], {
            "kind": "on_event",
            "on": "drop_to_zero",
            "when": [{"kind": "damage_at_most", "amount": 14}],
            "usage": {"kind": "per_rest", "uses": 1, "rest": "short"},
            "effects": [{"kind": "set_hp", "value": 1}],
        })
        self.assertEqual(opts("wereboar"), {
            "maul_x2": ["maul", "maul"],
            "maul_tusks": ["maul", "tusks"],
            "tusks_maul": ["tusks", "maul"],
        })
        maul = act("wereboar", "maul")
        self.assertEqual((maul["weapon"], maul["use"], maul["to_hit"], maul["damage"]),
                         ("srd51.item.maul", "two_hands", 5, [{"dice": "2d6+3", "type": "bludgeoning"}]))
        tusks = act("wereboar", "tusks")
        self.assertEqual(tusks["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((tusks["to_hit"], tusks["damage"]), (5, [{"dice": "2d6+3", "type": "slashing"}]))
        self.assertIn("lycanthropy", tusks["description"])
        self.assertNotIn("save", tusks)
        self.assertEqual(tusks["on_hit"][0]["when"], [{"kind": "moved_at_least_ft", "ft": 15}])
        self.assertEqual(tusks["on_hit"][1]["save"], {"ability": "str", "dc": 13})

        tiger = load("weretiger")
        self.assertIs(tiger["shapechanger"], True)
        self.assertEqual((tiger["size"], tiger["type"], tiger["tags"], tiger["alignment"]),
                         ("medium", "humanoid", ["human", "shapechanger"], "neutral"))
        self.assertEqual((tiger["armor_class"], tiger["hands"], tiger["speed"]), ({"value": 12}, 2, {"walk": 30}))
        self.assertNotIn("natural_armor", tiger)
        self.assertEqual(tiger["equipment"], [
            {"item": "srd51.item.scimitar", "equipped": True},
            {"item": "srd51.item.longbow"},
        ])
        self.assertEqual(tiger["hit_points"], {"average": 120, "formula": "16d8+48"})
        self.assertEqual(tiger["skills"], {"perception": 5, "stealth": 4})
        self.assertEqual(tiger["senses"], {"darkvision": 60, "passive_perception": 15})
        self.assertNotIn("damage_immunities", tiger)
        self.assertEqual(trait("weretiger", "damage_immunities_nonmagical")["effect"]["immunities"],
                         {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]})
        self.assertEqual(trait("weretiger", "shapechanger")["effect"]["kind"], "shapechanger")
        self.assertIn("walk 40", trait("weretiger", "shapechanger")["description"])
        self.assertNotIn("effect", trait("weretiger", "keen_hearing_and_smell"))
        self.assertNotIn("effect", trait("weretiger", "pounce"))
        self.assertIn("DC 14", trait("weretiger", "pounce")["description"])
        self.assertIn("bonus-action bite", trait("weretiger", "pounce")["description"])
        self.assertEqual(opts("weretiger"), {
            "scimitar_x2": ["scimitar", "scimitar"],
            "longbow_x2": ["longbow", "longbow"],
            "claw_x2": ["claw", "claw"],
        })
        scimitar = act("weretiger", "scimitar")
        self.assertEqual((scimitar["weapon"], scimitar["ability"], scimitar["to_hit"], scimitar["damage"]),
                         ("srd51.item.scimitar", "str", 5, [{"dice": "1d6+3", "type": "slashing"}]))
        bow = act("weretiger", "longbow")
        self.assertEqual((bow["weapon"], bow["ability"], bow["to_hit"], bow["range"], bow["damage"]),
                         ("srd51.item.longbow", "dex", 4, [150, 600], [{"dice": "1d8+2", "type": "piercing"}]))
        tbite = act("weretiger", "bite")
        self.assertEqual(tbite["natural"], {"dice": "1d10", "ability": "str"})
        self.assertEqual((tbite["to_hit"], tbite["damage"]), (5, [{"dice": "1d10+3", "type": "piercing"}]))
        self.assertIn("lycanthropy", tbite["description"])
        self.assertNotIn("save", tbite)
        tclaw = act("weretiger", "claw")
        self.assertEqual(tclaw["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual((tclaw["to_hit"], tclaw["damage"]), (5, [{"dice": "1d8+3", "type": "slashing"}]))
        self.assertEqual(tclaw["on_hit"][0]["save"], {"ability": "str", "dc": 14})
        self.assertEqual(tclaw["on_hit"][0]["when"], [{"kind": "moved_at_least_ft", "ft": 15}])

        lamia = load("lamia")
        self.assertNotIn("shapechanger", lamia)
        self.assertEqual((lamia["size"], lamia["type"], lamia["alignment"], lamia["hands"]),
                         ("large", "monstrosity", "chaotic evil", 2))
        self.assertEqual(lamia["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(lamia["armor_class"]["value"], 13)
        self.assertEqual(lamia["hit_points"], {"average": 97, "formula": "13d10+26"})
        self.assertEqual(lamia["speed"], {"walk": 30})
        self.assertEqual(lamia["skills"], {"deception": 7, "insight": 4, "stealth": 3})
        self.assertEqual(lamia["senses"], {"darkvision": 60, "passive_perception": 12})
        self.assertEqual(lamia["languages"], ["Abyssal", "Common"])
        self.assertEqual(lamia["equipment"], [{"item": "srd51.item.dagger", "equipped": True}])
        self.assertNotIn("effect", trait("lamia", "innate_spellcasting"))
        self.assertNotIn("spellcasting", lamia)
        self.assertIn("geas", trait("lamia", "innate_spellcasting")["description"])
        self.assertEqual(opts("lamia"), {"claws_dagger": ["claws", "dagger"]})
        self.assertNotIn("intoxicating_touch", opts("lamia")["claws_dagger"])
        claws = act("lamia", "claws")
        self.assertEqual(claws["natural"], {"dice": "2d10", "ability": "str"})
        self.assertEqual((claws["to_hit"], claws["damage"]), (5, [{"dice": "2d10+3", "type": "slashing"}]))
        dagger = act("lamia", "dagger")
        self.assertEqual((dagger["weapon"], dagger["ability"], dagger["to_hit"], dagger["damage"]),
                         ("srd51.item.dagger", "str", 5, [{"dice": "1d4+3", "type": "piercing"}]))
        self.assertNotIn("use", dagger)
        touch = act("lamia", "intoxicating_touch")
        self.assertEqual(touch["kind"], "special")
        self.assertNotIn("effect", touch)
        self.assertIn("disadvantage on Wisdom", touch["description"])

        couatl = load("couatl")
        self.assertNotIn("shapechanger", couatl)
        self.assertEqual((couatl["size"], couatl["type"], couatl["alignment"], couatl["hands"]),
                         ("medium", "celestial", "lawful good", 0))
        self.assertEqual(couatl["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(couatl["armor_class"]["value"], 19)
        self.assertEqual(couatl["hit_points"], {"average": 97, "formula": "13d8+39"})
        self.assertEqual(couatl["speed"], {"walk": 30, "fly": 90})
        self.assertNotIn("hover", couatl["speed"])
        self.assertEqual(couatl["saving_throws"], {"con": 5, "wis": 7, "cha": 6})
        self.assertEqual(couatl["damage_resistances"], ["radiant"])
        self.assertEqual(couatl["damage_immunities"], ["psychic"])
        self.assertEqual(couatl["senses"], {"truesight": 120, "passive_perception": 15})
        self.assertEqual(couatl["languages"], ["all", "telepathy 120 ft."])
        self.assertNotIn("spellcasting", couatl)
        self.assertNotIn("effect", trait("couatl", "innate_spellcasting"))
        self.assertNotIn("effect", trait("couatl", "shielded_mind"))
        self.assertEqual(trait("couatl", "magic_weapons")["effect"], {"kind": "magic_weapons"})
        self.assertEqual(trait("couatl", "damage_immunities_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "immunities": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in couatl["traits"]))
        bite = act("couatl", "bite")
        self.assertEqual(bite["natural"], {"dice": "1d6", "ability": "dex"})
        self.assertEqual(bite["attack_bonus"]["value"], 8)
        self.assertEqual((bite["to_hit"], bite["damage"]), (8, [{"dice": "1d6+5", "type": "piercing"}]))
        self.assertEqual(bite["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 13},
            "apply": [{"condition": "poisoned", "duration": {"kind": "rounds", "n": 14400}}],
        }])
        self.assertIn("unconscious", bite["description"])
        constrict = act("couatl", "constrict")
        self.assertEqual(constrict["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(constrict["attack_bonus"]["value"], 6)
        self.assertEqual((constrict["to_hit"], constrict["reach"], constrict["damage"]),
                         (6, 10, [{"dice": "2d6+3", "type": "bludgeoning"}]))
        self.assertEqual(constrict["on_hit"], [{
            "kind": "grapple", "escape_dc": 15, "restrains": True, "exclusive": True,
        }])
        self.assertNotIn("max_size", constrict["on_hit"][0])
        self.assertIn("Medium or smaller", constrict["description"])
        self.assertNotIn("change_shape", [a["id"] for a in couatl["actions"]])
        shape = trait("couatl", "change_shape")
        self.assertEqual(shape["effect"], {
            "kind": "change_shape",
            "profile": "merge",
            "cost": "action",
            "select": {"types": ["humanoid", "beast"], "max_cr": "own"},
        })
        self.assertNotIn("forms", shape["effect"])
        self.assertIn("magically polymorphs", shape["description"])
        self.assertIn("shapechanger is not set", shape["description"])
        self.assertIn("D4(e)", shape["description"])
        self.assertNotIn("Descriptive only", shape["description"])

        for idx in ("succubus-incubus",):
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)

    def test_cr5_batch_q(self):
        # CR 5 batch Q. Triceratops follows elephant (Stomp description only). Giant crocodile
        # follows crocodile (bite grapple) plus a tail prone save; the not-grappled clause stays
        # in the text. Giant shark follows hunter shark (Blood Frenzy is blood_frenzy, §78; swim-only).
        # Bulette left this list (test_bulette). Otyugh left this list (test_otyugh). Troll left this list (test_troll_regen_content). The standing two stay deferred.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        tri = load("triceratops")
        self.assertEqual((tri["size"], tri["type"], tri["alignment"], tri["hands"]),
                         ("huge", "beast", "unaligned", 0))
        self.assertEqual(tri["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(tri["armor_class"]["value"], 13)
        self.assertEqual(tri["hit_points"], {"average": 95, "formula": "10d12+30"})
        self.assertEqual(tri["speed"], {"walk": 50})
        self.assertEqual(tri["abilities"], {"str": 22, "dex": 9, "con": 17, "int": 2, "wis": 11, "cha": 5})
        self.assertEqual(tri["senses"], {"passive_perception": 10})
        self.assertEqual(tri["languages"], [])
        self.assertEqual(tri["proficiency_bonus"], 3)
        self.assertNotIn("skills", tri)
        self.assertNotIn("effect", trait("triceratops", "trampling_charge"))
        charge = trait("triceratops", "trampling_charge")["description"]
        self.assertIn("DC 13", charge)
        self.assertIn("3d10 + 6", charge)
        self.assertNotIn("not an action", charge)
        self.assertNotIn("Descriptive only", charge)
        self.assertNotIn("extra_damage", json.dumps(tri))
        self.assertEqual([a["id"] for a in tri["actions"]], ["gore", "stomp"])
        gore = act("triceratops", "gore")
        self.assertEqual(gore["natural"], {"dice": "4d8", "ability": "str"})
        self.assertNotIn("attack_bonus", gore)
        self.assertEqual((gore["to_hit"], gore["damage"]), (9, [{"dice": "4d8+6", "type": "piercing"}]))
        w20 = [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        self.assertEqual(gore["on_hit"], [
            {"kind": "save_condition", "save": {"ability": "str", "dc": 13}, "apply": [{"condition": "prone"}], "when": w20},
            {"kind": "bonus_attack", "attack_id": "stomp", "if_target_prone": True, "when": w20}])
        self.assertEqual(act("triceratops", "stomp")["target_requires_any"], ["prone"])
        self.assertEqual((act("triceratops", "stomp")["to_hit"], act("triceratops", "stomp")["damage"]),
                         (9, [{"dice": "3d10+6", "type": "bludgeoning"}]))
        self.assertEqual([a["name"] for a in TABLE["triceratops"]["attacks"]], ["Gore", "Stomp"])

        croc = load("giant-crocodile")
        self.assertEqual((croc["size"], croc["type"], croc["alignment"], croc["hands"]),
                         ("huge", "beast", "unaligned", 0))
        self.assertEqual(croc["natural_armor"], {"base": 15, "dex": True})
        self.assertEqual(croc["armor_class"]["value"], 14)
        self.assertEqual(croc["hit_points"], {"average": 85, "formula": "9d12+27"})
        self.assertEqual(croc["speed"], {"walk": 30, "swim": 50})
        self.assertEqual(croc["abilities"], {"str": 21, "dex": 9, "con": 17, "int": 2, "wis": 10, "cha": 7})
        self.assertEqual(croc["skills"], {"stealth": 5})
        self.assertEqual(croc["senses"], {"passive_perception": 10})
        self.assertEqual(croc["languages"], [])
        self.assertEqual(croc["proficiency_bonus"], 3)
        self.assertNotIn("effect", trait("giant-crocodile", "hold_breath"))
        self.assertIn("30 minutes", trait("giant-crocodile", "hold_breath")["description"])
        self.assertEqual(opts("giant-crocodile"), {"bite_tail": ["bite", "tail"]})
        bite = act("giant-crocodile", "bite")
        tail = act("giant-crocodile", "tail")
        self.assertEqual(bite["natural"], {"dice": "3d10", "ability": "str"})
        self.assertEqual(tail["natural"], {"dice": "2d8", "ability": "str"})
        self.assertNotIn("attack_bonus", bite)
        self.assertNotIn("attack_bonus", tail)
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]),
                         (8, 5, [{"dice": "3d10+5", "type": "piercing"}]))
        self.assertEqual(bite["on_hit"], [{
            "kind": "grapple", "escape_dc": 16, "restrains": True, "exclusive": True,
        }])
        self.assertEqual((tail["to_hit"], tail["reach"], tail["damage"]),
                         (8, 10, [{"dice": "2d8+5", "type": "bludgeoning"}]))
        self.assertEqual(tail["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "str", "dc": 16},
            "apply": [{"condition": "prone"}],
        }])
        self.assertNotIn("target_requires_any", tail)
        self.assertIn("not grappled by the crocodile", tail["description"])

        shark = load("giant-shark")
        self.assertEqual((shark["size"], shark["type"], shark["alignment"], shark["hands"]),
                         ("huge", "beast", "unaligned", 0))
        self.assertEqual(shark["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(shark["armor_class"]["value"], 13)
        self.assertEqual(shark["hit_points"], {"average": 126, "formula": "11d12+55"})
        self.assertEqual(shark["speed"], {"walk": 0, "swim": 50})
        self.assertEqual(shark["abilities"], {"str": 23, "dex": 11, "con": 21, "int": 1, "wis": 10, "cha": 5})
        self.assertEqual(shark["skills"], {"perception": 3})
        self.assertEqual(shark["senses"], {"blindsight": 60, "passive_perception": 13})
        self.assertEqual(shark["languages"], [])
        self.assertEqual(shark["proficiency_bonus"], 3)
        self.assertEqual(trait("giant-shark", "blood_frenzy")["effect"], {"kind": "blood_frenzy"})   # §78
        self.assertNotIn("effect", trait("giant-shark", "water_breathing"))
        self.assertIn("doesn't have all its hit points", trait("giant-shark", "blood_frenzy")["description"])
        self.assertEqual([a["id"] for a in shark["actions"]], ["bite"])
        sbite = act("giant-shark", "bite")
        self.assertEqual(sbite["natural"], {"dice": "3d10", "ability": "str"})
        self.assertNotIn("attack_bonus", sbite)
        self.assertEqual((sbite["to_hit"], sbite["damage"]), (9, [{"dice": "3d10+6", "type": "piercing"}]))


    def test_cr5_batch_r(self):
        # CR 5 batch R. Earth, fire and salamander are honest partials. Xorn stays green.
        # Air elemental left this list (test_air_elemental). Water elemental left this list (test_water_elemental). The standing two stay deferred.
        # Xorn Claw is the printed 1d6 + 3 (a6212be), not 1d3.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        earth = load("earth-elemental")
        self.assertEqual((earth["size"], earth["type"], earth["alignment"], earth["hands"]),
                         ("large", "elemental", "neutral", 0))
        self.assertEqual(earth["natural_armor"], {"base": 18, "dex": True})
        self.assertEqual(earth["armor_class"]["value"], 17)
        self.assertEqual(earth["hit_points"], {"average": 126, "formula": "12d10+60"})
        self.assertEqual(earth["speed"], {"walk": 30, "burrow": 30})
        self.assertEqual(earth["damage_vulnerabilities"], ["thunder"])
        self.assertEqual(earth["damage_immunities"], ["poison"])
        self.assertNotIn("damage_resistances", earth)
        self.assertEqual(earth["condition_immunities"],
                         ["exhaustion", "paralyzed", "petrified", "poisoned", "unconscious"])
        self.assertEqual(earth["senses"], {"darkvision": 60, "tremorsense": 60, "passive_perception": 10})
        self.assertIsInstance(earth["senses"]["tremorsense"], int)
        self.assertEqual(earth["languages"], ["Terran"])
        self.assertEqual(earth["proficiency_bonus"], 3)
        self.assertEqual(trait("earth-elemental", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertNotIn("effect", trait("earth-elemental", "earth_glide"))
        self.assertIn("Descriptive only", trait("earth-elemental", "earth_glide")["description"])
        self.assertNotIn("effect", trait("earth-elemental", "siege_monster"))
        self.assertIn("Descriptive only", trait("earth-elemental", "siege_monster")["description"])
        self.assertEqual(opts("earth-elemental"), {"slam_x2": ["slam", "slam"]})
        slam = act("earth-elemental", "slam")
        self.assertEqual(slam["natural"], {"dice": "2d8", "ability": "str"})
        self.assertNotIn("attack_bonus", slam)
        self.assertEqual((slam["to_hit"], slam["reach"], slam["damage"]),
                         (8, 10, [{"dice": "2d8+5", "type": "bludgeoning"}]))

        fire = load("fire-elemental")
        self.assertEqual((fire["size"], fire["type"], fire["alignment"], fire["hands"]),
                         ("large", "elemental", "neutral", 0))
        self.assertNotIn("natural_armor", fire)
        self.assertEqual(fire["armor_class"], {"value": 13})
        self.assertEqual(fire["hit_points"], {"average": 102, "formula": "12d10+36"})
        self.assertEqual(fire["speed"], {"walk": 50})
        self.assertEqual(fire["damage_immunities"], ["fire", "poison"])
        self.assertNotIn("damage_resistances", fire)
        self.assertNotIn("damage_vulnerabilities", fire)
        self.assertEqual(fire["senses"], {"darkvision": 60, "passive_perception": 10})
        self.assertEqual(fire["languages"], ["Ignan"])
        self.assertNotIn("emits_light", fire)
        self.assertEqual(trait("fire-elemental", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertNotIn("effect", trait("fire-elemental", "fire_form"))
        self.assertIn("1d10", trait("fire-elemental", "fire_form")["description"])
        self.assertIn("Descriptive only", trait("fire-elemental", "fire_form")["description"])
        self.assertNotIn("effect", trait("fire-elemental", "illumination"))
        self.assertIn("CONTENT_CONVENTIONS §84 lists fire elemental illumination as deferred", trait("fire-elemental", "illumination")["description"])
        self.assertNotIn("effect", trait("fire-elemental", "water_susceptibility"))
        self.assertEqual(opts("fire-elemental"), {"touch_x2": ["touch", "touch"]})
        touch = act("fire-elemental", "touch")
        self.assertEqual(touch["natural"], {"dice": "2d6", "ability": "dex"})
        self.assertNotIn("attack_bonus", touch)
        self.assertNotIn("on_hit", touch)
        self.assertEqual((touch["to_hit"], touch["damage"]), (6, [{"dice": "2d6+3", "type": "fire"}]))
        self.assertIn("1d10", touch["description"])
        self.assertIn("Descriptive only", touch["description"])

        sal = load("salamander")
        self.assertEqual((sal["size"], sal["type"], sal["alignment"], sal["hands"]),
                         ("large", "elemental", "neutral evil", 2))
        self.assertEqual(sal["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(sal["armor_class"]["value"], 15)
        self.assertEqual(sal["weapon_dice_multiplier"], 2)
        self.assertEqual(sal["equipment"], [{"item": "srd51.item.spear", "equipped": True}])
        self.assertEqual(sal["hit_points"], {"average": 90, "formula": "12d10+24"})
        self.assertEqual(sal["damage_vulnerabilities"], ["cold"])
        self.assertEqual(sal["damage_immunities"], ["fire"])
        self.assertNotIn("damage_resistances", sal)
        self.assertEqual(sal["senses"], {"darkvision": 60, "passive_perception": 10})
        self.assertEqual(sal["languages"], ["Ignan"])
        self.assertNotIn("effect", trait("salamander", "heated_body"))
        self.assertIn("2d6", trait("salamander", "heated_body")["description"])
        self.assertIn("Descriptive only", trait("salamander", "heated_body")["description"])
        self.assertNotIn("effect", trait("salamander", "heated_weapons"))
        self.assertIn("included in the attack", trait("salamander", "heated_weapons")["description"])
        self.assertEqual(opts("salamander"), {
            "spear_tail": ["spear", "tail"],
            "spear_two_handed_tail": ["spear_two_handed", "tail"],
            "spear_thrown_tail": ["spear_thrown", "tail"],
        })
        spear = act("salamander", "spear")
        two = act("salamander", "spear_two_handed")
        thrown = act("salamander", "spear_thrown")
        self.assertEqual(spear["weapon"], "srd51.item.spear")
        self.assertEqual(spear["ability"], "str")
        self.assertNotIn("use", spear)
        self.assertEqual((spear["to_hit"], spear["damage"]), (7, [
            {"dice": "2d6+4", "type": "piercing"},
            {"dice": "1d6", "type": "fire"},
        ]))
        self.assertEqual((two["use"], two["to_hit"], two["damage"]), ("two_hands", 7, [
            {"dice": "2d8+4", "type": "piercing"},
            {"dice": "1d6", "type": "fire"},
        ]))
        self.assertEqual((thrown["use"], thrown["range"], thrown["damage"]), ("thrown", [20, 60], [
            {"dice": "2d6+4", "type": "piercing"},
            {"dice": "1d6", "type": "fire"},
        ]))
        tail = act("salamander", "tail")
        self.assertEqual(tail["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((tail["to_hit"], tail["reach"], tail["damage"]), (7, 10, [
            {"dice": "2d6+4", "type": "bludgeoning"},
            {"dice": "2d6", "type": "fire"},
        ]))
        self.assertEqual(tail["on_hit"], [{
            "kind": "grapple", "escape_dc": 14, "restrains": True, "exclusive": True,
        }])
        self.assertIn("automatically hit", tail["description"])
        self.assertIn("descriptive only", tail["description"])

        xorn = load("xorn")
        self.assertEqual((xorn["size"], xorn["type"], xorn["alignment"], xorn["hands"]),
                         ("medium", "elemental", "neutral", 0))
        self.assertEqual(xorn["natural_armor"], {"base": 19, "dex": True})
        self.assertEqual(xorn["armor_class"]["value"], 19)
        self.assertEqual(xorn["hit_points"], {"average": 73, "formula": "7d8+42"})
        self.assertEqual(xorn["speed"], {"walk": 20, "burrow": 20})
        self.assertEqual(xorn["skills"], {"perception": 6, "stealth": 3})
        self.assertNotIn("passive_perception_reason", xorn)
        self.assertNotIn("damage_resistances", xorn)
        self.assertNotIn("damage_immunities", xorn)
        self.assertNotIn("damage_vulnerabilities", xorn)
        self.assertEqual(xorn["senses"], {"darkvision": 60, "tremorsense": 60, "passive_perception": 16})
        self.assertEqual(xorn["languages"], ["Terran"])
        self.assertEqual(trait("xorn", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical_not_adamantine": ["piercing", "slashing"]},
        })
        for tid in ("earth_glide", "stone_camouflage", "treasure_sense"):
            self.assertNotIn("effect", trait("xorn", tid))
            self.assertNotIn("Descriptive only", trait("xorn", tid)["description"])
        self.assertEqual(opts("xorn"), {"claw_x3_bite": ["claw", "claw", "claw", "bite"]})
        claw = act("xorn", "claw")
        bite = act("xorn", "bite")
        self.assertEqual(claw["natural"], {"dice": "1d6", "ability": "str"})
        self.assertEqual((claw["to_hit"], claw["damage"]), (6, [{"dice": "1d6+3", "type": "slashing"}]))
        self.assertNotIn("1d3", claw["description"])
        self.assertEqual(bite["natural"], {"dice": "3d6", "ability": "str"})
        self.assertEqual((bite["to_hit"], bite["damage"]), (6, [{"dice": "3d6+3", "type": "piercing"}]))

    def test_cr5_batch_s(self):
        # CR 5 batch S, merged onto Batch R (tip 0647748d, 180/12). Werebear is the humanoid
        # form (wereboar / weretiger pattern). Wraith follows specter / wight (Life Drain
        # max-HP drain, fly hover). Create Specter is description only. Gorgon, shambling
        # mound, roper and unicorn join the tip's twelve deferrals (182/16).
        # Roper later left Deferred (test_roper).

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        bear = load("werebear")
        self.assertIs(bear["shapechanger"], True)
        self.assertEqual((bear["size"], bear["type"], bear["tags"], bear["alignment"]),
                         ("medium", "humanoid", ["human", "shapechanger"], "neutral good"))
        self.assertEqual((bear["armor_class"], bear["hands"], bear["speed"]), ({"value": 10}, 2, {"walk": 30}))
        self.assertNotIn("natural_armor", bear)
        self.assertEqual(bear["equipment"], [{"item": "srd51.item.greataxe", "equipped": True}])
        self.assertEqual(bear["hit_points"], {"average": 135, "formula": "18d8+54"})
        self.assertEqual(bear["abilities"], {"str": 19, "dex": 10, "con": 17, "int": 11, "wis": 12, "cha": 12})
        self.assertEqual(bear["skills"], {"perception": 7})
        self.assertEqual(bear["senses"], {"passive_perception": 17})
        self.assertNotIn("darkvision", bear["senses"])
        self.assertEqual(bear["languages"], ["Common"])
        self.assertEqual(bear["proficiency_bonus"], 3)
        self.assertNotIn("damage_immunities", bear)
        self.assertEqual(trait("werebear", "damage_immunities_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "immunities": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertEqual(trait("werebear", "shapechanger")["effect"]["kind"], "shapechanger")
        self.assertIn("walk 40", trait("werebear", "shapechanger")["description"])
        self.assertIn("climb 30", trait("werebear", "shapechanger")["description"])
        self.assertIn("AC 11", trait("werebear", "shapechanger")["description"])
        self.assertNotIn("effect", trait("werebear", "keen_smell"))
        self.assertEqual(opts("werebear"), {
            "greataxe_x2": ["greataxe", "greataxe"],
            "claw_x2": ["claw", "claw"],
        })
        axe = act("werebear", "greataxe")
        self.assertEqual((axe["weapon"], axe["use"], axe["to_hit"], axe["damage"]),
                         ("srd51.item.greataxe", "two_hands", 7, [{"dice": "1d12+4", "type": "slashing"}]))
        self.assertNotIn("attack_bonus", axe)
        bbite = act("werebear", "bite")
        self.assertEqual(bbite["natural"], {"dice": "2d10", "ability": "str"})
        self.assertEqual((bbite["to_hit"], bbite["damage"]), (7, [{"dice": "2d10+4", "type": "piercing"}]))
        self.assertIn("lycanthropy", bbite["description"])
        self.assertIn("DC 14", bbite["description"])
        self.assertNotIn("save", bbite)
        bclaw = act("werebear", "claw")
        self.assertEqual(bclaw["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual((bclaw["to_hit"], bclaw["damage"]), (7, [{"dice": "2d8+4", "type": "slashing"}]))
        self.assertEqual([a["name"] for a in TABLE["werebear"]["attacks"]], ["Greataxe"])

        wraith = load("wraith")
        self.assertNotIn("shapechanger", wraith)
        self.assertEqual((wraith["size"], wraith["type"], wraith["alignment"], wraith["hands"]),
                         ("medium", "undead", "neutral evil", 0))
        self.assertEqual(wraith["armor_class"], {"value": 13})
        self.assertNotIn("natural_armor", wraith)
        self.assertEqual(wraith["hit_points"], {"average": 67, "formula": "9d8+27"})
        self.assertEqual(wraith["speed"], {"walk": 0, "fly": 60, "hover": True})
        self.assertEqual(wraith["abilities"], {"str": 6, "dex": 16, "con": 16, "int": 12, "wis": 14, "cha": 15})
        self.assertNotIn("skills", wraith)
        self.assertEqual(wraith["damage_resistances"], ["acid", "cold", "fire", "lightning", "thunder"])
        self.assertEqual(wraith["damage_immunities"], ["necrotic", "poison"])
        self.assertEqual(wraith["condition_immunities"],
                         ["charmed", "exhaustion", "grappled", "paralyzed", "petrified", "poisoned", "prone", "restrained"])
        self.assertEqual(wraith["senses"], {"darkvision": 60, "passive_perception": 12})
        self.assertEqual(wraith["languages"], ["the languages it knew in life"])
        self.assertEqual(wraith["proficiency_bonus"], 3)
        self.assertEqual(trait("wraith", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertNotIn("effect", trait("wraith", "incorporeal_movement"))
        self.assertEqual(trait("wraith", "sunlight_sensitivity")["effect"], {"kind": "sunlight_sensitivity"})   # P0.3
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in wraith["traits"]))
        drain = act("wraith", "life_drain")
        self.assertEqual(drain["kind"], "melee_weapon_attack")
        self.assertEqual(drain["natural"], {"dice": "4d8", "ability": "dex"})
        self.assertEqual(drain["ability"], "dex")
        self.assertNotIn("attack_bonus", drain)
        self.assertEqual((drain["to_hit"], drain["damage"]), (6, [{"dice": "4d8+3", "type": "necrotic"}]))
        self.assertEqual(drain["drain"], {"max_hp": True, "save": {"ability": "con", "dc": 14}})
        self.assertIn("hit point maximum to 0", drain["description"])
        spawn = act("wraith", "create_specter")
        self.assertEqual(spawn["kind"], "special")
        self.assertNotIn("effect", spawn)
        self.assertIn("seven specters", spawn["description"])
        self.assertEqual([a["name"] for a in TABLE["wraith"]["attacks"]], ["Life Drain"])

    def test_cr6_batch_t(self):
        # CR 6 batch T on tip 79c91a79 (182/16). Young white dragon is green. Young brass,
        # chimera and wyvern were honest partials when authored; the wyvern and the chimera are complete since the Phase 2.2 post-merge ledger review (chimera under Rules ruling 6370577911). No new parks (186/16). Medusa stays as it was.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        white = load("young-white-dragon")
        self.assertEqual((white["size"], white["type"], white["alignment"], white["hands"]),
                         ("large", "dragon", "chaotic evil", 0))
        self.assertEqual(white["natural_armor"], {"base": 17, "dex": True})
        self.assertEqual(white["armor_class"]["value"], 17)
        self.assertEqual(white["hit_points"], {"average": 133, "formula": "14d10+56"})
        self.assertEqual(white["speed"], {"walk": 40, "burrow": 20, "fly": 80, "swim": 40})
        self.assertEqual(white["abilities"], {"str": 18, "dex": 10, "con": 18, "int": 6, "wis": 11, "cha": 12})
        self.assertEqual(white["saving_throws"], {"dex": 3, "con": 7, "wis": 3, "cha": 4})
        self.assertEqual(white["skills"], {"perception": 6, "stealth": 3})
        self.assertEqual(white["damage_immunities"], ["cold"])
        self.assertEqual(white["senses"], {"blindsight": 30, "darkvision": 120, "passive_perception": 16})
        self.assertEqual(white["languages"], ["Common", "Draconic"])
        self.assertEqual(white["proficiency_bonus"], 3)
        self.assertNotIn("effect", trait("young-white-dragon", "ice_walk"))
        self.assertNotIn("Descriptive only", trait("young-white-dragon", "ice_walk")["description"])
        self.assertNotIn("partial", trait("young-white-dragon", "ice_walk")["description"])
        self.assertIn("extra movement", trait("young-white-dragon", "ice_walk")["description"])
        self.assertEqual(opts("young-white-dragon"), {"bite_claws": ["bite", "claw", "claw"]})
        bite = act("young-white-dragon", "bite")
        self.assertEqual(bite["natural"], {"dice": "2d10", "ability": "str"})
        self.assertNotIn("attack_bonus", bite)
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]), (7, 10, [
            {"dice": "2d10+4", "type": "piercing"},
            {"dice": "1d8", "type": "cold"},
        ]))
        claw = act("young-white-dragon", "claw")
        self.assertEqual(claw["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                         (7, 5, [{"dice": "2d6+4", "type": "slashing"}]))
        cold = act("young-white-dragon", "cold_breath")
        self.assertEqual(cold["kind"], "save_effect")
        self.assertEqual(cold["save"], {"ability": "con", "dc": 15})
        self.assertEqual(cold["area"], {"shape": "cone", "size_ft": 30})
        self.assertEqual(cold["damage"], [{"dice": "10d8", "type": "cold"}])
        self.assertEqual((cold["on_success"], cold["usage"]), ("half", {"kind": "recharge", "min": 5}))
        self.assertEqual([a["name"] for a in TABLE["young-white-dragon"]["attacks"]], ["Bite", "Claw"])

        brass = load("young-brass-dragon")
        self.assertEqual((brass["size"], brass["type"], brass["alignment"], brass["hands"]),
                         ("large", "dragon", "chaotic good", 0))
        self.assertEqual(brass["natural_armor"], {"base": 17, "dex": True})
        self.assertEqual(brass["hit_points"], {"average": 110, "formula": "13d10+39"})
        self.assertEqual(brass["speed"], {"walk": 40, "burrow": 20, "fly": 80})
        self.assertNotIn("swim", brass["speed"])
        self.assertEqual(brass["abilities"], {"str": 19, "dex": 10, "con": 17, "int": 12, "wis": 11, "cha": 15})
        self.assertEqual(brass["saving_throws"], {"dex": 3, "con": 6, "wis": 3, "cha": 5})
        self.assertEqual(brass["skills"], {"perception": 6, "persuasion": 5, "stealth": 3})
        self.assertEqual(brass["damage_immunities"], ["fire"])
        self.assertEqual(brass["senses"], {"blindsight": 30, "darkvision": 120, "passive_perception": 16})
        self.assertEqual(opts("young-brass-dragon"), {"bite_claws": ["bite", "claw", "claw"]})
        self.assertEqual((act("young-brass-dragon", "bite")["to_hit"], act("young-brass-dragon", "bite")["damage"]),
                         (7, [{"dice": "2d10+4", "type": "piercing"}]))
        self.assertEqual(act("young-brass-dragon", "bite")["reach"], 10)
        fire = act("young-brass-dragon", "fire_breath")
        self.assertEqual(fire["kind"], "save_effect")
        self.assertEqual(fire["save"], {"ability": "dex", "dc": 14})
        self.assertEqual(fire["area"], {"shape": "line", "size_ft": 40, "width_ft": 5})
        self.assertEqual(fire["damage"], [{"dice": "12d6", "type": "fire"}])
        self.assertEqual((fire["on_success"], fire["usage"]), ("half", {"kind": "recharge", "min": 5}))
        sleep = act("young-brass-dragon", "sleep_breath")
        self.assertEqual(sleep["kind"], "save_effect")
        self.assertEqual(sleep["save"], {"ability": "con", "dc": 14})
        self.assertEqual(sleep["area"], {"shape": "cone", "size_ft": 30})
        self.assertEqual(sleep["apply"], [{
            "condition": "unconscious",
            "duration": {"kind": "rounds", "n": 50},
        }])
        self.assertIs(sleep["ends_on_damage"], True)
        self.assertEqual(sleep["usage"], {"kind": "recharge", "min": 5})
        self.assertEqual(sleep["shares_recharge_with"], "fire_breath")
        self.assertIn("fall unconscious for 5 minutes", sleep["description"])
        self.assertNotIn("Descriptive only", sleep["description"])
        self.assertNotIn("sleep_breath", opts("young-brass-dragon")["bite_claws"])
        self.assertEqual([a["name"] for a in TABLE["young-brass-dragon"]["attacks"]], ["Bite", "Claw"])

        chim = load("chimera")
        self.assertEqual((chim["size"], chim["type"], chim["alignment"], chim["hands"]),
                         ("large", "monstrosity", "chaotic evil", 0))
        self.assertEqual(chim["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(chim["armor_class"]["value"], 14)
        self.assertEqual(chim["hit_points"], {"average": 114, "formula": "12d10+48"})
        self.assertEqual(chim["speed"], {"walk": 30, "fly": 60})
        self.assertEqual(chim["abilities"], {"str": 19, "dex": 11, "con": 19, "int": 3, "wis": 14, "cha": 10})
        self.assertEqual(chim["skills"], {"perception": 8})
        self.assertNotIn("saving_throws", chim)
        self.assertEqual(chim["senses"], {"darkvision": 60, "passive_perception": 18})
        self.assertEqual(chim["languages"], ["understands Draconic but can't speak"])
        self.assertEqual(opts("chimera"), {"bite_horns_claws": ["bite", "horns", "claws"]})
        self.assertIn("bite or horns", trait("chimera", "multiattack")["description"])
        # Phase 2.2: Fire Breath in place of the bite or the horns is lead_action + lead_in_place_of (section 81)
        chim_opt = trait("chimera", "multiattack")["effect"]["options"][0]
        self.assertEqual((chim_opt["lead_action"], chim_opt["lead_in_place_of"]), ("fire_breath", ["bite", "horns"]))
        self.assertNotIn("fire_breath", opts("chimera")["bite_horns_claws"])
        for aid, dice, dtype in (("bite", "2d6+4", "piercing"), ("horns", "1d12+4", "bludgeoning"),
                                 ("claws", "2d6+4", "slashing")):
            a = act("chimera", aid)
            self.assertEqual(a["kind"], "melee_weapon_attack")
            self.assertEqual((a["to_hit"], a["reach"], a["damage"]), (7, 5, [{"dice": dice, "type": dtype}]))
            self.assertNotIn("attack_bonus", a)
        breath = act("chimera", "fire_breath")
        self.assertEqual(breath["kind"], "save_effect")
        self.assertEqual(breath["save"], {"ability": "dex", "dc": 15})
        self.assertEqual(breath["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(breath["damage"], [{"dice": "7d8", "type": "fire"}])
        self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))
        self.assertEqual([a["name"] for a in TABLE["chimera"]["attacks"]], ["Bite", "Horns", "Claws"])

        wyv = load("wyvern")
        self.assertEqual((wyv["size"], wyv["type"], wyv["alignment"], wyv["hands"]),
                         ("large", "dragon", "unaligned", 0))
        self.assertEqual(wyv["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(wyv["armor_class"]["value"], 13)
        self.assertEqual(wyv["hit_points"], {"average": 110, "formula": "13d10+39"})
        self.assertEqual(wyv["speed"], {"walk": 20, "fly": 80})
        self.assertEqual(wyv["abilities"], {"str": 19, "dex": 10, "con": 16, "int": 5, "wis": 12, "cha": 6})
        self.assertEqual(wyv["skills"], {"perception": 4})
        self.assertNotIn("saving_throws", wyv)
        self.assertEqual(wyv["senses"], {"darkvision": 60, "passive_perception": 14})
        self.assertEqual(wyv["languages"], [])
        self.assertEqual(opts("wyvern"), {"bite_stinger": ["bite", "stinger"]})
        self.assertIn("While flying", trait("wyvern", "multiattack")["description"])
        # Phase 2.2: the while-flying claws substitution is in_place_of_one (CONTENT_CONVENTIONS section 81)
        self.assertEqual(trait("wyvern", "multiattack")["effect"]["options"][0]["in_place_of_one"],
                         {"attack": "claws", "while": "flying"})
        self.assertNotIn("claws", opts("wyvern")["bite_stinger"])
        self.assertEqual((act("wyvern", "bite")["to_hit"], act("wyvern", "bite")["reach"], act("wyvern", "bite")["damage"]),
                         (7, 10, [{"dice": "2d6+4", "type": "piercing"}]))
        claws = act("wyvern", "claws")
        self.assertEqual(claws["kind"], "melee_weapon_attack")
        self.assertEqual(claws["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual((claws["to_hit"], claws["reach"], claws["damage"]),
                         (7, 5, [{"dice": "2d8+4", "type": "slashing"}]))
        sting = act("wyvern", "stinger")
        self.assertEqual(sting["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((sting["to_hit"], sting["reach"], sting["damage"]),
                         (7, 10, [{"dice": "2d6+4", "type": "piercing"}]))
        self.assertEqual(sting["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 15},
            "damage": [{"dice": "7d6", "type": "poison"}],
            "on_success": "half",
        }])
        scorp = act("giant-scorpion", "sting")["on_hit"][0]
        self.assertEqual(set(sting["on_hit"][0]), set(scorp))
        self.assertEqual(sting["on_hit"][0]["kind"], scorp["kind"])
        self.assertEqual([a["name"] for a in TABLE["wyvern"]["attacks"]], ["Bite", "Claws", "Stinger"])


    def test_cr6_batch_u(self):
        # CR 6 batch U, merged onto Batch T (tip caab78fe, 186/16). Mammoth follows elephant /
        # triceratops: Gore is the live attack; Stomp stays on Trampling Charge. Drider
        # Multiattack is the four SRD options only (no mixed sword and bow). The two-handed
        # longsword is the versatile action, not a fifth option. Invisible stalker and mage
        # join the tip's sixteen deferrals (188/18).

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        mammoth = load("mammoth")
        self.assertEqual((mammoth["size"], mammoth["type"], mammoth["alignment"], mammoth["hands"]),
                         ("huge", "beast", "unaligned", 0))
        self.assertEqual(mammoth["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(mammoth["armor_class"]["value"], 13)
        self.assertEqual(mammoth["hit_points"], {"average": 126, "formula": "11d12+55"})
        self.assertEqual(mammoth["speed"], {"walk": 40})
        self.assertEqual(mammoth["abilities"], {"str": 24, "dex": 9, "con": 21, "int": 3, "wis": 11, "cha": 6})
        self.assertEqual(mammoth["senses"], {"passive_perception": 10})
        self.assertEqual(mammoth["languages"], [])
        self.assertEqual(mammoth["proficiency_bonus"], 3)
        self.assertNotIn("skills", mammoth)
        self.assertNotIn("equipment", mammoth)
        self.assertNotIn("effect", trait("mammoth", "trampling_charge"))
        charge = trait("mammoth", "trampling_charge")["description"]
        self.assertIn("straight toward", charge)
        self.assertIn("gore", charge)
        self.assertIn("DC 18", charge)
        self.assertIn("4d10 + 7", charge)
        self.assertNotIn("not an action", charge)
        self.assertNotIn("Descriptive only", charge)
        self.assertNotIn("extra_damage", json.dumps(mammoth))
        self.assertEqual([a["id"] for a in mammoth["actions"]], ["gore", "stomp"])
        gore = act("mammoth", "gore")
        self.assertEqual(gore["natural"], {"dice": "4d8", "ability": "str"})
        self.assertEqual((gore["to_hit"], gore["reach"], gore["damage"]),
                         (10, 10, [{"dice": "4d8+7", "type": "piercing"}]))
        self.assertNotIn("attack_bonus", gore)
        w20 = [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        self.assertEqual(gore["on_hit"], [
            {"kind": "save_condition", "save": {"ability": "str", "dc": 18}, "apply": [{"condition": "prone"}], "when": w20},
            {"kind": "bonus_attack", "attack_id": "stomp", "if_target_prone": True, "when": w20}])
        stomp = act("mammoth", "stomp")
        self.assertEqual(stomp["target_requires_any"], ["prone"])
        self.assertEqual((stomp["to_hit"], stomp["reach"], stomp["damage"]),
                         (10, 5, [{"dice": "4d10+7", "type": "bludgeoning"}]))
        self.assertEqual([a["name"] for a in TABLE["mammoth"]["attacks"]], ["Gore", "Stomp"])

        drider = load("drider")
        self.assertEqual((drider["size"], drider["type"], drider["alignment"], drider["hands"]),
                         ("large", "monstrosity", "chaotic evil", 2))
        self.assertEqual(drider["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(drider["armor_class"]["value"], 19)
        self.assertEqual(drider["hit_points"], {"average": 123, "formula": "13d10+52"})
        self.assertEqual(drider["speed"], {"walk": 30, "climb": 30})
        self.assertEqual(drider["abilities"], {"str": 16, "dex": 16, "con": 18, "int": 13, "wis": 14, "cha": 12})
        # Perception +5 is proficiency (Wis +2 and PB 3). Stealth +9 is expertise (Dex +3 and 2×PB),
        # as phase spider. Neither total needs PRINTED_SKILL_TOTALS.
        self.assertEqual(drider["skills"], {"perception": 5, "stealth": 9})
        self.assertNotIn("passive_perception_reason", drider)
        self.assertEqual(drider["senses"], {"darkvision": 120, "passive_perception": 15})
        self.assertEqual(drider["languages"], ["Elvish", "Undercommon"])
        self.assertEqual(drider["proficiency_bonus"], 3)
        self.assertEqual([e["item"] for e in drider["equipment"]], ["srd51.item.longsword", "srd51.item.longbow"])
        self.assertEqual(drider["equipment"][0]["equipped"], True)
        self.assertNotIn("equipped", drider["equipment"][1])
        self.assertNotIn("spellcasting", drider)
        self.assertEqual(trait("drider", "fey_ancestry")["effect"], {
            "kind": "save_advantage",
            "save_vs_conditions": ["charmed"],
        })
        self.assertIn("magic can't put the drider to sleep", trait("drider", "fey_ancestry")["description"])
        self.assertIn("no sleep-immunity", trait("drider", "fey_ancestry")["description"])
        innate = trait("drider", "innate_spellcasting")
        self.assertNotIn("effect", innate)
        self.assertIn("Wisdom (spell save DC 13)", innate["description"])
        self.assertIn("dancing lights", innate["description"])
        self.assertIn("darkness, faerie fire", innate["description"])
        self.assertIn("this innate list is not authored yet", innate["description"])
        self.assertNotIn("effect", trait("drider", "spider_climb"))
        self.assertNotIn("effect", trait("drider", "web_walker"))
        self.assertIn("upside down on ceilings", trait("drider", "spider_climb")["description"])
        self.assertIn("webbing", trait("drider", "web_walker")["description"])
        self.assertEqual(trait("drider", "sunlight_sensitivity")["effect"], {"kind": "sunlight_sensitivity"})   # P0.3
        desc = trait("drider", "sunlight_sensitivity")["description"]
        self.assertNotIn("not yet wired", desc)
        self.assertNotIn("R-G13", desc)
        self.assertNotIn("no light/sunlight model", desc)
        self.assertEqual(opts("drider"), {
            "longsword_x3": ["longsword", "longsword", "longsword"],
            "longsword_x2_bite": ["longsword", "longsword", "bite"],
            "longbow_x3": ["longbow", "longbow", "longbow"],
            "longbow_x2_bite": ["longbow", "longbow", "bite"],
        })
        self.assertEqual(len(opts("drider")), 4)
        used = [a for seq in opts("drider").values() for a in seq]
        self.assertNotIn("longsword_two_handed", used)
        self.assertFalse(any("longsword" in seq and "longbow" in seq for seq in opts("drider").values()))
        bite = act("drider", "bite")
        self.assertEqual(bite["natural"], {"dice": "1d4", "ability": "str", "damage_ability": "none"})
        self.assertEqual(bite["ability"], "str")
        self.assertNotIn("attack_bonus", bite)
        self.assertNotIn("on_hit", bite)
        self.assertEqual((bite["to_hit"], bite["damage"]), (6, [
            {"dice": "1d4", "type": "piercing"},
            {"dice": "2d8", "type": "poison"},
        ]))
        sword = act("drider", "longsword")
        two = act("drider", "longsword_two_handed")
        bow = act("drider", "longbow")
        self.assertEqual((sword["weapon"], sword["ability"], sword["to_hit"], sword["damage"]),
                         ("srd51.item.longsword", "str", 6, [{"dice": "1d8+3", "type": "slashing"}]))
        self.assertNotIn("use", sword)
        self.assertNotIn("attack_bonus", sword)
        self.assertEqual((two["weapon"], two["use"], two["to_hit"], two["damage"]),
                         ("srd51.item.longsword", "two_hands", 6, [{"dice": "1d10+3", "type": "slashing"}]))
        self.assertNotIn("attack_bonus", two)
        self.assertEqual((bow["weapon"], bow["ability"], bow["to_hit"], bow["range"], bow["damage"]),
                         ("srd51.item.longbow", "dex", 6, [150, 600], [
                             {"dice": "1d8+3", "type": "piercing"},
                             {"dice": "1d8", "type": "poison"},
                         ]))
        self.assertNotIn("attack_bonus", bow)
        self.assertEqual([a["name"] for a in TABLE["drider"]["attacks"]], ["Bite", "Longsword", "Longbow"])

        for idx in ("mage",):
            self.assertNotIn(idx, TABLE)
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)

    def test_cr7_batch_v(self):
        # CR 7 batch V from tip 5ccd71cc (188/18). Elf LOCK Option A: both authored, ledger
        # 190/18. Young black is green. Young copper Slowing Breath is a cone save_effect that
        # shares Acid Breath's recharge (CONTENT_CONVENTIONS 29). No new parks.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        black = load("young-black-dragon")
        self.assertEqual((black["size"], black["type"], black["alignment"], black["hands"]),
                         ("large", "dragon", "chaotic evil", 0))
        self.assertEqual(black["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(black["armor_class"]["value"], 18)
        self.assertEqual(black["hit_points"], {"average": 127, "formula": "15d10+45"})
        self.assertEqual(black["speed"], {"walk": 40, "fly": 80, "swim": 40})
        self.assertEqual(black["abilities"], {"str": 19, "dex": 14, "con": 17, "int": 12, "wis": 11, "cha": 15})
        self.assertEqual(black["saving_throws"], {"dex": 5, "con": 6, "wis": 3, "cha": 5})
        self.assertEqual(black["skills"], {"perception": 6, "stealth": 5})
        self.assertEqual(black["damage_immunities"], ["acid"])
        self.assertEqual(black["senses"], {"blindsight": 30, "darkvision": 120, "passive_perception": 16})
        self.assertEqual(black["languages"], ["Common", "Draconic"])
        self.assertEqual(black["proficiency_bonus"], 3)
        amph = trait("young-black-dragon", "amphibious")
        self.assertNotIn("effect", amph)
        self.assertNotIn("Descriptive only", amph["description"])
        self.assertNotIn("partial", amph["description"])
        self.assertEqual(amph["description"], "The dragon can breathe air and water.")
        self.assertEqual(opts("young-black-dragon"), {"bite_claws": ["bite", "claw", "claw"]})
        bite = act("young-black-dragon", "bite")
        self.assertEqual(bite["natural"], {"dice": "2d10", "ability": "str"})
        self.assertNotIn("attack_bonus", bite)
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]), (7, 10, [
            {"dice": "2d10+4", "type": "piercing"},
            {"dice": "1d8", "type": "acid"},
        ]))
        claw = act("young-black-dragon", "claw")
        self.assertEqual(claw["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                         (7, 5, [{"dice": "2d6+4", "type": "slashing"}]))
        acid = act("young-black-dragon", "acid_breath")
        self.assertEqual(acid["kind"], "save_effect")
        self.assertEqual(acid["save"], {"ability": "dex", "dc": 14})
        self.assertEqual(acid["origin"], "self")
        self.assertEqual(acid["area"], {"shape": "line", "size_ft": 30, "width_ft": 5})
        self.assertEqual(acid["damage"], [{"dice": "11d8", "type": "acid"}])
        self.assertEqual((acid["on_success"], acid["usage"]), ("half", {"kind": "recharge", "min": 5}))
        self.assertNotIn("apply", acid)
        self.assertEqual([a["name"] for a in TABLE["young-black-dragon"]["attacks"]], ["Bite", "Claw"])
        self.assertEqual([a["id"] for a in black["actions"]], ["bite", "claw", "acid_breath"])

        copper = load("young-copper-dragon")
        self.assertEqual((copper["size"], copper["type"], copper["alignment"], copper["hands"]),
                         ("large", "dragon", "chaotic good", 0))
        self.assertEqual(copper["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(copper["armor_class"]["value"], 17)
        self.assertEqual(copper["hit_points"], {"average": 119, "formula": "14d10+42"})
        self.assertEqual(copper["speed"], {"walk": 40, "climb": 40, "fly": 80})
        self.assertNotIn("swim", copper["speed"])
        self.assertEqual(copper["abilities"], {"str": 19, "dex": 12, "con": 17, "int": 16, "wis": 13, "cha": 15})
        self.assertEqual(copper["saving_throws"], {"dex": 4, "con": 6, "wis": 4, "cha": 5})
        self.assertEqual(copper["skills"], {"deception": 5, "perception": 7, "stealth": 4})
        self.assertEqual(copper["damage_immunities"], ["acid"])
        self.assertEqual(copper["senses"], {"blindsight": 30, "darkvision": 120, "passive_perception": 17})
        self.assertEqual(copper["languages"], ["Common", "Draconic"])
        self.assertEqual(copper["proficiency_bonus"], 3)
        self.assertEqual(opts("young-copper-dragon"), {"bite_claws": ["bite", "claw", "claw"]})
        self.assertEqual((act("young-copper-dragon", "bite")["to_hit"], act("young-copper-dragon", "bite")["damage"]),
                         (7, [{"dice": "2d10+4", "type": "piercing"}]))
        self.assertEqual(act("young-copper-dragon", "bite")["reach"], 10)
        self.assertEqual(len(act("young-copper-dragon", "bite")["damage"]), 1)
        self.assertEqual((act("young-copper-dragon", "claw")["to_hit"], act("young-copper-dragon", "claw")["reach"],
                          act("young-copper-dragon", "claw")["damage"]),
                         (7, 5, [{"dice": "2d6+4", "type": "slashing"}]))
        breath = act("young-copper-dragon", "acid_breath")
        self.assertEqual(breath["kind"], "save_effect")
        self.assertEqual(breath["save"], {"ability": "dex", "dc": 14})
        self.assertEqual(breath["origin"], "self")
        self.assertEqual(breath["area"], {"shape": "line", "size_ft": 40, "width_ft": 5})
        self.assertEqual(breath["damage"], [{"dice": "9d8", "type": "acid"}])
        self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))
        self.assertNotIn("apply", breath)
        self.assertEqual(copper["$schema"], "monster@7")
        slow = act("young-copper-dragon", "slowing_breath")
        self.assertEqual(slow["kind"], "save_effect")
        self.assertEqual(slow["save"], {"ability": "con", "dc": 14})
        self.assertEqual(slow["area"], {"shape": "cone", "size_ft": 30})
        self.assertIs(slow["slow"], True)
        self.assertEqual(slow["usage"], {"kind": "recharge", "min": 5})
        self.assertEqual(slow["shares_recharge_with"], "acid_breath")
        self.assertNotIn("Descriptive only", slow["description"])
        self.assertIn("speed is halved", slow["description"])
        self.assertNotIn("slowing_breath", opts("young-copper-dragon")["bite_claws"])
        self.assertEqual([a["id"] for a in copper["actions"]], ["bite", "claw", "acid_breath", "slowing_breath"])
        self.assertEqual(sum(1 for a in copper["actions"] if a.get("usage", {}).get("kind") == "recharge"), 2)
        self.assertEqual([a["name"] for a in TABLE["young-copper-dragon"]["attacks"]], ["Bite", "Claw"])

        for idx in ("mage",):
            self.assertNotIn(idx, TABLE)
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)


    def test_wy1_wyrmlings_and_half_red_veteran(self):
        # Wave-1 batch WY1, from main 236a7b8d (226/4) to the WY1 result 231/4: white, blue, green and red dragon
        # wyrmlings and the half-red dragon veteran, monster@5 with derive. No new Deferred rows.
        # Green Amphibious is description-only (black wyrmling). The veteran is a partial
        # ("shortsword drawn" is not a predicate, as veteran); its printed to-hit and skill
        # totals are attack_bonus overrides and PRINTED_SKILL_TOTALS entries (DEVIATIONS).

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx).get("traits", []) if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        wyrmlings = {
            # idx: (alignment, AC, natural base, HP, formula, speed, abilities, saves, skills, immunity, CR, XP,
            #       bite to-hit, bite dice, extra dice, breath id, breath name, save, area, breath dice)
            "white-dragon-wyrmling": ("chaotic evil", 16, 16, 32, "5d8+10", {"walk": 30, "burrow": 15, "fly": 60, "swim": 30},
                                      (14, 10, 14, 5, 10, 11), {"dex": 2, "con": 4, "wis": 2, "cha": 2}, {"perception": 4, "stealth": 2},
                                      "cold", "2", 450, 4, "1d10+2", "1d4", "cold_breath", "Cold Breath",
                                      {"ability": "con", "dc": 12}, {"shape": "cone", "size_ft": 15}, "5d8"),
            "blue-dragon-wyrmling": ("lawful evil", 17, 17, 52, "8d8+16", {"walk": 30, "burrow": 15, "fly": 60},
                                     (17, 10, 15, 12, 11, 15), {"dex": 2, "con": 4, "wis": 2, "cha": 4}, {"perception": 4, "stealth": 2},
                                     "lightning", "3", 700, 5, "1d10+3", "1d6", "lightning_breath", "Lightning Breath",
                                     {"ability": "dex", "dc": 12}, {"shape": "line", "size_ft": 30, "width_ft": 5}, "4d10"),
            "green-dragon-wyrmling": ("lawful evil", 17, 16, 38, "7d8+7", {"walk": 30, "fly": 60, "swim": 30},
                                      (15, 12, 13, 14, 11, 13), {"dex": 3, "con": 3, "wis": 2, "cha": 3}, {"perception": 4, "stealth": 3},
                                      "poison", "2", 450, 4, "1d10+2", "1d6", "poison_breath", "Poison Breath",
                                      {"ability": "con", "dc": 11}, {"shape": "cone", "size_ft": 15}, "6d6"),
            "red-dragon-wyrmling": ("chaotic evil", 17, 17, 75, "10d8+30", {"walk": 30, "climb": 30, "fly": 60},
                                    (19, 10, 17, 12, 11, 15), {"dex": 2, "con": 5, "wis": 2, "cha": 4}, {"perception": 4, "stealth": 2},
                                    "fire", "4", 1100, 6, "1d10+4", "1d6", "fire_breath", "Fire Breath",
                                    {"ability": "dex", "dc": 13}, {"shape": "cone", "size_ft": 15}, "7d6"),
        }
        for idx, (align, ac, base, hp, roll, speed, ab, saves, skills, imm, cr, xp,
                  th, bite_dice, extra, bid, bname, save, area, bdice) in wyrmlings.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual((d["$schema"], d["derive"]), ("monster@5", True))
                self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]), ("medium", "dragon", align, 0))
                self.assertNotIn("tags", d)
                self.assertNotIn("equipment", d)
                self.assertEqual(d["armor_class"], {"value": ac, "note": "natural armor"})
                self.assertEqual(d["natural_armor"], {"base": base, "dex": True})
                self.assertEqual(d["hit_points"], {"average": hp, "formula": roll})
                self.assertEqual(d["speed"], speed)
                self.assertEqual(tuple(d["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")), ab)
                self.assertEqual(d["saving_throws"], saves)
                self.assertEqual(d["skills"], skills)
                self.assertEqual(d["damage_immunities"], [imm])
                self.assertNotIn("damage_resistances", d)
                self.assertEqual(d.get("condition_immunities"), ["poisoned"] if idx == "green-dragon-wyrmling" else None)
                self.assertEqual(d["senses"], {"blindsight": 10, "darkvision": 60, "passive_perception": 14})
                self.assertNotIn("keen_senses", d)   # no Keen Hearing / Sight / Smell on any WY1 block
                self.assertEqual(d["languages"], ["Draconic"])
                self.assertEqual(d["challenge"], {"rating": cr, "xp": xp})
                self.assertEqual(d["proficiency_bonus"], 2)
                self.assertEqual(opts(idx), {})
                self.assertEqual([a["id"] for a in d["actions"]], ["bite", bid])
                bite = act(idx, "bite")
                self.assertEqual(bite["natural"], {"dice": "1d10", "ability": "str"})
                self.assertNotIn("attack_bonus", bite)
                self.assertEqual((bite["kind"], bite["to_hit"], bite["reach"], bite["targets"], bite["damage"]),
                                 ("melee_weapon_attack", th, 5, 1,
                                  [{"dice": bite_dice, "type": "piercing"}, {"dice": extra, "type": imm}]))
                breath = act(idx, bid)
                self.assertEqual(breath["name"], bname)
                self.assertEqual(breath["kind"], "save_effect")
                self.assertEqual(breath["save"], save)
                self.assertEqual(breath["origin"], "self")
                self.assertEqual(breath["area"], area)
                self.assertEqual(breath["damage"], [{"dice": bdice, "type": imm}])
                self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))
                self.assertNotIn("apply", breath)
                self.assertIn("half as much damage on a successful one", breath["description"])
                self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite"])
        self.assertNotIn("traits", load("white-dragon-wyrmling"))   # no Ice Walk on the SRD wyrmling block
        for idx in ("blue-dragon-wyrmling", "red-dragon-wyrmling"):
            self.assertNotIn("traits", load(idx))
        green = load("green-dragon-wyrmling")
        self.assertEqual(len(green["traits"]), 1)
        amph = green["traits"][0]
        self.assertEqual(amph, {"id": "amphibious", "name": "Amphibious", "description": "The dragon can breathe air and water."})
        # a6212be tags green wyrmling Poison Breath success_type none. The SRD sentence says half (DEVIATIONS).
        self.assertEqual(act("green-dragon-wyrmling", "poison_breath")["on_success"], "half")

        vet = load("half-red-dragon-veteran")
        self.assertEqual((vet["$schema"], vet["derive"]), ("monster@5", True))
        self.assertEqual((vet["size"], vet["type"], vet["tags"], vet["alignment"], vet["hands"]),
                         ("medium", "humanoid", ["human"], "any alignment", 2))
        self.assertEqual(vet["armor_class"], {"value": 18, "note": "plate"})
        self.assertNotIn("natural_armor", vet)
        self.assertEqual(vet["equipment"], [
            {"item": "srd51.item.plate_armor", "equipped": True},
            {"item": "srd51.item.longsword", "equipped": True},
            {"item": "srd51.item.shortsword", "equipped": True},
            {"item": "srd51.item.crossbow_heavy"},
        ])
        self.assertEqual(vet["hit_points"], {"average": 65, "formula": "10d8+20"})
        self.assertEqual(vet["speed"], {"walk": 30})
        self.assertEqual(vet["abilities"], {"str": 16, "dex": 13, "con": 14, "int": 10, "wis": 11, "cha": 10})
        self.assertNotIn("saving_throws", vet)
        self.assertEqual(vet["skills"], {"athletics": 5, "perception": 2})   # printed totals (PRINTED_SKILL_TOTALS)
        self.assertEqual(vet["damage_resistances"], ["fire"])
        self.assertNotIn("damage_immunities", vet)
        self.assertNotIn("condition_immunities", vet)
        self.assertEqual(vet["senses"], {"blindsight": 10, "darkvision": 60, "passive_perception": 12})
        self.assertNotIn("keen_senses", vet)
        self.assertEqual(vet["languages"], ["Common", "Draconic"])
        self.assertEqual(vet["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(vet["proficiency_bonus"], 3)
        self.assertEqual(len(vet["traits"]), 1)
        self.assertEqual(vet["traits"][0]["description"],
                         "The veteran makes two longsword attacks. If it has a shortsword drawn, it can also make a shortsword attack.")
        self.assertEqual(opts("half-red-dragon-veteran"), {
            "longsword_shortsword": ["longsword", "longsword", "shortsword"],
            "longsword_two_handed": ["longsword_two_handed", "longsword_two_handed"],
        })
        self.assertEqual(opts("half-red-dragon-veteran"), opts("veteran"))
        self.assertEqual([a["id"] for a in vet["actions"]],
                         ["longsword", "longsword_two_handed", "shortsword", "heavy_crossbow", "fire_breath"])
        for aid, weapon, th, dice, dtype in (
            ("longsword", "srd51.item.longsword", 5, "1d8+3", "slashing"),
            ("longsword_two_handed", "srd51.item.longsword", 5, "1d10+3", "slashing"),
            ("shortsword", "srd51.item.shortsword", 5, "1d6+3", "piercing"),
            ("heavy_crossbow", "srd51.item.crossbow_heavy", 3, "1d10+1", "piercing"),
        ):
            with self.subTest(action=aid):
                a = act("half-red-dragon-veteran", aid)
                self.assertEqual(a["weapon"], weapon)
                self.assertEqual((a["to_hit"], a["damage"]), (th, [{"dice": dice, "type": dtype}]))
                # Printed to-hit wins over the derived +6 / +6 / +4 at PB 3 (DEVIATIONS).
                self.assertEqual(a["attack_bonus"]["value"], th)
                self.assertTrue(a["attack_bonus"]["reason"].startswith("SRD Half-Red Dragon Veteran "))
                self.assertIn(f"prints +{th}", a["attack_bonus"]["reason"])
        self.assertEqual(act("half-red-dragon-veteran", "longsword_two_handed")["use"], "two_hands")
        self.assertEqual(act("half-red-dragon-veteran", "heavy_crossbow")["range"], [100, 400])
        fire = act("half-red-dragon-veteran", "fire_breath")
        self.assertEqual(fire["name"], "Fire Breath")
        self.assertEqual(fire["kind"], "save_effect")
        self.assertEqual(fire["save"], {"ability": "dex", "dc": 15})
        self.assertEqual(fire["origin"], "self")
        self.assertEqual(fire["area"], {"shape": "cone", "size_ft": 15})
        self.assertEqual(fire["damage"], [{"dice": "7d6", "type": "fire"}])
        self.assertEqual((fire["on_success"], fire["usage"]), ("half", {"kind": "recharge", "min": 5}))
        self.assertNotIn("apply", fire)
        self.assertTrue(fire["description"].startswith("The veteran exhales fire in a 15-foot cone."))
        self.assertEqual([a["name"] for a in TABLE["half-red-dragon-veteran"]["attacks"]], ["Longsword", "Shortsword", "Heavy Crossbow"])

        # Printed skill totals are allowlisted, as night hag and priest.
        validator = (ROOT / "tools/validate/validate_packs.py").read_text(encoding="utf-8")
        self.assertIn('("srd51.monster.half_red_dragon_veteran", "athletics"): 5,', validator)
        self.assertIn('("srd51.monster.half_red_dragon_veteran", "perception"): 2,', validator)

        for idx in ("mage",):
            self.assertNotIn(idx, TABLE)
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)

    def test_wy2_metallic_wyrmlings(self):
        # Wave-1 batch WY2: brass, copper, bronze, silver and gold dragon wyrmlings.
        # All five are monster@7 so the second breath can share the damage breath's recharge.
        # No new Deferred rows. Count headings stay at main's 231/4.
        # The damage breath is the mechanical save_effect. Brass Sleep Breath, silver Paralyzing Breath,
        # bronze Repulsion Breath, copper Slowing Breath, and gold Weakening Breath are cone save_effects
        # that share that recharge (CONTENT_CONVENTIONS 29).
        # Bronze and gold Amphibious is description-only (black wyrmling).
        # None of the five SRD blocks prints Keen Hearing, Keen Sight, or Keen Smell.

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        note = (
            "Descriptive only: Breath Weapons is one shared recharge, and shared recharge is not two actions "
            "(CONTENT_CONVENTIONS 29)."
        )
        wyrmlings = {
            # idx: (alignment, AC, natural base, HP, formula, speed, abilities, saves, skills, immunity, CR, XP,
            #       bite to-hit, bite dice, breath id, breath name, save, area, breath dice,
            #       second id, second sentence fragment, amphibious)
            "brass-dragon-wyrmling": ("chaotic good", 16, 16, 16, "3d8+3", {"walk": 30, "burrow": 15, "fly": 60},
                                      (15, 10, 13, 10, 11, 13), {"dex": 2, "con": 3, "wis": 2, "cha": 3},
                                      {"perception": 4, "stealth": 2}, "fire", "1", 200, 4, "1d10+2",
                                      "fire_breath", "Fire Breath", {"ability": "dex", "dc": 11},
                                      {"shape": "line", "size_ft": 20, "width_ft": 5}, "4d6",
                                      "sleep_breath", "fall unconscious for 1 minute", False),
            "copper-dragon-wyrmling": ("chaotic good", 16, 15, 22, "4d8+4", {"walk": 30, "climb": 30, "fly": 60},
                                       (15, 12, 13, 14, 11, 13), {"dex": 3, "con": 3, "wis": 2, "cha": 3},
                                       {"perception": 4, "stealth": 3}, "acid", "1", 200, 4, "1d10+2",
                                       "acid_breath", "Acid Breath", {"ability": "dex", "dc": 11},
                                       {"shape": "line", "size_ft": 20, "width_ft": 5}, "4d8",
                                       "slowing_breath", "its speed is halved", False),
            "bronze-dragon-wyrmling": ("lawful good", 17, 17, 32, "5d8+10", {"walk": 30, "fly": 60, "swim": 30},
                                       (17, 10, 15, 12, 11, 15), {"dex": 2, "con": 4, "wis": 2, "cha": 4},
                                       {"perception": 4, "stealth": 2}, "lightning", "2", 450, 5, "1d10+3",
                                       "lightning_breath", "Lightning Breath", {"ability": "dex", "dc": 12},
                                       {"shape": "line", "size_ft": 40, "width_ft": 5}, "3d10",
                                       "repulsion_breath", "pushed 30 feet away from the dragon", True),
            "silver-dragon-wyrmling": ("lawful good", 17, 17, 45, "6d8+18", {"walk": 30, "fly": 60},
                                       (19, 10, 17, 12, 11, 15), {"dex": 2, "con": 5, "wis": 2, "cha": 4},
                                       {"perception": 4, "stealth": 2}, "cold", "2", 450, 6, "1d10+4",
                                       "cold_breath", "Cold Breath", {"ability": "con", "dc": 13},
                                       {"shape": "cone", "size_ft": 15}, "4d8",
                                       "paralyzing_breath", "be paralyzed for 1 minute", False),
            "gold-dragon-wyrmling": ("lawful good", 17, 15, 60, "8d8+24", {"walk": 30, "fly": 60, "swim": 30},
                                     (19, 14, 17, 14, 11, 16), {"dex": 4, "con": 5, "wis": 2, "cha": 5},
                                     {"perception": 4, "stealth": 4}, "fire", "3", 700, 6, "1d10+4",
                                     "fire_breath", "Fire Breath", {"ability": "dex", "dc": 13},
                                     {"shape": "cone", "size_ft": 15}, "4d10",
                                     "weakening_breath", "disadvantage on Strength-based attack rolls", True),
        }
        for idx, (align, ac, base, hp, roll, speed, ab, saves, skills, imm, cr, xp,
                  th, bite_dice, bid, bname, save, area, bdice, sid, fragment, amph) in wyrmlings.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual(d["derive"], True)
                self.assertEqual(d["$schema"], "monster@7")
                self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]), ("medium", "dragon", align, 0))
                self.assertNotIn("tags", d)
                self.assertNotIn("equipment", d)
                self.assertEqual(d["armor_class"], {"value": ac, "note": "natural armor"})
                self.assertEqual(d["natural_armor"], {"base": base, "dex": True})
                self.assertEqual(d["hit_points"], {"average": hp, "formula": roll})
                self.assertEqual(d["speed"], speed)
                self.assertEqual(tuple(d["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")), ab)
                self.assertEqual(d["saving_throws"], saves)
                self.assertEqual(d["skills"], skills)
                self.assertEqual(d["damage_immunities"], [imm])
                self.assertNotIn("damage_resistances", d)
                self.assertNotIn("condition_immunities", d)
                self.assertEqual(d["senses"], {"blindsight": 10, "darkvision": 60, "passive_perception": 14})
                self.assertNotIn("keen_senses", d)
                self.assertFalse(any(t.get("effect", {}).get("kind") == "keen_senses" for t in d.get("traits", [])))
                self.assertEqual(d["languages"], ["Draconic"])
                self.assertEqual(d["challenge"], {"rating": cr, "xp": xp})
                self.assertEqual(d["proficiency_bonus"], 2)
                self.assertEqual([a["id"] for a in d["actions"]], ["bite", bid, sid])
                bite = act(idx, "bite")
                self.assertEqual(bite["natural"], {"dice": "1d10", "ability": "str"})
                self.assertNotIn("attack_bonus", bite)
                self.assertEqual((bite["kind"], bite["to_hit"], bite["reach"], bite["targets"], bite["damage"]),
                                 ("melee_weapon_attack", th, 5, 1, [{"dice": bite_dice, "type": "piercing"}]))
                self.assertEqual(len(bite["damage"]), 1)
                breath = act(idx, bid)
                self.assertEqual(breath["name"], bname)
                self.assertEqual(breath["kind"], "save_effect")
                self.assertEqual(breath["save"], save)
                self.assertEqual(breath["origin"], "self")
                self.assertEqual(breath["area"], area)
                self.assertEqual(breath["damage"], [{"dice": bdice, "type": imm}])
                self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))
                self.assertNotIn("apply", breath)
                self.assertIn("half as much damage on a successful one", breath["description"])
                self.assertNotIn("(Recharge", breath["name"])
                second = act(idx, sid)
                self.assertIn(fragment, second["description"])
                if sid in ("sleep_breath", "paralyzing_breath", "repulsion_breath", "slowing_breath", "weakening_breath"):
                    self.assertEqual(second["kind"], "save_effect")
                    self.assertEqual(second["origin"], "self")
                    self.assertEqual(second["area"]["shape"], "cone")
                    self.assertEqual(second["usage"], {"kind": "recharge", "min": 5})
                    self.assertEqual(second["shares_recharge_with"], bid)
                    self.assertNotIn("Descriptive only", second["description"])
                    if sid == "sleep_breath":
                        self.assertEqual(second["save"]["ability"], "con")
                        self.assertIs(second["ends_on_damage"], True)
                        self.assertEqual(second["apply"][0]["condition"], "unconscious")
                    elif sid == "paralyzing_breath":
                        self.assertEqual(second["save"]["ability"], "con")
                        self.assertEqual(second["apply"][0]["condition"], "paralyzed")
                        self.assertEqual(second["apply"][0]["repeat_save"], "end_of_turn")
                    elif sid == "repulsion_breath":
                        self.assertEqual(second["save"], {"ability": "str", "dc": 12})
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 30})
                        self.assertEqual(second["forced_move"], {"feet": 30})
                        self.assertNotIn("apply", second)
                        self.assertNotIn("damage", second)
                        self.assertNotIn("on_success", second)
                    elif sid == "slowing_breath":
                        self.assertEqual(second["save"], {"ability": "con", "dc": 11})
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 15})
                        self.assertIs(second["slow"], True)
                        self.assertIn("its speed is halved", second["description"])
                        self.assertNotIn("apply", second)
                    else:
                        self.assertEqual(second["save"], {"ability": "str", "dc": 13})
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 15})
                        self.assertIs(second["weaken"], True)
                        self.assertIn("disadvantage on Strength-based attack rolls", second["description"])
                        self.assertNotIn("apply", second)
                    self.assertEqual(sum(1 for a in d["actions"] if a.get("usage", {}).get("kind") == "recharge"), 2)
                else:
                    self.assertEqual(second["kind"], "special")
                    self.assertEqual(set(second), {"id", "name", "kind", "description"})
                    self.assertIn(note, second["description"])
                    self.assertNotIn("effect", second)
                    self.assertNotIn("usage", second)
                    self.assertNotIn("save", second)
                    self.assertNotIn("area", second)
                    self.assertNotIn("apply", second)
                    self.assertEqual(sum(1 for a in d["actions"] if a.get("usage", {}).get("kind") == "recharge"), 1)
                self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite"])
                if amph:
                    self.assertEqual(d["traits"], [{
                        "id": "amphibious", "name": "Amphibious",
                        "description": "The dragon can breathe air and water.",
                    }])
                else:
                    self.assertNotIn("traits", d)
        # Printed "an 20-foot line" is kept (PDF and a6212be agree). Not the adult-brass "a 60-foot" normalization.
        for idx, bid in (("brass-dragon-wyrmling", "fire_breath"), ("copper-dragon-wyrmling", "acid_breath")):
            desc = act(idx, bid)["description"]
            self.assertIn("an 20-foot line", desc)
            self.assertNotIn("a 20-foot line", desc)
        # a6212be lists 100 XP. SRD 5.1 prints Challenge 1 (200 XP).
        self.assertEqual(TABLE["brass-dragon-wyrmling"]["xp"], 100)
        self.assertEqual(load("brass-dragon-wyrmling")["challenge"]["xp"], 200)

        for idx in ("mage",):
            self.assertNotIn(idx, TABLE)
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)

    def test_cr7_batch_w(self):
        # CR 7 batch W, from tip 5ccd71cc (188/18). Oni is a partial: Change Shape, Innate
        # Spellcasting, and Regeneration stay description only. Multiattack is claw x2 or
        # glaive x2 only. Shield guardian joins the deferred list (191/19, after Batch V 190/18).

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        oni = load("oni")
        self.assertEqual((oni["size"], oni["type"], oni["alignment"], oni["hands"]),
                         ("large", "giant", "lawful evil", 2))
        self.assertNotIn("natural_armor", oni)
        self.assertNotIn("shapechanger", oni)
        self.assertNotIn("spellcasting", oni)
        self.assertEqual(oni["armor_class"]["value"], 16)
        self.assertEqual(oni["armor_class"]["note"], "chain mail")
        self.assertEqual(oni["hit_points"], {"average": 110, "formula": "13d10+39"})
        self.assertEqual(oni["speed"], {"walk": 30, "fly": 30})
        self.assertNotIn("hover", oni["speed"])
        self.assertEqual(oni["abilities"], {"str": 19, "dex": 11, "con": 16, "int": 14, "wis": 12, "cha": 15})
        self.assertEqual(oni["saving_throws"], {"dex": 3, "con": 6, "wis": 4, "cha": 5})
        # Arcana +5 is proficiency (Int +2 and PB 3). Perception +4 is proficiency (Wis +1 and PB 3).
        # Deception +8 is expertise (Cha +2 and 2×PB). None of those totals need PRINTED_SKILL_TOTALS.
        self.assertEqual(oni["skills"], {"arcana": 5, "deception": 8, "perception": 4})
        self.assertNotIn("passive_perception_reason", oni)
        self.assertEqual(oni["senses"], {"darkvision": 60, "passive_perception": 14})
        self.assertEqual(oni["languages"], ["Common", "Giant"])
        self.assertEqual(oni["proficiency_bonus"], 3)
        self.assertEqual(oni["weapon_dice_multiplier"], 2)
        self.assertEqual([e["item"] for e in oni["equipment"]], ["srd51.item.chain_mail", "srd51.item.glaive"])
        self.assertTrue(all(e.get("equipped") is True for e in oni["equipment"]))
        innate = trait("oni", "innate_spellcasting")
        self.assertNotIn("effect", innate)
        self.assertIn("Charisma (spell save DC 13)", innate["description"])
        self.assertIn("darkness, invisibility", innate["description"])
        self.assertIn("charm person, cone of cold, gaseous form, sleep", innate["description"])
        self.assertIn("this innate list is not authored yet", innate["description"])
        self.assertEqual(trait("oni", "magic_weapons")["effect"], {"kind": "magic_weapons"})
        self.assertEqual(trait("oni", "magic_weapons")["description"], "The oni's weapon attacks are magical.")
        regen = trait("oni", "regeneration")
        self.assertNotIn("effect", regen)
        self.assertIn("regains 10 hit points", regen["description"])
        self.assertIn("at least 1 hit point", regen["description"])
        self.assertIn("not troll `regen`", regen["description"])
        self.assertEqual(opts("oni"), {
            "claw_x2": ["claw", "claw"],
            "glaive_x2": ["glaive", "glaive"],
        })
        self.assertEqual(len(opts("oni")), 2)
        self.assertFalse(any("claw" in seq and "glaive" in seq for seq in opts("oni").values()))
        self.assertIn("either with its claws or its glaive", trait("oni", "multiattack")["description"])
        claw = act("oni", "claw")
        self.assertEqual(claw["name"], "Claw (Oni Form Only)")
        self.assertEqual(claw["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(claw["ability"], "str")
        self.assertNotIn("attack_bonus", claw)
        self.assertNotIn("damage_override", claw)
        self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                         (7, 5, [{"dice": "1d8+4", "type": "slashing"}]))
        glaive = act("oni", "glaive")
        self.assertEqual((glaive["weapon"], glaive["use"], glaive["ability"], glaive["to_hit"], glaive["reach"]),
                         ("srd51.item.glaive", "two_hands", "str", 7, 10))
        self.assertNotIn("attack_bonus", glaive)
        self.assertNotIn("damage_override", glaive)
        self.assertEqual(glaive["damage"], [{"dice": "2d10+4", "type": "slashing"}])
        self.assertIn("9 (1d10 + 4)", glaive["description"])
        self.assertIn("2d10 + 4", glaive["description"])
        self.assertNotIn("descriptive only", glaive["description"])
        self.assertNotIn("10 (1d10 + 4)", glaive["description"])
        change = trait("oni", "change_shape")
        self.assertEqual(change["effect"]["kind"], "shapechanger")
        self.assertIs(change["effect"]["trait"], False)
        self.assertNotIn("change_shape", [a["id"] for a in oni["actions"]])
        self.assertEqual([a["id"] for a in oni["actions"]], ["claw", "glaive"])
        self.assertEqual([a["name"] for a in TABLE["oni"]["attacks"]], ["Claw (Oni Form Only)", "Glaive"])

        self.assertNotIn("oni", DEFERRED)
        self.assertNotIn("shield-guardian", DEFERRED)
        self.assertIn("shield-guardian", TABLE)
        self.assertTrue((PACK / "monsters" / "shield_guardian.json").exists())


    def test_troll_regen_content(self):
        """Phase B: srd51.monster.troll is the only regen, with keen_senses smell. Oni and vampire spawn stay off regen."""
        troll = load("troll")
        self.assertEqual((troll["$schema"], troll["derive"], troll["id"]), ("monster@5", True, "srd51.monster.troll"))
        self.assertEqual((troll["size"], troll["type"], troll["alignment"], troll["hands"]),
                         ("large", "giant", "chaotic evil", 0))
        self.assertEqual(troll["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(troll["armor_class"], {"value": 15, "note": "natural armor"})
        self.assertEqual(troll["hit_points"], {"average": 84, "formula": "8d10+40"})
        self.assertEqual(troll["speed"], {"walk": 30})
        self.assertEqual(troll["abilities"], {"str": 18, "dex": 13, "con": 20, "int": 7, "wis": 9, "cha": 7})
        self.assertEqual(troll["skills"], {"perception": 2})
        self.assertEqual(troll["senses"], {"darkvision": 60, "passive_perception": 12})
        self.assertEqual(troll["languages"], ["Giant"])
        self.assertEqual(troll["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(troll["proficiency_bonus"], 3)
        traits = {t["id"]: t for t in troll["traits"]}
        self.assertEqual(traits["keen_smell"]["effect"], {"kind": "keen_senses", "senses": ["smell"]})
        self.assertEqual(traits["keen_smell"]["description"],
                         "The troll has advantage on Wisdom (Perception) checks that rely on smell.")
        self.assertEqual(traits["regeneration"]["effect"],
                         {"kind": "regen", "amount": 10, "suppressed_by": ["acid", "fire"]})
        self.assertIn("regains 10 hit points", traits["regeneration"]["description"])
        self.assertIn("acid or fire", traits["regeneration"]["description"])
        self.assertIn("starts its turn with 0 hit points", traits["regeneration"]["description"])
        self.assertEqual(
            {o["id"]: o["attacks"] for o in traits["multiattack"]["effect"]["options"]},
            {"bite_claws": ["bite", "claw", "claw"]},
        )
        bite, claw = troll["actions"]
        self.assertEqual(bite["natural"], {"dice": "1d6", "ability": "str"})
        self.assertEqual(claw["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]),
                         (7, 5, [{"dice": "1d6+4", "type": "piercing"}]))
        self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                         (7, 5, [{"dice": "2d6+4", "type": "slashing"}]))
        self.assertNotIn("attack_bonus", bite)
        self.assertNotIn("attack_bonus", claw)
        self.assertEqual([a["name"] for a in TABLE["troll"]["attacks"]], ["Bite", "Claw"])
        self.assertNotIn("troll", DEFERRED)

        regen_ids = []
        for path in sorted((PACK / "monsters").glob("*.json")):
            doc = json.loads(path.read_text(encoding="utf-8"))
            for trait in doc.get("traits", []):
                if trait.get("effect", {}).get("kind") == "regen":
                    regen_ids.append((doc["id"], trait["effect"]))
        self.assertEqual(regen_ids, [("srd51.monster.troll",
                                      {"kind": "regen", "amount": 10, "suppressed_by": ["acid", "fire"]})])
        for idx in ("oni", "vampire-spawn"):
            regen = {t["id"]: t for t in load(idx)["traits"]}["regeneration"]
            self.assertNotIn("effect", regen)
        sg_regen = {t["id"]: t for t in load("shield-guardian")["traits"]}["regeneration"]
        self.assertEqual(sg_regen["effect"], {"kind": "regain", "amount": 10})
        self.assertNotEqual(sg_regen["effect"]["kind"], "regen")

    def test_chuul_tentacles_rider(self):
        # B3b: Tentacles is the free Multiattack rider, not its own action. Pincer size and count are data.
        chuul = load("chuul")
        self.assertEqual((chuul["size"], chuul["type"], chuul["alignment"], chuul["hands"]),
                         ("large", "aberration", "chaotic evil", 0))
        self.assertEqual(chuul["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(chuul["armor_class"]["value"], 16)
        self.assertEqual(chuul["skills"], {"perception": 4})
        self.assertEqual(chuul["languages"], ["understands Deep Speech but can't speak"])
        traits = {t["id"]: t for t in chuul["traits"]}
        self.assertNotIn("effect", traits["amphibious"])
        self.assertNotIn("effect", traits["sense_magic"])
        opt = traits["multiattack"]["effect"]["options"][0]
        self.assertEqual(opt, {"id": "pincers", "attacks": ["pincer", "pincer"], "free_rider": "tentacles"})
        pincer = {a["id"]: a for a in chuul["actions"]}["pincer"]
        self.assertEqual(pincer["on_hit"], [{
            "kind": "grapple", "escape_dc": 14, "max_grapples": 2, "max_size": "large",
        }])
        tent = {a["id"]: a for a in chuul["actions"]}["tentacles"]
        self.assertEqual(tent["kind"], "save_effect")
        self.assertIs(tent["rider_only"], True)
        self.assertEqual(tent["save"], {"ability": "con", "dc": 13})
        self.assertEqual(tent["range_ft"], 10)
        self.assertEqual(tent["target_requires_any"], ["grappled_by_self"])
        self.assertNotIn("targets", tent)
        self.assertEqual(tent["apply"], [{
            "condition": "poisoned",
            "while": "paralyzed",
            "duration": {"kind": "rounds", "n": 10},
            "repeat_save": "end_of_turn",
        }])
        self.assertEqual([a["name"] for a in TABLE["chuul"]["attacks"]], ["Pincer"])

    def test_gorgon_area_petrify(self):
        # B4: Petrifying Breath is the gaze path on an area save_effect. Trampling Charge is the
        # gore's on_hit. Bonus-action hooves stays a partial (lion / tiger Pounce).
        g = load("gorgon")
        self.assertEqual((g["size"], g["type"], g["alignment"], g["hands"]),
                         ("large", "monstrosity", "unaligned", 0))
        self.assertEqual(g["natural_armor"], {"base": 19, "dex": True})
        self.assertEqual(g["armor_class"]["value"], 19)
        self.assertEqual(g["hit_points"], {"average": 114, "formula": "12d10+48"})
        self.assertEqual(g["speed"], {"walk": 40})
        self.assertEqual(g["abilities"], {"str": 20, "dex": 11, "con": 18, "int": 2, "wis": 12, "cha": 7})
        self.assertEqual(g["skills"], {"perception": 4})
        self.assertEqual(g["condition_immunities"], ["petrified"])
        self.assertEqual(g["senses"], {"darkvision": 60, "passive_perception": 14})
        self.assertEqual(g["languages"], [])
        self.assertEqual(g["proficiency_bonus"], 3)
        self.assertNotIn("gorgon", DEFERRED)
        traits = {t["id"]: t for t in g["traits"]}
        self.assertNotIn("effect", traits["trampling_charge"])
        self.assertIn("bonus action", traits["trampling_charge"]["description"])
        self.assertNotIn("Descriptive only", traits["trampling_charge"]["description"])
        acts = {a["id"]: a for a in g["actions"]}
        gore, hooves, breath = acts["gore"], acts["hooves"], acts["petrifying_breath"]
        self.assertEqual(gore["natural"], {"dice": "2d12", "ability": "str"})
        self.assertEqual((gore["to_hit"], gore["reach"], gore["damage"]),
                         (8, 5, [{"dice": "2d12+5", "type": "piercing"}]))
        w20 = [{"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}]
        self.assertEqual(gore["on_hit"], [
            {"kind": "save_condition", "save": {"ability": "str", "dc": 16}, "apply": [{"condition": "prone"}], "when": w20},
            {"kind": "bonus_attack", "attack_id": "hooves", "if_target_prone": True, "when": w20}])
        self.assertEqual(hooves["natural"], {"dice": "2d10", "ability": "str"})
        self.assertEqual((hooves["to_hit"], hooves["damage"]),
                         (8, [{"dice": "2d10+5", "type": "bludgeoning"}]))
        self.assertNotIn("on_hit", hooves)
        self.assertNotIn("target_requires_any", hooves)
        self.assertEqual(breath["kind"], "save_effect")
        self.assertEqual(breath["save"], {"ability": "con", "dc": 13})
        self.assertEqual(breath["area"], {"shape": "cone", "size_ft": 30})
        self.assertEqual(breath["apply"], [{"condition": "restrained", "repeat_save": "end_of_turn"}])
        self.assertEqual((breath["escalates"], breath["escalate_to"], breath["escalate_margin"]),
                         (True, "petrified", 0))
        self.assertEqual(breath["usage"], {"kind": "recharge", "min": 5})
        self.assertNotIn("damage", breath)
        self.assertEqual([a["name"] for a in TABLE["gorgon"]["attacks"]], ["Gore", "Hooves"])

    def test_otyugh(self):
        # Bite disease is the §36 schedule. Tentacle Slam is a standalone grappled_by_self save,
        # not chuul's free rider. Limited Telepathy stays descriptive. Cure spells stay unwired.
        o = load("otyugh")
        self.assertEqual((o["$schema"], o["derive"], o["id"]), ("monster@5", True, "srd51.monster.otyugh"))
        self.assertEqual((o["size"], o["type"], o["alignment"], o["hands"]),
                         ("large", "aberration", "neutral", 0))
        self.assertEqual(o["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(o["armor_class"], {"value": 14, "note": "natural armor"})
        self.assertEqual(o["hit_points"], {"average": 114, "formula": "12d10+48"})
        self.assertEqual(o["speed"], {"walk": 30})
        self.assertEqual(o["abilities"], {"str": 16, "dex": 11, "con": 19, "int": 6, "wis": 13, "cha": 6})
        self.assertEqual(o["saving_throws"], {"con": 7})
        self.assertNotIn("skills", o)
        self.assertEqual(o["senses"], {"darkvision": 120, "passive_perception": 11})
        self.assertEqual(o["languages"], ["Otyugh"])
        self.assertEqual(o["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(o["proficiency_bonus"], 3)
        self.assertNotIn("otyugh", DEFERRED)
        traits = {t["id"]: t for t in o["traits"]}
        self.assertNotIn("effect", traits["limited_telepathy"])
        self.assertIn("doesn't allow the receiving creature", traits["limited_telepathy"]["description"])
        self.assertEqual(traits["multiattack"]["effect"]["options"], [{
            "id": "bite_tentacles",
            "attacks": ["bite", "tentacle", "tentacle"],
        }])
        self.assertNotIn("free_rider", traits["multiattack"]["effect"]["options"][0])
        acts = {a["id"]: a for a in o["actions"]}
        bite, tent, slam = acts["bite"], acts["tentacle"], acts["tentacle_slam"]
        self.assertEqual(bite["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(bite["ability"], "str")
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]),
                         (6, 5, [{"dice": "2d8+3", "type": "piercing"}]))
        self.assertEqual(bite["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 15},
            "apply": [{"condition": "poisoned", "duration": {"kind": "until_cured"}}],
            "disease": {"every_hours": 24, "hp_max": "1d10"},
        }])
        self.assertNotIn("damage", bite["on_hit"][0])
        self.assertEqual(tent["natural"], {"dice": "1d8", "ability": "str"})
        self.assertEqual(tent["ability"], "str")
        self.assertEqual((tent["to_hit"], tent["reach"], tent["damage"]),
                         (6, 10, [
                             {"dice": "1d8+3", "type": "bludgeoning"},
                             {"dice": "1d8", "type": "piercing"},
                         ]))
        self.assertEqual(tent["on_hit"], [{
            "kind": "grapple",
            "escape_dc": 13,
            "restrains": True,
            "max_grapples": 2,
            "max_size": "medium",
        }])
        self.assertEqual(slam["kind"], "save_effect")
        self.assertNotIn("rider_only", slam)
        self.assertNotIn("area", slam)
        self.assertEqual(slam["save"], {"ability": "con", "dc": 14})
        self.assertEqual(slam["range_ft"], 10)
        self.assertEqual(slam["targets"], 2)
        self.assertEqual(slam["target_requires_any"], ["grappled_by_self"])
        self.assertEqual(slam["damage"], [{"dice": "2d6+3", "type": "bludgeoning"}])
        self.assertEqual(slam["on_success"], "half")
        self.assertEqual(slam["apply"], [{
            "condition": "stunned",
            "duration": {"kind": "until_end_of_caster_next_turn"},
        }])
        self.assertEqual([a["name"] for a in TABLE["otyugh"]["attacks"]], ["Bite", "Tentacle"])
        dog = load("death-dog")["actions"][0]["on_hit"][0]
        self.assertNotIn("disease", dog)

    def test_air_elemental(self):
        # Air Form is the air_form id (§39). Whirlwind is the whirlwind action (§40).
        # The 1-inch gap and the built-in AI's non-use stay description only.
        air = load("air-elemental")
        self.assertEqual((air["$schema"], air["derive"], air["id"]),
                         ("monster@5", True, "srd51.monster.air_elemental"))
        self.assertEqual((air["size"], air["type"], air["alignment"], air["hands"]),
                         ("large", "elemental", "neutral", 0))
        self.assertNotIn("natural_armor", air)
        self.assertEqual(air["armor_class"], {"value": 15})
        self.assertEqual(air["hit_points"], {"average": 90, "formula": "12d10+24"})
        self.assertEqual(air["speed"], {"walk": 0, "fly": 90, "hover": True})
        self.assertEqual(air["abilities"], {"str": 14, "dex": 20, "con": 14, "int": 6, "wis": 10, "cha": 6})
        self.assertEqual(air["damage_resistances"], ["lightning", "thunder"])
        self.assertEqual(air["damage_immunities"], ["poison"])
        self.assertNotIn("damage_vulnerabilities", air)
        self.assertEqual(air["condition_immunities"], [
            "exhaustion", "grappled", "paralyzed", "petrified", "poisoned", "prone", "restrained", "unconscious",
        ])
        self.assertEqual(air["senses"], {"darkvision": 60, "passive_perception": 10})
        self.assertEqual(air["languages"], ["Auran"])
        self.assertEqual(air["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(air["proficiency_bonus"], 3)
        self.assertNotIn("air-elemental", DEFERRED)
        traits = {t["id"]: t for t in air["traits"]}
        self.assertEqual(traits["damage_resistances_nonmagical"]["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertNotIn("effect", traits["air_form"])
        self.assertEqual(traits["air_form"]["name"], "Air Form")
        self.assertIn("1 inch", traits["air_form"]["description"])
        self.assertIn("accepted as final (Zach, Dec 1 2026)", traits["air_form"]["description"])
        self.assertEqual(traits["multiattack"]["effect"]["options"], [{
            "id": "slam_x2",
            "attacks": ["slam", "slam"],
        }])
        acts = {a["id"]: a for a in air["actions"]}
        slam, whirl = acts["slam"], acts["whirlwind"]
        self.assertEqual(slam["kind"], "melee_weapon_attack")
        self.assertEqual(slam["natural"], {"dice": "2d8", "ability": "dex"})
        self.assertEqual(slam["ability"], "dex")
        self.assertNotIn("attack_bonus", slam)
        self.assertNotIn("on_hit", slam)
        self.assertEqual((slam["to_hit"], slam["reach"], slam["damage"]),
                         (8, 5, [{"dice": "2d8+5", "type": "bludgeoning"}]))
        self.assertEqual(whirl["kind"], "whirlwind")
        self.assertEqual(whirl["save"], {"ability": "str", "dc": 13})
        self.assertEqual(whirl["damage"], [{"dice": "3d8+2", "type": "bludgeoning"}])
        self.assertEqual(whirl["fling_ft"], 20)
        self.assertEqual(whirl["impact"], {"dice": "1d6", "per_ft": 10, "type": "bludgeoning"})
        self.assertEqual(whirl["impact_save"], {"ability": "dex", "dc": 13})
        self.assertEqual(whirl["usage"], {"kind": "recharge", "min": 4})
        self.assertNotIn("on_success", whirl)
        self.assertNotIn("apply", whirl)
        self.assertIn("isn't flung away or knocked prone", whirl["description"])
        self.assertIn("built-in AI does not use", whirl["description"])
        self.assertEqual([a["id"] for a in air["actions"]], ["slam", "whirlwind"])
        self.assertEqual([a["name"] for a in TABLE["air-elemental"]["attacks"]], ["Slam"])


    def test_bulette(self):
        # Deadly Leap is the deadly_leap action (CONTENT_CONVENTIONS §38). The packets are the
        # SRD 5.1 print (a6212be): 3d6+4 bludgeoning and 3d6+4 slashing. Standing Leap is the
        # leap distances (CONTENT_CONVENTIONS §82). The built-in AI does not leap. Burrow is the speed entry.
        b = load("bulette")
        self.assertEqual((b["$schema"], b["derive"], b["id"]),
                         ("monster@5", True, "srd51.monster.bulette"))
        self.assertEqual((b["size"], b["type"], b["alignment"], b["hands"]),
                         ("large", "monstrosity", "unaligned", 0))
        self.assertEqual(b["natural_armor"], {"base": 17, "dex": True})
        self.assertEqual(b["armor_class"], {"value": 17, "note": "natural armor"})
        self.assertEqual(b["hit_points"], {"average": 94, "formula": "9d10+45"})
        self.assertEqual(b["speed"], {"walk": 40, "burrow": 40})
        self.assertEqual(b["abilities"], {"str": 19, "dex": 11, "con": 21, "int": 2, "wis": 10, "cha": 5})
        self.assertEqual(b["skills"], {"perception": 6})
        self.assertNotIn("saving_throws", b)
        self.assertNotIn("damage_resistances", b)
        self.assertNotIn("damage_immunities", b)
        self.assertNotIn("damage_vulnerabilities", b)
        self.assertNotIn("condition_immunities", b)
        self.assertEqual(b["senses"], {"darkvision": 60, "tremorsense": 60, "passive_perception": 16})
        self.assertEqual(b["languages"], [])
        self.assertEqual(b["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(b["proficiency_bonus"], 3)
        self.assertNotIn("bulette", DEFERRED)
        traits = {t["id"]: t for t in b["traits"]}
        self.assertEqual(set(traits), {"standing_leap"})
        self.assertNotIn("effect", traits["standing_leap"])
        self.assertEqual(traits["standing_leap"]["name"], "Standing Leap")
        self.assertIn("30 ft.", traits["standing_leap"]["description"])
        self.assertIn("15 ft.", traits["standing_leap"]["description"])
        self.assertEqual(traits["standing_leap"]["leap"], {"long_ft": 30, "high_ft": 15, "needs_run": False})
        acts = {a["id"]: a for a in b["actions"]}
        bite, leap = acts["bite"], acts["deadly_leap"]
        self.assertEqual(bite["kind"], "melee_weapon_attack")
        self.assertEqual(bite["natural"], {"dice": "4d12", "ability": "str"})
        self.assertEqual(bite["ability"], "str")
        self.assertNotIn("attack_bonus", bite)
        self.assertNotIn("on_hit", bite)
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]),
                         (7, 5, [{"dice": "4d12+4", "type": "piercing"}]))
        self.assertEqual(leap["kind"], "deadly_leap")
        self.assertEqual(leap["jump_ft"], 15)
        self.assertEqual(leap["save"], {"ability": "str", "dc": 16})
        self.assertEqual(leap["save_alt"], "dex")
        self.assertEqual(leap["damage"], [
            {"dice": "3d6+4", "type": "bludgeoning"},
            {"dice": "3d6+4", "type": "slashing"},
        ])
        self.assertEqual(leap["push_ft"], 5)
        self.assertNotIn("on_success", leap)
        self.assertNotIn("apply", leap)
        self.assertNotIn("usage", leap)
        self.assertIn("3d6 + 4", leap["description"])
        self.assertIn("slashing", leap["description"])
        self.assertIn("built-in AI does not leap", leap["description"])
        self.assertEqual([a["id"] for a in b["actions"]], ["bite", "deadly_leap"])
        self.assertEqual([a["name"] for a in TABLE["bulette"]["attacks"]], ["Bite"])

    def test_roper(self):
        # Reel is the pull action (CONTENT_CONVENTIONS §35). Tendril is a damageless restraining
        # grapple (no_damage, not the vampire spawn choice). Grasping Tendrils as objects, the
        # Strength-check disadvantage, and Reel between the tendrils and the bite stay description only.
        r = load("roper")
        self.assertEqual((r["$schema"], r["derive"], r["id"]),
                         ("monster@5", True, "srd51.monster.roper"))
        self.assertEqual((r["size"], r["type"], r["alignment"], r["hands"]),
                         ("large", "monstrosity", "neutral evil", 0))
        self.assertEqual(r["natural_armor"], {"base": 21, "dex": True})
        self.assertEqual(r["armor_class"], {"value": 20, "note": "natural armor"})
        self.assertEqual(r["hit_points"], {"average": 93, "formula": "11d10+33"})
        self.assertEqual(r["speed"], {"walk": 10, "climb": 10})
        self.assertEqual(r["abilities"], {"str": 18, "dex": 8, "con": 17, "int": 7, "wis": 16, "cha": 6})
        self.assertEqual(r["skills"], {"perception": 6, "stealth": 5})
        self.assertNotIn("saving_throws", r)
        self.assertNotIn("damage_resistances", r)
        self.assertNotIn("damage_immunities", r)
        self.assertNotIn("damage_vulnerabilities", r)
        self.assertNotIn("condition_immunities", r)
        self.assertEqual(r["senses"], {"darkvision": 60, "passive_perception": 16})
        self.assertEqual(r["languages"], [])
        self.assertEqual(r["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(r["proficiency_bonus"], 3)
        self.assertNotIn("roper", DEFERRED)
        traits = {t["id"]: t for t in r["traits"]}
        self.assertEqual(set(traits), {"false_appearance", "grasping_tendrils", "spider_climb", "multiattack"})
        self.assertNotIn("effect", traits["false_appearance"])
        self.assertNotIn("effect", traits["grasping_tendrils"])
        self.assertNotIn("effect", traits["spider_climb"])
        self.assertIn("Descriptive only", traits["grasping_tendrils"]["description"])
        self.assertIn("AC 20", traits["grasping_tendrils"]["description"])
        self.assertNotIn("Descriptive only", traits["false_appearance"]["description"])
        self.assertNotIn("Descriptive only", traits["spider_climb"]["description"])
        self.assertEqual(traits["multiattack"]["effect"]["options"], [{
            "id": "tendrils_bite",
            "attacks": ["tendril", "tendril", "tendril", "tendril", "bite"],
        }])
        self.assertNotIn("free_rider", traits["multiattack"]["effect"]["options"][0])
        self.assertIn("not between", traits["multiattack"]["description"])
        acts = {a["id"]: a for a in r["actions"]}
        bite, tendril, reel = acts["bite"], acts["tendril"], acts["reel"]
        self.assertEqual(bite["kind"], "melee_weapon_attack")
        self.assertEqual(bite["natural"], {"dice": "4d8", "ability": "str"})
        self.assertEqual(bite["ability"], "str")
        self.assertNotIn("attack_bonus", bite)
        self.assertNotIn("on_hit", bite)
        self.assertEqual((bite["to_hit"], bite["reach"], bite["damage"]),
                         (7, 5, [{"dice": "4d8+4", "type": "piercing"}]))
        self.assertEqual(tendril["kind"], "melee_weapon_attack")
        self.assertNotIn("natural", tendril)
        self.assertNotIn("damage", tendril)
        self.assertNotIn("weapon", tendril)
        self.assertEqual(tendril["ability"], "str")
        self.assertEqual((tendril["to_hit"], tendril["reach"]), (7, 50))
        self.assertEqual(tendril["on_hit"], [{
            "kind": "grapple",
            "escape_dc": 15,
            "restrains": True,
            "no_damage": True,
            "max_grapples": 6,
        }])
        self.assertNotIn("instead_of_damage", tendril["on_hit"][0])
        self.assertNotIn("exclusive", tendril["on_hit"][0])
        self.assertNotIn("max_size", tendril["on_hit"][0])
        self.assertIn("description only", tendril["description"])
        self.assertEqual(reel["kind"], "pull")
        self.assertEqual(reel["feet"], 25)
        self.assertEqual(reel["targets"], 6)
        self.assertEqual(reel["target_requires_any"], ["grappled_by_self"])
        self.assertNotIn("damage", reel)
        self.assertNotIn("save", reel)
        self.assertIn("built-in AI does not use", reel["description"])
        self.assertEqual([a["id"] for a in r["actions"]], ["bite", "tendril", "reel"])
        self.assertEqual([a["name"] for a in TABLE["roper"]["attacks"]], ["Bite", "Tendril"])
        self.assertEqual(TABLE["roper"]["attacks"][1]["damage_options"], [])

    def test_shambling_mound(self):
        # Lightning Absorption is absorb (CONTENT_CONVENTIONS §43). Both-hits Engulf is
        # engulf_both_hits on Multiattack (CONTENT_CONVENTIONS §37), not a separate action.
        # The printed Constitution save is not rolled. Suffocation and contain-carry stay gaps.
        m = load("shambling-mound")
        self.assertEqual((m["$schema"], m["derive"], m["id"]),
                         ("monster@5", True, "srd51.monster.shambling_mound"))
        self.assertEqual((m["size"], m["type"], m["alignment"], m["hands"]),
                         ("large", "plant", "unaligned", 0))
        self.assertEqual(m["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(m["armor_class"], {"value": 15, "note": "natural armor"})
        self.assertEqual(m["hit_points"], {"average": 136, "formula": "16d10+48"})
        self.assertEqual(m["speed"], {"walk": 20, "swim": 20})
        self.assertEqual(m["abilities"], {"str": 18, "dex": 8, "con": 16, "int": 5, "wis": 10, "cha": 5})
        self.assertEqual(m["skills"], {"stealth": 2})
        self.assertNotIn("saving_throws", m)
        self.assertEqual(m["damage_resistances"], ["cold", "fire"])
        self.assertEqual(m["damage_immunities"], ["lightning"])
        self.assertNotIn("damage_vulnerabilities", m)
        self.assertEqual(m["condition_immunities"], ["blinded", "deafened", "exhaustion"])
        self.assertEqual(m["senses"], {"blindsight": 60, "passive_perception": 10})
        self.assertEqual(m["languages"], [])
        self.assertEqual(m["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(m["proficiency_bonus"], 3)
        self.assertNotIn("shambling-mound", DEFERRED)
        traits = {t["id"]: t for t in m["traits"]}
        self.assertEqual(set(traits), {"lightning_absorption", "multiattack"})
        self.assertEqual(traits["lightning_absorption"]["effect"], {"kind": "absorb", "by": ["lightning"]})
        self.assertIn("takes no damage", traits["lightning_absorption"]["description"])
        self.assertIn("does not zero the regain", traits["lightning_absorption"]["description"])
        opt = traits["multiattack"]["effect"]["options"]
        self.assertEqual(len(opt), 1)
        self.assertEqual(opt[0]["id"], "slams")
        self.assertEqual(opt[0]["attacks"], ["slam", "slam"])
        self.assertEqual(opt[0]["engulf_both_hits"], {
            "max_size": "medium",
            "escape_dc": 14,
            "while": "blinded",
            "damage": {"dice": "2d8+4", "type": "bludgeoning"},
        })
        self.assertNotIn("free_rider", opt[0])
        self.assertNotIn("count_dice", opt[0])
        self.assertIn("Constitution saving throw", traits["multiattack"]["description"])
        self.assertIn("not rolled", traits["multiattack"]["description"])
        self.assertIn("no sourced Grappled", traits["multiattack"]["description"])
        self.assertIn("not modelled", traits["multiattack"]["description"])
        acts = {a["id"]: a for a in m["actions"]}
        self.assertEqual(list(acts), ["slam"])
        slam = acts["slam"]
        self.assertEqual(slam["kind"], "melee_weapon_attack")
        self.assertEqual(slam["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(slam["ability"], "str")
        self.assertNotIn("attack_bonus", slam)
        self.assertNotIn("on_hit", slam)
        self.assertEqual((slam["to_hit"], slam["reach"], slam["damage"]),
                         (7, 5, [{"dice": "2d8+4", "type": "bludgeoning"}]))
        self.assertEqual([a["name"] for a in TABLE["shambling-mound"]["attacks"]], ["Slam"])
        self.assertFalse(any(a["name"] == "Engulf" for a in TABLE["shambling-mound"]["attacks"]))

    def test_invisible_stalker(self):
        # Invisibility is innate_invisibility (CONTENT_CONVENTIONS §44). Faultless Tracker
        # is description only. See Invisibility, Faerie Fire outlined, and Branding Smite
        # reveal_invisible versus a permanent holder stay open.
        s = load("invisible-stalker")
        self.assertEqual((s["$schema"], s["derive"], s["id"]),
                         ("monster@5", True, "srd51.monster.invisible_stalker"))
        self.assertEqual((s["size"], s["type"], s["alignment"], s["hands"]),
                         ("medium", "elemental", "neutral", 0))
        self.assertNotIn("natural_armor", s)
        self.assertEqual(s["armor_class"], {"value": 14})
        self.assertEqual(s["hit_points"], {"average": 104, "formula": "16d8+32"})
        self.assertEqual(s["speed"], {"walk": 50, "fly": 50, "hover": True})
        self.assertEqual(s["abilities"], {"str": 16, "dex": 19, "con": 14, "int": 10, "wis": 15, "cha": 11})
        self.assertEqual(s["skills"], {"perception": 8, "stealth": 10})
        self.assertNotIn("saving_throws", s)
        self.assertNotIn("damage_resistances", s)
        self.assertEqual(s["damage_immunities"], ["poison"])
        self.assertNotIn("damage_vulnerabilities", s)
        self.assertEqual(s["condition_immunities"], [
            "exhaustion", "grappled", "paralyzed", "petrified", "poisoned", "prone", "restrained", "unconscious"])
        self.assertEqual(s["senses"], {"darkvision": 60, "passive_perception": 18})
        self.assertEqual(s["languages"], ["Auran", "understands Common but doesn't speak it"])
        self.assertEqual(s["challenge"], {"rating": "6", "xp": 2300})
        self.assertEqual(s["proficiency_bonus"], 3)
        self.assertNotIn("invisible-stalker", DEFERRED)
        traits = {t["id"]: t for t in s["traits"]}
        self.assertEqual(set(traits), {
            "damage_resistances_nonmagical", "invisibility", "faultless_tracker", "multiattack"})
        self.assertEqual(traits["damage_resistances_nonmagical"]["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertEqual(traits["invisibility"]["effect"], {"kind": "innate_invisibility"})
        self.assertEqual(traits["invisibility"]["name"], "Invisibility")
        self.assertIn("The stalker is invisible.", traits["invisibility"]["description"])
        self.assertIn("Faultless Tracker is not this trait", traits["invisibility"]["description"])
        self.assertIn("not decided", traits["invisibility"]["description"])
        self.assertIn("Combat::hash", traits["invisibility"]["description"])
        self.assertIn("built-in AI is not changed", traits["invisibility"]["description"])
        self.assertIn("Heard or noticed hiding is not modelled", traits["invisibility"]["description"])
        self.assertNotIn("effect", traits["faultless_tracker"])
        self.assertIn("Descriptive only", traits["faultless_tracker"]["description"])
        self.assertIn("not a tracking mechanic", traits["faultless_tracker"]["description"])
        self.assertIn("direction and distance", traits["faultless_tracker"]["description"])
        self.assertEqual(traits["multiattack"]["effect"]["options"], [{
            "id": "slam_x2",
            "attacks": ["slam", "slam"],
        }])
        acts = {a["id"]: a for a in s["actions"]}
        self.assertEqual(list(acts), ["slam"])
        slam = acts["slam"]
        self.assertEqual(slam["kind"], "melee_weapon_attack")
        self.assertEqual(slam["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(slam["ability"], "str")
        self.assertNotIn("attack_bonus", slam)
        self.assertNotIn("on_hit", slam)
        self.assertEqual((slam["to_hit"], slam["reach"], slam["damage"]),
                         (6, 5, [{"dice": "2d6+3", "type": "bludgeoning"}]))
        self.assertEqual([a["name"] for a in TABLE["invisible-stalker"]["attacks"]], ["Slam"])

    def test_sea_hag(self):
        # Horrific Appearance is horrific_appearance (CONTENT_CONVENTIONS §45). Death Glare is
        # the save_effect keys (CONTENT_CONVENTIONS §46). Illusory Appearance is description only.
        # The SRD line has no Multiattack.
        s = load("sea-hag")
        self.assertEqual((s["$schema"], s["derive"], s["id"]),
                         ("monster@5", True, "srd51.monster.sea_hag"))
        self.assertEqual((s["size"], s["type"], s["alignment"], s["hands"]),
                         ("medium", "fey", "chaotic evil", 0))
        self.assertEqual(s["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(s["armor_class"], {"value": 14, "note": "natural armor"})
        self.assertEqual(s["hit_points"], {"average": 52, "formula": "7d8+21"})
        self.assertEqual(s["speed"], {"walk": 30, "swim": 40})
        self.assertEqual(s["abilities"], {"str": 16, "dex": 13, "con": 16, "int": 12, "wis": 12, "cha": 13})
        self.assertNotIn("saving_throws", s)
        self.assertNotIn("skills", s)
        self.assertNotIn("damage_resistances", s)
        self.assertNotIn("damage_immunities", s)
        self.assertNotIn("damage_vulnerabilities", s)
        self.assertNotIn("condition_immunities", s)
        self.assertEqual(s["senses"], {"darkvision": 60, "passive_perception": 11})
        self.assertEqual(s["languages"], ["Aquan", "Common", "Giant"])
        self.assertEqual(s["challenge"], {"rating": "2", "xp": 450})
        self.assertEqual(s["proficiency_bonus"], 2)
        self.assertNotIn("sea-hag", DEFERRED)
        traits = {t["id"]: t for t in s["traits"]}
        self.assertEqual(set(traits), {"amphibious", "horrific_appearance"})
        self.assertNotIn("effect", traits["amphibious"])
        self.assertEqual(traits["amphibious"]["description"], "The hag can breathe air and water.")
        self.assertEqual(traits["horrific_appearance"]["effect"], {
            "kind": "horrific_appearance",
            "radius_ft": 30,
            "save": {"ability": "wis", "dc": 11},
            "immunity_hours": 24,
        })
        self.assertEqual(traits["horrific_appearance"]["name"], "Horrific Appearance")
        self.assertIn("can see the hag's true form", traits["horrific_appearance"]["description"])
        self.assertIn("Sudden revelation is not a flag", traits["horrific_appearance"]["description"])
        self.assertIn("Illusory Appearance is not this trait", traits["horrific_appearance"]["description"])
        self.assertIn("built-in AI looks and does not avert", traits["horrific_appearance"]["description"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in s["traits"]))
        acts = {a["id"]: a for a in s["actions"]}
        self.assertEqual(list(acts), ["claws", "death_glare", "illusory_appearance"])
        claws = acts["claws"]
        self.assertEqual(claws["kind"], "melee_weapon_attack")
        self.assertEqual(claws["name"], "Claws")
        self.assertEqual(claws["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(claws["ability"], "str")
        self.assertNotIn("attack_bonus", claws)
        self.assertNotIn("on_hit", claws)
        self.assertEqual((claws["to_hit"], claws["reach"], claws["damage"]),
                         (5, 5, [{"dice": "2d6+3", "type": "slashing"}]))
        glare = acts["death_glare"]
        self.assertEqual(glare["kind"], "save_effect")
        self.assertEqual(glare["range_ft"], 30)
        self.assertEqual(glare["save"], {"ability": "wis", "dc": 11})
        self.assertIs(glare["magical"], True)
        self.assertIs(glare["target_must_see_source"], True)
        self.assertIs(glare["caster_sees_target"], True)
        self.assertEqual(glare["target_has_condition"], "frightened")
        self.assertIs(glare["drop_to_zero"], True)
        self.assertNotIn("damage", glare)
        self.assertNotIn("apply", glare)
        self.assertIn("drop to 0 hit points", glare["description"])
        self.assertIn("Not a damage packet", glare["description"])
        illus = acts["illusory_appearance"]
        self.assertEqual(illus["kind"], "special")
        self.assertEqual(set(illus), {"id", "name", "kind", "description"})
        self.assertNotIn("effect", illus)
        self.assertIn("Descriptive only", illus["description"])
        self.assertIn("not a disguise mechanic", illus["description"])
        self.assertIn("No Investigation DC", illus["description"])
        self.assertIn("no sudden-revelation flag", illus["description"])
        self.assertIn("ugly creature", illus["description"])
        self.assertEqual([a["name"] for a in TABLE["sea-hag"]["attacks"]], ["Claws"])

    def test_water_elemental(self):
        # Water Form is the water_form id (§39). Freeze is the freeze trait (§42).
        # Whelm is the whelm action (§41). The 1-inch gap, suffocation, and the ally
        # pull stay description only. The built-in AI does not use Whelm.
        w = load("water-elemental")
        self.assertEqual((w["$schema"], w["derive"], w["id"]),
                         ("monster@5", True, "srd51.monster.water_elemental"))
        self.assertEqual((w["size"], w["type"], w["alignment"], w["hands"]),
                         ("large", "elemental", "neutral", 0))
        self.assertEqual(w["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(w["armor_class"], {"value": 14, "note": "natural armor"})
        self.assertEqual(w["hit_points"], {"average": 114, "formula": "12d10+48"})
        self.assertEqual(w["speed"], {"walk": 30, "swim": 90})
        self.assertEqual(w["abilities"], {"str": 18, "dex": 14, "con": 18, "int": 5, "wis": 10, "cha": 8})
        self.assertEqual(w["damage_resistances"], ["acid"])
        self.assertEqual(w["damage_immunities"], ["poison"])
        self.assertNotIn("damage_vulnerabilities", w)
        self.assertNotIn("skills", w)
        self.assertNotIn("saving_throws", w)
        self.assertEqual(w["condition_immunities"], [
            "exhaustion", "grappled", "paralyzed", "petrified", "poisoned", "prone", "restrained", "unconscious",
        ])
        self.assertEqual(w["senses"], {"darkvision": 60, "passive_perception": 10})
        self.assertEqual(w["languages"], ["Aquan"])
        self.assertEqual(w["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(w["proficiency_bonus"], 3)
        self.assertNotIn("water-elemental", DEFERRED)
        traits = {t["id"]: t for t in w["traits"]}
        self.assertEqual(set(traits), {"damage_resistances_nonmagical", "water_form", "freeze", "multiattack"})
        self.assertEqual(traits["damage_resistances_nonmagical"]["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertNotIn("effect", traits["water_form"])
        self.assertEqual(traits["water_form"]["name"], "Water Form")
        self.assertIn("1 inch", traits["water_form"]["description"])
        self.assertIn("accepted as final (Zach, Dec 1 2026)", traits["water_form"]["description"])
        self.assertEqual(traits["freeze"]["name"], "Freeze")
        self.assertEqual(traits["freeze"]["effect"], {"kind": "freeze", "by": ["cold"], "speed_sub": 20})
        self.assertIn("20 feet", traits["freeze"]["description"])
        self.assertIn("cold damage", traits["freeze"]["description"])
        self.assertEqual(traits["multiattack"]["effect"]["options"], [{
            "id": "slam_x2",
            "attacks": ["slam", "slam"],
        }])
        acts = {a["id"]: a for a in w["actions"]}
        slam, whelm = acts["slam"], acts["whelm"]
        self.assertEqual(slam["kind"], "melee_weapon_attack")
        self.assertEqual(slam["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(slam["ability"], "str")
        self.assertNotIn("attack_bonus", slam)
        self.assertNotIn("on_hit", slam)
        self.assertEqual((slam["to_hit"], slam["reach"], slam["damage"]),
                         (7, 5, [{"dice": "2d8+4", "type": "bludgeoning"}]))
        self.assertEqual(whelm["kind"], "whelm")
        self.assertEqual(whelm["save"], {"ability": "str", "dc": 15})
        self.assertEqual(whelm["damage"], [{"dice": "2d8+4", "type": "bludgeoning"}])
        self.assertEqual(whelm["grapple"], {"escape_dc": 14, "max_size": "large"})
        self.assertEqual(whelm["crush"], {"dice": "2d8+4", "type": "bludgeoning"})
        self.assertEqual(whelm["usage"], {"kind": "recharge", "min": 4})
        self.assertNotIn("on_success", whelm)
        self.assertNotIn("apply", whelm)
        self.assertIn("DC 14 Strength check", whelm["description"])
        self.assertIn("unable to breathe unless it can breathe water", whelm["description"])
        self.assertIn("not modelled", whelm["description"])
        self.assertIn("built-in AI does not use", whelm["description"])
        self.assertEqual([a["id"] for a in w["actions"]], ["slam", "whelm"])
        self.assertEqual([a["name"] for a in TABLE["water-elemental"]["attacks"]], ["Slam"])

    def test_green_hag(self):
        # Illusory Appearance is illusory_appearance (CONTENT_CONVENTIONS §52). Invisible Passage
        # is invisible_passage (CONTENT_CONVENTIONS §53). Innate Spellcasting and Mimicry are
        # description only. The SRD line has no Multiattack. No art assets.
        g = load("green-hag")
        self.assertEqual((g["$schema"], g["derive"], g["id"]),
                         ("monster@5", True, "srd51.monster.green_hag"))
        self.assertEqual((g["size"], g["type"], g["alignment"], g["hands"]),
                         ("medium", "fey", "neutral evil", 0))
        self.assertEqual(g["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(g["armor_class"], {"value": 17, "note": "natural armor"})
        self.assertEqual(g["hit_points"], {"average": 82, "formula": "11d8+33"})
        self.assertEqual(g["speed"], {"walk": 30})
        self.assertEqual(g["abilities"], {"str": 18, "dex": 12, "con": 16, "int": 13, "wis": 14, "cha": 14})
        self.assertEqual(g["skills"], {"arcana": 3, "deception": 4, "perception": 4, "stealth": 3})
        self.assertNotIn("saving_throws", g)
        self.assertNotIn("damage_resistances", g)
        self.assertNotIn("damage_immunities", g)
        self.assertNotIn("damage_vulnerabilities", g)
        self.assertNotIn("condition_immunities", g)
        self.assertNotIn("spellcasting", g)
        self.assertNotIn("visual", g)
        self.assertNotIn("presentation", g)
        self.assertEqual(g["senses"], {"darkvision": 60, "passive_perception": 14})
        self.assertEqual(g["languages"], ["Common", "Draconic", "Sylvan"])
        self.assertEqual(g["challenge"], {"rating": "3", "xp": 700})
        self.assertEqual(g["proficiency_bonus"], 2)
        self.assertNotIn("green-hag", DEFERRED)
        traits = {t["id"]: t for t in g["traits"]}
        self.assertEqual(set(traits), {"amphibious", "innate_spellcasting", "mimicry"})
        self.assertNotIn("effect", traits["amphibious"])
        self.assertEqual(traits["amphibious"]["description"], "The hag can breathe air and water.")
        innate = traits["innate_spellcasting"]
        self.assertEqual(innate["name"], "Innate Spellcasting")
        self.assertNotIn("effect", innate)
        self.assertIn("dancing lights, minor illusion, vicious mockery", innate["description"])
        self.assertIn("Descriptive only", innate["description"])
        self.assertIn("no caster level", innate["description"])
        self.assertIn("no fake slots", innate["description"])
        self.assertIn("Not a spellcasting entry", innate["description"])
        mimicry = traits["mimicry"]
        self.assertNotIn("effect", mimicry)
        self.assertIn("DC 14", mimicry["description"])
        self.assertIn("Descriptive only", mimicry["description"])
        self.assertIn("not a check", mimicry["description"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in g["traits"]))
        acts = {a["id"]: a for a in g["actions"]}
        self.assertEqual(list(acts), ["claws", "illusory_appearance", "invisible_passage"])
        claws = acts["claws"]
        self.assertEqual(claws["kind"], "melee_weapon_attack")
        self.assertEqual(claws["name"], "Claws")
        self.assertEqual(claws["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(claws["ability"], "str")
        self.assertNotIn("attack_bonus", claws)
        self.assertNotIn("on_hit", claws)
        self.assertEqual((claws["to_hit"], claws["reach"], claws["damage"]),
                         (6, 5, [{"dice": "2d8+4", "type": "slashing"}]))
        illus = acts["illusory_appearance"]
        self.assertEqual(illus["kind"], "illusory_appearance")
        self.assertEqual(illus["dc"], 20)
        self.assertEqual(illus["name"], "Illusory Appearance")
        self.assertNotIn("effect", illus)
        self.assertIn("another creature", illus["description"])
        self.assertIn("DC 20", illus["description"])
        self.assertIn("action is not spent", illus["description"])
        self.assertIn("Discernment", illus["description"])
        self.assertIn("Art HOLD", illus["description"])
        self.assertIn("no art assets", illus["description"])
        self.assertIn("built-in AI does not use it", illus["description"])
        passage = acts["invisible_passage"]
        self.assertEqual(passage["kind"], "invisible_passage")
        self.assertEqual(set(passage), {"id", "name", "kind", "description"})
        self.assertIn("leaves no physical evidence", passage["description"])
        self.assertIn("invisible with her", passage["description"])
        self.assertIn("Magical tracking stays unanswered", passage["description"])
        self.assertIn("not per-item visibility", passage["description"])
        self.assertIn("spends the action", passage["description"])
        self.assertIn("Not innate_invisibility", passage["description"])
        self.assertIn("No new hash tag", passage["description"])
        self.assertIn("track_evidence(Physical)", passage["description"])
        self.assertEqual([a["name"] for a in TABLE["green-hag"]["attacks"]], ["Claws"])


    def test_shapechanger_forms(self):
        # SRD 5.1 printed AC and speed for each fixed form (CONTENT_CONVENTIONS §58).
        # The stat-block AC and speed stay the true form. Couatl Change Shape is the MERGE trait (§60).
        def forms(idx):
            eff = {t["id"]: t["effect"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "shapechanger"}
            self.assertEqual(len(eff), 1, idx)
            return next(iter(eff.values()))

        wolf = forms("werewolf")
        self.assertEqual(wolf["true_form"]["actions"], [
            "spear", "spear_two_handed", "spear_thrown",
            "spear_x2", "spear_two_handed_x2", "spear_thrown_x2"])
        self.assertEqual([(f["id"], f["armor_class"], f.get("speed"), f["actions"]) for f in wolf["forms"]], [
            ("hybrid", 12, None, ["bite", "claws", "bite_claws", "claws_bite"]),
            ("wolf", 12, {"walk": 40}, ["bite"]),
        ])
        self.assertEqual((load("werewolf")["armor_class"]["value"], load("werewolf")["speed"]), (11, {"walk": 30}))

        rat = forms("wererat")
        self.assertEqual(rat["forms"][0]["id"], "hybrid")
        self.assertEqual(rat["forms"][0]["size"], "medium")
        self.assertNotIn("armor_class", rat["forms"][0])
        self.assertNotIn("speed", rat["forms"][0])
        self.assertNotIn("senses", rat["forms"][0])
        self.assertEqual(rat["forms"][1], {
            "id": "rat", "name": "Rat", "size": "small",
            "senses": {"darkvision": 60}, "actions": ["bite"],
        })
        self.assertEqual((load("wererat")["armor_class"]["value"], load("wererat")["speed"]), (12, {"walk": 30}))
        self.assertNotIn("darkvision", load("wererat")["senses"])

        boar = forms("wereboar")
        self.assertEqual([(f["id"], f["armor_class"], f.get("speed")) for f in boar["forms"]], [
            ("hybrid", 11, None),
            ("boar", 11, {"walk": 40}),
        ])
        self.assertEqual((load("wereboar")["armor_class"]["value"], load("wereboar")["speed"]), (10, {"walk": 30}))
        self.assertNotIn("tusks", boar["true_form"]["actions"])
        self.assertIn("tusks", boar["forms"][0]["actions"])
        self.assertEqual(boar["forms"][1]["actions"], ["tusks"])

        tiger = forms("weretiger")
        self.assertEqual([(f["id"], f.get("size"), f.get("speed"), f["actions"]) for f in tiger["forms"]], [
            ("hybrid", "medium", None, ["scimitar", "longbow", "bite", "claw", "scimitar_x2", "longbow_x2", "claw_x2"]),
            ("tiger", "large", {"walk": 40}, ["bite", "claw"]),
        ])
        self.assertNotIn("armor_class", tiger["forms"][0])
        self.assertNotIn("armor_class", tiger["forms"][1])
        self.assertEqual((load("weretiger")["armor_class"]["value"], load("weretiger")["speed"]), (12, {"walk": 30}))
        self.assertEqual(load("weretiger")["senses"]["darkvision"], 60)

        bear = forms("werebear")
        bear_speed = {"walk": 40, "climb": 30}
        self.assertEqual([(f["id"], f["size"], f["armor_class"], f["speed"]) for f in bear["forms"]], [
            ("hybrid", "large", 11, bear_speed),
            ("bear", "large", 11, bear_speed),
        ])
        self.assertEqual((load("werebear")["armor_class"]["value"], load("werebear")["speed"]), (10, {"walk": 30}))

        succubus = forms("succubus")
        humanoid_speed = {"walk": 30, "fly": 0}
        self.assertEqual([(f["id"], f["size"], f["speed"], "claw" in f["actions"]) for f in succubus["forms"]], [
            ("small_humanoid", "small", humanoid_speed, False),
            ("medium_humanoid", "medium", humanoid_speed, False),
        ])
        self.assertIn("claw", succubus["true_form"]["actions"])
        self.assertEqual(load("succubus")["speed"], {"walk": 30, "fly": 60})
        self.assertIs(load("succubus")["shapechanger"], True)

        oni = forms("oni")
        self.assertIs(oni["trait"], False)
        self.assertNotIn("shapechanger", load("oni"))
        self.assertEqual([(f["id"], f["size"], f.get("weapon_dice_multiplier"), f["actions"]) for f in oni["forms"]], [
            ("small_humanoid", "small", 1, ["glaive", "glaive_x2"]),
            ("medium_humanoid", "medium", 1, ["glaive", "glaive_x2"]),
            ("large_giant", "large", None, ["glaive", "glaive_x2"]),
        ])
        self.assertEqual(oni["true_form"]["actions"], ["claw", "glaive", "claw_x2", "glaive_x2"])
        self.assertEqual(load("oni")["speed"], {"walk": 30, "fly": 30})
        self.assertEqual(load("oni")["weapon_dice_multiplier"], 2)

        hag = forms("night_hag")
        self.assertIs(hag["trait"], False)
        self.assertEqual(hag["kind"], "shapechanger")
        self.assertNotIn("shapechanger", load("night_hag"))
        self.assertEqual(hag["true_form"]["actions"], ["claws", "etherealness", "nightmare_haunting"])
        self.assertEqual([(f["id"], f["size"], f["actions"]) for f in hag["forms"]], [
            ("small_female_humanoid", "small", ["etherealness", "nightmare_haunting"]),
            ("medium_female_humanoid", "medium", ["etherealness", "nightmare_haunting"]),
        ])
        self.assertNotIn("claws", hag["forms"][0]["actions"])
        self.assertNotIn("speed", hag["forms"][0])
        self.assertNotIn("armor_class", hag["forms"][0])
        self.assertEqual(load("night_hag")["speed"], {"walk": 30})

        for idx in ("werewolf", "wererat", "wereboar", "weretiger", "werebear", "succubus", "oni", "night_hag", "couatl"):
            self.assertEqual(load(idx)["$schema"], "monster@5")
        couatl_shape = {t["id"]: t for t in load("couatl")["traits"]}["change_shape"]
        self.assertEqual(couatl_shape["effect"]["kind"], "change_shape")
        self.assertEqual(couatl_shape["effect"]["profile"], "merge")
        self.assertNotIn("change_shape", [a["id"] for a in load("couatl")["actions"]])

    def test_succubus(self):
        # Charm is charm_command (CONTENT_CONVENTIONS §47). Draining Kiss is drain_max_hp
        # (CONTENT_CONVENTIONS §48). Shapechanger is §58. Etherealness and Telepathic Bond stay
        # description only. Etherealness is not the ghost Border Ethereal action (§51).
        # The SRD line has no Multiattack. a6212be index succubus-incubus is this one block.
        s = load("succubus")
        self.assertEqual((s["$schema"], s["derive"], s["id"]),
                         ("monster@5", True, "srd51.monster.succubus"))
        self.assertEqual(s["name"], "Succubus/Incubus")
        self.assertEqual((s["size"], s["type"], s["alignment"], s["hands"]),
                         ("medium", "fiend", "neutral evil", 0))
        self.assertIs(s["shapechanger"], True)
        self.assertNotIn("tags", s)
        self.assertEqual(s["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(s["armor_class"], {"value": 15, "note": "natural armor"})
        self.assertEqual(s["hit_points"], {"average": 66, "formula": "12d8+12"})
        self.assertEqual(s["speed"], {"walk": 30, "fly": 60})
        self.assertNotIn("hover", s["speed"])
        self.assertEqual(s["abilities"], {"str": 8, "dex": 17, "con": 13, "int": 15, "wis": 12, "cha": 20})
        self.assertEqual(s["skills"], {
            "deception": 9, "insight": 5, "perception": 5, "persuasion": 9, "stealth": 7,
        })
        self.assertNotIn("saving_throws", s)
        self.assertEqual(s["damage_resistances"], ["cold", "fire", "lightning", "poison"])
        self.assertNotIn("damage_immunities", s)
        self.assertNotIn("damage_vulnerabilities", s)
        self.assertNotIn("condition_immunities", s)
        self.assertNotIn("spellcasting", s)
        self.assertNotIn("visual", s)
        self.assertNotIn("presentation", s)
        self.assertEqual(s["senses"], {"darkvision": 60, "passive_perception": 15})
        self.assertEqual(s["languages"], ["Abyssal", "Common", "Infernal", "telepathy 60 ft."])
        self.assertEqual(s["challenge"], {"rating": "4", "xp": 1100})
        self.assertEqual(s["proficiency_bonus"], 2)
        self.assertNotIn("succubus", DEFERRED)
        traits = {t["id"]: t for t in s["traits"]}
        self.assertEqual(set(traits), {"damage_resistances_nonmagical", "telepathic_bond", "shapechanger"})
        self.assertEqual(traits["damage_resistances_nonmagical"]["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        bond = traits["telepathic_bond"]
        self.assertEqual(bond["name"], "Telepathic Bond")
        self.assertNotIn("effect", bond)
        self.assertIn("don't even need to be on the same plane", bond["description"])
        self.assertIn("Descriptive only", bond["description"])
        self.assertIn("no telepathy channel", bond["description"])
        shape = traits["shapechanger"]
        self.assertEqual(shape["name"], "Shapechanger")
        self.assertEqual(shape["effect"]["kind"], "shapechanger")
        self.assertNotIn("trait", shape["effect"])
        self.assertIn("Small or Medium humanoid", shape["description"])
        self.assertIn("loses its flying speed", shape["description"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in s["traits"]))
        acts = {a["id"]: a for a in s["actions"]}
        self.assertEqual(list(acts), ["claw", "charm", "draining_kiss", "etherealness"])
        claw = acts["claw"]
        self.assertEqual(claw["kind"], "melee_weapon_attack")
        self.assertEqual(claw["name"], "Claw (Fiend Form Only)")
        self.assertEqual(claw["natural"], {"dice": "1d6", "ability": "dex"})
        self.assertEqual(claw["ability"], "dex")
        self.assertNotIn("attack_bonus", claw)
        self.assertNotIn("on_hit", claw)
        self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                         (5, 5, [{"dice": "1d6+3", "type": "slashing"}]))
        self.assertIn("Fiend Form Only", claw["description"])
        self.assertNotIn("not live", claw["description"])
        charm = acts["charm"]
        self.assertEqual(charm["kind"], "save_effect")
        self.assertEqual(charm["name"], "Charm")
        self.assertEqual(charm["range_ft"], 30)
        self.assertEqual(charm["save"], {"ability": "wis", "dc": 15})
        self.assertIs(charm["magical"], True)
        self.assertIs(charm["caster_sees_target"], True)
        self.assertEqual(charm["target_creature_types"], ["humanoid"])
        self.assertEqual(charm["control"], "command")
        self.assertIs(charm["charm_command"], True)
        self.assertEqual(charm["immune_on_success"], {"hours": 24, "scope": "same_source"})
        self.assertEqual(charm["apply"], [{
            "condition": "charmed",
            "duration": {"kind": "rounds", "n": 14400},
            "repeat_save": "on_damage",
        }])
        self.assertNotIn("area", charm)
        self.assertNotIn("drain_max_hp", charm)
        self.assertIn("DC 15 Wisdom", charm["description"])
        self.assertIn("1 day", charm["description"])
        self.assertIn("not expressible", charm["description"])
        self.assertIn("No new hash tag", charm["description"])
        kiss = acts["draining_kiss"]
        self.assertEqual(kiss["kind"], "save_effect")
        self.assertEqual(kiss["name"], "Draining Kiss")
        self.assertEqual(kiss["range_ft"], 5)
        self.assertEqual(kiss["save"], {"ability": "con", "dc": 15})
        self.assertIs(kiss["magical"], True)
        self.assertEqual(kiss["on_success"], "half")
        self.assertEqual(kiss["damage"], [{"dice": "5d10+5", "type": "psychic"}])
        self.assertIs(kiss["drain_max_hp"], True)
        self.assertEqual(kiss["target_requires_any"], ["charmed_by_self", "willing"])
        self.assertNotIn("charm_command", kiss)
        self.assertNotIn("area", kiss)
        self.assertIn("hit point maximum", kiss["description"])
        self.assertIn("hostile willing creature is not this gate", kiss["description"])
        self.assertIn("No new hash tag", kiss["description"])
        eth = acts["etherealness"]
        self.assertEqual(eth["kind"], "special")
        self.assertNotEqual(eth["kind"], "etherealness")
        self.assertEqual(set(eth), {"id", "name", "kind", "description"})
        self.assertEqual(eth["name"], "Etherealness")
        self.assertIn("Ethereal Plane from the Material Plane", eth["description"])
        self.assertIn("Descriptive only", eth["description"])
        self.assertIn("not kind etherealness", eth["description"])
        self.assertIn("§51", eth["description"])
        self.assertIn("no Border", eth["description"])
        self.assertNotIn("effect", eth)
        self.assertFalse((PACK / "monsters" / "succubus_incubus.json").exists())
        self.assertEqual([a["name"] for a in TABLE["succubus"]["attacks"]], ["Claw (Fiend Form Only)"])

    def test_night_hag(self):
        # Change Shape is §58 shapechanger with trait: false (oni). It is not couatl
        # change_shape MERGE. The type line has no (shapechanger) tag. Claws are hag form
        # only. Innate Spellcasting, Night Hag Items, Etherealness, and Nightmare Haunting
        # stay description only. Etherealness is kind special, not the ghost §51 action.
        # a6212be index night-hag.
        h = load("night_hag")
        self.assertEqual((h["$schema"], h["derive"], h["id"]),
                         ("monster@5", True, "srd51.monster.night_hag"))
        self.assertEqual(h["name"], "Night Hag")
        self.assertEqual((h["size"], h["type"], h["alignment"], h["hands"]),
                         ("medium", "fiend", "neutral evil", 0))
        self.assertNotIn("shapechanger", h)
        self.assertNotIn("tags", h)
        self.assertEqual(h["natural_armor"], {"base": 15, "dex": True})
        self.assertEqual(h["armor_class"], {"value": 17, "note": "natural armor"})
        self.assertEqual(h["hit_points"], {"average": 112, "formula": "15d8+45"})
        self.assertEqual(h["speed"], {"walk": 30})
        self.assertEqual(h["abilities"], {"str": 18, "dex": 15, "con": 16, "int": 16, "wis": 14, "cha": 16})
        self.assertEqual(h["skills"], {
            "deception": 7, "insight": 6, "perception": 6, "stealth": 6,
        })
        self.assertNotIn("saving_throws", h)
        self.assertEqual(h["damage_resistances"], ["cold", "fire"])
        self.assertNotIn("damage_immunities", h)
        self.assertNotIn("damage_vulnerabilities", h)
        self.assertEqual(h["condition_immunities"], ["charmed"])
        self.assertNotIn("spellcasting", h)
        self.assertNotIn("visual", h)
        self.assertNotIn("presentation", h)
        self.assertEqual(h["senses"], {"darkvision": 120, "passive_perception": 16})
        self.assertNotIn("passive_perception_reason", h)
        self.assertEqual(h["languages"], ["Abyssal", "Common", "Infernal", "Primordial"])
        self.assertEqual(h["challenge"], {"rating": "5", "xp": 1800})
        self.assertEqual(h["proficiency_bonus"], 3)
        self.assertNotIn("night-hag", DEFERRED)
        self.assertNotIn("night_hag", DEFERRED)
        traits = {t["id"]: t for t in h["traits"]}
        self.assertEqual(set(traits), {
            "damage_resistances_nonmagical", "innate_spellcasting", "magic_resistance",
            "night_hag_items", "change_shape",
        })
        self.assertEqual(traits["damage_resistances_nonmagical"]["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertEqual(
            traits["damage_resistances_nonmagical"]["description"],
            "Damage Resistances cold, fire; bludgeoning, piercing, and slashing from nonmagical attacks not made with silvered weapons")
        innate = traits["innate_spellcasting"]
        self.assertEqual(innate["name"], "Innate Spellcasting")
        self.assertNotIn("effect", innate)
        self.assertIn("spell save DC 14", innate["description"])
        self.assertIn("detect magic, magic missile", innate["description"])
        self.assertIn("plane shift (self only)", innate["description"])
        self.assertIn("ray of enfeeblement, sleep", innate["description"])
        self.assertIn("No invented level", innate["description"])
        self.assertIn("no fake slots", innate["description"])
        magic = traits["magic_resistance"]
        self.assertEqual(magic["effect"], {"kind": "save_advantage", "magical": True})
        self.assertIn("advantage on saving throws against spells", magic["description"])
        items = traits["night_hag_items"]
        self.assertEqual(items["name"], "Night Hag Items")
        self.assertNotIn("effect", items)
        self.assertIn("herself. If either object is lost", items["description"])
        self.assertIn("Heartstone", items["description"])
        self.assertIn("Soul Bag", items["description"])
        self.assertIn("no item model", items["description"])
        self.assertIn("herself If", items["description"])
        shape = traits["change_shape"]
        self.assertEqual(shape["name"], "Change Shape")
        self.assertEqual(shape["effect"]["kind"], "shapechanger")
        self.assertIs(shape["effect"]["trait"], False)
        self.assertNotEqual(shape["effect"]["kind"], "change_shape")
        self.assertNotIn("profile", shape["effect"])
        self.assertEqual(shape["effect"]["true_form"]["actions"], [
            "claws", "etherealness", "nightmare_haunting",
        ])
        self.assertEqual(
            [(f["id"], f["actions"]) for f in shape["effect"]["forms"]],
            [
                ("small_female_humanoid", ["etherealness", "nightmare_haunting"]),
                ("medium_female_humanoid", ["etherealness", "nightmare_haunting"]),
            ],
        )
        self.assertIn("claws", shape["effect"]["true_form"]["actions"])
        for form in shape["effect"]["forms"]:
            self.assertNotIn("claws", form["actions"])
        self.assertIn("Small or Medium female humanoid", shape["description"])
        self.assertIn("statistics are the same in each form", shape["description"])
        self.assertIn("isn't transformed", shape["description"])
        self.assertIn("reverts to her true form if she dies", shape["description"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in h["traits"]))
        self.assertNotIn("change_shape", [a["id"] for a in h["actions"]])
        acts = {a["id"]: a for a in h["actions"]}
        self.assertEqual(list(acts), ["claws", "etherealness", "nightmare_haunting"])
        claws = acts["claws"]
        self.assertEqual(claws["kind"], "melee_weapon_attack")
        self.assertEqual(claws["name"], "Claws (Hag Form Only)")
        self.assertEqual(claws["natural"], {"dice": "2d8", "ability": "str"})
        self.assertEqual(claws["ability"], "str")
        self.assertNotIn("attack_bonus", claws)
        self.assertNotIn("damage_override", claws)
        self.assertNotIn("on_hit", claws)
        self.assertEqual((claws["to_hit"], claws["reach"], claws["damage"]),
                         (7, 5, [{"dice": "2d8+4", "type": "slashing"}]))
        self.assertNotIn("Claws (Hag Form Only).", claws["description"])
        self.assertIn("2d8 + 4", claws["description"])
        eth = acts["etherealness"]
        self.assertEqual(eth["kind"], "special")
        self.assertNotEqual(eth["kind"], "etherealness")
        self.assertEqual(set(eth), {"id", "name", "kind", "description"})
        self.assertEqual(eth["name"], "Etherealness")
        self.assertIn("heartstone in her possession", eth["description"])
        self.assertIn("Descriptive only", eth["description"])
        self.assertIn("Not kind etherealness", eth["description"])
        self.assertIn("§51", eth["description"])
        self.assertIn("heartstone gate is unbuilt", eth["description"])
        self.assertNotIn("effect", eth)
        haunt = acts["nightmare_haunting"]
        self.assertEqual(haunt["kind"], "special")
        self.assertEqual(set(haunt), {"id", "name", "kind", "description"})
        self.assertEqual(haunt["name"], "Nightmare Haunting (1/Day)")
        self.assertIn("sleeping humanoid", haunt["description"])
        self.assertIn("1d10", haunt["description"])
        self.assertIn("no stub", haunt["description"])
        self.assertNotIn("effect", haunt)
        self.assertNotIn("usage", haunt)
        self.assertNotIn("save", haunt)
        self.assertNotIn("damage", haunt)
        self.assertEqual([a["name"] for a in TABLE["night-hag"]["attacks"]], ["Claws (Hag Form Only)"])

    def test_ghost(self):
        # Horrifying Visage is the §49 save_effect. Etherealness is kind etherealness (§51),
        # not the succubus special. Withering Touch is the printed melee attack. Possession
        # is the §59 save_effect (Recharge 6, DC 13 Charisma, possess: true, 24-hour
        # same_source immunity). Ethereal Sight and Incorporeal Movement stay description only.
        # a6212be index ghost.
        g = load("ghost")
        self.assertEqual((g["$schema"], g["derive"], g["id"]),
                         ("monster@5", True, "srd51.monster.ghost"))
        self.assertEqual(g["name"], "Ghost")
        self.assertEqual((g["size"], g["type"], g["alignment"], g["hands"]),
                         ("medium", "undead", "any alignment", 0))
        self.assertNotIn("natural_armor", g)
        self.assertEqual(g["armor_class"], {"value": 11})
        self.assertEqual(g["hit_points"], {"average": 45, "formula": "10d8"})
        self.assertEqual(g["speed"], {"walk": 0, "fly": 40, "hover": True})
        self.assertEqual(g["abilities"], {"str": 7, "dex": 13, "con": 10, "int": 10, "wis": 12, "cha": 17})
        self.assertNotIn("skills", g)
        self.assertNotIn("saving_throws", g)
        self.assertEqual(g["damage_resistances"], ["acid", "fire", "lightning", "thunder"])
        self.assertNotIn("cold", g["damage_resistances"])
        self.assertEqual(g["damage_immunities"], ["cold", "necrotic", "poison"])
        self.assertNotIn("damage_vulnerabilities", g)
        self.assertEqual(g["condition_immunities"], [
            "charmed", "exhaustion", "frightened", "grappled", "paralyzed",
            "petrified", "poisoned", "prone", "restrained",
        ])
        self.assertNotIn("unconscious", g["condition_immunities"])
        self.assertNotIn("spellcasting", g)
        self.assertNotIn("visual", g)
        self.assertNotIn("presentation", g)
        self.assertEqual(g["senses"], {"darkvision": 60, "passive_perception": 11})
        self.assertNotIn("passive_perception_reason", g)
        self.assertEqual(g["languages"], ["any languages it knew in life"])
        self.assertEqual(g["challenge"], {"rating": "4", "xp": 1100})
        self.assertEqual(g["proficiency_bonus"], 2)
        self.assertNotIn("ghost", DEFERRED)
        traits = {t["id"]: t for t in g["traits"]}
        self.assertEqual(set(traits), {
            "damage_resistances_nonmagical", "ethereal_sight", "incorporeal_movement",
        })
        self.assertEqual(traits["damage_resistances_nonmagical"]["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]},
        })
        sight = traits["ethereal_sight"]
        self.assertEqual(sight["name"], "Ethereal Sight")
        self.assertNotIn("effect", sight)
        self.assertIn("60 ft.", sight["description"])
        self.assertIn("Descriptive only", sight["description"])
        self.assertIn("Not kind etherealness", sight["description"])
        self.assertIn("§51", sight["description"])
        move = traits["incorporeal_movement"]
        self.assertEqual(move["name"], "Incorporeal Movement")
        self.assertNotIn("effect", move)
        self.assertIn("difficult terrain", move["description"])
        self.assertIn("1d10", move["description"])
        self.assertIn("Descriptive only", move["description"])
        self.assertIn("Not kind etherealness", move["description"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "multiattack" for t in g["traits"]))
        acts = {a["id"]: a for a in g["actions"]}
        self.assertEqual(list(acts), ["withering_touch", "etherealness", "horrifying_visage", "possession"])
        touch = acts["withering_touch"]
        self.assertEqual(touch["kind"], "melee_weapon_attack")
        self.assertEqual(touch["name"], "Withering Touch")
        self.assertEqual(touch["natural"], {"dice": "4d6", "ability": "dex"})
        self.assertEqual(touch["ability"], "none")
        self.assertEqual(touch["attack_bonus"]["value"], 5)
        self.assertIn("Cha 17", touch["attack_bonus"]["reason"])
        self.assertEqual(touch["damage_override"]["dice"], "4d6+3")
        self.assertIn("4d6 + 3", touch["damage_override"]["reason"])
        self.assertEqual((touch["to_hit"], touch["reach"], touch["targets"], touch["damage"]),
                         (5, 5, 1, [{"dice": "4d6+3", "type": "necrotic"}]))
        self.assertNotIn("drain", touch)
        self.assertNotIn("on_hit", touch)
        self.assertIn("Not a live Charisma term", touch["description"])
        eth = acts["etherealness"]
        self.assertEqual(eth["kind"], "etherealness")
        self.assertNotEqual(eth["kind"], "special")
        self.assertEqual(set(eth), {"id", "name", "kind", "description"})
        self.assertEqual(eth["name"], "Etherealness")
        self.assertIn("Border Ethereal", eth["description"])
        self.assertIn("can't affect or be affected", eth["description"])
        self.assertIn("Deep Ethereal is not a value", eth["description"])
        self.assertIn("0xE6", eth["description"])
        self.assertIn("built-in AI does not use it", eth["description"])
        self.assertIn("Not the succubus sentence", eth["description"])
        self.assertNotIn("effect", eth)
        visage = acts["horrifying_visage"]
        self.assertEqual(visage["kind"], "save_effect")
        self.assertEqual(visage["name"], "Horrifying Visage")
        self.assertEqual(visage["origin"], "self")
        self.assertEqual(visage["area"], {"shape": "sphere", "size_ft": 60})
        self.assertEqual(visage["save"], {"ability": "wis", "dc": 13})
        self.assertIs(visage["target_must_see_source"], True)
        self.assertEqual(visage["exclude_creature_types"], ["undead"])
        self.assertEqual(visage["immune_on_success"], {"hours": 24, "scope": "same_source"})
        self.assertIs(visage["immune_on_end"], True)
        self.assertEqual(visage["age_on_fail_by"], {"margin": 5, "dice": "1d4", "years_per": 10})
        self.assertEqual(visage["apply"], [{
            "condition": "frightened",
            "duration": {"kind": "rounds", "n": 10},
            "repeat_save": "end_of_turn",
        }])
        self.assertNotIn("magical", visage)
        self.assertNotIn("control", visage)
        self.assertNotIn("charm_command", visage)
        self.assertIn("greater restoration", visage["description"])
        self.assertIn("does not reverse the years", visage["description"])
        self.assertIn("No ability-score aging", visage["description"])
        self.assertIn("aged_years is not hashed", visage["description"])
        self.assertIn("0xE1", visage["description"])
        poss = acts["possession"]
        self.assertEqual(poss["kind"], "save_effect")
        self.assertEqual(poss["name"], "Possession")
        self.assertIs(poss["possess"], True)
        self.assertIs(poss["caster_sees_target"], True)
        self.assertEqual(poss["target_creature_types"], ["humanoid"])
        self.assertEqual(poss["targets"], 1)
        self.assertEqual(poss["range_ft"], 5)
        self.assertEqual(poss["save"], {"ability": "cha", "dc": 13})
        self.assertEqual(poss["immune_on_success"], {"hours": 24, "scope": "same_source"})
        self.assertEqual(poss["usage"], {"kind": "recharge", "min": 6})
        self.assertNotIn("area", poss)
        self.assertNotIn("damage", poss)
        self.assertNotIn("apply", poss)
        self.assertNotIn("control", poss)
        self.assertNotIn("magical", poss)
        self.assertNotIn("HOLD", poss["description"])
        self.assertIn("DC 13 Charisma", poss["description"])
        self.assertIn("within 5 ft.", poss["description"])
        self.assertIn("24 hours", poss["description"])
        self.assertIn("recharge min 6", poss["description"])
        self.assertIn("Not succubus charm_command", poss["description"])
        self.assertIn("Reason 4", poss["description"])
        self.assertIn("never emitted", poss["description"])
        self.assertNotIn("effect", poss)
        self.assertEqual([a["name"] for a in TABLE["ghost"]["attacks"]], ["Withering Touch"])

    def test_shield_guardian(self):
        # Bound is the damage sentence only (CONTENT_CONVENTIONS §50). Shield is the
        # ally_attacked reaction (CONTENT_CONVENTIONS §54). Regeneration is regain
        # (CONTENT_CONVENTIONS §55), not troll regen. Multiattack is two fists. Spell
        # Storing stays HOLD. Same plane, the telepathic call, and distance and direction
        # stay descriptive. a6212be index shield-guardian. Fist reach is 5 ft.
        g = load("shield-guardian")
        self.assertEqual((g["$schema"], g["derive"], g["id"]),
                         ("monster@5", True, "srd51.monster.shield_guardian"))
        self.assertEqual(g["name"], "Shield Guardian")
        self.assertEqual((g["size"], g["type"], g["alignment"], g["hands"]),
                         ("large", "construct", "unaligned", 0))
        self.assertEqual(g["natural_armor"], {"base": 18, "dex": True})
        self.assertEqual(g["armor_class"], {"value": 17, "note": "natural armor"})
        self.assertNotIn("shield", g["armor_class"]["note"])
        self.assertEqual(g["hit_points"], {"average": 142, "formula": "15d10+60"})
        self.assertEqual(g["speed"], {"walk": 30})
        self.assertNotIn("fly", g["speed"])
        self.assertEqual(g["abilities"], {"str": 18, "dex": 8, "con": 18, "int": 7, "wis": 10, "cha": 3})
        self.assertNotIn("skills", g)
        self.assertNotIn("saving_throws", g)
        self.assertNotIn("damage_resistances", g)
        self.assertNotIn("damage_vulnerabilities", g)
        self.assertEqual(g["damage_immunities"], ["poison"])
        self.assertNotIn("psychic", g["damage_immunities"])
        self.assertEqual(g["condition_immunities"], [
            "charmed", "exhaustion", "frightened", "paralyzed", "poisoned",
        ])
        self.assertNotIn("spellcasting", g)
        self.assertNotIn("visual", g)
        self.assertNotIn("presentation", g)
        self.assertNotIn("equipment", g)
        self.assertEqual(g["senses"], {"blindsight": 10, "darkvision": 60, "passive_perception": 10})
        self.assertNotIn("passive_perception_reason", g)
        self.assertEqual(g["languages"], ["understands commands given in any language but can't speak"])
        self.assertEqual(g["challenge"], {"rating": "7", "xp": 2900})
        self.assertEqual(g["proficiency_bonus"], 3)
        self.assertNotIn("shield-guardian", DEFERRED)
        traits = {t["id"]: t for t in g["traits"]}
        self.assertEqual(list(traits), ["bound", "regeneration", "spell_storing", "multiattack"])
        bound = traits["bound"]
        self.assertEqual(bound["name"], "Bound")
        self.assertEqual(bound["effect"], {"kind": "bound", "radius_ft": 60})
        self.assertIn("half of any damage the wearer takes (rounded up)", bound["description"])
        self.assertIn("same plane of existence", bound["description"])
        self.assertIn("telepathically call", bound["description"])
        self.assertIn("distance and direction", bound["description"])
        self.assertIn("descriptive only", bound["description"])
        self.assertIn("not an amulet item", bound["description"])
        self.assertIn("0xE5", bound["description"])
        self.assertIn("No new hash tag", bound["description"])
        regen = traits["regeneration"]
        self.assertEqual(regen["name"], "Regeneration")
        self.assertEqual(regen["effect"], {"kind": "regain", "amount": 10})
        self.assertNotEqual(regen["effect"]["kind"], "regen")
        self.assertIn("at least 1 hit point", regen["description"])
        self.assertNotIn("hit. point", regen["description"].split("(Regeneration")[0])
        self.assertIn("1 hit. point", regen["description"])
        self.assertIn("mirror typo", regen["description"])
        self.assertIn("Not troll regen", regen["description"])
        self.assertIn("No new hash tag", regen["description"])
        stored = traits["spell_storing"]
        self.assertEqual(stored["name"], "Spell Storing")
        self.assertNotIn("effect", stored)
        self.assertEqual(set(stored), {"id", "name", "description"})
        self.assertIn("HOLD", stored["description"])
        self.assertIn("Descriptive only", stored["description"])
        self.assertIn("4th level or lower", stored["description"])
        self.assertIn("no stored spell", stored["description"])
        self.assertIn("does not implement Spell Storing", stored["description"])
        self.assertEqual(
            {o["id"]: o["attacks"] for o in traits["multiattack"]["effect"]["options"]},
            {"fist_x2": ["fist", "fist"]},
        )
        self.assertEqual(traits["multiattack"]["description"], "The guardian makes two fist attacks.")
        self.assertEqual(len(g["actions"]), 1)
        fist = g["actions"][0]
        self.assertEqual(fist["id"], "fist")
        self.assertEqual(fist["kind"], "melee_weapon_attack")
        self.assertEqual(fist["name"], "Fist")
        self.assertEqual(fist["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual(fist["ability"], "str")
        self.assertNotIn("attack_bonus", fist)
        self.assertNotIn("damage_override", fist)
        self.assertEqual((fist["to_hit"], fist["reach"], fist["targets"], fist["damage"]),
                         (7, 5, 1, [{"dice": "2d6+4", "type": "bludgeoning"}]))
        self.assertIn("reach 5 ft.", fist["description"])
        self.assertIn("2d6 + 4", fist["description"])
        self.assertEqual(len(g["reactions"]), 1)
        shield = g["reactions"][0]
        self.assertEqual(shield["id"], "shield")
        self.assertEqual(shield["name"], "Shield")
        self.assertEqual(shield["window"], {"kind": "ally_attacked"})
        self.assertEqual(shield["effect"], {"kind": "ac_bonus", "bonus": 2})
        self.assertNotIn("usage", shield)
        self.assertNotIn("source", shield["window"])
        self.assertIn("+2 bonus", shield["description"])
        self.assertIn("within 5 feet", shield["description"])
        self.assertIn("Before the attack roll", shield["description"])
        self.assertIn("Not the Shield spell", shield["description"])
        self.assertIn("2 or 0", shield["description"])
        self.assertIn("not an amulet item", shield["description"])
        self.assertIn("No new hash tag", shield["description"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "regen" for t in g["traits"]))
        self.assertEqual([a["name"] for a in TABLE["shield-guardian"]["attacks"]], ["Fist"])

    def test_erinyes(self):
        # Was an honest partial; complete since the Parry ledger flip (#539), because Parry is live and no other gap remains. Hellish Weapons is magic_weapons plus the printed 3d8 poison
        # on every weapon line. Magic Resistance is live. The longbow poison is
        # until_cured (SRD: removed by the lesser restoration spell or similar magic).
        # Parry is live (CONTENT_CONVENTIONS §80). No rope of entanglement. a6212be index erinyes.
        e = load("erinyes")
        self.assertEqual((e["$schema"], e["derive"], e["id"]),
                         ("monster@5", True, "srd51.monster.erinyes"))
        self.assertEqual(e["name"], "Erinyes")
        self.assertEqual((e["size"], e["type"], e["tags"], e["alignment"]),
                         ("medium", "fiend", ["devil"], "lawful evil"))
        self.assertEqual(e["armor_class"], {"value": 18, "note": "plate"})
        self.assertEqual([item["item"] for item in e["equipment"]], [
            "srd51.item.plate_armor", "srd51.item.longsword", "srd51.item.longbow",
        ])
        self.assertEqual([item.get("equipped", False) for item in e["equipment"]], [True, True, False])
        self.assertNotIn("natural_armor", e)
        self.assertEqual(e["hands"], 2)
        self.assertEqual(e["hit_points"], {"average": 153, "formula": "18d8+72"})
        self.assertEqual(e["speed"], {"walk": 30, "fly": 60})
        self.assertNotIn("hover", e["speed"])
        self.assertEqual(e["abilities"], {"str": 18, "dex": 16, "con": 18, "int": 14, "wis": 14, "cha": 18})
        self.assertEqual(e["saving_throws"], {"dex": 7, "con": 8, "wis": 6, "cha": 8})
        self.assertNotIn("skills", e)
        self.assertEqual(e["damage_resistances"], ["cold"])
        self.assertEqual(e["damage_immunities"], ["fire", "poison"])
        self.assertNotIn("damage_vulnerabilities", e)
        self.assertEqual(e["condition_immunities"], ["poisoned"])
        self.assertEqual(e["senses"], {"truesight": 120, "passive_perception": 12})
        self.assertEqual(e["languages"], ["Infernal", "telepathy 120 ft."])
        self.assertEqual(e["challenge"], {"rating": "12", "xp": 8400})
        self.assertEqual(e["proficiency_bonus"], 4)
        self.assertNotIn("spellcasting", e)
        self.assertNotIn("erinyes", DEFERRED)
        self.assertNotIn("rope", json.dumps(e))
        traits = {t["id"]: t for t in e["traits"]}
        self.assertEqual(list(traits), [
            "damage_resistances_nonmagical", "hellish_weapons", "magic_resistance", "multiattack",
        ])
        resist = traits["damage_resistances_nonmagical"]
        self.assertEqual(resist["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertIn("nonmagical attacks that aren't silvered", resist["description"])
        self.assertNotIn("nonmagical weapons", resist["description"])
        self.assertEqual(traits["hellish_weapons"]["effect"], {"kind": "magic_weapons"})
        self.assertIn("3d8", traits["hellish_weapons"]["description"])
        self.assertEqual(traits["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
        self.assertEqual(traits["multiattack"]["description"], "The erinyes makes three attacks.")
        self.assertEqual(
            {o["id"]: o["attacks"] for o in traits["multiattack"]["effect"]["options"]},
            {
                "longsword_x3": ["longsword", "longsword", "longsword"],
                "longsword_x2_longbow": ["longsword", "longsword", "longbow"],
                "longsword_longbow_x2": ["longsword", "longbow", "longbow"],
                "longbow_x3": ["longbow", "longbow", "longbow"],
                "longsword_two_handed_x3": ["longsword_two_handed", "longsword_two_handed", "longsword_two_handed"],
                "longsword_two_handed_x2_longbow": ["longsword_two_handed", "longsword_two_handed", "longbow"],
                "longsword_two_handed_longbow_x2": ["longsword_two_handed", "longbow", "longbow"],
            },
        )
        acts = {a["id"]: a for a in e["actions"]}
        self.assertEqual(list(acts), ["longsword", "longsword_two_handed", "longbow"])
        sword = acts["longsword"]
        self.assertEqual(sword["weapon"], "srd51.item.longsword")
        self.assertNotIn("use", sword)
        self.assertEqual((sword["to_hit"], sword["reach"], sword["ability"], sword["damage"]),
                         (8, 5, "str", [{"dice": "1d8+4", "type": "slashing"}, {"dice": "3d8", "type": "poison"}]))
        self.assertNotIn("on_hit", sword)
        two = acts["longsword_two_handed"]
        self.assertEqual(two["use"], "two_hands")
        self.assertEqual((two["to_hit"], two["damage"]),
                         (8, [{"dice": "1d10+4", "type": "slashing"}, {"dice": "3d8", "type": "poison"}]))
        bow = acts["longbow"]
        self.assertEqual(bow["weapon"], "srd51.item.longbow")
        self.assertEqual((bow["to_hit"], bow["range"], bow["ability"], bow["damage"]),
                         (7, [150, 600], "dex", [{"dice": "1d8+3", "type": "piercing"}, {"dice": "3d8", "type": "poison"}]))
        self.assertEqual(bow["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 14},
            "apply": [{"condition": "poisoned", "duration": {"kind": "until_cured"}}],
        }])
        self.assertNotIn("repeat_save", json.dumps(bow["on_hit"]))
        self.assertIn("removed by the lesser restoration spell or similar magic", bow["description"])
        self.assertNotIn("1 minute", bow["description"])
        self.assertEqual(len(e["reactions"]), 1)
        parry = e["reactions"][0]
        self.assertEqual(parry["id"], "parry")
        self.assertEqual(parry["name"], "Parry")
        self.assertEqual(parry["window"], {"kind": "being_hit", "melee_only": True, "requires_sight": True})
        self.assertEqual(parry["effect"], {"kind": "ac_bonus", "bonus": 4})
        self.assertIn("adds 4 to its AC", parry["description"])
        self.assertEqual([a["name"] for a in TABLE["erinyes"]["attacks"]], ["Longsword", "Longbow"])

    def test_devil_batch(self):
        # Azer, lemure, barbed devil, and bearded devil. Honest partials. The standing two stay deferred.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        azer = load("azer")
        self.assertEqual((azer["size"], azer["type"], azer["alignment"], azer["hands"]),
                         ("medium", "elemental", "lawful neutral", 2))
        self.assertNotIn("tags", azer)
        self.assertEqual(azer["natural_armor"], {"base": 14, "dex": True})
        self.assertEqual(azer["armor_class"], {"value": 17, "note": "natural armor, shield"})
        self.assertEqual(TABLE["azer"]["ac"], [15, 17])
        self.assertEqual(azer["equipment"], [
            {"item": "srd51.item.shield", "equipped": True},
            {"item": "srd51.item.warhammer", "equipped": True},
        ])
        self.assertEqual(azer["emits_light"], {"bright_ft": 10, "dim_ft": 10})
        self.assertEqual(azer["hit_points"], {"average": 39, "formula": "6d8+12"})
        self.assertEqual(azer["saving_throws"], {"con": 4})
        self.assertEqual(azer["damage_immunities"], ["fire", "poison"])
        self.assertNotIn("damage_resistances", azer)
        self.assertEqual(azer["condition_immunities"], ["poisoned"])
        self.assertEqual(azer["senses"], {"passive_perception": 11})
        self.assertNotIn("darkvision", azer["senses"])
        self.assertEqual(azer["languages"], ["Ignan"])
        self.assertNotIn("effect", trait("azer", "heated_body"))
        self.assertIn("1d10", trait("azer", "heated_body")["description"])
        self.assertIn("Descriptive only", trait("azer", "heated_body")["description"])
        self.assertNotIn("effect", trait("azer", "heated_weapons"))
        self.assertIn("included in the attack", trait("azer", "heated_weapons")["description"])
        self.assertNotIn("effect", trait("azer", "illumination"))
        self.assertNotIn("Descriptive only", trait("azer", "illumination")["description"])
        hammer = act("azer", "warhammer")
        two = act("azer", "warhammer_two_handed")
        self.assertEqual(hammer["weapon"], "srd51.item.warhammer")
        self.assertNotIn("use", hammer)
        self.assertNotIn("attack_bonus", hammer)
        self.assertEqual((hammer["to_hit"], hammer["damage"]), (5, [
            {"dice": "1d8+3", "type": "bludgeoning"},
            {"dice": "1d6", "type": "fire"},
        ]))
        self.assertEqual((two["use"], two["to_hit"], two["damage"]), ("two_hands", 5, [
            {"dice": "1d10+3", "type": "bludgeoning"},
            {"dice": "1d6", "type": "fire"},
        ]))

        lemure = load("lemure")
        self.assertEqual((lemure["size"], lemure["type"], lemure["tags"], lemure["alignment"]),
                         ("medium", "fiend", ["devil"], "lawful evil"))
        self.assertNotIn("natural_armor", lemure)
        self.assertEqual(lemure["armor_class"], {"value": 7})
        self.assertEqual(lemure["hit_points"], {"average": 13, "formula": "3d8"})
        self.assertEqual(lemure["speed"], {"walk": 15})
        self.assertEqual(lemure["damage_resistances"], ["cold"])
        self.assertEqual(lemure["damage_immunities"], ["fire", "poison"])
        self.assertEqual(lemure["condition_immunities"], ["charmed", "frightened", "poisoned"])
        self.assertEqual(lemure["senses"], {"darkvision": 120, "passive_perception": 10})
        self.assertEqual(lemure["languages"], ["understands Infernal but can't speak"])
        self.assertEqual(trait("lemure", "devils_sight")["effect"], {"kind": "devils_sight"})
        self.assertNotIn("no engine flag", trait("lemure", "devils_sight")["description"])
        self.assertNotIn("effect", trait("lemure", "hellish_rejuvenation"))
        self.assertIn("Not regen", trait("lemure", "hellish_rejuvenation")["description"])
        self.assertNotIn("regen", {t.get("effect", {}).get("kind") for t in lemure["traits"]})
        fist = act("lemure", "fist")
        # #453 asked for damage_ability none so a Strength change cannot rewrite a bare 1d4.
        # CONTENT_CONVENTIONS §14 reserves none for a print that omits a modifier (Gelatinous
        # Cube Pseudopod, Camel Bite: Str would add a non-zero bonus the block does not print).
        # Lemure Str is 10, so the modifier is +0 and "2 (1d4) bludgeoning" is that modifier.
        # §23 keeps the ability so Strength Drain recomputes it. Commoner Club is the same +0 case.
        self.assertEqual(fist["natural"], {"dice": "1d4", "ability": "str"})
        self.assertNotIn("damage_ability", fist["natural"])
        self.assertEqual(fist["ability"], "str")
        self.assertEqual(fist["attack_bonus"]["value"], 3)
        self.assertIn("prints +3", fist["attack_bonus"]["reason"])
        self.assertEqual((fist["to_hit"], fist["damage"]), (3, [{"dice": "1d4", "type": "bludgeoning"}]))
        self.assertIn("+3 to hit", fist["description"])
        self.assertIn("2 (1d4) bludgeoning", fist["description"])
        self.assertNotIn("multiattack", {t["id"] for t in lemure["traits"]})

        barbed = load("barbed-devil")
        self.assertEqual((barbed["size"], barbed["type"], barbed["tags"], barbed["alignment"], barbed["hands"]),
                         ("medium", "fiend", ["devil"], "lawful evil", 2))
        self.assertEqual(barbed["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(barbed["armor_class"]["value"], 15)
        self.assertEqual(barbed["hit_points"], {"average": 110, "formula": "13d8+52"})
        self.assertEqual(barbed["saving_throws"], {"str": 6, "con": 7, "wis": 5, "cha": 5})
        self.assertEqual(barbed["skills"], {"deception": 5, "insight": 5, "perception": 8})
        self.assertEqual(barbed["damage_resistances"], ["cold"])
        self.assertEqual(barbed["senses"], {"darkvision": 120, "passive_perception": 18})
        self.assertEqual(barbed["languages"], ["Infernal", "telepathy 120 ft."])
        self.assertEqual(trait("barbed-devil", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertIn("nonmagical attacks that aren't silvered",
                      trait("barbed-devil", "damage_resistances_nonmagical")["description"])
        self.assertNotIn("weapons", trait("barbed-devil", "damage_resistances_nonmagical")["description"])
        self.assertEqual(trait("barbed-devil", "magic_resistance")["effect"],
                         {"kind": "save_advantage", "magical": True})
        self.assertNotIn("effect", trait("barbed-devil", "barbed_hide"))
        self.assertIn("1d10", trait("barbed-devil", "barbed_hide")["description"])
        self.assertIn("Descriptive only", trait("barbed-devil", "barbed_hide")["description"])
        self.assertEqual(trait("barbed-devil", "devils_sight")["effect"], {"kind": "devils_sight"})
        self.assertEqual(opts("barbed-devil"), {
            "tail_claws": ["tail", "claw", "claw"],
            "hurl_flame_x2": ["hurl_flame", "hurl_flame"],
        })
        claw = act("barbed-devil", "claw")
        tail = act("barbed-devil", "tail")
        flame = act("barbed-devil", "hurl_flame")
        self.assertEqual(claw["natural"], {"dice": "1d6", "ability": "str"})
        self.assertNotIn("attack_bonus", claw)
        self.assertEqual((claw["to_hit"], claw["damage"]), (6, [{"dice": "1d6+3", "type": "piercing"}]))
        self.assertEqual(tail["natural"], {"dice": "2d6", "ability": "str"})
        self.assertEqual((tail["to_hit"], tail["reach"], tail["damage"]),
                         (6, 5, [{"dice": "2d6+3", "type": "piercing"}]))
        self.assertEqual(flame["kind"], "ranged_weapon_attack")
        self.assertEqual(flame["natural"], {"dice": "3d6", "ability": "dex", "damage_ability": "none"})
        self.assertEqual(flame["ability"], "none")
        self.assertEqual(flame["attack_bonus"]["value"], 5)
        self.assertIn("Cha +2 + PB 3", flame["attack_bonus"]["reason"])
        self.assertEqual((flame["to_hit"], flame["range"], flame["damage"]),
                         (5, [150, 150], [{"dice": "3d6", "type": "fire"}]))
        self.assertNotIn("on_hit", flame)
        self.assertIn("descriptive only", flame["description"])
        self.assertIn("catches fire", flame["description"])

        beard = load("bearded-devil")
        self.assertEqual((beard["size"], beard["type"], beard["tags"], beard["alignment"]),
                         ("medium", "fiend", ["devil"], "lawful evil"))
        self.assertEqual(beard["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(beard["armor_class"]["value"], 13)
        self.assertEqual(beard["equipment"], [{"item": "srd51.item.glaive", "equipped": True}])
        self.assertEqual(beard["hit_points"], {"average": 52, "formula": "8d8+16"})
        self.assertEqual(beard["saving_throws"], {"str": 5, "con": 4, "wis": 2})
        self.assertEqual(beard["damage_resistances"], ["cold"])
        self.assertNotIn("frightened", beard["condition_immunities"])
        self.assertEqual(beard["senses"], {"darkvision": 120, "passive_perception": 10})
        self.assertEqual(trait("bearded-devil", "damage_resistances_nonmagical")["effect"], {
            "kind": "damage_mitigation",
            "resistances": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]},
        })
        self.assertIn("nonmagical attacks that aren't silvered",
                      trait("bearded-devil", "damage_resistances_nonmagical")["description"])
        self.assertEqual(trait("bearded-devil", "magic_resistance")["effect"],
                         {"kind": "save_advantage", "magical": True})
        self.assertNotIn("effect", trait("bearded-devil", "steadfast"))
        self.assertIn("not a frightened immunity", trait("bearded-devil", "steadfast")["description"])
        self.assertEqual(trait("bearded-devil", "devils_sight")["effect"], {"kind": "devils_sight"})
        self.assertEqual(opts("bearded-devil"), {"beard_glaive": ["beard", "glaive"]})
        beard_atk = act("bearded-devil", "beard")
        glaive = act("bearded-devil", "glaive")
        self.assertEqual(beard_atk["natural"], {"dice": "1d8", "ability": "str"})
        self.assertNotIn("attack_bonus", beard_atk)
        self.assertEqual(beard_atk["damage_override"]["dice"], "1d8+2")
        self.assertIn("1d8 + 2", beard_atk["damage_override"]["reason"])
        self.assertEqual((beard_atk["to_hit"], beard_atk["reach"], beard_atk["damage"]),
                         (5, 5, [{"dice": "1d8+2", "type": "piercing"}]))
        self.assertEqual(beard_atk["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 12},
            "apply": [{
                "condition": "poisoned",
                "duration": {"kind": "rounds", "n": 10},
                "repeat_save": "end_of_turn",
            }],
        }])
        self.assertNotIn("curse", beard_atk)
        self.assertIn("not mummy curse.no_regain_hp", beard_atk["description"])
        self.assertEqual(glaive["weapon"], "srd51.item.glaive")
        self.assertEqual(glaive["use"], "two_hands")
        self.assertNotIn("on_hit", glaive)
        self.assertNotIn("attack_bonus", glaive)
        self.assertNotIn("damage_override", glaive)
        self.assertEqual((glaive["to_hit"], glaive["reach"], glaive["damage"]),
                         (5, 10, [{"dice": "1d10+3", "type": "slashing"}]))
        self.assertIn("Infernal Wound is deferred entirely", glaive["description"])
        self.assertIn("No stub", glaive["description"])

        for idx in ("mage",):
            self.assertIn(idx, DEFERRED)
            self.assertNotIn(idx, TABLE)
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)

    def test_dv_bone_horned_ice_devils(self):
        # DV: bone devil, horned devil, ice devil. Devil's Sight is engine data since #537 (CONTENT_CONVENTIONS §85);
        # the bone devil is complete since #543 (Devil's Sight was its only partial reason), and the horned and ice devils stay partial for other gaps.
        # Imp and quasit stay held and are not touched here.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        mitigation = {"kind": "damage_mitigation",
                      "resistances": {"nonmagical_not_silvered": ["bludgeoning", "piercing", "slashing"]}}
        for idx in ("bone-devil", "horned-devil", "ice-devil"):
            d = load(idx)
            self.assertEqual((d["size"], d["type"], d["tags"], d["alignment"], d["hands"]),
                             ("large", "fiend", ["devil"], "lawful evil", 2))
            self.assertTrue(d["derive"])
            self.assertEqual(d["condition_immunities"], ["poisoned"])
            self.assertEqual(d["languages"], ["Infernal", "telepathy 120 ft."])
            self.assertEqual(trait(idx, "damage_resistances_nonmagical")["effect"], mitigation)
            self.assertEqual(trait(idx, "magic_resistance")["effect"], {"kind": "save_advantage", "magical": True})
            self.assertEqual(trait(idx, "devils_sight")["effect"], {"kind": "devils_sight"})
            self.assertNotIn("Descriptive only", trait(idx, "devils_sight")["description"])
            self.assertEqual(d["senses"].get("darkvision"), 120)
            self.assertNotIn("keen_senses", {t.get("effect", {}).get("kind") for t in d["traits"]})
            self.assertNotIn("visual", d)

        bone = load("bone-devil")
        self.assertEqual(bone["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(bone["armor_class"]["value"], 19)
        self.assertEqual(bone["hit_points"], {"average": 142, "formula": "15d10+60"})
        self.assertEqual(bone["speed"], {"walk": 40, "fly": 40})
        self.assertEqual(bone["saving_throws"], {"int": 5, "wis": 6, "cha": 7})
        self.assertEqual(bone["skills"], {"deception": 7, "insight": 6})
        self.assertEqual(bone["proficiency_bonus"], 4)
        self.assertEqual(bone["damage_resistances"], ["cold"])
        self.assertEqual(bone["damage_immunities"], ["fire", "poison"])
        self.assertEqual(bone["senses"], {"darkvision": 120, "passive_perception": 12})
        self.assertIn("nonmagical attacks that aren't silvered",
                      trait("bone-devil", "damage_resistances_nonmagical")["description"])
        self.assertEqual(opts("bone-devil"), {"claws_sting": ["claw", "claw", "sting"]})
        claw = act("bone-devil", "claw")
        sting = act("bone-devil", "sting")
        self.assertEqual(claw["natural"], {"dice": "1d8", "ability": "str"})
        self.assertNotIn("attack_bonus", claw)
        self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                         (8, 10, [{"dice": "1d8+4", "type": "slashing"}]))
        self.assertEqual(sting["natural"], {"dice": "2d8", "ability": "str"})
        self.assertNotIn("attack_bonus", sting)
        self.assertNotIn("damage_override", sting)
        self.assertEqual((sting["to_hit"], sting["reach"], sting["damage"]), (8, 10, [
            {"dice": "2d8+4", "type": "piercing"}, {"dice": "5d6", "type": "poison"}]))
        self.assertEqual(sting["on_hit"], [{
            "kind": "save_condition",
            "save": {"ability": "con", "dc": 14},
            "apply": [{"condition": "poisoned", "duration": {"kind": "rounds", "n": 10}, "repeat_save": "end_of_turn"}],
        }])
        self.assertIn("1 minute", sting["description"])

        horned = load("horned-devil")
        self.assertEqual(horned["natural_armor"], {"base": 15, "dex": True})
        self.assertEqual(horned["armor_class"]["value"], 18)
        self.assertEqual(horned["hit_points"], {"average": 178, "formula": "17d10+85"})
        self.assertEqual(horned["speed"], {"walk": 20, "fly": 60})
        self.assertEqual(horned["saving_throws"], {"str": 10, "dex": 7, "wis": 7, "cha": 7})
        self.assertNotIn("skills", horned)
        self.assertEqual(horned["proficiency_bonus"], 4)
        self.assertEqual(horned["damage_resistances"], ["cold"])
        self.assertEqual(horned["damage_immunities"], ["fire", "poison"])
        self.assertEqual(horned["senses"], {"darkvision": 120, "passive_perception": 13})
        self.assertIn("nonmagical attacks not made with silvered weapons",
                      trait("horned-devil", "damage_resistances_nonmagical")["description"])
        self.assertEqual(opts("horned-devil"), {
            "fork_fork_tail": ["fork", "fork", "tail"],
            "fork_fork_hurl_flame": ["fork", "fork", "hurl_flame"],
            "fork_tail_hurl_flame": ["fork", "tail", "hurl_flame"],
            "fork_hurl_flame_x2": ["fork", "hurl_flame", "hurl_flame"],
            "tail_hurl_flame_x2": ["tail", "hurl_flame", "hurl_flame"],
            "hurl_flame_x3": ["hurl_flame", "hurl_flame", "hurl_flame"],
        })
        fork = act("horned-devil", "fork")
        tail = act("horned-devil", "tail")
        flame = act("horned-devil", "hurl_flame")
        self.assertEqual(fork["natural"], {"dice": "2d8", "ability": "str"})
        self.assertNotIn("attack_bonus", fork)
        self.assertEqual((fork["to_hit"], fork["reach"], fork["damage"]),
                         (10, 10, [{"dice": "2d8+6", "type": "piercing"}]))
        self.assertEqual(tail["natural"], {"dice": "1d8", "ability": "str"})
        self.assertNotIn("attack_bonus", tail)
        self.assertEqual((tail["to_hit"], tail["reach"], tail["damage"]),
                         (10, 10, [{"dice": "1d8+6", "type": "piercing"}]))
        self.assertNotIn("on_hit", tail)
        self.assertIn("Infernal Wound is deferred entirely", tail["description"])
        self.assertIn("No stub", tail["description"])
        self.assertEqual(flame["kind"], "ranged_weapon_attack")
        self.assertEqual(flame["natural"], {"dice": "4d6", "ability": "dex", "damage_ability": "none"})
        self.assertEqual(flame["ability"], "none")
        self.assertNotIn("attack_bonus", flame)
        self.assertIn("Cha +3 + PB 4", flame["description"])
        self.assertIn("no attack_bonus", flame["description"])
        self.assertEqual((flame["to_hit"], flame["range"], flame["damage"]),
                         (7, [150, 150], [{"dice": "4d6", "type": "fire"}]))
        self.assertNotIn("on_hit", flame)
        self.assertIn("descriptive only", flame["description"])
        self.assertIn("catches fire", flame["description"])

        ice = load("ice-devil")
        self.assertEqual(ice["natural_armor"], {"base": 16, "dex": True})
        self.assertEqual(ice["armor_class"]["value"], 18)
        self.assertEqual(ice["hit_points"], {"average": 180, "formula": "19d10+76"})
        self.assertEqual(ice["speed"], {"walk": 40})
        self.assertEqual(ice["saving_throws"], {"dex": 7, "con": 9, "wis": 7, "cha": 9})
        self.assertNotIn("skills", ice)
        self.assertEqual(ice["proficiency_bonus"], 5)
        self.assertNotIn("damage_resistances", ice)
        self.assertEqual(ice["damage_immunities"], ["cold", "fire", "poison"])
        self.assertEqual(TABLE["ice-devil"]["damage_immunities"], ["fire", "poison"])
        self.assertEqual(ice["senses"], {"blindsight": 60, "darkvision": 120, "passive_perception": 12})
        self.assertEqual(opts("ice-devil"), {"bite_claws_tail": ["bite", "claws", "tail"]})
        for aid, nat, reach, hit, kind in (("bite", "2d6", 5, "2d6+5", "piercing"), ("claws", "2d4", 5, "2d4+5", "slashing"),
                                           ("tail", "2d6", 10, "2d6+5", "bludgeoning")):
            a = act("ice-devil", aid)
            self.assertEqual(a["natural"], {"dice": nat, "ability": "str"}, aid)
            self.assertNotIn("attack_bonus", a)
            self.assertEqual((a["to_hit"], a["reach"], a["damage"]), (10, reach, [
                {"dice": hit, "type": kind}, {"dice": "3d6", "type": "cold"}]), aid)
            self.assertNotIn("on_hit", a)
        wall = act("ice-devil", "wall_of_ice")
        self.assertEqual(wall["kind"], "special")
        self.assertEqual(wall["name"], "Wall of Ice (Recharge 6)")
        self.assertNotIn("usage", wall)
        self.assertNotIn("effect", wall)
        self.assertIn("DC 17 Dexterity", wall["description"])
        self.assertIn("DC 17 Constitution", wall["description"])
        self.assertIn("Descriptive only", wall["description"])

        for idx in ("imp", "quasit"):
            self.assertTrue((PACK / "monsters" / f"{idx}.json").exists(), idx)

    def test_sm1_small_beasts(self):
        # SM1: bat, lizard, weasel, spider, octopus, and the diseased giant rat variant. monster@5, derive: true.
        # Echolocation carries the §79 kind. Description-only (no engine state): Spider Climb, Web Sense, Web Walker, Hold Breath,
        # Underwater Camouflage, Water Breathing, and the diseased rat's disease. Octopus Ink Cloud was description-only when
        # SM1 authored it; it is create_zone since #544 (CONTENT_CONVENTIONS §86).

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def desc_only(idx, tid):
            self.assertNotIn("effect", trait(idx, tid), (idx, tid))

        for idx in ("bat", "lizard", "weasel", "spider", "octopus", "giant-rat-diseased"):
            d = load(idx)
            self.assertEqual(d["$schema"], "monster@5", idx)
            self.assertTrue(d["derive"], idx)
            self.assertEqual((d["type"], d["alignment"], d["hands"]), ("beast", "unaligned", 0), idx)
            self.assertNotIn("visual", d, idx)
            self.assertNotIn("natural_armor", d, idx)
            self.assertEqual(d["proficiency_bonus"], 2, idx)
            self.assertEqual(d["languages"], [], idx)

        def flat_attack(idx, aid, to_hit, kind="piercing"):
            a = act(idx, aid)
            self.assertEqual((a["kind"], a["to_hit"], a["reach"], a["targets"], a["damage"]),
                             ("melee_weapon_attack", to_hit, 5, 1, [{"flat": 1, "type": kind}]), (idx, aid))
            for key in ("natural", "attack_bonus", "damage_override"):
                self.assertNotIn(key, a, (idx, aid, key))
            return a

        bat = load("bat")
        self.assertEqual((bat["size"], bat["armor_class"], bat["hit_points"], bat["speed"]),
                         ("tiny", {"value": 12}, {"average": 1, "formula": "1d4-1"}, {"walk": 5, "fly": 30}))
        self.assertEqual(bat["abilities"], {"str": 2, "dex": 15, "con": 8, "int": 2, "wis": 12, "cha": 4})
        self.assertEqual(bat["senses"], {"blindsight": 60, "passive_perception": 11})
        self.assertEqual(bat["challenge"], {"rating": "0", "xp": 10})
        self.assertNotIn("skills", bat)
        self.assertEqual(trait("bat", "echolocation")["effect"], {"kind": "echolocation"})   # §79
        self.assertEqual(trait("bat", "keen_hearing")["effect"], {"kind": "keen_senses", "senses": ["hearing"]})
        self.assertEqual({t["id"] for t in bat["traits"]}, {"echolocation", "keen_hearing"})
        self.assertNotIn("on_hit", flat_attack("bat", "bite", 0))
        self.assertIn("one creature", act("bat", "bite")["description"])

        liz = load("lizard")
        self.assertEqual((liz["size"], liz["armor_class"], liz["hit_points"], liz["speed"]),
                         ("tiny", {"value": 10}, {"average": 2, "formula": "1d4"}, {"walk": 20, "climb": 20}))
        self.assertEqual(liz["abilities"], {"str": 2, "dex": 11, "con": 10, "int": 1, "wis": 8, "cha": 3})
        self.assertEqual(liz["senses"], {"darkvision": 30, "passive_perception": 9})
        self.assertEqual(liz["traits"], [])
        self.assertNotIn("on_hit", flat_attack("lizard", "bite", 0))

        wea = load("weasel")
        self.assertEqual((wea["size"], wea["armor_class"], wea["hit_points"], wea["speed"]),
                         ("tiny", {"value": 13}, {"average": 1, "formula": "1d4-1"}, {"walk": 30}))
        self.assertEqual(wea["abilities"], {"str": 3, "dex": 16, "con": 8, "int": 2, "wis": 12, "cha": 3})
        self.assertEqual(wea["skills"], {"perception": 3, "stealth": 5})
        self.assertEqual(wea["senses"], {"passive_perception": 13})
        self.assertNotIn("passive_perception_reason", wea)
        self.assertEqual(trait("weasel", "keen_hearing_and_smell")["effect"],
                         {"kind": "keen_senses", "senses": ["hearing", "smell"]})
        self.assertNotIn("on_hit", flat_attack("weasel", "bite", 5))
        # a6212be says "one creature"; SRD 5.1 prints "one target".
        self.assertIn("one target", act("weasel", "bite")["description"])
        self.assertNotIn("one creature", act("weasel", "bite")["description"])

        spi = load("spider")
        self.assertEqual((spi["size"], spi["armor_class"], spi["hit_points"], spi["speed"]),
                         ("tiny", {"value": 12}, {"average": 1, "formula": "1d4-1"}, {"walk": 20, "climb": 20}))
        self.assertEqual(spi["abilities"], {"str": 2, "dex": 14, "con": 8, "int": 1, "wis": 10, "cha": 2})
        self.assertEqual(spi["skills"], {"stealth": 4})
        self.assertEqual(spi["senses"], {"darkvision": 30, "passive_perception": 10})   # a6212be lists 12; the print is 10
        self.assertNotIn("passive_perception_reason", spi)
        for tid in ("spider_climb", "web_sense", "web_walker"):
            desc_only("spider", tid)
        self.assertEqual({t["id"] for t in spi["traits"]}, {"spider_climb", "web_sense", "web_walker"})
        self.assertEqual(flat_attack("spider", "bite", 4)["on_hit"], [{
            "kind": "save_condition", "save": {"ability": "con", "dc": 9},
            "damage": [{"dice": "1d4", "type": "poison"}], "on_success": "none"}])
        self.assertIn("DC 9 Constitution saving throw or take 2 (1d4) poison damage", act("spider", "bite")["description"])

        octo = load("octopus")
        self.assertEqual((octo["size"], octo["armor_class"], octo["hit_points"], octo["speed"]),
                         ("small", {"value": 12}, {"average": 3, "formula": "1d6"}, {"walk": 5, "swim": 30}))
        self.assertEqual(octo["abilities"], {"str": 4, "dex": 15, "con": 11, "int": 3, "wis": 10, "cha": 4})
        self.assertEqual(octo["skills"], {"perception": 2, "stealth": 4})
        self.assertEqual(octo["senses"], {"darkvision": 30, "passive_perception": 12})
        for tid in ("hold_breath", "underwater_camouflage", "water_breathing"):
            desc_only("octopus", tid)
        self.assertIn("30 minutes", trait("octopus", "hold_breath")["description"])
        tent = flat_attack("octopus", "tentacles", 4, "bludgeoning")
        self.assertEqual(tent["on_hit"], [{"kind": "grapple", "escape_dc": 10, "exclusive": True}])
        ink = act("octopus", "ink_cloud")
        self.assertEqual(ink["kind"], "create_zone")
        self.assertEqual(ink["name"], "Ink Cloud (Recharges after a Short or Long Rest)")
        self.assertEqual(ink["zone"], {
            "shape": "sphere", "size_ft": 5, "anchor": "point", "footprint_fixed": True,
            "flags": ["heavy_obscured"]})
        self.assertEqual(ink["duration_rounds"], 10)
        self.assertEqual(ink["usage"], {"kind": "per_rest", "uses": 1, "rest": "short"})
        self.assertTrue(ink["requires_water"])
        self.assertTrue(ink["then_bonus_dash"])
        self.assertIn("5-foot-radius", ink["description"])
        self.assertNotIn("Descriptive only", ink["description"])

        gr, rat = load("giant-rat-diseased"), load("giant-rat")
        for key in ("size", "armor_class", "hit_points", "speed", "abilities", "senses", "challenge", "traits"):
            self.assertEqual(gr[key], rat[key], key)
        self.assertEqual(gr["challenge"], {"rating": "1/8", "xp": 25})
        self.assertEqual(gr["id"], "srd51.monster.giant_rat_diseased")
        self.assertEqual(gr["name"], "Giant Rat (Diseased)")
        bite = act("giant-rat-diseased", "bite")
        base = act("giant-rat", "bite")
        for key in ("kind", "natural", "to_hit", "reach", "targets", "damage"):
            self.assertEqual(bite[key], base[key], key)
        self.assertEqual((bite["to_hit"], bite["damage"]), (4, [{"dice": "1d4+2", "type": "piercing"}]))
        # The disease is description only: no save, no curse, no disease schedule, no poisoned rider.
        for key in ("on_hit", "curse", "disease", "save_effect"):
            self.assertNotIn(key, bite, key)
        self.assertIn("Hit: 4 (1d4 + 2) piercing damage.", bite["description"])   # a6212be prints 3; the print is 4
        self.assertIn("DC 10 Constitution saving throw or contract a disease", bite["description"])
        self.assertIn("can't regain hit points except by magical means", bite["description"])
        self.assertIn("decreases by 3 (1d6) every 24 hours", bite["description"])
        self.assertIn("Descriptive only", bite["description"])
        self.assertEqual(trait("giant-rat-diseased", "keen_smell")["effect"], {"kind": "keen_senses", "senses": ["smell"]})
        self.assertEqual(trait("giant-rat-diseased", "pack_tactics")["effect"], {"kind": "pack_tactics"})

        for idx in ("hawk", "frog", "sea_horse"):
            self.assertFalse((PACK / "monsters" / f"{idx}.json").exists(), idx)   # pool-pin blocked (couatl pool stays 42)

    def test_l1_adult_chromatic_dragons(self):
        flight = "The dragon can then fly up to half its flying speed."   # SRD 5.1 verbatim; Phase 1.2b then_fly
        expect = {
            "adult-white-dragon": {
                "cr": "13", "pb": 5, "ac": 18, "base": 18, "hp": (200, "16d12+96"),
                "speed": {"walk": 40, "burrow": 30, "fly": 80, "swim": 40},
                "saves": {"dex": 5, "con": 11, "wis": 6, "cha": 6},
                "skills": {"perception": 11, "stealth": 5},
                "immune": ["cold"], "cond": None, "fp": 14,
                "breath": ("cold_breath", "con", 19, {"shape": "cone", "size_ft": 60}, "12d8", "cold"),
                "mod": 6, "hit": 11, "extra": ("1d8", "cold"), "wa": (19, "2d6+6"),
                "flavor": "ice_walk",
            },
            "adult-black-dragon": {
                "cr": "14", "pb": 5, "ac": 19, "base": 17, "hp": (195, "17d12+85"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 7, "con": 10, "wis": 6, "cha": 8},
                "skills": {"perception": 11, "stealth": 7},
                "immune": ["acid"], "cond": None, "fp": 16,
                "breath": ("acid_breath", "dex", 18, {"shape": "line", "size_ft": 60, "width_ft": 5}, "12d8", "acid"),
                "mod": 6, "hit": 11, "extra": ("1d8", "acid"), "wa": (19, "2d6+6"),
                "flavor": "amphibious",
            },
            "adult-green-dragon": {
                "cr": "15", "pb": 5, "ac": 19, "base": 18, "hp": (207, "18d12+90"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 6, "con": 10, "wis": 7, "cha": 8},
                "skills": {"deception": 8, "insight": 7, "perception": 12, "persuasion": 8, "stealth": 6},
                "immune": ["poison"], "cond": ["poisoned"], "fp": 16,
                "breath": ("poison_breath", "con", 18, {"shape": "cone", "size_ft": 60}, "16d6", "poison"),
                "mod": 6, "hit": 11, "extra": ("2d6", "poison"), "wa": (19, "2d6+6"),
                "flavor": "amphibious",
            },
            "adult-blue-dragon": {
                "cr": "16", "pb": 5, "ac": 19, "base": 19, "hp": (225, "18d12+108"),
                "speed": {"walk": 40, "burrow": 30, "fly": 80},
                "saves": {"dex": 5, "con": 11, "wis": 7, "cha": 9},
                "skills": {"perception": 12, "stealth": 5},
                "immune": ["lightning"], "cond": None, "fp": 17,
                "breath": ("lightning_breath", "dex", 19, {"shape": "line", "size_ft": 90, "width_ft": 5}, "12d10", "lightning"),
                "mod": 7, "hit": 12, "extra": ("1d10", "lightning"), "wa": (20, "2d6+7"),
                "flavor": None,
            },
            "adult-red-dragon": {
                "cr": "17", "pb": 6, "ac": 19, "base": 19, "hp": (256, "19d12+133"),
                "speed": {"walk": 40, "climb": 40, "fly": 80},
                "saves": {"dex": 6, "con": 13, "wis": 7, "cha": 11},
                "skills": {"perception": 13, "stealth": 6},
                "immune": ["fire"], "cond": None, "fp": 19,
                "breath": ("fire_breath", "dex", 21, {"shape": "cone", "size_ft": 60}, "18d6", "fire"),
                "mod": 8, "hit": 14, "extra": ("2d6", "fire"), "wa": (22, "2d6+8"),
                "flavor": None,
            },
        }
        self.assertEqual(set(expect), ADULT_CHROMATIC)
        for idx, want in expect.items():
            d = load(idx)
            self.assertEqual(d["$schema"], "monster@7")
            self.assertIs(d["derive"], True)
            self.assertEqual(d["natural_armor"], {"base": want["base"], "dex": True})
            self.assertEqual(d["armor_class"]["value"], want["ac"])
            self.assertEqual(d["hit_points"], {"average": want["hp"][0], "formula": want["hp"][1]})
            self.assertEqual(d["speed"], want["speed"])
            self.assertEqual(d["saving_throws"], want["saves"])
            self.assertEqual(d["skills"], want["skills"])
            self.assertEqual(d["damage_immunities"], want["immune"])
            self.assertEqual(d.get("condition_immunities"), want["cond"])
            self.assertEqual(d["proficiency_bonus"], want["pb"])
            self.assertEqual(d["challenge"]["rating"], want["cr"])
            self.assertEqual(d["resources"], [{
                "id": "legendary_resistance", "name": "Legendary Resistance", "max": 3, "recharge": "long_rest",
            }])
            traits = {t["id"]: t for t in d["traits"]}
            self.assertNotIn("effect", traits["legendary_resistance"])
            self.assertIn("automatic, product choice M4", traits["legendary_resistance"]["description"])
            if want["flavor"]:
                self.assertNotIn("effect", traits[want["flavor"]])
            opt = traits["multiattack"]["effect"]["options"]
            self.assertEqual(opt, [{
                "id": "bite_claws", "attacks": ["bite", "claw", "claw"], "lead_action": "frightful_presence",
            }])
            actions = {a["id"]: a for a in d["actions"]}
            bite = actions["bite"]
            self.assertEqual(bite["natural"], {"dice": "2d10", "ability": "str"})
            self.assertNotIn("attack_bonus", bite)
            self.assertEqual(bite["damage"][1], {"dice": want["extra"][0], "type": want["extra"][1]})
            self.assertEqual(actions["tail"]["reach"], 15)
            fp = actions["frightful_presence"]
            self.assertEqual(fp["within_ft"], 120)
            self.assertEqual(fp["total_cover"], "no_skip")
            self.assertIs(fp["chooses_targets"], True)
            self.assertIs(fp["aware_only"], True)
            self.assertNotIn("repeat_disadvantage_in_sight", fp)
            self.assertEqual(fp["save"], {"ability": "wis", "dc": want["fp"]})
            self.assertEqual(fp["apply"], [{
                "condition": "frightened",
                "duration": {"kind": "rounds", "n": 10},
                "repeat_save": "end_of_turn",
            }])
            self.assertEqual(fp["immune_on_success"], {"hours": 24, "scope": "same_source"})
            self.assertIs(fp["immune_on_end"], True)
            self.assertNotIn("magical", fp)
            bid, ability, dc, area, dice, dtype = want["breath"]
            breath = actions[bid]
            self.assertEqual(breath["save"], {"ability": ability, "dc": dc})
            self.assertEqual(breath["area"], area)
            self.assertEqual(breath["damage"], [{"dice": dice, "type": dtype}])
            self.assertEqual(breath["on_success"], "half")
            self.assertEqual(breath["usage"], {"kind": "recharge", "min": 5})
            self.assertEqual(d["legendary_actions_per_round"], 3)
            legs = d["legendary_actions"]
            self.assertEqual([a["id"] for a in legs], ["detect", "tail_attack", "wing_attack"])
            self.assertEqual(legs[0]["use"], {"check": "perception"})
            self.assertNotIn("effect", legs[0])
            self.assertEqual(legs[1]["use"], {"attack": "tail"})
            self.assertEqual(legs[2]["cost"], 2)
            self.assertNotIn("use", legs[2])
            self.assertEqual(legs[2]["effect"], {
                "id": "wing_attack",
                "name": "Wing Attack",
                "kind": "save_effect",
                "within_ft": 10,
                "save": {"ability": "dex", "dc": want["wa"][0]},
                "damage": [{"dice": want["wa"][1], "type": "bludgeoning"}],
                "on_success": "none",
                "apply": [{"condition": "prone"}],
            })
            self.assertNotIn("total_cover", legs[2]["effect"])
            self.assertNotIn("chooses_targets", legs[2]["effect"])
            self.assertTrue(legs[2]["description"].endswith(flight))
            self.assertEqual(legs[2].get("then_fly"), "half_fly_speed")
            self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite", "Claw", "Tail"])
        # a6212be tags adult red Fire Breath success_type none. The sentence says half.
        red_breath = {a["id"]: a for a in load("adult-red-dragon")["actions"]}["fire_breath"]
        self.assertIn("half as much damage", red_breath["description"])
        self.assertEqual(red_breath["on_success"], "half")

    def test_l2_adult_metallic_dragons(self):
        flight = "The dragon can then fly up to half its flying speed."   # SRD 5.1 verbatim; Phase 1.2b then_fly
        change_note = (
            "(CONTENT_CONVENTIONS §92. Live REPLACE select of humanoid and beast at CR at most its own. "
            "The couatl MERGE filter is not this pool. Gear absorbed or borne stays deferred: these files have no equipment[]. "
            "The built-in AI never enters a form.)"
        )
        shared = (
            "(Descriptive only: Breath Weapons is one shared recharge, and shared recharge is not two actions "
            "(CONTENT_CONVENTIONS 29). "
        )
        expect = {
            "adult-brass-dragon": {
                "cr": "13", "xp": 10000, "pb": 5, "ac": 18, "base": 18, "hp": (172, "15d12+75"),
                "speed": {"walk": 40, "burrow": 30, "fly": 80},
                "saves": {"dex": 5, "con": 10, "wis": 6, "cha": 8},
                "skills": {"history": 7, "perception": 11, "persuasion": 8, "stealth": 5},
                "immune": ["fire"], "fp": 16, "mod": 6, "hit": 11,
                "breath": ("fire_breath", "dex", 18, {"shape": "line", "size_ft": 60, "width_ft": 5}, "13d6", "fire"),
                "second": ("sleep_breath", shared + "Mechanical Sleep, timed unconscious, and an ends-on-damage break are not authored. Fire Breath is the mechanical save_effect. See docs/SRD_MONSTERS_DEFERRED.md.)"),
                "wa": (19, "2d6+6"), "amphibious": False, "change": False,
            },
            "adult-copper-dragon": {
                "cr": "14", "xp": 11500, "pb": 5, "ac": 18, "base": 17, "hp": (184, "16d12+80"),
                "speed": {"walk": 40, "climb": 40, "fly": 80},
                "saves": {"dex": 6, "con": 10, "wis": 7, "cha": 8},
                "skills": {"deception": 8, "perception": 12, "stealth": 6},
                "immune": ["acid"], "fp": 16, "mod": 6, "hit": 11,
                "breath": ("acid_breath", "dex", 18, {"shape": "line", "size_ft": 60, "width_ft": 5}, "12d8", "acid"),
                "second": ("slowing_breath", "its speed is halved"),
                "wa": (19, "2d6+6"), "amphibious": False, "change": False,
            },
            "adult-bronze-dragon": {
                "cr": "15", "xp": 13000, "pb": 5, "ac": 19, "base": 19, "hp": (212, "17d12+102"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 5, "con": 11, "wis": 7, "cha": 9},
                "skills": {"insight": 7, "perception": 12, "stealth": 5},
                "immune": ["lightning"], "fp": 17, "mod": 7, "hit": 12,
                "breath": ("lightning_breath", "dex", 19, {"shape": "line", "size_ft": 90, "width_ft": 5}, "12d10", "lightning"),
                "second": ("repulsion_breath", "pushed 60 feet away from the dragon"),
                "wa": (20, "2d6+7"), "amphibious": True, "change": True,
            },
            "adult-silver-dragon": {
                "cr": "16", "xp": 15000, "pb": 5, "ac": 19, "base": 19, "hp": (243, "18d12+126"),
                "speed": {"walk": 40, "fly": 80},
                "saves": {"dex": 5, "con": 12, "wis": 6, "cha": 10},
                "skills": {"arcana": 8, "history": 8, "perception": 11, "stealth": 5},
                "immune": ["cold"], "fp": 18, "mod": 8, "hit": 13,
                "breath": ("cold_breath", "con", 20, {"shape": "cone", "size_ft": 60}, "13d8", "cold"),
                "second": ("paralyzing_breath", shared + "Mechanical paralysis, a paralyzed condition, and a repeat save are not authored. Cold Breath is the mechanical save_effect. See docs/SRD_MONSTERS_DEFERRED.md.)"),
                "wa": (21, "2d6+8"), "amphibious": False, "change": True,
            },
            "adult-gold-dragon": {
                "cr": "17", "xp": 18000, "pb": 6, "ac": 19, "base": 17, "hp": (256, "19d12+133"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 8, "con": 13, "wis": 8, "cha": 13},
                "skills": {"insight": 8, "perception": 14, "persuasion": 13, "stealth": 8},
                "immune": ["fire"], "fp": 21, "mod": 8, "hit": 14,
                "breath": ("fire_breath", "dex", 21, {"shape": "cone", "size_ft": 60}, "12d10", "fire"),
                "second": ("weakening_breath", "disadvantage on Strength-based attack rolls"),
                "wa": (22, "2d6+8"), "amphibious": True, "change": True,
            },
        }
        self.assertEqual(set(expect), ADULT_METALLIC)
        for idx, want in expect.items():
            d = load(idx)
            self.assertEqual(d["$schema"], "monster@7")
            self.assertIs(d["derive"], True)
            self.assertEqual(d["natural_armor"], {"base": want["base"], "dex": True})
            self.assertEqual(d["armor_class"]["value"], want["ac"])
            self.assertEqual(d["hit_points"], {"average": want["hp"][0], "formula": want["hp"][1]})
            self.assertEqual(d["speed"], want["speed"])
            self.assertEqual(d["saving_throws"], want["saves"])
            self.assertEqual(d["skills"], want["skills"])
            self.assertEqual(d["damage_immunities"], want["immune"])
            self.assertIsNone(d.get("condition_immunities"))
            self.assertNotIn("shapechanger", d)
            self.assertNotIn("lair", d)
            self.assertEqual(d["proficiency_bonus"], want["pb"])
            self.assertEqual(d["challenge"], {"rating": want["cr"], "xp": want["xp"]})
            self.assertEqual(d["resources"], [{
                "id": "legendary_resistance", "name": "Legendary Resistance", "max": 3, "recharge": "long_rest",
            }])
            traits = {t["id"]: t for t in d["traits"]}
            self.assertNotIn("effect", traits["legendary_resistance"])
            self.assertIn("automatic, product choice M4", traits["legendary_resistance"]["description"])
            if want["amphibious"]:
                self.assertEqual(traits["amphibious"]["description"], "The dragon can breathe air and water.")
                self.assertNotIn("effect", traits["amphibious"])
            else:
                self.assertNotIn("amphibious", traits)
            opt = traits["multiattack"]["effect"]["options"]
            self.assertEqual(opt, [{
                "id": "bite_claws", "attacks": ["bite", "claw", "claw"], "lead_action": "frightful_presence",
            }])
            actions = {a["id"]: a for a in d["actions"]}
            self.assertEqual([a["id"] for a in d["actions"][:4]], ["bite", "claw", "tail", "frightful_presence"])
            bite = actions["bite"]
            self.assertEqual(bite["natural"], {"dice": "2d10", "ability": "str"})
            self.assertNotIn("attack_bonus", bite)
            self.assertEqual(bite["damage"], [{"dice": f"2d10+{want['mod']}", "type": "piercing"}])
            self.assertEqual(len(bite["damage"]), 1)
            self.assertEqual(actions["tail"]["reach"], 15)
            self.assertEqual(actions["claw"]["reach"], 5)
            self.assertEqual(actions["bite"]["to_hit"], want["hit"])
            fp = actions["frightful_presence"]
            self.assertEqual(fp["within_ft"], 120)
            self.assertEqual(fp["total_cover"], "no_skip")
            self.assertIs(fp["chooses_targets"], True)
            self.assertIs(fp["aware_only"], True)
            self.assertNotIn("repeat_disadvantage_in_sight", fp)
            self.assertEqual(fp["save"], {"ability": "wis", "dc": want["fp"]})
            self.assertEqual(fp["apply"], [{
                "condition": "frightened",
                "duration": {"kind": "rounds", "n": 10},
                "repeat_save": "end_of_turn",
            }])
            self.assertEqual(fp["immune_on_success"], {"hours": 24, "scope": "same_source"})
            self.assertIs(fp["immune_on_end"], True)
            self.assertNotIn("magical", fp)
            self.assertIn("Model limitation, not exact SRD", fp["description"])
            bid, ability, dc, area, dice, dtype = want["breath"]
            breath = actions[bid]
            self.assertEqual(breath["save"], {"ability": ability, "dc": dc})
            self.assertEqual(breath["area"], area)
            self.assertEqual(breath["damage"], [{"dice": dice, "type": dtype}])
            self.assertEqual(breath["on_success"], "half")
            self.assertEqual(breath["usage"], {"kind": "recharge", "min": 5})
            sid, note = want["second"]
            second = actions[sid]
            if sid in ("sleep_breath", "paralyzing_breath", "repulsion_breath", "slowing_breath", "weakening_breath"):
                self.assertEqual(second["kind"], "save_effect")
                self.assertEqual(second["area"]["shape"], "cone")
                self.assertEqual(second["usage"], {"kind": "recharge", "min": 5})
                self.assertEqual(second["shares_recharge_with"], bid)
                self.assertNotIn("Descriptive only", second["description"])
                if sid == "sleep_breath":
                    self.assertEqual(second["save"]["ability"], "con")
                    self.assertIs(second["ends_on_damage"], True)
                    self.assertIn("fall unconscious for 10 minutes", second["description"])
                elif sid == "paralyzing_breath":
                    self.assertEqual(second["save"]["ability"], "con")
                    self.assertEqual(second["apply"][0]["repeat_save"], "end_of_turn")
                    self.assertIn("be paralyzed for 1 minute", second["description"])
                elif sid == "repulsion_breath":
                    self.assertEqual(second["save"], {"ability": "str", "dc": 19})
                    self.assertEqual(second["area"], {"shape": "cone", "size_ft": 30})
                    self.assertEqual(second["forced_move"], {"feet": 60})
                    self.assertNotIn("apply", second)
                    self.assertNotIn("on_success", second)
                    self.assertIn(note, second["description"])
                elif sid == "slowing_breath":
                    self.assertEqual(second["save"], {"ability": "con", "dc": 18})
                    self.assertEqual(second["area"], {"shape": "cone", "size_ft": 60})
                    self.assertIs(second["slow"], True)
                    self.assertIn(note, second["description"])
                    self.assertNotIn("apply", second)
                else:
                    self.assertEqual(second["save"], {"ability": "str", "dc": 21})
                    self.assertEqual(second["area"], {"shape": "cone", "size_ft": 60})
                    self.assertIs(second["weaken"], True)
                    self.assertIn(note, second["description"])
                    self.assertNotIn("apply", second)
            else:
                self.assertEqual(second["kind"], "special")
                self.assertNotIn("usage", second)
                self.assertNotIn("effect", second)
                self.assertIn(note, second["description"])
            if want["change"]:
                self.assertNotIn("change_shape", actions)
                shape = traits["change_shape"]
                self.assertEqual(shape["name"], "Change Shape")
                self.assertEqual(shape["effect"]["kind"], "change_shape")
                self.assertEqual(shape["effect"]["profile"], "replace")
                self.assertIn("The dragon magically polymorphs into a humanoid or beast", shape["description"])
                self.assertIn(change_note, shape["description"])
            else:
                self.assertNotIn("change_shape", actions)
                self.assertNotIn("change_shape", traits)
            self.assertEqual(d["legendary_actions_per_round"], 3)
            legs = d["legendary_actions"]
            self.assertEqual([a["id"] for a in legs], ["detect", "tail_attack", "wing_attack"])
            self.assertEqual(legs[0]["use"], {"check": "perception"})
            self.assertNotIn("effect", legs[0])
            self.assertEqual(legs[1]["use"], {"attack": "tail"})
            self.assertEqual(legs[2]["cost"], 2)
            self.assertNotIn("use", legs[2])
            self.assertEqual(legs[2]["effect"], {
                "id": "wing_attack",
                "name": "Wing Attack",
                "kind": "save_effect",
                "within_ft": 10,
                "save": {"ability": "dex", "dc": want["wa"][0]},
                "damage": [{"dice": want["wa"][1], "type": "bludgeoning"}],
                "on_success": "none",
                "apply": [{"condition": "prone"}],
            })
            self.assertNotIn("total_cover", legs[2]["effect"])
            self.assertNotIn("chooses_targets", legs[2]["effect"])
            self.assertNotIn("aware_only", legs[2]["effect"])
            self.assertTrue(legs[2]["description"].endswith(flight))
            self.assertEqual(legs[2].get("then_fly"), "half_fly_speed")
            self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite", "Claw", "Tail"])
        # SRD and a6212be print "an 60-foot line". Authored convention is "a 60-foot line" (young brass / young copper).
        for idx, bid in (("adult-brass-dragon", "fire_breath"), ("adult-copper-dragon", "acid_breath")):
            desc = {a["id"]: a for a in load(idx)["actions"]}[bid]["description"]
            self.assertIn("a 60-foot line", desc)
            self.assertNotIn("an 60-foot line", desc)
        # a6212be's legendary Wing Attack text says DC 22. SRD 5.1 prints DC 21.
        silver = {a["id"]: a for a in load("adult-silver-dragon")["legendary_actions"]}["wing_attack"]
        self.assertEqual(silver["effect"]["save"]["dc"], 21)
        self.assertIn("DC 21", silver["description"])
        # a6212be omits Change Shape from the action list. SRD 5.1 prints it on bronze, silver, and gold.
        for idx in ("adult-bronze-dragon", "adult-silver-dragon", "adult-gold-dragon"):
            self.assertIn("change_shape", {t["id"] for t in load(idx)["traits"]})
            self.assertNotIn("change_shape", {a["id"] for a in load(idx)["actions"]})

    def test_l3_ancient_chromatic_dragons(self):
        flight = "The dragon can then fly up to half its flying speed."   # SRD 5.1 verbatim; Phase 1.2b then_fly
        fp_limit = (
            "Model limitation, not exact SRD: a creature on the far side of a wall, with no Hide result, "
            "stays eligible, and so does a creature swallowed by another monster."
        )
        expect = {
            "ancient-white-dragon": {
                "cr": "20", "xp": 25000, "pb": 6, "ac": 20, "base": 20, "hp": (333, "18d20+144"),
                "speed": {"walk": 40, "burrow": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 6, "con": 14, "wis": 7, "cha": 8},
                "skills": {"perception": 13, "stealth": 6}, "pp": 23,
                "immune": ["cold"], "cond": None, "fp": 16,
                "breath": ("cold_breath", "con", 22, {"shape": "cone", "size_ft": 90}, "16d8", "cold"),
                "hit": 14, "bite": "2d10+8", "claw": "2d6+8", "tail": "2d8+8", "extra": ("2d8", "cold"),
                "wa": (22, "2d6+8"), "flavor": "ice_walk",
            },
            "ancient-black-dragon": {
                "cr": "21", "xp": 33000, "pb": 7, "ac": 22, "base": 20, "hp": (367, "21d20+147"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 9, "con": 14, "wis": 9, "cha": 11},
                "skills": {"perception": 16, "stealth": 9}, "pp": 26,
                "immune": ["acid"], "cond": None, "fp": 19,
                "breath": ("acid_breath", "dex", 22, {"shape": "line", "size_ft": 90, "width_ft": 10}, "15d8", "acid"),
                "hit": 15, "bite": "2d10+8", "claw": "2d6+8", "tail": "2d8+8", "extra": ("2d8", "acid"),
                "wa": (23, "2d6+8"), "flavor": "amphibious",
            },
            "ancient-green-dragon": {
                "cr": "22", "xp": 41000, "pb": 7, "ac": 21, "base": 20, "hp": (385, "22d20+154"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 8, "con": 14, "wis": 10, "cha": 11},
                "skills": {"deception": 11, "insight": 10, "perception": 17, "persuasion": 11, "stealth": 8}, "pp": 27,
                "immune": ["poison"], "cond": ["poisoned"], "fp": 19,
                "breath": ("poison_breath", "con", 22, {"shape": "cone", "size_ft": 90}, "22d6", "poison"),
                "hit": 15, "bite": "2d10+8", "claw": "4d6+8", "tail": "2d8+8", "extra": ("3d6", "poison"),
                "wa": (23, "2d6+8"), "flavor": "amphibious",
            },
            "ancient-blue-dragon": {
                "cr": "23", "xp": 50000, "pb": 7, "ac": 22, "base": 22, "hp": (481, "26d20+208"),
                "speed": {"walk": 40, "burrow": 40, "fly": 80},
                "saves": {"dex": 7, "con": 15, "wis": 10, "cha": 12},
                "skills": {"perception": 17, "stealth": 7}, "pp": 27,
                "immune": ["lightning"], "cond": None, "fp": 20,
                "breath": ("lightning_breath", "dex", 23, {"shape": "line", "size_ft": 120, "width_ft": 10}, "16d10", "lightning"),
                "hit": 16, "bite": "2d10+9", "claw": "2d6+9", "tail": "2d8+9", "extra": ("2d10", "lightning"),
                "wa": (24, "2d6+9"), "flavor": None,
            },
            "ancient-red-dragon": {
                "cr": "24", "xp": 62000, "pb": 7, "ac": 22, "base": 22, "hp": (546, "28d20+252"),
                "speed": {"walk": 40, "climb": 40, "fly": 80},
                "saves": {"dex": 7, "con": 16, "wis": 9, "cha": 13},
                "skills": {"perception": 16, "stealth": 7}, "pp": 26,
                "immune": ["fire"], "cond": None, "fp": 21,
                "breath": ("fire_breath", "dex", 24, {"shape": "cone", "size_ft": 90}, "26d6", "fire"),
                "hit": 17, "bite": "2d10+10", "claw": "2d6+10", "tail": "2d8+10", "extra": ("4d6", "fire"),
                "wa": (25, "2d6+10"), "flavor": None,
            },
        }
        self.assertEqual(set(expect), ANCIENT_CHROMATIC)
        for idx, want in expect.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual(d["$schema"], "monster@7")
                self.assertIs(d["derive"], True)
                self.assertEqual(d["size"], "gargantuan")
                self.assertEqual(TABLE[idx]["size"], "Gargantuan")
                self.assertEqual(d["type"], "dragon")
                self.assertNotIn("tags", d)   # no shapechanger tag
                self.assertNotIn("visual", d)   # default bin_of: size gargantuan -> standin.gargantuan (#484)
                self.assertEqual(d["natural_armor"], {"base": want["base"], "dex": True})
                self.assertEqual(d["armor_class"], {"value": want["ac"], "note": "natural armor"})
                self.assertEqual(d["hit_points"], {"average": want["hp"][0], "formula": want["hp"][1]})
                self.assertEqual(d["speed"], want["speed"])
                self.assertEqual(d["saving_throws"], want["saves"])
                self.assertEqual(d["skills"], want["skills"])
                self.assertEqual(d["senses"], {"blindsight": 60, "darkvision": 120, "passive_perception": want["pp"]})
                self.assertNotIn("keen_senses", d)   # no ancient chromatic block prints Keen Hearing, Sight, or Smell
                self.assertEqual(d["languages"], ["Common", "Draconic"])
                self.assertEqual(d["damage_immunities"], want["immune"])
                self.assertEqual(d.get("condition_immunities"), want["cond"])
                self.assertEqual(d["proficiency_bonus"], want["pb"])
                self.assertEqual(d["challenge"], {"rating": want["cr"], "xp": want["xp"]})
                for k in ("spellcasting", "lair_actions", "innate_spellcasting", "reactions"):
                    self.assertNotIn(k, d)
                self.assertEqual(d["resources"], [{
                    "id": "legendary_resistance", "name": "Legendary Resistance", "max": 3, "recharge": "long_rest",
                }])
                traits = {t["id"]: t for t in d["traits"]}
                self.assertEqual(set(traits), {"legendary_resistance", "multiattack"} | ({want["flavor"]} if want["flavor"] else set()) | ({"change_shape"} if want.get("change") else set()))
                self.assertNotIn("effect", traits["legendary_resistance"])
                self.assertIn("automatic, product choice M4", traits["legendary_resistance"]["description"])
                if want["flavor"] == "ice_walk":
                    self.assertEqual(traits["ice_walk"]["description"], (
                        "The dragon can move across and climb icy surfaces without needing to make an ability check. "
                        "Additionally, difficult terrain composed of ice or snow doesn't cost it extra movement."
                    ))
                if want["flavor"] == "amphibious":
                    self.assertEqual(traits["amphibious"]["description"], "The dragon can breathe air and water.")
                if want["flavor"]:
                    self.assertNotIn("effect", traits[want["flavor"]])
                opt = traits["multiattack"]["effect"]["options"]
                self.assertEqual(opt, [{
                    "id": "bite_claws", "attacks": ["bite", "claw", "claw"], "lead_action": "frightful_presence",
                }])
                actions = {a["id"]: a for a in d["actions"]}
                self.assertEqual(list(actions), ["bite", "claw", "tail", "frightful_presence", want["breath"][0]])
                for aid, reach, dice in (("bite", 15, want["bite"]), ("claw", 10, want["claw"]), ("tail", 20, want["tail"])):
                    a = actions[aid]
                    self.assertEqual(a["reach"], reach, aid)
                    self.assertEqual(a["to_hit"], want["hit"], aid)
                    self.assertEqual(a["natural"], {"dice": dice.split("+")[0], "ability": "str"}, aid)
                    self.assertEqual(a["damage"][0]["dice"], dice, aid)
                    self.assertNotIn("attack_bonus", a)
                    self.assertIn(f"reach {reach} ft.", a["description"])
                self.assertEqual(actions["bite"]["damage"][1], {"dice": want["extra"][0], "type": want["extra"][1]})
                fp = actions["frightful_presence"]
                self.assertEqual(fp["within_ft"], 120)
                self.assertEqual(fp["total_cover"], "no_skip")
                self.assertIs(fp["chooses_targets"], True)
                self.assertIs(fp["aware_only"], True)
                self.assertNotIn("repeat_disadvantage_in_sight", fp)
                self.assertNotIn("untimed_ok", fp)
                self.assertEqual(fp["save"], {"ability": "wis", "dc": want["fp"]})
                self.assertEqual(fp["apply"], [{
                    "condition": "frightened",
                    "duration": {"kind": "rounds", "n": 10},
                    "repeat_save": "end_of_turn",
                }])
                self.assertEqual(fp["immune_on_success"], {"hours": 24, "scope": "same_source"})
                self.assertIs(fp["immune_on_end"], True)
                self.assertNotIn("magical", fp)
                self.assertIn(fp_limit, fp["description"])
                bid, ability, dc, area, dice, dtype = want["breath"]
                breath = actions[bid]
                self.assertEqual(breath["origin"], "self")
                self.assertEqual(breath["save"], {"ability": ability, "dc": dc})
                self.assertEqual(breath["area"], area)
                self.assertEqual(breath["damage"], [{"dice": dice, "type": dtype}])
                self.assertEqual(breath["on_success"], "half")
                self.assertIn("half as much damage on a successful one", breath["description"])
                self.assertEqual(breath["usage"], {"kind": "recharge", "min": 5})
                self.assertEqual(d["legendary_actions_per_round"], 3)
                legs = d["legendary_actions"]
                self.assertEqual([a["id"] for a in legs], ["detect", "tail_attack", "wing_attack"])
                self.assertEqual(legs[0]["use"], {"check": "perception"})
                self.assertNotIn("effect", legs[0])
                self.assertEqual(legs[1]["use"], {"attack": "tail"})
                self.assertEqual(legs[2]["cost"], 2)
                self.assertNotIn("use", legs[2])
                self.assertEqual(legs[2]["effect"], {
                    "id": "wing_attack",
                    "name": "Wing Attack",
                    "kind": "save_effect",
                    "within_ft": 15,
                    "save": {"ability": "dex", "dc": want["wa"][0]},
                    "damage": [{"dice": want["wa"][1], "type": "bludgeoning"}],
                    "on_success": "none",
                    "apply": [{"condition": "prone"}],
                })
                self.assertIn("Each creature within 15 feet of the dragon", legs[2]["description"])
                self.assertNotIn("15 ft.", legs[2]["description"])
                self.assertTrue(legs[2]["description"].endswith(flight))
                self.assertEqual(legs[2].get("then_fly"), "half_fly_speed")
                self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite", "Claw", "Tail"])
                self.assertIn(idx, DEVIATIONS)
        # a6212be tags ancient white Cold Breath success_type none. The sentence says half.
        white = {a["id"]: a for a in load("ancient-white-dragon")["actions"]}["cold_breath"]
        self.assertIn("half as much damage", white["description"])
        self.assertEqual(white["on_success"], "half")

    def test_l4_ancient_metallic_dragons(self):
        flight = "The dragon can then fly up to half its flying speed."   # SRD 5.1 verbatim; Phase 1.2b then_fly
        fp_limit = (
            "Model limitation, not exact SRD: a creature on the far side of a wall, with no Hide result, "
            "stays eligible, and so does a creature swallowed by another monster."
        )
        change_note = (
            "(CONTENT_CONVENTIONS §92. Live REPLACE select of humanoid and beast at CR at most its own. "
            "The couatl MERGE filter is not this pool. Gear absorbed or borne stays deferred: these files have no equipment[]. "
            "The built-in AI never enters a form.)"
        )
        shared = (
            "(Descriptive only: Breath Weapons is one shared recharge, and shared recharge is not two actions "
            "(CONTENT_CONVENTIONS 29). "
        )
        expect = {
            "ancient-brass-dragon": {
                "cr": "20", "xp": 25000, "pb": 6, "ac": 20, "base": 20, "hp": (297, "17d20+119"),
                "speed": {"walk": 40, "burrow": 40, "fly": 80},
                "saves": {"dex": 6, "con": 13, "wis": 8, "cha": 10},
                "skills": {"history": 9, "perception": 14, "persuasion": 10, "stealth": 6}, "pp": 24,
                "immune": ["fire"], "fp": 18,
                "breath": ("fire_breath", "dex", 21, {"shape": "line", "size_ft": 90, "width_ft": 10}, "16d6", "fire"),
                "second": ("sleep_breath", "con", 21, shared + "Mechanical Sleep, timed unconscious, and an ends-on-damage break are not authored. Fire Breath is the mechanical save_effect. See docs/SRD_MONSTERS_DEFERRED.md.)"),
                "hit": 14, "bite": "2d10+8", "claw": "2d6+8", "tail": "2d8+8",
                "wa": (22, "2d6+8"), "amphibious": False,
            },
            "ancient-copper-dragon": {
                "cr": "21", "xp": 33000, "pb": 7, "ac": 21, "base": 20, "hp": (350, "20d20+140"),
                "speed": {"walk": 40, "climb": 40, "fly": 80},
                "saves": {"dex": 8, "con": 14, "wis": 10, "cha": 11},
                "skills": {"deception": 11, "perception": 17, "stealth": 8}, "pp": 27,
                "immune": ["acid"], "fp": 19,
                "breath": ("acid_breath", "dex", 22, {"shape": "line", "size_ft": 90, "width_ft": 10}, "14d8", "acid"),
                "second": ("slowing_breath", "con", 22, "its speed is halved"),
                "hit": 15, "bite": "2d10+8", "claw": "2d6+8", "tail": "2d8+8",
                "wa": (23, "2d6+8"), "amphibious": False,
            },
            "ancient-bronze-dragon": {
                "cr": "22", "xp": 41000, "pb": 7, "ac": 22, "base": 22, "hp": (444, "24d20+192"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 7, "con": 15, "wis": 10, "cha": 12},
                "skills": {"insight": 10, "perception": 17, "stealth": 7}, "pp": 27,
                "immune": ["lightning"], "fp": 20,
                "breath": ("lightning_breath", "dex", 23, {"shape": "line", "size_ft": 120, "width_ft": 10}, "16d10", "lightning"),
                "second": ("repulsion_breath", "str", 23, "pushed 60 feet away from the dragon"),
                "hit": 16, "bite": "2d10+9", "claw": "2d6+9", "tail": "2d8+9",
                "wa": (24, "2d6+9"), "amphibious": True,
            },
            "ancient-silver-dragon": {
                "cr": "23", "xp": 50000, "pb": 7, "ac": 22, "base": 22, "hp": (487, "25d20+225"),
                "speed": {"walk": 40, "fly": 80},
                "saves": {"dex": 7, "con": 16, "wis": 9, "cha": 13},
                "skills": {"arcana": 11, "history": 11, "perception": 16, "stealth": 7}, "pp": 26,
                "immune": ["cold"], "fp": 21,
                "breath": ("cold_breath", "con", 24, {"shape": "cone", "size_ft": 90}, "15d8", "cold"),
                "second": ("paralyzing_breath", "con", 24, shared + "Mechanical paralysis, a paralyzed condition, and a repeat save are not authored. Cold Breath is the mechanical save_effect. See docs/SRD_MONSTERS_DEFERRED.md.)"),
                "hit": 17, "bite": "2d10+10", "claw": "2d6+10", "tail": "2d8+10",
                "wa": (25, "2d6+10"), "amphibious": False,
            },
            "ancient-gold-dragon": {
                "cr": "24", "xp": 62000, "pb": 7, "ac": 22, "base": 20, "hp": (546, "28d20+252"),
                "speed": {"walk": 40, "fly": 80, "swim": 40},
                "saves": {"dex": 9, "con": 16, "wis": 10, "cha": 16},
                "skills": {"insight": 10, "perception": 17, "persuasion": 16, "stealth": 9}, "pp": 27,
                "immune": ["fire"], "fp": 24,
                "breath": ("fire_breath", "dex", 24, {"shape": "cone", "size_ft": 90}, "13d10", "fire"),
                "second": ("weakening_breath", "str", 24, "disadvantage on Strength-based attack rolls"),
                "hit": 17, "bite": "2d10+10", "claw": "2d6+10", "tail": "2d8+10",
                "wa": (25, "2d6+10"), "amphibious": True,
            },
        }
        self.assertEqual(set(expect), ANCIENT_METALLIC)
        for idx, want in expect.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual(d["$schema"], "monster@7")
                self.assertIs(d["derive"], True)
                self.assertEqual(d["size"], "gargantuan")
                self.assertEqual(TABLE[idx]["size"], "Gargantuan")
                self.assertEqual(d["type"], "dragon")
                self.assertNotIn("tags", d)   # no shapechanger tag: Change Shape is the REPLACE trait, not the shapechanger fact
                self.assertNotIn("shapechanger", d)
                self.assertNotIn("visual", d)   # default bin_of: size gargantuan -> standin.gargantuan (#484)
                self.assertEqual(d["natural_armor"], {"base": want["base"], "dex": True})
                self.assertEqual(d["armor_class"], {"value": want["ac"], "note": "natural armor"})
                self.assertEqual(d["hit_points"], {"average": want["hp"][0], "formula": want["hp"][1]})
                self.assertEqual(d["speed"], want["speed"])
                self.assertEqual(d["saving_throws"], want["saves"])
                self.assertEqual(d["skills"], want["skills"])
                self.assertEqual(d["senses"], {"blindsight": 60, "darkvision": 120, "passive_perception": want["pp"]})
                self.assertNotIn("keen_senses", d)   # no ancient metallic block prints Keen Hearing, Sight, or Smell
                self.assertEqual(d["languages"], ["Common", "Draconic"])
                self.assertEqual(d["damage_immunities"], want["immune"])
                self.assertIsNone(d.get("condition_immunities"))
                self.assertEqual(d["proficiency_bonus"], want["pb"])
                self.assertEqual(d["challenge"], {"rating": want["cr"], "xp": want["xp"]})
                for k in ("spellcasting", "lair_actions", "lair", "innate_spellcasting", "reactions"):
                    self.assertNotIn(k, d)
                self.assertEqual(d["resources"], [{
                    "id": "legendary_resistance", "name": "Legendary Resistance", "max": 3, "recharge": "long_rest",
                }])
                traits = {t["id"]: t for t in d["traits"]}
                self.assertEqual(set(traits), {"legendary_resistance", "multiattack", "change_shape"} | ({"amphibious"} if want["amphibious"] else set()))
                self.assertNotIn("effect", traits["legendary_resistance"])
                self.assertIn("automatic, product choice M4", traits["legendary_resistance"]["description"])
                if want["amphibious"]:
                    self.assertEqual(traits["amphibious"]["description"], "The dragon can breathe air and water.")
                    self.assertNotIn("effect", traits["amphibious"])
                opt = traits["multiattack"]["effect"]["options"]
                self.assertEqual(opt, [{
                    "id": "bite_claws", "attacks": ["bite", "claw", "claw"], "lead_action": "frightful_presence",
                }])
                actions = {a["id"]: a for a in d["actions"]}
                self.assertEqual(list(actions), ["bite", "claw", "tail", "frightful_presence", want["breath"][0], want["second"][0]])
                for aid, reach, dice in (("bite", 15, want["bite"]), ("claw", 10, want["claw"]), ("tail", 20, want["tail"])):
                    a = actions[aid]
                    self.assertEqual(a["reach"], reach, aid)
                    self.assertEqual(a["to_hit"], want["hit"], aid)
                    self.assertEqual(a["natural"], {"dice": dice.split("+")[0], "ability": "str"}, aid)
                    self.assertEqual(a["damage"], [{"dice": dice, "type": {"bite": "piercing", "claw": "slashing", "tail": "bludgeoning"}[aid]}], aid)
                    self.assertNotIn("attack_bonus", a)
                    self.assertIn(f"reach {reach} ft.", a["description"])
                fp = actions["frightful_presence"]
                self.assertEqual(fp["within_ft"], 120)
                self.assertEqual(fp["total_cover"], "no_skip")
                self.assertIs(fp["chooses_targets"], True)
                self.assertIs(fp["aware_only"], True)
                self.assertNotIn("repeat_disadvantage_in_sight", fp)
                self.assertNotIn("untimed_ok", fp)
                self.assertEqual(fp["save"], {"ability": "wis", "dc": want["fp"]})
                self.assertEqual(fp["apply"], [{
                    "condition": "frightened",
                    "duration": {"kind": "rounds", "n": 10},
                    "repeat_save": "end_of_turn",
                }])
                self.assertEqual(fp["immune_on_success"], {"hours": 24, "scope": "same_source"})
                self.assertIs(fp["immune_on_end"], True)
                self.assertNotIn("magical", fp)
                self.assertIn(fp_limit, fp["description"])
                bid, ability, dc, area, dice, dtype = want["breath"]
                breath = actions[bid]
                self.assertEqual(breath["origin"], "self")
                self.assertEqual(breath["save"], {"ability": ability, "dc": dc})
                self.assertEqual(breath["area"], area)
                self.assertEqual(breath["damage"], [{"dice": dice, "type": dtype}])
                self.assertEqual(breath["on_success"], "half")
                self.assertIn("half as much damage on a successful one", breath["description"])
                self.assertEqual(breath["usage"], {"kind": "recharge", "min": 5})
                sid, sab, sdc, note = want["second"]
                second = actions[sid]
                if sid in ("sleep_breath", "paralyzing_breath", "repulsion_breath", "slowing_breath", "weakening_breath"):
                    self.assertEqual(second["kind"], "save_effect")
                    self.assertEqual(second["save"], {"ability": sab, "dc": sdc})
                    self.assertEqual(second["usage"], {"kind": "recharge", "min": 5})
                    self.assertEqual(second["shares_recharge_with"], bid)
                    self.assertNotIn("Descriptive only", second["description"])
                    if sid == "repulsion_breath":
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 30})
                        self.assertEqual(second["forced_move"], {"feet": 60})
                        self.assertIn(f"DC {sdc} Strength saving throw", second["description"])
                        self.assertIn(note, second["description"])
                        self.assertNotIn("apply", second)
                        self.assertNotIn("on_success", second)
                    elif sid == "slowing_breath":
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 90})
                        self.assertIs(second["slow"], True)
                        self.assertIn(f"DC {sdc} Constitution saving throw", second["description"])
                        self.assertIn(note, second["description"])
                        self.assertNotIn("apply", second)
                    elif sid == "weakening_breath":
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 90})
                        self.assertIs(second["weaken"], True)
                        self.assertIn(f"DC {sdc} Strength saving throw", second["description"])
                        self.assertIn(note, second["description"])
                        self.assertNotIn("apply", second)
                    else:
                        self.assertEqual(second["area"], {"shape": "cone", "size_ft": 90})
                        self.assertIn(f"DC {sdc} Constitution saving throw", second["description"])
                        if sid == "sleep_breath":
                            self.assertIs(second["ends_on_damage"], True)
                            self.assertEqual(second["apply"][0]["duration"], {"kind": "rounds", "n": 100})
                        else:
                            self.assertEqual(second["apply"][0]["repeat_save"], "end_of_turn")
                            self.assertEqual(second["apply"][0]["duration"], {"kind": "rounds", "n": 10})
                else:
                    self.assertEqual(second["kind"], "special")
                    for k in ("usage", "effect", "save", "area", "apply"):
                        self.assertNotIn(k, second)
                    self.assertIn(f"DC {sdc} {dict(con='Constitution', str='Strength')[sab]} saving throw", second["description"])
                    self.assertIn(note, second["description"])
                shape = traits["change_shape"]
                self.assertEqual(shape["name"], "Change Shape")
                self.assertEqual(shape["effect"]["profile"], "replace")
                self.assertTrue(shape["description"].startswith("The dragon magically polymorphs into a humanoid or beast"))
                self.assertTrue(shape["description"].endswith(change_note))
                self.assertEqual(d["legendary_actions_per_round"], 3)
                legs = d["legendary_actions"]
                self.assertEqual([a["id"] for a in legs], ["detect", "tail_attack", "wing_attack"])
                self.assertEqual(legs[0]["use"], {"check": "perception"})
                self.assertNotIn("effect", legs[0])
                self.assertEqual(legs[1]["use"], {"attack": "tail"})
                self.assertEqual(legs[2]["cost"], 2)
                self.assertNotIn("use", legs[2])
                self.assertEqual(legs[2]["effect"], {
                    "id": "wing_attack",
                    "name": "Wing Attack",
                    "kind": "save_effect",
                    "within_ft": 15,
                    "save": {"ability": "dex", "dc": want["wa"][0]},
                    "damage": [{"dice": want["wa"][1], "type": "bludgeoning"}],
                    "on_success": "none",
                    "apply": [{"condition": "prone"}],
                })
                self.assertIn("Each creature within 15 feet of the dragon", legs[2]["description"])
                self.assertNotIn("15 ft.", legs[2]["description"])
                self.assertTrue(legs[2]["description"].endswith(flight))
                self.assertEqual(legs[2].get("then_fly"), "half_fly_speed")
                self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite", "Claw", "Tail"])
                self.assertIn(idx, DEVIATIONS)
        # SRD 5.1 and a6212be print "an 90-foot line". Authored convention is "a 90-foot line" (young and adult brass / copper).
        for idx, bid in (("ancient-brass-dragon", "fire_breath"), ("ancient-copper-dragon", "acid_breath")):
            desc = {a["id"]: a for a in load(idx)["actions"]}[bid]["description"]
            self.assertIn("a 90-foot line that is 10 feet wide", desc)
            self.assertNotIn("an 90-foot line", desc)


    def test_l5_tarrasque(self):
        # SRD 5.1 pp.350-351 (Monsters (T)), no errata. a6212be index tarrasque is the pinned row.
        fp_limit = (
            "Model limitation, not exact SRD: a creature on the far side of a wall, with no Hide result, "
            "stays eligible, and so does a creature swallowed by another monster."
        )
        self.assertEqual(TARRASQUE, {"tarrasque"})
        d = load("tarrasque")
        t = TABLE["tarrasque"]
        self.assertEqual(d["$schema"], "monster@7")
        self.assertIs(d["derive"], True)
        self.assertEqual((d["size"], t["size"]), ("gargantuan", "Gargantuan"))
        self.assertEqual((d["type"], d["alignment"]), ("monstrosity", "unaligned"))
        self.assertNotIn("tags", d)   # (titan) is a descriptor, not an engine tag
        self.assertNotIn("visual", d)   # default bin_of: size gargantuan -> standin.gargantuan (#484)
        self.assertEqual(d["natural_armor"], {"base": 25, "dex": True})
        self.assertEqual(d["armor_class"], {"value": 25, "note": "natural armor"})
        self.assertEqual(d["hit_points"], {"average": 676, "formula": "33d20+330"})
        self.assertEqual(d["speed"], {"walk": 40})
        self.assertEqual(d["abilities"], {"str": 30, "dex": 11, "con": 30, "int": 3, "wis": 11, "cha": 11})
        self.assertEqual(d["saving_throws"], {"int": 5, "wis": 9, "cha": 9})
        self.assertNotIn("skills", d)
        self.assertEqual(d["senses"], {"blindsight": 120, "passive_perception": 10})
        self.assertNotIn("keen_senses", d)   # no Keen Hearing, Sight, or Smell is printed
        self.assertEqual(d["languages"], [])   # the SRD prints "Languages —"
        self.assertEqual(d["damage_immunities"], ["fire", "poison"])
        self.assertEqual(t["damage_immunities"][-1], "bludgeoning, piercing, and slashing from nonmagical weapons")
        self.assertEqual(d["condition_immunities"], ["charmed", "frightened", "paralyzed", "poisoned"])
        self.assertEqual(d["proficiency_bonus"], 9)
        self.assertEqual(d["challenge"], {"rating": "30", "xp": 155000})
        for k in ("spellcasting", "lair_actions", "lair", "innate_spellcasting", "reactions", "shapechanger"):
            self.assertNotIn(k, d)
        self.assertEqual(d["resources"], [{
            "id": "legendary_resistance", "name": "Legendary Resistance", "max": 3, "recharge": "long_rest",
        }])
        traits = {x["id"]: x for x in d["traits"]}
        self.assertEqual(list(traits), ["damage_immunities_nonmagical", "legendary_resistance", "magic_resistance",
                                        "reflective_carapace", "siege_monster", "multiattack"])
        self.assertEqual(traits["damage_immunities_nonmagical"]["effect"], {
            "kind": "damage_mitigation", "immunities": {"nonmagical": ["bludgeoning", "piercing", "slashing"]}})
        self.assertIn("from nonmagical attacks", traits["damage_immunities_nonmagical"]["description"])
        self.assertNotIn("effect", traits["legendary_resistance"])
        self.assertIn("automatic, product choice M4", traits["legendary_resistance"]["description"])
        self.assertEqual(traits["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
        for tid, opening in (("reflective_carapace", "Any time the tarrasque is targeted by a magic missile spell, a line spell,"),
                             ("siege_monster", "The tarrasque deals double damage to objects and structures.")):
            self.assertNotIn("effect", traits[tid])   # description only (L5 kick)
            self.assertTrue(traits[tid]["description"].startswith(opening))
            self.assertIn("(Descriptive only:", traits[tid]["description"])
        self.assertIn("turning the caster into the target.", traits["reflective_carapace"]["description"])
        self.assertEqual(traits["multiattack"]["effect"], {"kind": "multiattack", "options": [{
            "id": "bite_claws_horns_tail", "attacks": ["bite", "claw", "claw", "horns", "tail"],
            "instead": {"bite": "swallow"}, "lead_action": "frightful_presence",
        }]})
        self.assertIn("It then makes five attacks", traits["multiattack"]["description"])
        actions = {a["id"]: a for a in d["actions"]}
        self.assertEqual(list(actions), ["bite", "claw", "horns", "tail", "frightful_presence", "swallow"])
        for aid, reach, dice, dtype in (("bite", 10, "4d12+10", "piercing"), ("claw", 15, "4d8+10", "slashing"),
                                        ("horns", 10, "4d10+10", "piercing"), ("tail", 20, "4d6+10", "bludgeoning")):
            a = actions[aid]
            self.assertEqual((a["kind"], a["reach"], a["to_hit"], a["targets"]), ("melee_weapon_attack", reach, 19, 1), aid)
            self.assertEqual(a["natural"], {"dice": dice.split("+")[0], "ability": "str"}, aid)
            self.assertEqual(a["damage"], [{"dice": dice, "type": dtype}], aid)
            self.assertIn(f"+19 to hit, reach {reach} ft.", a["description"])
        self.assertEqual(actions["bite"]["on_hit"], [{"kind": "grapple", "escape_dc": 20, "restrains": True, "exclusive": True}])
        self.assertEqual(actions["tail"]["on_hit"], [{"kind": "save_condition", "save": {"ability": "str", "dc": 20},
                                                      "apply": [{"condition": "prone"}]}])
        for aid in ("claw", "horns"):
            self.assertNotIn("on_hit", actions[aid])
        fp = actions["frightful_presence"]
        self.assertEqual((fp["kind"], fp["origin"], fp["within_ft"], fp["total_cover"]), ("save_effect", "self", 120, "no_skip"))
        self.assertIs(fp["chooses_targets"], True)
        self.assertIs(fp["aware_only"], True)
        self.assertIs(fp["repeat_disadvantage_in_sight"], True)   # D4: the tarrasque prints the in-sight clause
        self.assertEqual(fp["save"], {"ability": "wis", "dc": 17})
        self.assertEqual(fp["apply"], [{"condition": "frightened", "duration": {"kind": "rounds", "n": 10},
                                        "repeat_save": "end_of_turn"}])
        self.assertEqual(fp["immune_on_success"], {"hours": 24, "scope": "same_source"})
        self.assertIs(fp["immune_on_end"], True)
        self.assertNotIn("magical", fp)
        self.assertIn("with disadvantage if the tarrasque is within line of sight", fp["description"])
        self.assertIn(fp_limit, fp["description"])
        sw = actions["swallow"]
        self.assertEqual((sw["kind"], sw["variant_of"], sw["target_max_size"]), ("melee_weapon_attack", "bite", "large"))
        self.assertEqual(sw["target_requires_any"], ["grappled_by_self"])
        for k in ("to_hit", "reach", "damage", "natural"):
            self.assertNotIn(k, sw)   # variant_of copies them from the bite (§62 T1)
        self.assertEqual(sw["on_hit"], [{"kind": "swallow", "damage": {"dice": "16d6", "type": "acid"}, "capacity": "unlimited",
                                         "regurgitate": {"dc": 20, "damage": 60, "all": True}, "exit_ft": 30}])
        self.assertIn("56 (16d6) acid damage", sw["description"])
        self.assertIn("60 damage or more on a single turn", sw["description"])
        self.assertIn("using 30 feet of movement, exiting prone", sw["description"])
        self.assertEqual(d["legendary_actions_per_round"], 3)
        legs = d["legendary_actions"]
        self.assertEqual([(a["id"], a.get("cost", 1), a["use"]) for a in legs], [
            ("attack_claw", 1, {"attack": "claw"}),
            ("attack_tail", 1, {"attack": "tail"}),
            ("move", 1, {"move": "half_speed"}),
            ("chomp_bite", 2, {"attack": "bite"}),
            ("chomp_swallow", 2, {"attack": "swallow"}),
        ])
        for a in legs:
            self.assertNotIn("effect", a)
        for a in legs[:2]:
            self.assertTrue(a["description"].startswith("The tarrasque makes one claw attack or tail attack. (R3 split"))
        self.assertEqual(legs[2]["description"], "The tarrasque moves up to half its speed.")
        for a in legs[3:]:
            self.assertTrue(a["description"].startswith("The tarrasque makes one bite attack or uses its Swallow. (R3 split"))
        self.assertEqual([a["name"] for a in t["attacks"]], ["Bite", "Claw", "Horns", "Tail"])
        self.assertIn("tarrasque", DEVIATIONS)

    def test_gi_giants_and_treant(self):
        # Wave 1 batch GI (MCI#3): frost, fire, cloud and storm giants and the treant. Cloud giant alignment is the
        # exact SRD string (Call A = A1). Frost giant ac_adjust 6 (Call B). Lightning Strike is an area_effect (Call C).
        # Innate lists are description only (Z2). Counts change only in the count commit.

        def trait(d, tid):
            return {t["id"]: t for t in d["traits"]}[tid]

        def acts(d):
            return {a["id"]: a for a in d["actions"]}

        def opts(d):
            return {o["id"]: o["attacks"] for t in d["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        giants = {
            # idx: (alignment, ac, hp, speed, abilities, saves, skills, passive, languages, cr, xp, pb, weapon item, melee id, melee)
            "frost-giant": ("neutral evil", 15, (138, "12d12+60"), {"walk": 40}, (23, 9, 21, 9, 10, 12),
                            {"con": 8, "wis": 3, "cha": 4}, {"athletics": 9, "perception": 3}, 13, ["Giant"], "8", 3900, 3,
                            "srd51.item.greataxe", "greataxe", (9, "3d12+6", "slashing"), (9, "4d10", "4d10+6")),
            "fire-giant": ("lawful evil", 18, (162, "13d12+78"), {"walk": 30}, (25, 9, 23, 10, 14, 13),
                           {"dex": 3, "con": 10, "cha": 5}, {"athletics": 11, "perception": 6}, 16, ["Giant"], "9", 5000, 4,
                           "srd51.item.greatsword", "greatsword", (11, "6d6+7", "slashing"), (11, "4d10", "4d10+7")),
            "cloud-giant": ("neutral good (50%) or neutral evil (50%)", 14, (200, "16d12+96"), {"walk": 40}, (27, 10, 22, 12, 16, 16),
                            {"con": 10, "wis": 7, "cha": 7}, {"insight": 7, "perception": 7}, 17, ["Common", "Giant"], "9", 5000, 4,
                            "srd51.item.morningstar", "morningstar", (12, "3d8+8", "piercing"), (12, "4d10", "4d10+8")),
            "storm-giant": ("chaotic good", 16, (230, "20d12+100"), {"walk": 50, "swim": 50}, (29, 14, 20, 16, 18, 18),
                            {"str": 14, "con": 10, "wis": 9, "cha": 9},
                            {"arcana": 8, "athletics": 14, "history": 8, "perception": 9}, 19, ["Common", "Giant"], "13", 10000, 5,
                            "srd51.item.greatsword", "greatsword", (14, "6d6+9", "slashing"), (14, "4d12", "4d12+9")),
        }
        for idx, (al, ac, hp, speed, ab, saves, skills, pp, langs, cr, xp, pb, item, mid, melee, rk) in giants.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual((d["$schema"], d["derive"]), ("monster@5", True))
                self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]), ("huge", "giant", al, 2))
                self.assertEqual(d["armor_class"]["value"], ac)
                self.assertEqual(d["hit_points"], {"average": hp[0], "formula": hp[1]})
                self.assertEqual(d["speed"], speed)
                self.assertEqual([d["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")], list(ab))
                self.assertEqual(d["saving_throws"], saves)
                self.assertEqual(d["skills"], skills)
                self.assertEqual(d["senses"], {"passive_perception": pp})
                self.assertEqual(d["languages"], langs)
                self.assertEqual((d["challenge"], d["proficiency_bonus"]), ({"rating": cr, "xp": xp}, pb))
                self.assertEqual(d["weapon_dice_multiplier"], 3)
                self.assertEqual(opts(d), {f"{mid}_x2": [mid, mid]})
                a = acts(d)
                m = a[mid]
                self.assertEqual((m["kind"], m["weapon"], m["to_hit"], m["reach"], m["damage"]),
                                 ("melee_weapon_attack", item, melee[0], 10, [{"dice": melee[1], "type": melee[2]}]))
                if mid == "morningstar":
                    self.assertNotIn("use", m)   # one-handed: "use: two_hands" is rejected (not a versatile weapon)
                else:
                    self.assertEqual(m["use"], "two_hands")
                r = a["rock"]
                self.assertEqual((r["kind"], r["natural"], r["to_hit"], r["range"], r["damage"]),
                                 ("ranged_weapon_attack", {"dice": rk[1], "ability": "str"}, rk[0], [60, 240],
                                  [{"dice": rk[2], "type": "bludgeoning"}]))
                self.assertIn({"item": item, "equipped": True}, d["equipment"])
                for t in d["traits"]:   # Keen senses: only the cloud giant prints one (Keen Smell)
                    if t.get("effect", {}).get("kind") == "keen_senses":
                        self.assertEqual(idx, "cloud-giant")

        frost = load("frost-giant")
        self.assertEqual(frost["armor_class"], {"value": 15, "note": "patchwork armor"})
        self.assertEqual(frost["ac_adjust"], {"value": 6, "reason": "SRD Frost Giant 'patchwork armor': 15 = 10 + Dex -1 + 6; no item@1 armor"})
        self.assertNotIn("natural_armor", frost)
        self.assertEqual(frost["equipment"], [{"item": "srd51.item.greataxe", "equipped": True}])
        self.assertEqual(frost["damage_immunities"], ["cold"])
        self.assertEqual([t["id"] for t in frost["traits"]], ["multiattack"])

        fire = load("fire-giant")
        self.assertEqual(fire["equipment"], [{"item": "srd51.item.plate_armor", "equipped": True},
                                             {"item": "srd51.item.greatsword", "equipped": True}])
        self.assertNotIn("natural_armor", fire)
        self.assertNotIn("ac_adjust", fire)
        self.assertEqual(fire["damage_immunities"], ["fire"])
        self.assertEqual([t["id"] for t in fire["traits"]], ["multiattack"])

        cloud = load("cloud-giant")
        self.assertEqual(cloud["natural_armor"], {"base": 14, "dex": True})
        keen = trait(cloud, "keen_smell")
        self.assertEqual((keen["name"], keen["description"], keen["effect"]),
                         ("Keen Smell", "The giant has advantage on Wisdom (Perception) checks that rely on smell.",
                          {"kind": "keen_senses", "senses": ["smell"]}))
        innate = trait(cloud, "innate_spellcasting")
        self.assertNotIn("effect", innate)
        self.assertNotIn("spellcasting", cloud)
        self.assertEqual(innate["description"], (
            "The giant's innate spellcasting ability is Charisma. It can innately cast the following spells, requiring no material components:\n"
            "At will: detect magic, fog cloud, light\n3/day each: feather fall, fly, misty step, telekinesis\n1/day each: control weather, gaseous form\n"
            "(Descriptive only: The SRD 5.1 print gives no caster level, and since #556 an innate-only spellcasting.innate block may omit caster_level (CONTENT_CONVENTIONS §94), but this innate list is not authored yet. The list includes spells of 4th level or higher (Z2: description-only, as oni, night hag and lamia). No partial spell list. Not in the pack: detect magic, feather fall, telekinesis, control weather, gaseous form. See docs/SRD_MONSTERS_DEFERRED.md.)"))
        self.assertEqual([a["id"] for a in cloud["actions"]], ["morningstar", "rock"])

        storm = load("storm-giant")
        self.assertEqual(storm["equipment"], [{"item": "srd51.item.scale_mail", "equipped": True},
                                              {"item": "srd51.item.greatsword", "equipped": True}])
        self.assertEqual((storm["damage_resistances"], storm["damage_immunities"]), (["cold"], ["lightning", "thunder"]))
        amph = trait(storm, "amphibious")
        self.assertEqual((amph["description"], "effect" in amph), ("The giant can breathe air and water.", False))
        innate = trait(storm, "innate_spellcasting")
        self.assertNotIn("effect", innate)
        self.assertNotIn("spellcasting", storm)
        self.assertEqual(innate["description"], (
            "The giant's innate spellcasting ability is Charisma (spell save DC 17). It can innately cast the following spells, requiring no material components:\n"
            "At will: detect magic, feather fall, levitate, light\n3/day each: control weather, water breathing\n"
            "(Descriptive only: The SRD 5.1 print gives no caster level, and since #556 an innate-only spellcasting.innate block may omit caster_level (CONTENT_CONVENTIONS §94), but this innate list is not authored yet. The list includes control weather, a spell of 8th level (Z2: description-only, as oni, night hag and lamia). No partial spell list. Not in the pack: detect magic, feather fall, levitate, control weather, water breathing. See docs/SRD_MONSTERS_DEFERRED.md.)"))
        ls = acts(storm)["lightning_strike"]
        self.assertEqual(ls, {
            "id": "lightning_strike", "name": "Lightning Strike", "kind": "area_effect",
            "description": "The giant hurls a magical lightning bolt at a point it can see within 500 feet of it. Each creature within 10 feet of that point must make a DC 17 Dexterity saving throw, taking 54 (12d8) lightning damage on a failed save, or half as much damage on a successful one.",
            "save": {"ability": "dex", "dc": 17}, "origin": "point", "range_ft": 500,
            "area": {"shape": "sphere", "size_ft": 10}, "damage": [{"dice": "12d8", "type": "lightning"}],
            "on_success": "half", "usage": {"kind": "recharge", "min": 5}, "magical": True,
        })
        self.assertEqual([a["id"] for a in storm["actions"]], ["greatsword", "rock", "lightning_strike"])
        self.assertEqual([a["name"] for a in TABLE["storm-giant"]["attacks"]], ["Greatsword", "Rock"])

        treant = load("treant")
        self.assertEqual((treant["$schema"], treant["derive"]), ("monster@5", True))
        self.assertEqual((treant["size"], treant["type"], treant["alignment"], treant["hands"]), ("huge", "plant", "chaotic good", 0))
        self.assertEqual(treant["natural_armor"], {"base": 17, "dex": True})
        self.assertEqual(treant["armor_class"]["value"], 16)
        self.assertEqual(treant["hit_points"], {"average": 138, "formula": "12d12+60"})
        self.assertEqual(treant["speed"], {"walk": 30})
        self.assertEqual(treant["abilities"], {"str": 23, "dex": 8, "con": 21, "int": 12, "wis": 16, "cha": 12})
        self.assertNotIn("saving_throws", treant)
        self.assertNotIn("skills", treant)
        self.assertNotIn("equipment", treant)
        self.assertNotIn("weapon_dice_multiplier", treant)
        self.assertEqual(treant["damage_vulnerabilities"], ["fire"])
        self.assertEqual(treant["damage_resistances"], ["bludgeoning", "piercing"])
        self.assertNotIn("damage_mitigation", {t.get("effect", {}).get("kind") for t in treant["traits"]})
        self.assertEqual(treant["senses"], {"passive_perception": 13})
        self.assertEqual(treant["languages"], ["Common", "Druidic", "Elvish", "Sylvan"])
        self.assertEqual((treant["challenge"], treant["proficiency_bonus"]), ({"rating": "9", "xp": 5000}, 4))
        fa = trait(treant, "false_appearance")
        self.assertEqual((fa["description"], "effect" in fa),
                         ("While the treant remains motionless, it is indistinguishable from a normal tree.", False))
        sm = trait(treant, "siege_monster")
        self.assertEqual((sm["description"], "effect" in sm), (
            "The treant deals double damage to objects and structures. (Descriptive only: no object-damage multiplier. See docs/SRD_MONSTERS_DEFERRED.md.)", False))
        self.assertEqual(opts(treant), {"slam_x2": ["slam", "slam"]})
        a = acts(treant)
        self.assertEqual((a["slam"]["natural"], a["slam"]["to_hit"], a["slam"]["reach"], a["slam"]["damage"]),
                         ({"dice": "3d6", "ability": "str"}, 10, 5, [{"dice": "3d6+6", "type": "bludgeoning"}]))
        self.assertEqual((a["rock"]["natural"], a["rock"]["to_hit"], a["rock"]["range"], a["rock"]["damage"]),
                         ({"dice": "4d10", "ability": "str"}, 10, [60, 180], [{"dice": "4d10+6", "type": "bludgeoning"}]))
        at = a["animate_trees"]
        self.assertEqual(set(at), {"id", "name", "kind", "description"})
        self.assertEqual((at["name"], at["kind"]), ("Animate Trees (1/Day)", "special"))
        self.assertTrue(at["description"].startswith("The treant magically animates one or two trees it can see within 60 feet of it."))
        self.assertTrue(at["description"].endswith(" (Descriptive only: no creature-spawn construct and no tree objects in the world, as wraith Create Specter. See docs/SRD_MONSTERS_DEFERRED.md.)"))
        self.assertEqual([x["id"] for x in treant["actions"]], ["slam", "rock", "animate_trees"])
        self.assertFalse(any(t.get("effect", {}).get("kind") == "keen_senses" for t in treant["traits"]))

    def test_gl_golems_and_flying_sword(self):
        # Wave 1 batch GL (MCI#3): flesh, clay, stone and iron golems and the flying sword at monster@5, derive true.
        # Existing mechanisms only where they match SRD 5.1 exactly: the qualified immunity, absorb (CONTENT_CONVENTIONS 43),
        # Magic Resistance save_advantage, magic_weapons, and the recharge cone save_effect. The rest is description only.
        # Counts change only in the count commit.

        def tr(d):
            return {t["id"]: t for t in d["traits"]}

        def acts(d):
            return {a["id"]: a for a in d["actions"]}

        def opts(d):
            return {o["id"]: o["attacks"] for t in d["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        lang = ["understands the languages of its creator but can't speak"]
        ci = ["charmed", "exhaustion", "frightened", "paralyzed", "petrified", "poisoned"]
        golems = {
            # idx: (size, alignment, ac, natural base, hp, speed, abilities, immunities, senses, cr, xp, pb)
            "flesh-golem": ("medium", "neutral", {"value": 9}, None, (93, "11d8+44"), {"walk": 30}, (19, 9, 18, 6, 10, 5),
                            ["lightning", "poison"], {"darkvision": 60, "passive_perception": 10}, "5", 1800, 3),
            "clay-golem": ("large", "unaligned", {"value": 14, "note": "natural armor"}, 15, (133, "14d10+56"), {"walk": 20},
                           (20, 9, 18, 3, 8, 1), ["acid", "poison", "psychic"], {"darkvision": 60, "passive_perception": 9}, "9", 5000, 4),
            "stone-golem": ("large", "unaligned", {"value": 17, "note": "natural armor"}, 18, (178, "17d10+85"), {"walk": 30},
                            (22, 9, 20, 3, 11, 1), ["poison", "psychic"], {"darkvision": 120, "passive_perception": 10}, "10", 5900, 4),
            "iron-golem": ("large", "unaligned", {"value": 20, "note": "natural armor"}, 21, (210, "20d10+100"), {"walk": 30},
                           (24, 9, 20, 3, 11, 1), ["fire", "poison", "psychic"], {"darkvision": 120, "passive_perception": 10}, "16", 15000, 5),
        }
        absorbs = {"flesh-golem": "lightning", "clay-golem": "acid", "iron-golem": "fire"}
        for idx, (size, al, ac, nat, hp, speed, ab, imm, senses, cr, xp, pb) in golems.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual((d["$schema"], d["derive"], d["id"]), ("monster@5", True, "srd51.monster." + idx.replace("-", "_")))
                self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]), (size, "construct", al, 2))
                self.assertEqual(d["armor_class"], ac)
                self.assertEqual(d.get("natural_armor"), None if nat is None else {"base": nat, "dex": True})
                self.assertNotIn("equipment", d)
                self.assertNotIn("saving_throws", d)
                self.assertNotIn("skills", d)
                self.assertEqual(d["hit_points"], {"average": hp[0], "formula": hp[1]})
                self.assertEqual(d["speed"], speed)
                self.assertEqual([d["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")], list(ab))
                self.assertEqual((d["damage_immunities"], d["condition_immunities"]), (imm, ci))
                self.assertNotIn("damage_resistances", d)
                self.assertEqual((d["senses"], d["languages"]), (senses, lang))
                self.assertEqual((d["challenge"], d["proficiency_bonus"]), ({"rating": cr, "xp": xp}, pb))
                t = tr(d)
                self.assertEqual(t["damage_immunities_nonmagical"]["effect"],
                                 {"kind": "damage_mitigation", "immunities": {"nonmagical_not_adamantine": ["bludgeoning", "piercing", "slashing"]}})
                self.assertEqual(t["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
                self.assertEqual(t["magic_weapons"]["effect"], {"kind": "magic_weapons"})
                im = t["immutable_form"]
                self.assertEqual("effect" in im, False)
                note = "(Descriptive only." if idx == "iron-golem" else "(Descriptive only:"   # iron golem: Design reading, Dec 23 2026 ruling batch
                self.assertTrue(im["description"].startswith("The golem is immune to any spell or effect that would alter its form. " + note))
                if idx in absorbs:
                    a = t[absorbs[idx] + "_absorption"]
                    self.assertEqual(a["effect"], {"kind": "absorb", "by": [absorbs[idx]]})
                    self.assertIn(absorbs[idx], d["damage_immunities"])   # the printed immunity stays (CONTENT_CONVENTIONS 43)
                else:
                    self.assertFalse(any(x.get("effect", {}).get("kind") == "absorb" for x in d["traits"]))
                if idx in ("flesh-golem", "clay-golem"):
                    self.assertNotIn("effect", t["berserk"])
                    self.assertIn("(Descriptive only: no berserk state", t["berserk"]["description"])
                else:
                    self.assertNotIn("berserk", t)
                self.assertFalse(any(x.get("effect", {}).get("kind") == "keen_senses" for x in d["traits"]))   # no Keen trait is printed

        flesh = load("flesh-golem")
        self.assertEqual([t["id"] for t in flesh["traits"]],
                         ["damage_immunities_nonmagical", "berserk", "aversion_of_fire", "immutable_form", "lightning_absorption",
                          "magic_resistance", "magic_weapons", "multiattack"])
        self.assertNotIn("effect", tr(flesh)["aversion_of_fire"])
        self.assertIn("DC 15 Charisma (Persuasion) check", tr(flesh)["berserk"]["description"])
        self.assertEqual(opts(flesh), {"slam_x2": ["slam", "slam"]})
        s = acts(flesh)["slam"]
        self.assertEqual((s["natural"], s["to_hit"], s["reach"], s["damage"], "attack_bonus" in s),
                         ({"dice": "2d8", "ability": "str"}, 7, 5, [{"dice": "2d8+4", "type": "bludgeoning"}], False))
        self.assertEqual([a["id"] for a in flesh["actions"]], ["slam"])

        clay = load("clay-golem")
        self.assertEqual([t["id"] for t in clay["traits"]],
                         ["damage_immunities_nonmagical", "acid_absorption", "berserk", "immutable_form", "magic_resistance",
                          "magic_weapons", "multiattack"])
        self.assertEqual(opts(clay), {"slam_x2": ["slam", "slam"]})
        a = acts(clay)
        s = a["slam"]
        self.assertEqual((s["natural"], s["to_hit"], s["attack_bonus"]["value"], s["ability"], s["reach"], s["damage"]),
                         ({"dice": "2d10", "ability": "str"}, 8, 8, "str", 5, [{"dice": "2d10+5", "type": "bludgeoning"}]))
        self.assertNotIn("drain", s)   # the reduction lasts until greater restoration; Life Drain clears on a long rest
        self.assertNotIn("on_hit", s)
        self.assertIn("(The hit point maximum reduction is descriptive only:", s["description"])
        h = a["haste"]
        self.assertEqual(set(h), {"id", "name", "kind", "description"})
        self.assertEqual((h["name"], h["kind"]), ("Haste (Recharge 5\u20136)", "special"))
        self.assertEqual([x["id"] for x in clay["actions"]], ["slam", "haste"])

        stone = load("stone-golem")
        self.assertEqual([t["id"] for t in stone["traits"]],
                         ["damage_immunities_nonmagical", "immutable_form", "magic_resistance", "magic_weapons", "multiattack"])
        self.assertEqual(opts(stone), {"slam_x2": ["slam", "slam"]})
        a = acts(stone)
        self.assertEqual((a["slam"]["natural"], a["slam"]["to_hit"], a["slam"]["damage"], "attack_bonus" in a["slam"]),
                         ({"dice": "3d8", "ability": "str"}, 10, [{"dice": "3d8+6", "type": "bludgeoning"}], False))
        sl = a["slow"]
        self.assertEqual(set(sl), {"id", "name", "kind", "description"})
        self.assertEqual((sl["name"], sl["kind"]), ("Slow (Recharge 5\u20136)", "special"))
        self.assertTrue(sl["description"].startswith("The golem targets one or more creatures it can see within 10 feet of it."))
        self.assertEqual([x["id"] for x in stone["actions"]], ["slam", "slow"])

        iron = load("iron-golem")
        self.assertEqual([t["id"] for t in iron["traits"]],
                         ["damage_immunities_nonmagical", "fire_absorption", "immutable_form", "magic_resistance", "magic_weapons",
                          "multiattack"])
        self.assertEqual(opts(iron), {"slam_x2": ["slam", "slam"], "sword_x2": ["sword", "sword"], "slam_sword": ["slam", "sword"]})
        a = acts(iron)
        self.assertEqual((a["slam"]["natural"], a["slam"]["to_hit"], a["slam"]["attack_bonus"]["value"], a["slam"]["reach"], a["slam"]["damage"]),
                         ({"dice": "3d8", "ability": "str"}, 13, 13, 5, [{"dice": "3d8+7", "type": "bludgeoning"}]))
        self.assertEqual((a["sword"]["natural"], a["sword"]["to_hit"], a["sword"]["attack_bonus"]["value"], a["sword"]["reach"], a["sword"]["damage"]),
                         ({"dice": "3d10", "ability": "str"}, 13, 13, 10, [{"dice": "3d10+7", "type": "slashing"}]))
        pb = a["poison_breath"]
        self.assertEqual((pb["kind"], pb["save"], pb["origin"], pb["area"], pb["damage"], pb["on_success"], pb["usage"]),
                         ("save_effect", {"ability": "con", "dc": 19}, "self", {"shape": "cone", "size_ft": 15},
                          [{"dice": "10d8", "type": "poison"}], "half", {"kind": "recharge", "min": 6}))
        self.assertEqual([x["id"] for x in iron["actions"]], ["slam", "sword", "poison_breath"])

        fs = load("flying-sword")
        self.assertEqual((fs["$schema"], fs["derive"], fs["id"]), ("monster@5", True, "srd51.monster.flying_sword"))
        self.assertEqual((fs["size"], fs["type"], fs["alignment"], fs["hands"]), ("small", "construct", "unaligned", 0))
        self.assertEqual((fs["armor_class"], fs["natural_armor"]), ({"value": 17, "note": "natural armor"}, {"base": 15, "dex": True}))
        self.assertEqual((fs["hit_points"], fs["speed"]), ({"average": 17, "formula": "5d6"}, {"walk": 0, "fly": 50, "hover": True}))
        self.assertEqual([fs["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")], [12, 15, 11, 1, 5, 1])
        self.assertEqual(fs["saving_throws"], {"dex": 4})
        self.assertEqual((fs["damage_immunities"], fs["senses"], fs["languages"]),
                         (["poison", "psychic"], {"blindsight": 60, "passive_perception": 7}, []))
        self.assertEqual((fs["challenge"], fs["proficiency_bonus"]), ({"rating": "1/4", "xp": 50}, 2))
        self.assertEqual([t["id"] for t in fs["traits"]], ["antimagic_susceptibility", "false_appearance"])
        self.assertFalse(any("effect" in t for t in fs["traits"]))   # animated armor: both description only
        self.assertEqual(tr(fs)["false_appearance"]["description"],
                         "While the sword remains motionless and isn't flying, it is indistinguishable from a normal sword.")
        ls = acts(fs)["longsword"]
        self.assertEqual((ls["kind"], ls["natural"], ls["to_hit"], ls["reach"], ls["damage"], "weapon" in ls),
                         ("melee_weapon_attack", {"dice": "1d8", "ability": "str"}, 3, 5, [{"dice": "1d8+1", "type": "slashing"}], False))
        self.assertEqual([x["id"] for x in fs["actions"]], ["longsword"])

    def test_yd_young_dragons(self):
        # YD. Young silver, young brass, young bronze, and young gold are monster@7. The others stay monster@5.
        # SRD 5.1 pp.283-284 (blue), 285-286 (green), 288 (red), 295 (bronze), 303 (silver), 300 (gold).
        # No errata. The damage breath is the mechanical save_effect. Young silver Paralyzing Breath
        # shares Cold Breath's recharge, young bronze Repulsion Breath shares Lightning Breath's, and
        # young gold Weakening Breath shares Fire Breath's (CONTENT_CONVENTIONS 29).
        # Change Shape is not printed on these young blocks (it is on the adult and ancient bronze, silver,
        # and gold). Amphibious on green, bronze, and gold is the young black sentence. No Keen trait is printed.
        shared = (
            "(Descriptive only: Breath Weapons is one shared recharge, and shared recharge is not two actions "
            "(CONTENT_CONVENTIONS 29). "
        )
        expect = {
            "young-blue-dragon": {
                "align": "lawful evil", "cr": "9", "xp": 5000, "pb": 4, "ac": 18, "base": 18,
                "hp": (152, "16d10+64"), "speed": {"walk": 40, "burrow": 20, "fly": 80},
                "abilities": {"str": 21, "dex": 10, "con": 19, "int": 14, "wis": 13, "cha": 17},
                "saves": {"dex": 4, "con": 8, "wis": 5, "cha": 7},
                "skills": {"perception": 9, "stealth": 4}, "immune": ["lightning"],
                "senses": {"blindsight": 30, "darkvision": 120, "passive_perception": 19},
                "amphibious": False, "conditions": None, "mod": 5, "hit": 9,
                "extra": {"dice": "1d10", "type": "lightning"},
                "breath": ("lightning_breath", "dex", 16, {"shape": "line", "size_ft": 60, "width_ft": 5}, "10d10", "lightning"),
                "line": "an 60-foot line that is 5 feet wide",
                "second": None, "actions": ["bite", "claw", "lightning_breath"],
            },
            "young-green-dragon": {
                "align": "lawful evil", "cr": "8", "xp": 3900, "pb": 3, "ac": 18, "base": 17,
                "hp": (136, "16d10+48"), "speed": {"walk": 40, "fly": 80, "swim": 40},
                "abilities": {"str": 19, "dex": 12, "con": 17, "int": 16, "wis": 13, "cha": 15},
                "saves": {"dex": 4, "con": 6, "wis": 4, "cha": 5},
                "skills": {"deception": 5, "perception": 7, "stealth": 4}, "immune": ["poison"],
                "senses": {"blindsight": 30, "darkvision": 120, "passive_perception": 17},
                "amphibious": True, "conditions": ["poisoned"], "mod": 4, "hit": 7,
                "extra": {"dice": "2d6", "type": "poison"},
                "breath": ("poison_breath", "con", 14, {"shape": "cone", "size_ft": 30}, "12d6", "poison"),
                "line": None,
                "second": None, "actions": ["bite", "claw", "poison_breath"],
            },
            "young-red-dragon": {
                "align": "chaotic evil", "cr": "10", "xp": 5900, "pb": 4, "ac": 18, "base": 18,
                "hp": (178, "17d10+85"), "speed": {"walk": 40, "climb": 40, "fly": 80},
                "abilities": {"str": 23, "dex": 10, "con": 21, "int": 14, "wis": 11, "cha": 19},
                "saves": {"dex": 4, "con": 9, "wis": 4, "cha": 8},
                "skills": {"perception": 8, "stealth": 4}, "immune": ["fire"],
                "senses": {"blindsight": 30, "darkvision": 120, "passive_perception": 18},
                "amphibious": False, "conditions": None, "mod": 6, "hit": 10,
                "extra": {"dice": "1d6", "type": "fire"},
                "breath": ("fire_breath", "dex", 17, {"shape": "cone", "size_ft": 30}, "16d6", "fire"),
                "line": None,
                "second": None, "actions": ["bite", "claw", "fire_breath"],
            },
            "young-bronze-dragon": {
                "align": "lawful good", "cr": "8", "xp": 3900, "pb": 3, "ac": 18, "base": 18,
                "hp": (142, "15d10+60"), "speed": {"walk": 40, "fly": 80, "swim": 40},
                "abilities": {"str": 21, "dex": 10, "con": 19, "int": 14, "wis": 13, "cha": 17},
                "saves": {"dex": 3, "con": 7, "wis": 4, "cha": 6},
                "skills": {"insight": 4, "perception": 7, "stealth": 3}, "immune": ["lightning"],
                "senses": {"blindsight": 30, "darkvision": 120, "passive_perception": 17},
                "amphibious": True, "conditions": None, "mod": 5, "hit": 8,
                "extra": None,
                "breath": ("lightning_breath", "dex", 15, {"shape": "line", "size_ft": 60, "width_ft": 5}, "10d10", "lightning"),
                "line": "a 60-foot line that is 5 feet wide",
                "second": ("repulsion_breath", "pushed 40 feet away from the dragon"),
                "actions": ["bite", "claw", "lightning_breath", "repulsion_breath"],
            },
            "young-silver-dragon": {
                "align": "lawful good", "cr": "9", "xp": 5000, "pb": 4, "ac": 18, "base": 18,
                "hp": (168, "16d10+80"), "speed": {"walk": 40, "fly": 80},
                "abilities": {"str": 23, "dex": 10, "con": 21, "int": 14, "wis": 11, "cha": 19},
                "saves": {"dex": 4, "con": 9, "wis": 4, "cha": 8},
                "skills": {"arcana": 6, "history": 6, "perception": 8, "stealth": 4}, "immune": ["cold"],
                "senses": {"blindsight": 30, "darkvision": 120, "passive_perception": 18},
                "amphibious": False, "conditions": None, "mod": 6, "hit": 10,
                "extra": None,
                "breath": ("cold_breath", "con", 17, {"shape": "cone", "size_ft": 30}, "12d8", "cold"),
                "line": None,
                "second": ("paralyzing_breath", "be paralyzed for 1 minute"),
                "actions": ["bite", "claw", "cold_breath", "paralyzing_breath"],
            },
            "young-gold-dragon": {
                "align": "lawful good", "cr": "10", "xp": 5900, "pb": 4, "ac": 18, "base": 16,
                "hp": (178, "17d10+85"), "speed": {"walk": 40, "fly": 80, "swim": 40},
                "abilities": {"str": 23, "dex": 14, "con": 21, "int": 16, "wis": 13, "cha": 20},
                "saves": {"dex": 6, "con": 9, "wis": 5, "cha": 9},
                "skills": {"insight": 5, "perception": 9, "persuasion": 9, "stealth": 6}, "immune": ["fire"],
                "senses": {"blindsight": 30, "darkvision": 120, "passive_perception": 19},
                "amphibious": True, "conditions": None, "mod": 6, "hit": 10,
                "extra": None,
                "breath": ("fire_breath", "dex", 17, {"shape": "cone", "size_ft": 30}, "10d10", "fire"),
                "line": None,
                "second": ("weakening_breath", "disadvantage on Strength-based attack rolls"),
                "actions": ["bite", "claw", "fire_breath", "weakening_breath"],
            },
        }
        for idx, want in expect.items():
            d = load(idx)
            self.assertEqual(d["$schema"], "monster@7" if idx in ("young-silver-dragon", "young-brass-dragon", "young-bronze-dragon", "young-gold-dragon") else "monster@5")
            self.assertIs(d["derive"], True)
            self.assertEqual(d["id"], "srd51.monster." + idx.replace("-", "_"))
            self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]),
                             ("large", "dragon", want["align"], 0))
            self.assertEqual(d["natural_armor"], {"base": want["base"], "dex": True})
            self.assertEqual(d["armor_class"], {"value": want["ac"], "note": "natural armor"})
            self.assertEqual(d["hit_points"], {"average": want["hp"][0], "formula": want["hp"][1]})
            self.assertEqual(d["speed"], want["speed"])
            self.assertEqual(d["abilities"], want["abilities"])
            self.assertEqual(d["saving_throws"], want["saves"])
            self.assertEqual(d["skills"], want["skills"])
            self.assertEqual(d["damage_immunities"], want["immune"])
            self.assertEqual(d.get("condition_immunities"), want["conditions"])
            self.assertEqual(d["senses"], want["senses"])
            self.assertEqual(d["languages"], ["Common", "Draconic"])
            self.assertEqual(d["challenge"], {"rating": want["cr"], "xp": want["xp"]})
            self.assertEqual(d["proficiency_bonus"], want["pb"])
            self.assertNotIn("tags", d)
            self.assertNotIn("shapechanger", d)
            self.assertNotIn("equipment", d)
            self.assertNotIn("keen_senses", json.dumps(d))
            self.assertFalse(any(t.get("effect", {}).get("kind") == "keen_senses" for t in d["traits"]))
            traits = {t["id"]: t for t in d["traits"]}
            if want["amphibious"]:
                self.assertEqual(list(traits), ["amphibious", "multiattack"])
                amph = traits["amphibious"]
                self.assertNotIn("effect", amph)
                self.assertEqual(amph["description"], "The dragon can breathe air and water.")
                self.assertNotIn("Descriptive only", amph["description"])
                self.assertNotIn("partial", amph["description"])
            else:
                self.assertEqual(list(traits), ["multiattack"])
                self.assertNotIn("amphibious", traits)
            self.assertEqual(traits["multiattack"]["effect"], {
                "kind": "multiattack",
                "options": [{"id": "bite_claws", "attacks": ["bite", "claw", "claw"]}],
            })
            actions = {a["id"]: a for a in d["actions"]}
            self.assertEqual([a["id"] for a in d["actions"]], want["actions"])
            self.assertNotIn("change_shape", actions)
            self.assertNotIn("Change Shape", json.dumps(d))
            bite = actions["bite"]
            self.assertEqual(bite["natural"], {"dice": "2d10", "ability": "str"})
            self.assertNotIn("attack_bonus", bite)
            self.assertEqual(bite["to_hit"], want["hit"])
            self.assertEqual(bite["reach"], 10)
            piercing = [{"dice": f"2d10+{want['mod']}", "type": "piercing"}]
            if want["extra"]:
                self.assertEqual(bite["damage"], piercing + [want["extra"]])
            else:
                self.assertEqual(bite["damage"], piercing)
            claw = actions["claw"]
            self.assertEqual(claw["natural"], {"dice": "2d6", "ability": "str"})
            self.assertNotIn("attack_bonus", claw)
            self.assertEqual((claw["to_hit"], claw["reach"], claw["damage"]),
                             (want["hit"], 5, [{"dice": f"2d6+{want['mod']}", "type": "slashing"}]))
            bid, ability, dc, area, dice, dtype = want["breath"]
            breath = actions[bid]
            self.assertEqual(breath["kind"], "save_effect")
            self.assertEqual(breath["save"], {"ability": ability, "dc": dc})
            self.assertEqual(breath["origin"], "self")
            self.assertEqual(breath["area"], area)
            self.assertEqual(breath["damage"], [{"dice": dice, "type": dtype}])
            self.assertEqual((breath["on_success"], breath["usage"]), ("half", {"kind": "recharge", "min": 5}))
            self.assertIn("half as much damage on a successful one", breath["description"])
            self.assertNotIn("apply", breath)
            if want["line"]:
                self.assertIn(want["line"], breath["description"])
            if want["second"]:
                sid, note = want["second"]
                second = actions[sid]
                if sid in ("paralyzing_breath", "sleep_breath", "repulsion_breath", "weakening_breath"):
                    self.assertEqual(second["kind"], "save_effect")
                    self.assertEqual(second["area"], {"shape": "cone", "size_ft": 30})
                    self.assertEqual(second["usage"], {"kind": "recharge", "min": 5})
                    self.assertEqual(second["shares_recharge_with"], want["breath"][0])
                    self.assertIn(note, second["description"])
                    self.assertNotIn("Descriptive only", second["description"])
                    if sid == "repulsion_breath":
                        self.assertEqual(second["save"], {"ability": "str", "dc": 15})
                        self.assertEqual(second["forced_move"], {"feet": 40})
                        self.assertNotIn("apply", second)
                        self.assertNotIn("on_success", second)
                    elif sid == "weakening_breath":
                        self.assertEqual(second["save"], {"ability": "str", "dc": 17})
                        self.assertIs(second["weaken"], True)
                        self.assertNotIn("apply", second)
                else:
                    self.assertEqual(set(second), {"id", "name", "kind", "description"})
                    self.assertEqual(second["kind"], "special")
                    self.assertIn(note, second["description"])
                    self.assertIn("Descriptive only", second["description"])
                    self.assertIn("shared recharge", second["description"])
            recharge_n = 2 if idx in ("young-silver-dragon", "young-brass-dragon", "young-bronze-dragon", "young-gold-dragon") else 1
            self.assertEqual(sum(1 for a in d["actions"] if a.get("usage", {}).get("kind") == "recharge"), recharge_n)
            self.assertEqual([a["name"] for a in TABLE[idx]["attacks"]], ["Bite", "Claw"])
            self.assertIn(idx, DEVIATIONS)
        blue = {a["id"]: a for a in load("young-blue-dragon")["actions"]}["lightning_breath"]["description"]
        self.assertIn("an 60-foot line", blue)
        self.assertNotIn("a 60-foot line", blue)

    def test_ce_celestials_and_genies(self):
        # Wave batch CE (MCI#3): deva, planetar, djinni and efreeti at monster@5, derive true.
        # Existing mechanisms only where they match SRD 5.1 exactly: the qualified resistance, magic_weapons (Angelic Weapons,
        # erinyes shape), Magic Resistance save_advantage, and the barbed devil Hurl Flame shape. Healing Touch is description
        # only: CONTENT_CONVENTIONS §56 fixes the unicorn's 2d8 + 2 and 3/Day. Counts change only in the count commit.

        def tr(d):
            return {t["id"]: t for t in d["traits"]}

        def acts(d):
            return {a["id"]: a for a in d["actions"]}

        def opts(d):
            return {o["id"]: o["attacks"] for t in d["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        rows = {
            # idx: (size, type, alignment, ac, natural base, hp, speed, abilities, saves, skills, senses, languages, cr, xp, pb)
            "deva": ("medium", "celestial", "lawful good", 17, 13, (136, "16d8+64"), {"walk": 30, "fly": 90}, (18, 18, 18, 17, 20, 20),
                     {"wis": 9, "cha": 9}, {"insight": 9, "perception": 9}, {"darkvision": 120, "passive_perception": 19},
                     ["all", "telepathy 120 ft."], "10", 5900, 4),
            "planetar": ("large", "celestial", "lawful good", 19, 14, (200, "16d10+112"), {"walk": 40, "fly": 120}, (24, 20, 24, 19, 22, 25),
                         {"con": 12, "wis": 11, "cha": 12}, {"perception": 11}, {"truesight": 120, "passive_perception": 21},
                         ["all", "telepathy 120 ft."], "16", 15000, 5),
            "djinni": ("large", "elemental", "chaotic good", 17, 15, (161, "14d10+84"), {"walk": 30, "fly": 90}, (21, 15, 22, 15, 16, 20),
                       {"dex": 6, "wis": 7, "cha": 9}, None, {"darkvision": 120, "passive_perception": 13}, ["Auran"], "11", 7200, 4),
            "efreeti": ("large", "elemental", "lawful evil", 17, 16, (200, "16d10+112"), {"walk": 40, "fly": 60}, (22, 12, 24, 16, 15, 16),
                        {"int": 7, "wis": 6, "cha": 7}, None, {"darkvision": 120, "passive_perception": 12}, ["Ignan"], "11", 7200, 4),
        }
        for idx, (size, typ, al, ac, nat, hp, speed, ab, saves, skills, senses, lang, cr, xp, pb) in rows.items():
            with self.subTest(monster=idx):
                d = load(idx)
                self.assertEqual((d["$schema"], d["derive"], d["id"]), ("monster@5", True, "srd51.monster." + idx))
                self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]), (size, typ, al, 2))
                self.assertNotIn("tags", d)   # no shapechanger tag (Z3), no subtype
                self.assertEqual(d["armor_class"], {"value": ac, "note": "natural armor"})
                self.assertEqual(d["natural_armor"], {"base": nat, "dex": True})
                self.assertEqual(nat + (ab[1] - 10) // 2, ac)
                self.assertEqual(d["hit_points"], {"average": hp[0], "formula": hp[1]})
                self.assertEqual(d["speed"], speed)
                self.assertEqual([d["abilities"][k] for k in ("str", "dex", "con", "int", "wis", "cha")], list(ab))
                self.assertEqual(d["saving_throws"], saves)
                self.assertEqual(d.get("skills"), skills)
                self.assertEqual((d["senses"], d["languages"]), (senses, lang))
                self.assertEqual((d["challenge"], d["proficiency_bonus"]), ({"rating": cr, "xp": xp}, pb))
                self.assertEqual(d.get("weapon_dice_multiplier"), None if size == "medium" else 2)
                self.assertNotIn("spellcasting", d)   # Z2: innate lists are description only
                self.assertNotIn("forms", d)
                self.assertNotIn("legendary_actions", d)
                t = tr(d)
                self.assertNotIn("effect", t["innate_spellcasting"])
                self.assertIn("Z2", t["innate_spellcasting"]["description"])
                for a in d["actions"]:
                    self.assertNotIn(a["kind"], ("healing_touch", "whirlwind"), a["id"])
                    if a["kind"] == "special":
                        self.assertNotIn("usage", a)
                        self.assertTrue("Descriptive only" in a["description"] or "description only" in a["description"], a["id"])

        for idx, who, extra, wpn in (("deva", "deva", "4d8", "mace"), ("planetar", "planetar", "5d8", "greatsword")):
            with self.subTest(monster=idx):
                d, t = load(idx), tr(load(idx))
                self.assertEqual(d["damage_resistances"], ["radiant"])
                self.assertEqual(d["condition_immunities"], ["charmed", "exhaustion", "frightened"])
                self.assertNotIn("damage_immunities", d)
                self.assertEqual(t["damage_resistances_nonmagical"]["effect"],
                                 {"kind": "damage_mitigation", "resistances": {"nonmagical": ["bludgeoning", "piercing", "slashing"]}})
                self.assertIn("nonmagical attacks.", t["damage_resistances_nonmagical"]["description"])
                self.assertEqual(t["angelic_weapons"]["effect"], {"kind": "magic_weapons"})
                self.assertTrue(t["angelic_weapons"]["description"].startswith(
                    f"The {who}'s weapon attacks are magical. When the {who} hits with any weapon, the weapon deals an extra {extra} radiant damage (included in the attack)."))
                self.assertEqual(t["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
                self.assertEqual(opts(d), {f"{wpn}_x2": [wpn, wpn]})
                self.assertEqual(acts(d)[wpn]["damage"][1], {"dice": extra, "type": "radiant"})
                ht = acts(d)["healing_touch"]
                self.assertEqual(ht["kind"], "special")
                self.assertIn("§56", ht["description"])
                self.assertIn("is freed from any curse, disease, poison, blindness, or deafness.", ht["description"])
        deva, plan = load("deva"), load("planetar")
        self.assertEqual([x["id"] for x in deva["actions"]], ["mace", "healing_touch", "change_shape"])
        self.assertEqual([x["id"] for x in plan["actions"]], ["greatsword", "healing_touch"])
        self.assertEqual([x["id"] for x in deva["traits"]],
                         ["damage_resistances_nonmagical", "angelic_weapons", "innate_spellcasting", "magic_resistance", "multiattack"])
        self.assertEqual([x["id"] for x in plan["traits"]],
                         ["damage_resistances_nonmagical", "angelic_weapons", "divine_awareness", "innate_spellcasting", "magic_resistance", "multiattack"])
        self.assertNotIn("effect", tr(plan)["divine_awareness"])
        self.assertEqual((acts(deva)["healing_touch"]["name"], acts(plan)["healing_touch"]["name"]), ("Healing Touch (3/Day)", "Healing Touch (4/Day)"))
        self.assertIn("20 (4d8 + 2)", acts(deva)["healing_touch"]["description"])
        self.assertIn("30 (6d8 + 3)", acts(plan)["healing_touch"]["description"])
        mace = acts(deva)["mace"]
        self.assertEqual((mace["weapon"], mace["ability"], mace["to_hit"], mace["reach"], mace["damage"]),
                         ("srd51.item.mace", "str", 8, 5, [{"dice": "1d6+4", "type": "bludgeoning"}, {"dice": "4d8", "type": "radiant"}]))
        gs = acts(plan)["greatsword"]
        self.assertEqual((gs["weapon"], gs["use"], gs["to_hit"], gs["damage"]),
                         ("srd51.item.greatsword", "two_hands", 12, [{"dice": "4d6+7", "type": "slashing"}, {"dice": "5d8", "type": "radiant"}]))
        cs = acts(deva)["change_shape"]
        self.assertEqual(cs["kind"], "special")
        self.assertIn("Z3", cs["description"])
        self.assertIn("pool stays 42", cs["description"])

        dj, ef = load("djinni"), load("efreeti")
        self.assertEqual((dj["damage_immunities"], ef["damage_immunities"]), (["lightning", "thunder"], ["fire"]))
        for d in (dj, ef):
            self.assertNotIn("damage_resistances", d)
            self.assertNotIn("condition_immunities", d)
            self.assertNotIn("effect", tr(d)["elemental_demise"])
            self.assertFalse(any(t.get("effect", {}).get("kind") in ("magic_weapons", "save_advantage") for t in d["traits"]))
        self.assertIn("the efreeti was wearing or carrying", tr(ef)["elemental_demise"]["description"])   # a6212be: "the djinni" (DEVIATIONS)
        self.assertIn("innate spellcasting ability", tr(ef)["innate_spellcasting"]["description"])
        self.assertEqual([x["id"] for x in dj["traits"]], ["elemental_demise", "innate_spellcasting", "multiattack"])
        self.assertEqual([x["id"] for x in ef["traits"]], ["elemental_demise", "innate_spellcasting", "multiattack"])
        self.assertEqual(opts(dj), {"scimitar_x3": ["scimitar"] * 3})
        self.assertEqual(opts(ef), {"scimitar_x2": ["scimitar"] * 2, "hurl_flame_x2": ["hurl_flame"] * 2})
        self.assertEqual([x["id"] for x in dj["actions"]], ["scimitar", "create_whirlwind"])
        self.assertEqual([x["id"] for x in ef["actions"]], ["scimitar", "hurl_flame"])
        ds = acts(dj)["scimitar"]
        self.assertEqual((ds["weapon"], ds["to_hit"], ds["damage"]), ("srd51.item.scimitar", 9, [{"dice": "2d6+5", "type": "slashing"}]))
        self.assertIn("lightning or thunder damage (djinni's choice)", ds["description"])   # the 1d6 choice is description only
        self.assertEqual(acts(dj)["create_whirlwind"]["kind"], "special")
        es = acts(ef)["scimitar"]
        self.assertEqual((es["weapon"], es["to_hit"], es["damage"]),
                         ("srd51.item.scimitar", 10, [{"dice": "2d6+6", "type": "slashing"}, {"dice": "2d6", "type": "fire"}]))
        hf = acts(ef)["hurl_flame"]
        self.assertEqual((hf["kind"], hf["natural"], hf["ability"], hf["attack_bonus"]["value"], hf["to_hit"], hf["range"], hf["targets"], hf["damage"]),
                         ("ranged_weapon_attack", {"dice": "5d6", "ability": "dex", "damage_ability": "none"}, "none", 7, 7, [120, 120], 1,
                          [{"dice": "5d6", "type": "fire"}]))
        self.assertTrue(hf["description"].startswith("Ranged Spell Attack: +7 to hit, range 120 ft., one target. Hit: 17 (5d6) fire damage."))
        bd = acts(load("barbed-devil"))["hurl_flame"]
        self.assertEqual({k for k in bd} - {"damage", "description"}, {k for k in hf} - {"damage", "description"})   # barbed devil spell-attack shape

    def test_dm2_marilith_balor_pit_fiend_nightmare_magmin(self):
        # DM2: marilith, balor, pit fiend, nightmare, magmin. Honest partials. Only existing mechanisms:
        # magic_weapons, save_advantage magical, damage_mitigation, the teleport kind, the grapple rider.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        def desc_only(idx, tid):
            t = trait(idx, tid)
            self.assertNotIn("effect", t, (idx, tid))
            self.assertIn("Descriptive only", t["description"], (idx, tid))

        def check_attack(idx, aid, to_hit, reach, damage):
            a = act(idx, aid)
            self.assertEqual((a["kind"], a["to_hit"], a["reach"], a["targets"], a["damage"]),
                             ("melee_weapon_attack", to_hit, reach, 1, damage), (idx, aid))
            self.assertNotIn("attack_bonus", a, (idx, aid))
            return a

        bps = ["bludgeoning", "piercing", "slashing"]
        for idx in ("marilith", "balor", "pit-fiend"):
            d = load(idx)
            self.assertTrue(d["derive"])
            self.assertEqual(d["type"], "fiend")
            self.assertEqual(d["condition_immunities"], ["poisoned"])
            self.assertEqual(d["senses"]["truesight"], 120)
            self.assertEqual(trait(idx, "magic_resistance")["effect"], {"kind": "save_advantage", "magical": True})
            self.assertEqual(trait(idx, "magic_weapons")["effect"], {"kind": "magic_weapons"})
            self.assertEqual(d["hands"], 2)
            self.assertNotIn("visual", d)
        for idx in ("marilith", "balor", "magmin"):
            t = trait(idx, "damage_resistances_nonmagical")
            self.assertEqual(t["effect"], {"kind": "damage_mitigation", "resistances": {"nonmagical": bps}})
            self.assertIn("from nonmagical attacks.", t["description"])

        mar = load("marilith")
        self.assertEqual((mar["size"], mar["tags"], mar["alignment"]), ("large", ["demon"], "chaotic evil"))
        self.assertEqual(mar["natural_armor"], {"base": 13, "dex": True})
        self.assertEqual(mar["armor_class"]["value"], 18)
        self.assertEqual(mar["hit_points"], {"average": 189, "formula": "18d10+90"})
        self.assertEqual(mar["speed"], {"walk": 40})
        self.assertEqual(mar["saving_throws"], {"str": 9, "con": 10, "wis": 8, "cha": 10})
        self.assertEqual(mar["proficiency_bonus"], 5)
        self.assertEqual(mar["weapon_dice_multiplier"], 2)
        self.assertEqual(mar["damage_resistances"], ["cold", "fire", "lightning"])
        self.assertEqual(mar["damage_immunities"], ["poison"])
        self.assertEqual(mar["senses"], {"truesight": 120, "passive_perception": 13})
        self.assertEqual(mar["languages"], ["Abyssal", "telepathy 120 ft."])
        desc_only("marilith", "reactive")
        self.assertIn("in a combat", trait("marilith", "reactive")["description"])
        self.assertEqual(opts("marilith"), {"longsword_x6_tail": ["longsword"] * 6 + ["tail"]})
        self.assertIn("makes seven attacks", trait("marilith", "multiattack")["description"])
        ls = check_attack("marilith", "longsword", 9, 5, [{"dice": "2d8+4", "type": "slashing"}])
        self.assertEqual((ls["weapon"], ls["use"]), ("srd51.item.longsword", "one_hand"))
        tail = check_attack("marilith", "tail", 9, 10, [{"dice": "2d10+4", "type": "bludgeoning"}])
        self.assertEqual(tail["natural"], {"dice": "2d10", "ability": "str"})
        self.assertEqual(tail["on_hit"], [{"kind": "grapple", "escape_dc": 19, "restrains": True, "exclusive": True,
                                           "max_size": "medium"}])
        self.assertIn("automatic hit while grappled is descriptive only", tail["description"])
        for idx in ("marilith", "balor"):
            tp = act(idx, "teleport")
            self.assertEqual((tp["kind"], tp["feet"]), ("teleport", 120))
            self.assertNotIn("usage", tp)
            self.assertNotIn("with_attack", tp)
        self.assertEqual(mar["reactions"], [{
            "id": "parry", "name": "Parry",
            "description": ("The marilith adds 5 to its AC against one melee attack that would hit it. To do so, the marilith must see the attacker and be wielding a melee weapon. "
                         "(CONTENT_CONVENTIONS §80: this attack only. The longsword is the melee weapon. The tail is not.)"),
            "window": {"kind": "being_hit", "melee_only": True, "requires_sight": True},
            "effect": {"kind": "ac_bonus", "bonus": 5}}])

        bal = load("balor")
        self.assertEqual((bal["size"], bal["tags"], bal["alignment"]), ("huge", ["demon"], "chaotic evil"))
        self.assertEqual(bal["natural_armor"], {"base": 17, "dex": True})
        self.assertEqual(bal["armor_class"]["value"], 19)
        self.assertEqual(bal["hit_points"], {"average": 262, "formula": "21d12+126"})
        self.assertEqual(bal["speed"], {"walk": 40, "fly": 80})
        self.assertEqual(bal["saving_throws"], {"str": 14, "con": 12, "wis": 9, "cha": 12})
        self.assertEqual(bal["proficiency_bonus"], 6)
        self.assertEqual(bal["weapon_dice_multiplier"], 3)
        self.assertEqual(bal["damage_resistances"], ["cold", "lightning"])
        self.assertEqual(bal["damage_immunities"], ["fire", "poison"])
        desc_only("balor", "death_throes")
        desc_only("balor", "fire_aura")
        self.assertEqual(opts("balor"), {"longsword_whip": ["longsword", "whip"]})
        bl = check_attack("balor", "longsword", 14, 10, [{"dice": "3d8+8", "type": "slashing"}, {"dice": "3d8", "type": "lightning"}])
        self.assertEqual(bl["weapon"], "srd51.item.longsword")
        self.assertIn("critical-hit clause is descriptive only", bl["description"])
        whip = check_attack("balor", "whip", 14, 30, [{"dice": "2d6+8", "type": "slashing"}, {"dice": "3d6", "type": "fire"}])
        self.assertEqual(whip["natural"], {"dice": "2d6", "ability": "str"})
        self.assertNotIn("on_hit", whip)   # the DC 20 Strength save and 25-foot pull are description only
        self.assertIn("The pull is descriptive only", whip["description"])
        self.assertNotIn("aura", {t.get("effect", {}).get("kind") for t in bal["traits"]})

        pit = load("pit-fiend")
        self.assertEqual((pit["size"], pit["tags"], pit["alignment"]), ("large", ["devil"], "lawful evil"))
        self.assertEqual(pit["natural_armor"], {"base": 17, "dex": True})
        self.assertEqual(pit["armor_class"]["value"], 19)
        self.assertEqual(pit["hit_points"], {"average": 300, "formula": "24d10+168"})
        self.assertEqual(pit["speed"], {"walk": 30, "fly": 60})
        self.assertEqual(pit["saving_throws"], {"dex": 8, "con": 13, "wis": 10})
        self.assertEqual(pit["proficiency_bonus"], 6)
        self.assertEqual(pit["damage_resistances"], ["cold"])
        self.assertEqual(pit["damage_immunities"], ["fire", "poison"])
        self.assertEqual(pit["languages"], ["Infernal", "telepathy 120 ft."])
        self.assertEqual(trait("pit-fiend", "damage_resistances_nonmagical")["effect"],
                         {"kind": "damage_mitigation", "resistances": {"nonmagical_not_silvered": bps}})
        desc_only("pit-fiend", "fear_aura")   # no hostile-only filter on the monster@5 aura trait
        self.assertIn("no hostile-only filter", trait("pit-fiend", "fear_aura")["description"])
        desc_only("pit-fiend", "innate_spellcasting")
        self.assertNotIn("spellcasting", pit)
        self.assertEqual(opts("pit-fiend"), {"bite_claw_mace_tail": ["bite", "claw", "mace", "tail"]})
        bite = check_attack("pit-fiend", "bite", 14, 5, [{"dice": "4d6+8", "type": "piercing"}])
        self.assertEqual(bite["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 21},
                                           "apply": [{"condition": "poisoned", "repeat_save": "end_of_turn"}]}])
        self.assertIn("can't-regain-hit-points clause is descriptive only", bite["description"])
        check_attack("pit-fiend", "claw", 14, 10, [{"dice": "2d8+8", "type": "slashing"}])
        mace = check_attack("pit-fiend", "mace", 14, 10, [{"dice": "2d6+8", "type": "bludgeoning"}, {"dice": "6d6", "type": "fire"}])
        # a6212be omits the printed 6d6 fire from the Mace damage list; the pinned mirror value stays verbatim (DEVIATIONS).
        self.assertEqual({x["name"]: x["damage_options"] for x in TABLE["pit-fiend"]["attacks"]}["Mace"], [[["2d6+8", "bludgeoning"]]])
        self.assertEqual(mace["weapon"], "srd51.item.mace")
        check_attack("pit-fiend", "tail", 14, 10, [{"dice": "3d10+8", "type": "bludgeoning"}])

        nm = load("nightmare")
        self.assertEqual((nm["size"], nm["type"], nm["alignment"], nm["hands"]), ("large", "fiend", "neutral evil", 0))
        self.assertNotIn("tags", nm)
        self.assertEqual(nm["natural_armor"], {"base": 11, "dex": True})
        self.assertEqual(nm["hit_points"], {"average": 68, "formula": "8d10+24"})
        self.assertEqual(nm["speed"], {"walk": 60, "fly": 90})
        self.assertEqual(nm["damage_immunities"], ["fire"])
        self.assertEqual(nm["senses"], {"passive_perception": 11})
        self.assertEqual(nm["languages"], ["understands Abyssal, Common, and Infernal but can't speak"])
        desc_only("nightmare", "confer_fire_resistance")
        self.assertEqual(nm["emits_light"], {"bright_ft": 10, "dim_ft": 10})
        self.assertNotIn("effect", trait("nightmare", "illumination"))
        self.assertIn("emits_light", trait("nightmare", "illumination")["description"])
        check_attack("nightmare", "hooves", 6, 5, [{"dice": "2d8+4", "type": "bludgeoning"}, {"dice": "2d6", "type": "fire"}])
        es = act("nightmare", "ethereal_stride")
        self.assertEqual(es["kind"], "special")
        self.assertNotIn("effect", es)
        self.assertIn("Descriptive only", es["description"])

        mg = load("magmin")
        self.assertEqual((mg["size"], mg["type"], mg["alignment"], mg["hands"]), ("small", "elemental", "chaotic neutral", 0))
        self.assertEqual(mg["natural_armor"], {"base": 12, "dex": True})
        self.assertEqual(mg["hit_points"], {"average": 9, "formula": "2d6+2"})
        self.assertNotIn("damage_resistances", mg)
        self.assertEqual(mg["damage_immunities"], ["fire"])
        self.assertEqual(mg["senses"], {"darkvision": 60, "passive_perception": 10})
        self.assertEqual(mg["challenge"], {"rating": "1/2", "xp": 100})
        desc_only("magmin", "death_burst")
        self.assertNotIn("emits_light", mg)
        self.assertEqual(trait("magmin", "ignited_illumination")["effect"],
                         {"kind": "ignited_illumination", "bright_ft": 10, "dim_ft": 10})
        touch = check_attack("magmin", "touch", 4, 5, [{"dice": "2d6", "type": "fire"}])
        self.assertEqual(touch["natural"], {"dice": "2d6", "ability": "dex", "damage_ability": "none"})
        self.assertNotIn("on_hit", touch)
        self.assertIn("Until a creature takes an action", touch["description"])

    def test_mng_roc_purple_worm_dragon_turtle(self):
        # MNG: roc, purple worm, dragon turtle. All Gargantuan (4x4 footprint, no visual key). Only existing mechanisms:
        # the grapple rider, keen_senses, save_condition, forced_move then_prone, a recharge save_effect cone.
        # The purple worm's swallow, Tunneler, Amphibious and the steam's underwater clause are description only.

        def trait(idx, tid):
            return {t["id"]: t for t in load(idx)["traits"]}[tid]

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        def opts(idx):
            return {o["id"]: o["attacks"] for t in load(idx)["traits"] if t.get("effect", {}).get("kind") == "multiattack"
                    for o in t["effect"]["options"]}

        def check_attack(idx, aid, to_hit, reach, damage, dice):
            a = act(idx, aid)
            self.assertEqual((a["kind"], a["to_hit"], a["reach"], a["targets"], a["damage"]),
                             ("melee_weapon_attack", to_hit, reach, 1, damage), (idx, aid))
            self.assertEqual(a["natural"], {"dice": dice, "ability": "str"}, (idx, aid))
            return a

        for idx in ("roc", "purple-worm", "dragon-turtle"):
            d = load(idx)
            self.assertEqual(d["$schema"], "monster@5")
            self.assertTrue(d["derive"])
            self.assertEqual(d["size"], "gargantuan")
            self.assertEqual(d["hands"], 0)
            self.assertNotIn("visual", d)   # bin_of(gargantuan) -> standin.gargantuan (#484)
            self.assertNotIn("reactions", d)
            self.assertNotIn("legendary_actions", d)

        roc = load("roc")
        self.assertEqual((roc["type"], roc["alignment"]), ("monstrosity", "unaligned"))
        self.assertEqual((roc["armor_class"]["value"], roc["natural_armor"]), (15, {"base": 15, "dex": True}))
        self.assertEqual(roc["hit_points"], {"average": 248, "formula": "16d20+80"})
        self.assertEqual(roc["speed"], {"walk": 20, "fly": 120})
        self.assertEqual(roc["saving_throws"], {"dex": 4, "con": 9, "wis": 4, "cha": 3})
        self.assertEqual(roc["skills"], {"perception": 4})
        self.assertEqual(roc["senses"], {"passive_perception": 14})
        self.assertEqual((roc["challenge"], roc["proficiency_bonus"]), ({"rating": "11", "xp": 7200}, 4))
        self.assertEqual(trait("roc", "keen_sight")["effect"], {"kind": "keen_senses", "senses": ["sight"]})
        self.assertEqual(opts("roc"), {"beak_talons": ["beak", "talons"]})
        beak = check_attack("roc", "beak", 13, 10, [{"dice": "4d8+9", "type": "piercing"}], "4d8")
        self.assertNotIn("on_hit", beak)
        talons = check_attack("roc", "talons", 13, 5, [{"dice": "4d6+9", "type": "slashing"}], "4d6")
        self.assertEqual(talons["on_hit"], [{"kind": "grapple", "escape_dc": 19, "restrains": True, "exclusive": True}])
        self.assertIn("can't use its talons on another target", talons["description"])

        pw = load("purple-worm")
        self.assertEqual((pw["type"], pw["alignment"]), ("monstrosity", "unaligned"))
        self.assertEqual((pw["armor_class"]["value"], pw["natural_armor"]), (18, {"base": 20, "dex": True}))
        self.assertEqual(pw["hit_points"], {"average": 247, "formula": "15d20+90"})
        self.assertEqual(pw["speed"], {"walk": 50, "burrow": 30})
        self.assertEqual(pw["saving_throws"], {"con": 11, "wis": 4})
        self.assertNotIn("skills", pw)
        self.assertEqual(pw["senses"], {"blindsight": 30, "tremorsense": 60, "passive_perception": 9})
        self.assertEqual((pw["challenge"], pw["proficiency_bonus"]), ({"rating": "15", "xp": 13000}, 5))
        tun = trait("purple-worm", "tunneler")
        self.assertNotIn("effect", tun)
        self.assertIn("Descriptive only", tun["description"])
        self.assertEqual(opts("purple-worm"), {"bite_stinger": ["bite", "tail_stinger"]})
        bite = check_attack("purple-worm", "bite", 9, 10, [{"dice": "3d8+9", "type": "piercing"}], "3d8")
        sting = check_attack("purple-worm", "tail_stinger", 9, 10, [{"dice": "3d6+9", "type": "piercing"}], "3d6")
        for a in (bite, sting):   # SRD 5.1 prints +9; Str 28 (+9) + PB 5 derives +14. The print wins.
            self.assertEqual(a["attack_bonus"]["value"], 9)
            self.assertIn("prints +9", a["attack_bonus"]["reason"])
        # The swallow is description only: no rider, no variant, no Swallow action, no save on the bite.
        self.assertNotIn("on_hit", bite)
        self.assertNotIn("variant_of", bite)
        self.assertNotIn("swallow", {a["id"] for a in pw["actions"]})
        self.assertIn("The swallow is descriptive only", bite["description"])
        self.assertIn("Engine limit, named here and on the ledger row", bite["description"])
        self.assertIn("§62 does not fit", DEVIATIONS["purple-worm"])
        self.assertIn("7.2w save_condition contain path does not fit", DEVIATIONS["purple-worm"])
        self.assertIn("Print vs formula (not errata)", DEVIATIONS["purple-worm"])
        self.assertIn("20 feet of movement", bite["description"])
        self.assertEqual(sting["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 19},
                                            "damage": [{"dice": "12d6", "type": "poison"}], "on_success": "half"}])

        dt = load("dragon-turtle")
        self.assertEqual((dt["type"], dt["alignment"]), ("dragon", "neutral"))
        self.assertEqual((dt["armor_class"]["value"], dt["natural_armor"]), (20, {"base": 20, "dex": True}))
        self.assertEqual(dt["hit_points"], {"average": 341, "formula": "22d20+110"})
        self.assertEqual(dt["speed"], {"walk": 20, "swim": 40})
        self.assertEqual(dt["saving_throws"], {"dex": 6, "con": 11, "wis": 7})
        self.assertEqual(dt["damage_resistances"], ["fire"])
        self.assertEqual(dt["senses"], {"darkvision": 120, "passive_perception": 11})
        self.assertEqual(dt["languages"], ["Aquan", "Draconic"])
        self.assertEqual((dt["challenge"], dt["proficiency_bonus"]), ({"rating": "17", "xp": 18000}, 6))
        self.assertNotIn("effect", trait("dragon-turtle", "amphibious"))   # descriptive, as the dragons
        self.assertIn("Engine limit, named here and on the ledger row", trait("dragon-turtle", "amphibious")["description"])
        self.assertIn("gives 21", DEVIATIONS["dragon-turtle"])
        self.assertIn("gives 19", DEVIATIONS["dragon-turtle"])
        self.assertEqual(opts("dragon-turtle"), {"bite_claws": ["bite", "claw", "claw"], "bite_tail": ["bite", "tail"]})
        check_attack("dragon-turtle", "bite", 13, 15, [{"dice": "3d12+7", "type": "piercing"}], "3d12")
        check_attack("dragon-turtle", "claw", 13, 10, [{"dice": "2d8+7", "type": "slashing"}], "2d8")
        tail = check_attack("dragon-turtle", "tail", 13, 15, [{"dice": "3d12+7", "type": "bludgeoning"}], "3d12")
        self.assertEqual(tail["on_hit"], [{"kind": "forced_move", "save": {"ability": "str", "dc": 20}, "mode": "push",
                                           "feet": 10, "up_to": True, "then_prone": True}])
        for aid in ("bite", "claw", "tail"):
            self.assertNotIn("attack_bonus", act("dragon-turtle", aid))
        self.assertIn("cannot choose a shorter push", tail["description"])
        steam = act("dragon-turtle", "steam_breath")
        self.assertEqual({k: steam[k] for k in ("kind", "save", "origin", "area", "damage", "on_success", "usage")}, {
            "kind": "save_effect", "save": {"ability": "con", "dc": 18}, "origin": "self",
            "area": {"shape": "cone", "size_ft": 60}, "damage": [{"dice": "15d6", "type": "fire"}],
            "on_success": "half", "usage": {"kind": "recharge", "min": 5}})
        self.assertIn("Being underwater doesn't grant resistance against this damage.", steam["description"])
        self.assertIn("descriptive only", steam["description"])

    def test_misc_warhorse_skeleton_ogre_zombie_homunculus_assassin(self):
        # MISC: warhorse skeleton, ogre zombie, homunculus, assassin. Only existing mechanisms: ac_adjust (skeleton), set_hp
        # Undead Fortitude (zombie), a save_condition poison rider, evasion, Sneak Attack (spy). Telepathic Bond, the
        # homunculus fail-by-5 clause and Assassinate are description only (engine limits, named in the JSON and the ledger).

        def traits(idx):
            return {t["id"]: t for t in load(idx).get("traits", [])}

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        for idx in ("warhorse-skeleton", "ogre-zombie", "homunculus", "assassin"):
            d = load(idx)
            self.assertEqual(d["$schema"], "monster@5")
            self.assertTrue(d["derive"])
            self.assertNotIn("visual", d)
            self.assertNotIn("reactions", d)
            self.assertNotIn("legendary_actions", d)

        ws = load("warhorse-skeleton")
        self.assertEqual((ws["size"], ws["type"], ws["alignment"], ws["hands"]), ("large", "undead", "lawful evil", 0))
        self.assertEqual(ws["armor_class"], {"value": 13, "note": "barding scraps"})
        self.assertEqual(ws["ac_adjust"]["value"], 2)   # 13 = 10 + Dex 1 + 2, as skeleton armor scraps
        self.assertEqual(ws["hit_points"], {"average": 22, "formula": "3d10+6"})
        self.assertEqual(ws["speed"], {"walk": 60})
        self.assertEqual(ws["damage_vulnerabilities"], ["bludgeoning"])
        self.assertEqual(ws["condition_immunities"], ["exhaustion", "poisoned"])
        self.assertNotIn("traits", ws)   # the print has no Trampling Charge
        h = act("warhorse-skeleton", "hooves")
        self.assertEqual((h["to_hit"], h["reach"], h["natural"], h["damage"]),
                         (6, 5, {"dice": "2d6", "ability": "str"}, [{"dice": "2d6+4", "type": "bludgeoning"}]))

        oz = load("ogre-zombie")
        self.assertEqual((oz["size"], oz["type"], oz["alignment"]), ("large", "undead", "neutral evil"))
        self.assertEqual((oz["armor_class"], oz["saving_throws"], oz["weapon_dice_multiplier"]), ({"value": 8}, {"wis": 0}, 2))
        self.assertEqual(oz["hit_points"], {"average": 85, "formula": "9d10+36"})
        self.assertEqual(traits("ogre-zombie")["undead_fortitude"]["effect"], traits("zombie")["undead_fortitude"]["effect"])
        self.assertIn("with a DC of 5 + the damage taken", traits("ogre-zombie")["undead_fortitude"]["description"])   # the PDF wording
        m = act("ogre-zombie", "morningstar")
        self.assertEqual((m["weapon"], m["to_hit"], m["damage"]), ("srd51.item.morningstar", 6, [{"dice": "2d8+4", "type": "bludgeoning"}]))

        hm = load("homunculus")
        self.assertEqual((hm["size"], hm["type"], hm["alignment"], hm["hands"]), ("tiny", "construct", "neutral", 0))
        self.assertEqual((hm["armor_class"]["value"], hm["natural_armor"]), (13, {"base": 11, "dex": True}))
        self.assertEqual(hm["speed"], {"walk": 20, "fly": 40})
        self.assertEqual(hm["condition_immunities"], ["charmed", "poisoned"])
        bond = traits("homunculus")["telepathic_bond"]
        self.assertNotIn("effect", bond)
        self.assertIn("Engine limit, named here and on the ledger row", bond["description"])
        b = act("homunculus", "bite")
        self.assertEqual((b["to_hit"], b["natural"], b["damage"]), (4, {"flat": 1, "ability": "dex"}, [{"flat": 1, "type": "piercing"}]))
        self.assertEqual(b["on_hit"], [{"kind": "save_condition", "save": {"ability": "con", "dc": 10},
                                        "apply": [{"condition": "poisoned", "duration": {"kind": "rounds", "n": 10}}]}])
        self.assertNotIn("also_on_fail_by", json.dumps(b["on_hit"]))   # §26 is save_effect-only, and the print replaces rather than adds
        self.assertIn("The fail-by-5 clause is descriptive only", b["description"])
        self.assertIn("Engine limit, named here and on the ledger row", b["description"])

        asn = load("assassin")
        self.assertEqual((asn["size"], asn["type"], asn["alignment"]), ("medium", "humanoid", "any non-good alignment"))
        self.assertEqual(asn["armor_class"], {"value": 15, "note": "studded leather"})
        self.assertEqual(asn["saving_throws"], {"dex": 6, "int": 4})
        self.assertEqual(asn["skills"], {"acrobatics": 6, "deception": 3, "perception": 3, "stealth": 9})   # Stealth is expertise
        self.assertEqual(asn["damage_resistances"], ["poison"])
        t = traits("assassin")
        self.assertNotIn("effect", t["assassinate"])
        self.assertIn("Engine limit, named here and on the ledger row", t["assassinate"]["description"])
        self.assertEqual(t["evasion"]["effect"], {"kind": "evasion"})
        self.assertEqual(t["sneak_attack"]["effect"], {
            "kind": "on_event", "on": "hit", "limit": "once_per_turn", "when": [{"kind": "advantage_or_ally_adjacent"}],
            "effects": [{"kind": "extra_damage", "damage": [{"dice": "4d6", "type": "same_as_weapon"}]}]})
        self.assertEqual(t["sneak_attack"]["name"], "Sneak Attack")   # the print; a6212be says "Sneak Attack (1/Turn)"
        self.assertTrue(t["sneak_attack"]["description"].startswith("Once per turn, the assassin deals an extra 14 (4d6) damage"))   # a6212be says 13
        self.assertEqual(t["multiattack"]["effect"]["options"], [{"id": "shortsword_x2", "attacks": ["shortsword", "shortsword"]}])
        poison = [{"kind": "save_condition", "save": {"ability": "con", "dc": 15},
                   "damage": [{"dice": "7d6", "type": "poison"}], "on_success": "half"}]
        for aid, dice in (("shortsword", "1d6+3"), ("light_crossbow", "1d8+3")):
            a = act("assassin", aid)
            self.assertEqual((a["to_hit"], a["damage"], a["on_hit"]), (6, [{"dice": dice, "type": "piercing"}], poison))
            self.assertIn("print-vs-formula note, not errata", a["description"])
        self.assertEqual(act("assassin", "light_crossbow")["range"], [80, 320])

        for idx in ("homunculus", "assassin"):
            self.assertIn("print", DEVIATIONS[idx])

    def test_mimic_and_doppelganger(self):
        # Mimic and doppelganger left Deferred (Zach lifted the shapechanging and held-monster holds, t1273u).
        # Surprise Attack (doppelganger) is the bugbear's on_event hit target_surprised rider (3d6). Mimic Shapechanger
        # is CONTENT_CONVENTIONS §58 with one generic object form. Doppelganger Shapechanger stays description only.
        # Adhesive, Grappler, the Pseudopod adhesive clause, Ambusher and Read Thoughts stay description only, named
        # in the JSON notes and on the ledger rows (partial).

        def traits(idx):
            return {t["id"]: t for t in load(idx).get("traits", [])}

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        for idx in ("mimic", "doppelganger"):
            d = load(idx)
            self.assertEqual((d["$schema"], d["derive"], d["id"]), ("monster@5", True, "srd51.monster." + idx))
            self.assertEqual((d["size"], d["type"], d["alignment"], d["hands"]), ("medium", "monstrosity", "neutral", 0))
            self.assertIs(d["shapechanger"], True)   # the printed (shapechanger) tag
            self.assertNotIn("visual", d)
            self.assertNotIn("reactions", d)
            self.assertNotIn("legendary_actions", d)
            self.assertNotIn("keen_senses", traits(idx))
            shape = traits(idx)["shapechanger"]
            self.assertIn("Print vs DB", DEVIATIONS[idx])
            self.assertNotIn(idx, DEFERRED)
            if idx == "doppelganger":
                self.assertNotIn("effect", shape)
                self.assertIn("coming Shapechanger engine (ECM)", shape["description"])

        m = load("mimic")
        self.assertEqual((m["armor_class"], m["natural_armor"]), ({"value": 12, "note": "natural armor"}, {"base": 11, "dex": True}))
        self.assertEqual(m["hit_points"], {"average": 58, "formula": "9d8+18"})
        self.assertEqual(m["speed"], {"walk": 15})
        self.assertEqual(m["abilities"], {"str": 17, "dex": 12, "con": 15, "int": 5, "wis": 13, "cha": 8})
        self.assertEqual(m["skills"], {"stealth": 5})   # expertise
        self.assertEqual((m["damage_immunities"], m["condition_immunities"]), (["acid"], ["prone"]))
        self.assertEqual((m["senses"], m["languages"]), ({"darkvision": 60, "passive_perception": 11}, []))
        self.assertEqual(m["challenge"], {"rating": "2", "xp": 450})
        mt = traits("mimic")
        self.assertEqual(set(mt), {"shapechanger", "adhesive", "false_appearance", "grappler"})
        self.assertTrue(mt["shapechanger"]["description"].startswith(
            "The mimic can use its action to polymorph into an object or back into its true, amorphous form."))
        self.assertIn("isn't transformed", mt["shapechanger"]["description"])   # a6212be writes "isn 't"
        self.assertEqual(mt["shapechanger"]["effect"], {
            "kind": "shapechanger", "cost": "action", "trait": True,
            "true_form": {"traits": ["shapechanger", "grappler"]},
            "forms": [{"id": "object", "name": "Object",
                       "traits": ["shapechanger", "adhesive", "false_appearance", "grappler"]}]})
        form = mt["shapechanger"]["effect"]["forms"][0]
        for key in ("size", "creature_type", "type", "armor_class", "speed", "actions",
                    "senses", "weapon_dice_multiplier", "cant_revert_at_zero", "no_actions",
                    "immune_nonmagical", "save_advantage"):
            self.assertNotIn(key, form)
        self.assertNotIn("actions", mt["shapechanger"]["effect"]["true_form"])
        self.assertEqual(mt["adhesive"]["name"], "Adhesive (Object Form Only)")
        self.assertNotIn("effect", mt["adhesive"])
        self.assertIn("escape DC 13", mt["adhesive"]["description"])
        self.assertIn("object form's traits list includes this trait", mt["adhesive"]["description"])
        self.assertIn("still description only", mt["adhesive"]["description"])
        self.assertEqual(mt["false_appearance"]["name"], "False Appearance (Object Form Only)")
        self.assertNotIn("effect", mt["false_appearance"])
        self.assertIn("partial, named here and on the ledger row", mt["false_appearance"]["description"])   # T&C: False Appearance is a partial reason on this row
        self.assertIn("object form's traits list includes this trait", mt["false_appearance"]["description"])
        self.assertIn("still description only", mt["false_appearance"]["description"])
        self.assertIn("Adhesive against Huge targets is deferred", mt["adhesive"]["description"])
        self.assertNotIn("effect", mt["grappler"])
        self.assertIn("Engine limit, named here and on the ledger row", mt["grappler"]["description"])
        pp = act("mimic", "pseudopod")
        self.assertEqual((pp["to_hit"], pp["reach"], pp["natural"], pp["damage"]),
                         (5, 5, {"dice": "1d8", "ability": "str"}, [{"dice": "1d8+3", "type": "bludgeoning"}]))
        self.assertNotIn("on_hit", pp)   # Adhesive in object form is not encoded
        self.assertIn("subjected to its Adhesive trait", pp["description"])
        self.assertIn("object-form state exists", pp["description"])
        self.assertIn("Adhesive is not encoded yet", pp["description"])
        b = act("mimic", "bite")
        self.assertEqual((b["to_hit"], b["natural"], b["damage"]),
                         (5, {"dice": "1d8", "ability": "str"},
                          [{"dice": "1d8+3", "type": "piercing"}, {"dice": "1d8", "type": "acid"}]))
        self.assertEqual([a["id"] for a in m["actions"]], ["pseudopod", "bite"])

        g = load("doppelganger")
        self.assertEqual(g["armor_class"], {"value": 14})   # no armor note; 10 + Dex 4
        self.assertNotIn("natural_armor", g)
        self.assertEqual(g["hit_points"], {"average": 52, "formula": "8d8+16"})
        self.assertEqual(g["speed"], {"walk": 30})
        self.assertEqual(g["abilities"], {"str": 11, "dex": 18, "con": 14, "int": 11, "wis": 12, "cha": 14})
        self.assertEqual(g["skills"], {"deception": 6, "insight": 3})   # Deception is expertise
        self.assertEqual(g["condition_immunities"], ["charmed"])
        self.assertEqual((g["senses"], g["languages"]), ({"darkvision": 60, "passive_perception": 11}, ["Common"]))
        self.assertEqual(g["challenge"], {"rating": "3", "xp": 700})
        gt = traits("doppelganger")
        self.assertEqual(set(gt), {"shapechanger", "ambusher", "surprise_attack", "multiattack"})
        self.assertNotIn("effect", gt["ambusher"])
        self.assertIn("partial, named here and on the ledger row", gt["ambusher"]["description"])
        self.assertIn("Engine limit", gt["ambusher"]["description"])
        self.assertEqual(gt["surprise_attack"]["effect"], {
            "kind": "on_event", "on": "hit", "when": [{"kind": "target_surprised"}],
            "effects": [{"kind": "extra_damage", "damage": [{"dice": "3d6", "type": "same_as_weapon"}]}]})   # bugbear shape
        self.assertEqual(gt["multiattack"]["effect"]["options"], [{"id": "slam_slam", "attacks": ["slam", "slam"]}])
        sl = act("doppelganger", "slam")
        self.assertEqual((sl["to_hit"], sl["reach"], sl["natural"], sl["damage"]),
                         (6, 5, {"dice": "1d6", "ability": "dex"}, [{"dice": "1d6+4", "type": "bludgeoning"}]))
        rt = act("doppelganger", "read_thoughts")
        self.assertEqual(rt["kind"], "special")
        self.assertIn("within 60 feet of it", rt["description"])
        self.assertIn("Descriptive only", rt["description"])
        self.assertEqual([a["id"] for a in g["actions"]], ["slam", "read_thoughts"])
        self.assertIn("unaligned", DEVIATIONS["doppelganger"])   # a6212be alignment; SRD 5.1 p.279 prints neutral

        imp = load("imp")
        self.assertEqual((imp["$schema"], imp["derive"], imp["id"]), ("monster@5", True, "srd51.monster.imp"))
        self.assertEqual((imp["size"], imp["type"], imp["alignment"], imp["hands"]), ("tiny", "fiend", "lawful evil", 0))
        self.assertEqual(imp["tags"], ["devil", "shapechanger"])
        self.assertIs(imp["shapechanger"], True)
        self.assertEqual(imp["armor_class"], {"value": 13})
        self.assertNotIn("natural_armor", imp)
        self.assertEqual(imp["hit_points"], {"average": 10, "formula": "3d4+3"})
        self.assertEqual(imp["speed"], {"walk": 20, "fly": 40})
        self.assertEqual(imp["skills"], {"deception": 4, "insight": 3, "persuasion": 4, "stealth": 5})
        self.assertEqual(imp["damage_resistances"], ["cold"])
        self.assertEqual(imp["challenge"], {"rating": "1", "xp": 200})
        self.assertNotIn("visual", imp)
        self.assertNotIn("presentation", imp)
        self.assertNotIn("keen_senses", json.dumps(imp))
        it = traits("imp")
        self.assertEqual(it["damage_resistances_nonmagical"]["effect"]["resistances"]["nonmagical_not_silvered"],
                         ["bludgeoning", "piercing", "slashing"])
        self.assertEqual(it["devils_sight"]["effect"], {"kind": "devils_sight"})
        self.assertEqual(it["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
        shape = it["shapechanger"]["effect"]
        self.assertEqual(shape["kind"], "shapechanger")
        self.assertNotIn("trait", shape)
        self.assertEqual([f["id"] for f in shape["forms"]], ["rat", "raven", "spider"])
        self.assertEqual(shape["forms"][0]["speed"], {"walk": 20, "fly": 0})
        self.assertEqual(shape["forms"][1]["speed"], {"walk": 20, "fly": 60})
        self.assertEqual(shape["forms"][2]["speed"], {"walk": 20, "fly": 0, "climb": 20})
        self.assertNotIn("familiar", it)
        self.assertIn("nonmagical attacks that aren't silvered", it["damage_resistances_nonmagical"]["description"])
        sting = act("imp", "sting")
        self.assertEqual(sting["name"], "Sting (Bite in Beast Form)")
        self.assertEqual((sting["to_hit"], sting["damage"]), (5, [{"dice": "1d4+3", "type": "piercing"}]))
        self.assertNotIn("attack_bonus", sting)
        self.assertEqual(sting["on_hit"], [{
            "kind": "save_condition", "save": {"ability": "con", "dc": 11},
            "damage": [{"dice": "3d6", "type": "poison"}], "on_success": "half"}])
        self.assertIn("must make on a DC 11", sting["description"])
        inv = act("imp", "invisibility")
        self.assertEqual(inv["kind"], "invisible_passage")
        self.assertEqual(set(inv), {"id", "name", "kind", "description"})
        self.assertIn("until it attacks or until its concentration ends", inv["description"])
        self.assertIn("Equipment invisibility is not per-item", inv["description"])

        quasit = load("quasit")
        self.assertEqual((quasit["$schema"], quasit["id"]), ("monster@5", "srd51.monster.quasit"))
        self.assertEqual(quasit["tags"], ["demon", "shapechanger"])
        self.assertIs(quasit["shapechanger"], True)
        self.assertEqual(quasit["armor_class"], {"value": 13})
        self.assertEqual(quasit["hit_points"], {"average": 7, "formula": "3d4"})
        self.assertEqual(quasit["speed"], {"walk": 40})
        self.assertEqual(quasit["skills"], {"stealth": 5})
        self.assertEqual(quasit["damage_resistances"], ["cold", "fire", "lightning"])
        self.assertNotIn("visual", quasit)
        self.assertNotIn("keen_senses", json.dumps(quasit))
        qt = traits("quasit")
        self.assertEqual(qt["damage_resistances_nonmagical"]["effect"]["resistances"]["nonmagical"],
                         ["bludgeoning", "piercing", "slashing"])
        qshape = qt["shapechanger"]["effect"]
        self.assertEqual([f["id"] for f in qshape["forms"]], ["bat", "centipede", "toad"])
        self.assertEqual(qshape["forms"][0]["speed"], {"walk": 10, "fly": 40})
        self.assertEqual(qshape["forms"][1]["speed"], {"walk": 40, "climb": 40})
        self.assertEqual(qshape["forms"][2]["speed"], {"walk": 40, "swim": 40})
        self.assertNotIn("familiar", qt)
        self.assertIn("nonmagical attacks", qt["damage_resistances_nonmagical"]["description"])
        claw = act("quasit", "claws")
        self.assertEqual(claw["name"], "Claws (Bite in Beast Form)")
        self.assertEqual(claw["to_hit"], 4)
        self.assertEqual(claw["attack_bonus"]["value"], 4)
        self.assertEqual(claw["damage"], [{"dice": "1d4+3", "type": "piercing"}])
        self.assertEqual(claw["on_hit"][0]["save"], {"ability": "con", "dc": 10})
        self.assertEqual(claw["on_hit"][0]["damage"], [{"dice": "2d4", "type": "poison"}])
        self.assertEqual(claw["on_hit"][0]["on_success"], "none")
        self.assertEqual(claw["on_hit"][0]["apply"][0]["condition"], "poisoned")
        scare = act("quasit", "scare")
        self.assertEqual(scare["kind"], "save_effect")
        self.assertEqual(scare["range_ft"], 20)
        self.assertEqual(scare["save"], {"ability": "wis", "dc": 10})
        self.assertIs(scare["repeat_disadvantage_in_sight"], True)
        self.assertEqual(scare["usage"], {"kind": "per_day", "uses": 1})
        self.assertNotIn("magical", scare)
        self.assertIn("within 20 feet", scare["description"])
        self.assertEqual(act("quasit", "invisibility")["kind"], "special")
        self.assertIn("attacks or uses Scare", act("quasit", "invisibility")["description"])
        self.assertIn("does not end when the quasit uses Scare", act("quasit", "invisibility")["description"])

        uni = load("unicorn")
        self.assertEqual((uni["$schema"], uni["derive"], uni["id"]), ("monster@7", True, "srd51.monster.unicorn"))
        self.assertEqual((uni["size"], uni["type"], uni["alignment"]), ("large", "celestial", "lawful good"))
        self.assertEqual(uni["armor_class"], {"value": 12})
        self.assertEqual(uni["hit_points"], {"average": 67, "formula": "9d10+18"})
        self.assertEqual(uni["speed"], {"walk": 50})
        self.assertEqual(uni["proficiency_bonus"], 3)
        self.assertEqual(uni["challenge"], {"rating": "5", "xp": 1800})
        self.assertNotIn("visual", uni)
        self.assertNotIn("keen_senses", json.dumps(uni))
        self.assertNotIn("spellcasting", uni)
        ut = traits("unicorn")
        self.assertNotIn("effect", ut["innate_spellcasting"])
        self.assertIn("requiring no components", ut["innate_spellcasting"]["description"])
        self.assertIn("dispel evil and good", ut["innate_spellcasting"]["description"])
        self.assertIn("5th level", ut["innate_spellcasting"]["description"])
        self.assertIn("stays deferred", ut["innate_spellcasting"]["description"])
        self.assertTrue(ut["charge"]["description"].startswith(
            "If the unicorn moves at least 20 feet straight toward a target"))
        self.assertEqual(ut["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
        self.assertEqual(ut["magic_weapons"]["effect"], {"kind": "magic_weapons"})
        self.assertEqual(ut["multiattack"]["effect"]["options"], [{"id": "hooves_horn", "attacks": ["hooves", "horn"]}])
        self.assertEqual(act("unicorn", "hooves")["damage"], [{"dice": "2d6+4", "type": "bludgeoning"}])
        horn = act("unicorn", "horn")
        self.assertEqual((horn["to_hit"], horn["damage"]), (7, [{"dice": "1d8+4", "type": "piercing"}]))
        self.assertEqual([r["kind"] for r in horn["on_hit"]], ["extra_damage", "save_condition"])
        self.assertEqual(horn["on_hit"][0]["when"], [
            {"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}])
        self.assertNotIn("on_hit", act("unicorn", "hooves"))
        heal = act("unicorn", "healing_touch")
        self.assertEqual(heal["kind"], "healing_touch")
        self.assertEqual(set(heal), {"id", "name", "kind", "description"})
        tele = act("unicorn", "teleport")
        self.assertEqual(tele["kind"], "special")
        self.assertIn("within 5 feet", tele["description"])
        self.assertIn("up to 1 mile", tele["description"])
        self.assertEqual(tele["kind"], "special")
        self.assertEqual(uni["legendary_actions_per_round"], 3)
        self.assertEqual(uni["legendary_actions"], [{
            "id": "hooves", "name": "Hooves",
            "description": "The unicorn makes one attack with its hooves.",
            "use": {"attack": "hooves"}}])

    def test_imp_quasit_unicorn(self):
        # Imp and quasit: Shapechanger is §58 (statistics the same except speed). Not couatl MERGE.
        # Imp Invisibility is invisible_passage. Quasit Invisibility stays description only. Unicorn: Charge is charged_straight on the horn,
        # Healing Touch is §56, legendary Hooves is live. Innate spells, Teleport, Shimmering Shield,
        # and Heal Self stay description only. Dispel Evil and Good is 5th level and stays deferred.

        def traits(idx):
            return {t["id"]: t for t in load(idx)["traits"]}

        def act(idx, aid):
            return {a["id"]: a for a in load(idx)["actions"]}[aid]

        imp = load("imp")
        self.assertEqual((imp["$schema"], imp["derive"], imp["id"]), ("monster@5", True, "srd51.monster.imp"))
        self.assertEqual((imp["size"], imp["type"], imp["alignment"], imp["hands"]), ("tiny", "fiend", "lawful evil", 0))
        self.assertEqual(imp["tags"], ["devil", "shapechanger"])
        self.assertIs(imp["shapechanger"], True)
        self.assertEqual(imp["armor_class"], {"value": 13})
        self.assertNotIn("natural_armor", imp)
        self.assertEqual(imp["hit_points"], {"average": 10, "formula": "3d4+3"})
        self.assertEqual(imp["speed"], {"walk": 20, "fly": 40})
        self.assertEqual(imp["skills"], {"deception": 4, "insight": 3, "persuasion": 4, "stealth": 5})
        self.assertEqual(imp["damage_resistances"], ["cold"])
        self.assertEqual(imp["challenge"], {"rating": "1", "xp": 200})
        self.assertNotIn("visual", imp)
        self.assertNotIn("presentation", imp)
        self.assertNotIn("keen_senses", json.dumps(imp))
        it = traits("imp")
        self.assertEqual(it["damage_resistances_nonmagical"]["effect"]["resistances"]["nonmagical_not_silvered"],
                         ["bludgeoning", "piercing", "slashing"])
        self.assertEqual(it["devils_sight"]["effect"], {"kind": "devils_sight"})
        self.assertEqual(it["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
        shape = it["shapechanger"]["effect"]
        self.assertEqual(shape["kind"], "shapechanger")
        self.assertNotIn("trait", shape)
        self.assertEqual([f["id"] for f in shape["forms"]], ["rat", "raven", "spider"])
        self.assertEqual(shape["forms"][0]["speed"], {"walk": 20, "fly": 0})
        self.assertEqual(shape["forms"][1]["speed"], {"walk": 20, "fly": 60})
        self.assertEqual(shape["forms"][2]["speed"], {"walk": 20, "fly": 0, "climb": 20})
        self.assertNotIn("familiar", it)
        self.assertIn("nonmagical attacks that aren't silvered", it["damage_resistances_nonmagical"]["description"])
        sting = act("imp", "sting")
        self.assertEqual(sting["name"], "Sting (Bite in Beast Form)")
        self.assertEqual((sting["to_hit"], sting["damage"]), (5, [{"dice": "1d4+3", "type": "piercing"}]))
        self.assertNotIn("attack_bonus", sting)
        self.assertEqual(sting["on_hit"], [{
            "kind": "save_condition", "save": {"ability": "con", "dc": 11},
            "damage": [{"dice": "3d6", "type": "poison"}], "on_success": "half"}])
        self.assertIn("must make on a DC 11", sting["description"])
        inv = act("imp", "invisibility")
        self.assertEqual(inv["kind"], "invisible_passage")
        self.assertEqual(set(inv), {"id", "name", "kind", "description"})
        self.assertIn("until it attacks or until its concentration ends", inv["description"])
        self.assertIn("Equipment invisibility is not per-item", inv["description"])

        quasit = load("quasit")
        self.assertEqual((quasit["$schema"], quasit["id"]), ("monster@5", "srd51.monster.quasit"))
        self.assertEqual(quasit["tags"], ["demon", "shapechanger"])
        self.assertIs(quasit["shapechanger"], True)
        self.assertEqual(quasit["armor_class"], {"value": 13})
        self.assertEqual(quasit["hit_points"], {"average": 7, "formula": "3d4"})
        self.assertEqual(quasit["speed"], {"walk": 40})
        self.assertEqual(quasit["skills"], {"stealth": 5})
        self.assertEqual(quasit["damage_resistances"], ["cold", "fire", "lightning"])
        self.assertNotIn("visual", quasit)
        self.assertNotIn("keen_senses", json.dumps(quasit))
        qt = traits("quasit")
        self.assertEqual(qt["damage_resistances_nonmagical"]["effect"]["resistances"]["nonmagical"],
                         ["bludgeoning", "piercing", "slashing"])
        qshape = qt["shapechanger"]["effect"]
        self.assertEqual([f["id"] for f in qshape["forms"]], ["bat", "centipede", "toad"])
        self.assertEqual(qshape["forms"][0]["speed"], {"walk": 10, "fly": 40})
        self.assertEqual(qshape["forms"][1]["speed"], {"walk": 40, "climb": 40})
        self.assertEqual(qshape["forms"][2]["speed"], {"walk": 40, "swim": 40})
        self.assertNotIn("familiar", qt)
        self.assertIn("nonmagical attacks", qt["damage_resistances_nonmagical"]["description"])
        claw = act("quasit", "claws")
        self.assertEqual(claw["name"], "Claws (Bite in Beast Form)")
        self.assertEqual(claw["to_hit"], 4)
        self.assertEqual(claw["attack_bonus"]["value"], 4)
        self.assertEqual(claw["damage"], [{"dice": "1d4+3", "type": "piercing"}])
        self.assertEqual(claw["on_hit"][0]["save"], {"ability": "con", "dc": 10})
        self.assertEqual(claw["on_hit"][0]["damage"], [{"dice": "2d4", "type": "poison"}])
        self.assertEqual(claw["on_hit"][0]["on_success"], "none")
        self.assertEqual(claw["on_hit"][0]["apply"][0]["condition"], "poisoned")
        scare = act("quasit", "scare")
        self.assertEqual(scare["kind"], "save_effect")
        self.assertEqual(scare["range_ft"], 20)
        self.assertEqual(scare["save"], {"ability": "wis", "dc": 10})
        self.assertIs(scare["repeat_disadvantage_in_sight"], True)
        self.assertEqual(scare["usage"], {"kind": "per_day", "uses": 1})
        self.assertNotIn("magical", scare)
        self.assertIn("within 20 feet", scare["description"])
        self.assertEqual(act("quasit", "invisibility")["kind"], "special")
        self.assertIn("attacks or uses Scare", act("quasit", "invisibility")["description"])
        self.assertIn("does not end when the quasit uses Scare", act("quasit", "invisibility")["description"])

        uni = load("unicorn")
        self.assertEqual((uni["$schema"], uni["derive"], uni["id"]), ("monster@7", True, "srd51.monster.unicorn"))
        self.assertEqual((uni["size"], uni["type"], uni["alignment"]), ("large", "celestial", "lawful good"))
        self.assertEqual(uni["armor_class"], {"value": 12})
        self.assertEqual(uni["hit_points"], {"average": 67, "formula": "9d10+18"})
        self.assertEqual(uni["speed"], {"walk": 50})
        self.assertEqual(uni["proficiency_bonus"], 3)
        self.assertEqual(uni["challenge"], {"rating": "5", "xp": 1800})
        self.assertNotIn("visual", uni)
        self.assertNotIn("keen_senses", json.dumps(uni))
        self.assertNotIn("spellcasting", uni)
        ut = traits("unicorn")
        self.assertNotIn("effect", ut["innate_spellcasting"])
        self.assertIn("requiring no components", ut["innate_spellcasting"]["description"])
        self.assertIn("dispel evil and good", ut["innate_spellcasting"]["description"])
        self.assertIn("5th level", ut["innate_spellcasting"]["description"])
        self.assertIn("stays deferred", ut["innate_spellcasting"]["description"])
        self.assertTrue(ut["charge"]["description"].startswith(
            "If the unicorn moves at least 20 feet straight toward a target"))
        self.assertEqual(ut["magic_resistance"]["effect"], {"kind": "save_advantage", "magical": True})
        self.assertEqual(ut["magic_weapons"]["effect"], {"kind": "magic_weapons"})
        self.assertEqual(ut["multiattack"]["effect"]["options"], [{"id": "hooves_horn", "attacks": ["hooves", "horn"]}])
        self.assertEqual(act("unicorn", "hooves")["damage"], [{"dice": "2d6+4", "type": "bludgeoning"}])
        horn = act("unicorn", "horn")
        self.assertEqual((horn["to_hit"], horn["damage"]), (7, [{"dice": "1d8+4", "type": "piercing"}]))
        self.assertEqual([r["kind"] for r in horn["on_hit"]], ["extra_damage", "save_condition"])
        self.assertEqual(horn["on_hit"][0]["when"], [
            {"kind": "moved_at_least_ft", "ft": 20}, {"kind": "charged_straight", "ft": 20}])
        self.assertNotIn("on_hit", act("unicorn", "hooves"))
        heal = act("unicorn", "healing_touch")
        self.assertEqual(heal["kind"], "healing_touch")
        self.assertEqual(set(heal), {"id", "name", "kind", "description"})
        tele = act("unicorn", "teleport")
        self.assertEqual(tele["kind"], "special")
        self.assertIn("within 5 feet", tele["description"])
        self.assertIn("up to 1 mile", tele["description"])
        self.assertEqual(tele["kind"], "special")
        self.assertEqual(uni["legendary_actions_per_round"], 3)
        self.assertEqual(uni["legendary_actions"], [{
            "id": "hooves", "name": "Hooves",
            "description": "The unicorn makes one attack with its hooves.",
            "use": {"attack": "hooves"}}])

    def test_authored_and_deferred_split(self):
        have = sorted(p.stem for p in (PACK / "monsters").glob("*.json"))
        self.assertEqual((len(AUTHORED), len(DEFERRED)), (301, 1))
        self.assertEqual(have, sorted([i.replace("-", "_") for i in AUTHORED] + ["goblin"]))
        for idx in DEFERRED:
            self.assertFalse((PACK / "monsters" / f"{idx.replace('-', '_')}.json").exists(), idx)
        doc = (ROOT / "docs/SRD_MONSTERS_DEFERRED.md").read_text(encoding="utf-8")
        for idx in DEFERRED:
            self.assertIn("srd51.monster." + idx.replace("-", "_"), doc)
        man = json.loads((PACK / "manifest.json").read_text(encoding="utf-8"))
        for p in have:
            self.assertIn(f"monsters/{p}.json", man["contents"])
        self.assertEqual(man["api_level"], 2)

    def test_goblin_untouched(self):
        g = json.loads((PACK / "monsters/goblin.json").read_text(encoding="utf-8"))
        self.assertEqual((g["$schema"], g["id"]), ("monster@3", "srd51.monster.goblin"))


# C-CHG (CONTENT_CONVENTIONS §74) plus the nine C-PG adoptions (Pounce / Trampling Charge).
CHARGE_STRAIGHT_ROWS = {"boar": 20, "goat": 20, "giant_goat": 20, "giant_sea_horse": 20, "giant_boar": 20, "rhinoceros": 20,
                        "elk": 20, "giant_elk": 20, "centaur": 30, "minotaur_skeleton": 10, "minotaur": 10,
                        "panther": 20, "lion": 20, "tiger": 20, "saber_toothed_tiger": 20, "warhorse": 20,
                        "elephant": 20, "triceratops": 20, "mammoth": 20, "gorgon": 20, "unicorn": 20}


def _when_lists(o):
    if isinstance(o, dict):
        for k, v in o.items():
            if k == "when" and isinstance(v, list):
                yield v
            else:
                yield from _when_lists(v)
    elif isinstance(o, list):
        for v in o:
            yield from _when_lists(v)


class ChargeStraight(unittest.TestCase):
    """C-CHG test 27: the charged_straight lint over every monster document, and its common@2 schema arms."""

    def test_lint_ft_equals_moved_at_least_ft(self):
        seen = {}
        for f in sorted((PACK / "monsters").glob("*.json")):
            doc = json.loads(f.read_text(encoding="utf-8"))
            for when in _when_lists(doc):
                cs = [p for p in when if isinstance(p, dict) and p.get("kind") == "charged_straight"]
                if not cs:
                    continue
                moved = [p for p in when if isinstance(p, dict) and p.get("kind") == "moved_at_least_ft"]
                self.assertEqual(len(cs), 1, f.stem)
                self.assertEqual(len(moved), 1, f"{f.stem}: charged_straight without moved_at_least_ft in the same when")
                self.assertEqual(set(cs[0]), {"kind", "ft"}, f.stem)
                self.assertEqual(cs[0]["ft"], moved[0]["ft"], f"{f.stem}: charged_straight.ft != moved_at_least_ft.ft")
                seen.setdefault(f.stem, set()).add(cs[0]["ft"])
        self.assertEqual(seen, {k: {v} for k, v in CHARGE_STRAIGHT_ROWS.items()})
        # Wereboar and weretiger stay on moved_at_least_ft alone (hold lifted 2026-12-23; waits on Rules lycanthropy/vampire work). Unicorn Charge is charged_straight 20 on the horn.
        for idx in ("wereboar", "weretiger"):
            self.assertNotIn("charged_straight", (PACK / "monsters" / f"{idx}.json").read_text(encoding="utf-8"), idx)
        # Elk and giant elk: both ram riders carry it. Hooves is the prone gate and does not charge.
        for idx in ("elk", "giant_elk"):
            acts = {a["id"]: a for a in json.loads((PACK / "monsters" / f"{idx}.json").read_text(encoding="utf-8"))["actions"]}
            self.assertEqual([[p["kind"] for p in r["when"]] for r in acts["ram"]["on_hit"]],
                             [["moved_at_least_ft", "charged_straight"]] * 2)
            self.assertNotIn("charged_straight", json.dumps(acts["hooves"]))
            self.assertEqual(acts["hooves"]["target_requires_any"], ["prone"])
        # C-PG: each bonus rider's when equals the sibling prone rider's when, carries if_target_prone, and names an attack.
        for idx in ("panther", "lion", "tiger", "saber_toothed_tiger", "elephant", "triceratops", "mammoth", "gorgon"):
            doc = json.loads((PACK / "monsters" / f"{idx}.json").read_text(encoding="utf-8"))
            ids = {a["id"] for a in doc["actions"]}
            for a in doc["actions"]:
                riders = a.get("on_hit") or []
                bonus = [r for r in riders if r.get("kind") == "bonus_attack"]
                if not bonus:
                    continue
                prone = [r for r in riders if r.get("kind") == "save_condition"]
                self.assertEqual(len(bonus), 1, idx)
                self.assertEqual(len(prone), 1, idx)
                self.assertEqual(bonus[0]["when"], prone[0]["when"])
                self.assertIs(bonus[0]["if_target_prone"], True)
                self.assertIn(bonus[0]["attack_id"], ids)
        horse = json.loads((PACK / "monsters" / "warhorse.json").read_text(encoding="utf-8"))
        eff = {t["id"]: t for t in horse["traits"]}["trampling_charge"]["effect"]
        bonus = [r for r in eff["effects"] if r.get("kind") == "bonus_attack"]
        prone = [r for r in eff["effects"] if r.get("kind") == "save_condition"]
        self.assertEqual(len(bonus), 1)
        self.assertEqual(len(prone), 1)
        self.assertIs(bonus[0]["if_target_prone"], True)
        self.assertEqual(bonus[0]["attack_id"], "hooves")
        self.assertIn("hooves", {a["id"] for a in horse["actions"]})
        self.assertTrue(any(p.get("kind") == "charged_straight" and p.get("ft") == 20 for p in eff["when"]))

    def _validator(self, ref):
        import sys
        sys.path.insert(0, str(Path(__file__).parent))
        import v4_helpers as h
        from jsonschema import Draft202012Validator
        reg, _ = h.registry()
        return Draft202012Validator({"$ref": "https://isoforge.dev/schemas/common/v2.schema.json#/$defs/" + ref}, registry=reg)

    def test_predicate_arm(self):
        v = self._validator("predicate")
        self.assertTrue(v.is_valid({"kind": "charged_straight", "ft": 20}))
        self.assertTrue(v.is_valid({"kind": "moved_at_least_ft", "ft": 20}))   # test 28: the sibling is unchanged
        for bad in ({"kind": "charged_straight"}, {"kind": "charged_straight", "ft": 7}, {"kind": "charged_straight", "ft": 0},
                    {"kind": "charged_straight", "ft": 20, "target": "any"}, {"kind": "charged_straight", "ft": 20, "is": "melee"}):
            self.assertFalse(v.is_valid(bad), bad)

    def test_forced_move_rider_arm(self):
        v = self._validator("rider")
        save = {"ability": "str", "dc": 14}
        mino = {"kind": "forced_move", "save": save, "mode": "push", "feet": 10, "up_to": True, "then_prone": True,
                "when": [{"kind": "moved_at_least_ft", "ft": 10}, {"kind": "charged_straight", "ft": 10}]}
        self.assertTrue(v.is_valid(mino))
        self.assertTrue(v.is_valid({"kind": "forced_move", "save": save, "mode": "push", "feet": 15}))   # Open Hand (test 29)
        self.assertTrue(v.is_valid({"kind": "forced_move", "mode": "push", "feet": 10, "up_to": True}))
        self.assertTrue(v.is_valid({"kind": "forced_move", "mode": "push", "feet": 10, "then_prone": False}))
        no_save = {k: x for k, x in mino.items() if k != "save"}
        self.assertFalse(v.is_valid(no_save))   # then_prone needs a save
        self.assertFalse(v.is_valid({**mino, "apply": [{"condition": "prone"}]}))   # v0.2's apply[] is not a key
        self.assertFalse(v.is_valid({**mino, "then_prone": 1}))
        self.assertFalse(v.is_valid({**mino, "up_to": "yes"}))


if __name__ == "__main__":
    unittest.main()
