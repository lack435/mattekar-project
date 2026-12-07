"""Rank the outdoor models that still show retail geometry (issue #1578).

Joins the DAT-side source report written by `datpipe export-scenery-audit`
(every model the scenery generator places or a LandblockInfo entry instantiates,
with per-model placement, landblock, scale, terrain, surface, bounds and
collision facts) against the committed rendition catalog, and removes every
setup the catalog binds for World Art (Remastered). The rest is classified,
matched to its closest bound sibling, ranked and written as JSON plus a short
Markdown table. The DAT half never changes, so rerun only this tool after a
binding change.

    dotnet run --project datpipe/datpipe.csproj -- --dat dat --out out/scenery_audit export-scenery-audit
    py -B -m tools.world_art.audit_unreplaced_scenery --source out/scenery_audit/scenery_audit_source.json

Reference boundary: the inputs and outputs carry placement counts, DIDs,
dimensions and flags only; no retail geometry or pixels are read or written.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from tools.rendition import catalog_v1 as catalog  # noqa: E402
from tools.rendition import catalog_v2  # noqa: E402

REPORT_SCHEMA = 'mattekar.unreplaced-scenery-audit.v1'
SOURCE_SCHEMA = 'mattekar.scenery-audit-source.v1'
DEFAULT_CATALOG = ROOT / 'ue/Content/Mattekar/Rendition/Base/rendition_catalog.bin'

# Rank order: the audit exists to find trees and foliage, so they come first; a
# building is the least likely candidate for the World Art setup path.
CATEGORY_ORDER = {'tree-or-foliage': 0, 'rock-or-prop': 1, 'building': 2, 'tiny-or-effect': 3,
                  'no-drawing': 4}

# Shape hints from the composed bounds: below SHRUB_HEIGHT_M is ground cover, below
# TREE_HEIGHT_M a shrub, and a crown taller than that (and taller than wide) a tree.
SHRUB_HEIGHT_M = 1.0
TREE_HEIGHT_M = 6.0
# Nothing under this extent is scenery a player can see; it is an effect anchor or a
# placeholder billboard (retail's snow and ice sparkles are 5 cm triangles).
TINY_EXTENT_M = 0.5


def bound_world_art_setups(catalog_bytes: bytes) -> dict[int, list[str]]:
    """Setup DID -> bundle slugs for every World Art (Remastered) binding in a catalog."""
    schema = int.from_bytes(catalog_bytes[4:6], 'little')
    parsed = catalog_v2.parse_mtrd(catalog_bytes) if schema == 2 else catalog.parse_mtrd(catalog_bytes)
    base = parsed if schema == 1 else parsed.base
    section = base.sections[catalog.SectionKind.RECORDS]
    bound: dict[int, list[str]] = {}
    for index in range(section.count):
        row = catalog.RECORD_STRUCT.unpack_from(section.payload, index * catalog.RECORD_STRUCT.size)
        target = base.keys[row[2]]
        if (row[3] != int(catalog.PresentationFamily.WORLD_ART)
                or row[4] != int(catalog.Rendition.REMASTERED)
                or target.namespace != catalog.Namespace.AC_PORTAL
                or target.kind != catalog.AssetKind.SETUP
                or target.identity.kind != catalog.IdentityKind.DID32):
            continue
        bundle = base.keys[row[12]]
        slug = bundle.identity.value if bundle.identity.kind == catalog.IdentityKind.PROJECT_SLUG else ''
        bound.setdefault(int(target.identity.value), []).append(str(slug))
    return {did: sorted(set(slugs)) for did, slugs in bound.items()}


def load_source(path: Path) -> dict:
    source = json.loads(path.read_bytes())
    if source.get('schema') != SOURCE_SCHEMA:
        raise ValueError(f'{path} is not a {SOURCE_SCHEMA} report')
    return source


def _did(row: dict) -> int:
    return int(row['model'], 16)


def total_placements(row: dict) -> int:
    return int(row['generated_placements']) + int(row['building_placements']) + int(row['object_placements'])


def extents(row: dict) -> tuple[float, float, float] | None:
    bounds = row.get('bounds')
    if not bounds:
        return None
    return tuple(float(hi) - float(lo) for lo, hi in zip(bounds['min'], bounds['max']))


def dominant_terrains(row: dict, names: list[str], limit: int = 3) -> list[dict]:
    counts = row['terrain_counts']
    total = sum(counts) or 1
    ranked = sorted(range(len(counts)), key=lambda index: (-counts[index], index))
    return [{'terrain': names[index], 'type': index, 'share': round(counts[index] / total, 3)}
            for index in ranked[:limit] if counts[index]]


def closest_bound_sibling(row: dict, bound_rows: list[dict], slugs: dict[int, list[str]]) -> dict | None:
    """The bound setup this model most resembles: shared parts beat shared surface
    textures, which beat shared underlying images; ties go to the more placed sibling."""
    best = None
    for candidate in bound_rows:
        for relation, key in (('parts', 'parts'), ('surface-texture', 'surface_texture_ids'),
                              ('texture', 'texture_ids')):
            shared = sorted(set(row.get(key, ())) & set(candidate.get(key, ())))
            if not shared:
                continue
            score = (-['parts', 'surface-texture', 'texture'].index(relation), len(shared),
                     total_placements(candidate))
            if best is None or score > best[0]:
                best = (score, {'model': candidate['model'], 'assets': slugs[_did(candidate)],
                                'shared': relation, 'shared_ids': shared})
            break
    return None if best is None else best[1]


def shape(size: tuple[float, float, float] | None) -> str:
    if size is None:
        return 'unknown'
    height, footprint = size[2], max(size[0], size[1])
    if max(size) < TINY_EXTENT_M:
        return 'tiny'
    if height < SHRUB_HEIGHT_M:
        return 'ground-cover'
    if height >= TREE_HEIGHT_M and height > footprint:
        return 'tree'
    return 'shrub' if height < TREE_HEIGHT_M else 'wide'


def classify(row: dict, sibling: dict | None) -> tuple[str, list[str]]:
    """Tree/shrub/foliage versus rock/prop/building, with the evidence that decided it."""
    reasons = []
    if not row.get('has_drawing', True):
        return 'no-drawing', ['no drawing polygons (collision or placeholder only)']
    if row['building_placements'] and not row['generated_placements'] and not row['object_placements']:
        return 'building', ['placed only from LandblockInfo.Buildings']
    size = extents(row)
    if size:
        reasons.append(f'{size[0]:.1f} x {size[1]:.1f} x {size[2]:.1f} m, {shape(size)}')
    if shape(size) == 'tiny':
        if row.get('carries_effects'):
            reasons.append('carries lights or a physics script')
        return 'tiny-or-effect', reasons
    if sibling is not None:
        reasons.append(f"shares {sibling['shared']} with bound {sibling['model']} ({', '.join(sibling['assets'])})")
    if row.get('clipmap_surface_count'):
        reasons.append(f"{row['clipmap_surface_count']} cutout (clipmap) surface(s)")
    if sibling is not None or row.get('clipmap_surface_count'):
        return 'tree-or-foliage', reasons
    reasons.append('opaque surfaces only, no bound sibling')
    return 'rock-or-prop', reasons


def audit(source: dict, bound: dict[int, list[str]]) -> dict:
    names = list(source['terrain_names'])
    rows = list(source['models'])
    bound_rows = [row for row in rows if row['kind'] == 'setup' and _did(row) in bound]
    unreplaced = []
    for row in rows:
        if row['kind'] == 'setup' and _did(row) in bound:
            continue
        sibling = closest_bound_sibling(row, bound_rows, bound)
        category, reasons = classify(row, sibling)
        size = extents(row)
        unreplaced.append({
            'model': row['model'],
            'kind': row['kind'],
            'category': category,
            'shape': shape(size),
            'reasons': reasons,
            'placements': total_placements(row),
            'generated_placements': row['generated_placements'],
            'building_placements': row['building_placements'],
            'object_placements': row['object_placements'],
            'landblock_count': row['landblock_count'],
            'scale_range': [row['scale_min'], row['scale_max']],
            'extent_m': None if size is None else [round(value, 2) for value in size],
            'dominant_terrains': dominant_terrains(row, names),
            'surface_texture_ids': row.get('surface_texture_ids', []),
            'texture_ids': row.get('texture_ids', []),
            'part_count': row.get('part_count', 0),
            'collision_cylinders': row.get('collision_cylinders', []),
            'collision_spheres': row.get('collision_spheres', []),
            'closest_bound_sibling': sibling,
            'read_error': row.get('read_error'),
        })
    unreplaced.sort(key=lambda entry: (CATEGORY_ORDER[entry['category']], -entry['placements'], entry['model']))
    bound_summary = [{'model': row['model'], 'assets': bound[_did(row)], 'placements': total_placements(row),
                      'landblock_count': row['landblock_count']} for row in bound_rows]
    bound_summary.sort(key=lambda entry: (-entry['placements'], entry['model']))
    unplaced_bound = sorted(f'0x{did:08X}' for did in bound if did not in {_did(row) for row in bound_rows})
    return {
        'schema': REPORT_SCHEMA,
        'source_schema': source['schema'],
        'landblock_count': source['landblock_count'],
        'bound_world_art_setups': bound_summary,
        'bound_setups_without_outdoor_placements': unplaced_bound,
        'category_counts': {category: sum(1 for entry in unreplaced if entry['category'] == category)
                            for category in CATEGORY_ORDER},
        'unreplaced': unreplaced,
    }


def markdown(report: dict, top: int) -> str:
    lines = ['# Unreplaced outdoor scenery', '',
             f"Outdoor models still showing retail geometry, ranked from {report['landblock_count']} "
             f"landblocks against {len(report['bound_world_art_setups'])} World Art (Remastered) "
             'setup bindings. Regenerate with `tools/world_art/audit_unreplaced_scenery.py`.', '']
    counts = report['category_counts']
    lines.append('| Category | Unreplaced models |')
    lines.append('|---|---:|')
    for category in CATEGORY_ORDER:
        lines.append(f'| {category} | {counts[category]} |')
    lines.append('')
    lines.append(f'## Top {top} by placements (trees and foliage first)')
    lines.append('')
    lines.append('| Model | Kind | Category | Shape | Placements | Blocks | Scale | Extent (m) | Terrain | Closest bound sibling |')
    lines.append('|---|---|---|---|---:|---:|---|---|---|---|')
    for entry in report['unreplaced'][:top]:
        low, high = entry['scale_range']
        scale = f'{low:.2f}' if low == high else f'{low:.2f}-{high:.2f}'
        extent = 'n/a' if entry['extent_m'] is None else ' x '.join(f'{value:.1f}' for value in entry['extent_m'])
        terrain = ', '.join(f"{item['terrain']} {item['share']:.0%}" for item in entry['dominant_terrains']) or 'n/a'
        sibling = entry['closest_bound_sibling']
        sibling_text = 'none' if sibling is None else (
            f"`{sibling['model']}` {', '.join(sibling['assets'])} ({sibling['shared']})")
        lines.append(f"| `{entry['model']}` | {entry['kind']} | {entry['category']} | {entry['shape']} | "
                     f"{entry['placements']} | "
                     f"{entry['landblock_count']} | {scale} | {extent} | {terrain} | {sibling_text} |")
    lines.append('')
    if report['bound_setups_without_outdoor_placements']:
        lines.append('Bound setups the outdoor world never places: '
                     + ', '.join(f'`{did}`' for did in report['bound_setups_without_outdoor_placements']) + '.')
        lines.append('')
    return '\n'.join(lines)


def write_report(report: dict, out_dir: Path, top: int) -> tuple[Path, Path]:
    from ue.Tools.manifest_io import write_json_atomic
    out_dir.mkdir(parents=True, exist_ok=True)
    json_path = out_dir / 'unreplaced_scenery.json'
    md_path = out_dir / 'unreplaced_scenery.md'
    write_json_atomic(str(json_path), report, indent=2, sort_keys=True, trailing_newline=True)
    md_path.write_text(markdown(report, top), encoding='ascii', newline='\n')
    return json_path, md_path


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    parser.add_argument('--source', type=Path, default=ROOT / 'out/scenery_audit/scenery_audit_source.json',
                        help='scenery_audit_source.json from datpipe export-scenery-audit')
    parser.add_argument('--catalog', type=Path, default=DEFAULT_CATALOG,
                        help='rendition_catalog.bin whose World Art bindings count as replaced')
    parser.add_argument('--out', type=Path, default=None, help='output directory (default: beside --source)')
    parser.add_argument('--top', type=int, default=40, help='rows in the Markdown table')
    args = parser.parse_args(argv)
    report = audit(load_source(args.source), bound_world_art_setups(args.catalog.read_bytes()))
    json_path, md_path = write_report(report, args.out or args.source.parent, args.top)
    counts = report['category_counts']
    print(f"audit-unreplaced-scenery: {len(report['unreplaced'])} unreplaced models "
          f"({counts['tree-or-foliage']} tree-or-foliage, {counts['rock-or-prop']} rock-or-prop, "
          f"{counts['building']} building, {counts['tiny-or-effect']} tiny-or-effect, "
          f"{counts['no-drawing']} no-drawing) -> {json_path}, {md_path}")
    return 0


if __name__ == '__main__':
    sys.exit(main())
