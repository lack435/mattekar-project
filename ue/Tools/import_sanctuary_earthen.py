"""Save the accepted earthen room from public authored inputs, outside PIE."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote, save
from material_graph_edit import require_no_play_session
import preview_sanctuary_earthen as study
import dungeon_lod
from sanctuary_earthen_fit import rooms

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/SanctuaryEarthen/'


def payload():
    manifest = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.sanctuary-earthen.payload.v2' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid earthen room payload')
    if set(manifest['files']) != {'trial.json', 'trial.hlsl', 'strata-base.png', 'strata-normal.png',
                                  'ceiling-base.png', 'ceiling-normal.png', 'mural-base.png', 'mural-detail.png'}:
        raise ValueError('Incomplete earthen source')
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Earthen payload mismatch: ' + name)
    data = json.loads((SOURCE / 'trial.json').read_text(encoding='ascii'))
    if (data['schema'] != 'mattekar.sanctuary-earthen.trial.v1' or len(data['levels']) != 4 or
            len(data['corner_levels']) != 4 or len(data['paving']['levels']) != 4):
        raise ValueError('Invalid authored levels')
    return data


def persist(levels, material, repeat, name):
    """Build saved source descriptions directly from our authored level arrays."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)

    def create(level, path):
        if unreal.EditorAssetLibrary.does_asset_exist(path):
            unreal.load_asset(path)
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            level.vertices, level.triangles, level.colors, level.u_vs, material, path,
            projected_repeat_centimeters=repeat, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cannot build authored mesh ' + path)
        return mesh

    mesh = create(levels[0], ROOT + 'SM_' + name)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
    if editor.set_lods(mesh, options) < 0:
        raise RuntimeError('Cannot initialize saved levels')
    scratch_path = ROOT + 'SM_ImportLOD'
    try:
        for index, level in enumerate(levels[1:], 1):
            scratch = create(level, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, index, scratch, 0, True) != index:
                raise RuntimeError('Cannot copy authored level ' + str(index))
            if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
                raise RuntimeError('Cannot release level scratch asset')
    finally:
        if unreal.EditorAssetLibrary.does_asset_exist(scratch_path):
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
    for index in range(4):
        settings = editor.get_lod_build_settings(mesh, index)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        settings.recompute_normals = settings.recompute_tangents = False
        editor.set_lod_build_settings(mesh, index, settings)
    expected = [len(level.triangles)//3 for level in levels]
    if [mesh.get_num_triangles(i) for i in range(4)] != expected:
        raise RuntimeError('Saved authored triangle counts changed: ' + name)
    dungeon_lod.apply(mesh)
    return save(mesh)


def build():
    require_no_play_session('Importing Sanctuary earthen rooms')
    data = payload()
    textures = study.import_maps(SOURCE, ROOT.rstrip('/'))
    for name, texture in textures.items():
        if name != 'PavingBase':
            save(texture)
    materials = [promote(study.finish(index, textures, (SOURCE/'trial.hlsl').read_text(encoding='ascii')), ROOT+name)
                 for index, name in enumerate(('M_Earth', 'M_Rock', 'M_Ground', 'M_Join'))]
    measured = rooms()
    study.join_frames(measured)
    corners = study.corner_joins(measured)
    result = {}
    for identity, frames in measured:
        for role, suffix in ((0,'earth'), (1,'mural'), (2,'paving'), (3,'join')):
            selected = [join for join in corners if join['component'] == identity] if role == 3 else frames[role]
            if not selected:
                continue
            name = identity+'_'+suffix
            builder = lambda levels, material, repeat, name=name: persist(levels, material, repeat, name)
            mesh = (study.corner_mesh(selected, data, materials[role], builder) if role == 3 else
                    study.paving_mesh(selected, data['paving'], materials[role], builder) if role == 2 else
                    study.relief_mesh(selected, role, data, materials[role], builder))
            result[mesh.get_path_name()] = [mesh.get_num_triangles(i) for i in range(4)]
    print('SANCTUARY_EARTHEN_SAVED', result)
    return result


if __name__ == '__main__':
    build()
