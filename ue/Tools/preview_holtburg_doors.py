"""Transient material audition on loaded Holtburg doors; retains mesh and animation.
Pass an authored HLSL path or restore. Restore before presentation-mode changes.
"""
from pathlib import Path
import sys
import runpy
import unreal
from material_graph_edit import clear_expressions


def valid(obj):
    try:
        return unreal.SystemLibrary.is_valid(obj)
    except (TypeError,ReferenceError):
        return False


def restore():
    state=getattr(unreal,'_door_study',None)
    if not state: return
    unreal.unregister_slate_post_tick_callback(state['tick'])
    for component,materials in state['originals']:
        if valid(component):
            for i,material in enumerate(materials): component.set_material(i,material)
    for component in state.get('hardware',{}).values():
        if valid(component): component.get_owner().destroy_actor()
    unreal._door_study=None


def material(code,asset_path=None):
    m=((unreal.load_asset(asset_path) or unreal.AssetToolsHelpers.get_asset_tools().create_asset(
        asset_path.rsplit('/',1)[1],asset_path.rsplit('/',1)[0],unreal.Material,unreal.MaterialFactoryNew())
        ) if asset_path else unreal.new_object(unreal.Material))
    if asset_path: clear_expressions(m)
    # The imported door uses two-sided rendering, including its outer faces.
    m.set_editor_property('two_sided',True)
    m.set_editor_property('used_with_skeletal_mesh',True)
    m.set_editor_property('used_with_instanced_static_meshes',True)
    m.set_editor_property('tangent_space_normal',False)
    mel=unreal.MaterialEditingLibrary
    custom=mel.create_material_expression(m,unreal.MaterialExpressionCustom)
    custom.set_editor_property('code',code)
    custom.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings={'World':(unreal.MaterialExpressionWorldPosition,''),'Normal':(unreal.MaterialExpressionVertexNormalWS,'')}
    parameters=['DoorOrigin','DoorX','DoorY','DoorZ']
    inputs=[]
    for name in list(bindings)+parameters:
        item=unreal.CustomInput();item.set_editor_property('input_name',name);inputs.append(item)
    custom.set_editor_property('inputs',inputs)
    outputs=[]
    for name,size in [('NormalOut',3),('Roughness',1),('Metallic',1)]:
        item=unreal.CustomOutput();item.set_editor_property('output_name',name)
        item.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3 if size==3 else unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        outputs.append(item)
    custom.set_editor_property('additional_outputs',outputs)
    for name,(cls,output) in bindings.items():
        node=mel.create_material_expression(m,cls)
        mel.connect_material_expressions(node,output,custom,name)
    for name in parameters:
        node=mel.create_material_expression(m,unreal.MaterialExpressionVectorParameter)
        node.set_editor_property('parameter_name',name)
        mel.connect_material_expressions(node,'',custom,name)
    for output,prop in [('',unreal.MaterialProperty.MP_BASE_COLOR),('NormalOut',unreal.MaterialProperty.MP_NORMAL),
        ('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),('Metallic',unreal.MaterialProperty.MP_METALLIC)]:
        mel.connect_material_property(custom,output,prop)
    if asset_path:
        import surface_weather_graph as swg
        rough = mel.create_material_expression(m, unreal.MaterialExpressionReroute)
        mel.connect_material_expressions(custom, 'Roughness', rough, '')
        root = '/Game/Mattekar/RuntimeContent'
        swg.compose_wet_only(m, custom, '', root + '/MF_AcSurfaceWeather',
                            root + '/MPC_AcWorld', root + '/T_AcCoverageDefault',
                            dry_roughness_source=rough)
        # The door shader supplies a world-space normal; the shared weather normal is tangent-space.
        mel.connect_material_property(custom, 'NormalOut', unreal.MaterialProperty.MP_NORMAL)
    mel.recompile_material(m)
    return m


def preview(path):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world: raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    actors=unreal.GameplayStatics.get_all_actors_of_class(world,unreal.SkeletalMeshActor)
    def local(a):
        p=a.get_actor_location()
        return p.x+origin.x-3244800,-p.y-origin.y-3456000
    anchor=next(a for a in actors if abs(local(a)[0]-13256)<3 and abs(local(a)[1]-1711.5)<3)
    mesh=anchor.get_component_by_class(unreal.SkeletalMeshComponent).skeletal_mesh_asset
    m=material(Path(path).read_text())
    data=runpy.run_path(str(Path(path).with_name('hardware.py')))['build']()
    hardware_mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],[unreal.Vector2D(*v) for v in data['uvs']],m, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not hardware_mesh: raise RuntimeError('Could not build door hardware')
    mesh_path=mesh.get_path_name()
    originals=[]
    seen=set()
    instances={}
    hardware={}
    elapsed=[1.0]
    def tick(_delta):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore();return
        elapsed[0]+=_delta
        if elapsed[0]>=.5:
            elapsed[0]=0
            current_origin=unreal.GameplayStatics.get_world_origin_location(world)
            for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.SkeletalMeshActor):
                p=actor.get_actor_location()
                x,y=p.x+current_origin.x-3244800,-p.y-current_origin.y-3456000
                c=actor.get_component_by_class(unreal.SkeletalMeshComponent)
                if not c or not c.skeletal_mesh_asset: continue
                key=c.get_path_name()
                if 0<x<19200 and 0<y<19200 and c.skeletal_mesh_asset.get_path_name()==mesh_path and key not in seen:
                    originals.append((c,[c.get_material(i) for i in range(c.get_num_materials())]))
                    seen.add(key)
                    instances[key]=unreal.MaterialLibrary.create_dynamic_material_instance(world,m)
                    h=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,hardware_mesh,[c.get_socket_transform('Part00',unreal.RelativeTransformSpace.RTS_WORLD)])
                    h.get_owner().tags=['HoltburgDoorHardwareAudition']
                    h.set_material(0,instances[key])
                    hardware[key]=h
        for c,materials in originals:
            if valid(c):
                mid=instances[c.get_path_name()]
                t=c.get_socket_transform('Part00',unreal.RelativeTransformSpace.RTS_WORLD)
                hardware[c.get_path_name()].update_instance_transform(0,t,True,True,True)
                vectors={'DoorOrigin':t.translation,'DoorX':unreal.MathLibrary.transform_direction(t,unreal.Vector(1,0,0)),
                    'DoorY':unreal.MathLibrary.transform_direction(t,unreal.Vector(0,1,0)),'DoorZ':unreal.MathLibrary.transform_direction(t,unreal.Vector(0,0,1))}
                for name,v in vectors.items(): mid.set_vector_parameter_value(name,unreal.LinearColor(v.x,v.y,v.z,0))
                for i in range(len(materials)):
                    if c.get_material(i)!=mid: c.set_material(i,mid)
        # Streamed-out doors must not leave unattached iron behind.
        live_keys={c.get_path_name() for c,_ in originals if valid(c)}
        for key,h in list(hardware.items()):
            if key not in live_keys:
                if valid(h): h.get_owner().destroy_actor()
                del hardware[key]
    unreal._door_study=dict(material=m,originals=originals,hardware=hardware,tick=unreal.register_slate_post_tick_callback(tick))
    tick(0)
    print('DOOR_STUDY',len(originals))


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
