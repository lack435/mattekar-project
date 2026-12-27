"""Dump saved static meshes' LOD levels for the LOD audit (read-only; run in the editor, not in PIE).

Console:  py <checkout>/ue/Tools/lod_audit_dump.py [--root /Game/Mattekar/Rendition] [--output <dir>] [--no-triangles]

Writes <dir>/manifest.json and one <n>.bin of triangles per multi-level mesh. The manifest
also records each level's vertex layout (vertices, UV channels and their precision, tangent
precision) and whether the mesh has a color stream, for the audit's memory section. Measuring
is done outside the editor by `py -m tools.lod.audit <dir>` (docs/lod-audit.md). Nothing is
saved, loaded for edit or changed. Prints LOD_AUDIT_DUMP when done.
"""
import argparse
from array import array
from pathlib import Path
import struct
import sys
import time

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_asset_audit import effective_property  # noqa: E402
from manifest_io import write_json_atomic  # noqa: E402

REPO = Path(unreal.Paths.project_dir()).resolve().parent
DEFAULT_ROOT = '/Game/Mattekar'
DEFAULT_OUTPUT = REPO / 'out' / 'lod-audit'


def read_level(mesh, level):
    """One rendered level as flat float32 arrays: positions (9/tri), UV0 (6/tri) or None, normals (9/tri) or None."""
    dynamic = unreal.DynamicMesh()
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('cannot read LOD%d' % level)
    queries, lists = unreal.GeometryScript_MeshQueries, unreal.GeometryScript_List
    # Each returns (mesh, list, has_gaps); without skipping gaps, list indices are element IDs.
    _, positions, _ = queries.get_all_vertex_positions(dynamic, False)
    _, indices, _ = queries.get_all_triangle_indices(dynamic, False)
    points = [(p.x, p.y, p.z) for p in lists.convert_vector_list_to_array(positions)]
    tri_list = list(lists.convert_triangle_list_to_array(indices))

    uv_points = None
    split_uvs = False
    if queries.get_num_uv_sets(dynamic) > 0:
        _, uv_list, uv_valid, _, split_uvs = unreal.GeometryScript_UVs.get_mesh_per_vertex_u_vs(dynamic, 0)
        if uv_valid and not split_uvs:
            uv_points = [(uv.x, uv.y) for uv in lists.convert_uv_list_to_array(uv_list)]
        elif not uv_valid:
            split_uvs = False

    normal_points = None
    if queries.get_has_triangle_normals(dynamic):
        _, normal_list, normal_valid, _ = unreal.GeometryScript_Normals.get_mesh_per_vertex_normals(dynamic)
        if normal_valid:
            normal_points = [(v.x, v.y, v.z) for v in lists.convert_vector_list_to_array(normal_list)]

    corners = array('f')
    uv_corners = array('f') if (uv_points is not None or split_uvs) else None
    normal_corners = array('f') if normal_points is not None else None
    for tid, triangle in enumerate(tri_list):
        a, b, c = triangle.x, triangle.y, triangle.z
        if min(a, b, c) < 0:
            continue  # a gap in the triangle IDs
        corners.extend(points[a] + points[b] + points[c])
        if uv_points is not None:
            uv_corners.extend(uv_points[a] + uv_points[b] + uv_points[c])
        elif split_uvs:
            u1, u2, u3, ok = queries.get_triangle_u_vs(dynamic, 0, tid)
            if ok:
                uv_corners.extend((u1.x, u1.y, u2.x, u2.y, u3.x, u3.y))
            else:
                # Never fabricate zero UVs on a failed lookup; mark this LOD's UV stream absent.
                uv_corners = None
                split_uvs = False
        if normal_points is not None:
            normal_corners.extend(normal_points[a] + normal_points[b] + normal_points[c])
    return corners, uv_corners, normal_corners


def has_color_stream(mesh, level):
    """Whether a level's render data carries vertex colors (its own GPU color buffer; UE keeps one
    per LOD). The editor's HasVertexColors reads every source model's mesh description and crashes
    on a reduced LOD, which has none."""
    dynamic = unreal.DynamicMesh()
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, dynamic, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('cannot read LOD%d for its color stream' % level)
    return bool(unreal.GeometryScript_MeshQueries.get_has_vertex_colors(dynamic))


def material_entry(material, cache):
    path = material.get_path_name() if material else None
    if path not in cache:
        entry = dict(path=path, dithered=None, blend_mode=None)
        if material:
            try:
                entry['dithered'] = bool(effective_property(material, 'dithered_lod_transition'))
                entry['blend_mode'] = effective_property(material, 'blend_mode').name
            except Exception as error:  # a broken parent chain is reported, not fatal
                entry['error'] = str(error)
        cache[path] = entry
    return cache[path]


