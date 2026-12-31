"""The promoted worn payloads (ADR 0056 section 7) and their pins (ADR 0052, as the item payloads).

ue/SourceArt/Mattekar/Worn/ is their home: registrations.json (tracked, mattekar-worn-registrations version 1) names
each garment's cuts and each piece's texture set by a simple payload directory name, and manifest.json (tracked) pins
every released runtime file by SHA-256 and size. The payload directories themselves are gitignored and live in the
art-lab LFS store under release/worn/, where tools/garments/fetch_payloads.py fetches them by that identity.
AcBridge.Build.cs stages the registered directories into Content/Mattekar/WornPayloads/, which the runtime reads.

    py -m tools.garments.payload_store promote --payload out/worn-clothing/payload/robe-r01 --slug robe --item 6061 --item 8133 --item 5868 --body 0x0200004E --body 0x02000001 --exclude-part 16
    py -m tools.garments.payload_store release <art-lab checkout>
    py -m tools.garments.payload_store register --slug robe --item 6061 --body 0x02000001 --exclude-part 16
    py -m tools.garments.payload_store looks --slug robe --item 5850 --item 5851 --range 320,320

`promote` copies a payload's runtime files into its home, registers its cuts (as `wear set` does for the local
override; a piece is registered with `wear piece` locally and is promoted the same way with --gfxobj), and drops its
pins. `register` adds cuts to a promoted garment and leaves its payload and pins alone. `looks` limits a promoted garment to
the looks of the items it names: each cut's texture sets and the colours of --range (tools/garments/looks.py); a cut none
of them makes is kept and draws on nobody. `release` bakes the maps of every registered payload without pins (one editor start), pins it and copies it into
the art-lab checkout's release/worn/, and drops the pins of directories no longer registered.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import sys

REPO = Path(__file__).resolve().parents[2]
if str(REPO) not in sys.path:
    sys.path.insert(0, str(REPO))
if str(REPO / 'ue' / 'Tools') not in sys.path:
    sys.path.append(str(REPO / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402
from tools import ace_world  # noqa: E402
from tools import payload_textures as textures  # noqa: E402
from tools.garments import looks as garment_looks  # noqa: E402
from tools.garments import survey as garment_survey  # noqa: E402
from tools.garments import wear  # noqa: E402

WORN = REPO / 'ue' / 'SourceArt' / 'Mattekar' / 'Worn'
RELEASE = Path('release') / 'worn'
# The maps a worn payload's level may carry: a garment's are the creature payload's (with the region mask its
# palette.json tints through), a piece's the item payload's; either may mark mail. Each is baked to <map>.dds.
MAPS = ('base-color.png', 'normal.png', 'roughness.png', 'metallic.png', 'regions-skin-cloth-metal.png', 'mail.png',
        'ao.png')
LEVELS = ('', 'lod1/')
# A garment's coarser levels, which share its maps; a piece has at most lod1, with maps of its own.
COARSER = ('lod1/mesh.json', 'lod2/mesh.json', 'lod3/mesh.json')
# What AcBridge.Build.cs stages from a registered directory (a game build only the .dds of a baked map): the meshes, a
# garment's palette.json and widths.json (the retail part widths of the body it was made on, which widens it on broader
# bodies, #4892), hinges.json (the plates that hang from the belt, #4486), mail.json (the scale mail lies along its unwrap
# at, #4485) and male.json (the shape men's bodies wear it
# in, #4940), broad.json (a Lugian's, likewise), and each level's maps with their bake.
FILES = ('mesh.json', 'palette.json', 'widths.json', 'hinges.json', 'mail.json', 'male.json', 'broad.json') + COARSER + tuple(
    level + name for level in LEVELS
    for name in MAPS + tuple(textures.dds_name(png) for png in MAPS) + (textures.MANIFEST,))
SLUG = re.compile(r'\A[a-z0-9]+(?:-[a-z0-9]+)*\Z')


class StoreError(RuntimeError):
    """An unreadable manifest or catalog, or a payload that cannot be promoted or released."""


def _file_ok(name) -> bool:
    if not isinstance(name, str) or '/' not in name:
        return False
    slug, rest = name.split('/', 1)
    return len(slug) <= 64 and bool(SLUG.match(slug)) and rest in FILES


def _slug(entry: dict) -> str:
    return entry['file'].split('/', 1)[0]


def load_manifest(worn: Path = WORN) -> list[dict]:
    """The pinned payload files ({"file": "<slug>/<name>", "sha256", "size"}); none before the first release."""
    path = worn / 'manifest.json'
    if not path.exists():
        return []
    try:
        record = json.loads(path.read_text(encoding='utf-8'))
        if record['version'] != 1:
            raise ValueError('version')
        files = record['files']
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise StoreError(f'unreadable worn payload manifest ({type(error).__name__})') from None
    entries = []
    for entry in files:
        name, digest, size = entry.get('file'), entry.get('sha256'), entry.get('size')
        if (not _file_ok(name) or not isinstance(digest, str) or not re.fullmatch(r'[0-9a-f]{64}', digest)
                or type(size) is not int or size <= 0):
            raise StoreError(f'invalid manifest entry: {name!r}')
        entries.append({'file': name, 'sha256': digest, 'size': size})
    return entries


def _write_manifest(entries: list[dict], worn: Path) -> None:
    write_json_atomic(worn / 'manifest.json', {'version': 1, 'files': sorted(entries, key=lambda e: e['file'])},
                      indent=1, encoding='utf-8', newline='\n', trailing_newline=True)


def load_catalog(worn: Path = WORN) -> dict:
    path = worn / 'registrations.json'
    if not path.exists():
        return {'version': wear.VERSION, 'garments': []}
    try:
        catalog = json.loads(path.read_text(encoding='utf-8'))
        if catalog['version'] != wear.VERSION or not isinstance(catalog['garments'], list):
            raise ValueError('version')
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise StoreError(f'unreadable worn registrations ({type(error).__name__})') from None
    return catalog


def registered(worn: Path = WORN) -> set[str]:
    """Every payload directory the promoted catalog names (garments and pieces)."""
    catalog = load_catalog(worn)
    try:
        directories = {row['directory'] for row in catalog['garments'] + catalog.get('pieces', [])}
    except (KeyError, TypeError) as error:
        raise StoreError(f'unreadable worn registrations ({type(error).__name__})') from None
    # The grammar AcBridge.Build.cs and the runtime enforce on a promoted catalog: simple names under its folder.
    invalid = [d for d in directories if not isinstance(d, str) or len(d) > 64 or not SLUG.match(d)]
    if invalid:
        raise StoreError(f'invalid registered worn payload directory: {invalid[0]!r}')
    return directories


def unreleased(worn: Path, entries: list[dict]) -> list[str]:
    """Registered payload directories with no pins (promoted here and not released yet), or released unbaked."""
    baked = {_slug(entry) for entry in entries if entry['file'].endswith('/' + textures.MANIFEST)}
    return sorted(registered(worn) - baked)


def stale(worn: Path, entries: list[dict]) -> list[Path]:
    """Runtime files in a released payload directory that its pins no longer list (a map a re-release dropped): the
    runtime draws a map whenever its file exists, so a fetch removes them. A directory with no pins is promoted here and
    not released yet, and keeps its files."""
    pinned = {entry['file'] for entry in entries}
    return [worn / slug / name for slug in sorted({_slug(entry) for entry in entries}) for name in FILES
            if f'{slug}/{name}' not in pinned and (worn / slug / name).is_file()]


def unpin(slug: str, worn: Path = WORN) -> None:
    """Forget a rewritten payload's pins, so a fetch leaves the new files alone and release pins them."""
    entries = load_manifest(worn)
    kept = [entry for entry in entries if _slug(entry) != slug]
    if len(kept) != len(entries):
        _write_manifest(kept, worn)


