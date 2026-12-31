"""Rebuild the DarkMoss stands, ground cover and cattail beds from public SourceArt with PIE stopped."""
import json
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parents[1]))
import material_weather_intent
import seasonal_vegetation_material as seasons
import temperate_conifer_authored_lods
import tree_mesh_import
from material_graph_edit import batch, clear_expressions, quiet, require_no_play_session, surface_node
from tools.world_art import temperate_tree_catalog as trees

SOURCE = trees.SOURCE.with_name('TemperateCorner')
ROOT = '/Game/Mattekar/Rendition/WorldArt'


# A bowed midrib and scalloped elliptic margin on a curved strip.
# The moss surface underneath has a negative V and is always solid.
LEAF_MASK = """
if (UV.y < -.5) return 1;
float u = saturate(UV.x);
float v = 2*UV.y-1-.10*sin(u*5.8);
float width = 3.98*u*(1-u)*(1.19-.53*u);
float margin = 1+.047*sin(69*u+2*v)+.021*sin(113*u);
return v*v < width*margin ? 1.0 : 0.0;
"""


MOUNDS = ('darkmoss-crescent', 'darkmoss-cushion', 'darkmoss-lobe')
LOOSE_LEAF_ASSET = 'darkmoss-loose-leaf'
LOOSE_LEAF_MATERIAL = 'M_DarkMossLooseLeaf'


