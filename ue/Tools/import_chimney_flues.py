"""Import the five authored Aluvian flues and bind the mage's existing coping."""
import hashlib
import json
from pathlib import Path
import sys

import unreal as u

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import require, save, set_reduced_lods
from material_graph_edit import require_no_play_session

ROOT = '/Game/Mattekar/Rendition/WorldArt/ChimneyFlues'
SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/WorldArt/ChimneyFlues'
TOWN = '/Game/Mattekar/Rendition/Holtburg'
FORGE = TOWN + '/Town/Remaster/M_ForgeStone'


def save_flue(name, sections, materials):
    mesh = u.new_object(u.DynamicMesh)
    for slot, section in enumerate(sections):
        buffers = u.GeometryScriptSimpleMeshBuffers()
        buffers.vertices = [u.Vector(*v) for v in section['vertices']]
        buffers.normals = [u.Vector(*v) for v in section['normals']]
        buffers.uv0 = [u.Vector2D(*v) for v in section['uv0']]
        buffers.triangles = [u.IntVector(*v) for v in section['triangles']]
        u.GeometryScript_MeshEdits.append_buffers_to_mesh(mesh, buffers, slot)
    mesh.weld_mesh_edges(u.GeometryScriptWeldEdgesOptions())
    path = ROOT + '/SM_' + name
    if u.EditorAssetLibrary.does_asset_exist(path):
        asset = require(path)
    else:
        create = u.GeometryScriptCreateNewStaticMeshAssetOptions()
        create.enable_collision = False
        asset, outcome = u.GeometryScript_NewAssetUtils.create_new_static_mesh_asset_from_mesh(mesh, path, create)
        if not asset or outcome != u.GeometryScriptOutcomePins.SUCCESS:
            raise RuntimeError('Cannot create ' + path)
    options = u.GeometryScriptCopyMeshToAssetOptions()
    options.replace_materials = True
    options.new_materials = materials
    options.new_material_slot_names = ['Coping', 'Reveal', 'LowerFlue']
    options.enable_recompute_normals = False
    _, outcome = u.GeometryScript_AssetUtils.copy_mesh_to_static_mesh(mesh, asset, options, u.GeometryScriptMeshWriteLOD())
    if outcome != u.GeometryScriptOutcomePins.SUCCESS:
        raise RuntimeError('Cannot build ' + path)
    set_reduced_lods(asset, ((1, 1), (.55, .24), (.23, .08)))
    save(asset)


def build():
    require_no_play_session('Importing chimney flues')
    provenance = json.loads((SOURCE / 'provenance.json').read_text())
    soot = require(TOWN + '/Fixtures/Props/M_hearth_soot')
    deep_path = ROOT + '/MI_DeepSoot'
    if u.EditorAssetLibrary.does_asset_exist(deep_path):
        deep = require(deep_path)
    else:
        deep = u.AssetToolsHelpers.get_asset_tools().create_asset(
            'MI_DeepSoot', ROOT, u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
    edit = u.MaterialEditingLibrary
    edit.set_material_instance_parent(deep, require('/Engine/BasicShapes/BasicShapeMaterial'))
    edit.set_material_instance_vector_parameter_value(deep, 'Color', u.LinearColor(.009, .007, .006, 1))
    edit.set_material_instance_scalar_parameter_value(deep, 'Roughness', 1)
    save(deep)
    for fixture, name, coping in (
        ('general-store', 'GeneralStore', TOWN + '/Fixtures/Props/M_hearth_stone'),
        ('grocer-cottage', 'Cottage', TOWN + '/Tavern/M_Foundation'),
        ('fletcher', 'Fletcher', FORGE), ('smith', 'Smith', FORGE), ('mage', 'Mage', FORGE),
    ):
        path = SOURCE / (fixture + '.mesh.json')
        payload = path.read_bytes()
        if hashlib.sha256(payload).hexdigest() != provenance['files'][path.name]:
            raise ValueError('Flue export differs from its source: ' + fixture)
        save_flue(name, json.loads(payload), [require(coping), soot, soot if fixture in ('general-store', 'grocer-cottage') else deep])
    rim = require(TOWN + '/Town/Remaster/SM_MageChimney')
    rim.set_material(0, require(FORGE))
    save(rim)


if __name__ == '__main__':
    build()
