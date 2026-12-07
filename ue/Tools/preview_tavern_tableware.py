"""World-wide audition for six original tableware families.

Console: py <file> <authored export directory>, or py <file> restore/refresh/verify.
The source meshes and gameplay collision remain intact; only visibility changes.
"""
import json
import math
from pathlib import Path
import sys
import time
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from preview_oak_furniture import placements, role_at
from preview_bottle_grapes import custom, settled_transform
from preview_holtburg_pedestal import valid, remastered, rendition_subsystem

STATE='_tavern_tableware_audition'
TAG='TavernTablewareAudition'
ROLES={0x020000AA:'tall-bottle',0x010005E9:'tall-bottle',
       0x020000EA:'pitcher',0x0100060B:'pitcher',0x020000E9:'mug',0x0100065D:'mug',
       0x020000EC:'stew-bowl',0x0100066B:'stew-bowl',
       0x020000F0:'cheese-wheel',0x010006DF:'cheese-wheel',
       0x02000106:'candlestick',0x0100068E:'candlestick'}
SLOTS={'tall-bottle':{'surface_0x080001B8'},'pitcher':{'surface_0x080001BB'},
       'mug':{'surface_0x080001BF'},'stew-bowl':{'surface_0x08000226','surface_0x08000869'},
       'cheese-wheel':{'surface_0x0800051E','surface_0x0800051F'},
       'candlestick':{'surface_0x080001F4','surface_0x0800021D'}}
FINISH={'blueglass':(.16,0),'cork':(.86,0),'cord':(.88,0),'pewter':(.37,.88),
        'pottery':(.38,0),'broth':(.3,0),'vegetable':(.56,0),'bean':(.57,0),
        'herb':(.72,0),'rind':(.55,0),'cheese':(.73,0),'bronze':(.43,.82),
        'wax':(.8,0),'wick':(.98,0),'tankard-dark':(.43,.9),'tankard-tin':(.29,.94)}


