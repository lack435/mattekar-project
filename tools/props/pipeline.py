"""The Remastered placed-prop pipeline: world props (tableware, store goods, furniture) from retail and the current
placed prop to approved concepts, then Meshy.

    py -m tools.props.pipeline new <manifest> --name batch-01-tableware [--style "..."] key:setup[:placed] ...
    py -m tools.props.pipeline refs <manifest> [key ...]       # retail export + renders of retail and placed props
    py -m tools.props.pipeline set <manifest> <key> key=value ...
    py -m tools.props.pipeline status <manifest>
    py -m tools.props.pipeline generate <manifest> [key ...]   # a concept for every described prop without one
    py -m tools.props.pipeline refine <manifest>               # every prop with a review note
    py -m tools.props.pipeline gold <manifest> <key>           # that prop's concept sets the batch's style
    py -m tools.props.pipeline accept <manifest> [key ...]
    py -m tools.props.pipeline review <manifest>               # 3D retail and placed beside the concept, on 127.0.0.1
    py -m tools.props.pipeline feedback <manifest> --after N --wait
    py -m tools.props.pipeline meshy <manifest> [key ...]      # Meshy API runs for accepted props (35 credits each)
    py -m tools.props.pipeline retexture <manifest> key ...    # remesh + texture a prop's latest run (15 credits)
    py -m tools.props.pipeline placements <manifest>          # where each prop stands, by town heritage (a hint)
    py -m tools.props.pipeline check <manifest>               # each prop's light, flame program, twins, bare parts
    py -m tools.props.pipeline fit <manifest> [key ...]        # the item fit of each latest run (upright)
    py -m tools.props.pipeline finish <manifest> [key ...]     # the pewter finish on fitted props' baked maps
    py -m tools.props.pipeline export <manifest> [key ...]     # fitted props as placed-prop payloads ('baked')
    py -m tools.props.pipeline promote <manifest> [key ...]    # into ue/SourceArt/.../Holtburg/Props + provenance

``placed`` is the current Remastered prop's mattekar-authored-prop.v1 JSON, a file name under
ue/SourceArt/Mattekar/Rendition/Holtburg/Props/ or a repository path; a prop with none (still drawn retail) leaves
it out. A manifest lives in art-lab ``source/assets/remastered-props/batches/<batch>.json``; its concepts sit beside
it in ``concepts/`` and its paths are relative to that asset folder:

    {"version": 1, "name": "batch-01-tableware", "style": "...", "gold": "",
     "props": [{"key": "mug", "setup": "0x020000E9", "placed": "ue/SourceArt/.../mug.json", "name": "Mug",
                "description": "", "colours": "", "signature": "", "keep": "", "notes": "",
                "session": "", "concept": "", "accepted": false, "review": ""}]}

Retail exports and renders stay in out/props/<key>/ (retail pixels never leave out/). After approval the concepts
go to Meshy and the fit as portable items do (tools/items), and the model serves both the placed prop and the
matching portable item.
"""
import argparse
import json
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'ue' / 'Tools'))
from manifest_io import write_json_atomic  # noqa: E402

from tools.icons import imagegen  # noqa: E402
from tools.items import soft_reference  # noqa: E402
from tools.props import prompts  # noqa: E402

HERE = Path(__file__).resolve().parent
WORK = ROOT / 'out' / 'props'
REVIEW = WORK / 'review'
PROPS = ROOT / 'ue' / 'SourceArt' / 'Mattekar' / 'Rendition' / 'Holtburg' / 'Props'
DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
VERSION = 1
REFERENCE_PIXELS = 1024
STATE = ('session', 'concept', 'accepted', 'review')
# design: 'retail' leaves the placed prop out of the references (the remaster follows retail instead);
# views: more retail views to pass (comma-separated: front, left, top), when the three-quarter view hides a part.
# heritage: whose wares these are (prompts.HERITAGES); '' takes the batch's default heritage.
# pose: 'free' fits a prop drawn in another pose than retail's (grapes drawn hanging, lying in retail) with the free
# orientation search; by default a prop is fitted upright, turned only about the vertical.
# role: the placed-prop role the payload stands in for (AcAuthoredPropComponent's PropName, dashes for underscores).
# item: an accepted portable-item payload (ue/SourceArt/Mattekar/Items/<slug>) the placed prop draws instead of its
# own Meshy run, so a prop picked up off a table keeps its look (the knife, accepted in weapons batch 03).
# height: 'retail' stretches the export to retail's height, for furniture whose top tableware settles on; 'box'
# squares the export up and fits it to retail's whole bounding box (a case that stands flush against a wall); a
# number of centimetres sets that height, for a prop retail draws flat (the Gharu'ndim rug: a plane retail tiles 2 m
# apart, where Meshy's 3.6 cm thick rug showed its painted sides along the edges).
# width: 'retail' stretches the export across onto retail's footprint and keeps its height, for a prop the upright
# fit (which scales by height) left wider than retail, overhanging the shelf it stands on (the round decanter).
# facing: where the Setup's own front is, in degrees about the vertical, when it is not where the reference views
# look from (the wall fountain's views looked at it from behind its wall); every reference view turns with it.
# surfaces: the retail surfaces (0x08......, comma-separated) this prop stands for, when it is one piece of a Setup
# whose pieces stand apart (the wall fountain's basin, and its face block up the wall): the piece is fitted to those
# surfaces alone, and the pieces that share a role are promoted as the parts of one payload.
# radius: 'in:<m>' or 'out:<m>' cuts a piece by distance from the Setup's vertical axis, where its pieces share
# surfaces (and even a GfxObj): the Viamontian fountain's one horn part crowns both its centre column and its basin
# rim. Each retail triangle goes with the side its centre lies on; with surfaces too, both cuts apply.
# matte: a roughness floor (0-1) the finish gives what is not metal, for a glaze Meshy painted glossy on some UV
# islands and rough on the next (the batch-13 jars' pale flakes in game).
# tone: a base-colour scale (0-1, or one per channel 'r,g,b') the finish gives what is not metal, for a prop Meshy
# painted paler or greyer than retail (the batch-18 wreckage's timber), or 'retail' to scale each channel to the mean
# of the retail textures (only for a prop whose textures are all one material).
# contrast: how far the finish spreads what is not metal about its mean colour (1 unchanged), for a surface Meshy
# painted soft that reads washed out in game (the batch-18 wreckage).
# texture: the detail maps' edge (1024, 2048 or 4096) for a large prop seen up close (the batch-14 gatestone).
# roll: degrees the fit turns the prop about the vertical past the pose it scores best (the item fit's --roll), for
# a near-symmetric box that fits backwards: the batch-02 closed book's spine landed where retail's fore-edge is, so
# the shelf books that stand on that spine (batch 16) showed their clasps to the room.
# grade: 'fixture' briefs imagegen for a hall's centrepiece made by a master maker (prompts.GRADES), where the
# default is town-made goods (the batch-17 hanging braziers: the reviewer wants important fixtures to impress).
# untwist: 'true' squares each height band of the export up and centres it before any other stretch, for a Meshy
# piece that twists along its height (the batch-16 sandstone bench; export.untwist).
# meshy_views: more views of the accepted concept (batch-relative paths, comma-separated) Meshy builds the mesh from
# beside it, where the three-quarter view alone leaves the shape open: a level front view keeps a bowl's rim level
# (the batch-20 coal pedestal) and a side view pins a back's thickness (the batch-04 couch). The texture still comes
# from the concept.
SETTABLE = frozenset(prompts.FIELDS + STATE + ('notes', 'placed', 'design', 'views', 'heritage', 'pose', 'role',
                                               'item', 'height', 'width', 'facing', 'surfaces', 'radius', 'detail',
                                               'matte', 'tone',
                                               'contrast',
                                               'texture', 'untwist', 'roll', 'grade', 'meshy_views'))
