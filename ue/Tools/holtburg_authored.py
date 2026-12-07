"""Read promoted authored shader source; no private art checkout dependency."""
import json
from functools import lru_cache
from pathlib import Path


@lru_cache(maxsize=1)
def _sources():
    path=Path(__file__).resolve().parents[1]/'SourceArt/Mattekar/Rendition/Holtburg/holtburg-surfaces.json'
    return json.loads(path.read_text(encoding='utf-8'))['shaders']


def authored_shader(name):
    return _sources()[name]
