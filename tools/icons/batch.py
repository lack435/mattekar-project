"""Batch manifests for Remastered item icons: per-icon state behind one Kanboard card.

A batch is a few dozen icons worked through together. Manifests live with the icon art in art-lab
(``source/assets/remastered-icons/batches/<batch>.json``); paths inside are relative to that asset folder.

    {"version": 1, "name": "batch-01", "card": 123, "gold": "gold-set.png",
     "icons": [{"did": "0x06001735", "object": "a pair of blue studded gauntlets",
                "orientation": "the fingers point up and the open cuffs are at the bottom", "opening": "",
                "notes": "", "session": "icon-06001735", "concept": "...", "final": "...", "flags": [],
                "accepted": false, "review": ""}]}

``object``, ``orientation``, ``opening`` and ``notes`` are the icon's prompt spec (prompts.py); ``session`` is
the imagegen session to refine; ``review`` is the reviewer's note. A batch started by ``pipeline rank --take`` also
records each icon's ``names``, what the game calls the items that use it: a hint for writing the object line, never
part of the prompt. ``colour=keep`` makes post keep the generated colours instead of matching retail's (post.py).
``derive_from`` names the accepted icon a sibling is derived from instead of generated (derive.py): ``rank --take``
records it when the icon is a recolour of an accepted icon or of its family's master in the batch (the same
outline and fine structure), and ``pipeline derive`` sets it. post keeps a
derived icon's colours; clearing ``derive_from`` (to generate it instead) matches them again. ``moved_from`` names
the batch ``pipeline consolidate`` moved an accepted icon from, to be derived from its family's master instead, and
``moved_colour`` its own ``colour``, restored when ``derive_from`` is cleared to keep the drawing it had.

A manifest's ``kind`` is ``item`` (the default), ``spell`` (spell icons) or ``character`` (the Character window's
skill, attribute and vital icons), each with its own art direction (prompts.py).
An icon's ``reference`` names an accepted icon it shows small (a scroll's spell): its final goes to imagegen as one
more reference, and the prompt says to paint that symbol as drawn there. An icon's stage is 'derive' while it waits to
be derived, else the first of object, concept, final, accepted it still lacks.
"""
import json
import re

from tools.icons import prompts

VERSION = 1
STAGES = ('object', 'concept', 'final', 'accepted')
FIELDS = frozenset(prompts.FIELDS + ('session', 'concept', 'final', 'accepted', 'review', 'colour', 'derive_from',
                                     'reference'))
KINDS = prompts.KINDS
_DID = re.compile(r'0x06[0-9A-F]{6}')


def did_hex(text):
    """A 0x06 icon DID in the manifest's spelling (0x0600ABCD)."""
    try:
        value = int(text, 16)
    except ValueError:
        raise ValueError(f'{text}: not an icon DID (0x06xxxxxx)') from None
    did = f'0x{value:08X}'
    if not _DID.fullmatch(did):
        raise ValueError(f'{text}: not an icon DID (0x06xxxxxx)')
    return did


def new(name, icons):
    """A fresh manifest; icons are (did, object) pairs (object may be empty and filled in later)."""
    manifest = {'version': VERSION, 'name': name, 'card': None, 'gold': '', 'icons': []}
    for did, subject in icons:
        add_icon(manifest, did, subject)
    return manifest


def add_icon(manifest, did, subject=''):
    did = did_hex(did)
    if any(icon['did'] == did for icon in manifest['icons']):
        raise ValueError(f'{did} is already in the batch')
    manifest['icons'].append({'did': did, 'object': subject, 'orientation': '', 'opening': '', 'notes': '',
                              'session': '', 'concept': '', 'final': '', 'flags': [], 'accepted': False,
                              'review': ''})


def find(manifest, did):
    did = did_hex(did)
    icon = next((row for row in manifest['icons'] if row['did'] == did), None)
    if icon is None:
        raise ValueError(f'{did} is not in the batch')
    return icon


def spec(icon):
    """The icon's prompt spec (the non-empty prompt fields)."""
    return {key: icon[key] for key in prompts.FIELDS if icon.get(key)}


def kind(manifest):
    """The batch's kind: item, spell or character."""
    value = manifest.get('kind') or 'item'
    if value not in KINDS:
        raise ValueError(f"{manifest.get('name')}: unknown kind {value!r} (one of {', '.join(KINDS)})")
    return value


def stage(icon):
    """'derive' for a sibling waiting to be derived, else the first stage the icon still lacks, or 'done'."""
    if icon.get('derive_from') and not icon.get('concept'):
        return 'derive'
    return next((key for key in STAGES if not icon.get(key)), 'done')


def set_fields(manifest, did, values):
    """Update one icon from key=value strings; accepted takes true or false."""
    icon = find(manifest, did)
    for pair in values:
        key, sep, value = pair.partition('=')
        if not sep or key not in FIELDS:
            raise ValueError(f'{pair}: expected key=value with key one of {", ".join(sorted(FIELDS))}')
        if key == 'accepted':
            if value not in ('true', 'false'):
                raise ValueError('accepted takes true or false')
            icon[key] = value == 'true'
        elif key == 'colour' and value not in ('', 'keep'):
            raise ValueError('colour takes keep (or nothing, to match retail again)')
        elif key == 'derive_from':
            if not value and icon.get(key) and icon.get('moved_from'):
                icon['colour'] = icon.get('moved_colour', '')  # consolidated: its own setting comes back with it
            elif not value and icon.get(key) and icon.get('colour') == 'keep':
                icon['colour'] = ''  # an older derive wrote keep for its recolour; a later colour=keep still holds
            icon[key] = did_hex(value) if value else ''
        elif key == 'reference':
            icon[key] = did_hex(value) if value else ''
        else:
            icon[key] = value
    return icon


def summary(manifest):
    """One line per icon: DID, stage, flags, object."""
    rows = [f"{manifest['name']} (card {manifest['card'] or '-'})"]
    for icon in manifest['icons']:
        flags = ','.join(icon.get('flags') or []) or '-'
        rows.append(f"  {icon['did']}  {stage(icon):<9} {flags:<24} {icon['object']}")
    return '\n'.join(rows)


def load(path):
    with open(path, encoding='utf-8') as handle:
        manifest = json.load(handle)
    if manifest.get('version') != VERSION:
        raise ValueError(f'{path}: unsupported manifest version {manifest.get("version")}')
    return manifest
