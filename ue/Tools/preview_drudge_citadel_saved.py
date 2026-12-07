"""Audition rebuilt reinforced room meshes over the saved kit, in PIE, without importing them.

    import preview_drudge_citadel_saved as p
    p.run(r'<folder of .mesh.bin files>', ['room_shell_wall_n_door', 'room_north'])
    p.preview.current().baseline = True     # the saved kit again; False for the audition
    p.preview.current().restore()

The folder is export_saved.py's output (art-lab) or the kit's own Meshes folder. Each named mesh
is read as the importer reads it and drawn at its first level in place of every loaded copy of
the saved mesh, with the saved finish and the payload's own normals, so the audition is the
reduced mesh that would ship. The session itself is saved_kit_audition.py.
"""
from pathlib import Path
import sys

import unreal

sys.path.insert(0, str(Path(__file__).resolve().parent))
import art_preview_session as preview
import import_drudge_citadel as kit
import saved_kit_audition


def run(folder, names):
    folder = Path(folder).resolve()
    finish = unreal.load_asset(kit.ROOT + 'M_finish')
    if not finish:
        raise ValueError('Import the saved kit first: its finish is missing')
    return saved_kit_audition.run(kit.ROOT, names, lambda name: kit.levels(name, folder)[0],
                                  lambda name, saved: finish, False, 'DRUDGE_SAVED_PREVIEW')
