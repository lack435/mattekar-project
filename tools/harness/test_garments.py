"""Worn-clothing tooling (tools/garments, ADR 0056): the survey's join of the clothing-table export with the weenies
(drawn GfxObjs, hairstyle-alternate bodies, materials by texture set, garment groups, hidden parts), and the wear
override (one payload's cuts, garments that could tie, pieces by texture set), and the mail mask (the triangles a box
picks, painted at their UVs)."""
import json
import tempfile
import unittest
import zlib
from pathlib import Path

from tools.garments import mail, survey, wear

FEMALE = 0x0200004E
UNDEAD = 0x02000197
ALTERNATE = 0x02001AA0
BLANK = 0x010001EC
GIRTH_TABLE, COAT_TABLE, ROBE_TABLE, PAINTED_TABLE, SLEEVE_TABLE = 0x10000183, 0x10000284, 0x1000018E, 0x10000999, 0x1000018B


def swap(part, gfxobj, drawn, default=0x01000100, textures=()):
    return {'part': part, 'gfxobj': gfxobj, 'drawn': drawn, 'default_drawn': default + part,
            'textures': [list(pair) for pair in textures]}


EXPORT = {
    'bodies': [{'heritage': 1, 'heritage_name': 'Aluvian', 'sex': 2, 'sex_name': 'Female', 'setup': FEMALE,
                'alternates': [ALTERNATE]}],
    'tables': [
        # The girth and the coat draw one pelvis GfxObj in different textures (two materials).
        {'clothing_base': GIRTH_TABLE, 'palette_templates': [], 'setups': [{'setup': FEMALE, 'part_count': 34, 'swaps': [
            swap(0, 0x0100123C, 0x01001808, textures=[(0x05000BB0, 0x0500009B)])]}]},
        {'clothing_base': COAT_TABLE, 'palette_templates': [], 'setups': [{'setup': FEMALE, 'part_count': 34, 'swaps': [
            swap(0, 0x0100123C, 0x01001808, textures=[(0x05000BB0, 0x05001AF9)]),
            swap(9, 0x0100123A, 0x0100182D)]}]},
        # A robe: pelvis and a leg, with the feet hidden by the blank GfxObj (which draws nothing).
        {'clothing_base': ROBE_TABLE, 'palette_templates': [1], 'setups': [{'setup': FEMALE, 'part_count': 34, 'swaps': [
            swap(0, 0x01001A19, 0x01001A19), swap(1, 0x01001A0D, 0x01001A0D),
            swap(3, BLANK, 0), swap(4, BLANK, 0)]},
            # The same robe on the Undead body: another cut of the same parts.
            {'setup': UNDEAD, 'part_count': 17, 'swaps': [
                swap(0, 0x01001A16, 0x01001A16), swap(1, 0x01001A0D, 0x01001A0D), swap(3, BLANK, 0)]}]},
        # Retextures a part without changing what it draws: not a swap the survey reports.
        # One table draws the forearm GfxObj on both forearms with different textures (two materials, one item).
        {'clothing_base': SLEEVE_TABLE, 'palette_templates': [], 'setups': [{'setup': FEMALE, 'part_count': 34, 'swaps': [
            swap(11, 0x010011F4, 0x0100182B, textures=[(0x05000001, 0x05000002)]),
            swap(14, 0x010011F4, 0x0100182B, textures=[(0x05000001, 0x05000003)])]}]},
        {'clothing_base': PAINTED_TABLE, 'palette_templates': [], 'setups': [{'setup': FEMALE, 'part_count': 34, 'swaps': [
            swap(9, 0x01000109, 0x01000109)]}]},
    ],
}


def weenie(wcid, name, clothing_base, item_type=2):
    return {'wcid': wcid, 'classname': name.lower().replace(' ', '-'), 'name': name, 'clothing_base': clothing_base,
            'item_type': item_type}


WEENIES = [weenie(6043, 'Celdon Girth', GIRTH_TABLE), weenie(6044, 'Brilliant Celdon Girth', GIRTH_TABLE),
           weenie(7000, 'Academy Coat', COAT_TABLE, item_type=4), weenie(6061, 'Gelidite Robe', ROBE_TABLE, item_type=4),
           weenie(40439, 'Pathwarden Robe', ROBE_TABLE, item_type=4),
           dict(weenie(5868, 'Gelidite Lord', ROBE_TABLE, item_type=16), setup=UNDEAD),
           weenie(900, 'Painted Vest', PAINTED_TABLE),
           weenie(6005, 'Koujia Sleeves', SLEEVE_TABLE)]


