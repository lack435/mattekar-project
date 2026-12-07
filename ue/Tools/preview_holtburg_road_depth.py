"""Small editor-only geometric road audition. Run outside PIE to prepare, in PIE to show.

Generated assets live under Developers, not the shipped biome catalog. The live
actor is transient and collisionless. Stop PIE to remove it; never save the level.
"""
from pathlib import Path
import sys
import unreal

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from tools.biome import production_v1 as production
from tools.biome.terrain_outcrops import terrain_sample
from holtburg_stone import FIELDSTONE
from holtburg_road_shape import ROAD_SHAPE

ASSETS = '/Game/Developers/HoltburgRoadDepth'
CENTER = (3253300, -3470400, 6600)
SIZE = (2000, 2400)
TAG = 'MattekarHoltburgRoadDepthPreview'
GRID_CM = 4
if 'arrival' in sys.argv:
    ASSETS = '/Game/Developers/HoltburgArrivalRoadDepth'
    CENTER = (3254700, -3460200, 9400)
    SIZE = (6400, 6400)
    TAG = 'MattekarHoltburgArrivalRoadDepthPreview'
    GRID_CM = 8


def terrain_material(world, origin):
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
        location = actor.get_actor_location()
        if abs(location.x+origin.x-0xA9*19200)>1 or abs(location.y+origin.y+0xB4*19200)>1:
            continue
        for component in actor.get_components_by_class(unreal.StaticMeshComponent):
            candidate = component.get_material(0)
            if isinstance(candidate,unreal.MaterialInstanceDynamic) and candidate.get_texture_parameter_value('ControlIdx'):
                return candidate
    raise RuntimeError('Holtburg source terrain has not streamed')


