"""Rebuild saved tent, windmill and hilltop assets from public authored inputs."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cragstone_structure_materials import finish, hilltop
from import_cottage_props import promote
from import_tower_house import create_mesh
from manifest_io import write_json_atomic
import measured_lod_switches
import material_weather_intent as intent
from material_weather_intent import exempt
import authored_roof_weather as weather

SOURCE = Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/WorldArt/CragstoneStructures'
ROOT = '/Game/Mattekar/Rendition/WorldArt/CragstoneStructures/'
# Weather intent (#2770): interior owners stay dry. The hilltop's native stone and the millstone are
# slot swaps on outdoor shells, so they carry the gated exterior stage their presentation owner binds.
# The hilltop lining and the windmill's interior timbers are also worn by placements that stand
# outdoors, so they compose the gated stage too, which stays dry under a roof (#4596).
HILLTOP_EXTERIOR = {1: weather.STONE}
INTERIOR_EXTERIOR = {('Windmill', role): weather.OAK for role in (1, 2, 7, 9)}
SWAPPED = {'response': weather.STONE}


def payload(family):
    directory = SOURCE/family
    manifest = json.loads((directory/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.cragstone-structures.v1' or manifest['spdx_license'] != 'MIT' or manifest['family'] != family:
        raise ValueError('Invalid structure payload identity/license: '+family)
    for name, digest in manifest['files'].items():
        path = (directory/name).resolve()
        if not path.is_relative_to(directory.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Structure payload mismatch: '+str(path))
    return json.loads((directory/'geometry.mesh.json').read_text(encoding='ascii'))['parts']


def save_mesh(family, name, data, material, projected_repeat_centimeters=0):
    path = ROOT+family+'/SM_'+name
    mesh = create_mesh(data['geometry'], material, path, projected_repeat_centimeters)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
    if editor.set_lods(mesh, options) < 0:
        raise RuntimeError('Failed to initialize '+path)
    for level, geometry in enumerate(data['lods'], 1):
        scratch_path = ROOT+'SM_ImportLOD'
        scratch = create_mesh(geometry, material, scratch_path, projected_repeat_centimeters)
        if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
            raise RuntimeError('Failed to import authored LOD '+str(level))
        if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
            raise RuntimeError('Failed to remove import scratch mesh')
    screens = [1,.48,.20,.08] if family in ('Hilltop', 'Shelter', 'Courtyard', 'PortalPillars', 'PillarVariants', 'Tapered', 'RuinAssemblies', 'Guardian', 'FloatingDisc', 'FloatingBridges', 'FloatingPosts', 'LowShrine', 'LowShrineInterior', 'Spire', 'Fort', 'FracturedFort') else [1,.42,.15]
    if family in ('Tower', 'FloatingTower', 'LeaningTower', 'Coastal', 'SteppedFortress', 'CrownedShrine', 'Lighthouse', 'FloatingLighthouse', 'SummitTower', 'TornTower', 'AscendingTowers', 'InlandFortress', 'CourtyardPaving'):
        screens = [1,.65,.25,.09]
    # A part cut out of a larger one keeps that part's swap distances through its own sizes.
    if not editor.set_lod_screen_sizes(mesh, data.get('screens', screens)[:mesh.get_num_lods()]):
        raise RuntimeError('Failed to set LOD screens for '+path)
    for level in range(mesh.get_num_lods()):
        settings = editor.get_lod_build_settings(mesh, level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        editor.set_lod_build_settings(mesh, level, settings)
    # Cloth shader displacement must remain in the culling/shadow bounds at every LOD.
    if (family == 'Tent' and data['role'] == 1) or (family == 'Windmill' and data['role'] == 3):
        mesh.set_editor_property('positive_bounds_extension', unreal.Vector(30,30,30))
        mesh.set_editor_property('negative_bounds_extension', unreal.Vector(30,30,30))
    # The family's sizes are the nearest a level may leave at; a part whose levels differ more leaves later (#9871).
    measured_lod_switches.fit(mesh)
    if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
        raise RuntimeError('Failed to save '+path)
    return mesh


def swapped_material(family):
    """The hilltop's native stone or the millstone: a slot swap carrying the gated exterior stage."""
    candidate = hilltop(SOURCE/family, 2) if family == 'Hilltop' else finish(SOURCE/family, family, 8)
    weather.compose_exterior(candidate, SWAPPED)
    if family == 'Windmill':
        # The millstone turns on the windmill's rig; without the flag a packaged game draws the checkerboard (#9367).
        candidate.set_editor_property('used_with_skeletal_mesh', True)
    unreal.MaterialEditingLibrary.recompile_material(candidate)
    return promote(candidate, ROOT+family+('/M_2' if family == 'Hilltop' else '/M_Millstone'))


def build_swapped_materials():
    """Rebuild only the slot-swap finishes; the families' meshes are untouched."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding Cragstone materials')
    return [swapped_material(family) for family in ('Hilltop', 'Windmill')]


def build(families=('Tent','Windmill','Hilltop')):
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing architecture')
    unreal.load_module('StaticMeshEditor')
    report = dict(meshes={}, materials={})
    for family in families:
        parts = payload(family)
        materials = {}
        if family == 'Hilltop':
            for kind in range(3):
                name = 'M_'+str(kind)
                if kind == 2:
                    materials[name] = swapped_material(family)
                    continue
                candidate = hilltop(SOURCE/family, kind)
                if kind in HILLTOP_EXTERIOR:
                    intent.exterior(candidate, HILLTOP_EXTERIOR[kind])
                materials[name] = promote(candidate, ROOT+family+'/'+name)
        for name, data in parts.items():
            exterior = data['owner'] in ('exterior','rotor','axle')
            material_name = ('M_'+str(0 if exterior else 1) if family == 'Hilltop' else
                             'M_'+str(data['role'])+('_Exterior' if exterior else '_Interior'))
            if material_name not in materials:
                candidate = finish(SOURCE/family, family, data['role'], exterior)
                if (family, data['role']) in INTERIOR_EXTERIOR and not exterior:
                    intent.exterior(candidate, INTERIOR_EXTERIOR[(family, data['role'])])
                elif not exterior:
                    exempt(candidate, 'interior')
                materials[material_name] = promote(candidate, ROOT+family+'/'+material_name)
            mesh = save_mesh(family, name, data, materials[material_name])
            report['meshes'][mesh.get_path_name()] = dict(
                triangles=[mesh.get_num_triangles(i) for i in range(mesh.get_num_lods())],
                sections=[mesh.get_num_sections(i) for i in range(mesh.get_num_lods())])
        if family == 'Windmill':
            materials['M_Millstone'] = swapped_material(family)
        for mat in materials.values():
            errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(mat)
            if errors:
                raise RuntimeError(mat.get_path_name()+': '+str(errors))
            report['materials'][mat.get_path_name()] = str(unreal.MaterialEditingLibrary.get_statistics(mat))
        print('CRAGSTONE_FAMILY_SAVED', family)
    destination = Path(unreal.Paths.project_saved_dir())/'CragstoneStructuresImportReport.json'
    write_json_atomic(destination, report, indent=2, encoding='ascii', trailing_newline=True)
    print('CRAGSTONE_STRUCTURES_SAVED', destination)


if __name__ == '__main__':
    build(tuple(sys.argv[1:]) or ('Tent','Windmill','Hilltop'))
