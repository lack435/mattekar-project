"""Remastered portable-item pipeline (ADR 0045): DAT reference -> imagegen -> Meshy -> fitted payload.

Run from the repository root, one stage at a time; work files go to out/items/<setup>/ (gitignored):

    py -m tools.items.pipeline refs 0x02000125            # datpipe export + neutral reference renders
                                                       # (and their blurred _soft copies for imagegen)
    py -m tools.items.pipeline batch new <manifest.json> --name batch-01 0x02000125:battle-axe ...
    py -m tools.items.pipeline batch show <manifest.json>        # per-item stage (batch.py)
    py -m tools.items.pipeline prompt <spec.json> --tier common   # imagegen prompt (tiers: prompts.py)
    (imagegen: codex-imagegen MCP with the prompt and refs/<setup>_<view>_soft.png as reference; a side view
     by refining the same session with refs/<setup>_left_soft.png)
    py -m tools.items.pipeline identity 0x02000125 front <generated.png>
    py -m tools.items.pipeline meshy <manifest.json> 0x02000125 <front.png> <side.png>   # spends Meshy credits;
                                                       # the images the item's meshy_input calls for
    py -m tools.items.pipeline fit 0x02000125 --kind wield          # blade for swords, daggers, spearheads;
                                                       # axe for an axe head beside its socket
                                                       # (rebuilds the blade; --run r1 fits an earlier run)
                                                       # (--detail-budget / --budget: the two LODs' triangles)
                                                       # (--gem-surface 0x080005D1: clean gems for retail crystals)
    py -m tools.items.pipeline talons 0x02000723 measure --gem-surface 0x080005D1   # a prong head vs retail's
    py -m tools.items.pipeline talons 0x02000723 wedge --count 3    # evenly spaced prongs; writes the next run
    py -m tools.items.pipeline payload 0x02000125 battle-axe
    py -m tools.items.pipeline payload 0x02000125 battle-axe --candidate   # for review beside the accepted one
    py -m tools.items.pipeline alias 0x020004E8 battle-axe        # a variant Setup reuses a base's payload
    py -m tools.items.pipeline compare 0x02000125
    py -m tools.items.pipeline batch studio <manifest>           # unfitted items in the item studio, Classic only
    py -m tools.items.pipeline retag [slug ...]                 # surface tags for payloads made before item-4
    py -m tools.items.pipeline release ../mattekar-art-lab      # pin new payloads; copy them to art-lab

Materials (armour and clothing world models, #4293; materials.py): a Setup whose items draw it in other textures
takes one payload per texture set. Its own is published with --materials; each other one is the item key
<setup>@<material>, which every stage above takes in place of the Setup id:

    py -m tools.items.pipeline refs 0x02000268@leather --wcid 458     # the Leather Cowl's texture set
    py -m tools.items.pipeline payload 0x02000268 coif-chainmail --materials
    py -m tools.items.pipeline payload 0x02000268@leather coif-leather

The payload stage writes ue/SourceArt/Mattekar/Items/<slug>/ (the detail LOD's maps; the budget LOD's in
lod1/) and registers the Setup in registrations.json. Those files are gitignored: release pins them in the
tracked manifest.json and copies them into art-lab's release/items/, and tools/items/fetch_payloads.py fetches
them on every other machine (ADR 0052). With --candidate it writes the same files to
ue/Saved/ItemCandidates/ (gitignored, never staged) with its own registrations.json: only the item studio reads
it, beside the accepted payload (compare: Classic | accepted | candidate), and promoting it is the same payload
command without --candidate. Client DATs and reference renders never leave out/ (ADR 0045).
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402
from tools.items import payload_store  # noqa: E402

HERE = Path(__file__).resolve().parent
ITEMS = ROOT / 'ue' / 'SourceArt' / 'Mattekar' / 'Items'
# Candidates under review; AcItemReplacement.cpp reads the same place (ProjectSavedDir()/ItemCandidates).
CANDIDATES = ROOT / 'ue' / 'Saved' / 'ItemCandidates'
DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
MAPS = ('base-color.png', 'normal.png', 'roughness.png', 'metallic.png')
MESHY_MAPS = {'base_color.png': 'base-color.png', 'normal.png': 'normal.png', 'roughness.png': 'roughness.png',
              'metallic.png': 'metallic.png'}


def setup_hex(text):
    value = int(text, 16)
    if value >> 24 != 0x02:
        raise SystemExit(f'{text} is not a Setup id (0x02xxxxxx)')
    return f'0x{value:08X}'


def item_key(text):
    """(key, setup, material) for a Setup id or a material key 0x02xxxxxx@material (materials.py)."""
    from tools.items import materials
    try:
        return materials.parse_key(text)
    except ValueError as error:
        raise SystemExit(str(error))


def work_dir(key):
    """An item's work folder: out/items/<setup>, or out/items/<setup>@<material> for a material."""
    path = ROOT / 'out' / 'items' / key
    path.mkdir(parents=True, exist_ok=True)
    return path


