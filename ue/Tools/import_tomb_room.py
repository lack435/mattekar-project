"""Import the banked Tomb story room outside PIE.

build() rebuilds the complete public payload. For a resumed import call meshes(names)
with the remaining pieces, then save_kit(). No private source or player DAT is needed.
"""
from pathlib import Path
import hashlib
import json
import math
import sys

import unreal as u

sys.path.insert(0,str(Path(__file__).resolve().parent))
import dungeon_lod
import tomb_cleft_vault
import tomb_damp_finishes
from import_cottage_props import save
from import_drudge_citadel import levels, create
from material_graph_edit import require_no_play_session
from tomb_room_materials import ROOT,SOURCE,SHADERS,textures,master


def payload():
    record=json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.tomb-story.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid Tomb payload')
    for name,digest in record['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Tomb payload mismatch: '+name)
    return json.loads((SOURCE/'room.json').read_text(encoding='ascii'))


def require(name):
    asset=u.load_asset(name)
    if not asset:
        raise ValueError('Missing saved dependency: '+name)
    return asset


def instance(name,parent,scalars=None,vectors=None):
    library=u.MaterialEditingLibrary
    path=ROOT+'Finishes/MI_'+name
    mic=u.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path) else None
    if not mic:
        mic=u.AssetToolsHelpers.get_asset_tools().create_asset('MI_'+name,ROOT+'Finishes',
                          u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew())
    library.set_material_instance_parent(mic,parent)
    for key,value in (scalars or {}).items():
        library.set_material_instance_scalar_parameter_value(mic,key,value)
    for key,xyz in (vectors or {}).items():
        library.set_material_instance_vector_parameter_value(mic,key,u.LinearColor(*xyz,1))
    library.update_material_instance(mic)
    return save(mic)


STONE_INSTANCES = {'DampStone': {'UpperCourse':1}, 'RiverStone': {'RiverStone':1},
                   'RiverDampStone': {'RiverStone':1,'UpperCourse':1}}


def materials(room):
    plates=textures()
    tomb_cleft_vault.build(story_arch=True)
    for name in SHADERS:
        master(name,plates,room)
    for name,scalars in STONE_INSTANCES.items():
        instance(name,require(ROOT+'M_Stone'),scalars)
    import tomb_shared_paving
    tomb_shared_paving.build()
    import tomb_wall_joints
    tomb_wall_joints.build()


def meshes(names,room=None):
    require_no_play_session('Save Tomb room meshes')
    room=room or payload()
    for name in names:
        path=ROOT+'Meshes/SM_'+name
        finish=room['materials'][name]
        mat=require(ROOT+('Finishes/MI_'+finish if finish in STONE_INSTANCES else 'M_'+finish))
        save_mesh(name,SOURCE/'Meshes',mat,path)


def save_mesh(name,folder,mat,path):
    editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    if u.EditorAssetLibrary.does_asset_exist(path):
        require(path)
    data,=levels(name,folder)
    mesh=create(data,mat,path)
    # Preserve the original wedge normals and selectors through the first level.
    settings=editor.get_lod_build_settings(mesh,0)
    settings.use_full_precision_u_vs=True
    settings.use_mikk_t_space=False
    settings.recompute_normals=False
    settings.recompute_tangents=False
    editor.set_lod_build_settings(mesh,0,settings)
    mesh.set_editor_property('generate_mesh_distance_field',False)
    mesh.set_editor_property('has_navigation_data',False)
    options=u.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size=False
    options.reduction_settings=[u.StaticMeshReductionSettings(percent_triangles=f,screen_size=s)
                                for f,s in [(1,1),(.32,.25),(.08,.1),(.02,.035)]]
    if editor.set_lods(mesh,options)!=4:
        raise ValueError('Could not reduce '+name)
    dungeon_lod.apply(mesh)
    save(mesh)
    u.log('TOMB_MESH_SAVED '+name+' '+str([mesh.get_num_triangles(i) for i in range(4)]))


def seep_finishes(key,row,lining,water):
    site=row['seep']
    angle=math.radians(row['yaw'])
    axes=[round(math.cos(angle)),round(math.sin(angle)),0]
    floor=instance('SeepPaving_'+key,lining,{'Kind':4,'Raised':0},
                   {'Anchor':row['anchor'],'Axes':axes,'Landing':site['landing']})
    film=instance('Seep_'+key,water,vectors={'Hit':site['hit']})
    return floor,film


