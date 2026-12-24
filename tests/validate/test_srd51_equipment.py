#!/usr/bin/env python3
"""srd51.core weapons / armor / shields against an independent data table (ctest: content_validate_equipment).

The tables below were generated once from 5e-bits/5e-database @ a6212be and cross-checked row by row against
the SRD weapon/armor tables (srd_content_inventory.md section 2); the pack files must keep matching them.
Units: cost in copper pieces, weight in ounces (SRD pounds x 16). Reach weapons are 10 ft; a thrown melee
weapon keeps reach 5 and gains range [thrown normal, long]; a pure ranged weapon has range and no reach;
Blowgun is flat 1 piercing; Net has no damage and 'special'.
"""
from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PACK = ROOT / "content/packs/srd51.core"
ITEMS = PACK / "items"

# (local_id, weapon_class, reach, range, damage "dice type" | None, versatile "dice type" | None, properties, cost_cp, weight_oz)
WEAPONS = [
    ('battleaxe', 'martial', 5, None, '1d8 slashing', '1d10 slashing', ('versatile',), 1000, 64),
    ('blowgun', 'martial', None, (25, 100), '1 piercing', None, ('ammunition', 'loading'), 1000, 16),
    ('club', 'simple', 5, None, '1d4 bludgeoning', None, ('light',), 10, 32),
    ('crossbow_hand', 'martial', None, (30, 120), '1d6 piercing', None, ('ammunition', 'light', 'loading'), 7500, 48),
    ('crossbow_heavy', 'martial', None, (100, 400), '1d10 piercing', None, ('ammunition', 'heavy', 'loading', 'two_handed'), 5000, 288),
    ('crossbow_light', 'simple', None, (80, 320), '1d8 piercing', None, ('ammunition', 'loading', 'two_handed'), 2500, 80),
    ('dagger', 'simple', 5, (20, 60), '1d4 piercing', None, ('finesse', 'light', 'thrown'), 200, 16),
    ('dart', 'simple', None, (20, 60), '1d4 piercing', None, ('finesse', 'thrown'), 5, 4),
    ('flail', 'martial', 5, None, '1d8 bludgeoning', None, (), 1000, 32),
    ('glaive', 'martial', 10, None, '1d10 slashing', None, ('heavy', 'reach', 'two_handed'), 2000, 96),
    ('greataxe', 'martial', 5, None, '1d12 slashing', None, ('heavy', 'two_handed'), 3000, 112),
    ('greatclub', 'simple', 5, None, '1d8 bludgeoning', None, ('two_handed',), 20, 160),
    ('greatsword', 'martial', 5, None, '2d6 slashing', None, ('heavy', 'two_handed'), 5000, 96),
    ('halberd', 'martial', 10, None, '1d10 slashing', None, ('heavy', 'reach', 'two_handed'), 2000, 96),
    ('handaxe', 'simple', 5, (20, 60), '1d6 slashing', None, ('light', 'thrown'), 500, 32),
    ('javelin', 'simple', 5, (30, 120), '1d6 piercing', None, ('thrown',), 50, 32),
    ('lance', 'martial', 10, None, '1d12 piercing', None, ('lance', 'reach', 'special'), 1000, 96),
    ('light_hammer', 'simple', 5, (20, 60), '1d4 bludgeoning', None, ('light', 'thrown'), 200, 32),
    ('longbow', 'martial', None, (150, 600), '1d8 piercing', None, ('ammunition', 'heavy', 'two_handed'), 5000, 32),
    ('longsword', 'martial', 5, None, '1d8 slashing', '1d10 slashing', ('versatile',), 1500, 48),
    ('mace', 'simple', 5, None, '1d6 bludgeoning', None, (), 500, 64),
    ('maul', 'martial', 5, None, '2d6 bludgeoning', None, ('heavy', 'two_handed'), 1000, 160),
    ('morningstar', 'martial', 5, None, '1d8 piercing', None, (), 1500, 64),
    ('net', 'martial', None, (5, 15), None, None, ('special', 'thrown'), 100, 48),
    ('pike', 'martial', 10, None, '1d10 piercing', None, ('heavy', 'reach', 'two_handed'), 500, 288),
    ('quarterstaff', 'simple', 5, None, '1d6 bludgeoning', '1d8 bludgeoning', ('versatile',), 20, 64),
    ('rapier', 'martial', 5, None, '1d8 piercing', None, ('finesse',), 2500, 32),
    ('scimitar', 'martial', 5, None, '1d6 slashing', None, ('finesse', 'light'), 2500, 48),
    ('shortbow', 'simple', None, (80, 320), '1d6 piercing', None, ('ammunition', 'two_handed'), 2500, 32),
    ('shortsword', 'martial', 5, None, '1d6 piercing', None, ('finesse', 'light'), 1000, 32),
    ('sickle', 'simple', 5, None, '1d4 slashing', None, ('light',), 100, 32),
    ('sling', 'simple', None, (30, 120), '1d4 bludgeoning', None, ('ammunition',), 10, 0),
    ('spear', 'simple', 5, (20, 60), '1d6 piercing', '1d8 piercing', ('thrown', 'versatile'), 100, 48),
    ('trident', 'martial', 5, (20, 60), '1d6 piercing', '1d8 piercing', ('thrown', 'versatile'), 500, 64),
    ('war_pick', 'martial', 5, None, '1d8 piercing', None, (), 500, 32),
    ('warhammer', 'martial', 5, None, '1d8 bludgeoning', '1d10 bludgeoning', ('versatile',), 1500, 32),
    ('whip', 'martial', 10, None, '1d4 slashing', None, ('finesse', 'reach'), 200, 48),
]
# item material (Heat Metal, CONTENT_CONVENTIONS section 22). A weapon with a metal head or blade is manufactured
# metal, so the spear and the javelin are metal, with the pike, halberd, glaive, lance and the crossbows. All-wood or
# non-metal gear stays non-metal: club, greatclub, quarterstaff, shortbow, longbow, sling, blowgun, a dart only when it
# is all wood (this dart is metal), whip (leather), net (rope), and padded / leather / studded leather / hide armor.
# The generic SRD shield is metal (the SRD allows wood or metal; metal is the authoring default). Absent is not a
# value here: every srd51 weapon, armor and shield sets one.
MATERIAL = {
    'battleaxe': 'metal', 'blowgun': 'wood', 'club': 'wood', 'crossbow_hand': 'metal', 'crossbow_heavy': 'metal',
    'crossbow_light': 'metal', 'dagger': 'metal', 'dart': 'metal', 'flail': 'metal', 'glaive': 'metal',
    'greataxe': 'metal', 'greatclub': 'wood', 'greatsword': 'metal', 'halberd': 'metal', 'handaxe': 'metal',
    'javelin': 'metal', 'lance': 'metal', 'light_hammer': 'metal', 'longbow': 'wood', 'longsword': 'metal',
    'mace': 'metal', 'maul': 'metal', 'morningstar': 'metal', 'net': 'rope', 'pike': 'metal',
    'quarterstaff': 'wood', 'rapier': 'metal', 'scimitar': 'metal', 'shortbow': 'wood', 'shortsword': 'metal',
    'sickle': 'metal', 'sling': 'leather', 'spear': 'metal', 'trident': 'metal', 'war_pick': 'metal',
    'warhammer': 'metal', 'whip': 'leather',
    'breastplate': 'metal', 'chain_mail': 'metal', 'chain_shirt': 'metal', 'half_plate_armor': 'metal',
    'hide_armor': 'hide', 'leather_armor': 'leather', 'padded_armor': 'cloth', 'plate_armor': 'metal',
    'ring_mail': 'metal', 'scale_mail': 'metal', 'shield': 'metal', 'splint_armor': 'metal',
    'studded_leather_armor': 'leather',
}
# (local_id, armor_category | 'shield', base_ac (shield: ac_bonus), dex_bonus, dex_cap, str_min, stealth_disadvantage, cost_cp, weight_oz)
ARMOR = [
    ('breastplate', 'medium', 14, True, 2, 0, False, 40000, 320),
    ('chain_mail', 'heavy', 16, False, None, 13, True, 7500, 880),
    ('chain_shirt', 'medium', 13, True, 2, 0, False, 5000, 320),
    ('half_plate_armor', 'medium', 15, True, 2, 0, True, 75000, 640),
    ('hide_armor', 'medium', 12, True, 2, 0, False, 1000, 192),
    ('leather_armor', 'light', 11, True, None, 0, False, 1000, 160),
    ('padded_armor', 'light', 11, True, None, 0, True, 500, 128),
    ('plate_armor', 'heavy', 18, False, None, 15, True, 150000, 1040),
    ('ring_mail', 'heavy', 14, False, None, 0, True, 3000, 640),
    ('scale_mail', 'medium', 14, True, 2, 0, True, 5000, 720),
    ('shield', 'shield', 2, None, None, 0, False, 1000, 96),
    ('splint_armor', 'heavy', 17, False, None, 15, True, 20000, 960),
    ('studded_leather_armor', 'light', 12, True, None, 0, False, 4500, 208),
]

