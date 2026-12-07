"""Saved vent surfaces, using the approved signed UV roles and native weather."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import batch,clear_expressions,mesh_position,model_normal,quiet,surface_node
from autumn_birch_material import custom
import surface_weather_graph as weather


def build(material,role,source,texture):
    editing=unreal.MaterialEditingLibrary;prop=unreal.MaterialProperty
    with batch(material) as graph:
        clear_expressions(material)
        quiet(material,'two_sided',False)
        quiet(material,'used_with_instanced_static_meshes',True)
        quiet(material,'dithered_lod_transition',True)
        quiet(material,'shading_model',unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
        quiet(material,'tangent_space_normal',False)
        position=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        local=mesh_position(material,position)
        uv=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        heat=editing.create_material_expression(material,unreal.MaterialExpressionTextureCoordinate)
        quiet(heat,'coordinate_index',1)
        time=editing.create_material_expression(material,unreal.MaterialExpressionTime)
        bindings=dict(Local=local,UV=uv,Heat=heat,Time=time)
        if role=='Rock':
            parameter=editing.create_material_expression(material,unreal.MaterialExpressionTextureObjectParameter)
            parameter.set_editor_property('parameter_name','CrustSurface');parameter.set_editor_property('texture',texture)
            parameter.set_editor_property('sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            bindings['CrustTexture']=parameter
        code=(source/('rock.hlsl' if role=='Rock' else 'lava.hlsl')).read_text(encoding='ascii')
        surface=surface_node(material,code,bindings,[('BaseColor',3),('Roughness',1),('Height',1),('Emissive',3)])
        if role=='Rock':model_normal(material)
        normal=editing.create_material_expression(material,unreal.MaterialExpressionVertexNormalWS)
        relative=editing.create_material_expression(material,unreal.MaterialExpressionWorldPosition)
        quiet(relative,'world_position_shader_offset',unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE_NO_OFFSETS)
        relief=custom(material,'Fine clinker and mineral relief',
            'float3 N=normalize(Normal),X=ddx(P),Y=ddy(P); float3 S=cross(Y,N),T=cross(N,X); '
            'float D=dot(X,S); float3 G=(S*ddx(H)+T*ddy(H))*sign(D)/max(abs(D),.0001); return normalize(N-G*100);',
            [('Normal',normal,''),('P',relative,''),('H',surface['Height'],'')])
        specular=editing.create_material_expression(material,unreal.MaterialExpressionConstant);quiet(specular,'r',.22)
        runtime='/Game/Mattekar/RuntimeContent/'
        weather.compose_wet_only(material,surface['BaseColor'],'',runtime+'MF_AcSurfaceWeather',
            runtime+'MPC_AcWorld',runtime+'T_AcCoverageDefault',allow_snow=False,
            dry_roughness_source=surface['Roughness'],dry_specular_source=specular,world_normal_source=relief)
        editing.connect_material_property(relief,'',prop.MP_NORMAL)
        editing.connect_material_property(surface['Emissive'],'',prop.MP_EMISSIVE_COLOR)
    if graph.errors:raise RuntimeError('Vent '+role+' shader errors: '+str(graph.errors))
    return material
