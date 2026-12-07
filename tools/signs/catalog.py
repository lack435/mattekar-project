"""The retail signs the sign pipeline remasters, and how their art is found in the player's DATs.

Every town has its own banner Setup (0x020006D7-0x020006F1; 0x020006E0 is unused) on one of three cultural
constructions: Sho towns a carved stone marker, Gharu'ndim towns a carved wooden plaque in an iron arch,
Aluvian towns a cloth banner with an illuminated initial. A banner's own art is the drawn surface no other banner
uses (the frame, post and cloth surfaces are shared); in UE each surface is a material slot named surface_<id>, so
a remastered texture is applied by that surface id.
"""
import json
import re

# (setup, town, culture). Towns from the ACE world database's weenie names for each setup.
TOWN_BANNERS = (
    ('0x020006D7', 'Baishi', 'sho'), ('0x020006D8', 'Hebian-to', 'sho'), ('0x020006D9', 'Lin', 'sho'),
    ('0x020006DA', 'Mayoi', 'sho'), ('0x020006DB', 'Nanto', 'sho'), ('0x020006DC', 'Sawato', 'sho'),
    ('0x020006DD', 'Shoushi', 'sho'), ('0x020006DE', 'Tou-Tou', 'sho'), ('0x020006DF', 'Yanshi', 'sho'),
    ('0x020006E1', 'Al-Arqas', 'gharundim'), ('0x020006E2', 'Al-Jalima', 'gharundim'),
    ('0x020006E3', 'Khayyaban', 'gharundim'), ('0x020006E4', "Qalaba'r", 'gharundim'),
    ('0x020006E5', 'Samsur', 'gharundim'), ('0x020006E6', 'Tufa', 'gharundim'), ('0x020006E7', 'Uziz', 'gharundim'),
    ('0x020006E8', 'Yaraq', 'gharundim'), ('0x020006E9', 'Zaikhal', 'gharundim'),
    ('0x020006EA', 'Arwic', 'aluvian'), ('0x020006EB', 'Cragstone', 'aluvian'), ('0x020006EC', 'Dryreach', 'aluvian'),
    ('0x020006ED', 'Eastham', 'aluvian'), ('0x020006EE', 'Glenden Wood', 'aluvian'),
    ('0x020006EF', 'Holtburg', 'aluvian'), ('0x020006F0', 'Lytelthorpe', 'aluvian'),
    ('0x020006F1', 'Rithwic', 'aluvian'),
)
CULTURES = ('sho', 'gharundim', 'aluvian', 'shop', 'scroll', 'portrait')

# Shop signs all hang on one rig, Setup 0x02000290; the server picks the shop's face with a ClothingBase whose
# texture change replaces the rig's default face texture (0x0500136F) with the shop's own 64x64 emblem. A shop
# sign is keyed by that face texture (a 0x05 SurfaceTexture), the id the game's texture override carries.
# (ClothingBase, shop), from the ACE world database's names for the weenies using each ClothingBase; 0x100000C7
# (an unplaced bulletin board) is not a shop face. Danby's Outpost (0x100002D3) is a hand-lettered name board on
# the same rig, not an emblem, but its face swaps the same way.
SHOP_RIG = '0x02000290'
NOTICE_BOARD_FACE = '0x0500136F'
SHOP_SIGNS = (
    ('0x100000C8', 'Grocer'), ('0x100000C9', 'Healer'), ('0x100000CE', 'Tavern'), ('0x100000C6', 'Fletcher'),
    ('0x100000C5', 'Armorer'), ('0x100000CB', 'Jeweler'), ('0x100000D4', 'Tailor'), ('0x100000D5', 'Archmage'),
    ('0x100000CC', 'Scribe'), ('0x100000CF', 'Ten Ox House'), ('0x100000D0', 'The Leaping Stallion'),
    ('0x100002D3', "Danby's Outpost"),
)

