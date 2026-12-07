"""Reversible shared-cottage interior, using existing saved tavern/store maps.

Editor PIE only. Supply the authored candidate source directory, or 'restore'.
Room identities come from exported placement metadata, never a town coordinate.
"""
from pathlib import Path
import importlib
import math
import runpy
import sys
import time
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
import cottage_interior_bindings
read_bindings=importlib.reload(cottage_interior_bindings).read_bindings
from preview_holtburg_tavern_patch import material, valid
from preview_general_store_gable import set_mesh
from preview_iron_chandelier import material as chandelier_material

TAVERN = '/Game/Mattekar/Rendition/Holtburg/Tavern'
STORE = '/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore'
STATE = '_cottage_interior_audition'


def restore():
    s=getattr(unreal,STATE,None)
    if not s:
        return
    if s['tick'] is not None:
        unreal.unregister_slate_post_tick_callback(s['tick'])
    for row in s['owners'].values():
        c=row['component']
        if valid(c):
            if 'original_mesh' in row and c.static_mesh==row['preview_mesh']:
                set_mesh(c,row['original_mesh'])
            for slot,old,new in row['surfaces']:
                if c.get_material(slot)==new:
                    c.set_material(slot,old)
        owner=row['presentation']
        if valid(owner) and 'native_tick' in row:
            owner.set_component_tick_enabled(row['native_tick'])
        for piece in row['pieces']:
            if valid(piece):
                piece.get_owner().destroy_actor()
    setattr(unreal,STATE,None)
    print('COTTAGE_INTERIOR_RESTORED')


