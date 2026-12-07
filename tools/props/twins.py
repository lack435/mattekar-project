"""Remastered props whose model retail also places under another id (#4882): the same GfxObj duplicated as a new
record, usually with its collision stripped for a decorative or knocked-over copy (the toppled bookcase 0x02000BAF
draws 0x0100281A, the bookcase 0x010007B1 without its physics polygons). A role keyed on the original ids never sees
them, and neither does `rank --bare` or `check`, which follow part ids.

A GfxObj's fingerprint is its geometry as `datpipe inspect` prints it: the vertex and polygon counts, its surfaces, its
sort centre and every polygon (sides, surfaces, vertex and UV indices). Its id, flags, physics polygons and degrade
(LOD) links are left out, so a copy with its collision stripped still matches. inspect prints no vertex positions and
rounds the sort centre, so two models of one texture and topology can share a fingerprint (the farmed snow pine's
twin stands 3.8 m apart from it at one vertex): a copy under another id is confirmed against its original's glTF
export, every vertex position (same_geometry), before it is reported. Retail's UVs are not compared: a remastered kit
draws its own textures, and the portal arch's copied posts differ from the originals only in a 0.006 UV shift. A twin
at another part scale is reported as ``scaled``.

    py -m tools.props.pipeline rank --twins
"""
import collections
import hashlib
import json
import re
import struct
import subprocess
from concurrent.futures import ThreadPoolExecutor

from tools.props import placements, rank

_HEADER = re.compile(r'^GfxObj 0x[0-9A-Fa-f]{8}: .*?verts=(\d+)\s+polys=(\d+)\s+.*?surfaces=(\d+)\s+sortCenter=\(([^)]*)\)',
                     re.MULTILINE)
_SURFACE = re.compile(r'^\s*surface\[\d+\] = (0x[0-9A-Fa-f]{8})', re.MULTILINE)
_POLY = re.compile(r'^\s*poly\[\d+\] (.*)$', re.MULTILINE)
_PART_SCALE = re.compile(r'^\s*part\[\d+\] = 0x[0-9A-Fa-f]{8}(?:\s+scale=\(([^)]*)\))?', re.MULTILINE)
CACHE = rank.WORK / 'inspect'


def fingerprint(inspect_text):
    """A GfxObj's geometry as a short digest, or None when the text is no GfxObj dump."""
    header = _HEADER.search(inspect_text)
    if not header:
        return None
    parts = [','.join(header.groups()), *_SURFACE.findall(inspect_text), *_POLY.findall(inspect_text)]
    return hashlib.sha1('\n'.join(parts).encode('ascii')).hexdigest()[:16]


_UNIT = (1.0, 1.0, 1.0)


def part_scales(inspect_text):
    """A Setup's effective per-part scales from `datpipe inspect`, in part order: datpipe prints a part's scale only
    when the Setup gives one, and treats a missing one as unit, so an explicit (1,1,1) and none compare equal."""
    return tuple(tuple(float(value) for value in scale.split(',')) if scale else _UNIT
                 for scale in _PART_SCALE.findall(inspect_text))


def twin_audit(placed, policy_text, summary, part_fingerprint, claimed=frozenset(), same_geometry=None,
               scales=lambda setup: ()):
    """Placed models that draw a remastered role's model under ids no role maps, as rows:

    - ``setup``: a Setup whose parts, in order, are the same geometry as a role Setup's parts. Its Resting frame and,
      for a single part, its part scale may differ (``scaled``: the 1.5x Gharu'ndim rug): RestingMount derives both from
      the Setup's own bake (#4467). Several parts at other scales cannot be derived and are left out. Listing it in the
      role's RoleEntries takes it.
    - ``part``: a GfxObj placed bare that is the same geometry as a single-part role Setup's unscaled part.

    ``placed`` counts placements by model id, ``summary(setup)`` is rank.setup_summary for a Setup,
    ``part_fingerprint(gfxobj)`` is fingerprint() for a GfxObj (None if unknown) and ``scales(setup)`` is part_scales
    for a Setup. A model another system draws (``claimed``) is reported with ``named`` set, since only its name in the
    source may have claimed it. ``same_geometry(copy, original)``, when given, must confirm every copy under another id,
    or the match is dropped."""
    roles, _ = rank.policy_tables(policy_text)
    by_shape, by_part, role_parts = {}, {}, set()
    for model, role in sorted(roles.items()):
        if model >> 24 == 0x02:
            parts = summary(model)[0]
            role_parts.update(parts)
            prints = tuple(part_fingerprint(part) for part in parts)
            if parts and all(prints):
                by_shape.setdefault(prints, (role, model))
                if len(parts) == 1 and all(scale == _UNIT for scale in scales(model)):
                    by_part.setdefault(prints[0], (role, model))
        elif model >> 24 == 0x01 and (geometry := part_fingerprint(model)):
            by_part.setdefault(geometry, (role, model))
    rows = []
    for model, count in placed.items():
        # A role Setup's own part placed bare is `rank --bare`'s (bare_audit).
        if model in roles or model in role_parts:
            continue
        if model >> 24 == 0x02:
            parts, frame, lit = summary(model)
            prints = tuple(part_fingerprint(part) for part in parts)
            match = by_shape.get(prints) if parts and all(prints) else None
            kind = 'setup'
        else:
            frame, lit, match, kind = None, False, by_part.get(part_fingerprint(model)), 'part'
        scaled = bool(match) and kind == 'setup' and scales(model) != scales(match[1])
        if scaled and len(parts) > 1:
            continue
        if match:
            # A twin lit where its role's Setup is dark (or the reverse) is a fixture variant, not a plain copy.
            twin_lit = match[1] >> 24 == 0x02 and summary(match[1])[2]
            # Copies under another id, against the originals the kit was fitted to (AcAuthoredProp::OriginalPart).
            originals = summary(match[1])[0] if match[1] >> 24 == 0x02 else [match[1]]
            copies = parts if kind == 'setup' else [model]
            pairs = [(copy, original) for copy, original in zip(copies, originals) if copy != original]
            if same_geometry and not all(same_geometry(copy, original) for copy, original in pairs):
                continue
            rows.append({'kind': kind, 'model': f'0x{model:08X}', 'role': match[0], 'twin_of': f'0x{match[1]:08X}',
                         'placements': count, 'frame': frame, 'named': model in claimed, 'lit': lit,
                         'lit_differs': kind == 'setup' and lit != twin_lit, 'scaled': scaled,
                         'copies': [(f'0x{copy:08X}', f'0x{original:08X}') for copy, original in pairs]})
    return sorted(rows, key=lambda row: (row['named'], -row['placements']))


