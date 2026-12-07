"""Reduce the authored flowering bushes without erasing their blooms."""
import unreal


def _read(mesh, level=0):
    result = unreal.DynamicMesh()
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        mesh, result, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(
            lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=level))
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Cannot read flower-bush LOD: ' + mesh.get_path_name())
    return result


def _violet(color):
    return color.r > .20 and color.b > .24 and color.r > color.g * 1.5 and color.b > color.g * 1.5


def _yellow(color):
    # Gold petals are (.62, .43, .04); the bark (.075, .05, .024) and every leaf
    # (green above red) fail, whether the colour reads back linear or sRGB.
    return color.r > .45 and color.g > .2 and color.r > color.g and color.b < color.r * .5


# Each bush's bloom colour. The gold bush is the violet bush's recipe in yellow (#7312).
BLOOMS = {
    'temperate-low-bush': _violet,
    'temperate-violet-bush': _violet,
    'temperate-gold-bush': _yellow,
}


def _flowers(mesh, bloom):
    # These authored assets have one material: the bloom is vertex colour, not a
    # separate section. Whole-mesh reduction deletes all 600 petal triangles
    # before touching the much larger leaves, even with colour importance high.
    result = []
    for triangle in range(mesh.get_triangle_count()):
        _, first, second, third, valid = mesh.get_triangle_vertex_colors(triangle)
        if not valid:
            raise RuntimeError('Flower bush lost its vertex colours')
        if any(bloom(color) for color in (first, second, third)):
            result.append(triangle)
    return result


def _delete(mesh, triangles):
    indices = unreal.GeometryScript_List.convert_array_to_index_list(triangles)
    _, deleted = mesh.delete_triangles_from_mesh(indices)
    if deleted != len(triangles):
        raise RuntimeError('Flower-bush split failed')
    mesh.compact_mesh()


def install(mesh):
    """Keep the authored blooms intact; reduce only their supporting foliage."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding flower-bush LODs')
    bloom = BLOOMS.get(mesh.get_name())
    if not bloom:
        raise ValueError('This LOD recipe is for the authored flowering bushes: ' + ', '.join(BLOOMS))
    petals = _read(mesh)
    flower_ids = _flowers(petals, bloom)
    if not flower_ids or len(flower_ids) == petals.get_triangle_count():
        raise RuntimeError('Expected both flowers and supporting foliage')
    _delete(petals, sorted(set(range(petals.get_triangle_count())) - set(flower_ids)))
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(
        percent_triangles=1.0, screen_size=1.0)]
    if editor.set_lods_with_notification(mesh, options, False) != 1:
        raise RuntimeError('Cannot reset flower-bush reduced LODs')
    # Individual petals already consist of just two triangles. At distance,
    # retaining them costs only 600 triangles and preserves the flower coverage.
    # Branch pivots, wind alpha, normals and every UV channel travel with them.
    for level, fraction in enumerate((.5, .2, .08), 1):
        body = _read(mesh)
        _delete(body, _flowers(body, bloom))
        target = max(1, round(body.get_triangle_count() * fraction))
        body.apply_simplify_to_triangle_count(
            target, unreal.GeometryScriptSimplifyMeshOptions())
        body.append_mesh(petals, unreal.Transform())
        _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(
            body, mesh, unreal.GeometryScriptCopyMeshToAssetOptions(
                enable_recompute_normals=False, enable_recompute_tangents=False),
            unreal.GeometryScriptMeshWriteLOD(lod_index=level))
        if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Cannot write flower-bush LOD ' + str(level))
        build = editor.get_lod_build_settings(mesh, level)
        build.use_full_precision_u_vs = True
        build.use_high_precision_tangent_basis = False  # standard tangents, see tree_mesh_import (#4995)
        build.generate_lightmap_u_vs = False
        editor.set_lod_build_settings(mesh, level, build)
        if len(_flowers(_read(mesh, level), bloom)) != len(flower_ids):
            raise RuntimeError('Flower-bush LOD lost its blooms: ' + str(level))
    if not editor.set_lod_screen_sizes(mesh, [1.0, .45, .22, .10]):
        raise RuntimeError('Cannot set flower-bush LOD screen sizes')
    unreal.log('FLOWER_LODS PASS ' + mesh.get_path_name() + ' triangles=' +
               str([mesh.get_num_triangles(i) for i in range(4)]))
