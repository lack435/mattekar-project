"""Save the complete accepted acid geyser from public original source inputs."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_shared_town_art import save_material
from material_graph_edit import require_no_play_session
import collision_lod
import dungeon_lod
import olthoi_acid_geyser_materials as finishes
import olthoi_acid_geyser_flow_material as flow

SOURCE=finishes.SOURCE
ROOT=finishes.ASSET_ROOT
ROLES=dict(floor_body='chitin',floor_plates='chitin',ceiling_body='chitin',ceiling_plates='chitin',cuff='cuff',liquid='liquid')

def payload():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.olthoi-acid-geyser.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid original geyser payload')
    for name,digest in record['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Geyser payload mismatch: '+name)
    data=json.loads((SOURCE/'geometry.mesh.json').read_text(encoding='ascii'))
    if set(data)!=set(ROLES) or any(len(levels)!=4 for levels in data.values()):
        raise ValueError('The geyser needs all six parts and four tiers')
    return record,data

def create(row,material,path):
    triangles=row['triangles']
    mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in row['vertices']],
        [v for i in range(0,len(triangles),3) for v in (triangles[i],triangles[i+2],triangles[i+1])],
        [unreal.LinearColor(*c) for c in row['colors']],
        [unreal.Vector2D(*uv) for uv in row['uvs']],material,path,projected_repeat_centimeters=60.)
    if not mesh:raise RuntimeError('Cannot create original geyser mesh '+path)
    return mesh

def build():
    require_no_play_session('Saving the accepted acid geyser')
    record,data=payload()
    materials={role:save_material(finishes.create(role),ROOT+'M_'+role) for role in ('chitin','liquid')}
    materials['cuff']=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/M_chitin')
    if not materials['cuff']:raise RuntimeError('Import the accepted acid well first')
    save_material(flow.create(),ROOT+'M_flow',two_sided=True)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,levels in data.items():
        mesh=create(levels[0],materials[ROLES[name]],ROOT+'SM_'+name)
        options=unreal.StaticMeshReductionOptions();options.auto_compute_lod_screen_size=False
        options.reduction_settings=[unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
        if editor.set_lods(mesh,options)!=1:raise RuntimeError('Cannot initialize geyser '+name)
        for level in range(1,4):
            scratch=create(levels[level],materials[ROLES[name]],ROOT+'SM_ImportLOD')
            if editor.set_lod_from_static_mesh(mesh,level,scratch,0,True)!=level:raise RuntimeError('Cannot import geyser tier')
            unreal.EditorAssetLibrary.delete_asset(ROOT+'SM_ImportLOD')
        mesh.set_editor_property('allow_cpu_access',True)
        mesh.set_editor_property('generate_mesh_distance_field',name!='liquid')
        for level in range(4):
            settings=editor.get_lod_build_settings(mesh,level)
            settings.use_full_precision_u_vs=True;settings.use_mikk_t_space=False
            settings.recompute_normals=False;settings.recompute_tangents=False
            if level==0:settings.max_lumen_mesh_cards=0 if name=='liquid' else 16
            editor.set_lod_build_settings(mesh,level,settings)
        if name=='liquid':
            mesh.set_editor_property('positive_bounds_extension',unreal.Vector(2,2,2))
            mesh.set_editor_property('negative_bounds_extension',unreal.Vector(2,2,2))
        collision_lod.apply(mesh)
        report=dungeon_lod.apply(mesh);save(mesh)
        counts=[mesh.get_num_triangles(level) for level in range(4)]
        if counts!=record['triangles'][name]:raise RuntimeError('Saved geyser topology changed: '+name)
        print('GEYSER_SAVED',name,counts,report)
    return verify()

def verify():
    registry=unreal.AssetRegistryHelpers.get_asset_registry()
    registry.scan_paths_synchronous([ROOT.rstrip('/')],force_rescan=True)
    pending=[ROOT+'M_flow',
        '/Game/Mattekar/RuntimeContent/Effects/WeaponElements/SM_AcWeaponAcidDrop',
        '/Game/Mattekar/RuntimeContent/Effects/WeaponElements/SM_AcWeaponAcidThread']
    for name,role in ROLES.items():
        path=ROOT+'SM_'+name;mesh=unreal.load_asset(path)
        expected=('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/M_chitin' if role=='cuff' else ROOT+'M_'+role)
        if not mesh or mesh.get_num_lods()!=4 or mesh.get_material(0)!=unreal.load_asset(expected):
            raise RuntimeError('Invalid saved geyser binding: '+path)
        if name!='liquid':
            problem=unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(mesh)
            if problem:raise RuntimeError(path+': '+problem)
        pending.append(path)
    options=unreal.AssetRegistryDependencyOptions(include_soft_package_references=True,include_hard_package_references=True)
    seen=set()
    while pending:
        path=pending.pop()
        if path in seen or path.startswith('/Script/'):continue
        seen.add(path)
        if not path.startswith(('/Game/Mattekar/','/Engine/')) or not unreal.EditorAssetLibrary.does_asset_exist(path):
            raise RuntimeError('Invalid geyser dependency: '+path)
        pending.extend(str(p) for p in (registry.get_dependencies(path,options) or []))
    print('GEYSER_SAVED_CLOSURE',len(seen),'public packages')
    return sorted(seen)

if __name__=='__main__':build()