def audited_rows(payload: Path, override: Path) -> list[dict]:
    """The garment rows a local override (ue/Saved/WornPilot/registrations.json) gives a payload, as they were seen in
    game: their entries, and their looks and beside where they have them."""
    try:
        garments = json.loads(Path(override).read_text(encoding='utf-8'))['garments']
        rows = [{key: row[key] for key in ('entries', 'looks', 'beside') if key in row} for row in garments
                if Path(row['directory']).resolve() == Path(payload).resolve()]
    except (OSError, ValueError, KeyError, TypeError) as error:
        raise StoreError(f'unreadable local registrations ({type(error).__name__})') from None
    if not rows:
        raise StoreError(f'{override} registers nothing for {payload}')
    if any('colors' in look for row in rows for look in row.get('looks', ())):
        raise StoreError('a local look names colours: promote by --item, then run looks')
    return rows


def promote(payload: Path, slug: str, cuts=(), piece=None, worn: Path = WORN, rows=(), preview=False) -> Path:
    """Copy a payload's runtime files into worn/<slug>/ and register it in the promoted catalog: a garment for each
    cut (its (part, GfxObj) entries) or for each of rows (audited_rows), replacing the slug's earlier ones and any
    garment that could tie with one, or a piece (wear.piece_for's keys) replacing one with the same slug or a same key.
    preview: a garment still in progress, which only test builds draw. Drops the slug's pins."""
    if not SLUG.match(slug) or len(slug) > 64:
        raise StoreError(f'invalid payload directory name: {slug!r}')
    payload = Path(payload)
    if not (payload / 'mesh.json').is_file():
        raise StoreError(f'{payload} has no mesh.json: export the payload first')
    rows = list(rows) or [{'entries': entries} for entries in _distinct(cuts)]
    if bool(rows) == bool(piece):
        raise StoreError('promote a garment (its cuts) or a piece, not both or neither')
    target = worn / slug
    if target.exists():
        shutil.rmtree(target)
    copied = 0
    for name in FILES:
        source = payload / name
        if source.is_file():
            (target / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target / name)
            copied += 1
    # The baked occlusion (#8962), unless the payload brought one.
    from tools import payload_ao
    if (target / 'roughness.png').is_file():
        try:
            payload_ao.bake_one(target)
        except (OSError, RuntimeError, ValueError) as error:
            raise StoreError(f'{slug}: {error}') from None
    catalog = load_catalog(worn)
    if rows:
        catalog['garments'] = [g for g in catalog['garments'] if g['directory'] != slug
                               and not any(wear.rows_could_tie(g, row) for row in rows)]
        catalog['garments'] += [{'directory': slug, **row, **({'preview': True} if preview else {})} for row in rows]
    else:
        wear.add_piece(catalog, slug, piece, lambda directory: directory == slug)
    if not catalog.get('pieces'):
        catalog.pop('pieces', None)
    _drop_unused_colors(catalog)
    write_json_atomic(worn / 'registrations.json', catalog, indent=2, encoding='ascii', trailing_newline=True)
    unpin(slug, worn)
    print(f'worn payloads: promoted {slug} ({copied} files)')
    return target


