"""Import the shared store's accepted architecture from public source recipes.

Run outside PIE. Reuse tavern maps and validated Town surround source modules;
this import never reads client data or the private art checkout.
"""
import hashlib
import importlib
import json
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as validate_tavern
from holtburg_town_source import validate as validate_town
import preview_holtburg_tavern_patch
import authored_roof_weather as weather
from material_weather_intent import exempt,exterior
from precision_field import add_tile_anchored_position_cm
import section_preserving_lods

ROOT = '/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore'
TAVERN = '/Game/Mattekar/Rendition/Holtburg/Tavern'
# floor.hlsl repeats its stone every 240 x 200 cm; both divide this.
FLOOR_PERIOD_CM = 1200.0
SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/GeneralStore'


def validate():
    raw=(SOURCE/'general-store.json').read_bytes()
    provenance=json.loads((SOURCE/'general-store.provenance.json').read_text())
    if hashlib.sha256(raw).hexdigest()!=provenance['promotion']['sha256']:
        raise ValueError('General-store promotion hash mismatch')
    manifest=json.loads(raw)
    if manifest['schema']!='mattekar.general-store.v1':
        raise ValueError('Unsupported general-store source')
    for name,expected in manifest['files'].items():
        path=(SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=expected:
            raise ValueError('General-store source mismatch: '+name)


def opening_materials():
    # The opening module binds the tavern builder at import: reload both, so a
    # persistent editor interpreter never builds with a stale graph.
    importlib.reload(preview_holtburg_tavern_patch)
    import general_store_opening_material
    result={}
    for name,candidate in importlib.reload(general_store_opening_material).build(SOURCE).items():
        # The surround clads the exterior and binds to the native shell's weather (#2770); the
        # opening's reveal lines a room.
        if name=='Surround':
            weather.compose_exterior(candidate,{'response':weather.STONE})
            unreal.MaterialEditingLibrary.recompile_material(candidate)
        else:
            exempt(candidate,'interior')
        saved=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate,ROOT+'/M_'+name)
        if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
            raise RuntimeError('Failed to save '+name)
        result[name]=saved
    return result


def refresh_opening():
    """Rebuild only the opening materials; retain accepted geometry and LODs."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    validate()
    materials=opening_materials()
    surround=unreal.load_asset(ROOT+'/SM_surround')
    if not surround:
        raise RuntimeError('Import the store geometry first')
    surround.set_material(0,materials['Surround'])
    if not unreal.EditorAssetLibrary.save_loaded_asset(surround):
        raise RuntimeError('Failed to save surround material binding')
    print('GENERAL_STORE_OPENING_SAVED')


def anchor_floor(candidate,bindings):
    # The flagstones are laid in world space, whose origin rebases with the player's route (#9265).
    create=lambda kind,x,y:unreal.MaterialEditingLibrary.create_material_expression(candidate,kind,x,y)
    bindings['P']=add_tile_anchored_position_cm(create,weather.RUNTIME+'/MPC_AcWorld',FLOOR_PERIOD_CM,-900,900)


def surface_material(name, family, shader):
    material=importlib.reload(preview_holtburg_tavern_patch).material
    texture_kind='floor' if family=='Floor' else 'stone'
    texture_asset='Board_floor' if family=='Floor' else family
    textures={texture_kind:{channel:unreal.load_asset(TAVERN+'/T_'+texture_asset+'_'+channel)
              for channel in ('base','normal','orm')}} if family else {}
    if shader=='stone_wall':
        textures={kind:{channel:unreal.load_asset(TAVERN+'/T_'+asset+'_'+channel)
                       for channel in ('base','normal','orm')}
                  for kind,asset in (('wall','Board_wall'),('floor','Board_floor'),('stone','Stone'))}
    if not all(texture for maps in textures.values() for texture in maps.values()):
        raise RuntimeError('Missing '+family+' maps')
    # Keep the shared floor two-sided; only the cellar's floor/ceiling binding culls backs.
    extend=(lambda candidate: candidate.set_editor_property('two_sided',False)) if name=='BasementFloor' else None
    candidate=material(textures,SOURCE/(shader+'.hlsl'),1 if shader=='stone_wall' else 0,
                       model_space=shader in ('rug','stairs','basement_wall'),extend=extend,
                       bind=anchor_floor if shader=='floor' else None)
    # Placed stairs can stand outdoors: they compose the gated stage, dry under a roof (#4596).
    if name=='Stairs':exterior(candidate,weather.OAK)
    else:exempt(candidate,'interior')
    errors=unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError(name+': '+'; '.join(errors))
    saved=unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate,ROOT+'/M_'+name)
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Failed to save '+name)
    return saved


def surface_materials():
    return {name:surface_material(name,family,shader)
            for name,family,shader in (('StoneFloor','Stone','floor'),('BasementFloor','Stone','floor'),
                                      ('Plaster','Plaster','plaster'),('Rug',None,'rug'),
                                      ('BasementWall','Stone','basement_wall'),
                                      ('Stairs','Floor','stairs'),('StoneWall',None,'stone_wall'))}


def refresh_basement_floor():
    """Save only the cellar's one-sided finish and its existing ceiling-cap binding."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    validate()
    material=surface_material('BasementFloor','Stone','floor')
    cap=unreal.load_asset(ROOT+'/SM_basement_cap')
    if not cap:
        raise RuntimeError('Import the store geometry first')
    cap.set_material(0,material)
    if not unreal.EditorAssetLibrary.save_loaded_asset(cap):
        raise RuntimeError('Failed to save basement cap material binding')
    print('GENERAL_STORE_BASEMENT_FLOOR_SAVED')


