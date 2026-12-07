"""Project-authored Remastered item icons (ADR 0045, "Item icons"): their provenance, per-icon Remastered
providers, promotion from art-lab, editor import, and release to the art-lab LFS store (ADR 0051).

    py -m tools.interface_art.remastered_item_icons                    # check provenance.json
    py -m tools.interface_art.remastered_item_icons promote <art-lab remastered-icons folder> \
        --source-revision <art-lab commit>         # every batch's accepted icons -> SourceArt
    (PythonScript commandlet, editor closed) ue/Tools/import_remastered_item_icons.py, then again
    with --scrub to strip local paths; each run touches only the icons not yet released (--all for every one)
    py -m tools.interface_art.remastered_item_icons release <art-lab checkout>   # textures -> art-lab

Neither the 256 px payloads nor their imported textures are tracked here. provenance.json pins each payload
by SHA-256 (promotion regenerates it from the art-lab final it names) and, once released, its texture by
SHA-256 and size: the key tools/interface_art/fetch_item_icons.py fetches it by from the art-lab LFS store.

Each icon replaces one retail item-icon DID at Remastered only; Classic and Restored keep their Local
routes, and the inventory resolver shows retail while the authored texture loads or if it cannot. An icon
promoted from a spell batch (kind spell) is flagged `spell` and also gets a provider for the spell usage role,
which the spell bar, the Magic window and the examine panel resolve; it keeps its item provider.
The Base authority row is one kind-qualified scope default (build_p2_base.py), so the policy stays
the same size however many icons are promoted. A provider's Base identity is its lineage (DID, role, texture
path, RECIPE_REVISION), never its pixels or the authored revision, so a promotion adds the new icons' providers
and leaves every earlier one as it was, repainted or not.

A magical or elemental icon needs nothing more: M_ItemEffectRim traces the effect along every edge of the
art, an opening's included, as retail draws it on its icons' one-pixel white contour.
"""
import argparse
import hashlib
import json
import re
import shutil
import sys
import time
from pathlib import Path

from tools.rendition import catalog_v1 as catalog

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / 'ue/SourceArt/Mattekar/UI/RemasteredItemIcons'
ASSET_ROOT = '/Game/Mattekar/UI/RemasteredItemIcons'
ASSET_FOLDER = ROOT / 'ue/Content/Mattekar/UI/RemasteredItemIcons'
ASSET_ID = 'remastered-item-icons'
# What a provider means, not which pixels it carries: raise it only when the import recipe or the provider
# contract changes for every icon. A promotion moves provenance.json's authored_revision instead, which stays
# out of Base identity (ADR 0028), so promoting a batch adds its icons without re-keying the earlier ones.
RECIPE_REVISION = 1
RESOLUTION = 256
ITEM_ROLE = 'item'
SPELL_ROLE = 'spell'
# The drag marks own these item-icon targets at Remastered (remastered_drop_marks.py).
DROP_MARK_DIDS = frozenset({0x060011F7, 0x060011F8, 0x060011F9, 0x060011FA})
# The art-lab folder that holds the released textures, which its LFS store keeps (ADR 0051).
RELEASE = 'release/ui/item-icons'
SHA256 = re.compile(r'[0-9a-f]{64}')


def validate_source(source=SOURCE, released=True):
    """provenance.json, checked. Each icon names its payload (file, sha256) and, once released, its texture
    (texture: file, sha256, size). Released, the committed state, also requires every icon to pin its texture;
    a promotion is checked before its release has recorded them."""
    manifest = json.loads((source / 'provenance.json').read_bytes())
    if (manifest['asset_id'] != ASSET_ID or manifest['provenance'] != 'ProjectAuthored'
            or manifest['spdx_license'] != 'MIT' or not manifest['authors']):
        raise ValueError('Invalid remastered item icon provenance')
    seen = set()
    for icon in manifest['textures']:
        did = int(icon['did'], 16)
        if did >> 24 != 0x06 or did in DROP_MARK_DIDS or did in seen:
            raise ValueError(f"Remastered item icon target is invalid or repeated: {icon['did']}")
        if 'spell' in icon and icon['spell'] is not True:
            raise ValueError(f"Remastered item icon spell flag is invalid: {icon['did']}")
        seen.add(did)
    for icon in manifest['textures']:
        name = texture_name(icon['did'])
        if not SHA256.fullmatch(str(icon.get('sha256'))):
            raise ValueError('Remastered item icon payload hash is invalid: ' + name)
        texture = icon.get('texture')
        if texture is None:
            if released:
                raise ValueError(f'Remastered item icon texture is not released: {name} (remastered_item_icons release)')
            continue
        if (texture.get('file') != name + '.uasset' or not SHA256.fullmatch(str(texture.get('sha256')))
                or type(texture.get('size')) is not int or texture['size'] <= 0):
            raise ValueError('Remastered item icon texture record is invalid: ' + name)
    return manifest


