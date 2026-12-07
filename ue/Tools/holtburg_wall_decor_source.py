"""Verify promoted source bytes before creating or replacing editor assets."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Tavern/WallDecor'


def validate(directory=ROOT):
    directory = Path(directory).resolve()
    manifest = json.loads((directory / 'manifest.json').read_text())
    if manifest['schema'] != 'mattekar.wall-decor.v1' or not manifest['files']:
        raise ValueError('Unsupported or empty wall decoration payload')
    for name, expected in manifest['files'].items():
        path = (directory / name).resolve()
        if not path.is_relative_to(directory):
            raise ValueError('Wall decoration path escapes source boundary')
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError('Wall decoration hash mismatch: ' + name)
    return directory