def _distinct(cuts) -> list:
    unique = []
    for entries in cuts:
        if entries not in unique:
            unique.append(entries)
    return unique


def _drop_unused_colors(catalog: dict) -> None:
    used = {look['colors'] for garment in catalog['garments'] for look in garment.get('looks', ()) if 'colors' in look}
    colors = {name: value for name, value in catalog.pop('colors', {}).items() if name in used}
    if colors:
        catalog['colors'] = colors


def limit_looks(slug: str, find, color_range, worn: Path = WORN) -> dict:
    """Limit a promoted garment to the looks find(cuts) gives (garment_looks.find), leaving its cuts, payload and pins
    alone. Returns find's report."""
    catalog = load_catalog(worn)
    rows = [garment for garment in catalog['garments'] if garment['directory'] == slug]
    if not rows:
        raise StoreError(f'{slug} is not a promoted garment: promote it first')
    report, per_cut = find([garment['entries'] for garment in rows])
    if not any(per_cut) or not report['checks']:
        raise StoreError(f'the items draw no cut of {slug}, or have no colours there')
    for garment, sets in zip(rows, per_cut):
        garment['looks'] = [{'textures': textures, 'colors': slug} for textures in sets]
    catalog.setdefault('colors', {})[slug] = {'range': list(color_range), 'checks': report['checks']}
    write_json_atomic(worn / 'registrations.json', catalog, indent=2, encoding='ascii', trailing_newline=True)
    return report


