"""Batch manifests for the Remastered item pipeline: per-item state behind one Kanboard card.

A batch is 10-20 portable items worked through the pipeline together; the Items board carries one card
per batch and the manifest carries each item's progress. Manifests live with the item art in art-lab
(``source/assets/remastered-items/batches/<batch>.json``); paths inside are relative to the art-lab root.

    {"version": 1, "name": "batch-01", "card": 123,
     "items": [{"setup_id": "0x02000125", "slug": "battle-axe", "name": "Battle Axe", "tier": "common",
                "charms": false, "meshy_input": "multiview", "spec": "...", "concept": "...", "meshy": "...",
                "payload": "...", "accepted": false, "notes": ""}]}

An item's stage is the first of spec, concept, meshy, payload, accepted it still lacks.

``meshy_input`` is chosen at the spec step from the item's shape: ``threequarter`` (one three-quarter concept),
``multiview`` (a front concept first, then side views) or ``workspace`` (too uncertain to spend an API run on;
it goes to the Meshy workspace for rerolls).

``batch studio`` lists the batch's items that have no payload yet in the item studio, Classic alone, so the
retail mesh can be turned in 3D while Meshy rolls are judged (``retail_rows``).

An item's ``setup_id`` can be a material key ``0x02000268@leather`` (materials.py): another texture set of the same
Setup, worked through the pipeline as an item of its own.
"""
import json
import re

from tools.items import materials
from tools.items.prompts import TIERS

VERSION = 1
STAGES = ('spec', 'concept', 'meshy', 'payload', 'accepted')
MESHY_INPUTS = ('threequarter', 'multiview', 'workspace')
FIELDS = frozenset(('slug', 'name', 'tier', 'charms', 'meshy_input', 'notes') + STAGES)
_SLUG = re.compile(r'[a-z0-9]+(?:-[a-z0-9]+)*')


def new(name, items):
    """A fresh manifest; items are (setup_id, slug, display name) triples."""
    manifest = {'version': VERSION, 'name': name, 'card': None, 'items': []}
    for setup_id, slug, display in items:
        add_item(manifest, setup_id, slug, display)
    return manifest


def _key(setup_id):
    """An item's setup_id as manifests hold it: 0x%08X, or a material key 0x%08X@material."""
    return materials.parse_key(setup_id)[0]


def add_item(manifest, setup_id, slug, display):
    setup_id = _key(setup_id)
    _check_slug(slug)
    if any(item['setup_id'] == setup_id for item in manifest['items']):
        raise ValueError(f'{setup_id} is already in the batch')
    _check_unique_slug(manifest, slug, setup_id)
    manifest['items'].append({'setup_id': setup_id, 'slug': slug, 'name': display, 'tier': 'common',
                              'charms': False, 'meshy_input': '', 'spec': '', 'concept': '', 'meshy': '', 'payload': '',
                              'accepted': False, 'notes': ''})


def _check_slug(slug):
    # The payload slug grammar shared with AcBridge.Build.cs and the payload stage.
    if not _SLUG.fullmatch(slug) or len(slug) > 64:
        raise ValueError(f'{slug}: slug must be lowercase words joined by single hyphens, at most 64 characters')


def _check_unique_slug(manifest, slug, setup_id):
    # A slug names the payload directory, so two items sharing one would overwrite each other.
    if any(item['slug'] == slug and item['setup_id'] != setup_id for item in manifest['items']):
        raise ValueError(f'slug {slug} is already used in the batch')


def stage(item):
    """The first stage the item still lacks, or 'done'."""
    return next((key for key in STAGES if not item.get(key)), 'done')


