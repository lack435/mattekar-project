"""Import the accepted authored paving; no private checkout or retail art inputs."""
import json
from pathlib import Path
import unreal
from material_graph_edit import clear_expressions
import surface_weather_graph as swg

ROOT = '/Game/Mattekar/RuntimeContent'


def build(*, rebuild_meshes=True):
    payload = json.loads((Path(__file__).resolve().parents[1] /
        'SourceArt/Mattekar/Rendition/Holtburg/holtburg-physical-road.json').read_text())
    if payload['schema'] != 'mattekar.authored-holtburg-roads.v1' or len(payload['meshes']) != 64:
        raise ValueError('Invalid Holtburg paving payload')
    mel = unreal.MaterialEditingLibrary
    assets = unreal.AssetToolsHelpers.get_asset_tools()
    mat = unreal.load_asset(ROOT + '/M_AcHoltburgRoadStone')
    if mat:
        clear_expressions(mat)
    else:
        mat = assets.create_asset('M_AcHoltburgRoadStone', ROOT,
                                  unreal.Material, unreal.MaterialFactoryNew())
    def expr(cls):
        return mel.create_material_expression(mat, cls)
    uv = expr(unreal.MaterialExpressionTextureCoordinate)
    tint = expr(unreal.MaterialExpressionVertexColor)
    edge = expr(unreal.MaterialExpressionPerInstanceCustomData)
    edge.set_editor_property('data_index', 0)
    color = expr(unreal.MaterialExpressionCustom)
    color.set_editor_property('description', 'Authored weathered paving stone')
    color.set_editor_property('code', payload['surface_code'])
    color.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for key in ('UV', 'Tint', 'Edge'):
        entry = unreal.CustomInput()
        entry.set_editor_property('input_name', key)
        inputs.append(entry)
    color.set_editor_property('inputs', inputs)
    mel.connect_material_expressions(uv, '', color, 'UV')
    mel.connect_material_expressions(tint, '', color, 'Tint')
    mel.connect_material_expressions(edge, '', color, 'Edge')
    rough = expr(unreal.MaterialExpressionConstant)
    rough.set_editor_property('r', .9)
    swg.compose_wet_only(mat, color, '', ROOT + '/MF_AcSurfaceWeather',
                        ROOT + '/MPC_AcWorld', ROOT + '/T_AcCoverageDefault',
                        dry_roughness_source=rough)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat)
    if not rebuild_meshes:
        unreal.log('Holtburg physical paving material rebuilt; existing meshes retained')
        return
    def vertex_color(values):
        # The mesh builder encodes linear input to sRGB bytes. Undo that transfer
        # so VertexColor sees the exact values accepted in the in-world study.
        def linear(v):
            return v / 12.92 if v <= .04045 else ((v + .055) / 1.055) ** 2.4
        return unreal.LinearColor(*(linear(v) for v in values[:3]), values[3])
    for index, part in enumerate(payload['meshes']):
        name = f'SM_HoltburgRoadStone{index:02d}'
        path = ROOT + '/HoltburgRoads/' + name
        if unreal.EditorAssetLibrary.does_asset_exist(path):
            if not unreal.EditorAssetLibrary.delete_asset(path):
                raise RuntimeError(f'Could not replace {path}')
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in part['vertices']], part['triangles'],
            [vertex_color(c) for c in part['colors']],
            [unreal.Vector2D(*uv) for uv in part['uvs']], mat, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh or not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError(f'Could not build/save {path}')
    unreal.log('Holtburg physical paving imported: 64 authored stone meshes')


if __name__ == '__main__':
    build()
