"""Save the accepted Arcanum identity replacements with bounded runtime LODs.

Run outside PIE. Inputs, shaders and texture dependencies are public product
assets; the private authoring repository is never an import/build dependency.
"""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import preview_arcanum_buildings as buildings
import preview_arcanum_bonsai as bonsai
import preview_arcanum_fireplace as fireplace
import preview_pewter_plate as plate
from import_cottage_props import mesh, promote, require, save
from preview_holtburg_tavern_patch import material
from manifest_io import write_json_atomic
import authored_roof_weather as weather
from material_weather_intent import exempt, exterior
import section_preserving_lods

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/Arcanum'
BASE = '/Game/Mattekar/Rendition/Holtburg/'
ROOT = BASE+'Arcanum/'
PROPS = BASE+'Fixtures/Props/'
EXTERIOR_REFIT = (
    ('0100228B', 'slate'), ('0100228B', 'oak'), ('0100228B', 'footing'), ('0100228B', 'mortar'),
    ('01002383', 'brick'), ('01002383', 'oak'), ('01002383', 'stone'),
)
# Weather intent (#2770). The exterior bundle's parts bind to the native shell's weather and its slot
# swaps bind through their presentation owner, so these get wet outdoors and stay dry in the rooms
# that reuse them. The door and window joinery and the ceiling are room-only; the mask hides the
# native roof under the authored slate.
WEATHER = {'teal': {'response': weather.STONE}, 'timber': {'response': weather.OAK},
           'courtyard': {'response': weather.STONE}, 'brick': {'response': weather.STONE},
           'plaster_slope': {'response': weather.PLASTER}, 'glass': {'response': weather.IRON},
           'straw': {'response': weather.ACCEPTED_RESPONSE, 'walls': False},
           'foliage': {'response': weather.PLASTER, 'walls': False}}
DRY = {'ceiling': 'interior', 'window_joinery': 'interior', 'door_x': 'interior', 'door_y': 'interior',
       'mask': 'hidden'}
# A placed bonsai or swamp hearth can stand outdoors, so its opaque parts compose the gated exterior
# stage, which stays dry under a roof (#4596); the burning char and embers take no weather. Furnishings
# not listed (the pewter plate) keep their room tag.
PROP_EXTERIOR = {'bonsai_bark': weather.OAK, 'bonsai_ceramic': weather.STONE,
                 'bonsai_soil': weather.PLASTER, 'bonsai_moss': weather.PLASTER,
                 'bonsai_leaf': weather.PLASTER, 'swamp_fireplace_mortar': weather.PLASTER,
                 'swamp_fireplace_hearth': weather.STONE, 'swamp_fireplace_stone': weather.STONE,
                 'swamp_fireplace_hood': weather.STONE, 'swamp_fireplace_soot': weather.STONE,
                 'swamp_fireplace_ash': weather.PLASTER, 'swamp_fireplace_moss': weather.PLASTER}
PROP_DRY = {'swamp_fireplace_char': 'emissive', 'swamp_fireplace_ember': 'emissive'}


def intent(name, candidate):
    if name in WEATHER:
        weather.compose_exterior(candidate, WEATHER[name])
        unreal.MaterialEditingLibrary.recompile_material(candidate)
    else:
        exempt(candidate, DRY[name])
    return candidate


def prop_intent(key, candidate):
    if key in PROP_EXTERIOR:
        return exterior(candidate, PROP_EXTERIOR[key])
    return exempt(candidate, PROP_DRY.get(key, 'interior'))


def dais_material():
    """The stone dais finish (#2770): its authored-prop owner binds it to the source object's weather,
    so an indoor dais stays dry. Rebuilds alone from the saved stone maps."""
    maps = {'stone': {c: require(BASE+'Tavern/T_Stone_'+c) for c in ('base', 'normal', 'orm')}}
    return promote(material(maps, SOURCE/'dais_stone.hlsl', 0, exterior_weather={'response': weather.STONE, 'allow_snow': True}),
                   PROPS+'M_stone_dais_stone')


