"""Import the accepted Gharundim Arcanum and its four authored LODs."""
import hashlib
import importlib
import json
import re
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import gharundim_arcanum_materials as finishes
from import_cottage_props import save
from lod_chain import kept_levels
import lod_surface_guard
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic
import section_preserving_lods

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3'
ROOT='/Game/Mattekar/Rendition/WorldArt/Gharundim/Arcanum25E3/'
# Authored coarse LODs of SM_tower shatter its vaulted stone soffit (#9871);
# drop any authored LOD past LOD0 that fails the exterior-surface guard.
SURFACE_GUARDED_MESHES=frozenset(('tower',))


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.gharundim-arcanum-25e3.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid Arcanum payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Arcanum payload mismatch: '+name)
    return manifest


def mesh(name,materials,policy):
    task=unreal.AssetImportTask()
    task.filename=str(SOURCE/(name+'.fbx'))
    task.destination_path=ROOT.rstrip('/');task.destination_name='SM_'+name
    task.automated=task.replace_existing=task.replace_existing_settings=True
    task.save=False
    options=unreal.FbxImportUI()
    options.import_mesh=True;options.import_materials=False;options.import_textures=False
    options.import_as_skeletal=False;options.mesh_type_to_import=unreal.FBXImportType.FBXIT_STATIC_MESH
    data=options.static_mesh_import_data
    data.combine_meshes=True;data.auto_generate_collision=False
    data.vertex_color_import_option=unreal.VertexColorImportOption.REPLACE
    data.normal_import_method=unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    # Source validation removes zero-area faces. UE's weighted rebuild loses the
    # tangent basis on valid sub-millimetre shoulders and relief, including LOD0.
    data.compute_weighted_normals=False;data.remove_degenerates=False
    data.generate_lightmap_u_vs=False
    existing=unreal.load_asset(ROOT+'SM_'+name)
    if existing:
        previous=existing.get_editor_property('asset_import_data')
        for property_name in ('normal_import_method','vertex_color_import_option','compute_weighted_normals',
                              'remove_degenerates','generate_lightmap_u_vs'):
            previous.set_editor_property(property_name,data.get_editor_property(property_name))
    task.options=options;task.factory=unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset=next((o for o in task.get_objects() if isinstance(o,unreal.StaticMesh)),None)
    if not asset:raise RuntimeError('Arcanum mesh import failed: '+name)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    # A LOD3 that keeps most of LOD2 is left out (lod_chain, #4995).
    levels=kept_levels(policy['triangles'],drop_weak_lod2=False,drop_weak_lod3=True)
    def apply_authored_levels(keep):
        reductions=unreal.StaticMeshReductionOptions()
        reductions.auto_compute_lod_screen_size=False
        reductions.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1.,screen_size=s)
            for s in [(1.,.6,.25,.10)[level] for level in keep]]
        if editor.set_lods(asset,reductions)<0 or asset.get_num_lods()!=len(keep):
            raise RuntimeError('LOD build failed: '+name)
        for index,level in enumerate([policy['authored_lods'][kept-1] for kept in keep[1:]],1):
            if editor.import_lod(asset,index,str(SOURCE/level['file']))!=index:
                raise RuntimeError('Authored Arcanum LOD import failed: '+level['file'])

    apply_authored_levels(levels)
    if name in SURFACE_GUARDED_MESHES and len(levels)>1:
        probes=section_preserving_lods._exterior_probes(asset)
        clean=[levels[0]]
        for index,kept in enumerate(levels[1:],1):
            p95,bad=section_preserving_lods._measure_surface(asset,index,probes)
            if lod_surface_guard.is_clean(p95,bad):
                clean.append(kept)
        if clean!=levels:
            levels=clean
            apply_authored_levels(levels)
    slots=list(asset.static_materials)
    for slot in slots:
        role=re.sub(r'[._]\d+$', '', str(slot.material_slot_name).removeprefix('GH_'))
        slot.material_slot_name='GH_'+role
        slot.material_interface=materials[role]
    asset.static_materials=slots
    actual=[asset.get_num_triangles(i) for i in range(len(levels))]
    if actual!=[policy['triangles'][level] for level in levels]:raise RuntimeError('Imported triangle counts differ: '+name+str(actual))
    asset.set_editor_property('lod_for_collision',0)  # A changed level count can leave the camera-body index on another level: save() sets the rule's (#4995).
    save(asset)
    return asset


def build(only=None):
    require_no_play_session('Importing the Gharundim Arcanum')
    manifest=payload()
    counts=json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    if only is not None:
        names=list(only)
        materials={}
        for name in names:
            existing=unreal.load_asset(ROOT+'SM_'+name)
            if not existing:
                raise RuntimeError('Missing saved Arcanum mesh for partial rebuild: '+name)
            for slot in existing.static_materials:
                role=re.sub(r'[._]\d+$', '', str(slot.material_slot_name).removeprefix('GH_'))
                materials[role]=slot.material_interface
    else:
        importlib.reload(finishes)
        materials=finishes.build()
        names=manifest['meshes']
    flag='Interchange.FeatureFlags.Import.FBX'
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:meshes={name:mesh(name,materials,counts[name]) for name in names}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report={'source_revision':manifest['source_revision'],
        'meshes':{name:{'triangles':[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
            'sections':[asset.get_num_sections(i) for i in range(asset.get_num_lods())]} for name,asset in meshes.items()},
        'materials':{role:str(unreal.MaterialEditingLibrary.get_statistics(m)) for role,m in materials.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimArcanumImportReport.json',
                      report,indent=2,encoding='ascii',trailing_newline=True)
    print('GHARUNDIM_ARCANUM_SAVED',json.dumps(report))


if __name__=='__main__':build()
