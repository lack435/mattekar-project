"""Build reduced static-mesh LODs that keep every LOD0 material section (#3419)
and optionally guard against exterior face deletion / normal flips (#9871).

UE's quadric reducer works on the whole mesh, so at a low triangle fraction it
deletes every triangle of a small section (a mortar strip, an arch frame) and the
LOD draws with fewer materials. Worse, when a rebuilt LOD has as many sections as
its previous build, UE keeps the old section map, so survivors can draw in another
section's material. Raise each reduced LOD toward the level above it until it keeps
LOD0's sections, then bind them to LOD0's slots: the reducer keeps polygon-group
order, so a full section list lines up index for index.

When preserve_surfaces=True, each reduced LOD is also probed along LOD0's exposed
exterior face normals (GeometryScript BVH raycasts). Any level that opens holes or
flips faces past the threshold is raised up to lod_surface_guard.level_ceiling(),
or dropped when even that ceiling collapses, keeping LOD0 bit-for-bit untouched.
"""
import unreal

import collision_lod
import lod_surface_guard as guard

STEP = 1.25


def slots(asset, editor, level):
    return [editor.get_lod_material_slot(asset, level, section) for section in range(asset.get_num_sections(level))]


def weigh(editor, asset, index, highest=False):
    """The kits' reduced-LOD weights: keep vertex colour and silhouette, then shading."""
    settings = editor.get_lod_reduction_settings(asset, index)
    shading = unreal.MeshFeatureImportance.HIGHEST if highest else unreal.MeshFeatureImportance.HIGH
    texture = unreal.MeshFeatureImportance.HIGHEST if highest else settings.texture_importance
    if (settings.vertex_color_importance == unreal.MeshFeatureImportance.HIGHEST and
            settings.silhouette_importance == unreal.MeshFeatureImportance.HIGHEST and
            settings.shading_importance == shading and
            settings.texture_importance == texture):
        return
    settings.vertex_color_importance = unreal.MeshFeatureImportance.HIGHEST
    settings.silhouette_importance = unreal.MeshFeatureImportance.HIGHEST
    settings.shading_importance = shading
    settings.texture_importance = texture
    editor.set_lod_reduction_settings(asset, index, settings)


def _read_render_dyn(asset, lod_index):
    queries = unreal.GeometryScript_MeshQueries
    lists = unreal.GeometryScript_List
    dyn = unreal.DynamicMesh()
    _, outcome = unreal.GeometryScript_AssetUtils.copy_mesh_from_static_mesh(
        asset, dyn, unreal.GeometryScriptCopyMeshFromAssetOptions(),
        unreal.GeometryScriptMeshReadLOD(lod_type=unreal.GeometryScriptLODType.RENDER_DATA, lod_index=lod_index))
    if outcome != unreal.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Surface guard could not read LOD%d of %s' % (lod_index, asset.get_path_name()))
    _, pos_l, _ = queries.get_all_vertex_positions(dyn, False)
    _, idx_l, _ = queries.get_all_triangle_indices(dyn, False)
    vertices = [(p.x, p.y, p.z) for p in lists.convert_vector_list_to_array(pos_l)]
    triangles = [(t.x, t.y, t.z) for t in lists.convert_triangle_list_to_array(idx_l)]
    if not triangles:
        raise RuntimeError('Surface guard read zero triangles on LOD%d of %s' % (lod_index, asset.get_path_name()))
    normals, areas = guard.triangle_normals_and_areas(vertices, triangles)
    for ti, (a, b, c) in enumerate(triangles):
        if a >= 0 and b >= 0 and c >= 0 and areas[ti] > 1e-6:
            ue_n = queries.get_triangle_face_normal(dyn, ti)
            if isinstance(ue_n, tuple):
                ue_n = next(x for x in ue_n if isinstance(x, unreal.Vector))
            if ue_n.x * normals[ti][0] + ue_n.y * normals[ti][1] + ue_n.z * normals[ti][2] < 0.0:
                normals = [(-nx, -ny, -nz) for nx, ny, nz in normals]
            break
    return dyn, vertices, triangles, (normals, areas)


