"""Import the Gharundim hanging lantern from its self-contained public payload."""
import hashlib
import json
from pathlib import Path
import re
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from material_graph_edit import require_no_play_session
from manifest_io import write_json_atomic
import section_preserving_lods
import lamp_housing_glow

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Gharundim/HangingLantern'
DESTINATION = '/Game/Mattekar/Rendition/WorldArt/Gharundim/HangingLantern'


def lit_finish(source, name):
    """The lantern's own copy of a shared finish: its flame stands elsewhere in the mesh than the shared lantern's."""
    path = DESTINATION+'/'+name
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        copy = unreal.load_asset(path)
    else:
        copy = unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset(name,DESTINATION,source)
    lamp_housing_glow.light(copy,'gharundim-hanging-lantern')
    if not unreal.EditorAssetLibrary.save_loaded_asset(copy): raise RuntimeError('Finish save failed: '+name)
    return copy


def build():
    require_no_play_session("Importing the Gharundim hanging lantern")
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.gharundim-hanging-lantern.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid hanging lantern payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Lantern payload mismatch: '+name)
    materials = {}
    for role in ('iron','glass','fuel'):
        source = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/SM_wall_lantern_'+role)
        if not source: raise RuntimeError('Missing shared lantern '+role)
        materials[role] = source.get_material(0)
    materials['edge'] = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Gharundim/TerraceInterior/M_lantern_bronze')
    materials['flame'] = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/StandingCandle/M_flame')
    if not all(materials.values()): raise RuntimeError('Missing saved lantern finish')
    materials['iron'] = lit_finish(materials['iron'],'M_iron')
    materials['edge'] = lit_finish(materials['edge'],'M_bronze')
    lamp_housing_glow.light_profile('WorldArt/Gharundim/HangingLantern/gharundim-hanging-lantern.ies',DESTINATION+'/LP_HangingLantern')
    task = unreal.AssetImportTask()
    task.filename = str(SOURCE/'HangingLantern.fbx')
    task.destination_path = DESTINATION
    task.destination_name = 'SM_HangingLantern'
    task.automated = task.replace_existing = task.replace_existing_settings = True
    task.save = False
    options = unreal.FbxImportUI()
    options.import_mesh = True
    options.import_materials = options.import_textures = options.import_as_skeletal = False
    options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
    data = options.static_mesh_import_data
    data.combine_meshes = True
    data.auto_generate_collision = data.compute_weighted_normals = data.remove_degenerates = False
    data.generate_lightmap_u_vs = False
    data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
    data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS_AND_TANGENTS
    task.options = options
    task.factory = unreal.FbxFactory()
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None,flag+' 0')
    try: unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    finally: unreal.SystemLibrary.execute_console_command(None,flag+' '+str(previous))
    mesh = next((asset for asset in task.get_objects() if isinstance(asset,unreal.StaticMesh)),None)
    if not mesh: raise RuntimeError('Lantern import failed')
    slots = list(mesh.static_materials)
    for slot in slots:
        role = re.sub(r'[._]\d+$','',str(slot.material_slot_name)).removeprefix('GHL_')
        slot.material_interface = materials[role]
    mesh.static_materials = slots
    # The reused candle shader expects a full card window, V=1 at the wick.
    description = mesh.get_static_mesh_description(0)
    flame_slot = next(i for i, slot in enumerate(slots) if slot.material_interface == materials['flame'])
    samples = [(description.get_vertex_instance_uv(vertex,0),
                description.get_vertex_position(description.get_vertex_instance_vertex(vertex)).z)
        for polygon in description.get_polygon_group_polygons(unreal.PolygonGroupID(flame_slot))
        for vertex in description.get_polygon_vertex_instances(polygon)]
    if not samples or any(not (-.001 <= uv.x <= 1.001 and -.001 <= uv.y <= 1.001) for uv, z in samples):
        raise RuntimeError('Imported flame cards need full 0..1 UVs')
    bottom, top = min(z for uv, z in samples), max(z for uv, z in samples)
    if top-bottom < 1 or any(abs(uv.y-(top-z)/(top-bottom)) > .001 for uv, z in samples):
        raise RuntimeError('Imported flame V must run from 1 at the wick to 0 at the tip')
    section_preserving_lods.build(mesh,zip((1.,.5,.2,.08),(1.,.5,.2,.08)))
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False): raise RuntimeError('Lantern save failed')
    report = {'mesh':mesh.get_path_name(),'triangles':[mesh.get_num_triangles(i) for i in range(4)],
              'materials':{key:value.get_path_name() for key,value in materials.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir())/'GharundimHangingLanternImport.json',
                      report,indent=2,encoding='ascii',trailing_newline=True)
    print('GHARUNDIM_HANGING_LANTERN_SAVED',json.dumps(report))


if __name__ == '__main__': build()
