"""Write the saved dungeon recipes (UAcDungeonRecipe) that the run-time recipe families read.

A recipe is a dungeon finish family as data (ADR 0055, #4449 phase 3, docs/dungeon-generation.md
"Recipes"): the actual cell surfaces it dresses and the saved art its generic operators lay there.
This script is the reviewable source of each saved recipe; edit the values here and re-run it in the
editor (py ue/Tools/dungeon_recipes.py), then commit the saved asset with it. A running PIE regenerates the
recipe as soon as it is written. Every recipe under /Game/Mattekar/Rendition/WorldArt/Dungeons/ is found at
startup, so a new one needs no code; save it in its kit's folder.
"""

import json

import unreal

CHAMBER = "/Game/Mattekar/Rendition/WorldArt/Dungeons/FurnishedChamber/"

# The Training Academy corridors (#3398, #3344): the accepted foundation courses along the academy
# plaster walls, and the accepted slate floor on the academy floor, both from the FurnishedChamber kit.
# The fitted rooms keep their own owner (AcFurnishedChamber tags their shells). The plaster walls take the earthen
# plaster finish behind the courses, and full-square timber ceilings the boards and beams (modelled at 6 m).
ACADEMY_CORRIDORS = {
    "path": CHAMBER + "DA_AcademyCorridors",
    "wall_surfaces": [0x08000374],
    "strips": [CHAMBER + "Modules/SM_" + name
               for name in ("Strip160A", "Strip160B", "Strip200A", "Strip200B", "Strip240A", "Strip240B")],
    "floor_surfaces": [0x08000373],
    "floor": CHAMBER + "SM_Floor",
    # Clipped corridor floors are unique meshes per placement: start from the slate's second level (about half of its
    # 381k triangles per tile; the user's pick, 2026-11-20). Rooms keep the whole donor, shared.
    "floor_first_level": 1,
    "floor_backing": CHAMBER + "M_FloorBacking",
    "skip_shell_tags": ["FurnishedChamberRoom"],
    "wall_finish": CHAMBER + "M_EarthenPlaster",
    "ceiling_surfaces": [0x0800037F],
    "ceiling_pieces": [CHAMBER + "SM_CeilingBoards", CHAMBER + "SM_CeilingBeams"],
    "ceiling_piece_height": 600.0,
}

CITADEL = "/Game/Mattekar/Rendition/WorldArt/Dungeons/DrudgeCitadel/"


def citadel_room(name, environment, parts, finishes, slots):
    """The first cell owns the fixtures. Its connected recesses, roof and landings share the light."""
    return {
        "id": name, "selector": "finish_room", "minimum": 1, "visible_lights_only": True,
        "finish_cells": [{"shape": f"0x{environment:04X}{part:04X}",
                          "surfaces": [f"0x0800{surface:04X}" for surface in finishes]} for part in parts],
        "slots": slots,
    }


