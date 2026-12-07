"""Reversible nearby slender-palm audition, with banded and plain-brown finishes."""
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import art_preview_session as preview
from import_trader_shack import create_mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session
from preview_small_beach_palm import material

STATE='_slender_beach_palm_study'
PREPARED='_slender_beach_palm_prepared'
FILES=('slender-palm.mesh.json','slender-banded.hlsl','slender-brown.hlsl')
STYLES={'020004BC':'banded','020004BB':'brown'}


class Nearby(preview.Session):
    def clone(self,source,mesh,placements,indices,replacement):
        clone=super().clone(source,mesh,placements,indices,replacement)
        if replacement:clone.set_bounds_scale(1.5)
        return clone

    def find(self):
        camera=unreal.GameplayStatics.get_player_camera_manager(self.active_world,0).get_camera_location()
        targets=super().find();seen={source for source,poses,selected in targets}
        for previous in getattr(unreal,STATE,[]):
            if previous.active_world!=self.active_world or previous.source_tag!=self.source_tag:continue
            for pair in previous.pairs:
                source=pair['source']
                if preview.valid(source) and source not in seen:
                    poses=preview.transforms(source);targets.append((source,poses,list(range(len(poses)))))
                    seen.add(source)
        found=[]
        for source,poses,selected in targets:
            selected=[i for i in selected if (poses[i].translation-camera).length()<5000]
            if selected:found.append((source,poses,selected))
        return found


def fingerprint(folder):
    return [((folder/name).stat().st_mtime_ns,(folder/name).stat().st_size) for name in FILES]


def prepare(directory):
    require_no_play_session('Preparing slender palms')
    folder=Path(directory).resolve()
    if 'reference' in {part.lower() for part in folder.parts}:raise ValueError('Use authored slender palm exports')
    data=json.loads((folder/FILES[0]).read_bytes())
    if (data.get('schema')!='mattekar.slender-palm-study.v1' or set(data.get('native_identities',[]))!=set(STYLES)
            or data.get('provenance')!='ProjectAuthored' or data.get('spdx_license')!='MIT' or len(data.get('lods',[]))!=4):
        raise ValueError('Invalid slender palm source')
    finishes={identity:material(folder,'slender-'+style+'.hlsl') for identity,style in STYLES.items()}
    meshes=[]
    for geometry in data['lods']:
        if len(geometry['vertices'])>8000 or len(geometry['triangles'])>30000:raise ValueError('Slender palm budget exceeded')
        meshes.append(create_mesh(geometry,finishes['020004BC'],''))
    setattr(unreal,PREPARED,dict(folder=folder,fingerprint=fingerprint(folder),meshes=meshes,finishes=finishes,data=data))
    print('SLENDER_PALM_PREPARED',json.dumps(data['reports']))


def restore():
    for session in getattr(unreal,STATE,[]):session.restore()
    setattr(unreal,STATE,[])


def apply(directory,lod=0):
    if lod not in range(4):raise ValueError('Slender palm source level must be 0 through 3')
    folder=Path(directory).resolve();prepared=getattr(unreal,PREPARED,None)
    if not prepared or prepared['folder']!=folder or prepared['fingerprint']!=fingerprint(folder):
        raise RuntimeError('Stop PIE and prepare the slender palm exports before applying')
    world=preview.world()
    if not world:raise RuntimeError('Start PIE near the slender palms before applying')
    sessions=[]
    for identity,finish in prepared['finishes'].items():
        session=Nearby(dict(source_id='0x'+identity,mesh=prepared['meshes'][lod],materials={0:finish},lod=0))
        session.active_world=world;targets=session.find()
        if targets:session.prepare(targets);sessions.append(session)
    if not sessions:raise RuntimeError('No slender palms within 50 metres')
    restore();setattr(unreal,STATE,sessions)
    for session in sessions:session.resume()
    print('SLENDER_PALM_PREVIEW',lod,json.dumps([session.status() for session in sessions],default=str))


def action(command,argument=None):
    if command=='restore':restore();return
    sessions=getattr(unreal,STATE,[])
    if not sessions:raise RuntimeError('No active slender palm study')
    if command=='status':print('SLENDER_PALM_STATUS',json.dumps([s.status() for s in sessions],default=str))
    elif command in ('baseline','replacement'):
        for session in sessions:
            session.baseline=command=='baseline';session.settle_frames=0;session.state='settling'
    elif command=='camera-release':
        for session in sessions:session.release_camera()
    elif command=='camera-save':
        bookmark=sessions[0].save_camera()
        if argument:
            path=Path(argument).resolve();path.parent.mkdir(parents=True,exist_ok=True)
            write_json_atomic(str(path),bookmark,encoding='ascii')
        print('SLENDER_PALM_CAMERA',json.dumps(bookmark))
    elif command=='camera-lock':
        if argument:sessions[0].lock_camera(json.loads(Path(argument).read_bytes()))
        else:sessions[0].save_camera();sessions[0].lock_camera()
    else:raise ValueError('Unknown slender palm action '+command)


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='prepare':prepare(sys.argv[2])
    elif len(sys.argv)>1 and sys.argv[1]=='apply':apply(sys.argv[2],int(sys.argv[3]) if len(sys.argv)>3 else 0)
    else:action(sys.argv[1] if len(sys.argv)>1 else 'status',sys.argv[2] if len(sys.argv)>2 else None)
