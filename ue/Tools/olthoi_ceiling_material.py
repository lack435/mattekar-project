"""Build the accepted fungal gill material from the public ceiling payload."""
from pathlib import Path
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from material_graph_edit import batch, quiet, surface_node, require_no_play_session
from material_weather_intent import exempt
from precision_field import add_world_position_cm

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiCeiling'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiCeiling/'


def add_wind(material, uv):
    editing = unreal.MaterialEditingLibrary
    def expression(kind, x, y):
        return editing.create_material_expression(material, kind, x, y)
    position = add_world_position_cm(expression, '/Game/Mattekar/RuntimeContent/MPC_AcWorld', -1200, 800)
    bindings = dict(UV=uv, Position=position,
                    Time=editing.create_material_expression(material, unreal.MaterialExpressionTime))
    for collection_name, parameters in (
            ('Weather', dict(Wind='BiomeWind', Reduced='BiomeReducedMotion',
                             PhaseOffset='WindPhaseOffset', SnowWind='SnowWindBlend')),):
        collection = unreal.load_asset('/Game/Mattekar/RuntimeContent/MPC_Ac'+collection_name)
        if not collection:
            raise RuntimeError('Missing gill wind collection '+collection_name)
        for pin, parameter in parameters.items():
            value = editing.create_material_expression(material, unreal.MaterialExpressionCollectionParameter)
            value.set_editor_property('collection', collection)
            value.set_editor_property('parameter_name', parameter)
            bindings[pin] = value
    node = surface_node(material, (SOURCE/'gill_wind.hlsl').read_text(encoding='ascii'),
                        bindings, (('Offset', 3),))['Offset']
    quiet(node, 'include_file_paths', ['/Plugin/AcBridge/Private/AcWindField.ush'])
    if not editing.connect_material_property(node, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot bind saved gill wind motion')


def create():
    require_no_play_session('Save gallery gill material')
    existing = unreal.load_asset(ROOT+'M_gills')
    if existing:
        return existing
    layout = json.loads((SOURCE/'layout.json').read_text(encoding='ascii'))
    editing = unreal.MaterialEditingLibrary
    material = unreal.new_object(unreal.Material)
    with batch(material) as compiled:
        quiet(material, 'used_with_instanced_static_meshes', True)
        quiet(material, 'tangent_space_normal', False)
        quiet(material, 'two_sided', True)
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_SUBSURFACE)
        fields = editing.create_material_expression(material, unreal.MaterialExpressionVertexColor)
        clock = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        quiet(clock, 'parameter_name', 'OrganTime')
        quiet(clock, 'default_value', 0.)
        glow = editing.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
        quiet(glow, 'parameter_name', 'GillGlow')
        quiet(glow, 'default_value', layout['glow'])
        tint = editing.create_material_expression(material, unreal.MaterialExpressionVectorParameter)
        quiet(tint, 'parameter_name', 'GillTint')
        quiet(tint, 'default_value', unreal.LinearColor(*layout['tint'], 1.))
        bindings = dict(UV=editing.create_material_expression(material, unreal.MaterialExpressionTextureCoordinate),
                        N=editing.create_material_expression(material, unreal.MaterialExpressionVertexNormalWS),
                        Core=(fields, 'A'), OrganTime=clock, GillGlow=glow, GillTint=tint)
        outputs = (('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Specular', 1),
                   ('AO', 1), ('Subsurface', 3), ('Opacity', 1), ('Emissive', 3))
        nodes = surface_node(material, (SOURCE/'gill_surface.hlsl').read_text(encoding='ascii'), bindings, outputs)
        properties = ('MP_BASE_COLOR', 'MP_NORMAL', 'MP_ROUGHNESS', 'MP_SPECULAR',
                      'MP_AMBIENT_OCCLUSION', 'MP_SUBSURFACE_COLOR', 'MP_OPACITY', 'MP_EMISSIVE_COLOR')
        for (name, _), prop in zip(outputs, properties):
            if not editing.connect_material_property(nodes[name], '', getattr(unreal.MaterialProperty, prop)):
                raise RuntimeError('Cannot bind saved fungal gill '+name)
        add_wind(material, bindings['UV'])
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    material = exempt(material, 'interior')
    save_material(material, ROOT+'M_gills', two_sided=True)
    return unreal.load_asset(ROOT+'M_gills')
