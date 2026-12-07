"""Import the public bridge payload, saved finishes, distance LODs and camera body.

Run outside PIE. No private art checkout is required.
"""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import require,save
from manifest_io import write_json_atomic
import river_bridge_materials as finishes

SOURCE=finishes.SOURCE
ROOT=finishes.ROOT


def validate():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.river-bridge.v1' or manifest['spdx_license']!='MIT':
        raise RuntimeError('Unsupported bridge payload')
    owners={owner for owner,_,_ in finishes.OWNERS}
    expected={owner+'.fbx' for owner in owners}|{'bridge-surface.hlsl','wall-runoff.hlsl'}
    if set(manifest['files'])!=expected:
        raise RuntimeError('Incomplete bridge payload hashes')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise RuntimeError('Bridge payload hash mismatch: '+name)
    if len(manifest['assets'])!=len(owners) or {entry['owner'] for entry in manifest['assets']}!=owners:
        raise RuntimeError('Incomplete bridge payload')
    for entry in manifest['assets']:
        if entry['file']!=entry['owner']+'.fbx':raise RuntimeError('Unexpected bridge mesh: '+entry['file'])
    return manifest


def import_mesh(entry,materials):
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/entry['file']);task.destination_path=ROOT.rstrip('/')
    task.destination_name='SM_'+entry['owner'];task.automated=True;task.replace_existing=True;task.save=False
    options=unreal.FbxImportUI();options.import_mesh=True;options.import_materials=False;options.import_textures=False
    options.import_as_skeletal=False;options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    data=options.static_mesh_import_data
    data.combine_meshes=True;data.auto_generate_collision=False
    data.vertex_color_import_option=unreal.VertexColorImportOption.REPLACE
    data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options=options;task.factory=unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    mesh=require(ROOT+'SM_'+entry['owner'])
    for index,slot in enumerate(mesh.static_materials):
        name=str(slot.material_slot_name)
        if name not in materials:raise RuntimeError('Unexpected bridge finish: '+name)
        mesh.set_material(index,materials[name])
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    reductions=[]
    for ratio,screen in ((1.,1.),(.75,.50),(.50,.22),(.35,.08)):
        setting=unreal.StaticMeshReductionSettings();setting.percent_triangles=ratio;setting.screen_size=screen
        reductions.append(setting)
    options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False;options.reduction_settings=reductions
    if editor.set_lods(mesh,options)!=4:raise RuntimeError('Could not create four bridge LODs')
    for level in range(mesh.get_num_lods()):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        editor.set_lod_build_settings(mesh,level,settings)
    body=mesh.get_editor_property('body_setup')
    body.set_editor_property('collision_trace_flag',unreal.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    body.set_editor_property('double_sided_geometry',True)
    mesh.set_editor_property('lod_for_collision',1)
    save(mesh)
    return dict(triangles=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())],
                sections=[mesh.get_num_sections(i) for i in range(mesh.get_num_lods())],
                materials=[mesh.get_material(i).get_path_name() for i in range(len(mesh.static_materials))])


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before bridge import')
    manifest=validate();materials,parents=finishes.build()
    report=dict(meshes={},materials={})
    for key,mat in parents.items():
        problems=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if problems:raise RuntimeError(key+': '+str(problems))
        report['materials'][key]=str(unreal.MaterialEditingLibrary.get_statistics(mat))
    flag='Interchange.FeatureFlags.Import.FBX'
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(world,flag+' 0')
    try:
        for entry in manifest['assets']:
            report['meshes'][entry['owner']]=import_mesh(entry,materials[entry['owner']])
            write_json_atomic(Path(unreal.Paths.project_saved_dir())/'RiverBridgeImportReport.json',
                              report,indent=2,encoding='ascii',trailing_newline=True)
            print('BRIDGE_SAVED',entry['owner'],report['meshes'][entry['owner']]['triangles'])
    finally:unreal.SystemLibrary.execute_console_command(world,flag+' '+str(previous))
    print('RIVER_BRIDGE_PROMOTED',len(report['meshes']),'saved sections')


if __name__=='__main__':build()
