"""The Remastered sign pipeline: town banners (and later shop signs) from retail art to accepted textures.

    py -m tools.signs.pipeline export                         # retail art and the catalog, from the player's DATs
    py -m tools.signs.pipeline new <manifest> [--culture C]   # a batch of every sign face (of one culture)
    py -m tools.signs.pipeline set <manifest> <surface> key=value ...
    py -m tools.signs.pipeline status <manifest>
    py -m tools.signs.pipeline generate <manifest> [surface ...]
    py -m tools.signs.pipeline refine <manifest>              # every sign with a review note
    py -m tools.signs.pipeline sheet <manifest>               # out/signs/review/<batch>-<page>.png
    py -m tools.signs.pipeline gold <manifest> <culture> <surface>
    py -m tools.signs.pipeline accept <manifest> [surface ...]
    py -m tools.signs.pipeline review <manifest>              # retail beside remaster on http://127.0.0.1:8766/
    py -m tools.signs.pipeline feedback <manifest> --after N --wait

A manifest lives in art-lab ``source/assets/remastered-signs/batches/<batch>.json``; its concepts and finals sit
beside it in ``concepts/`` and ``final/`` and its paths are relative to that asset folder:

    {"version": 1, "name": "batch-01-town-banners", "gold": {"aluvian": "<path>"},
     "signs": [{"surface": "0x08000CF6", "setup": "0x020006EA", "town": "Arwic", "culture": "aluvian",
                "subject": "...", "lettering": "Arwic", "notes": "", "session": "", "concept": "", "final": "",
                "accepted": false, "review": ""}]}

Retail art, references and review sheets stay in out/signs (retail pixels never leave out/).
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

from tools.icons import imagegen  # noqa: E402
from tools.signs import canvas, catalog, prompts  # noqa: E402

WORK = ROOT / 'out' / 'signs'
EXPORT = WORK / 'export'
REFS = WORK / 'refs'
REVIEW = WORK / 'review'
CATALOG = EXPORT / 'catalog.json'
DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
VERSION = 1
FINAL_EDGE = 1024
STATE = ('session', 'concept', 'final', 'accepted', 'review')
SETTABLE = frozenset(prompts.FIELDS + STATE)


def datpipe(*args):
    result = subprocess.run([str(DATPIPE), '--dat', str(ROOT / 'dat'), *args], cwd=ROOT, check=True,
                            capture_output=True, text=True, encoding='utf-8', errors='replace')
    return result.stdout


def cmd_export(args):
    if CATALOG.is_file() and not args.force:
        print(f'{CATALOG} already exported (--force to redo)')
        return
    EXPORT.mkdir(parents=True, exist_ok=True)
    surfaces = {setup: catalog.setup_surfaces(datpipe('inspect', setup)) for setup, _, _ in catalog.TOWN_BANNERS}
    own = catalog.own_surfaces(surfaces)
    textures = catalog.surface_textures(datpipe('inspect-surface', *[s for ids in own.values() for s in ids]))
    signs = []
    for setup, town, culture in catalog.TOWN_BANNERS:
        for surface in own[setup]:
            texture = textures.get(surface)
            if not texture or not texture['png']:
                print(f'  {town} {surface}: datpipe decoded no texture; skipped')
                continue
            shutil.copyfile(ROOT / texture['png'], EXPORT / f'{surface}.png')
            signs.append({'setup': setup, 'town': town, 'culture': culture, 'surface': surface})
    faces = {catalog.face_texture(datpipe('item-texture-changes', clothing, catalog.SHOP_RIG)): shop
             for clothing, shop in catalog.SHOP_SIGNS}
    faces[catalog.NOTICE_BOARD_FACE] = 'Notice board'
    datpipe('export-textures', ','.join(faces), '--out', str(EXPORT))
    for texture, shop in faces.items():
        # export-textures names a texture by its bare id (05000EF2.png); the catalog keys art by 0x id.
        shutil.move(EXPORT / 'textures' / f'{texture[2:]}.png', EXPORT / f'{texture}.png')
        signs.append({'setup': catalog.SHOP_RIG, 'town': shop, 'culture': 'shop', 'surface': texture})
    for family, culture in ((catalog.TOWN_NETWORK_SCROLLS, 'scroll'), (catalog.TOWN_NETWORK_PORTRAITS, 'portrait')):
        family_textures = catalog.surface_textures(datpipe('inspect-surface', *[row[2] for row in family]))
        for setup, town, surface, *upright in family:
            texture = family_textures.get(surface)
            if not texture or not texture['png']:
                print(f'  {town} {surface}: datpipe decoded no texture; skipped')
                continue
            shutil.copyfile(ROOT / texture['png'], EXPORT / f'{surface}.png')
            signs.append({'setup': setup, 'town': town, 'culture': culture, 'surface': surface,
                          **({'rotate': upright[0]} if upright and upright[0] else {})})
    write_json_atomic(CATALOG, {'signs': signs}, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)
    print(f'{len(signs)} sign surfaces -> {EXPORT}')


def load_catalog():
    if not CATALOG.is_file():
        raise SystemExit(f'{CATALOG} is missing; run `py -m tools.signs.pipeline export` first')
    return json.loads(CATALOG.read_text(encoding='utf-8'))['signs']


def retail(surface):
    """The retail art as the game shows it: a sideways-stored texture turned upright (catalog 'rotate')."""
    art = Image.open(EXPORT / f'{surface}.png').convert('RGBA')
    exported = EXPORT / 'catalog.json'
    rows = json.loads(exported.read_text(encoding='utf-8'))['signs'] if exported.is_file() else []
    rotation = next((row.get('rotate', 0) for row in rows if row['surface'] == surface), 0)
    return art.rotate(rotation, expand=True) if rotation else art


def load(path):
    manifest = json.loads(Path(path).read_text(encoding='utf-8'))
    if manifest.get('version') != VERSION:
        raise SystemExit(f'{path}: unsupported manifest version {manifest.get("version")}')
    return manifest


def save(path, manifest):
    write_json_atomic(Path(path), manifest, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)


def folder(manifest_path):
    """The sign asset folder a manifest belongs to (the manifest sits in its batches/)."""
    return Path(manifest_path).resolve().parent.parent


def find(manifest, surface):
    surface = catalog.hex_id(surface)
    sign = next((row for row in manifest['signs'] if row['surface'] == surface), None)
    if sign is None:
        raise SystemExit(f'{surface} is not in {manifest["name"]}')
    return sign


def stage(sign):
    """describe, generate, review (a final waits for the reviewer) or accepted."""
    if not sign.get('subject'):
        return 'describe'
    if not sign.get('final'):
        return 'generate'
    return 'accepted' if sign.get('accepted') else 'review'


def new_manifest(name, rows, culture=None, skip=()):
    """A batch of every sign in the catalog (of one culture), minus the setups in skip."""
    signs = [{'surface': row['surface'], 'setup': row['setup'], 'town': row['town'], 'culture': row['culture'],
              'subject': '', 'lettering': row['town'], 'notes': '', **{key: '' for key in STATE}, 'accepted': False}
             for row in rows if (not culture or row['culture'] == culture) and row['setup'] not in skip
             # A catalog exported before drawn-only surfaces still lists the undrawn medallions, role medallion.
             and row.get('role', 'face') == 'face']
    return {'version': VERSION, 'name': name, 'gold': {}, 'signs': signs}


def set_fields(sign, pairs):
    for pair in pairs:
        key, sep, value = pair.partition('=')
        if not sep or key not in SETTABLE:
            raise SystemExit(f'{pair}: expected key=value with key one of {", ".join(sorted(SETTABLE))}')
        if key == 'accepted':
            if value not in ('true', 'false'):
                raise SystemExit('accepted takes true or false')
            sign[key] = value == 'true'
        else:
            sign[key] = value


def soft_reference(sign):
    """The retail art enlarged smoothly to the final's size, for imagegen."""
    REFS.mkdir(parents=True, exist_ok=True)
    path = REFS / f"{sign['surface']}.png"
    art = retail(sign['surface'])
    art.convert('RGB').resize(final_size(art.size), Image.BICUBIC).save(path)
    return path


