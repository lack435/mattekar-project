"""Save the smith structure and furnace from the public authored payload."""
import hashlib
import importlib
import json
import re
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import gharundim_smith_materials as finishes
import section_preserving_lods
from lod_chain import kept_levels
from import_cottage_props import save
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/Smith'
ROOT='/Game/Mattekar/Rendition/WorldArt/Gharundim/Smith/'
SHARED='/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/'
BAZAAR='/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/'


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.gharundim-smith.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid smith payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Smith payload mismatch: '+name)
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
    if not asset:raise RuntimeError('Smith mesh import failed: '+name)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    authored=policy.get('authored_lods',[])
    fractions=[1.]*4 if authored else policy['lod_fractions']
    # A LOD3 that keeps most of LOD2 is left out (lod_chain, #4995): many cells' LOD3 is their LOD2.
    chain=[policy['triangles']]+[level['triangles'] for level in authored] if authored else fractions
    levels=kept_levels(chain,drop_weak_lod2=False,drop_weak_lod3=True)
    if not authored and policy['triangles']<5000:
        levels=levels[:2]
    section_preserving_lods.build(asset,[(fractions[level],(1.,.6,.25,.10)[level]) for level in levels],
                                  preserve_surfaces=not authored)
    for index,level in enumerate([authored[kept-1] for kept in levels[1:]] if authored else [],1):
        if editor.import_lod(asset,index,str(SOURCE/level['file']))!=index:
            raise RuntimeError('Authored smith LOD import failed: '+level['file'])
    slots=list(asset.static_materials)
    for slot in slots:
        role=re.sub(r'[._]\d+$', '', str(slot.material_slot_name).removeprefix('GH_'))
        slot.material_slot_name='GH_'+role
        if name not in ('Exterior','Furnace') and role in ('stone','mortar'):
            role='hall_'+role
        if name in ('Workyard','Workshop','LowPassage') and role=='floor_grout': role='paving_grout'
        slot.material_interface=materials[role]
    asset.static_materials=slots
    asset.set_editor_property('lod_for_collision',0)  # A changed level count can leave the camera-body index on another level: save() sets the rule's (#4995).
    save(asset)
    return asset


def build(refinements=False):
    require_no_play_session('Importing the Gharundim smith')
    manifest=payload()
    counts=json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    importlib.reload(finishes)
    materials=finishes.refinement_materials() if refinements else finishes.build()
    names=('Exterior','Workyard','Workshop','VendorSteps') if refinements else manifest['meshes']
    flag='Interchange.FeatureFlags.Import.FBX'
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:meshes={name:mesh(name,materials,counts[name]) for name in names}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report={'source_revision':manifest['source_revision'],
        'meshes':{name:{'triangles':[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
            'sections':[asset.get_num_sections(i) for i in range(asset.get_num_lods())]} for name,asset in meshes.items()},
        'materials':{role:str(unreal.MaterialEditingLibrary.get_statistics(m)) for role,m in materials.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimSmithImportReport.json',
                      report,indent=2,encoding='ascii',trailing_newline=True)
    print('GHARUNDIM_SMITH_SAVED',json.dumps(report))


if __name__=='__main__':build('--refinements' in sys.argv)