# The Town Network's destination scrolls: one Setup per destination, a parchment panel between two wooden
# rods (shared surface 0x0800122B) whose name panel (a 256x128 surface of its own) names the town. A retail
# light marker hangs about a metre in front of each. (setup, destination, name surface), from the ACE world
# database's names for the weenies placed in landblock 0x0007.
TOWN_NETWORK_SCROLLS = (
    ('0x02001979', 'Yanshi', '0x080015AE'),
    ('0x0200197A', 'Stonehold', '0x080015AF'),
    ('0x0200197B', 'Plateau Village', '0x080015B0'),
    ('0x0200197C', 'Yaraq', '0x080015B1'),
    ('0x0200197D', 'Samsur', '0x080015B2'),
    ('0x0200197E', 'Al-Arqas', '0x080015B3'),
    ('0x0200197F', "Qalaba'r", '0x080015B4'),
    ('0x02001980', 'Khayyaban', '0x080015B5'),
    ('0x02001981', 'Xarabydun', '0x080015B6'),
    ('0x02001982', 'Uziz', '0x080015B7'),
    ('0x02001983', 'Zaikhal', '0x080015B8'),
    ('0x02001984', 'Tufa', '0x080015B9'),
    ('0x02001985', 'Al-Jalima', '0x080015BA'),
    ('0x02001986', 'Marketplace', '0x080015BB'),
    ('0x02001987', 'Facility Hub', '0x080015BC'),
    ('0x02001988', 'Shoushi', '0x080015BD'),
    ('0x02001989', 'Tou-Tou', '0x080015BE'),
    ('0x0200198A', 'Mayoi', '0x080015BF'),
    ('0x0200198B', 'Nanto', '0x080015C0'),
    ('0x0200198C', 'Lin', '0x080015C1'),
    ('0x0200198D', 'Baishi', '0x080015C2'),
    ('0x0200198E', 'Hebian-to', '0x080015C3'),
    ('0x0200198F', 'Kara', '0x080015C4'),
    ('0x02001990', 'Sawato', '0x080015C5'),
    ('0x02001991', 'Sanamar', '0x080015C6'),
    ('0x02001992', 'Bluespire', '0x080015C7'),
    ('0x02001993', 'Redspire', '0x080015C8'),
    ('0x02001994', 'Greenspire', '0x080015C9'),
    ('0x02001995', 'Westwatch', '0x080015CA'),
    ('0x02001996', 'Ahurenga', '0x080015CB'),
    ('0x02001997', 'Linvak Tukal', '0x080015CC'),
    ('0x02001998', 'Neydisa', '0x080015CD'),
    ('0x02001999', 'Eastwatch', '0x080015CE'),
    ('0x0200199A', 'Kryst', '0x080015CF'),
    ('0x0200199B', 'Holtburg', '0x080015D0'),
    ('0x0200199C', 'Arwic', '0x080015D1'),
    ('0x0200199D', 'Cragstone', '0x080015D2'),
    ('0x0200199E', 'Rithwic', '0x080015D3'),
    ('0x0200199F', 'Lytelthorpe', '0x080015D4'),
    ('0x020019A0', 'Eastham', '0x080015D5'),
    ('0x020019A1', 'Glenden Wood', '0x080015D6'),
    ('0x020019A2', 'Dryreach', '0x080015D7'),
    ('0x020019E5', 'Timaru', '0x08001622'),
    ('0x020019E6', 'Freehold', '0x08001623'),
    ('0x020019E7', "Oolatonga's Refuge", '0x08001624'),
    ('0x020019E8', "Danby's Outpost", '0x08001625'),
    ('0x020019E9', 'Fort Tethana', '0x08001626'),
    ('0x020019EA', 'Fiun Outpost', '0x08001627'),
    ('0x020019EB', 'Silyun', '0x08001628'),
    ('0x020019EE', 'Sho', '0x08001629'),
    ('0x020019EF', 'Aluvian', '0x0800162A'),
    ('0x020019F0', 'Annex', '0x0800162B'),
    ('0x020019F2', "Gharu'ndim", '0x0800162D'),
)