# (local_id, category, description must mention): valuables (item@1 category 'valuable'). The SRD equipment list at a6212be has
# no gems (no 'Diamond' in 5e-SRD-Equipment.json: categories weapon, armor, adventuring-gear, tools, mounts-and-vehicles), so
# the diamond is based on the SRD spell material text (Revivify, Raise Dead, ...) and carries no cost_cp / weight_oz: each
# character@4 equipment[] entry gives its own value_gp (docs/CONTENT_CONVENTIONS.md section 7).
VALUABLES = [
    ('diamond', 'valuable', 'Revivify'),
]

# Ammunition weapons are item@2 with ammo_kind (EQUIPMENT 2.5); ammunition is item@2 'ammunition', one document per piece.
# 5e-database a6212be sells by the bundle: arrows / bolts 1 gp per 20 (5 cp each), needles 1 gp per 50 (2 cp each), sling
# bullets 4 cp per 20 (0.2 cp: no integer cost_cp). No per-piece weight is a whole number of ounces, so weight_oz is omitted.
AMMO_KIND = {'blowgun': 'needle', 'crossbow_hand': 'bolt', 'crossbow_heavy': 'bolt', 'crossbow_light': 'bolt',
             'longbow': 'arrow', 'shortbow': 'arrow', 'sling': 'sling_bullet'}
AMMUNITION = [('arrow', 'arrow', 5), ('crossbow_bolt', 'bolt', 5), ('sling_bullet', 'sling_bullet', None), ('blowgun_needle', 'needle', 2)]

# SRD 5.1 ammunition containers (5e-database a6212be, adventuring gear; the SRD has no blowgun needle case: the Pouch holds
# "20 sling bullets or 50 blowgun needles"): (local_id, cost_cp, weight_oz, holds [(ammo_kind, capacity)], SRD sentence)
CONTAINERS = [
    ('quiver', 100, 16, [('arrow', 20)], "A quiver can hold up to 20 arrows."),
    ('case_crossbow_bolt', 100, 16, [('bolt', 20)], "This wooden case can hold up to twenty crossbow bolts."),
    ('pouch', 50, 16, [('sling_bullet', 20), ('needle', 50)], "A cloth or leather pouch can hold up to 20 sling bullets or 50 blowgun needles"),
]

# item@2 light gear (docs/proposals/EQUIPMENT.md 6.2), from 5e-database a6212be 5e-SRD-Equipment.json (adventuring-gear):
# (local_id, cost_cp, weight_oz, hands, light (bright_ft, dim_ft, shape, duration_rounds, fuel, states) | None, torch_attack)
# 1 hour = 600 rounds, 6 hours per flask = 3600. Descriptions are the SRD text verbatim (paragraphs joined by a blank line).
# Inert until equipment produces light (#244): the sim does not load item documents.
OIL = "srd51.item.oil_flask"
LIGHT_GEAR = [
    ('torch', 1, 16, 1, (20, 20, 'radius', 600, None, []), [{"flat": 1, "type": "fire"}]),
    ('candle', 1, 0, 1, (5, 5, 'radius', 600, None, []), None),
    ('lamp', 50, 16, 1, (15, 30, 'radius', 3600, OIL, []), None),
    ('lantern_hooded', 500, 32, 1, (30, 30, 'radius', 3600, OIL, [{"id": "hooded", "bright_ft": 0, "dim_ft": 5, "toggle": "action"}]), None),
    ('lantern_bullseye', 1000, 32, 1, (60, 60, 'cone', 3600, OIL, []), None),
    ('oil_flask', 10, 16, None, None, None),
    ('tinderbox', 50, 16, None, None, None),
]
SRD_DESC = {   # exact SRD wording the descriptions must contain
    'torch': "A torch burns for 1 hour, providing bright light in a 20-foot radius and dim light for an additional 20 feet.",
    'candle': "For 1 hour, a candle sheds bright light in a 5-foot radius and dim light for an additional 5 feet.",
    'lamp': "Once lit, it burns for 6 hours on a flask (1 pint) of oil.",
    'lantern_hooded': "As an action, you can lower the hood, reducing the light to dim light in a 5-foot radius.",
    'lantern_bullseye': "A bullseye lantern casts bright light in a 60-foot cone and dim light for an additional 60 feet.",
    'oil_flask': "Oil usually comes in a clay flask that holds 1 pint.",
    'tinderbox': "Using it to light a torch--or anything else with abundant, exposed fuel--takes an action.",
}


