"""Promote seated spire collars while preserving its backing/interior payloads."""
import argparse
import hashlib
import json
import math
from pathlib import Path

from ue.Tools.manifest_io import write_json_atomic

SOURCE=Path(__file__).resolve().parents[2]/'ue/SourceArt/Mattekar/Rendition/WorldArt/CragstoneStructures/Spire'


def promote(export_directory,destination=SOURCE):
    export_directory=Path(export_directory);destination=Path(destination)
    incoming=json.loads((export_directory/'provenance.json').read_text(encoding='ascii'))
    encoded=(export_directory/'geometry.mesh.json').read_bytes()
    if (incoming.get('schema')!='mattekar.cragstone-structures.v1' or incoming.get('family')!='Spire' or
            incoming.get('spdx_license')!='MIT' or incoming.get('local_offset_cm')!=[0,0,-1260] or
            incoming.get('files')!={'geometry.mesh.json':hashlib.sha256(encoded).hexdigest()}):
        raise ValueError('Invalid isolated spire shell export')
    parts=json.loads(encoded)['parts']
    if set(parts)!={'sanctuary'}:
        raise ValueError('Only the sanctuary shell may be promoted')
    part=parts['sanctuary']
    geometry_path=destination/'geometry.mesh.json'
    manifest_path=destination/'provenance.json'
    manifest=json.loads(manifest_path.read_text(encoding='ascii'))
    for name in ('geometry.mesh.json','counts.json'):
        if hashlib.sha256((destination/name).read_bytes()).hexdigest()!=manifest['files'][name]:
            raise ValueError('Existing spire payload does not match its manifest: '+name)
    document=json.loads(geometry_path.read_text(encoding='ascii'))
    previous=document['parts']['sanctuary']
    if ({key:value for key,value in part.items() if key not in ('geometry','lods')}!=
            {key:value for key,value in previous.items() if key not in ('geometry','lods')} or
            part.get('identity')!='01000F49' or len(part.get('lods',[]))!=3):
        raise ValueError('Spire shell identity, finish or four-LOD contract changed')
    counts=json.loads((destination/'counts.json').read_text(encoding='ascii'))['sanctuary']
    if counts!={'triangles':[len(level['triangles'])//3 for level in [part['geometry'],*part['lods']]],'sections':1}:
        raise ValueError('Seating collars must preserve the accepted spire topology')
    for before,after in zip([previous['geometry'],*previous['lods']],[part['geometry'],*part['lods']]):
        if ({key:value for key,value in before.items() if key!='vertices'}!=
                {key:value for key,value in after.items() if key!='vertices'} or
                len(before['vertices'])!=len(after['vertices'])):
            raise ValueError('Seating collars must preserve topology and non-position channels')
        if any(math.dist(a,b)>3.0001 for a,b in zip(before['vertices'],after['vertices'])):
            raise ValueError('Collar seating exceeds the 3 cm source change')
    document['parts']['sanctuary']=part
    manifest['sanctuary_shell_update']={key:incoming[key]
        for key in ('source_repository','source_revision','source_pull_request')}
    write_json_atomic(geometry_path,document,encoding='ascii',newline='\n',trailing_newline=True,allow_nan=False)
    manifest['files']['geometry.mesh.json']=hashlib.sha256(geometry_path.read_bytes()).hexdigest()
    write_json_atomic(manifest_path,manifest,indent=2,encoding='ascii',newline='\n',trailing_newline=True,allow_nan=False)
    print('SPIRE_SHELL_PROMOTED',counts['triangles'])


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('export_directory',type=Path)
    promote(parser.parse_args().export_directory)