def read_material(key):
    """A material's texture set, from its work folder's material.json (pipeline refs <key> --wcid N writes it)."""
    path = work_dir(key) / 'material.json'
    if not path.is_file():
        raise SystemExit(f'{key} has no texture set yet: pipeline refs {key} --wcid <weenie> names it')
    return json.loads(path.read_text(encoding='utf-8'))['textures']


def blender(script, *args):
    from tools import art_tools
    exe = art_tools.find_blender()
    if not exe:
        raise SystemExit('Blender not found (setup-art.bat --check)')
    result = subprocess.run([str(exe), '-b', '--factory-startup', '-P', str(HERE / script), '--', *map(str, args)],
                            capture_output=True, text=True)
    report = [line for line in result.stdout.splitlines() if line.startswith(('ALIGN_REPORT', 'PAYLOAD', 'TALONS'))]
    if result.returncode != 0 or 'Traceback' in result.stdout + result.stderr:
        raise SystemExit(f'{script} failed:\n{result.stdout[-2000:]}\n{result.stderr[-2000:]}')
    return report


def cmd_refs(args):
    key, setup, material = item_key(args.setup)
    work = work_dir(key)
    if args.wcid is not None:
        if not material:
            raise SystemExit(f'--wcid names a material\'s textures: give {setup}@<material>')
        from tools.items import loot_palette, materials
        try:
            changes = loot_palette.texture_changes(int(setup, 16), args.wcid)
            textures = materials.texture_set(changes['texture_changes'])
        except (LookupError, ValueError) as error:
            raise SystemExit(f'weenie {args.wcid}: {error}')
        write_json_atomic(work / 'material.json', {'setup_id': setup, 'wcid': args.wcid, 'name': changes['name'],
                                                   'textures': textures},
                          indent=1, encoding='utf-8', newline='\n', trailing_newline=True)
        print(f'{key}: {changes["name"]} ({args.wcid}) draws {setup} with {textures}')
    export_setup(key, fresh=True)
    blender('blender_ref_render.py', work, setup, 1024)
    from tools.items import soft_reference
    soft_reference.soften(work / 'refs')
    print(f'references in {work / "refs"}')
    if soft_reference.renders_nothing(work / 'refs'):
        print(f'warning: every {setup} view renders nothing: it draws no visible surface, likely a '
              f'placeholder with nothing to remaster')


def export_setup(key, fresh=False):
    """The Setup's datpipe glTF export in its work directory, exporting it first if needed (or fresh); a material's
    draws the Setup in its texture set."""
    key, setup, material = item_key(key)
    work = work_dir(key)
    gltf = work / f'setup_{setup}.gltf'
    if fresh or not gltf.exists():
        command = [str(DATPIPE), '--dat', str(ROOT / 'dat'), '--out', str(work), 'export', setup]
        if material:
            from tools.items import materials
            command += ['--retexture', materials.retexture_argument(read_material(key))]
        subprocess.run(command, check=True, capture_output=True)
    return gltf


