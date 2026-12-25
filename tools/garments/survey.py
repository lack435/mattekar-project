"""Survey worn armour and clothing for remastering (ADR 0056, #4485): what a worn item swaps on a body, which
other items and creatures draw the same part GfxObjs, in which texture sets (materials), and which part groups
always travel together (garment candidates).

Reads two local files, neither committed: the DAT export `datpipe export-clothing-tables`
(out/garments/clothing_tables.json; `survey export` writes it) and the ACE weenie index (tools.ace_world). A part
is identified by the GfxObj the client draws (the export's `drawn`, the closest drawn degrade level), which is what a
retail part swap (read_object part_swaps) reports; a native session reports the table's `gfxobj`, so a remastered piece
is registered under both where they differ (tools.garments.wear).

    py -m tools.garments.survey export [--dat <dir>]
    py -m tools.garments.survey item <wcid> [--body <setup>]
    py -m tools.garments.survey gfxobj <0x01 id> [--body <setup>]
    py -m tools.garments.survey groups [--body <setup>] [--min-items N] [--limit N]
    py -m tools.garments.survey rank [--body <setup>] [--limit N]
    py -m tools.garments.survey ranges <wcid> [--body <setup>] [--template N] [--shade S] [--parts 0,1,...]

`ranges` lists the retail palette ranges a worn item's surfaces paint (ADR 0056 "Region tint", #4913), for a garment's
palette.json zones: the texels of every surface the item's swapped parts draw (`--parts` narrows them to the parts the
garment covers), texel-weighted as the runtime's MeasureTints weighs them, grouped by the item's sub-palettes (each a
PaletteSet the server picks one colour scheme from). Each sub-palette lists the `ranges` its surfaces paint (paste
them into a recipe's PALETTE zone), the ones they never touch, and its texels per 32-index chunk with the chunk's
colour in the item's own look (its weenie's palette template and shade, or --template and --shade): one sub-palette
can paint several features (the Gelidite Lord's cloth, trim and yoke share one), so `features` splits each range
where the colour ramp starts again from dark: a starting point for a zone's ranges, to be checked against the colours.
Texels outside every sub-palette follow the wearer's own colours (skin, hair) or none. `log` is the line
`ac.WornTint.Log 1` prints for the same look (`AC_WORN_TINT <payload> chunks ...`), to compare with a live one; the
live colours outside the item's ranges are the wearer's, not the item's base palette's. Reads the DATs through datpipe.

--ace-world points at another checkout's out/ace-world (a worktree has none). --body takes any body Setup, a hairstyle alternate included (resolved to its character-creation body, whose entry
the clothing tables carry); the default is the Aluvian female body (a creature's `ranges` default to its own Setup).
Output is JSON.
"""
import argparse
import json
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools import ace_world  # noqa: E402

EXPORT = ROOT / 'out' / 'garments' / 'clothing_tables.json'
DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
DEFAULT_BODY = 0x0200004E
# ACE ItemType flags of things a character wears; creatures (16) carry clothing tables for their own looks.
WORN_TYPES = (2, 4)
CREATURE_TYPE = 16


def _hex(value):
    return f'0x{value:08X}'


def _drawn(value):
    """A drawn GfxObj for display; 0 is a part the swap hides (a blank GfxObj such as 0x010001EC draws nothing)."""
    return _hex(value) if value else 'hidden'


