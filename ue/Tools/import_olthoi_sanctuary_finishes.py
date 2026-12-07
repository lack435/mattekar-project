"""Save the three Sanctuary finishes from the accepted hive donors outside PIE."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import olthoi_hive_materials as hive
from import_cottage_props import promote
from material_graph_edit import batch, interpolated, mesh_position, quiet, require_no_play_session, surface_node
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/'
DEST = ROOT + 'OlthoiWideRoomSpines/'
SOURCE = hive.SOURCE.parent / 'OlthoiWideRoomSpines/Sanctuary'
EDIT = unreal.MaterialEditingLibrary


def lit_finish(donor, shader, output, anchor, parameters):
    assets = unreal.AssetToolsHelpers.get_asset_tools()
    path, name = assets.create_unique_asset_name('/Game/Developers/OlthoiGalleryImport/M_Sanctuary', '')
    material = assets.duplicate_asset(name, path.rsplit('/', 1)[0], unreal.load_asset(ROOT + donor))
    node = EDIT.get_material_property_input_node(material, unreal.MaterialProperty.MP_BASE_COLOR)
    body = node.get_editor_property('code')
    if body.count(anchor) != 1:
        raise RuntimeError('Missing surface output on ' + donor)
    with batch(material) as build:
        pin = unreal.CustomOutput()
        pin.set_editor_property('output_name', output)
        pin.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        node.set_editor_property('additional_outputs', [*node.get_editor_property('additional_outputs'), pin])
        for parameter, default in parameters.items():
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', parameter)
            node.set_editor_property('inputs', [*node.get_editor_property('inputs'), pin])
            scalar = EDIT.create_material_expression(material, unreal.MaterialExpressionScalarParameter)
            quiet(scalar, 'parameter_name', parameter)
            quiet(scalar, 'default_value', default)
            hive.node_link(EDIT, scalar, node, parameter)
        quiet(node, 'code', body.replace(anchor, (SOURCE/shader).read_text(encoding='ascii')+'\n'+anchor))
        if not EDIT.connect_material_property(node, output, unreal.MaterialProperty.MP_EMISSIVE_COLOR):
            raise RuntimeError('Cannot attach ' + output)
    if build.errors:
        raise RuntimeError(str(build.errors))
    return exempt(material, 'interior')


def wall_film():
    # Reuse the existing ribbon displacement, including phase, settling and reduced motion.
    donor = unreal.load_asset(ROOT+'OlthoiHive/M_CornerB_gel')
    attrs = EDIT.get_material_property_input_node(donor, unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES)
    inputs = EDIT.get_inputs_for_material_expression(donor, attrs)
    wpo = inputs[list(EDIT.get_material_expression_input_names(attrs)).index('WorldPositionOffset')]
    material = unreal.new_object(unreal.Material)
    copied = {}

    def copy(expression):
        if expression not in copied:
            clone = EDIT.duplicate_material_expression(material, None, expression)
            copied[expression] = clone
            pins = EDIT.get_material_expression_input_names(expression)
            for pin, src in zip(pins, EDIT.get_inputs_for_material_expression(donor, expression), strict=True):
                if src:
                    out = EDIT.get_input_node_output_name_for_material_expression(expression, src)
                    hive.node_link(EDIT, (copy(src), out or ''), clone, str(pin))
        return copied[expression]

    def node(kind):
        return EDIT.create_material_expression(material, kind)

    with batch(material) as build:
        quiet(material, 'shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
        quiet(material, 'blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
        quiet(material, 'used_with_instanced_static_meshes', True)
        uv = node(unreal.MaterialExpressionTextureCoordinate)
        position = interpolated(material, mesh_position(material, node(unreal.MaterialExpressionWorldPosition)))
        normal = interpolated(material, node(unreal.MaterialExpressionVertexNormalWS))
        field = (hive.RECIPES/'olthoi-wet-hero-v1/common.hlsl').read_text(encoding='ascii').split('HeroSurfaceField Hero;')[0]
        body = (SOURCE/'wall_gel_shader.hlsl').read_text(encoding='ascii')
        body = field + '\nHeroSurfaceField Gel;\nfloat WallMucusGain=10.;\nfloat3 MkWallEmission;\n' + body
        body += '\nfloat3 Glow=MkWallEmission*lerp(.48,1.,sqrt(saturate(abs(dot(normalize(N),normalize(View))))));'
        glow = surface_node(material, body, dict(Model=position, UV=uv, N=normal, View=node(unreal.MaterialExpressionCameraVectorWS)), [('Glow',3)])
        if not (EDIT.connect_material_property(copy(wpo), '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
                and EDIT.connect_material_property(glow['Glow'], '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)):
            raise RuntimeError('Cannot bind the Sanctuary gel film')
    if build.errors:
        raise RuntimeError(str(build.errors))
    return exempt(material, 'emissive')


def build():
    require_no_play_session('Saving Sanctuary finishes')
    manifest = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if manifest['spdx_license'] != 'MIT' or manifest['schema'] != 'mattekar.olthoi-sanctuary-finish.v1':
        raise ValueError('Unexpected Sanctuary payload')
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE/name).read_text(encoding='ascii').encode('ascii')).hexdigest() != digest:
            raise ValueError('Sanctuary payload mismatch: ' + name)
    promote(lit_finish('OlthoiTunnel/M_floor','spine_glow.hlsl','MkSpineEmission','MkOutNormal=Normal;',
                       dict(SpineGlowGain=25., JambRise=0.)), DEST+'M_canopy_spine')
    promote(lit_finish('OlthoiGallery/M_tissue','mucus_glow.hlsl','MkMucusEmission','MkOutOpacity=TissueOpacity;',
                       dict(MucusGain=22.)), DEST+'M_bank_gel')
    promote(wall_film(), DEST+'M_wall_gel_film')
    print('SANCTUARY_FINISHES_SAVED')


if __name__ == '__main__':
    build()
