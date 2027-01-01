"""Import a tree GLB with its authored branch-pivot and snow UV channels intact."""
import unreal


def warn_mesh_budget(mesh):
    """Estimate render buffers after the complete LOD chain has been installed."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    size = 0
    for level in range(mesh.get_num_lods()):
        settings = editor.get_lod_build_settings(mesh, level)
        vertices = editor.get_number_verts(mesh, level)
        # Float positions, packed tangent basis, vertex colour and semantic UVs.
        stride = 16 + (16 if settings.use_high_precision_tangent_basis else 8)
        stride += editor.get_num_uv_channels(mesh, level) * (8 if settings.use_full_precision_u_vs else 4)
        size += vertices * stride
        size += mesh.get_num_triangles(level) * 3 * (4 if vertices > 65536 else 2)
    if size > 32 * 1024**2:
        unreal.log_warning(f'{mesh.get_name()}: estimated tree buffers {size / 1024**2:.1f} MiB. '
                           'Check the 32 MiB cooked package budget.')


def import_mesh(root, asset, glb, *, nanite_enabled=False, nanite_shape='preserve_area',
                full_fallback=False):
    # Explicit import settings protect the UV channels carrying branch pivots. Tangents stay
    # standard: high precision doubles the tangent stream for a difference the bark and leaf
    # normal maps do not show, and the Rendition save guard refuses it without a stated
    # reason (AcAuthoredMeshTangents, #4995). The pivots live in UVs, not tangents.
    assets_pipe='/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf_pipe='/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline=unreal.load_object(None,assets_pipe)
    mesh_pipeline=pipeline.get_editor_property('mesh_pipeline')
    mesh_pipeline.set_editor_property('generate_lightmap_u_vs',False)
    pipeline.get_editor_property('common_meshes_properties').set_editor_property('use_full_precision_u_vs',True)
    pipeline.get_editor_property('common_meshes_properties').set_editor_property('use_high_precision_tangent_basis',False)
    params=unreal.ImportAssetParameters()
    params.set_editor_property('is_automated',True)
    params.set_editor_property('replace_existing',True)
    params.set_editor_property('override_pipelines',[unreal.SoftObjectPath(assets_pipe),unreal.SoftObjectPath(gltf_pipe)])
    manager=unreal.InterchangeManager.get_interchange_manager_scripted()
    # Interchange otherwise reduces the mesh before we can set fallback
    # quality. Its default pipeline is shared with later imports.
    previous=mesh_pipeline.get_editor_property('build_nanite')
    try:
        if full_fallback:
            mesh_pipeline.set_editor_property('build_nanite',False)
        assert manager.import_asset(root,unreal.InterchangeManager.create_source_data(str(glb)),params)
        manager.wait_until_all_tasks_done(False)
    finally:
        if full_fallback:
            mesh_pipeline.set_editor_property('build_nanite',previous)
    mesh=unreal.load_asset(root+'/'+asset+'/StaticMeshes/'+asset)
    assert isinstance(mesh,unreal.StaticMesh), 'Conifer mesh import failed'
    # Thin disconnected needles and semantic pivot UVs must survive unchanged, so the
    # shipped trees render their authored LOD chain and Nanite stays off (#1588 measured
    # the Nanite alternative; see remastered-temperate-wind-and-storm.md). TREE_NANITE
    # builds the 5.8 Nanite foliage representation instead, for that measurement.
    nanite=mesh.get_editor_property('nanite_settings')
    # Interchange's initial render build sets bDoFastBuild. The engine's Nanite
    # property-change path clears that protected flag; final rendering stays non-Nanite.
    if full_fallback:
        # Keep the original frame and topology on narrow crystal facets.
        nanite.set_editor_property('explicit_tangents',True)
        nanite.set_editor_property('fallback_target',unreal.NaniteFallbackTarget.PERCENT_TRIANGLES)
        nanite.set_editor_property('fallback_percent_triangles',1.0)
        nanite.set_editor_property('fallback_relative_error',0.0)
    nanite.set_editor_property('enabled',True)
    mesh.set_editor_property('nanite_settings',nanite)
    if nanite_enabled:
        # Pivot and rest-direction UVs are semantic, not texture coordinates: never
        # invent new values by interpolation (a lerped angle across the wrap is wrong).
        nanite.set_editor_property('lerp_u_vs',False)
        shape={'preserve_area':unreal.NaniteShapePreservation.PRESERVE_AREA,
               'voxelize':unreal.NaniteShapePreservation.VOXELIZE,
               'none':unreal.NaniteShapePreservation.NONE}[nanite_shape]
        nanite.set_editor_property('shape_preservation',shape)
        # The non-Nanite fallback is what r.Nanite=0 renders: keep it the full authored
        # LOD0 so a runtime toggle compares the render path, not a reduced mesh.
        nanite.set_editor_property('fallback_target',unreal.NaniteFallbackTarget.PERCENT_TRIANGLES)
        nanite.set_editor_property('fallback_percent_triangles',1.0)
        nanite.set_editor_property('fallback_relative_error',0.0)
    else:
        nanite.set_editor_property('enabled',False)
    mesh.set_editor_property('nanite_settings',nanite)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    build=editor.get_lod_build_settings(mesh,0)
    # Establish precision in the import pipeline, before reduction. Changing it here
    # rebuilds every existing LOD a second time on each art iteration.
    if build.use_high_precision_tangent_basis or not build.use_full_precision_u_vs or build.generate_lightmap_u_vs:
        build.use_high_precision_tangent_basis=False
        build.use_full_precision_u_vs=True
        build.generate_lightmap_u_vs=False
        editor.set_lod_build_settings(mesh,0,build)
    return mesh
