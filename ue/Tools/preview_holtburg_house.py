"""Load an authored house mesh for an unsaved, collision-free PIE audition.

Run in the editor Python console with the generated JSON path as the first arg.
This does not alter the retail shell or its collision. No retail mesh data is read.
"""
import json
import sys
import unreal
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import clear_expressions


def restore():
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    original=getattr(unreal,'_authored_house_original_camera',None)
    if world and original and unreal.SystemLibrary.is_valid(original):
        unreal.GameplayStatics.get_player_controller(world,0).set_view_target_with_blend(original,0)
    for actor in getattr(unreal,'_authored_house_actors',[]):
        if unreal.SystemLibrary.is_valid(actor): actor.destroy_actor()
    camera=getattr(unreal,'_authored_house_camera',None)
    if camera and unreal.SystemLibrary.is_valid(camera): camera.destroy_actor()
    unreal._authored_house_actors=[]
    unreal._authored_house_camera=None


def study_material(code, path='/Game/Developers/HoltburgInspection/M_AuthoredHouseStudy'):
    mat=unreal.load_asset(path)
    if not mat:
        directory,name=path.rsplit('/',1)
        mat=unreal.AssetToolsHelpers.get_asset_tools().create_asset(name,
            directory,unreal.Material,unreal.MaterialFactoryNew())
    mel=unreal.MaterialEditingLibrary
    clear_expressions(mat)
    mat.set_editor_property('two_sided',True)
    mat.set_editor_property('used_with_instanced_static_meshes',True)
    color=mel.create_material_expression(mat,unreal.MaterialExpressionCustom)
    color.set_editor_property('code',code)
    color.set_editor_property('output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    bindings={
        'Position':mel.create_material_expression(mat,unreal.MaterialExpressionWorldPosition),
        'UV':mel.create_material_expression(mat,unreal.MaterialExpressionTextureCoordinate),
        'Tint':mel.create_material_expression(mat,unreal.MaterialExpressionVertexColor),
        'Role':mel.create_material_expression(mat,unreal.MaterialExpressionScalarParameter)}
    bindings['Role'].set_editor_property('parameter_name','BuildingRole')
    inputs=[]
    for name in bindings:
        entry=unreal.CustomInput(); entry.set_editor_property('input_name',name); inputs.append(entry)
    color.set_editor_property('inputs',inputs)
    for name,node in bindings.items(): mel.connect_material_expressions(node,'',color,name)
    mel.connect_material_property(color,'',unreal.MaterialProperty.MP_BASE_COLOR)
    rough=mel.create_material_expression(mat,unreal.MaterialExpressionConstant)
    rough.set_editor_property('r',.9)
    mel.connect_material_property(rough,'',unreal.MaterialProperty.MP_ROUGHNESS)
    mel.recompile_material(mat)
    return mat


def preview(path):
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE before auditioning the house')
    for actor in getattr(unreal,'_authored_house_actors',[]):
        if unreal.SystemLibrary.is_valid(actor): actor.destroy_actor()
    unreal._authored_house_actors=[]
    payload=json.loads(open(path,encoding='ascii').read())
    master=study_material(payload['surface_code'])
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    location=unreal.Vector(3253206-origin.x+3400,-3469157-origin.y-4000,8800)
    transform=unreal.Transform(location=location,rotation=unreal.Rotator(pitch=0,yaw=90,roll=0))
    roles={'plaster':1,'stone':2,'wood':4,'roof':5}
    for name,part in payload['parts'].items():
        material=unreal.MaterialLibrary.create_dynamic_material_instance(world,master)
        material.set_scalar_parameter_value('BuildingRole',roles[name])
        material.set_scalar_parameter_value('GeometricFraming',2)
        material.set_scalar_parameter_value('VFlip',0)
        material.set_vector_parameter_value('SurfaceRepeat',unreal.LinearColor(1,1,0,0))
        indices=part['triangles']
        for start in range(0,len(indices),18000):
            chunk=indices[start:start+18000]
            vertices=[unreal.Vector(*part['vertices'][i]) for i in chunk]
            uvs=[unreal.Vector2D(*part['uvs'][i]) for i in chunk]
            mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(vertices,list(range(len(chunk))),
                [unreal.LinearColor(*part['colors'][i]) for i in chunk],uvs,material, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
            if not mesh: raise RuntimeError('Failed to build '+name)
            component=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,mesh,[transform])
            if not component: raise RuntimeError('Failed to spawn '+name)
            component.set_material(0,material)
            actor=component.get_owner()
            actor.set_editor_property('tags',[unreal.Name('AuthoredHouseAudition')])
            component.set_editor_property('cast_shadow_as_two_sided',True)
            unreal._authored_house_actors.append(actor)
    pc=unreal.GameplayStatics.get_player_controller(world,0)
    previous=getattr(unreal,'_authored_house_camera',None)
    if not previous or not unreal.SystemLibrary.is_valid(previous):
        unreal._authored_house_original_camera=pc.get_view_target()
    else:
        previous.destroy_actor()
    camera=unreal.AcHoltburgPreviewLibrary.create_closeup_camera(world,unreal.Transform())
    unreal._authored_house_camera=camera
    center=location+unreal.Vector(0,0,450)
    position=center+unreal.Vector(1800,-2100,900)
    camera.set_actor_location(position,False,False)
    camera.set_actor_rotation(unreal.MathLibrary.find_look_at_rotation(position,center),False)
    camera.get_component_by_class(unreal.CameraComponent).set_field_of_view(65)
    pc.set_view_target_with_blend(camera,0)
    print('AUTHORED_HOUSE_PREVIEW',len(unreal._authored_house_actors),'parts')


if __name__=='__main__':
    if sys.argv[1]=='restore': restore()
    else: preview(sys.argv[1])
