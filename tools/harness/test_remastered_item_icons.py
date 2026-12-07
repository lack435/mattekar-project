"""Remastered item icons: provenance, per-icon providers, Base authority, promotion and release."""
import hashlib
import json
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.interface_art import remastered_item_icons as icons
from tools.rendition import authority_v1 as authority, build_p2_base, catalog_v1 as catalog
from tools.harness.optional_inputs import requires_authored_art

try:
    from PIL import Image
    _HAVE_PILLOW = True
except ImportError:
    _HAVE_PILLOW = False


def _icon_key(did, role='item'):
    return catalog.AssetKey(catalog.Namespace.AC_PORTAL, catalog.AssetKind.ICON, catalog.AssetIdentity.did32(did),
                            (catalog.AssetQualifier(catalog.QualifierTag.USAGE_ROLE, role),))


def _unpromoted_did(manifest):
    """An icon DID no batch has promoted and no drag mark owns: a fixed one stops being that once a batch promotes it."""
    taken = {int(texture['did'], 16) for texture in manifest['textures']} | set(icons.DROP_MARK_DIDS)
    return next(value for value in range(0x06001000, 0x07000000) if value not in taken)


class RemasteredItemIconTests(unittest.TestCase):
    def test_each_icon_is_an_independent_remastered_item_provider(self):
        records, bundles = icons.build_specs()
        manifest = icons.validate_source()
        built = catalog.build_catalog(records, bundles)
        # A spell batch's icon is also its spell usage's provider: the spell bar and Magic resolve that role.
        expected = {_icon_key(int(entry['did'], 16)) for entry in manifest['textures']} | {
            _icon_key(int(entry['did'], 16), 'spell') for entry in manifest['textures'] if entry.get('spell')}
        self.assertEqual(built.record_count, len(expected))
        self.assertEqual({record.target_key for record in records}, expected)
        for record in records:
            self.assertEqual(record.family, catalog.PresentationFamily.INTERFACE_ART)
            self.assertEqual(record.rendition, catalog.Rendition.REMASTERED)
            self.assertEqual(record.provenance, catalog.ProvenanceKind.PROJECT_AUTHORED)
            self.assertTrue(record.paths[0].startswith(icons.ASSET_ROOT + '/T_Icon'))
        self.assertTrue(all(len(bundle.members) == 1 for bundle in bundles))

    def test_a_promotion_adds_its_icons_without_re_keying_the_earlier_ones(self):
        # Every batch used to move each earlier provider's recipe revision with the authored revision (#3026).
        def identities(changed):
            with tempfile.TemporaryDirectory() as directory:
                (Path(directory) / 'provenance.json').write_text(json.dumps(changed))
                records, bundles = icons.build_specs(Path(directory))
            return {record.core_id() for record in records} | {bundle.core_id() for bundle in bundles}

        manifest = icons.validate_source()
        before = identities(manifest)
        promoted = json.loads(json.dumps(manifest))
        promoted['authored_revision'] += 1
        promoted['textures'][0]['sha256'] = 'f' * 64  # repainted: a new payload, re-released
        promoted['textures'][0]['texture']['sha256'] = 'f' * 64
        did = f'{_unpromoted_did(manifest):08X}'
        promoted['textures'].append({'did': did, 'file': f'{did}.png', 'sha256': 'a' * 64, 'texture': {
            'file': f'T_Icon_{did}.uasset', 'sha256': 'b' * 64, 'size': 1}})
        after = identities(promoted)
        self.assertTrue(before < after)
        self.assertEqual(len(after - before), 2)  # the new icon's provider and its bundle

    def test_unreleased_textures_and_drag_mark_targets_are_rejected(self):
        manifest = icons.validate_source()

        def build(changed):
            with tempfile.TemporaryDirectory() as directory:
                (Path(directory) / 'provenance.json').write_text(json.dumps(changed))
                icons.build_specs(Path(directory))

        unreleased = json.loads(json.dumps(manifest))
        del unreleased['textures'][0]['texture']  # nothing to fetch it by: Base must not publish it
        with self.assertRaisesRegex(ValueError, 'not released'):
            build(unreleased)
        short = json.loads(json.dumps(manifest))
        short['textures'][0]['texture']['sha256'] = 'abc'
        with self.assertRaisesRegex(ValueError, 'record is invalid'):
            build(short)
        drag_mark = json.loads(json.dumps(manifest))
        drag_mark['textures'][0]['did'] = '060011F9'  # the accept drag mark owns this target
        with self.assertRaisesRegex(ValueError, 'target is invalid'):
            build(drag_mark)

    @requires_authored_art
    def test_base_owns_every_remastered_item_icon_and_leaves_lower_renditions_local(self):
        policy = authority.parse(build_p2_base.authority_policy_bytes())
        promoted = icons.build_specs()[0][0].target_key
        not_yet = _icon_key(_unpromoted_did(icons.validate_source()))  # still covered by the scope
        family = catalog.PresentationFamily.INTERFACE_ART
        for key in (promoted, not_yet):
            self.assertEqual(policy.resolve(key, family, catalog.Rendition.REMASTERED),
                             authority.AuthorityMode.BASE_ONLY)
            for rendition in (catalog.Rendition.CLASSIC, catalog.Rendition.RESTORED):
                self.assertEqual(policy.resolve(key, family, rendition), authority.AuthorityMode.LOCAL_ONLY)


