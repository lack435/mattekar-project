"""Remastered item batch manifests (tools/items/batch.py): items, stages and edits."""
import json
import os
import tempfile
import unittest

from tools.items import batch, pipeline


class ItemBatchTest(unittest.TestCase):
    def make(self):
        return batch.new('batch-01', [('0x02000125', 'battle-axe', 'Battle Axe'), ('0x0200017c', 'wand', 'Wand')])

    def test_items_start_at_spec_and_advance_through_the_stages(self):
        manifest = self.make()
        wand = manifest['items'][1]
        self.assertEqual(wand['setup_id'], '0x0200017C')
        self.assertEqual(batch.stage(wand), 'spec')
        batch.set_fields(manifest, '0x0200017C', ['spec=specs/wand.json', 'concept=concepts/wand/v3.png'])
        self.assertEqual(batch.stage(wand), 'meshy')
        batch.set_fields(manifest, '0x0200017c', ['meshy=meshy/wand/r1', 'payload=wand', 'accepted=true'])
        self.assertEqual(batch.stage(wand), 'done')
        self.assertIn('wand', batch.summary(manifest))

    def test_studio_lists_only_items_without_a_payload_or_candidate(self):
        manifest = self.make()
        accepted = {'version': 1, 'items': [{'setup_id': '0x02000125', 'directory': 'battle-axe'}]}
        candidates = {'version': 1, 'items': []}
        catalog, added = batch.retail_rows(manifest, accepted, candidates)
        self.assertEqual(added, ['0x0200017C'])
        self.assertEqual(catalog['items'], [{'setup_id': '0x0200017C', 'directory': 'wand', 'batch': 'batch-01',
                                             'retail': True}])
        # Run again, it adds nothing; a candidate written later replaces the retail row by Setup.
        self.assertEqual(batch.retail_rows(manifest, accepted, catalog)[1], [])
        # The studio looks items up by slug, so a slug another Setup registered is refused.
        taken = {'version': 1, 'items': [{'setup_id': '0x02000999', 'directory': 'wand'}]}
        with self.assertRaises(ValueError):
            batch.retail_rows(manifest, accepted, taken)
        # Even when the item's own Setup also holds that slug in the other catalog.
        own = {'version': 1, 'items': [{'setup_id': '0x0200017C', 'directory': 'wand'}]}
        with self.assertRaises(ValueError):
            batch.retail_rows(manifest, own, taken)

    def test_tier_and_charms_are_checked(self):
        manifest = self.make()
        item = batch.set_fields(manifest, '0x02000125', ['tier=endgame', 'charms=true'])
        self.assertEqual((item['tier'], item['charms']), ('endgame', True))
        self.assertEqual(batch.set_fields(manifest, '0x02000125', ['slug=battle-axe-two'])['slug'], 'battle-axe-two')
        for bad in (['tier=mythic'], ['charms=yes'], ['colour=red'], ['spec'], ['slug=Battle Axe']):
            with self.assertRaises(ValueError):
                batch.set_fields(manifest, '0x02000125', bad)

    def test_meshy_input_decides_which_api_runs_are_allowed(self):
        manifest = self.make()
        with self.assertRaises(ValueError):
            batch.set_fields(manifest, '0x02000125', ['meshy_input=single'])
        with self.assertRaises(ValueError):  # not chosen yet
            batch.check_meshy_images(manifest, '0x02000125', ['front.png', 'side.png'])
        batch.set_fields(manifest, '0x02000125', ['meshy_input=threequarter'])
        batch.check_meshy_images(manifest, '0x02000125', ['threequarter.png'])
        with self.assertRaises(ValueError):
            batch.check_meshy_images(manifest, '0x02000125', ['front.png', 'side.png'])
        batch.set_fields(manifest, '0x02000125', ['meshy_input=multiview'])
        batch.check_meshy_images(manifest, '0x02000125', ['front.png', 'side.png'])
        for images in (['front.png'], ['a.png'] * 5):
            with self.assertRaises(ValueError):
                batch.check_meshy_images(manifest, '0x02000125', images)
        batch.set_fields(manifest, '0x0200017C', ['meshy_input=workspace'])
        with self.assertRaises(ValueError):
            batch.check_meshy_images(manifest, '0x0200017c', ['threequarter.png'])
        self.assertIn('multiview', batch.summary(manifest))

    def test_a_lod_that_misses_its_budget_is_flagged(self):
        # The Waaika's budget LOD stopped at 3914 of 3000 triangles and collapsed; gems add a few dozen.
        report = {'lods': [{'tris': 12031, 'budget': 12000}, {'tris': 3914, 'budget': 3000}]}
        warnings = pipeline.lod_warnings(report)
        self.assertEqual(len(warnings), 1)
        self.assertIn('--budget', warnings[0])
        self.assertEqual(pipeline.lod_warnings({'lods': [{'tris': 3031, 'budget': 3000}, {'tris': 2999}]}), [])

    def test_bad_ids_slugs_and_duplicates_are_refused(self):
        manifest = self.make()
        with self.assertRaises(ValueError):
            batch.add_item(manifest, '0x01000125', 'axe', 'Axe')
        with self.assertRaises(ValueError):
            batch.add_item(manifest, '0x02000126', 'Battle Axe', 'Axe')
        with self.assertRaises(ValueError):
            batch.add_item(manifest, '0x02000125', 'axe-two', 'Axe')
        with self.assertRaises(ValueError):
            batch.set_fields(manifest, '0x02000999', ['spec=x'])

    def test_slugs_stay_unique_because_they_name_payload_directories(self):
        manifest = self.make()
        with self.assertRaises(ValueError):
            batch.add_item(manifest, '0x02000126', 'wand', 'Second Wand')
        with self.assertRaises(ValueError):
            batch.set_fields(manifest, '0x02000125', ['slug=wand'])
        batch.set_fields(manifest, '0x0200017C', ['slug=wand'])  # its own slug is fine
        catalog = {'version': 1, 'items': [
            {'setup_id': '0x02000105', 'directory': 'battle-axe', 'alias_of': '0x02000125'},
            {'setup_id': '0x02000125', 'directory': 'battle-axe'}]}
        # An alias (even one with a lower id) never counts as the Setup that produces the payload.
        self.assertEqual(pipeline.payload_owner(catalog, 'battle-axe'), '0x02000125')
        self.assertIsNone(pipeline.payload_owner(catalog, 'wand'))