def cmd_alias(args):
    """Register a variant Setup to an existing payload when it draws exactly the payload's base geometry, with the
    base's surfaces or a one-to-one renaming of them (the surface map AcItemReplacement reads the variant through)."""
    from tools.items import retail_mesh
    setup = setup_hex(args.setup)
    catalog_path = ITEMS / 'registrations.json'
    catalog = json.loads(catalog_path.read_text())
    base = payload_owner(catalog, args.slug)
    if not base:
        raise SystemExit(f'no payload directory {args.slug} is registered')
    if base == setup:
        raise SystemExit(f'{setup} already owns {args.slug}')
    if any(row['setup_id'] == base and 'materials' in row for row in catalog['items']):
        # An alias would draw the base's own payload over every texture set its weenies draw (#4293).
        raise SystemExit(f'{base} has materials, which an alias does not carry; give {setup} its own payloads')
    surfaces = retail_mesh.surface_map(export_setup(setup), export_setup(base))
    if surfaces is None:
        raise SystemExit(f'{setup} does not draw the same mesh as {base}; it needs its own payload')
    row = {'setup_id': setup, 'directory': args.slug, 'alias_of': base}
    if surfaces:
        row['surface_map'] = surfaces
    catalog['items'] = [other for other in catalog['items'] if other['setup_id'] != setup] + [row]
    catalog['items'].sort(key=lambda other: other['setup_id'])
    write_json_atomic(catalog_path, catalog, indent=2, encoding='utf-8', newline='\n', trailing_newline=True)
    renamed = f', surfaces {", ".join(f"{v}->{b}" for v, b in surfaces.items())}' if surfaces else ''
    print(f'{setup} reuses {args.slug} (same mesh as {base}{renamed})')
    for variant, base_surface, variant_hue, base_hue, _ in retail_mesh.tinted_pairs(
            export_setup(setup), export_setup(base), surfaces or {}):
        print(f'  hue shift: {variant}->{base_surface} has hue {variant_hue:.0f} where the base has {base_hue:.0f}; '
              "the payload's pixels of the base's hue turn to it. Name it in the batch notes and check it in game "
              '(#3291).')


def cmd_identity(args):
    from tools.items import identity
    key, setup, _ = item_key(args.setup)
    print(json.dumps(identity.compare(str(work_dir(key) / 'refs' / f'{setup}_{args.view}.png'), args.image)))


def cmd_prompt(args):
    from tools.items import prompts
    print(prompts.build(prompts.load(args.spec), args.tier))


def cmd_batch(args):
    from tools.items import batch
    if args.action == 'new':
        if not args.name or not args.items:
            raise SystemExit('batch new needs --name and at least one setup:slug[:Name]')
        if Path(args.manifest).exists():
            raise SystemExit(f'{args.manifest} already exists; edit it with batch set')
        triples = []
        for entry in args.items:
            setup, slug, display = (entry.split(':', 2) + ['', ''])[:3]
            triples.append((setup, slug, display or slug.replace('-', ' ').title()))
        manifest = batch.new(args.name, triples)
    else:
        if args.action == 'set' and len(args.items) < 2:
            raise SystemExit('batch set needs a setup id and at least one key=value')
        if args.action == 'studio':
            accepted = read_catalog(ITEMS / 'registrations.json')
            try:
                catalog, added = batch.retail_rows(batch.load(args.manifest), accepted,
                                                   read_catalog(CANDIDATES / 'registrations.json'))
            except ValueError as error:
                raise SystemExit(str(error))
            CANDIDATES.mkdir(parents=True, exist_ok=True)
            write_json_atomic(CANDIDATES / 'registrations.json', catalog, indent=2, encoding='utf-8', newline='\n',
                              trailing_newline=True)
            print(f'item studio lists {len(added)} retail-only item(s): {", ".join(added) or "none new"}; '
                  'restart the editor to see them')
            return
        if args.action == 'card' and (len(args.items) != 1 or not args.items[0].isdigit() or int(args.items[0]) < 1):
            raise SystemExit('batch card needs one Kanboard task id')
        manifest = batch.load(args.manifest)
        if args.action == 'set':
            batch.set_fields(manifest, args.items[0], args.items[1:])
        elif args.action == 'card':
            manifest['card'] = int(args.items[0])
    if args.action != 'show':
        write_json_atomic(Path(args.manifest), manifest, indent=1, encoding='utf-8', newline='\n',
                          trailing_newline=True)
    print(batch.summary(manifest))


def cmd_meshy(args):
    from tools.items import batch, meshy_api
    key, _, _ = item_key(args.setup)
    try:
        batch.check_meshy_images(batch.load(args.manifest), key, args.images)
    except ValueError as error:
        raise SystemExit(str(error))
    task_id = meshy_api.create(args.images)
    print('task', task_id, flush=True)
    print(json.dumps(meshy_api.download(meshy_api.wait(task_id), str(next_run(key)))))


