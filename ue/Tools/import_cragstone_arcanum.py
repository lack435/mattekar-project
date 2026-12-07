"""Save the accepted shared Arcanum shop, using only public product inputs."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_cottage_props import promote, require
from import_tower_house import create_mesh
from preview_arcanum_buildings import window_material
from preview_holtburg_tavern_patch import material
from manifest_io import write_json_atomic
import authored_roof_weather as weather
from material_weather_intent import exempt

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/CragstoneArcanum'
BASE = '/Game/Mattekar/Rendition/Holtburg/'
ROOT = BASE + 'Arcanum/'


def save_mesh(data, finish, path):
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    saved = create_mesh(data, finish, path)
    options = unreal.StaticMeshReductionOptions()
    options.auto_compute_lod_screen_size = False
    options.reduction_settings = [unreal.StaticMeshReductionSettings(percent_triangles=1, screen_size=1)]
    if editor.set_lods(saved, options) < 0:
        raise RuntimeError('Failed to initialize ' + path)
    for level, geometry in enumerate(data['lods'], 1):
        scratch_path = ROOT + 'SM_CragstoneImportLOD'
        scratch = create_mesh(geometry, finish, scratch_path)
        if editor.set_lod_from_static_mesh(saved, level, scratch, 0, True) != level:
            raise RuntimeError('Failed to import authored LOD ' + str(level))
        if not unreal.EditorAssetLibrary.delete_asset(scratch_path):
            raise RuntimeError('Failed to remove temporary LOD mesh ' + scratch_path)
    if not editor.set_lod_screen_sizes(saved, [1,.48,.22,.085]):
        raise RuntimeError('Failed to set screen sizes for ' + path)
    for level in range(4):
        settings = editor.get_lod_build_settings(saved, level)
        settings.use_full_precision_u_vs = True
        settings.use_mikk_t_space = False
        editor.set_lod_build_settings(saved, level, settings)
    if not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Failed to save ' + path)
    return saved


def build_materials():
    """The shop's floor and window glass from saved maps (#2770): the floor is a room's; the glass
    takes its building's weather outdoors and stays dry in the rooms."""
    maps = {channel: require(BASE + 'Tavern/T_Board_floor_' + channel)
            for channel in ('base', 'normal', 'orm')}
    floor = promote(exempt(material({'floor': maps}, SOURCE / 'floor.hlsl', 0, model_space=True), 'interior'),
                    ROOT + 'M_CragstoneFloor')
    glass = window_material(SOURCE)
    weather.compose_exterior(glass, {'response': weather.IRON})
    unreal.MaterialEditingLibrary.recompile_material(glass)
    return floor, promote(glass, ROOT + 'M_CragstoneGlass')


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the Arcanum shop')
    provenance = json.loads((SOURCE / 'provenance.json').read_text(encoding='ascii'))
    if provenance['schema'] != 'mattekar.cragstone-arcanum.v1' or provenance['spdx_license'] != 'MIT':
        raise RuntimeError('Unsupported Arcanum shop payload')
    for name, digest in provenance['files'].items():
        path = (SOURCE / name).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError('Arcanum shop payload hash mismatch: ' + name)
    unreal.load_module('StaticMeshEditor')
    floor, glass = build_materials()
    finishes = {role: require(BASE + 'Town/TowerHouse/M_' + role) for role in ('oak', 'slate', 'footing')}
    report = dict(meshes={}, materials={})
    payload = json.loads((SOURCE / 'architecture.json').read_text(encoding='ascii'))
    expected = {'0100222F_oak', '0100222F_slate', '0100222F_footing', '04C60000_oak', '04C60003_oak'}
    if set(payload['parts']) != expected:
        raise RuntimeError('Incomplete Arcanum shop owner/finish bundle')
    for name, data in payload['parts'].items():
        role = name.split('_', 1)[1]
        # Authored LODs retain every member, tile and continuous roof underlay.
        saved = save_mesh(data, finishes[role], ROOT + 'SM_' + name)
        report['meshes'][saved.get_path_name()] = dict(
            triangles=[saved.get_num_triangles(i) for i in range(saved.get_num_lods())],
            sections=[saved.get_num_sections(i) for i in range(saved.get_num_lods())])
    for finish in [floor, glass, *finishes.values(), require(BASE + 'Town/Remaster/M_Planks'), require(ROOT + 'M_glass')]:
        errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(finish)
        if errors:
            raise RuntimeError(finish.get_path_name() + ': ' + str(errors))
        report['materials'][finish.get_path_name()] = str(unreal.MaterialEditingLibrary.get_statistics(finish))
    output = Path(unreal.Paths.project_saved_dir()) / 'CragstoneArcanumImportReport.json'
    write_json_atomic(output, report, indent=2, encoding='ascii', trailing_newline=True)
    print('CRAGSTONE_ARCANUM_SAVED', output)


if __name__ == '__main__':
    build()
