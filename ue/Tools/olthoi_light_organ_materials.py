"""Opaque subsurface membrane with explicit internal glow, prepared outside PIE."""
from pathlib import Path
import sys
import unreal

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan'
ROOT='/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/'
sys.path.insert(0,str(Path(unreal.Paths.project_dir())/'Tools'))
from material_graph_edit import batch,quiet,surface_node,mesh_position,require_no_play_session
from material_weather_intent import exempt


def create():
    require_no_play_session('Prepare the vein-light membrane')
    editing=unreal.MaterialEditingLibrary;material=unreal.new_object(unreal.Material)
    with batch(material) as compiled:
        quiet(material,'used_with_instanced_static_meshes',True);quiet(material,'tangent_space_normal',False)
        quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_SUBSURFACE)
        position=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        glow=editing.create_material_expression(material,unreal.MaterialExpressionScalarParameter)
        quiet(glow,'parameter_name','VeinGlow');quiet(glow,'default_value',.8)
        tint=editing.create_material_expression(material,unreal.MaterialExpressionVectorParameter)
        quiet(tint,'parameter_name','VeinTint');quiet(tint,'default_value',unreal.LinearColor(1.,1.,1.,1.))
        fields=editing.create_material_expression(material,unreal.MaterialExpressionVertexColor)
        bindings=dict(P=mesh_position(material,position),N=editing.create_material_expression(material,unreal.MaterialExpressionVertexNormalWS),
                      UV=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate),
                      Core=(fields,'A'),VeinGlow=glow,VeinTint=tint)
        outputs=(('Colour',3),('Normal',3),('Roughness',1),('Specular',1),('AO',1),('Subsurface',3),('Opacity',1),('Emissive',3))
        nodes=surface_node(material,(SOURCE/'membrane.hlsl').read_text(encoding='ascii'),bindings,outputs)
        properties=('MP_BASE_COLOR','MP_NORMAL','MP_ROUGHNESS','MP_SPECULAR','MP_AMBIENT_OCCLUSION','MP_SUBSURFACE_COLOR','MP_OPACITY','MP_EMISSIVE_COLOR')
        for (name,_),prop in zip(outputs,properties):
            if not editing.connect_material_property(nodes[name],'',getattr(unreal.MaterialProperty,prop)):raise RuntimeError('Cannot bind '+name)
    if compiled.errors:raise RuntimeError(str(compiled.errors))
    problems=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if problems:raise RuntimeError(str(problems))
    return exempt(material,'interior')
