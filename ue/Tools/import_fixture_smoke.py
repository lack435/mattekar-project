"""Save the four fixture smoke volumes and the shared incandescent cinder."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session
from material_weather_intent import exempt
from precision_field import add_world_position_cm

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/FixtureSmoke'
ROOT = '/Game/Mattekar/Rendition/WorldArt/FixtureSmoke'


def make_material(m, oven, crucible=None):
    quiet(m, 'blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    quiet(m, 'two_sided', True)
    quiet(m, 'disable_depth_test', True)
    quiet(m, 'translucency_lighting_mode', u.TranslucencyLightingMode.TLM_VOLUMETRIC_NON_DIRECTIONAL)
    if not (oven or crucible):
        # The season grade is a post process material after depth of field. With no depth of field (character select,
        # first person, the setting off) the engine adds After DOF translucency on top of it, so at a low winter sun
        # the smoke kept its ungraded blue against a gold sky (#10065). Before DOF it is graded with the sky.
        quiet(m, 'translucency_pass', u.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    edit = u.MaterialEditingLibrary

    def node(kind):
        return edit.create_material_expression(m, kind)

    def wire(src, dst, pin):
        if not edit.connect_material_expressions(src, '', dst, pin):
            raise RuntimeError('Cannot wire '+pin)

    def combine(kind, a, b):
        result = node(kind)
        wire(a, result, 'A')
        wire(b, result, 'B')
        return result

    def parameter(collection, name):
        result = node(u.MaterialExpressionCollectionParameter)
        result.set_editor_property('collection', collection)
        result.set_editor_property('parameter_name', name)
        return result

    weather = u.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWeather')
    origin = node(u.MaterialExpressionObjectPositionWS)
    relative = combine(u.MaterialExpressionSubtract, node(u.MaterialExpressionWorldPosition), origin)
    absolute = add_world_position_cm(lambda kind, x, y: edit.create_material_expression(m, kind, x, y),
                                     '/Game/Mattekar/RuntimeContent/MPC_AcWorld', 0, 0)
    bindings = dict(
        EyeRelative=combine(u.MaterialExpressionSubtract, node(u.MaterialExpressionCameraPositionWS), origin),
        SurfaceRelative=relative,
        AbsoluteXY=combine(u.MaterialExpressionSubtract, absolute, relative),
        Wind=parameter(weather, 'BiomeWind'), PhaseOffset=parameter(weather, 'WindPhaseOffset'),
        Snow=parameter(weather, 'SnowWindBlend'), Time=node(u.MaterialExpressionTime),
        ToEye=node(u.MaterialExpressionCameraVectorWS), Face=node(u.MaterialExpressionTwoSidedSign),
        PixelZ=node(u.MaterialExpressionPixelDepth), Depth=node(u.MaterialExpressionSceneDepth))
    for age in (2, 4, 6, 8):
        key = 'WindPast' + str(age)
        value = node(u.MaterialExpressionVectorParameter)
        value.set_editor_property('parameter_name', key)
        bindings[key] = value
    shader = node(u.MaterialExpressionCustom)
    shader.set_editor_property('include_file_paths', ['/Plugin/AcBridge/Private/AcWindField.ush'])
    shader.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT1)
    code = (SOURCE / ('crucible.hlsl' if crucible else 'plume.hlsl')).read_text(encoding='ascii')
    shader.set_editor_property('code', 'const bool oven = '+('true' if oven else 'false')+';\n'+code)
    tone = u.CustomOutput()
    tone.set_editor_property('output_name', 'Ash')
    tone.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT1)
    shader.set_editor_property('additional_outputs', [tone])
    pins = []
    for name in bindings:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', name)
        pins.append(pin)
    shader.set_editor_property('inputs', pins)
    for name, value in bindings.items():
        wire(value, shader, name)
    color = node(u.MaterialExpressionConstant3Vector)
    color.set_editor_property('constant', u.LinearColor(.52,.53,.54,1))
    if oven or crucible:
        soot = node(u.MaterialExpressionConstant3Vector)
        base, ash = (.032,.039,.049), (.145,.173,.212)
        if crucible == 'salvaging':
            base, ash = (.016,.013,.011), (.19,.18,.17)
        elif crucible == 'alchemy':
            base, ash = (.018,.027,.022), (.17,.20,.19)
        soot.set_editor_property('constant', u.LinearColor(*base,1))
        color.set_editor_property('constant', u.LinearColor(*ash,1))
        mix = node(u.MaterialExpressionLinearInterpolate)
        wire(soot, mix, 'A')
        wire(color, mix, 'B')
        if not edit.connect_material_expressions(shader, 'Ash', mix, 'Alpha'):
            raise RuntimeError('Cannot wire suspended ash tone')
        color = mix
    opacity = shader
    if not (oven or crucible):
        # A pale winter sky washed the light chimney smoke out (#7944). In Winter (MPC_AcWorld.SeasonWinter, so it
        # eases with the season) the smoke cools a little greyer and thickens, reading at least as well as summer's.
        winter = parameter(u.load_asset('/Game/Mattekar/RuntimeContent/MPC_AcWorld'), 'SeasonWinter')
        cold = node(u.MaterialExpressionConstant3Vector)
        cold.set_editor_property('constant', u.LinearColor(.42, .44, .47, 1))
        tone = node(u.MaterialExpressionLinearInterpolate)
        wire(color, tone, 'A')
        wire(cold, tone, 'B')
        wire(winter, tone, 'Alpha')
        color = tone
        thicken = node(u.MaterialExpressionCustom)
        thicken.set_editor_property('output_type', u.CustomMaterialOutputType.CMOT_FLOAT1)
        thicken.set_editor_property('code', 'return 1.0 - pow(saturate(1.0 - Opacity), 1.0 + 2.5 * saturate(Winter));')
        pins = []
        for name in ('Opacity', 'Winter'):
            pin = u.CustomInput()
            pin.set_editor_property('input_name', name)
            pins.append(pin)
        thicken.set_editor_property('inputs', pins)
        wire(shader, thicken, 'Opacity')
        wire(winter, thicken, 'Winter')
        opacity = thicken
    if not (edit.connect_material_property(opacity, '', u.MaterialProperty.MP_OPACITY)
            and edit.connect_material_property(color, '', u.MaterialProperty.MP_BASE_COLOR)):
        raise RuntimeError('Cannot wire chimney surface')
    return m


def make_cinder(material):
    quiet(material, 'shading_model', u.MaterialShadingModel.MSM_UNLIT)
    edit = u.MaterialEditingLibrary
    color = edit.create_material_expression(material, u.MaterialExpressionVectorParameter)
    color.set_editor_property('parameter_name', 'Incandescence')
    color.set_editor_property('default_value', u.LinearColor(5., 1.1, .09, 1.))
    if not edit.connect_material_property(color, '', u.MaterialProperty.MP_EMISSIVE_COLOR):
        raise RuntimeError('Cannot wire cinder emission')
    return material


def build():
    require_no_play_session('Importing fixture smoke')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_bytes()).hexdigest() != digest:
            raise ValueError('Fixture smoke payload mismatch: ' + name)
    for name, crucible in (('M_Chimney', None), ('M_CookingOven', None),
                           ('M_SalvagingForge', 'salvaging'), ('M_AlchemyForge', 'alchemy'),
                           ('M_ForgeCinder', None)):
        material = u.EditorAssetLibrary.load_asset(ROOT+'/'+name) if u.EditorAssetLibrary.does_asset_exist(ROOT+'/'+name) else None
        if not material:
            material = u.AssetToolsHelpers.get_asset_tools().create_asset(name, ROOT, u.Material, u.MaterialFactoryNew())
        with batch(material) as graph:
            clear_expressions(material)
            if name == 'M_ForgeCinder':
                make_cinder(material)
            else:
                make_material(material, name == 'M_CookingOven', crucible)
        if graph.errors:
            raise RuntimeError(f'Cannot compile {name}: {graph.errors}')
        exempt(material, 'particle')
        errors = u.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors or not u.EditorAssetLibrary.save_loaded_asset(material, only_if_is_dirty=False):
            raise RuntimeError(f'Cannot save {name}: {errors}')


if __name__ == '__main__':
    build()
