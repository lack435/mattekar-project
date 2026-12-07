"""Save accepted Aluvian trim; select --smith, --fletcher, --mage or --store."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from aluvian_stone_trim_source import load,SMITH_ROOT,FLETCHER_ROOT,MAGE_ROOT,STORE_ROOT
from holtburg_town_source import validate as town_source
from holtburg_town_geometry import build as town_geometry
from import_cottage_props import mesh as saved_mesh, require

ROOT='/Game/Mattekar/Rendition/Holtburg'
DEST=ROOT+'/Town/Remaster'


def chunks(data):
    for start in range(0,len(data['triangles']),18000):
        indices=data['triangles'][start:start+18000]
        used=sorted(set(indices))
        remap={old:new for new,old in enumerate(used)}
        chunk={channel:[data[channel][i] for i in used] for channel in ('vertices','colors','uvs')}
        chunk['triangles']=[remap[i] for i in indices]
        yield chunk


def build_stone_additions(parts,surround_name,prefix,*,bundle_name='DA_Surrounds'):
    bundle=require(ROOT+'/Town/'+bundle_name)
    owners=list(bundle.get_editor_property('parts'))
    matches=[p for p in owners if p.get_editor_property('mesh') and
             p.get_editor_property('mesh').get_name()==surround_name]
    if len(matches)!=1:
        raise RuntimeError('Expected one saved surround owner: '+surround_name)
    foundation=require(ROOT+'/Tavern/M_Foundation')
    mortar=require(ROOT+'/Tavern/M_Mortar')
    additions=[]
    for name,data in parts.items():
        material=mortar if name.endswith('Mortar') else foundation
        for index,chunk in enumerate(chunks(data)):
            mesh=saved_mesh(chunk,material,DEST+'/'+prefix+name+'_'+str(index))
            additions.append(mesh)
    owner=matches[0]
    retained=[m for m in owner.get_editor_property('additions') if m and
              not m.get_name().startswith(prefix)]
    owner.set_editor_property('additions',retained+additions)
    return bundle,owners,owner,len(additions)


def save_bundle(bundle,owners):
    bundle.set_editor_property('parts',owners)
    if not unreal.EditorAssetLibrary.save_loaded_asset(bundle):
        raise RuntimeError('Cannot save the stone-trim route')


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing Aluvian stone trim')
    parts=load()
    frames=next(data for owner,data in town_geometry(town_source()) if owner['name']=='turret')
    oak=require(ROOT+'/Town/M_Surround')
    bundle,owners,owner,count=build_stone_additions(parts,'SM_Surround_turret','SM_TailorStone_')
    owner.set_editor_property('mesh',saved_mesh(frames,oak,ROOT+'/Town/SM_Surround_turret',
                                              levels=((1,1),(.5,.2),(.2,.07))))
    save_bundle(bundle,owners)
    print('ALUVIAN_STONE_IMPORT_COMPLETE',count,'stone batches; saved frame fit; existing native route')


def build_smith():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing smith stone trim')
    parts=load(SMITH_ROOT,source_model='0x01000C1E')
    bundle,owners,_,count=build_stone_additions(parts,'SM_Surround_armorer','SM_SmithStone_')
    save_bundle(bundle,owners)
    print('ALUVIAN_SMITH_IMPORT_COMPLETE',count,'stone batches; existing frames and native route retained')


def build_fletcher():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing Fletcher trim')
    parts=load(FLETCHER_ROOT,source_model='0x01000830')
    frames=parts.pop('FletcherFrames')
    from fletcher_head_material import build as head_material
    head_material()
    bundle,owners,owner,count=build_stone_additions(parts,'SM_Surround_cottage','SM_FletcherStone_')
    owner.set_editor_property('mesh',saved_mesh(frames,require(ROOT+'/Town/M_Surround'),
        ROOT+'/Town/SM_Surround_cottage',levels=((1,1),(.5,.2),(.2,.07))))
    save_bundle(bundle,owners)
    print('ALUVIAN_FLETCHER_IMPORT_COMPLETE',count,'stone batches; window/eave frame; original opening retained')


def build_mage():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing mage trim')
    parts=load(MAGE_ROOT,source_model='0x0100082E')
    frames=parts.pop('MageFrames')
    from mage_trim_materials import build as materials
    materials()
    bundle,owners,owner,count=build_stone_additions(parts,'SM_Surround_east','SM_MageStone_',bundle_name='DA_Mage')
    owner.set_editor_property('mesh',saved_mesh(frames,require(ROOT+'/Town/M_Surround'),
        ROOT+'/Town/SM_Surround_east',levels=((1,1),(.5,.2),(.2,.07))))
    save_bundle(bundle,owners)
    print('ALUVIAN_MAGE_IMPORT_COMPLETE',count,'stone batches; fitted doors; bounded head/brace finishes')


def build_store():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing general-store quoins')
    parts=load(STORE_ROOT,source_model='0x01000A2B')
    count=0
    for name,data in parts.items():
        material=require(ROOT+'/Tavern/'+('M_Mortar' if name.endswith('Mortar') else 'M_Foundation'))
        for index,chunk in enumerate(chunks(data)):
            saved_mesh(chunk,material,ROOT+'/Town/GeneralStore/SM_'+name+'_'+str(index))
            count+=1
    print('ALUVIAN_STORE_IMPORT_COMPLETE',count,'corner batches; existing foundation and surrounds retained')


if __name__=='__main__':
    if '--store' in sys.argv[1:]:build_store()
    elif '--mage' in sys.argv[1:]:build_mage()
    elif '--fletcher' in sys.argv[1:]:build_fletcher()
    elif '--smith' in sys.argv[1:]:build_smith()
    else:build()