def register(slug: str, cuts, worn: Path = WORN) -> list:
    """Add cuts to a promoted garment, leaving its payload, pins and earlier cuts alone. Returns the cuts added."""
    catalog = load_catalog(worn)
    garments = catalog['garments']
    if not any(garment['directory'] == slug for garment in garments):
        raise StoreError(f'{slug} is not a promoted garment: promote it first')
    present = [garment['entries'] for garment in garments if garment['directory'] == slug]
    added = [entries for entries in _distinct(cuts) if entries not in present]
    # A garment limited to some looks (`looks`) stays so: the new cut draws on nobody until `looks` runs again.
    limited = any('looks' in garment for garment in garments if garment['directory'] == slug)
    for entries in added:
        tied = next((g for g in garments if wear.rows_could_tie(g, {'entries': entries})), None)
        if tied:
            raise StoreError(f'a cut could tie with one of {tied["directory"]}: {entries}')
        garments.append({'directory': slug, 'entries': entries, **({'looks': []} if limited else {})})
    if added:
        write_json_atomic(worn / 'registrations.json', catalog, indent=2, encoding='ascii', trailing_newline=True)
    return added


def _levels(worn: Path, slug: str) -> list[Path]:
    """The payload's map directories: its own and, for a piece with a budget LOD, lod1/."""
    return [worn / slug / level for level in LEVELS if (worn / slug / level / MAPS[0]).is_file()]