def refresh_stone_floors():
    """Rebuild only the two flagstone finishes in place; retain every binding to them."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    validate()
    for name in ('StoneFloor','BasementFloor'):
        surface_material(name,'Stone','floor')
    print('GENERAL_STORE_STONE_FLOORS_SAVED')


def refresh_materials():
    """Rebuild every store material in place; retain accepted geometry and LODs."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    validate()
    opening_materials()
    surface_materials()
    print('GENERAL_STORE_MATERIALS_SAVED')


def build(only=None):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing')
    validate()
    tavern=validate_tavern()
    town=validate_town()
    sys.path.insert(0,str(SOURCE))
    if only=='surround':
        parts={'surround':runpy.run_path(str(SOURCE/'polish.py'))['counter'](town)}
    elif only=='basement_cap':
        parts={'basement_cap':runpy.run_path(str(SOURCE/'basement_ceiling_v1.py'))['build']()}
    else:
        parts=runpy.run_path(str(SOURCE/'polish.py'))['build'](tavern,town)
    mats={name:unreal.load_asset(TAVERN+'/M_'+asset) for name,asset in
          [('roof','Roof'),('foundation','Foundation'),('timber','EaveFascia'),('surround','Surface_6')]}
    mats['surround']=unreal.load_asset(ROOT+'/M_Surround') if only else opening_materials()['Surround']
    if not only:
        mats.update(surface_materials())
    elif only=='basement_cap':
        mats['BasementFloor']=unreal.load_asset(ROOT+'/M_BasementFloor')
    mesh_tools=unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,data in parts.items():
        mat=mats.get(name,mats.get('BasementFloor') if name=='basement_cap' else mats['timber'])
        if not mat:
            raise RuntimeError('Missing material for '+name)
        asset_path=ROOT+'/SM_'+name
        mesh=unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*v) for v in data['vertices']],data['triangles'],
            [unreal.LinearColor(*v) for v in data['colors']],
            [unreal.Vector2D(*v) for v in data['uvs']],mat,asset_path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Failed to build '+name)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        if name!='basement_cap':
            section_preserving_lods.build(mesh,((1,1),(.45,.24),(.16,.08)),preserve_surfaces=True)
        rendered=unreal.ProceduralMeshLibrary.get_section_from_static_mesh(mesh,0,0)
        if len(rendered[1])!=len(data['triangles']):
            raise RuntimeError('Imported geometry is stale or incomplete: '+name)
        if name=='basement_cap' and any(normal.z>-.99 for normal in rendered[2]):
            raise RuntimeError('Basement cap must contain only downward-facing ceiling surfaces')
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Failed to save '+name)
        print('GENERAL_STORE_SAVED',name,len(data['triangles'])//3)
    print('GENERAL_STORE_IMPORT_COMPLETE')


if __name__=='__main__':
    if len(sys.argv)>1 and sys.argv[1]=='opening':
        refresh_opening()
    elif len(sys.argv)>1 and sys.argv[1]=='materials':
        refresh_materials()
    elif len(sys.argv)>1 and sys.argv[1]=='surround':
        build(only='surround')
    elif len(sys.argv)>1 and sys.argv[1]=='basement':
        refresh_basement_floor()
    elif len(sys.argv)>1 and sys.argv[1]=='stone-floors':
        refresh_stone_floors()
    elif len(sys.argv)>1 and sys.argv[1]=='basement-cap':
        build(only='basement_cap')
    else:
        build()