def describe(mesh, editor, materials):
    count = mesh.get_num_lods()
    slots = [mesh.get_material(i) for i in range(len(mesh.get_editor_property('static_materials')))]
    used = set()
    levels = []
    for level in range(count):
        sections = [editor.get_lod_material_slot(mesh, level, section) for section in range(mesh.get_num_sections(level))]
        used.update(slot for slot in sections if 0 <= slot < len(slots))
        # What the memory report (tools/lod/memory.py) models each level's vertex streams from.
        build = editor.get_lod_build_settings(mesh, level)
        levels.append(dict(triangles=mesh.get_num_triangles(level), sections=len(sections),
                           vertices=mesh.get_num_vertices(level),
                           # Render data: the editor's get_num_uv_channels loads the LOD's whole
                           # source mesh description, tens of GB across the content set.
                           uv_channels=mesh.get_num_tex_coords(level),
                           full_precision_uvs=bool(build.use_full_precision_u_vs),
                           high_precision_tangents=bool(build.use_high_precision_tangent_basis),
                           vertex_colors=has_color_stream(mesh, level)))
    sizes = list(editor.get_lod_screen_sizes(mesh))
    # radius_cm includes any bounds extension: every copy swaps by it (AcInstancedLod matches the
    # instanced ones).
    return dict(path=mesh.get_path_name(), lods=count, radius_cm=mesh.get_bounds().sphere_radius,
                screen_sizes=sizes[:count], levels=levels,
                vertex_colors=any(level['vertex_colors'] for level in levels),
                tangent_reason=unreal.EditorAssetLibrary.get_metadata_tag(mesh, 'Mattekar.HighPrecisionTangents'),
                materials=[material_entry(slots[slot], materials) for slot in sorted(used)])


# Meshes loaded in the editor stay resident with their render data, and the Geometry Script
# copies wait for garbage collection: a whole-content run without releasing them committed about
# 98 GB. Packages this script loaded are unloaded every UNLOAD_EVERY meshes; one that was already
# loaded before the run (open in an editor, say) is left loaded.
UNLOAD_EVERY = 50


def release(packages, warnings):
    """Unloads the packages this run loaded (never one with unsaved edits) and collects garbage.
    An unload the engine refuses is recorded in warnings: the run goes on, holding more memory."""
    dirty = {package.get_name() for package in unreal.EditorLoadingAndSavingUtils.get_dirty_content_packages()}
    unload = [package for package in packages if package.get_name() not in dirty]
    if unload:
        unloaded, message = unreal.EditorLoadingAndSavingUtils.unload_packages(unload)
        if not unloaded or str(message):
            warning = 'could not unload %d packages from %s: %s' % (len(unload), unload[0].get_name(),
                                                                   str(message) or 'none unloaded')
            warnings.append(warning)
            print('LOD_AUDIT_DUMP warning: ' + warning)
    unreal.SystemLibrary.collect_garbage()
    packages.clear()


def static_meshes(root):
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    for data in sorted(registry.get_assets_by_path(root.rstrip('/'), recursive=True),
                       key=lambda item: str(item.package_name)):
        if str(data.asset_class_path.asset_name) == 'StaticMesh':
            yield data


def dump(root=DEFAULT_ROOT, output=DEFAULT_OUTPUT, triangles=True):
    output = Path(output)
    output.mkdir(parents=True, exist_ok=True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    materials, meshes, started = {}, [], time.time()
    loaded, warnings = [], []
    for index, data in enumerate(static_meshes(root)):
        entry = dict(path=str(data.package_name))
        if len(loaded) >= UNLOAD_EVERY:
            release(loaded, warnings)
        try:
            was_loaded = data.is_asset_loaded()
            mesh = data.get_asset()
            if not was_loaded:
                loaded.append(mesh.get_outermost())
            entry = describe(mesh, editor, materials)
            if triangles and entry['lods'] > 1:
                if len(entry['screen_sizes']) != entry['lods']:
                    # The engine reports none during PIE.
                    raise RuntimeError('cannot read its LOD thresholds; stop PIE and retry')
                name = '%d.bin' % index
                attrs_name = '%d.attrs.bin' % index
                with open(output / name, 'wb') as handle, open(output / attrs_name, 'wb') as attrs_handle:
                    for level in range(entry['lods']):
                        corners, uv_corners, normal_corners = read_level(mesh, level)
                        tri_count = len(corners) // 9
                        handle.write(struct.pack('<I', tri_count))
                        corners.tofile(handle)
                        flags = (1 if uv_corners is not None else 0) | (2 if normal_corners is not None else 0)
                        attrs_handle.write(struct.pack('<IB', tri_count, flags))
                        if uv_corners is not None:
                            uv_corners.tofile(attrs_handle)
                        if normal_corners is not None:
                            normal_corners.tofile(attrs_handle)
                entry['triangles_file'] = name
                entry['attrs_file'] = attrs_name
        except Exception as error:
            entry['error'] = str(error)
        meshes.append(entry)
    release(loaded, warnings)
    manifest = dict(root=root, seconds=round(time.time() - started, 1), meshes=meshes, unload_warnings=warnings)
    write_json_atomic(str(output / 'manifest.json'), manifest, indent=1, encoding='utf-8')
    print('LOD_AUDIT_DUMP meshes=%d multi_lod=%d errors=%d unload_warnings=%d output=%s' % (
        len(meshes), sum(1 for mesh in meshes if mesh.get('triangles_file')),
        sum(1 for mesh in meshes if 'error' in mesh), len(warnings), output))
    return manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', default=DEFAULT_ROOT)
    parser.add_argument('--output', type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument('--no-triangles', action='store_true',
                        help='record layouts only, for `tools.lod.audit --memory-only` (minutes faster)')
    args = parser.parse_args()
    dump(args.root, args.output, not args.no_triangles)


if __name__ == '__main__':
    main()
