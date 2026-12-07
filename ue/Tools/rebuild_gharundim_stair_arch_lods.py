"""Rebuild only the small terrace stair arch, retaining its fitted stone and bed."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_gharundim_terrace_interior import payload, SOURCE, ROOT
from import_cottage_props import save
from material_graph_edit import require_no_play_session
import section_preserving_lods


def build():
    require_no_play_session('Rebuilding the terrace stair arch LODs')
    payload()
    policy = json.loads((SOURCE / 'counts.json').read_text(encoding='ascii'))['StairHead']
    assert policy['lod_fractions'] == [1., 1., 1., 1.]
    asset = unreal.load_asset(ROOT + 'SM_StairHead')
    assert asset and asset.get_num_triangles(0) == policy['triangles']
    print('TERRACE_STAIR_ARCH_BEFORE', [asset.get_num_triangles(i) for i in range(asset.get_num_lods())])
    def material_bindings():
        return [(str(slot.material_slot_name), slot.material_interface.get_path_name())
                for slot in asset.static_materials]

    materials = material_bindings()
    section_preserving_lods.build(asset, zip(policy['lod_fractions'], (1., .6, .25, .10)))
    assert material_bindings() == materials
    assert [asset.get_num_triangles(i) for i in range(4)] == [policy['triangles']] * 4
    save(asset)
    print('TERRACE_STAIR_ARCH_SAVED', [asset.get_num_triangles(i) for i in range(4)],
          [asset.get_num_sections(i) for i in range(4)])


if __name__ == '__main__':
    build()
