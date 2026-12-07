"""Import the tailor's fitted framing and continuous architectural finishes."""
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_tavern_source import validate as tavern_source
from holtburg_town_remaster_source import validate as town_source
from preview_holtburg_tavern_patch import material as make_material
from material_graph_edit import mesh_position
import authored_roof_weather as weather
from material_weather_intent import exempt

ROOT = '/Game/Mattekar/Rendition/Holtburg'
DEST = ROOT + '/Town/Remaster'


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
    fit.set_editor_property('code', 'return float3(0,0,abs(Model.z-300)<.01 ? .5 : 0);')
    mel.connect_material_expressions(model, '', fit, 'Model')
    transform = mel.create_material_expression(candidate, unreal.MaterialExpressionTransform)
    transform.set_editor_property('transform_source_type', unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
    transform.set_editor_property('transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
    mel.connect_material_expressions(fit, '', transform, '')
    if not mel.connect_material_property(transform, '', unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET):
        raise RuntimeError('Cannot connect tailor floor fit')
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
        ('TailorBoards','tailor-boards.hlsl',{'floor':maps['floor']}),
        ('TailorDeck','tailor-boards.hlsl',{'floor':maps['floor']}),
        ('TailorWalls','tailor-walls.hlsl',{'wall':maps['wall'],'stone':maps['plaster']}),
        ('TailorTurret','tailor-turret.hlsl',{'floor':maps['floor'],'stone':maps['stone']})):
        # The turret is the surround's exterior and binds to its shell's weather (#2770); the
        # boards and walls are rooms; the deck composes its own exposure mask below.
        candidate = make_material(textures,source/shader,0,model_space=True,
                                  exterior_weather={'response':weather.STONE} if name == 'TailorTurret' else None)
        if name in ('TailorBoards','TailorWalls'): exempt(candidate,'interior')
        if name in ('TailorBoards','TailorDeck'): fit_floor(candidate)
        if name == 'TailorDeck':
            from tavern_deck_weather import compose, MASK_DESCRIPTION
            compose(candidate)
            masks = [n for n in unreal.MaterialEditingLibrary.get_material_expressions(candidate)
                     if isinstance(n,unreal.MaterialExpressionCustom) and
                     str(n.get_editor_property('description')) == MASK_DESCRIPTION]
            if len(masks)!=1: raise RuntimeError('Expected one deck exposure mask')
            masks[0].set_editor_property('description','Exposed tailor deck beyond its sheltered thresholds')
            masks[0].set_editor_property('code', '''
float3 N=normalize(cross(ddy(P),ddx(P)));
N*=dot(N,Camera)<0?-1:1;
return (1-smoothstep(1,3,abs(Local.z-300.5)))*smoothstep(.90,.99,N.z)*
       smoothstep(255,310,Local.x)*smoothstep(50,100,Local.y)*saturate(Enabled);
''')
            unreal.MaterialEditingLibrary.recompile_material(candidate)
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
        raise RuntimeError('Stop PIE before importing saved tailor architecture')
    source,tavern = town_source(),tavern_source()
    finishes = materials(source)
    oak = unreal.load_asset(ROOT+'/Tavern/M_EaveFascia')
    hidden = unreal.load_asset(ROOT+'/Grocer/M_Hidden')
    asset = unreal.load_asset(ROOT+'/Town/DA_Surrounds')
    if not all((oak,hidden,asset)): raise RuntimeError('Missing town presentation dependencies')
    meshes = {}
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for name,data in runpy.run_path(str(source/'tailor-frames.py'))['build'](tavern).items():
        if len(data['triangles']) > 12000: raise ValueError(name+' exceeds 4000 triangles')
        path = DEST+'/SM_'+name
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']],data['triangles'],
            [unreal.LinearColor(*p) for p in data['colors']],
            [unreal.Vector2D(*p) for p in data['uvs']],oak,path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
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
        print('TAILOR_MESH_SAVED',name,len(data['triangles'])//3)
    parts = list(asset.get_editor_property('parts'))
    matches = [p for p in parts if p.get_editor_property('mesh') and
               p.get_editor_property('mesh').get_name() == 'SM_Surround_turret']
    if len(matches)!=1: raise RuntimeError('Expected one tailor surround owner')
    part = matches[0]
    additions = [m for m in part.get_editor_property('additions') if m and m.get_name()!='SM_TailorExterior']
    additions.append(meshes['TailorExterior'])
    part.set_editor_property('additions',additions)
    # Claim the complete exterior before generic town remaps. Preserve the
    # source wall, opening, deck and collision geometry in its original slots.
    replacements = {1:finishes['TailorDeck'],5:unreal.load_asset(DEST+'/M_Panel_14'),
                     7:unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Panel'),
                    10:finishes['TailorTurret'],11:hidden}
    surfaces = [s for s in part.get_editor_property('surfaces') if s.get_editor_property('slot') not in replacements]
    for slot,mat in replacements.items():
        if not mat: raise RuntimeError('Missing exterior finish '+str(slot))
        surface = unreal.AcTavernSurface()
        surface.set_editor_property('slot',slot)
        surface.set_editor_property('material',mat)
        surfaces.append(surface)
    part.set_editor_property('surfaces',surfaces)
    asset.set_editor_property('parts',parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset): raise RuntimeError('Cannot save tailor bundle')
    print('TAILOR_IMPORT_COMPLETE')


if __name__ == '__main__':
    build()
