"""Deriving a Remastered icon from its accepted master: retail recoloured one render (a taper in twelve colours, a
phial in five metals), so the sibling is the master's final recoloured pixel by pixel the way the two retail icons
differ (tools/icons/derive.py), and a batch takes a recolour family whole (pipeline.py)."""
import contextlib
import io
import json
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

try:
    import numpy as np
    from PIL import Image
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:  # outside the guard: a broken project import must fail, not skip
    from tools.icons import batch, checks, derive, pipeline

MASTER, SIBLING, EMBLEM, OTHER = '0x06002D28', '0x06002D29', '0x06002D2E', '0x06001E11'
# Recolours of the master's red patch at about its lightness: retail's recolours move colour, and keep the detail
# the structure test compares.
GREEN, MAGENTA, VIOLET, BLUE = (40, 130, 40), (170, 50, 150), (120, 50, 190), (60, 70, 200)


def gem(patch_colour, emblem=False, outline='disc', line=False, dusk=False):
    """A 32x32 retail icon: a shaded blue disc whose lower-right square is patch_colour, shaded the same way (one
    render recoloured), or with a checkered emblem there instead (another picture on the same outline). line draws
    a dark line down the square, alike in every icon; dusk shades the square from full light to a quarter."""
    ys, xs = np.mgrid[:32, :32]
    shade = 0.5 + 0.5 * ys / 31.0
    pixels = np.zeros((32, 32, 4), np.float64)
    inside = (xs - 16) ** 2 + (ys - 16) ** 2 <= 13 ** 2 if outline == 'disc' else (abs(xs - 16) <= 12) & (abs(ys - 16) <= 6)
    pixels[..., :3] = np.array([70.0, 80.0, 190.0]) * shade[..., None]
    patch = inside & (xs >= 17) & (ys >= 17)
    if dusk:
        shade = 1.0 - 0.75 * (ys - 17).clip(0) / 11.0
    colour = np.array(patch_colour, np.float64) * shade[..., None]
    if emblem:
        colour = np.where((((xs // 2) + (ys // 2)) % 2 == 0)[..., None], 230.0, 30.0) * np.ones(3)
    pixels[patch, :3] = colour[patch]
    if line:
        pixels[patch & (xs == 22), :3] = 20.0
    pixels[..., 3] = np.where(inside, 255, 0)
    pixels[~inside, :3] = 255  # retail keys white to transparent
    return Image.fromarray(pixels.astype(np.uint8), 'RGBA')


def final_of(retail):
    """A stand-in remaster: the retail icon enlarged to 128 px."""
    return retail.resize((128, 128), Image.BICUBIC)


def two_part(top, bottom):
    """The blue gem with its lower-right square coloured top over bottom, both shaded the same way: two hues where
    the master has one, or a grey part under a coloured one."""
    pixels = np.asarray(gem(top)).copy()
    pixels[24:] = np.asarray(gem(bottom))[24:]
    return Image.fromarray(pixels, 'RGBA')


def candle(colour, radius=12):
    """A one-hue object: a shaded disc of colour all over (no patch of another colour)."""
    ys, xs = np.mgrid[:32, :32]
    shade = 0.5 + 0.5 * ys / 31.0
    inside = (xs - 16) ** 2 + (ys - 16) ** 2 <= radius ** 2
    pixels = np.zeros((32, 32, 4), np.float64)
    pixels[..., :3] = np.array(colour, np.float64) * shade[..., None]
    pixels[..., 3] = np.where(inside, 255, 0)
    pixels[~inside, :3] = 255
    return Image.fromarray(pixels.astype(np.uint8), 'RGBA')


def colorsys_hue(rgb):
    """The hue (0..1) of one colour, as Pillow's HSV gives it."""
    return np.asarray(Image.new('RGB', (1, 1), rgb).convert('HSV')).astype(np.float64)[0, 0, 0] / 255.0


def hues(image):
    """The hue (0..1) of each opaque, coloured pixel."""
    pixels = np.asarray(image.convert('RGBA'))
    hsv = np.asarray(image.convert('RGB').convert('HSV')).astype(np.float64) / 255.0
    return hsv[(pixels[..., 3] >= 64) & (hsv[..., 1] > 0.3) & (hsv[..., 2] > 0.2)][:, 0]


def lab_mean(image, rows, cols):
    """The mean CIELAB colour of a block of the image (rows and cols are slices)."""
    pixels = np.asarray(image.convert('RGB')).astype(np.float64)[rows, cols] / 255.0
    return checks.srgb_to_lab(pixels).reshape(-1, 3).mean(0)


# Blocks of a 128 px final as (rows, cols); plain slices, so the module imports where numpy is missing and skips.
PATCH_TOP, PATCH_BOTTOM, BODY = ((slice(76, 92), slice(76, 100)), (slice(100, 108), slice(76, 100)),
                                 (slice(24, 40), slice(40, 72)))


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
class DeriveTest(unittest.TestCase):
    def assertColour(self, image, block, retail, retail_block):
        """The final's block is retail's block's colour, within half again the colour limit (a part's edge blends a
        little with its neighbour's)."""
        self.assertLess(np.linalg.norm(lab_mean(image, *block) - lab_mean(retail, *retail_block)),
                        1.5 * checks.COLOUR_LIMIT)

    def test_each_part_takes_its_own_colour_and_an_unchanged_part_keeps_its_own(self):
        # One patch becomes two colours (a cup and a post coloured apart); the body is alike in both.
        master, sibling = gem((210, 40, 50)), two_part(MAGENTA, GREEN)
        art = final_of(master)
        derived = derive.recolour(art, master, sibling)
        self.assertColour(derived, PATCH_TOP, sibling, (np.s_[19:23], np.s_[19:25]))
        self.assertColour(derived, PATCH_BOTTOM, sibling, (np.s_[25:27], np.s_[19:25]))
        self.assertLess(np.linalg.norm(lab_mean(derived, *BODY) - lab_mean(art, *BODY)), 1.0)
        np.testing.assert_array_equal(np.asarray(derived)[..., 3], np.asarray(art)[..., 3])

    def test_grey_becomes_a_colour_and_a_colour_turns_grey_without_a_tint(self):
        grey, green = gem((110, 110, 110)), gem(GREEN)
        derived = derive.recolour(final_of(grey), grey, green)
        self.assertColour(derived, PATCH_TOP, green, (np.s_[19:23], np.s_[19:25]))
        derived = derive.recolour(final_of(green), green, grey)
        _, a, b = lab_mean(derived, *PATCH_TOP)
        self.assertLess(np.hypot(a, b), 3.0)  # a neutral grey: the master's green is gone, no tint left

    def test_colour_the_final_has_where_retail_is_grey_turns_with_the_object(self):
        # The master's retail has a pale grey band in its red patch, but its remaster drew the band in colour (a
        # powder's pale crystals drawn blue); the sibling turns the patch from red to green. The band's colour turns
        # with it rather than staying the master's. (The gem's body, left alike, does not hold the turn back.)
        master, sibling = gem((210, 40, 50)), gem(GREEN)
        pixels = np.asarray(master).copy()
        pixels[17:20, 17:29, :3] = 200  # a pale grey band across the patch's top, in both retail icons
        master = Image.fromarray(pixels, 'RGBA')
        sibling_pixels = np.asarray(sibling).copy()
        sibling_pixels[17:20, 17:29, :3] = 200
        sibling = Image.fromarray(sibling_pixels, 'RGBA')
        art = np.asarray(final_of(master)).copy()
        art[69:79, 72:112, :3] = (230, 90, 140)  # the remaster drew that band pink, close to the patch's red
        derived = derive.recolour(Image.fromarray(art, 'RGBA'), master, sibling)
        band = (slice(71, 77), slice(76, 108))
        _, a, b = lab_mean(derived, *band)
        _, master_a, master_b = lab_mean(Image.fromarray(art, 'RGBA'), *band)
        turned = np.degrees(np.arctan2(b, a) - np.arctan2(master_b, master_a)) % 360
        _, red_a, red_b = lab_mean(gem((210, 40, 50)), slice(22, 26), slice(19, 25))
        _, green_a, green_b = lab_mean(gem(GREEN), slice(22, 26), slice(19, 25))
        object_turn = np.degrees(np.arctan2(green_b, green_a) - np.arctan2(red_b, red_a)) % 360
        self.assertLess(min(abs(turned - object_turn), 360 - abs(turned - object_turn)), 20)

    def test_a_recolour_reaches_the_finals_rim_beyond_retails_outline(self):
        master, sibling = candle((60, 90, 220)), candle((230, 140, 30))
        art = final_of(candle((60, 90, 220), radius=13))  # a generated final sits a little past retail's outline
        derived = derive.recolour(art, master, sibling)
        self.assertLess(np.abs(hues(derived) - colorsys_hue((230, 140, 30))).max(), 0.03)

    def test_another_outline_or_another_picture_is_not_a_recolour(self):
        master = gem((210, 40, 50))
        bar = gem(GREEN, outline='bar')
        self.assertFalse(derive.same_render(master, bar))
        with self.assertRaises(ValueError):
            derive.recolour(final_of(master), master, bar)
        masters = {OTHER: gem((210, 40, 50), outline='bar'), MASTER: master}
        self.assertEqual(derive.suggest(gem(GREEN), masters), MASTER)
        self.assertEqual(derive.suggest(gem((210, 40, 50), line=True), {MASTER: gem(VIOLET, line=True)}), MASTER)
        # The same outline with another picture where the master has its patch (a scroll's symbol) is not.
        self.assertIsNone(derive.suggest(gem((0, 0, 0), emblem=True), masters))
        self.assertIsNone(derive.suggest(gem((210, 40, 50), line=True), masters))

    def test_a_master_index_suggests_what_suggest_does(self):
        # #3992: MasterIndex answers every sibling as suggest does, in the masters' order of preference: the first
        # recoloured master even when a later one matches too, none for another outline or another picture.
        masters = {OTHER: gem((210, 40, 50), outline='bar'), MASTER: gem((210, 40, 50)),
                   EMBLEM: gem(BLUE), SIBLING: gem(VIOLET, line=True)}
        index = derive.MasterIndex(masters)
        siblings = [gem(GREEN), gem(MAGENTA, outline='bar'), gem((0, 0, 0), emblem=True),
                    gem((210, 40, 50), line=True), gem(GREEN).resize((16, 16))]
        for sibling in siblings:
            self.assertEqual(index.suggest(sibling), derive.suggest(sibling, masters))
        self.assertEqual(index.suggest(gem(GREEN)), MASTER)
        self.assertEqual(index.suggest(gem(MAGENTA, outline='bar')), OTHER)
        self.assertIsNone(index.suggest(gem((0, 0, 0), emblem=True)))
        self.assertIsNone(index.suggest(gem(GREEN).resize((16, 16))))


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
class FamilyPlanTest(unittest.TestCase):
    def test_a_batch_takes_a_family_whole_with_one_master_and_leaves_another_picture(self):
        retail = {'0x06000001': gem((210, 40, 50)), '0x06000002': gem(GREEN), '0x06000003': gem((0, 0, 0), emblem=True),
                  '0x06000004': gem(BLUE), '0x06000005': gem(VIOLET, outline='bar')}
        rows = [{'did': did} for did in retail]
        family = {did: '0x06000001' for did in ('0x06000001', '0x06000002', '0x06000003', '0x06000004')}
        taken = pipeline.take(rows, family, 2)
        self.assertEqual([row['did'] for row in taken], ['0x06000001', '0x06000002', '0x06000003', '0x06000004', '0x06000005'])
        plan = pipeline.plan(taken, family, {}, retail.get)
        self.assertEqual([(row['did'], source) for row, source in plan],
                         [('0x06000001', ''), ('0x06000002', '0x06000001'), ('0x06000004', '0x06000001'),
                          ('0x06000005', '')])
        # With the family's master accepted already, every member derives from it, and a member that recolours
        # nothing waits rather than becoming the family's second, generated master.
        plan = pipeline.plan(taken[:4], family, {'0x060000AA': gem(MAGENTA)}, retail.get)
        self.assertEqual([(row['did'], source) for row, source in plan],
                         [('0x06000001', '0x060000AA'), ('0x06000002', '0x060000AA'), ('0x06000004', '0x060000AA')])


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
class DeriveCommandTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)
        for name in ('batches', 'final', 'concepts'):
            (self.folder / name).mkdir()
        self.retail = {MASTER: gem((210, 40, 50)), SIBLING: gem(GREEN), EMBLEM: gem((0, 0, 0), emblem=True)}
        final_of(self.retail[MASTER]).save(self.folder / 'final' / f'{MASTER}.png')
        earlier = batch.new('batch-07', [(MASTER, 'a faceted portal gem')])
        batch.set_fields(earlier, MASTER, [f'final=final/{MASTER}.png', 'concept=c.png', 'accepted=true'])
        pipeline.save_manifest(self.folder / 'batches' / 'batch-07.json', earlier)
        patcher = mock.patch.object(pipeline, 'retail', lambda did: self.retail[batch.did_hex(did)])
        patcher.start()
        self.addCleanup(patcher.stop)

    def run_pipeline(self, *argv):
        with mock.patch.object(pipeline, 'cmd_sheet'), mock.patch.object(pipeline, 'cmd_contact'), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            pipeline.main([str(arg) for arg in argv])
        return out.getvalue()

    def test_rank_marks_a_sibling_and_derive_posts_it_keeping_its_colours(self):
        ranked = [{'did': did, 'score': 9 - index, 'names': [did]} for index, did in enumerate((SIBLING, EMBLEM))]
        with mock.patch.object(pipeline, 'promoted', return_value=({MASTER}, 1)), \
                mock.patch.object(pipeline, 'ranking', return_value=(ranked, {})):
            self.run_pipeline('rank', '--art', self.folder, '--take', '2', '--name', 'batch-08')
        path = self.folder / 'batches' / 'batch-08.json'
        manifest = batch.load(path)
        self.assertEqual([(icon['did'], icon['derive_from']) for icon in manifest['icons']],
                         [(SIBLING, MASTER), (EMBLEM, '')])
        self.assertEqual(batch.stage(manifest['icons'][0]), 'derive')

        # generate leaves the sibling to derive and refuses when nothing else is left.
        batch.set_fields(manifest, EMBLEM, ['concept=c.png'])
        pipeline.save_manifest(path, manifest)
        with self.assertRaisesRegex(SystemExit, 'waits to be derived'):
            self.run_pipeline('generate', path)

        self.assertIn(f'{SIBLING}: from {MASTER}', self.run_pipeline('derive', path))
        icon = batch.find(batch.load(path), SIBLING)
        self.assertEqual((icon['derive_from'], icon['object'], icon['accepted']), (MASTER, 'a faceted portal gem', False))
        self.assertEqual(icon['concept'], f'concepts/icon-{SIBLING}-derived.png')
        self.assertTrue((self.folder / icon['final']).is_file())
        report = json.loads((self.folder / 'final' / f'{SIBLING}.json').read_text())
        self.assertIn('colour kept', report['applied'])

    def test_a_derived_icon_turned_back_to_generated_keeps_its_session_and_matches_colour(self):
        manifest = batch.new('batch-08', [(SIBLING, 'a gem')])
        batch.set_fields(manifest, SIBLING, ['session=icon-' + SIBLING, f'derive_from={MASTER}'])
        path = self.folder / 'batches' / 'batch-08.json'
        pipeline.save_manifest(path, manifest)
        self.run_pipeline('derive', path)
        self.assertEqual(batch.find(batch.load(path), SIBLING)['session'], f'icon-{SIBLING}')
        manifest = batch.load(path)
        batch.set_fields(manifest, SIBLING, ['review=the gem is rounder'])
        pipeline.save_manifest(path, manifest)
        with self.assertRaisesRegex(SystemExit, 'derived'):
            self.run_pipeline('refine', path)
        # Turned back to generated: what imagegen makes is matched to retail's colours again.
        manifest = batch.load(path)
        batch.set_fields(manifest, SIBLING, ['derive_from='])
        pipeline.save_manifest(path, manifest)
        generated = self.folder / 'concepts' / f'icon-{SIBLING}-v1.png'
        final_of(gem((200, 200, 40))).save(generated)
        report = json.loads(self.run_pipeline('post', path, SIBLING, generated))
        self.assertNotIn('colour kept', report['applied'])

    def test_clearing_an_older_derive_drops_the_colour_keep_it_wrote(self):
        manifest = batch.new('batch-08', [(SIBLING, 'a gem'), (EMBLEM, 'a gem')])
        for did in (SIBLING, EMBLEM):  # as an older derive left them
            batch.set_fields(manifest, did, [f'derive_from={MASTER}', 'colour=keep'])
        batch.set_fields(manifest, SIBLING, ['derive_from='])
        batch.set_fields(manifest, EMBLEM, ['derive_from=', 'colour=keep'])  # kept on purpose
        self.assertEqual([batch.find(manifest, did)['colour'] for did in (SIBLING, EMBLEM)], ['', 'keep'])

    def test_accept_files_the_approved_concept_and_prunes_every_other_version(self):
        manifest = batch.new('batch-08', [(SIBLING, '')])
        batch.set_fields(manifest, SIBLING, [f'derive_from={MASTER}'])
        path = self.folder / 'batches' / 'batch-08.json'
        pipeline.save_manifest(path, manifest)
        concepts = self.folder / 'concepts'
        for stale in (f'icon-{SIBLING}-v1.png', f'icon-{SIBLING}-2-v1.png', f'icon-{SIBLING}-framed.png'):
            final_of(gem((50, 190, 70))).save(concepts / stale)
        self.run_pipeline('derive', path)
        self.run_pipeline('batch', 'accept', path)
        self.assertEqual(sorted(p.name for p in concepts.iterdir() if SIBLING in p.name), [f'{SIBLING}.png'])
        self.assertEqual(batch.find(batch.load(path), SIBLING)['concept'], f'concepts/{SIBLING}.png')

    def test_derive_needs_an_accepted_master_and_derives_the_rest_meanwhile(self):
        manifest = batch.new('batch-08', [(SIBLING, ''), (EMBLEM, 'a gem'), (OTHER, '')])
        batch.set_fields(manifest, SIBLING, [f'derive_from={EMBLEM}'])  # its master in this batch, not reviewed yet
        batch.set_fields(manifest, OTHER, [f'derive_from={MASTER}'])
        self.retail[OTHER] = gem(BLUE)
        path = self.folder / 'batches' / 'batch-08.json'
        pipeline.save_manifest(path, manifest)
        out = self.run_pipeline('derive', path)
        self.assertIn(f'{SIBLING}: waits', out)
        self.assertIn(f'{OTHER}: from {MASTER}', out)
        self.assertEqual(batch.stage(batch.find(batch.load(path), SIBLING)), 'derive')
        with self.assertRaisesRegex(SystemExit, 'not in any batch'):
            self.run_pipeline('derive', path, SIBLING, '--from', '0x06001234')
        with self.assertRaisesRegex(SystemExit, '--from'):
            self.run_pipeline('derive', path, EMBLEM)

    def test_a_sibling_that_is_not_its_master_recoloured_is_refused_and_the_rest_still_derive(self):
        manifest = batch.new('batch-08', [(OTHER, ''), (SIBLING, '')])
        for did in (OTHER, SIBLING):
            batch.set_fields(manifest, did, [f'derive_from={MASTER}'])
        self.retail[OTHER] = gem(GREEN, outline='bar')  # another outline: a batch-18 run stopped here
        path = self.folder / 'batches' / 'batch-08.json'
        pipeline.save_manifest(path, manifest)
        with mock.patch.object(pipeline, 'cmd_sheet'), contextlib.redirect_stdout(io.StringIO()) as out, \
                self.assertRaisesRegex(SystemExit, f'not their master recoloured.*{OTHER}'):
            pipeline.main(['derive', str(path)])
        self.assertIn(f'{OTHER}: refused', out.getvalue())
        manifest = batch.load(path)
        self.assertTrue(batch.find(manifest, SIBLING)['final'])
        self.assertEqual(batch.stage(batch.find(manifest, OTHER)), 'derive')

    def test_edit_builds_an_icon_on_another_icons_final_in_a_new_session(self):
        manifest = batch.new('batch-08', [(EMBLEM, 'a gem with an emblem')])
        batch.set_fields(manifest, EMBLEM, ['session=icon-' + EMBLEM, 'review=an old note'])
        path = self.folder / 'batches' / 'batch-08.json'
        pipeline.save_manifest(path, manifest)
        calls = []

        class Client:
            def generate(self, prompt, references, session, output_dir):
                calls.append((prompt, references, session))
                if session == f'icon-{EMBLEM}-edit':  # an earlier edit took the first name
                    raise pipeline.imagegen.SessionExists('code: SESSION_EXISTS')
                image = Path(output_dir) / f'{session}-v1.png'
                final_of(gem((0, 0, 0), emblem=True)).save(image)
                return image

            def __enter__(self):
                return self

            def __exit__(self, *_):
                pass

        with mock.patch.object(pipeline.imagegen, 'ImageGen', return_value=Client()), \
                mock.patch.object(pipeline, 'write_references'):
            self.run_pipeline('edit', path, EMBLEM, 'Copy the first image and add an emblem.', '--base', MASTER,
                              '--keep-colour')
        prompt, references, session = calls[-1]
        self.assertEqual(session, f'icon-{EMBLEM}-edit-2')
        self.assertEqual(references[0], self.folder / 'final' / f'{MASTER}.png')
        self.assertEqual(references[1].name, f'{EMBLEM}.png')
        self.assertIn('Copy the first image and add an emblem.', prompt)
        icon = batch.find(batch.load(path), EMBLEM)
        self.assertEqual((icon['session'], icon['review'], icon['colour'], icon['accepted']),
                         (f'icon-{EMBLEM}-edit-2', '', 'keep', False))
        self.assertEqual(icon['concept'], f'concepts/icon-{EMBLEM}-edit-2-v1.png')
        report = json.loads((self.folder / 'final' / f'{EMBLEM}.json').read_text())
        self.assertIn('colour kept', report['applied'])
        with self.assertRaisesRegex(SystemExit, 'no base image'):
            self.run_pipeline('edit', path, EMBLEM, 'note', '--base', self.folder / 'missing.png')

        # Editing a derived icon makes it its own drawing: no longer derived, so its colours are matched to retail
        # unless --keep-colour says otherwise, and refine takes it afterwards.
        manifest = batch.load(path)
        batch.set_fields(manifest, EMBLEM, [f'derive_from={MASTER}', 'colour='])
        pipeline.save_manifest(path, manifest)
        with mock.patch.object(pipeline.imagegen, 'ImageGen', return_value=Client()), \
                mock.patch.object(pipeline, 'write_references'):
            self.run_pipeline('edit', path, EMBLEM, 'Recolour the emblem.', '--base', 'self')
        icon = batch.find(batch.load(path), EMBLEM)
        self.assertEqual((icon['derive_from'], icon['colour']), ('', ''))
        report = json.loads((self.folder / 'final' / f'{EMBLEM}.json').read_text())
        self.assertNotIn('colour kept', report['applied'])

        # --with sends a second image between the base and retail's (a set's shared sphere), and the closing
        # sentence then names retail's as the third.
        with mock.patch.object(pipeline.imagegen, 'ImageGen', return_value=Client()), \
                mock.patch.object(pipeline, 'write_references'):
            self.run_pipeline('edit', path, EMBLEM, 'Paint it on the second image\'s sphere.', '--base', 'self',
                              '--with', MASTER, '--keep-colour')
        prompt, references, _ = calls[-1]
        self.assertEqual(references[1], self.folder / 'final' / f'{MASTER}.png')
        self.assertEqual(references[2].name, f'{EMBLEM}.png')
        self.assertIn('The third image is the original low-resolution icon', prompt)
        with self.assertRaisesRegex(SystemExit, 'no image at'):
            self.run_pipeline('edit', path, EMBLEM, 'note', '--base', 'self', '--with', self.folder / 'missing.png')

    def test_an_edit_plan_runs_at_once_builds_on_its_own_finals_and_a_failure_fails_only_its_dependants(self):
        # A set from one master: the emblem from the accepted master, the sibling from that new emblem (once it is
        # posted); OTHER's edit fails, so FOURTH, built on it, never runs, and the rest still finish.
        fourth = '0x06001E12'
        manifest = batch.new('batch-08', [(EMBLEM, 'a gem'), (SIBLING, 'a gem'), (OTHER, 'a gem'), (fourth, 'a gem')])
        batch.set_fields(manifest, SIBLING, [f'derive_from={MASTER}'])
        path = self.folder / 'batches' / 'batch-08.json'
        pipeline.save_manifest(path, manifest)
        plan = self.folder / 'edits.json'
        plan.write_text(json.dumps([
            {'did': SIBLING, 'base': EMBLEM, 'note': 'Recolour the emblem.', 'keep_colour': True},
            {'did': EMBLEM, 'base': MASTER, 'note': 'Add an emblem.'},
            {'did': fourth, 'base': OTHER, 'note': 'Recolour it.'},
            {'did': OTHER, 'base': MASTER, 'note': 'Add a band.'}]))
        both_roots = threading.Barrier(2, timeout=10)  # the two edits built on the master run side by side
        calls = []

        class Client:
            def generate(self, prompt, references, session, output_dir):
                did = session[len('icon-'):len('icon-') + 10]
                calls.append((did, references[0], references[0].is_file()))
                if did in (EMBLEM, OTHER):
                    both_roots.wait()
                if did == OTHER:
                    raise pipeline.imagegen.ImageGenError('IMAGE_FAILED')
                image = Path(output_dir) / f'{session}-v1.png'
                final_of(gem((0, 0, 0), emblem=True)).save(image)
                return image

            def __enter__(self):
                return self

            def __exit__(self, *_):
                pass

        with mock.patch.object(pipeline.imagegen, 'ImageGen', return_value=Client()), \
                mock.patch.object(pipeline, 'write_references'), mock.patch.object(pipeline, 'cmd_sheet') as sheet, \
                contextlib.redirect_stdout(io.StringIO()) as out, self.assertRaisesRegex(SystemExit, '2 failed'):
            pipeline.main(['edit', str(path), '--plan', str(plan)])
        self.assertEqual(sheet.call_count, 1)
        self.assertIn(f'{fourth}: FAILED its base {OTHER} failed', out.getvalue())
        bases = {did: (base, existed) for did, base, existed in calls}
        self.assertEqual(sorted(bases), sorted([EMBLEM, OTHER, SIBLING]))
        self.assertEqual(bases[SIBLING], (self.folder / 'final' / f'{EMBLEM}.png', True))
        manifest = batch.load(path)
        sibling, emblem = batch.find(manifest, SIBLING), batch.find(manifest, EMBLEM)
        self.assertEqual((sibling['session'], sibling['derive_from'], sibling['colour']),
                         (f'icon-{SIBLING}-edit', '', 'keep'))
        self.assertEqual(emblem['session'], f'icon-{EMBLEM}-edit')
        self.assertEqual([batch.find(manifest, did)['final'] for did in (OTHER, fourth)], ['', ''])

        # A plan is checked whole before anything runs.
        plan.write_text(json.dumps([{'did': EMBLEM, 'base': SIBLING, 'note': 'a'},
                                    {'did': SIBLING, 'base': EMBLEM, 'note': 'b'}]))
        with self.assertRaisesRegex(SystemExit, "each other's base"):
            self.run_pipeline('edit', path, '--plan', plan)
        for typo in ({'keep_color': True}, {'keep_colour': 'false'}):
            plan.write_text(json.dumps([{'did': EMBLEM, 'base': MASTER, 'note': 'a', **typo}]))
            with self.assertRaisesRegex(SystemExit, 'nothing else'):
                self.run_pipeline('edit', path, '--plan', plan)


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
class ConsolidateTest(unittest.TestCase):
    def test_a_familys_separately_generated_recolours_move_to_one_batch_to_derive_from_its_master(self):
        with tempfile.TemporaryDirectory() as root:
            art = Path(root)
            for name in ('batches', 'final', 'concepts'):
                (art / name).mkdir()
            master, sibling, emblem, derived, single = '0x06000001', '0x06000002', '0x06000003', '0x06000004', '0x06000009'
            retail = {master: gem((210, 40, 50)), sibling: gem(GREEN), emblem: gem((0, 0, 0), emblem=True),
                      derived: gem(BLUE), single: gem(VIOLET, outline='bar')}
            for did, image in retail.items():
                final_of(image).save(art / 'final' / f'{did}.png')

            def accepted(name, dids, derive_from=None):
                manifest = batch.new(name, [(did, 'a gem') for did in dids])
                for did in dids:
                    batch.set_fields(manifest, did, [f'final=final/{did}.png', f'concept=concepts/{did}.png', 'accepted=true'])
                for did, source in (derive_from or {}).items():
                    batch.set_fields(manifest, did, [f'derive_from={source}'])
                pipeline.save_manifest(art / 'batches' / f'{name}.json', manifest)

            accepted('batch-01', [master])
            accepted('batch-02', [sibling, emblem, derived], {derived: master})
            accepted('batch-03', [single])
            family = {did: master for did in (master, sibling, emblem, derived)}
            ranked = [{'did': did, 'score': 9, 'names': [did]} for did in retail]
            with mock.patch.object(pipeline, 'ranking', return_value=(ranked, family)), \
                    mock.patch.object(pipeline, 'retail', lambda did: retail[batch.did_hex(did)]), \
                    mock.patch.object(pipeline, 'cmd_sheet'), contextlib.redirect_stdout(io.StringIO()):
                pipeline.main(['consolidate', '--art', str(art), '--name', 'batch-04-families'])
                manifests = {path.stem: manifest for path, manifest in pipeline.batches(art)}
                moved = manifests['batch-04-families']['icons']
                self.assertEqual([(icon['did'], icon['derive_from'], icon['accepted'], icon['moved_from']) for icon in moved],
                                 [(sibling, master, False, 'batch-02')])
                self.assertEqual(batch.stage(moved[0]), 'derive')
                # Another picture on the family's outline, and an icon derived already, stay where they were.
                self.assertEqual([icon['did'] for icon in manifests['batch-02']['icons']], [emblem, derived])
                self.assertEqual([icon['did'] for icon in manifests['batch-01']['icons']], [master])
                everywhere = [icon['did'] for manifest in manifests.values() for icon in manifest['icons']]
                self.assertEqual(len(everywhere), len(set(everywhere)))  # one manifest per icon: promote takes each once
                # Derived from its master, it waits for review; a second run finds nothing more to move.
                before = (art / 'final' / f'{sibling}.png').read_bytes()
                pipeline.main(['derive', str(art / 'batches' / 'batch-04-families.json')])
                self.assertNotEqual((art / 'final' / f'{sibling}.png').read_bytes(), before)
                with self.assertRaisesRegex(SystemExit, 'no recolour family'):
                    pipeline.main(['consolidate', '--art', str(art), '--name', 'batch-05-families'])
                # Keeping the drawing the reviewer approved brings back its own colour setting.
                path = art / 'batches' / 'batch-04-families.json'
                manifest = batch.load(path)
                batch.find(manifest, sibling)['moved_colour'] = 'keep'
                batch.set_fields(manifest, sibling, ['derive_from='])
                self.assertEqual(batch.find(manifest, sibling)['colour'], 'keep')

    def test_an_interrupted_consolidation_finishes_when_run_again(self):
        with tempfile.TemporaryDirectory() as root:
            art = Path(root)
            for name in ('batches', 'final', 'concepts'):
                (art / name).mkdir()
            master, siblings = '0x06000001', ('0x06000002', '0x06000003')
            retail = {master: gem((210, 40, 50)), siblings[0]: gem(GREEN), siblings[1]: gem(BLUE)}
            for number, did in enumerate((master,) + siblings, 1):
                final_of(retail[did]).save(art / 'final' / f'{did}.png')
                manifest = batch.new(f'batch-0{number}', [(did, 'a gem')])
                batch.set_fields(manifest, did, [f'final=final/{did}.png', 'accepted=true'])
                pipeline.save_manifest(art / 'batches' / f'batch-0{number}.json', manifest)
            ranked = [{'did': did, 'score': 9, 'names': [did]} for did in retail]
            save = pipeline.save_manifest
            writes = []

            def stops_after_two(path, manifest):
                if len(writes) == 2:
                    raise OSError('interrupted')
                writes.append(path)
                save(path, manifest)

            arguments = ['consolidate', '--art', str(art), '--name', 'batch-09-families']
            with mock.patch.object(pipeline, 'ranking', return_value=(ranked, {did: master for did in retail})), \
                    mock.patch.object(pipeline, 'retail', lambda did: retail[batch.did_hex(did)]), \
                    contextlib.redirect_stdout(io.StringIO()):
                with mock.patch.object(pipeline, 'save_manifest', stops_after_two), self.assertRaises(OSError):
                    pipeline.main(arguments)  # the new manifest and one old one written, then it stops
                pipeline.main(arguments)
            everywhere = [icon['did'] for _, manifest in pipeline.batches(art) for icon in manifest['icons']]
            self.assertEqual(sorted(everywhere), sorted((master,) + siblings))


if __name__ == '__main__':
    unittest.main()
