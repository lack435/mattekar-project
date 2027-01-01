"""Import the Yanshi wedding garden trial from public SourceArt with PIE stopped."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rigid_world_art as art
from material_graph_edit import placement_draw


ROOT = '/Game/Mattekar/Rendition/WorldArt/WeddingGarden'
# The bark Holtburg's logs wear.
BARK = '/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/T_Bark_base'
# The oak of the town's posts and railings.
OAK = '/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_'


def tile(source, name, colour=False):
    task = unreal.AssetImportTask()
    for key, value in dict(filename=str(source/(name+'.png')), destination_path=ROOT, destination_name=name,
                           automated=True, replace_existing=True, save=False, factory=unreal.TextureFactory()).items():
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    texture = unreal.load_asset(ROOT+'/'+name)
    for key, value in dict(srgb=colour, compression_settings=unreal.TextureCompressionSettings.TC_BC7,
                           compression_no_alpha=False, mip_gen_settings=unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE,
                           never_stream=False, address_x=unreal.TextureAddress.TA_WRAP,
                           address_y=unreal.TextureAddress.TA_WRAP).items():
        texture.set_editor_property(key, value)
    if not unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False):
        raise RuntimeError('Cannot save '+name)
    return texture


def shared(path):
    texture = unreal.load_asset(path)
    if not texture:
        raise RuntimeError('Missing shared texture '+path)
    return texture


def material(source, master, shader, tiles, axes=False, foliage=False, worn=False, oak=False, clipped=False):
    textures = {binding: (tile(source, name, colour), colour) for binding, (name, colour) in tiles.items()}
    if clipped:
        textures['Bark'] = shared(BARK), True
    if oak:
        textures |= dict(WallBase=(shared(OAK+'base'), True), WallNormal=(shared(OAK+'normal'), False))

    def bind(node, bindings):
        result = unreal.load_asset(ROOT+'/'+master)
        for binding, (texture, colour) in textures.items():
            sample = node(unreal.MaterialExpressionTextureObject)
            art.quiet(sample, 'texture', texture)
            art.quiet(sample, 'sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if colour
                      else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
            bindings[binding] = sample
        bindings['Draw'] = placement_draw(result)
        if axes:
            # The stone is laid in the piece's own frame, so its relief needs that frame's two level axes.
            bindings['ModelNormal'] = art.interpolated(result, node(unreal.MaterialExpressionPreSkinnedNormal))
            for binding, way in (('AxisX', (1., 0., 0., 1.)), ('AxisY', (0., 1., 0., 1.))):
                local = node(unreal.MaterialExpressionConstant3Vector)
                art.quiet(local, 'constant', unreal.LinearColor(*way))
                turn = node(unreal.MaterialExpressionTransform)
                art.quiet(turn, 'transform_source_type',
                          unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_INSTANCE)
                art.quiet(turn, 'transform_type', unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
                if not unreal.MaterialEditingLibrary.connect_material_expressions(local, '', turn, ''):
                    raise RuntimeError('Cannot read the stone frame')
                bindings[binding] = art.interpolated(result, turn)
        return ''

    return art.material(ROOT, source/shader, master=master, finish=bind, specular=True,
                        foliage=foliage, cutout=clipped, worn=worn)


def build(assets=None):
    art.require_no_play_session('Importing the formal garden')
    art.trees.build_specs()
    source = art.trees.SOURCE.with_name('WeddingGarden')
    stone = material(source, 'M_GardenStone', 'garden-stone.hlsl',
                      dict(Stone=('T_GardenStone', False), Scroll=('T_GardenScroll', False),
                           Lattice=('T_GardenLattice', False)), axes=True)
    paving = material(source, 'M_GardenPaving', 'garden-stone.hlsl',
                       dict(Stone=('T_GardenPaving', False), Scroll=('T_GardenScroll', False),
                            Lattice=('T_GardenLattice', False)), axes=True, worn=True)
    leaf = material(source, 'M_ClippedLeaf', 'box.hlsl',
                    dict(Spray=('T_ClippedSprays', False)), foliage=True, clipped=True, worn=True)
    tulip = material(source, 'M_GardenTulip', 'tulip.hlsl', {}, foliage=True)
    planter = material(source, 'M_GardenPlanter', 'garden-planter.hlsl', dict(Mulch=('T_GardenMulch', False)), oak=True)
    bandstand = material(source, 'M_GardenBandstand', 'garden-bandstand.hlsl',
                         dict(Stone=('T_GardenStone', False)), oak=True, worn=True)
    for did, asset, _ in art.trees.wedding_garden_variants():
        if assets and asset not in assets:
            continue
        finish = {'garden-bench': stone, 'garden-stepping-stone': paving, 'garden-planter': planter,
                  'garden-bandstand': bandstand, 'garden-tulip': tulip}.get(art.trees.WEDDING_GARDEN[did], leaf)
        art.install(asset, finish, ROOT, source)


if __name__ == '__main__':
    build()
