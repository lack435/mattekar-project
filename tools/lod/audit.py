"""Rank every saved mesh's LOD swaps by what they do on screen, and what it holds in memory (docs/lod-audit.md).

    py -m tools.lod.audit [<dump dir>] [--budget-px 2] [--top 60] [--workers N] [--memory-only]

Reads what ue/Tools/lod_audit_dump.py wrote in the editor (default out/lod-audit), measures
each multi-level mesh with tools/lod/metrics.py, and writes report.json and report.md
beside it. Read-only: thresholds are reported, never changed.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
import json
from pathlib import Path
import statistics
import sys
import time

import numpy as np

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO))
sys.path.insert(0, str(REPO / 'ue' / 'Tools'))
from tools.lod import memory, metrics  # noqa: E402
import dungeon_lod_budget  # noqa: E402
from manifest_io import write_json_atomic  # noqa: E402

DEFAULT_DUMP = REPO / 'out' / 'lod-audit'
DUNGEONS = '/Game/Mattekar/Rendition/WorldArt/Dungeons/'


def read_levels(path, count):
    levels = []
    with open(path, 'rb') as handle:
        for _ in range(count):
            triangles = int(np.frombuffer(handle.read(4), dtype='<u4')[0])
            levels.append(np.frombuffer(handle.read(triangles * 36), dtype='<f4').reshape(triangles, 3, 3)
                          .astype(np.float64))
    return levels


def read_attrs(path, count):
    """Read per-level UV0 and normal corners dumped beside triangles by lod_audit_dump.py."""
    uvs, normals = [], []
    with open(path, 'rb') as handle:
        for _ in range(count):
            triangles = int(np.frombuffer(handle.read(4), dtype='<u4')[0])
            flags = int(handle.read(1)[0])
            if flags & 1:
                uvs.append(np.frombuffer(handle.read(triangles * 24), dtype='<f4')
                           .reshape(triangles, 3, 2).astype(np.float64))
            else:
                uvs.append(None)
            if flags & 2:
                normals.append(np.frombuffer(handle.read(triangles * 36), dtype='<f4')
                               .reshape(triangles, 3, 3).astype(np.float64))
            else:
                normals.append(None)
    return uvs, normals


def floors_for(path):
    """Dungeon kits keep their registered floors; everything else is the bare pixel budget."""
    if path.startswith(DUNGEONS):
        return dungeon_lod_budget.KIT_FLOORS.get(path[len(DUNGEONS):].split('/')[0], ())
    return ()


def group_of(path):
    parts = path.split('/')
    return '/'.join(parts[3:6]) if len(parts) > 6 else '/'.join(parts[3:-1])


def jobs(manifest, dump, budget_px):
    """One small job per multi-level mesh; each worker reads its own triangles."""
    for mesh in manifest['meshes']:
        if mesh.get('triangles_file'):
            attrs = str(dump / mesh['attrs_file']) if mesh.get('attrs_file') else None
            yield dict(path=mesh['path'], file=str(dump / mesh['triangles_file']), attrs_file=attrs,
                       lods=mesh['lods'], screen_sizes=mesh['screen_sizes'], radius_cm=mesh['radius_cm'],
                       budget_px=budget_px)


def measure_job(job):
    try:
        levels = read_levels(job['file'], job['lods'])
        uvs, normals = read_attrs(job['attrs_file'], job['lods']) if job.get('attrs_file') else (None, None)
        return job['path'], metrics.analyse_chain(levels, job['screen_sizes'], job['radius_cm'],
                                                  floors_for(job['path']), job['budget_px'],
                                                  uvs=uvs, normals=normals)
    except Exception as error:  # one bad mesh must not sink a broad audit
        return job['path'], dict(error=str(error))


def measure_all(manifest, dump, budget_px, workers=None):
    with ProcessPoolExecutor(max_workers=workers) as pool:
        yield from pool.map(measure_job, list(jobs(manifest, dump, budget_px)), chunksize=1)


def dithered(mesh):
    flags = [material.get('dithered') for material in mesh.get('materials', ())]
    if not flags or any(flag is None for flag in flags):
        return None
    return all(flags)


def rows(manifest, results):
    by_path = {mesh['path']: mesh for mesh in manifest['meshes']}
    for path, result in results.items():
        if 'error' in result:
            continue
        for swap in result['swaps']:
            yield dict(path=path, group=group_of(path), dithered=dithered(by_path[path]), **swap)


def _cell(value, digits=1):
    return '-' if value is None else ('%.*f' % (digits, value))


def changed_text(silhouette):
    """Pixels flipped; "~" marks a swap at or nearer than the mesh's radius, where the count is rough."""
    return ('~' if silhouette['near'] else '') + '%.0f' % silhouette['changed_px']