def validate_source():
    manifest = json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.arcanum.v1' or manifest['spdx_license'] != 'MIT':
        raise RuntimeError('Unsupported Arcanum payload')
    for name, digest in manifest['files'].items():
        path = (SOURCE/name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Arcanum promotion hash mismatch: '+name)
    return manifest


def finishes():
    textures = {name: {'base': require(BASE+'Tavern/T_'+asset+'_base')}
                for name, asset in (('floor', 'Board_floor'), ('stone', 'Plaster'))}
    textures['rock'] = {'base': require(PROPS+'T_OpenWell_Stone')}
    textures['reed'] = {'base': require(BASE+'Grocer/T_Thatch_base')}
    result = {}
    for name, kind in (('teal', 0), ('timber', 2), ('courtyard', 6), ('brick', 8)):
        result[name] = promote(material(textures, SOURCE/'finishes.hlsl', kind, model_space=True,
                                        exterior_weather=WEATHER[name]), ROOT+'M_'+name)
    mask = unreal.new_object(unreal.Material)
    buildings.mask_native_roof(mask)
    result['mask'] = promote(intent('mask', mask), ROOT+'M_mask')
    for name, candidate in (
        ('plaster_slope', buildings.plaster_material(SOURCE)),
        ('ceiling', buildings.ceiling_material(SOURCE)),
        ('window_joinery', buildings.window_joinery_material(SOURCE)),
        ('door_x', buildings.door_joinery_material(SOURCE, 1)),
        ('door_y', buildings.door_joinery_material(SOURCE, 2)),
        ('glass', buildings.window_material(SOURCE)),
        ('straw', buildings.entrance_roof_materials(SOURCE)[12]),
        ('foliage', buildings.roof_greenery_material(SOURCE)),
    ):
        result[name] = promote(intent(name, candidate), ROOT+'M_'+name)
    # A copy of the accepted tavern exterior plaster, its weather stage included.
    result['plaster'] = save(promote(require(BASE+'Tavern/M_ExteriorPlaster'), ROOT+'M_plaster'))
    for role in ('oak', 'stone', 'slate', 'footing', 'mortar'):
        result[role] = require(BASE+'Town/TowerHouse/M_'+role)
    return result


def lods(owner, role):
    if owner == '01002383':
        first = {'straw': .70, 'foliage': .50, 'brick': .55, 'oak': .75}.get(role, 1.)
        return ((first, 1.), (.48, .48), (.19, .22), (.075, .085))
    if owner == '0100228B':
        first = .40 if role == 'slate' else .75 if role == 'footing' else 1.
        return ((first, 1.), (.52, .48), (.23, .22), (.10, .085))
    if owner == 'bonsai':
        return ((.50, 1.), (.55, .14), (.25, .05), (.12, .02))
    first = .38 if owner == 'pewter_plate' else 1.
    return ((first, 1.), (.55, .28), (.25, .10), (.12, .035))


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing Arcanum assets')
    manifest = validate_source()
    materials = finishes()
    report = dict(meshes={}, materials={})
    for entry in manifest['assets']:
        owner, role = entry['owner'], entry['role']
        architecture = owner.startswith('0')
        root = ROOT if architecture else PROPS
        if architecture or owner.endswith('_stair'):
            mat = materials[role]
        else:
            key = owner+'_'+role
            if key not in materials and owner == 'stone_dais':
                materials[key] = dais_material()
            elif key not in materials:
                # The Arcanum's furnishings (#2770, #4596): PROP_EXTERIOR and PROP_DRY.
                if owner == 'swamp_fireplace': candidate = fireplace.damp_material(role)
                elif owner == 'bonsai': candidate = bonsai.material(role)
                elif owner == 'pewter_plate': candidate = plate.material(role.replace('_', '-', 1))
                else: raise RuntimeError('Unsupported owner: '+owner)
                materials[key] = promote(prop_intent(key, candidate), PROPS+'M_'+key)
            mat = materials[key]
        data = json.loads((SOURCE/entry['file']).read_text(encoding='ascii'))
        guard_surfaces = owner in ('0100228B', '01002383', 'bonsai')
        asset = mesh(data, mat, root+'SM_'+owner+'_'+role, lods(owner, role), preserve_surfaces=guard_surfaces)
        report['meshes'][asset.get_path_name()] = dict(
            triangles=[asset.get_num_triangles(i) for i in range(asset.get_num_lods())],
            sections=[asset.get_num_sections(i) for i in range(asset.get_num_lods())])
    for mat in set(materials.values()):
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors: raise RuntimeError(mat.get_path_name()+': '+str(errors))
        report['materials'][mat.get_path_name()] = str(unreal.MaterialEditingLibrary.get_statistics(mat))
    output = Path(unreal.Paths.project_saved_dir())/'ArcanumImportReport.json'
    write_json_atomic(output, report, indent=2, encoding='ascii', trailing_newline=True)
    print('ARCANUM_PROMOTED', len(report['meshes']), 'saved meshes;', output)


def refit_exterior_lods(targets=EXTERIOR_REFIT):
    """Refit saved Arcanum exterior LODs with the surface guard, keeping LOD0 intact."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before Arcanum LOD refit')
    report = {}
    for owner, role in targets:
        path = ROOT + 'SM_' + owner + '_' + role
        asset = require(path)
        before = [asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
        section_preserving_lods.refit(asset, lods(owner, role), preserve_surfaces=True)
        section_preserving_lods.save_refit(asset)
        after = [asset.get_num_triangles(i) for i in range(asset.get_num_lods())]
        report[owner + '_' + role] = dict(before=before, after=after)
        print('ARCANUM_REFIT', owner + '_' + role, before, '->', after)
    return report


def hearth():
    """Rebuild only the coal hearth's stone finishes (#3615); its saved meshes keep their bindings."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing Arcanum assets')
    for role in ('stone', 'hood', 'hearth', 'moss', 'mortar'):
        key = 'swamp_fireplace_'+role
        mat = promote(prop_intent(key, fireplace.damp_material(role)), PROPS+'M_'+key)
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
        if errors: raise RuntimeError(mat.get_path_name()+': '+str(errors))
        print('ARCANUM_HEARTH', mat.get_path_name(), unreal.MaterialEditingLibrary.get_statistics(mat))


if __name__ == '__main__': hearth() if sys.argv[1:] == ['hearth'] else build()
