"""Save the accepted standing candle, retaining shared torch cards and native lights."""
import hashlib
import json
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from glow_gain_graph import connect_emission
from preview_holtburg_tavern_patch import material as authored_material
from material_weather_intent import exempt, exterior
import authored_roof_weather as weather
import measured_lod_switches

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/StandingCandle'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/StandingCandle/'
# A placed candle can stand outdoors, so its opaque parts compose the gated exterior stage, which
# stays dry under a roof (#4596).
EXTERIOR = {'iron': weather.IRON, 'brass': weather.IRON, 'wax': weather.PLASTER, 'wick': weather.OAK}


def material(code):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_ADDITIVE)
    mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_UNLIT)
    edit = unreal.MaterialEditingLibrary
    effect = edit.create_material_expression(mat, unreal.MaterialExpressionCustom)
    effect.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    inputs = []
    for name in ('UV', 'T'):
        item = unreal.CustomInput()
        item.set_editor_property('input_name', name)
        inputs.append(item)
    effect.set_editor_property('inputs', inputs)
    effect.set_editor_property('code', code)
    for name, cls in [('UV', unreal.MaterialExpressionTextureCoordinate),
                      ('T', unreal.MaterialExpressionTime)]:
        node = edit.create_material_expression(mat, cls)
        edit.connect_material_expressions(node, '', effect, name)
    connect_emission(mat, effect)  # follows the night glow gain (#2998)
    alpha = edit.create_material_expression(mat, unreal.MaterialExpressionConstant)
    alpha.set_editor_property('r', .8)
    edit.connect_material_property(alpha, '', unreal.MaterialProperty.MP_OPACITY)
    edit.recompile_material(mat)
    return mat


def build(roles=None):
    """Save the candle; roles limits it to those parts (e.g. {'iron_tall'}), leaving the rest as saved."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved candles')
    record = json.loads((SOURCE / 'payload.json').read_text(encoding='ascii'))
    if record['spdx_license'] != 'MIT':
        raise ValueError('Unsupported candle license')
    for name, digest in record['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Invalid candle payload: ' + name)
    recipe = runpy.run_path(str(SOURCE / 'standing-candle-v4.py'))
    parts = recipe['build']()
    recipe['validate']()
    # Retail's taller unlit stand: the same iron with only its stem lengthened (#3727).
    tall = runpy.run_path(str(SOURCE / 'standing-candle-tall-v1.py'))
    tall['validate']()
    parts.update(tall['build']())
    if roles is None:
        save_material(material((SOURCE / 'candle-v1.hlsl').read_text(encoding='ascii')), ROOT + 'M_flame', True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for kind, (role, data) in enumerate(parts.items()):
        if roles is not None and role not in roles:
            continue
        if role == 'iron_tall':
            # The tall stem wears the iron's saved finish.
            finish = unreal.load_asset(ROOT + 'M_iron')
            if not finish:
                raise RuntimeError('Save the iron finish before the tall stem')
        else:
            candidate = authored_material({}, SOURCE/'iron-candle-v4.hlsl', kind, model_space=True)
            if role in EXTERIOR:
                exterior(candidate, EXTERIOR[role])
            else:
                exempt(candidate, 'interior')
            finish = save_material(candidate, ROOT + 'M_' + role)
        path = ROOT + 'SM_' + role
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
            [unreal.LinearColor(*p) for p in data['colors']],
            [unreal.Vector2D(*p) for p in data['uvs']], finish, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cannot create ' + path)
        # Winter snow reads the stand's own shape only when every part keeps CPU access. With one part
        # missing, the slab is cut to the original stand and hangs under the pan (#9290).
        mesh.set_editor_property('allow_cpu_access', True)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=p, screen_size=s)
                                      for p, s in ((1, 1), (.32, .28), (.1, .09), (.025, .025))]
        if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 4:
            raise RuntimeError('Candle LOD failure ' + path)
        measured_lod_switches.fit(mesh)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save ' + path)
        print('CANDLE_SAVED', role, [mesh.get_num_triangles(i) for i in range(4)])
    print('STANDING_CANDLE_IMPORTED')


if __name__ == '__main__':
    build()
