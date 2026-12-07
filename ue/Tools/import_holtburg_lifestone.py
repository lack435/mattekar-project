"""Rebuild the global Life Stone replacement from public, integrity-checked inputs."""
import hashlib
import importlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lifestone_materials
import authored_roof_weather as weather
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/LifeStone'
ROOT = '/Game/Mattekar/Rendition/Holtburg/LifeStone/'


def texture(filename, name, linear):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/filename)
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    image = unreal.load_asset(ROOT+name)
    if not image:
        raise RuntimeError('Cannot import '+filename)
    image.set_editor_property('srgb', not linear)
    # Custom-HLSL texture objects do not expose reliable streaming UV density.
    image.set_editor_property('never_stream', True)
    image.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    image.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT)
    image.set_editor_property('max_texture_size', 2048)
    if not unreal.EditorAssetLibrary.save_loaded_asset(image):
        raise RuntimeError('Cannot save '+name)
    return image


def materials(textures):
    """The four finishes with their weather intent (#2770). The crystals glow; the supports stand
    outdoors and take the life stone's weather through its owner; the energy arcs are translucent."""
    result = {}
    builder = importlib.reload(lifestone_materials).make_material
    for role, name in (('crystal','M_Crystal'), ('crystal-far','M_CrystalFar'),
                       ('support','M_Supports'), ('energy','M_Energy')):
        candidate = builder(SOURCE, role, textures)
        if role.startswith('crystal'):
            exempt(candidate, 'emissive')
        elif role == 'support':
            weather.compose_exterior(candidate, {'response': weather.STONE})
            unreal.MaterialEditingLibrary.recompile_material(candidate)
        material = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT+name)
        if not material or not unreal.EditorAssetLibrary.save_loaded_asset(material):
            raise RuntimeError('Cannot save '+name)
        result[role] = material
    return result


def build_materials():
    """Rebuild the four finishes from the saved support maps."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the Life Stone')
    textures = {key: unreal.load_asset(ROOT+name) for key, name in (
        ('SupportMap', 'T_SupportColor'), ('SupportNormal', 'T_SupportNormal'), ('SupportMetallic', 'T_SupportMetallic'))}
    if not all(textures.values()):
        raise RuntimeError('Missing saved Life Stone support maps')
    return materials(textures)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the Life Stone')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Life Stone promotion hash mismatch: '+name)
    textures = {key: texture(filename, name, linear) for key, filename, name, linear in (
        ('SupportMap', 'support-color.png', 'T_SupportColor', False),
        ('SupportNormal', 'support-normal.png', 'T_SupportNormal', True),
        ('SupportMetallic', 'support-metallic.png', 'T_SupportMetallic', True))}
    finishes = materials(textures)
    from preview_holtburg_lifestone_supports import hidden_material
    hidden = hidden_material(ROOT+'M_HiddenSupports')
    if not hidden or not unreal.EditorAssetLibrary.save_loaded_asset(hidden):
        raise RuntimeError('Cannot save source mask')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for role in ('crystal', 'support_a', 'support_b', 'energy'):
        data = json.loads((SOURCE/(role+'.json')).read_text(encoding='ascii'))
        if data['schema'] != 'mattekar.authored-static-mesh.v1' or data['spdx_license'] != 'MIT':
            raise RuntimeError('Unsupported Life Stone payload: '+role)
        mat = finishes['support' if role.startswith('support') else role]
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']], mat, ROOT+'SM_'+role, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cannot build '+role)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=p, screen_size=s)
                                      for p, s in manifest['lods']]
        if editor.set_lods(mesh, options) < 0 or mesh.get_num_lods() != 4:
            raise RuntimeError('Cannot build distance LODs: '+role)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save '+role)
        print('LIFESTONE_MESH', role, [mesh.get_num_triangles(i) for i in range(4)])
    print('LIFESTONE_IMPORT_COMPLETE')


if __name__ == '__main__':
    build()
