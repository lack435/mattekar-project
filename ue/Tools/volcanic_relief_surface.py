"""Foreground shelves use the terrain's world-space obsidian and weather owner."""

import importlib
import unreal
from material_graph_edit import clear_expressions
import precision_field


def build(tools, maps, runtime_root, coverage):
    import surface_weather_graph as weather
    import volcanic_material
    import volcanic_surface_sampling
    importlib.reload(volcanic_material)
    importlib.reload(volcanic_surface_sampling)
    mel = unreal.MaterialEditingLibrary
    name = 'M_AcVolcanicFractureSurface'
    mat = unreal.load_asset(f'{runtime_root}/{name}')
    if mat is None:
        mat = tools.create_asset(name, runtime_root, unreal.Material, unreal.MaterialFactoryNew())
    for prop in (unreal.MaterialProperty.MP_BASE_COLOR, unreal.MaterialProperty.MP_ROUGHNESS,
                 unreal.MaterialProperty.MP_SPECULAR, unreal.MaterialProperty.MP_NORMAL):
        mel.disconnect_material_property(mat, prop)
    clear_expressions(mat)

    def expr(kind):
        return mel.create_material_expression(mat, kind)

    def custom(description, sources, code, kind):
        node = expr(unreal.MaterialExpressionCustom)
        node.set_editor_property('description', description)
        node.set_editor_property('output_type', kind)
        inputs = []
        for key in sources:
            field = unreal.CustomInput()
            field.set_editor_property('input_name', key)
            inputs.append(field)
        node.set_editor_property('inputs', inputs)
        node.set_editor_property('code', code)
        for key, (source, pin) in sources.items():
            if not mel.connect_material_expressions(source, pin, node, key):
                raise RuntimeError('relief surface connection failed: ' + key)
        return node

    # Large-world absolute position (a float custom-node sum held it only to about half a
    # centimetre); the projection and samples subtract the centre from its exact form (#3975).
    absolute = precision_field.add_world_position_cm(
        lambda cls, x, y: mel.create_material_expression(mat, cls, x, y), f'{runtime_root}/MPC_AcWorld', 0, 0)
    center = expr(unreal.MaterialExpressionVectorParameter)
    center.set_editor_property('parameter_name', 'VolcanicGroundMaskCenterCm')
    center.set_editor_property('default_value', unreal.LinearColor(
        0xB9 * 19200 + 9600, -(0xEE * 19200 + 9600), 0, 0))
    normal = expr(unreal.MaterialExpressionVertexNormalWS)
    wall = custom('Relief steep-wall projection', {'N': (normal, '')},
                  'return (1-smoothstep(0.42,0.76,abs(N.z)))*0.86;',
                  unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    projection = custom('Caldera-centred relief coordinates',
                        {'P': (absolute, ''), 'Center': (center, '')},
                        'return WSDemote(WSSubtract(LWCP, WSPromote(float3(Center.xy, 0.0)))).xy;', unreal.CustomMaterialOutputType.CMOT_FLOAT2)

    def sample(parameter, path, uv, y, sampler, scale, alternate=False):
        return volcanic_surface_sampling.build_volcanic_sample(
            mat, parameter, path, uv, y, sampler, scale, absolute, normal, wall, center, alternate)

    color, fracture, surface, _, macro = volcanic_material.build(
        mat, 'VolcanicObsidian', maps, 0, (3.17, -8.41), projection, sample)
    rough = custom('Authored obsidian roughness', {'Surface': (surface, '')},
                   'return Surface.r;', unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    spec = custom('Terrain-matched per-plate glass',
                  {'Surface': (surface, ''), 'Macro': (macro, 'B')},
                  'float Glass=(1-smoothstep(0.20,0.52,Surface.r))*lerp(0.55,1.0,saturate(Macro)); '
                  'return lerp(0.03,0.52,saturate(Glass));',
                  unreal.CustomMaterialOutputType.CMOT_FLOAT1)
    weather.compose_wet_only(mat, color, '', f'{runtime_root}/MF_AcSurfaceWeather',
                            f'{runtime_root}/MPC_AcWorld', coverage,
                            dry_roughness_source=rough, dry_specular_source=spec)
    wet_normal = mel.get_material_property_input_node(mat, unreal.MaterialProperty.MP_NORMAL)
    combined = custom('Relief fracture and weather normals',
                      {'Fracture': (fracture, ''), 'Weather': (wet_normal, '')},
                      'return normalize(float3(Fracture.xy+Weather.xy,Fracture.z*Weather.z));',
                      unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    mel.connect_material_property(combined, '', unreal.MaterialProperty.MP_NORMAL)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('used_with_static_mesh', True)
    mel.recompile_material(mat)
    unreal.EditorAssetLibrary.save_loaded_asset(mat)
    return mat
