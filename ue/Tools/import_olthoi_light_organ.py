"""Save the accepted light organ from the public original payload, outside PIE."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from import_olthoi_hive import geometry
from import_cottage_props import save
from material_graph_edit import require_no_play_session
import olthoi_light_organ_materials as finishes


def build():
    require_no_play_session('Saving Olthoi light organs')
    source=finishes.SOURCE
    record=json.loads((source/'payload.json').read_text(encoding='ascii'))
    if record['schema']!='mattekar.olthoi-light-organ.v1' or record['spdx_license']!='MIT':
        raise ValueError('Invalid organ payload')
    for name,digest in record['files'].items():
        path=(source/name).resolve()
        if not path.is_relative_to(source.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Organ payload mismatch: '+name)
    data=json.loads((source/'geometry.mesh.json').read_bytes())
    if set(data)!={'root','membrane'}:raise ValueError('Incomplete organ geometry')
    skin=save_material(finishes.create(),finishes.ROOT+'M_membrane')
    root=unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiAcidBasin/M_chitin')
    if not root:raise RuntimeError('Missing shared chitin finish')
    for name,levels in data.items():
        mesh=geometry(name,levels,root if name=='root' else skin,None,root=finishes.ROOT,projected_repeat_centimeters=60)
        # Shallow dressing: the accepted tunnel beneath supplies GI/occlusion.
        mesh.set_editor_property('generate_mesh_distance_field',False)
        save(mesh)
        counts=[mesh.get_num_triangles(i) for i in range(4)]
        if counts!=record['triangles'][name]:raise RuntimeError('Organ topology changed: '+name)
        print('LIGHT_ORGAN_SAVED',name,counts)


if __name__=='__main__':build()
