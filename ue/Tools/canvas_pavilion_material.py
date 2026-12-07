"""Canvas and merchant finishes reuse the accepted authored rough-timber maps."""
from pathlib import Path
import unreal
from material_graph_edit import surface_node

def material(shader_path, *, alembic=False, wedding=False):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('tangent_space_normal', False)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary

    def node(cls):
        return mel.create_material_expression(mat, cls)

    def link(source, dest, pin, output=''):
        if not mel.connect_material_expressions(source, output, dest, pin):
            raise RuntimeError('Cannot connect pavilion material ' + pin)

    color = node(unreal.MaterialExpressionVertexColor)
    tint = node(unreal.MaterialExpressionAppendVector)
    link(color, tint, 'A')
    link(color, tint, 'B', 'A')
    bindings = dict(Tint=tint, UV=node(unreal.MaterialExpressionTextureCoordinate),
                    P=node(unreal.MaterialExpressionWorldPosition),
                    NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                    Camera=node(unreal.MaterialExpressionCameraVectorWS))
    town = '/Game/Mattekar/Rendition/Holtburg/Town/'
    for name, asset in (('WoodBase', 'TraderShack/T_Rough_base'),
                        ('WoodNormal', 'TraderShack/T_Rough_normal'),
                        ('LinenBase', 'CanvasPavilion/T_LinenBase')):
        texture = unreal.load_asset(town + asset)
        if not texture:
            raise RuntimeError('Missing authored pavilion texture: ' + asset)
        binding = node(unreal.MaterialExpressionTextureObject)
        binding.set_editor_property('texture', texture)
        bindings[name] = binding
    if wedding:
        texture = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/WeddingPavilion/T_CanvasBase')
        if not texture:
            raise RuntimeError('Missing authored wedding canvas texture')
        binding = node(unreal.MaterialExpressionTextureObject)
        binding.set_editor_property('texture', texture)
        bindings['CanvasBase'] = binding
    code = Path(shader_path).read_text(encoding='ascii')
    if wedding:
        code = '#define PAVILION_WEDDING 1\n' + code
    if alembic:
        # The glass/metal flask never needs cloth, wood, cookware or paper shading.
        code = '#define PAVILION_ALEMBIC 1\n' + code
    properties = (('Colour', unreal.MaterialProperty.MP_BASE_COLOR, 3),
                  ('Normal', unreal.MaterialProperty.MP_NORMAL, 3),
                  ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS, 1),
                  ('Metallic', unreal.MaterialProperty.MP_METALLIC, 1),
                  ('AO', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION, 1),
                  ('Emission', None, 3))
    channels = surface_node(mat, code, bindings, [(output, width) for output, _, width in properties])
    for output, prop, _ in properties:
        if prop is not None:
            mel.connect_material_property(channels[output], '', prop)
    # Paper emission is authored in display-relative units, like wall lanterns.
    # Without compensation the game's exposure leaves it looking unlit in shade.
    exposure = node(unreal.MaterialExpressionEyeAdaptationInverse)
    paper_glow = node(unreal.MaterialExpressionMultiply)
    link(channels['Emission'], paper_glow, 'A')
    link(exposure, paper_glow, 'B')
    mel.connect_material_property(paper_glow, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    specular = node(unreal.MaterialExpressionConstant)
    specular.set_editor_property('r', .18 if wedding else .3)
    mel.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
    if not alembic:
        add_cloth_motion(mat, tint, bindings, shader_path.with_name('pavilion-wind.hlsl'))
    if wedding:
        import canvas_pavilion_weather
        canvas_pavilion_weather.compose(mat)
    mel.recompile_material(mat)
    return mat


def alembic_material(shader_path):
    """The flask's glass chamber shares a mesh with its opaque metal hood."""
    mat = material(shader_path, alembic=True)
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property('translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    # Keep the neck's bore and both glass walls visible, as on the other glass wares.
    mat.set_editor_property('two_sided', True)
    mel = unreal.MaterialEditingLibrary
    color = mel.create_material_expression(mat, unreal.MaterialExpressionVertexColor)
    tint = mel.create_material_expression(mat, unreal.MaterialExpressionAppendVector)
    if not mel.connect_material_expressions(color, '', tint, 'A') or not mel.connect_material_expressions(color, 'A', tint, 'B'):
        raise RuntimeError('Cannot connect alembic vertex roles')
    bindings = dict(Tint=tint, Fresnel=mel.create_material_expression(mat, unreal.MaterialExpressionFresnel))
    for prop, code in (
            (unreal.MaterialProperty.MP_OPACITY, 'return Tint.a > .45 ? .42 + .42 * Fresnel : 1;'),
            (unreal.MaterialProperty.MP_SPECULAR, 'return Tint.a > .45 ? .5 : .3;')):
        custom = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
        inputs = []
        for name in bindings:
            item = unreal.CustomInput()
            item.set_editor_property('input_name', name)
            inputs.append(item)
        custom.set_editor_property('inputs', inputs)
        custom.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
        custom.set_editor_property('code', code)
        for name, source in bindings.items():
            if not mel.connect_material_expressions(source, '', custom, name):
                raise RuntimeError('Cannot connect alembic ' + name)
        if not mel.connect_material_property(custom, '', prop):
            raise RuntimeError('Cannot connect alembic surface property')
    mel.recompile_material(mat)
    return mat


def add_cloth_motion(mat, tint, surface, shader_path):
    """Consume Weather's existing gust field and accessibility gate, without contact forces."""
    mel = unreal.MaterialEditingLibrary
    bindings = dict(Tint=tint, UV=surface['UV'], Position=surface['P'],
                    NormalWS=surface['NormalWS'])
    bindings['Time'] = mel.create_material_expression(mat, unreal.MaterialExpressionTime)
    for collection_name, parameters in (
            ('Weather', {'Wind': 'BiomeWind', 'Reduced': 'BiomeReducedMotion',
                         'PhaseOffset': 'WindPhaseOffset', 'SnowWind': 'SnowWindBlend'}),
            ('World', {'WorldOrigin': 'WorldOriginCm'})):
        collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_Ac' + collection_name)
        if not collection:
            raise RuntimeError('Missing pavilion wind collection: ' + collection_name)
        for pin, parameter in parameters.items():
            value = mel.create_material_expression(mat, unreal.MaterialExpressionCollectionParameter)
            value.set_editor_property('collection', collection)
            value.set_editor_property('parameter_name', parameter)
            bindings[pin] = value
    motion = mel.create_material_expression(mat, unreal.MaterialExpressionCustom)
    motion.set_editor_property('description', 'Pinned canvas follows weather gusts')
    motion.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    motion.set_editor_property('include_file_paths', ['/Plugin/AcBridge/Private/AcWindField.ush'])
    inputs = []
    for name in bindings:
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    motion.set_editor_property('inputs', inputs)
    motion.set_editor_property('code', shader_path.read_text(encoding='ascii'))
    for name, source in bindings.items():
        if not mel.connect_material_expressions(source, '', motion, name):
            raise RuntimeError('Cannot connect pavilion wind ' + name)
    if not mel.connect_material_property(motion, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect pavilion cloth motion')
