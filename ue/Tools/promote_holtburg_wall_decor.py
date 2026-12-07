"""Copy the selected authored kit into the public build's self-contained boundary."""
import argparse
import hashlib
import json
from pathlib import Path
import runpy
from manifest_io import write_json_atomic

ROOT = Path(__file__).resolve().parents[1] / 'SourceArt/Mattekar/Rendition/Holtburg/Tavern/WallDecor'


def promote(source, commit):
    source = Path(source).resolve()
    provenance = json.loads((source / 'provenance.json').read_text())
    kit = runpy.run_path(str(source / 'kit.py'))
    kit['validate']()
    selected = ['kit.py', 'furnishings.py'] + [
        'artwork/' + spec['image'] for spec in kit['SPECS'].values() if 'image' in spec]
    if not set(selected).issubset(provenance['source_paths']):
        raise ValueError('Selected payload is absent from source provenance')
    hashes = {}
    for name in selected:
        target = ROOT / name
        target.parent.mkdir(parents=True, exist_ok=True)
        raw = (source / name).read_bytes()
        # Both repositories store text as LF; match the committed source bytes.
        target.write_bytes(raw.replace(b'\r\n', b'\n') if name.endswith('.py') else raw)
        hashes[name] = hashlib.sha256(target.read_bytes()).hexdigest()
    record = dict(schema='mattekar.wall-decor.v1', author=provenance['author'],
                  spdx_license=provenance['spdx_license'], authored_revision=provenance['authored_revision'],
                  export_identity=provenance['export_identity'], art_lab_commit=commit,
                  source_paths=selected, files=hashes)
    write_json_atomic(ROOT / 'manifest.json', record, indent=2, encoding='utf-8',
                      newline='\n', trailing_newline=True)
    print('Promoted', len(hashes), 'authored files')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('--commit', required=True)
    args = parser.parse_args()
    promote(args.source, args.commit)