def citadel_torch(name, x, y, z, yaw, priority=0):
    return {"id": name, "kind": "wall_torch", "priority": priority, "location": [x, y, z], "yaw": yaw,
            "rock": True, "covers_cm": 375, "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}}


def citadel_coverage_rooms():
    passage = (0x167, 0x168, 0x16B, 0x16C)
    rooms = []
    # Wall centres in each placement's own frame. A second mount only lights if the first is obstructed.
    for name, env, parts, first, alternate in (
        ("cross-passage", 0x00EC, (0, 1, 2), (416.7, 162.2, 135, 180), (162.2, -250, 135, 90)),
        ("side-spur", 0x010C, (0, 1), (162.2, 416.7, 135, 90), (-246.8, 413.5, 135, -135)),
        ("diagonal-lower", 0x0171, (0,), (-169.8, -169.8, 135, 135), (-330.1, -330.1, 135, -45)),
        ("diagonal-upper", 0x0171, (1,), (419.8, -80.2, 135, -45), None),
        # The double-gate variant leaves the middle of the opposite wall clear between its two gates.
        ("stone-threshold", 0x017F, (3,), (162.2, 416.7, 135, 90), (-162.2, 334, 135, -90)),
        ("three-passage-mouths", 0x01DF, (1, 0, 2, 3), (-416.7, 162.2, 135, 180), (416.7, 162.2, 135, 180)),
        ("east-branch", 0x01E3, (1, 0), (416.7, 162.2, 135, 180), None),
        ("short-ramp", 0x01E4, (0, 1), (162.2, -83.3, 135, 90), None),
        ("west-branch", 0x01E5, (1, 0), (-416.7, 162.2, 135, 180), None),
        ("outer-passage", 0x0598, (4,), (162.2, 375, 135, 90), None),
        ("return-passage", 0x05A6, (3,), (162.2, -316.7, 135, 90), None),
        # One torch on the pier between windows lights the reveals on both sides of the gallery.
        ("windowed-bridge", 0x029F, (1, 0, 2, 6, 7, 8, 9, 10, 11), (166, 162.2, 135, 180), (-166, -162.2, 135, 0)),
        ("windowed-gallery", 0x02A7, (1, 0, 2, 3, 4, 5, 6, 7, 8), (166, 162.2, 135, 180), (-166, -162.2, 135, 0)),
    ):
        slots = [citadel_torch("wall", *first)]
        if alternate:
            slots.append(citadel_torch("other-wall", *alternate, priority=1))
        rooms.append(citadel_room(name, env, parts, passage, slots))

    # A roof and its lower chamber share a frame. The existing torches in the chamber count toward its minimum.
    for env, parts in ((0x0586, (0, 1, 3)), (0x0587, (0, 1, 4)), (0x058A, (1, 0)),
                       (0x058C, (1, 0)), (0x058E, (0, 1)), (0x0591, (0, 1))):
        rooms.append(citadel_room(f"vaulted-room-{env:04x}", env, parts, (0x10B, 0x133, 0x168),
                                  [citadel_torch("east-wall", 445.5, 225, 165, 90),
                                   citadel_torch("west-wall", -445.5, -225, 165, -90, priority=1)]))
    # This alternate chamber palette keeps the same stone upper wall. The complete oculus kit has its own rule.
    for env in range(0x0101, 0x0106):
        rooms.append(citadel_room(f"upper-wall-{env:04x}", env, (1, 0), (0x10B, 0x133, 0x168, 0x264, 0x268),
                                  [citadel_torch("upper-wall", 4.6, 342.9, 345, 180)]))

    # The bridge crosses the room six metres above its floor. Hang the short chain on its underside.
    rooms.append(citadel_room("bridge-soffit", 0x029F, (3,), passage, [
        {"id": "pendant", "kind": "fixture", "setup": "0x02000081", "chain": "short",
         "location": [0, 0, 8 - 176.75], "covers_cm": 450,
         "clearance": {"min": [-65, -65, -25], "max": [65, 65, 177]}}
    ]))
    return rooms

# The stone-and-timber set (the Drudge Citadel kit, though the set is not the Drudges' alone): its light rules
# (docs/dungeon-lighting-rules.md). Its halls and rooms are dressed by their kits, not by recipe operators, so it carries
# only lighting. Distances are metres unless named _cm; a slot's clearance is centimetres in the slot's own frame (a wall
# torch looks along +Y out of its wall, so min/max Y run from the wall out).
STONE_AND_TIMBER = {
    "path": CITADEL + "DA_StoneAndTimber",
    "lighting": {
        "schema": "mattekar.dungeon-light-rules.v1",
        "rules": [
            *citadel_coverage_rooms(),
            {
                "id": "hall",
                "selector": "stone_timber_hall",
                # A bare light marker (a light with no mesh or particles) lights too little to stand a torch down.
                "visible_lights_only": True,
                "fixture": {
                    # A long-chain chandelier where four cells of a hall meet, and down a diagonal hall's open bays.
                    # No light stands it down (covers 0): the halls were reviewed with every meeting hung. Only a finish
                    # room's lit chandelier within 6 m across the floor does (covers_chandelier_cm): Glenden Wood's great
                    # hall hung both over the same bays (#4806). 8 m would also take the Underground City's tall diagonal
                    # hall's. A retail chandelier does not: a slot over one replaces it (AcDungeonChandelierFit), and
                    # standing down brought the dimmer retail one back.
                    "slot": {"id": "hall-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "long", "covers_cm": 0,
                             "covers_chandelier_cm": 600, "clearance": {"min": [-60, -60, -100], "max": [60, 60, 40]}},
                    "clear_radius_m": 2.0, "standing_m": 2.75, "travel_m": 3.0, "meetings": True, "open_bays": True,
                    # A hall floor open several storeys up (the Underground City's 16 m bays) is lit at hand by its wall
                    # torches, and the bay over it by an extra-long chandelier hung over its middle from the ceiling far
                    # above: every such cell (spacing 1), unless retail already hangs something over its middle, or a
                    # finish room's lit chandelier hangs within 6 m across the floor, as for the hall chandelier above.
                    "tall_bays": {
                        "slot": {"id": "bay-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "extra-long",
                                 "covers_cm": 0, "covers_chandelier_cm": 600,
                                 "clearance": {"min": [-60, -60, -100], "max": [60, 60, 40]}},
                        "min_height_m": 10.0, "spacing": 2,
                    },
                },
                "torch": {
                    # A visible light within 5 m of the flame lights the spot already. A stack of crates or a bookcase
                    # reaching 1.2 m up the wall under the torch, or standing out to 60 cm in front of it, blocks it.
                    "slot": {"id": "hall-torch", "kind": "wall_torch", "covers_cm": 500,
                             "clearance": {"min": [-60, 0, -130], "max": [60, 60, 80]}},
                    "height_m": 2.5, "clearance_m": 1.5, "standoff_m": 0.045, "spacing": 2, "hand_off": True,
                    "row_search_m": 15.0, "row_covers_m": 3.5, "skip_lit_above": True,
                    # A floor doorway in a hall wall takes a torch beside it, 2.25 m from its middle, on the side farther from the others.
                    "doorway_flank_m": 2.25,
                },
            },
            {
                "id": "corner-passage",
                "selector": "stone_timber_corner_passage",
                # As the slot table lit it (#4173): one torch per L-passage, the outer wall of the short arm first. Only a
                # light that shows stands it down: retail's bare white floor marker (0x020001CA) in 108 of the 280 passages
                # is retired under Remastered art (AcDrudgeCitadel::IsRetiredCornerMarker), and the torch lights instead.
                "visible_lights_only": True,
                "minimum": 1,
                "slots": [
                    {"id": "corner-torch", "kind": "wall_torch", "priority": 0, "location": [164, -200, 135], "yaw": 90, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                    {"id": "other-wall", "kind": "wall_torch", "priority": 1, "location": [-163, -258, 135], "yaw": -90, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
                # A pair of opposed elbows: the sconce moves one 3.33 m bay along the return.
                "inner_corner": {"slot": "corner-torch", "offset": [0, 333, 0]},
            },
            {
                "id": "room",
                "selector": "stone_timber_room",
                # The reinforced (oculus) room, whatever its doorways. Retail hangs its corner torch (0x020001E5) in
                # these corners, 1.5 m up, but leaves a third of the rooms with no light that shows: a dark room takes one
                # in the first corner nothing is stacked in, NE and SW first as retail favours them. A room with a
                # visible light of its own, in it, its roof or a doorway mouth, takes none.
                "visible_lights_only": True,
                "minimum": 1,
                "slots": [
                    {"id": f"corner-{name}", "kind": "fixture", "setup": "0x020001E5", "priority": priority,
                     "location": location, "yaw": yaw, "covers_cm": 300,
                     "clearance": {"min": [-60, -60, -130], "max": [60, 60, 60]}}
                    for priority, (name, location, yaw) in enumerate((
                        ("ne", [433, -433, 150], 45),
                        ("sw", [-433, 433, 150], -135),
                        ("se", [433, 433, 150], 135),
                        ("nw", [-433, -433, 150], -45),
                    ))
                ],
            },
            {
                "id": "room-doorways",
                "selector": "stone_timber_room_doorways",
                # A reinforced room that stands inside a hall (Glenden Wood's great hall rings two) shows the hall a tall
                # blank face either side of each doorway, which no hall torch lights. A torch flanks each such doorway,
                # 2.25 m out from its middle on the hall's blockwork, at the hall torch's height: inside the timber posts
                # retail stands about 3.5 m out (0x02000202, 1.24 m wide; the Underground City's halls). A visible light within
                # 4 m stands one down, and the hall cell's own torch keeps that face. A slot's location is centimetres in
                # the doorway's frame: along the face, out of it (4.5 cm, on the blockwork), up from the floor.
                "visible_lights_only": True,
                "slots": [
                    {"id": f"doorway-{name}", "kind": "wall_torch", "location": [along, 4.5, 250], "covers_cm": 400,
                     "clearance": {"min": [-40, 0, -130], "max": [40, 60, 80]}}
                    for name, along in (("left", 225), ("right", -225))
                ],
            },
            # A diagonal hall's floor cell open three storeys up (Underground City, 0x01E90177): no hall rule reaches a
            # diagonal wall or a ceiling 16 m up. Placed with the slot editor: a torch on the diagonal wall near its acute
            # corner and an extra-long chandelier in the open bay. In the floor cell's frame.
            {
                "id": "tall-diagonal-hall",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x016E0000", "surfaces": ["0x080000DD", "0x08000114", "0x08000115"]},
                    {"shape": "0x01700000", "surfaces": ["0x080000DD", "0x08000116"]},
                    {"shape": "0x016F0000", "surfaces": ["0x080000DD", "0x0800011F", "0x0800018E"]},
                ],
                "minimum": 2,
                "slots": [
                    {"id": "diagonal-torch", "kind": "wall_torch", "priority": 0, "location": [-250, 250, 250], "yaw": -45},
                    {"id": "bay-chandelier", "kind": "fixture", "setup": "0x02000081", "chain": "extra-long", "priority": 1,
                     "location": [300, 300, 611.6]},
                ],
            },
            # The corner ramp's landing (shape 0x0113: lower flight, landing, upper flight; the Underground City's 0x01E90191):
            # retail lights none of it. One torch on the landing's wall that faces up the upper flight, at the passages'
            # torch height. In the landing's frame.
            {
                "id": "corner-ramp-landing",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": f"0x0113000{part}", "surfaces": ["0x080000DF", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in (1, 0, 2)
                ],
                "minimum": 1,
                "slots": [
                    {"id": "landing-torch", "kind": "wall_torch", "location": [0, 162.3, -165], "yaw": 180, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
            },
            # The set's other rooms, placed by hand as the slot table placed them, until a construction rule fits them:
            # each is lit to its minimum from its own slots, in the frame of its first finish cell.
            # Was the slot table's dungeon-0107/reinforced-straight-passage.
            {
                "id": "reinforced-straight-passage",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x01070000", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "passage-torch", "kind": "wall_torch", "priority": 0, "location": [-163, 0, 135], "yaw": -90, "rock": True},
                ],
            },
            {
                "id": "tight-passage-bend",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": f"0x00FE000{part}", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in (0, 1, 2)
                ],
                "minimum": 1,
                "slots": [
                    {"id": "outer-wall", "kind": "wall_torch", "location": [-292.7, -330.9, 135], "yaw": -52.2, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
            },
            {
                "id": "tight-bend-exit",
                "selector": "finish_room",
                "visible_lights_only": True,
                "finish_cells": [
                    {"shape": f"0x00FE000{part}", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in (3, 4)
                ],
                "minimum": 1,
                "slots": [
                    {"id": "outer-wall", "kind": "wall_torch", "location": [-292.9, 305.6, 135], "yaw": -132.36, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
            },
            {
                "id": "tight-bend-mouth",
                "selector": "finish_room",
                "visible_lights_only": True,
                "finish_cells": [
                    {"shape": f"0x00FE000{part}", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in (6, 5)
                ],
                "minimum": 1,
                "slots": [
                    {"id": "diagonal-wall", "kind": "wall_torch", "location": [351.3, -112.9, 135], "yaw": -18.435, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
            },
            {
                "id": "reinforced-passage-end",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00F00000", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    # A bare retail marker can satisfy the minimum. Keep the end torch; when furniture
                    # occupies its mount, light the bay from the side wall instead.
                    {"id": "end-wall-torch", "kind": "wall_torch", "required": True, "location": [0, -171, 135], "yaw": 180, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                    {"id": "side-wall-torch", "kind": "wall_torch", "priority": 1, "location": [162, -445, 155], "yaw": 90, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
            },
            # Was the slot table's dungeon-0108/reinforced-straight-flight.
            {
                "id": "reinforced-straight-flight",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x01080000", "surfaces": ["0x080000DF", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "mid-flight", "kind": "wall_torch", "priority": 0, "location": [162.5, 0, -165.5], "yaw": 90, "rock": True},
                ],
            },
            # Was the slot table's dungeon-00EE/diagonal-stone-passage.
            {
                "id": "diagonal-stone-passage",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00EE0000", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "long-wall", "kind": "wall_torch", "priority": 0, "location": [-170, -164.4, 135], "yaw": 135, "rock": True},
                    {"id": "opposite-wall", "kind": "wall_torch", "priority": 1, "location": [-304, -360.6, 135], "yaw": -45, "rock": True},
                ],
            },
            # Was the slot table's dungeon-0115/stone-switchback-landing.
            {
                "id": "stone-switchback-landing",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x01150002", "surfaces": ["0x080000DF", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                    {"shape": "0x01150000", "surfaces": ["0x080000DF", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                    {"shape": "0x01150001", "surfaces": ["0x080000DF", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "facing-lower-ramp", "kind": "wall_torch", "priority": 0, "location": [-168.3, 28, -165], "yaw": -90, "rock": True},
                    {"id": "facing-upper-ramp", "kind": "wall_torch", "priority": 1, "location": [38, 165.3, -165], "yaw": 180, "rock": True},
                ],
            },
            # Was the slot table's dungeon-00FF/reinforced-curved-passage.
            {
                "id": "reinforced-curved-passage",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00FF0000", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                    {"shape": "0x00FF0002", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                    {"shape": "0x00FF0001", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "outer-curve", "kind": "wall_torch", "priority": 0, "location": [-62.6, 21.7, 135], "yaw": 41.6, "rock": True},
                    {"id": "inner-alternate", "kind": "wall_torch", "priority": 1, "location": [-232.7, 296.5, 135], "yaw": -135.5, "rock": True},
                ],
            },
            # Was the slot table's reinforced-raised-landing/two-bay-raised-landing.
            {
                "id": "two-bay-raised-landing",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00940000", "surfaces": ["0x08000034", "0x08000114", "0x08000115"]},
                    {"shape": "0x007D0000", "surfaces": ["0x08000034", "0x080000DD", "0x08000114", "0x08000115"]},
                    {"shape": "0x00950000", "surfaces": ["0x08000034", "0x0800011F", "0x0800018E"]},
                ],
                "minimum": 2,
                "slots": [
                    {"id": "doorway-bay", "kind": "fixture", "setup": "0x02000081", "priority": 0, "location": [0, 750, 554.9], "yaw": 30, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 441]}, "covers_cm": 350, "broad_chandelier": True, "chain": "long"},
                ],
            },
            # Was the slot table's reinforced-arched-gallery/vaulted-crossing-gallery.
            {
                "id": "vaulted-crossing-gallery",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00C80005", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                    {"shape": "0x00C80003", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                    {"shape": "0x00C80004", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                    {"shape": "0x00940000", "surfaces": ["0x08000034", "0x08000114", "0x08000115"]},
                    {"shape": "0x00AE0000", "surfaces": ["0x080000DD", "0x08000116"]},
                    {"shape": "0x00A50000", "surfaces": ["0x080000DD", "0x08000114", "0x08000115"]},
                    {"shape": "0x00BD0000", "surfaces": ["0x080000DD", "0x08000114", "0x08000115"]},
                    {"shape": "0x008A0000", "surfaces": ["0x08000034", "0x080000DD", "0x08000114", "0x08000115"]},
                ],
                "minimum": 12,
                "slots": [
                    {"id": "ring-northeast", "kind": "fixture", "setup": "0x02000081", "priority": 0, "location": [1900, -500, 610.5], "yaw": 0, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 987]}, "covers_cm": 350, "broad_chandelier": True, "chain": "extra-long"},
                    {"id": "ring-southeast", "kind": "fixture", "setup": "0x02000081", "priority": 1, "location": [1900, 1500, 610.5], "yaw": 30, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 987]}, "covers_cm": 350, "broad_chandelier": True, "chain": "extra-long"},
                    {"id": "ring-northwest", "kind": "fixture", "setup": "0x02000081", "priority": 2, "location": [200, -900, 608], "yaw": 60, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 987]}, "covers_cm": 350, "broad_chandelier": True, "chain": "extra-long"},
                    {"id": "ring-southwest", "kind": "fixture", "setup": "0x02000081", "priority": 3, "location": [200, 1900, 610.6], "yaw": 90, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 987]}, "covers_cm": 350, "broad_chandelier": True, "chain": "extra-long"},
                    {"id": "arch-south", "kind": "wall_torch", "priority": 4, "location": [-433, 201, 225], "yaw": 0, "covers_cm": 350, "rock": True},
                    {"id": "arch-north", "kind": "wall_torch", "priority": 5, "location": [433, -201, 225], "yaw": 180, "covers_cm": 350, "rock": True},
                    {"id": "vault-crown", "kind": "fixture", "setup": "0x02000081", "priority": 6, "location": [0, 0, 319.9], "yaw": 30, "clearance": {"min": [-120, -120, -25], "max": [120, 120, 177]}, "covers_cm": 170, "broad_chandelier": True, "chain": "short"},
                    {"id": "raised-deck", "kind": "fixture", "setup": "0x02000081", "priority": 7, "location": [1000, 500, 1155.7], "yaw": 30, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 441]}, "covers_cm": 350, "required": True, "broad_chandelier": True, "chain": "long"},
                ],
            },
            # These crossings take Glenden Wood's short chandelier at the centre of the five-metre vault.
            *[{
                "id": f"vaulted-crossing-{environment}",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": vault, "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "vault-crown", "kind": "fixture", "setup": "0x02000081", "location": [0, 0, 319.9], "yaw": 30, "clearance": {"min": [-120, -120, -25], "max": [120, 120, 177]}, "covers_cm": 170, "broad_chandelier": True, "chain": "short"},
                ],
            } for environment, vault in (("0052", "0x00520005"), ("00e6", "0x00E60004"), ("00d5", "0x00D50004"),
                                         ("00e8", "0x00E80005"))],
            {
                "id": "low-gallery-crossing",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x006C0003", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                ],
                "minimum": 2,
                "visible_lights_only": True,
                "slots": [
                    citadel_torch("east-pier", 201, -445, 225, -90),
                    # The vault crown is occupied. The short plate seats on the six-metre timber
                    # soffit beyond its mouth, more than two metres out from the face of the arch.
                    {"id": "timber-bay", "kind": "fixture", "setup": "0x02000081", "location": [420, 100, 416.5],
                     "priority": 1, "yaw": 30, "chain": "short", "broad_chandelier": True, "covers_cm": 170,
                     "clearance": {"min": [-120, -120, -25], "max": [120, 120, 177]}},
                ],
            },
            # The two central crossings have broad stone piers. Stagger their torches across the
            # passage, outside the carved rings, so each approach has light at walking level.
            citadel_room("crossing-pier-west", 0x006C, (4,), (0x185, 0x115, 0x114, 0xDD, 0x16A),
                         [citadel_torch("west-pier", -201, 445, 225, 90)]),
            {
                "id": "diagonal-arcade-centre",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00690002", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                    {"shape": "0x00D50005", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                ],
                "minimum": 1,
                # The paired arch mouths turn toward each other. Each pendant hangs over its open bay.
                "slots": [
                    {"id": "open-bay", "kind": "fixture", "setup": "0x02000081", "location": [1225, -1225, 420],
                     "yaw": 30, "clearance": {"min": [-120, -120, -25], "max": [120, 120, 177]},
                     "covers_cm": 325, "broad_chandelier": True, "chain": "short"},
                ],
            },
            {
                "id": "diagonal-arcade-doorway",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x01B90000", "surfaces": ["0x08000034", "0x08000114", "0x08000115"]},
                    {"shape": "0x01920000", "surfaces": ["0x08000034", "0x0800017E", "0x0800017F", "0x08000180"]},
                    {"shape": "0x009E0001", "surfaces": ["0x080000DD", "0x08000114", "0x08000115", "0x0800016A", "0x08000185"]},
                ],
                "minimum": 2,
                "slots": [
                    citadel_torch("left-jamb", -490, -390, 200, -90),
                    citadel_torch("right-jamb", -490, 390, 200, -90, priority=1),
                ],
            },
            {
                "id": "two-storey-arcade-chandeliers",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00130000", "surfaces": ["0x08000034", "0x080000DD", "0x08000116"]},
                    {"shape": "0x00500000", "surfaces": ["0x08000034", "0x08000116"]},
                    {"shape": "0x00450000", "surfaces": ["0x08000034", "0x0800011F", "0x0800018E"]},
                    {"shape": "0x00E40000", "surfaces": ["0x08000034", "0x08000116"]},
                    {"shape": "0x00650000", "surfaces": ["0x08000034", "0x08000114"]},
                ],
                "minimum": 2,
                # In the doorway storey's frame, the timber soffit at each bay centre is 999.7 cm up.
                # The plate sits 985.15 cm above the extra-long fixture's origin.
                "slots": [
                    {"id": name, "kind": "fixture", "setup": "0x02000081", "location": [0, along, 14.55],
                     "yaw": 30, "clearance": {"min": [-120, -120, -25], "max": [120, 120, 985]},
                     "covers_cm": 250, "broad_chandelier": True, "chain": "extra-long"}
                    for name, along in (("doorway-bay", 0), ("far-bay", 1000))
                ],
            },
            # Was the slot table's reinforced-cross-hall/timber-pier-cross-hall.
            {
                "id": "timber-pier-cross-hall",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x00650000", "surfaces": ["0x08000034", "0x08000114"]},
                    {"shape": "0x000C0000", "surfaces": ["0x08000034", "0x080000DD", "0x08000114", "0x08000115"]},
                    {"shape": "0x014B0000", "surfaces": ["0x08000034", "0x080000DD", "0x08000114", "0x08000115"]},
                ],
                "minimum": 8,
                "slots": [
                    {"id": "arm-west", "kind": "fixture", "setup": "0x02000081", "priority": 0, "location": [-800, 20, 419.1], "yaw": 0, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 178]}, "covers_cm": 300, "broad_chandelier": True},
                    {"id": "arm-south", "kind": "fixture", "setup": "0x02000081", "priority": 1, "location": [0, 810, 418.4], "yaw": 30, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 178]}, "covers_cm": 300, "broad_chandelier": True},
                    {"id": "arm-east", "kind": "fixture", "setup": "0x02000081", "priority": 2, "location": [800, -20, 418.6], "yaw": 60, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 178]}, "covers_cm": 300, "broad_chandelier": True},
                    {"id": "arm-north", "kind": "fixture", "setup": "0x02000081", "priority": 3, "location": [0, -800, 418], "yaw": 90, "clearance": {"min": [-125, -125, -26], "max": [125, 125, 178]}, "covers_cm": 300, "broad_chandelier": True},
                ],
            },
            # Was the slot table's dungeon-0110/stone-passage-tee.
            {
                "id": "stone-passage-tee",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x01100000", "surfaces": ["0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                    {"shape": "0x01100001", "surfaces": ["0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "junction-torch", "kind": "wall_torch", "priority": 0, "location": [0, 163, 135], "yaw": 180, "rock": True},
                    {"id": "junction-alternate", "kind": "wall_torch", "priority": 1, "location": [330, -163, 135], "yaw": 0, "rock": True},
                ],
            },
            # The Armory's spurred passages: light the turn from the unbroken wall across the single
            # spur, or from the last solid bay before the two opposed spurs.
            *[
                {
                    "id": name, "selector": "finish_room", "minimum": 1,
                    "finish_cells": [
                        {"shape": f"0x{shape:04X}{part:04X}",
                         "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                        for part in range(parts)
                    ],
                    "slots": [
                        {"id": "fork-torch", "kind": "wall_torch", "location": location, "yaw": yaw, "rock": True,
                         "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                    ],
                }
                for name, shape, parts, location, yaw in (
                    ("single-spur-passage", 0x010E, 2, [-162, 260, 135], -90),
                    ("double-spur-passage", 0x010A, 3, [162, 95, 135], 90),
                )
            ],
            # The three-cell fork's west arm has a continuous diagonal wall between its two openings.
            {
                "id": "three-way-west-arm", "selector": "finish_room", "minimum": 1,
                "finish_cells": [
                    {"shape": f"0x011A000{part}", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in (1, 2, 0)
                ],
                "slots": [
                    {"id": "diagonal-wall", "kind": "wall_torch", "location": [-415.6, -249, 135], "yaw": -45, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                    citadel_torch("inner-wall", -134.2, -140.1, 135, 112.7, priority=1),
                ],
            },
            # The five-cell curved fork has a blind bend on either side of its middle exit.
            # A torch on each outer cheek catches the turn from both approaches.
            {
                "id": "curved-three-way-passage", "selector": "finish_room", "minimum": 2,
                "finish_cells": [
                    {"shape": f"0x0100000{part}", "surfaces": ["0x08000034", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in range(5)
                ],
                "slots": [
                    {"id": name, "kind": "wall_torch", "location": [x, 249.5, 135], "yaw": yaw, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}}
                    for name, x, yaw in (("left-bend", -271.5, -136), ("right-bend", 271.5, 136))
                ] + [citadel_torch("inner-bend", 106.1, -11.4, 135, -41.6, priority=1)],
            },
            {
                "id": "tee-ramp-landing", "selector": "finish_room", "minimum": 1,
                "finish_cells": [
                    {"shape": f"0x0117000{part}", "surfaces": ["0x080000DF", "0x08000167", "0x08000168", "0x0800016B", "0x0800016C"]}
                    for part in (3, 0, 1, 2)
                ],
                "slots": [
                    {"id": "landing-torch", "kind": "wall_torch", "location": [0, 162, -165], "yaw": 180, "rock": True,
                     "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}},
                ],
            },
            {
                "id": "round-stone-chamber", "selector": "finish_room", "minimum": 2,
                "finish_cells": [
                    {"shape": "0x06260001", "surfaces": ["0x08000034", "0x08000115", "0x0800011F", "0x08000167", "0x0800016A"]},
                ],
                # The central brazier covers both mounts. In a bare chamber, light both sides
                # of the central furnishing so it cannot shadow the far half of the room.
                "slots": [
                    {"id": name, "kind": "wall_torch", "priority": priority, "location": [x, 0, 155], "yaw": yaw,
                     "covers_cm": 520, "rock": True, "clearance": {"min": [-20, 0, -90], "max": [20, 45, 80]}}
                    for priority, (name, x, yaw) in enumerate((("west", -445, -90), ("east", 445, 90)))
                ],
            },
            # Was the slot table's dungeon-007D/Three-bay elbow hall.
            {
                "id": "Three-bay elbow hall",
                "selector": "finish_room",
                "finish_cells": [
                    {"shape": "0x007D0000", "surfaces": ["0x08000034", "0x080000DD", "0x08000114", "0x08000115"]},
                    {"shape": "0x00440000", "surfaces": ["0x08000034", "0x08000114", "0x08000115"]},
                    {"shape": "0x00020000", "surfaces": ["0x08000034", "0x080000DD", "0x08000114", "0x08000115"]},
                ],
                "minimum": 1,
                "slots": [
                    {"id": "hearth-arm", "kind": "fixture", "setup": "0x02000081", "priority": 0, "location": [800, 0, 550], "yaw": 0, "required": True, "chain": "long"},
                    {"id": "altar-arm", "kind": "fixture", "setup": "0x02000081", "priority": 1, "location": [0, 800, 550], "yaw": 0, "required": True, "chain": "long"},
                ],
            },
        ],
    },
}

def earth_quartz_room(name, shapes, finishes, slots, covers_cm, minimum=None, without=()):
    cells = [{"shape": shape, "surfaces": finishes} for shape in shapes]
    if without:
        cells[0]["without"] = list(without)
    return {
        "id": name, "selector": "finish_room", "minimum": len(slots) if minimum is None else minimum,
        "finish_cells": cells, "visible_lights_only": False,
        "slots": [{"id": slot, "kind": kind, "location": location, "yaw": yaw,
                   "covers_cm": covers_cm, "clearance": {"min": [-40, 0, -30], "max": [40, 50, 24]}}
                  for slot, kind, location, yaw in slots],
    }


def passage_quartz_rooms(name, shapes, slots, covers_cm):
    # The generator uses the same sockets for both finishes. The warmer
    # crossings need just one landmark, including any retained retail light.
    return (
        earth_quartz_room("gray-" + name, shapes, ["0x0800017A", "0x0800017C", "0x080003B8", "0x080003B9"],
                          slots, covers_cm),
        earth_quartz_room("warm-" + name, shapes, ["0x08000245", "0x08000246", "0x08000247", "0x08000248"],
                          slots, covers_cm, minimum=1, without=("0x0800017A",)),
    )


EARTH_TUNNEL = {
    "path": "/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/DA_EarthTunnel",
    "lighting": {
        "schema": "mattekar.dungeon-light-rules.v1", "retail_lights_first": True,
        "rules": [
            {"id": "vaulted-chamber", "selector": "vaulted_earth_chamber", "minimum": 1, "visible_lights_only": False,
             "slots": [{"id": "vault-seam", "kind": "quartz_pocket", "location": [0, 0, 0], "yaw": 0,
                        "covers_cm": 820, "clearance": {"min": [-90, -16, -48], "max": [90, 115, 48]}}]},
            {"id": "dark-chamber", "selector": "dark_earth_chamber", "minimum": 1, "visible_lights_only": False,
             "slots": [{"id": "rib-pocket", "kind": "quartz_pocket", "location": [0, 0, 0], "yaw": 0,
                        "covers_cm": 810, "clearance": {"min": [-105, -20, -55], "max": [120, 140, 52]}}]},
            {"id": "warm-small-chamber", "selector": "small_earth_chamber", "minimum": 1, "visible_lights_only": False,
             "slots": [{"id": "honey-pocket", "kind": "quartz_pocket", "location": [-355, -523, 414], "yaw": 0,
                        "covers_cm": 620, "clearance": {"min": [-40, 0, -30], "max": [40, 65, 24]}}]},
            {"id": "narrow", "selector": "narrow_passage", "minimum": 1, "visible_lights_only": False,
             "slots": [{"id": "bank", "kind": "quartz_pocket", "location": [0, 0, 0], "yaw": 0,
                        "covers_cm": 430, "clearance": {"min": [-40, 0, -30], "max": [40, 50, 24]}}]},
            *passage_quartz_rooms("three-way", [f"0x0183000{part}" for part in range(4)],
                                  [("quartz-pocket", "quartz_pocket", [-60, -254, 279], 0),
                                   ("vault-pocket", "ceiling_quartz", [65, 125, 410], 32)], covers_cm=1000),
            *passage_quartz_rooms("compact-three-way", [f"0x0181000{part}" for part in range(4)],
                                  [("quartz-pocket", "quartz_pocket", [-60, -254, 279], 0),
                                   ("vault-pocket", "ceiling_quartz", [65, 125, 410], 32)], covers_cm=1000),
            *passage_quartz_rooms("elbow", [f"0x0125000{part}" for part in range(3)],
                                  [("turn-vault", "ceiling_quartz", [-95, 95, 416], -34)], covers_cm=720),
            *passage_quartz_rooms("straight", ["0x01290000"],
                                  [("bank-pocket", "quartz_pocket", [260, 95, 246], 90)], covers_cm=750),
            earth_quartz_room("gray-chamber-entry", ["0x01EC0000", "0x01EC0001"],
                             ["0x0800017A", "0x0800017B", "0x080003B8", "0x080003B9"],
                             [("bank-pocket", "quartz_pocket", [-477, 220, 404], -90)], covers_cm=940),
            earth_quartz_room("gray-chamber-exit", ["0x028B0001", "0x028B0000"],
                             ["0x0800017A", "0x0800017B", "0x080003B8", "0x08000034"],
                             [("door-jamb", "quartz_pocket", [-477, -245, 416], -90)], covers_cm=800),
            {
                "id": "gray-chamber-vault", "selector": "finish_room", "minimum": 1, "visible_lights_only": False,
                "finish_cells": [
                    {"shape": "0x02810000", "surfaces": ["0x0800017C", "0x08000034"]},
                    {"shape": "0x02800000", "surfaces": ["0x0800017A", "0x08000034"]},
                ],
                "slots": [{"id": "vault-fault-pocket", "kind": "ceiling_quartz",
                           "location": [380, 295, 294], "yaw": -32, "covers_cm": 1040,
                           "clearance": {"min": [-40, 0, -30], "max": [40, 50, 24]}}],
            },
            earth_quartz_room("gray-chamber-corner", ["0x02970000"],
                             ["0x0800017A", "0x0800017B", "0x08000034"],
                             [("high-bank", "quartz_pocket", [-480, 310, 455], -90)], covers_cm=900),
            *passage_quartz_rooms("descent", ["0x012A0000"],
                                  [("lower-bank", "quartz_pocket", [245, 265, -182], 90)], covers_cm=600),
            *passage_quartz_rooms("four-way", [f"0x0126000{part}" for part in range(5)],
                                  [("crossing-vault", "ceiling_quartz", [110, -120, 399], 28),
                                   ("diagonal-bank", "quartz_pocket", [-344, 346, 262], -135)], covers_cm=450),
            *passage_quartz_rooms("bend", ["0x01280000"],
                                  [("quartz-pocket", "quartz_pocket", [-373, -373, 280], -45)], covers_cm=420),
        ],
    },
}

def mines_passage_lights():
    finishes = (0x34, 0x135, 0x136, 0x137, 0x138)

    def lanterns(height, stagger):
        # Hook into the continuous bank plates, between the optional ties.
        return [{"id": name, "kind": "mine_lantern", "location": [side * 151, side * stagger, height],
                 "yaw": side * 12, "covers_cm": 375}
                for side, name in ((1, "right-plate"), (-1, "left-plate"))]

    # Hang the lamp on the long outside wall where it can reach both arms.
    # A torch beyond the bend can be visible to the room but hidden from
    # the approach. Keep the two torch seats as clearance fallbacks.
    elbow = citadel_room("mine-elbow", 0x0111, (0, 1), finishes, [
        {"id": "outer-bend", "kind": "mine_bracket", "location": [-215, 119, 205],
         "yaw": 180, "covers_cm": 335},
        citadel_torch("turn", -75, 162, 155, 180),
        citadel_torch("opposite", 162, -45, 155, 90, priority=1),
    ])
    straight = citadel_room("mine-passage", 0x0107, (0,), finishes, [
        *lanterns(279, 57),
        citadel_torch("wall", 162, 80, 155, 90),
        citadel_torch("opposite", -162, -80, 155, -90, priority=1),
    ])
    # At mid-run the tread is three metres below the placement origin.
    descent = citadel_room("mine-descent", 0x0108, (0,), (0x135, 0x136, 0x137, 0x138), [
        *lanterns(-23, 0),
        citadel_torch("wall", 162, 0, -145, 90),
        citadel_torch("opposite", -162, 0, -145, -90, priority=1),
    ])
    # StoneAndTimber shares both cuts. Tomb also uses this same descent.
    straight["finish_cells"][0]["without"] = ["0x08000167"]
    descent["finish_cells"][0]["without"] = ["0x08000167", "0x080004EA"]
    # The wider excavation flares to 2.67 m either side at shoulder
    # height. Sink the bracket plate into that bank, clear of the ties.
    def bracket(name, x, y, z, yaw):
        return {"id": name, "kind": "mine_bracket", "location": [x, y, z],
                "yaw": yaw, "covers_cm": 485}

    # The middle facet owns both joints. One bracket on the broad outer
    # bank suffices unless retail already lights the bend from any part.
    curve = citadel_room("mine-curve", 0x00FF, (2, 0, 1), finishes, [
        bracket("outer-curve", -92, 61, 199, 41.6)])
    # StoneAndTimber owns the first mouth and Tomb uses the middle.
    for part in curve["finish_cells"]:
        part["without"] = ["0x08000167", "0x080004EA"]
    wide = citadel_room("mine-wide", 0x0129, (0,), finishes, [
        bracket("west", -214, 0, 199, -90), bracket("east", 214, 0, 199, 90)])
    grade = citadel_room("mine-wide-grade", 0x012A, (0,), (0x135, 0x136, 0x137, 0x138, 0xDF), [
        bracket("east", 214, 0, -101, 90), bracket("west", -214, 0, -101, -90)])
    forks = [citadel_room(f"mine-fork-{shape:x}", shape, (0,), finishes, [
        bracket("back", 0, -214, 199, 0)]) for shape in (0x0181, 0x0183)]
    mouth = citadel_room("mine-taper", 0x017F, (4,), (0x135, 0x136, 0x137, 0x138, 0x139), [
        bracket("east", 214, -273, 199, 90), bracket("west", -214, -273, 199, -90)])
    turn = citadel_room("mine-wide-turn", 0x0125, (0,), finishes, [
        bracket("outside", -177, -174, 199, 23)])
    crossing = citadel_room("mine-wide-crossing", 0x0126, (0,), finishes, [
        bracket("corner", 314, -314, 199, 45), bracket("opposite", -314, 314, 199, -135)])
    # The brackets are nearly nine metres apart. One pool misses the
    # opposing pair of exits. Both still yield to retail lights and props.
    crossing["minimum"] = 2
    # These cuts also carry both Earthen palettes. Their light rooms
    # have first claim unless the selectors are explicitly disjoint.
    for room in (wide, grade, mouth, turn, crossing, *forks):
        room["finish_cells"][0]["without"] = ["0x0800017A", "0x08000245"]
    return [elbow, curve, straight, descent, wide, grade, mouth, turn, crossing, *forks]


def mine_gallery_light(name, shape, wall):
    # Wall brackets reach back 47 cm from the ring to the post. The
    # wall-less deck gets a lowering chain only under the six-metre cap.
    anchor = {"shape": shape, "surfaces": ["0x0800013B"]}
    if wall:
        anchor["surfaces"].append("0x08000134")
        slots = [{"id": post, "kind": "mine_bracket", "location": [-436, y, 210],
                  "yaw": -90, "covers_cm": 510} for post, y in (("near-post", -353), ("far-post", 353))]
    else:
        anchor["without"] = ["0x08000114"]  # StoneAndTimber's pier hall.
        # Centre the sheave (12 cm from the lamp, scaled and turned) under the timber.
        slots = [{"id": "windlass", "kind": "mine_hoist", "location": [-14, -7, 375],
                  "yaw": 27, "covers_cm": 650}]
    return {
        # The opposite ends of a wall bay are seven metres apart. A single
        # lantern leaves a dark break between bays when its neighbours face away.
        "id": name, "selector": "finish_room", "minimum": 2 if wall else 1, "visible_lights_only": True,
        "finish_cells": [anchor, {"shape": "0x00CA0000", "surfaces": ["0x0800041C"]}],
        "slots": slots,
    }


MINES_ROOT = "/Game/Mattekar/Rendition/WorldArt/Dungeons/Mines/"
MINES = {
    "path": MINES_ROOT + "DA_Mines",
    "frame_member": CITADEL + "SM_timber_post",
    "broken_timber": MINES_ROOT + "SM_BrokenTimber",
    "frame_finish": MINES_ROOT + "M_MineFrame",
    "bank_finish": MINES_ROOT + "M_BankedEarth",
    "passage_corner": MINES_ROOT + "SM_MineCorner",
    "passage_door_frame": MINES_ROOT + "SM_PassageDoorFrame",
    "retaining_boards": MINES_ROOT + "SM_RetainingBoards",
    "ramp_cleats": MINES_ROOT + "SM_RampCleats",
    "bank_scree": MINES_ROOT + "SM_BankScree",
    "gallery_spoil": MINES_ROOT + "SM_GallerySpoil",
    "lamp_bracket": MINES_ROOT + "SM_LampBracket",
    "lamp_hoist": MINES_ROOT + "SM_LampHoist",
    "lamp_hoist_mount": MINES_ROOT + "SM_LampHoistMount",
    "earth_threshold": MINES_ROOT + "SM_EarthThreshold",
    # Shape, wall, deck, upper storey, paired flat roof. The lid alone is shared by other kits.
    "frame_bays": [
        (0x000C0000, 0x08000134, 0x0800013B, False, False),
        (0x00440000, 0x08000134, 0x0800013B, False, False),
        (0x00450000, 0x080004E8, 0x0800041C, True, False),
        *((shape << 16, 0x08000134, 0x0800013B, False, True)
           for shape in (0x70, 0x8A, 0x94, 0xCB, 0xD8, 0x16E)),
        (0x00650000, 0, 0x0800013B, False, True),  # Open deck beneath a gallery lid.
        (0x00CA0000, 0, 0x0800041C, True, True),
        (0x016D0000, 0, 0x0800041C, True, True),  # Raised return over the diagonal wall.
    ],
    # Follow the wall lifts from a foot to a shared lid or a walled upper storey.
    "shaft_bays": [
        *((shape << 16, 0x08000134, 0x0800013B, False) for shape in (0x53, 0x56, 0x59)),
        *((shape << 16, 0x08000134, 0, False) for shape in (0x55, 0x64)),
        *((shape << 16, 0x080004E8, 0x0800041C, True) for shape in (0x54, 0x5A, 0x63)),
    ],
    # Straights, slopes, returns, tees and crossings. Match both wall courses,
    # tread and lid together since the passage shapes recur in other kits.
    "passage_bays": [
        (shape, 0x08000138, 0x08000135, 0x08000136, 0x08000137)
        for shape in (0x00FF0000, 0x00FF0001, 0x00FF0002,
                      0x01070000, 0x01080000, 0x01110000, 0x01110001,
                      0x01100000, 0x01100001, 0x00EC0000, 0x00EC0001, 0x00EC0002, 0x017F0003)
    ],
    # Broad vaulted corridors, with a separate arm at each opening. The
    # square end of the reducer uses the supported hall section above.
    "splayed_bays": [
        ((shape << 16) | part, 0x08000138, 0x08000135, 0x08000136, 0x08000137)
        for shape, parts in ((0x0129, (0,)), (0x012A, (0,)), (0x0125, range(3)),
                             (0x0126, range(5)), (0x0181, range(4)), (0x0183, range(4)),
                             (0x017F, (0, 1, 2, 4)))
        for part in parts
    ],
    "lighting": {
        "schema": "mattekar.dungeon-light-rules.v1",
        "retail_lights_first": True,
        "rules": [
            mine_gallery_light("mine-gallery", "0x00D80000", wall=True),
            mine_gallery_light("mine-gallery-interior", "0x00650000", wall=False),
            {
                "id": "mine-shaft", "selector": "mine_shaft", "minimum": 2,
                "slots": [
                    {"id": "foot-door", "kind": "mine_bracket", "location": [436, -202, 210],
                     "yaw": 90, "covers_cm": 550},
                    {"id": "foot-passage", "kind": "mine_bracket", "location": [-436, 202, 210],
                     "yaw": -90, "covers_cm": 550},
                    {"id": "lip", "kind": "mine_bracket", "location": [-436, -202, 210],
                     "yaw": -90, "covers_cm": 550},
                    # Local to the underside of the corner bearing, with the pulley centred over the ring.
                    {"id": "corner", "kind": "mine_hoist", "location": [-16, 0, -200],
                     "yaw": 0, "covers_cm": 650},
                    {"id": "cap", "kind": "mine_hoist", "location": [-14, -7, -245],
                     "yaw": 27, "covers_cm": 650},
                    # Between the retail corner frames, clear of both crossing doors.
                    {"id": "cap-wall", "kind": "mine_bracket", "location": [0, -455, 210],
                     "priority": 10, "yaw": 0, "covers_cm": 550},
                ],
            },
            {
                # The two posts flanking a square corner share one oil lantern.
                "id": "mine-gallery-corner", "selector": "finish_room", "minimum": 1, "visible_lights_only": True,
                "finish_cells": [
                    {"shape": "0x00940000", "surfaces": ["0x0800013B", "0x08000134"],
                     "without": ["0x08000114", "0x08000174"]},  # Stone and Timber and Tomb landings.
                    {"shape": "0x00CA0000", "surfaces": ["0x0800041C"]},
                ],
                "slots": [
                    {"id": "back-post", "kind": "mine_bracket", "location": [-436, -353, 210],
                     "yaw": -90, "covers_cm": 510},
                    {"id": "side-post", "kind": "mine_bracket", "location": [-353, -436, 210],
                     "yaw": 0, "covers_cm": 510},
                ],
            },
            {
                # Project 64 cm out from the middle post along the wall normal.
                "id": "mine-gallery-return", "selector": "finish_room", "minimum": 1, "visible_lights_only": True,
                "finish_cells": [
                    {"shape": "0x016E0000", "surfaces": ["0x0800013B", "0x08000134"], "without": ["0x08000114"]},
                    {"shape": "0x016D0000", "surfaces": ["0x0800041C"]},
                ],
                "slots": [{"id": "corner-lantern", "kind": "mine_bracket", "location": [45, 45, 210],
                           "yaw": -45, "covers_cm": 560}],
            }, {
                # Pair the jamb torch with a reachable lamp on the opposite
                # structural post. Keep the two sides independently blockable.
                "id": "mine-gallery-mouth", "selector": "finish_room", "minimum": 2, "visible_lights_only": True,
                "finish_cells": [
                    {"shape": "0x00CB0000", "surfaces": ["0x0800013B", "0x08000134"], "without": ["0x08000174"]},
                    {"shape": "0x00CA0000", "surfaces": ["0x0800041C"]},
                ],
                "slots": [citadel_torch("jamb", -492, -240, 235, -90),
                          {"id": "opposite-post", "kind": "mine_bracket", "location": [-436, 353, 210],
                           "yaw": -90, "covers_cm": 510}],
            }, {
                "id": "mine-gallery-exit", "selector": "finish_room", "minimum": 1, "visible_lights_only": True,
                "finish_cells": [
                    # Leave the tomb variant of this corner to its own lamp rule.
                    {"shape": "0x00700000", "surfaces": ["0x0800013B", "0x08000134"], "without": ["0x08000174"]},
                    {"shape": "0x00CA0000", "surfaces": ["0x0800041C"]},
                ],
                "slots": [citadel_torch("doorway", -492, -240, 235, -90)],
            },
            *mines_passage_lights(),
        ],
    },
}

RECIPES = (ACADEMY_CORRIDORS, STONE_AND_TIMBER, EARTH_TUNNEL, MINES)

# The class is not Blueprint-exposed (no widget needs it), so Python reaches it, and its properties by their
# C++ names, through reflection.
RECIPE_CLASS = "/Script/AcBridge.AcDungeonRecipe"


def _load(path, kind):
    asset = unreal.load_asset(path)
    if not isinstance(asset, kind):
        raise RuntimeError(f"dungeon recipe input missing or not a {kind.__name__}: {path}")
    return asset


def write(recipe):
    """Create or update one saved recipe, then save it."""
    path = recipe["path"]
    recipe_class = unreal.load_class(None, RECIPE_CLASS)
    if recipe_class is None:
        raise RuntimeError(f"{RECIPE_CLASS} is not loaded (build the AcBridge module)")
    asset = unreal.load_asset(path)
    if asset is not None and asset.get_class() != recipe_class:
        raise RuntimeError(f"{path} exists but is not a dungeon recipe")
    if asset is None:
        folder, name = path.rsplit("/", 1)
        factory = unreal.DataAssetFactory()
        factory.set_editor_property("data_asset_class", recipe_class)
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, recipe_class, factory)
        if asset is None:
            raise RuntimeError(f"cannot create dungeon recipe {path}")
    asset.set_editor_property("WallSurfaces", list(recipe.get("wall_surfaces", [])))
    asset.set_editor_property("Strips", [_load(strip, unreal.StaticMesh) for strip in recipe.get("strips", [])])
    # Every field is optional: a recipe with no floor surfaces needs no floor donor or backing.
    floors = list(recipe.get("floor_surfaces", []))
    asset.set_editor_property("FloorSurfaces", floors)
    asset.set_editor_property("Floor", _load(recipe["floor"], unreal.StaticMesh) if floors else None)
    asset.set_editor_property("FloorFirstLevel", recipe.get("floor_first_level", 0))
    asset.set_editor_property("FloorBacking", _load(recipe["floor_backing"], unreal.MaterialInterface) if floors else None)
    asset.set_editor_property("SkipShellTags", [unreal.Name(tag) for tag in recipe.get("skip_shell_tags", [])])
    finish = recipe.get("wall_finish")
    asset.set_editor_property("WallFinish", _load(finish, unreal.MaterialInterface) if finish else None)
    # Resize the typed property to get native structs without exposing them to Blueprint.
    bays = asset.get_editor_property("FrameBays")
    layouts = [(*bay, 0, 0) for bay in recipe.get("frame_bays", [])]
    first_shaft = len(layouts)
    layouts.extend((shape, wall, deck, upper, False, 0, 0)
                   for shape, wall, deck, upper in recipe.get("shaft_bays", []))
    after_shaft = len(layouts)
    layouts.extend((shape, wall, deck, False, False, upper_wall, roof)
                   for shape, wall, deck, upper_wall, roof in recipe.get("passage_bays", []))
    first_splayed = len(layouts)
    layouts.extend((shape, wall, deck, False, False, upper_wall, roof)
                   for shape, wall, deck, upper_wall, roof in recipe.get("splayed_bays", []))
    bays.resize(len(layouts))
    for index, (shape, wall, deck, upper, flat_roof, upper_wall, roof) in enumerate(layouts):
        bay = bays[index]
        bay.set_editor_property("Shape", shape)
        bay.set_editor_property("Wall", wall)
        bay.set_editor_property("Deck", deck)
        bay.set_editor_property("bUpper", upper)
        bay.set_editor_property("bFlatRoof", flat_roof)
        bay.set_editor_property("bShaft", first_shaft <= index < after_shaft)
        bay.set_editor_property("bSplayed", index >= first_splayed)
        bay.set_editor_property("UpperWall", upper_wall)
        bay.set_editor_property("Roof", roof)
        bays[index] = bay
    asset.set_editor_property("FrameBays", bays)
    asset.set_editor_property("FrameMember", _load(recipe["frame_member"], unreal.StaticMesh) if bays else None)
    broken = recipe.get("broken_timber")
    asset.set_editor_property("BrokenTimber", _load(broken, unreal.StaticMesh) if broken else None)
    frame_finish = recipe.get("frame_finish")
    asset.set_editor_property("FrameFinish", _load(frame_finish, unreal.MaterialInterface) if frame_finish else None)
    asset.set_editor_property("BankFinish", _load(recipe["bank_finish"], unreal.MaterialInterface) if bays else None)
    corner = recipe.get("passage_corner")
    asset.set_editor_property("PassageCorner", _load(corner, unreal.StaticMesh) if corner else None)
    surround = recipe.get("passage_door_frame")
    asset.set_editor_property("PassageDoorFrame", _load(surround, unreal.StaticMesh) if surround else None)
    boards = recipe.get("retaining_boards")
    asset.set_editor_property("RetainingBoards", _load(boards, unreal.StaticMesh) if boards else None)
    cleats = recipe.get("ramp_cleats")
    asset.set_editor_property("RampCleats", _load(cleats, unreal.StaticMesh) if cleats else None)
    scree = recipe.get("bank_scree")
    asset.set_editor_property("BankScree", _load(scree, unreal.StaticMesh) if scree else None)
    spoil = recipe.get("gallery_spoil")
    asset.set_editor_property("GallerySpoil", _load(spoil, unreal.StaticMesh) if spoil else None)
    threshold = recipe.get("earth_threshold")
    asset.set_editor_property("EarthThreshold", _load(threshold, unreal.StaticMesh) if threshold else None)
    asset.set_editor_property("CeilingSurfaces", list(recipe.get("ceiling_surfaces", [])))
    asset.set_editor_property("CeilingPieces", [_load(piece, unreal.StaticMesh) for piece in recipe.get("ceiling_pieces", [])])
    asset.set_editor_property("CeilingPieceHeight", float(recipe.get("ceiling_piece_height", 600.0)))
    # The light rules are JSON text on the asset (AcDungeonLightRules::Parse); the run-time reader rejects a misspelt field.
    lighting = recipe.get("lighting")
    asset.set_editor_property("Lighting", json.dumps(lighting, indent=1) if lighting else "")
    # The editor cannot save a package during PIE, but setting the properties already reaches a running PIE: the
    # dungeon dressing reloads an edited recipe at once. So a PIE run previews the edit; run again with PIE
    # stopped to save it.
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world() is not None:
        unreal.log(f"[dungeon-recipes] applied {path} to the running PIE, unsaved: stop PIE and run again to save it")
        return asset
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, only_if_is_dirty=False):
        raise RuntimeError(f"cannot save dungeon recipe {path}")
    unreal.log(f"[dungeon-recipes] saved {path}")
    return asset


def write_all():
    return [write(recipe) for recipe in RECIPES]


if __name__ == "__main__":
    write_all()
