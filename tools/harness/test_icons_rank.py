"""Picking the next Remastered icons: the ACE dump parse, the visibility ranking, recolour families, taking a batch
and the status report (tools/icons/rank.py, pipeline.py)."""
import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path
from unittest import mock

try:
    import numpy  # noqa: F401
    from PIL import Image, ImageDraw
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:  # outside the guard: a broken project import must fail, not skip
    from tools.icons import batch, pipeline, rank

# Weenies: 10 an arrow two vendors stock, 11 a second arrow, 12 a stuck sign, 13 a creature, 14 a chest (stuck),
# 15 an untyped weenie, 16 an item with a chrome icon. A boolean is a raw byte: 0x01 true, '\0' false.
DUMP = '\n'.join([
    "INSERT INTO `weenie_properties_d_i_d` VALUES (1,10,8,100667622),(2,11,8,100667622),(3,12,8,100667623),"
    "(4,13,8,100667624),(5,14,8,100667625),(6,15,8,100667626),(7,16,8,100667627),(8,10,1,33554433),"
    "(9,11,7,268435618);",
    "INSERT INTO `weenie_properties_string` VALUES (1,10,1,'Arrow'),(2,11,1,'Deadly Arrow'),(3,12,1,'Tusker\\'s Sign'),"
    "(4,10,16,'a long description');",
    "INSERT INTO `weenie_properties_int` VALUES (1,10,1,256),(2,11,1,256),(3,12,1,8192),(4,13,1,16),(5,14,1,512),"
    "(6,16,1,128);",
    "INSERT INTO `weenie_properties_bool` VALUES (1,12,1,'\x01'),(2,14,1,'\x01'),(3,10,1,'\\0'),(4,11,22,'\x01');",
    "INSERT INTO `weenie_properties_create_list` VALUES (1,900,4,10,0,0,0,0,0),(2,901,4,10,0,0,0,0,0),"
    "(3,902,2,11,0,0,0,0,0);",
    "INSERT INTO `weenie` VALUES (10,'arrow',5,'2005-02-09 10:00:00');",
]) + '\n'