def preview(source):
    restore()
    world=unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()
    if not world:
        raise RuntimeError('Start PIE first')
    rendition=next(r for r in unreal.ObjectIterator(unreal.MattekarRenditionSubsystem)
                   if 'GameInstance_' in r.get_path_name())

    def admitted():
        return any(f.family==unreal.MattekarRenditionFamily.WORLD_ART and
                   f.effective==unreal.MattekarRenditionChoiceV1.REMASTERED
                   for f in rendition.get_status_snapshot().families)

    if not admitted():
        raise RuntimeError('Choose Remastered World Art before starting the audition')
    source=Path(source)
    bindings,total=read_bindings(Path(__file__).resolve().parents[1]/'Content/AcAssets')
    maps={family:{channel:unreal.load_asset(TAVERN+'/T_'+asset+'_'+channel)
                  for channel in ('base','normal','orm')}
          for family,asset in (('wall','Board_wall'),('stone','Stone'))}
    if not all(texture for family in maps.values() for texture in family.values()):
        raise RuntimeError('Missing saved tavern wall/stone maps')
    mats=dict(wall=material(maps,source/'wall.hlsl',1,model_space=True),
              rug=material({},source/'rug.hlsl',0,model_space=True),
              floor=unreal.load_asset(STORE+'/M_StoneFloor'),
              roof=unreal.load_asset(STORE+'/M_Plaster'),
              post=material(maps,source/'timber.hlsl',1,model_space=True),
              truss=material(maps,source/'timber.hlsl',2,model_space=True),
              trim=unreal.load_asset(TAVERN+'/M_EaveFascia'))
    mats['iron']=chandelier_material('iron')
    mats['fitting']=chandelier_material('edge')
    mats['surround']=unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Town/M_Surround')
    mats['sill']=material({'stone':maps['stone']},source/'handcut_stone.hlsl',0)
    if not all(mats.values()):
        raise RuntimeError('Missing saved shared material')
    fascia=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/Tavern/eave/fascia.py'
    parts=runpy.run_path(str(source/'geometry.py'))['build'](fascia)
    parts.update(runpy.run_path(str(source/'ironwork.py'))['build']())
    parts['sill']=runpy.run_path(str(source/'handcut_sill.py'))['build']()
    from cottage_sill_preview import frames
    sill_frames=frames(mats['surround'])
    meshes={}
    for name,data in parts.items():
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']],
            mats[name.split('_')[-1]] if '_' in name else mats['sill' if name=='sill' else 'trim'], vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Failed to build cottage '+name)
        meshes[name]=mesh
    s=dict(world=world,materials=mats,meshes=meshes,owners={},tick=None,next_scan=0,
           restore=restore,source=str(source))
    setattr(unreal,STATE,s)

    def attach(c,entry):
        mapping={}
        if entry.get('sill'):
            mapping[0]=mats['surround']
        elif 'shape' in entry:
            for slot,name in enumerate(c.get_material_slot_names()):
                surface=entry['slots'].get(str(name))
                role={0x080001A5:'floor',0x08000371:'wall',0x080005AB:'rug',0x080007E3:'roof'}.get(surface)
                if role:
                    mapping[slot]=mats[role]
        elif 'model' in entry:
            for slot,name in enumerate(c.get_material_slot_names()):
                if str(name) in ('surface_0x0800010B','surface_0x08000133'):
                    mapping[slot]=mats['truss' if entry['model']==0x01000BC6 else 'post']
        if not mapping and not entry.get('sill'):
            return
        presentation=None if entry.get('sill') else c.get_owner().get_component_by_class(unreal.AcHoltburgPresentationComponent)
        row=dict(component=c,surfaces=[],pieces=[],presentation=presentation)
        s['owners'][c.get_path_name()]=row
        if entry.get('sill'):
            if c.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Expected a visual-only cottage surround')
            row['original_mesh']=c.static_mesh
            row['preview_mesh']=sill_frames[c.static_mesh.get_name()]
        if presentation:
            row['native_tick']=presentation.is_component_tick_enabled()
            presentation.set_component_tick_enabled(False)
        for slot,new in mapping.items():
            old=c.get_material(slot)
            row['surfaces'].append((slot,old,new))
            c.set_material(slot,new)
        if entry.get('sill'):
            set_mesh(c,row['preview_mesh'])
        shape=entry.get('shape')
        additions=['lower'] if shape==0x03480000 else ['roof'] if shape==0x03480001 else []
        if entry.get('sill'):
            additions=['sill']
        if 'model' in entry:
            prefix='truss' if entry['model']==0x01000BC6 else 'post'
            additions=[prefix+'_iron',prefix+'_fitting']
        for part in additions:
            addition=unreal.AcHoltburgPreviewLibrary.create_grass_preview(world,meshes[part],[c.get_world_transform()])
            if not addition:
                raise RuntimeError('Failed to place cottage '+part)
            addition.get_owner().tags=['CottageInteriorAudition']
            row['pieces'].append(addition)
            if addition.get_collision_enabled()!=unreal.CollisionEnabled.NO_COLLISION:
                raise RuntimeError('Cottage audition collision')

    def scan():
        origin=unreal.GameplayStatics.get_world_origin_location(world)
        for actor in unreal.GameplayStatics.get_all_actors_of_class(world,unreal.Actor):
            if 'CottageInteriorAudition' in [str(t) for t in actor.tags]:
                continue
            for c in actor.get_components_by_class(unreal.StaticMeshComponent):
                if not c.static_mesh or c.get_path_name() in s['owners']:
                    continue
                if c.static_mesh.get_name() in ('SM_Surround_repeated_north','SM_Surround_repeated_south'):
                    attach(c,dict(sill=True))
                    continue
                if any(str(t).startswith('HoltburgBuilding') for t in c.component_tags):
                    continue
                p=c.get_world_location()
                position=(p.x+origin.x,p.y+origin.y,p.z+origin.z)
                entries=bindings.get(tuple(round(v/10) for v in position),())
                names={str(n) for n in c.get_material_slot_names()}
                for entry in entries:
                    if math.dist(position,entry['position'])>1:
                        continue
                    if 'shape' in entry and names!=set(entry['slots']):
                        continue
                    if 'model' in entry:
                        expected={'surface_0x0800010B'}
                        if entry['model']==0x01000BC6:
                            expected.add('surface_0x08000133')
                        if names!=expected:
                            continue
                    attach(c,entry)
                    break

    def tick(_):
        if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world()!=world:
            restore()
            return
        if not admitted():
            restore()
            return
        for key,row in list(s['owners'].items()):
            c=row['component']
            if not valid(c):
                for piece in row['pieces']:
                    if valid(piece):
                        piece.get_owner().destroy_actor()
                del s['owners'][key]
                continue
            enabled=c.is_visible() and not c.get_owner().get_editor_property('hidden') and (
                not row['surfaces'] or any(c.get_material(slot)==new for slot,old,new in row['surfaces']))
            for piece in row['pieces']:
                if valid(piece):
                    piece.set_visibility(enabled)
                    # An addition mirrors its owner's live custom primitive data.
                    unreal.AcHoltburgPreviewLibrary.copy_custom_primitive_data(c,piece)
        if time.monotonic()>=s['next_scan']:
            scan()
            s['next_scan']=time.monotonic()+2
    def safe_tick(delta):
        try:
            tick(delta)
        except Exception:
            restore()
            raise

    try:
        scan()
        if not s['owners']:
            raise RuntimeError('No matching cottage loaded')
        s['next_scan']=time.monotonic()+2
        s['tick']=unreal.register_slate_post_tick_callback(safe_tick)
        print('COTTAGE_INTERIOR_APPLIED',len(s['owners']),'owners;',total,'matching cells in placement data;',
              sum(len(d['triangles'])//3*(2 if n.startswith('post_') else 1)
                  for n,d in parts.items()),'authored triangles per cottage')
    except Exception:
        restore()
        raise


if __name__=='__main__':
    if len(sys.argv)!=2:
        raise RuntimeError('Supply candidate source directory or restore')
    if sys.argv[1]=='restore':
        restore()
    else:
        preview(sys.argv[1])
