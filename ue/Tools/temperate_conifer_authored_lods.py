"""Install whole-spray distance crowns from the public authored payloads."""
import hashlib
import json
from pathlib import Path
import unreal


# Measured original cone diameter at grade (extrapolated from the straight sides)
# and depth in cm. Setup aliases share the same mesh. No original geometry is needed.
_FIR = (307.4, 382.5)
_TIERED = (231.0, 174.3)
ROOT_PROFILES = {
    # The bent pair have separate, round root toes outside the trunk.
    'temperate-bent-evergreen-tree': (326.7, 387.4, True),
    'temperate-small-bent-evergreen-tree': (245.1, 290.5, True),
    'temperate-small-bent-evergreen-tree-v1': (245.1, 290.5, True),
    'temperate-perky-green-fir': _FIR,
    'temperate-perky-blue-fir': _FIR,
    'temperate-weathered-ochre-fir': _FIR,
    'temperate-perky-tall-fir': _FIR,
    'temperate-perky-giant-fir': _FIR,
    'temperate-hanging-great-fir': (537.9, 669.3),
    # temperate-perky-tiered-fir, snow-laden-tiered-fir and their -v1 variants author their own
    # non-tapering fluted root skirt to -1.45 m below grade (inside _TIERED's 174.3 cm depth)
    # so steep hillsides never expose a bevelled cut.
    'snow-laden-blue-fir': _FIR,
    'snow-laden-green-fir': _FIR,
    # temperate-forked-weeping-tree and its -v1 variant author their own continuous-skin
    # diving root skirt to -4.84 m below grade so hillsides never show an undercut or bevelled cut.
    'temperate-swamp-large-green-tree': (372.9, 391.8),
    'temperate-swamp-large-green-tree-v1': (372.9, 391.8),
    'temperate-short-green-wetland': (372.9, 391.8),
    'temperate-swamp-yellow-tree': (297.1, 233.6),
    'temperate-compact-yellow-wetland': (297.1, 233.6),
    'temperate-compact-yellow-wetland-v1': (297.1, 233.6),
}


def taper_roots(mesh):
    """Apply after assembly so the trunk, root toes and every lower LOD use the same cone."""
    profile = ROOT_PROFILES.get(mesh.get_name())
    if profile and not unreal.AcBuriedTree.taper_roots(mesh, *profile):
        raise RuntimeError('Invalid buried root profile for ' + mesh.get_path_name())


def _bind_materials(lod,mesh):
    if len(lod.get_editor_property('static_materials')) != len(mesh.get_editor_property('static_materials')):
        raise RuntimeError('Authored LOD material slots differ from LOD0')
    for slot in range(len(lod.get_editor_property('static_materials'))):
        lod.set_material(slot, mesh.get_material(slot))


