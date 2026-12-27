"""Promote the accepted shared mage, collar, well and ancient stone assets."""
import hashlib
import json
from pathlib import Path
import runpy
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from apply_winter_caps import ensure_cap
from preview_holtburg_tavern_patch import material
from material_graph_edit import model_normal
import authored_roof_weather as weather
from material_weather_intent import exempt
from import_holtburg_town_remaster import import_prop, necklace_material
from holtburg_town_remaster_source import validate as town_source
import collision_lod
import section_preserving_lods

ROOT = '/Game/Mattekar/Rendition/Holtburg/'
# The plinth's coarsest level lost half its outline (11 px at 4K where it swapped in), so it never requests four.
SANCTUARY_LEVELS = {'base': 3}
SANCTUARY_REFIT = ('base', 'west_wall', 'east_wall', 'entrance_wall', 'rear', 'crown')
SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/SharedArchitecture'


def validate_source():
    record = json.loads((SOURCE/'payload.json').read_text(encoding='ascii'))
    if record['spdx_license'] != 'MIT':
        raise ValueError('Unsupported shared art license')
    for name, digest in record['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Invalid shared art payload: '+name)


def save_material(candidate, path, two_sided=False):
    candidate.set_editor_property('two_sided', two_sided)
    ensure_cap(candidate, path)
    unreal.MaterialEditingLibrary.recompile_material(candidate)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError(path+': '+str(errors))
    if unreal.EditorAssetLibrary.does_asset_exist(path):
        unreal.load_asset(path)
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, path)
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Cannot save '+path)
    return saved


def save_mesh(data, finish, path, architecture=False, levels=None):
    mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
        [unreal.LinearColor(*p) for p in data['colors']],
        [unreal.Vector2D(*p) for p in data['uvs']], finish, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not mesh:
        raise RuntimeError('Cannot create '+path)
    mesh.set_editor_property('generate_mesh_distance_field', True)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    reductions = ((1.,1.),(.42,.35),(.16,.16),(.06,.06)) if architecture else ((1.,1.),(.45,.25),(.18,.08))
    reductions = reductions[:levels]
    section_preserving_lods.build(mesh, reductions, preserve_surfaces=architecture)
    for lod in range(mesh.get_num_lods()):
        settings = editor.get_lod_build_settings(mesh, lod)
        settings.use_full_precision_u_vs = True
        # Architecture UVs encode finish roles. Its normal is reconstructed from
        # position derivatives, so use geometric tangents rather than UV MikkTSpace.
        if architecture:
            settings.use_mikk_t_space = False
        editor.set_lod_build_settings(mesh, lod, settings)
    collision_lod.apply(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Cannot save '+path)
    print('SHARED_MESH_SAVED', path, [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())])
    return mesh


