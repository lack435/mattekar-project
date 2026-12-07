"""Import the accepted original tunnel kit from its self-contained public payload."""
from pathlib import Path
import hashlib
import json
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote
from material_graph_edit import require_no_play_session
import import_olthoi_hive as geometry_import

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/'


def payload(source=SOURCE):
    manifest = json.loads((source/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.olthoi-tunnel.payload.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid tunnel payload')
    for name, digest in manifest['files'].items():
        path = (source/name).resolve()
        if not path.is_relative_to(source.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Tunnel input mismatch: '+name)
    return json.loads((source/'profiles.json').read_text(encoding='ascii'))


def prepare():
    require_no_play_session('Saving permanent tunnel materials')
    payload()
    factory = runpy.run_path(str(SOURCE/'Recipe/olthoi-tunnel-skeleton-v1/material.py'))['create']
    for role, recipe in (('wall', 'veins'), ('infill', 'infill'), ('bed', 'canopy_span_bed'), ('roof', 'canopy_span_veins')):
        if unreal.load_asset(ROOT+'M_'+role):
            continue
        material = factory(recipe, texture_source=SOURCE/'Textures', texture_destination=ROOT+'Textures', dithered=False)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material)
        if errors:
            raise RuntimeError(role+': '+str(errors))
        promote(material, ROOT+'M_'+role)
        print('TUNNEL_MATERIAL_SAVED', role)
    for path in unreal.EditorAssetLibrary.list_assets(ROOT+'Textures', recursive=True, include_folder=False):
        if not unreal.EditorAssetLibrary.save_loaded_asset(unreal.load_asset(path)):
            raise RuntimeError('Cannot save tunnel map '+path)


def split_roof_caps(level):
    """Exclude the hidden back caps from visible underside normal averaging."""
    result = {name: list(value) for name, value in level.items()}
    duplicates = {}
    for offset in range(0, len(result['triangles']), 3):
        indices = result['triangles'][offset:offset+3]
        if max(level['vertices'][index][2] for index in indices) < 375:
            continue
        for corner, index in enumerate(indices):
            if level['vertices'][index][2] >= 375:
                continue
            if index not in duplicates:
                duplicates[index] = len(result['vertices'])
                for name in ('vertices', 'uvs', 'colors'):
                    result[name].append(level[name][index])
            result['triangles'][offset+corner] = duplicates[index]
    return result


def group(profile, source=SOURCE):
    require_no_play_session('Saving permanent tunnel meshes')
    # The gallery importer already owns the shared four-level mesh/save policy.
    for piece in payload(source)[profile]:
        levels = json.loads((source/'Meshes'/(piece['name']+'.json')).read_text())['levels']
        if piece['role'] == 'bed':
            levels = [split_roof_caps(level) for level in levels]
        material = unreal.load_asset(ROOT+'M_'+piece['role'])
        if not material:
            raise RuntimeError('Prepare tunnel materials first')
        # Walls project at 60 cm, earth at 132 cm. The network's intrinsic
        # cross-strip mapping narrows to about 4 cm per UV at its tapered tips.
        repeat = {'wall': 60, 'bed': 132, 'roof': 4}[piece['role']]
        mesh = geometry_import.geometry(piece['name'], levels, material, None, root=ROOT, projected_repeat_centimeters=repeat)
        print('TUNNEL_MESH_SAVED', mesh.get_name(), [mesh.get_num_triangles(i) for i in range(4)])


def build():
    prepare()
    for profile in payload():
        group(profile)


if __name__ == '__main__':
    build()
