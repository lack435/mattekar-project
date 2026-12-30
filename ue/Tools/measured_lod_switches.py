"""Put a saved mesh's LOD switches where they stop showing (docs/lod-audit.md "Setting measured switches").

A screen size shared by a kit's meshes swaps a small mesh, or one with a poor coarse level, far too near
(#9871). fit() measures how far the saved levels really differ and moves each switch out to where that is
within the pixel budget, never nearer than the size the mesh already has. An importer calls it after its
last LOD is in place; the levels themselves are untouched.

Console (not during PIE), for meshes already saved:  py <checkout>/ue/Tools/measured_lod_switches.py <asset path> ...
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lod_budget  # noqa: E402
from lod_audit_dump import read_level  # noqa: E402


def _triangles(mesh, level):
    corners = read_level(mesh, level)[0]
    points = list(zip(corners[0::3], corners[1::3], corners[2::3]))
    return list(zip(points[0::3], points[1::3], points[2::3]))


def fit(mesh):
    """Move mesh's switches out to the pixel budget. Returns the screen sizes now set; the caller saves."""
    editor = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    count = mesh.get_num_lods()
    current = list(editor.get_lod_screen_sizes(mesh))
    if len(current) != count:
        raise RuntimeError('No LOD thresholds for %s; stop PIE and retry' % mesh.get_path_name())
    if count < 2:
        return current
    levels = [_triangles(mesh, level) for level in range(count)]
    sizes = lod_budget.fitted_screen_sizes(levels, mesh.get_bounds().sphere_radius, current)
    if sizes != current:
        if not editor.set_lod_screen_sizes(mesh, sizes):
            raise RuntimeError('Cannot set LOD thresholds for ' + mesh.get_path_name())
        mesh.modify()  # the setter leaves the package clean, and a clean package is not saved
    return sizes


def main(paths):
    for path in paths:
        mesh = unreal.load_asset(path)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Not a static mesh: ' + path)
        sizes = fit(mesh)
        if not unreal.EditorAssetLibrary.save_loaded_asset(mesh):
            raise RuntimeError('Cannot save ' + path)
        print('LOD_SWITCHES', path, [round(size, 4) for size in sizes])


if __name__ == '__main__':
    main(sys.argv[1:])
