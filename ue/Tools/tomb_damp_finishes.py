"""Bind the Tomb's saved water and damp stone in the kit pieces' own frames."""
import json
import unreal as u

from import_cottage_props import save
from tomb_room_materials import ROOT, SOURCE


def definitions():
    return json.loads((SOURCE / 'Passage' / 'wet-finishes.json').read_text(encoding='ascii'))


def saved(name):
    path = ROOT + 'Passage/Finishes/MI_' + name
    material = u.load_asset(path)
    if not material:
        raise ValueError('Missing Tomb finish: ' + path)
    return material


def save_instances():
    folder = ROOT + 'Passage/Finishes'
    editing = u.MaterialEditingLibrary
    for name, row in definitions()['instances'].items():
        path = folder + '/MI_' + name
        parent = u.load_asset(folder + '/M_' + row['master'])
        if not parent:
            raise ValueError('Missing Tomb material: ' + row['master'])
        if u.EditorAssetLibrary.does_asset_exist(path):
            material = u.load_asset(path)
        else:
            material = u.AssetToolsHelpers.get_asset_tools().create_asset(
                'MI_' + name, folder, u.MaterialInstanceConstant, u.MaterialInstanceConstantFactoryNew())
        editing.set_material_instance_parent(material, parent)
        editing.clear_all_material_instance_parameters(material)
        for key, value in row.get('scalars', {}).items():
            editing.set_material_instance_scalar_parameter_value(material, key, value)
        for key, value in row.get('vectors', {}).items():
            editing.set_material_instance_vector_parameter_value(material, key, u.LinearColor(*value, 1))
        editing.update_material_instance(material)
        save(material)