def texture_name(did):
    return f'T_Icon_{int(did, 16):08X}'


def texture_path(did):
    name = texture_name(did)
    return f'{ASSET_ROOT}/{name}.{name}'


def _project(slug):
    return catalog.AssetKey(catalog.Namespace.MATTEKAR, catalog.AssetKind.ICON,
                            catalog.AssetIdentity.project_slug(slug))


def _lineage_hash(path, role, kind):
    """A provider's stable authoring lineage (ADR 0028): its recipe, contract, runtime path and role. The exact
    payload bytes stay pinned in provenance.json, so repainting an icon does not re-key its Base record."""
    return hashlib.sha256('\0'.join((ASSET_ID, 'InterfaceArtIconV1', path, role, kind)).encode('ascii')).digest()


def _provider(did, role, path, slug):
    """One single-object REMASTERED Interface Art provider for the icon DID's usage role, and its bundle."""
    bundle_key = _project(slug)
    record = catalog.RecordSpec(
        payload_key=_project(slug + '-payload'),
        target_key=catalog.AssetKey(
            catalog.Namespace.AC_PORTAL, catalog.AssetKind.ICON, catalog.AssetIdentity.did32(did),
            (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, role),)),
        family=catalog.PresentationFamily.INTERFACE_ART,
        rendition=catalog.Rendition.REMASTERED,
        expected_class='/Script/Engine.Texture2D', paths=(path,),
        bundle_key=bundle_key,
        source_hash=_lineage_hash(path, role, 'source-v1'),
        authoring_hash=_lineage_hash(path, role, 'authoring-v1'),
        recipe_id=ASSET_ID, recipe_revision=RECIPE_REVISION,
        provenance=catalog.ProvenanceKind.PROJECT_AUTHORED, license_id='MIT',
        relation=catalog.ProvidesRelation.EQUIVALENT_PAYLOAD,
        provides_contract='InterfaceArtIconV1', provides_contract_revision=1)
    bundle = catalog.BundleSpec(
        key=bundle_key, rendition=record.rendition, family_mask=1 << int(record.family),
        members=(catalog.BundleMemberSpec(record.core_id()),),
        recipe_id=record.recipe_id, recipe_revision=record.recipe_revision)
    return record, bundle


def build_specs(source=SOURCE):
    manifest = validate_source(source)
    records, bundles = [], []
    for icon in manifest['textures']:
        did = int(icon['did'], 16)
        roles = [(ITEM_ROLE, f'remastered-item-icon-{did:08x}')]
        if icon.get('spell'):
            roles.append((SPELL_ROLE, f'remastered-spell-icon-{did:08x}'))
        for role, slug in roles:
            record, bundle = _provider(did, role, texture_path(icon['did']), slug)
            records.append(record)
            bundles.append(bundle)
    return tuple(records), tuple(bundles)


def _rename(path, target, attempts=5):
    """Rename a directory, retrying for a few seconds: a virus scanner reading the PNGs just written holds the
    folder briefly, and Windows refuses the rename (WinError 5) until it lets go."""
    for attempt in range(attempts):
        try:
            path.rename(target)
            return
        except PermissionError:
            if attempt == attempts - 1:
                raise
            time.sleep(1)


def batch_manifests(art_folder):
    """Every batch manifest in the art-lab remastered-icons folder: the whole promoted set, which a promotion
    takes by default."""
    return sorted((Path(art_folder) / 'batches').glob('*.json'))