def material(role):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    vertex=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    grain=custom(mel,mat,
        'float2 p=UV*.85; float2 i=floor(p),f=frac(p); f=f*f*(3-2*f); '
        'float4 h=frac(sin(float4(dot(i,float2(127.1,311.7)), '
        'dot(i+float2(1,0),float2(127.1,311.7)), '
        'dot(i+float2(0,1),float2(127.1,311.7)), '
        'dot(i+1,float2(127.1,311.7))))*43758.5453); '
        'float n=lerp(lerp(h.x,h.y,f.x),lerp(h.z,h.w,f.x),f.y); return n.xxx;',{'UV':uv})
    code='return Colour.rgb*lerp(.88,1.04,Grain.x);'
    if role in ('pewter','bronze','tankard-dark','tankard-tin'):
        code='return Colour.rgb*lerp(.72,1.06,Grain.x);'
    if role in ('tankard-dark','tankard-tin'):
        code='return Colour.rgb*lerp(.93,1.02,Grain.x);'
    if role=='cork':code='return Colour.rgb*lerp(.55,1.12,Grain.x);'
    if role=='blueglass':code='return Colour.rgb*float3(.28,.38,1.05)*lerp(.94,1.03,Grain.x);'
    if role=='rind':code='return Colour.rgb*float3(.65,.42,.45)*lerp(.86,1.04,Grain.x);'
    if role=='bean':code='return Colour.rgb*.65*lerp(.88,1.04,Grain.x);'
    if role=='pottery':code='return Colour.rgb*.65*lerp(.88,1.04,Grain.x);'
    color=custom(mel,mat,code,{'Colour':vertex,'Grain':grain})
    if role=='cheese':
        color=custom(mel,mat,
            'float2 p=UV*1.6,i=floor(p),f=frac(p)-.5; '
            'float h=frac(sin(dot(i,float2(17.1,91.7)))*43758.5453); '
            'float pore=(1-smoothstep(.1,.2,length(f)))*step(.73,h); '
            'return Colour*lerp(1,.73,pore);',{'Colour':color,'UV':uv})
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    roughness,metallic=FINISH[role]
    rough=custom(mel,mat,f'return saturate({roughness}+(Grain.x-.5)*.12).xxx;',{'Grain':grain})
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    for value,prop in ((metallic,unreal.MaterialProperty.MP_METALLIC),
                       (.3 if role=='blueglass' else .28,unreal.MaterialProperty.MP_SPECULAR)):
        node=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
        node.set_editor_property('r',value)
        mel.connect_material_property(node,'',prop)
    if role in ('pottery','pewter','bronze','rind','wax','cork','tankard-dark','tankard-tin'):
        amount=.014 if role in ('pewter','bronze','pottery') else .025
        if role in ('tankard-dark','tankard-tin'):amount=.005
        bump=custom(mel,mat,
            f'float2 p=UV*5; float2 fade=1-smoothstep(.2,.7,fwidth(p)); '
            f'return normalize(float3({amount}*sin(p*6.283185)*fade,1));',{'UV':uv})
        mel.connect_material_property(bump,'',unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(mat)
    return mat


def restore():
    state=getattr(unreal,STATE,None)
    if not state:return
    if state['tick'] is not None:unreal.unregister_slate_post_tick_callback(state['tick'])
    for pair in state['pairs'].values():
        if valid(pair['source']):pair['source'].set_visibility(pair['visible'])
        for c in pair['clones']:
            if valid(c):c.get_owner().destroy_actor()
    setattr(unreal,STATE,None)
    print('TABLEWARE_RESTORED')


def on_table(source,tables):
    position=source.get_world_location()
    for table in tables:
        transform=table.get_world_transform()
        local=unreal.MathLibrary.inverse_transform_location(transform,position)
        box=table.static_mesh.get_bounding_box()
        if not (box.min.x+2<local.x<box.max.x-2 and box.min.y+2<local.y<box.max.y-2):continue
        top=unreal.MathLibrary.transform_location(transform,unreal.Vector(local.x,local.y,box.max.z)).z
        if -.5<=position.z-top<=6:return top-position.z
    return 0


def load_meshes(directory,materials):
    """Build final materials into the fast meshes before they become live.

    Never call StaticMesh.set_material on these transient fast-built meshes:
    its editor PostEditChange path can discard their render data. For a new
    finish, change component overrides or recreate meshes with refresh_geometry.
    """
    meshes={}
    for role in dict.fromkeys(ROLES.values()):
        data=json.loads((directory/(role+'.json')).read_text(encoding='ascii'))
        if data['schema']!='mattekar.authored-prop.v1' or data['spdx_license']!='MIT':raise ValueError(role)
        meshes[role]=[]
        for part,g in data['parts'].items():
            if any(not math.isfinite(x) for v in g['vertices'] for x in v):raise ValueError('Nonfinite vertex')
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*v) for v in g['vertices']],g['triangles'],
                [unreal.LinearColor(*v) for v in g['colors']],
                [unreal.Vector2D(*v) for v in g['uvs']],materials[part], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh or mesh.get_num_triangles(0)!=len(g['triangles'])//3:
                actual=mesh.get_num_triangles(0) if mesh else 0
                raise RuntimeError(f'Missing render triangles: {role} {part}: {actual}/{len(g["triangles"])//3}')
            meshes[role].append(mesh)
    return meshes