# The Town Network's creature and landmark signs: a carved wooden picture frame (shared surface 0x080015E3)
# around a 256x512 canvas portrait of the creature or place (its own surface). Sixteen hang on a landscape
# frame, 2 m by 1 m, and their texture is stored a quarter-turn round: the upright rotation (PIL degrees) turns
# it to how the game shows it, and the pipeline works on that upright picture. (setup, subject, picture
# surface, upright rotation).
TOWN_NETWORK_PORTRAITS = (
    ('0x020019A4', 'Drudge', '0x080015E4', 0),
    ('0x020019A5', 'Sclavus', '0x080015E5', 0),
    ('0x020019A6', 'Skeleton', '0x080015E6', 0),
    ('0x020019A7', 'Virindi', '0x080015E7', 0),
    ('0x020019A8', 'Wisp', '0x080015E8', 0),
    ('0x020019A9', 'Zefir', '0x080015E9', 0),
    ('0x020019AA', 'Banderling', '0x080015EA', 0),
    ('0x020019AB', 'Eater', '0x080015EB', 0),
    ('0x020019AC', 'Fiun', '0x080015EC', 0),
    ('0x020019AD', 'Mite', '0x080015ED', 0),
    ('0x020019AE', 'Moar', '0x080015EE', 0),
    ('0x020019AF', 'Moarsman', '0x080015EF', 0),
    ('0x020019B0', 'Niffis', '0x080015F0', 0),
    ('0x020019B1', 'Ruschk', '0x080015F1', 0),
    ('0x020019B2', 'Sleech', '0x080015F2', 0),
    ('0x020019B3', 'Undead', '0x080015F3', 0),
    ('0x020019B4', 'Shreth', '0x080015F4', -90),
    ('0x020019B5', 'Slithis', '0x080015F5', -90),
    ('0x020019B6', 'Mukkir', '0x080015F6', -90),
    ('0x020019B7', 'Remoran', '0x080015F7', -90),
    ('0x020019B8', 'Phyntos Wasp', '0x080015F8', -90),
    ('0x020019B9', 'Golem', '0x080015F9', 0),
    ('0x020019BA', 'Gromnie', '0x080015FB', -90),
    ('0x020019BB', 'Mattekar', '0x080015FC', -90),
    ('0x020019BC', 'Monouga', '0x080015FD', 0),
    ('0x020019BD', 'Penguin', '0x080015FE', 0),
    ('0x020019BE', 'Simulacrum', '0x080015FF', 0),
    ('0x020019BF', 'Siraluun', '0x08001600', 0),
    ('0x020019C0', 'Thrungus', '0x08001601', 0),
    ('0x020019C1', 'Ursuin', '0x08001602', 0),
    ('0x020019C2', 'Auroch', '0x08001603', -90),
    ('0x020019C3', 'Carenzi', '0x08001604', -90),
    ('0x020019C4', 'Crystal', '0x08001605', 0),
    ('0x020019C5', 'Grievver', '0x080015FA', 0),
    ('0x020019C6', 'Ghost', '0x08001606', 0),
    ('0x020019C7', 'Hollow Minion', '0x08001607', 0),
    ('0x020019C8', 'Isparian', '0x08001608', -90),
    ('0x020019C9', 'Idol', '0x08001609', 0),
    ('0x020019CA', "Knath'taed", '0x0800160A', -90),
    ('0x020019CB', 'Lugian', '0x0800160B', 0),
    ('0x020019CC', 'Margul', '0x0800160C', 0),
    ('0x020019CD', 'Marionette', '0x0800160D', 0),
    ('0x020019CE', 'Mosswart', '0x0800160E', 0),
    ('0x020019CF', 'Olthoi', '0x0800160F', 0),
    ('0x020019D0', 'Rat', '0x08001610', -90),
    ('0x020019D1', 'Rift', '0x08001611', 0),
    ('0x020019D2', 'Scarecrow', '0x08001612', 0),
    ('0x020019D3', 'Shadow', '0x08001613', 0),
    ('0x020019D4', 'Shark', '0x08001614', -90),
    ('0x020019D5', 'Snowman', '0x08001615', 0),
    ('0x020019D6', 'Statue', '0x08001616', 0),
    ('0x020019D7', 'Tusker', '0x08001617', 0),
    ('0x020019D8', 'Armoredillo', '0x08001618', -90),
    ('0x020019D9', 'Burun', '0x08001619', 0),
    ('0x020019DA', 'Chittick', '0x0800161A', -90),
    ('0x020019DB', 'Doll', '0x0800161B', 0),
    ('0x020019DC', 'Elemental', '0x0800161C', 0),
    ('0x020019DD', 'Gearknight', '0x0800161D', 0),
    ('0x020019DE', 'Tumerok', '0x0800161E', 0),
    ('0x020019DF', 'Cow', '0x0800161F', -90),
    ('0x020019F1', 'Chicken', '0x0800162C', 0),
    ('0x020019F3', 'Rabbit', '0x0800162E', 0),
)

