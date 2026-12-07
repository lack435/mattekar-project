"""Save the accepted torn Sanctuary tower from its public authored payload."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import collision_lod
from import_cottage_props import promote,save
from import_cragstone_structures import ROOT,SOURCE,payload,save_mesh
from import_sanctuary_tapered_pillars import make_finish
from manifest_io import write_json_atomic

FAMILY = 'TornTower'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the torn tower')
    parts = payload(FAMILY)
    task = unreal.AssetImportTask()
    for key,value in dict(filename=str(SOURCE/FAMILY/'rock_base.png'),destination_path=ROOT+FAMILY,
                          destination_name='T_RockBase',automated=True,replace_existing=True,save=False).items():
        task.set_editor_property(key,value)
    task.set_editor_property('factory',unreal.TextureFactory())
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+FAMILY+'/T_RockBase')
    if not texture:
        raise RuntimeError('Cannot import the authored schist texture')
    for key,value in dict(srgb=True,never_stream=False,address_x=unreal.TextureAddress.TA_WRAP,
                          address_y=unreal.TextureAddress.TA_WRAP,
                          mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SHARPEN4).items():
        texture.set_editor_property(key,value)
    save(texture)
    rock_path = ROOT+FAMILY+'/M_Rock'
    rock = promote(make_finish(SOURCE/FAMILY/'stone.hlsl',texture),rock_path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(rock)
    if errors:
        raise RuntimeError('; '.join(errors))
    unreal.load_module('StaticMeshEditor')
    report = {}
    for name,data in parts.items():
        finish = rock if data['material']==rock_path else unreal.load_asset(data['material'])
        if not finish:
            raise RuntimeError('Missing accepted tower finish: '+data['material'])
        mesh = save_mesh(FAMILY,name,data,finish,
                         projected_repeat_centimeters=280 if finish==rock else 83)
        counts = [mesh.get_num_triangles(level) for level in range(mesh.get_num_lods())]
        expected = [len(level['triangles'])//3 for level in [data['geometry'],*data['lods']]]
        if counts!=expected:
            raise RuntimeError('Saved levels differ from accepted source: '+name)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        collision_lod.apply(mesh)
        save(mesh)
        report[mesh.get_path_name()] = dict(identity=data['identity'],triangles=counts,
                                           material=finish.get_path_name())
        print('TORN_TOWER_SAVED_MESH',name,counts)
    destination = Path(unreal.Paths.project_saved_dir())/'TornTowerImportReport.json'
    write_json_atomic(destination,report,indent=2,encoding='ascii',trailing_newline=True)
    print('TORN_TOWER_SAVED',destination)


if __name__=='__main__':
    build()
