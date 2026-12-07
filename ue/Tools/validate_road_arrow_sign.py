"""Verify the saved road-arrow bundle and all identity-selected lettering."""
import json
from pathlib import Path

import unreal

ROOT = '/Game/Mattekar/Rendition/WorldArt/RoadArrowSign'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/RoadArrowSign'


def validate():
    # In PIE the StaticMeshEditorSubsystem getters return early, so build
    # settings read as defaults (recompute normals, generate lightmap UVs):
    # a false failure that looks like an unsafe saved asset (#3786).
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before validating the saved road-arrow bundle')
    labels = json.loads((SOURCE / 'labels.json').read_text(encoding='ascii'))['labels']
    manifest = json.loads((SOURCE / 'manifest.json').read_text(encoding='ascii'))
    mesh = unreal.load_asset(ROOT + '/SM_RoadArrowSign')
    master = unreal.load_asset(ROOT + '/M_RoadArrowSign')
    if not mesh or not master or mesh.get_num_lods() != 4 or mesh.get_material(0) != master:
        raise ValueError('Incomplete road-arrow mesh/material bundle')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if editor.get_num_uv_channels(mesh, 0) != 2:
        raise ValueError('Incorrect base UV channels')
    for level, ratio in enumerate(manifest['lod_ratios']):
        settings = editor.get_lod_build_settings(mesh, level)
        if settings.recompute_normals or settings.recompute_tangents or settings.generate_lightmap_u_vs or not settings.use_full_precision_u_vs:
            raise ValueError('LOD build may replace authored normals or ink UVs')
        target = manifest['triangles'] * ratio
        if abs(mesh.get_num_triangles(level) - target) > max(4, target * .01):
            raise ValueError('Incorrect LOD triangle budget')
    textures = []
    for name in ('BaseColor', 'Normal', 'Roughness', 'Metallic', 'DestinationInk'):
        texture = unreal.load_asset(ROOT + '/T_' + name)
        if not texture or texture.never_stream or texture.srgb != (name == 'BaseColor'):
            raise ValueError('Incorrect texture binding/streaming: ' + name)
        textures.append(texture)
    if not textures[1].flip_green_channel:
        raise ValueError('Meshy OpenGL normal convention was not converted')
    assets = [mesh, master, *textures]
    for row in labels:
        instance = unreal.load_asset(ROOT + '/MI_Sign_' + str(row['weenie_class_id']))
        if not instance or instance.get_editor_property('parent') != master:
            raise ValueError('Missing or unshared sign variant: ' + str(row['weenie_class_id']))
        tile = unreal.MaterialEditingLibrary.get_material_instance_vector_parameter_value(instance, 'DestinationInkTile')
        if any(abs(actual - expected) > 1e-6 for actual, expected in zip((tile.r, tile.g, tile.b, tile.a), row['tile_transform'])):
            raise ValueError('Incorrect ink tile: ' + str(row['weenie_class_id']))
        assets.append(instance)
    for tier in ('Off', 'Low', 'High', 'Ultra'):
        instance = unreal.load_asset(ROOT + '/SurfaceTiers/MI_RoadArrowSign_Surface' + tier)
        if not instance or instance.get_editor_property('parent') != master:
            raise ValueError('Incomplete road-arrow weather tiers: ' + tier)
        assets.append(instance)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(master)
    if problems:
        raise ValueError(str(problems))
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    for asset in assets:
        package = asset.get_path_name().split('.')[0]
        for dependency in registry.get_dependencies(package, options):
            if any(part in str(dependency) for part in ('/Transient', '/_LocalArtAuditions', '/Developers/')):
                raise ValueError('Preview dependency in saved bundle: ' + str(dependency))
    print('ROAD_ARROW_VALID', len(labels), 'shared label variants;', [mesh.get_num_triangles(i) for i in range(4)], 'LOD triangles; saved public dependencies')


if __name__ == '__main__':
    validate()
