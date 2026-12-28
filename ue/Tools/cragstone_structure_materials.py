"""Compile the accepted finishes by role, with weather only on exposed owners."""
from pathlib import Path
import unreal
from autumn_birch_material import custom
from material_graph_edit import batch, mesh_position, model_normal, quiet, surface_node
from canvas_pavilion_material import add_cloth_motion
from preview_holtburg_tavern_patch import material

BASE = '/Game/Mattekar/Rendition/'


def wet(mat, colour, roughness, normal, specular, cloth=False):
    import surface_weather_graph as weather
    runtime = '/Game/Mattekar/RuntimeContent/'
    weather.compose_wet_only(mat, colour, '', runtime+'MF_AcSurfaceWeather',
        runtime+'MPC_AcWorld', runtime+'T_AcCoverageDefault', allow_snow=False,
        dry_roughness_source=roughness, dry_specular_source=specular,
        world_normal_source=normal, coverage_height_bias_m=.35 if cloth else .06)
    editing = unreal.MaterialEditingLibrary
    # Keep mineral/grain relief in the dry finish rather than installing a flat normal.
    editing.connect_material_property(normal, '', unreal.MaterialProperty.MP_NORMAL)
    if cloth:
        values = dict(SurfaceResponseStrength=1.8, SurfacePorosity=1,
                      SurfaceWetDarkeningTarget=.48, SurfaceWetRoughnessTarget=.62,
                      SurfaceWetSpecularTarget=.3, SurfaceVerticalResponse=.65,
                      SurfaceExteriorWallResponse=.65, SurfaceRunoffStrength=0)
        for expression in editing.get_material_expressions(mat):
            if isinstance(expression, unreal.MaterialExpressionScalarParameter):
                name = str(expression.get_editor_property('parameter_name'))
                if name in values:
                    quiet(expression, 'default_value', values[name])


# The sun rakes along a turning sail, so the billowed canvas darkened itself in triangles (#9945). Draw its shadow
# farther down the light, which leaves the shadow it casts on the ground and tower alone. The pinned edges stay put
# to keep shading the battens. The atmosphere light follows the shadow-casting sun or moon; the shadow pass's own
# view can belong to another light.
SAIL_SHADOW = """
#if SHADOW_DEPTH_SHADER
return Offset - View.AtmosphereLightDirection[0].xyz*dot(Offset, Offset)*.2;
#else
return Offset;
#endif
"""