TEXTURES = ('', '1024', '2048', '4096')
POSES = ('', 'free')
HEIGHTS = ('', 'retail', 'box')
WIDTHS = ('', 'retail')
DESIGNS = ('', 'placed', 'retail')
VIEWS = ('front', 'left', 'top')
_KEY = re.compile(r'[a-z0-9][a-z0-9-]*')
_DEGREES = re.compile(r'-?[0-9]{1,3}')
_SURFACES = re.compile(r'0x08[0-9A-Fa-f]{6}(,0x08[0-9A-Fa-f]{6})*')
_RADIUS = re.compile(r'(in|out):([0-9]{1,2}(\.[0-9]+)?)')
_MATTE = re.compile(r'[01]?(\.[0-9]+)?')
_CENTIMETRES = re.compile(r'[0-9]{1,3}(\.[0-9]+)?')


def setup_hex(text):
    value = int(str(text), 16)
    if value >> 24 != 0x02:
        raise SystemExit(f'{text} is not a Setup id (0x02......)')
    return f'0x{value:08X}'


def load(path):
    manifest = json.loads(Path(path).read_text(encoding='utf-8'))
    if manifest.get('version') != VERSION:
        raise SystemExit(f'{path}: unsupported manifest version {manifest.get("version")}')
    return manifest


def save(path, manifest):
    write_json_atomic(Path(path), manifest, indent=1, encoding='utf-8', newline='\n', trailing_newline=True)


def folder(manifest_path):
    """The prop asset folder a manifest belongs to (the manifest sits in its batches/)."""
    return Path(manifest_path).resolve().parent.parent


def find(manifest, key):
    prop = next((row for row in manifest['props'] if row['key'] == key), None)
    if prop is None:
        raise SystemExit(f'{key} is not in {manifest["name"]}')
    return prop


def work_dir(prop):
    return WORK / prop['key']


def refs_dir(prop):
    return work_dir(prop) / 'refs'


def retail_dir(prop):
    return work_dir(prop) / 'retail'


STATIC_MESH = 'mattekar.authored-static-mesh.v1'


def placed_path(prop):
    """The placed prop as one mattekar-authored-prop.v1 file: the payload itself, or for a prop saved as separate
    part meshes ('a.mesh.json+b.mesh.json', the Arcanum's pewter plate) those parts joined in out/props/<key>/."""
    if not prop.get('placed'):
        return None
    sources = [ROOT / part for part in prop['placed'].split('+')]
    if len(sources) == 1 and not is_part_mesh(sources[0]):
        return sources[0]
    joined = work_dir(prop) / 'placed.json'
    if not joined.is_file() or joined.stat().st_mtime < max(source.stat().st_mtime for source in sources):
        parts = {source.name.removesuffix('.json').removesuffix('.mesh'): json.loads(source.read_text(encoding='utf-8'))
                 for source in sources}
        joined.parent.mkdir(parents=True, exist_ok=True)
        write_json_atomic(joined, {'schema': 'mattekar.authored-prop.v1', 'parts': parts}, encoding='utf-8')
    return joined


def stage(prop):
    """refs, describe, generate, review (a concept waits for the reviewer) or accepted."""
    if not (refs_dir(prop) / 'retail_threequarter.png').is_file():
        return 'refs'
    if any(not prop.get(key) for key in prompts.REQUIRED):
        return 'describe'
    if not prop.get('concept'):
        return 'generate'
    return 'accepted' if prop.get('accepted') else 'review'


def is_part_mesh(path):
    """One mesh rather than a prop of parts: a '*.mesh.json' part file, or a whole prop saved as one
    mattekar.authored-static-mesh.v1 mesh (the oak tables and stool)."""
    if path.name.endswith('.mesh.json'):
        return True
    data = json.loads(path.read_text(encoding='utf-8'))
    return data.get('schema') == STATIC_MESH and 'vertices' in data


def resolve_placed(text):
    """A placed prop as a repository path: a bare file name is one of the Holtburg props; parts saved as separate
    *.mesh.json files are joined with '+'."""
    resolved = []
    for part in text.split('+'):
        path = PROPS / part if '/' not in part and '\\' not in part else ROOT / part
        if not path.is_file():
            raise SystemExit(f'{part}: no such placed prop ({path})')
        data = json.loads(path.read_text(encoding='utf-8'))
        if not (data.get('schema') == 'mattekar.authored-prop.v1' or is_part_mesh(path) and 'vertices' in data):
            raise SystemExit(f'{part}: neither a mattekar.authored-prop.v1 prop nor a mesh')
        resolved.append(path.resolve().relative_to(ROOT.resolve()).as_posix())
    return '+'.join(resolved)


def new_manifest(name, rows, style=''):
    props = []
    for row in rows:
        key, setup, *rest = row.split(':')
        if not _KEY.fullmatch(key):
            raise SystemExit(f'{key}: a key is lower-case letters, digits and dashes')
        props.append({'key': key, 'setup': setup_hex(setup), 'placed': resolve_placed(rest[0]) if rest else '',
                      'name': key.replace('-', ' ').title(), 'description': '', 'colours': '', 'signature': '',
                      'keep': '', 'notes': '', 'session': '', 'concept': '', 'accepted': False, 'review': ''})
    if len({prop['key'] for prop in props}) != len(props):
        raise SystemExit('two props share a key')
    return {'version': VERSION, 'name': name, 'heritage': 'aluvian', 'style': style, 'styles': {}, 'gold': {},
            'props': props}


