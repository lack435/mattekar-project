"""Integrity boundary for the selected original rug payload."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Tavern/Interior'


def validate(directory=ROOT):
    directory = Path(directory).resolve()
    manifest = json.loads((directory / 'manifest.json').read_text())
    if manifest['schema'] != 'mattekar.interior-dressing.v1' or not manifest['files']:
        raise ValueError('Unsupported or empty interior payload')
    for name, expected in manifest['files'].items():
        path = (directory / name).resolve()
        if not path.is_relative_to(directory):
            raise ValueError('Interior payload escapes source boundary')
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError('Interior payload hash mismatch: ' + name)
    return directory