def icon(colour, shape='bar'):
    image = Image.new('RGBA', (32, 32), (255, 255, 255, 0))
    draw = ImageDraw.Draw(image)
    if shape == 'bar':
        draw.rectangle([4, 12, 27, 19], fill=colour)
        draw.rectangle([4, 12, 9, 19], fill=tuple(channel // 3 for channel in colour[:3]) + (255,))  # shading
    else:
        draw.ellipse([6, 6, 25, 25], fill=colour)
    return image


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
class RankTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def write_dump(self):
        path = self.folder / 'ACE-World-Database-v1.sql'
        path.write_text(DUMP, encoding='utf-8')
        return path

    def test_carried_items_are_scored_by_vendors_and_definitions(self):
        weenies = rank.parse(self.write_dump())
        self.assertEqual(weenies[10], {'icon': 0x060010E6, 'name': 'Arrow', 'type': 256, 'vendors': 2, 'stuck': False,
                                       'clothing_base': 0})
        self.assertEqual(weenies[11]['clothing_base'], 0x100000A2)
        self.assertTrue(weenies[12]['stuck'])
        self.assertEqual(weenies[12]['name'], "Tusker's Sign")
        icons = {}
        for did in range(0x060010E6, 0x060010EC):
            path = self.folder / f'{did:08X}.png'
            icon((120, 90, 60, 255)).save(path)
            icons[f'0x{did:08X}'] = path
        ranked = rank.rank(weenies, icons, excluded={'0x060010EB'})
        # Only the arrows' icon is carried: the sign and chest are stuck, then a creature, an untyped weenie
        # and a chrome icon. Two vendors and two definitions: 2 x 3 + 2.
        self.assertEqual(ranked, [{'did': '0x060010E6', 'score': 8, 'vendors': 2, 'weenies': 2,
                                   'names': ['Arrow', 'Deadly Arrow']}])

    def test_a_clothing_tables_palette_icons_count_as_icons_of_its_items(self):
        # #3992: a looted or dyed copy shows its palette template's icon, so the Deadly Arrow's ClothingTable icons
        # rank as its icons (one definition each, no vendors); its own default icon is not counted twice, and a
        # table no weenie uses adds nothing.
        weenies = rank.parse(self.write_dump())
        icons = {}
        for did in (0x060010E6, 0x060010EC, 0x060010ED):
            icons[f'0x{did:08X}'] = self.folder / f'{did:08X}.png'
            icon((120, 90, 60, 255)).save(icons[f'0x{did:08X}'])
        listing = {'tables': [
            {'clothing_base': 0x100000A2, 'templates': [{'template': 4, 'icon': 0x060010E6},
                                                        {'template': 14, 'icon': 0x060010EC},
                                                        {'template': 21, 'icon': 0x060010EC}]},
            {'clothing_base': 0x100000A3, 'templates': [{'template': 4, 'icon': 0x060010ED}]}]}
        clothing = rank.clothing_icons(listing)
        self.assertEqual(clothing, {0x100000A2: [0x060010E6, 0x060010EC, 0x060010EC], 0x100000A3: [0x060010ED]})
        self.assertEqual(rank.rank(weenies, icons, clothing=clothing), [
            {'did': '0x060010E6', 'score': 8, 'vendors': 2, 'weenies': 2, 'names': ['Arrow', 'Deadly Arrow']},
            {'did': '0x060010EC', 'score': 1, 'vendors': 0, 'weenies': 1, 'names': ['Deadly Arrow']}])

    def test_spell_icons_are_ranked_by_the_spells_using_them_and_named_by_family(self):
        table = {'spells': [{'name': 'Strength Other I', 'icon': 0x06001370}, {'name': 'Strength Self VI', 'icon': 0x06001370},
                            {'name': 'Incantation of Strength Self', 'icon': 0x06001370},
                            {'name': 'Flame Bolt I', 'icon': 0x06001371}, {'name': 'No icon', 'icon': 0}]}
        icons = {}
        for did in ('0x06001370', '0x06001371'):
            icons[did] = self.folder / f'{did}.png'
            icon((120, 90, 60, 255)).save(icons[did])
        self.assertEqual(rank.spells(table, icons), [
            {'did': '0x06001370', 'score': 3, 'names': ['Strength', 'Incantation of Strength']},
            {'did': '0x06001371', 'score': 1, 'names': ['Flame Bolt']}])
        self.assertEqual([row['did'] for row in rank.spells(table, icons, excluded={'0x06001370'})], ['0x06001371'])

    def test_character_icons_come_in_the_windows_order_and_a_shared_icon_once(self):
        listing = {'skills': [{'id': 6, 'name': 'Melee Defense', 'icon': 0x06000165}],
                   'attributes': [{'id': 1, 'name': 'Strength', 'icon': 0x060002C8}],
                   'vitals': [{'id': 1, 'name': 'Max_Health', 'icon': 0x06004C3B},
                              {'id': 2, 'name': 'Health', 'icon': 0x06004C3B}]}
        icons = {did: self.folder / f'{did}.png' for did in ('0x06000165', '0x060002C8', '0x06004C3B')}
        self.assertEqual(rank.character(listing, icons), [
            {'did': '0x060002C8', 'score': 0, 'names': ['Strength']},
            {'did': '0x06004C3B', 'score': 0, 'names': ['Max Health', 'Health']},
            {'did': '0x06000165', 'score': 0, 'names': ['Melee Defense']}])
        self.assertEqual([row['did'] for row in rank.character(listing, icons, excluded={'0x060002C8'})],
                         ['0x06004C3B', '0x06000165'])

    def test_recolours_of_one_render_are_a_family_and_other_shapes_are_not(self):
        rows, icons = [], {}
        looks = {'0x06000001': icon((200, 40, 40, 255)), '0x06000002': icon((40, 60, 200, 255)),
                 '0x06000003': icon((200, 40, 40, 255), 'disc'), '0x06000004': icon((40, 200, 40, 255))}
        flat = Image.new('RGBA', (32, 32), (255, 255, 255, 0))
        ImageDraw.Draw(flat).rectangle([4, 12, 27, 19], fill=(90, 90, 90, 255))
        flat.putpixel((20, 15), (200, 200, 200, 255))
        flat.putpixel((5, 18), (200, 200, 200, 255))
        looks['0x06000005'] = flat  # the same outline, shaded differently
        for score, (did, image) in enumerate(looks.items()):
            path = self.folder / f'{did}.png'
            image.save(path)
            icons[did] = path
            rows.append({'did': did, 'score': 100 - score})
        family = rank.families(rows, icons)
        self.assertEqual(family, {'0x06000001': '0x06000001', '0x06000002': '0x06000001', '0x06000004': '0x06000001'})
        # A batch takes three looks: the family whole, in rank order, then the next two.
        self.assertEqual([row['did'] for row in pipeline.take(rows, family, 3)],
                         ['0x06000001', '0x06000002', '0x06000004', '0x06000003', '0x06000005'])


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
class StatusTest(unittest.TestCase):
    def test_status_reports_promoted_icons_each_batch_and_what_is_next(self):
        with tempfile.TemporaryDirectory() as root:
            art = Path(root)
            (art / 'batches').mkdir()
            manifest = batch.new('batch-02', [('0x06000001', ''), ('0x06000002', 'a key'), ('0x06000003', 'a ring')])
            batch.set_fields(manifest, '0x06000003', ['concept=c.png', 'final=f.png', 'accepted=true'])
            pipeline.save_manifest(art / 'batches' / 'batch-02.json', manifest)
            ranked = [{'did': did, 'score': 10 - index, 'names': [f'item {index}']}
                      for index, did in enumerate(['0x06000003', '0x06000009', '0x0600000A'])]
            out = io.StringIO()
            with mock.patch.object(pipeline, 'promoted', return_value=({'0x06000007'}, 3)), \
                    mock.patch.object(pipeline, 'ranking', return_value=(ranked, {})), \
                    contextlib.redirect_stdout(out):
                pipeline.main(['status', '--art', str(art)])
            text = out.getvalue()
            self.assertIn('promoted: 1 icons (authored revision 3)', text)
            self.assertIn('batch-02: 3 icons -- 1 to describe, 1 to generate, 1 accepted, 1 accepted but not promoted',
                          text)
            self.assertIn('ranking: 2 of 3 carried-item icons left', text)
            self.assertIn('0x06000009', text)

    def test_taking_a_batch_writes_its_manifest_with_the_item_names(self):
        with tempfile.TemporaryDirectory() as root:
            art = Path(root)
            (art / 'batches').mkdir()
            ranked = [{'did': '0x06000001', 'score': 9, 'names': ['Arrow']},
                      {'did': '0x06000002', 'score': 8, 'names': ['Deadly Arrow']},
                      {'did': '0x06000003', 'score': 7, 'names': ['Ring']}]
            with mock.patch.object(pipeline, 'promoted', return_value=(set(), 1)), \
                    mock.patch.object(pipeline, 'ranking', return_value=(ranked, {'0x06000001': '0x06000001',
                                                                                  '0x06000002': '0x06000001'})), \
                    mock.patch.object(pipeline, 'retail', return_value=icon((120, 90, 60, 255))), \
                    mock.patch.object(pipeline, 'cmd_contact'), contextlib.redirect_stdout(io.StringIO()):
                pipeline.main(['rank', '--art', str(art), '--take', '5', '--name', 'batch-02'])
            written = json.loads((art / 'batches' / 'batch-02.json').read_text())
            # The family comes whole, its second member derived from the first; the mock gives the ring the same art,
            # so it is a recolour of the arrow too.
            self.assertEqual([(icon['did'], icon['names'], icon['derive_from']) for icon in written['icons']],
                             [('0x06000001', ['Arrow'], ''), ('0x06000002', ['Deadly Arrow'], '0x06000001'),
                              ('0x06000003', ['Ring'], '0x06000001')])


if __name__ == '__main__':
    unittest.main()