def _exterior_probes(asset, count=guard.DEFAULT_SAMPLE_COUNT, probe_cm=guard.DEFAULT_PROBE_CM):
    spatial = unreal.GeometryScript_MeshSpatial
    dyn0, vertices, triangles, meta = _read_render_dyn(asset, 0)
    normals, areas = meta
    raw = guard.sample_surface_points(vertices, triangles, normals, areas, count=count * 3, seed=guard.DEFAULT_SEED)
    if not raw:
        raise RuntimeError('Surface guard sampled zero LOD0 points on ' + asset.get_path_name())
    _, bvh0 = spatial.build_bvh_for_mesh(dyn0)
    opts = unreal.GeometryScriptSpatialQueryOptions()
    opts.max_distance = probe_cm * 2.0
    probes = []
    for (px, py, pz), n in raw:
        if len(probes) >= count:
            break
        orig = unreal.Vector(px + probe_cm * n[0], py + probe_cm * n[1], pz + probe_cm * n[2])
        direction = unreal.Vector(-n[0], -n[1], -n[2])
        _, hit, out = spatial.find_nearest_ray_intersection_with_mesh(dyn0, bvh0, orig, direction, opts)
        if out == unreal.GeometryScriptSearchOutcomePins.FOUND and 0 <= hit.hit_triangle_id < len(normals):
            if abs(hit.ray_parameter - probe_cm) < 0.25:
                nh = normals[hit.hit_triangle_id]
                if nh[0] * n[0] + nh[1] * n[1] + nh[2] * n[2] > 0.9:
                    probes.append((orig, direction, n))
    if not probes:
        raise RuntimeError('Surface guard found zero exposed exterior probes on ' + asset.get_path_name())
    return probes


def _measure_surface(asset, lod_index, probes, probe_cm=guard.DEFAULT_PROBE_CM):
    if not probes:
        raise RuntimeError('Surface guard has no probes for ' + asset.get_path_name())
    spatial = unreal.GeometryScript_MeshSpatial
    dk, _, _, meta = _read_render_dyn(asset, lod_index)
    normals_k = meta[0]
    _, bvh = spatial.build_bvh_for_mesh(dk)
    opts = unreal.GeometryScriptSpatialQueryOptions()
    opts.max_distance = probe_cm * 4.0
    cosines = []
    for orig, direction, n0 in probes:
        _, hit, out = spatial.find_nearest_ray_intersection_with_mesh(dk, bvh, orig, direction, opts)
        if out != unreal.GeometryScriptSearchOutcomePins.FOUND or not (0 <= hit.hit_triangle_id < len(normals_k)):
            cosines.append(None)
        else:
            nk = normals_k[hit.hit_triangle_id]
            cosines.append(n0[0] * nk[0] + n0[1] * nk[1] + n0[2] * nk[2])
    return guard.damaged_share(cosines)


def _set_fraction(editor, asset, index, fraction):
    settings = editor.get_lod_reduction_settings(asset, index)
    settings.percent_triangles = fraction
    editor.set_lod_reduction_settings(asset, index, settings)


def _bind_sections(asset, editor, base):
    for index in range(1, asset.get_num_lods()):
        for section, slot in enumerate(base):
            if editor.get_lod_material_slot(asset, index, section) != slot:
                editor.set_lod_material_slot(asset, slot, index, section)
    if any(slots(asset, editor, index) != base for index in range(1, asset.get_num_lods())):
        raise RuntimeError('Reduced LOD section binding failed: ' + asset.get_path_name())


def _level_ok(asset, index, base_count, probes, max_p95_deg, max_bad_share):
    if asset.get_num_sections(index) < base_count:
        return False
    p95, bad = _measure_surface(asset, index, probes)
    return guard.is_clean(p95, bad, max_p95_deg=max_p95_deg, max_bad_share=max_bad_share)


def _apply_lods(asset, editor, levels, weighted, highest):
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=fraction, screen_size=screen)
                                  for fraction, screen in levels]
    if editor.set_lods(asset, options) < 0 or asset.get_num_lods() != len(levels):
        raise RuntimeError('LOD build failed: ' + asset.get_path_name())
    if weighted or highest:
        for index in range(1, len(levels)):
            weigh(editor, asset, index, highest=highest)


