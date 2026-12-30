"""Save the approved cottage, fittings, produce and railings, and the shared open-well stone map.

The open well itself is the Meshy prop; its procedural parts were retired (#4203). The payload's
well entry stays as source, so this importer skips it and keeps only T_OpenWell_Stone, which
other kits sample.

Run outside PIE; all inputs and dependencies are public product assets.
"""
import hashlib
import importlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import collision_lod
import dungeon_lod
import measured_lod_switches
import preview_grocer_produce as produce
import preview_store_stair_railings as railing
import section_preserving_lods
from preview_iron_chandelier import material as chandelier_material
from preview_holtburg_tavern_patch import material as surface_material
from apply_winter_caps import ensure_cap
from authored_prop_materials import import_texture
from holtburg_town_source import validate as town_source
from holtburg_town_geometry import build as town_geometry
import authored_roof_weather as weather
from material_weather_intent import exempt, exterior

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/CottageProps'
WELL_STONE = SOURCE / 'well' / 'rough-stone-base-v1.png'
BASE = '/Game/Mattekar/Rendition/Holtburg/'
ROOT = BASE + 'Grocer/Interior/'
PROPS = BASE + 'Fixtures/Props/'
# Weather intent (#2770). The authored-prop owner binds these to the source object's weather, so
# outdoor market produce gets wet and an env-cell one stays dry; the cottage's own finishes furnish
# its rooms.
PROP_WEATHER = {'produce': weather.PLASTER, 'railing': weather.OAK, 'railing_iron': weather.IRON}
# Cottage finishes that placed Setups also wear outdoors (railings, fittings, sills, framing) compose
# the gated exterior stage, which stays dry under a roof (#4596); the wall boards and rug stay dry.
COTTAGE_WEATHER = {'post': weather.OAK, 'truss': weather.OAK}


def require(path):
    asset = unreal.load_asset(path)
    if not asset: raise RuntimeError('Missing saved asset: ' + path)
    return asset


def save(asset):
    if isinstance(asset, unreal.StaticMesh):
        # Triangles that agree on normal and color share vertices, not a UV chart and tangent each (#9560).
        shared = str(unreal.AcSharedMeshVertices.share_vertices(asset))
        if shared:
            print('SHARED_VERTICES', asset.get_path_name(), shared)
        collision_lod.apply(asset)  # a coarse camera body, not a second cooked LOD0 (#3510)
        problem = unreal.AcArchitectureLightingLibrary.check_dungeon_mesh_winding(asset)
        if problem:
            raise RuntimeError(asset.get_path_name() + ': ' + problem)
        dungeon_lod.enforce(asset)
    if not asset or not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Could not save ' + str(asset))
    return asset


def promote(candidate, path):
    if unreal.EditorAssetLibrary.does_asset_exist(path): require(path)
    ensure_cap(candidate, path)
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors: raise RuntimeError('Shader error: ' + path + ': ' + str(errors))
    return save(unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, path))


def mesh(data, mat, path, levels=None, **lod_kwargs):
    # Fully load an existing package before replacing its object. A later load
    # during save must not restore the old mesh over this build's LOD settings.
    # Winter snow is meshed only over meshes that keep CPU access (winter_roof_snow_material.py).
    readable = (unreal.EditorAssetLibrary.does_asset_exist(path)
                and require(path).get_editor_property('allow_cpu_access'))
    asset = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
        [unreal.Vector(*v) for v in data['vertices']], data['triangles'],
        [unreal.LinearColor(*v) for v in data['colors']],
        [unreal.Vector2D(*v) for v in data['uvs']], mat, path, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
    if not asset: raise RuntimeError('Mesh build failed: ' + path)
    asset.set_editor_property('allow_cpu_access', readable)
    counts = set_reduced_lods(asset, levels or ((1., 1.), (.55, .22), (.25, .075)), **lod_kwargs)
    measured_lod_switches.fit(asset)
    save(asset)
    print('COTTAGE_SAVED_MESH', path, counts)
    return asset


