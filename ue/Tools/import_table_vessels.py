"""Save the shared pewter cup and green bottle from public authored payloads."""
import hashlib
import json
from pathlib import Path
import sys
import unreal

sys.path.insert(0,str(Path(__file__).resolve().parent))
from import_cottage_props import mesh, promote
from preview_table_vessels import material

SOURCE=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/TableVessels'
ROOT='/Game/Mattekar/Rendition/Holtburg/Fixtures/Props/'


def build():
    if unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_game_world():
        raise RuntimeError('Stop PIE before importing table vessels')
    manifest=json.loads((SOURCE/'provenance.json').read_text(encoding='ascii'))
    if manifest['schema']!='mattekar.table-vessels.v1' or manifest['spdx_license']!='MIT':
        raise ValueError('Unsupported vessel payload')
    mats={}
    for entry in manifest['assets']:
        path=(SOURCE/entry['file']).resolve()
        if not path.is_relative_to(SOURCE.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest()!=entry['sha256']:
            raise ValueError('Vessel payload hash mismatch: '+entry['file'])
        data=json.loads(path.read_text(encoding='ascii'))
        for part,geometry in data['parts'].items():
            if part not in mats:mats[part]=promote(material(part),ROOT+'M_table_vessels_'+part)
            name='SM_'+entry['role'].replace('-','_')+'_'+part
            mesh(geometry,mats[part],ROOT+name,((1.,1.),(.5,.28),(.25,.10),(.12,.035)))
    print('TABLE_VESSELS_SAVED')


if __name__=='__main__':build()