class Survey:
    """The clothing-table export joined with the weenies that name each table as their ClothingBase."""

    def __init__(self, export, weenies):
        self.tables = {table['clothing_base']: table for table in export['tables']}
        self.base_of = {}
        for body in export['bodies']:
            self.base_of[body['setup']] = body['setup']
            for alternate in body['alternates']:
                self.base_of.setdefault(alternate, body['setup'])
        self.wearers = defaultdict(list)
        for weenie in weenies:
            if weenie.get('clothing_base') in self.tables and weenie.get('item_type') in WORN_TYPES + (CREATURE_TYPE,):
                self.wearers[weenie['clothing_base']].append(weenie)

    def body(self, setup):
        """The Setup whose clothing-table entries a body draws: a hairstyle alternate's character-creation body."""
        return self.base_of.get(setup, setup)

    def swaps(self, clothing_base, setup):
        """The part swaps a table makes on a body that change what the part draws, each {part, drawn, textures}."""
        body = self.body(setup)
        for entry in self.tables.get(clothing_base, {}).get('setups', ()):
            if entry['setup'] == body:
                return [swap for swap in entry['swaps'] if swap['drawn'] != swap['default_drawn']]
        return []

    def _entries(self, setup):
        """(clothing_base, swaps) for every table that changes some part of the body."""
        for clothing_base in self.tables:
            swaps = self.swaps(clothing_base, setup)
            if swaps:
                yield clothing_base, swaps

    @staticmethod
    def _names(weenies, limit=6):
        return sorted({weenie.get('name') or weenie['classname'] for weenie in weenies})[:limit]

    def _split(self, clothing_base):
        worn = [w for w in self.wearers[clothing_base] if w.get('item_type') in WORN_TYPES]
        creatures = [w for w in self.wearers[clothing_base] if w.get('item_type') == CREATURE_TYPE]
        return worn, creatures

    def users(self, drawn, setup):
        """Who draws one part GfxObj on a body, grouped by texture set (a material): each group lists its part,
        texture changes, tables, and how many worn items and creature templates use it."""
        materials = {}
        for clothing_base, swaps in self._entries(setup):
            for swap in swaps:
                if swap['drawn'] != drawn:
                    continue
                # A material is a texture set; one table may draw the GfxObj on two parts (both forearms).
                key = tuple(tuple(pair) for pair in sorted(swap['textures']))
                group = materials.setdefault(key, {'parts': set(), 'textures': [
                    [_hex(old), _hex(new)] for old, new in key], 'tables': {}})
                group['parts'].add(swap['part'])
                group['tables'][clothing_base] = True
        out = []
        for group in materials.values():
            worn = [w for table in group['tables'] for w in self._split(table)[0]]
            creatures = [w for table in group['tables'] for w in self._split(table)[1]]
            out.append({'parts': sorted(group['parts']), 'textures': group['textures'],
                        'tables': [_hex(table) for table in group['tables']],
                        'item_count': len(worn), 'items': self._names(worn),
                        'creature_count': len(creatures), 'creatures': self._names(creatures)})
        out.sort(key=lambda g: -g['item_count'])
        return out

    def item(self, wcid, setup, weenies_by_wcid):
        weenie = weenies_by_wcid.get(wcid)
        if not weenie or 'clothing_base' not in weenie:
            raise LookupError(f'weenie {wcid} has no ClothingBase')
        swaps = self.swaps(weenie['clothing_base'], setup)
        if not swaps:
            raise LookupError(f'{weenie.get("name", wcid)}: clothing table {_hex(weenie["clothing_base"])} changes no '
                              f'part of body {_hex(self.body(setup))}')
        parts = []
        for swap in sorted(swaps, key=lambda s: s['part']):
            users = self.users(swap['drawn'], setup)
            # Distinct weenies: one table can draw the GfxObj on two parts in two texture sets.
            tables = {int(table, 16) for group in users for table in group['tables']}
            sharing = {w['wcid']: w for table in tables for w in self.wearers[table]}.values()
            parts.append({'part': swap['part'], 'drawn': _drawn(swap['drawn']), 'table_gfxobj': _hex(swap['gfxobj']),
                          'materials': len(users),
                          'items_sharing': sum(1 for w in sharing if w.get('item_type') in WORN_TYPES),
                          'creatures_sharing': sum(1 for w in sharing if w.get('item_type') == CREATURE_TYPE)})
        return {'wcid': wcid, 'name': weenie.get('name'), 'clothing_base': _hex(weenie['clothing_base']),
                'body': _hex(self.body(setup)), 'parts': parts}

    def groups(self, setup, min_items=2):
        """Part groups that whole tables swap together (garment candidates), with the worn items and creature
        templates that wear each exact group; a group shared by several tables is one garment in several
        materials."""
        found = {}
        for clothing_base, swaps in self._entries(setup):
            key = tuple(sorted((swap['part'], swap['drawn']) for swap in swaps))
            group = found.setdefault(key, {'items': [], 'creatures': [], 'tables': 0})
            worn, creatures = self._split(clothing_base)
            group['items'] += worn
            group['creatures'] += creatures
            group['tables'] += 1
        out = [{'parts': [[part, _drawn(drawn)] for part, drawn in key], 'tables': group['tables'],
                'item_count': len(group['items']), 'items': self._names(group['items']),
                'creature_count': len(group['creatures'])}
               for key, group in found.items() if len(group['items']) >= min_items]
        return sorted(out, key=lambda g: (-g['item_count'], -len(g['parts'])))

    def rank(self, setup):
        """Part GfxObjs by how many worn items draw them on a body: the order to remaster pieces in. A table that
        draws one GfxObj on two parts (both forearms) counts its items once; hidden parts draw nothing to remaster."""
        counts = defaultdict(lambda: {'items': [], 'parts': set(), 'tables': 0})
        for clothing_base, swaps in self._entries(setup):
            worn, _ = self._split(clothing_base)
            for drawn in {swap['drawn'] for swap in swaps if swap['drawn']}:
                entry = counts[drawn]
                entry['items'] += worn
                entry['tables'] += 1
            for swap in swaps:
                if swap['drawn']:
                    counts[swap['drawn']]['parts'].add(swap['part'])
        return sorted(({'drawn': _hex(drawn), 'parts': sorted(entry['parts']), 'tables': entry['tables'],
                        'item_count': len(entry['items']), 'items': self._names(entry['items'])}
                       for drawn, entry in counts.items()), key=lambda r: -r['item_count'])


