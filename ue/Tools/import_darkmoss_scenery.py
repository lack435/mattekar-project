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


def material(mound=False):
    name = 'M_DarkMossMound' if mound else 'M_CreepingLeaf'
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
        quiet(result, 'dithered_lod_transition', True)
        pigment = node(unreal.MaterialExpressionVertexColor)
        stable = node(unreal.MaterialExpressionWorldPosition)
        quiet(stable, 'world_position_shader_offset',
              unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
        bindings = dict(UV=node(unreal.MaterialExpressionTextureCoordinate), Color=pigment,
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
        if not mound:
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


def stand_fir(donor):
    """The donor wraps bark around the origin. Each planted stem has its own axis."""
    name = 'M_Stand'+donor.get_name().removeprefix('M_')
    folder = ROOT+'/TemperateCorner'
    path = folder+'/'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        result = unreal.load_asset(path)
    else:
        result = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(name, folder, donor)
    editing = unreal.MaterialEditingLibrary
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


if __name__ == '__main__':
    build()
