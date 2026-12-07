"""Transient six-owner log-cottage audition using the shared preview lifecycle.

Call load(source_directory), then bind(owner, component_path) for streamed rooms.
The exterior binds by source identity. No public asset or manifest is saved.
"""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(unreal.Paths.project_dir()).resolve() / 'Tools'))
from art_preview_session import Session
from preview_holtburg_tavern_patch import material
from log_cottage_materials import log_material

STATE = '_lytelthorpe_log_cottage'



def restore():
    state = getattr(unreal, STATE, None)
    if state:
        for session in state['sessions'].values():
            session.restore()


def load(source):
    restore()
    source = Path(source)
    fort = '/Game/Mattekar/Rendition/WorldArt/SharedFortifications/'
    town = '/Game/Mattekar/Rendition/Holtburg/'
    reeds = {channel:unreal.load_asset(town+'Grocer/T_Thatch_'+channel) for channel in ('base','normal')}
    if not all(reeds.values()):
        raise RuntimeError('Missing accepted thatch maps')
    thatch = material({'thatch':reeds}, source/'green-thatch.hlsl', 0, roof_weather=True)
    problems = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(thatch)
    if problems:
        raise RuntimeError('Green thatch: ' + '; '.join(problems))
    logs = {sheltered:log_material(source,sheltered) for sheltered in (False,True)}
    state = dict(meshes={},sessions={},source=str(source),thatch=thatch,logs=logs)
    setattr(unreal, STATE, state)
    subsystem = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    world = subsystem.get_game_world() or subsystem.get_editor_world()
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(world, flag+' 0')
    try:
        entries = json.loads((source/'work/runtime/preview.json').read_text(encoding='ascii'))['assets']
        for entry in entries:
            owner = entry['owner']
            sheltered = owner != '010017FE'
            prefix = 'M_sheltered_' if sheltered else 'M_fort_'
            paths = dict(stone=town+'Grocer/Interior/M_sill', soot=fort+'M_sheltered_0',
                         mortar=fort+prefix+'4', oak=fort+prefix+'2', logs=fort+prefix+'2',
                         ties=town+'Tavern/M_EaveFascia', foundation=fort+'M_fort_7')
            materials = {name:unreal.load_asset(path) for name,path in paths.items()}
            materials['thatch'] = thatch
            materials['logs'] = logs[sheltered]
            if not all(materials.values()):
                raise RuntimeError('Missing accepted cottage material')
            task = unreal.AssetImportTask()
            task.filename = str(source/'work/runtime'/entry['file'])
            task.destination_path = '/Game/_LocalArtAuditions/LogCottage'
            task.destination_name = 'SM_'+owner
            task.automated = True
            task.replace_existing = True
            task.save = False
            options = unreal.FbxImportUI()
            options.import_mesh = True
            options.import_materials = False
            options.import_textures = False
            options.import_as_skeletal = False
            options.mesh_type_to_import = unreal.FBXImportType.FBXIT_STATIC_MESH
            options.static_mesh_import_data.combine_meshes = True
            options.static_mesh_import_data.auto_generate_collision = False
            options.static_mesh_import_data.vertex_color_import_option = unreal.VertexColorImportOption.REPLACE
            options.static_mesh_import_data.normal_import_method = unreal.FBXNormalImportMethod.FBXNIM_IMPORT_NORMALS
            task.options = options
            task.factory = unreal.FbxFactory()
            unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            mesh = unreal.load_asset(task.destination_path+'/'+task.destination_name)
            if not mesh:
                raise RuntimeError('Missing imported preview mesh '+owner)
            for index,slot in enumerate(mesh.static_materials):
                mesh.set_material(index,materials[str(slot.material_slot_name)])
            state['meshes'][owner] = mesh
            print('LOG_COTTAGE_IMPORTED',owner,mesh.get_num_triangles(0))
    finally:
        unreal.SystemLibrary.execute_console_command(world,flag+' '+str(previous))
    return bind('010017FE')


def bind(owner, component=None):
    state = getattr(unreal, STATE)
    if owner in state['sessions']:
        state['sessions'][owner].restore()
    config = dict(mesh=state['meshes'][owner])
    if component:
        config['component'] = component
    elif owner == '010017FE':
        config['source_id'] = '0x010017FE'
    else:
        raise ValueError('Rooms require the streamed native component path')
    session = Session(config)
    state['sessions'][owner] = session
    print('LOG_COTTAGE_BIND',owner,session.resume())


def status():
    state = getattr(unreal, STATE, None)
    return {owner:session.status() for owner,session in state['sessions'].items()} if state else {}


def baseline(enabled=True):
    for session in getattr(unreal, STATE)['sessions'].values():
        session.baseline = enabled
