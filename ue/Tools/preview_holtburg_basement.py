"""Audition the authored basement beneath the Holtburg statue plinths.

Run with the authored study directory; restore undoes the preview. The three
source envcell meshes (room box, ramp, passage roof) keep collision; only their
visible shells are replaced while World Art is Remastered, at every placement.
Each room copy mirrors its source's live custom primitive data. This is an
audition, not the runtime path.
"""
from pathlib import Path
import sys
import importlib
import unreal
sys.path.insert(0,str(Path(__file__).resolve().parent))
import preview_holtburg_pedestal as plinth
importlib.reload(plinth)

ROOM_SLOTS=['surface_0x0800011B','surface_0x08000188','surface_0x08000725']
RAMP_SLOTS=['surface_0x0800011B','surface_0x08000725']
ROOF_SLOTS=['surface_0x08000188','surface_0x08000725']
ENVELOPE=((-530,530),(-1800,300),(-530,600))


def restore(): plinth.restore_state('_holtburg_basement_study')


def preview(directory,surface='surface.hlsl'):
    restore()
    directory=Path(directory).resolve()
    if 'reference' in {p.lower() for p in directory.parts}:raise ValueError('Authored sources only')
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:raise RuntimeError('Start PIE first')
    origin=unreal.GameplayStatics.get_world_origin_location(world)
    below=lambda low,extent: low<-100
    rooms=plinth.find_shells(world,origin,ROOM_SLOTS,below)
    if not rooms:raise RuntimeError('No loaded basement rooms')
    # Hide the ramp and roof shells that share each room's origin too.
    others=[c for c in plinth.find_shells(world,origin,RAMP_SLOTS,below)+plinth.find_shells(world,origin,ROOF_SLOTS,below)
            if any((c.get_world_location()-r.get_world_location()).length()<2 for r in rooms)]
    data=plinth.load_mesh(directory.parents[2]/'exports/holtburg-basement-study/basement.mesh.json',ENVELOPE)
    m=plinth.material((directory/surface).read_text(encoding='ascii'))
    state=plinth.audition(world,rooms,data,m,'HoltburgBasementAudition','_holtburg_basement_study')
    # Fold the companion shells into the hidden set so restore brings them back.
    for c in others:
        state['originals'].append(c); state['visible'].append(c.is_visible()); c.set_visibility(False)
    print('BASEMENT_STUDY',len(data['triangles']),'triangles at',len(rooms),'rooms')


if __name__=='__main__':
    if sys.argv[1]=='restore':restore()
    else:preview(sys.argv[1],sys.argv[2] if len(sys.argv)>2 else 'surface.hlsl')