def set_fields(manifest, setup_id, values):
    """Update one item from key=value strings; booleans for charms and accepted, tier checked."""
    setup_id = _key(setup_id)
    item = next((row for row in manifest['items'] if row['setup_id'] == setup_id), None)
    if item is None:
        raise ValueError(f'{setup_id} is not in the batch')
    for pair in values:
        key, sep, value = pair.partition('=')
        if not sep or key not in FIELDS:
            raise ValueError(f'{pair}: expected key=value with key one of {", ".join(sorted(FIELDS))}')
        if key in ('charms', 'accepted'):
            if value not in ('true', 'false'):
                raise ValueError(f'{key} takes true or false')
            item[key] = value == 'true'
        elif key == 'tier' and value not in TIERS:
            raise ValueError(f'tier must be one of {", ".join(TIERS)}')
        elif key == 'meshy_input' and value not in MESHY_INPUTS:
            raise ValueError(f'meshy_input must be one of {", ".join(MESHY_INPUTS)}')
        elif key == 'slug':
            _check_slug(value)
            _check_unique_slug(manifest, value, setup_id)
            item[key] = value
        else:
            item[key] = value
    return item


def check_meshy_images(manifest, setup_id, images):
    """Refuse an API run the item's meshy_input does not call for: unchosen, a workspace item, or the wrong
    number of concept images for its input."""
    setup_id = _key(setup_id)
    item = next((row for row in manifest['items'] if row['setup_id'] == setup_id), None)
    if item is None:
        raise ValueError(f'{setup_id} is not in the batch')
    choice = item.get('meshy_input', '')
    if choice == 'workspace':
        raise ValueError(f'{setup_id} is a workspace item: queue it with meshy_queue_item_job for rerolls instead')
    if choice == 'threequarter' and len(images) != 1:
        raise ValueError(f'{setup_id} takes one three-quarter concept, not {len(images)} images')
    if choice == 'multiview' and not 2 <= len(images) <= 4:
        raise ValueError(f'{setup_id} takes a front concept then 1-3 side views, not {len(images)} images')
    if choice not in MESHY_INPUTS:
        raise ValueError(f'{setup_id} has no meshy_input yet: choose one of {", ".join(MESHY_INPUTS)} '
                         f'(batch set <manifest> {setup_id} meshy_input=...)')


def retail_rows(manifest, accepted, candidates):
    """The candidate registrations plus a retail-only row for each item with neither a payload nor a candidate.

    A retail row names no payload: the item studio lists it under the batch and draws its Classic mesh alone, and
    a later ``payload --candidate`` replaces it. Returns the updated catalog and the setups added; raises
    ValueError when an item's slug is already registered to another Setup (the studio looks items up by slug)."""
    owners = {}
    for row in accepted['items'] + candidates['items']:
        if 'alias_of' not in row:
            owners.setdefault(row['directory'], set()).add(row['setup_id'])
    # A material is studied under its Setup (its Classic mesh is the Setup's), so only Setup items list.
    setups = [item for item in manifest['items'] if '@' not in item['setup_id']]
    clashes = [item['slug'] for item in setups if owners.get(item['slug'], set()) - {item['setup_id']}]
    if clashes:
        raise ValueError(f'slug(s) already registered to another Setup: {", ".join(clashes)}')
    taken = {row['setup_id'] for row in accepted['items']} | {row['setup_id'] for row in candidates['items']}
    added = [{'setup_id': item['setup_id'], 'directory': item['slug'], 'batch': manifest['name'], 'retail': True}
             for item in setups if item['setup_id'] not in taken]
    items = sorted(candidates['items'] + added, key=lambda row: row['setup_id'])
    return {**candidates, 'items': items}, [row['setup_id'] for row in added]


def summary(manifest):
    """One line per item: setup, slug, tier, Meshy input, stage."""
    rows = [f"{manifest['name']} (card {manifest['card'] or '-'})"]
    # A material key (0x02000268@studded-leather) is longer than a Setup id: size the column to the longest.
    width = max((len(item['setup_id']) for item in manifest['items']), default=10)
    for item in manifest['items']:
        flags = ' charms' if item['charms'] else ''
        rows.append(f"  {item['setup_id']:<{width}}  {item['slug']:<28} {item['tier']:<8}{flags:<7} "
                    f"{item.get('meshy_input') or '-':<13} {stage(item)}")
    return '\n'.join(rows)


def load(path):
    with open(path, encoding='utf-8') as handle:
        manifest = json.load(handle)
    if manifest.get('version') != VERSION:
        raise ValueError(f'{path}: unsupported manifest version {manifest.get("version")}')
    return manifest
