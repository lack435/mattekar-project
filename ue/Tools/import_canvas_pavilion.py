"""Import the complete independently authored pavilion and vendor-prop kit."""
import hashlib
import importlib
import json
import math
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_shared_town_art import save_material
from import_trader_shack import create_mesh
import canvas_pavilion_material
from holtburg_texture_settings import configure as configure_texture
import authored_roof_weather as weather

SOURCE = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/CanvasPavilion'
ROOT = '/Game/Mattekar/Rendition/Holtburg/Town/CanvasPavilion/'
PROPS = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'
SHELLS = ('exterior', 'entry', 'interior')
WARES = ('flask', 'jar', 'bottle', 'mortar', 'pot', 'pan', 'bow', 'arrow', 'arrowheads',
         'pole', 'lantern', 'basket', 'log')


def validate_source():
    manifest = json.loads((SOURCE / 'payload.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.canvas-pavilion.payload.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid pavilion payload identity/license')
    if set(manifest['files']) != {'canvas-pavilion.mesh.json', 'pavilion.hlsl', 'pavilion-wind.hlsl', 'linen-base.png'}:
        raise ValueError('Incomplete pavilion payload')
    for name, digest in manifest['files'].items():
        if hashlib.sha256((SOURCE / name).read_bytes()).hexdigest() != digest:
            raise ValueError('Pavilion payload mismatch: ' + name)
    data = json.loads((SOURCE / 'canvas-pavilion.mesh.json').read_text(encoding='ascii'))
    names = [part['name'] for part in data['meshes']]
    if data['schema'] != 'mattekar.canvas-pavilion.v1' or set(names) != {*SHELLS, *('pavilion_' + n for n in WARES)} or len(names) != 16:
        raise ValueError('Incomplete pavilion geometry')
    for part in data['meshes']:
        if len(part['lods']) != 2:
            raise ValueError('Three authored LODs required')
        previous = 90001
        for mesh in (part, *part['lods']):
            count, indices = len(mesh['vertices']), mesh['triangles']
            if not 0 < count < 20000 or not indices or len(indices) % 3 or len(indices) >= previous:
                raise ValueError('Invalid pavilion LOD budget: ' + part['name'])
            previous = len(indices)
            if any(type(i) != int or not 0 <= i < count for i in indices):
                raise ValueError('Invalid pavilion triangle index')
            for channel, width in (('vertices', 3), ('colors', 4), ('uvs', 2)):
                if len(mesh[channel]) != count or any(len(row) != width or any(not math.isfinite(v) for v in row) for row in mesh[channel]):
                    raise ValueError('Invalid pavilion vertex channel')
    return data


def build_materials():
    """The canvas and the flask's alembic from the saved linen (#2770). The canvas clads the outdoor
    shell, whose owner binds it to the native shell's weather, and the indoor shells and wares, which
    stay dry; the alembic is translucent."""
    importlib.reload(canvas_pavilion_material)
    candidate = canvas_pavilion_material.material(SOURCE / 'pavilion.hlsl')
    weather.compose_exterior(candidate, {'response': weather.PLASTER})
    errors = unreal.AcHoltburgPreviewLibrary.verify_material_shader_maps(candidate)
    if errors:
        raise RuntimeError('Pavilion finish: ' + '; '.join(errors))
    finish = save_material(candidate, ROOT + 'M_Pavilion', two_sided=True)
    alembic = save_material(canvas_pavilion_material.alembic_material(SOURCE / 'pavilion.hlsl'),
                            ROOT + 'M_PavilionAlembic', two_sided=True)
    return finish, alembic


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved pavilion assets')
    data = validate_source()
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(SOURCE / 'linen-base.png'), destination_path=ROOT.rstrip('/'),
                           destination_name='T_LinenBase', automated=True, replace_existing=True,
                           save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT + 'T_LinenBase')
    if not texture:
        raise RuntimeError('Cannot import authored linen')
    configure_texture(texture, True)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture):
        raise RuntimeError('Cannot save authored linen')
    finish, alembic = build_materials()
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    for part in data['meshes']:
        name = part['name']
        path = ROOT + 'SM_' + name if name in SHELLS else PROPS + 'SM_' + name + '_body'
        part_finish = alembic if name == 'pavilion_flask' else finish
        mesh = create_mesh(part, part_finish, path)
        # The approved gain has a 40 cm cap before per-panel masks and weather.
        extension = 40 if name in ('exterior', 'interior') else 0
        mesh.set_editor_property('positive_bounds_extension', unreal.Vector(extension, extension, extension))
        mesh.set_editor_property('negative_bounds_extension', unreal.Vector(extension, extension, extension))
        mesh.set_editor_property('generate_mesh_distance_field', name in SHELLS)
        for level, geometry in enumerate(part['lods'], 1):
            scratch_path = ROOT + 'SM_ImportLOD'
            scratch = create_mesh(geometry, part_finish, scratch_path)
            if editor.set_lod_from_static_mesh(mesh, level, scratch, 0, True) != level:
                raise RuntimeError('Cannot install pavilion LOD')
            unreal.EditorAssetLibrary.delete_asset(scratch_path)
        if mesh.get_num_lods() != 3 or not editor.set_lod_screen_sizes(mesh, [1, .3, .10] if name in SHELLS else [1, .12, .025]):
            raise RuntimeError('Cannot configure pavilion LODs')
        for level in range(3):
            settings = editor.get_lod_build_settings(mesh, level)
            settings.use_full_precision_u_vs = True
            settings.use_mikk_t_space = False
            editor.set_lod_build_settings(mesh, level, settings)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save ' + path)
        print('PAVILION_SAVED', name, [mesh.get_num_triangles(i) for i in range(3)])
    print('PAVILION_IMPORT_COMPLETE')


if __name__ == '__main__':
    build()
