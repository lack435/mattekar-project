"""Save the accepted coastal-kit spire backing and independently owned room pieces."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
sys.modules.pop('import_cragstone_structures',None)
import collision_lod
from import_cragstone_structures import ROOT, SOURCE, payload, save_mesh
from material_graph_edit import require_no_play_session
from validate_sho_inn import validate_building


def validate():
    require_no_play_session('Validating the saved Sanctuary spire')
    shell = unreal.load_asset(ROOT+'Spire/SM_sanctuary')
    coastal = unreal.load_asset(ROOT+'Coastal/SM_sanctuary')
    if not shell or not coastal or not coastal.get_material(0) or shell.get_material(0) != coastal.get_material(0):
        raise RuntimeError('Spire shell must retain the accepted coastal stone and weather finish')
    directory = SOURCE/'Spire'
    manifest = lambda: json.loads((directory/'provenance.json').read_text(encoding='ascii'))
    report = validate_building(manifest,directory,ROOT+'Spire/','Sanctuary spire','SanctuarySpire',pixel_budget=2000)
    for name in payload('Spire'):
        mesh = unreal.load_asset(ROOT+'Spire/SM_'+name)
        if mesh.get_editor_property('lod_for_collision') != 3 or unreal.AcAuthoredMeshCollisionLibrary.get_wanted_collision_lod(mesh) != 3:
            raise RuntimeError('Incorrect saved spire query LOD: '+name)
    print('SPIRE_VALIDATED',json.dumps(report))
    return report


def build():
    require_no_play_session('Saving the Sanctuary spire')
    parts = payload('Spire')
    if set(parts) != {'sanctuary','backing','gallery','entry','alcove','crown'}:
        raise ValueError('Expected the shell, backing and four separately owned interior pieces')
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    report = {}
    for name,data in parts.items():
        material = unreal.load_asset(data['material'])
        if not material or unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(material):
            raise RuntimeError('Missing shared spire finish: '+name)
        mesh = save_mesh('Spire',name,data,material,projected_repeat_centimeters=83)
        editor.remove_collisions(mesh)
        mesh.set_editor_property('lod_for_collision',3)
        collision_lod.apply(mesh)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
            raise RuntimeError('Cannot save spire '+name)
        report[name] = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        if report[name] != [len(level['triangles'])//3 for level in [data['geometry'],*data['lods']]]:
            raise RuntimeError('Saved spire geometry changed: '+name)
        if any(mesh.get_num_sections(i)!=1 for i in range(4)):
            raise RuntimeError('Spire part must use one opaque section: '+name)
    print('SPIRE_SAVED',json.dumps(report))
    validate()


def build_shell():
    """Update only collar seating in the saved exterior, retaining its finish."""
    require_no_play_session('Seating saved Sanctuary spire collars')
    part=payload('Spire')['sanctuary']
    existing=unreal.load_asset(ROOT+'Spire/SM_sanctuary')
    material=unreal.load_asset(part['material'])
    if not existing or not material or existing.get_material(0)!=material:
        raise RuntimeError('Missing accepted spire shell or coastal stone finish')
    mesh=save_mesh('Spire','sanctuary',part,material,projected_repeat_centimeters=83)
    editor=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    editor.remove_collisions(mesh)
    mesh.set_editor_property('lod_for_collision',3)
    collision_lod.apply(mesh)
    mesh.set_editor_property('generate_mesh_distance_field',True)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh,only_if_is_dirty=False):
        raise RuntimeError('Cannot save seated spire shell')
    expected=[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]]
    if ([mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]!=expected or
            any(mesh.get_num_sections(i)!=1 for i in range(4))):
        raise RuntimeError('Saved spire shell differs from its source')
    print('SPIRE_SHELL_SAVED',expected)
    validate()


if __name__ == '__main__':
    build_shell() if '--shell-only' in sys.argv else build()