def material():
    mel = unreal.MaterialEditingLibrary
    # This generated Developers copy must follow every accepted terrain edit;
    # updating only WPO leaves stale color/normal stones beneath new geometry.
    path=ASSETS+'/M_RoadDepth'
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        if not unreal.EditorAssetLibrary.delete_asset(path):
            raise RuntimeError('Could not refresh generated road trial material')
    mat = unreal.EditorAssetLibrary.duplicate_asset(
        '/Game/Mattekar/RuntimeContent/M_AcTerrainSplat', path)
    if mat is None:
        raise RuntimeError('Could not duplicate the accepted terrain material')
    # Replace any terrain WPO with the bounded road-only trial displacement.
    old = mel.get_material_property_input_node(mat, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    if old:
        mel.delete_material_expression(mat, old)
    position = mel.create_material_expression(mat, unreal.MaterialExpressionWorldPosition)
    origin = mel.create_material_expression(mat, unreal.MaterialExpressionCollectionParameter)
    origin.set_editor_property('collection', unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWorld'))
    origin.set_editor_property('parameter_name', 'WorldOriginCm')
    strength = mel.create_material_expression(mat, unreal.MaterialExpressionScalarParameter)
    strength.set_editor_property('parameter_name', 'RoadDepthCm')
    strength.set_editor_property('default_value', 5.0)
    coverage_texture = next(e for e in unreal.ObjectIterator(unreal.MaterialExpressionTextureObjectParameter)
        if e.get_outer()==mat and str(e.get_editor_property('parameter_name'))=='ControlWt')
    controls=[]
    for name in ('ControlScale','ControlOffset','ControlTexel'):
        parameter=mel.create_material_expression(mat, unreal.MaterialExpressionVectorParameter)
        parameter.set_editor_property('parameter_name',name)
        controls.append(parameter)
    node = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
    node.set_editor_property('description', 'Holtburg geometric road depth trial')
    node.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for key in ('Position', 'Origin', 'Depth', 'RoadTex', 'ControlScale', 'ControlOffset', 'ControlTexel'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', key)
        inputs.append(entry)
    node.set_editor_property('inputs', inputs)
    node.set_editor_property('code', FIELDSTONE + r'''
float2 XY=Position.xy+Origin.xy;
float2 P=XY-float2(3253600,-3473000);
''' + ROAD_SHAPE + r'''
// Match the terrain material's four bilinear control taps, in world space.
float2 UV=XY*ControlScale.xy+ControlOffset.xy;
float2 Tap=ControlTexel.xy*.5;
float Coverage=(Texture2DSampleLevel(RoadTex,RoadTexSampler,saturate(UV+Tap),0).g
    +Texture2DSampleLevel(RoadTex,RoadTexSampler,saturate(UV-Tap),0).g
    +Texture2DSampleLevel(RoadTex,RoadTexSampler,saturate(UV+float2(Tap.x,-Tap.y)),0).g
    +Texture2DSampleLevel(RoadTex,RoadTexSampler,saturate(UV+float2(-Tap.x,Tap.y)),0).g)*.25;
float Road=smoothstep(.08,.65,Coverage);
// The apron lies outside the reviewed street section; never taper its interior.
float2 Edge=(PREVIEW_HALF_SIZE-abs(XY-PREVIEW_CENTER))/80;
float Feather=smoothstep(0,1,saturate(min(Edge.x,Edge.y)));
float Raised=smoothstep(.010,.055,D);
return float3(0,0,Depth*Raised*RoadHeight*Road*Feather-12*(1-Road));
'''.replace('PREVIEW_HALF_SIZE', 'float2(%s,%s)' % (SIZE[0]/2,SIZE[1]/2))
   .replace('PREVIEW_CENTER', 'float2(%s,%s)' % CENTER[:2]))
    for source, key in ((position,'Position'),(origin,'Origin'),(strength,'Depth')):
        mel.connect_material_expressions(source, '', node, key)
    mel.connect_material_expressions(coverage_texture, '', node, 'RoadTex')
    for parameter,name in zip(controls,('ControlScale','ControlOffset','ControlTexel')):
        mel.connect_material_expressions(parameter, '', node, name)
    mel.connect_material_property(node, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat)


def prepare():
    source = production.read_source(ROOT/'ue/Content/AcAssets/biome_production_source_v1.acbs')
    mesh = unreal.DynamicMesh()
    mesh.append_rectangle_xy(unreal.GeometryScriptPrimitiveOptions(), unreal.Transform(),
                             SIZE[0], SIZE[1], SIZE[0]//GRID_CM, SIZE[1]//GRID_CM)
    _, vertices, _ = mesh.get_all_vertex_positions(False)
    points = unreal.GeometryScript_List.convert_vector_list_to_array(vertices)
    for index, point in enumerate(points):
        x,y = CENTER[0]+point.x, CENTER[1]+point.y
        height, _ = terrain_sample(source.blocks,x,y)
        # Keep source height and normals continuous. The material owns road
        # coverage for both colour and relief; no second CPU raster threshold.
        mesh.set_vertex_position(index,unreal.Vector(point.x,point.y,height-CENTER[2]-.25),True)
    mesh.recompute_normals(unreal.GeometryScriptCalculateNormalsOptions())
    path = ASSETS+'/SM_RoadDepth'
    saved = unreal.load_asset(path)
    if saved:
        unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(mesh,saved,
            unreal.GeometryScriptCopyMeshToAssetOptions(),unreal.GeometryScriptMeshWriteLOD())
    else:
        saved,_ = unreal.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(
            mesh,path,unreal.GeometryScriptCreateNewStaticMeshAssetOptions())
    if saved is None:
        raise RuntimeError('Could not create road depth grid')
    unreal.EditorAssetLibrary.save_loaded_asset(saved)
    material()
    unreal.log('ROAD_DEPTH_PREPARED vertices=%d grid_cm=%d' % (len(points),GRID_CM))


def show(world):
    for actor in unreal.GameplayStatics.get_all_actors_with_tag(world,TAG):
        actor.destroy_actor()
    origin = unreal.GameplayStatics.get_world_origin_location(world)
    terrain = terrain_material(world,origin)
    transform = unreal.Transform(location=unreal.Vector(
        CENTER[0]-origin.x,CENTER[1]-origin.y,CENTER[2]-origin.z))
    component = unreal.AcHoltburgPreviewLibrary.create_grass_preview(
        world,unreal.load_asset(ASSETS+'/SM_RoadDepth'),[transform])
    component.get_owner().tags = [TAG]
    instance = component.create_dynamic_material_instance(0,unreal.load_asset(ASSETS+'/M_RoadDepth'))
    instance.copy_material_instance_parameters(terrain)
    instance.set_scalar_parameter_value('RoadDepthCm',5.0)
    component.set_editor_property('bounds_scale',1.2)
    component.set_editor_property('cast_shadow',True)
    assert component.get_collision_enabled() == unreal.CollisionEnabled.NO_COLLISION
    unreal.log('ROAD_DEPTH_VISIBLE collisionless=1 instances=%d' % component.get_instance_count())


if __name__ == '__main__':
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if world and len(sys.argv)>1 and sys.argv[1] == 'flat':
        for actor in unreal.GameplayStatics.get_all_actors_with_tag(world,TAG):
            actor.get_component_by_class(unreal.HierarchicalInstancedStaticMeshComponent).get_material(0).set_scalar_parameter_value('RoadDepthCm',0)
    elif world:
        show(world)
    else:
        prepare()
