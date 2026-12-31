"""Put a test garment on worn clothing in game through the local worn-garment override
(ue/Saved/WornPilot/registrations.json, ADR 0056), without a promoted catalog.

A piece (tools.garments.piece) replaces one part GfxObj in one texture set; `piece` registers it under the texture set
the item draws that GfxObj in, and under the table's own GfxObj too where that differs. A garment replaces the parts an item swaps on a body; `set` reads those (part, drawn
GfxObj) entries from the survey (tools.garments.survey; run its `export` first), so nothing is typed by hand. One
payload serves several cuts: each `--item` adds the entries its clothing table makes, a worn item's on `--body`, a
creature's on its own body (the Gelidite Lord's and Lady Aerfalle's robes are the Gelidite Robe's parts on the
Undead). A part whose table GfxObj draws as another one adds a second cut with the table's own ids. A hidden part's entry is its blank GfxObj, which is what the client reports for it. `--exclude-part` leaves a
part to the wearer's own presentation (the Gelidite Robe's hood, part 16, when the payload has no hood).

Any player, NPC or creature wearing those parts draws the payload when Characters is Remastered (a remastered creature
over its authored body, ADR 0056 section 4). Run `ac.WornReload` in the editor console to load a change, or a payload
rebuilt in its folder, without restarting Play.

    py -m tools.garments.wear set --payload out/worn-clothing/payload/gown-r05 --item 6061 --item 5868 --item 8596 --body 0x02001AA0 --exclude-part 16
    py -m tools.garments.wear piece --payload out/worn-clothing/payload/celdon-girth --gfxobj 0x01001808 --item 6043 --body 0x02001AA0
    py -m tools.garments.wear show
    py -m tools.garments.wear clear [--payload <dir>]
"""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
if str(ROOT / 'ue' / 'Tools') not in sys.path:
    sys.path.append(str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402
from tools import ace_world  # noqa: E402
from tools.garments import survey as garment_survey  # noqa: E402

OVERRIDE = Path('Saved') / 'WornPilot' / 'registrations.json'
VERSION = 1


def _read(path):
    return json.loads(path.read_text(encoding='utf-8')) if path.is_file() else {'version': VERSION, 'garments': []}


def _write(path, catalog):
    path.parent.mkdir(parents=True, exist_ok=True)
    if not catalog.get('pieces'):
        catalog.pop('pieces', None)
    if catalog['garments'] or catalog.get('pieces'):
        write_json_atomic(str(path), catalog, indent=2, encoding='ascii', trailing_newline=True)
    elif path.is_file():
        path.unlink()


def entries_for(survey, weenie, body, exclude_parts=(), drawn=True):
    """The (part, GfxObj) entries an item's clothing table makes on a body: the drawn GfxObj, or for a hidden part
    the blank GfxObj the client reports. drawn=False gives the table's own GfxObjs."""
    swaps = survey.swaps(weenie['clothing_base'], body)
    entries = [[swap['part'], f"0x{(drawn and swap['drawn'] or swap['gfxobj']):08X}"]
               for swap in sorted(swaps, key=lambda s: s['part']) if swap['part'] not in exclude_parts]
    if not entries:
        raise LookupError(f'{weenie.get("name", weenie["wcid"])} swaps no part of body 0x{survey.body(body):08X}')
    return entries


def cuts_for(survey, weenie, body, exclude_parts=()):
    """An item's cuts on a body: the drawn GfxObjs, which the retail client reports, and the table's own where they
    differ, which a native session reports as the server sent them (#9288)."""
    cuts = [entries_for(survey, weenie, body, exclude_parts, drawn) for drawn in (True, False)]
    return cuts[:1] if cuts[0] == cuts[1] else cuts


body_for = garment_survey.body_for


def could_tie(first, second):
    """Whether two garments' entries could both match one wearer at once with neither preferred (ADR 0056 section 3):
    the same size, a shared part, and the same GfxObj on every part they share. The runtime refuses such a pair."""
    first, second = dict(map(tuple, first)), dict(map(tuple, second))
    shared = first.keys() & second.keys()
    return len(first) == len(second) and bool(shared) and all(first[part] == second[part] for part in shared)


def rows_could_tie(first, second):
    """could_tie for whole garment rows, as the runtime's FindTie judges them: a part a row only wants drawn `beside` it
    counts as named, and two rows on the same parts whose every pair of `looks` paints a texture differently never meet."""
    named = [row['entries'] + row.get('beside', []) for row in (first, second)]
    worn = [{part for part, _ in row['entries']} for row in (first, second)]
    if not could_tie(*named) or not worn[0] & worn[1]:
        return False
    if sorted(map(tuple, first['entries'])) != sorted(map(tuple, second['entries'])) or 'looks' not in first or 'looks' not in second:
        return True
    return not all(any(other['textures'].get(old, new) != new for old, new in look['textures'].items())
                   for look in first['looks'] for other in second['looks'])


def wear(ue, payload, entry_sets):
    """Register payload for each set of entries (one per cut) in the override, replacing the payload's earlier cuts
    and any other garment that could tie with one of them."""
    payload = Path(payload).resolve()
    if not (payload / 'mesh.json').is_file():
        raise ValueError(f'{payload} has no mesh.json: export the payload first')
    cuts = []
    for entries in entry_sets:
        if entries not in cuts:
            cuts.append(entries)
    path = Path(ue) / OVERRIDE
    catalog = _read(path)
    catalog['garments'] = [garment for garment in catalog['garments']
                           if Path(garment['directory']).resolve() != payload
                           and not any(could_tie(garment['entries'], entries) for entries in cuts)]
    catalog['garments'] += [{'directory': payload.as_posix(), 'entries': entries} for entries in cuts]
    catalog['version'] = VERSION
    _write(path, catalog)
    return path


def piece_for(survey, weenie, body, gfxobj):
    """The keys a piece payload is registered under, {'gfxobjs', 'textures'}: gfxobj (a drawn part GfxObj), which the
    retail client reports, and the table's own where it differs, which a native session reports (#9519), both in the
    texture set {old: new} the item's clothing table draws it in on a body. The table's GfxObj is baked with the drawn
    one's mesh, so one set names both."""
    for swap in survey.swaps(weenie['clothing_base'], body):
        if swap['drawn'] == gfxobj:
            return {'gfxobjs': [f'0x{key:08X}' for key in dict.fromkeys((gfxobj, swap['gfxobj']))],
                    'textures': {f'0x{old:08X}': f'0x{new:08X}' for old, new in swap['textures'] if old != new}}
    raise LookupError(f'{weenie.get("name", weenie["wcid"])} does not draw 0x{gfxobj:08X} on body '
                      f'0x{survey.body(body):08X}')


def add_piece(catalog, directory, piece, is_same):
    """Add a piece's row for each of its GfxObjs (piece_for's keys) to a catalog, replacing the rows is_same picks (the
    payload's earlier ones) and any with one of its keys."""
    catalog['pieces'] = [row for row in catalog.get('pieces', []) if not is_same(row['directory'])
                         and not (row['gfxobj'] in piece['gfxobjs'] and row['textures'] == piece['textures'])]
    catalog['pieces'] += [{'gfxobj': gfxobj, 'directory': directory, 'textures': piece['textures']}
                          for gfxobj in piece['gfxobjs']]


def wear_piece(ue, payload, piece):
    """Register a piece payload under piece_for's keys, replacing a piece with the same payload or a same key."""
    payload = Path(payload).resolve()
    if not (payload / 'mesh.json').is_file():
        raise ValueError(f'{payload} has no mesh.json: export the payload first')
    path = Path(ue) / OVERRIDE
    catalog = _read(path)
    add_piece(catalog, payload.as_posix(), piece, lambda directory: Path(directory).resolve() == payload)
    catalog['version'] = VERSION
    _write(path, catalog)
    return path


def clear(ue, payload=None):
    """Remove one payload's garment or piece from the override, or every one; returns the directories removed."""
    path = Path(ue) / OVERRIDE
    catalog = _read(path)
    target = Path(payload).resolve() if payload else None
    rows = catalog['garments'] + catalog.get('pieces', [])
    removed = [row['directory'] for row in rows if target is None or Path(row['directory']).resolve() == target]
    catalog['garments'] = [g for g in catalog['garments'] if g['directory'] not in removed]
    catalog['pieces'] = [p for p in catalog.get('pieces', []) if p['directory'] not in removed]
    _write(path, catalog)
    return removed


def _weenie(weenies, wcid):
    weenie = next((w for w in weenies if w['wcid'] == wcid and 'clothing_base' in w), None)
    if weenie is None:
        raise LookupError(f'weenie {wcid} has no ClothingBase')
    return weenie


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('command', choices=['set', 'piece', 'show', 'clear'])
    parser.add_argument('--gfxobj', type=lambda text: int(text, 0), help='piece: the drawn part GfxObj it replaces')
    parser.add_argument('--payload', type=Path)
    parser.add_argument('--item', type=int, action='append', default=[],
                        help='a worn item (or creature) wcid whose clothing table names the parts; set takes several')
    parser.add_argument('--body', type=lambda text: int(text, 0), default=garment_survey.DEFAULT_BODY,
                        help='the body a worn item is read on (a creature uses its own)')
    parser.add_argument('--exclude-part', type=int, action='append', default=[])
    parser.add_argument('--ue', type=Path, default=ROOT / 'ue')
    parser.add_argument('--export', type=Path, default=garment_survey.EXPORT)
    parser.add_argument('--ace-world', type=Path, default=ace_world.DUMP_FOLDER)
    args = parser.parse_args(argv)
    try:
        if args.command == 'set':
            if args.payload is None or not args.item:
                parser.error('set needs --payload and at least one --item')
            survey, weenies = garment_survey.load(args.export, ace_folder=args.ace_world)
            entry_sets = [cut for weenie in (_weenie(weenies, wcid) for wcid in args.item)
                          for cut in cuts_for(survey, weenie, body_for(weenie, args.body), set(args.exclude_part))]
            path = wear(args.ue, args.payload, entry_sets)
            print(json.dumps({'override': path.as_posix(), 'cuts': entry_sets}))
            print('Run ac.WornReload in the editor (or restart Play) to load it.', file=sys.stderr)
        elif args.command == 'piece':
            if args.payload is None or len(args.item) != 1 or args.gfxobj is None:
                parser.error('piece needs --payload, --gfxobj and one --item')
            survey, weenies = garment_survey.load(args.export, ace_folder=args.ace_world)
            weenie = _weenie(weenies, args.item[0])
            piece = piece_for(survey, weenie, args.body, args.gfxobj)
            path = wear_piece(args.ue, args.payload, piece)
            print(json.dumps({'override': path.as_posix(), **piece}))
            print('Run ac.WornReload in the editor (or restart Play) to load it.', file=sys.stderr)
        elif args.command == 'show':
            print(json.dumps(_read(args.ue / OVERRIDE), indent=2))
        else:
            print(json.dumps({'cleared': clear(args.ue, args.payload)}))
    except (LookupError, OSError, ValueError) as error:
        print(f'garment wear: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
