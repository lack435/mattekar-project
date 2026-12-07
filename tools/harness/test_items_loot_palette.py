"""An item's loot palette for the item studio (tools/items/loot_palette.py, #3208): which weenie's palette ids
compose it, the shade @ci would use, and datpipe's answer or refusal passed on. datpipe's composition itself is
its item-palette-self-test."""
import json
import subprocess
import unittest
from unittest import mock

from tools import ace_world
from tools.items import loot_palette

HAMMER = 0x0200014E
BASE = 0x04000BEF
TABLE = 0x10000140


def weenie(wcid, setup=HAMMER, palette_base=BASE, clothing_base=TABLE, **rest):
    entry = {'wcid': wcid, 'classname': f'hammer{wcid}', 'name': f'Hammer {wcid}', 'setup': setup, **rest}
    if palette_base is not None:
        entry['palette_base'] = palette_base
    if clothing_base is not None:
        entry['clothing_base'] = clothing_base
    return entry


# 31151 and 359 share the common pair; 2018 another table; 500 has no ClothingBase; 600 draws another Setup.
WEENIES = [weenie(359, shade=0.25), weenie(2018, clothing_base=0x10000999), weenie(31151),
           weenie(500, clothing_base=None), weenie(600, setup=0x02000001)]


class ChooseWeenieTest(unittest.TestCase):
    def test_the_pair_most_weenies_share_and_its_lowest_wcid(self):
        self.assertEqual(loot_palette.choose_weenie(WEENIES, HAMMER)['wcid'], 359)

    def test_a_wcid_picks_its_own_weenie(self):
        self.assertEqual(loot_palette.choose_weenie(WEENIES, HAMMER, wcid=2018)['clothing_base'], 0x10000999)

    def test_no_clothing_base_means_no_loot_palette(self):
        with self.assertRaisesRegex(LookupError, 'no loot'):
            loot_palette.choose_weenie(WEENIES, 0x02000002)
        with self.assertRaisesRegex(LookupError, 'no loot'):
            loot_palette.choose_weenie(WEENIES, HAMMER, wcid=500)
        with self.assertRaisesRegex(LookupError, 'no weenie 7'):
            loot_palette.choose_weenie(WEENIES, HAMMER, wcid=7)


class ComposeTest(unittest.TestCase):
    def setUp(self):
        patcher = mock.patch.object(ace_world, 'load_index', return_value=(WEENIES, 'dump', False))
        patcher.start()
        self.addCleanup(patcher.stop)
        self.calls = []

    def run_datpipe(self, returncode=0, stdout='', stderr=''):
        def run(command, **_):
            self.calls.append(command)
            return subprocess.CompletedProcess(command, returncode, stdout, stderr)
        return run

    def test_datpipe_composes_with_the_weenies_ids_and_shade(self):
        answer = json.dumps({'palette_base': '0x04000BEF', 'colors': [1, 2]})
        composed = loot_palette.compose(HAMMER, 14, run=self.run_datpipe(stdout=answer))
        self.assertEqual(self.calls[0][-6:], ['item-palette', '0x04000BEF', '0x10000140', '14', '0.25', '0x0200014E'])
        self.assertEqual((composed['wcid'], composed['name'], composed['colors']), (359, 'Hammer 359', [1, 2]))
        loot_palette.compose(HAMMER, 14, shade=0.0, run=self.run_datpipe(stdout=answer))
        self.assertEqual(self.calls[1][-2], '0.0')

    def test_a_weenie_without_a_shade_takes_zero(self):
        loot_palette.compose(HAMMER, 14, wcid=31151, run=self.run_datpipe(stdout='{}'))
        self.assertEqual(self.calls[0][-2], '0.0')

    def test_the_texture_changes_are_for_the_drawn_setup_even_through_another_setups_weenie(self):
        loot_palette.compose(HAMMER, 14, wcid=600, run=self.run_datpipe(stdout='{}'))
        self.assertEqual(self.calls[0][-1], '0x0200014E')

    def test_the_templates_come_from_the_weenies_clothing_table(self):
        answer = json.dumps({'templates': [{'id': 14}]})
        listed = loot_palette.templates(HAMMER, wcid=2018, run=self.run_datpipe(stdout=answer))
        self.assertEqual(self.calls[0][-2:], ['item-palette-templates', '0x10000999'])
        self.assertEqual((listed['wcid'], listed['templates']), (2018, [{'id': 14}]))

    def test_the_texture_changes_alone_come_from_the_weenies_clothing_table_on_the_drawn_setup(self):
        answer = json.dumps({'texture_changes': [{'part': 0, 'old': 1, 'new': 2}]})
        changes = loot_palette.texture_changes(HAMMER, wcid=2018, run=self.run_datpipe(stdout=answer))
        self.assertEqual(self.calls[0][-3:], ['item-texture-changes', '0x10000999', '0x0200014E'])
        self.assertEqual((changes['wcid'], changes['texture_changes']), (2018, [{'part': 0, 'old': 1, 'new': 2}]))

    def test_a_refusal_and_a_bad_shade_are_value_errors(self):
        with self.assertRaisesRegex(ValueError, 'has no palette template 999'):
            loot_palette.compose(HAMMER, 999, run=self.run_datpipe(
                1, stderr='clothing table 0x10000140 has no palette template 999 (it has 2, 14)'))
        with self.assertRaisesRegex(ValueError, 'outside 0..1'):
            loot_palette.compose(HAMMER, 14, shade=1.5, run=self.run_datpipe(stdout='{}'))
        self.assertEqual(len(self.calls), 1)


if __name__ == '__main__':
    unittest.main()
