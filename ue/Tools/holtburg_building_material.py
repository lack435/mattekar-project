"""Texture-guided building relief; source pixels stay in the runtime DAT binding."""
import importlib
import os
import sys
import unreal
sys.path.insert(0, os.path.dirname(__file__))
from holtburg_authored import authored_shader
import surface_weather_graph as swg
from material_graph_edit import batch, clear_expressions, quiet
import holtburg_stone
import building_stone_optimization
# Both the direct editor script and the runtime-base importer must see edits to
# the shared layout in this persistent Python interpreter.
FIELDSTONE = importlib.reload(building_stone_optimization).prune_maintenance_neighbors(
    importlib.reload(holtburg_stone).FIELDSTONE)
swg = importlib.reload(swg)

ROOT = '/Game/Mattekar/RuntimeContent'
HEIGHT = FIELDSTONE + authored_shader('building_material-01')

def build():
    mel=unreal.MaterialEditingLibrary
    prop=unreal.MaterialProperty
    tools=unreal.AssetToolsHelpers.get_asset_tools()
    mat=unreal.load_asset(ROOT+'/M_AcHoltburgBuilding')
    if mat:
        clear_expressions(mat)
    else: mat=tools.create_asset('M_AcHoltburgBuilding',ROOT,unreal.Material,unreal.MaterialFactoryNew())
    # One batch: the graph compiles once, complete, when it ends (#2547).
    with batch(mat):
        def expr(cls): return mel.create_material_expression(mat,cls)
        def custom(code,bindings,kind=unreal.CustomMaterialOutputType.CMOT_FLOAT3):
            node=expr(unreal.MaterialExpressionCustom)
            node.set_editor_property('code',code)
            node.set_editor_property('output_type',kind)
            inputs=[]
            for name in bindings:
                entry=unreal.CustomInput(); entry.set_editor_property('input_name',name);inputs.append(entry)
            node.set_editor_property('inputs',inputs)
            for name,source in bindings.items():
                if not mel.connect_material_expressions(source,'',node,name): raise RuntimeError(name)
            return node
        texture=expr(unreal.MaterialExpressionTextureObjectParameter)
        texture.set_editor_property('parameter_name','BaseColor')
        texture.set_editor_property('texture',unreal.load_asset('/Engine/EngineResources/WhiteSquareTexture'))
        texcoord=expr(unreal.MaterialExpressionTextureCoordinate)
        flip=expr(unreal.MaterialExpressionScalarParameter)
        flip.set_editor_property('parameter_name','VFlip');flip.set_editor_property('default_value',1)
        uv=custom('return float2(UV.x,lerp(UV.y,1-UV.y,Flip));',{'UV':texcoord,'Flip':flip},unreal.CustomMaterialOutputType.CMOT_FLOAT2)
        role=expr(unreal.MaterialExpressionScalarParameter)
        role.set_editor_property('parameter_name','BuildingRole');role.set_editor_property('default_value',1)
        geometric=expr(unreal.MaterialExpressionScalarParameter)
        geometric.set_editor_property('parameter_name','GeometricFraming')
        geometric.set_editor_property('default_value',0)
        cladding=expr(unreal.MaterialExpressionScalarParameter)
        cladding.set_editor_property('parameter_name','PlankCladding')
        cladding.set_editor_property('default_value',0)
        repeat=expr(unreal.MaterialExpressionVectorParameter)
        repeat.set_editor_property('parameter_name','SurfaceRepeat')
        repeat.set_editor_property('default_value',unreal.LinearColor(4,4,0,0))
        trim=expr(unreal.MaterialExpressionScalarParameter)
        trim.set_editor_property('parameter_name','StoneTrim')
        trim.set_editor_property('default_value',0)
        position=expr(unreal.MaterialExpressionWorldPosition)
        object_position=expr(unreal.MaterialExpressionObjectPositionWS)
        object_bounds=expr(unreal.MaterialExpressionObjectBounds)
        inputs={'Tex':texture,'UV':uv,'Role':role,'Position':position,'Geometric':geometric,'Repeat':repeat,'Trim':trim,'Cladding':cladding,
                'ObjectCenter':object_position,'ObjectExtent':object_bounds}
        # Use the engine world sampler explicitly: a texture-object default can carry
        # unsuitable sampling into a custom expression despite the runtime texture filter.
        # Smooth texel interpolation retains the source layout without square steps.
        sampling=authored_shader('building_material-02')
        color=custom(HEIGHT+sampling+authored_shader('building_material-03'),inputs)
        rough=custom(HEIGHT+authored_shader('building_material-04'),inputs,unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        swg.compose_wet_only(mat,color,'',ROOT+'/MF_AcSurfaceWeather',ROOT+'/MPC_AcWorld',
                             ROOT+'/T_AcCoverageDefault',dry_roughness_source=rough)
        normal=custom(HEIGHT+sampling+authored_shader('building_material-05'),inputs)
        wet=mel.get_material_property_input_node(mat,prop.MP_NORMAL)
        combined=custom('return normalize(float3(A.xy+B.xy,A.z*B.z));',{'A':normal,'B':wet})
        # Same rule as the runtime masters (build_runtime_content_base.py): a WORLD-space normal
        # flipped toward the camera, not a TwoSidedSign multiply -- that multiply cancelled the
        # engine's own back-face flip and froze the shading normal to its authored side (#1425).
        to_world=expr(unreal.MaterialExpressionTransform)
        to_world.set_editor_property('transform_source_type',unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_TANGENT)
        to_world.set_editor_property('transform_type',unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        mel.connect_material_expressions(combined,'',to_world,'')
        facing=swg.visible_side_normal(mat,to_world,0,0)
        mel.connect_material_property(facing,'',prop.MP_NORMAL)
        quiet(mat, 'tangent_space_normal',False)
        height=custom(HEIGHT+authored_shader('building_material-06'),inputs,unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        vertex_normal=expr(unreal.MaterialExpressionVertexNormalWS)
        offset=custom('return N*H;',{'N':vertex_normal,'H':height})
        mel.connect_material_property(offset,'',prop.MP_WORLD_POSITION_OFFSET)
        # This material also shades DAT geometry, whose authored sides are explicit triangles.
        quiet(mat, 'two_sided',False)
        quiet(mat, 'shading_model',unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        quiet(mat, 'used_with_static_mesh',True)
    unreal.EditorAssetLibrary.save_asset(ROOT+'/M_AcHoltburgBuilding')
    print('HOLT_BUILDING_MATERIAL_READY')

if __name__ == '__main__': build()