def cmd_meshy_fetch(args):
    """File a Meshy workspace generation by task id as the next run (free: it reads a finished task), for when a
    Save GLB from the workbench did not arrive. meshy_status lists the task ids."""
    import urllib.error
    from tools.items import meshy_api
    key, _, _ = item_key(args.setup)
    try:
        task = meshy_api.get(args.task, kind='image-to-3d')
    except urllib.error.HTTPError as error:
        raise SystemExit(f'Meshy has no readable workspace task {args.task} (HTTP {error.code}); '
                         'meshy_status lists the ids, and a deleted generation cannot be fetched')
    if task.get('status') != 'SUCCEEDED':
        raise SystemExit(f'task {args.task} is {task.get("status")}, not finished')
    target = next_run(key)
    try:
        meta = meshy_api.download(task, str(target))
        meta['source'] = 'Meshy workspace (meshy-fetch)'
        write_json_atomic(target / 'task.json', meta, indent=1, encoding='utf-8')
    except BaseException:
        shutil.rmtree(target, ignore_errors=True)  # never leave a half-made run for latest_meshy to pick
        raise
    print(target.name, json.dumps(meta))


def next_run(key):
    """The run after the highest-numbered one (a removed run leaves a gap, so count numbers, not folders)."""
    out = work_dir(key) / 'meshy'
    numbers = [int(p.name[1:]) for p in out.glob('r*') if p.is_dir() and p.name[1:].isdigit()] if out.exists() else []
    return out / f'r{max(numbers, default=0) + 1}'


def latest_meshy(key, run=''):
    """The named Meshy run (r3), or the latest one."""
    if run:
        path = work_dir(key) / 'meshy' / run
        if not (path / 'model.glb').is_file():
            raise SystemExit(f'no Meshy run {run} for {key}')
        return path
    runs = sorted((work_dir(key) / 'meshy').glob('r*'), key=lambda p: int(p.name[1:]))
    if not runs:
        raise SystemExit('no Meshy run yet')
    return runs[-1]


def lod_warnings(report):
    """A warning for each LOD that missed its triangle budget by over a tenth. Decimation that cannot reach its
    budget (a dense fringe such as the Waaika's feather tuft holds too many triangles) collapses the rest of the
    mesh to stay near it, so a miss means the LOD is wrecked; the gems a fit adds afterwards stay well inside the
    margin."""
    warnings = []
    for index, lod in enumerate(report.get('lods', [])):
        if 'budget' not in lod or lod['tris'] <= 1.1 * lod['budget']:
            continue
        name, option = ('detail', '--detail-budget') if index == 0 else ('budget', '--budget')
        warnings.append(f'WARNING: the {name} LOD has {lod["tris"]} triangles for a budget of {lod["budget"]}: '
                        f'decimation likely collapsed it; check it in the studio and refit with a higher {option}')
    return warnings


def cmd_fit(args):
    key, _, _ = item_key(args.setup)
    run = latest_meshy(key, args.run)
    # A material fits to (and matches its brightness against) the Setup drawn in its own textures.
    retail = Path(args.retail) if args.retail else export_setup(key)
    line = blender('blender_align.py', retail, run / 'model.glb', run, args.kind,
                   args.detail_budget, args.budget, args.roll, args.corner_angle, ','.join(args.gem_surface),
                   int(args.part_fit), args.brightness, args.roughness, ','.join(args.brightness_surface),
                   args.gem_scale, ','.join(args.metallic_surface), args.gem_offset, args.spin,
                   int(args.gem_in_setting), ','.join(args.darken_surface), args.detail_map)[0]
    print(line)
    for warning in lod_warnings(json.loads(line.split(' ', 1)[1])):
        print(warning)


def cmd_talons(args):
    """Measure a prong head against retail, or rebuild one Meshy miscounted as evenly spaced copies of its best
    prong (blender_talons.py): wedge writes the next run, with a task.json naming its source run and what it did,
    so fit and payload take it like any other run."""
    key, _, _ = item_key(args.setup)
    source = latest_meshy(key, args.run)
    # After a wedge the collar is no longer quite round, so later steps take the cut the wedge recorded.
    task = source / 'task.json'
    recorded = json.loads(task.read_text()) if task.is_file() else {}
    # The end a wedge rebuilt stays the head for later steps, unless --end names another; a recorded cut is measured
    # from that end, so another end measures its own.
    end = args.end or recorded.get('end', 'wide')
    same_end = recorded.get('end', 'wide') == end
    cut = args.cut if args.cut is not None else recorded.get('cut', '') if same_end else ''
    if args.op == 'measure':
        print(blender('blender_talons.py', 'measure', source / 'model.glb', cut,
                      export_setup(key), ','.join(args.gem_surface), end)[0])
        return
    if args.count < 1:
        raise SystemExit('--count must be at least 1')
    target = next_run(key)
    target.mkdir(parents=True)
    try:
        line = blender('blender_talons.py', 'wedge', source / 'model.glb', target / 'model.glb', args.count, cut,
                       '' if args.angle is None else args.angle, end)[0]
        done = json.loads(line.split(' ', 1)[1])
        write_json_atomic(target / 'task.json', {'source': source.name, 'talons': args.op, **done})
    except BaseException:
        shutil.rmtree(target, ignore_errors=True)  # never leave a half-made run for latest_meshy to pick
        raise
    print(target.name, line)


