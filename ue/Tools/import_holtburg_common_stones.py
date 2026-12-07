"""Save the accepted source-fitted common stones using the promoted original mesh."""
import math
from pathlib import Path
import sys
import unreal

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from tools.biome import production_v1 as production, town_wear_v2
from tools.biome.holtburg_common_stones import build_rows


def build():
    content = ROOT / 'ue/Content/AcAssets'
    source = production.read_source(content / 'biome_production_source_v1.acbs')
    control = production.read_terrain_control(content / 'terrain_control.bin')
    scenery = production.read_scenery_footprints(content / 'biome_scenery_footprints_v1.acbf', required_targets=(0xA9B4,))
    if 0xA9B4 in scenery.failed_words:
        raise RuntimeError('Common source clearance unavailable')
    mask = scenery.fine_masks[128][0xA9B4]
    wear = town_wear_v2.read(ROOT / 'ue/Content/Mattekar/Rendition/BiomeTownWear/acbw_0000_255.acbw')
    mesh = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/SM_ForestMossRock')
    if not mesh:
        raise RuntimeError('Promoted moss stone mesh unavailable')
    bounds = mesh.get_bounding_box()
    radius = math.hypot(max(abs(bounds.min.x), abs(bounds.max.x)), max(abs(bounds.min.y), abs(bounds.max.y)))
    rows = build_rows(source, control, mask, wear, radius, bounds.max.z - bounds.min.z, bounds.min.z)
    root = '/Game/Mattekar/Rendition/Holtburg/Fixtures'
    layout = unreal.load_asset(root + '/DA_CommonStones')
    if not layout:
        factory = unreal.DataAssetFactory()
        factory.set_editor_property('data_asset_class', unreal.AcHoltburgStoneLayout)
        layout = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
            'DA_CommonStones', root, unreal.AcHoltburgStoneLayout, factory)
    layout.set_editor_property('instances', [unreal.Transform(location=unreal.Vector(*p),
        rotation=unreal.Rotator(yaw=yaw), scale=unreal.Vector(*scale)) for p, yaw, scale in rows])
    if not rows or not unreal.EditorAssetLibrary.save_loaded_asset(layout):
        raise RuntimeError('Common stone layout save failed')
    print('HOLT_COMMON_STONES_IMPORT saved', len(rows), 'source-fitted stones')
    build_contact(source, control)


def build_contact(source, control):
    from tools.biome.holtburg_edge_planting import layout as contact_layout
    rows = contact_layout(source, control)
    root = '/Game/Mattekar/Rendition/Holtburg/Fixtures'
    for kind, mesh_path in (('Tufts', 'SM_HoltburgFineGrass'), ('Stones', 'SM_ForestMossRock')):
        mesh = unreal.load_asset('/Game/Mattekar/Rendition/Biome/P2/' + mesh_path)
        if not mesh:
            raise RuntimeError('Contact mesh unavailable: ' + mesh_path)
        bounds = mesh.get_bounding_box()
        width = max(bounds.max.x-bounds.min.x, bounds.max.y-bounds.min.y, 1)
        height = max(bounds.max.z-bounds.min.z, 1)
        transforms = []
        for i, row in enumerate(rows):
            stone = kind == 'Stones'
            if (i % 3 == 0) != stone:
                continue
            radius, tall = ((7+i%5, 4+i%3) if stone else (20+i%13, 14+i%10))
            xy, zs = radius*2/width, tall/height
            x, y, z = row['position']
            transforms.append(unreal.Transform(location=unreal.Vector(
                x-0xA9*19200, y+0xB4*19200, z-bounds.min.z*zs),
                rotation=unreal.Rotator(yaw=row['yaw']), scale=unreal.Vector(xy,xy,zs)))
        name = 'DA_Contact' + kind
        asset = unreal.load_asset(root + '/' + name)
        if not asset:
            factory = unreal.DataAssetFactory()
            factory.set_editor_property('data_asset_class', unreal.AcHoltburgStoneLayout)
            asset = unreal.AssetToolsHelpers.get_asset_tools().create_asset(
                name, root, unreal.AcHoltburgStoneLayout, factory)
        asset.set_editor_property('instances', transforms)
        if not transforms or not unreal.EditorAssetLibrary.save_loaded_asset(asset):
            raise RuntimeError('Contact layout save failed: ' + kind)
        print('HOLT_CONTACT_IMPORT', kind, len(transforms))


if __name__ == '__main__':
    build()
