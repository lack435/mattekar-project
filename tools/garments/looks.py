"""Which looks of a garment's meshes a registration is for (ADR 0056 section 3): the texture sets the chosen items draw
them in, and the cloth colours those items can take.

Many robes share the Faran robe's meshes, and several its textures too (the Hoary Mattekar Robe among them): the client
tells those apart by colour alone. So a look carries, beside its texture set, a checksum of every colour ramp the items'
own clothing tables can put in one palette range (each palette template at each shade), without the ramps another item or
creature with the same textures is made in. A chosen item's own ramp and the ramps of its dyes always stay, so a
look-alike made in the very same one keeps the garment: `find` lists those.

    py -m tools.garments.payload_store looks --slug robe --item 5850 --item 5851 [...] --range 320,320

The runtime takes the same checksum of the palette the wearer draws with (AcWornGarments::ColorCheck).
"""
from __future__ import annotations

import struct
import subprocess
import zlib

from tools.garments import survey as garment_survey


def color_check(colors) -> str:
    """The checksum of a ramp of ARGB colours, alpha aside: CRC-32 over the little-endian colours, as
    AcWornGarments::ColorCheck takes it."""
    return f'0x{zlib.crc32(struct.pack(f"<{len(colors)}I", *(c & 0xFFFFFF for c in colors))):08X}'


def _shade_index(count, shade):
    """The palette a shade picks from a set (PalSet::GetPaletteID)."""
    return int((count - 1e-6) * min(max(shade, 0.0), 1.0))


def texture_sets(survey, clothing_base, entries):
    """The texture sets {old: new} a table draws a cut (its (part, GfxObj) entries) in, over every body. A texture the
    table keeps is listed as itself: another item may change it."""
    sets = []
    for setup in survey.tables.get(clothing_base, {}).get('setups', ()):
        swaps = {swap['part']: swap for swap in setup['swaps']}
        if all(part in swaps and int(gfx, 16) in (swaps[part]['gfxobj'], swaps[part]['drawn']) for part, gfx in entries):
            textures = {f'0x{old:08X}': f'0x{new:08X}' for part, _ in entries for old, new in swaps[part]['textures']}
            if textures and textures not in sets:
                sets.append(textures)
    return sets


def _shades(dat, clothing_base, color_range, run):
    listing = garment_survey._datpipe_json(
        dat, ['item-palette-shades', f'0x{clothing_base:08X}', *map(str, color_range)], run)
    return {entry['template']: [color_check(colors) for colors in entry['shades']] for entry in listing['templates']}


def find(survey, weenies, cuts, items, color_range, dat, dyes=(), run=subprocess.run):
    """The looks of cuts that items make: ({'checks', 'left_out', 'alike'}, a list of texture sets per cut). dyes are
    the palette templates a player dyes the items to. left_out and alike name the other weenies in the same textures
    whose own colours were dropped, or stay because an item or a dyed one looks the same."""
    chosen = [weenie for weenie in weenies if weenie['wcid'] in items and weenie.get('clothing_base')]
    missing = set(items) - {weenie['wcid'] for weenie in chosen}
    if missing:
        raise LookupError(f'no clothing table for item(s) {", ".join(map(str, sorted(missing)))}')
    tables = {weenie['clothing_base'] for weenie in chosen}
    per_cut = []
    for entries in cuts:
        sets = []
        for table in sorted(tables):
            sets += [found for found in texture_sets(survey, table, entries) if found not in sets]
        per_cut.append(sets)
    shades = {}

    def own(weenie):
        table, template = weenie['clothing_base'], weenie.get('palette_template')
        if table not in shades:
            shades[table] = _shades(dat, table, color_range, run)
        ramps = shades[table].get(template)
        return ramps[_shade_index(len(ramps), weenie.get('shade') or 0.0)] if ramps else None

    kept = {own(weenie) for weenie in chosen} - {None}
    kept |= {check for table in tables for dye in dyes for check in shades[table].get(dye, ())}
    checks = {check for table in tables for ramps in shades[table].values() for check in ramps}
    left_out, alike = {}, {}
    for weenie in weenies:
        table = weenie.get('clothing_base')
        if weenie['wcid'] in items or table not in survey.tables:
            continue
        if not any(found in sets for entries, sets in zip(cuts, per_cut) if sets
                   for found in texture_sets(survey, table, entries)):
            continue
        check = own(weenie)
        if check in checks:
            (alike if check in kept else left_out).setdefault(check, []).append(
                f'{weenie["wcid"]} {weenie.get("name") or weenie["classname"]}')
    return {'checks': sorted(checks - set(left_out)), 'left_out': left_out, 'alike': alike}, per_cut