class SurveyTest(unittest.TestCase):
    def setUp(self):
        self.survey = survey.Survey(EXPORT, WEENIES)

    def test_item_reports_drawn_gfxobj_on_alternate_body(self):
        result = self.survey.item(6043, ALTERNATE, {w['wcid']: w for w in WEENIES})
        self.assertEqual(result['body'], '0x0200004E')
        self.assertEqual(result['parts'], [{'part': 0, 'drawn': '0x01001808', 'table_gfxobj': '0x0100123C',
                                            'materials': 2, 'items_sharing': 3, 'creatures_sharing': 0}])

    def test_users_group_by_texture_set(self):
        materials = self.survey.users(0x01001808, FEMALE)
        self.assertEqual([(m['item_count'], m['items']) for m in materials],
                         [(2, ['Brilliant Celdon Girth', 'Celdon Girth']), (1, ['Academy Coat'])])
        self.assertEqual(materials[1]['parts'], [0])
        self.assertEqual(materials[1]['textures'], [['0x05000BB0', '0x05001AF9']])

    def test_groups_keep_hidden_slots_and_count_creatures(self):
        groups = {tuple(map(tuple, g['parts'])): g for g in self.survey.groups(FEMALE, min_items=1)}
        robe = groups[((0, '0x01001A19'), (1, '0x01001A0D'), (3, 'hidden'), (4, 'hidden'))]
        self.assertEqual((robe['item_count'], robe['creature_count']), (2, 1))

    def test_item_counts_a_two_part_table_once(self):
        result = self.survey.item(6005, FEMALE, {w['wcid']: w for w in WEENIES})
        self.assertEqual([(p['part'], p['materials'], p['items_sharing']) for p in result['parts']], [(11, 2, 1), (14, 2, 1)])

    def test_unchanged_part_is_not_a_swap(self):
        with self.assertRaises(LookupError):
            self.survey.item(900, FEMALE, {w['wcid']: w for w in WEENIES})
        self.assertNotIn('0x01000109', [r['drawn'] for r in self.survey.rank(FEMALE)])

    def test_export_refuses_a_name_datpipe_would_not_write(self):
        with self.assertRaises(ValueError):
            survey.export('dat', Path('out/custom.json'), run=lambda *a, **k: self.fail('datpipe ran'))

    def test_rank_orders_by_items(self):
        ranked = self.survey.rank(FEMALE)
        self.assertEqual(ranked[0]['drawn'], '0x01001808')
        self.assertEqual(ranked[0]['item_count'], 3)


def surface(texture, counts):
    return {'surface': 0x08000001, 'texture': texture, 'changed': False, 'clip_map': False, 'image': 0x06000001,
            'base_palette': 0x0400007E, 'counts': [list(pair) for pair in counts]}


# What datpipe item-palette-ranges lists for the robe table on the female body: the cloth sub-palette paints two
# features (a bright one at 320 and a dark one at 352), the trim one ramp across two ranges' first, and index 5 is the
# wearer's skin. Part 9 is listed by the table but draws what the body already does, so it is not counted by default.
RANGES_LISTING = {
    'clothing_base': ROBE_TABLE, 'setup': FEMALE,
    'parts': [
        {'part': 0, 'gfxobj': 0x01001A19, 'drawn': 0x01001A19,
         'surfaces': [surface(0x05001878, [(5, 10), (330, 60), (360, 20), (650, 10)])]},
        {'part': 1, 'gfxobj': 0x01001A0D, 'drawn': 0x01001A0D, 'surfaces': [surface(0x05001880, [(700, 10)])]},
        {'part': 3, 'gfxobj': BLANK, 'drawn': 0, 'surfaces': []},
        {'part': 9, 'gfxobj': 0x01000109, 'drawn': 0x01000109, 'surfaces': [surface(0x05000009, [(330, 1000)])]},
    ],
    'templates': [
        {'template': 1, 'sub_palettes': [{'palette_set': 0x0F0000D5, 'ranges': [[320, 64]]},
                                         {'palette_set': 0x0F000023, 'ranges': [[640, 96], [928, 96]]}]},
        {'template': 2, 'sub_palettes': [{'palette_set': 0x0F0000D7, 'ranges': [[320, 64]]},
                                         {'palette_set': 0x0F000023, 'ranges': [[640, 96], [928, 96]]}]},
    ],
}


