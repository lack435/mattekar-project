"""Read back saved gallery fields, bindings, detail levels and public dependencies."""
from pathlib import Path
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_gallery import payload
from olthoi_gallery_materials import SOURCE, ROOT, DONOR
from verify_olthoi_tunnel_floor import verify_fields, dependencies
import dungeon_lod


def verify():
    record = payload()
    tissue = unreal.load_asset(ROOT+'M_tissue')
    spine = unreal.load_asset(DONOR+'M_floor')
    if not tissue or tissue.get_editor_property('blend_mode') != unreal.BlendMode.BLEND_TRANSLUCENT:
        raise RuntimeError('Saved fungal tissue lost translucency')
    data = json.loads((SOURCE/'geometry.mesh.json').read_bytes())
    report = {}
    for name, levels in data.items():
        path = ROOT+'SM_'+name
        mesh = unreal.load_asset(path)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved gallery levels: '+name)
        expected = tissue if name.startswith('bank_roots') else spine
        if mesh.get_material(0) != expected:
            raise RuntimeError('Wrong saved gallery binding: '+name)
        counts = [mesh.get_num_triangles(i) for i in range(4)]
        if counts != record['triangles'][name]:
            raise RuntimeError('Changed saved gallery topology: '+name)
        if mesh.get_editor_property('generate_mesh_distance_field'):
            raise RuntimeError('Gallery dressing duplicates source distance fields: '+name)
        verify_fields(mesh, levels)
        report[path] = dict(triangles=counts, **dungeon_lod.check(mesh))
    closure = dependencies([*report, ROOT+'M_ceiling',
                            '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/SM_root',
                            '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiLightOrgan/SM_membrane'])
    print('SAVED_GALLERY_VERIFIED', len(report), 'meshes,', closure, 'public dependency packages', report)
    return report


if __name__ == '__main__':
    verify()
