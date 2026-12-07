"""Save the shared lockpick forge from public authored geometry and forge materials."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import mesh

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/LockpickForge'
ROOT='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing the lockpick forge')
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.lockpick-forge.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Unsupported forge payload')
    path=(SOURCE/manifest['file']).resolve()
    if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=manifest['sha256']:
        raise ValueError('Forge payload hash mismatch')
    data=json.loads(path.read_text(encoding='ascii'))
    for part,geometry in data['parts'].items():
        material=unreal.load_asset(ROOT+'M_forge_'+part)
        if not material:raise RuntimeError('Missing saved forge material: '+part)
        # Separate beveled stones and thin straps need enough faces to stay closed.
        # The cooking forge's 12% floor tears these smaller solids into triangles.
        mesh(geometry,material,ROOT+'SM_lockpick_forge_'+part,((1.,1.),(.8,.35),(.65,.12),(.5,.04)))
    print('LOCKPICK_FORGE_SAVED')


if __name__=='__main__':build()
