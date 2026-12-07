"""Rebuild the saved castle kit entirely from its verified public payloads.

Run outside PIE. Authored LODs retain each stone's coverage; no runtime mesh or
material generation and no private art repository are needed by the product.
"""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import require, save
from manifest_io import write_json_atomic
import castle_fortification_materials as finishes

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/CastleFortifications'
ROOT = finishes.ROOT


def validate():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.castle-fortifications.v1' or manifest['spdx_license'] != 'MIT':
        raise RuntimeError('Unsupported castle payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Castle payload hash mismatch: ' + name)
    for entry in manifest['assets']:
        for level in entry['lods']:
            if level['file'] not in manifest['files']:
                raise RuntimeError('Unverified castle mesh: ' + level['file'])
    return manifest


def import_mesh(entry, materials):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / entry['lods'][0]['file'])
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = 'SM_' + entry['owner']
    task.automated = True
    task.replace_existing = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = False
    options.import_textures = False
    options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh = require(ROOT + 'SM_' + entry['owner'])
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # Set thresholds on placeholder levels before importing authored geometry.
    screens = (1., .50, .22, .08) if len(entry['lods']) == 4 else (1., .22, .08)
    reductions = []
    for screen in screens:
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = 1.
        setting.screen_size = screen
        reductions.append(setting)
    levels = unreal.StaticMeshReductionOptions()
    levels.auto_compute_lod_screen_size = False
    levels.reduction_settings = reductions
    if editor.set_lods(mesh, levels) != len(screens):
        raise RuntimeError('Could not create castle LOD slots')
    for index, level in enumerate(entry['lods'][1:], 1):
        if editor.import_lod(mesh, index, str(SOURCE / level['file'])) != index:
            raise RuntimeError('Could not import castle LOD: ' + level['file'])
    for index, slot in enumerate(mesh.static_materials):
        name = str(slot.material_slot_name)
        if (entry['owner'].startswith('05') or entry['owner'] in ('01002D1C', '01002D1E', '0200088D')) and name in ('fort_0', 'fort_2', 'fort_4'):
            # These surfaces already receive zero weather response in their
            # room. Use the shared sheltered shaders to omit that work entirely.
            name = name.replace('fort_', 'sheltered_')
        if name not in materials:
            raise RuntimeError('Unexpected castle finish: ' + name)
        mesh.set_material(index, materials[name])
    # Imported geometry is already simplified. Set thresholds without asking UE
    # to reduce these disconnected stone islands a second time.
    for index, screen in enumerate(screens):
        settings = editor.get_lod_build_settings(mesh, index)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        editor.set_lod_build_settings(mesh, index, settings)
        reduction = editor.get_lod_reduction_settings(mesh, index)
        reduction.percent_triangles = 1.
        reduction.percent_vertices = 1.
        editor.set_lod_reduction_settings(mesh, index, reduction)
    if entry['owner'] == 'banner_cloth':
        mesh.set_editor_property('positive_bounds_extension', unreal.Vector(40, 40, 40))
        mesh.set_editor_property('negative_bounds_extension', unreal.Vector(40, 40, 40))
    else:
        body = mesh.get_editor_property('body_setup')
        body.set_editor_property('collision_trace_flag', unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
        body.set_editor_property('double_sided_geometry', True)
        mesh.set_editor_property('lod_for_collision', 1)
    save(mesh)
    return dict(triangles=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())],
                sections=[mesh.get_num_sections(i) for i in range(mesh.get_num_lods())],
                materials=[mesh.get_material(i).get_path_name() for i in range(len(mesh.static_materials))])


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before castle import')
    manifest = validate()
    materials = finishes.build(SOURCE)
    report = dict(meshes={}, materials={})
    for name, surface in materials.items():
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(surface)
        if errors:
            raise RuntimeError(name + ': ' + str(errors))
        report['materials'][name] = str(unreal.MaterialEditingLibrary.get_statistics(surface))
    output = Path(unreal.Paths.project_saved_dir()) / 'CastleImportReport.json'
    write_json_atomic(output, report, indent=2, encoding='ascii', trailing_newline=True)
    flag = 'Interchange.FeatureFlags.Import.FBX'
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(world, flag + ' 0')
    try:
        for entry in manifest['assets']:
            report['meshes'][entry['owner']] = import_mesh(entry, materials)
            write_json_atomic(output, report, indent=2, encoding='ascii', trailing_newline=True)
            print('CASTLE_SAVED', entry['owner'], report['meshes'][entry['owner']]['triangles'])
    finally:
        unreal.SystemLibrary.execute_console_command(world, flag + ' ' + str(previous))
    print('CASTLE_PROMOTED', len(report['meshes']), 'saved meshes')


if __name__ == '__main__':
    build()
