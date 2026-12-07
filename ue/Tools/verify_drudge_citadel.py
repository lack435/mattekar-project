"""Read back the saved reinforced room kit: levels, bindings, bounds, LOD rule and public dependencies.

Run outside PIE: import verify_drudge_citadel; verify_drudge_citadel.verify()
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_drudge_citadel import lining_material, payload, ROOT
from verify_olthoi_tunnel_floor import dependencies
import dungeon_lod


def verify():
    record = payload()
    finish = unreal.load_asset(ROOT + 'M_finish')
    pit = unreal.load_asset(ROOT + 'M_pit_shaft')
    slab = unreal.load_asset(ROOT + 'M_ceiling_slabs')
    air = unreal.load_asset(ROOT + 'M_shaft')
    timber = unreal.load_asset(ROOT + 'M_worn_timber')
    if not all((finish, pit, slab, timber, air)) or air.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_ADDITIVE:
        raise RuntimeError('Missing saved reinforced room materials')
    report = {}
    for name, entry in record['meshes'].items():
        path = ROOT + 'SM_' + name
        mesh = unreal.load_asset(path)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved levels: ' + name)
        expected = lining_material(name, finish, pit, slab, timber)
        if mesh.get_material(0) != expected or mesh.get_editor_property('nanite_settings').enabled:
            raise RuntimeError('Wrong saved finish or render mode: ' + name)
        if mesh.get_editor_property('generate_mesh_distance_field'):
            raise RuntimeError('Lining duplicates the native shell in Lumen: ' + name)
        counts = [mesh.get_num_triangles(level) for level in range(4)]
        if counts != entry['triangles']:
            raise RuntimeError('Changed saved topology: %s %s' % (name, counts))
        low, high = dungeon_lod.level_extents(mesh)
        for axis in range(3):
            if abs(low[axis] - entry['bounds'][0][axis]) > .05 or abs(high[axis] - entry['bounds'][1][axis]) > .05:
                raise RuntimeError('Saved bounds changed: ' + name)
        report[path] = dict(triangles=counts, **dungeon_lod.check(mesh))
    shaft = unreal.load_asset(ROOT + 'SM_shaft')
    if not shaft or shaft.get_material(0) != air:
        raise RuntimeError('Missing saved oculus shaft')
    closure = dependencies([*report, ROOT + 'SM_shaft'])
    print('SAVED_DRUDGE_CITADEL_VERIFIED', len(report), 'meshes,', sum(r['triangles'][0] for r in report.values()),
          'triangles at the first level,', closure, 'public dependency packages', report)
    return report


if __name__ == '__main__':
    verify()