def set_fields(prop, pairs):
    for pair in pairs:
        key, sep, value = pair.partition('=')
        if not sep or key not in SETTABLE:
            raise SystemExit(f'{pair}: expected key=value with key one of {", ".join(sorted(SETTABLE))}')
        if key == 'accepted':
            if value not in ('true', 'false'):
                raise SystemExit('accepted takes true or false')
            prop[key] = value == 'true'
        elif key == 'placed':
            prop[key] = resolve_placed(value) if value else ''
        elif key == 'heritage' and value and value not in prompts.HERITAGES:
            raise SystemExit(f'heritage is one of {", ".join(prompts.HERITAGES)}')
        elif key == 'pose' and value not in POSES:
            raise SystemExit('pose is free, or empty for upright')
        elif key == 'height' and value not in HEIGHTS and not (_CENTIMETRES.fullmatch(value) and float(value) > 0):
            raise SystemExit('height is retail, box or a number of centimetres')
        elif key == 'roll' and value and not _DEGREES.fullmatch(value):
            raise SystemExit('roll is a whole number of degrees')
        elif key == 'grade' and value not in prompts.GRADES:
            raise SystemExit('grade is fixture, or empty for town-made goods')
        elif key == 'untwist' and value not in ('', 'true'):
            raise SystemExit("untwist is true, or empty to keep the fit's own shape")
        elif key == 'width' and value not in WIDTHS:
            raise SystemExit('width is retail, or empty for the fit\'s own')
        elif key == 'facing' and value and not _DEGREES.fullmatch(value):
            raise SystemExit('facing is a whole number of degrees')
        elif key == 'texture' and value not in TEXTURES:
            raise SystemExit('texture is 1024, 2048 or 4096')
        elif key == 'matte' and value and not (_MATTE.fullmatch(value) and float(value) <= 1):
            raise SystemExit('matte is a roughness from 0 to 1')
        elif key == 'tone' and value and value != 'retail' and not (
                len(value.split(',')) in (1, 3) and
                all(part.strip('.') and _MATTE.fullmatch(part) and 0 < float(part) <= 1 for part in value.split(','))):
            raise SystemExit("tone is a base-colour scale above 0, up to 1 (one, or r,g,b), or 'retail'")
        elif key == 'contrast' and value and not (_CENTIMETRES.fullmatch(value) and 1 <= float(value) <= 3):
            raise SystemExit('contrast is a spread about the mean colour, from 1 (unchanged) to 3')
        elif key == 'surfaces' and value and not _SURFACES.fullmatch(value):
            raise SystemExit('surfaces are retail surface ids (0x08......), comma-separated')
        elif key == 'radius' and value and not (_RADIUS.fullmatch(value) and float(value.split(':')[1]) > 0):
            raise SystemExit("radius is in:<metres> or out:<metres> from the Setup's vertical axis")
        elif key == 'design' and value not in DESIGNS:
            raise SystemExit(f'design is one of {", ".join(d for d in DESIGNS if d)}')
        elif key == 'views' and not set(filter(None, value.split(','))) <= set(VIEWS):
            raise SystemExit(f'views are some of {", ".join(VIEWS)}, comma-separated')
        else:
            prop[key] = value


def blender(*args):
    from tools import art_tools  # noqa: PLC0415 -- only the render needs Blender
    exe = art_tools.find_blender()
    if not exe:
        raise SystemExit('Blender not found (setup-art.bat --check)')
    result = subprocess.run([str(exe), '-b', '--factory-startup', '-P', str(HERE / 'blender_prop_render.py'), '--',
                             *map(str, args)], capture_output=True, text=True)
    if result.returncode != 0 or 'Traceback' in result.stdout + result.stderr:
        raise SystemExit(f'blender_prop_render.py failed:\n{result.stdout[-2000:]}\n{result.stderr[-2000:]}')


def make_refs(prop):
    """Export the retail Setup and render it, and the placed prop, from the same cameras."""
    retail = retail_dir(prop)
    retail.mkdir(parents=True, exist_ok=True)
    subprocess.run([str(DATPIPE), '--dat', str(ROOT / 'dat'), '--out', str(retail), 'export', prop['setup']],
                   check=True, capture_output=True)
    refs = refs_dir(prop)
    views = (REFERENCE_PIXELS, prop.get('facing') or 0)
    blender(refs, 'retail', retail / f"setup_{prop['setup']}.gltf", *views)
    if prop.get('placed'):
        blender(refs, 'placed', placed_path(prop), *views)
    for path in refs.glob('*_soft.png'):
        path.unlink()
    for path in soft_reference.soften(refs):
        if not path.name.startswith('retail_'):
            path.unlink()  # only retail is blurred: the placed prop is our own design, to be followed closely


def cmd_refs(args):
    manifest = load(args.manifest)
    targets = [find(manifest, key) for key in args.keys] if args.keys else manifest['props']
    with ThreadPoolExecutor(4) as pool:
        for prop, error in zip(targets, pool.map(_try_refs, targets)):
            print(f"  {prop['key']:<20} {error or 'ok'}")


def _try_refs(prop):
    try:
        make_refs(prop)
    except (subprocess.CalledProcessError, SystemExit) as error:
        return f'FAILED: {error}'
    return ''


def follows_placed(prop):
    return bool(prop.get('placed')) and prop.get('design') != 'retail'


def extra_views(prop):
    return [view for view in prop.get('views', '').split(',') if view]


def heritage_of(manifest, prop):
    return prop.get('heritage') or manifest.get('heritage', '')


def style_of(manifest, prop):
    """The prop's heritage's style line (manifest 'styles'), else the batch's one 'style'."""
    return manifest.get('styles', {}).get(heritage_of(manifest, prop)) or manifest.get('style', '')


def gold_reference(manifest_path, manifest, prop):
    """The approved concept that sets the style for the prop's heritage (manifest 'gold': heritage -> concept)."""
    gold = manifest.get('gold') or {}
    if isinstance(gold, str):  # a batch made before heritages: one gold for every prop
        gold = {heritage_of(manifest, prop): gold} if gold else {}
    path = gold.get(heritage_of(manifest, prop))
    return (folder(manifest_path) / path).resolve() if path and path != prop.get('concept') else None


def references(manifest_path, manifest, prop):
    """The retail render, then the placed prop, more retail views and the batch's gold, as prompts.build names them."""
    refs = [refs_dir(prop) / 'retail_threequarter_soft.png']
    if follows_placed(prop):
        refs.append(refs_dir(prop) / 'placed_threequarter.png')
    refs += [refs_dir(prop) / f'retail_{view}_soft.png' for view in extra_views(prop)]
    gold = gold_reference(manifest_path, manifest, prop)
    if gold:
        refs.append(gold)
    return refs


def prompt_for(manifest_path, manifest, prop):
    refs = references(manifest_path, manifest, prop)
    spec = {key: prop[key] for key in prompts.FIELDS if prop.get(key)}
    return prompts.build(spec, style_of(manifest, prop), heritage=heritage_of(manifest, prop), placed=follows_placed(prop),
                         gold=gold_reference(manifest_path, manifest, prop) is not None,
                         views=extra_views(prop), grade=prop.get('grade', '')), refs


