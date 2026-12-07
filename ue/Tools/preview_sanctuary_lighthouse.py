"""Bounded lighthouse geometry/material study; existing emitters and lights stay native."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import valid, world
from import_sanctuary_tapered_pillars import make_finish
from preview_sanctuary_watchtower import TowerSession, batches

PREPARED = '_sanctuary_lighthouse_meshes'
STATE = '_sanctuary_lighthouse_session'
AT = [4774800, -1813200, 7000]


def prepare(path, shader, level=0):
    if world():
        raise RuntimeError('Stop PIE before preparing lighthouse geometry')
    levels = json.loads(Path(path).read_text(encoding='ascii'))
    if len(levels) != 4 or not 0 <= level < 4:
        raise ValueError('Expected four authored lighthouse levels')
    data = levels[level]
    finish = make_finish(Path(shader))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError(str(errors))
    meshes = []
    for chunk in batches(data):
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in chunk['vertices']], chunk['triangles'],
            [unreal.LinearColor(*v) for v in chunk['colors']],
            [unreal.Vector2D(*v) for v in chunk['uvs']], finish, '', 83, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Cannot create bounded lighthouse study batch')
        meshes.append(mesh)
    if sum(mesh.get_num_triangles(0) for mesh in meshes) != len(data['triangles'])//3:
        raise RuntimeError('Lighthouse preview changed authored topology')
    setattr(unreal, PREPARED, meshes)
    print('LIGHTHOUSE_PREPARED', level, len(meshes), 'batches;', len(data['triangles'])//3, 'triangles')


def restore():
    session = getattr(unreal, STATE, None)
    if session:
        session.restore()
    setattr(unreal, STATE, None)


def apply():
    restore()
    meshes = getattr(unreal, PREPARED, [])
    if not world() or not meshes or not all(valid(mesh) for mesh in meshes):
        raise RuntimeError('Prepare outside PIE, then start PIE at the lighthouse')
    session = TowerSession(dict(source_id='0x010011F3', at=AT, mesh=meshes[0]), meshes)
    setattr(unreal, STATE, session)
    print('LIGHTHOUSE_PREVIEW', session.resume())


def status():
    session = getattr(unreal, STATE, None)
    print('LIGHTHOUSE_STATUS', session.status() if session else 'restored')


if __name__ == '__main__':
    command = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if command == 'prepare':
        prepare(sys.argv[2], sys.argv[3], int(sys.argv[4]) if len(sys.argv) > 4 else 0)
    else:
        {'apply': apply, 'restore': restore, 'status': status}[command]()
