"""Import the public moving-gate parts without rebuilding shared fort shaders."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import require, save
from manifest_io import write_json_atomic

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/SharedFortifications/MovingGate'
SHARED = '/Game/Mattekar/Rendition/WorldArt/SharedFortifications/'
ROOT = SHARED+'MovingGate/'


def build():
    editor_worlds = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    if editor_worlds.get_game_world():
        raise RuntimeError('Stop PIE before importing the moving gate')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['spdx_license'] != 'MIT' or set(manifest['files']) != {'leaf.fbx', 'header.fbx'}:
        raise RuntimeError('Expected the complete original moving-gate payload')
    for filename, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/filename).read_bytes()).hexdigest() != digest:
            raise RuntimeError('Moving-gate payload hash mismatch: '+filename)
    materials = {'GateFort_'+str(role): require(SHARED+'M_fort_'+str(role)) for role in (0, 2, 5)}
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    world = editor_worlds.get_editor_world()
    unreal.SystemLibrary.execute_console_command(world, flag+' 0')
    report = {}
    try:
        for owner in ('leaf', 'header'):
            task = unreal.AssetImportTask()
            task.filename = str(SOURCE/(owner+'.fbx'))
            task.destination_path = ROOT.rstrip('/')
            task.destination_name = 'SM_'+owner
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
            mesh = require(ROOT+'SM_'+owner)
            for index, slot in enumerate(mesh.static_materials):
                mesh.set_material(index, materials[str(slot.material_slot_name)])
            editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
            reductions = []
            for ratio, screen in ((1., 1.), (.65, .18), (.4, .06)):
                setting = unreal.StaticMeshReductionSettings()
                setting.percent_triangles = ratio
                setting.screen_size = screen
                reductions.append(setting)
            options = unreal.StaticMeshReductionOptions()
            options.auto_compute_lod_screen_size = False
            options.reduction_settings = reductions
            if editor.set_lods(mesh, options) < 0:
                raise RuntimeError('Could not create moving-gate LODs')
            for level in range(mesh.get_num_lods()):
                settings = editor.get_lod_build_settings(mesh, level)
                settings.use_full_precision_u_vs = True
                settings.use_mikk_t_space = False
                editor.set_lod_build_settings(mesh, level, settings)
            if owner == 'leaf':
                # FBX reimport preserves the retired oak slot from the earlier
                # candidate. The complete leaf now has one iron finish.
                iron = next(slot for slot in mesh.static_materials if str(slot.material_slot_name) == 'GateFort_5')
                for level in range(mesh.get_num_lods()):
                    for section in range(mesh.get_num_sections(level)):
                        editor.set_lod_material_slot(mesh, 0, level, section)
                mesh.set_editor_property('static_materials', [iron])
            editor.remove_collisions(mesh)
            save(mesh)
            report[owner] = {
                'triangles': [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())],
                'materials': [mesh.get_material(i).get_path_name() for i in range(len(mesh.static_materials))],
                'bounds': str(mesh.get_bounding_box())}
    finally:
        unreal.SystemLibrary.execute_console_command(world, flag+' '+str(previous))
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'FortGateImportReport.json', report,
                      indent=2, encoding='ascii', trailing_newline=True)
    print('FORT_GATE_SAVED', json.dumps(report))


if __name__ == '__main__':
    build()
