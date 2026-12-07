"""Import authored Tomb fits on top of the story room and passage kits."""
import hashlib
import json

import unreal as u

from import_cottage_props import save
from import_tomb_room import ROOT, SOURCE, require, save_mesh
from material_graph_edit import require_no_play_session

INPUT = SOURCE / 'Fitted'
FINISHES = ROOT + 'Fitted/Finishes'


def asset(path):
    if not path:
        return None
    return require(path if path.startswith('/') else ROOT + path)


def definitions():
    return json.loads((INPUT / 'fits.json').read_text(encoding='ascii'))


def transform(values):
    position, rotation, scale = values
    result = u.Transform()
    result.translation = u.Vector(*position)
    result.rotation = u.Quat(*rotation)
    result.scale3d = u.Vector(*scale)
    return result


def piece(row):
    part = u.AcTombPiece()
    part.set_editor_property('mesh', asset(row['mesh']))
    part.set_editor_property('finish', asset(row['finish']))
    part.set_editor_property('corner_continuation', asset(row.get('continuation')))
    part.set_editor_property('room_frame', row.get('room_frame', False))
    if 'offset' in row:
        part.set_editor_property('cell_offset', transform(row['offset']))
    part.set_editor_property('dust_sites', [u.Vector(*p) for p in row.get('dust', [])])
    return part


def apply(kit, groups):
    data = definitions()
    for group in groups:
        passage = group in ('passages', 'story_details')
        collection = 'passages' if passage else group
        current = dict(kit.get_editor_property(collection))
        for key, row in data[group].items():
            index = u.Name(key) if passage else int(key)
            fit = current.get(index) or (u.AcTombPassageRecipe() if passage else u.AcTombCell())
            for field in ('shape', 'surfaces'):
                if field in row:
                    fit.set_editor_property(field, row[field])
            if 'finishes' in row:
                fit.set_editor_property('finishes', [asset(p) for p in row['finishes']])
            if 'pieces' in row:
                fit.set_editor_property('pieces', [piece(p) for p in row['pieces']])
            if 'entry' in row:
                fit.set_editor_property('entry_chandelier', row['entry'])
            if 'art_frame' in row:
                fit.set_editor_property('art_frame', transform(row['art_frame']))
            for field, prop in (('torches', 'torch_mounts'), ('lamps', 'oil_lamps')):
                if field in row:
                    fit.set_editor_property(prop, [transform(t) for t in row[field]])
            current[index] = fit
        kit.set_editor_property(collection, current)


def lighting():
    source = (INPUT / 'lighting.json').read_text(encoding='ascii')
    for rule in json.loads(source)['rules']:
        for slot in rule.get('slots', []):
            if slot['kind'] == 'oil_lamp' and slot.get('required'):
                raise ValueError(f"Tomb oil lamp must stand down for retail lighting: {rule['id']}/{slot['id']}")
    name = 'DA_TombTurningLandingLights'
    folder = ROOT + 'Passage'
    path = folder + '/' + name
    if u.EditorAssetLibrary.does_asset_exist(path):
        recipe = require(path)
    else:
        factory = u.DataAssetFactory()
        factory.set_editor_property('data_asset_class', u.AcDungeonRecipe)
        recipe = u.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, u.AcDungeonRecipe, factory)
    recipe.set_editor_property('lighting', source)
    save(recipe)


def materials():
    import tomb_cleft_vault
    tomb_cleft_vault.build()
    library = u.MaterialEditingLibrary
    for name, row in definitions()['instances'].items():
        path = FINISHES + '/MI_' + name
        if u.EditorAssetLibrary.does_asset_exist(path):
            material = require(path)
        else:
            material = u.AssetToolsHelpers.get_asset_tools().create_asset(
                'MI_' + name, FINISHES, u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
        library.set_material_instance_parent(material, asset(row['parent']))
        for key, value in row['scalars'].items():
            library.set_material_instance_scalar_parameter_value(material, key, value)
        for key, rgba in row['vectors'].items():
            library.set_material_instance_vector_parameter_value(material, key, u.LinearColor(*rgba))
        library.update_material_instance(material)
        save(material)


def meshes(names):
    rows = definitions()['meshes']
    for name in names:
        row = rows[name]
        folder = INPUT / 'Meshes'
        if hashlib.sha256((folder / (name + '.mesh.bin')).read_bytes()).hexdigest() != row['sha256']:
            raise ValueError('Fitted mesh source mismatch: ' + name)
        save_mesh(name, folder, asset(row['material']), ROOT + 'Fitted/Meshes/SM_' + name)


def build():
    require_no_play_session('Build fitted Tomb interiors')
    materials()
    meshes(definitions()['meshes'])
    lighting()