def final_size(retail_size):
    """The retail art's aspect at FINAL_EDGE on its long side."""
    width, height = retail_size
    scale = FINAL_EDGE / max(width, height)
    return round(width * scale), round(height * scale)


def post(manifest_path, sign, concept):
    """File a concept and make its final: the concept at the retail art's aspect and the final size."""
    base = folder(manifest_path)
    for sub in ('concepts', 'final'):
        (base / sub).mkdir(parents=True, exist_ok=True)
    concept = Path(concept)
    if concept.parent != base / 'concepts':
        filed = base / 'concepts' / concept.name
        shutil.copyfile(concept, filed)
        concept = filed
    size = final_size(retail(sign['surface']).size)
    final = base / 'final' / f"{sign['surface']}.png"
    art = Image.open(concept).convert('RGB').resize(size, Image.LANCZOS)
    # A portrait is a painting on canvas: retail shows the weave, imagegen paints smooth (canvas.py).
    (canvas.apply(art) if sign.get('culture') == 'portrait' else art).save(final)
    sign['concept'] = concept.relative_to(base).as_posix()
    sign['final'] = final.relative_to(base).as_posix()


def _references(manifest_path, manifest, sign):
    refs = [soft_reference(sign)]
    gold = manifest.get('gold', {}).get(sign['culture'])
    if gold:
        refs.append((folder(manifest_path) / gold).resolve())
    return refs


