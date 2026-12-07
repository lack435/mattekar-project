"""Save the terrace's bounded interior pieces from the public authored payload."""
import hashlib
import importlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import gharundim_terrace_interior_materials as finishes
import section_preserving_lods
from import_cottage_props import save
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior'
ROOT='/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/'
SHARED='/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/'
BAZAAR='/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/'


def payload():
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.gharundim-terrace-interior.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid terrace interior payload')
    for name,digest in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Terrace payload mismatch: '+name)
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
    if not asset:raise RuntimeError('Terrace mesh import failed: '+name)
    slots=list(asset.static_materials)
    for slot in slots:
        role=str(slot.material_slot_name).removeprefix('GH_')
        if name in ('Hall','ShopOuterDoor','SideOuterDoor','StairHead','UpperDoor') and role in ('stone','mortar'):
            role='hall_'+role
        slot.material_interface=materials[role]
    asset.static_materials=slots
    section_preserving_lods.build(asset,zip(policy['lod_fractions'],(1.,.6,.25,.10)))
    save(asset)
    return asset


def build():
    require_no_play_session('Importing the Gharundim terrace interior')
    manifest=payload()
    counts=json.loads((SOURCE/'counts.json').read_text(encoding='ascii'))
    importlib.reload(finishes)
    materials=finishes.build(counts)
    flag='Interchange.FeatureFlags.Import.FBX'
    previous=unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:meshes={name:mesh(name,materials,counts[name]) for name in manifest['meshes']}
    finally:unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    report={'source_revision':manifest['source_revision'],
        'meshes':{name:{'triangles':[asset.get_num_triangles(i) for i in range(4)],
            'sections':[asset.get_num_sections(i) for i in range(4)]} for name,asset in meshes.items()},
        'materials':{role:str(unreal.MaterialEditingLibrary.get_statistics(m)) for role,m in materials.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimTerraceInteriorImportReport.json',
                      report,indent=2,encoding='ascii',trailing_newline=True)
    print('GHARUNDIM_TERRACE_INTERIOR_SAVED',json.dumps(report))


if __name__=='__main__':build()