def file_concept(manifest_path, prop, image):
    concepts = folder(manifest_path) / 'concepts'
    concepts.mkdir(parents=True, exist_ok=True)
    taken = len(list(concepts.glob(f"{prop['key']}-v*.png")))
    target = concepts / f"{prop['key']}-v{taken + 1}.png"
    shutil.copyfile(image, target)
    prop['concept'] = target.relative_to(folder(manifest_path)).as_posix()


def cmd_generate(args):
    manifest = load(args.manifest)
    targets = [find(manifest, key) for key in args.keys] if args.keys else \
        [prop for prop in manifest['props'] if stage(prop) == 'generate']
    waiting = [prop['key'] for prop in targets if stage(prop) in ('refs', 'describe')]
    if waiting:
        raise SystemExit(f'run refs and describe these first: {", ".join(waiting)}')
    scratch = WORK / 'imagegen'
    scratch.mkdir(parents=True, exist_ok=True)

    def one(prop):
        prompt, refs = prompt_for(args.manifest, manifest, prop)
        taken = len(list((folder(args.manifest) / 'concepts').glob(f"{prop['key']}-v*.png")))
        session = f"prop-{manifest['name']}-{prop['key']}" + (f'-{taken + 1}' if taken else '')
        return prop, session, client.generate(prompt, refs, session, scratch)

    with imagegen.ImageGen() as client, ThreadPoolExecutor(4) as pool:
        for future in [pool.submit(one, prop) for prop in targets]:
            try:
                prop, session, image = future.result()
            except imagegen.ImageGenError as error:
                print(f'  FAILED: {error}')
                continue
            prop['session'] = session
            file_concept(args.manifest, prop, image)
            prop['accepted'] = False
            print(f"  {prop['key']:<20} -> {prop['concept']}")
            save(args.manifest, manifest)


def cmd_refine(args):
    manifest = load(args.manifest)
    targets = [prop for prop in manifest['props'] if prop.get('review') and prop.get('session')]
    if not targets:
        print('no prop has a review note and a session')
        return

    def one(prop):
        feedback = (f"{prop['review'].rstrip('.')}. Change only that; keep everything else as it is, in the same "
                    "view, lighting and background.")
        return prop, client.refine(prop['session'], feedback)

    with imagegen.ImageGen() as client, ThreadPoolExecutor(4) as pool:
        for future in [pool.submit(one, prop) for prop in targets]:
            try:
                prop, image = future.result()
            except imagegen.ImageGenError as error:
                print(f'  FAILED: {error}')
                continue
            file_concept(args.manifest, prop, image)
            prop['review'] = ''
            prop['accepted'] = False
            print(f"  {prop['key']:<20} -> {prop['concept']}")
            save(args.manifest, manifest)


# The fit's detail LOD budget (blender_align.py detail_budget): Meshy remeshes to it, so the fit keeps Meshy's UVs.
# A prop with much fine carving names a larger one (`detail`): at 12,000 the garden fountain's knotwork and scales
# collapsed and a rim corner broke (reviewer: 40,000 is not unreasonable there).
DETAIL_TRIANGLES = 12000


def detail_triangles(prop):
    return int(prop.get('detail') or DETAIL_TRIANGLES)


def meshy_images(prop):
    """The images a Meshy run builds a prop from: its concept first (the texture's source), then its meshy_views."""
    views = [view.strip() for view in (prop.get('meshy_views') or '').split(',') if view.strip()]
    return [prop['concept'], *views]


def meshy_dir(prop):
    return work_dir(prop) / 'meshy'


def next_run(prop):
    taken = [int(path.name[1:]) for path in meshy_dir(prop).glob('r*') if path.name[1:].isdigit()]
    return meshy_dir(prop) / f'r{max(taken, default=0) + 1}'


def cmd_meshy(args):
    """A Meshy API run (35 credits, no free retry) from each accepted prop's concept, into out/props/<key>/meshy/r<N>/:
    an untextured mesh, Meshy's remesh of it to the fit's detail budget, then Meshy's texture of the remeshed mesh,
    so the fit keeps Meshy's own UV layout (#4194). Props that already have a run are skipped unless named."""
    from tools.items import meshy_api  # noqa: PLC0415 -- only this command needs the key
    manifest = load(args.manifest)
    base = folder(args.manifest)
    if args.keys:
        targets = [find(manifest, key) for key in args.keys]
    else:
        targets = [prop for prop in manifest['props'] if prop.get('accepted') and not any(meshy_dir(prop).glob('r*'))]
    unready = [prop['key'] for prop in targets if not (prop.get('accepted') and prop.get('concept'))]
    if unready:
        raise SystemExit(f'not accepted yet: {", ".join(unready)}')
    meshy_api._key()  # fail before any run when the key is missing

    def one(prop):
        task, steps = meshy_api.textured_low([str(base / path) for path in meshy_images(prop)], detail_triangles(prop))
        target = next_run(prop)
        meta = meshy_api.download(task, str(target))
        write_json_atomic(target / 'source.json', {'concept': prop['concept'], 'views': meshy_images(prop)[1:],
                                                   'task': steps['retexture'], 'steps': steps},
                          indent=1, encoding='utf-8')
        return prop, target, meta

    with ThreadPoolExecutor(args.parallel) as pool:
        for future in [pool.submit(one, prop) for prop in targets]:
            try:
                prop, target, meta = future.result()
            except Exception as error:  # noqa: BLE001 -- one failed run must not lose the others
                print(f'  FAILED: {error}', flush=True)
                continue
            print(f"  {prop['key']:<20} {meta['status']:<9} {meta.get('consumed_credits')} credits -> {target}",
                  flush=True)


def cmd_rank(args):
    """The unremastered props standing in the given towns, best candidates first (rank.py), with a thumbnail sheet."""
    from tools.props import rank  # noqa: PLC0415 -- reads the world exports and datpipe only here
    if args.bare:
        for row in rank.bare():
            print(f"  {row['kind']:<5} {row['part']}  placed {row['placements']:5}  {row['role']:<24}"
                  f" {row['setup']} {row.get('frame') or ''}")
        return
    if args.twins:
        from tools.props import twins  # noqa: PLC0415 -- inspects every placed model through datpipe
        for row in twins.twins():
            notes = (' (named in the source)' if row['named'] else '') + (' (lit differs)' if row['lit_differs'] else '')
            notes += ' (scaled)' if row['scaled'] else ''
            notes += ''.join(f' copy {copy} of {original}' for copy, original in row['copies'])
            print(f"  {row['kind']:<5} {row['model']}  placed {row['placements']:5}  {row['role']:<24}"
                  f" twin of {row['twin_of']} {row.get('frame') or ''}{notes}")
        return
    rows = rank.rank(args.towns or rank.cities(), args.radius)[:args.top]
    for row in rows:
        names = ','.join(row['towns'])
        print(f"  {row['setup']}  towns {len(row['towns']):2} {names[:40]:<40} placed {row['placements']:5}"
              f"  triangles {row['triangles']}")
    if args.sheet:
        def render(setup):
            prop = {'key': f"rank-{setup[4:].lower()}", 'setup': setup}
            view = refs_dir(prop) / 'retail_threequarter.png'
            if not view.is_file():
                try:
                    make_refs(prop)
                except (subprocess.CalledProcessError, SystemExit):
                    return None
            return view if view.is_file() else None
        rank.contact_sheet(rows, args.sheet, render)
        print(f'sheet: {args.sheet}')