def promote(art_folder, manifests, source_revision, source=SOURCE, allow_drop=False):
    """Write every accepted icon of the batch manifests (paths relative to art_folder, the art-lab
    remastered-icons folder; every batch manifest there when none is named) into source at RESOLUTION, with
    a provenance.json naming them. The authored revision goes up by one whenever the promoted set changes.

    provenance.json is the whole shipped set, not one batch's, so a promotion that would leave out an icon
    it already holds is refused unless allow_drop: that is a subset of the manifests passed by mistake far
    more often than an icon withdrawn on purpose."""
    from PIL import Image  # noqa: PLC0415 -- Pillow is needed only to promote
    from tools.icons import batch, images  # noqa: PLC0415
    from tools.icons.pipeline import write_json_atomic  # noqa: PLC0415 -- the shared atomic JSON writer

    art_folder = Path(art_folder).resolve()
    manifests = list(manifests) if manifests else batch_manifests(art_folder)
    if not manifests:
        raise ValueError(f'no batch manifests in {art_folder / "batches"}')
    accepted = {}
    spells = set()
    for path in manifests:
        loaded = batch.load(path)
        for icon in loaded['icons']:
            if icon.get('accepted') and icon.get('final'):
                did = int(icon['did'], 16)
                if did in DROP_MARK_DIDS:
                    raise ValueError(f"{icon['did']} is a drag mark; its Remastered art is the drag mark's")
                if f'{did:08X}' in accepted:
                    raise ValueError(f"{icon['did']} is accepted in more than one place; keep one")
                accepted[f'{did:08X}'] = art_folder / icon['final']
                if batch.kind(loaded) == 'spell':
                    spells.add(f'{did:08X}')
    if not accepted:
        raise ValueError('no accepted icons in those manifests')
    previous_dir = source.with_name(source.name + '.previous')
    # An interrupted promotion may have moved the old set aside: it is still the promoted set, and is put
    # back only once the drop check has passed, so a refusal leaves the disk exactly as it was.
    interrupted = previous_dir.exists() and not source.exists()
    live = previous_dir if interrupted else source
    previous = json.loads((live / 'provenance.json').read_bytes()) if (live / 'provenance.json').is_file() else {}
    dropped = sorted({icon['did'] for icon in previous.get('textures', [])} - accepted.keys())
    if dropped and not allow_drop:
        shown = ', '.join(dropped[:5]) + (', ...' if len(dropped) > 5 else '')
        raise ValueError(f'promotion would drop {len(dropped)} of the {len(previous["textures"])} icons already '
                         f'promoted ({shown}): promote every batch manifest (name none to take them all), or '
                         'pass --allow-drop to withdraw them')
    if interrupted:
        previous_dir.rename(source)
    # An unchanged payload keeps its released texture; a new or changed one has none until it is imported
    # and released again, which is how the import, scrub and release find it.
    released = {(icon['did'], icon['sha256']): icon['texture']
                for icon in previous.get('textures', []) if icon.get('texture')}
    staging = source.with_name(source.name + '.staging')
    shutil.rmtree(staging, ignore_errors=True)
    staging.mkdir(parents=True)
    textures = []
    for did, final in sorted(accepted.items()):
        payload = staging / f'{did}.png'
        images.resize(Image.open(final), RESOLUTION).save(payload, optimize=True)
        entry = {'did': did, 'file': payload.name, 'sha256': hashlib.sha256(payload.read_bytes()).hexdigest()}
        if did in spells:
            entry['spell'] = True
        if (did, entry['sha256']) in released:
            entry['texture'] = released[(did, entry['sha256'])]
        textures.append(entry)
    changed = _payload_identities(textures) != _payload_identities(previous.get('textures', []))
    revision = previous.get('authored_revision', 0) + 1 if changed else previous['authored_revision']
    manifest = {
        'schema': 'mattekar.art-asset.v1',
        'asset_id': ASSET_ID,
        'display_name': 'Remastered item icons',
        'authored_revision': revision,
        'source_revision': source_revision,
        'status': 'candidate',
        'provenance': 'ProjectAuthored',
        'authors': ['Mattekar project contributors'],
        'spdx_license': 'MIT',
        'source_files': sorted(
            f'source/assets/remastered-icons/{Path(path).resolve().relative_to(art_folder).as_posix()}'
            for path in manifests),
        'reference_notes': ('Generated with tools/icons from smooth enlargements of the retail icons and a '
                            'sheet of other retail icons as references (ADR 0045, "Item icons"); no retail '
                            'pixels in the payload. Each file replaces the retail item-icon DID it is named for.'),
        'resolution': RESOLUTION,
        'textures': textures,
        'review': {'notes': 'Accepted in the art-lab batch review; awaiting in-game visual approval.'},
    }
    write_json_atomic(staging / 'provenance.json', manifest, indent=2, encoding='utf-8', newline='\n',
                      trailing_newline=True)
    readme = source / 'README.md'
    if readme.is_file():
        shutil.copy2(readme, staging / 'README.md')
    validate_source(staging, released=False)
    # Swap whole directories, never delete in place: the old set is moved aside first and put back if
    # the new one cannot take its place, so a failure leaves either the old payloads or the new ones. A
    # leftover backup is pruned only here, where the live set is in place (restored above if it was not).
    shutil.rmtree(previous_dir, ignore_errors=True)
    if source.exists():
        _rename(source, previous_dir)
    try:
        _rename(staging, source)
    except OSError:
        if previous_dir.exists() and not source.exists():
            _rename(previous_dir, source)
        raise
    shutil.rmtree(previous_dir, ignore_errors=True)
    return manifest


