"""Import the iron-shod pier timber from public SourceArt with PIE stopped."""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import rigid_world_art as art
from material_graph_edit import placement_draw


ROOT = '/Game/Mattekar/Rendition/WorldArt/PierTimber'
# The town oak the railing posts and the plank docks wear, so a pier reads as one piece of work.
OAK = '/Game/Mattekar/Rendition/Holtburg/Tavern/T_Board_wall_'
IRON = '/Game/Mattekar/Rendition/WorldArt/ForgedGrates/T_'


def material(source):
    def bind(node, bindings):
        result = unreal.load_asset(ROOT+'/M_PierTimber')
        for binding, path, sampler in (
                ('OakBase', OAK+'base', 'COLOR'), ('OakNormal', OAK+'normal', 'LINEAR_COLOR'),
                ('OakOrm', OAK+'orm', 'LINEAR_COLOR'), ('Hammer', IRON+'Hammer', 'LINEAR_COLOR'),
                ('Forge', IRON+'Forge', 'LINEAR_COLOR')):
            texture = unreal.load_asset(path)
            if not texture:
                raise RuntimeError('Missing shared timber texture '+path)
            sample = node(unreal.MaterialExpressionTextureObject)
            art.quiet(sample, 'texture', texture)
            art.quiet(sample, 'sampler_type', getattr(unreal.MaterialSamplerType, 'SAMPLERTYPE_'+sampler))
            bindings[binding] = sample
        bindings['Draw'] = placement_draw(result)
        bindings['ModelNormal'] = art.interpolated(result, node(unreal.MaterialExpressionPreSkinnedNormal))
        return ''

    return art.material(ROOT, source/'timber.hlsl', finish=bind, specular=True)


def build():
    art.require_no_play_session('Importing the pier timber')
    art.trees.build_specs()
    source = art.trees.SOURCE.with_name('PierTimber')
    finish = material(source)
    for asset in art.trees.PIER_TIMBER.values():
        art.install(asset, finish, ROOT, source)


if __name__ == '__main__':
    build()
