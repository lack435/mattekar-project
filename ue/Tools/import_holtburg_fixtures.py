"""Import the exact promoted, original Holtburg fixture payload into saved assets."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from preview_holtburg_doors import material as door_material
from preview_holtburg_lanterns import material
from lamp_housing_glow import light_profile


DIRECTORY = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Fixtures/'


def build():
    directory = DIRECTORY
    raw = (directory / 'holtburg-fixtures.json').read_bytes()
    provenance = json.loads((directory / 'holtburg-fixtures.provenance.json').read_text())
    if hashlib.sha256(raw).hexdigest() != provenance['promotion']['sha256']:
        raise RuntimeError('Holtburg fixture promotion hash mismatch')
    data = json.loads(raw)
    if data['schema'] != 'mattekar.authored-holtburg-fixtures.v1':
        raise RuntimeError('Unsupported Holtburg fixture payload')
    root = ROOT
    for kind in ('iron', 'glass', 'flame', 'door_hardware'):
        geometry = data['meshes'][kind]
        path = root + 'M_' + kind
        mat = (door_material(data['shaders']['door'], path) if kind == 'door_hardware' else
               material(data['shaders'][kind], kind, path))
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in geometry['vertices']], geometry['triangles'],
            [unreal.LinearColor(*v) for v in geometry['colors']],
            [unreal.Vector2D(*v) for v in geometry['uvs']], mat, root + 'SM_' + kind, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Fixture mesh import failed: ' + kind)
        for asset in (mat, mesh):
            if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
                raise RuntimeError('Fixture asset save failed: ' + asset.get_name())
    light_profile('Holtburg/street-lamp.ies', ROOT + 'LP_StreetLamp')
    print('HOLT_FIXTURES_IMPORT saved lamp and door assets')


if __name__ == '__main__':
    build()
