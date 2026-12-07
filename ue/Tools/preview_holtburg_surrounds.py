"""Audition authored shallow surrounds on source-measured Holtburg facades.

Pass an authored generator path or restore. Collision and openings stay source
owned. This bounded placement study is not a runtime integration or asset save.
"""
from pathlib import Path
import runpy
import math
import sys
import unreal


def valid(obj):
    try: return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError): return False


def restore():
    state=getattr(unreal,'_holtburg_surrounds',None)
    if not state: return
    if state['tick'] is not None: unreal.unregister_slate_post_tick_callback(state['tick'])
    for actor in state['actors']:
        if valid(actor): actor.destroy_actor()
    unreal._holtburg_surrounds=None


def material(path):
    mat=unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    mel=unreal.MaterialEditingLibrary
    color=mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor)
    uv=mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate)
    node=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    node.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs=[]
    for name in ('Tint','Kind','UV'):
        entry=unreal.CustomInput(); entry.set_editor_property('input_name',name); inputs.append(entry)
    node.set_editor_property('inputs',inputs)
    node.set_editor_property('code',Path(path).with_name('surround_detail.hlsl').read_text(encoding='ascii'))
    for source,pin,name in ((color,'','Tint'),(color,'A','Kind'),(uv,'','UV')):
        if not mel.connect_material_expressions(source,pin,node,name):
            raise RuntimeError('Missing surround material input: '+name)
    mel.connect_material_property(node,'',unreal.MaterialProperty.MP_BASE_COLOR)
    normal_path=Path(path).with_name('surround_normal.hlsl')
    if normal_path.exists():
        normal=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
        normal.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        entries=[]
        for name in ('Kind','UV'):
            entry=unreal.CustomInput(); entry.set_editor_property('input_name',name); entries.append(entry)
        normal.set_editor_property('inputs',entries)
        helper=node.get_editor_property('code').split('Surface s;',1)[0]
        normal.set_editor_property('code',helper+normal_path.read_text(encoding='ascii'))
        for source,pin,name in ((color,'A','Kind'),(uv,'','UV')):
            if not mel.connect_material_expressions(source,pin,normal,name):
                raise RuntimeError('Missing surround normal input: '+name)
        mel.connect_material_property(normal,'',unreal.MaterialProperty.MP_NORMAL)
    rough=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    rough.set_editor_property('r',.87)
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(mat)
    return mat