def cmd_placements(args):
    from tools.props import placements  # noqa: PLC0415 -- reads the world exports only here
    manifest = load(args.manifest)
    split = placements.by_heritage([int(prop['setup'], 16) for prop in manifest['props']])
    print('placements by the heritage of their landblock (a hint: none is a dungeon or the wilds)')
    for prop in manifest['props']:
        counts = split.get(int(prop['setup'], 16), {})
        total = sum(counts.values()) or 1
        shares = '  '.join(f'{name} {100 * count // total}%' for name, count in counts.items())
        print(f"  {prop['key']:<20} {heritage_of(manifest, prop) or '-':<10} {sum(counts.values()):6d}  {shares}")


def cmd_check(args):
    """Each prop's light and flame program, its same-model twins and its bare parts, before concepts (intake.py)."""
    from tools.props import intake  # noqa: PLC0415 -- reads the world exports and datpipe only here
    manifest = load(args.manifest)
    rows = intake.run(manifest, args.data_root) if args.data_root else intake.run(manifest)
    print(f"{manifest['name']}: fire, twins and bare parts to plan for (report only)")
    print(*intake.report(rows), sep='\n')


def cmd_retexture(args):
    """Meshy's remesh of each named prop's latest run to the detail budget, then Meshy's texture of that remesh from
    the prop's concept (15 credits), as the next run: the accepted shape with Meshy's own UV layout (#4194). The
    paint is new, so the result goes back to the reviewer."""
    from tools.items import meshy_api  # noqa: PLC0415 -- only this command needs the key
    manifest = load(args.manifest)
    base = folder(args.manifest)
    targets = [find(manifest, key) for key in args.keys]
    meshy_api._key()

    def one(prop):
        run = latest_run(prop)
        if not run:
            raise RuntimeError(f"{prop['key']} has no Meshy run")
        source = json.loads((run / 'source.json').read_text(encoding='utf-8'))
        steps = {'source': source['task']}
        for kind, start in (('remesh', lambda: meshy_api.remesh(steps['source'], detail_triangles(prop))),
                            ('retexture', lambda: meshy_api.retexture(steps['remesh'], str(base / prop['concept'])))):
            steps[kind] = start()
            task = meshy_api.wait(steps[kind], kind=kind)
            if task['status'] != 'SUCCEEDED':
                raise RuntimeError(f"{prop['key']}: Meshy {kind} {task['status']}: {task.get('task_error')}")
        target = next_run(prop)
        meta = meshy_api.download(task, str(target))
        write_json_atomic(target / 'source.json', {'concept': prop['concept'], 'task': steps['retexture'],
                                                   'retextured_from': run.name, 'steps': steps}, indent=1,
                          encoding='utf-8')
        return prop, target, meta

    with ThreadPoolExecutor(args.parallel) as pool:
        for future in [pool.submit(one, prop) for prop in targets]:
            try:
                prop, target, meta = future.result()
            except Exception as error:  # noqa: BLE001 -- one failed run must not lose the others
                print(f'  FAILED: {error}', flush=True)
                continue
            print(f"  {prop['key']:<20} {meta['status']:<9} -> {target}", flush=True)


def latest_run(prop):
    runs = sorted((path for path in meshy_dir(prop).glob('r*') if path.name[1:].isdigit()),
                  key=lambda path: int(path.name[1:]))
    return runs[-1] if runs else None


def item_run(prop, run):
    """The item pipeline's copy of a Meshy run (out/items/<setup>/meshy/r<N>), where its fit writes. A piece of a
    Setup keeps its own copy (<key>-r<N>): the Setup's other pieces number their runs the same way."""
    name = f"{prop['key']}-{run.name}" if is_piece(prop) else run.name
    return ROOT / 'out' / 'items' / prop['setup'] / 'meshy' / name


def is_piece(prop):
    """Whether the prop stands for one piece of its Setup (``surfaces`` or ``radius``), not the whole."""
    return bool(prop.get('surfaces') or prop.get('radius'))


# glTF accessor component types and element widths, as numpy reads them.
_COMPONENTS = {5121: 'u1', 5123: '<u2', 5125: '<u4', 5126: '<f4'}
_WIDTHS = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4}


def _cut_by_radius(gltf, source, target_bin, radius):
    """Keep the triangles whose centre lies on the radius's side ('in:<m>' or 'out:<m>') of the vertical axis (glTF
    Y up), rewriting each primitive it cuts into a compact copy in one new buffer, target_bin, beside the export."""
    import numpy  # noqa: PLC0415 -- only a radius cut reads the geometry
    side, metres = radius.split(':')
    limit = float(metres)
    buffers = [(source.parent / buffer['uri']).read_bytes() for buffer in gltf['buffers']]

    def read(index):
        accessor = gltf['accessors'][index]
        view = gltf['bufferViews'][accessor['bufferView']]
        width = _WIDTHS[accessor['type']]
        if view.get('byteStride', 0) not in (0, numpy.dtype(_COMPONENTS[accessor['componentType']]).itemsize * width):
            raise SystemExit(f'{source.name}: interleaved accessors are not supported')
        data = numpy.frombuffer(buffers[view['buffer']], dtype=_COMPONENTS[accessor['componentType']],
                                count=accessor['count'] * width,
                                offset=view.get('byteOffset', 0) + accessor.get('byteOffset', 0))
        return data.reshape(-1, width) if width > 1 else data

    blob = bytearray()
    new_buffer = len(gltf['buffers'])

    def write(array, accessor_type, target):
        array = numpy.ascontiguousarray(array)
        while len(blob) % 4:
            blob.append(0)
        gltf['bufferViews'].append({'buffer': new_buffer, 'byteOffset': len(blob), 'byteLength': array.nbytes,
                                    'target': target})
        blob.extend(array.tobytes())
        accessor = {'bufferView': len(gltf['bufferViews']) - 1, 'count': len(array), 'type': accessor_type,
                    'componentType': {'<f4': 5126, '<u4': 5125}[array.dtype.str]}
        if accessor_type == 'VEC3':
            accessor.update(min=array.min(axis=0).tolist(), max=array.max(axis=0).tolist())
        gltf['accessors'].append(accessor)
        return len(gltf['accessors']) - 1

    for mesh in gltf['meshes']:
        kept = []
        for primitive in mesh['primitives']:
            if 'indices' not in primitive:
                raise SystemExit(f'{source.name}: a primitive without indices cannot be cut')
            triangles = read(primitive['indices']).astype(numpy.uint32).reshape(-1, 3)
            positions = read(primitive['attributes']['POSITION'])
            centres = positions[triangles].mean(axis=1)
            distance = numpy.hypot(centres[:, 0], centres[:, 2])
            triangles = triangles[distance < limit if side == 'in' else distance >= limit]
            if not len(triangles):
                continue
            used, remapped = numpy.unique(triangles, return_inverse=True)
            primitive['attributes'] = {
                name: write(read(index)[used].astype('<f4'), gltf['accessors'][index]['type'], 34962)
                for name, index in primitive['attributes'].items()}
            primitive['indices'] = write(remapped.astype('<u4').reshape(-1), 'SCALAR', 34963)
            kept.append(primitive)
        mesh['primitives'] = kept
    gltf['buffers'].append({'uri': target_bin.name, 'byteLength': len(blob)})
    target_bin.write_bytes(bytes(blob))


