"""Import the approved oak frame. The town banner still supplies both cloth faces."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote, require, save, set_reduced_lods
from material_graph_edit import require_no_play_session
from timber_bridge_materials import shader

ROOT = '/Game/Mattekar/Rendition/WorldArt/Signs/AluvianFrame/'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/Signs/AluvianFrame'


def build():
    require_no_play_session('Importing the Aluvian banner frame')
    path = SOURCE / 'frame.mesh.json'
    provenance = json.loads((SOURCE / 'provenance.json').read_text())
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != provenance['files'][path.name]:
        raise ValueError('Banner frame payload differs from the pinned export')
    frame = json.loads(data)
    palettes = {role: 'float3(' + ','.join(map(str, rgb)) + ')' for role, rgb in frame['palette'].items()}
    palette = '(C.b < .25 ? {oak} : (C.b < .75 ? {end} : {batten}))'.format(**palettes)
    wood_path = ROOT + 'M_FieldOak'
    wood = promote(shader('oak', {}, oak_palette=palette), wood_path)
    pins = require('/Game/Mattekar/Rendition/Holtburg/Grocer/M_Sign_iron')
    mesh = u.new_object(u.DynamicMesh)
    for role, section in frame['sections'].items():
        buffers = u.GeometryScriptSimpleMeshBuffers()
        buffers.vertices = [u.Vector(*p) for p in section['vertices']]
        buffers.triangles = [u.IntVector(*p) for p in section['triangles']]
        buffers.normals = [u.Vector(*p) for p in section['normals']]
        buffers.uv0 = [u.Vector2D(*p) for p in section['uvs']]
        colors = {'oak': 0, 'end': .5, 'batten': 1}
        iron = role == 'iron'
        color = u.LinearColor(1, 1, 1, 1) if iron else u.LinearColor(*frame['wear'], colors[role], 1)
        buffers.vertex_colors = [color] * len(buffers.vertices)
        u.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, int(iron))
    mesh.weld_mesh_edges(u.GeometryScriptWeldEdgesOptions())
    target = ROOT + 'SM_FieldFrame'
    if u.EditorAssetLibrary.does_asset_exist(target):
        asset = require(target)
    else:
        create = u.GeometryScriptCreateNewStaticMeshAssetOptions()
        create.enable_collision = False
        asset, outcome = u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh, target, create)
        if not asset or outcome != u.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Could not create ' + target)
    options = u.GeometryScriptCopyMeshToAssetOptions()
    options.replace_materials = True
    options.new_materials = [wood, pins]
    options.new_material_slot_names = ['Oak', 'Pins']
    options.enable_recompute_normals = False
    _, outcome = u.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(mesh, asset, options, u.GeometryScriptMeshWriteLOD())
    if outcome != u.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Could not build ' + target)
    set_reduced_lods(asset, ((1, 1), (.55, .24), (.23, .08)))
    save(asset)


if __name__ == '__main__':
    build()