def release(artlab: Path, worn: Path = WORN, bake=textures.bake_many) -> list[str]:
    """Bake the maps of every registered payload that has no pins yet, pin it, copy it into the art-lab checkout's
    release/worn/, and drop the pins of directories no longer registered. Returns the directories released."""
    if not (artlab / '.git').exists() or not (artlab / 'release').is_dir():
        raise StoreError(f'{artlab} is not an art-lab checkout (no release/ folder)')
    directories = registered(worn)
    entries = [entry for entry in load_manifest(worn) if _slug(entry) in directories]
    pending = unreleased(worn, entries)
    missing = [slug for slug in pending if not (worn / slug / 'mesh.json').is_file()]
    if missing:
        raise StoreError(f'registered but no mesh.json to release: {", ".join(missing)}')
    unbaked = []
    for slug in pending:
        for level in _levels(worn, slug):
            try:
                textures.check(level, required=True)
            except ValueError:
                unbaked.append(level)
    if unbaked:
        try:
            bake(unbaked)
        except (ValueError, RuntimeError) as error:
            raise StoreError(str(error)) from None
    entries = [entry for entry in entries if _slug(entry) not in pending]
    for slug in pending:
        for name in FILES:
            source = worn / slug / name
            if not source.is_file():
                continue
            data = source.read_bytes()
            target = artlab / RELEASE / slug / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
            entries.append({'file': f'{slug}/{name}', 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)})
    _write_manifest(entries, worn)
    return pending


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest='command', required=True)
    promoting = commands.add_parser('promote', help='copy a payload into its home and register it')
    promoting.add_argument('--payload', type=Path, required=True)
    promoting.add_argument('--rows', type=Path, help='the local override whose rows for --payload to register as they '
                                                     'are, instead of reading cuts from --item (looks, beside)')
    promoting.add_argument('--preview', action='store_true', help='still in progress: only test builds draw it')
    promoting.add_argument('--gfxobj', type=lambda text: int(text, 0), help='a piece: the drawn part GfxObj')
    registering = commands.add_parser('register', help='add cuts to a promoted garment without touching its payload')
    for command in (promoting, registering):
        command.add_argument('--slug', required=True, help='the payload directory name under ue/SourceArt/Mattekar/Worn')
        command.add_argument('--item', type=int, action='append', default=[],
                             help='a worn item (or creature) wcid whose clothing table names the parts')
        command.add_argument('--body', type=lambda text: int(text, 0), action='append', default=[],
                             help='a body a worn item is read on (each gives its cut; a creature uses its own); '
                                  'default the Aluvian female')
        command.add_argument('--exclude-part', type=int, action='append', default=[])
        command.add_argument('--export', type=Path, default=garment_survey.EXPORT)
        command.add_argument('--ace-world', type=Path, default=ace_world.DUMP_FOLDER)
    limiting = commands.add_parser('looks', help='limit a promoted garment to the looks of some items')
    limiting.add_argument('--slug', required=True)
    limiting.add_argument('--item', type=int, action='append', required=True, help='a worn item wcid it is for')
    limiting.add_argument('--range', type=lambda text: tuple(int(v, 0) for v in text.split(',')), required=True,
                          help='offset,count: the palette range that paints the main cloth (survey ranges lists them)')
    limiting.add_argument('--dye', type=int, action='append', default=[],
                          help="a palette template the items are dyed to: its colours stay, whoever else wears them")
    limiting.add_argument('--dat', type=Path, default=REPO / 'dat')
    limiting.add_argument('--export', type=Path, default=garment_survey.EXPORT)
    limiting.add_argument('--ace-world', type=Path, default=ace_world.DUMP_FOLDER)
    releasing = commands.add_parser('release', help='bake, pin and copy unreleased payloads into art-lab')
    releasing.add_argument('artlab', type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == 'promote' and args.rows:
            if args.item or args.gfxobj is not None:
                parser.error('--rows takes no --item or --gfxobj')
            promote(args.payload, args.slug, rows=audited_rows(args.payload, args.rows), preview=args.preview)
        elif args.command in ('promote', 'register'):
            if not args.item:
                parser.error(f'{args.command} needs at least one --item')
            survey, weenies = garment_survey.load(args.export, ace_folder=args.ace_world)
            chosen = [wear._weenie(weenies, wcid) for wcid in args.item]
            bodies = args.body or [garment_survey.DEFAULT_BODY]
            if args.command == 'promote' and args.gfxobj is not None:
                if len(chosen) != 1:
                    parser.error('a piece takes one --item')
                if len(bodies) != 1:
                    parser.error('a piece takes one --body')
                promote(args.payload, args.slug, piece=wear.piece_for(survey, chosen[0], bodies[0], args.gfxobj))
            else:
                cuts = [cut for weenie in chosen for body in bodies
                        for cut in wear.cuts_for(survey, weenie, wear.body_for(weenie, body), set(args.exclude_part))]
                if args.command == 'register':
                    added = register(args.slug, cuts)
                    print(f'worn payloads: {args.slug} gained {len(added)} cut(s)')
                    return 0
                promote(args.payload, args.slug, cuts=cuts, preview=args.preview)
            print('Release it with: py -m tools.garments.payload_store release <art-lab checkout>', file=sys.stderr)
        elif args.command == 'looks':
            if len(args.range) != 2:
                parser.error('--range takes offset,count')
            survey, weenies = garment_survey.load(args.export, ace_folder=args.ace_world)
            report = limit_looks(args.slug, lambda cuts: garment_looks.find(
                survey, weenies, cuts, set(args.item), args.range, args.dat, args.dye), args.range)
            print(json.dumps({'colors': len(report['checks']), 'left_out': report['left_out'], 'alike': report['alike']},
                             indent=2))
        else:
            released = release(args.artlab)
            print(f'worn payloads: released {", ".join(released) or "nothing new"}')
    except (StoreError, LookupError, OSError, ValueError) as error:
        print(f'worn payloads: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