class MeshyFetchTest(unittest.TestCase):
    def test_a_failed_download_leaves_no_run(self):
        from pathlib import Path
        from unittest import mock
        from tools.items import meshy_api

        def broken(task, out_dir):
            os.makedirs(out_dir, exist_ok=True)
            open(os.path.join(out_dir, 'model.glb'), 'w').close()
            raise OSError('connection dropped')

        with tempfile.TemporaryDirectory() as root, \
                mock.patch.object(pipeline, 'ROOT', Path(root)), \
                mock.patch.object(meshy_api, 'get', return_value={'status': 'SUCCEEDED'}), \
                mock.patch.object(meshy_api, 'download', side_effect=broken):
            with self.assertRaises(OSError):
                pipeline.main(['meshy-fetch', '0x02000AF6', 'task'])
            self.assertEqual(list((Path(root) / 'out' / 'items' / '0x02000AF6' / 'meshy').glob('r*')), [])


class ItemBatchCliTest(unittest.TestCase):
    def test_new_never_overwrites_and_commands_need_their_arguments(self):
        with tempfile.TemporaryDirectory() as root:
            path = os.path.join(root, 'batch-01.json')
            pipeline.main(['batch', 'new', path, '--name', 'batch-01', '0x02000125:battle-axe'])
            with open(path, encoding='utf-8') as handle:
                saved = handle.read()
            for argv in (['batch', 'new', path, '--name', 'batch-01', '0x0200017C:wand'],
                         ['batch', 'new', os.path.join(root, 'other.json'), '0x0200017C:wand'],
                         ['batch', 'set', path, '0x02000125'],
                         ['batch', 'card', path, 'ninety'],
                         ['batch', 'card', path, '0']):
                with self.assertRaises(SystemExit):
                    pipeline.main(argv)
            with open(path, encoding='utf-8') as handle:
                self.assertEqual(handle.read(), saved)
            pipeline.main(['batch', 'card', path, '93'])
            with open(path, encoding='utf-8') as handle:
                self.assertEqual(json.load(handle)['card'], 93)

    def test_meshy_refuses_before_spending_credits(self):
        with tempfile.TemporaryDirectory() as root:
            path = os.path.join(root, 'batch-01.json')
            pipeline.main(['batch', 'new', path, '--name', 'batch-01', '0x02000125:battle-axe'])
            for choice in ('', 'workspace'):
                if choice:
                    pipeline.main(['batch', 'set', path, '0x02000125', f'meshy_input={choice}'])
                with self.assertRaises(SystemExit) as refused:
                    pipeline.main(['meshy', path, '0x02000125', 'threequarter.png'])
                self.assertIn('meshy_input' if not choice else 'workspace', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