def piece_gltf(prop):
    """The retail Setup cut down to the piece a prop stands for (its ``surfaces``, its ``radius``), written beside
    the Setup's export; None for a prop that is the whole Setup."""
    if not is_piece(prop):
        return None
    source = retail_dir(prop) / f"setup_{prop['setup']}.gltf"
    if not source.is_file():
        raise SystemExit(f"{prop['key']}: no retail export yet (run refs)")
    gltf = json.loads(source.read_text(encoding='utf-8'))
    # One file per piece: cmd_fit fits a Setup's pieces in parallel.
    target = source.with_name(f"piece_{prop['setup']}_{prop['key']}.gltf")
    if prop.get('surfaces'):
        wanted = {name.upper() for name in prop['surfaces'].split(',')}
        keep = {index for index, material in enumerate(gltf.get('materials', []))
                if material.get('name', '').removeprefix('surface_').upper() in wanted}
        for mesh in gltf['meshes']:
            mesh['primitives'] = [primitive for primitive in mesh['primitives'] if primitive.get('material') in keep]
    if prop.get('radius'):
        _cut_by_radius(gltf, source, target.with_suffix('.bin'), prop['radius'])
    kept = {}
    for index, mesh in enumerate(gltf['meshes']):
        if mesh['primitives']:
            kept[index] = len(kept)
    if not kept:
        raise SystemExit(f"{prop['key']}: nothing of {prop['setup']} is left in its piece "
                         f"(surfaces {prop.get('surfaces') or 'all'}, radius {prop.get('radius') or 'all'})")
    # A mesh left with nothing is not valid glTF: drop it, and the nodes that drew it draw nothing.
    gltf['meshes'] = [mesh for mesh in gltf['meshes'] if mesh['primitives']]
    for node in gltf.get('nodes', []):
        if 'mesh' in node:
            if node['mesh'] in kept:
                node['mesh'] = kept[node['mesh']]
            else:
                del node['mesh']
    write_json_atomic(target, gltf, encoding='utf-8')
    return target


def fit_one(prop):
    """Fit the prop's latest Meshy run to the retail Setup with the item fit, which stands it on retail's base and
    bakes the two LODs the portable item uses: --kind upright (turned only about the vertical) unless the prop's pose
    is free (--kind prop). Returns its ALIGN_REPORT line."""
    run = latest_run(prop)
    if not run:
        raise SystemExit(f"{prop['key']} has no Meshy run")
    target = item_run(prop, run)
    if not target.exists():
        shutil.copytree(run, target)
    if not (ROOT / 'out' / 'items' / prop['setup'] / f"setup_{prop['setup']}.gltf").is_file():
        subprocess.run([sys.executable, '-m', 'tools.items.pipeline', 'refs', prop['setup']], cwd=ROOT, check=True,
                       capture_output=True)
    command = [sys.executable, '-m', 'tools.items.pipeline', 'fit', prop['setup'], '--kind',
               'prop' if prop.get('pose') == 'free' else 'upright', '--run', target.name,
               '--detail-budget', str(detail_triangles(prop)), '--detail-map', prop.get('texture') or '1024']
    if prop.get('roll'):
        command += ['--roll', prop['roll']]
    piece = piece_gltf(prop)
    if piece:
        command += ['--retail', str(piece)]
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    report = next((line for line in result.stdout.splitlines() if line.startswith('ALIGN_REPORT')), '')
    if result.returncode != 0 or not report:
        raise SystemExit(f"fit failed:\n{result.stdout[-1500:]}\n{result.stderr[-1500:]}")
    return report


def cmd_fit(args):
    manifest = load(args.manifest)
    targets = [find(manifest, key) for key in args.keys] if args.keys else \
        [prop for prop in manifest['props'] if latest_run(prop)]

    def one(prop):
        try:
            return prop, fit_one(prop)
        except SystemExit as error:
            return prop, f'FAILED: {error}'

    with ThreadPoolExecutor(args.parallel) as pool:
        for prop, report in pool.map(one, targets):
            if report.startswith('ALIGN_REPORT'):
                align = json.loads(report.split(' ', 1)[1])
                report = (f"extent {align['extent_ratio']}  mean {align['mean_dist_generated_to_retail_pct_len']}%"
                          f"/{align['mean_dist_retail_to_generated_pct_len']}%  "
                          f"tris {[lod['tris'] for lod in align['lods']]}")
            print(f"  {prop['key']:<20} {report}", flush=True)


def retail_height_cm(prop):
    """Retail's height when the prop's top must stay where retail's is (height=retail: furniture that tableware
    settles on), the height a number sets, else None."""
    if _CENTIMETRES.fullmatch(prop.get('height', '')):
        return float(prop['height'])
    if prop.get('height') != 'retail':
        return None
    extent = json.loads((refs_dir(prop) / 'retail.json').read_text(encoding='utf-8'))['extent_m']
    return extent[2] * 100


def cmd_export(args):
    """Each fitted prop as a 'baked' placed-prop payload (export.py) in out/props/<key>/export/."""
    from tools.props import export  # noqa: PLC0415
    manifest = load(args.manifest)
    targets = [find(manifest, key) for key in args.keys] if args.keys else \
        [prop for prop in manifest['props'] if latest_run(prop) or prop.get('item')]
    for prop in targets:
        if prop.get('item'):
            source = ROOT / 'ue' / 'SourceArt' / 'Mattekar' / 'Items' / prop['item']
            written = export.write_payload(None, work_dir(prop) / 'export', prop['key'].replace('-', '_'), source)
            print(f"  {prop['key']:<20} from item {prop['item']}: {', '.join(written)}")
            continue
        aligned = item_run(prop, latest_run(prop)) / 'aligned.glb'
        if not aligned.is_file():
            print(f"  {prop['key']:<20} not fitted")
            continue
        retail_gltf = piece_gltf(prop) or retail_dir(prop) / f"setup_{prop['setup']}.gltf"
        box = export.retail_box(retail_gltf) if prop.get('height') == 'box' else None
        footprint = export.retail_box(retail_gltf) if prop.get('width') == 'retail' else None
        written = export.write_payload(aligned, work_dir(prop) / 'export', prop['key'].replace('-', '_'),
                                       baked=aligned.parent / 'baked', height_cm=retail_height_cm(prop), box=box,
                                       footprint=footprint, twisted=prop.get('untwist') == 'true')
        print(f"  {prop['key']:<20} {', '.join(written)}")


