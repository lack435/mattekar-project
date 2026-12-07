"""Promote the isolated coastal shell export while retaining the accepted bundle."""
import argparse
import hashlib
import json
from pathlib import Path

from ue.Tools.manifest_io import write_json_atomic

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/CragstoneStructures/Coastal'


def promote(export_directory, destination=SOURCE):
    export_directory=Path(export_directory)
    destination=Path(destination)
    incoming=json.loads((export_directory/'provenance.json').read_text(encoding='ascii'))
    encoded=(export_directory/'geometry.mesh.json').read_bytes()
    if (incoming.get('schema')!='mattekar.cragstone-structures.v1' or incoming.get('family')!='Coastal' or
            incoming.get('spdx_license')!='MIT' or
            incoming.get('files')!={'geometry.mesh.json':hashlib.sha256(encoded).hexdigest()}):
        raise ValueError('Invalid isolated coastal shell export')
    parts=json.loads(encoded)['parts']
    if set(parts)!={'sanctuary'}:
        raise ValueError('Only the sanctuary shell may be promoted')
    part=parts['sanctuary']
    geometry_path=destination/'geometry.mesh.json'
    manifest_path=destination/'provenance.json'
    manifest=json.loads(manifest_path.read_text(encoding='ascii'))
    if hashlib.sha256(geometry_path.read_bytes()).hexdigest()!=manifest['files']['geometry.mesh.json']:
        raise ValueError('Existing coastal geometry does not match its manifest')
    document=json.loads(geometry_path.read_text(encoding='ascii'))
    previous=document['parts']['sanctuary']
    if ({key:value for key,value in part.items() if key not in ('geometry','lods')}!=
            {key:value for key,value in previous.items() if key not in ('geometry','lods')} or
            part.get('identity')!='01003369' or len(part.get('lods',[]))!=3):
        raise ValueError('Shell identity, ownership, finish or four-LOD contract changed')
    document['parts']['sanctuary']=part
    # Retain the base provenance for the nine unchanged parts and every finish.
    manifest['sanctuary_shell_update']={key:incoming[key]
        for key in ('source_repository','source_revision','source_pull_request')}
    write_json_atomic(geometry_path,document,encoding='ascii',newline='\n',allow_nan=False)
    manifest['files']['geometry.mesh.json']=hashlib.sha256(geometry_path.read_bytes()).hexdigest()
    write_json_atomic(manifest_path,manifest,indent=2,encoding='ascii',newline='\n',trailing_newline=True,allow_nan=False)
    print('COASTAL_SHELL_PROMOTED',[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]])


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('export_directory',type=Path)
    promote(parser.parse_args().export_directory)
