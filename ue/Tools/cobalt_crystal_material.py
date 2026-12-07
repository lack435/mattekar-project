"""The approved mineral refinement, authored entirely from public SourceArt inputs."""
import unreal
from material_graph_edit import batch,quiet,clear_expressions,surface_node,mesh_position
import surface_weather_graph as weather


def build(material,texture,source,parameters):
    editing=unreal.MaterialEditingLibrary
    with batch(material) as graph:
        clear_expressions(material)
        for name,value in dict(blend_mode=unreal.BlendMode.BLEND_OPAQUE,
                shading_model=unreal.MaterialShadingModel.MSM_DEFAULT_LIT,tangent_space_normal=False,
                two_sided=False,used_with_instanced_static_meshes=True,dithered_lod_transition=True).items():quiet(material,name,value)
        def node(kind):return editing.create_material_expression(material,kind)
        def link(first,second,pin,output=''):assert editing.connect_material_expressions(first,output,second,pin)
        def scalar(name,value):
            result=node(unreal.MaterialExpressionScalarParameter)
            quiet(result,'parameter_name',name);quiet(result,'default_value',value)
            return result
        world=node(unreal.MaterialExpressionWorldPosition);position=mesh_position(material,world)
        view=node(unreal.MaterialExpressionCameraVectorWS)
        endpoint=node(unreal.MaterialExpressionAdd);link(world,endpoint,'A');link(view,endpoint,'B')
        view_end=mesh_position(material,endpoint)
        color=node(unreal.MaterialExpressionVertexColor)
        normal=node(unreal.MaterialExpressionVertexNormalWS)
        interpolator=node(unreal.MaterialExpressionVertexInterpolator);link(normal,interpolator,'')
        model=node(unreal.MaterialExpressionPreSkinnedNormal)
        model_interpolator=node(unreal.MaterialExpressionVertexInterpolator);link(model,model_interpolator,'')
        plate=node(unreal.MaterialExpressionTextureObjectParameter)
        quiet(plate,'parameter_name','MineralMap');plate.set_editor_property('texture',texture)
        quiet(plate,'sampler_type',unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        surface=surface_node(material,(source/parameters['shader']).read_text(encoding='ascii'),
            dict(Position=position,WorldPosition=world,ViewEnd=view_end,Color=color,Normal=interpolator,
                ModelNormal=model_interpolator,View=view,MineralMap=plate,
                GlowStrength=scalar('CrystalGlowStrength',parameters['glow_strength']),
                TipRefinement=scalar('CrystalTipRefinement',parameters['tip_refinement']),
                FractureAccent=scalar('CrystalFractureAccent',parameters['fracture_accent'])),
            [('BaseColor',3),('Roughness',1),('Metallic',1),('Specular',1),('Emission',3),('ShadedNormal',3)])
        for name,prop in [('BaseColor',unreal.MaterialProperty.MP_BASE_COLOR),('Roughness',unreal.MaterialProperty.MP_ROUGHNESS),
                ('Metallic',unreal.MaterialProperty.MP_METALLIC),('Specular',unreal.MaterialProperty.MP_SPECULAR),
                ('Emission',unreal.MaterialProperty.MP_EMISSIVE_COLOR),('ShadedNormal',unreal.MaterialProperty.MP_NORMAL)]:
            assert editing.connect_material_property(surface[name],'',prop)
        weather.compose_wet_only(material,surface['BaseColor'],'','/Game/Mattekar/RuntimeContent/MF_AcSurfaceWeather',
            '/Game/Mattekar/RuntimeContent/MPC_AcWorld','/Game/Mattekar/RuntimeContent/T_AcCoverageDefault',
            dry_roughness_source=surface['Roughness'],dry_specular_source=surface['Specular'])
    if graph.errors:raise RuntimeError('Crystal shaders: '+str(graph.errors))
    return material
