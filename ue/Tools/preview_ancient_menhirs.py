"""Reversible menhir-ring audition; authored inputs are prepared outside PIE."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from art_preview_session import Session,valid,world
from import_trader_shack import create_mesh
from material_graph_edit import model_normal,quiet
from preview_holtburg_tavern_patch import material
import authored_roof_weather as weather
from preview_sanctuary_watchtower import batches
from manifest_io import write_json_atomic

STATE = '_ancient_menhir_study'
PREPARED = '_ancient_menhir_meshes'
CAMERA = '_ancient_menhir_camera'
PLACEMENTS = {
    '02000374':[(3245957.3,-3453451.9,9401),(3246548,-3453162,9401),
                (3246782,-3452556,9401),(3246613,-3451895,9401),
                (3245948,-3451626,9401),(3245334,-3451930,9401),
                (3244978,-3452532,9401),(3245282,-3453132,9401)],
    '02000375':[(3245962,-3452940,9401),(3246308,-3452724,9401),
                (3246290,-3452332,9401),(3245961,-3452151,9401),
                (3245649,-3452357,9401),(3245641,-3452727,9401)],
}
OVERVIEW = dict(position_cm=[3247094.7138,-3452707.3239,10064.1228],
                rotation=[-37.6799965,162.338837,0],fov=105)


def make_finish(shader_path):
    maps = {channel:unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/DesertSandstone/T_Sandstone_'+channel)
            for channel in ('base','relief')}
    if not all(maps.values()):
        raise RuntimeError('Missing shared authored chipped-rock textures')
    def extend(candidate):
        model_normal(candidate)
        quiet(candidate,'two_sided',False)
    return material({'stone':maps},shader_path,1,model_space=True,
                    exterior_weather={'response':weather.STONE},extend=extend)


def prepare(path,shader_path):
    if world():
        raise RuntimeError('Stop PIE before preparing menhirs')
    data = json.loads(Path(path).read_text(encoding='ascii'))['parts']
    if set(data)!={'02000374','02000375','0200071C','0200071E'}:
        raise ValueError('Expected both menhir forms and their smaller setup variants')
    for identity,part in data.items():
        list(batches(part))
        if not part['vertices'] or len(part['vertices'])>12000 or len(part['triangles'])>60000:
            raise ValueError('Menhir exceeds the study budget: '+identity)
    finish = make_finish(shader_path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
    if errors:
        raise RuntimeError('; '.join(errors))
    meshes = {identity:create_mesh(part,finish,'') for identity,part in data.items()}
    setattr(unreal,PREPARED,meshes)
    print('MENHIR_PREPARED',{key:mesh.get_num_triangles(0) for key,mesh in meshes.items()})


def restore():
    release_camera()
    for session in getattr(unreal,STATE,[]):
        session.restore()
    setattr(unreal,STATE,[])


def apply():
    restore()
    meshes = getattr(unreal,PREPARED,{})
    if not meshes or any(not valid(mesh) for mesh in meshes.values()):
        raise RuntimeError('Prepare the authored menhir family before PIE')
    sessions = []
    setattr(unreal,STATE,sessions)
    try:
        for identity,placements in PLACEMENTS.items():
            for placement in placements:
                session = Session(dict(source_id='0x'+identity,at=placement,mesh=meshes[identity],lod=0))
                sessions.append(session)
                session.resume()
    except Exception:
        restore()
        raise
    print('MENHIR_APPLIED',len(sessions))


def status():
    return [session.status() for session in getattr(unreal,STATE,[])]


def release_camera():
    if getattr(unreal,CAMERA,False) and world():
        unreal.SystemLibrary.execute_console_command(world(),'ac.Cine.Stop')
    setattr(unreal,CAMERA,False)


def camera(name):
    sessions = getattr(unreal,STATE,[])
    if not sessions:
        raise RuntimeError('Apply the menhir study first')
    if name=='release':
        sessions[0].release_camera()
        release_camera()
        return
    if name=='overview':
        bookmark = OVERVIEW
    else:
        anchor,offset,target,fov = {
            'tall':((3246782,-3452556,9401),(340,-450,230),(0,0,185),55),
            'sloped':((3246308,-3452724,9401),(360,-380,180),(0,0,145),55),
            'far':((3245958,-3452539,9401),(2300,-1900,1700),(0,0,120),65),
        }[name]
        rotation = unreal.MathLibrary.find_look_at_rotation(unreal.Vector(*offset),unreal.Vector(*target))
        bookmark = dict(position_cm=[a+b for a,b in zip(anchor,offset)],
                        rotation=[rotation.pitch,rotation.yaw,rotation.roll],fov=fov)
    # The renderer uses the camera domain; a PlayerController view target is not
    # the rendered camera. A held cinematic still reaches that same domain.
    sessions[0].release_camera()
    if any(not session.status()['ready_for_capture'] for session in sessions):
        raise RuntimeError('Wait for all menhir bindings before capturing')
    path = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()))/'AncientMenhirPreviewCamera.json'
    write_json_atomic(path,dict(version=1,move='keyframes',anchor=dict(kind='world'),
        keyframes=[dict(t=0,camera_absolute_cm=bookmark['position_cm'],
            rotation_pitch_yaw_roll=bookmark['rotation'],fov_degrees=bookmark['fov'])]))
    unreal.SystemLibrary.execute_console_command(world(),'ac.Cine.Play "'+str(path)+'"')
    setattr(unreal,CAMERA,True)