def read_catalog(path):
    return json.loads(path.read_text()) if path.exists() else {'version': 1, 'items': []}


def payload_owner(catalog, slug):
    """The Setup that produces a payload directory (not one of its aliases), or None."""
    return next((row['setup_id'] for row in catalog['items'] if row['directory'] == slug and 'alias_of' not in row),
                None)


# What --finish-surface may set: AcItemReplacement::ReadAuthoredFinishes' names, plus retail to drop one.
AUTHORED_FINISHES = ('fullbright',)


def parse_finishes(values):
    """--finish-surface 0x08xxxxxx=FINISH values as {surface: finish or None (retail)}, surfaces as 0x%08X."""
    finishes = {}
    for value in values:
        surface, _, finish = value.partition('=')
        if not re.fullmatch(r'0x0?8[0-9A-Fa-f]{6}', surface) or finish not in AUTHORED_FINISHES + ('retail',):
            raise SystemExit(f'--finish-surface {value}: expected 0x08xxxxxx={"|".join(AUTHORED_FINISHES)}|retail')
        finishes[f'0x{int(surface, 16):08X}'] = None if finish == 'retail' else finish
    return finishes


def registration_row(setup, slug, batch, finishes, earlier):
    """A payload's registrations.json row. earlier is (this catalog's row, the accepted row, the candidate row),
    each {} when absent: a refit keeps the batch and authored finishes the row already names, a candidate takes its
    accepted payload's, and a first payload its candidate's or retail row's (the finishes of the first row there
    is, the first batch named). finishes ({surface: finish or None}) changes the authored finishes; None drops a
    surface's back to retail's."""
    row = {'setup_id': setup, 'directory': slug}
    batch = batch or next((each['batch'] for each in earlier if each.get('batch')), '')
    if batch:
        row['batch'] = batch
    authored = dict(next((each for each in earlier if each), {}).get('finishes', {}))
    for surface, finish in finishes.items():
        if finish:
            authored[surface] = finish
        else:
            authored.pop(surface, None)
    if authored:
        row['finishes'] = dict(sorted(authored.items()))
    return row


def payload_row(setup, slug, material, args, catalog, accepted, candidates):
    """The registrations row cmd_payload writes for setup: its own payload's (registration_row; --materials, or a
    refit of a Setup with materials, keeps its materials), or for a material its Setup's own row with the material
    registered (materials.with_material). Refuses a slug another payload or material owns, and a material of a Setup
    with no payload of its own."""
    from tools.items import materials
    for each in (accepted, candidates):
        owner = payload_owner(each, slug)
        if owner and (owner != setup or material):
            raise SystemExit(f'payload directory {slug} is produced by {owner}; pick another slug')
        for row in each['items']:
            for entry in row.get('materials', []):
                if entry['directory'] == slug and not (material and row['setup_id'] == setup):
                    raise SystemExit(f'payload directory {slug} is a material of {row["setup_id"]}; pick another slug')
    previous = next((row for row in catalog['items'] if row['setup_id'] == setup), {})
    if material:
        if not previous or 'alias_of' in previous:
            raise SystemExit(f'{setup} has no payload of its own yet: publish the one for its own textures first '
                             f'(pipeline payload {setup} <slug> --materials)')
        earlier = next((entry for entry in previous.get('materials', []) if entry['directory'] == slug), {})
        return materials.with_material(previous, slug, read_material(f'{setup}@{material}'),
                                       args.batch or earlier.get('batch', ''))
    accepted_row = next((row for row in accepted['items'] if row['setup_id'] == setup), {})
    candidate_row = next((row for row in candidates['items'] if row['setup_id'] == setup), {})
    row = registration_row(setup, slug, args.batch, parse_finishes(args.finish_surface),
                           (previous, accepted_row, candidate_row))
    if args.materials or 'materials' in previous:
        row['materials'] = previous.get('materials', [])
    return row


