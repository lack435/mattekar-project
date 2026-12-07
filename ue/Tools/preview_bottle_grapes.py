"""Reversible global static bottle/grape art study. Console: py <file> <exports>.

Use `restore` to remove it. Source placement and collision remain untouched.
Only replacement visuals above the round-table support plane settle onto it.
"""
import json
import math
from pathlib import Path
import sys
import time

import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_oak_furniture import placements, role_at, new_material
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem

STATE='_bottle_grape_audition'
ROLES={0x020000AB:'bottle',0x010005EF:'bottle',
       0x020000F3:'grapes',0x0100067B:'grapes'}
SLOTS={'bottle':{'surface_0x080001BB','surface_0x080001BC'},
       'grapes':{'surface_0x0800021C','surface_0x08000217'}}
ROUGHNESS={'glass':.2,'cork':.85,'twine':.9,'berry':.45,'stem':.83,'leaf':.78}


def custom(mel,mat,code,inputs):
    node=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    args=[]
    for name in inputs:
        inp=unreal.CustomInput();inp.set_editor_property('input_name',name);args.append(inp)
    node.set_editor_property('inputs',args)
    node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    node.set_editor_property('code',code)
    for name,value in inputs.items(): mel.connect_material_expressions(value,'',node,name)
    return node


def material(role, asset_path=None):
    mat=new_material(asset_path)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    vertex=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    grain=custom(mel,mat,
        'float2 p=UV*7; float2 i=floor(p),f=frac(p); f=f*f*(3-2*f); '
        'float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)), '
        'dot(i+float2(1,0),float2(127.1,311.7)), '
        'dot(i+float2(0,1),float2(127.1,311.7)), '
        'dot(i+1,float2(127.1,311.7))))*43758.5453); '
        'float n=lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y); return n.xxx;',{'UV':uv})
    code='return Colour.rgb*lerp(.88,1.06,Grain.x);'
    if role=='berry':
        code='return Colour.rgb*lerp(.8,1.05,Grain.x)+float3(.001,.0005,.003)*smoothstep(.3,.8,Grain.x);'
    elif role=='cork':
        code='return Colour.rgb*lerp(.48,1.12,Grain.x);'
    colour=custom(mel,mat,code,{'Colour':vertex,'Grain':grain})
    if not mel.connect_material_property(colour,'',unreal.MaterialProperty.MP_BASE_COLOR):
        raise RuntimeError('Could not connect prop vertex colour')
    # The user approved this opaque, dark green glass-like finish.
    rough=custom(mel,mat,'return saturate('+str(ROUGHNESS[role])+'+(Grain.x-.5)*.16).xxx;',{'Grain':grain})
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    for value,prop in ((.5 if role=='glass' else .28,unreal.MaterialProperty.MP_SPECULAR),):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value)
        mel.connect_material_property(node,'',prop)
    mel.recompile_material(mat)
    return mat


def restore():
    state=getattr(unreal,STATE,None)
    if not state: return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for source,clones,visible,collision,offset in state['pairs'].values():
        if valid(source): source.set_visibility(visible)
        for clone in clones:
            if valid(clone): clone.get_owner().destroy_actor()
    setattr(unreal,STATE,None)
    print('BOTTLE_GRAPE_RESTORED')


def settled_transform(source,offset):
    transform=source.get_world_transform()
    p=transform.translation
    transform.translation=unreal.Vector(p.x,p.y,p.z+offset)
    return transform


def support_offset(source,origin,tables,vertices):
    p=source.get_world_location()
    x,y,z=p.x+origin.x,p.y+origin.y,p.z+origin.z
    for table in tables:
        top=table[2]+92
        if (x-table[0])**2+(y-table[1])**2>60**2 or not 0<=z-top<=6:
            continue
        transform=source.get_world_transform()
        low=min(unreal.MathLibrary.transform_location(transform,unreal.Vector(*v)).z
                for v in vertices)+origin.z
        offset=top-low
        if abs(offset)<=6:
            return offset
    return 0


def load_meshes(directory):
    mats={role:material(role) for role in ROUGHNESS}
    meshes,vertices={},{}
    for role in ('bottle','grapes'):
        data=json.loads((directory/(role+'.json')).read_text(encoding='ascii'))
        if data['schema']!='mattekar.authored-prop.v1' or data['spdx_license']!='MIT':
            raise ValueError('Expected authored prop export')
        meshes[role],vertices[role]=[],[]
        for part,group in data['parts'].items():
            if any(not math.isfinite(x) for v in group['vertices'] for x in v):
                raise ValueError('Nonfinite vertex')
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in group['vertices']],group['triangles'],
                [unreal.LinearColor(*v) for v in group['colors']],
                [unreal.Vector2D(*v) for v in group['uvs']],mats[part], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh: raise RuntimeError('Could not build '+part)
            meshes[role].append(mesh)
            vertices[role].extend(group['vertices'])
    return mats,meshes,vertices


def preview(directory):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE first')
    directory=Path(directory).resolve()
    if 'reference' in (p.lower() for p in directory.parts):
        raise ValueError('Authored exports required')
    mats,meshes,vertices=load_meshes(directory)
    root=Path(unreal.Paths.project_content_dir())/'AcAssets'
    index=placements(root,ROLES)
    tables=[p for entries in placements(root,{0x020002FC:'table',0x01000176:'table'}).values()
            for p,_ in entries]
    state=dict(pairs={},materials=mats,meshes=meshes,last=0,tick=None,
               placement_count=sum(len(v) for v in index.values()))
    setattr(unreal,STATE,state)
    rendition=rendition_subsystem()

    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore();return
        if time.monotonic()-state['last']<2: return
        state['last']=time.monotonic()
        enabled=remastered(rendition)
        for key,(source,clones,visible,collision,offset) in list(state['pairs'].items()):
            if not valid(source):
                for clone in clones:
                    if valid(clone): clone.get_owner().destroy_actor()
                del state['pairs'][key]
                continue
            source.set_visibility(False if enabled else visible)
            for clone in clones:
                clone.set_visibility(enabled and visible)
                clone.update_instance_transform(0,settled_transform(source,offset),True,True,True)
        origin=unreal.GameplayStatics.get_world_origin_location(world)
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not source.static_mesh or source.get_path_name() in state['pairs']: continue
                slots={str(s) for s in source.get_material_slot_names()}
                if slots not in SLOTS.values(): continue
                p=source.get_world_location()
                role=role_at((p.x+origin.x,p.y+origin.y,p.z+origin.z),index)
                if role is None or slots!=SLOTS[role]: continue
                offset=support_offset(source,origin,tables,vertices[role])
                clones=[]
                for mesh in meshes[role]:
                    clone=unreal.AcHoltburgPreviewLibrary.create_grass_preview(
                        world,mesh,[settled_transform(source,offset)])
                    if not clone or clone.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                        raise RuntimeError('Prop preview must have no collision')
                    clone.get_owner().tags=['BottleGrapeAudition']
                    clones.append(clone)
                visible=source.is_visible()
                state['pairs'][source.get_path_name()]=(source,clones,visible,
                                                      source.get_collision_enabled(),offset)
                source.set_visibility(False if enabled else visible)
                for clone in clones: clone.set_visibility(enabled and visible)
                print('BOTTLE_GRAPE_BOUND',role,source.get_path_name(),'visual offset',round(offset,3))

    state['tick']=unreal.register_slate_post_tick_callback(tick)
    tick(0)
    print('BOTTLE_GRAPE_READY',len(state['pairs']),'loaded;',state['placement_count'],
          'world-wide placements indexed; original collision retained')


if __name__=='__main__':
    if len(sys.argv)==2 and sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