def ranges_colors():
    colors = [0xFF808080] * 2048
    colors[330:352] = [0xFFC0C0C0] * 22
    colors[352:384] = [0xFF101010] * 32
    colors[650] = 0xFF202020
    colors[700] = 0xFF404040
    return colors


class PaletteRangesTest(unittest.TestCase):
    def test_groups_texels_by_sub_palette_and_splits_features_by_colour(self):
        result = survey.palette_ranges(RANGES_LISTING, template=1, parts=[0, 1], colors=ranges_colors())
        self.assertEqual(result['parts'], [0, 1])
        self.assertEqual(result['texels'], 110)
        cloth, trim = result['sub_palettes']
        self.assertEqual(cloth['palette_sets'], ['0x0F0000D5'])
        self.assertEqual((cloth['ranges'], cloth['unused'], cloth['texels']), ([[320, 64]], [], 80))
        # The dark chunk after the bright one starts a second feature; the trim's ramp stays one.
        self.assertEqual([f['range'] for f in cloth['features']], [[320, 32], [352, 32]])
        self.assertEqual([f['colour'] for f in cloth['features']], ['#C0C0C0', '#101010'])
        self.assertEqual((trim['ranges'], trim['unused']), ([[640, 96]], [[928, 96]]))
        self.assertEqual([f['range'] for f in trim['features']], [[640, 96]])
        self.assertEqual([c['start'] for c in trim['chunks']], [640, 672])
        self.assertEqual(trim['chunks'][1]['parts'], [1])
        self.assertEqual(result['unranged']['texels'], 10)

    def test_log_line_matches_the_runtime_format(self):
        result = survey.palette_ranges(RANGES_LISTING, template=1, parts=[0, 1], colors=ranges_colors())
        self.assertEqual(result['log'], 'chunks 0:9.1%#808080 320:54.5%#C0C0C0 352:18.2%#101010 640:9.1%#202020 '
                                        '672:9.1%#404040')

    def test_without_a_template_merges_every_templates_sets_by_slot(self):
        result = survey.palette_ranges(RANGES_LISTING, parts=[0, 1])
        self.assertEqual(result['sub_palettes'][0]['palette_sets'], ['0x0F0000D5', '0x0F0000D7'])
        # No colours: each drawn range is one feature and the chunks carry none.
        self.assertEqual([f['range'] for f in result['sub_palettes'][0]['features']], [[320, 64]])
        self.assertIsNone(result['sub_palettes'][0]['chunks'][0]['colour'])

    def test_a_short_palette_keeps_indices_past_it_under_its_last_colour(self):
        # A 512-colour palette: the trim's 650 and 700 both draw (and count under) index 511, as the runtime keys them.
        result = survey.palette_ranges(RANGES_LISTING, template=1, parts=[0, 1], colors=ranges_colors()[:512])
        self.assertEqual(result['sub_palettes'][1]['texels'], 0)
        self.assertIn(' 480:18.2%', result['log'])

    def test_refuses_an_unknown_template_or_a_part_without_texels(self):
        with self.assertRaises(LookupError):
            survey.palette_ranges(RANGES_LISTING, template=7)
        with self.assertRaises(LookupError):
            survey.palette_ranges(RANGES_LISTING, template=1, parts=[0, 3])

    def test_ranges_counts_the_swapped_parts_in_the_items_own_look(self):
        calls = []

        def run(command, **_):
            calls.append(command[3:])
            payload = RANGES_LISTING if command[3] == 'item-palette-ranges' else {'colors': ranges_colors()}
            return type('Result', (), {'returncode': 0, 'stdout': json.dumps(payload), 'stderr': ''})()

        robe = dict(weenie(6061, 'Gelidite Robe', ROBE_TABLE, item_type=4), palette_base=0x0400007E,
                    palette_template=2, shade=0.1)
        result = survey.ranges(survey.Survey(EXPORT, WEENIES), robe, ALTERNATE, 'dat', run=run)
        self.assertEqual(calls, [['item-palette-ranges', '0x1000018E', '0x0200004E'],
                                 ['item-palette', '0x0400007E', '0x1000018E', '2', '0.1', '0x0200004E']])
        # Parts 0 and 1 are the robe's swaps that draw something; part 9 is not one of them.
        self.assertEqual((result['parts'], result['texels'], result['template']), ([0, 1], 110, 2))
        self.assertEqual(result['sub_palettes'][0]['palette_sets'], ['0x0F0000D7'])


class WearTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.ue = Path(self.tmp.name) / 'ue'
        self.payload = Path(self.tmp.name) / 'gown'
        self.payload.mkdir()
        (self.payload / 'mesh.json').write_text('{}')
        self.survey = survey.Survey(EXPORT, WEENIES)

    def tearDown(self):
        self.tmp.cleanup()

    def garments(self):
        return json.loads((self.ue / wear.OVERRIDE).read_text())['garments']

    def test_entries_use_the_drawn_gfxobj_and_the_blank_for_hidden_parts(self):
        robe = next(w for w in WEENIES if w['wcid'] == 6061)
        self.assertEqual(wear.entries_for(self.survey, robe, ALTERNATE),
                         [[0, '0x01001A19'], [1, '0x01001A0D'], [3, '0x010001EC'], [4, '0x010001EC']])
        self.assertEqual(wear.entries_for(self.survey, robe, FEMALE, exclude_parts={3, 4}),
                         [[0, '0x01001A19'], [1, '0x01001A0D']])

    def test_a_part_drawn_as_another_gfxobj_also_registers_the_tables_own(self):
        by_wcid = {w['wcid']: w for w in WEENIES}
        self.assertEqual(wear.cuts_for(self.survey, by_wcid[7000], FEMALE),
                         [[[0, '0x01001808'], [9, '0x0100182D']], [[0, '0x0100123C'], [9, '0x0100123A']]])
        self.assertEqual(len(wear.cuts_for(self.survey, by_wcid[6061], FEMALE)), 1)

    def test_one_payload_takes_each_wearers_cut(self):
        robe = next(w for w in WEENIES if w['wcid'] == 6061)
        lord = next(w for w in WEENIES if w['wcid'] == 5868)
        cuts = [wear.entries_for(self.survey, w, wear.body_for(w, ALTERNATE)) for w in (robe, lord, robe)]
        wear.wear(self.ue, self.payload, cuts)
        self.assertEqual([g['entries'] for g in self.garments()], [
            [[0, '0x01001A19'], [1, '0x01001A0D'], [3, '0x010001EC'], [4, '0x010001EC']],
            [[0, '0x01001A16'], [1, '0x01001A0D'], [3, '0x010001EC']]])
        # Setting the payload again replaces its cuts.
        wear.wear(self.ue, self.payload, cuts[1:2])
        self.assertEqual(len(self.garments()), 1)

    def test_wear_replaces_a_garment_that_could_tie(self):
        other = Path(self.tmp.name) / 'skirt'
        other.mkdir()
        (other / 'mesh.json').write_text('{}')
        wear.wear(self.ue, other, [[[0, '0x01001A19'], [1, '0x01001A0D']], [[1, '0x01001A0D']]])
        wear.wear(self.ue, self.payload, [[[0, '0x01001A19'], [2, '0x01001A06']]])
        # Same size and agreeing on part 0: the earlier two-part cut goes; the smaller one is preferred less, so stays.
        self.assertEqual([(Path(g['directory']).name, len(g['entries'])) for g in self.garments()],
                         [('skirt', 1), ('gown', 2)])
        self.assertFalse(wear.could_tie([[0, '0x01001A19']], [[0, '0x01001A16']]))

    def test_piece_registers_under_the_drawn_and_table_gfxobjs_in_the_items_texture_set(self):
        girth = next(w for w in WEENIES if w['wcid'] == 6043)
        rows = []
        # Retail reports the drawn GfxObj, a native session the table's (#9519). A second payload takes over both keys.
        for name in ('girth-r01', 'girth-r02'):
            payload = Path(self.tmp.name).resolve() / name
            payload.mkdir()
            (payload / 'mesh.json').write_text('{}')
            wear.wear_piece(self.ue, payload, wear.piece_for(self.survey, girth, ALTERNATE, 0x01001808))
            rows.append([{'gfxobj': key, 'directory': payload.as_posix(), 'textures': {'0x05000BB0': '0x0500009B'}}
                         for key in ('0x01001808', '0x0100123C')])
        catalog = json.loads((self.ue / wear.OVERRIDE).read_text())
        self.assertEqual(catalog['pieces'], rows[1])
        self.assertEqual(set(wear.clear(self.ue)), {rows[1][0]['directory']})
        self.assertFalse((self.ue / wear.OVERRIDE).exists())

    def test_piece_refuses_an_item_that_does_not_draw_it(self):
        girth = next(w for w in WEENIES if w['wcid'] == 6043)
        with self.assertRaises(LookupError):
            wear.piece_for(self.survey, girth, FEMALE, 0x0100182D)

    def test_clear_one_payload(self):
        wear.wear(self.ue, self.payload, [[[0, '0x01001A19']]])
        self.assertEqual(wear.clear(self.ue, self.payload), [self.payload.resolve().as_posix()])
        self.assertFalse((self.ue / wear.OVERRIDE).exists())

    def test_payload_without_mesh_is_refused(self):
        (self.payload / 'mesh.json').unlink()
        with self.assertRaises(ValueError):
            wear.wear(self.ue, self.payload, [[[0, '0x01001A19']]])


