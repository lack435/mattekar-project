"""Build and save the contained-water kit's materials (GH #4180, #4206; docs/contained-water.md).

Run in the editor's Python console, outside PIE:  py "<checkout>/ue/Tools/build_contained_water.py"
(add the argument  spout  to rebuild only the spout's and the pour's materials).

M_AcContainedWater is a thin Custom node over the shared shader include
ue/Plugins/AcBridge/Shaders/Private/AcContainedWater.ush. UAcContainedWaterComponent draws one
vessel's water with it, on the engine plane scaled to the vessel's opening; M_AcContainedWaterClear
is the same surface see-through, for a vessel whose own floor shows under its water. A fountain's spout is
M_AcWaterSpoutThread (its streams: threads of clear water that part into beads, instanced segments),
M_AcWaterSpoutDrop (the splash droplets, instanced) and M_AcWaterSpoutCard (the jet's body and the
mist), thin Custom nodes over AcWaterSpout.ush. A wall fountain's pour is M_AcWaterPourThread (its rope
of falling water, the spout's thread surface) with the spout's droplets and card for its splash.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session, surface_node  # noqa: E402
from material_weather_intent import exempt  # noqa: E402

ROOT = '/Game/Mattekar/RuntimeContent/Effects/ContainedWater'
NAME = 'M_AcContainedWater'
# The same surface, see-through, for a vessel whose own floor shows under its water (FVessel::bClear).
CLEAR_NAME = 'M_AcContainedWaterClear'
# How far the ripples bend the floor seen through clear water (water's index).
CLEAR_REFRACTION = 1.33
WEATHER_MPC = '/Game/Mattekar/RuntimeContent/MPC_AcWeather'
INCLUDE = '/Plugin/AcBridge/Private/AcContainedWater.ush'
# The spell wakes' push (#4951; ue/Tools/wind_wake_material.py builds it).
WAKE_MF = '/Game/Mattekar/RuntimeContent/MF_AcWindWake.MF_AcWindWake'
SPOUT_INCLUDE = '/Plugin/AcBridge/Private/AcWaterSpout.ush'
# The jet's body and the mist against the room behind them: pale, and lit by the room (never glowing).
SPOUT_COLOUR = (.78, .86, .92)
# What clear water scatters back, where a vessel does not say (its Tint): nearly colourless.
SPOUT_TINT = (.55, .62, .66)
# Clear water's highlights: stronger than the still surface's so a thread two pixels wide still
# catches the room's lights, and sharp.
SPOUT_SPECULAR = .6
SPOUT_ROUGHNESS = .06
# The ripples run on a wrapping clock; AcContainedWater.ush rounds every rate to whole turns of it.
CLOCK_SECONDS = 600.
# Physical water (F0 0.02), the dedicated water surface's under the remaster (ac.water.SpecularOverride).
SPECULAR = .25
# The engine plane the component scales to the opening is this far across (cm).
PLANE_CM = 100.

editing = unreal.MaterialEditingLibrary


def _node(material, kind, **values):
    expression = editing.create_material_expression(material, kind)
    for key, value in values.items():
        quiet(expression, key, value)
    return expression


def _collection(material, name):
    collection = unreal.load_asset(WEATHER_MPC)
    if not collection:
        raise RuntimeError('Cannot load ' + WEATHER_MPC)
    parameter = _node(material, unreal.MaterialExpressionCollectionParameter)
    # Not quiet: the change notification is what resolves the name to the collection's parameter id.
    parameter.set_editor_property('collection', collection)
    parameter.set_editor_property('parameter_name', name)
    return parameter


def _connect(source, pin, target, name):
    if not editing.connect_material_expressions(source, pin, target, name):
        raise RuntimeError('Cannot connect ' + name)


def _material(name):
    path = ROOT + '/' + name
    material = unreal.load_asset(path)
    if not material:
        material = unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, unreal.Material,
                                                                          unreal.MaterialFactoryNew())
    if not material:
        raise RuntimeError('Cannot create ' + path)
    clear_expressions(material)
    return material


def _finish(material, compiled, name):
    if compiled.errors:
        raise RuntimeError(name + ': ' + str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
    if errors:
        raise RuntimeError(name + ': ' + str(errors))
    if not unreal.EditorAssetLibrary.save_loaded_asset(material, False):
        raise RuntimeError('Could not save ' + ROOT + '/' + name)
    return material


def _scalar(material, name, value):
    return _node(material, unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=value)


def _spout_frame(material):
    """What every spout vertex node needs: the camera, the nozzle (the instance's own origin) and the vertex."""
    anchor = _node(material, unreal.MaterialExpressionTransformPosition,
                   transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
                   transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    _connect(_node(material, unreal.MaterialExpressionConstant3Vector), '', anchor, '')
    return dict(CameraWorld=_node(material, unreal.MaterialExpressionCameraPositionWS), Anchor=anchor,
                VertexWorld=_node(material, unreal.MaterialExpressionWorldPosition))


def _spout_stream(material):
    """The numbers every stream is laid out from; UAcContainedWaterComponent writes them."""
    return dict(JetHeight=_scalar(material, 'JetHeight', 70.), Fall=_scalar(material, 'Fall', 60.),
                Band=(_node(material, unreal.MaterialExpressionVectorParameter, parameter_name='Band',
                            default_value=unreal.LinearColor(16, 46, 0, 0)), 'RGBA'),
                Streams=_scalar(material, 'Streams', 28.), Seed=_scalar(material, 'Seed', 0.),
                # The spout runs on the wrapping clock; AcWaterSpout.ush wraps what counts along it to match.
                Time=_node(material, unreal.MaterialExpressionTime, override_period=True, period=CLOCK_SECONDS),
                Loop=_node(material, unreal.MaterialExpressionConstant, r=CLOCK_SECONDS))


def _interpolated(material, source):
    interpolator = _node(material, unreal.MaterialExpressionVertexInterpolator)
    _connect(source, '', interpolator, '')
    return interpolator


def _pour_stream(material):
    """The numbers a pour's rope is laid out from; UAcContainedWaterComponent writes them."""
    return dict(Fall=_scalar(material, 'Fall', 65.), Seed=_scalar(material, 'Seed', 0.),
                Throw=(_node(material, unreal.MaterialExpressionVectorParameter, parameter_name='Throw',
                             default_value=unreal.LinearColor(40, 0, 0, 0)), 'RGBA'),
                Time=_node(material, unreal.MaterialExpressionTime, override_period=True, period=CLOCK_SECONDS),
                Loop=_node(material, unreal.MaterialExpressionConstant, r=CLOCK_SECONDS))


def _spout_water(name, vertex_code, vertex_bindings, frame, surface_call, stream=_spout_stream):
    """A piece of the spout's clear water (its threads and beads, or its splash droplets): a round
    surface that is mostly see-through and takes the room's highlights. It adds its light over the
    scene (alpha composite), so a highlight keeps its strength however little of the scene the
    water hides. vertex_code places the plane and hands on the float3 outputs named in frame;
    vertex_bindings(material) makes the inputs that are its own; surface_call shapes a pixel."""
    material = _material(name)
    quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ALPHA_COMPOSITE)
    quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
    quiet(material, 'screen_space_reflections', True)
    quiet(material, 'two_sided', True)
    quiet(material, 'tangent_space_normal', False)
    quiet(material, 'used_with_instanced_static_meshes', True)
    quiet(material, 'has_pixel_animation', True)
    with batch(material) as compiled:
        local = _node(material, unreal.MaterialExpressionPreSkinnedPosition)
        outputs = (('Offset', 3),) + tuple((output, 3) for output in frame)
        vertex = surface_node(material, vertex_code, dict(
            **_spout_frame(material), **stream(material), LocalVertex=local, **vertex_bindings(material)), outputs)
        vertex['Offset'].set_editor_property('include_file_paths', [SPOUT_INCLUDE])
        pixel = surface_node(material, (
            'float3 Normal; float Cover; float Rim;\n' + surface_call + '\n'
            'float Coverage; float3 Body; float Shine;\n'
            'AcSpoutWater(Cover, Rim, Strength, Tint.rgb, Coverage, Body, Shine);'), dict(
                Corner=_interpolated(material, local),
                Tint=(_node(material, unreal.MaterialExpressionVectorParameter, parameter_name='Tint',
                            default_value=unreal.LinearColor(*SPOUT_TINT, 0)), 'RGBA'),
                ToCamera=_node(material, unreal.MaterialExpressionCameraVectorWS),
                Strength=_scalar(material, 'Opacity', 1.),
                **{output: _interpolated(material, vertex[output]) for output in frame}),
            (('Normal', 3), ('Coverage', 1), ('Body', 3), ('Shine', 1)))
        pixel['Normal'].set_editor_property('include_file_paths', [SPOUT_INCLUDE])
        editing.connect_material_property(vertex['Offset'], '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        editing.connect_material_property(pixel['Normal'], '', unreal.MaterialProperty.MP_NORMAL)
        editing.connect_material_property(pixel['Coverage'], '', unreal.MaterialProperty.MP_OPACITY)
        editing.connect_material_property(pixel['Body'], '', unreal.MaterialProperty.MP_BASE_COLOR)
        shine = _node(material, unreal.MaterialExpressionMultiply)
        _connect(pixel['Shine'], '', shine, 'A')
        _connect(_node(material, unreal.MaterialExpressionConstant, r=SPOUT_SPECULAR), '', shine, 'B')
        editing.connect_material_property(shine, '', unreal.MaterialProperty.MP_SPECULAR)
        editing.connect_material_property(_node(material, unreal.MaterialExpressionConstant, r=SPOUT_ROUGHNESS), '',
                                          unreal.MaterialProperty.MP_ROUGHNESS)
        exempt(material, 'water')
    return _finish(material, compiled, name)


THREAD_FRAME = ('Right', 'Along', 'Flow', 'Pace')
THREAD_SURFACE = 'AcSpoutThreadSurface(Corner.x / %s, Flow, Pace, Right, Along, ToCamera, Normal, Cover, Rim);' % (PLANE_CM / 2)


def _thread_segments(width):
    """Which stream and which segment of it an instance is (UAcContainedWaterComponent numbers them), and how
    many segments a stream has and how wide its thread is."""
    def bindings(material):
        def instance_data(index):
            return _node(material, unreal.MaterialExpressionPerInstanceCustomData, data_index=index, const_default_value=0.)
        return dict(Stream=instance_data(0), Segment=instance_data(1), Segments=_scalar(material, 'Segments', 24.),
                    Width=_scalar(material, 'Width', width))
    return bindings


def build_spout_thread():
    return _spout_water(
        'M_AcWaterSpoutThread',
        'float3 Offset; float3 Right; float3 Along; float3 Flow; float3 Pace;\n'
        'AcSpoutThread(Stream, Segment, Segments, Time, Loop, CameraWorld, Anchor, VertexWorld, LocalVertex.xy, JetHeight, '
        'Fall, Band.xy, Streams, Width, Seed, Offset, Right, Along, Flow, Pace);',
        _thread_segments(.8), THREAD_FRAME, THREAD_SURFACE)


def build_pour_thread():
    """A pour's rope (a wall fountain): the spout's thread surface on a rope that falls from a mouth."""
    return _spout_water(
        'M_AcWaterPourThread',
        'float3 Offset; float3 Right; float3 Along; float3 Flow; float3 Pace;\n'
        'AcPourThread(Stream, Segment, Segments, Time, Loop, CameraWorld, Anchor, VertexWorld, LocalVertex.xy, Throw.xyz, '
        'Fall, Width, Seed, Offset, Right, Along, Flow, Pace);',
        _thread_segments(2.6), THREAD_FRAME, THREAD_SURFACE, stream=_pour_stream)


def build_spout_splash():
    return _spout_water(
        'M_AcWaterSpoutDrop',
        'float3 Offset; float3 Right; float3 Up; float3 Varying;\n'
        'AcSpoutSplash(InstanceRandom, Time, Loop, CameraWorld, Anchor, VertexWorld, LocalVertex.xy, JetHeight, Fall, '
        'Band.xy, Streams, Size, Force, Life, Seed, Offset, Right, Up, Varying);',
        lambda material: dict(InstanceRandom=_node(material, unreal.MaterialExpressionPerInstanceRandom),
                              Size=_scalar(material, 'Size', 1.), Force=_scalar(material, 'Force', 1.),
                              # How long a hop is shown over: its own .24 s, or longer to slow it.
                              Life=_scalar(material, 'Life', .24)),
        ('Right', 'Up', 'Varying'),
        'AcSpoutSplashSurface(Corner.xy, Varying, Right, Up, ToCamera, Normal, Cover, Rim);')


def build_spout_card():
    """The jet's body and the mist: water full of air, pale and lit by the room's light volume."""
    name = 'M_AcWaterSpoutCard'
    material = _material(name)
    quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
    quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL)
    quiet(material, 'two_sided', True)
    quiet(material, 'has_pixel_animation', True)
    with batch(material) as compiled:
        local = _node(material, unreal.MaterialExpressionPreSkinnedPosition)
        mist = _scalar(material, 'Mist', 0.)
        vertex = surface_node(material, (
            'float3 Offset;\n'
            'AcSpoutCard(CameraWorld, Anchor, VertexWorld, LocalVertex.xy, Height, Width, Mist, Offset);'), dict(
                **_spout_frame(material), LocalVertex=local, Height=_scalar(material, 'Height', 70.),
                Width=_scalar(material, 'Width', 4.), Mist=mist), (('Offset', 3),))
        vertex['Offset'].set_editor_property('include_file_paths', [SPOUT_INCLUDE])
        pixel = surface_node(material, 'float Opacity = AcSpoutCardOpacity(Corner.xy, Time, Loop, Mist, Seed);', dict(
            Corner=_interpolated(material, local),
            Time=_node(material, unreal.MaterialExpressionTime, override_period=True, period=CLOCK_SECONDS),
            Loop=_node(material, unreal.MaterialExpressionConstant, r=CLOCK_SECONDS),
            Mist=mist, Seed=_scalar(material, 'Seed', 0.)), (('Opacity', 1),))
        pixel['Opacity'].set_editor_property('include_file_paths', [SPOUT_INCLUDE])
        editing.connect_material_property(vertex['Offset'], '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        colour = _node(material, unreal.MaterialExpressionConstant3Vector, constant=unreal.LinearColor(*SPOUT_COLOUR, 1))
        editing.connect_material_property(colour, '', unreal.MaterialProperty.MP_BASE_COLOR)
        scaled = _node(material, unreal.MaterialExpressionMultiply)
        _connect(pixel['Opacity'], '', scaled, 'A')
        _connect(_scalar(material, 'Opacity', 1.), '', scaled, 'B')
        # A card fades out over its last centimetres before whatever it runs into (the nozzle's cap, the water),
        # so it never ends there in a hard line. Soft is that distance (cm); a card lying on a surface names
        # next to none.
        soft = _node(material, unreal.MaterialExpressionDepthFade)
        _connect(scaled, '', soft, 'Opacity')
        _connect(_scalar(material, 'Soft', 4.), '', soft, 'FadeDistance')
        editing.connect_material_property(soft, '', unreal.MaterialProperty.MP_OPACITY)
        exempt(material, 'water')
    return _finish(material, compiled, name)


def build_surface(clear=False, low_reflection=False):
    name = 'M_AcContainedWaterBlue' if low_reflection else CLEAR_NAME if clear else NAME
    material = _material(name)
    with batch(material) as compiled:
        if clear:
            # See-through: thin translucent, so it filters the floor under it (water takes red first)
            # whatever lights the room, lit per pixel with the scene's reflections, and the ripples
            # bend the floor seen through it.
            quiet(material, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
            quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_THIN_TRANSLUCENT)
            quiet(material, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
            quiet(material, 'screen_space_reflections', not low_reflection)
            quiet(material, 'refraction_method', unreal.RefractionMode.RM_PIXEL_NORMAL_OFFSET)
        else:
            # Opaque and lit, as the dedicated water surface is; cut to the opening's outline.
            quiet(material, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
            quiet(material, 'opacity_mask_clip_value', .5)
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'has_pixel_animation', True)

        def vector(name, default):
            return _node(material, unreal.MaterialExpressionVectorParameter, parameter_name=name,
                         default_value=unreal.LinearColor(*default))

        # The plane's own corner positions, carried to the pixel: the opening is laid out on them.
        local = _node(material, unreal.MaterialExpressionVertexInterpolator)
        _connect(_node(material, unreal.MaterialExpressionPreSkinnedPosition), '', local, '')
        # The wind's heading in the vessel's frame (the plane's scale is undone in the node).
        wind = _collection(material, 'BiomeWind')
        wind_xy = _node(material, unreal.MaterialExpressionComponentMask, r=True, g=True, b=False, a=False)
        _connect(wind, '', wind_xy, '')
        wind_flat = _node(material, unreal.MaterialExpressionAppendVector)
        _connect(wind_xy, '', wind_flat, 'A')
        _connect(_node(material, unreal.MaterialExpressionConstant, r=0.), '', wind_flat, 'B')
        wind_local = _node(material, unreal.MaterialExpressionTransform,
                           transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                           transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        _connect(wind_flat, '', wind_local, '')
        # A passing spell's wake over the vessel (#4951; MF_AcWindWake, the air's force), sampled at its origin per
        # vertex, and its heading in the vessel's frame as the wind's is.
        wake_function = unreal.load_asset(WAKE_MF)
        wake = _node(material, unreal.MaterialExpressionMaterialFunctionCall)
        if wake_function is None or not wake.set_material_function(wake_function):
            raise RuntimeError('Cannot bind ' + WAKE_MF)
        _connect(_node(material, unreal.MaterialExpressionObjectPositionWS), '', wake, 'Position')
        wake_here = _node(material, unreal.MaterialExpressionVertexInterpolator)
        _connect(wake, '', wake_here, '')
        wake_flat = _node(material, unreal.MaterialExpressionAppendVector)
        _connect(wake_here, '', wake_flat, 'A')
        _connect(_node(material, unreal.MaterialExpressionConstant, r=0.), '', wake_flat, 'B')
        wake_local = _node(material, unreal.MaterialExpressionTransform,
                           transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                           transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_INSTANCE)
        _connect(wake_flat, '', wake_local, '')
        # Broad, shallow blue basins. Keep reflected ceilings off the inlay, and let the
        # existing ripple bend the joints enough to see under a roof.
        blue = (
            'Normal.xy *= lerp(2.7, 1.25, saturate(Exposure));\n'
            'float Ripple = saturate(.5 + 12.0 * Normal.x + 7.0 * Normal.y);\n'
            'Cover *= .12 + .77 * Ripple;\n'
            'Transmit = lerp(Transmit, 1, .23) * lerp(1, float3(.81, .97, 1), Mask);\n'
            'BaseColor *= float3(1, 1.35, 1.48);\n'
            'Roughness = max(Roughness, .30);\n'
            # On clear water only the specular connector still uses Mask below.
            'float Shine = .014;\n'
            'if (Opening.w == 2) {\n'
            '    float Lost = 0;\n'
            '    float2 Patch = P + 2.8 * sin(.21 * P.yx + Anchor.z);\n'
            '    float2 Fine = AcWaterCalm(Patch, 14, Time, Loop, Anchor.z + 1.1,\n'
            '        lerp(1.55, .65, saturate(ReducedMotion)), length(fwidth(P)), Lost);\n'
            '    float2 CrossFlow = float2(.6 * P.x - .8 * P.y, .8 * P.x + .6 * P.y);\n'
            '    float2 BroadWave = AcWaterCalm(CrossFlow, 29, Time, Loop, Anchor.z + 3.8,\n'
            '        lerp(1.38, .55, saturate(ReducedMotion)), length(fwidth(P)), Lost);\n'
            '    Fine = .74 * Fine + float2(.6 * BroadWave.x + .8 * BroadWave.y, .6 * BroadWave.y - .8 * BroadWave.x);\n'
            '    Normal.xy = Normal.xy * .62 - Fine;\n'
            # Keep the narrow joints under the hex pool nearly straight. The
            # small wave crests break the reflection, not the floor silhouette.
            '    Bend = 1 + .085 * (Bend - 1);\n'
            '    float Crest = smoothstep(.008, .063, Fine.x + .7 * Fine.y + .28 * Normal.x);\n'
            '    BaseColor = lerp(float3(.022, .11, .45), float3(.14, .32, .61), Crest);\n'
            '    Cover = Mask * (.34 + .25 * Crest);\n'
            '    Transmit = lerp(1, float3(.74, .92, 1), Mask);\n'
            '    Roughness = max(.17, Roughness - .085 + Lost);\n'
            '    Shine = .19;\n'
            '}\n'
            'Mask *= Shine;\n'
        ) if low_reflection else ''
        surface = surface_node(material, (
            'float2 Half = Opening.xy;\n'
            'float2 Stretch = Half / %(half_plane)s;\n'
            'float2 P = Local.xy * Stretch;\n'
            'float Edge = AcContainedWaterEdge(P, Half, Opening.z, Opening.w);\n'
            'float Mask = Edge < 0 ? 1 : 0;\n'
            'float Gust = AcWaterGust(WindXY.xy, PhaseOffset.xy, SnowBlend, Anchor.xy, GameTime);\n'
            'float2 WakeHeading = WakeLocal.xy * Stretch;\n'
            'float2 Wake = length(WakeHeading) > 1e-5 ? WakeHeading / length(WakeHeading) * length(WakeWorld) : 0;\n'
            'float3 Normal; float3 BaseColor; float Roughness;\n'
            'AcContainedWater(P, Half, Opening.z, Opening.w, Edge, Lining.rgb, Lining.a, abs(dot(Camera, Up)), Time, Loop, '
            'WindLocal.xy * Stretch, length(WindXY.xy), Gust, Wake, ReducedMotion, Rain, Exposure, Fall, FallAt, Anchor.z, '
            'Normal, BaseColor, Roughness);\n'
            # Clear water lays its colour over the floor in the share it hides; outside the opening, nothing.
            'float Cover = Mask; float3 Transmit = 1;\n'
            # The plane is square: outside the opening the water draws nothing and bends nothing.
            'float Bend = 1 + (%(index)s - 1) * Mask;\n'
            'if (%(clear)s) { AcContainedWaterClear(Half, Edge, Lining.rgb, Lining.a, abs(dot(Camera, Up)), Mask, Cover, Transmit); }\n'
            # The plane is stretched to the opening: undo that before the frame turns the normal.
            '%(blue)sNormal.xy /= Stretch;' % {'blue': blue, 'half_plane': PLANE_CM / 2, 'clear': 'true' if clear else 'false', 'index': CLEAR_REFRACTION}), dict(
                Local=local,
                Opening=(vector('Opening', (30, 30, 0, 1)), 'RGBA'),
                Lining=(vector('Lining', (.18, .13, .08, 30)), 'RGBA'),
                # Absolute position (XY) and placement seed, from UAcContainedWaterComponent.
                Anchor=(vector('Anchor', (0, 0, 0, 0)), 'RGBA'),
                # Where water falls in (a spout): the landing band's two radii and its strength.
                Fall=(vector('Fall', (0, 0, 0, 0)), 'RGBA'),
                # Where that band is centred, from the middle of the opening (cm): a pour comes down off it.
                FallAt=(vector('FallAt', (0, 0, 0, 0)), 'RGBA'),
                Exposure=_node(material, unreal.MaterialExpressionScalarParameter, parameter_name='Exposure',
                               default_value=0.),
                Camera=_node(material, unreal.MaterialExpressionCameraVectorWS),
                Up=_node(material, unreal.MaterialExpressionVertexNormalWS),
                Time=_node(material, unreal.MaterialExpressionTime, override_period=True, period=CLOCK_SECONDS),
                Loop=_node(material, unreal.MaterialExpressionConstant, r=CLOCK_SECONDS),
                # The gust fronts run on the unwrapped clock the plants' do.
                GameTime=_node(material, unreal.MaterialExpressionTime),
                WindXY=wind, WindLocal=wind_local, WakeWorld=wake_here, WakeLocal=wake_local,
                PhaseOffset=_collection(material, 'WindPhaseOffset'),
                SnowBlend=_collection(material, 'SnowWindBlend'),
                ReducedMotion=_collection(material, 'BiomeReducedMotion'),
                Rain=_collection(material, 'RainIntensity')),
            (('Normal', 3), ('BaseColor', 3), ('Roughness', 1), ('Mask', 1), ('Cover', 1), ('Transmit', 3), ('Bend', 1)))
        surface['Normal'].set_editor_property('include_file_paths', [INCLUDE])
        normal = _node(material, unreal.MaterialExpressionTransform,
                       transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE,
                       transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        _connect(surface['Normal'], '', normal, '')
        unit = _node(material, unreal.MaterialExpressionNormalize)
        _connect(normal, '', unit, 'VectorInput')
        editing.connect_material_property(unit, '', unreal.MaterialProperty.MP_NORMAL)
        editing.connect_material_property(surface['BaseColor'], '', unreal.MaterialProperty.MP_BASE_COLOR)
        editing.connect_material_property(surface['Roughness'], '', unreal.MaterialProperty.MP_ROUGHNESS)
        specular = _node(material, unreal.MaterialExpressionConstant, r=1. if low_reflection else SPECULAR)
        if clear:
            editing.connect_material_property(surface['Cover'], '', unreal.MaterialProperty.MP_OPACITY)
            filtered = _node(material, unreal.MaterialExpressionThinTranslucentMaterialOutput)
            _connect(surface['Transmit'], '', filtered, 'TransmittanceColor')
            editing.connect_material_property(surface['Bend'], '', unreal.MaterialProperty.MP_REFRACTION)
            # Its highlights are drawn whatever it hides, so none outside the opening.
            shine = _node(material, unreal.MaterialExpressionMultiply)
            _connect(specular, '', shine, 'A')
            _connect(surface['Mask'], '', shine, 'B')
            specular = shine
        else:
            editing.connect_material_property(surface['Mask'], '', unreal.MaterialProperty.MP_OPACITY_MASK)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        editing.connect_material_property(_node(material, unreal.MaterialExpressionConstant, r=0.), '',
                                          unreal.MaterialProperty.MP_METALLIC)
        # Water does not get wet.
        exempt(material, 'water')
    return _finish(material, compiled, name)


def build(only_spout=False):
    require_no_play_session('Building the contained water')
    built = [] if only_spout else [build_surface(), build_surface(clear=True),
                                        build_surface(clear=True, low_reflection=True)]
    built += [build_spout_thread(), build_spout_splash(), build_spout_card(), build_pour_thread()]
    print('CONTAINED_WATER_BUILT', [material.get_name() for material in built])


if __name__ == '__main__':
    build(sys.argv[1:] == ['spout'])