def install(mesh, *, winter=None):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before installing tree LODs')
    marker = '/Game/Mattekar/Rendition/WorldArt/'
    if not mesh.get_path_name().startswith(marker):
        raise ValueError('Authored tree LODs require a World Art mesh')
    relative = mesh.get_path_name()[len(marker):]
    folder = (relative.split('/StaticMeshes/', 1)[0].rsplit('/', 1)[0]
              if '/StaticMeshes/' in relative else relative.split('/', 1)[0])
    if winter:
        folder = 'TemperateBroadleaf' if winter.startswith('temperate-wind-broadleaf') else 'TemperateCorner'
    source = Path(unreal.Paths.project_dir())/'SourceArt/Mattekar/Rendition/WorldArt'/folder
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    settings = []
    # Sapling distance meshes include broad green backing before fine needles
    # become subpixel. Keep the detailed close crown, then preserve its area.
    screens = ((1.0, .45, .08, .025) if mesh.get_name() == 'temperate-fine-sapling'
               else (1.0, .45, .22, .10))
    # An authored asset may carry its own switch sizes (small trees switch later).
    stem = winter or mesh.get_name()
    lod0 = json.loads((source/(stem+'.provenance.json')).read_text())
    # Their count is the level count: the broadleaf distance crowns add a far LOD4 (#4568).
    screens = tuple(lod0.get('lod', {}).get('screen_sizes', screens))
    assert len(screens) >= 4 and all(a > b for a, b in zip(screens, screens[1:]))
    for screen in screens:
        setting = unreal.StaticMeshReductionSettings()
        setting.percent_triangles = 1.0
        setting.screen_size = screen
        settings.append(setting)
    # SetLodFromStaticMesh creates a MeshDescription only when appending a model.
    # Preallocating empty generated models makes its copy dereference null.
    options.reduction_settings = settings[:1]
    assert editor.set_lods_with_notification(mesh, options, False) == 1
    assets_pipe = '/Interchange/Pipelines/DefaultGLTFAssetsPipeline.DefaultGLTFAssetsPipeline'
    gltf_pipe = '/Interchange/Pipelines/DefaultGLTFPipeline.DefaultGLTFPipeline'
    pipeline = unreal.load_object(None, assets_pipe)
    pipeline.get_editor_property('mesh_pipeline').set_editor_property('generate_lightmap_u_vs', False)
    common = pipeline.get_editor_property('common_meshes_properties')
    common.set_editor_property('use_full_precision_u_vs', True)
    # Standard tangents, as tree_mesh_import explains (#4995).
    common.set_editor_property('use_high_precision_tangent_basis', False)
    params = unreal.ImportAssetParameters()
    params.is_automated = True
    params.replace_existing = True
    params.override_pipelines = [unreal.SoftObjectPath(assets_pipe), unreal.SoftObjectPath(gltf_pipe)]
    manager = unreal.InterchangeManager.get_interchange_manager_scripted()
    temporary = '/Game/__TemperateLODImport'
    # Winter includes an authored base level with the lower fork charts.
    for level in range(0 if winter else 1, len(screens)):
        name = stem+('-bare-lod' if winter else '-lod')+str(level)
        record = json.loads((source/(name+'.provenance.json')).read_text())
        assert record['provenance'] == 'ProjectAuthored' and record['spdx_license'] == 'MIT'
        for suffix, key in (('.glb', 'export'), ('.mesh.json', 'promotion')):
            assert hashlib.sha256((source/(name+suffix)).read_bytes()).hexdigest() == record[key]['sha256']
        assert manager.import_asset(temporary, manager.create_source_data(str(source/(name+'.glb'))), params)
        manager.wait_until_all_tasks_done(False)
        lod = unreal.load_asset(temporary+'/'+name+'/StaticMeshes/'+name)
        assert isinstance(lod, unreal.StaticMesh)
        _bind_materials(lod,mesh)
        assert editor.set_lod_from_static_mesh(mesh, level, lod, 0, True) == level
        build = editor.get_lod_build_settings(mesh, level)
        if not build.use_full_precision_u_vs or build.use_high_precision_tangent_basis or build.generate_lightmap_u_vs:
            build.use_full_precision_u_vs = True
            build.use_high_precision_tangent_basis = False
            build.generate_lightmap_u_vs = False
            editor.set_lod_build_settings(mesh, level, build)
        if winter and mesh.get_num_triangles(level) != record['geometry']['triangles']:
            raise RuntimeError(f'{name} changed triangle count on import at level {level}')
        if level:
            assert 0 < mesh.get_num_vertices(level) < mesh.get_num_vertices(level-1)
    taper_roots(mesh)
    assert editor.set_lod_screen_sizes(mesh, [s.screen_size for s in settings])
    import dungeon_lod
    if dungeon_lod.kit_of(mesh) in dungeon_lod.budget.KIT_FLOORS:
        unreal.log('AUTHORED_DUNGEON_LODS '+str(dungeon_lod.apply(mesh)))
    assert unreal.EditorAssetLibrary.save_loaded_asset(mesh, only_if_is_dirty=False)
    assert unreal.EditorAssetLibrary.delete_directory(temporary)
    unreal.log('AUTHORED_LODS PASS '+mesh.get_name()+' vertices='+str([mesh.get_num_vertices(i) for i in range(len(screens))]))
