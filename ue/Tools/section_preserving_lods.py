"""Build reduced static-mesh LODs that keep every LOD0 material section (issue #3419).

UE's quadric reducer works on the whole mesh, so at a low triangle fraction it
deletes every triangle of a small section (a mortar strip, an arch frame) and the
LOD draws with fewer materials. Worse, when a rebuilt LOD has as many sections as
its previous build, UE keeps the old section map, so survivors can draw in another
section's material. Raise each reduced LOD toward the level above it until it keeps
LOD0's sections, then bind them to LOD0's slots: the reducer keeps polygon-group
order, so a full section list lines up index for index.
"""
import unreal

STEP = 1.25


def slots(asset, editor, level):
    return [editor.get_lod_material_slot(asset, level, section) for section in range(asset.get_num_sections(level))]


def weigh(editor, asset, index):
    """The kits' reduced-LOD weights: keep vertex colour and silhouette, then shading."""
    settings = editor.get_lod_reduction_settings(asset, index)
    if (settings.vertex_color_importance == unreal.MeshFeatureImportance.HIGHEST and
            settings.silhouette_importance == unreal.MeshFeatureImportance.HIGHEST and
            settings.shading_importance == unreal.MeshFeatureImportance.HIGH):
        return
    settings.vertex_color_importance = unreal.MeshFeatureImportance.HIGHEST
    settings.silhouette_importance = unreal.MeshFeatureImportance.HIGHEST
    settings.shading_importance = unreal.MeshFeatureImportance.HIGH
    editor.set_lod_reduction_settings(asset, index, settings)


def build(asset, levels, weighted=False):
    """Give asset one LOD per (triangle fraction, screen size) pair, LOD0 first.

    weighted applies weigh() to the reduced LODs. Returns the fractions used; a
    level is raised only when its requested fraction drops a section.
    """
    levels = list(levels)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=fraction, screen_size=screen)
                                  for fraction, screen in levels]
    if editor.set_lods(asset, options) < 0 or asset.get_num_lods() != len(levels):
        raise RuntimeError('LOD build failed: ' + asset.get_path_name())
    if weighted:
        for index in range(1, len(levels)):
            weigh(editor, asset, index)
    fractions = [fraction for fraction, _ in levels]
    base = slots(asset, editor, 0)
    for index in range(1, len(levels)):
        while asset.get_num_sections(index) < len(base):
            if fractions[index] >= fractions[index - 1]:
                raise RuntimeError('LOD%d of %s loses a section even at LOD%d\'s fraction'
                                   % (index, asset.get_path_name(), index - 1))
            fractions[index] = min(fractions[index - 1], fractions[index] * STEP)
            settings = editor.get_lod_reduction_settings(asset, index)
            settings.percent_triangles = fractions[index]
            editor.set_lod_reduction_settings(asset, index, settings)
        for section, slot in enumerate(base):
            if editor.get_lod_material_slot(asset, index, section) != slot:
                editor.set_lod_material_slot(asset, slot, index, section)
    if any(slots(asset, editor, index) != base for index in range(1, len(levels))):
        raise RuntimeError('Reduced LOD section binding failed: ' + asset.get_path_name())
    return fractions