def verify():
    """Check LOD counts/collision; a screenshot must also confirm GPU drawing.

    A mesh editor update can leave triangle counts intact but invalidate its
    drawing resources, so this metadata check alone does not prove visibility.
    """
    state=getattr(unreal,STATE,None)
    if not state:raise RuntimeError('Apply tableware preview first')
    expected={}
    for role in dict.fromkeys(ROLES.values()):
        data=json.loads((Path(state['source'])/(role+'.json')).read_text(encoding='ascii'))
        expected[role]=[len(g['triangles'])//3 for g in data['parts'].values()]
    total=0
    for pair in state['pairs'].values():
        if not valid(pair['source']):continue
        assert len(pair['clones'])==len(expected[pair['role']])
        for c,count in zip(pair['clones'],expected[pair['role']]):
            assert valid(c) and c.static_mesh.get_num_triangles(0)==count, pair['role']+' missing render data'
            assert c.get_collision_enabled()==unreal.CollisionEnabled.NO_COLLISION
            total+=count
    print('TABLEWARE_RENDER_VERIFIED',len(state['pairs']),'placements,',total,'LOD triangles; also inspect a screenshot')


def refresh_geometry():
    """Replace preview meshes while retaining placements, owners and materials."""
    state=getattr(unreal,STATE,None)
    if not state:raise RuntimeError('Apply tableware preview first')
    meshes=load_meshes(Path(state['source']),state['materials'])
    if any(len(pair['clones'])!=len(meshes[pair['role']]) for pair in state['pairs'].values()):
        raise RuntimeError('Part counts changed; reapply the preview directory instead of refreshing')
    for pair in state['pairs'].values():
        if not valid(pair['source']):continue
        for c,mesh in zip(pair['clones'],meshes[pair['role']]):
            c.set_static_mesh(mesh)
            c.set_material(0,mesh.get_material(0))
    state['meshes']=meshes
    verify()
    print('TABLEWARE_GEOMETRY_REFRESHED final materials built before placement')


def source_role(source,index,origin):
    """Default placement identity matcher; specialized studies can add a route."""
    pos=source.get_world_location()
    role=role_at((pos.x+origin.x,pos.y+origin.y,pos.z+origin.z),index)
    return role if role and set(map(str,source.get_material_slot_names()))==SLOTS[role] else None


def preview(directory):
    directory=Path(directory).resolve()
    if 'reference' in (p.lower() for p in directory.parts):raise ValueError('Authored exports required')
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE in the tavern first')
    # Match exact asset identities anywhere in the normal world placement exports.
    # The tavern is the review location, never a replacement boundary.
    index=placements(Path(unreal.Paths.project_content_dir())/'AcAssets',ROLES)
    previous=getattr(unreal,STATE,None)
    existing=previous['materials'] if previous else {}
    materials={role:existing[role] if role in existing else material(role) for role in FINISH}
    meshes=load_meshes(directory,materials)
    restore()
    state=dict(pairs={},meshes=meshes,materials=materials,tick=None,last_scan=0,restore=restore,
               source=str(directory),expected=sum(map(len,index.values())))
    setattr(unreal,STATE,state)
    rendition=rendition_subsystem()
    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore();return
        enabled=remastered(rendition)
        for key,pair in list(state['pairs'].items()):
            source=pair['source']
            if not valid(source):
                for c in pair['clones']:
                    if valid(c):c.get_owner().destroy_actor()
                del state['pairs'][key];continue
            source.set_visibility(False if enabled else pair['visible'])
            for c in pair['clones']:
                c.set_visibility(enabled and pair['visible'] and not source.get_owner().hidden)
        if time.monotonic()-state['last_scan']<1:return
        state['last_scan']=time.monotonic()
        origin=unreal.GameplayStatics.get_world_origin_location(world)
        components=[c for a in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor)
                    for c in a.get_components_by_class(unreal.StaticMeshComponent) if c.static_mesh]
        tables=[c for c in components if c.static_mesh.get_name() in
                ('SM_round_table_round_table','SM_rectangular_table_rectangular_table','SM_large_table_large_table')]
        for source in components:
            key=source.get_path_name()
            if key in state['pairs']:continue
            role=source_role(source,index,origin)
            if not role:continue
            offset=on_table(source,tables)
            pair=dict(source=source,clones=[],visible=source.is_visible(),collision=source.get_collision_enabled(),
                      role=role,offset=offset)
            state['pairs'][key]=pair
            for mesh in state['meshes'][role]:
                c=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[settled_transform(source,offset)])
                if not c:raise RuntimeError('Could not place '+role)
                c.get_owner().tags=[TAG]
                pair['clones'].append(c)
                c.get_owner().attach_to_actor(source.get_owner(),unreal.Name('None'),
                    unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,unreal.AttachmentRule.KEEP_WORLD,False)
                c.get_owner().set_actor_label('Tavern tableware - '+role)
                c.set_editor_property('cast_shadow',True)
                if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:raise RuntimeError('Collision')
                c.set_visibility(enabled and pair['visible'])
            source.set_visibility(False if enabled else pair['visible'])
            print('TABLEWARE_BOUND',role,source.get_owner().get_name(),'settled',round(offset,2))
    try:
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        tick(0)
        verify()
        print('TABLEWARE_READY',len(state['pairs']),'loaded;',state['expected'],
              'placements indexed world-wide; NoCollision')
    except Exception:restore();raise


if __name__=='__main__':
    if sys.argv[1:]==['restore']:restore()
    elif sys.argv[1:]==['refresh']:refresh_geometry()
    elif sys.argv[1:]==['verify']:verify()
    else:preview(sys.argv[1])