# SRD 5.1 utility adventuring gear (5e-database a6212be, standard-gear), item@2 'gear' with passive data only:
# (local_id, cost_cp, weight_oz, SRD sentence the description must contain | None when the SRD has no description).
# No mechanics: rope / chain hit points and burst DCs, crowbar advantage and manacle escape DCs are description text only.
UTILITY_GEAR = [
    ('backpack', 200, 80, None),
    ('bedroll', 100, 112, None),
    ('rope_hempen_50_feet', 100, 160, "has 2 hit points and can be burst with a DC 17 Strength check."),
    ('rope_silk_50_feet', 1000, 80, "has 2 hit points and can be burst with a DC 17 Strength check."),
    ('waterskin', 20, 80, None),
    ('rations_1_day', 50, 32, "Rations consist of dry foods suitable for extended travel"),
    ('crowbar', 200, 80, "Using a crowbar grants advantage to Strength checks"),
    ('pole_10_foot', 5, 112, None),
    ('piton', 5, 4, None),
    ('hammer', 100, 48, None),
    ('healers_kit', 500, 48, "As an action, you can expend one use of the kit to stabilize a creature that has 0 hit points"),
    ('grappling_hook', 200, 64, None),
    ('mirror_steel', 500, 8, None),
    ('chain_10_feet', 500, 160, "A chain has 10 hit points."),
    ('manacles', 200, 96, "Escaping the manacles requires a successful DC 20 Dexterity check."),
]

# SRD 5.1 spellcasting foci, component pouch and spellbook (5e-database a6212be: arcane-foci, druidic-foci, holy-symbols,
# standard-gear), item@2 'gear', passive data only: (local_id, cost_cp, weight_oz, SRD sentence the description must contain).
# The SRD prices each focus form separately, so each is its own item, id prefixed by its focus family. The item@2 schema has no
# focus marker yet, so nothing here is a rules5e ItemKind::Focus (deferred); characters keep their descriptive strings.
FOCI = [
    ('component_pouch', 2500, 32, "A component pouch is a small, watertight leather belt pouch"),
    ('spellbook', 5000, 48, "a spellbook is a leather-bound tome with 100 blank vellum pages"),
    ('arcane_focus_crystal', 1000, 16, "An arcane focus is a special item"),
    ('arcane_focus_orb', 2000, 48, "An arcane focus is a special item"),
    ('arcane_focus_rod', 1000, 32, "An arcane focus is a special item"),
    ('arcane_focus_staff', 500, 64, "An arcane focus is a special item"),
    ('arcane_focus_wand', 1000, 16, "An arcane focus is a special item"),
    ('druidic_focus_sprig_of_mistletoe', 100, 0, "A druid can use such an object as a spellcasting focus."),
    ('druidic_focus_totem', 100, 0, "A druid can use such an object as a spellcasting focus."),
    ('druidic_focus_wooden_staff', 500, 64, "A druid can use such an object as a spellcasting focus."),
    ('druidic_focus_yew_wand', 1000, 16, "A druid can use such an object as a spellcasting focus."),
    ('holy_symbol_amulet', 500, 16, "the caster must hold it in hand, wear it visibly, or bear it on a shield."),
    ('holy_symbol_emblem', 500, 0, "the caster must hold it in hand, wear it visibly, or bear it on a shield."),
    ('holy_symbol_reliquary', 500, 32, "the caster must hold it in hand, wear it visibly, or bear it on a shield."),
]

FOCUS_FAMILY = {f[0]: f[0].split("_")[0] if f[0].startswith(("arcane_", "druidic_")) else "holy"
                for f in FOCI if f[0].startswith(("arcane_focus_", "druidic_focus_", "holy_symbol_"))}


# SRD 5.1 tools (5e-database a6212be, equipment_category 'tools'), item@2 'gear' with tool_kind = the SRD tool_category
# (docs/CONTENT_CONVENTIONS.md section 20; inert, no tool-proficiency checks): (local_id, tool_kind, cost_cp, weight_oz).
# SRD 5.1 has no disguise, forgery, herbalism or poisoner's kit (not in 5e-database's SRD equipment): none is authored.
TOOL_KINDS = ("artisans_tools", "gaming_set", "musical_instrument", "other_tools")
TOOLS = [
    ('alchemists_supplies', 'artisans_tools', 5000, 128),
    ('brewers_supplies', 'artisans_tools', 2000, 144),
    ('calligraphers_supplies', 'artisans_tools', 1000, 80),
    ('carpenters_tools', 'artisans_tools', 800, 96),
    ('cartographers_tools', 'artisans_tools', 1500, 96),
    ('cobblers_tools', 'artisans_tools', 500, 80),
    ('cooks_utensils', 'artisans_tools', 100, 128),
    ('glassblowers_tools', 'artisans_tools', 3000, 80),
    ('jewelers_tools', 'artisans_tools', 2500, 32),
    ('leatherworkers_tools', 'artisans_tools', 500, 80),
    ('masons_tools', 'artisans_tools', 1000, 128),
    ('painters_supplies', 'artisans_tools', 1000, 80),
    ('potters_tools', 'artisans_tools', 1000, 48),
    ('smiths_tools', 'artisans_tools', 2000, 128),
    ('tinkers_tools', 'artisans_tools', 5000, 160),
    ('weavers_tools', 'artisans_tools', 100, 80),
    ('woodcarvers_tools', 'artisans_tools', 100, 80),
    ('dice_set', 'gaming_set', 10, None),
    ('playing_card_set', 'gaming_set', 50, None),
    ('bagpipes', 'musical_instrument', 3000, 96),
    ('drum', 'musical_instrument', 600, 48),
    ('dulcimer', 'musical_instrument', 2500, 160),
    ('flute', 'musical_instrument', 200, 16),
    ('lute', 'musical_instrument', 3500, 32),
    ('lyre', 'musical_instrument', 3000, 32),
    ('horn', 'musical_instrument', 300, 32),
    ('pan_flute', 'musical_instrument', 1200, 32),
    ('shawm', 'musical_instrument', 200, 16),
    ('viol', 'musical_instrument', 3000, 16),
    ('navigators_tools', 'other_tools', 2500, 32),
    ('thieves_tools', 'other_tools', 2500, 16),
]
TOOL_SENTENCE = {
    'artisans_tools': "Proficiency with a set of artisan's tools lets you add your proficiency bonus",
    'gaming_set': "This item encompasses a wide range of game pieces",
    'musical_instrument': "If you have proficiency with a given musical instrument",
    'other_tools': "your proficiency bonus to any ability check",
}

