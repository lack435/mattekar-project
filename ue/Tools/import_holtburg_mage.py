"""Import the mage house's fitted framing and continuous architectural finishes."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as tavern_source
from holtburg_town_remaster_source import validate as town_source
from holtburg_grocer_source import validate as grocer_source
from import_holtburg_grocer import configure_thatch_lods
from preview_holtburg_tavern_patch import material as make_material
from material_graph_edit import mesh_position
import authored_roof_weather as weather
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/Holtburg'
DEST = ROOT + '/Town/Remaster'


def fit_ridge(source):
    """Lift only the mage crown skirt; its accepted roof body remains intact."""
    geometry = runpy.run_path(str(source/'barn-mage-thatch.py'))['build'](grocer_source(),'mage')
    for role in ('ridge','ridge_ties'):
        data = geometry[role]
        path = DEST+'/SM_MageThatch_'+role
        material = unreal.load_asset(ROOT+('/Tavern/M_EaveFascia' if role=='ridge_ties' else '/Grocer/M_Thatch'))
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
            [unreal.LinearColor(*p) for p in data['colors']],
            [unreal.Vector2D(*p) for p in data['uvs']],material,path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh: raise RuntimeError('Cannot fit mage ridge: '+role)
        configure_thatch_lods(mesh)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh): raise RuntimeError('Cannot save '+role)


def fit_floor(candidate):
    """Seat the visual floor at the retained landing's half-centimetre height."""
    mel = unreal.MaterialEditingLibrary
    world = mel.create_material_expression(candidate, unreal.MaterialExpressionWorldPosition)
    model = mesh_position(candidate, world)
    fit = mel.create_material_expression(candidate, unreal.MaterialExpressionCustom)
    inp = unreal.CustomInput()
    inp.set_editor_property('input_name', 'Model')
    fit.set_editor_property('inputs', [inp])
    fit.set_editor_property('output_type', unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    fit.set_editor_property('code', 'return float3(0,0,min(abs(Model.z-300),abs(Model.z-600))<.01 ? .5 : 0);')
    mel.connect_material_expressions(model, '', fit, 'Model')
    transform = mel.create_material_expression(candidate, unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    mel.connect_material_expressions(fit, '', transform, '')
    if not mel.connect_material_property(transform, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect mage floor fit')
    mel.recompile_material(candidate)


def materials(source):
    maps = {family: {channel: unreal.load_asset(ROOT+'/Tavern/T_'+asset+'_'+channel)
                    for channel in ('base','normal','orm')}
            for family,asset in (('floor','Board_floor'),('wall','Board_wall'),
                                 ('plaster','Plaster'),('stone','Stone'))}
    if not all(t for family in maps.values() for t in family.values()):
        raise RuntimeError('Missing accepted town maps')
    result = {}
    for name, shader, textures in (
        ('MageBoards','mage-boards.hlsl',{'floor':maps['floor']}),
        ('MageWalls','mage-walls.hlsl',{'wall':maps['wall'],'plaster':maps['plaster'],'stone':maps['stone']}),
        ('MageAttic','mage-attic.hlsl',{'floor':maps['floor'],'plaster':maps['plaster']})):
        # The boards also clad the east surround's exterior, which binds them to its shell's
        # weather (#2770); the walls and attic are rooms.
        candidate = make_material(textures,source/shader,0,model_space=True,
                                  exterior_weather={'response':weather.OAK} if name == 'MageBoards' else None)
        if name == 'MageBoards': fit_floor(candidate)
        else: exempt(candidate,'interior')
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
        if errors: raise RuntimeError(name+': '+'; '.join(errors))
        path = DEST+'/M_'+name
        if unreal.EditorAssetLibrary.does_asset_exist(path): unreal.load_asset(path)
        saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate,path)
        if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
            raise RuntimeError('Cannot save '+name)
        result[name] = saved
    return result


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved mage architecture')
    source,tavern = town_source(),tavern_source()
    finishes = materials(source)
    fit_ridge(source)
    oak = unreal.load_asset(ROOT+'/Tavern/M_EaveFascia')
    hidden = unreal.load_asset(ROOT+'/Grocer/M_Hidden')
    asset = unreal.load_asset(ROOT+'/Town/DA_Surrounds')
    if not all((oak,hidden,asset)): raise RuntimeError('Missing town presentation dependencies')
    meshes = {}
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,data in runpy.run_path(str(source/'mage-frames.py'))['build'](tavern).items():
        if len(data['triangles']) > 12000: raise ValueError(name+' exceeds 4000 triangles')
        path = DEST+'/SM_'+name
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
            [unreal.LinearColor(*p) for p in data['colors']],
            [unreal.Vector2D(*p) for p in data['uvs']],
            unreal.load_asset(DEST+'/M_ForgeStone') if name=='MageChimney' else oak,path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh: raise RuntimeError('Cannot create '+name)
        mesh.set_editor_property('generate_mesh_distance_field',True)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=p,screen_size=s)
                                      for p,s in ((1,1),(.5,.24),(.2,.08))]
        if editor.set_lods(mesh,options)<0 or mesh.get_num_lods()!=3:
            raise RuntimeError('LOD failure: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh): raise RuntimeError('Cannot save '+name)
        meshes[name] = mesh
        print('MAGE_MESH_SAVED',name,len(data['triangles'])//3)
    parts = list(asset.get_editor_property('parts'))
    matches = [p for p in parts if p.get_editor_property('mesh') and
               p.get_editor_property('mesh').get_name() == 'SM_Surround_east']
    if len(matches)!=1: raise RuntimeError('Expected one mage surround owner')
    part = matches[0]
    additions = [m for m in part.get_editor_property('additions') if m and m.get_name() not in ('SM_MageExterior','SM_MageChimney')]
    additions.extend((meshes['MageExterior'],meshes['MageChimney']))
    part.set_editor_property('additions',additions)
    # Claim the complete exterior before generic town remaps. Preserve the
    # source wall, opening, soffit and collision geometry in its original slots.
    replacements = {2:finishes['MageBoards'],6:hidden}
    surfaces = [s for s in part.get_editor_property('surfaces') if s.get_editor_property('slot') not in replacements]
    for slot,mat in replacements.items():
        if not mat: raise RuntimeError('Missing exterior finish '+str(slot))
        surface = unreal.AcTavernSurface()
        surface.set_editor_property('slot',slot)
        surface.set_editor_property('material',mat)
        surfaces.append(surface)
    part.set_editor_property('surfaces',surfaces)
    asset.set_editor_property('parts',parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset): raise RuntimeError('Cannot save mage bundle')
    print('MAGE_IMPORT_COMPLETE')


if __name__ == '__main__':
    build()
