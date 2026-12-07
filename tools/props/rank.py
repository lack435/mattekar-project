"""Which props to remaster next: the retail props that stand in and around chosen towns, oldest art first.

A town is its map catalog record (canonical_pois_v1.json, category 'city'): its map coordinates give the landblock
at its centre, and every landblock within ``radius`` of it counts (the town and its outskirts; a building's interior
cells belong to its landblock). The candidates are the Setups placed there, as landblock objects or interior cell
statics, that nothing draws a remaster for yet: no AcAuthoredPropComponent role and no other system that names the
Setup id in the AcBridge source or a saved art payload (Sho rooms, Gharu'ndim interiors, world art).

Each is scored by the two things that make a remaster worth it, rather than by raw copies (a dungeon room template
repeated across many landblocks inflated those; batch 05's fungi were late, detailed art in a dozen dungeons):

- ``towns``: in how many of the chosen towns it stands, then how many placements it has there;
- ``triangles``: how crude its retail model is (fewer is cruder and gains more from a remaster).

    py -m tools.props.pipeline rank holtburg arwic yaraq shoushi [--radius 2] [--top 60] [--sheet out.png]
"""
import collections
import json
import re
import subprocess
from pathlib import Path

from tools.props import placements

ROOT = Path(__file__).resolve().parents[2]
CATALOG = ROOT / 'ue' / 'Plugins' / 'AcBridge' / 'Resources' / 'Map' / 'canonical_pois_v1.json'
SOURCE = ROOT / 'ue' / 'Plugins' / 'AcBridge' / 'Source'
PAYLOADS = ROOT / 'ue' / 'SourceArt'
DATPIPE = ROOT / 'datpipe' / 'bin' / 'Release' / 'net10.0-windows' / 'datpipe.exe'
WORK = ROOT / 'out' / 'props' / 'rank'
# A Setup (0x02) or GfxObj (0x01) id, with or without 0x: payloads write 'native_identity': '020003BA'.
_IDENTITY = re.compile(r'(?<![0-9A-Za-z])(?:0x)?(0[12][0-9A-Fa-f]{6})(?![0-9A-Za-z])')
_TOWN_PROP = re.compile(r'"schema"\s*:\s*"[\w.]*town-prop\.v\d+"')
_PART = re.compile(r'^\s*part\[\d+\] = 0x([0-9A-Fa-f]{8})', re.MULTILINE)
# The Holtburg trade-prop table swaps a model only in Holtburg (and its shared rooms) unless its row is global
# (`{0x0100069A, TEXT("hay"), true}`): the hay stood in 239 dungeons as retail while the survey counted it done.
_TOWN_TABLE = 'AcHoltburgTradeProps.h'
_TOWN_ROW = re.compile(r'\{0x(0[12][0-9A-Fa-f]{6}),\s*TEXT\("[^"]*"\)(,\s*true)?\}')
# A map coordinate is 0.8 units per 192 m landblock, counted from -101.95 (AC's own map frame).
_ORIGIN, _UNIT = 101.95, 0.8


def town_landblock(name, catalog=CATALOG):
    """(x, y) landblock at the centre of a catalog city, by its id ('holtburg') or name."""
    records = json.loads(Path(catalog).read_text(encoding='utf-8'))['records']
    wanted = name.lower()
    for record in records:
        if record['category'] == 'city' and wanted in (record['id'].split(':')[-1], record['name'].lower()):
            return (int((record['east_west'] + _ORIGIN) / _UNIT), int((record['north_south'] + _ORIGIN) / _UNIT))
    raise SystemExit(f'{name}: no such city in {Path(catalog).name}')


def town_words(centre, radius):
    """Landblock words (0xXXYY) within radius landblocks of a centre."""
    x, y = centre
    return {((x + dx) << 8) | (y + dy) for dx in range(-radius, radius + 1) for dy in range(-radius, radius + 1)
            if 0 <= x + dx < 256 and 0 <= y + dy < 256}