# Phase 0.6 mundane gear backfill (docs/SRD_EQUIPMENT_DEFERRED.md): SRD 5.1 Adventuring Gear table rows, Tools-table kits and Equipment Packs
# that the earlier sections above do not cover, item@2 'gear' with passive data only. Values are the printed SRD 5.1 cost and weight
# (not the 5e-database mirror: it prices Caltrops at 5 cp and lists one iron spike), converted below: gp x100 / sp x10 / cp x1 for cost_cp,
# lb x16 for weight_oz; a printed weight of '—' (and every Equipment Pack) has no weight_oz key.
# (local_id, printed name, printed cost, printed weight, first SRD description sentence the description must contain | None).
GEAR_BACKFILL = [
    ("abacus", "Abacus", "2 gp", "2 lb.", None),
    ("acid_vial", "Acid (vial)", "25 gp", "1 lb.", "As an action, you can splash the contents of this vial onto a creature within 5 feet of you or throw the vial up to 20 feet, shattering it on impact."),
    ("alchemists_fire_flask", "Alchemist's fire (flask)", "50 gp", "1 lb.", "This sticky, adhesive fluid ignites when exposed to air."),
    ("antitoxin_vial", "Antitoxin (vial)", "50 gp", "—", "A creature that drinks this vial of liquid gains advantage on saving throws against poison for 1 hour."),
    ("ball_bearings_bag_of_1000", "Ball bearings (bag of 1,000)", "1 gp", "2 lb.", "As an action, you can spill these tiny metal balls from their pouch to cover a level, square area that is 10 feet on a side."),
    ("barrel", "Barrel", "2 gp", "70 lb.", None),
    ("basket", "Basket", "4 sp", "2 lb.", None),
    ("bell", "Bell", "1 gp", "—", None),
    ("blanket", "Blanket", "5 sp", "3 lb.", None),
    ("block_and_tackle", "Block and tackle", "1 gp", "5 lb.", "A set of pulleys with a cable threaded through them and a hook to attach to objects, a block and tackle allows you to hoist up to four times the weight you can normally lift."),
    ("book", "Book", "25 gp", "5 lb.", "A book might contain poetry, historical accounts, information pertaining to a particular field of lore, diagrams and notes on gnomish contraptions, or just about anything else that can be represented using text or pictures."),
    ("bottle_glass", "Bottle, glass", "2 gp", "2 lb.", None),
    ("bucket", "Bucket", "5 cp", "2 lb.", None),
    ("caltrops_bag_of_20", "Caltrops (bag of 20)", "1 gp", "2 lb.", "As an action, you can spread a bag of caltrops to cover a square area that is 5 feet on a side."),
    ("case_map_or_scroll", "Case, map or scroll", "1 gp", "1 lb.", "This cylindrical leather case can hold up to ten rolled-up sheets of paper or five rolled-up sheets of parchment."),
    ("chalk_1_piece", "Chalk (1 piece)", "1 cp", "—", None),
    ("chest", "Chest", "5 gp", "25 lb.", None),
    ("climbers_kit", "Climber's kit", "25 gp", "12 lb.", "A climber's kit includes special pitons, boot tips, gloves, and a harness."),
    ("clothes_common", "Clothes, common", "5 sp", "3 lb.", None),
    ("clothes_costume", "Clothes, costume", "5 gp", "4 lb.", None),
    ("clothes_fine", "Clothes, fine", "15 gp", "6 lb.", None),
    ("clothes_travelers", "Clothes, traveler's", "2 gp", "4 lb.", None),
    ("fishing_tackle", "Fishing tackle", "1 gp", "4 lb.", "This kit includes a wooden rod, silken line, corkwood bobbers, steel hooks, lead sinkers, velvet lures, and narrow netting."),
    ("flask_or_tankard", "Flask or tankard", "2 cp", "1 lb.", None),
    ("hammer_sledge", "Hammer, sledge", "2 gp", "10 lb.", None),
    ("holy_water_flask", "Holy water (flask)", "25 gp", "1 lb.", "As an action, you can splash the contents of this flask onto a creature within 5 feet of you or throw it up to 20 feet, shattering it on impact."),
    ("hourglass", "Hourglass", "25 gp", "1 lb.", None),
    ("hunting_trap", "Hunting trap", "5 gp", "25 lb.", "When you use your action to set it, this trap forms a saw-toothed steel ring that snaps shut when a creature steps on a pressure plate in the center."),
    ("ink_1_ounce_bottle", "Ink (1 ounce bottle)", "10 gp", "—", None),
    ("ink_pen", "Ink pen", "2 cp", "—", None),
    ("jug_or_pitcher", "Jug or pitcher", "2 cp", "4 lb.", None),
    ("ladder_10_foot", "Ladder (10-foot)", "1 sp", "25 lb.", None),
    ("lock", "Lock", "10 gp", "1 lb.", "A key is provided with the lock."),
    ("magnifying_glass", "Magnifying glass", "100 gp", "—", "This lens allows a closer look at small objects."),
    ("mess_kit", "Mess kit", "2 sp", "1 lb.", "This tin box contains a cup and simple cutlery."),
    ("paper_one_sheet", "Paper (one sheet)", "2 sp", "—", None),
    ("parchment_one_sheet", "Parchment (one sheet)", "1 sp", "—", None),
    ("perfume_vial", "Perfume (vial)", "5 gp", "—", None),
    ("pick_miners", "Pick, miner's", "2 gp", "10 lb.", None),
    ("poison_basic_vial", "Poison, basic (vial)", "100 gp", "—", "You can use the poison in this vial to coat one slashing or piercing weapon or up to three pieces of ammunition."),
    ("pot_iron", "Pot, iron", "2 gp", "10 lb.", None),
    ("ram_portable", "Ram, portable", "4 gp", "35 lb.", "You can use a portable ram to break down doors."),
    ("robes", "Robes", "1 gp", "4 lb.", None),
    ("sack", "Sack", "1 cp", "1/2 lb.", None),
    ("scale_merchants", "Scale, merchant's", "5 gp", "3 lb.", "A scale includes a small balance, pans, and a suitable assortment of weights up to 2 pounds."),
    ("sealing_wax", "Sealing wax", "5 sp", "—", None),
    ("shovel", "Shovel", "2 gp", "5 lb.", None),
    ("signal_whistle", "Signal whistle", "5 cp", "—", None),
    ("signet_ring", "Signet ring", "5 gp", "—", None),
    ("soap", "Soap", "2 cp", "—", None),
    ("spikes_iron_10", "Spikes, iron (10)", "1 gp", "5 lb.", None),
    ("spyglass", "Spyglass", "1,000 gp", "1 lb.", "Objects viewed through a spyglass are magnified to twice their size."),
    ("tent_two_person", "Tent, two-person", "2 gp", "20 lb.", "A simple and portable canvas shelter, a tent sleeps two."),
    ("vial", "Vial", "1 gp", "—", None),
    ("whetstone", "Whetstone", "1 cp", "1 lb.", None),
    ("disguise_kit", "Disguise kit", "25 gp", "3 lb.", "This pouch of cosmetics, hair dye, and small props lets you create disguises that change your physical appearance."),
    ("forgery_kit", "Forgery kit", "15 gp", "5 lb.", "This small box contains a variety of papers and parchments, pens and inks, seals and sealing wax, gold and silver leaf, and other supplies necessary to create convincing forgeries of physical documents."),
    ("herbalism_kit", "Herbalism kit", "5 gp", "3 lb.", "This kit contains a variety of instruments such as clippers, mortar and pestle, and pouches and vials used by herbalists to create remedies and potions."),
    ("poisoners_kit", "Poisoner's kit", "50 gp", "2 lb.", "A poisoner's kit includes the vials, chemicals, and other equipment necessary for the creation of poisons."),
    ("burglars_pack", "Burglar's Pack", "16 gp", "—", "Includes a backpack, a bag of 1,000 ball bearings, 10 feet of string, a bell, 5 candles, a crowbar, a hammer, 10 pitons, a hooded lantern, 2 flasks of oil, 5 days rations, a tinderbox, and a waterskin."),
    ("diplomats_pack", "Diplomat's Pack", "39 gp", "—", "Includes a chest, 2 cases for maps and scrolls, a set of fine clothes, a bottle of ink, an ink pen, a lamp, 2 flasks of oil, 5 sheets of paper, a vial of perfume, sealing wax, and soap."),
    ("dungeoneers_pack", "Dungeoneer's Pack", "12 gp", "—", "Includes a backpack, a crowbar, a hammer, 10 pitons, 10 torches, a tinderbox, 10 days of rations, and a waterskin."),
    ("entertainers_pack", "Entertainer's Pack", "40 gp", "—", "Includes a backpack, a bedroll, 2 costumes, 5 candles, 5 days of rations, a waterskin, and a disguise kit."),
    ("explorers_pack", "Explorer's Pack", "10 gp", "—", "Includes a backpack, a bedroll, a mess kit, a tinderbox, 10 torches, 10 days of rations, and a waterskin."),
    ("priests_pack", "Priest's Pack", "19 gp", "—", "Includes a backpack, a blanket, 10 candles, a tinderbox, an alms box, 2 blocks of incense, a censer, vestments, 2 days of rations, and a waterskin."),
    ("scholars_pack", "Scholar's Pack", "40 gp", "—", "Includes a backpack, a book of lore, a bottle of ink, an ink pen, 10 sheets of parchment, a little bag of sand, and a small knife."),
]
# SRD 5.1 mundane equipment gaps: Mounts and Vehicles (Tack, Harness, and Drawn Vehicles; Waterborne Vehicles) and Trade Goods,
# item@2 'gear' with passive data only (docs/SRD_EQUIPMENT_DEFERRED.md). Values are the printed SRD 5.1 tables.
# Barding is printed as cost x4 / weight x2 of the equivalent armor, so it has no cost_cp / weight_oz. The waterborne table
# prints cost and speed, no weight; the rowboat's 100 lb is from the Rowed Vessels text. Trade goods are named by their printed
# goods phrase; "1 lb. of X" weighs 16 oz, a square yard or an animal prints no weight.
# (local_id, printed name, printed cost | None, printed weight | None, SRD sentence the description must contain | None).
MUNDANE_GAPS = [
    ("barding", "Barding", None, None, "The cost is four times the equivalent armor made for humanoids, and it weighs twice as much."),
    ("bit_and_bridle", "Bit and bridle", "2 gp", "1 lb.", None),
    ("carriage", "Carriage", "100 gp", "600 lb.", None),
    ("cart", "Cart", "15 gp", "200 lb.", None),
    ("chariot", "Chariot", "250 gp", "100 lb.", None),
    ("feed_per_day", "Feed (per day)", "5 cp", "10 lb.", None),
    ("saddle_exotic", "Saddle, Exotic", "60 gp", "40 lb.", "An exotic saddle is required for riding any aquatic or flying mount."),
    ("saddle_military", "Saddle, Military", "20 gp", "30 lb.", "It gives you advantage on any check you make to remain mounted."),
    ("saddle_pack", "Saddle, Pack", "5 gp", "15 lb.", None),
    ("saddle_riding", "Saddle, Riding", "10 gp", "25 lb.", None),
    ("saddlebags", "Saddlebags", "4 gp", "8 lb.", None),
    ("sled", "Sled", "20 gp", "300 lb.", None),
    ("wagon", "Wagon", "35 gp", "400 lb.", None),
    ("galley", "Galley", "30,000 gp", None, None),
    ("keelboat", "Keelboat", "3,000 gp", None, "Keelboats and rowboats are used on lakes and rivers."),
    ("longship", "Longship", "10,000 gp", None, None),
    ("rowboat", "Rowboat", "50 gp", "100 lb.", "A rowboat weighs 100 pounds, in case adventurers carry it over land."),
    ("sailing_ship", "Sailing ship", "10,000 gp", None, None),
    ("warship", "Warship", "25,000 gp", None, None),
    ("wheat_1_lb", "1 lb. of wheat", "1 cp", "1 lb.", None),
    ("flour_1_lb", "1 lb. of flour", "2 cp", "1 lb.", None),
    ("chicken", "Chicken", "2 cp", None, None),
    ("salt_1_lb", "1 lb. of salt", "5 cp", "1 lb.", None),
    ("iron_1_lb", "1 lb. of iron", "1 sp", "1 lb.", None),
    ("canvas_1_sq_yd", "1 sq. yd. of canvas", "1 sp", None, None),
    ("copper_1_lb", "1 lb. of copper", "5 sp", "1 lb.", None),
    ("cotton_cloth_1_sq_yd", "1 sq. yd. of cotton cloth", "5 sp", None, None),
    ("ginger_1_lb", "1 lb. of ginger", "1 gp", "1 lb.", None),
    ("goat", "Goat", "1 gp", None, None),
    ("cinnamon_1_lb", "1 lb. of cinnamon", "2 gp", "1 lb.", None),
    ("pepper_1_lb", "1 lb. of pepper", "2 gp", "1 lb.", None),
    ("sheep", "Sheep", "2 gp", None, None),
    ("cloves_1_lb", "1 lb. of cloves", "3 gp", "1 lb.", None),
    ("pig", "Pig", "3 gp", None, None),
    ("silver_1_lb", "1 lb. of silver", "5 gp", "1 lb.", None),
    ("linen_1_sq_yd", "1 sq. yd. of linen", "5 gp", None, None),
    ("silk_1_sq_yd", "1 sq. yd. of silk", "10 gp", None, None),
    ("cow", "Cow", "10 gp", None, None),
    ("saffron_1_lb", "1 lb. of saffron", "15 gp", "1 lb.", None),
    ("ox", "Ox", "15 gp", None, None),
    ("gold_1_lb", "1 lb. of gold", "50 gp", "1 lb.", None),
    ("platinum_1_lb", "1 lb. of platinum", "500 gp", "1 lb.", None),
]