@unittest.skipUnless(_HAVE_PILLOW, 'Pillow unavailable (promotion is a content tool)')
class PromoteTest(unittest.TestCase):
    def test_accepted_icons_are_downsized_and_recorded_and_the_revision_moves_only_on_change(self):
        with tempfile.TemporaryDirectory() as directory:
            art = Path(directory) / 'remastered-icons'
            (art / 'batches').mkdir(parents=True)
            (art / 'final').mkdir()
            Image.new('RGBA', (1024, 1024), (90, 60, 30, 255)).save(art / 'final' / '0x06001415.png')
            Image.new('RGBA', (1024, 1024), (10, 10, 10, 255)).save(art / 'final' / '0x06001416.png')
            manifest = art / 'batches' / 'batch-01.json'
            manifest.write_text(json.dumps({'version': 1, 'name': 'batch-01', 'card': None, 'gold': '', 'icons': [
                {'did': '0x06001415', 'final': 'final/0x06001415.png', 'accepted': True},
                {'did': '0x06001416', 'final': 'final/0x06001416.png', 'accepted': False}]}))
            source = Path(directory) / 'SourceArt'
            first = icons.promote(art, [manifest], 'abc123', source)
            self.assertEqual([entry['did'] for entry in first['textures']], ['06001415'])
            self.assertEqual(Image.open(source / '06001415.png').size, (icons.RESOLUTION, icons.RESOLUTION))
            self.assertEqual(first['source_files'], ['source/assets/remastered-icons/batches/batch-01.json'])
            self.assertEqual(icons.validate_source(source, released=False)['authored_revision'], 1)
            # Released since: an unchanged payload keeps its texture through the next promotion.
            released = json.loads((source / 'provenance.json').read_text())
            for entry in released['textures']:
                entry['texture'] = {'file': icons.texture_name(entry['did']) + '.uasset', 'sha256': 'd' * 64, 'size': 9}
            (source / 'provenance.json').write_text(json.dumps(released))
            again = icons.promote(art, [manifest], 'abc123', source)
            self.assertEqual(again['authored_revision'], 1)
            self.assertEqual(again['textures'][0]['texture']['sha256'], 'd' * 64)
            data = json.loads(manifest.read_text())
            data['icons'][1]['accepted'] = True
            manifest.write_text(json.dumps(data))
            second = icons.promote(art, [manifest], 'def456', source)
            self.assertEqual(second['authored_revision'], 2)
            self.assertEqual(icons._payloads(second), [('06001416', '06001416.png')])
            # A repainted icon loses its texture: it is imported and released again.
            Image.new('RGBA', (1024, 1024), (200, 60, 30, 255)).save(art / 'final' / '0x06001415.png')
            repainted = icons.promote(art, [manifest], 'def456', source)
            self.assertEqual(repainted['authored_revision'], 3)
            self.assertEqual(icons._payloads(repainted), [('06001415', '06001415.png'), ('06001416', '06001416.png')])
            # The same icon accepted in two batches is refused, and the promoted set is left as it was.
            other = art / 'batches' / 'batch-02.json'
            other.write_text(json.dumps({'version': 1, 'name': 'batch-02', 'card': None, 'gold': '', 'icons': [
                {'did': '0x6001415', 'final': 'final/0x06001416.png', 'accepted': True}]}))
            with self.assertRaisesRegex(ValueError, 'more than one place'):
                icons.promote(art, [manifest, other], 'ghi789', source)
            self.assertEqual(icons.validate_source(source, released=False)['authored_revision'], 3)
            backup = source.with_name(source.name + '.previous')
            self.assertFalse(backup.exists())
            # A promotion interrupted after moving the old set aside: the next run restores it before
            # anything else, so the revision continues and nothing is lost.
            source.rename(backup)
            self.assertEqual(icons.promote(art, [manifest], 'def456', source)['authored_revision'], 3)
            self.assertFalse(backup.exists())

    def test_a_promotion_takes_every_batch_and_refuses_to_drop_promoted_icons(self):
        # #4110: promoting only the new batch's manifest once rewrote provenance.json without every earlier icon.
        with tempfile.TemporaryDirectory() as directory:
            art = Path(directory) / 'remastered-icons'
            (art / 'batches').mkdir(parents=True)
            (art / 'final').mkdir()
            for index, did in enumerate(('06001415', '06001416')):
                Image.new('RGBA', (64, 64), (90, 60, 30, 255)).save(art / 'final' / f'0x{did}.png')
                (art / 'batches' / f'batch-0{index + 1}.json').write_text(json.dumps(
                    {'version': 1, 'name': f'batch-0{index + 1}', 'card': None, 'gold': '',
                     'icons': [{'did': f'0x{did}', 'final': f'final/0x{did}.png', 'accepted': True}]}))
            source = Path(directory) / 'SourceArt'
            # Naming no manifest takes every batch in the folder.
            first = icons.promote(art, [], 'abc123', source)
            self.assertEqual([entry['did'] for entry in first['textures']], ['06001415', '06001416'])
            self.assertEqual(len(first['source_files']), 2)
            before = (source / 'provenance.json').read_bytes()
            # Only the newest batch: refused with the count, and the promoted set is left as it was.
            with self.assertRaisesRegex(ValueError, r'drop 1 of the 2 icons already promoted \(06001415\)'):
                icons.promote(art, [art / 'batches' / 'batch-02.json'], 'def456', source)
            self.assertEqual((source / 'provenance.json').read_bytes(), before)
            self.assertTrue((source / '06001415.png').is_file())
            # The command line refuses it the same way.
            with self.assertRaisesRegex(SystemExit, 'drop 1 of the 2'):
                with mock.patch.object(icons, 'SOURCE', source):
                    icons.main(['promote', str(art), str(art / 'batches' / 'batch-02.json'),
                                '--source-revision', 'def456'])
            self.assertEqual((source / 'provenance.json').read_bytes(), before)
            # After an interrupted promotion (the set moved aside), a refusal leaves the backup where it is.
            backup = source.with_name(source.name + '.previous')
            source.rename(backup)
            with self.assertRaisesRegex(ValueError, 'drop 1 of the 2'):
                icons.promote(art, [art / 'batches' / 'batch-02.json'], 'def456', source)
            self.assertFalse(source.exists())
            self.assertEqual((backup / 'provenance.json').read_bytes(), before)
            backup.rename(source)
            # An icon withdrawn on purpose (no longer accepted) goes only with allow_drop.
            manifest = art / 'batches' / 'batch-01.json'
            data = json.loads(manifest.read_text())
            data['icons'][0]['accepted'] = False
            manifest.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, 'drop 1'):
                icons.promote(art, [], 'def456', source)
            withdrawn = icons.promote(art, [], 'def456', source, allow_drop=True)
            self.assertEqual([entry['did'] for entry in withdrawn['textures']], ['06001416'])
            self.assertEqual(withdrawn['authored_revision'], 2)

    def test_a_spell_batch_icon_is_also_its_spell_usage_provider(self):
        # The spell icons were promoted for the item role alone, so every spell surface showed Restored art.
        with tempfile.TemporaryDirectory() as directory:
            art = Path(directory) / 'remastered-icons'
            (art / 'batches').mkdir(parents=True)
            (art / 'final').mkdir()
            for did, kind in (('06001415', 'item'), ('06001382', 'spell')):
                Image.new('RGBA', (64, 64), (90, 60, 30, 255)).save(art / 'final' / f'0x{did}.png')
                (art / 'batches' / f'batch-{kind}.json').write_text(json.dumps(
                    {'version': 1, 'name': f'batch-{kind}', 'kind': kind, 'card': None, 'gold': '',
                     'icons': [{'did': f'0x{did}', 'final': f'final/0x{did}.png', 'accepted': True}]}))
            source = Path(directory) / 'SourceArt'
            promoted = icons.promote(art, [], 'abc123', source)
            self.assertEqual({entry['did']: entry.get('spell', False) for entry in promoted['textures']},
                             {'06001415': False, '06001382': True})
            for entry in promoted['textures']:
                entry['texture'] = {'file': icons.texture_name(entry['did']) + '.uasset', 'sha256': 'd' * 64, 'size': 9}
            (source / 'provenance.json').write_text(json.dumps(promoted))
            records, _ = icons.build_specs(source)
            self.assertEqual({record.target_key for record in records},
                             {_icon_key(0x06001415), _icon_key(0x06001382), _icon_key(0x06001382, 'spell')})
            spell = next(record for record in records if record.target_key == _icon_key(0x06001382, 'spell'))
            self.assertEqual(spell.paths, (icons.texture_path('06001382'),))


