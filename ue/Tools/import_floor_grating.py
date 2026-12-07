"""Rebuild the three walkable iron grate panels from their public authored payload."""
from pathlib import Path
import hashlib
import json
import sys
import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote, save
from import_drudge_citadel import create, levels
from material_graph_edit import batch, interpolated, require_no_play_session, surface_node
from material_weather_intent import exempt
import dungeon_lod

ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/IronGrating/'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt' / ROOT.removeprefix('/Game/')


def material():
    mat = u.new_object(u.Material)
    edit = u.MaterialEditingLibrary
    with batch(mat) as compiled:
        mat.set_editor_property('used_with_instanced_static_meshes', True)
        sample = edit.create_material_expression(mat, u.MaterialExpressionTextureSample)
        texture = u.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_forged_chest_hammer')
        if not texture:
            raise ValueError('Missing forged iron texture')
        sample.set_editor_property('texture', texture)
        tint = edit.create_material_expression(mat, u.MaterialExpressionVertexColor)
        position = edit.create_material_expression(mat, u.MaterialExpressionPreSkinnedPosition)
        normal = edit.create_material_expression(mat, u.MaterialExpressionVertexNormalWS)
        inputs = dict(Tint=tint, Hammer=sample, HammerA=(sample, 'A'), Panel=(tint, 'A'),
                      Local=interpolated(mat, position), Face=interpolated(mat, normal))
        properties = [('Colour', 'BASE_COLOR', 3), ('Metallic', 'METALLIC', 1),
                      ('Roughness', 'ROUGHNESS', 1), ('Normal', 'NORMAL', 3)]
        outputs = surface_node(mat, (SOURCE/'forged-grating.hlsl').read_text(encoding='ascii'),
                               inputs, [(name, width) for name, _, width in properties])
        for key, prop, _ in properties:
            if not edit.connect_material_property(outputs[key], '', getattr(u.MaterialProperty, 'MP_' + prop)):
                raise RuntimeError('Cannot connect grate ' + key)
    if compiled.errors:
        raise RuntimeError(str(compiled.errors))
    return promote(exempt(mat, 'interior'), ROOT + 'M_ForgedGrating')


def build():
    require_no_play_session('Save floor grating')
    payload = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if payload['schema'] != 'mattekar.floor-grating.v1' or payload['spdx_license'] != 'MIT':
        raise ValueError('Invalid authored floor grate payload')
    for filename in ['forged-grating.hlsl', *(f'GratingWear{i}.mesh.bin' for i in range(3))]:
        if hashlib.sha256((SOURCE/filename).read_bytes()).hexdigest() != payload['files'][filename]:
            raise ValueError('Floor grate source mismatch: ' + filename)
    iron = material()
    editor = u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
    for i in range(3):
        name = 'GratingWear' + str(i)
        path = ROOT + 'SM_' + name
        if u.EditorAssetLibrary.does_asset_exist(path) and not u.load_asset(path):
            raise RuntimeError('Cannot load ' + path)
        level, = levels(name, SOURCE)
        mesh = create(level, iron, path)
        settings = editor.get_lod_build_settings(mesh, 0)
        settings.use_full_precision_u_vs = True
        settings.recompute_normals = False
        editor.set_lod_build_settings(mesh, 0, settings)
        options = u.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [
            u.StaticMeshReductionSettings(percent_triangles=ratio, screen_size=size)
            for ratio, size in ((1., 1.), (.55, .4), (.28, .2), (.14, .1))]
        if editor.set_lods(mesh, options) != 4:
            raise RuntimeError('Could not reduce ' + name)
        dungeon_lod.apply(mesh)
        save(mesh)