def cmd_generate(args):
    manifest = load(args.manifest)
    wanted = {catalog.hex_id(s) for s in args.surfaces}
    targets = [sign for sign in manifest['signs'] if (sign['surface'] in wanted if wanted else
                                                      stage(sign) == 'generate')]
    missing = [sign['town'] for sign in targets if not sign.get('subject')]
    if missing:
        raise SystemExit(f'describe these first (set ... subject=...): {", ".join(missing)}')
    concepts = folder(args.manifest) / 'concepts'
    concepts.mkdir(parents=True, exist_ok=True)

    def one(sign):
        refs = _references(args.manifest, manifest, sign)
        prompt = prompts.build({key: sign[key] for key in prompts.FIELDS if sign.get(key)}, sign['culture'],
                               gold=len(refs) > 1)
        taken = sum(1 for path in concepts.glob(f"sign-{sign['surface']}*.png"))
        session = f"sign-{sign['surface']}" + (f'-{taken + 1}' if taken else '')
        return sign, session, client.generate(prompt, refs, session, concepts)

    with imagegen.ImageGen() as client, ThreadPoolExecutor(4) as pool:
        futures = [pool.submit(one, sign) for sign in targets]
        for future in futures:
            try:
                sign, session, image = future.result()
            except imagegen.ImageGenError as error:
                print(f'  FAILED: {error}')
                continue
            sign['session'] = session
            post(args.manifest, sign, image)
            print(f"  {sign['town']:<14} {sign['surface']} -> {sign['concept']}")
    save(args.manifest, manifest)
    build_sheet(args.manifest, manifest)


def cmd_refine(args):
    manifest = load(args.manifest)
    targets = [sign for sign in manifest['signs'] if sign.get('review') and sign.get('session')]
    if not targets:
        print('no sign has a review note and a session')
        return

    def one(sign):
        feedback = (f"{sign['review'].rstrip('.')}. Change only that; keep everything else as it is. The reference "
                    "is the original low-resolution art for this sign.")
        return sign, client.refine(sign['session'], feedback, [soft_reference(sign)])

    with imagegen.ImageGen() as client, ThreadPoolExecutor(4) as pool:
        for future in [pool.submit(one, sign) for sign in targets]:
            try:
                sign, image = future.result()
            except imagegen.ImageGenError as error:
                print(f'  FAILED: {error}')
                continue
            post(args.manifest, sign, image)
            sign['review'] = ''
            print(f"  {sign['town']:<14} -> {sign['concept']}")
    save(args.manifest, manifest)
    build_sheet(args.manifest, manifest)


_CELL = 300