COST_CP = {'cp': 1, 'sp': 10, 'gp': 100}
BACKFILL_KEYS = {"$schema", "id", "name", "source", "category", "cost_cp", "weight_oz", "description"}


def printed_cost_cp(text):
    amount, unit = text.split()
    return int(amount.replace(",", "")) * COST_CP[unit]


def printed_weight_oz(text):
    if text == "—":
        return None
    whole, _, frac = text.replace(" lb.", "").replace("1/2", "0.5").partition(" ")
    pounds = float(whole) + (float(frac) if frac else 0)
    assert pounds * 16 == int(pounds * 16), text
    return int(pounds * 16)



def load(lid):
    return json.loads((ITEMS / f"{lid}.json").read_text(encoding="utf-8"))


def dmg_text(entry):
    return f"{entry.get('dice', entry.get('flat'))} {entry['type']}"


class Srd51Equipment(unittest.TestCase):
    def test_counts(self):
        self.assertEqual(len(WEAPONS), 37)
        self.assertEqual(sum(1 for w in WEAPONS if w[1] == "simple"), 14)
        self.assertEqual(sum(1 for w in WEAPONS if w[1] == "martial"), 23)
        self.assertEqual(len(ARMOR), 13)
        self.assertEqual(sum(1 for a in ARMOR if a[1] == "light"), 3)
        self.assertEqual(sum(1 for a in ARMOR if a[1] == "medium"), 5)
        self.assertEqual(sum(1 for a in ARMOR if a[1] == "heavy"), 4)
        self.assertEqual(sum(1 for a in ARMOR if a[1] == "shield"), 1)
        self.assertEqual(len(VALUABLES), 1)
        files = sorted(p.stem for p in ITEMS.glob("*.json"))
        self.assertEqual(len(AMMUNITION), 4)
        self.assertEqual(len(LIGHT_GEAR), 7)
        self.assertEqual(len(CONTAINERS), 3)
        self.assertEqual(len(UTILITY_GEAR), 15)
        self.assertEqual(len(FOCI), 14)
        self.assertEqual(len(TOOLS), 31)
        self.assertEqual(len(GEAR_BACKFILL), 66)
        self.assertEqual(len({g[0] for g in GEAR_BACKFILL}), 66)
        self.assertEqual(len(MUNDANE_GAPS), 42)
        self.assertEqual(len({g[0] for g in MUNDANE_GAPS}), 42)
        self.assertEqual(files, sorted([w[0] for w in WEAPONS] + [a[0] for a in ARMOR] + [v[0] for v in VALUABLES]
                                       + [a[0] for a in AMMUNITION] + [g[0] for g in LIGHT_GEAR] + [c[0] for c in CONTAINERS]
                                       + [g[0] for g in UTILITY_GEAR] + [f[0] for f in FOCI]
                                       + [t[0] for t in TOOLS] + [g[0] for g in GEAR_BACKFILL]
                                       + [g[0] for g in MUNDANE_GAPS]),
                         "no extra or missing item files")

    def test_manifest_lists_every_item(self):
        man = json.loads((PACK / "manifest.json").read_text(encoding="utf-8"))
        listed = [c for c in man["contents"] if c.startswith("items/")]
        self.assertEqual(listed, sorted(f"items/{p.name}" for p in ITEMS.glob("*.json")))
        self.assertGreaterEqual(man["api_level"], 2, "item@1 documents need api_level >= 2 (VERSION_BUMP_BATCH 8.5)")

    def test_weapons(self):
        for lid, cls, reach, rng, dmg, vers, props, cost, oz in WEAPONS:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"]),
                                 ("item@2" if lid in AMMO_KIND else "item@1", f"srd51.item.{lid}", "weapon"))
                self.assertEqual(d.get("ammo_kind"), AMMO_KIND.get(lid))
                self.assertEqual("ammunition" in props, lid in AMMO_KIND)
                self.assertEqual(d["weapon_class"], cls)
                self.assertEqual(d.get("reach"), reach)
                self.assertEqual(tuple(d["range"]) if "range" in d else None, rng)
                self.assertEqual(dmg_text(d["damage"][0]) if "damage" in d else None, dmg)
                self.assertEqual(dmg_text(d["versatile_damage"][0]) if "versatile_damage" in d else None, vers)
                self.assertEqual(tuple(d.get("properties", [])), props)
                self.assertEqual((d["cost_cp"], d["weight_oz"]), (cost, oz))
                self.assertEqual(d["material"], MATERIAL[lid])
                self.assertEqual(reach == 10, "reach" in props)
                self.assertEqual("versatile" in props, vers is not None)
                self.assertEqual("damage" in d, "special" not in props or lid == "lance")

    def test_armor_and_shield(self):
        for lid, cat, ac, dex, cap, strmin, stealth, cost, oz in ARMOR:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"]), ("item@1", f"srd51.item.{lid}"))
                self.assertEqual((d["cost_cp"], d["weight_oz"]), (cost, oz))
                self.assertEqual(d["material"], MATERIAL[lid])
                if cat == "shield":
                    self.assertEqual((d["category"], d["ac_bonus"]), ("shield", ac))
                    continue
                self.assertEqual(d["category"], "armor")
                self.assertEqual((d["armor_category"], d["base_ac"], d["dex_bonus"]), (cat, ac, dex))
                self.assertEqual(d.get("dex_cap"), cap)
                self.assertEqual(d.get("str_min", 0), strmin)
                self.assertEqual(d["stealth_disadvantage"], stealth)

    def test_valuables(self):
        for lid, cat, mention in VALUABLES:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"]), ("item@1", f"srd51.item.{lid}", cat))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertNotIn("cost_cp", d)    # no list price: the equipment entry's value_gp is the value
                self.assertNotIn("weight_oz", d)  # the SRD gives none
                self.assertIn(mention, d["description"])
                self.assertEqual(set(d), {"$schema", "id", "name", "source", "category", "description"})

    def test_ammunition(self):
        for lid, kind, cost in AMMUNITION:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"], d["ammo_kind"]), ("item@2", f"srd51.item.{lid}", "ammunition", kind))
                self.assertEqual(d.get("cost_cp"), cost)
                self.assertNotIn("weight_oz", d)
        self.assertEqual(set(AMMO_KIND.values()), {a[1] for a in AMMUNITION})

    def test_containers(self):
        for lid, cost, oz, holds, sentence in CONTAINERS:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"]), ("item@2", f"srd51.item.{lid}", "gear"))
                self.assertEqual((d["cost_cp"], d["weight_oz"]), (cost, oz))
                self.assertEqual([(h["ammo_kind"], h["capacity"]) for h in d["container"]["holds"]], holds)
                self.assertIn(sentence, d["description"])
                self.assertNotIn("light", d)
        self.assertEqual({h[0] for c in CONTAINERS for h in c[3]}, {a[1] for a in AMMUNITION})   # every ammo kind has one

    def test_light_gear(self):
        for lid, cost, oz, hands, light, torch in LIGHT_GEAR:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"]), ("item@2", f"srd51.item.{lid}", "gear"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertEqual((d["cost_cp"], d["weight_oz"], d.get("hands")), (cost, oz, hands))
                self.assertIn(SRD_DESC[lid], d["description"])
                if light is None:
                    self.assertNotIn("light", d)
                else:
                    lt = d["light"]
                    self.assertEqual((lt["bright_ft"], lt["dim_ft"], lt["shape"], lt["duration_rounds"], lt.get("fuel"),
                                      lt.get("states", [])), light)
                    self.assertIs(lt["lit_by_default"], False)   # lighting takes an action (Tinderbox)
                    # Render preset key (#233 / #255 GlowPalette: 'srd51.core.light.<name>', last segment matched)
                    self.assertEqual(lt["preset"], f"srd51.core.light.{lid}")
                self.assertEqual(d["torch_attack"]["damage"] if "torch_attack" in d else None, torch)
                if torch:
                    self.assertIs(d["torch_attack"]["requires_lit"], True)
        self.assertIn(OIL, {f"srd51.item.{g[0]}" for g in LIGHT_GEAR})

    def test_utility_gear(self):
        for lid, cost, oz, sentence in UTILITY_GEAR:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"]), ("item@2", f"srd51.item.{lid}", "gear"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertEqual((d["cost_cp"], d["weight_oz"]), (cost, oz))
                if sentence is None:
                    self.assertNotIn("description", d)
                else:
                    self.assertIn(sentence, d["description"])
                self.assertEqual(set(d) - {"description"}, {"$schema", "id", "name", "source", "category", "cost_cp", "weight_oz"})

    def test_foci(self):
        for lid, cost, oz, sentence in FOCI:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"]), ("item@2", f"srd51.item.{lid}", "gear"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertEqual((d["cost_cp"], d["weight_oz"]), (cost, oz))
                self.assertIn(sentence, d["description"])
                self.assertEqual(d.get("focus"), FOCUS_FAMILY.get(lid))
                self.assertEqual(set(d) - {"focus"}, {"$schema", "id", "name", "source", "category", "cost_cp", "weight_oz", "description"})
        fams = [FOCUS_FAMILY[f[0]] for f in FOCI if f[0] in FOCUS_FAMILY]
        self.assertEqual((fams.count("arcane"), fams.count("druidic"), fams.count("holy")), (5, 4, 3))
        self.assertNotIn("component_pouch", FOCUS_FAMILY)   # a pouch is not a focus (it holds the materials)

    def test_focus_field_schema(self):
        # item@2 gear `focus` (docs/CONTENT_CONVENTIONS.md section 18): optional, closed enum, gear only.
        from jsonschema import Draft202012Validator
        from referencing import Registry, Resource
        schemas = ROOT / "schemas"
        res = [(d["$id"], Resource.from_contents(d)) for d in
               (json.loads(p.read_text(encoding="utf-8")) for p in schemas.rglob("*.schema.json")) if "$id" in d]
        v = Draft202012Validator(json.loads((schemas / "item/v2.schema.json").read_text(encoding="utf-8")),
                                 registry=Registry().with_resources(res))
        base = {"$schema": "item@2", "id": "test.item.orb", "name": "Orb", "category": "gear"}
        self.assertEqual(list(v.iter_errors(base)), [])
        for fam in ("arcane", "druidic", "holy"):
            self.assertEqual(list(v.iter_errors({**base, "focus": fam})), [], fam)
        for bad in ("Arcane", "divine", "", 1, None, ["arcane"]):
            self.assertTrue(list(v.iter_errors({**base, "focus": bad})), f"expected rejection: {bad!r}")
        shield = {"$schema": "item@2", "id": "test.item.s", "name": "S", "category": "shield", "ac_bonus": 2}
        self.assertTrue(list(v.iter_errors({**shield, "focus": "holy"})), "focus is a gear-only key")
        for lid, *_ in FOCI:
            self.assertEqual(list(v.iter_errors(load(lid))), [], lid)

    def test_tools(self):
        for lid, kind, cost, oz in TOOLS:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["category"], d["tool_kind"]), ("item@2", f"srd51.item.{lid}", "gear", kind))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertEqual((d.get("cost_cp"), d.get("weight_oz")), (cost, oz))
                self.assertIn(TOOL_SENTENCE[kind], d["description"])
                self.assertLessEqual(set(d), {"$schema", "id", "name", "source", "category", "cost_cp", "weight_oz", "description", "tool_kind"})
        self.assertLessEqual({t[1] for t in TOOLS}, set(TOOL_KINDS))
        for p in ITEMS.glob("*.json"):   # tool_kind marks exactly the TOOLS rows
            self.assertEqual("tool_kind" in json.loads(p.read_text(encoding="utf-8")), p.stem in {t[0] for t in TOOLS}, p.stem)

    def test_tool_kind_schema(self):
        # item@2 gear `tool_kind` (docs/CONTENT_CONVENTIONS.md section 20): optional, closed enum, gear only.
        from jsonschema import Draft202012Validator
        from referencing import Registry, Resource
        schemas = ROOT / "schemas"
        res = [(d["$id"], Resource.from_contents(d)) for d in
               (json.loads(p.read_text(encoding="utf-8")) for p in schemas.rglob("*.schema.json")) if "$id" in d]
        v = Draft202012Validator(json.loads((schemas / "item/v2.schema.json").read_text(encoding="utf-8")),
                                 registry=Registry().with_resources(res))
        base = {"$schema": "item@2", "id": "test.item.kit", "name": "Kit", "category": "gear"}
        self.assertEqual(list(v.iter_errors(base)), [])
        for k in TOOL_KINDS:
            self.assertEqual(list(v.iter_errors({**base, "tool_kind": k})), [], k)
        for bad in ("Artisan's Tools", "tools", "kit", "", 1, None, ["gaming_set"]):
            self.assertTrue(list(v.iter_errors({**base, "tool_kind": bad})), f"expected rejection: {bad!r}")
        weapon = {"$schema": "item@2", "id": "test.item.w", "name": "W", "category": "weapon"}
        self.assertTrue(list(v.iter_errors({**weapon, "tool_kind": "other_tools"})), "tool_kind is a gear-only key")
        for lid, *_ in TOOLS:
            self.assertEqual(list(v.iter_errors(load(lid))), [], lid)

    def test_diamond_is_the_priced_material_id(self):
        # spell@1 components.m.item names it (Revivify fixture); the contract matches equipment ids exactly.
        rv = json.loads((ROOT / "tests/validate/fixtures/spell_kinds/spells/revivify.json").read_text(encoding="utf-8"))
        self.assertEqual(rv["components"]["m"]["item"], load("diamond")["id"])

    def test_spot_values(self):
        by = {w[0]: w for w in WEAPONS}
        self.assertEqual(by["longsword"][4:6], ("1d8 slashing", "1d10 slashing"))
        self.assertEqual(by["blowgun"][4], "1 piercing")
        self.assertIsNone(by["net"][4])
        self.assertEqual((by["glaive"][2], by["whip"][2], by["lance"][2]), (10, 10, 10))
        self.assertEqual(by["dagger"][2:4], (5, (20, 60)))
        self.assertEqual((by["dart"][7], by["dart"][8]), (5, 4))   # 5 cp, 1/4 lb = 4 oz
        self.assertEqual(by["sling"][8], 0)

    def test_gear_backfill(self):
        for lid, name, cost, weight, sentence in GEAR_BACKFILL:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["name"], d["category"]), ("item@2", f"srd51.item.{lid}", name, "gear"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertEqual(d["cost_cp"], printed_cost_cp(cost))
                self.assertEqual(d.get("weight_oz"), printed_weight_oz(weight))
                if sentence is None:
                    self.assertNotIn("description", d)
                else:
                    self.assertIn(sentence, d["description"])
                self.assertLessEqual(set(d), BACKFILL_KEYS)   # data-only: no tool_kind, focus, light, container, art or other mechanic key

    def test_gear_backfill_spot_values(self):
        by = {g[0]: g for g in GEAR_BACKFILL}
        self.assertEqual(printed_cost_cp(by["caltrops_bag_of_20"][2]), 100)   # print, not the mirror's 5 cp
        self.assertEqual((printed_cost_cp(by["spikes_iron_10"][2]), printed_weight_oz(by["spikes_iron_10"][3])), (100, 80))
        self.assertEqual(printed_weight_oz(by["sack"][3]), 8)   # 1/2 lb
        self.assertEqual(printed_cost_cp(by["spyglass"][2]), 100000)
        self.assertNotIn("potion_of_healing", by)   # a magic item: out of scope
        self.assertTrue(all("weight_oz" not in load(g[0]) for g in GEAR_BACKFILL if g[3] == "—"))
        self.assertTrue(all(g[3] == "—" for g in GEAR_BACKFILL if g[0].endswith("_pack")))

    def test_mundane_gaps(self):
        for lid, name, cost, weight, sentence in MUNDANE_GAPS:
            with self.subTest(lid):
                d = load(lid)
                self.assertEqual((d["$schema"], d["id"], d["name"], d["category"]), ("item@2", f"srd51.item.{lid}", name, "gear"))
                self.assertEqual(d["source"], {"ref": "SRD 5.1", "license": "CC-BY-4.0"})
                self.assertEqual(d.get("cost_cp"), None if cost is None else printed_cost_cp(cost))
                self.assertEqual(d.get("weight_oz"), None if weight is None else printed_weight_oz(weight))
                if sentence is None:
                    self.assertNotIn("description", d)
                else:
                    self.assertIn(sentence, d["description"])
                self.assertLessEqual(set(d), BACKFILL_KEYS)   # data-only: no tool_kind, focus, light, container, art or other mechanic key

    def test_mundane_gaps_not_authored(self):
        stems = {p.stem for p in ITEMS.glob("*.json")}
        for lid in ("camel", "donkey", "mule", "elephant", "draft_horse", "riding_horse", "horse_draft", "horse_riding",
                    "mastiff", "pony", "warhorse", "stabling_per_day", "potion_of_healing", "barding_plate"):
            self.assertNotIn(lid, stems)   # mounts are blocked; stabling is a service; the potion is magic; barding is one printed row

    def test_frozen_fl1_has_no_items(self):
        self.assertEqual(list((ROOT / "tests/compat").glob("fl*/**/items")), [])


if __name__ == "__main__":
    sys.exit(0 if unittest.main(exit=False).result.wasSuccessful() else 1)