class RenameRetryTest(unittest.TestCase):
    def test_a_briefly_held_folder_is_renamed_once_it_is_let_go(self):
        # A virus scanner reading the new PNGs held the staging folder and Windows refused the swap (WinError 5).
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory) / 'staging'
            folder.mkdir()
            real_rename = Path.rename
            refusals = iter([PermissionError(5, 'Access is denied')] * 2)

            def held_rename(path, target):
                refusal = next(refusals, None)
                if refusal:
                    raise refusal
                return real_rename(path, target)

            with mock.patch.object(Path, 'rename', held_rename), mock.patch.object(icons.time, 'sleep'):
                icons._rename(folder, Path(directory) / 'live')
            self.assertTrue((Path(directory) / 'live').is_dir())


def _provenance(icons_by_did):
    return {'asset_id': icons.ASSET_ID, 'provenance': 'ProjectAuthored', 'spdx_license': 'MIT', 'authors': ['x'],
            'authored_revision': 1, 'textures': icons_by_did}


class ReleaseTest(unittest.TestCase):
    """Release pins each new texture by hash and size and copies it into art-lab; nothing else moves."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        self.source, self.assets, self.art = root / 'SourceArt', root / 'Content', root / 'art-lab'
        for path in (self.source, self.assets, self.art / '.git', self.art / 'source/assets/remastered-icons'):
            path.mkdir(parents=True)
        pinned = {'file': 'T_Icon_06001415.uasset', 'sha256': 'e' * 64, 'size': 3}
        (self.source / 'provenance.json').write_text(json.dumps(_provenance([
            {'did': '06001415', 'file': '06001415.png', 'sha256': 'a' * 64, 'texture': pinned},
            {'did': '06001416', 'file': '06001416.png', 'sha256': 'b' * 64}])))
        self.packages = {'T_Icon_06001416.uasset': b'scrubbed icon'}
        (self.source / '06001416.png').write_bytes(b'png')
        os.utime(self.source / '06001416.png', (1_000_000, 1_000_000))  # promoted, then imported from
        for name, data in self.packages.items():
            (self.assets / name).write_bytes(data)

    def release(self):
        return icons.release(self.art, source=self.source, folder=self.assets)

    def test_new_textures_are_pinned_and_copied_and_released_ones_are_left_alone(self):
        self.assertEqual(self.release(), list(self.packages))
        manifest = icons.validate_source(self.source)
        new = manifest['textures'][1]
        self.assertEqual(new['texture'], {'file': 'T_Icon_06001416.uasset', 'size': len(b'scrubbed icon'),
                                          'sha256': hashlib.sha256(b'scrubbed icon').hexdigest()})
        self.assertEqual(manifest['textures'][0]['texture']['sha256'], 'e' * 64)
        for name, data in self.packages.items():
            self.assertEqual((self.art / icons.RELEASE / name).read_bytes(), data)
        self.assertEqual(self.release(), [])
        self.assertEqual(icons._payloads(manifest), [])

    def test_a_texture_that_still_names_this_checkout_is_refused(self):
        unscrubbed = ('RelativeFilename ' + icons.ROOT.as_posix().upper() + '/ue/SourceArt/x.png').encode('utf-16-le')
        (self.assets / 'T_Icon_06001416.uasset').write_bytes(unscrubbed)
        with self.assertRaisesRegex(ValueError, '--scrub'):
            self.release()
        self.assertNotIn('texture', icons.validate_source(self.source, released=False)['textures'][1])

    def test_a_missing_import_is_refused(self):
        (self.assets / 'T_Icon_06001416.uasset').unlink()
        with self.assertRaisesRegex(ValueError, 'not imported'):
            self.release()

    def test_a_texture_older_than_its_payload_is_refused(self):
        # The icon was repainted and promoted, but the texture on disk is the one fetched before: not imported.
        os.utime(self.assets / 'T_Icon_06001416.uasset', (500_000, 500_000))
        with self.assertRaisesRegex(ValueError, 'older than its payload'):
            self.release()
        self.assertEqual(list((self.art / icons.RELEASE).iterdir()), [])

if __name__ == '__main__':
    unittest.main()
