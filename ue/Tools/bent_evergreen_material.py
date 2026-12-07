"""Accepted bent-evergreen bark and one-sample needles with shared wind/weather."""
import unreal
from material_graph_edit import batch, clear_expressions


def _apply_wind(material, color, root):
    editing = unreal.MaterialEditingLibrary

    def node(kind):
        return editing.create_material_expression(material, kind)

    def link(source, target, pin, output=''):
        assert editing.connect_material_expressions(source, output, target, pin)

    def scalar(value):
        result = node(unreal.MaterialExpressionConstant)
        result.set_editor_property('r', value)
        return result

    def custom(label, code, bindings):
        result = node(unreal.MaterialExpressionCustom)
        result.set_editor_property('description', label)
        result.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        inputs = []
        for name, source, output in bindings:
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            inputs.append(item)
        result.set_editor_property('inputs', inputs)
        result.set_editor_property('code', code)
        for name, source, output in bindings:
            link(source, result, name, output)
        return result

    def instance_world(source):
        result = node(unreal.MaterialExpressionTransformPosition)
        result.set_editor_property('transform_source_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE)
        result.set_editor_property('transform_type', unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        link(source, result, '')
        return result

    function = unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion')
    if not function:
        # The cookless set may not mount the editor function package. Build the
        # same maintained graph locally, still reading the live Weather/World MPCs.
        from biome_motion_material import build_biome_motion_mf
        path = build_biome_motion_mf(unreal.AssetToolsHelpers.get_asset_tools(),
            '/Game/Mattekar/RuntimeContent/MPC_AcWeather.MPC_AcWeather',
            mf_path=root, mf_name='MF_BentEvergreenMotion')
        function = unreal.load_asset(path) if path else None
    if not function:
        raise RuntimeError('Missing shared biome wind function')
    motion = node(unreal.MaterialExpressionMaterialFunctionCall)
    motion.set_material_function(function)
    for name, value in dict(Archetype=.25, CalmBreeze=0, Rooted=1,
            RootHeightCm=1, MaximumOffsetCm=60, ContactResponse=-1,
            RawPush=1, SpringHz=.45, MotionStrength=.7).items():
        link(scalar(value), motion, name)
    xy = node(unreal.MaterialExpressionTextureCoordinate)
    xy.set_editor_property('coordinate_index', 1)
    za = node(unreal.MaterialExpressionTextureCoordinate)
    za.set_editor_property('coordinate_index', 2)
    pivot = custom('Bough attachment in instance centimetres',
        'return float3(XY.xy,ZA.x)*100.0;', [('XY', xy, ''), ('ZA', za, '')])
    end = custom('Bough rest direction',
        'float A=ZA.y*6.2831853; return Pivot+float3(cos(A),sin(A),0)*100.0;',
        [('Pivot', pivot, ''), ('ZA', za, '')])
    root_world = instance_world(pivot)
    end_world = instance_world(end)
    link(root_world, motion, 'WindSamplePosition')
    position = node(unreal.MaterialExpressionWorldPosition)
    offset = custom('Fixed-root bough spring; vertex alpha keeps trunk rigid', '''
float3 Rest=normalize(End-Pivot);
float3 Load=Force+float3(0,0,-length(Force.xy)*.30);
float3 Torque=cross(Rest,Load);
float Amount=length(Torque);
float3 Axis=Torque/max(Amount,.0001);
float Angle=min(Amount/350.0,.22)*saturate(Mask);
float3 R=Position-Pivot;
float S=sin(Angle),C=cos(Angle);
return R*(C-1)+cross(Axis,R)*S+Axis*dot(Axis,R)*(1-C);
''', [('End', end_world, ''), ('Pivot', root_world, ''),
      ('Force', motion, 'WorldPositionOffset'), ('Mask', color, 'A'), ('Position', position, '')])
    assert editing.connect_material_property(offset, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)


def _bark(material, textures, code, root):
    clear_expressions(material)
    material.set_editor_property('used_with_instanced_static_meshes', True)
    material.set_editor_property('tangent_space_normal', False)
    mel = unreal.MaterialEditingLibrary
    def node(kind):
        return mel.create_material_expression(material, kind)
    uv = node(unreal.MaterialExpressionTextureCoordinate)
    scale = node(unreal.MaterialExpressionConstant2Vector)
    scale.set_editor_property('r', 1/.9)
    scale.set_editor_property('g', 1/1.35)
    scaled = node(unreal.MaterialExpressionMultiply)
    assert mel.connect_material_expressions(uv, '', scaled, 'A')
    assert mel.connect_material_expressions(scale, '', scaled, 'B')
    samples = []
    for index, texture in enumerate(textures):
        sample = node(unreal.MaterialExpressionTextureSample)
        sample.set_editor_property('texture', texture)
        if index:
            sample.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        assert mel.connect_material_expressions(scaled, '', sample, 'UVs')
        samples.append(sample)
    color = node(unreal.MaterialExpressionVertexColor)
    bindings = [('BaseColor', samples[0], ''), ('Fields', samples[1], ''),
                ('World', node(unreal.MaterialExpressionWorldPosition), ''),
                ('Normal', node(unreal.MaterialExpressionVertexNormalWS), ''),
                ('Color', color, '')]
    shader = node(unreal.MaterialExpressionCustom)
    shader.set_editor_property('code', code)
    shader.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name, source, pin in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    shader.set_editor_property('inputs', inputs)
    outputs = []
    for name, kind in [('SurfaceNormal', unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                       ('SurfaceRoughness', unreal.CustomMaterialOutputType.CMOT_FLOAT1)]:
        item = unreal.CustomOutput()
        item.set_editor_property('output_name', name)
        item.set_editor_property('output_type', kind)
        outputs.append(item)
    shader.set_editor_property('additional_outputs', outputs)
    for name, source, pin in bindings:
        assert mel.connect_material_expressions(source, pin, shader, name)
    assert mel.connect_material_property(shader, '', unreal.MaterialProperty.MP_BASE_COLOR)
    assert mel.connect_material_property(shader, 'SurfaceNormal', unreal.MaterialProperty.MP_NORMAL)
    assert mel.connect_material_property(shader, 'SurfaceRoughness', unreal.MaterialProperty.MP_ROUGHNESS)
    _apply_wind(material, color, root)
    return material


def _leaves(material, texture, root):
    from material_graph_edit import clear_expressions
    clear_expressions(material)
    material.set_editor_property('two_sided', True)
    material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_MASKED)
    material.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    material.set_editor_property('opacity_mask_clip_value', .333)
    mel = unreal.MaterialEditingLibrary
    mel.set_material_usage(material, unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    color = mel.create_material_expression(material, unreal.MaterialExpressionVertexColor)
    sample = mel.create_material_expression(material, unreal.MaterialExpressionTextureSample)
    sample.set_editor_property('texture', texture)
    multiply = mel.create_material_expression(material, unreal.MaterialExpressionMultiply)
    assert mel.connect_material_expressions(color, '', multiply, 'A')
    assert mel.connect_material_expressions(sample, '', multiply, 'B')
    tint = mel.create_material_expression(material, unreal.MaterialExpressionConstant3Vector)
    tint.set_editor_property('constant', unreal.LinearColor(.52, .62, .44, 1))
    toned = mel.create_material_expression(material, unreal.MaterialExpressionMultiply)
    assert mel.connect_material_expressions(multiply, '', toned, 'A')
    assert mel.connect_material_expressions(tint, '', toned, 'B')
    assert mel.connect_material_property(toned, '', unreal.MaterialProperty.MP_BASE_COLOR)
    subsurface = mel.create_material_expression(material, unreal.MaterialExpressionMultiply)
    subsurface.set_editor_property('const_b', .24)
    assert mel.connect_material_expressions(toned, '', subsurface, 'A')
    assert mel.connect_material_property(subsurface, '', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    assert mel.connect_material_property(sample, 'A', unreal.MaterialProperty.MP_OPACITY_MASK)
    rough = mel.create_material_expression(material, unreal.MaterialExpressionConstant)
    rough.set_editor_property('r', .9)
    assert mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)
    _apply_wind(material, color, root)
    return material


def build(material, role, textures, code, root):
    with batch(material) as graph:
        if role == 'Bark':
            _bark(material, textures[:2], code, root)
        elif role == 'Leaves':
            _leaves(material, textures[2], root)
        else:
            raise ValueError('Unknown bent evergreen surface: '+role)
        material.set_editor_property('dithered_lod_transition', True)
        editing = unreal.MaterialEditingLibrary
        specular = editing.create_material_expression(material, unreal.MaterialExpressionConstant)
        specular.set_editor_property('r', .2)
        assert editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(material, True):
            raise RuntimeError('Cannot compose bent evergreen weather')
    if graph.errors:
        raise RuntimeError('Bent evergreen shaders: '+str(graph.errors))
