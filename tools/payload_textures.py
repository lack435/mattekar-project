"""Baked GPU maps for authored payloads (#4394).

Each PNG map ships with a <map>.dds beside it: block-compressed (BC7, or BC4 for the single-channel
roughness and metallic) with a full mip chain, built by the engine's own texture build
(AcBridgeEditor.AcPayloadTextureBake). The runtime uploads the DDS as it is; a game build stages only
the DDS, while the editor keeps the PNG for the readers that need pixels. textures.json pins each pair
by SHA-256, so a PNG edited after the bake is refused until it is baked again.
"""
import hashlib
import json
import subprocess
import tempfile
from pathlib import Path

MANIFEST = 'textures.json'
# -2: data maps keep their stored values; a -1 bake converted them from sRGB to linear, so it is refused.
FORMAT = 'mattekar-payload-textures-2'
# Every map the material reads, in the order the commandlet bakes them.
MAPS = ('base-color.png', 'emissive.png', 'normal.png', 'regions-skin-cloth-metal.png', 'roughness.png', 'metallic.png',
        'mail.png', 'faces.png', 'faces-glow.png')
DDS_MAGIC = b'DDS '


def digest(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def dds_name(png):
    return png[:-len('.png')] + '.dds'


def baked_files(directory):
    """The derived files present: the manifest and any <map>.dds of a known map."""
    directory = Path(directory)
    names = {MANIFEST} | {dds_name(png) for png in MAPS}
    return {p.name for p in directory.iterdir() if p.name in names}


def check(directory, required=False):
    """Every PNG map has its DDS and both match textures.json. With nothing baked, pass unless required."""
    directory = Path(directory)
    maps = [png for png in MAPS if (directory / png).is_file()]
    baked = baked_files(directory)
    if not baked:
        if required and maps:
            raise ValueError(f'{directory.name}: maps are not baked; run workflow bake-textures')
        return
    if MANIFEST not in baked:
        raise ValueError(f'{directory.name}: baked maps need {MANIFEST}; run workflow bake-textures')
    manifest = json.loads((directory / MANIFEST).read_text(encoding='ascii'))
    if not isinstance(manifest, dict) or set(manifest) != {'format', 'maps'} or manifest['format'] != FORMAT:
        raise ValueError(f'{directory.name}: unsupported {MANIFEST} (an older bake); bake again')
    entries = manifest['maps']
    if not isinstance(entries, dict) or set(entries) != set(maps):
        raise ValueError(f'{directory.name}: {MANIFEST} lists other maps than the payload has; bake again')
    for png in maps:
        dds = directory / dds_name(png)
        entry = entries[png]
        if not isinstance(entry, dict) or set(entry) != {'png_sha256', 'dds_sha256'}:
            raise ValueError(f'{directory.name}: unsupported {MANIFEST} entry for {png}')
        if not dds.is_file() or not dds.read_bytes()[:4] == DDS_MAGIC:
            raise ValueError(f'{directory.name}: {dds.name} is missing or not a DDS; bake again')
        if entry['png_sha256'] != digest(directory / png) or entry['dds_sha256'] != digest(dds):
            raise ValueError(f'{directory.name}: {png} changed after its bake; bake again')
    stray = {dds_name(png) for png in MAPS if png not in maps} & baked
    if stray:
        raise ValueError(f'{directory.name}: {", ".join(sorted(stray))} without its PNG')


def bake(directory, run=subprocess.run):
    """Encode every PNG map with the editor commandlet, then pin the pairs in textures.json."""
    return bake_many([directory], run)[Path(directory).resolve()]


def bake_many(directories, run=subprocess.run):
    """bake for a batch of payload directories with one commandlet run (an editor start is the slow part).
    Returns {directory: {png: dds size}}."""
    try:
        from ue.Scripts import editor_launch
    except ImportError:
        # The public tree has no editor launcher (nor the art-lab store a release copies into).
        raise RuntimeError('baking payload maps needs the editor launcher (ue/Scripts/editor_launch.py), '
                           'which this tree does not include') from None
    from ue.Tools.manifest_io import write_json_atomic
    directories = [Path(directory).resolve() for directory in directories]
    maps = {directory: [png for png in MAPS if (directory / png).is_file()] for directory in directories}
    empty = [directory.name for directory, found in maps.items() if not found]
    if empty:
        raise ValueError(f'{empty[0]}: no PNG maps to bake')
    for directory in directories:
        for png in MAPS:
            stale = directory / dds_name(png)
            if stale.exists():
                stale.unlink()
        (directory / MANIFEST).unlink(missing_ok=True)
    with tempfile.TemporaryDirectory() as scratch:
        listing = Path(scratch) / 'directories.txt'
        listing.write_text(''.join(f'{directory}\n' for directory in directories), encoding='utf-8')
        command = [editor_launch.commandlet_exe(), editor_launch.project_file(),
                   '-run=AcBridgeEditor.AcPayloadTextureBake', f'-DirectoryList={listing}',
                   '-unattended', '-nosplash', '-stdout', '-NoLogTimes']
        result = run(command, capture_output=True, text=True, errors='replace')
    if result.returncode != 0:
        tail = '\n'.join(line for line in result.stdout.splitlines() if 'AC_PAYLOAD_TEXTURE' in line or 'Error' in line)
        raise RuntimeError(f'texture bake failed ({result.returncode}):\n{tail[-2000:]}')
    sizes = {}
    for directory in directories:
        entries = {}
        for png in maps[directory]:
            dds = directory / dds_name(png)
            if not dds.is_file():
                raise RuntimeError(f'texture bake wrote no {dds}')
            entries[png] = {'png_sha256': digest(directory / png), 'dds_sha256': digest(dds)}
        write_json_atomic(str(directory / MANIFEST), {'format': FORMAT, 'maps': entries}, indent=2, encoding='ascii',
                          newline='\n', trailing_newline=True, allow_nan=False)
        check(directory, required=True)
        sizes[directory] = {png: (directory / dds_name(png)).stat().st_size for png in maps[directory]}
    return sizes
