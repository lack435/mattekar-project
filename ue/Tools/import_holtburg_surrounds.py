"""Import the approved town surrounds as ten saved, source-owned mesh batches."""
from pathlib import Path
import sys
import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from holtburg_town_source import validate
from holtburg_town_geometry import build as geometry
from preview_holtburg_surrounds import material
from import_cottage_props import mesh as saved_mesh, sill_material
import authored_roof_weather as weather

ROOT = '/Game/Mattekar/Rendition/Holtburg/Town'


def surround_material(source):
    """The town frames' finish (#2770): it clads exteriors and binds to the native shell's weather."""
    candidate = weather.compose_exterior(material(source / 'surrounds.py'), {'response': weather.OAK})
    unreal.MaterialEditingLibrary.recompile_material(candidate)
    saved = unreal.AcHoltburgPreviewLibrary.promote_holtburg_material(candidate, ROOT+'/M_Surround')
    if not saved or not unreal.EditorAssetLibrary.save_loaded_asset(saved):
        raise RuntimeError('Surround material save failed')
    return saved


def build_material():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the surround material')
    return surround_material(validate())


def build_hall_frame():
    """Rebuild both barn entrances without changing other town assets."""
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before rebuilding the barn frame')
    data = next(data for owner, data in geometry(validate()) if owner['name'] == 'hall')
    path = ROOT+'/SM_Surround_hall'
    existing = unreal.load_asset(path)
    if not existing or not existing.get_material(0):
        raise RuntimeError('Import town surrounds before rebuilding the barn frame')
    return saved_mesh(data, existing.get_material(0), path,
                      levels=((1.0,1.0),(.5,.2),(.2,.07)))


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing saved surrounds')
    source = validate()
    rows = geometry(source)
    stone_rows = {owner['name']: data for owner, data in geometry(source, sills=True)
                  if data['triangles']}
    if sum(len(data['triangles'])//3 for _,data in rows) > 25000:
        raise ValueError('Town surrounds exceed the 25000 triangle budget')
    if sum(len(data['triangles'])//3 for data in stone_rows.values()) > 20000:
        raise ValueError('Town sills exceed the 20000 triangle budget')
    stone_material = unreal.load_asset('/Game/Mattekar/Rendition/Holtburg/Grocer/Interior/M_sill')
    if not stone_material:
        stone_material = sill_material()
    saved = surround_material(source)
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    parts = []
    for owner,data in rows:
        name = 'SM_Surround_'+owner['name']
        mesh = unreal.AcHoltburgPreviewLibrary.create_grass_mesh(
            [unreal.Vector(*p) for p in data['vertices']], data['triangles'],
            [unreal.LinearColor(*c) for c in data['colors']],
            [unreal.Vector2D(*uv) for uv in data['uvs']], saved, ROOT+'/'+name, vertex_color_encoding=unreal.AcPreviewVertexColorEncoding.LEGACY_SRGB)
        if not mesh:
            raise RuntimeError('Surround mesh creation failed: '+name)
        options = unreal.StaticMeshReductionOptions()
        options.auto_compute_lod_screen_size = False
        settings = []
        for fraction,screen in ((1.0,1.0),(.5,.2),(.2,.07)):
            setting = unreal.StaticMeshReductionSettings()
            setting.percent_triangles = fraction
            setting.screen_size = screen
            settings.append(setting)
        options.reduction_settings = settings
        if editor.set_lods(mesh,options) < 0 or mesh.get_num_lods() != 3:
            raise RuntimeError('Surround LOD generation failed: '+name)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Surround mesh save failed: '+name)
        part = unreal.AcHoltburgSurround()
        part.set_editor_property('center',unreal.Vector(*owner['center']))
        part.set_editor_property('mesh',mesh)
        parts.append(part)
    asset = unreal.load_asset(ROOT+'/DA_Surrounds') if unreal.EditorAssetLibrary.does_asset_exist(ROOT+'/DA_Surrounds') else None
    if not asset:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class',unreal.AcHoltburgSurrounds)
        asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset('DA_Surrounds',ROOT,unreal.AcHoltburgSurrounds,factory)
    # Other importers own per-building dressing; rebuilding frames must retain it.
    existing = list(asset.get_editor_property('parts'))
    for (owner, _), part in zip(rows, parts):
        center = part.get_editor_property('center')
        for old in existing:
            previous = old.get_editor_property('center')
            if all(abs(getattr(center, axis) - getattr(previous, axis)) < 5
                   for axis in ('x', 'y', 'z')):
                for field in ('surfaces', 'additions'):
                    part.set_editor_property(field, old.get_editor_property(field))
                break
        # Replace this importer's stone batch without duplicating it on reimport.
        # Cottage sills and all other building dressing keep their own owners.
        additions = [mesh for mesh in part.get_editor_property('additions')
                     if mesh and not mesh.get_name().startswith('SM_WindowSills_')]
        if owner['name'] in stone_rows:
            data = stone_rows[owner['name']]
            path = ROOT+'/SM_WindowSills_'+owner['name']
            additions.append(saved_mesh(data, stone_material, path))
        part.set_editor_property('additions', additions)
    asset.set_editor_property('parts',parts)
    if not unreal.EditorAssetLibrary.save_loaded_asset(asset):
        raise RuntimeError('Surround data save failed')
    print('TOWN_SURROUNDS_SAVED',len(parts),sum(len(d['triangles'])//3 for _,d in rows),
          'frame triangles;',sum(len(d['triangles'])//3 for d in stone_rows.values()),'sill triangles')


if __name__ == '__main__':
    build()
