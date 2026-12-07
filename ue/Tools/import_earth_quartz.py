"""Save the two layers of the EarthTunnel quartz pocket from their authored fixture-local mesh."""
import json
import unreal

from import_earth_tunnel_materials import EARTH_ROOT, EARTH_SOURCE, asset_material, finish
from import_cottage_props import save
from material_graph_edit import batch, quiet, require_no_play_session, surface_node

ROOT = EARTH_ROOT + 'Quartz/'
SOURCE = EARTH_SOURCE / 'Quartz'


def material(layer, aggregate):
    result = asset_material(ROOT, 'M_' + layer)
    shell = layer == 'shell'
    edit = unreal.MaterialEditingLibrary
    with batch(result) as compiled:
        if shell:
            quiet(result, 'blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
            quiet(result, 'translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
        tint = edit.create_material_expression(result, unreal.MaterialExpressionVectorParameter)
        quiet(tint, 'parameter_name', 'MineralTint')
        quiet(tint, 'default_value', unreal.LinearColor.WHITE)
        tex = edit.create_material_expression(result, unreal.MaterialExpressionTextureObject)
        quiet(tex, 'texture', aggregate)
        heat = edit.create_material_expression(result, unreal.MaterialExpressionConstant)
        quiet(heat, 'r', 7.5 if shell else 34.)
        pins = dict(Tint=tint, Aggregate=tex, Heat=heat,
                    UV=edit.create_material_expression(result, unreal.MaterialExpressionTextureCoordinate))
        outputs = [('Colour', 3, 'BASE_COLOR'), ('Glow', 3, 'EMISSIVE_COLOR'), ('Micro', 3, 'NORMAL'),
                   ('Metal', 1, 'METALLIC'), ('Rough', 1, 'ROUGHNESS')]
        if shell:
            outputs.append(('Density', 1, 'OPACITY'))
        nodes = surface_node(result, (SOURCE / (layer + '.hlsl')).read_text('ascii'), pins,
                             [(name, size) for name, size, _ in outputs])
        for name, _, prop in outputs:
            if not edit.connect_material_property(nodes[name], '', getattr(unreal.MaterialProperty, 'MP_' + prop)):
                raise RuntimeError('Cannot bind quartz ' + name)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return finish(result, reason='glass' if shell else 'emissive')


def build():
    require_no_play_session('Save EarthTunnel quartz')
    data = json.loads((SOURCE / 'pocket.mesh.json').read_bytes())
    aggregate = unreal.load_asset(EARTH_ROOT + 'CutEarth/T_gravel_Color')
    if not aggregate:
        raise RuntimeError('Missing cut-earth aggregate')
    for layer in ('shell', 'inclusion'):
        part = data[layer]
        positions = [unreal.Vector(*p) for p in part['positions']]
        mesh = unreal.AcHoltburgPreviewLibrary.create_prop_mesh(
            positions, part['indices'], [unreal.LinearColor.WHITE] * len(positions),
            [unreal.Vector2D(*u) for u in part['uvs']], [unreal.Vector(*n) for n in part['normals']],
            material(layer, aggregate), ROOT + 'SM_' + layer)
        save(mesh)
