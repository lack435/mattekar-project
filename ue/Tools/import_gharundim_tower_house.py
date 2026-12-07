"""Import the accepted tower-house exterior, four authored LODs and saved finishes."""
import hashlib
import importlib
import json
from pathlib import Path
import re
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import gharundim_tower_house_materials as finishes
from import_cottage_props import save
from manifest_io import write_json_atomic
from lod_chain import kept_levels
from material_graph_edit import require_no_play_session

SOURCE=finishes.SOURCE
ROOT=finishes.ROOT


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.gharundim-tower-house-25e6.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid tower-house payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Tower-house payload mismatch: '+name)
    return manifest


def mesh(materials,policy):
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/'exterior.fbx');task.destination_path=ROOT.rstrip('/')
    task.destination_name='SM_exterior'
    task.automated=task.replace_existing=task.replace_existing_settings=True;task.save=False
    options=unreal.FbxImportUI()
    options.import_mesh=True;options.import_materials=False;options.import_textures=False
    options.import_as_skeletal=False;options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    data=options.static_mesh_import_data
    data.combine_meshes=True;data.auto_generate_collision=False
    data.vertex_color_import_option=unreal.VertexColorImportOption.REPLACE
    data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    data.compute_weighted_normals=False;data.remove_degenerates=False;data.generate_lightmap_u_vs=False
    task.options=options;task.factory=unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset=next((obj for obj in task.get_objects() if isinstance(obj,unreal.StaticMesh)),None)
    if not asset:raise RuntimeError('Tower-house mesh import failed')
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # A LOD3 that keeps most of LOD2 is left out (lod_chain, #4995).
    levels=kept_levels(policy['triangles'],drop_weak_lod2=False,drop_weak_lod3=True)
    reductions=unreal.StaticMeshReductionOptions();reductions.auto_compute_lod_screen_size=False
    reductions.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1.,screen_size=size)
                                  for size in [(1.,.6,.25,.10)[level] for level in levels]]
    if editor.set_lods(asset,reductions)<0 or asset.get_num_lods()!=len(levels):raise RuntimeError('Tower-house LOD build failed')
    for index,level in enumerate([policy['authored_lods'][kept-1] for kept in levels[1:]],1):
        if editor.import_lod(asset,index,str(SOURCE/level['file']))!=index:
            raise RuntimeError('Tower-house authored LOD import failed: '+level['file'])
    slots=list(asset.static_materials)
    for slot in slots:
        role=re.sub(r'[._]\d+$','',str(slot.material_slot_name).removeprefix('GH_'))
        slot.material_slot_name='GH_'+role;slot.material_interface=materials[role]
    asset.static_materials=slots
    actual=[asset.get_num_triangles(index) for index in range(len(levels))]
    if actual!=[policy['triangles'][level] for level in levels]:raise RuntimeError('Imported tower-house triangle counts differ: '+str(actual))
    asset.set_editor_property('lod_for_collision',0)  # A changed level count can leave the camera-body index on another level: save() sets the rule's (#4995).
    save(asset)
    return asset


def build():
    require_no_play_session('Importing the Gharundim tower-house')
    manifest=payload();importlib.reload(finishes)
    materials=finishes.build()
    policy=json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))['exterior']
    flag='Interchange.FeatureFlags.Import.FBX'
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:asset=mesh(materials,policy)
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report={'source_revision':manifest['source_revision'],
            'triangles':[asset.get_num_triangles(index) for index in range(asset.get_num_lods())],
            'sections':[asset.get_num_sections(index) for index in range(asset.get_num_lods())],
            'materials':{role:material.get_path_name() for role,material in materials.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimTowerHouseImportReport.json',report,
                      indent=2,encoding='ascii',trailing_newline=True)
    print('TOWER_HOUSE_SAVED',json.dumps(report))


if __name__=='__main__':build()
