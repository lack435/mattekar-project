"""Read back saved ceiling geometry, fields, LODs, wind bounds and dependency closure."""
from pathlib import Path
import json
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_olthoi_ceiling import payload
from olthoi_ceiling_material import SOURCE, ROOT
from verify_olthoi_tunnel_floor import verify_fields, dependencies
import dungeon_lod


def verify():
    record = payload()
    layout = json.loads((SOURCE/'layout.json').read_text(encoding='ascii'))
    tissue = unreal.load_asset(ROOT+'M_gills')
    spine = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/M_floor')
    if not tissue or tissue.get_editor_property('shading_model') != unreal.MaterialShadingModel.MSM_SUBSURFACE:
        raise RuntimeError('Saved gills lost subsurface shading')
    if not tissue.get_editor_property('two_sided'):
        raise RuntimeError('Saved gills lost two-sided shading')
    report = {}
    for piece in layout['pieces']:
        name = piece['name']
        levels = json.loads((SOURCE/(name+'.mesh.json')).read_bytes())
        mesh = unreal.load_asset(ROOT+'SM_'+name)
        if not mesh or mesh.get_num_lods() != 4:
            raise RuntimeError('Missing saved ceiling levels: '+name)
        if mesh.get_material(0) != (tissue if piece['gill'] else spine):
            raise RuntimeError('Wrong saved ceiling material: '+name)
        counts = [mesh.get_num_triangles(index) for index in range(4)]
        if counts != record['triangles'][name] or mesh.get_editor_property('generate_mesh_distance_field'):
            raise RuntimeError('Changed saved ceiling topology/render role: '+name)
        if piece['gill']:
            for key in ('positive_bounds_extension', 'negative_bounds_extension'):
                bounds = mesh.get_editor_property(key)
                if min(bounds.x, bounds.y, bounds.z) < 18.:
                    raise RuntimeError('Saved gill bounds do not cover wind')
        verify_fields(mesh, levels)
        report[ROOT+'SM_'+name] = dict(triangles=counts, **dungeon_lod.check(mesh))
    unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([ROOT.rstrip('/')], True)
    closure = dependencies([*report])
    print('SAVED_CEILING_VERIFIED', len(report), 'meshes', closure, 'public dependency packages', report)
    return report


if __name__ == '__main__':
    verify()