_SURFACE_LINE = re.compile(r'^\s+surface\[\d+\] = (0x08[0-9A-F]{6})\s*$', re.MULTILINE)
_POLYGON_SURFACE = re.compile(r'\b(?:pos|neg)Surf=(0x08[0-9A-F]{6})\b')
_SURFACE_HEADER = re.compile(r'^=== surface (0x08[0-9A-F]{6}) ')
_TYPE = re.compile(r'^\s+Type\s+= (\w+)')
_EXPORTED = re.compile(r'^\s+-> (\S+\.png)')


def hex_id(text):
    """A DAT id in the catalog's spelling (0x0800ABCD)."""
    return f'0x{int(text, 16):08X}'


def setup_surfaces(inspect_text):
    """The surfaces a Setup's parts draw, in their listed order, from `datpipe inspect <setup>`: a surface counts
    only when a polygon uses it. A GfxObj can list a surface no polygon draws -- each Gharu'ndim banner lists a
    clip-map medallion that neither retail nor the remaster ever shows -- and remastering one is wasted work."""
    drawn = set(_POLYGON_SURFACE.findall(inspect_text))
    return [surface for surface in _SURFACE_LINE.findall(inspect_text) if surface in drawn]


def surface_textures(inspect_surface_text):
    """{surface: {'type', 'png'}} from `datpipe inspect-surface ...`: each surface's type and the first PNG
    datpipe decoded for it (the texture datpipe itself uses)."""
    found, current = {}, None
    for line in inspect_surface_text.splitlines():
        if match := _SURFACE_HEADER.match(line):
            current = found.setdefault(match.group(1), {'type': '', 'png': ''})
        elif current is not None and (match := _TYPE.match(line)):
            current['type'] = match.group(1)
        elif current is not None and not current['png'] and (match := _EXPORTED.match(line)):
            current['png'] = match.group(1)
    return found


def own_surfaces(surfaces_by_setup):
    """{setup: [surfaces no other setup in the set uses]}: each banner's own art."""
    users = {}
    for setup, surfaces in surfaces_by_setup.items():
        for surface in set(surfaces):
            users.setdefault(surface, set()).add(setup)
    return {setup: [surface for surface in dict.fromkeys(surfaces) if users[surface] == {setup}]
            for setup, surfaces in surfaces_by_setup.items()}


def face_texture(texture_changes_json):
    """The shop's face texture (0x05...) from `datpipe item-texture-changes <clothing base> <rig>`: the one
    texture change on the rig's part 0."""
    changes = json.loads(texture_changes_json)['texture_changes']
    if len(changes) != 1:
        raise ValueError(f'expected one texture change, got {len(changes)}')
    return f"0x{changes[0]['new']:08X}"
