"""Reimport only the two native-identity-corrected tower gallery returns."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_sho_smith import mesh
from import_sho_tower import payload, SOURCE, ROOT
from material_graph_edit import require_no_play_session


def build():
    require_no_play_session('Importing the corrected tower gallery return owners')
    document = payload()
    assert document['return_owner_repair']['room_shapes'] == ['03630008', '0363000A']
    materials = {role: unreal.load_asset(path) for role, path in json.loads((SOURCE / 'reuse.json').read_text()).items()}
    assert all(materials.values())
    policies = json.loads((SOURCE / 'counts.json').read_text())
    owners = ('room_03630008', 'room_0363000A')
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        for owner, side in zip(owners, (-1, 1)):
            asset = mesh(owner, materials, policies[owner], source=SOURCE, root=ROOT)
            actual = asset.get_bounding_box()
            assert max(abs(actual.min.x), abs(actual.max.x)) <= 110
            assert 490 <= actual.min.z <= actual.max.z <= 760
            assert all(690 <= y * side <= 760 for y in (actual.min.y, actual.max.y))
            print('TOWER_RETURN_OWNER_SAVED', owner, [asset.get_num_triangles(i) for i in range(asset.get_num_lods())])
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))


if __name__ == '__main__':
    build()
