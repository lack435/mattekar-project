"""Validate the promoted public cottage payload before importing saved assets."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Grocer'


def validate(directory=ROOT):
    directory = Path(directory)
    raw = (directory / 'holtburg-grocer.json').read_bytes()
    provenance = json.loads((directory / 'holtburg-grocer.provenance.json').read_text())
    if hashlib.sha256(raw).hexdigest() != provenance['promotion']['sha256']:
        raise ValueError('Grocer promotion hash mismatch')
    payload = json.loads(raw)
    if payload['schema'] != 'mattekar.authored-grocer.v1':
        raise ValueError('Unsupported grocer payload')
    for name, expected in payload['files'].items():
        path = (directory / name).resolve()
        if not path.is_relative_to(directory.resolve()):
            raise ValueError(f'Grocer payload path escapes its directory: {name}')
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError(f'Grocer payload hash mismatch: {name}')
    return directory