def claimed_ids(source=SOURCE, payloads=PAYLOADS):
    """Setup and GfxObj ids something already draws a remaster for: named in the AcBridge source or a saved art
    payload (a role claims a GfxObj when the world places the bare part, the fishing catch).

    A Holtburg town prop ('town-prop' schema) is drawn only through the source's table that names its model, so its
    payload alone claims nothing: the town remaster discarded most of them (the anvil, the bellows) and kept retail.
    That table claims only its global rows; the rest are Holtburg's alone and stand retail everywhere else."""
    claimed = set()
    # Test fixtures name Setups they never draw, so tests do not count.
    paths = [path for path in list(source.rglob('*.cpp')) + list(source.rglob('*.h'))
             if not path.stem.endswith(('Tests', 'Test'))] + [
        path for path in payloads.rglob('*.json') if path.stat().st_size < 4_000_000 and not path.name.endswith('.mesh.json')]
    for path in paths:
        text = path.read_text(encoding='utf-8', errors='ignore')
        if _TOWN_PROP.search(text[:200]):
            continue
        if path.name == _TOWN_TABLE:
            claimed.update(int(model, 16) for model, everywhere in _TOWN_ROW.findall(text) if everywhere)
            continue
        claimed.update(int(match, 16) for match in _IDENTITY.findall(text))
    return claimed


def setup_parts(setup):
    """A Setup's part GfxObj ids (datpipe inspect)."""
    result = subprocess.run([str(DATPIPE), '--dat', str(ROOT / 'dat'), 'inspect', f'0x{setup:08X}'],
                            capture_output=True, text=True)
    return {int(match, 16) for match in _PART.findall(result.stdout)}


def retail_triangles(setup):
    """Triangles in a Setup's retail model (datpipe glTF export, cached under out/props/rank/), or None."""
    folder = WORK / f'0x{setup:08X}'
    gltf = folder / f'setup_0x{setup:08X}.gltf'
    if not gltf.is_file():
        folder.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(DATPIPE), '--dat', str(ROOT / 'dat'), '--out', str(folder), 'export', f'0x{setup:08X}'],
                       capture_output=True)
    if not gltf.is_file():
        return None
    data = json.loads(gltf.read_text(encoding='utf-8'))
    return sum(data['accessors'][primitive['indices']]['count'] // 3
               for mesh in data.get('meshes', []) for primitive in mesh['primitives'] if 'indices' in primitive)


def cities(catalog=CATALOG):
    """Every city in the map catalog, by its id ('holtburg')."""
    return [record['id'].split(':')[-1] for record in json.loads(Path(catalog).read_text(encoding='utf-8'))['records']
            if record['category'] == 'city']


def rank(towns, radius=2, assets=placements.ASSETS):
    """[{setup, towns, placements, triangles}] for the unremastered Setups placed in the towns, best first: in more of
    the towns, then cruder retail art, then more placements. Setups with no geometry (markers, emitters) are left out."""
    centres = {}  # one entry per city, however it was named (an id and a display name are the same town)
    for town in towns:
        centres.setdefault(town_landblock(town), town.lower())
    words = collections.defaultdict(set)  # a landblock between two near towns belongs to both
    for centre, town in centres.items():
        for word in town_words(centre, radius):
            words[word].add(town)
    seen = collections.defaultdict(collections.Counter)
    total = collections.Counter()  # each placement once, though it may stand in two towns' areas
    for word, model in placements.statics(assets):
        if model >> 24 == 0x02 and word in words:
            total[model] += 1
            for town in words[word]:
                seen[model][town] += 1
    claimed = claimed_ids()
    rows = []
    for setup, by_town in seen.items():
        if setup in claimed or setup_parts(setup) & claimed:
            continue
        triangles = retail_triangles(setup)
        if not triangles:
            continue
        rows.append({'setup': f'0x{setup:08X}', 'towns': sorted(by_town), 'placements': total[setup],
                     'triangles': triangles})
    rows.sort(key=lambda row: (-len(row['towns']), row['triangles'], -row['placements']))
    return rows


_ROLE_ENTRY = re.compile(r'\{0x([0-9A-Fa-f]{8}), ERole::(\w+)\}')
_CASE_ID = re.compile(r'case 0x([0-9A-Fa-f]{8}):')
_PLACEMENT = re.compile(r'^  placement\[(\d+)\] \([^)]*\):\n    frame\[0\] origin=\(([^)]*)\) quat\(w,x,y,z\)=\(([^)]*)\)',
                        re.MULTILINE)
_EFFECTS = re.compile(r'effects: lights=(\d+) defaultScript=0x([0-9A-Fa-f]{8})')
POLICY = SOURCE / 'AcBridge' / 'Private' / 'AcAuthoredPropPolicy.h'


def _block(text, start, end):
    body = text[text.index(start):]
    return re.sub(r'//[^\n]*', '', body[:body.index(end)])


def policy_tables(text):
    """What AcAuthoredPropPolicy.h maps: ({id: role} from RoleEntries, the bare parts EffectsSetup lights as their
    setup)."""
    roles = {int(ident, 16): role for ident, role in _ROLE_ENTRY.findall(_block(text, 'RoleEntries[] =', '};'))}
    lit_bare = {int(case, 16) for case in _CASE_ID.findall(_block(text, 'inline uint32_t EffectsSetup(', 'default:'))}
    return roles, lit_bare


