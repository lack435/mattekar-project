"""Build runtime distance LODs from the promoted conifer's unchanged LOD 0."""
import unreal

import section_preserving_lods


def build_lods(mesh, needle_cards=False):
    from painted_broadleaf import FORMS
    if mesh.get_name() in FORMS.values() or mesh.get_name() in ('temperate-autumn-birch', 'temperate-green-birch', 'temperate-forked-weeping-tree',
                           'temperate-twin-trunk-broadleaf', 'temperate-small-twin-broadleaf',
                           'temperate-marae-broadleaf',
                           'temperate-wind-broadleaf', 'temperate-wind-broadleaf-west',
                           'temperate-shrub-stones'):
        from temperate_conifer_authored_lods import install
        install(mesh)
        return
    from temperate_flower_lods import BLOOMS
    if mesh.get_name() in BLOOMS:
        from temperate_flower_lods import install
        install(mesh)
        return
    if needle_cards:
        from temperate_conifer_authored_lods import install
        install(mesh)
        return
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    levels = ((1.0, 1.0), (.5, .45), (.2, .22), (.08, .10))
    # Reimport already rebuilds existing LODs against the new source mesh. Avoid
    # repeating that expensive reduction when the requested settings survived.
    screens = editor.get_lod_screen_sizes(mesh)
    base = section_preserving_lods.slots(mesh, editor, 0)
    matches = mesh.get_num_lods() == len(levels) and len(screens) == len(levels)
    if matches:
        matches = all(
            abs(editor.get_lod_reduction_settings(mesh, index).percent_triangles - fraction) < 1e-6
            and abs(screens[index] - screen) < 1e-6
            and section_preserving_lods.slots(mesh, editor, index) == base
            for index, (fraction, screen) in enumerate(levels))
    if not matches:
        # A small mixed asset's foliage section can vanish at 8 percent (#3424).
        section_preserving_lods.build(mesh, levels)
    if mesh.get_num_lods() != 4:
        raise RuntimeError('Conifer LOD generation failed')
    # SetLods inherits LOD 0 build settings. Protect the semantic branch-pivot UVs
    # from half-precision storage or lightmap repacking on every generated level.
    for index in range(mesh.get_num_lods()):
        if mesh.get_num_vertices(index) <= 0:
            raise RuntimeError(f'Tree LOD {index} has an empty render buffer')
        build = editor.get_lod_build_settings(mesh, index)
        if not build.use_full_precision_u_vs or build.generate_lightmap_u_vs:
            raise RuntimeError(f'Conifer LOD {index} lost semantic UV build settings')
