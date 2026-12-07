"""Save the gallery additions from the public payload without a private checkout."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import save
from import_olthoi_hive import geometry
from material_graph_edit import require_no_play_session
import olthoi_gallery_materials as finishes


def payload():
    source = finishes.SOURCE
    record = json.loads((source/'payload.json').read_text(encoding='ascii'))
    if record['schema'] != 'mattekar.olthoi-gallery.payload.v1' or record['spdx_license'] != 'MIT':
        raise ValueError('Invalid gallery payload identity/license')
    for name, digest in record['files'].items():
        path = (source/name).resolve()
        if not path.is_relative_to(source.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Gallery payload mismatch: '+name)
    return record


def build():
    require_no_play_session('Save permanent Olthoi gallery additions')
    record = payload()
    tissue = finishes.tissue()
    ceiling = finishes.ceiling()
    spine = unreal.load_asset(finishes.DONOR+'M_floor')
    if not spine:
        raise RuntimeError('Missing saved tunnel spine finish')
    for material in (tissue, ceiling, spine):
        problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if problems:
            raise RuntimeError(str(problems))
    data = json.loads((finishes.SOURCE/'geometry.mesh.json').read_bytes())
    for name, levels in data.items():
        mesh = geometry(name, levels, tissue if name.startswith('bank_roots') else spine,
                        None, root=finishes.ROOT, projected_repeat_centimeters=128)
        mesh.set_editor_property('generate_mesh_distance_field', False)
        save(mesh)
        counts = [mesh.get_num_triangles(i) for i in range(4)]
        if counts != record['triangles'][name]:
            raise RuntimeError('Gallery topology changed: '+name)
        print('GALLERY_SAVED', name, counts)
    print('GALLERY_IMPORT_COMPLETE', len(data), 'saved pieces')


if __name__ == '__main__':
    build()
