"""Build and save the fire kit's materials and flipbook (GH #3558; docs/fire.md).

Run in the editor's Python console, outside PIE:  py "<checkout>/ue/Tools/build_fire_kit.py"

Every material is a thin Custom node over the shared shader include
ue/Plugins/AcBridge/Shaders/Private/AcFire.ush; the flipbook textures are original
simulated fire from ue/SourceArt/Effects/Fire (art-lab source/assets/fire-kit/flipbook
regenerates them). UAcFireComponent draws a fire from these assets.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, mesh_position, quiet, require_no_play_session, surface_node  # noqa: E402

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Effects/Fire'
ROOT = '/Game/Mattekar/RuntimeContent/Effects/Fire'
WEATHER_MPC = '/Game/Mattekar/RuntimeContent/MPC_AcWeather'
WORLD_MPC = '/Game/Mattekar/RuntimeContent/MPC_AcWorld'
# The spell wakes' push (#4951; ue/Tools/wind_wake_material.py builds it).
WAKE_MF = '/Game/Mattekar/RuntimeContent/MF_AcWindWake.MF_AcWindWake'
INCLUDE = '/Plugin/AcBridge/Private/AcFire.ush'
# The flame volume repeats exactly over this loop; AcFire.ush rounds every rate to it.
VOLUME_LOOP_SECONDS = 8.
# Everything else runs on a long clock; its wrap is a single seam every ten minutes.
CLOCK_SECONDS = 600.
TONGUE_MOTION_SCALE = .25   # cell UV per frame at full encoding (flipbook README)

editing = unreal.MaterialEditingLibrary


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


def _texture(file_name, name):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE / file_name)
    task.destination_path = ROOT
    task.destination_name = name
    task.automated = task.replace_existing = True
    task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + '/' + name)
    if not texture:
        raise RuntimeError('Cannot import ' + file_name)
    # Linear data (temperature, density, motion), never mipped. BC7, not uncompressed: a
    # 2048 x 4096 RGBA8 atlas is exactly the 32 MiB cooked package budget before its header
    # (#3594); BC7 is a quarter of that.
    texture.set_editor_property('srgb', False)
    texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    _save(texture)
    return texture


def _save(asset):
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset, False):
        raise RuntimeError('Could not save ' + str(asset))
    return asset


class _Graph:
    def __init__(self, material, blend):
        self.material = material
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'blend_mode', blend)
        quiet(material, 'two_sided', True)
        quiet(material, 'used_with_instanced_static_meshes', True)

    def node(self, kind, **values):
        expression = editing.create_material_expression(self.material, kind)
        for key, value in values.items():
            quiet(expression, key, value)
        return expression

    def scalar(self, name, value):
        return self.node(unreal.MaterialExpressionScalarParameter, parameter_name=name, default_value=value)

    def tint(self):
        # A magic fire's colour (#3855); alpha 0, the default, keeps the warm fire.
        return self.node(unreal.MaterialExpressionVectorParameter, parameter_name='Tint',
                         default_value=unreal.LinearColor(1, 1, 1, 0))

    def custom(self, code, bindings, outputs):
        nodes = surface_node(self.material, code, bindings, outputs)
        nodes[outputs[0][0]].set_editor_property('include_file_paths', [INCLUDE])
        return nodes

    def clock(self, period):
        return self.node(unreal.MaterialExpressionTime, override_period=True, period=period)

    def anchor(self):
        # The placed instance's own origin in the world (a plain component or one instance).
        anchor = self.node(unreal.MaterialExpressionTransformPosition,
                           transform_source_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_INSTANCE,
                           transform_type=unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
        editing.connect_material_expressions(self.node(unreal.MaterialExpressionConstant3Vector), '', anchor, '')
        return anchor

    def interpolated(self, source):
        interpolator = self.node(unreal.MaterialExpressionVertexInterpolator)
        editing.connect_material_expressions(source, '', interpolator, '')
        return interpolator

    def collection(self, path, name):
        collection = unreal.load_asset(path)
        if not collection:
            raise RuntimeError('Cannot load ' + path)
        parameter = self.node(unreal.MaterialExpressionCollectionParameter)
        # Not quiet: the change notification is what resolves the name to the collection's parameter id.
        parameter.set_editor_property('collection', collection)
        parameter.set_editor_property('parameter_name', name)
        return parameter

    def wind(self):
        # Wind bends the fire (#3913). UAcFireComponent zeroes WindExposure where the wind does not
        # reach it. The bindings a Custom node needs for AcFireWind and the gust fronts: GameTime is
        # the unwrapped clock the plants' fronts run on, and they stand on absolute positions.
        return dict(WindXY=self.collection(WEATHER_MPC, 'BiomeWind'),
                    ReducedMotion=self.collection(WEATHER_MPC, 'BiomeReducedMotion'),
                    PhaseOffset=self.collection(WEATHER_MPC, 'WindPhaseOffset'),
                    SnowBlend=self.collection(WEATHER_MPC, 'SnowWindBlend'),
                    WorldOrigin=self.collection(WORLD_MPC, 'WorldOriginCm'),
                    GameTime=self.node(unreal.MaterialExpressionTime),
                    WindExposure=self.scalar('WindExposure', 1.))

    def wake(self):
        # A passing spell's wake at the fire's anchor (#4951), the air's force (Hz unwired): XY, world space.
        function = unreal.load_asset(WAKE_MF)
        call = self.node(unreal.MaterialExpressionMaterialFunctionCall)
        if function is None or not call.set_material_function(function):
            raise RuntimeError('Cannot bind ' + WAKE_MF)
        editing.connect_material_expressions(self.anchor(), '', call, 'Position')
        return call

    def wake_wind(self, pixel=False):
        # wind() and the spell wakes at the fire. The anchor is the whole fire's, so a pixel shader takes the wake
        # its vertices sampled.
        wake = self.wake()
        return dict(**self.wind(), Wake=self.interpolated(wake) if pixel else wake)

    def emissive(self, glow, pulse=False):
        if pulse:
            # The flame brightens and dims with its own light (UAcFireComponent reads the
            # light's flicker; it never writes the light).
            gained = self.node(unreal.MaterialExpressionMultiply)
            editing.connect_material_expressions(glow, '', gained, 'A')
            editing.connect_material_expressions(self.scalar('Pulse', 1.), '', gained, 'B')
            glow = gained
        exposed = self.node(unreal.MaterialExpressionMultiply)
        editing.connect_material_expressions(glow, '', exposed, 'A')
        editing.connect_material_expressions(self.node(unreal.MaterialExpressionEyeAdaptationInverse), '', exposed, 'B')
        editing.connect_material_property(exposed, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    def opacity(self, opacity, fade_cm=None):
        if fade_cm:
            fade = self.node(unreal.MaterialExpressionDepthFade, fade_distance_default=fade_cm)
            editing.connect_material_expressions(opacity, '', fade, 'Opacity')
            opacity = fade
        editing.connect_material_property(opacity, '', unreal.MaterialProperty.MP_OPACITY)


def _finish(graph, compiled, name):
    if compiled.errors:
        raise RuntimeError(name + ': ' + str(compiled.errors))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(graph.material)
    if errors:
        raise RuntimeError(name + ': ' + str(errors))
    return _save(graph.material)


def build_volume():
    material = _material('M_AcFireVolume')
    with batch(material) as compiled:
        graph = _Graph(material, unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'has_pixel_animation', True)
        quiet(material, 'enable_responsive_aa', True)
        # A camera inside the box (a tall flame's leaning box is metres across) draws its far faces, and the
        # one behind the fire's base lies under the floor: depth-tested, the base vanished until the camera
        # left the box (#4777). AcFireVolume ends its march at the scene depth itself.
        quiet(material, 'disable_depth_test', True)
        position = graph.node(unreal.MaterialExpressionWorldPosition)
        camera = graph.node(unreal.MaterialExpressionCameraPositionWS)
        surface = graph.custom(
            'float3 Glow; float Opacity;\n'
            'float2 FlameLean = AcFireFlameLeanInBox(AcFireWakeWind(AcFireFlameWind(WindXY.xy, ReducedMotion, WindExposure, '
            'PhaseOffset.xy, SnowBlend, Anchor + WorldOrigin.xyz, GameTime), Wake, ReducedMotion), FlameHeight, BoxYawCos, '
            'BoxYawSin);\n'
            'AcFireVolume(Local, CameraLocal, BoxSize, SceneDepth, PixelDepth, Facing, Time, float2(Width, Depth), '
            'FlameHeight, Loop, Seed, Heat, FlameLean, Glow, Opacity);\n'
            'Glow = AcFireTint(Glow, Tint);', dict(
                **graph.wake_wind(pixel=True), Anchor=graph.anchor(),
                # The wind is the world's; the box turns with its fixture.
                BoxYawCos=graph.scalar('BoxYawCos', 1.), BoxYawSin=graph.scalar('BoxYawSin', 0.),
                Tint=(graph.tint(), 'RGBA'),
                # Above 1 a small flame burns hotter: its core whiter, its edges barely changed.
                Heat=graph.scalar('Heat', 1.),
                Local=mesh_position(material, position), CameraLocal=mesh_position(material, camera),
                # The box's own size: a rotated fixture's world bounds would be larger.
                BoxSize=(graph.node(unreal.MaterialExpressionVectorParameter, parameter_name='BoxSize',
                                    default_value=unreal.LinearColor(145, 125, 170, 0)), 'RGB'),
                SceneDepth=graph.node(unreal.MaterialExpressionSceneDepth),
                PixelDepth=graph.node(unreal.MaterialExpressionPixelDepth),
                Facing=graph.node(unreal.MaterialExpressionTwoSidedSign), Time=graph.clock(VOLUME_LOOP_SECONDS),
                Width=graph.scalar('Width', 100.), Depth=graph.scalar('Depth', 86.),
                FlameHeight=graph.scalar('FlameHeight', 110.), Seed=graph.scalar('Seed', 0.),
                Loop=graph.node(unreal.MaterialExpressionConstant, r=VOLUME_LOOP_SECONDS)),
            (('Glow', 3), ('Opacity', 1)))
        graph.emissive(surface['Glow'], pulse=True)
        graph.opacity(surface['Opacity'])
    return _finish(graph, compiled, 'M_AcFireVolume')


def build_tongue(fire, motion):
    material = _material('M_AcFireTongue')
    with batch(material) as compiled:
        graph = _Graph(material, unreal.BlendMode.BLEND_TRANSLUCENT)
        quiet(material, 'has_pixel_animation', True)
        local = graph.node(unreal.MaterialExpressionPreSkinnedPosition)
        width, height = graph.scalar('CardWidth', 90.), graph.scalar('CardHeight', 180.)
        flame_height = graph.scalar('FlameHeight', 110.)
        offset = graph.custom(
            'float3 Offset = AcFireTongueOffset(CameraWorld, Anchor, VertexWorld, LocalVertex.xy, CardWidth, CardHeight, '
            'BaseHeight, FlameHeight, AcFireWakeWind(AcFireFlameWind(WindXY.xy, ReducedMotion, WindExposure, PhaseOffset.xy, '
            'SnowBlend, Anchor + WorldOrigin.xyz, GameTime), Wake, ReducedMotion));', dict(
                **graph.wake_wind(), CameraWorld=graph.node(unreal.MaterialExpressionCameraPositionWS),
                Anchor=graph.anchor(), VertexWorld=graph.node(unreal.MaterialExpressionWorldPosition),
                LocalVertex=local, CardWidth=width, CardHeight=height, BaseHeight=graph.scalar('BaseHeight', 0.),
                FlameHeight=flame_height), (('Offset', 3),))
        editing.connect_material_property(offset['Offset'], '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        surface = graph.custom(
            'float3 Glow; float Opacity;\n'
            'AcFireTongue(Fire, FireSampler, Motion, MotionSampler, LocalPixel.xy, Time * Playback, CardWidth, Phase, '
            'MotionScale, BaseFade, Heat, Glow, Opacity);\n'
            'Glow = AcFireTint(Glow, Tint);', dict(
                Tint=(graph.tint(), 'RGBA'),
                Heat=graph.scalar('Heat', 1.),
                LocalPixel=graph.interpolated(local), Time=graph.clock(CLOCK_SECONDS), CardWidth=width,
                # Below 1 a small flame runs calmer than its Froude rate (a torch, not a tiny bonfire).
                Playback=graph.scalar('Playback', 1.),
                Phase=graph.scalar('Phase', 0.), MotionScale=graph.scalar('MotionScale', TONGUE_MOTION_SCALE),
                BaseFade=graph.scalar('BaseFade', .3),
                Fire=graph.node(unreal.MaterialExpressionTextureObject, texture=fire),
                Motion=graph.node(unreal.MaterialExpressionTextureObject, texture=motion)),
            (('Glow', 3), ('Opacity', 1)))
        graph.emissive(surface['Glow'], pulse=True)
        graph.opacity(surface['Opacity'], fade_cm=6.)
    return _finish(graph, compiled, 'M_AcFireTongue')


def build_ember():
    material = _material('M_AcFireEmber')
    with batch(material) as compiled:
        graph = _Graph(material, unreal.BlendMode.BLEND_ADDITIVE)
        local = graph.node(unreal.MaterialExpressionPreSkinnedPosition)
        vertex = graph.custom(
            'float3 Offset; float3 Varying;\n'
            'float3 Gusts = AcFireGustsUp(WindXY.xy, ReducedMotion, PhaseOffset.xy, SnowBlend, Anchor + WorldOrigin.xyz, '
            'GameTime, AcFireEmberGustClimb);\n'
            'AcFireEmber(InstanceRandom, Time, CameraWorld, Anchor, VertexWorld, LocalVertex.xy, Width, Depth, FlameHeight, '
            'Size, Share, Rise, Ceiling, Pop, PopPeriod, PopChance, FireSeed, '
            'AcFireWakeWind(AcFireWind(WindXY.xy, ReducedMotion, WindExposure), Wake, ReducedMotion), Gusts, Offset, '
            'Varying);', dict(
                **graph.wake_wind(),
                InstanceRandom=graph.node(unreal.MaterialExpressionPerInstanceRandom), Time=graph.clock(CLOCK_SECONDS),
                CameraWorld=graph.node(unreal.MaterialExpressionCameraPositionWS), Anchor=graph.anchor(),
                VertexWorld=graph.node(unreal.MaterialExpressionWorldPosition), LocalVertex=local,
                Width=graph.scalar('Width', 100.), Depth=graph.scalar('Depth', 86.),
                FlameHeight=graph.scalar('FlameHeight', 110.), Size=graph.scalar('Size', 3.2),
                Share=graph.scalar('Share', 1.), Rise=graph.scalar('Rise', 1.6), Ceiling=graph.scalar('Ceiling', 100000.),
                Pop=graph.scalar('Pop', 0.), PopPeriod=graph.scalar('PopPeriod', 8.8),
                PopChance=graph.scalar('PopChance', .75), FireSeed=graph.scalar('FireSeed', 0.)),
            (('Offset', 3), ('Varying', 3)))
        editing.connect_material_property(vertex['Offset'], '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        pixel = graph.custom('float3 Glow = AcFireTint(AcFireEmberGlow(Corner.xy, Varying), Tint) * Brightness;', dict(
            Tint=(graph.tint(), 'RGBA'),
            Corner=graph.interpolated(local), Varying=graph.interpolated(vertex['Varying']),
            Brightness=graph.scalar('Brightness', 2.6)), (('Glow', 3),))
        graph.emissive(pixel['Glow'])
    return _finish(graph, compiled, 'M_AcFireEmber')


def build_smoke():
    material = _material('M_AcFireSmoke')
    with batch(material) as compiled:
        graph = _Graph(material, unreal.BlendMode.BLEND_TRANSLUCENT)
        local = graph.node(unreal.MaterialExpressionPreSkinnedPosition)
        width, height = graph.scalar('CardWidth', 120.), graph.scalar('CardHeight', 300.)
        speed = graph.scalar('Speed', .6)
        # A gust climbs the plume in the time its smoke takes to rise (AcFireSmoke's flow moves 2.4 cards at Speed).
        vertex = graph.custom(
            'float3 Offset; float3 Bend;\n'
            'float3 Gusts = AcFireGustsUp(WindXY.xy, ReducedMotion, PhaseOffset.xy, SnowBlend, Anchor + WorldOrigin.xyz, '
            'GameTime, 2.4 / max(.05, Speed));\n'
            'AcFireSmokeCard(CameraWorld, Anchor, VertexWorld, LocalVertex.xy, CardWidth, CardHeight, '
            'AcFireWakeWind(AcFireWind(WindXY.xy, ReducedMotion, WindExposure), Wake, ReducedMotion), Gusts, Offset, '
            'Bend);', dict(
                **graph.wake_wind(), CameraWorld=graph.node(unreal.MaterialExpressionCameraPositionWS),
                Anchor=graph.anchor(), VertexWorld=graph.node(unreal.MaterialExpressionWorldPosition),
                LocalVertex=local, CardWidth=width, CardHeight=height, Speed=speed),
            (('Offset', 3), ('Bend', 3), ('Gusts', 3)))
        editing.connect_material_property(vertex['Offset'], '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        surface = graph.custom(
            'float3 Glow; float Opacity;\n'
            'AcFireSmoke(LocalPixel.xy, Time, Speed, Phase, Density, CardWidth, CardHeight, Bend, Gusts, Glow, Opacity);', dict(
                LocalPixel=graph.interpolated(local), Time=graph.clock(CLOCK_SECONDS), CardWidth=width,
                CardHeight=height, Bend=graph.interpolated(vertex['Bend']), Gusts=graph.interpolated(vertex['Gusts']),
                Speed=speed, Phase=graph.scalar('Phase', 0.), Density=graph.scalar('Density', .7)),
            (('Glow', 3), ('Opacity', 1)))
        graph.emissive(surface['Glow'])
        graph.opacity(surface['Opacity'], fade_cm=20.)
    return _finish(graph, compiled, 'M_AcFireSmoke')


def build_haze():
    material = _material('M_AcFireHaze')
    with batch(material) as compiled:
        graph = _Graph(material, unreal.BlendMode.BLEND_TRANSLUCENT)
        surface = graph.custom(
            'float3 Glow; float Opacity;\nAcFireHaze(LocalPixel.xy, Time, Speed, Density, Glow, Opacity);', dict(
                LocalPixel=graph.interpolated(graph.node(unreal.MaterialExpressionPreSkinnedPosition)),
                Time=graph.clock(CLOCK_SECONDS), Speed=graph.scalar('Speed', .25), Density=graph.scalar('Density', 1.)),
            (('Glow', 3), ('Opacity', 1)))
        graph.emissive(surface['Glow'])
        graph.opacity(surface['Opacity'], fade_cm=30.)
    return _finish(graph, compiled, 'M_AcFireHaze')


def build_burst():
    # The fire geyser's puffs (#3708) on the game's own particle cards: UAcParticleComponent
    # writes each puff's distance fade (custom data 2), age (4) and whether it bursts from a dungeon
    # vent (6); the puff fades over its life here.
    material = _material('M_AcFireBurst')
    with batch(material) as compiled:
        graph = _Graph(material, unreal.BlendMode.BLEND_TRANSLUCENT)
        data = {}
        for name, index, value in (('ParticleOpacity', 2, 1.), ('BurstAge', 4, 0.), ('BurstVent', 6, 0.)):
            data[name] = graph.scalar(name, value)
            quiet(data[name], 'use_custom_primitive_data', True)
            quiet(data[name], 'primitive_data_index', index)
        surface = graph.custom(
            'float3 Glow; float Opacity;\n'
            'AcFireBurst(float2(Uv.x * 2 - 1, 1 - Uv.y * 2), World, Time, Age, Vent, Glow, Opacity);\n'
            'Opacity *= ParticleOpacity;', dict(
                Uv=graph.node(unreal.MaterialExpressionTextureCoordinate),
                World=graph.node(unreal.MaterialExpressionWorldPosition), Time=graph.clock(CLOCK_SECONDS),
                Age=data['BurstAge'], Vent=data['BurstVent'], ParticleOpacity=data['ParticleOpacity']),
            (('Glow', 3), ('Opacity', 1)))
        graph.emissive(surface['Glow'])
        graph.opacity(surface['Opacity'], fade_cm=40.)
    return _finish(graph, compiled, 'M_AcFireBurst')


def build_flames():
    """Rebuild the flame materials (volume, tongue, ember) over the saved flipbooks, leaving the
    textures and the smoke, haze and burst materials as saved."""
    require_no_play_session('Building the fire flames')
    fire, motion = (unreal.load_asset(ROOT + '/' + name) for name in ('T_AcFireFlipbook', 'T_AcFireFlipbookMotion'))
    if not fire or not motion:
        raise RuntimeError('Build the whole fire kit first')
    built = [build_volume(), build_tongue(fire, motion), build_ember()]
    print('FIREKIT_BUILT', [asset.get_name() for asset in built])


def build_wind():
    """Rebuild the materials that read the wind (flame, tongue, ember, smoke), leaving the rest as saved."""
    require_no_play_session('Building the fire wind materials')
    fire, motion = (unreal.load_asset(ROOT + '/' + name) for name in ('T_AcFireFlipbook', 'T_AcFireFlipbookMotion'))
    if not fire or not motion:
        raise RuntimeError('Build the whole fire kit first')
    built = [build_volume(), build_tongue(fire, motion), build_ember(), build_smoke()]
    print('FIREKIT_BUILT', [asset.get_name() for asset in built])


def build():
    require_no_play_session('Building the fire kit')
    fire = _texture('fire-flipbook.png', 'T_AcFireFlipbook')
    motion = _texture('fire-flipbook-motion.png', 'T_AcFireFlipbookMotion')
    built = [build_volume(), build_tongue(fire, motion), build_ember(), build_smoke(), build_haze(), build_burst()]
    print('FIREKIT_BUILT', [asset.get_name() for asset in built + [fire, motion]])


if __name__ == '__main__':
    if sys.argv[1:] == ['flames']:
        build_flames()
    elif sys.argv[1:] == ['wind']:
        build_wind()
    elif sys.argv[1:] == ['burst']:
        require_no_play_session('Building the fire burst')
        print('FIREKIT_BUILT', [build_burst().get_name()])
    elif sys.argv[1:] == ['volume']:
        require_no_play_session('Building the fire volume')
        print('FIREKIT_BUILT', [build_volume().get_name()])
    else:
        build()