def promote_role(props, provenance, art_source):
    """Copy the exports of the props that share a role into ue/SourceArt/.../Holtburg/Props as the 'baked' family's
    payload for it, replacing that role's earlier provenance entry; returns the file names written. One prop is the
    payload as exported; the pieces of a Setup (``surfaces``) are its parts, in the manifest's order."""
    import hashlib  # noqa: PLC0415
    role = props[0]['role']
    payload = f'{role}-meshy.json'
    exports = [work_dir(prop) / 'export' / f"{prop['key'].replace('-', '_')}.json" for prop in props]
    if len(props) == 1:
        shutil.copyfile(exports[0], PROPS / payload)
    else:
        merged = json.loads(exports[0].read_text(encoding='ascii'))
        for path in exports[1:]:
            merged['parts'].update(json.loads(path.read_text(encoding='ascii'))['parts'])
        write_json_atomic(PROPS / payload, merged, encoding='ascii')
    # Every part an export holds brings its maps: a recipe can split one (the brazier's glowing '<part>_embers').
    owners = [(prop, part) for prop, path in zip(props, exports)
              for part in json.loads(path.read_text(encoding='ascii'))['parts']]
    maps = [f'{part}-{channel}.png' for _, part in owners for channel in ('base', 'normal', 'mr')]
    for prop, name in zip([prop for prop, _ in owners for _ in range(3)], maps):
        shutil.copyfile(work_dir(prop) / 'export' / name, PROPS / name)
        provenance['files'][name] = hashlib.sha256((PROPS / name).read_bytes()).hexdigest()
    sources = [f"release/items/{prop['item']}" if prop.get('item') else
               f"{art_source}/meshy/{prop['key']}-{latest_run(prop).name}.glb" for prop in props]
    fitted = [source if prop.get('item') else f"{art_source}/fitted/{prop['key']}.glb"
              for prop, source in zip(props, sources)]
    provenance['assets'] = [entry for entry in provenance['assets'] if entry['role'] != role]
    provenance['assets'].append({
        'role': role, 'family': 'baked', 'file': payload,
        'sha256': hashlib.sha256((PROPS / payload).read_bytes()).hexdigest(),
        'source': '+'.join(sources), 'export': '+'.join(fitted), 'lods': 4})
    return [payload, *maps]


def by_role(manifest, targets):
    """The props to promote grouped by role, in the manifest's order. A role several props share is one payload of
    all of them (the pieces of a Setup), so it is promoted whole or not at all: a payload missing a piece replaces
    the role's entry and the game, which loads every part or none, falls back to retail."""
    roles = {}
    for prop in targets:
        if not prop.get('role'):
            raise SystemExit(f"{prop['key']}: set its role (the placed-prop role, PropName with dashes) first")
        roles.setdefault(prop['role'], []).append(prop)
    for role, props in roles.items():
        pieces = [prop for prop in manifest['props'] if prop.get('role') == role]
        if len(pieces) == 1:
            continue
        if not all(is_piece(prop) for prop in pieces):
            raise SystemExit(f"{role}: {', '.join(prop['key'] for prop in pieces)} share it, so each names its "
                             'surfaces or radius (the piece of the Setup it stands for)')
        missing = [prop['key'] for prop in pieces if all(prop is not chosen for chosen in props)]
        if missing:
            raise SystemExit(f"{role}: its payload is every piece of the Setup; {', '.join(missing)} must be "
                             'accepted, exported and promoted with the rest')
        roles[role] = pieces
    return roles


def cmd_promote(args):
    """Every accepted, exported prop into the product's placed-prop payloads (import_authored_props.py then saves
    them in the editor), and its Meshy run and fitted model into art-lab beside the batch for the source record."""
    manifest = load(args.manifest)
    targets = [find(manifest, key) for key in args.keys] if args.keys else \
        [prop for prop in manifest['props'] if prop.get('accepted') and (work_dir(prop) / 'export').is_dir()]
    provenance_path = PROPS / 'provenance.json'
    provenance = json.loads(provenance_path.read_text(encoding='ascii'))
    base = folder(args.manifest)
    art_source = base.relative_to(base.parents[2]).as_posix()  # source/assets/remastered-props
    for sub in ('meshy', 'fitted'):
        (base / sub).mkdir(exist_ok=True)
    for role, props in by_role(manifest, targets).items():
        written = promote_role(props, provenance, art_source)
        print(f"  {'+'.join(prop['key'] for prop in props):<20} {role:<16} {', '.join(written)}")
        for prop in props:
            if prop.get('item'):
                continue  # its source is the released item payload
            run = latest_run(prop)
            shutil.copyfile(run / 'model.glb', base / 'meshy' / f"{prop['key']}-{run.name}.glb")
            shutil.copyfile(item_run(prop, run) / 'aligned.glb', base / 'fitted' / f"{prop['key']}.glb")
    write_json_atomic(provenance_path, provenance, indent=2, encoding='ascii', newline='\n', trailing_newline=True)


def cmd_finish(args):
    """The pewter finish (finish.py) on each fitted prop's baked maps; then payload and export re-read them."""
    from tools.props import finish  # noqa: PLC0415
    manifest = load(args.manifest)
    targets = [find(manifest, key) for key in args.keys] if args.keys else         [prop for prop in manifest['props'] if latest_run(prop) and not prop.get('item')]
    for prop in targets:
        run = item_run(prop, latest_run(prop))
        if not (run / 'baked').is_dir():
            print(f"  {prop['key']:<20} not fitted")
            continue
        tone = prop.get('tone') or '1'
        tone = tone if tone == 'retail' else [float(value) for value in tone.split(',')]
        factor = finish.finish_run(run, float(prop.get('matte') or 0), tone if tone == 'retail' else
                                   (tone[0] if len(tone) == 1 else tone),
                                   sorted((retail_dir(prop) / 'textures').glob('*.png')),
                                   float(prop.get('contrast') or 1))
        print(f"  {prop['key']:<20} metal lift x{factor:.2f}")


def cmd_new(args):
    if Path(args.manifest).exists():
        raise SystemExit(f'{args.manifest} exists')
    manifest = new_manifest(args.name, args.props, args.style)
    Path(args.manifest).parent.mkdir(parents=True, exist_ok=True)
    save(args.manifest, manifest)
    print(f"{len(manifest['props'])} props in {args.manifest}")