def cmd_payload(args):
    from PIL import Image
    key, setup, material = item_key(args.setup)
    run = latest_meshy(key, args.run)
    # The slug grammar shared with AcBridge.Build.cs and AcItemReplacement.cpp.
    if len(args.slug) > 64 or not re.fullmatch(r'[a-z0-9]+(?:-[a-z0-9]+)*', args.slug):
        raise SystemExit('slug must be lowercase letter/digit words joined by single hyphens, at most 64 characters')
    if material and (args.candidate or args.finish_surface or args.materials):
        raise SystemExit('a material is published as it is: no --candidate, --finish-surface or --materials')
    accepted = read_catalog(ITEMS / 'registrations.json')
    alias = next((row['alias_of'] for row in accepted['items'] if row['setup_id'] == setup and 'alias_of' in row), None)
    if args.candidate and alias:
        raise SystemExit(f'{setup} reuses the payload of {alias}; review a candidate for {alias} instead')
    root = CANDIDATES if args.candidate else ITEMS
    catalog_path = root / 'registrations.json'
    catalog = read_catalog(catalog_path)
    # Both catalogs, whichever this writes: the studio looks items up by slug across them.
    candidates = read_catalog(CANDIDATES / 'registrations.json')
    row = payload_row(setup, args.slug, material, args, catalog, accepted, candidates)
    # (GLB, baked maps, payload subdirectory, largest map) per LOD, detail first: blender_align.py's outputs.
    lods = (('aligned.glb', 'baked', '', args.texture_size), ('aligned-lod1.glb', 'baked-lod1', 'lod1', 512))
    missing = [f'{maps}/{name}' for glb, maps, _, _ in lods for name in MESHY_MAPS if not (run / maps / name).is_file()]
    missing += [glb for glb, _, _, _ in lods if not (run / glb).is_file()]
    if missing:
        raise SystemExit(f'{run} is missing {missing}; run fit first')
    target = root / args.slug
    if not args.candidate:
        # Drop the released pins before the first write, so a fetch running meanwhile never restores the old
        # bytes over the new ones; release pins the rewrite.
        payload_store.unpin(args.slug)
    target.mkdir(parents=True, exist_ok=True)
    print(blender('blender_export_payload.py', target / 'mesh.json', *(run / glb for glb, _, _, _ in lods),
                  export_setup(key))[0])
    for _, maps, subdirectory, size in lods:
        out = target / subdirectory
        out.mkdir(parents=True, exist_ok=True)
        # The previous maps' bake (#4394) would draw over the new PNGs; release bakes these again.
        for derived in [payload_store.textures.MANIFEST] + [payload_store.textures.dds_name(png) for png in MAPS]:
            (out / derived).unlink(missing_ok=True)
        for source, name in MESHY_MAPS.items():
            image = Image.open(run / maps / source)
            image = image.convert('RGB') if name != 'base-color.png' else image.convert('RGBA')
            if max(image.size) > size:
                image = image.resize((size, size), Image.LANCZOS)
            image.save(out / name, optimize=True)
    catalog['items'] = [other for other in catalog['items'] if other['setup_id'] != setup] + [row]
    catalog['items'].sort(key=lambda other: other['setup_id'])
    write_json_atomic(catalog_path, catalog, indent=2, encoding='utf-8', newline='\n', trailing_newline=True)
    print(f'{"candidate" if args.candidate else "payload"} {target} registered for {key}')


def cmd_retag(args):
    """Give accepted payloads written before item-4 each triangle's retail surface, in place (no refit or bake), and
    unpin them so release ships the rewrite. Default: every base payload not yet item-4."""
    catalog = read_catalog(ITEMS / 'registrations.json')
    owners = {row['directory']: row['setup_id'] for row in catalog['items'] if 'alias_of' not in row}
    slugs = args.slugs or sorted(owners)
    unknown = [slug for slug in slugs if slug not in owners]
    if unknown:
        raise SystemExit(f'no base payload registered for {unknown}')
    done = 0
    for slug in slugs:
        mesh = ITEMS / slug / 'mesh.json'
        if json.loads(mesh.read_text(encoding='utf-8')).get('format') == 'mattekar-authored-item-4':
            continue
        payload_store.unpin(slug)
        print(slug, blender('blender_retag_payload.py', mesh, export_setup(owners[slug]))[0])
        done += 1
    print(f'retagged {done} payload(s); release them with pipeline release <art-lab checkout>')