def set_reduced_lods(asset, levels, **lod_kwargs):
    # Section-preserving: UE's reducer alone can delete a small section (#4519: the banner
    # frame's iron pins at LOD2), and a saved mesh's LODs must keep LOD0's sections (#3419).
    # A level is raised only when its requested fraction drops one.
    path = asset.get_path_name()
    section_preserving_lods.build(asset, levels, **lod_kwargs)
    counts = [asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
    if any(n <= 0 for n in counts) or any(b > a for a,b in zip(counts, counts[1:])):
        raise RuntimeError('Invalid LOD counts: ' + path + str(counts))
    return counts


def sill_material():
    maps = {'stone': {c: require(BASE+'Tavern/T_Stone_'+c) for c in ('base','normal','orm')}}
    return promote(exterior(surface_material(maps, SOURCE/'cottage/handcut_stone.hlsl', 0), weather.STONE),
                   ROOT+'M_sill')


def cottage_materials():
    maps = {family:{c:require(BASE+'Tavern/T_'+name+'_'+c) for c in ('base','normal','orm')}
            for family,name in (('wall','Board_wall'),('stone','Stone'))}
    result = {}
    for role, shader, kind in (('wall','wall',1), ('rug','rug',0), ('post','timber',1), ('truss','timber',2)):
        candidate = surface_material(maps, SOURCE/'cottage'/(shader+'.hlsl'), kind, model_space=True)
        if role in COTTAGE_WEATHER:
            exterior(candidate, COTTAGE_WEATHER[role])
        else:
            exempt(candidate, 'interior')
        result[role] = promote(candidate, ROOT+'M_'+role)
    result['sill'] = sill_material()
    for role, kind in (('iron','iron'),('fitting','edge')):
        result[role] = promote(exterior(chandelier_material(kind), weather.IRON), ROOT+'M_'+role)
    result['trim'] = require(BASE+'Tavern/M_EaveFascia')
    return result


def prop_recipes():
    importlib.reload(produce); importlib.reload(railing)
    produce.SHADER = (SOURCE/'produce/food.hlsl').read_text(encoding='ascii')
    railing.SOURCE = SOURCE/'railing'


def finish(part):
    """The material a part wears: rivets share the collars' iron."""
    return 'iron' if part == 'fitting' else part


def prop_material(family, part):
    candidate = produce.material(part) if family == 'produce' else railing.material(part)
    weather.compose_exterior(candidate, {'response': PROP_WEATHER.get(family+'_'+part, PROP_WEATHER[family]),
                                         'allow_snow': True})
    unreal.MaterialEditingLibrary.recompile_material(candidate)
    return promote(candidate, PROPS+'M_'+family+'_'+part)


def saved_prop_materials():
    """Rebuild the produce and railing finishes (#2770)."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding cottage prop materials')
    prop_recipes()
    entries = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))['assets']
    built = set()
    for entry in entries:
        if entry['family'] not in PROP_WEATHER: continue
        for part in json.loads((SOURCE/entry['file']).read_text(encoding='ascii'))['parts']:
            part = finish(part)
            key = entry['family']+'_'+part
            if key in built: continue
            prop_material(entry['family'], part)
            built.add(key)
    print('COTTAGE_PROP_MATERIALS_REBUILT', sorted(built))


def prop_levels(role, part):
    if role == 'lettuce':
        # Dense editable leaves retain their shape; runtime LOD0 targets
        # about 7k triangles, then roughly 3.6k / 1.5k / 730 at distance.
        # Later reductions are relative to the reduced LOD0.
        return ((.30,1.),(.50,.22),(.22,.075),(.10,.025))
    # A post's collar and rivets are a hand wide, so the usual screen sizes swapped them within a metre.
    # These swap near 3.5, 8 and 20 m, as the post itself does.
    small = {('railing-post','iron'): (.064,.028,.011), ('railing-post','fitting'): (.048,.021,.0084)}
    screens = small.get((role, part), (.28,.10,.035))
    # The panel's band is one thin strap: the first reduction would only bend it.
    near = 1. if (role, part) == ('railing-end-panel','iron') else .55
    return ((1.,1.),(near,screens[0]),(.28,screens[1]),(.15,screens[2]))


def saved_props(entries):
    prop_recipes()
    # The import keeps the source uncompressed (21 MB); BC7 is a quarter of that and looks the same.
    stone = import_texture(WELL_STONE, 'T_OpenWell_Stone')
    stone.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_BC7)
    save(stone)
    materials = {}
    for entry in entries:
        family, role = entry['family'], entry['role']
        if family not in PROP_WEATHER: continue
        parts = json.loads((SOURCE/entry['file']).read_text(encoding='ascii'))['parts']
        for part, data in parts.items():
            key = family+'_'+finish(part)
            if key not in materials: materials[key] = prop_material(family, finish(part))
            mesh(data, materials[key], PROPS+'SM_'+role.replace('-','_')+'_'+part, prop_levels(role, part),
                 preserve_surfaces=True)


def saved_surrounds(sill):
    data = require(BASE+'Town/DA_Surrounds')
    entries = list(data.get_editor_property('parts'))
    material = require(BASE+'Town/M_Surround')
    for owner, geometry in town_geometry(town_source()):
        if owner['name'] not in ('repeated_north','repeated_south'): continue
        indices = geometry['triangles']
        keep = [i for start in range(0,len(indices),3)
                if not .25 < geometry['colors'][indices[start]][3] < .75
                for i in indices[start:start+3]]
        frame = {key:[geometry[key][i] for i in keep] for key in ('vertices','colors','uvs')}
        frame['triangles'] = list(range(len(keep)))
        saved = mesh(frame,material,BASE+'Town/SM_Surround_'+owner['name'])
        matches = [i for i,p in enumerate(entries) if all(abs(getattr(p.get_editor_property('center'),a)-v)<5
                   for a,v in zip(('x','y','z'),owner['center']))]
        if len(matches) != 1: raise RuntimeError('Missing cottage surround binding')
        part = entries[matches[0]]; part.set_editor_property('mesh', saved)
        additions = [m for m in part.get_editor_property('additions') if m != sill]
        part.set_editor_property('additions', additions + [sill])
        entries[matches[0]] = part
    data.set_editor_property('parts', entries); save(data)
    # The existing accepted exterior becomes a reusable exact-identity prefab.
    # Its complete surrounds travel with the new sill, never an isolated stone.
    grocer = next(p for p in entries if abs(p.get_editor_property('center').x-3252683.709)<5
                  and abs(p.get_editor_property('center').y+3459802.149)<5)
    path = BASE+'Grocer/DA_Cottage'
    prefab = unreal.load_asset(path)
    if not prefab:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class', unreal.AcHoltburgSurrounds)
        prefab = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'DA_Cottage', BASE+'Grocer', unreal.AcHoltburgSurrounds, factory)
    prefab.set_editor_property('parts',[grocer]); save(prefab)


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing cottage assets')
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.cottage-props.v1' or manifest['spdx_license'] != 'MIT':
        raise RuntimeError('Unsupported cottage payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Promotion hash mismatch: '+name)
    materials = cottage_materials()
    parts = json.loads((SOURCE/'cottage.json').read_text(encoding='ascii'))['parts']
    meshes = {}
    for role, geometry in parts.items():
        material = materials[role.split('_')[-1] if '_' in role else 'sill' if role=='sill' else 'trim']
        meshes[role] = mesh(geometry, material, ROOT+'SM_'+role)
    saved_surrounds(meshes['sill'])
    saved_props(manifest['assets'])
    print('COTTAGE_PROPS_PROMOTED saved native assets; no private runtime dependency')


if __name__ == '__main__': build()
