"""Which retail item icons to remaster next: a visibility ranking from an ACE world database dump, and the
recolour families among the icons.

An icon's score is how often players see it: three points for each vendor that stocks an item using it, one for
each item definition (weenie) using it. Only carried items count: fixed world objects (houses, signs, chests --
the Stuck property), creatures, portals, life stones, services and untyped weenies are left out, as are the
inventory's own chrome icons and icons that are not 32x32.

A recolour family is a set of icons with the same outline whose shading matches (a spell scroll in fourteen
colours, a staff in six woods): retail recoloured one render. The ranking reports the families, and a batch takes a
family whole: one master, generated, and every member that is a recolour of it (derive.same_render), derived from
it (derive.py). A family member that recolours no master (a scroll with a symbol of its own) waits for a later batch.

Spell icons have a ranking of their own (spells): how many spells in the retail spell table use each icon.

The dump is the ACE world database in out/ace-world/; tools/ace_world.py finds it and says where it comes from.
"""
import collections
import re

import numpy as np
from PIL import Image

from tools.ace_world import NUMBER_ROW, STRING_ROW, inserts, unescape

# ACE ItemType flags of things a player does not carry: Creature, Service, LifeStone. Fixed objects of any type
# (world portals among them) are Stuck.
NOT_CARRIED = 0x10 | 0x100000 | 0x10000000
VENDOR_WEIGHT = 3
# Shading correlation over the shared outline above which two icons are one render recoloured.
FAMILY_CORRELATION = 0.85
# Outlines this small (a speck, an empty slot) are not compared.
MIN_OUTLINE_PIXELS = 20

_DID_PROPERTY, _NAME_PROPERTY, _ITEM_TYPE_PROPERTY, _STUCK_PROPERTY = '8', '1', '1', '1'
_CLOTHING_BASE_PROPERTY = '7'  # PropertyDataId.ClothingBase: the ClothingTable a looted or dyed item recolours from
_SHOP_DESTINATION = 4  # weenie_properties_create_list destination: a vendor's shop inventory
# A boolean is one raw byte in quotes: '\0' (escaped) for false, the byte 0x01 for true.
_BOOL_ROW = re.compile(r"\((\d+),(\d+),(\d+),'(\\0|[^'\\]*)'\)")
_FALSE = '\\0'
_CREATE_ROW = re.compile(r"\((\d+),(\d+),(\d+),(\d+),(-?\d+),")
# A spell name's level suffix (Strength Other VI), dropped so a spell icon's names are its spell families.
_LEVEL = re.compile(r'\s+(?:[IVX]+|Self|Other)(?:\s+[IVX]+)?$')


def parse(dump):
    """{weenie id: {'icon', 'name', 'type', 'vendors', 'stuck', 'clothing_base'}} for every weenie with an icon;
    clothing_base is 0 for a weenie without a ClothingTable."""
    icons, names, types, vendors, stuck, clothing = {}, {}, {}, collections.Counter(), set(), {}
    for table, line in inserts(dump):
        if table == 'weenie_properties_d_i_d':
            for _, weenie, key, value in NUMBER_ROW.findall(line):
                if key == _DID_PROPERTY:
                    icons[int(weenie)] = int(value)
                elif key == _CLOTHING_BASE_PROPERTY:
                    clothing[int(weenie)] = int(value)
        elif table == 'weenie_properties_string':
            names.update((int(weenie), unescape(value)) for _, weenie, key, value in STRING_ROW.findall(line)
                         if key == _NAME_PROPERTY)
        elif table == 'weenie_properties_int':
            types.update((int(weenie), int(value)) for _, weenie, key, value in NUMBER_ROW.findall(line)
                         if key == _ITEM_TYPE_PROPERTY)
        elif table == 'weenie_properties_bool':
            stuck.update(int(weenie) for _, weenie, key, value in _BOOL_ROW.findall(line)
                         if key == _STUCK_PROPERTY and value != _FALSE)
        elif table == 'weenie_properties_create_list':
            for _, _, destination, weenie, _ in _CREATE_ROW.findall(line):
                if int(destination) & _SHOP_DESTINATION:
                    vendors[int(weenie)] += 1
    return {weenie: {'icon': icon, 'name': names.get(weenie, ''), 'type': types.get(weenie, 0),
                     'vendors': vendors.get(weenie, 0), 'stuck': weenie in stuck,
                     'clothing_base': clothing.get(weenie, 0)} for weenie, icon in icons.items()}


def clothing_icons(listing):
    """{clothing_base: [icon DIDs]} from datpipe's clothing_icons.json: every icon a ClothingTable gives a palette
    template."""
    return {table['clothing_base']: [entry['icon'] for entry in table['templates']] for table in listing['tables']}