def save_kit(room=None):
    require_no_play_session('Save Tomb room bindings')
    room=room or payload()
    tools=u.AssetToolsHelpers.get_asset_tools()
    path=ROOT+'DA_TombRoom'
    asset=u.load_asset(path) if u.EditorAssetLibrary.does_asset_exist(path) else None
    if not asset:
        factory=u.DataAssetFactory()
        factory.set_editor_property('data_asset_class',u.AcTombRoomKit)
        asset=tools.create_asset('DA_TombRoom',ROOT.rstrip('/'),u.AcTombRoomKit,factory)
    hidden=require('/Game/Mattekar/Rendition/WorldArt/Dungeons/EarthTunnel/M_NativeHidden')
    lining=require(ROOT+'M_Lining')
    paving=require(ROOT+'M_Paving')
    ceiling=require(ROOT+'M_Ceiling')
    meshes_by_name={name:require(ROOT+'Meshes/SM_'+name) for name in room['materials']}
    # The visible west-aisle torch illuminates the fixed water strike in room space.
    lamp=(-46,500,286)
    strength=240*max(0,1-math.dist(lamp,room['hit'])**2/850**2)**4.8
    seep=instance('LitSeep',require(ROOT+'M_Seep'),vectors={'LampPosition':lamp,
                          'IncidentLight':[strength*c for c in (1,.74,.50)]})
    cells={}
    variants={}
    cache={}
    wet_finishes = tomb_damp_finishes.definitions()['story_pieces']
    for key,row in {**room['cells'], **room.get('local_variants', {})}.items():
        wet_floor,water=seep_finishes(key,row,lining,require(ROOT+'M_Seep')) if 'seep' in row else (None,seep)
        anchor=row['anchor']
        a=math.radians(row['yaw'])
        axes=[round(math.cos(a)),round(math.sin(a)),0]
        def wall(kind,raised):
            idx=(*anchor,row['yaw'],kind,raised)
            if idx not in cache:
                name='Surface_'+'_'.join(map(str,idx))
                cache[idx]=instance(name,lining,{'Kind':kind,'Raised':raised},{'Anchor':anchor,'Axes':axes})
            return cache[idx]
        fit=u.AcTombCell()
        if 'finish_slots' in row:
            roles = row['finish_slots']
        else:
            fit.set_editor_property('shape',row['shape'])
            fit.set_editor_property('surfaces',row['surfaces'])
            roles=[row['roles'].get(str(s),0) for s in row['surfaces']]
        fit.set_editor_property('finishes',[hidden if k in (4,5) else wall(k,0) if k in (1,2,3) else None
                                            for k in roles])
        fit.set_editor_property('entry_chandelier',row['entry_ring'])
        mounts=[]
        for torch in row['torches']:
            x,y=torch['wall_cm']
            nx,ny=torch['inward']
            mounts.append(u.Transform(u.Vector(x+18*nx,y+18*ny,228),u.Rotator(yaw=math.degrees(math.atan2(ny,nx))-90)))
        fit.set_editor_property('torch_mounts',mounts)
        pieces=[]
        for mesh_name,frame in row['parts']:
            mesh=meshes_by_name[mesh_name]
            mat=mesh.get_material(0)
            if frame=='ceiling':
                mat=instance('Ceiling_'+row.get('ceiling_finish',key),ceiling,vectors={'Bay':anchor})
            elif frame.startswith('wall'):
                mat=wall(int(frame[-1]),1)
            elif room['materials'][mesh_name]=='Paving':
                landing=row.get('seep',{}).get('landing',room['landing']) if frame=='floor4' else room['landing']
                idx=(*anchor,row['yaw'],*landing)
                if idx not in cache:
                    cache[idx]=instance('Paving_'+key,paving,vectors={'Anchor':anchor,'Axes':axes,'Landing':landing})
                mat=cache[idx]
            elif frame.startswith('floor'):
                mat=wet_floor if wet_floor and frame=='floor4' else wall(int(frame[-1]),0)
            elif room['materials'][mesh_name]=='Seep':
                mat=water
            if mesh_name in wet_finishes.get(key, {}):
                mat=tomb_damp_finishes.saved(wet_finishes[key][mesh_name])
            piece=u.AcTombPiece()
            piece.set_editor_property('mesh',mesh)
            continuation=room.get('continuations',{}).get(mesh_name)
            if continuation:
                piece.set_editor_property('corner_continuation',meshes_by_name[continuation])
            piece.set_editor_property('finish',mat)
            piece.set_editor_property('room_frame',frame=='room')
            pieces.append(piece)
        fit.set_editor_property('pieces',pieces)
        if 'finish_slots' in row:
            variants[int.from_bytes(bytes.fromhex(key), 'big', signed=True)] = fit
        else:
            cells[int(key)]=fit
    asset.set_editor_property('cells',cells)
    asset.set_editor_property('local_variants',variants)
    asset.set_editor_property('hidden',hidden)
    import tomb_fitted_interiors
    tomb_fitted_interiors.apply(asset,('cells','local_variants','story_details'))
    save(asset)
    u.log('TOMB_ROOM_READY '+str(len(cells))+' shells')


def build():
    require_no_play_session('Import the Tomb room')
    room=payload()
    tomb_damp_finishes.save_instances()
    materials(room)
    meshes(room['materials'],room)
    import tomb_fitted_interiors
    tomb_fitted_interiors.build()
    save_kit(room)
    import tomb_wall_borders
    tomb_wall_borders.build(kit_names=('DA_TombRoom',))
