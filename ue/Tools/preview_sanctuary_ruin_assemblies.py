"""Bounded Arwic Sanctuary support/capital audition; no saved asset changes."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from art_preview_session import Session, valid, world
from import_sanctuary_tapered_pillars import make_finish
from preview_sanctuary_watchtower import batches

PREPARED = '_sanctuary_ruin_assembly_meshes'
STATE = '_sanctuary_ruin_assembly_sessions'
IDENTITIES = {'short_support': '0x0200024B', 'capital': '0x01000B53', 'fallen_support': '0x0200024C'}
STONE = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Tapered/M_Stone'


def prepare(geometry_path, capital_shader_path):
    if world():
        raise RuntimeError('Stop PIE before preparing the Sanctuary assembly audition')
    data = json.loads(Path(geometry_path).read_text(encoding='ascii'))
    if set(data) != set(IDENTITIES):
        raise ValueError('Expected the authored short support, capital and fallen support')
    stone = unreal.load_asset(STONE)
    if not stone:
        raise RuntimeError('Missing accepted Sanctuary stone')
    capital_stone = make_finish(Path(capital_shader_path))
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(capital_stone)
    if errors:
        raise RuntimeError('; '.join(errors))
    prepared = {}
    for name, part in data.items():
        if part['identity'] != IDENTITIES[name][2:] or len(part['lods']) != 3:
            raise ValueError('Unexpected Sanctuary assembly identity or LOD count')
        levels = []
        for geometry, screen in zip([part['geometry'], *part['lods']], (1, .48, .20, .08)):
            list(batches(geometry))
            level = unreal.AcPreviewMeshLod()
            for field, value in dict(vertices=[unreal.Vector(*v) for v in geometry['vertices']],
                    triangles=geometry['triangles'], colors=[unreal.LinearColor(*v) for v in geometry['colors']],
                    u_vs=[unreal.Vector2D(*v) for v in geometry['uvs']], screen_size=screen).items():
                level.set_editor_property(field, value)
            levels.append(level)
        mesh = unreal.AcHoltburgPreviewLibrary.create_preview_mesh_lods(
            levels, capital_stone if name == 'capital' else stone,
            projected_repeat_centimeters=83, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        expected = [len(geometry['triangles'])//3 for geometry in [part['geometry'], *part['lods']]]
        if not mesh or mesh.get_num_lods() != 4 or [mesh.get_num_triangles(i) for i in range(4)] != expected:
            raise RuntimeError('Transient assembly changed authored LODs: ' + name)
        prepared[name] = mesh
    setattr(unreal, PREPARED, prepared)
    print('SANCTUARY_ASSEMBLIES_PREPARED', {name: [mesh.get_num_triangles(i) for i in range(4)]
                                           for name, mesh in prepared.items()})


def restore():
    for session in getattr(unreal, STATE, []):
        session.restore()
    setattr(unreal, STATE, [])


def apply():
    restore()
    game = world()
    meshes = getattr(unreal, PREPARED, {})
    if not game or set(meshes) != set(IDENTITIES) or not all(valid(mesh) for mesh in meshes.values()):
        raise RuntimeError('Prepare the meshes outside PIE, then start PIE at Arwic')
    origin = unreal.GameplayStatics.get_world_origin_location(game)
    offset = unreal.Vector(origin.x, origin.y, origin.z)
    sessions = []
    setattr(unreal, STATE, sessions)
    counts = dict.fromkeys(IDENTITIES, 0)
    try:
        for actor in unreal.GameplayStatics.get_all_actors_of_class(game, unreal.Actor):
            for source in actor.get_components_by_class(unreal.StaticMeshComponent):
                position = source.get_world_location() + offset
                # The live Arwic ruins; no global identity route is changed.
                if not (3800000 <= position.x <= 3809000 and -3252000 <= position.y <= -3230000):
                    continue
                for name, identity in IDENTITIES.items():
                    if source.component_has_tag('AcSource_' + identity):
                        session = Session(dict(source_id=identity, at=list(position.to_tuple()),
                                               mesh=meshes[name], lod=-1))
                        sessions.append(session)
                        session.resume()
                        counts[name] += 1
        if not all(counts.values()):
            raise RuntimeError('The selected Arwic assembly is not fully streamed')
    except Exception:
        restore()
        raise
    print('SANCTUARY_ASSEMBLIES_PREVIEW', counts)


def status():
    reports = [session.status() for session in getattr(unreal, STATE, [])]
    result = dict(sessions=len(reports), states=[report.get('state') for report in reports],
                  ready=all(report.get('ready_for_capture') for report in reports) if reports else False)
    print('SANCTUARY_ASSEMBLIES_STATUS', result)
    return reports


if __name__ == '__main__':
    action = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if action == 'prepare':
        prepare(*sys.argv[2:])
    elif action == 'apply':
        apply()
    elif action == 'restore':
        restore()
    elif action == 'status':
        status()
    else:
        raise ValueError('Unknown Sanctuary assembly preview action')