def rank(weenies, retail_icons, excluded=frozenset(), clothing=None):
    """Carried-item icons, most seen first: [{'did', 'score', 'vendors', 'weenies', 'names'}].

    retail_icons maps a DID ('0x06001415') to its exported 32x32 retail image path; excluded DIDs (the
    inventory's chrome) are left out. clothing ({clothing_base: [icon DIDs]}, clothing_icons) adds the icons a
    weenie's ClothingTable gives its palette templates (#3992): a looted or dyed copy shows its template's icon,
    not the weenie's default one. Such an icon counts the weenie once and no vendors (a vendor stocks the default)."""
    totals = collections.defaultdict(lambda: {'vendors': 0, 'weenies': 0, 'names': collections.Counter()})
    for weenie in weenies.values():
        did = f"0x{weenie['icon']:08X}"
        if (weenie['stuck'] or not weenie['type'] or weenie['type'] & NOT_CARRIED or weenie['icon'] >> 24 != 0x06
                or did in excluded):
            continue
        total = totals[did]
        total['vendors'] += weenie['vendors']
        total['weenies'] += 1
        if weenie['name']:
            total['names'][weenie['name']] += 1
        for icon in set((clothing or {}).get(weenie.get('clothing_base', 0), ())):
            variant = f"0x{icon:08X}"
            if icon == weenie['icon'] or icon >> 24 != 0x06 or variant in excluded:
                continue
            totals[variant]['weenies'] += 1
            if weenie['name']:
                totals[variant]['names'][weenie['name']] += 1
    ranked = []
    for did, total in totals.items():
        path = retail_icons.get(did)
        if not path:
            continue
        with Image.open(path) as image:
            if image.size != (32, 32):
                continue
        ranked.append({'did': did, 'score': total['vendors'] * VENDOR_WEIGHT + total['weenies'],
                       'vendors': total['vendors'], 'weenies': total['weenies'],
                       'names': [name for name, _ in total['names'].most_common(3)]})
    ranked.sort(key=lambda row: (-row['score'], row['did']))
    return ranked


def spells(spell_table, retail_icons, excluded=frozenset()):
    """Spell icons, most used first: [{'did', 'score', 'names'}], score the number of spells using the icon and names
    its most common spell families. spell_table is datpipe's spell_table.json ('spells': [{'name', 'icon'}])."""
    totals = collections.defaultdict(collections.Counter)
    for spell in spell_table['spells']:
        did = f"0x{spell['icon']:08X}"
        if spell['icon'] >> 24 == 0x06 and did not in excluded:
            totals[did][_LEVEL.sub('', spell['name'].strip()) or spell['name']] += 1
    ranked = []
    for did, names in totals.items():
        path = retail_icons.get(did)
        if not path:
            continue
        with Image.open(path) as image:
            if image.size != (32, 32):
                continue
        ranked.append({'did': did, 'score': sum(names.values()), 'names': [name for name, _ in names.most_common(3)]})
    ranked.sort(key=lambda row: (-row['score'], row['did']))
    return ranked


# The Character window's groups, in the order it lists them.
CHARACTER_GROUPS = ('attributes', 'vitals', 'skills')


def character(character_icons, retail_icons, excluded=frozenset()):
    """The Character window's icons in the order it lists them (attributes, vitals, skills): [{'did', 'score',
    'names'}], score 0 (every one is on screen together). character_icons is datpipe's character_icons.json; an icon
    two entries share (a vital and its maximum) is listed once with both names."""
    names = {}
    for group in CHARACTER_GROUPS:
        for entry in character_icons[group]:
            did = f"0x{entry['icon']:08X}"
            if entry['icon'] >> 24 != 0x06 or did in excluded or did not in retail_icons:
                continue
            label = entry['name'].replace('_', ' ') or f"{group} {entry['id']}"
            names.setdefault(did, [])
            if label not in names[did]:
                names[did].append(label)
    return [{'did': did, 'score': 0, 'names': labels} for did, labels in names.items()]


def _luminance(pixels):
    return pixels[..., :3].astype(float) @ np.array([0.299, 0.587, 0.114])


def families(ranked, retail_icons, load=None):
    """{did: family leader DID} for every icon in a recolour family of two or more; the leader is the family's
    most-seen icon. Icons with the same outline are one family when their shading correlates. load(did) gives an
    icon as the pipeline sees it (a character icon keyed off its black ground) instead of its exported file."""
    outlines = collections.defaultdict(list)
    pixels = {}
    for row in ranked:
        image = load(row['did']) if load else Image.open(retail_icons[row['did']])
        image = np.asarray(image.convert('RGBA'))
        outline = image[..., 3] >= 128
        if outline.sum() >= MIN_OUTLINE_PIXELS:
            pixels[row['did']] = image
            outlines[outline.tobytes()].append(row['did'])
    leader = {}
    for dids in outlines.values():
        for index, did in enumerate(dids):  # in rank order, so the first of a family leads it
            if did in leader:
                continue
            outline = pixels[did][..., 3] >= 128
            shading = _luminance(pixels[did])[outline]
            for other in dids[index + 1:]:
                if other in leader:
                    continue
                other_shading = _luminance(pixels[other])[outline]
                if (shading.std() > 1 and other_shading.std() > 1
                        and np.corrcoef(shading, other_shading)[0, 1] >= FAMILY_CORRELATION):
                    leader.setdefault(did, did)
                    leader[other] = did
    return leader
