"""Save the accepted ceiling assets without a preview or private source checkout."""
from pathlib import Path
import hashlib
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_olthoi_hive import geometry
from material_graph_edit import require_no_play_session
from olthoi_ceiling_material import SOURCE, ROOT, create


def payload():
    record = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['schema'] != 'mattekar.olthoi-ceiling.payload.v1' or record['spdx_license'] != 'MIT':
        raise ValueError('Invalid ceiling payload identity/license')
    for name, digest in record['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Ceiling payload mismatch: '+name)
    return record


def build():
    require_no_play_session('Save permanent Olthoi ceiling additions')
    record = payload()
    tissue = create()
    spine = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/M_floor')
    if not spine:
        raise RuntimeError('Missing saved chitin donor')
    layout = json.loads((SOURCE/'layout.json').read_text(encoding='ascii'))
    for piece in layout['pieces']:
        name = piece['name']
        levels = json.loads((SOURCE/(name+'.mesh.json')).read_bytes())
        mesh = geometry(name, levels, tissue if piece['gill'] else spine,
                        None, root=ROOT, projected_repeat_centimeters=128)
        mesh.set_editor_property('generate_mesh_distance_field', False)
        if piece['gill']:
            mesh.set_editor_property('positive_bounds_extension', unreal.Vector(18, 18, 18))
            mesh.set_editor_property('negative_bounds_extension', unreal.Vector(18, 18, 18))
        save(mesh)
        counts = [mesh.get_num_triangles(index) for index in range(4)]
        if counts != record['triangles'][name]:
            raise RuntimeError('Ceiling topology changed: '+name)
        print('CEILING_SAVED', name, counts)
    print('CEILING_IMPORT_COMPLETE', len(layout['pieces']), 'saved pieces')


if __name__ == '__main__':
    build()