def body_for(weenie, body):
    """The body an item's or creature's clothing table is read on: a creature wears its own; an item, body."""
    return weenie['setup'] if weenie.get('item_type') == CREATURE_TYPE and weenie.get('setup') else body


# The chunk width and the smallest share `ac.WornTint.Log` prints (AcLogWornTint).
LOG_CHUNK = 32
LOG_MIN_SHARE = 0.002
# A drawn chunk whose luminance falls below this fraction of the one before starts a new feature.
FEATURE_DROP = 0.5


def _srgb_to_linear(channel):
    """FLinearColor::FromSRGBColor for one 8-bit channel."""
    value = channel / 255.0
    return value / 12.92 if value <= 0.04045 else ((value + 0.055) / 1.055) ** 2.4


def _linear_hex(rgb):
    """FLinearColor::ToFColor(true) as '#rrggbb', as AcWornTintHex prints it: the sRGB curve rounded to the nearest
    step (UE's ToFColorSRGB; its table approximation can differ by one step)."""
    out = ''
    for value in rgb:
        value = min(max(value, 0.0), 1.0)
        encoded = value * 12.92 if value <= 0.0031308 else value ** (1.0 / 2.4) * 1.055 - 0.055
        out += f'{min(max(int(encoded * 255.0 + 0.5), 0), 255):02X}'
    return '#' + out


