"""Import the academy room modules (#3398) beside the furnished chamber kit.

Three payloads land in one saved folder: `Modules/` (the foundation cut into
per-side variants and a braced corner post, art-lab academy-junction-v1),
`Upper/` (the upper storey's oak wall plates and full-height post, art-lab
academy-dungeon-upper-v1 plates and academy-junction-v1 post) and `Sweep/` (the course strips generated dungeon
dressing lays along extracted wall runs, art-lab academy-junction-v1; the
runtime reads their geometry, so they keep CPU access). They reuse the kit's
saved materials, so run import_furnished_dungeon_kit.py first on a fresh checkout.
"""
import hashlib
import json
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
from import_furnished_dungeon_kit import ROOT, SOURCE as KIT_SOURCE, mesh
from manifest_io import write_json_atomic
from material_graph_edit import require_no_play_session

# (payload folder, its piece list)
PAYLOADS = (('Modules', 'modules.json'), ('Upper', 'upper.json'), ('Sweep', 'strips.json'))
MODULE_ROOT = ROOT + 'Modules/'


def payload(source):
    manifest = json.loads((source / 'provenance.json').read_text(encoding='ascii'))
    if manifest['schema'] != 'mattekar.dungeon-room-modules.v1' or manifest['spdx_license'] != 'MIT':
        raise ValueError('Invalid dungeon room module identity/license')
    for name, digest in manifest['files'].items():
        path = (source / name).resolve()
        if not path.is_relative_to(source.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Dungeon room module payload mismatch: ' + name)
    return manifest


def build():
    require_no_play_session('Importing the dungeon room modules')
    sources, pieces, readable = {}, {}, set()
    for folder, listing in PAYLOADS:
        source = KIT_SOURCE / folder
        sources[folder] = payload(source)['source_revision']
        for name, row in json.loads((source / listing).read_text(encoding='ascii')).items():
            pieces[name] = (source, row)
            if row.get('owner') == 'strip':
                readable.add(name)
    roles = {role for _, row in pieces.values() for role in row['materials']}
    finishes = {role: unreal.load_asset(ROOT + 'M_' + role) for role in roles}
    missing = [role for role, material in finishes.items() if not material]
    if missing:
        raise RuntimeError('Import the furnished chamber kit first; missing ' + str(missing))
    flag = 'Interchange.FeatureFlags.Import.FBX'
    previous = unreal.SystemLibrary.get_console_variable_int_value(flag)
    unreal.SystemLibrary.execute_console_command(None, flag + ' 0')
    try:
        meshes = {name: mesh(name, row, finishes, source, MODULE_ROOT) for name, (source, row) in pieces.items()}
        for name in readable:
            # The runtime sweeps a strip's own vertices; a cooked mesh keeps them only with CPU access.
            meshes[name].set_editor_property('allow_cpu_access', True)
            unreal.EditorAssetLibrary.save_loaded_asset(meshes[name], only_if_is_dirty=False)
    finally:
        unreal.SystemLibrary.execute_console_command(None, flag + ' ' + str(previous))
    report = {'source_revisions': sources,
              'meshes': {name: [asset.get_num_triangles(i) for i in range(4)] for name, asset in meshes.items()}}
    write_json_atomic(Path(unreal.Paths.project_saved_dir()) / 'DungeonRoomModulesImportReport.json',
                      report, indent=2, encoding='ascii', trailing_newline=True)
    print('DUNGEON_ROOM_MODULES_SAVED', len(meshes))


if __name__ == '__main__':
    build()
