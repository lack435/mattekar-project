"""Import original fish and hand tackle from a self-contained authored payload."""
import hashlib
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
import authored_roof_weather as weather
from import_trader_shack import create_mesh
from material_graph_edit import surface_node

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/FishingProps'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def validate_source():
    manifest = json.loads((SOURCE / 'payload.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.fishing-props.payload.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid fishing prop payload identity/license')
    if set(manifest['files']) != {'fishing-props.mesh.json', 'fishing.hlsl'}:
        raise ValueError('Incomplete fishing prop payload')
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Fishing prop payload mismatch: ' + name)
    data = json.loads((SOURCE / 'fishing-props.mesh.json').read_text(encoding='ascii'))
    if data['schema'] != 'mattekar.fishing-props.v1':
        raise ValueError('Invalid fishing prop geometry schema')
    names = [part['name'] for part in data['meshes']]
    expected = {'fishing_rod', 'fishing_fish_horizontal',
                *('fishing_fish_' + c for c in ('red', 'green', 'silver')),
                *('fishing_catch_' + c for c in ('red', 'green', 'blue', 'silver'))}
    if len(names) != len(expected) or set(names) != expected:
        raise ValueError('Incomplete fishing prop geometry')
    for part in data['meshes']:
        if len(part['lods']) != 2:
            raise ValueError('Three authored LODs required')
        for mesh in (part, *part['lods']):
            count = len(mesh['vertices'])
            indices = mesh['triangles']
            if not 0 < count < 20000 or not indices or len(indices) % 3 or len(indices) > 30000:
                raise ValueError('Fishing prop geometry exceeds budget')
            if any(type(i) != int or not 0 <= i < count for i in indices):
                raise ValueError('Invalid fishing prop triangle index')
            for channel, width in (('vertices', 3), ('colors', 4), ('uvs', 2)):
                if len(mesh[channel]) != count or any(len(row) != width or any(not math.isfinite(v) for v in row) for row in mesh[channel]):
                    raise ValueError('Invalid fishing prop vertex channel')
    return data


def material(shader_path=None):
    mat = unreal.new_object(unreal.Material)
    mat.set_editor_property('two_sided', True)
    mat.set_editor_property('tangent_space_normal', False)
    mat.set_editor_property('used_with_instanced_static_meshes', True)
    mel = unreal.MaterialEditingLibrary

    def node(cls):
        return mel.create_material_expression(mat, cls)

    def link(source, dest, pin, output=''):
        if not mel.connect_material_expressions(source, output, dest, pin):
            raise RuntimeError('Cannot connect fishing material ' + pin)

    color = node(unreal.MaterialExpressionVertexColor)
    tint = node(unreal.MaterialExpressionAppendVector)
    link(color, tint, 'A')
    link(color, tint, 'B', 'A')
    bindings = dict(Tint=tint, UV=node(unreal.MaterialExpressionTextureCoordinate),
                    P=node(unreal.MaterialExpressionWorldPosition),
                    NormalWS=node(unreal.MaterialExpressionVertexNormalWS),
                    Camera=node(unreal.MaterialExpressionCameraVectorWS))
    code = Path(shader_path or SOURCE / 'fishing.hlsl').read_text(encoding='ascii')
    properties = (('Colour', unreal.MaterialProperty.MP_BASE_COLOR, 3),
                  ('Normal', unreal.MaterialProperty.MP_NORMAL, 3),
                  ('Roughness', unreal.MaterialProperty.MP_ROUGHNESS, 1),
                  ('Metallic', unreal.MaterialProperty.MP_METALLIC, 1),
                  ('AO', unreal.MaterialProperty.MP_AMBIENT_OCCLUSION, 1))
    channels = surface_node(mat, code, bindings, [(output, width) for output, _, width in properties])
    for output, prop, _ in properties:
        mel.connect_material_property(channels[output], '', prop)
    specular = node(unreal.MaterialExpressionConstant)
    specular.set_editor_property('r', .3)
    mel.connect_material_property(specular, '', unreal.MaterialProperty.MP_SPECULAR)
    # The authored-prop owner binds these props to their source object's weather (#2770).
    weather.compose_exterior(mat, {'response': weather.OAK})
    mel.recompile_material(mat)
    return mat


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved fishing props')
    data = validate_source()
    candidate = material()
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError('Fishing finish: ' + '; '.join(errors))
    finish = save_material(candidate, ROOT + 'M_FishingProps', two_sided=True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for part in data['meshes']:
        path = ROOT + 'SM_' + part['name'] + '_body'
        mesh = create_mesh(part, finish, path)
        for level, geometry in enumerate(part['lods'], 1):
            scratch_path = ROOT + 'SM_FishingImportLOD'
            scratch = create_mesh(geometry, finish, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot install authored fishing prop LOD')
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, [1, .18, .06]):
            raise RuntimeError('Cannot configure fishing prop LODs')
        for level in range(3):
            settings = editor.get_lod_build_settings(mesh, level)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, level, settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save ' + path)
        print('FISHING_PROP_SAVED', part['name'], [mesh.get_num_triangles(i) for i in range(3)])
    print('FISHING_PROP_IMPORT_COMPLETE')


if __name__ == '__main__':
    build()
