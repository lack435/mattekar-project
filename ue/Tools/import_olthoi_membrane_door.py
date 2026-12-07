"""Save the complete native-part door from the promoted original payload."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import require_no_play_session
from import_shared_town_art import save_material
from import_cottage_props import save
import dungeon_lod
import olthoi_membrane_materials as finishes

SOURCE=finishes.SOURCE
ROOT=finishes.ROOT


def payload():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.olthoi-membrane-door.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid membrane door payload')
    for name,digest in record['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Membrane door payload mismatch: '+name)
    data=json.loads((SOURCE/'geometry.mesh.json').read_text(encoding='ascii'))
    if set(data)!={str(i) for i in range(13)} or any(len(rows)!=4 for rows in data.values()):
        raise ValueError('The membrane door needs all thirteen parts and four tiers')
    return record,data


def prepare():
    require_no_play_session('Saving the membrane door materials')
    record,_=payload();tools=unreal.AssetToolsHelpers.get_asset_tools()
    task=unreal.AssetImportTask();task.filename=str(SOURCE/'veins.png')
    task.destination_path=ROOT.rstrip('/');task.destination_name='T_veins'
    task.automated=True;task.replace_existing=True;task.save=False
    tools.import_asset_tasks([task]);texture=unreal.load_asset(ROOT+'T_veins')
    if not texture:raise RuntimeError('Cannot import the original membrane fields')
    texture.set_editor_property('srgb',False)
    texture.set_editor_property('compression_settings',unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
    texture.set_editor_property('filter',unreal.TextureFilter.TF_BILINEAR)
    save(texture)
    master=save_material(finishes.create(texture),ROOT+'M_membrane',two_sided=True)
    editing=unreal.MaterialEditingLibrary
    for index in range(3,13):
        name='MI_Part%02d'%index;material=unreal.load_asset(ROOT+name)
        if not material:
            material=tools.create_asset(name,ROOT.rstrip('/'),unreal.MaterialInstanceConstant,
                                        unreal.MaterialInstanceConstantFactoryNew())
        if not material:raise RuntimeError('Cannot create '+name)
        editing.set_material_instance_parent(material,master)
        editing.set_material_instance_scalar_parameter_value(material,'LeafSide',1. if index<8 else -1.)
        if str(index) in record['webs']:
            web=record['webs'][str(index)]
            editing.set_material_instance_scalar_parameter_value(material,'WebMiddleWeight',web['middle'])
            editing.set_material_instance_scalar_parameter_value(material,'WebNeighborSide',1. if web['neighbor']<8 else -1.)
            vectors={'WebRootA':web['anchors'][0],'WebRootB':web['anchors'][1],
                     'WebRestPosition':web['rest_position'],'WebOut':web['outward']}
            vectors.update({'WebRest'+str(i):row for i,row in enumerate(web['rest_rows'])})
            for key,value in vectors.items():
                editing.set_material_instance_vector_parameter_value(material,key,unreal.LinearColor(*value,0.))
        editing.update_material_instance(material);save(material)
    print('MEMBRANE_MATERIALS_SAVED')


def create(row,material,path):
    # Keep the audition's raw field bytes, UV orientation and triangle order.
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in row['vertices']],row['triangles'],
        [unreal.LinearColor(*c) for c in row['colors']],
        [unreal.Vector2D(*v) for v in row['uvs']],material,path)
    if not mesh:raise RuntimeError('Cannot create '+path)
    return mesh


def part(index):
    require_no_play_session('Saving the membrane door geometry')
    record,data=payload();levels=data[str(index)]
    material=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/M_chitin'
                               if index<3 else ROOT+'MI_Part%02d'%index)
    if not material:raise RuntimeError('Prepare the membrane materials first')
    mesh=create(levels[0],material,ROOT+'SM_Part%02d'%index)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False
    options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(mesh,options)!=1:raise RuntimeError('Cannot initialize membrane tiers')
    for level in range(1,4):
        scratch=create(levels[level],material,ROOT+'SM_ImportLOD')
        if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:
            raise RuntimeError('Cannot import membrane detail '+str(level))
        unreal.EditorAssetLibrary.delete_asset(ROOT+'SM_ImportLOD')
    mesh.set_editor_property('allow_cpu_access',True)
    mesh.set_editor_property('generate_mesh_distance_field',index<3)
    for level in range(4):
        settings=editor.get_lod_build_settings(mesh,level)
        settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
        settings.recompute_normals=False;settings.recompute_tangents=False
        if level==0:settings.max_lumen_mesh_cards=16 if index<3 else 0
        editor.set_lod_build_settings(mesh,level,settings)
    if index>=3:
        extent=150. if str(index) in record['webs'] else 60.
        mesh.set_editor_property('positive_bounds_extension',unreal.Vector(extent,extent,extent))
        mesh.set_editor_property('negative_bounds_extension',unreal.Vector(extent,extent,extent))
    report=dungeon_lod.apply(mesh);save(mesh)
    actual=[mesh.get_num_triangles(level) for level in range(4)]
    if actual!=record['triangles'][str(index)]:raise RuntimeError('Saved membrane topology changed')
    print('MEMBRANE_PART_SAVED',index,actual,report)
    return mesh


def build():
    prepare()
    for index in range(13):part(index)
    verify()


def verify():
    """Check the saved bindings and their public package closure, without preview overrides."""
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    pending=[]
    for index in range(13):
        path=ROOT+'SM_Part%02d'%index;mesh=unreal.load_asset(path)
        expected=('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/M_chitin'
                  if index<3 else ROOT+'MI_Part%02d'%index)
        if not mesh or mesh.get_num_lods()!=4 or mesh.get_material(0)!=unreal.load_asset(expected):
            raise RuntimeError('Invalid saved membrane binding: '+path)
        if index<3:
            problem=unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
            if problem:raise RuntimeError(path+': '+problem)
        pending.append(path)
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,
        include_hard_package_references=True)
    seen=set()
    while pending:
        path=pending.pop()
        if path in seen or path.startswith('/Script/'):continue
        seen.add(path)
        if not path.startswith(('/Game/Mattekar/','/Engine/')) or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Invalid membrane dependency: '+path)
        pending.extend(str(p) for p in registry.get_dependencies(path,options))
    print('MEMBRANE_SAVED_CLOSURE',len(seen),'packages')
    return sorted(seen)


if __name__=='__main__':build()
