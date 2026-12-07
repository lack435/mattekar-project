"""Save the accepted bazaar interior, bounded pieces, streamed maps and four LODs.

Run outside PIE. All inputs are public; no private art-lab import or preview replay.
"""
import hashlib
import importlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gharundim_bazaar_materials
import gharundim_bazaar_interior_materials
import section_preserving_lods
from import_cottage_props import promote, save
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Gharundim/BazaarInterior/'
EXTERIOR = '/Game/Mattekar/Rendition/WorldArt/Gharundim/Bazaar/'


def payload():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.gharundim-bazaar-interior.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid bazaar interior payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Interior payload mismatch: '+name)
    return manifest


def texture(name):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/'Textures'/(name+'.png'))
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = 'T_'+name
    task.automated = True
    task.replace_existing = True
    task.save = False
    task.factory = unreal.TextureFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = unreal.load_asset(ROOT+'T_'+name)
    if not asset:
        raise RuntimeError('Texture import failed: '+name)
    asset.set_editor_property('srgb', name.endswith('_base'))
    asset.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT
                              if name.endswith('_base') else unreal.TextureCompressionSettings.TC_MASKS)
    asset.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    asset.set_editor_property('never_stream', False)
    asset.set_editor_property('max_texture_size', 2048)
    save(asset)
    return asset


def mesh(name, materials):
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/(name+'.fbx'))
    task.destination_path = ROOT.rstrip('/')
    task.destination_name = 'SM_'+name
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = False
    options.import_textures = False
    options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
    task.options = options
    task.factory = unreal.FbxFactory()
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    asset = next((o for o in task.get_objects() if isinstance(o, unreal.StaticMesh)), None)
    if not asset:
        raise RuntimeError('Mesh import failed: '+name)
    slots = list(asset.static_materials)
    for slot in slots:
        role = str(slot.material_slot_name).removeprefix('GH_')
        slot.material_interface = materials[role]
    asset.static_materials = slots
    section_preserving_lods.build(asset, ((1.,1.),(.5,.6),(.2,.25),(.08,.10)), weighted=True)
    save(asset)
    return asset


def build():
    require_no_play_session('Importing the Gharundim bazaar interior')
    importlib.reload(gharundim_bazaar_materials)
    importlib.reload(gharundim_bazaar_interior_materials)
    manifest = payload()
    catalogue = json.loads((SOURCE.parent/'Bazaar/finishes.json').read_text(encoding='ascii'))
    textures = {name: unreal.load_asset(EXTERIOR+'T_'+name) for name in catalogue['textures']}
    if any(value is None for value in textures.values()):
        raise RuntimeError('Install the public bazaar exterior textures first')
    textures.update({name: texture(name) for name in manifest['textures']})
    materials = {role: promote(material,ROOT+'M_'+role)
                 for role,material in gharundim_bazaar_interior_materials.finishes(textures).items()}
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try:
        meshes = {name: mesh(name,materials) for name in manifest['meshes']}
    finally:
        unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    # The accepted windows, vault clearance and open dome bed belong to the
    # assembled building. Preserve all exterior geometry and its distant LOD.
    exterior = unreal.load_asset(EXTERIOR+'SM_BazaarExterior')
    slots = list(exterior.static_materials)
    for slot in slots:
        role = 'exterior_'+str(slot.material_slot_name).removeprefix('GH_')
        if role in materials:
            slot.material_interface = materials[role]
    exterior.set_editor_property('static_materials', slots)
    save(exterior)
    report = {'source_revision':manifest['source_revision'],
              'meshes':{name:{'triangles':[asset.get_num_triangles(i) for i in range(4)],
                              'sections':[asset.get_num_sections(i) for i in range(4)]}
                        for name,asset in meshes.items()},
              'materials':{role:str(unreal.MaterialEditingLibrary.get_statistics(m)) for role,m in materials.items()},
              'textures':len(manifest['textures'])}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimBazaarInteriorImportReport.json',
                      report,indent=2,encoding='ascii',trailing_newline=True)
    print('GHARUNDIM_INTERIOR_SAVED',json.dumps(report['meshes']))
    from gharundim_terrace_materials import refresh_shared_plaster
    refresh_shared_plaster()


if __name__ == '__main__':
    build()