def coverage_text(silhouette):
    """The coverage range, and the views where the coarse level appears out of nothing."""
    text = '-' if silhouette['coverage_min'] is None else '%.0f-%.0f' % (
        silhouette['coverage_min'] * 100, silhouette['coverage_max'] * 100)
    if silhouette.get('appears_from_nothing'):
        text += ' (+%d view%s from nothing)' % (silhouette['appears_from_nothing'],
                                                 '' if silhouette['appears_from_nothing'] == 1 else 's')
    return text


def markdown(manifest, results, budget_px, top):
    swaps = list(rows(manifest, results))
    meshes = manifest['meshes']
    errors = [(mesh['path'], mesh['error']) for mesh in meshes if 'error' in mesh]
    errors += [(path, result['error']) for path, result in results.items() if 'error' in result]
    lines = ['# LOD audit', '',
             'Budget %.1f px at 4K, %.0f deg FOV. Distances are where the engine swaps now, by the '
             'asset bounds (wind padding included) however the mesh is drawn: the plugin matches '
             'instanced copies to it (AcInstancedLod). "Medium m" is the same swap on an instanced copy '
             'at foliage.LODDistanceScale %.2f. Surface px: how far a typical (p95) surface point moves '
             'at the swap. UV px: p95 texture-coordinate shift at the nearest point of the coarser level, '
             'mapped to 4K pixels via the fine triangle\'s world-per-UV scale (same %.1f px goal). '
             'Normal deg: p95 angle change between fine and coarse shading normals. Bad %%: share of '
             'surface samples whose coarse normal flips/collapses (>= %.0f deg) or whose surface opens '
             '(> %.0f cm), matching lod_surface_guard so corner spikes on <5%% of area are not hidden '
             'by p95. Silhouette px: pixels '
             'that flip at the swap, worst of %d views, geometry only (alpha masks and materials are not '
             'seen); "~" marks a swap at or nearer than the mesh\'s own radius, where that orthographic '
             'count is rough.'
             % (budget_px, metrics.lod_budget.CAMERA_FOV_DEGREES, metrics.MEDIUM_FOLIAGE_SCALE,
                budget_px, metrics.lod_surface_guard.DEFAULT_MAX_ANGLE_DEG, metrics.BAD_SURFACE_HOLE_CM,
                len(metrics.VIEW_AZIMUTHS_DEGREES)), '',
             '%d static meshes, %d with LODs measured, %d single-level, %d errors.' % (
                 len(meshes), len(results) - sum('error' in r for r in results.values()),
                 sum(1 for mesh in meshes if mesh.get('lods') == 1), len(errors)), '']
    groups = {}
    for swap in swaps:
        groups.setdefault(swap['group'], []).append(swap)
    lines += ['## By folder', '',
              '| folder | meshes | LOD0 leaves (median m) | swaps over budget | worst surface px | '
              'worst uv px | worst normal deg | worst bad % | worst silhouette px | dithered |',
              '|---|---|---|---|---|---|---|---|---|---|']
    for group, items in sorted(groups.items(), key=lambda item: -max(s['silhouette_now']['changed_px'] for s in item[1])):
        first = [s['distance_m'] for s in items if s['level'] == 1]
        paths = {s['path'] for s in items}
        flags = [s['dithered'] for s in items if s['level'] == 1]
        worst = max(items, key=lambda s: s['silhouette_now']['changed_px'])
        uvs = [s['uv_px'] for s in items if s.get('uv_px') is not None]
        norms = [s['normal_deg'] for s in items if s.get('normal_deg') is not None]
        bads = [s['bad_surface_pct'] for s in items if s.get('bad_surface_pct') is not None]
        lines.append('| %s | %d | %s | %d of %d | %.1f | %s | %s | %s | %s | %d of %d |' % (
            group, len(paths), _cell(statistics.median(first) if first else None),
            sum(1 for s in items if s['move_px'] > budget_px), len(items),
            max(s['move_px'] for s in items), _cell(max(uvs) if uvs else None),
            _cell(max(norms) if norms else None), _cell(max(bads) if bads else None),
            changed_text(worst['silhouette_now']),
            sum(1 for flag in flags if flag), len(flags)))
    header = ('| mesh | swap | now m | Medium m | surface px | uv px | normal deg | bad % | silhouette px | '
              'coverage % | budget m | silhouette px at budget | dithered |')
    rule = '|---|---|---|---|---|---|---|---|---|---|---|---|---|'

    def table(title, key, subset=None):
        items = swaps if subset is None else subset
        out = ['', '## ' + title, '', header, rule]
        for swap in sorted(items, key=key)[:top]:
            out.append('| %s | %d->%d | %.1f | %.1f | %.1f | %s | %s | %s | %s | %s | %.1f | %s | %s |' % (
                swap['path'].split('.')[0], swap['level'] - 1, swap['level'], swap['distance_m'],
                swap['medium_m'], swap['move_px'], _cell(swap.get('uv_px')), _cell(swap.get('normal_deg')),
                _cell(swap.get('bad_surface_pct')),
                changed_text(swap['silhouette_now']), coverage_text(swap['silhouette_now']),
                swap['budget_distance_m'], changed_text(swap['silhouette_at_budget']),
                {True: 'yes', False: 'no', None: '?'}[swap['dithered']]))
        return out

    lines += table('Worst silhouette swaps', lambda s: -s['silhouette_now']['changed_px'])
    lines += table('Worst surface swaps', lambda s: -s['move_px'])
    uv_swaps = [s for s in swaps if s.get('uv_px') is not None]
    if uv_swaps:
        lines += table('Worst UV swaps', lambda s: -s['uv_px'], uv_swaps)
    bad_swaps = [s for s in swaps if s.get('bad_surface_pct') is not None]
    if bad_swaps:
        lines += table('Worst bad-surface swaps', lambda s: -s['bad_surface_pct'], bad_swaps)
    lines += memory.section(manifest, group_of, top)
    if errors:
        lines += ['', '## Not measured', ''] + ['- %s: %s' % (path, error) for path, error in sorted(errors)]
    return '\n'.join(lines) + '\n'


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('dump', nargs='?', type=Path, default=DEFAULT_DUMP)
    parser.add_argument('--budget-px', type=float, default=metrics.lod_budget.BUDGET_PX)
    parser.add_argument('--top', type=int, default=60)
    parser.add_argument('--workers', type=int)
    parser.add_argument('--render-only', action='store_true',
                        help='rewrite report.md from the existing report.json without measuring again')
    parser.add_argument('--memory-only', action='store_true',
                        help='write memory.md from the manifest alone, measuring no swaps')
    args = parser.parse_args(argv)
    manifest = json.loads((args.dump / 'manifest.json').read_text(encoding='utf-8'))
    if args.memory_only:
        lines = ['# LOD audit: memory', '', '%d static meshes under %s.' % (len(manifest['meshes']), manifest['root'])]
        text = '\n'.join(lines + memory.section(manifest, group_of, args.top)) + '\n'
        (args.dump / 'memory.md').write_text(text, encoding='utf-8')
        print('LOD audit memory -> %s' % (args.dump / 'memory.md'))
        return 0
    started, results = time.time(), {}
    if args.render_only:
        saved = json.loads((args.dump / 'report.json').read_text(encoding='utf-8'))
        args.budget_px, results = saved['budget_px'], saved['results']
    else:
        for key, result in measure_all(manifest, args.dump, args.budget_px, args.workers):
            results[key] = result
        write_json_atomic(str(args.dump / 'report.json'), dict(budget_px=args.budget_px, results=results),
                          indent=1, encoding='utf-8')
    report = markdown(manifest, results, args.budget_px, args.top)
    (args.dump / 'report.md').write_text(report, encoding='utf-8')
    print('LOD audit: %d chains in %.0f s -> %s' % (len(results), time.time() - started, args.dump / 'report.md'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