def build(asset, levels, weighted=False, *, preserve_surfaces=False,
          max_p95_deg=guard.DEFAULT_MAX_P95_DEG, max_bad_share=guard.DEFAULT_MAX_BAD_SHARE,
          drop_weak=True):
    """Give asset one LOD per (triangle fraction, screen size) pair, LOD0 first.

    weighted applies weigh() to the reduced LODs. preserve_surfaces additionally
    probes LOD0 exterior normals and raises or drops reduced levels that open
    holes or flip faces. Returns the list of fractions used.
    """
    levels = list(levels)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    _apply_lods(asset, editor, levels, weighted=weighted, highest=preserve_surfaces)
    fractions = [fraction for fraction, _ in levels]
    base = slots(asset, editor, 0)
    if not preserve_surfaces:
        for index in range(1, len(levels)):
            while asset.get_num_sections(index) < len(base):
                if fractions[index] >= fractions[index - 1]:
                    raise RuntimeError('LOD%d of %s loses a section even at LOD%d\'s fraction'
                                       % (index, asset.get_path_name(), index - 1))
                fractions[index] = min(fractions[index - 1], fractions[index] * STEP)
                _set_fraction(editor, asset, index, fractions[index])
        _bind_sections(asset, editor, base)
        return fractions

    probes = _exterior_probes(asset)
    kept = [levels[0]]
    # UE reduces LOD1..N relative to LOD0's rendered triangles (scale 1.0).
    prev_rel = 1.0
    prev_tris = asset.get_num_triangles(0)
    dropped = False
    for index in range(1, len(levels)):
        req, screen = levels[index]
        ceiling = guard.level_ceiling(req, prev_rel)
        if req > ceiling and drop_weak:
            dropped = True
            continue
        if _level_ok(asset, index, len(base), probes, max_p95_deg, max_bad_share):
            kept.append((req, screen))
            prev_rel = req
            prev_tris = asset.get_num_triangles(index)
            continue
        # Test ceiling once; if even the ceiling collapses, drop immediately when allowed.
        high = ceiling if drop_weak else prev_rel
        if high <= req:
            if drop_weak:
                dropped = True
                continue
            raise RuntimeError('LOD%d of %s collapses even at ceiling %.3f' % (index, asset.get_path_name(), high))
        _set_fraction(editor, asset, index, high)
        if not _level_ok(asset, index, len(base), probes, max_p95_deg, max_bad_share):
            if drop_weak:
                dropped = True
                continue
            raise RuntimeError('LOD%d of %s collapses even at %.3f' % (index, asset.get_path_name(), high))
        # One midpoint refinement between req and high so we do not over-allocate triangles.
        chosen = high
        mid = 0.5 * (req + high)
        if mid > req * 1.05 and mid < high * 0.95:
            _set_fraction(editor, asset, index, mid)
            if _level_ok(asset, index, len(base), probes, max_p95_deg, max_bad_share):
                chosen = mid
            else:
                _set_fraction(editor, asset, index, high)
        tris = asset.get_num_triangles(index)
        if drop_weak and chosen > req and tris > prev_tris * (guard.MAX_SHARE + 0.05):
            dropped = True
            continue
        kept.append((chosen, screen))
        prev_rel = chosen
        prev_tris = tris

    if dropped:
        _apply_lods(asset, editor, kept, weighted=weighted, highest=True)
    _bind_sections(asset, editor, base)
    return [fraction for fraction, _ in kept]


def refit(asset, levels, weighted=False, *, preserve_surfaces=True,
          max_p95_deg=guard.DEFAULT_MAX_P95_DEG, max_bad_share=guard.DEFAULT_MAX_BAD_SHARE,
          drop_weak=True):
    """Refit an already-saved StaticMesh's LODs while keeping LOD0 and build settings intact."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    lod0_bs = editor.get_lod_build_settings(asset, 0)
    full_uv = lod0_bs.use_full_precision_u_vs
    mikk = lod0_bs.use_mikk_t_space
    lod0_frac = editor.get_lod_reduction_settings(asset, 0).percent_triangles
    levels = list(levels)
    levels[0] = (lod0_frac, levels[0][1])
    fractions = build(asset, levels, weighted=weighted, preserve_surfaces=preserve_surfaces,
                      max_p95_deg=max_p95_deg, max_bad_share=max_bad_share, drop_weak=drop_weak)
    for lod in range(asset.get_num_lods()):
        bs = editor.get_lod_build_settings(asset, lod)
        if bs.use_full_precision_u_vs != full_uv or bs.use_mikk_t_space != mikk:
            bs.use_full_precision_u_vs = full_uv
            bs.use_mikk_t_space = mikk
            editor.set_lod_build_settings(asset, lod, bs)
    col_lod = asset.get_editor_property('lod_for_collision')
    if col_lod >= asset.get_num_lods():
        asset.set_editor_property('lod_for_collision', asset.get_num_lods() - 1)
    return fractions


def save_refit(asset):
    """Save a refitted StaticMesh without running destructive LOD0 vertex re-indexing."""
    collision_lod.apply(asset)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Could not save ' + asset.get_path_name())
    return asset
