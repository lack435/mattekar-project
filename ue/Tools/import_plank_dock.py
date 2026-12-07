"""Rebuild the saved oak and fieldstone dock kit from public SourceArt outside PIE."""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import authored_roof_weather as weather
from import_cottage_props import promote, require, save, set_reduced_lods
from material_graph_edit import batch, quiet, require_no_play_session

ROOT = '/Game/Mattekar/Rendition/WorldArt/Docks/'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Docks'
EDIT = unreal.MaterialEditingLibrary


def material():
    mat = unreal.new_object(unreal.Material)

    def node(kind):
        return EDIT.create_material_expression(mat, kind)

    def parameter(name, index):
        value = node(unreal.MaterialExpressionScalarParameter)
        quiet(value, 'parameter_name', name)
        quiet(value, 'use_custom_primitive_data', True)
        quiet(value, 'primitive_data_index', index)
        return value

    def texture(path):
        sample = node(unreal.MaterialExpressionTextureSample)
        sample.texture = require('/Game/Mattekar/Rendition/' + path)
        sample.sampler_type = unreal.MaterialSamplerType.SAMPLERTYPE_COLOR
        return sample

    def custom(code, inputs):
        expr = node(unreal.MaterialExpressionCustom)
        pins = []
        for name in inputs:
            pin = unreal.CustomInput()
            quiet(pin, 'input_name', name)
            pins.append(pin)
        expr.set_editor_property('inputs', pins)
        quiet(expr, 'output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
        quiet(expr, 'code', code)
        for name, (source, output) in inputs.items():
            if not EDIT.connect_material_expressions(source, output, expr, name):
                raise ValueError('Cannot connect dock material input ' + name)
        return expr

    with batch(mat) as graph:
        quiet(mat, 'used_with_instanced_static_meshes', True)
        quiet(mat, 'two_sided', True)
        color = node(unreal.MaterialExpressionVertexColor)
        local = node(unreal.MaterialExpressionLocalPosition)
        finish = custom((SOURCE / 'dock-finish.hlsl').read_text(encoding='ascii'), {
            'Oak': (texture('Holtburg/Tavern/T_Board_wall_base'), 'RGB'),
            'Stone': (texture('WorldArt/Sho/Smith/T_stone_grain_base'), 'RGB'),
            'C': (color, ''), 'Height': (color, 'A'), 'P': (local, ''),
            'Bay': (parameter('Bay', 24), ''), 'Edge': (parameter('ShoreEdge', 25), ''),
        })
        roughness = node(unreal.MaterialExpressionConstant)
        quiet(roughness, 'r', .8)
        fit = custom('return float3(-Trim*saturate(1.-abs(P.x-EndX)/22.)*(1.-step(.5,Rock)),0,0);', {
            'P': (local, ''), 'Rock': (color, 'B'), 'Trim': (parameter('TrimCm', 26), ''),
            'EndX': (parameter('EndCm', 27), ''),
        })
        world_offset = node(unreal.MaterialExpressionTransform)
        quiet(world_offset, 'transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        quiet(world_offset, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        assert EDIT.connect_material_expressions(fit, '', world_offset, '')
        for expr, prop in ((finish, 'BASE_COLOR'), (roughness, 'ROUGHNESS'), (world_offset, 'WORLD_POSITION_OFFSET')):
            assert EDIT.connect_material_property(expr, '', getattr(unreal.MaterialProperty, 'MP_' + prop))
        weather.compose_exterior(mat, {'response': weather.OAK})
    if graph.errors:
        raise RuntimeError(str(graph.errors))
    return promote(mat, ROOT + 'M_dock')


def build():
    require_no_play_session('Importing plank docks')
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Dock payload mismatch: ' + name)
    finish = material()
    for role in ('ramp', 'landing', 'section', 'end'):
        geometry = json.loads((SOURCE / (role + '.mesh.json')).read_text(encoding='ascii'))
        path = ROOT + 'SM_dock_' + role
        if unreal.EditorAssetLibrary.does_asset_exist(path):
            require(path)
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in geometry['vertices']], geometry['triangles'],
            [unreal.LinearColor(*c) for c in geometry['colors']],
            [unreal.Vector2D(*uv) for uv in geometry['uvs']], finish, path)
        if not mesh:
            raise RuntimeError('Could not import ' + role)
        set_reduced_lods(mesh, ((1, 1), (.65, .35), (.35, .12), (.18, .04)))
        save(mesh)


if __name__ == '__main__':
    build()
