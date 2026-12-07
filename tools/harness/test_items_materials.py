"""Materials (#4293): an armour or clothing world model drawn in other textures takes one payload per texture set.
The item key grammar, a weenie's texture changes as a set, the registration row a material payload writes, and the
places that must see a material's payload directory (release, batch manifests)."""
import json
import tempfile
import unittest
from argparse import Namespace
from pathlib import Path
from unittest import mock

from tools.items import batch, materials, payload_store, pipeline

COIF = '0x02000268'
LEATHER = {'0x05000EC2': '0x05000EC9', '0x05000EC3': '0x05000EC8'}
OWN_ROW = {'setup_id': COIF, 'directory': 'coif-chainmail', 'batch': 'armour-batch-01', 'materials': []}


def payload_args(**overrides):
    return Namespace(**{'batch': '', 'finish_surface': [], 'materials': False, **overrides})


class MaterialKeyTest(unittest.TestCase):
    def test_a_key_names_a_setup_and_optionally_a_material(self):
        self.assertEqual(materials.parse_key('0x02000268'), (COIF, COIF, ''))
        self.assertEqual(materials.parse_key('0X0200026a@studded-leather'),
                         ('0x0200026A@studded-leather', '0x0200026A', 'studded-leather'))
        for text in ('0x05000EC2', '0x02000268@', '0x02000268@Leather', '0x02000268@a--b', '0x0200026'):
            with self.assertRaises(ValueError, msg=text):
                materials.parse_key(text)

    def test_a_weenies_texture_changes_are_its_set_without_the_no_ops(self):
        # The scalemail basinet's clothing base sends one change and one no-op.
        changes = [{'part': 0, 'old': 0x05000EC2, 'new': 0x05000EC2}, {'part': 0, 'old': 0x05000EC3, 'new': 0x05000EC6}]
        self.assertEqual(materials.texture_set(changes), {'0x05000EC3': '0x05000EC6'})
        self.assertEqual(materials.retexture_argument(LEATHER), '0x05000EC2=0x05000EC9,0x05000EC3=0x05000EC8')

    def test_changes_that_draw_the_setups_own_textures_are_not_a_material(self):
        with self.assertRaises(ValueError):
            materials.texture_set([{'old': 0x05000EC2, 'new': 0x05000EC2}])
        with self.assertRaises(ValueError):
            materials.texture_set([{'old': 0x05000EC2, 'new': 0x05000EC9}, {'old': 0x05000EC2, 'new': 0x05000EC4}])


class MaterialRowTest(unittest.TestCase):
    def test_a_material_registers_on_its_setups_own_row(self):
        row = materials.with_material(OWN_ROW, 'coif-leather', LEATHER, 'armour-batch-01')
        self.assertEqual(row['directory'], 'coif-chainmail')
        self.assertEqual(row['materials'], [{'directory': 'coif-leather', 'textures': LEATHER,
                                             'batch': 'armour-batch-01'}])
        # Rewritten for the same texture set under another name, it replaces the old entry.
        renamed = materials.with_material(row, 'coif-hide', LEATHER, '')
        self.assertEqual([entry['directory'] for entry in renamed['materials']], ['coif-hide'])
        scale = materials.with_material(renamed, 'coif-scale', {'0x05000EC3': '0x05000EC6'}, '')
        self.assertEqual([entry['directory'] for entry in scale['materials']], ['coif-hide', 'coif-scale'])
        with self.assertRaises(ValueError):
            materials.with_material(OWN_ROW, 'coif-bad', {'0x08000513': '0x05000EC9'}, '')

    def test_the_pipeline_writes_a_material_onto_the_accepted_row(self):
        catalog = {'version': 1, 'items': [OWN_ROW]}
        empty = {'version': 1, 'items': []}
        with mock.patch.object(pipeline, 'read_material', return_value=LEATHER):
            row = pipeline.payload_row(COIF, 'coif-leather', 'leather', payload_args(batch='armour-batch-01'),
                                       catalog, catalog, empty)
            self.assertEqual(row['materials'][0]['textures'], LEATHER)
            # Refused: a Setup without its own payload, its own directory, another Setup's material.
            with self.assertRaises(SystemExit):
                pipeline.payload_row(COIF, 'coif-leather', 'leather', payload_args(), empty, empty, empty)
            with self.assertRaises(SystemExit):
                pipeline.payload_row(COIF, 'coif-chainmail', 'leather', payload_args(), catalog, catalog, empty)
            other = {'version': 1, 'items': [OWN_ROW, {'setup_id': '0x020000D3', 'directory': 'cap',
                                                       'materials': [{'directory': 'coif-leather', 'textures': LEATHER}]}]}
            with self.assertRaises(SystemExit):
                pipeline.payload_row(COIF, 'coif-leather', 'leather', payload_args(), other, other, empty)

    def test_the_setups_own_payload_keeps_its_materials_through_a_refit(self):
        accepted = {'version': 1, 'items': [materials.with_material(OWN_ROW, 'coif-leather', LEATHER, '')]}
        empty = {'version': 1, 'items': []}
        refit = pipeline.payload_row(COIF, 'coif-chainmail', '', payload_args(), accepted, accepted, empty)
        self.assertEqual(refit['materials'], accepted['items'][0]['materials'])
        first = pipeline.payload_row('0x020000D9', 'horned-helm', '', payload_args(materials=True), empty, empty, empty)
        self.assertEqual(first['materials'], [])
        plain = pipeline.payload_row('0x02000125', 'battle-axe', '', payload_args(), empty, empty, empty)
        self.assertNotIn('materials', plain)


class MaterialPayloadDirectoryTest(unittest.TestCase):
    def test_release_sees_a_materials_payload_directory(self):
        with tempfile.TemporaryDirectory() as root:
            items = Path(root)
            row = materials.with_material(OWN_ROW, 'coif-leather', LEATHER, '')
            (items / 'registrations.json').write_text(json.dumps({'version': 1, 'items': [row]}), encoding='utf-8')
            self.assertEqual(payload_store.registered(items), {'coif-chainmail', 'coif-leather'})

    def test_a_batch_holds_a_material_beside_its_setup_and_studies_only_the_setup(self):
        manifest = batch.new('armour-batch-01', [('0x02000268', 'coif-chainmail', 'Chainmail Coif'),
                                                 ('0x02000268@leather', 'coif-leather', 'Leather Cowl')])
        batch.set_fields(manifest, '0x02000268@leather', ['meshy_input=threequarter'])
        self.assertEqual(manifest['items'][1]['meshy_input'], 'threequarter')
        catalog, added = batch.retail_rows(manifest, {'version': 1, 'items': []}, {'version': 1, 'items': []})
        self.assertEqual(added, [COIF])
        with self.assertRaises(ValueError):
            batch.add_item(manifest, '0x02000268@Leather', 'coif-hide', 'Hide')


if __name__ == '__main__':
    unittest.main()