def build_sheet(manifest_path, manifest, per_page=8):
    """Review pages, two signs per row: retail (enlarged) beside the remaster, with the town, surface and stage."""
    REVIEW.mkdir(parents=True, exist_ok=True)
    base = folder(manifest_path)
    signs = [sign for sign in manifest['signs'] if sign.get('final')]
    pages = []
    for start in range(0, len(signs), per_page):
        chunk = signs[start:start + per_page]
        rows = (len(chunk) + 1) // 2
        sheet = Image.new('RGB', (4 * _CELL + 40, rows * (_CELL + 28) + 8), (36, 36, 40))
        draw = ImageDraw.Draw(sheet)
        for index, sign in enumerate(chunk):
            x, y = (index % 2) * (2 * _CELL + 30) + 8, (index // 2) * (_CELL + 28) + 8
            for column, image in enumerate((retail(sign['surface']), Image.open(base / sign['final']))):
                tile = image.convert('RGB')
                # Fit the cell both ways: small retail art (64 px shop faces) is enlarged to match the remaster.
                scale = (_CELL - 8) / max(tile.size)
                tile = tile.resize((round(tile.width * scale), round(tile.height * scale)),
                                   Image.LANCZOS if scale < 1 else Image.BICUBIC)
                sheet.paste(tile, (x + column * _CELL, y))
            draw.text((x, y + _CELL - 2), f"{sign['town']}  {sign['surface']}  {stage(sign)}", fill=(220, 220, 220))
        page = REVIEW / f"{manifest['name']}-{start // per_page + 1}.png"
        sheet.save(page)
        pages.append(page)
    for page in pages:
        print(f'  sheet: {page}')
    return pages


def cmd_sheet(args):
    build_sheet(args.manifest, load(args.manifest))


def cmd_new(args):
    path = Path(args.manifest)
    if path.exists():
        raise SystemExit(f'{path} exists')
    path.parent.mkdir(parents=True, exist_ok=True)
    manifest = new_manifest(path.stem, load_catalog(), args.culture, set(args.skip))
    save(path, manifest)
    print(f"{path}: {len(manifest['signs'])} signs")


def cmd_set(args):
    manifest = load(args.manifest)
    set_fields(find(manifest, args.surface), args.values)
    save(args.manifest, manifest)


def cmd_gold(args):
    manifest = load(args.manifest)
    if args.culture not in catalog.CULTURES:
        raise SystemExit(f'culture is one of {", ".join(catalog.CULTURES)}')
    path = Path(args.surface)
    if path.is_file():
        manifest.setdefault('gold', {})[args.culture] = Path(
            os.path.relpath(path.resolve(), folder(args.manifest))).as_posix()
    else:
        sign = find(manifest, args.surface)
        if not sign.get('final'):
            raise SystemExit(f"{sign['town']} has no final yet")
        manifest.setdefault('gold', {})[args.culture] = sign['final']
    save(args.manifest, manifest)


def cmd_accept(args):
    manifest = load(args.manifest)
    signs = [find(manifest, s) for s in args.surfaces] if args.surfaces else \
        [sign for sign in manifest['signs'] if sign.get('final')]
    for sign in signs:
        if not sign.get('final'):
            raise SystemExit(f"{sign['town']} has no final")
        sign['accepted'] = True
    save(args.manifest, manifest)
    print(f'{len(signs)} accepted')


def cmd_status(args):
    manifest = load(args.manifest)
    print(manifest['name'], ' gold:', ', '.join(f'{k}={v}' for k, v in manifest.get('gold', {}).items()) or '-')
    for sign in manifest['signs']:
        note = f"  review: {sign['review']}" if sign.get('review') else ''
        print(f"  {sign['surface']}  {sign['culture']:<9} {sign['town']:<14} "
              f"{stage(sign):<9}{note}")


def _review():
    from tools.signs import review  # noqa: PLC0415 -- review imports this module
    return review


def main(argv=None):
    parser = argparse.ArgumentParser(prog='py -m tools.signs.pipeline', description=__doc__.split('\n')[0])
    commands = parser.add_subparsers(dest='command', required=True)
    export = commands.add_parser('export')
    export.add_argument('--force', action='store_true')
    export.set_defaults(run=cmd_export)
    new = commands.add_parser('new')
    new.add_argument('manifest')
    new.add_argument('--culture', choices=catalog.CULTURES)
    new.add_argument('--skip', nargs='*', default=[], help='setups to leave out (already remastered)')
    new.set_defaults(run=cmd_new)
    setter = commands.add_parser('set')
    setter.add_argument('manifest')
    setter.add_argument('surface')
    setter.add_argument('values', nargs='+')
    setter.set_defaults(run=cmd_set)
    for name, run in (('status', cmd_status), ('refine', cmd_refine), ('sheet', cmd_sheet)):
        command = commands.add_parser(name)
        command.add_argument('manifest')
        command.set_defaults(run=run)
    for name, run in (('generate', cmd_generate), ('accept', cmd_accept)):
        command = commands.add_parser(name)
        command.add_argument('manifest')
        command.add_argument('surfaces', nargs='*')
        command.set_defaults(run=run)
    review = commands.add_parser('review', help='the review page on 127.0.0.1')
    review.add_argument('manifest')
    review.add_argument('--port', type=int, default=8766)
    review.set_defaults(run=lambda args: _review().serve(args.manifest, args.port))
    feedback = commands.add_parser('feedback', help="print the reviewer's submitted rounds")
    feedback.add_argument('manifest')
    feedback.add_argument('--after', type=int, default=0, help='only rounds after this one')
    feedback.add_argument('--wait', action='store_true', help='block until there is one')
    feedback.set_defaults(run=lambda args: _review().show_feedback(args.manifest, args.after, args.wait))
    gold = commands.add_parser('gold')
    gold.add_argument('manifest')
    gold.add_argument('culture')
    gold.add_argument('surface', help='a sign in the batch, or an image file')
    gold.set_defaults(run=cmd_gold)
    args = parser.parse_args(argv)
    args.run(args)


if __name__ == '__main__':
    main()
