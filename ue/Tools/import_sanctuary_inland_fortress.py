"""Save the approved inland fortress from its standalone authored payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
from coastal_fortress_materials import detail_tier
import dungeon_lod
import dungeon_lod_budget as budget
from import_cottage_props import promote, save
from import_cragstone_structures import ROOT, SOURCE, payload, save_mesh
from import_sanctuary_tapered_pillars import make_finish
from manifest_io import write_json_atomic
from material_graph_edit import quiet, require_no_play_session
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material

FAMILY = 'InlandFortress'


def build():
    require_no_play_session('Saving the inland Sanctuary fortress')
    parts = payload(FAMILY)
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(SOURCE/FAMILY/'mineral.png'), destination_path=ROOT+FAMILY,
                           destination_name='T_Mineral', automated=True, replace_existing=True, save=False).items():
        task.set_editor_property(key, value)
    task.set_editor_property('factory', unreal.TextureFactory())
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+FAMILY+'/T_Mineral')
    if not texture:
        raise RuntimeError('Cannot import the authored inland mineral plate')
    for key, value in dict(srgb=True, never_stream=False, address_x=unreal.TextureAddress.TA_WRAP,
                           address_y=unreal.TextureAddress.TA_WRAP,
                           mip_gen_settings=unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP).items():
        texture.set_editor_property(key, value)
    save(texture)
    for name, shader in (('M_Pillar', 'pillar-stone.hlsl'), ('M_Canopy', 'canopy-stone.hlsl')):
        promote(make_finish(SOURCE/FAMILY/shader, texture), ROOT+FAMILY+'/'+name)
    for kind, name in ((1, 'M_Shaft'), (2, 'M_RoomPaving')):
        def extend(candidate):
            detail_tier(candidate)
            quiet(candidate, 'two_sided', False)
        candidate = material({'stone': {'base': texture}}, SOURCE/FAMILY/'shaft-stone.hlsl',
                             kind, model_space=True, extend=extend)
        promote(exempt(candidate, 'interior'), ROOT+FAMILY+'/'+name)
    unreal.load_module('StaticMeshEditor')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    report = dict(meshes={})
    repeats = dict(canopy_column=82, canopy=170)
    for name, data in parts.items():
        finish = unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing accepted inland finish: '+data['material'])
        mesh = save_mesh(FAMILY, name, data, finish,
                         projected_repeat_centimeters=180 if data['owner']=='interior' else repeats.get(name, 83))
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        expected = [len(level['triangles'])//3 for level in [data['geometry'], *data['lods']]]
        if counts != expected or any(mesh.get_num_sections(level) != 1 for level in range(4)):
            raise RuntimeError('Saved levels differ from the approved source: '+name)
        row = dict(identity=data['identity'], triangles=counts, material=finish.get_path_name())
        if data['owner'] == 'interior':
            moves = dungeon_lod.measure(mesh)
            distances = budget.swap_distances(moves)
            if not editor.set_lod_screen_sizes(mesh, budget.screen_sizes(mesh.get_bounds().sphere_radius, distances)):
                raise RuntimeError('Cannot set measured room LOD distances: '+name)
            row.update(moves_cm=moves, swaps_m=[distance/100 for distance in distances])
        if data['mode'] == 'replace':
            mesh.set_editor_property('generate_mesh_distance_field', True)
        collision_lod.apply(mesh)
        save(mesh)
        report['meshes'][mesh.get_path_name()] = row
        print('INLAND_SAVED_MESH', name, counts)
    destination = Path(unreal.Paths.project_saved_dir())/'InlandFortressImportReport.json'
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('INLAND_FORTRESS_SAVED', destination)


if __name__ == '__main__':
    build()
