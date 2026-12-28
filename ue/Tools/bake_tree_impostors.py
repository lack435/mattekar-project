"""Bake and install impostors for authored World Art trees.

Run in a rendering editor outside PIE, e.g. from the console:
    py <repo>/ue/Tools/bake_tree_impostors.py [asset ...]
or as a commandlet with -AllowCommandletRendering. With no names it bakes every
placed tree mesh (catalog bindings and the Holtburg swaps). Pass
--stale to skip meshes whose impostor already matches their LOD0 source,
--rebuild-materials after changing tree_impostor_material.py, --install-only to
re-attach existing bakes, --screen <size> to try another switch size, and
--append to add the card after the last crown LOD instead of in its place;
--rebuild-lods restores the promoted crown chain first (needed when changing
between those two layouts or the switch size of a replacing card).
"""
import importlib
import sys
from pathlib import Path

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import tree_impostor_math, tree_impostor_material, tree_impostor  # noqa: E401
from temperate_tree_lods import build_lods
# The editor keeps imported modules between console runs; pick up edits.
for module in (tree_impostor_math, tree_impostor_material, tree_impostor):
    importlib.reload(module)

FOLDERS = ('/Game/Mattekar/Rendition/WorldArt/TemperateCorner',
           '/Game/Mattekar/Rendition/WorldArt/TemperateBroadleaf')
# The Holtburg pass swaps its retail trees to these two by name (AcHoltburgTrees.cpp).
HOLTBURG_SWAPS = ('temperate-tiered-fir', 'temperate-green-fir')


def placed_assets():
    """Tree meshes the world actually places: the catalog bindings plus the Holtburg
    swaps. Older corner variants and ground cover stay unbaked; a card for a bush is
    a separate look decision."""
    repo = Path(unreal.Paths.project_dir()).resolve().parent
    sys.path.insert(0, str(repo))
    from tools.world_art import temperate_tree_catalog as catalog
    names = set(catalog.CORNER_CONIFERS.values()) | set(HOLTBURG_SWAPS) | {'temperate-wind-broadleaf'}
    names |= {asset for asset in catalog.CORNER_FOLIAGE.values() if asset.endswith('-tree')}
    return names


def discover():
    library = unreal.EditorAssetLibrary
    placed = placed_assets()
    for folder in FOLDERS:
        for path in library.list_assets(folder, recursive=True, include_folder=False):
            if '/StaticMeshes/' not in path:
                continue
            if path.split('.')[0].rsplit('/', 1)[1] not in placed:
                continue
            data = library.find_asset_data(path)
            if data.asset_class_path.asset_name != 'StaticMesh':
                continue
            yield path.split('.')[0]


def main(argv):
    only_stale = '--stale' in argv
    # After editing tree_impostor_material.py, regenerate the shared materials once.
    tree_impostor.REBUILD_MATERIALS = '--rebuild-materials' in argv
    # --install-only re-attaches existing bakes; --screen <size> overrides the switch
    # size (by default a replacing card inherits the replaced LOD's size and an
    # appended one uses tree_impostor_math.SCREEN_SIZE).
    install_only = '--install-only' in argv
    screen = None
    if '--screen' in argv:
        screen = float(argv[argv.index('--screen') + 1])
        argv = [a for i, a in enumerate(argv) if i != argv.index('--screen') + 1]
    names = [a for a in argv if not a.startswith('--')]
    paths = list(discover())
    if names:
        paths = [p for p in paths if p.rsplit('/', 1)[1] in names]
        missing = set(names) - {p.rsplit('/', 1)[1] for p in paths}
        assert not missing, 'Unknown tree meshes: ' + ', '.join(sorted(missing))
    done = []
    for path in paths:
        mesh = unreal.load_asset(path)
        try:
            record = tree_impostor.provenance_record(mesh)
        except FileNotFoundError:
            unreal.log('IMPOSTOR_SKIP %s: no promoted provenance' % mesh.get_name())
            continue
        if tree_impostor.has_distance_crowns(record):
            unreal.log('IMPOSTOR_SKIP %s: its authored chain ends in distance crowns' % mesh.get_name())
            continue
        source = record['export']['sha256']
        if only_stale and tree_impostor.baked_source(mesh) == source and tree_impostor.installed(mesh):
            continue
        if not install_only:
            tree_impostor.bake(mesh, record)
        if '--rebuild-lods' in argv:
            # Put the promoted crown chain back first (the card replaced its last LOD),
            # so a switch-size or append/replace change starts from the accepted LODs.
            build_lods(mesh, needle_cards='needle_atlas' in record)
        tree_impostor.install(mesh, dithered=bool(record.get('lod', {}).get('dithered_transition', True)),
                              screen_size=screen, replace_last='--append' not in argv)
        done.append(mesh.get_name())
    unreal.log('IMPOSTOR_BAKE_ALL PASS ' + ' '.join(done))
    return done


if __name__ == '__main__':
    main(sys.argv[1:])