def _inspect(model):
    """`datpipe inspect` text for a model, cached under out/props/rank/inspect/."""
    path = CACHE / f'0x{model:08X}.txt'
    if not path.is_file():
        result = subprocess.run([str(rank.DATPIPE), '--dat', str(rank.ROOT / 'dat'), 'inspect', f'0x{model:08X}'],
                                capture_output=True, text=True)
        path.write_text(result.stdout, encoding='utf-8')
    return path.read_text(encoding='utf-8')


GLTF_CACHE = rank.WORK / 'gltf'
# AC metres: a copy's export matches its original's to the float.
_TOLERANCE = 1e-5


def mesh_arrays(gltf_path):
    """Every primitive's POSITION and TEXCOORD_0 floats from a datpipe glTF export, in its order (UVs for reporting)."""
    gltf = json.loads(gltf_path.read_text(encoding='utf-8'))
    blobs = [(gltf_path.parent / buffer['uri']).read_bytes() for buffer in gltf['buffers']]

    def floats(index):
        accessor = gltf['accessors'][index]
        view = gltf['bufferViews'][accessor['bufferView']]
        width = {'VEC2': 2, 'VEC3': 3}[accessor['type']]
        start = view.get('byteOffset', 0) + accessor.get('byteOffset', 0)
        stride = view.get('byteStride', 4 * width)
        blob = blobs[view['buffer']]
        return [value for item in range(accessor['count'])
                for value in struct.unpack_from(f'<{width}f', blob, start + item * stride)]
    return [(floats(primitive['attributes']['POSITION']),
             floats(primitive['attributes']['TEXCOORD_0']) if 'TEXCOORD_0' in primitive['attributes'] else [])
            for mesh in gltf.get('meshes', []) for primitive in mesh['primitives']]


def same_arrays(first, second, tolerance=_TOLERANCE):
    """Whether two mesh_arrays results are the same geometry: as many primitives (one per surface), each with every
    vertex position equal. UVs are not compared (the module docstring)."""
    return len(first) == len(second) and all(
        len(a) == len(b) and all(abs(x - y) <= tolerance for x, y in zip(a, b))
        for (a, _), (b, _) in zip(first, second))


def _export(gfxobj):
    """A GfxObj's datpipe glTF export, cached under out/props/rank/gltf/."""
    folder = GLTF_CACHE / f'0x{gfxobj:08X}'
    path = folder / f'gfxobj_0x{gfxobj:08X}.gltf'
    if not path.is_file():
        folder.mkdir(parents=True, exist_ok=True)
        subprocess.run([str(rank.DATPIPE), '--dat', str(rank.ROOT / 'dat'), '--out', str(folder), 'export',
                        f'0x{gfxobj:08X}'], capture_output=True)
    return path


def twins(assets=placements.ASSETS, workers=16):
    """twin_audit over the world's placements and the AcBridge policy, through datpipe (cached, in parallel)."""
    CACHE.mkdir(parents=True, exist_ok=True)
    placed = collections.Counter(model for _, model in placements.statics(assets))
    policy = rank.POLICY.read_text(encoding='utf-8')
    roles, _ = rank.policy_tables(policy)
    setups = sorted({model for model in list(placed) + list(roles) if model >> 24 == 0x02})
    with ThreadPoolExecutor(workers) as pool:
        texts = dict(zip(setups, pool.map(_inspect, setups)))
    summaries = {setup: rank.setup_summary(text) for setup, text in texts.items()}
    scales = {setup: part_scales(text) for setup, text in texts.items()}
    gfxobjs = sorted({part for parts, _, _ in summaries.values() for part in parts} |
                     {model for model in list(placed) + list(roles) if model >> 24 == 0x01})
    with ThreadPoolExecutor(workers) as pool:
        prints = dict(zip(gfxobjs, pool.map(lambda part: fingerprint(_inspect(part)), gfxobjs)))

    def same_geometry(copy, original):
        copy_path, original_path = _export(copy), _export(original)
        return copy_path.is_file() and original_path.is_file() and same_arrays(
            mesh_arrays(copy_path), mesh_arrays(original_path))
    return twin_audit(placed, policy, summaries.__getitem__, prints.get, rank.claimed_ids(), same_geometry,
                      scales.__getitem__)
