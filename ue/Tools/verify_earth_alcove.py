"""Verify saved alcove roles, geometry, authored LODs and public dependencies."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))

from import_earth_alcove import ROOT, payload
from material_graph_edit import require_no_play_session
from verify_earth_plaster_transition import verify as verify_meshes


def verify():
    require_no_play_session('Verifying the saved earth alcove')
    result = verify_meshes(rows=payload(), root=ROOT)
    print('EARTH_ALCOVE_VERIFIED', result)
    return result


if __name__ == '__main__':
    verify()
