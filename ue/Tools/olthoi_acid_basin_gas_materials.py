"""Saved diffusing gas, driven by native activation and the reduced-motion fixture clock."""
from pathlib import Path
import sys
import unreal

HERE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin'
sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Tools'))
from material_graph_edit import batch,quiet,surface_node,mesh_position,require_no_play_session
from material_weather_intent import exempt

# Live trims: preview.py's tune() sets these in PIE. GasFall and GasSpread are cm/s.
TRIMS=dict(GasDensity=22.,GasLuminance=9.,GasCut=.26,GasSoft=.30,GasFall=14.,GasSpread=5.,SpillCut=.47,SpillDensity=.45,RibDensity=.9,RibFill=.12,HazeTop=.12)


def create():
    require_no_play_session('Prepare the gas study')
    editing=unreal.MaterialEditingLibrary;material=unreal.new_object(unreal.Material)
    with batch(material) as build:
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'blend_mode',unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material,'two_sided',True)
        def node(kind):return editing.create_material_expression(material,kind)
        fields=node(unreal.MaterialExpressionVertexColor)
        clock=node(unreal.MaterialExpressionScalarParameter)
        quiet(clock,'parameter_name','BasinTime');quiet(clock,'default_value',0.)
        bindings={'P':mesh_position(material,node(unreal.MaterialExpressionWorldPosition)),
                  'UV':node(unreal.MaterialExpressionTextureCoordinate),'Fields':fields,'Time':clock}
        for name,default in TRIMS.items():
            parameter=node(unreal.MaterialExpressionScalarParameter);quiet(parameter,'parameter_name',name);quiet(parameter,'default_value',default)
            bindings[name]=parameter
        nodes=surface_node(material,(HERE/'gas.hlsl').read_text(encoding='ascii'),bindings,(('Emissive',3),('Opacity',1)))
        # A spill sheet seen edge-on is a hard line; let it vanish. Floor layers lie flat and
        # are always seen at a slant, so they are left alone.
        facing=node(unreal.MaterialExpressionCustom);inputs=[]
        for name in ('N','V','Kind'):
            item=unreal.CustomInput();item.set_editor_property('input_name',name);inputs.append(item)
        quiet(facing,'inputs',inputs);quiet(facing,'output_type',unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        quiet(facing,'code','return lerp(smoothstep(.12,.55,abs(dot(normalize(N),normalize(V)))),1.,step(.5,Kind));')
        # Soft where the gas meets the floor, roots and body, instead of a cut line.
        near=node(unreal.MaterialExpressionDepthFade);quiet(near,'fade_distance_default',14.);quiet(near,'opacity_default',1.)
        seen=node(unreal.MaterialExpressionMultiply);soft=node(unreal.MaterialExpressionMultiply)
        if not (editing.connect_material_expressions(node(unreal.MaterialExpressionVertexNormalWS),'',facing,'N') and
                editing.connect_material_expressions(node(unreal.MaterialExpressionCameraVectorWS),'',facing,'V') and
                editing.connect_material_expressions(fields,'R',facing,'Kind') and
                editing.connect_material_expressions(nodes['Opacity'],'',seen,'A') and
                editing.connect_material_expressions(facing,'',seen,'B') and
                editing.connect_material_expressions(seen,'',soft,'A') and
                editing.connect_material_expressions(near,'',soft,'B')):
            raise RuntimeError('Cannot bind the gas fades')
        emission=node(unreal.MaterialExpressionScalarParameter)
        quiet(emission,'parameter_name','BasinEmission');quiet(emission,'default_value',1.)
        opacity=node(unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(soft,'',opacity,'A')
        editing.connect_material_expressions(emission,'',opacity,'B')
        if not (editing.connect_material_property(nodes['Emissive'],'',unreal.MaterialProperty.MP_EMISSIVE_COLOR) and
                editing.connect_material_property(opacity,'',unreal.MaterialProperty.MP_OPACITY)):
            raise RuntimeError('Cannot bind the gas')
    if build.errors:raise RuntimeError('Gas shader: '+str(build.errors))
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:raise RuntimeError('Gas shader maps: '+str(errors))
    return exempt(material,'interior')
