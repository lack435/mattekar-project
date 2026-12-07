"""Original rosette leaf surface with shared rooted vegetation response."""
import unreal

from material_graph_edit import batch, clear_expressions, quiet
from volcanic_conifer_material import custom


def build(material, textures, recipe):
    editing = unreal.MaterialEditingLibrary
    with batch(material) as graph:
        clear_expressions(material)
        for name, value in dict(two_sided=True, used_with_instanced_static_meshes=True,
                dithered_lod_transition=True, shading_model=unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE).items():
            quiet(material, name, value)
        def node(kind):
            return editing.create_material_expression(material, kind)
        def scalar(value):
            result = node(unreal.MaterialExpressionConstant)
            quiet(result, 'r', value)
            return result
        def link(source, target, pin, output=''):
            assert editing.connect_material_expressions(source, output, target, pin)
        def prop(source, target, output=''):
            assert editing.connect_material_property(source, output, target)
        samples = {}
        for kind, sampler in (('Albedo', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
                ('Normal', unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL),
                ('Roughness', unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)):
            sample = node(unreal.MaterialExpressionTextureSample)
            quiet(sample, 'texture', textures[kind])
            quiet(sample, 'sampler_type', sampler)
            samples[kind] = sample
        color = node(unreal.MaterialExpressionVertexColor)
        pigment = custom(material, 'Original leaf surface and authored age variation',
            'float3 C=Color.rgb;return Albedo.rgb*C;',
            [('Color', color, ''), ('Albedo', samples['Albedo'], 'RGB')])
        prop(pigment, unreal.MaterialProperty.MP_BASE_COLOR)
        prop(samples['Normal'], unreal.MaterialProperty.MP_NORMAL, 'RGB')
        prop(samples['Roughness'], unreal.MaterialProperty.MP_ROUGHNESS, 'R')
        transmission = custom(material, 'Restrained leaf transmission', 'return Color*.18;', [('Color', pigment, '')])
        prop(transmission, unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
        prop(scalar(.25), unreal.MaterialProperty.MP_SPECULAR)
        prop(scalar(.75), unreal.MaterialProperty.MP_OPACITY)
        root_local = node(unreal.MaterialExpressionConstant3Vector)
        quiet(root_local, 'constant', unreal.LinearColor(0, 0, 0, 0))
        root = node(unreal.MaterialExpressionTransformPosition)
        quiet(root, 'transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        quiet(root, 'transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        link(root_local, root, '')
        motion = node(unreal.MaterialExpressionMaterialFunctionCall)
        function = unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
        if not function:
            raise RuntimeError('Shared biome motion is missing')
        motion.set_material_function(function)
        # This caller bounds its own rotation. Capping the raw push as well held
        # strong gusts at the cap and erased almost all variation over time.
        for name, value in dict(Archetype=.1, CalmBreeze=0, Rooted=1, RootHeightCm=1,
                MaximumOffsetCm=0, ContactResponse=1, RawPush=1, SpringHz=.7, MotionStrength=1).items():
            link(scalar(value), motion, name)
        link(root, motion, 'WindSamplePosition')
        position = node(unreal.MaterialExpressionWorldPosition)
        angle = float(recipe['maximum_wind_angle_radians'])
        offset = custom(material, 'Rooted rosette sway bounded to '+str(angle)+' radians',
            'float Amount=length(Force.xy);float2 D=Force.xy/max(Amount,.0001);'
            'float3 Axis=float3(-D.y,D.x,0),R=Position-Root;'
            'float A='+str(angle)+'*tanh(Amount/90.0)*saturate(Weight),S=sin(A),C=cos(A);'
            'return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);',
            [('Force', motion, 'WorldPositionOffset'), ('Position', position, ''),
             ('Root', root, ''), ('Weight', color, 'A')])
        prop(offset, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True):
            raise RuntimeError('Cannot compose the shared vegetation weather response')
    if graph.errors:
        raise RuntimeError('Rosette shader errors: '+str(graph.errors))
