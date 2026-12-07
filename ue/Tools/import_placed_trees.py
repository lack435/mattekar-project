"""Re-import every authored tree the world places, through the shared tree importer.

Run as a PythonScript commandlet with the editor closed:
    -run=pythonscript -Script=<repo>/ue/Tools/import_placed_trees.py [-TreeNanite] [-TreeNaniteShape=preserve_area|voxelize|none] [-TreeAssets=a,b]
or from the editor console outside PIE:
    py <repo>/ue/Tools/import_placed_trees.py [--nanite] [--shape <shape>] [asset ...]
(the commandlet form takes its options from the process command line, since a
-Script value with spaces does not survive the launcher's quoting).

The set is the catalog conifer bindings, the two Holtburg crown swaps and the wind
broadleaf (tools/world_art/temperate_tree_catalog.py, AcHoltburgTrees.cpp). Each tree
keeps the material its saved mesh already binds, so no material table is repeated here.
--nanite builds the Nanite foliage representation (issue #1588 measurement) instead of
the shipped non-Nanite chain; without it this is a plain re-import of the shipped trees.
In the editor, the save hook authors the trees' surface tier sets as their masters are saved
(issue #4591); after the commandlet form, the hook's PENDING log line names the command to run.
"""
import sys
from pathlib import Path

import unreal

HOLTBURG_SWAPS = ('temperate-tiered-fir', 'temperate-green-fir')
BROADLEAF = 'temperate-wind-broadleaf'


def placed_trees():
    repo = Path(unreal.Paths.project_dir()).resolve().parent
    sys.path.insert(0, str(repo))
    from tools.world_art import temperate_tree_catalog as catalog
    corner = sorted(set(catalog.CORNER_CONIFERS.values()) | set(HOLTBURG_SWAPS))
    return [(asset, 'TemperateCorner') for asset in corner] + [(BROADLEAF, 'TemperateBroadleaf')]


def bound_material_name(asset, folder):
    path = '/Game/Mattekar/Rendition/WorldArt/%s/%s/StaticMeshes/%s' % (folder, asset, asset)
    mesh = unreal.load_asset(path)
    if not isinstance(mesh, unreal.StaticMesh):
        raise RuntimeError('Placed tree mesh is missing; import it once by hand: ' + path)
    material = mesh.get_material(0)
    if material is None:
        raise RuntimeError('Placed tree has no bound material: ' + path)
    return material.get_name()


def options(argv):
    """Merge console-style argv with the process command line (commandlet form)."""
    nanite = '--nanite' in argv
    shape = 'preserve_area'
    if '--shape' in argv:
        shape = argv[argv.index('--shape') + 1]
        argv = [a for i, a in enumerate(argv) if i != argv.index('--shape') + 1]
    names = [a for a in argv if not a.startswith('--')]
    command_line = unreal.SystemLibrary.get_command_line().split()
    if '-TreeNanite' in command_line:
        nanite = True
    for token in command_line:
        if token.startswith('-TreeNaniteShape='):
            shape = token.split('=', 1)[1]
        elif token.startswith('-TreeAssets='):
            names += [name for name in token.split('=', 1)[1].split(',') if name]
    if shape not in ('preserve_area', 'voxelize', 'none'):
        raise RuntimeError('Unknown Nanite shape preservation: ' + shape)
    return nanite, shape, names


def main(argv):
    nanite, shape, names = options(argv)
    # The commandlet loads editor modules lazily; the importer's LOD and Nanite steps
    # need the static mesh editor subsystem, which lives in this module.
    if unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) is None:
        unreal.load_module('StaticMeshEditor')
        if unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) is None:
            raise RuntimeError('StaticMeshEditorSubsystem unavailable in this commandlet')
    trees = placed_trees()
    if names:
        known = {asset for asset, _ in trees}
        missing = set(names) - known
        if missing:
            raise RuntimeError('Not placed trees: ' + ', '.join(sorted(missing)))
        trees = [(asset, folder) for asset, folder in trees if asset in names]
    importer = Path(__file__).with_name('import_temperate_wind_tree.py')
    source = importer.read_text()
    for asset, folder in trees:
        material = bound_material_name(asset, folder)
        unreal.log('PLACED_TREE_IMPORT %s folder=%s material=%s nanite=%d shape=%s'
                   % (asset, folder, material, nanite, shape))
        scope = {
            '__file__': str(importer), 'TREE_ASSET': asset, 'TREE_FOLDER': folder,
            'TREE_MATERIAL': material, 'TREE_NANITE': nanite, 'TREE_NANITE_SHAPE': shape,
        }
        exec(compile(source, str(importer), 'exec'), scope)
        mesh = unreal.load_asset('/Game/Mattekar/Rendition/WorldArt/%s/%s/StaticMeshes/%s'
                                 % (folder, asset, asset))
        settings = mesh.get_editor_property('nanite_settings')
        if bool(settings.get_editor_property('enabled')) != nanite:
            raise RuntimeError('Nanite state did not take on ' + asset)
        unreal.log('PLACED_TREE_IMPORT PASS %s nanite=%d shape=%s lods=%d triangles=%s'
                   % (asset, settings.get_editor_property('enabled'),
                      settings.get_editor_property('shape_preservation'), mesh.get_num_lods(),
                      '/'.join(str(mesh.get_num_triangles(i)) for i in range(mesh.get_num_lods()))))
    unreal.log('PLACED_TREE_IMPORT DONE count=%d nanite=%d' % (len(trees), nanite))


main(sys.argv[1:])
