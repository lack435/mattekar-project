"""Check saved tunnel/lantern LODs, selectors, bindings, the moss seam and public dependencies."""
import math
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_earth_tunnel import check_payload
from import_earth_tunnel_materials import SOURCE, EARTH_ROOT, LANTERN_ROOT
from earth_cut_finish import TURN_PARTS


def mouth_plane_points(mesh, level):
    """Saved vertices on the mesh's moss-side plane, above the lower returns."""
    description = mesh.get_static_mesh_description(level)
    points = {}
    for index in range(description.get_vertex_count()):
        position = description.get_vertex_position(unreal.VertexID(index))
        if abs(position.y - 500) < .01 and position.z > 210:
            points[(round(position.x, 2), round(position.z, 2))] = (position.x, position.z)
    return sorted(points.values(), key=lambda point: math.atan2(point[1] - 120, point[0]))


def inner_edge(points):
    """The ring nearest the passage: the outlet's plane also holds its 20 cm backing."""
    def radius(point):
        return math.hypot(point[0], point[1] - 120)

    def angle(point):
        return math.atan2(point[1] - 120, point[0])

    return [point for point in points
            if not any(radius(other) < radius(point) - 1 and abs(angle(other) - angle(point)) < .01 for other in points)]


def polyline_distance(point, polyline):
    best = math.inf
    for a, b in zip(polyline, polyline[1:]):
        ax, az = b[0] - a[0], b[1] - a[1]
        span = ax * ax + az * az
        f = max(0, min(1, ((point[0] - a[0]) * ax + (point[1] - a[1]) * az) / span)) if span else 0
        best = min(best, math.hypot(point[0] - a[0] - ax * f, point[1] - a[1] - az * f))
    return best


def verify_moss_seam():
    """The engine picks each mesh's LOD alone, so every level pair must share one edge."""
    outlet = unreal.load_asset(EARTH_ROOT + 'SM_Outlet')
    lip = unreal.load_asset(EARTH_ROOT + 'SM_MossTransition')
    rings = [inner_edge(mouth_plane_points(outlet, level)) for level in range(4)]
    edges = [mouth_plane_points(lip, level) for level in range(4)]
    worst = 0.0
    for ring in rings:
        if len(ring) < 8:
            raise RuntimeError('Outlet moss mouth ring not found: ' + str(len(ring)))
        for edge in edges:
            if len(edge) < 8:
                raise RuntimeError('Lip inner edge not found: ' + str(len(edge)))
            # Test one span (about 31 cm) inside the z>210 cut, so each point has neighbours.
            worst = max(worst, *(polyline_distance(point, ring) for point in edge if point[1] > 250),
                        *(polyline_distance(point, edge) for point in ring if point[1] > 250))
    if worst > .05:
        raise RuntimeError('Outlet and lip edges part by %.2f cm' % worst)
    return round(worst, 4)


def verify():
    report = {}
    for kit in ('EarthTunnel', 'StandingLantern'):
        check_payload(SOURCE / kit)
    report['moss_seam_worst_cm'] = verify_moss_seam()
    for root, names in ((EARTH_ROOT, ('Bend', 'Inlet', 'Outlet', 'Straight', 'MossTransition')),
                        (LANTERN_ROOT, ('iron', 'glass', 'flame'))):
        for name in names:
            mesh = unreal.load_asset(root + 'SM_' + name)
            if not mesh or mesh.get_num_lods() != 4:
                raise RuntimeError('Missing saved mesh/four LODs: ' + name)
            if name in TURN_PARTS:
                winding_error = unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
                if winding_error:
                    raise RuntimeError(name + ': ' + winding_error)
            counts = [mesh.get_num_triangles(i) for i in range(4)]
            if not all(a >= b > 0 for a, b in zip(counts, counts[1:])):
                raise RuntimeError('Invalid LOD chain: ' + name)
            if name not in ('glass', 'flame') and counts[-1] >= counts[0]:
                raise RuntimeError('No effective reduction: ' + name)
            material = ('M_' + name if root == LANTERN_ROOT else
                        'CutEarth/MI_CutEarthTurn' if name in TURN_PARTS else
                        'M_MossTransition' if name == 'MossTransition' else 'M_Earth')
            if len(mesh.static_materials) != 1 or mesh.get_material(0) != unreal.load_asset(root + material):
                raise RuntimeError('Incorrect saved material binding: ' + name)
            alphas = set()
            uv_values = []
            for level in range(4):
                dynamic = unreal.DynamicMesh()
                _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
                    mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
                    unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
                if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
                    raise RuntimeError('Cannot inspect render selectors: ' + name)
                for triangle in (() if name == 'glass' else range(0, counts[level], max(1, counts[level] // 100))):
                    _, first, second, third, valid = unreal.GeometryScript_MeshQueries.get_triangle_vertex_colors(dynamic, triangle)
                    if not valid:
                        raise RuntimeError('Missing render selector: ' + name)
                    alphas.update(round(c.a * 255) for c in (first, second, third))
                description = mesh.get_static_mesh_description(level)
                if not description or not description.get_vertex_instance_count():
                    raise RuntimeError('Missing editable LOD: ' + name)
                for index in range(0, description.get_vertex_instance_count(), max(1, description.get_vertex_instance_count() // 100)):
                    uv = description.get_vertex_instance_uv(unreal.VertexInstanceID(index), 0)
                    uv_values.extend((uv.x, uv.y))
            if name == 'MossTransition' and (len(alphas) < 8 or 128 not in alphas):
                raise RuntimeError('Transition wall gradient/floor roles lost: ' + str(alphas))
            if name in ('Bend', 'Inlet', 'Outlet', 'Straight') and not {128, 255}.issubset(alphas):
                raise RuntimeError('Earth floor/mineral selectors lost: ' + name + str(alphas))
            if not uv_values or max(uv_values) - min(uv_values) < .1:
                raise RuntimeError('Missing metric mapping: ' + name)
            report[name] = dict(triangles=counts, render_alpha_values=len(alphas))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    pending = [str(asset.package_name) for root in (EARTH_ROOT, LANTERN_ROOT)
               for asset in registry.get_assets_by_path(root.rstrip('/'), recursive=True)]
    visited = set()
    while pending:
        path = pending.pop()
        if path in visited:
            continue
        if not path.startswith('/Game/Mattekar/') or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Non-public or missing dependency: ' + path)
        visited.add(path)
        asset = unreal.load_asset(path)
        if isinstance(asset, unreal.Material):
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(asset)
            if errors:
                raise RuntimeError(path + ': ' + str(errors))
        pending.extend(str(p) for p in registry.get_dependencies(path, options) or ()
                       if not str(p).startswith(('/Script/', '/Engine/')))
    print('EARTH_TUNNEL_VERIFIED', report, len(visited), 'public dependency packages')
    return report


if __name__ == '__main__':
    verify()
