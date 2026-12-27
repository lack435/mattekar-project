"""Import the permanent terrace exterior from its public source-art payload."""
import importlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gharundim_bazaar_materials
import gharundim_terrace_materials as finishes
import distant_bake as distant
from lod_chain import narrow_band
import section_preserving_lods
from import_cottage_props import save
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session


def mesh(name, materials, distant_screen=None):
    task = unreal.AssetImportTask()
    task.filename = str(finishes.SOURCE / (name + '.fbx'))
    task.destination_path = finishes.ROOT.rstrip('/')
    task.destination_name = 'SM_' + name
    task.automated = True
    task.replace_existing = True
    task.replace_existing_settings = True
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
        raise RuntimeError('Cannot import terrace mesh: ' + name)
    slots = list(asset.static_materials)
    for slot in slots:
        role = str(slot.material_slot_name).removeprefix('GH_')
        if not role.startswith('Distant_'):
            slot.material_interface = materials[role]
    asset.static_materials = slots
    levels = ((1., 1.), (.60, .55), (.35, .24)) if name == 'TerraceExterior' else (
              (1., 1.), (.50, .35), (.20, .14), (.08, .055))
    # A close last level the distant bake takes over from within a hair of its switch barely draws:
    # the exterior's LOD2 drew from .24 to .20 and held 13 MB (#4995).
    if distant_screen and narrow_band(levels[-1][1], distant_screen):
        levels = levels[:-1]
    section_preserving_lods.build(asset, levels, weighted=True, preserve_surfaces=True)
    asset.set_editor_property('lod_for_collision', 0)  # A changed level count can leave the camera-body index on another level: save() sets the rule's (#4995).
    return save(asset)


def build():
    require_no_play_session('Importing the Gharundim terrace')
    importlib.reload(gharundim_bazaar_materials)
    importlib.reload(finishes)
    manifest, recipes = finishes.payload()
    materials = finishes.build()
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        distant_screens = manifest.get('distant', {}).get('screen_sizes', {})
        meshes = {name: mesh(name, materials, distant_screens.get(name)) for name in manifest['meshes']}
        if 'distant' in manifest:
            for name, screen in manifest['distant']['screen_sizes'].items():
                material = distant.material(finishes.SOURCE, finishes.ROOT + 'Distant/', name)
                distant.install(finishes.SOURCE, finishes.ROOT + 'Distant/', name, meshes[name], material, screen)
                materials['distant_' + name] = material
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    report = {'meshes': {name: {'triangles': [m.get_num_triangles(i) for i in range(m.get_num_lods())],
                              'sections': [m.get_num_sections(i) for i in range(m.get_num_lods())]}
                         for name, m in meshes.items()},
              'materials': {role: str(unreal.MaterialEditingLibrary.get_statistics(m))
                            for role, m in materials.items()}, 'source_revision': manifest['source_revision']}
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'GharundimTerraceImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('GHARUNDIM_TERRACE_SAVED', json.dumps(report['meshes']))


if __name__ == '__main__':
    build()