def setup_summary(inspect_text):
    """(parts, canonical frame of part 0, lit) from `datpipe inspect <setup>`: the frame is the one datpipe bakes
    (Resting, else Default, else the first placement) as ((x, y, z), (w, x, y, z)); lit when it carries a light or a
    default particle script."""
    placements = {int(index): (tuple(map(float, origin.split(','))), tuple(map(float, rotation.split(','))))
                  for index, origin, rotation in _PLACEMENT.findall(inspect_text)}
    frame = placements.get(101) or placements.get(0) or next(iter(placements.values()), None)
    effects = _EFFECTS.search(inspect_text)
    lit = bool(effects) and (effects.group(1) != '0' or int(effects.group(2), 16) != 0)
    return [int(part, 16) for part in _PART.findall(inspect_text)], frame, lit


def bare_audit(placed, policy_text, summary, claimed=frozenset()):
    """What a remastered prop leaves drawing retail through its model's other placements (#4427), as rows:

    - ``bare``: a role setup's only part, placed bare and mapped by nothing (listing it in the role's RoleEntries takes
      it; its mount derives from the fitted setup's bake, #4467);
    - ``unlit``: a mapped bare part whose every setup is lit (a torch, a lamp), which EffectsSetup does not light.

    ``placed`` counts placements by model id, ``summary(setup)`` is setup_summary for a setup, and ``claimed`` holds ids
    another system draws (claimed_ids), whose bare parts are its own. Multi-part setups are left out: one bare part cannot take a whole kit."""
    roles, lit_bare = policy_tables(policy_text)
    by_role = collections.defaultdict(list)
    for model, role in roles.items():
        if model >> 24 == 0x02:
            by_role[role].append(model)
    rows = []
    for role, setups in sorted(by_role.items()):
        frames, lit_setups = collections.defaultdict(dict), collections.defaultdict(list)
        for setup in setups:
            parts, frame, lit = summary(setup)
            if len(parts) != 1:
                continue
            part = parts[0]
            frames[part][setup] = frame
            lit_setups[part].append(lit)
            if placed.get(part) and part not in roles and part not in claimed:
                rows.append({'kind': 'bare', 'part': f'0x{part:08X}', 'setup': f'0x{setup:08X}', 'role': role,
                             'placements': placed[part], 'frame': frame})
        for part, by_setup in frames.items():
            # Lit under every setup: retail keeps an unlit setup on a model (a blue mushroom) where it means it dark.
            if placed.get(part) and roles.get(part) == role and part not in lit_bare and all(lit_setups[part]):
                rows.append({'kind': 'unlit', 'part': f'0x{part:08X}', 'setup': f'0x{min(by_setup):08X}',
                             'role': role, 'placements': placed[part]})
    unique = {(row['kind'], row['part']): row for row in rows}  # a part under several setups is one row
    return sorted(unique.values(), key=lambda row: -row['placements'])


def bare(assets=placements.ASSETS):
    """bare_audit over the world's placements and the AcBridge policy, through datpipe."""
    placed = collections.Counter(model for _, model in placements.statics(assets))
    cache = {}

    def summary(setup):
        if setup not in cache:
            result = subprocess.run([str(DATPIPE), '--dat', str(ROOT / 'dat'), 'inspect', f'0x{setup:08X}'],
                                    capture_output=True, text=True)
            cache[setup] = setup_summary(result.stdout)
        return cache[setup]
    return bare_audit(placed, POLICY.read_text(encoding='utf-8'), summary, claimed_ids())


def contact_sheet(rows, path, render):
    """A thumbnail per row (render(setup) -> PNG path or None), labelled with its score."""
    from PIL import Image, ImageDraw  # noqa: PLC0415
    size, columns = 200, 8
    sheet = Image.new('RGB', (size * columns, size * ((len(rows) + columns - 1) // columns)), 'black')
    draw = ImageDraw.Draw(sheet)
    for index, row in enumerate(rows):
        x, y = (index % columns) * size, (index // columns) * size
        image = render(row['setup'])
        if image:
            thumb = Image.open(image).convert('RGB')
            thumb.thumbnail((size, size))
            sheet.paste(thumb, (x, y))
        draw.text((x + 3, y + 3), f"{row['setup'][4:]} {len(row['towns'])}t {row['triangles']}tri", fill='red')
    sheet.save(path)