def preview(path):
    restore()
    w=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not w: raise RuntimeError('Start PIE first')
    o=unreal.GameplayStatics.get_world_origin_location(w)
    owners={}
    repeated=[]
    for actor in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for component in actor.get_components_by_class(unreal.ProceduralMeshComponent):
            if 'HoltburgBuildingDetail' not in str(component.component_tags): continue
            center,extent,radius=unreal.SystemLibrary.get_component_bounds(component)
            if abs(center.x+o.x-3255205.58)<5 and abs(center.y+o.y+3469580.01)<5:
                owners['cottage']=component
            if abs(center.x+o.x-3253184)<10 and abs(center.y+o.y+3469204)<10:
                owners['armorer']=component
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            if ('HoltburgBuildingShell' not in str(component.component_tags)
                and 'surface_0x080008F3' not in [str(n) for n in component.get_material_slot_names()]): continue
            center,extent,radius=unreal.SystemLibrary.get_component_bounds(component)
            if any(abs(center.x+o.x-x)<5 and abs(center.y+o.y-y)<5
                   for x,y in ((3247883.7,-3472002.15),(3252683.7,-3459802.15),(3258050,-3471400),(3250430,-3469420),(3260234,-3469185),(3258050,-3457150),(3255600,-3459562.5),(3260674.3,-3457002.6))):
                kind='turret' if abs(center.x+o.x-3250430)<5 else ('hall' if abs(center.x+o.x-3258050)<5 else 'repeated')
                if abs(center.x+o.x-3260234)<5: kind='east'
                if abs(center.x+o.x-3258050)<5 and center.y+o.y>-3460000: kind='upper'
                if abs(center.x+o.x-3255600)<5: kind='hill'
                if abs(center.x+o.x-3260674.3)<5: kind='tower'
                key=kind+str(len(repeated))
                owners[key]=component
                repeated.append((key,component))
    # Source shells are hidden while remastered detail is visible. Follow the
    # visible replacement, retaining the shell only for its placement transform.
    for actor in unreal.GameplayStatics.get_all_actors_of_class(w,unreal.Actor):
        for component in actor.get_components_by_class(unreal.ProceduralMeshComponent):
            if 'HoltburgBuildingDetail' not in str(component.component_tags): continue
            center,extent,radius=unreal.SystemLibrary.get_component_bounds(component)
            for key,source in repeated:
                source_center,_,_=unreal.SystemLibrary.get_component_bounds(source)
                if abs(center.x-source_center.x)<10 and abs(center.y-source_center.y)<10:
                    owners[key]=component
    if not owners: raise RuntimeError('Reference buildings are not loaded')
    build=runpy.run_path(str(Path(path).resolve()))['build']
    mat=material(path)
    state=dict(actors=[],tick=None,material=mat,meshes=[],owners=[])
    unreal._holtburg_surrounds=state
    try:
        # Rectangles measured from the source facade, not estimated from a picture.
        openings=[(3254905,6700,110,150,False),(3255535,6700,110,150,False),
                  (3255215,6600,150,250,True)]
        triangles=0
        groups=[]
        if 'cottage' in owners:
            groups.extend(('cottage',x,-3470115,z,build(width,height,door)) for x,z,width,height,door in openings)
        eaves=Path(path).with_name('eaves.py')
        if eaves.exists() and 'cottage' in owners:
            groups.append(('cottage',3255260,-3470130,6907,runpy.run_path(str(eaves))['build'](1220)))
        if 'armorer' in owners:
            groups.extend([
                ('armorer',3252759.3,-3469904.2,6682,build(144,168)),
                ('armorer',3252764.3,-3470054.2,7032,build(72,168)),
            ])
            if eaves.exists():
                groups.append(('armorer',3253799.3,-3470054.2,6875,
                    runpy.run_path(str(eaves))['build'](820,slope=.5,thatch=False)))
        # Shared source model: front and side doors, opposite side window.
        # Apply the source placement transform so rotated instances retain fit.
        for key,source in repeated:
            location=source.get_world_location()
            placements=(
                (0,530,0,190,250,True,180),
                (425,120,0,190,250,True,90),
                (-425,240,100,110,150,False,-90),
            )
            if key.startswith('hall'):
                placements=((0,600,0,300,250,True,180),(0,-600,0,300,250,True,0))
            if key.startswith('turret'):
                placements=(
                    (20,640,0,190,250,True,180),(468.4,145,0,190,250,True,90),
                    (-250,640,100,100,150,False,180),(-145,640,400,100,150,False,180),
                    (640,-350,100,100,150,False,90),(640,-150,100,100,150,False,90),
                    (640,-350,400,100,150,False,90),(640,-150,400,100,150,False,90),
                    (511.2,533.1,100,60,150,False,135.8),
                )
            if key.startswith('east'):
                placements=((-315,465,0,190,250,True,180),(315,-485,0,190,250,True,0),
                            (35,465,100,110,150,False,180),(-5,565,400,230,150,False,180))
            if key.startswith('upper'):
                placements=((-580,-635,0,190,250,True,90),(-205,560,0,190,250,True,180),
                            (90,560,100,100,150,False,180),(-890,-800,400,100,150,False,0),
                            (-890,800,85,420,150,False,180,60))
            if key.startswith('hill'):
                placements=((0,-1100,0,190,250,True,0),(0,1000,0,190,250,True,180))
            if key.startswith('tower'):
                placements=((650,860.9,0,260,285,True,180),(50,-330,100,300,190,False,0),(35,340,100,270,190,False,180),
                    (652.5,-173.79,135,235,255,False,0),
                    (654.205,-134.5,600,173.85,252,False,0),
                    (654.205,784.5,600,173.85,252,False,180),
                    (920,295.3,600,323.4,312,False,90))
            for placement in placements:
                x,y,z,width,height,door,yaw=placement[:7]
                data=build(width,height,door,archrise=placement[7] if len(placement)>7 else 0)
                if key.startswith('tower') and door:
                    # Follow the source tower's tapered wall at the entrance.
                    data['vertices']=[(vx,vy+vz*30/285,vz) for vx,vy,vz in data['vertices']]
                angle=math.radians(yaw); co,si=math.cos(angle),math.sin(angle)
                vertices=[]
                relief=2 if key.startswith('tower') else 14
                for vx,vy,vz in data['vertices']:
                    local=unreal.Vector(x+vx*co-(vy-relief)*si,y+vx*si+(vy-relief)*co,z+vz)
                    point=unreal.MathLibrary.transform_location(source.get_world_transform(),local)
                    vertices.append((point.x-location.x,point.y-location.y,point.z-location.z))
                data['vertices']=vertices
                groups.append((key,location.x+o.x,location.y+o.y,location.z+o.z,data))
        for building,x,y,z,data in groups:
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
                [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
                [unreal.LinearColor(*p) for p in data['colors']],
                [unreal.Vector2D(*p) for p in data['uvs']],mat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh: raise RuntimeError('Surround mesh build failed')
            state['meshes'].append(mesh)
            transform=unreal.Transform(location=unreal.Vector(x-o.x,y-o.y,z-o.z))
            component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(w,mesh,[transform])
            if not component: raise RuntimeError('Surround instance build failed')
            actor=component.get_owner()
            actor.tags=['HoltburgSurroundAudition']
            state['actors'].append(actor)
            state['owners'].append(owners[building])
            if component.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Surround must not add collision')
            triangles+=len(data['triangles'])//3
        def tick(_delta):
            if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=w:
                restore(); return
            for actor,owner in zip(state['actors'],state['owners']):
                if valid(actor): actor.set_actor_hidden_in_game(not valid(owner) or not owner.is_visible())
        state['tick']=unreal.register_slate_post_tick_callback(tick)
        print('HOLT_SURROUNDS',len(state['actors']),'groups',triangles,'triangles, NoCollision')
    except Exception:
        restore(); raise


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
