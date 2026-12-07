"""Validate the saved help-marker bundle outside PIE. MIT."""
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_help_marker import payload, ROOT, TEXTURES
from material_graph_edit import require_no_play_session


def validate():
    require_no_play_session('Validating permanent help markers')
    manifest = payload()
    mesh = unreal.load_asset(ROOT+'/SM_HelpMarker')
    master = unreal.load_asset(ROOT+'/M_HelpMarker')
    if not mesh or not master or mesh.get_num_lods() != 4 or mesh.get_material(0) != master:
        raise ValueError('Incomplete help-marker mesh/material bundle')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    triangles = [mesh.get_num_triangles(i) for i in range(4)]
    if any(not 0 < count <= budget for count, budget in zip(triangles, manifest['triangle_budgets'])):
        raise ValueError('Help-marker LOD budget exceeded: '+str(triangles))
    if any(far >= near for near, far in zip(triangles, triangles[1:])):
        raise ValueError('Help-marker LODs do not reduce')
    for level in range(4):
        settings = editor.get_lod_build_settings(mesh, level)
        if settings.recompute_normals or settings.recompute_tangents or settings.generate_lightmap_u_vs:
            raise ValueError('Help-marker build replaces authored normals or UVs')
        if mesh.get_num_sections(level) != 1:
            raise ValueError('Help-marker section layout changed')
    # Reduced LODs have render UVs, but no editable mesh description for this getter.
    if editor.get_num_uv_channels(mesh, 0) != 2:
        raise ValueError('Help-marker source UV layout changed')
    if any(abs(a-b) > .0001 for a, b in zip(editor.get_lod_screen_sizes(mesh), manifest['screen_sizes'])):
        raise ValueError('Incorrect automatic LOD screen sizes')
    if editor.get_convex_collision_count(mesh) or mesh.get_editor_property('has_navigation_data'):
        raise ValueError('Authored mesh must not add gameplay collision/navigation')
    if mesh.get_editor_property('lod_for_collision') != unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh):
        raise ValueError('Camera collision LOD differs from shared policy')
    assets = [mesh, master]
    for name, _ in TEXTURES:
        texture = unreal.load_asset(ROOT+'/T_'+name)
        if not texture or texture.never_stream or texture.srgb != (name in ('BaseColor', 'PaperColor')) or texture.max_texture_size != 2048:
            raise ValueError('Incorrect help-marker texture: '+name)
        if texture.flip_green_channel != (name in ('Normal', 'PaperNormal')):
            raise ValueError('OpenGL normal orientation was not converted: '+name)
        assets.append(texture)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(master)
    if errors:
        raise ValueError(str(errors))
    stats = unreal.MaterialEditingLibrary.get_statistics(master)
    cost = dict(pixel=stats.num_pixel_shader_instructions, vertex=stats.num_vertex_shader_instructions,
        samplers=stats.num_samplers, texture_samples=stats.num_pixel_texture_samples)
    if not 0 < cost['pixel'] <= 1600 or cost['samplers'] > 8:
        raise ValueError('Help-marker shader cost exceeds the exterior-prop budget: '+str(cost))
    if master.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_OPAQUE or master.get_editor_property('two_sided'):
        raise ValueError('Help-marker shader must be opaque and single-sided')
    tiers = {}
    for tier in ('Off', 'Low', 'High', 'Ultra'):
        instance = unreal.load_asset(ROOT+'/SurfaceTiers/MI_HelpMarker_Surface'+tier)
        if not instance or instance.get_editor_property('parent') != master:
            raise ValueError('Incomplete help-marker weather tiers: '+tier)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(instance)
        if errors:
            raise ValueError(str(errors))
        statistics = unreal.MaterialEditingLibrary.get_statistics(instance)
        tiers[tier] = dict(pixel=statistics.num_pixel_shader_instructions,
            samplers=statistics.num_samplers, texture_samples=statistics.num_pixel_texture_samples)
        assets.append(instance)
    registry = unreal.AssetRegistryHelpers.get_asset_registry()
    options = unreal.AssetRegistryDependencyOptions(include_soft_package_references=True, include_hard_package_references=True)
    for asset in assets:
        for dependency in registry.get_dependencies(asset.get_path_name().split('.')[0], options):
            if any(part in str(dependency) for part in ('/Transient', '/_LocalArtAuditions', '/Developers/')):
                raise ValueError('Preview dependency in saved help marker: '+str(dependency))
    report = dict(triangles=triangles, screen_sizes=manifest['screen_sizes'], shader=cost, tiers=tiers,
        texture_resolution=2048, sections_per_lod=1)
    print('HELP_MARKER_VALID', json.dumps(report))
    return report


if __name__ == '__main__':
    validate()