class _Texels:
    """Texels per palette index and the linear colour sum they draw in, as AcAccumulatePaletteCounts keeps them."""

    def __init__(self, colors):
        self.colors = colors
        self.counts = defaultdict(int)
        self.parts = defaultdict(set)
        self.textures = defaultdict(set)

    def add(self, index, count, part, texture):
        # An index past the palette draws, and is kept under, its last colour (AcAccumulatePaletteCounts).
        if self.colors:
            index = min(index, len(self.colors) - 1)
        self.counts[index] += count
        self.parts[index].add(part)
        self.textures[index].add(texture)

    def linear(self, indices):
        """Texel-weighted mean linear colour of indices (AcPaletteTexelsMean); None without colours or texels."""
        if not self.colors:
            return None
        total, rgb = 0, [0.0, 0.0, 0.0]
        for index in indices:
            count = self.counts[index]
            argb = self.colors[min(index, len(self.colors) - 1)]
            for channel, shift in enumerate((16, 8, 0)):
                rgb[channel] += _srgb_to_linear((argb >> shift) & 0xFF) * count
            total += count
        return [value / total for value in rgb] if total else None

    def colour(self, indices):
        """linear as '#rrggbb' (AcWornTintHex); None without colours or texels."""
        rgb = self.linear(indices)
        return _linear_hex(rgb) if rgb else None

    def features(self, indices, start, count, total):
        """One range's texels split into the features its palette paints: a retail palette paints each feature (a
        cloth, a trim, a yoke) as a ramp from dark to light, so a chunk far darker than the drawn chunk before it starts
        the next one. Each feature is the [start, count] of indices from its first drawn chunk to the next feature (the
        range's end for the last), with its texels, share and colour; without colours the range is one feature."""
        chunks = defaultdict(list)
        for index in indices:
            chunks[max(index // LOG_CHUNK * LOG_CHUNK, start)].append(index)
        starts, previous = [], None
        for chunk in sorted(chunks):
            rgb = self.linear(chunks[chunk])
            luminance = 0.2126 * rgb[0] + 0.7152 * rgb[1] + 0.0722 * rgb[2] if rgb else None
            if not starts or (luminance is not None and previous is not None and luminance < FEATURE_DROP * previous):
                starts.append(chunk)
            previous = luminance
        out = []
        for position, first in enumerate(starts):
            end = starts[position + 1] if position + 1 < len(starts) else start + count
            group = [i for i in indices if first <= i < end]
            texels = sum(self.counts[i] for i in group)
            out.append({'range': [first, end - first], 'texels': texels, 'share': round(texels / total, 4),
                        'colour': self.colour(group)})
        return out

    def chunks(self, indices, start, total):
        """indices (inside one range from start, or unranged when start is None) by 32-index chunk: each its first
        index, texels, share of total, colour and the parts drawing it."""
        groups = defaultdict(list)
        for index in indices:
            chunk = index // LOG_CHUNK * LOG_CHUNK
            groups[chunk if start is None else max(chunk, start)].append(index)
        return [{'start': chunk, 'texels': sum(self.counts[i] for i in group),
                 'share': round(sum(self.counts[i] for i in group) / total, 4), 'colour': self.colour(group),
                 'parts': sorted(set().union(*(self.parts[i] for i in group)))}
                for chunk, group in sorted(groups.items())]

    def log_line(self):
        """The chunk line ac.WornTint.Log prints: ' <start>:<share>%<colour>' per 32-index chunk of at least 0.2%."""
        total = sum(self.counts.values())
        groups = defaultdict(list)
        for index in self.counts:
            groups[index // LOG_CHUNK * LOG_CHUNK].append(index)
        line = ''
        for chunk, group in sorted(groups.items()):
            texels = sum(self.counts[i] for i in group)
            if total and texels / total >= LOG_MIN_SHARE:
                line += f' {chunk}:{100.0 * texels / total:.1f}%{self.colour(group) or ""}'
        return 'chunks' + line


def palette_ranges(listing, template=None, parts=None, colors=None):
    """Group an item's surface texels (datpipe item-palette-ranges) by the sub-palettes of its palette template (every
    template's when None, merged by PaletteSet slot), counting only parts (every part with a surface when None). colors,
    the item's composed ARGB palette, colours the chunks; without it they carry no colour."""
    templates = {entry['template']: entry['sub_palettes'] for entry in listing['templates']}
    if template is not None and template not in templates:
        raise LookupError(f'clothing table {_hex(listing["clothing_base"])} has no palette template {template} '
                          f'(it has {", ".join(map(str, sorted(templates))) or "none"})')
    chosen = [templates[template]] if template is not None else list(templates.values())
    slots = []
    for sub_palettes in chosen:
        for slot, sub_palette in enumerate(sub_palettes):
            if slot == len(slots):
                slots.append({'palette_sets': [], 'ranges': []})
            if sub_palette['palette_set'] not in slots[slot]['palette_sets']:
                slots[slot]['palette_sets'].append(sub_palette['palette_set'])
            for start, count in sub_palette['ranges']:
                if [start, count] not in slots[slot]['ranges']:
                    slots[slot]['ranges'].append([start, count])
    texels = _Texels(colors)
    counted = []
    for part in listing['parts']:
        if parts is not None and part['part'] not in parts:
            continue
        if any(surface.get('counts') for surface in part['surfaces']):
            counted.append(part['part'])
        for surface in part['surfaces']:
            for index, count in surface.get('counts', ()):
                texels.add(index, count, part['part'], surface['texture'])
    if parts is not None and set(parts) - set(counted):
        missing = ', '.join(map(str, sorted(set(parts) - set(counted))))
        raise LookupError(f'part(s) {missing} draw no palette-indexed surface for this item')
    total = sum(texels.counts.values())
    if not total:
        raise LookupError('no palette-indexed texels on the counted parts')
    claimed = set()
    out = []
    for slot in slots:
        drawn, unused, indices_all, features = [], [], [], []
        for start, count in sorted(slot['ranges']):
            indices = sorted(i for i in texels.counts if start <= i < start + count)
            (drawn if indices else unused).append([start, count])
            indices_all.append((start, indices))
            claimed.update(indices)
            if indices:
                features += texels.features(indices, start, count, total)
        slot_texels = sum(texels.counts[i] for _, indices in indices_all for i in indices)
        out.append({'palette_sets': [_hex(value) for value in slot['palette_sets']], 'ranges': drawn,
                    'unused': unused, 'features': features, 'texels': slot_texels, 'share': round(slot_texels / total, 4),
                    'textures': sorted({_hex(t) for _, indices in indices_all for i in indices
                                        for t in texels.textures[i]}),
                    'chunks': [chunk for start, indices in indices_all for chunk in texels.chunks(indices, start, total)]})
    rest = sorted(set(texels.counts) - claimed)
    rest_texels = sum(texels.counts[i] for i in rest)
    return {'parts': counted, 'texels': total, 'sub_palettes': out,
            'unranged': {'texels': rest_texels, 'share': round(rest_texels / total, 4),
                         'chunks': texels.chunks(rest, None, total)},
            'log': texels.log_line()}


def _datpipe_json(dat, args, run):
    result = run([str(DATPIPE), '--dat', str(dat), *args], capture_output=True, text=True)
    if result.returncode != 0:
        raise ValueError((result.stderr or result.stdout).strip() or f'datpipe exited {result.returncode}')
    return json.loads(result.stdout)


def ranges(survey, weenie, body, dat, template=None, shade=None, parts=None, run=subprocess.run):
    """The palette ranges an item's (or a creature's) clothing table paints on body, in its own look: palette_ranges
    over datpipe's surface counts, the chunks coloured by its palette template and shade composed onto its palette
    base (datpipe item-palette). By default only the parts the table swaps (survey.swaps) are counted."""
    if not weenie.get('clothing_base'):
        raise LookupError(f'weenie {weenie["wcid"]} has no ClothingBase')
    clothing_base, setup = weenie['clothing_base'], survey.body(body)
    if parts is None:
        parts = sorted({swap['part'] for swap in survey.swaps(clothing_base, setup) if swap['drawn']})
        if not parts:
            raise LookupError(f'{weenie.get("name", weenie["wcid"])}: clothing table {_hex(clothing_base)} changes no '
                              f'part of body {_hex(setup)}')
    listing = _datpipe_json(dat, ['item-palette-ranges', _hex(clothing_base), _hex(setup)], run)
    template = weenie.get('palette_template') if template is None else template
    shade = weenie.get('shade', 0.0) if shade is None else shade
    colors = None
    if template is not None and weenie.get('palette_base') and \
            any(entry['template'] == template for entry in listing['templates']):
        colors = _datpipe_json(dat, ['item-palette', _hex(weenie['palette_base']), _hex(clothing_base), str(template),
                                     repr(float(shade)), _hex(setup)], run)['colors']
    result = palette_ranges(listing, template, parts, colors)
    return {'wcid': weenie['wcid'], 'name': weenie.get('name'), 'clothing_base': _hex(clothing_base),
            'body': _hex(setup), 'template': template, 'shade': shade if colors else None, **result}


def export(dat, out=EXPORT, run=subprocess.run):
    """Write the DAT export with datpipe, which always names it clothing_tables.json in out's folder."""
    if Path(out).name != EXPORT.name:
        raise ValueError(f'the export is always named {EXPORT.name}; pass --export <folder>/{EXPORT.name}')
    result = run([str(DATPIPE), '--dat', str(dat), 'export-clothing-tables', '--out', str(Path(out).parent)],
                 capture_output=True, text=True)
    if result.returncode != 0:
        raise ValueError((result.stderr or result.stdout).strip() or f'datpipe exited {result.returncode}')
    return result.stdout.strip()


def load(path=EXPORT, weenies=None, ace_folder=ace_world.DUMP_FOLDER):
    path = Path(path)
    if not path.is_file():
        raise FileNotFoundError(f'no {path}: run `py -m tools.garments.survey export` first')
    if weenies is None:
        weenies, _, _ = ace_world.load_index(ace_folder)
    return Survey(json.loads(path.read_text(encoding='utf-8')), weenies), weenies


def _id(text):
    return int(text, 0)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=['export', 'item', 'gfxobj', 'groups', 'rank', 'ranges'])
    parser.add_argument('id', nargs='?', type=_id)
    parser.add_argument('--body', type=_id, help=f'the body Setup (default {_hex(DEFAULT_BODY)})')
    parser.add_argument('--template', type=int, help='ranges: the palette template (default the weenie\'s)')
    parser.add_argument('--shade', type=float, help='ranges: the shade 0..1 (default the weenie\'s)')
    parser.add_argument('--parts', type=lambda text: sorted({int(part, 0) for part in text.split(',') if part}),
                        help='ranges: the part indices to count, comma-separated (default every part the item swaps)')
    parser.add_argument('--min-items', type=int, default=2)
    parser.add_argument('--limit', type=int, default=40)
    parser.add_argument('--dat', type=Path, default=ROOT / 'dat')
    parser.add_argument('--export', type=Path, default=EXPORT)
    parser.add_argument('--ace-world', type=Path, default=ace_world.DUMP_FOLDER, help='the ACE world dump folder')
    args = parser.parse_args(argv)
    try:
        if args.command == 'export':
            print(export(args.dat, args.export))
            return 0
        survey, weenies = load(args.export, ace_folder=args.ace_world)
        if args.command in ('item', 'gfxobj', 'ranges') and args.id is None:
            parser.error(f'{args.command} needs an id')
        body = DEFAULT_BODY if args.body is None else args.body
        if args.command == 'item':
            result = survey.item(args.id, body, {w['wcid']: w for w in weenies})
        elif args.command == 'gfxobj':
            result = {'drawn': _hex(args.id), 'body': _hex(survey.body(body)),
                      'materials': survey.users(args.id, body)}
        elif args.command == 'groups':
            result = survey.groups(body, args.min_items)[:args.limit]
        elif args.command == 'ranges':
            weenie = {w['wcid']: w for w in weenies}.get(args.id)
            if not weenie:
                raise LookupError(f'no weenie {args.id}')
            # A creature wears its own Setup unless --body names another.
            result = ranges(survey, weenie, body_for(weenie, body) if args.body is None else args.body, args.dat,
                            args.template, args.shade, args.parts)
        else:
            result = survey.rank(body)[:args.limit]
    except (LookupError, OSError, ValueError) as error:
        print(f'garment survey: {error}', file=sys.stderr)
        return 1
    print(json.dumps(result, indent=1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