def cmd_set(args):
    manifest = load(args.manifest)
    set_fields(find(manifest, args.key), args.values)
    save(args.manifest, manifest)


def cmd_gold(args):
    manifest = load(args.manifest)
    prop = find(manifest, args.key)
    if not prop.get('concept'):
        raise SystemExit(f'{args.key} has no concept')
    gold = manifest.get('gold') or {}
    if isinstance(gold, str):
        gold = {manifest.get('heritage', ''): gold} if gold else {}
    gold[heritage_of(manifest, prop)] = prop['concept']
    manifest['gold'] = gold
    save(args.manifest, manifest)
    print(f"{args.key} sets the style for {heritage_of(manifest, prop) or 'every'} prop")


def cmd_accept(args):
    manifest = load(args.manifest)
    props = [find(manifest, key) for key in args.keys] if args.keys else \
        [prop for prop in manifest['props'] if prop.get('concept')]
    for prop in props:
        if not prop.get('concept'):
            raise SystemExit(f"{prop['key']} has no concept")
        prop['accepted'] = True
    save(args.manifest, manifest)
    print(f'{len(props)} accepted')


def cmd_status(args):
    manifest = load(args.manifest)
    print(manifest['name'], ' gold:', manifest.get('gold') or '-')
    for prop in manifest['props']:
        note = f"  review: {prop['review']}" if prop.get('review') else ''
        print(f"  {prop['key']:<20} {prop['setup']}  {'placed' if prop.get('placed') else 'retail':<6} "
              f"{stage(prop):<9}{note}")


def cmd_prompt(args):
    manifest = load(args.manifest)
    prompt, refs = prompt_for(args.manifest, manifest, find(manifest, args.key))
    print(prompt)
    print('\nreferences:', *refs, sep='\n  ')


def _review():
    from tools.props import review  # noqa: PLC0415 -- review imports this module
    return review


def main(argv=None):
    parser = argparse.ArgumentParser(prog='py -m tools.props.pipeline', description=__doc__.split('\n')[0])
    commands = parser.add_subparsers(dest='command', required=True)
    new = commands.add_parser('new')
    new.add_argument('manifest')
    new.add_argument('--name', required=True)
    new.add_argument('--style', default='')
    new.add_argument('props', nargs='+', help='key:setup[:placed prop JSON]')
    new.set_defaults(run=cmd_new)
    setter = commands.add_parser('set')
    setter.add_argument('manifest')
    setter.add_argument('key')
    setter.add_argument('values', nargs='+')
    setter.set_defaults(run=cmd_set)
    finisher = commands.add_parser('finish', help='brighten and polish the metal of fitted props (finish.py)')
    finisher.add_argument('manifest')
    finisher.add_argument('keys', nargs='*')
    finisher.set_defaults(run=cmd_finish)
    for name, run in (('status', cmd_status), ('refine', cmd_refine), ('placements', cmd_placements)):
        command = commands.add_parser(name)
        command.add_argument('manifest')
        command.set_defaults(run=run)
    for name, run in (('refs', cmd_refs), ('generate', cmd_generate), ('accept', cmd_accept)):
        command = commands.add_parser(name)
        command.add_argument('manifest')
        command.add_argument('keys', nargs='*')
        command.set_defaults(run=run)
    meshy = commands.add_parser('meshy', help='Meshy API runs for accepted props (35 credits each)')
    meshy.add_argument('manifest')
    meshy.add_argument('keys', nargs='*')
    meshy.add_argument('--parallel', type=int, default=6)
    meshy.set_defaults(run=cmd_meshy)
    retexture = commands.add_parser('retexture', help="Meshy's remesh and texture of a prop's latest run, keeping "
                                    'its shape (15 credits each)')
    retexture.add_argument('manifest')
    retexture.add_argument('keys', nargs='+')
    retexture.add_argument('--parallel', type=int, default=6)
    retexture.set_defaults(run=cmd_retexture)
    fit = commands.add_parser('fit', help="the item fit of each prop's latest Meshy run (upright unless pose=free)")
    fit.add_argument('manifest')
    fit.add_argument('keys', nargs='*')
    fit.add_argument('--parallel', type=int, default=3)
    fit.set_defaults(run=cmd_fit)
    exporter = commands.add_parser('export', help='fitted props as placed-prop payloads')
    exporter.add_argument('manifest')
    exporter.add_argument('keys', nargs='*')
    exporter.set_defaults(run=cmd_export)
    promote = commands.add_parser('promote', help='exported props into the product placed-prop payloads')
    promote.add_argument('manifest')
    promote.add_argument('keys', nargs='*')
    promote.set_defaults(run=cmd_promote)
    for name, run in (('gold', cmd_gold), ('prompt', cmd_prompt)):
        command = commands.add_parser(name)
        command.add_argument('manifest')
        command.add_argument('key')
        command.set_defaults(run=run)
    checker = commands.add_parser('check', help="each prop's light, flame program, same-model twins and bare parts")
    checker.add_argument('manifest')
    checker.add_argument('--data-root', default='',
                         help='a checkout whose dat/, AcAssets and datpipe build to read (a worktree has none)')
    checker.set_defaults(run=cmd_check)
    ranker = commands.add_parser('rank', help='unremastered props in the given towns, best candidates first')
    ranker.add_argument('towns', nargs='*', help='map catalog cities (holtburg arwic yaraq shoushi); none: all 31')
    ranker.add_argument('--radius', type=int, default=2, help='landblocks round each town centre')
    ranker.add_argument('--top', type=int, default=60)
    ranker.add_argument('--sheet', default='', help='write a thumbnail sheet of the ranked props here')
    ranker.add_argument('--bare', action='store_true',
                        help="instead: remastered props' bare parts and unlit bare fixtures still drawn in retail "
                             '(RoleEntries, EffectsSetup)')
    ranker.add_argument('--twins', action='store_true',
                        help="instead: placed models that draw a remastered prop's geometry under ids no role maps "
                             '(a duplicated GfxObj, #4882)')
    ranker.set_defaults(run=cmd_rank)
    review = commands.add_parser('review', help='the review page on 127.0.0.1')
    review.add_argument('manifest')
    review.add_argument('--port', type=int, default=8767)
    review.set_defaults(run=lambda args: _review().serve(args.manifest, args.port))
    feedback = commands.add_parser('feedback', help="print the reviewer's submitted rounds")
    feedback.add_argument('manifest')
    feedback.add_argument('--after', type=int, default=0, help='only rounds after this one')
    feedback.add_argument('--wait', action='store_true', help='block until there is one')
    feedback.set_defaults(run=lambda args: _review().show_feedback(args.manifest, args.after, args.wait))
    args = parser.parse_args(argv)
    args.run(args)


if __name__ == '__main__':
    main()