def _payload_identities(textures):
    """The promoted payloads without their texture records: what decides whether the authored revision moves."""
    return [{key: value for key, value in icon.items() if key != 'texture'} for icon in textures]


def _payloads(manifest, everything=False):
    """(did, file) for every icon not yet released -- what the latest promotion added or changed, which the
    import, scrub and release work through in turn -- or for every one with everything."""
    return [(icon['did'], icon['file']) for icon in manifest['textures'] if everything or not icon.get('texture')]


def _local_paths():
    """This checkout's path as it would sit in an unscrubbed package (UTF-8 and UTF-16, either slash), lowercase."""
    return [text.lower().encode(encoding) for text in {ROOT.as_posix(), str(ROOT)} for encoding in ('utf-8', 'utf-16-le')]


def _check_payload(source, file, sha256):
    """The payload promotion wrote, as provenance.json pins it: it is regenerated, never tracked or fetched."""
    path = source / file
    if not path.is_file():
        raise ValueError(f'{file} is not here: promote the batch manifests first (it is not tracked)')
    if hashlib.sha256(path.read_bytes()).hexdigest() != sha256:
        raise ValueError('Remastered item icon payload hash mismatch: ' + file)


def import_textures(source=SOURCE, everything=False):
    """Import the icons not yet released -- what the latest promotion added or changed -- (every one with
    everything) into ASSET_ROOT as UI textures; re-importing an unchanged one would only rewrite its package.
    Editor Python only."""
    import unreal  # noqa: PLC0415 -- only inside the editor

    manifest = validate_source(source, released=False)
    payloads = _payloads(manifest, everything)
    if not payloads:
        return []
    sha256 = {icon['did']: icon['sha256'] for icon in manifest['textures']}
    for did, file in payloads:
        _check_payload(source, file, sha256[did])
    tasks = []
    for did, file in payloads:
        task = unreal.AssetImportTask()
        task.filename = str(source / file)
        task.destination_path = ASSET_ROOT
        task.destination_name = texture_name(did)
        task.replace_existing = True
        task.automated = True
        task.save = False
        tasks.append(task)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)
    # Trust each task's result, not load_asset: a failed reimport leaves the old package in place, which
    # load_asset would return and release would then pin as the new icon (ue/Tools/import_assets.py does the same).
    for task, (did, _) in zip(tasks, payloads):
        if texture_path(did) not in list(task.get_editor_property('imported_object_paths') or []):
            raise RuntimeError('Remastered item icon did not import: ' + texture_name(did))
    saved = []
    for did, _ in payloads:
        texture = unreal.load_asset(texture_path(did))
        if texture is None:
            raise RuntimeError('Remastered item icon did not import: ' + texture_name(did))
        # Painted art at 256 px: block compression is invisible at slot sizes, and mipmaps keep the
        # reduction to 32-64 px smooth (ADR 0017's nearest filtering is for enlarged retail art only).
        texture.set_editor_property('lod_group', unreal.TextureGroup.TEXTUREGROUP_UI)
        texture.set_editor_property('compression_settings', unreal.TextureCompressionSettings.TC_DEFAULT)
        texture.set_editor_property('srgb', True)
        texture.set_editor_property('filter', unreal.TextureFilter.TF_TRILINEAR)
        texture.set_editor_property('address_x', unreal.TextureAddress.TA_CLAMP)
        texture.set_editor_property('address_y', unreal.TextureAddress.TA_CLAMP)
        texture.set_editor_property('mip_gen_settings', unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
        texture.set_editor_property('never_stream', True)
        unreal.EditorAssetLibrary.save_loaded_asset(texture, only_if_is_dirty=False)
        saved.append(texture_path(did))
    return saved


def scrub_textures(source=SOURCE, everything=False):
    """Strip the dev box's paths from the imported icons (docs/asset-pipeline.md): the ones the import just
    wrote (those not yet released), or every one with everything. Editor Python only."""
    import unreal  # noqa: PLC0415 -- only inside the editor

    manifest = validate_source(source, released=False)
    payloads = _payloads(manifest, everything)
    if not payloads:
        return []
    packages = [texture_path(did).split('.')[0] for did, _ in payloads]
    failed, report = unreal.AcImportPathScrub.scrub_import_paths(packages, False)
    if failed:
        raise RuntimeError('Remastered item icon import paths not scrubbed: ' + '; '.join(report))
    return list(report)


def release(art_checkout, everything=False, source=SOURCE, folder=ASSET_FOLDER):
    """Pin the imported, scrubbed texture of every icon not yet released (every one with everything)
    in provenance.json by SHA-256 and size, and copy it into the art-lab checkout's RELEASE folder; committing
    that pushes it to the art-lab LFS store the fetch reads (ADR 0051). Returns the texture files released."""
    from ue.Tools.manifest_io import write_json_atomic  # noqa: PLC0415 -- the shared atomic JSON writer

    art_checkout = Path(art_checkout).resolve()
    if not (art_checkout / '.git').exists() or not (art_checkout / 'source/assets/remastered-icons').is_dir():
        raise ValueError(f'{art_checkout} is not an art-lab checkout')
    manifest = validate_source(source, released=False)
    target = art_checkout / RELEASE
    target.mkdir(parents=True, exist_ok=True)
    markers = _local_paths()
    pinned = []
    for entry in manifest['textures']:
        if entry.get('texture') and not everything:
            continue
        name = texture_name(entry['did']) + '.uasset'
        if not (folder / name).is_file():
            raise ValueError(f'{name} is not imported: run ue/Tools/import_remastered_item_icons.py first')
        payload = source / entry['file']
        if not payload.is_file():
            raise ValueError(f"{entry['file']} is not here: promote the batch manifests, then import")
        # Promotion rewrites every payload, so a texture older than its payload was not imported from it: an
        # icon fetched before a repaint, or an import that was skipped. Pinning it would ship the old art.
        if (folder / name).stat().st_mtime < payload.stat().st_mtime:
            raise ValueError(f'{name} is older than its payload {entry["file"]}: import it again')
        data = (folder / name).read_bytes()
        if any(marker in data.lower() for marker in markers):
            raise ValueError(f'{name} still names this checkout\'s paths: run the import again with --scrub')
        pinned.append((entry, {'file': name, 'sha256': hashlib.sha256(data).hexdigest(), 'size': len(data)}))
    # Every texture checked before any is copied or pinned: a refusal leaves both sides as they were.
    released = []
    for entry, texture in pinned:
        shutil.copyfile(folder / texture['file'], target / texture['file'])
        entry['texture'] = texture
        released.append(texture['file'])
    write_json_atomic(source / 'provenance.json', manifest, indent=2, encoding='utf-8', newline='\n',
                      trailing_newline=True)
    validate_source(source)
    return released


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command')
    p = sub.add_parser('promote')
    p.add_argument('art_folder')
    p.add_argument('manifests', nargs='*', help='batch manifests (default: every one in <art_folder>/batches)')
    p.add_argument('--source-revision', required=True, help='the art-lab commit the finals come from')
    p.add_argument('--allow-drop', action='store_true',
                   help='withdraw icons already promoted that no manifest accepts any more')
    p = sub.add_parser('release', help='pin the imported textures and copy them into an art-lab checkout')
    p.add_argument('art_checkout'); p.add_argument('--all', action='store_true', help='every icon, not only new ones')
    args = parser.parse_args(argv)
    try:
        if args.command == 'promote':
            manifest = promote(args.art_folder, args.manifests, args.source_revision, SOURCE,
                               allow_drop=args.allow_drop)
            waiting = len(_payloads(manifest))
            print(f"promoted {len(manifest['textures'])} icons (authored revision {manifest['authored_revision']}); "
                  f"{waiting} textures to import, scrub and release")
        elif args.command == 'release':
            released = release(args.art_checkout, args.all)
            print(f'released {len(released)} textures into {Path(args.art_checkout) / RELEASE}; commit and push them '
                  'with the art-lab PR')
        else:
            manifest = validate_source()
            print(f"remastered item icons: {len(manifest['textures'])} icons, every texture pinned in "
                  "provenance.json")
    except ValueError as error:
        raise SystemExit(str(error)) from None
    return 0


if __name__ == '__main__':
    sys.exit(main())
