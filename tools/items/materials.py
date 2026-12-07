"""Materials: an armour or clothing world model drawn in another material (#4293).

One coif Setup is a chainmail coif, a leather cowl and a scalemail basinet: each weenie's ClothingBase puts other
textures on its surfaces, which no palette turns one painted payload into. So such a Setup takes one payload per
texture set. Its own payload (``pipeline payload <setup> <slug> --materials``) stands for its own textures; each
material is an item key ``<setup>@<material>`` worked through the pipeline like any item, in its own work folder
``out/items/<setup>@<material>/``, whose ``material.json`` names the texture set (old -> new SurfaceTexture, taken
from a weenie's texture changes by ``pipeline refs <setup>@<material> --wcid N``), and registered on the Setup's row:

    {"setup_id": "0x02000268", "directory": "coif-chainmail", "materials": [
        {"directory": "coif-leather", "textures": {"0x05000EC2": "0x05000EC9", "0x05000EC3": "0x05000EC8"},
         "batch": "armour-batch-01"}]}

The game draws the payload of exactly an object's texture set, and Classic for a set with none
(AcItemReplacement::FindMaterialPayload); ``materials`` with no entries draws only the Setup's own textures.
"""
import re

KEY = re.compile(r'0[xX](02[0-9A-Fa-f]{6})(?:@([a-z0-9]+(?:-[a-z0-9]+)*))?')
SURFACE_TEXTURE = re.compile(r'0x05[0-9A-F]{6}')


def parse_key(text):
    """(key, setup, material) for '0x02000268' or '0x02000268@leather': the Setup as 0x%08X, the material or ''.
    ValueError when it is neither."""
    match = KEY.fullmatch(str(text))
    if not match:
        raise ValueError(f'{text} is not a Setup id (0x02xxxxxx), optionally @material (lowercase words joined by '
                         'single hyphens)')
    setup = '0x' + match.group(1).upper()
    material = match.group(2) or ''
    return (f'{setup}@{material}' if material else setup), setup, material


def texture_set(changes):
    """A weenie's texture changes (datpipe item-texture-changes' [{"old": int, "new": int}, ...]) as a texture set:
    {old: new} as 0x%08X strings, leaving out a change to the same texture. ValueError when they change one texture
    two ways, or change nothing (that is the Setup's own textures: its own payload)."""
    textures = {}
    for change in changes:
        old, new = f'0x{int(change["old"]):08X}', f'0x{int(change["new"]):08X}'
        if old == new:
            continue
        if textures.get(old, new) != new:
            raise ValueError(f'the texture changes put two textures on {old}')
        textures[old] = new
    if not textures:
        raise ValueError("these texture changes draw the Setup's own textures: that is its own payload, not a material")
    return dict(sorted(textures.items()))


def check_texture_set(textures):
    """Raise ValueError unless textures is a material.json texture set: {old: new}, 0x05 ids, each a change."""
    if not isinstance(textures, dict) or not textures:
        raise ValueError('a material names at least one texture change')
    for old, new in textures.items():
        if not (isinstance(old, str) and isinstance(new, str) and SURFACE_TEXTURE.fullmatch(old) and
                SURFACE_TEXTURE.fullmatch(new)) or old == new:
            raise ValueError(f'{old} -> {new} is not a change of one SurfaceTexture (0x05xxxxxx) to another')


def retexture_argument(textures):
    """datpipe export's --retexture value for a texture set."""
    return ','.join(f'{old}={new}' for old, new in sorted(textures.items()))


def directories(catalog):
    """Every payload directory a registrations catalog names: each row's, and each of its materials'."""
    names = set()
    for row in catalog['items']:
        names.add(row['directory'])
        names.update(material['directory'] for material in row.get('materials', []))
    return names


def with_material(row, slug, textures, batch):
    """row (the Setup's own registration) with the material slug registered for textures: it replaces an entry of
    the same directory or texture set, and the entries stay sorted by directory."""
    check_texture_set(textures)
    entry = {'directory': slug, 'textures': dict(sorted(textures.items()))}
    if batch:
        entry['batch'] = batch
    kept = [material for material in row.get('materials', [])
            if material['directory'] != slug and material['textures'] != entry['textures']]
    return {**row, 'materials': sorted(kept + [entry], key=lambda material: material['directory'])}
