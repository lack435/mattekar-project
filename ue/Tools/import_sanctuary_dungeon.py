"""Import shared Sanctuary style modules; install-local room geometry is never an input."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import collision_lod
from import_cottage_props import promote
from import_tower_house import create_mesh
from manifest_io import write_json_atomic
from material_graph_edit import model_normal
from material_weather_intent import exempt
from preview_holtburg_tavern_patch import material

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary'
ROOT = '/Game/Mattekar/Rendition/WorldArt/Dungeons/Sanctuary/'


def read_payload():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.sanctuary-dungeon.payload.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Invalid Sanctuary payload identity/license')
    for name,digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=digest:
            raise ValueError('Sanctuary payload mismatch: '+name)
    data = json.loads((SOURCE/'modules.mesh.json').read_text(encoding='ascii'))
    if data['schema']!='mattekar.sanctuary-dungeon-modules.v1' or len(data['levels'])!=4:
        raise ValueError('Invalid Sanctuary module levels')
    return data['levels']


def save_module(levels,index,finish):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    path = ROOT+'SM_'+levels[0][index]['name']
    mesh = create_mesh(levels[0][index],finish,path)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1,screen_size=1)]
    if editor.set_lods(mesh,options)!=1:
        raise RuntimeError('Cannot initialize '+path)
    for lod in range(1,4):
        scratch = create_mesh(levels[lod][index],finish,ROOT+'SM_ImportLOD')
        if editor.set_lod_from_static_mesh(mesh,lod,scratch,0,True)!=lod:
            raise RuntimeError('Cannot import '+path+' LOD '+str(lod))
        unreal.EditorAssetLibrary.delete_asset(ROOT+'SM_ImportLOD')
    if not editor.set_lod_screen_sizes(mesh,[1,.48,.20,.08]):
        raise RuntimeError('Cannot set Sanctuary LOD screens')
    mesh.set_editor_property('allow_cpu_access',True)
    for lod in range(4):
        settings = editor.get_lod_build_settings(mesh,lod)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        editor.set_lod_build_settings(mesh,lod,settings)
    collision_lod.apply(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Cannot save '+path)
    return mesh


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing shared modules')
    levels = read_payload()
    texture = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_OpenWell_Stone')
    wall = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/Hilltop/M_1')
    if not texture or not wall:
        raise RuntimeError('Missing accepted Sanctuary finishes')
    finishes = [wall]
    for kind,name in enumerate(('Floor','Ceiling')):
        candidate = material({'stone':{'base':texture}},SOURCE/'stone.hlsl',kind,model_space=True,extend=model_normal)
        finishes.append(promote(exempt(candidate,'interior'),ROOT+'M_'+name))
    hidden = unreal.new_object(unreal.Material)
    hidden.set_editor_property('blend_mode',unreal.BlendMode.BLEND_MASKED)
    zero = unreal.MaterialEditingLibrary.create_material_expression(hidden,unreal.MaterialExpressionConstant)
    zero.set_editor_property('r',0)
    unreal.MaterialEditingLibrary.connect_material_property(zero,'',unreal.MaterialProperty.MP_OPACITY_MASK)
    promote(exempt(hidden,'interior'),ROOT+'M_NativeHidden')
    meshes = [save_module(levels,index,finishes[0 if index==6 else 2 if index==5 else 1]) for index in range(7)]
    report = dict(meshes={mesh.get_path_name():[mesh.get_num_triangles(lod) for lod in range(4)] for mesh in meshes},
        materials={finish.get_path_name():str(unreal.MaterialEditingLibrary.get_statistics(finish)) for finish in finishes})
    destination = Path(unreal.Paths.project_saved_dir())/'SanctuaryDungeonImportReport.json'
    write_json_atomic(destination,report,indent=2,encoding='ascii',trailing_newline=True)
    print('SANCTUARY_DUNGEON_IMPORTED',destination)


if __name__=='__main__':
    build()