def finish(source, family, role, exterior=False):
    mat = unreal.new_object(unreal.Material)
    editing = unreal.MaterialEditingLibrary
    with batch(mat):
        for key, value in dict(two_sided=True, tangent_space_normal=False,
                               used_with_instanced_static_meshes=True).items():
            quiet(mat, key, value)

        def node(kind):
            return editing.create_material_expression(mat, kind)

        def link(first, second, pin, output=''):
            if not editing.connect_material_expressions(first, output, second, pin):
                raise RuntimeError('Material connection failed: '+pin)

        colour = node(unreal.MaterialExpressionVertexColor)
        tint = node(unreal.MaterialExpressionAppendVector)
        link(colour, tint, 'A'); link(colour, tint, 'B', 'A')
        position = node(unreal.MaterialExpressionWorldPosition)
        quiet(position, 'world_position_shader_offset', unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        bindings = dict(Tint=tint, UV=node(unreal.MaterialExpressionTextureCoordinate), P=position,
                        NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                        Camera=node(unreal.MaterialExpressionCameraVectorWS))
        # Absolute world position is required for instance-space UVs; derivatives use camera-relative P.
        bindings['ModelP'] = mesh_position(mat, node(unreal.MaterialExpressionWorldPosition))
        textures = dict(WoodBase='Holtburg/Town/TraderShack/T_Rough_base',
                        CanvasBase='WorldArt/WeddingPavilion/T_CanvasBase')
        if family == 'Tent':
            textures.update(LinenBase='Holtburg/Town/CanvasPavilion/T_LinenBase',
                            ThatchBase='Holtburg/Grocer/T_Thatch_base')
        else:
            textures['StoneBase'] = 'WorldArt/SharedFortifications/T_CleftStone'
        for name, path in textures.items():
            texture = unreal.load_asset(BASE+path)
            if not texture:
                raise RuntimeError('Missing shared authored texture '+path)
            binding = node(unreal.MaterialExpressionTextureObject)
            quiet(binding, 'texture', texture)
            bindings[name] = binding
        code = (source/'surface.hlsl').read_text(encoding='ascii')
        code = code.replace('float Role=floor(Tint.a*10+.5);', 'float Role='+str(role)+';')
        outputs = [('Colour',3), ('Normal',3), ('Roughness',1), ('Metallic',1), ('AO',1), ('Emission',3)]
        if family == 'Windmill':
            outputs.append(('Specular',1))
        channels = surface_node(mat, code, bindings, outputs)
        for key, prop in [('Colour','MP_BASE_COLOR'), ('Normal','MP_NORMAL'), ('Roughness','MP_ROUGHNESS'),
                          ('Metallic','MP_METALLIC'), ('AO','MP_AMBIENT_OCCLUSION')]:
            editing.connect_material_property(channels[key], '', getattr(unreal.MaterialProperty, prop))
        specular = channels.get('Specular')
        if specular is None:
            specular = node(unreal.MaterialExpressionConstant)
            quiet(specular, 'r', .18)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        cloth = (family == 'Tent' and role == 1) or (family == 'Windmill' and role == 3)
        if exterior:
            wet(mat, channels['Colour'], channels['Roughness'], channels['Normal'], specular, cloth)
        if cloth:
            wind_bindings = dict(bindings)
            wind_bindings['P'] = node(unreal.MaterialExpressionObjectPositionWS)
            add_cloth_motion(mat, tint, wind_bindings, source/'wind.hlsl')
            # Authored displacement is in the moving owner's frame, including the rotor bone.
            local = editing.get_material_property_input_node(mat, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
            transform = node(unreal.MaterialExpressionTransform)
            quiet(transform, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
            quiet(transform, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
            link(local, transform, '')
            if family == 'Windmill':
                # Culling must cover the full 28 cm billow plus the 157 cm its shadow then moves.
                quiet(mat, 'max_world_position_offset_displacement', 190.)
                transform = custom(mat, 'Sail shadow clears the sail', SAIL_SHADOW, [('Offset', transform, '')])
            editing.connect_material_property(transform, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
    return mat


def hilltop(source, kind):
    texture = unreal.load_asset(BASE+'Holtburg/Fixtures/Props/T_OpenWell_Stone')
    if not texture:
        raise RuntimeError('Missing accepted sanctuary mineral texture')

    def extend(mat):
        editing = unreal.MaterialEditingLibrary
        surface = next(expression for expression in editing.get_material_expressions(mat)
                       if isinstance(expression, unreal.MaterialExpressionCustom)
                       and 'SanctuaryStone' in expression.get_editor_property('code'))
        # The native finish takes its normal from the surface itself (#2801); authored kits read
        # the mesh vertex normal.
        if 'ModelNormal' in surface.get_editor_property('code'):
            model_normal(mat)
        position = editing.create_material_expression(mat, unreal.MaterialExpressionWorldPosition)
        quiet(position, 'world_position_shader_offset', unreal.WorldPositionIncludedOffsets.WPT_CAMERA_RELATIVE)
        editing.connect_material_expressions(position, '', surface, 'P')
        if kind == 0:
            import surface_weather_graph as weather
            props = unreal.MaterialProperty
            # Keep each dry channel's output pin, not only its node (#3377).
            wet(mat, *(weather.property_source(mat, prop) for prop in
                       (props.MP_BASE_COLOR, props.MP_ROUGHNESS, props.MP_NORMAL, props.MP_SPECULAR)))
    return material({'stone':{'base':texture}}, source/('native.hlsl' if kind == 2 else 'surface.hlsl'),
                    kind, model_space=True, extend=extend)
