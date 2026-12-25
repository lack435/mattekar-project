"""Share the vertices of saved authored meshes in place (#9560), without a reimport.

The rule is C++ (UAcSharedMeshVertices::ShareVertices), and import_cottage_props.save() applies it to every mesh an
importer writes. This brings a mesh saved before the rule in line, and drops its generated lightmap channel. In the
editor, outside PIE: `py <this file> <mesh path>...`. Logs a SHARED_VERTICES line for each mesh it changes.
"""
import sys

import unreal

from import_cottage_props import require, save
from material_graph_edit import require_no_play_session


def run(paths):
    require_no_play_session('Sharing mesh vertices')
    for path in paths:
        mesh = require(path)
        if not isinstance(mesh, unreal.StaticMesh):
            raise RuntimeError('Not a static mesh: ' + path)
        save(mesh)


if __name__ == '__main__':
    run(sys.argv[1:])