def cmd_release(args):
    try:
        released = payload_store.release(Path(args.artlab).resolve())
    except payload_store.StoreError as error:
        raise SystemExit(str(error))
    if released:
        print(f'released {len(released)} payloads to {payload_store.RELEASE.as_posix()}/: {", ".join(released)}')
    else:
        print('every registered payload is already released')


def cmd_compare(args):
    key, setup, _ = item_key(args.setup)
    work, run = work_dir(key), latest_meshy(key, args.run)
    blender('blender_compare.py', work / 'compare' / setup, f'retail={export_setup(key)}',
            f'remastered={run / "aligned.glb"}')
    print(f'renders in {work / "compare"}')


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    p = sub.add_parser('refs'); p.add_argument('setup', help='a Setup id, or <setup>@<material> for a material')
    p.add_argument('--wcid', type=int, help="a material's texture set: the texture changes this weenie's clothing base "
                   "makes on the Setup (written to its work folder's material.json)")
    p.set_defaults(func=cmd_refs)
    p = sub.add_parser('identity'); p.add_argument('setup'); p.add_argument('view'); p.add_argument('image')
    p.set_defaults(func=cmd_identity)
    p = sub.add_parser('prompt'); p.add_argument('spec'); p.add_argument('--tier', choices=('common', 'high', 'endgame'),
                                                                           default='common')
    p.set_defaults(func=cmd_prompt)
    p = sub.add_parser('batch', help='batch manifest: new <manifest> --name N setup:slug[:Name] ... | '
                       'show <manifest> | set <manifest> <setup> key=value ... | card <manifest> <task id> | '
                       'studio <manifest> (list unfitted items in the item studio, Classic alone)')
    p.add_argument('action', choices=('new', 'show', 'set', 'card', 'studio')); p.add_argument('manifest')
    p.add_argument('items', nargs='*'); p.add_argument('--name', default='')
    p.set_defaults(func=cmd_batch)
    p = sub.add_parser('meshy', help="an API run with the images the item's meshy_input in the batch manifest "
                       'calls for (one three-quarter concept, or a front concept then side views)')
    p.add_argument('manifest'); p.add_argument('setup'); p.add_argument('images', nargs='+')
    p.set_defaults(func=cmd_meshy)
    p = sub.add_parser('meshy-fetch', help='file a Meshy workspace generation by task id as the next run (free)')
    p.add_argument('setup'); p.add_argument('task'); p.set_defaults(func=cmd_meshy_fetch)
    p = sub.add_parser('fit'); p.add_argument('setup')
    p.add_argument('--kind', choices=('wield', 'blade', 'axe', 'prop', 'upright'), default='wield')
    p.add_argument('--detail-budget', type=int, default=12000, help='triangles in the LOD shown up close')
    p.add_argument('--detail-map', type=int, choices=(1024, 2048, 4096), default=1024,
                   help='edge of the detail LOD maps: more for a large prop seen up close')
    p.add_argument('--budget', type=int, default=3000, help='triangles in the LOD shown everywhere else')
    p.add_argument('--roll', type=float, default=0.0,
                   help='degrees to turn the fit about the long axis when it picks the wrong of two alike poses')
    p.add_argument('--spin', type=float, default=0.0,
                   help='degrees to turn the fit about the face normal of a round or many-sided flat item (a '
                        'shield), whose painted design shape alone cannot orient')
    p.add_argument('--run', default='', help='the Meshy run to fit (r1); default the latest')
    p.add_argument('--retail', default='', metavar='GLTF',
                   help="the retail model to fit to, when it is not the whole Setup (a placed prop that is one "
                        "piece of it); default the Setup's own export")
    p.add_argument('--corner-angle', type=float, default=12.0,
                   help='blade: degrees the outline must turn to stay a sharp corner; raise it to smooth a sawtooth')
    p.add_argument('--gem-surface', action='append', default=[],
                   help='retail crystal surface (0x08xxxxxx) the fit adds as a clean faceted gem; repeatable. '
                   '0x08xxxxxx:N takes only piece N of a surface the crystal shares with other parts (a wrong N '
                   'lists the pieces; the crystal is usually the small closed one)')
    p.add_argument('--gem-in-setting', action='store_true',
                   help='align against the whole retail item, crystals included, for an empty setting generated to '
                   'reach round its crystal (a strip cage); without it the fit aligns to the item minus its crystals')
    p.add_argument('--gem-offset', default='', metavar='X,Y,Z',
                   help='move each gem this far (metres, the retail Setup frame) from the retail crystal, for a '
                   'generated setting that sits off it')
    p.add_argument('--gem-scale', type=float, default=1.0,
                   help='shrink each gem about its centre (0.8) so it floats clear of a setting bulkier than retail')
    p.add_argument('--part-fit', action='store_true',
                   help='fit each separate generated part to its retail parts along the length (floating parts)')
    p.add_argument('--brightness', type=float, default=0.5,
                   help='how far the bake darkens parts brighter than retail: 0.5 halfway, 1 to Classic brightness')
    p.add_argument('--roughness', type=float, default=1.0,
                   help='multiply the baked roughness; below 1 is glossier (obsidian, polished stone)')
    p.add_argument('--brightness-surface', action='append', default=[], metavar='0x08xxxxxx=STRENGTH',
                   help='override --brightness for one retail surface (a stone head darker than its cord); repeatable')
    p.add_argument('--metallic-surface', action='append', default=[], metavar='0x08xxxxxx=METALLIC',
                   help='set the baked metallic of the parts nearest one retail surface (0.1 for stone Meshy painted '
                   'metallic, which reads near-black in game); repeatable')
    p.add_argument('--darken-surface', action='append', default=[], metavar='0x08xxxxxx=FACTOR',
                   help='multiply the baked base colour of the parts nearest one retail surface by FACTOR (0.5 for '
                   'stone that reads near white once no longer metallic; --brightness-surface leaves a part near '
                   'retail brightness alone); repeatable')
    p.set_defaults(func=cmd_fit)
    p = sub.add_parser('talons', help='a prong head: measure | wedge (blender_talons.py)')
    p.add_argument('setup'); p.add_argument('op', choices=('measure', 'wedge'))
    p.add_argument('--run', default='', help='the run to start from (r2); default the latest')
    p.add_argument('--gem-surface', action='append', default=[], help='measure: retail crystal surfaces to leave out')
    p.add_argument('--count', type=int, default=3, help='wedge: how many prongs')
    p.add_argument('--cut', type=float, help='f of the round collar to rebuild from; default measured (wedge) or '
                   'recorded by the source run')
    p.add_argument('--angle', type=float, help='wedge: degrees of the prong to keep; default the farthest-reaching')
    p.add_argument('--end', choices=('wide', 'narrow'),
                   help='which end is the prong head: wide (default; a mace) or narrow (a spear talon cap at the '
                   'butt); default recorded by the source run')
    p.set_defaults(func=cmd_talons)
    p = sub.add_parser('payload'); p.add_argument('setup'); p.add_argument('slug')
    p.add_argument('--texture-size', type=int, default=1024)
    p.add_argument('--batch', default='', help='remaster batch name (batch-03) the item studio can list it under')
    p.add_argument('--run', default='', help='the fitted Meshy run to publish (r1); default the latest')
    p.add_argument('--candidate', action='store_true',
                   help='write it to ue/Saved/ItemCandidates for review in the item studio instead of publishing it')
    p.add_argument('--materials', action='store_true',
                   help="the Setup's items differ by material (armour and clothing world models): it draws a payload "
                   "only for a texture set it has one for, its own or a <setup>@<material>'s, and Classic otherwise")
    p.add_argument('--finish-surface', action='append', default=[], metavar='0x08xxxxxx=FINISH',
                   help='draw the parts of one retail surface in an authored finish, kept by later refits: fullbright '
                   '(Classic\'s own emission instead of the Remastered glow, for dark wood retail marks luminous) or '
                   'retail (drop it); repeatable')
    p.set_defaults(func=cmd_payload)
    p = sub.add_parser('compare'); p.add_argument('setup'); p.add_argument('--run', default='')
    p.set_defaults(func=cmd_compare)
    p = sub.add_parser('alias'); p.add_argument('setup'); p.add_argument('slug'); p.set_defaults(func=cmd_alias)
    p = sub.add_parser('retag', help='record each triangle\'s retail surface in payloads written before item-4 '
                       '(no refit); default every base payload')
    p.add_argument('slugs', nargs='*'); p.set_defaults(func=cmd_retag)
    p = sub.add_parser('release', help='bake, pin in manifest.json and copy into art-lab release/items/ every new payload (one editor start)')
    p.add_argument('artlab', help='the mattekar-art-lab checkout'); p.set_defaults(func=cmd_release)
    args = parser.parse_args(argv)
    args.func(args)


if __name__ == '__main__':
    sys.exit(main())