def material(mound=False, loose=False):
    name = LOOSE_LEAF_MATERIAL if loose else ('M_DarkMossMound' if mound else 'M_CreepingLeaf')
    path = ROOT+'/TemperateCorner/'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        result = unreal.load_asset(path)
    else:
        result = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            name, ROOT+'/TemperateCorner', unreal.Material, unreal.MaterialFactoryNew())
    editing = unreal.MaterialEditingLibrary

    def node(cls):
        return editing.create_material_expression(result, cls)

    with batch(result):
        clear_expressions(result)
        quiet(result, 'two_sided', True)
        quiet(result, 'tangent_space_normal', False)
        quiet(result, 'used_with_instanced_static_meshes', True)
        quiet(result, 'shading_model', unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
        quiet(result, 'dithered_lod_transition', not loose)
        pigment = node(unreal.MaterialExpressionVertexColor)
        color_source = pigment
        if loose:
            # Match the per-blade shade spread on darkmoss-cushion across instanced loose leaves;
            # custom data float 0 tints flowering-mound leaves/petals (#10300), 0 stays DarkMoss.
            rand = node(unreal.MaterialExpressionPerInstanceRandom)
            kind = node(unreal.MaterialExpressionPerInstanceCustomData)
            quiet(kind, 'data_index', 0)
            quiet(kind, 'const_default_value', 0.0)
            shade = seasons.custom_node(
                result, 'Loose leaf blade shade',
                'float k = round(Kind); float3 c = Color;\n'
                'if (k == 1.0) c = float3(0.024, 0.095, 0.022);\n'
                'else if (k == 2.0) c = float3(0.220, 0.008, 0.420);\n'
                'else if (k == 3.0) c = float3(0.048, 0.135, 0.020);\n'
                'else if (k == 4.0) c = float3(0.840, 0.410, 0.012);\n'
                'return c * lerp(0.84, 1.18, Rand);',
                [('Color', pigment, ''), ('Rand', rand, ''), ('Kind', kind, '')],
                unreal.CustomMaterialOutputType.CMOT_FLOAT3, -520, 120)
            color_source = shade
        stable = node(unreal.MaterialExpressionWorldPosition)
        quiet(stable, 'world_position_shader_offset',
              unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate), Color=color_source,
                        Local=seasons.instance_position(result, stable, False, -750, 300),
                        P=node(unreal.MaterialExpressionWorldPosition),
                        NormalWS=node(unreal.MaterialExpressionVertexNormalWS))
        quiet(result, 'blend_mode', unreal.BlendMode.BLEND_MASKED)
        mask = seasons.custom_node(result, 'Creeping leaf margin', LEAF_MASK,
                                   [('UV', bindings['UV'], '')], unreal.CustomMaterialOutputType.CMOT_FLOAT1, 50, 800)
        if not editing.connect_material_property(mask, '', unreal.MaterialProperty.MP_OPACITY_MASK):
            raise RuntimeError('Cannot connect leaf margin')
        if mound:
            import darkmoss_motion
            darkmoss_motion.compose(result, bindings, stable, SOURCE)
        surface = surface_node(result, (SOURCE/'creeping_leaf.hlsl').read_text(encoding='ascii'), bindings,
                               (('Colour', 3), ('Normal', 3), ('Roughness', 1), ('Subsurface', 3)))
        for name, prop in (('Colour', unreal.MaterialProperty.MP_BASE_COLOR),
                           ('Normal', unreal.MaterialProperty.MP_NORMAL),
                           ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS),
                           ('Subsurface', unreal.MaterialProperty.MP_SUBSURFACE_COLOR)):
            if not editing.connect_material_property(surface[name], '', prop):
                raise RuntimeError('Cannot connect creeping leaf surface '+name)
        specular = node(unreal.MaterialExpressionConstant)
        quiet(specular, 'r', .24)
        editing.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
        if not mound and not loose:
            motion = node(unreal.MaterialExpressionMaterialFunctionCall)
            motion.set_material_function(unreal.load_asset('/Game/Mattekar/RuntimeContent/MF_AcBiomeMotion'))
            for pin, value in dict(Archetype=.25, CalmBreeze=0, Rooted=1, RootHeightCm=1,
                                   MaximumOffsetCm=3, SpringHz=1.2, MotionStrength=.22,
                                   RawPush=1, ContactResponse=1).items():
                scalar = node(unreal.MaterialExpressionConstant)
                quiet(scalar, 'r', value)
                if not editing.connect_material_expressions(scalar, '', motion, pin):
                    raise RuntimeError('Cannot connect motion '+pin)
            rooted = node(unreal.MaterialExpressionMultiply)
            if not (editing.connect_material_expressions(motion, 'WorldPositionOffset', rooted, 'A')
                    and editing.connect_material_expressions(pigment, 'A', rooted, 'B')
                    and editing.connect_material_property(rooted, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)):
                raise RuntimeError('Cannot connect leaf motion')
        if not unreal.AcSurfaceMaterialGeneratorLibrary.compose_vegetation_weather(result, True):
            raise RuntimeError('Cannot compose exterior weather')
        seasons.frost_brush(result)
    material_weather_intent.require(result, path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return result


def build_loose_leaf():
    """Build M_DarkMossLooseLeaf and a single curved creeping-leaf blade mesh for #9844."""
    import math
    import struct
    import tempfile

    require_no_play_session('Importing DarkMoss loose leaf')
    corner = ROOT+'/TemperateCorner'
    mat = material(mound=False, loose=True)

    # Single arched blade matching darkmoss-scenery/generate.py broad rounded mound leaves
    # (LOD0 length 0.16..0.32 m, W = 0.29..0.49 * length -> ~0.27 m long x ~0.24 m wide across +/-1.16*W).
    length = 0.27
    half_width = 0.105
    arch = 0.056
    base_rgb = (0.082 * 1.115, 0.205 * 1.115, 0.052 * 1.115)
    positions, normals, uvs, colors, indices = [], [], [], [], []
    ts = (0.0, 0.29, 0.67, 1.0)
    for i, t in enumerate(ts):
        for side in (-1.0, 1.0):
            offset = 1.16 * side
            x = (t - 0.5) * length
            y = offset * half_width
            z = arch * (4.0 * t * (1.0 - t) - 0.44 * t * t) - 0.014
            # glTF is Y-up right-handed (X, Z, -Y) matching darkmoss-scenery/generate.py.
            positions.append((x, z, -y))
            tx = length
            tz = arch * (4.0 - 8.88 * t)
            ay = 2.0 * half_width
            az = -0.11 * side * length
            nx = -tz * ay
            ny = tx * az
            nz = tx * ay + 0.37 * math.sqrt(nx * nx + ny * ny + (tx * ay) ** 2)
            nlen = max(1e-6, math.sqrt(nx * nx + ny * ny + nz * nz))
            normals.append((nx / nlen, nz / nlen, -ny / nlen))
            uvs.append((t, 0.5 + 0.5 * offset))
            shade = 0.65 + 0.39 * t
            colors.append((min(1.0, base_rgb[0] * shade), min(1.0, base_rgb[1] * shade),
                           min(1.0, base_rgb[2] * shade), 0.08 + 0.92 * t))
        if i > 0:
            j = i * 2
            indices.extend((j - 2, j, j + 1, j - 2, j + 1, j - 1))

    def pack_f32(rows):
        return b''.join(struct.pack('<' + 'f' * len(r), *r) for r in rows)

    buf_pos = pack_f32(positions)
    buf_nrm = pack_f32(normals)
    buf_uv = pack_f32(uvs)
    buf_col = pack_f32(colors)
    buf_idx = struct.pack('<' + 'H' * len(indices), *indices)
    if len(buf_idx) % 4:
        buf_idx += b'\x00' * (4 - len(buf_idx) % 4)
    chunks = [buf_pos, buf_nrm, buf_uv, buf_col, buf_idx]
    offsets = []
    cur = 0
    for c in chunks:
        offsets.append((cur, len(c)))
        cur += len(c)
    blob = b''.join(chunks)
    pmin = [min(p[a] for p in positions) for a in range(3)]
    pmax = [max(p[a] for p in positions) for a in range(3)]
    gltf = {
        'asset': {'version': '2.0'},
        'scene': 0,
        'scenes': [{'nodes': [0]}],
        'nodes': [{'mesh': 0, 'name': LOOSE_LEAF_ASSET}],
        'meshes': [{
            'name': LOOSE_LEAF_ASSET,
            'primitives': [{
                'attributes': {'POSITION': 0, 'NORMAL': 1, 'TEXCOORD_0': 2, 'COLOR_0': 3},
                'indices': 4,
            }],
        }],
        'buffers': [{'byteLength': len(blob)}],
        'bufferViews': [
            {'buffer': 0, 'byteOffset': offsets[0][0], 'byteLength': offsets[0][1], 'target': 34962},
            {'buffer': 0, 'byteOffset': offsets[1][0], 'byteLength': offsets[1][1], 'target': 34962},
            {'buffer': 0, 'byteOffset': offsets[2][0], 'byteLength': offsets[2][1], 'target': 34962},
            {'buffer': 0, 'byteOffset': offsets[3][0], 'byteLength': offsets[3][1], 'target': 34962},
            {'buffer': 0, 'byteOffset': offsets[4][0], 'byteLength': offsets[4][1], 'target': 34963},
        ],
        'accessors': [
            {'bufferView': 0, 'componentType': 5126, 'count': len(positions), 'type': 'VEC3', 'min': pmin, 'max': pmax},
            {'bufferView': 1, 'componentType': 5126, 'count': len(normals), 'type': 'VEC3'},
            {'bufferView': 2, 'componentType': 5126, 'count': len(uvs), 'type': 'VEC2'},
            {'bufferView': 3, 'componentType': 5126, 'count': len(colors), 'type': 'VEC4'},
            {'bufferView': 4, 'componentType': 5123, 'count': len(indices), 'type': 'SCALAR'},
        ],
    }
    js = json.dumps(gltf, separators=(',', ':')).encode('ascii')
    if len(js) % 4:
        js += b' ' * (4 - len(js) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    glb_bytes = (struct.pack('<III', 0x46546C67, 2, total)
                 + struct.pack('<II', len(js), 0x4E4F534A) + js
                 + struct.pack('<II', len(blob), 0x004E4942) + blob)
    with tempfile.TemporaryDirectory() as tmp:
        glb = Path(tmp) / f'{LOOSE_LEAF_ASSET}.glb'
        glb.write_bytes(glb_bytes)
        mesh = tree_mesh_import.import_mesh(corner, LOOSE_LEAF_ASSET, glb)
    mesh.set_material(0, mat)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
        raise RuntimeError('Cannot save ' + LOOSE_LEAF_ASSET)
    print('DARKMOSS_LOOSE_LEAF_SAVED', mesh.get_path_name(), mat.get_path_name())
    return mesh, mat


def stand_fir(donor):
    """The donor wraps bark around the origin (or UV1.xy stem axis). Ensure M_Stand* matches."""
    name = 'M_Stand'+donor.get_name().removeprefix('M_')
    folder = ROOT+'/TemperateCorner'
    path = folder+'/'+name
    editing = unreal.MaterialEditingLibrary
    donor_cyl = [n for n in editing.get_material_expressions(donor)
                 if isinstance(n, unreal.MaterialExpressionCustom)
                 and 'LocalPos.xy - UV1.xy * 100.0' in n.get_editor_property('code')]
    if donor_cyl:
        # Cylindrical fir bark already centres each stem on UV1.xy * 100 cm; rebuild in-place
        # via conifer_cylindrical_bark if missing or stale so asset references stay intact.
        if unreal.EditorAssetLibrary.does_asset_exist(path):
            result = unreal.load_asset(path)
            existing_cyl = [n for n in editing.get_material_expressions(result)
                            if isinstance(n, unreal.MaterialExpressionCustom)
                            and 'LocalPos.xy - UV1.xy * 100.0' in n.get_editor_property('code')]
            if not existing_cyl:
                import conifer_cylindrical_bark
                asset = next(a for a, m in conifer_cylindrical_bark.ROLLOUT_MASTERS if m == name)
                importer = Path(__file__).with_name('import_temperate_wind_tree.py')
                ns = {'__file__': str(importer), 'TREE_ASSET': asset,
                      'TREE_FOLDER': 'TemperateCorner', 'TREE_MATERIAL': name,
                      'TREE_MATERIAL_ONLY': True}
                exec(compile(importer.read_text(encoding='ascii'), str(importer), 'exec'), ns)
                result = unreal.load_asset(path)
        else:
            result = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, folder, donor)
        material_weather_intent.require(result, path)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
        if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
            raise RuntimeError(f'Cannot save {path}: {errors}')
        return result
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        result = unreal.load_asset(path)
    else:
        result = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, folder, donor)
    with batch(result):
        bark, = [n for n in editing.get_material_expressions(result)
                 if isinstance(n, unreal.MaterialExpressionCustom)
                 and 'struct BarkNoise' in n.get_editor_property('code')]
        # UV1 is the translated pivot in local metres, including the stem
        # offset on rigid wood. The original material already reads it for wind.
        if 'StemXY' not in seasons.pins(result, bark):
            axis = editing.create_material_expression(result, unreal.MaterialExpressionTextureCoordinate)
            quiet(axis, 'coordinate_index', 1)
            pin = unreal.CustomInput()
            pin.set_editor_property('input_name', 'StemXY')
            bark.set_editor_property('inputs', list(bark.get_editor_property('inputs')) + [pin])
            if not editing.connect_material_expressions(axis, '', bark, 'StemXY'):
                raise RuntimeError('Cannot bind the fir stem axis')
        code = bark.get_editor_property('code')
        centred = 'atan2(P.y-100.0*StemXY.y,P.x-100.0*StemXY.x)'
        code = code.replace('atan2(P.y,P.x)', centred)
        if centred not in code:
            raise RuntimeError('Unexpected fir bark mapping on '+name)
        bark.set_editor_property('code', code)
    material_weather_intent.require(result, path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(result)
    if errors or not unreal.EditorAssetLibrary.save_loaded_asset(result, only_if_is_dirty=False):
        raise RuntimeError(f'Cannot save {path}: {errors}')
    return result


def build(mounds_only=False):
    require_no_play_session('Importing DarkMoss vegetation')
    trees.build_specs()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    corner = ROOT+'/TemperateCorner'
    finishes = {} if mounds_only else {'creeping-leaf': material()}
    mound = material(mound=True)
    for asset in trees.DARKMOSS_SCENERY.values():
        if mounds_only and asset not in MOUNDS:
            continue
        record = json.loads((SOURCE/(asset+'.provenance.json')).read_bytes())
        mesh = tree_mesh_import.import_mesh(corner, asset, SOURCE/(asset+'.glb'))
        for index, donor in enumerate(record['materials']):
            if asset in MOUNDS:
                mesh.set_material(index, mound)
                continue
            if donor not in finishes:
                path = ROOT+'/AcademyFern' if donor == 'academy-low-open-fern' else corner
                original = unreal.load_asset(f'{path}/{donor}/StaticMeshes/{donor}')
                if not original or any(slot.material_interface != original.get_material(0)
                                       for slot in original.static_materials):
                    raise RuntimeError('Expected one shared surface on '+donor)
                surface = original.get_material(0)
                finishes[donor] = stand_fir(surface) if donor.endswith('-fir') else surface
            mesh.set_material(index, finishes[donor])
        temperate_conifer_authored_lods.install(mesh)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('lod_for_collision', mesh.get_num_lods()-1)
        pad = 45 if 'fir-' in asset else 20
        for key in ('positive_bounds_extension', 'negative_bounds_extension'):
            extension = unreal.Vector(pad, pad, pad)
            if asset in MOUNDS:
                extension = unreal.Vector(65, 65, 155 if key.startswith('negative') else 65)
            mesh.set_editor_property(key, extension)
        for level in range(mesh.get_num_lods()):
            if asset in MOUNDS and editor.get_num_uv_channels(mesh, level) != 4:
                raise RuntimeError(f'Lost leaf pivots on {asset} LOD {level}')
            name = asset + (f'-lod{level}' if level else '')
            lod = json.loads((SOURCE/(name+'.provenance.json')).read_bytes())
            if (mesh.get_num_sections(level) != len(record['materials'])
                    or lod['materials'] != record['materials']
                    or mesh.get_num_triangles(level) != lod['geometry']['triangles']):
                raise RuntimeError('Unexpected sections or triangle count on '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError('Cannot save '+asset)
        print('DARKMOSS_SAVED', asset)
    build_loose_leaf()


if __name__ == '__main__':
    build()
