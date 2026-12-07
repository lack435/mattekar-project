"""Validate the self-contained, accepted Aluvian exterior-plaster source payload."""
import hashlib
import json
from pathlib import Path


def load(directory):
    root = Path(directory).resolve()
    payload = json.loads((root / 'payload.json').read_text(encoding='ascii'))
    if payload.get('schema') != 'mattekar.aluvian-plaster.v1' or payload.get('spdx_license') != 'MIT':
        raise ValueError('Unsupported Aluvian plaster identity/license')
    files = payload.get('files', {})
    for name, digest in files.items():
        path = (root / name).resolve()
        if not path.is_relative_to(root):
            raise ValueError('Plaster source escapes payload: ' + name)
        if hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise ValueError('Plaster payload hash mismatch: ' + name)
    if 'material.json' not in files or 'weathering.hlsl' not in files:
        raise ValueError('Plaster payload lacks its settings or weathering source')
    settings = json.loads((root / 'material.json').read_text(encoding='ascii'))
    if settings.get('export_identity') != payload.get('identity'):
        raise ValueError('Plaster source identity does not match its payload')
    if not payload.get('clean_texture', '').startswith('/Game/'):
        raise ValueError('Clean plaster dependency must be a public game asset')
    if not payload.get('materials'):
        raise ValueError('Plaster payload has no materials')
    for name, record in payload['materials'].items():
        if not name.replace('_', '').isascii() or not name.replace('_', '').isalnum():
            raise ValueError('Invalid plaster material name: ' + name)
        if record.get('shader') not in files or not isinstance(record.get('kind'), int):
            raise ValueError('Missing shader or layout: ' + name)
    return payload
