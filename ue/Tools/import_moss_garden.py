"""Import original moss donors; automatic fitting reads only install-local patches."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from import_cottage_props import promote
from import_tower_house import create_mesh
from manifest_io import write_json_atomic
import moss_garden_material

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/MossGarden'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/MossGarden/'
KINDS = (4, 5, 3, 5, 4, 3, 5, 3)


def read_payload():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.moss-garden.payload.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid moss payload identity/license')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Moss payload mismatch: '+name)
    data = json.loads((SOURCE/'modules.mesh.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.moss-modules.v1' or len(data['levels'])!=4 or any(len(level)!=8 for level in data['levels']):
        raise ValueError('Invalid moss donor levels')
    return data['levels']


def import_maps():
    textures = {}
    for family in ('rock', 'moss'):
        textures[family] = {}
        for channel in ('base', 'normal'):
            name = 'T_'+family+'_'+channel
            task = unreal.AssetImportTask()
            task.filename = str(SOURCE/(family+'-'+channel+'.png'))
            task.destination_path = ROOT.rstrip('/'); task.destination_name = name
            task.automated = task.replace_existing = True; task.save = False; task.factory = unreal.TextureFactory()
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            texture = unreal.load_asset(ROOT+name)
            if not texture: raise RuntimeError('Missing '+name)
            texture.set_editor_property('srgb', channel=='base')
            texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT if channel=='base'
                                        else unreal.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
            texture.set_editor_property('never_stream', False)
            if not unreal.EditorAssetLibrary.save_loaded_asset(texture): raise RuntimeError('Cannot save '+name)
            textures[family][channel] = texture
    return textures


def save_module(levels, index, finish):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    path = ROOT+'SM_'+levels[0][index]['name']
    mesh = create_mesh(levels[0][index], finish, path, projected_repeat_centimeters=80)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
    if editor.set_lods(mesh, options)!=1: raise RuntimeError('Cannot initialize '+path)
    for lod in range(1, 4):
        scratch = create_mesh(levels[lod][index], finish, ROOT+'SM_ImportLOD', projected_repeat_centimeters=80)
        if editor.set_lod_from_static_mesh(mesh, lod, scratch, 0, True)!=lod: raise RuntimeError('Cannot import LOD')
        unreal.EditorAssetLibrary.delete_asset(ROOT+'SM_ImportLOD')
    if not editor.set_lod_screen_sizes(mesh, [1, .65, .35, .15]): raise RuntimeError('Cannot set LOD screens')
    mesh.set_editor_property('allow_cpu_access', True)
    mesh.set_editor_property('positive_bounds_extension', unreal.Vector(24, 24, 24))
    mesh.set_editor_property('negative_bounds_extension', unreal.Vector(24, 24, 24))
    for lod in range(4):
        settings = editor.get_lod_build_settings(mesh, lod)
        settings.use_full_precision_u_vs = True; settings.use_mikk_t_space = False
        editor.set_lod_build_settings(mesh, lod, settings)
    collision_lod.apply(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh): raise RuntimeError('Cannot save '+path)
    return mesh


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing moss donors')
    levels = read_payload()
    textures = import_maps()
    finishes = {kind: promote(moss_garden_material.create(textures, SOURCE, kind), ROOT+'M_'+name)
                for kind, name in ((0, 'Ground'), (4, 'Rock'), (5, 'Moss'), (3, 'Foliage'))}
    for finish in finishes.values():
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors: raise RuntimeError('; '.join(errors))
    meshes = [save_module(levels, index, finishes[kind]) for index, kind in enumerate(KINDS)]
    report = dict(meshes={m.get_path_name():[m.get_num_triangles(lod) for lod in range(4)] for m in meshes},
                  materials={m.get_path_name():str(unreal.MaterialEditingLibrary.get_statistics(m)) for m in finishes.values()})
    destination = Path(unreal.Paths.project_saved_dir())/'MossGardenImportReport.json'
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('MOSS_GARDEN_IMPORTED', destination)


if __name__=='__main__':
    build()