def _read_mask(path):
    """(size, coverage rows) of an 8-bit greyscale mail mask."""
    data = path.read_bytes()
    size = int.from_bytes(data[16:20], 'big')
    idat = data[data.index(b'IDAT') + 4:data.index(b'IEND') - 8]
    raw = zlib.decompress(idat)
    return size, [raw[y * (size + 1) + 1:(y + 1) * (size + 1)] for y in range(size)]


class MailTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.payload = Path(self.tmp.name) / 'girth'
        self.payload.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def write_item(self):
        # Two triangles: a plate high on the piece (UV left half) and mail low on it (UV right half); a second level
        # with only the mail triangle at another place in its own unwrap.
        def row(x, y, z, u, v):
            return [x, y, z, 0, 0, 1, u, v]
        plate = [row(0, 0, 10, 0.0, 0.0), row(1, 0, 10, 0.5, 0.0), row(0, 1, 10, 0.0, 0.5)]
        chain = [row(0, 0, -5, 0.5, 0.5), row(1, 0, -5, 1.0, 0.5), row(0, 1, -5, 0.5, 1.0)]
        (self.payload / 'mesh.json').write_text(json.dumps({'format': 'mattekar-authored-item-4', 'lods': [
            {'vertices': plate + chain, 'indices': [0, 1, 2, 3, 4, 5]},
            {'vertices': [row(0, 0, -5, 0.0, 0.0), row(1, 0, -5, 0.5, 0.0), row(0, 1, -5, 0.0, 0.5)],
             'indices': [0, 1, 2]}]}))

    def test_mask_paints_the_boxed_triangles_at_their_uvs(self):
        self.write_item()
        written = mail.mask(self.payload, [[-1, 2, -1, 2, -10, 0]], size=32)
        self.assertEqual([(Path(path).parent.name, count) for path, count, _ in written], [('girth', 1), ('lod1', 1)])
        size, rows = _read_mask(self.payload / mail.MASK)
        self.assertEqual(size, 32)
        self.assertEqual(rows[20][20], 255, 'the mail triangle is painted')
        self.assertEqual(rows[4][4], 0, 'the plate is not')
        _, coarse = _read_mask(self.payload / 'lod1' / mail.MASK)
        self.assertEqual(coarse[4][4], 255, 'each level is painted in its own unwrap')
        self.assertEqual(sorted(Path(p).name for p in mail.clear(self.payload)), [mail.MASK, mail.MASK])

    def test_a_box_with_nothing_in_it_is_refused(self):
        self.write_item()
        with self.assertRaises(ValueError):
            mail.mask(self.payload, [[50, 60, 50, 60, 50, 60]], size=16)
        self.assertEqual(mail.bounds(self.payload)[0][2], (-5, 10))

    def test_a_garment_reads_its_uv_after_the_tangent_frame(self):
        def row(x, y, z, u, v):
            return [x, y, z, 0, 0, 1, 1, 0, 0, 1, u, v, 0, 0, 0, 0, 1, 0, 0, 0]
        (self.payload / 'mesh.json').write_text(json.dumps({'format': 'mattekar-authored-creature-pilot-1', 'bones': [],
            'vertices': [row(0, 0, 0, 0.5, 0.5), row(1, 0, 0, 1.0, 0.5), row(0, 1, 0, 0.5, 1.0)], 'indices': [0, 1, 2]}))
        mail.mask(self.payload, [[-1, 2, -1, 2, -1, 1]], size=16)
        _, rows = _read_mask(self.payload / mail.MASK)
        self.assertEqual((rows[10][10], rows[2][2]), (255, 0))


if __name__ == '__main__':
    unittest.main()