def refit_sanctuary_lods(names=SANCTUARY_REFIT):
    """Refit saved Sanctuary exterior LODs with the surface guard, keeping LOD0 intact."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before Sanctuary LOD refit')
    reductions = ((1., 1.), (.42, .35), (.16, .16), (.06, .06))
    sanctuary = ROOT + 'Town/Sanctuary/'
    report = {}
    for name in names:
        path = sanctuary + 'SM_' + name
        mesh = unreal.load_asset(path)
        if not mesh:
            raise RuntimeError('Missing Sanctuary mesh: ' + path)
        before = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        section_preserving_lods.refit(mesh, reductions[:SANCTUARY_LEVELS.get(name)], preserve_surfaces=True)
        collision_lod.apply(mesh)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save ' + path)
        after = [mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())]
        report[name] = dict(before=before, after=after)
        print('SANCTUARY_REFIT', name, before, '->', after)
    return report


def merge(parts):
    result = {key:[] for key in ('vertices','triangles','colors','uvs')}
    for part in parts:
        offset = len(result['vertices'])
        result['triangles'].extend(i+offset for i in part['triangles'])
        for key in ('vertices','colors','uvs'):
            result[key].extend(part[key])
    return result


def build_mage_bundle():
    """Refresh shared mage dressing while retaining its dedicated stone additions."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before saving the shared mage bundle')
    original = unreal.load_asset(ROOT+'Town/DA_Surrounds')
    parts = [p for p in original.get_editor_property('parts') if p.get_editor_property('mesh') and
             p.get_editor_property('mesh').get_name() == 'SM_Surround_east']
    if len(parts) != 1:
        raise RuntimeError('Expected the accepted mage surround')
    path = ROOT+'Town/DA_Mage'
    asset = unreal.load_asset(path) if unreal.EditorAssetLibrary.does_asset_exist(path) else unreal.AssetToolsHelpers.get_asset_tools().duplicate_asset('DA_Mage', ROOT+'Town', original)
    additions = list(parts[0].get_editor_property('additions'))
    for current in asset.get_editor_property('parts'):
        if current.get_editor_property('mesh') != parts[0].get_editor_property('mesh'):
            continue
        additions.extend(m for m in current.get_editor_property('additions')
                         if m and m.get_name().startswith('SM_MageStone_') and m not in additions)
    parts[0].set_editor_property('additions', additions)
    asset.set_editor_property('parts', parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Cannot save shared mage bundle')
    return asset


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before promoting saved art')
    validate_source()
    town = town_source()
    stone = unreal.load_asset(ROOT+'Fixtures/Props/T_OpenWell_Stone')
    if not stone:
        raise RuntimeError('Missing accepted mineral texture')
    import_prop(town/'Props/necklace.json', necklace_material())
    # The source validator returns the accepted tavern generator root.
    from holtburg_tavern_source import validate as tavern_source
    tavern = tavern_source()
    data = runpy.run_path(str(town/'mage-frames.py'))['build'](tavern)['MageExterior']
    save_mesh(data, unreal.load_asset(ROOT+'Tavern/M_EaveFascia'), ROOT+'Town/Remaster/SM_MageExterior')
    build_mage_bundle()
    build_well()
    sanctuary = ROOT+'Town/Sanctuary/'
    finishes = build_sanctuary_materials()
    recipe = runpy.run_path(str(SOURCE/'sanctuary-wall-planes-v1.py'))
    ruins = runpy.run_path(str(SOURCE/'sanctuary-runtime-v1.py'))['ruins']()
    parts = {p['name']:p for p in recipe['build']()+ruins}
    groups = {'base':['stepped_plinth','porch_paving'], 'rear':['rear_wall','open_doorway_surround'],
              'crown':['cornice_and_carved_frieze','front_pediment','rear_pediment','weathered_stone_roof','ledge_moss_cushions']}
    for name in ('west_wall','east_wall','entrance_wall','freestanding_pier','half_pier',
                 'broken_tall_pier','broken_medium_pier','broken_short_pier'):
        groups[name] = [name]
    for name, names in groups.items():
        save_mesh(merge([parts[n] for n in names]), finishes[int(name.endswith('_pier'))], sanctuary+'SM_'+name, True,
                  SANCTUARY_LEVELS.get(name))
    build_sanctuary_interior()
    print('SHARED_TOWN_ART_IMPORTED')


def build_sanctuary_materials():
    """Save the sanctuary finishes: the open-air shell and piers take rain once the runtime binds
    them to the native shell's coverage (#2770); the room's interior finish stays dry."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before promoting saved art')
    validate_source()
    stone = unreal.load_asset(ROOT+'Fixtures/Props/T_OpenWell_Stone')
    if not stone:
        raise RuntimeError('Missing accepted mineral texture')
    sanctuary = ROOT+'Town/Sanctuary/'
    shader = SOURCE/'sanctuary-stone-v1.hlsl'
    finishes = [save_material(material({'stone':{'base':stone}}, shader, kind, model_space=True,
                                       exterior_weather={'response': weather.STONE, 'allow_snow': name == 'M_Pier'},
                                       extend=model_normal),
                              sanctuary+name, True)
                for kind,name in ((0,'M_Shell'),(1,'M_Pier'))]
    save_material(exempt(material({'stone':{'base':stone}}, SOURCE/'sanctuary-interior-stone-v1.hlsl', 0, model_space=True),
                         'interior'), sanctuary+'M_Interior')
    return finishes


def well_material():
    validate_source()
    maps = {'stone':{'base':unreal.load_asset(ROOT+'Fixtures/Props/T_OpenWell_Stone')},
            'wood':{c:unreal.load_asset(ROOT+'Tavern/T_Board_wall_'+c) for c in ('base','normal')}}
    # The well's owner binds it to its source placement's weather (#2770).
    return save_material(material(maps, SOURCE/'well-worn-v1.hlsl', 0, model_space=True,
                                  exterior_weather={'response': weather.STONE}, extend=model_normal,
                                  winter_cap='ledge'),
                         ROOT+'Fixtures/M_Well')


def build_well():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved well')
    finish = well_material()
    return finish, save_mesh(well_mesh(), finish, ROOT+'Fixtures/SM_Well')


def well_mesh():
    """The well generator winds its faces the other way round from UE's front face, so every face
    would be culled from outside and the stones drawn hollow: reverse each triangle."""
    data = runpy.run_path(str(SOURCE/'well-worn-v1.py'))['build']()
    triangles = data['triangles']
    data['triangles'] = [index for start in range(0, len(triangles), 3)
                         for index in (triangles[start], triangles[start+2], triangles[start+1])]
    return data


def build_sanctuary_refinements():
    """Retained entry point promotes the complete currently accepted refinement."""
    build_sanctuary_session()



def build_sanctuary_interior():
    """Save the accepted room finish and four reusable decoration meshes."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved sanctuary')
    validate_source()
    stone = unreal.load_asset(ROOT+'Fixtures/Props/T_OpenWell_Stone')
    root = ROOT+'Town/Sanctuary/'
    finish = save_material(exempt(material({'stone': {'base': stone}},
        SOURCE/'sanctuary-interior-stone-v1.hlsl', 0, model_space=True), 'interior'), root+'M_Interior')
    parts = runpy.run_path(str(SOURCE/'sanctuary-interior-v2.py'))['build']()
    for part in parts:
        if not part['name'].startswith('interior_spiral_relief'):
            save_mesh(part, finish, root+'SM_'+part['name'], True)
    # Four copies share one local plaque. Native placement supplies X/Z offsets.
    relief = runpy.run_path(str(SOURCE/'sanctuary-wall-relief-v2.py'))['build']([(0, 0)])
    save_mesh(relief, finish, root+'SM_interior_spiral_relief', True)


def build_sanctuary_session():
    """Rebuild the complete shell, the half pier seated in it and the interior art."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved sanctuary')
    validate_source()
    parts = {p['name']: p for p in runpy.run_path(str(SOURCE/'sanctuary-wall-planes-v1.py'))['build']()}
    root = ROOT+'Town/Sanctuary/'
    finish = unreal.load_asset(root+'M_Shell')
    save_mesh(parts['half_pier'], unreal.load_asset(root+'M_Pier'), root+'SM_half_pier', True)
    groups = {'base': ['stepped_plinth', 'porch_paving'],
              'west_wall': ['west_wall'], 'east_wall': ['east_wall'], 'entrance_wall': ['entrance_wall'],
              'rear': ['rear_wall', 'open_doorway_surround'],
              'crown': ['cornice_and_carved_frieze', 'front_pediment', 'rear_pediment',
                        'weathered_stone_roof', 'ledge_moss_cushions']}
    for name, names in groups.items():
        save_mesh(merge([parts[n] for n in names]), finish, root+'SM_'+name, True, SANCTUARY_LEVELS.get(name))
    build_sanctuary_interior()
    print('SANCTUARY_SESSION_IMPORTED')


if __name__ == '__main__':
    build()
