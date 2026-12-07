"""Import only the shared gallery/stair rim repair from public SourceArt."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sho_smith import mesh
from import_sho_tower import payload, SOURCE, ROOT
from material_graph_edit import require_no_play_session


def build():
    require_no_play_session('Importing the shared Sho tower rim repair')
    document = payload()
    shapes = document['rim_repair']['room_shapes']
    assert shapes == ['03630000', '03630001']
    finishes = {role: unreal.load_asset(path) for role, path in json.loads((SOURCE / 'reuse.json').read_text()).items()}
    assert all(finishes.values())
    policies = json.loads((SOURCE / 'counts.json').read_text())
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        for shape in shapes:
            owner = 'room_' + shape
            original = unreal.load_asset(ROOT + 'SM_' + owner)
            assert original
            bounds = original.get_bounding_box()
            asset = mesh(owner, finishes, policies[owner], source=SOURCE, root=ROOT)
            actual = asset.get_bounding_box()
            assert (actual.min - bounds.min).length() < .2 and (actual.max - bounds.max).length() < .2, owner
            print('TOWER_RIMS_SAVED', owner, [asset.get_num_triangles(i) for i in range(asset.get_num_lods())])
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))


if __name__ == '__main__':
    build()
