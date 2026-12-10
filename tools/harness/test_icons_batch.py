"""Remastered icon prompts, batch manifests, the imagegen client, accepting and retail export lookup
(tools/icons/prompts.py, batch.py, imagegen.py, pipeline.py)."""
import json
import sys
import tempfile
import textwrap
import threading
import unittest
from pathlib import Path
from unittest import mock

from tools.icons import batch, imagegen, prompts

# A stand-in for the codex-imagegen server: it holds the first two image calls and answers them in reverse order
# (as overlapping image turns finish), fails the session 'broken', exits on the session 'gone' and never answers
# the session 'silent'.
FAKE_SERVER = textwrap.dedent('''
    import json, sys
    held = []
    def reply(message, result):
        print(json.dumps({'jsonrpc': '2.0', 'id': message['id'], 'result': result}), flush=True)
    def image(message):
        session = message['params']['arguments']['session']
        return {'content': [{'type': 'text', 'text': f'session: {session}   version: 1\\nimage: C:/out/{session}-v1.png  (1254x1254)'}]}
    for line in sys.stdin:
        message = json.loads(line)
        if message.get('method') == 'initialize':
            reply(message, {'capabilities': {'tools': {}}})
        elif message.get('method') == 'tools/call':
            session = message['params']['arguments']['session']
            if session == 'gone':
                sys.exit(0)
            if session == 'silent':
                continue
            if session == 'taken':
                reply(message, {'isError': True, 'content': [{'type': 'text', 'text': 'REQUEST REJECTED\\ncode: SESSION_EXISTS'}]})
                continue
            if session == 'broken':
                reply(message, {'isError': True, 'content': [{'type': 'text', 'text': 'image generation is unavailable'}]})
                continue
            held.append(message)
            if len(held) == 2:
                for waiting in reversed(held):
                    reply(waiting, image(waiting))
                held = []
''')

# pipeline.py needs Pillow (tools/harness/requirements.txt); skip where it is not installed.
try:
    import numpy  # noqa: F401
    from PIL import Image
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:  # outside the guard: a broken project import must fail, not skip
    from tools.icons import pipeline


class IconPromptTest(unittest.TestCase):
    def test_orientation_opening_and_notes_reach_the_prompt(self):
        text = prompts.build({'object': 'a pair of gauntlets', 'orientation': 'the fingers point up',
                              'opening': 'the gap between the gloves', 'notes': 'Studs run across the backs.'})
        self.assertIn('Object: a pair of gauntlets.', text)
        self.assertIn('ORIENTATION (important): the fingers point up, exactly as in the first reference.', text)
        self.assertIn('(the gap between the gloves) stays fully transparent', text)
        self.assertIn('Studs run across the backs.', text)
        self.assertNotIn('THIRD reference', text)

    def test_a_gold_set_adds_the_third_reference(self):
        self.assertIn('THIRD reference', prompts.build({'object': 'a key'}, gold=True))

    def test_a_spell_batch_asks_for_a_painted_emblem_not_an_item(self):
        spell = prompts.build({'object': 'a clenched fist', 'opening': 'the gap'}, kind='spell')
        item = prompts.build({'object': 'a clenched fist'})
        self.assertIn('Remaster one spell icon', spell)
        self.assertIn('Object: a clenched fist.', spell)
        self.assertIn('(the gap) stays fully transparent', spell)
        self.assertNotIn('3D item models', spell)
        self.assertIn('3D item models', item)
        with self.assertRaises(ValueError):
            prompts.build({'object': 'a key'}, kind='scroll')

    def test_a_character_batch_asks_for_the_emblem_on_its_sphere(self):
        skill = prompts.build({'object': 'a lockpick'}, kind='character')
        self.assertIn('Remaster one skill icon', skill)
        self.assertIn('orange sphere', skill)
        self.assertNotIn('3D item models', skill)

    def test_a_reference_icon_is_named_after_the_other_references(self):
        self.assertIn('The THIRD reference image is the remastered icon', prompts.build({'object': 'a scroll'},
                                                                                         reference=True))
        both = prompts.build({'object': 'a scroll'}, gold=True, reference=True)
        self.assertIn('THIRD reference image is a sheet of icons already remastered', both)
        self.assertIn('The FOURTH reference image is the remastered icon', both)
        self.assertNotIn('remastered icon of the symbol', prompts.build({'object': 'a scroll'}))

    @unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
    def test_a_reference_icon_goes_last_and_must_be_accepted(self):
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            (folder / 'batches').mkdir()
            spells = batch.new('spells', [('0x06001370', 'a dagger')])
            batch.set_fields(spells, '0x06001370', ['final=final/0x06001370.png', 'concept=c.png', 'accepted=true'])
            pipeline.save_manifest(folder / 'batches' / 'spells.json', spells)
            scrolls = batch.new('scrolls', [('0x06003429', 'a scroll')])
            batch.set_fields(scrolls, '0x06003429', ['reference=0x6001370'])
            path = folder / 'batches' / 'scrolls.json'
            pipeline.save_manifest(path, scrolls)
            icon = batch.find(scrolls, '0x06003429')
            self.assertEqual(icon['reference'], '0x06001370')
            self.assertEqual(pipeline.references(path, scrolls, icon)[-1], folder / 'final' / '0x06001370.png')
            # A refine sends it second, after the soft reference, and says what it is.
            batch.set_fields(scrolls, '0x06003429', ['session=icon-0x06003429', 'review=the bolt is brighter'])
            pipeline.save_manifest(path, scrolls)
            sent = []

            class Client:
                def refine(self, session, feedback, references=()):
                    sent.append((feedback, [Path(ref).name for ref in references]))
                    return folder / 'concepts' / 'refined.png'

                def __enter__(self):
                    return self

                def __exit__(self, *_):
                    pass

            with mock.patch.object(pipeline.imagegen, 'ImageGen', return_value=Client()),                     mock.patch.object(pipeline, 'write_references'), mock.patch.object(pipeline, 'cmd_sheet'),                     mock.patch.object(pipeline, 'post_icon', return_value={'flags': [], 'applied': []}),                     mock.patch('sys.stdout'):
                pipeline.main(['refine', str(path)])
            feedback, refs = sent[0]
            self.assertEqual(refs, ['0x06003429.png', '0x06001370.png'])
            self.assertIn('The SECOND reference image is the remastered icon', feedback)
            spells['icons'][0]['accepted'] = False
            pipeline.save_manifest(folder / 'batches' / 'spells.json', spells)
            with self.assertRaisesRegex(ValueError, 'not accepted'):
                pipeline.references(path, scrolls, icon)

    @unittest.skipUnless(_HAVE_IMAGE_DEPS, 'numpy/Pillow unavailable (the icon pipeline is a content tool)')
    def test_every_kind_of_refine_asks_to_keep_the_transparent_background(self):
        # A spell refine that said only "the background as it is" came back on an opaque background, every time.
        for kind in prompts.KINDS:
            self.assertIn('fully transparent background', pipeline.refine_reference({'name': 'b', 'kind': kind}))

    def test_specs_without_an_object_or_with_unknown_fields_are_refused(self):
        with self.assertRaises(ValueError):
            prompts.build({'orientation': 'up'})
        with self.assertRaises(ValueError):
            prompts.build({'object': 'a key', 'colour': 'green'})


class IconBatchTest(unittest.TestCase):
    def test_an_icon_moves_through_its_stages(self):
        manifest = batch.new('batch-01', [('0x6001415', '')])
        icon = batch.find(manifest, '0x06001415')
        self.assertEqual(icon['did'], '0x06001415')
        self.assertEqual(batch.stage(icon), 'object')
        batch.set_fields(manifest, '0x06001415', ['object=a key', 'opening=the hole in the bow'])
        self.assertEqual(batch.stage(icon), 'concept')
        self.assertEqual(batch.spec(icon), {'object': 'a key', 'opening': 'the hole in the bow'})
        batch.set_fields(manifest, '0x06001415', ['concept=c.png', 'final=f.png', 'accepted=true'])
        self.assertEqual(batch.stage(icon), 'done')

    def test_bad_dids_duplicates_and_fields_are_refused(self):
        with self.assertRaises(ValueError):
            batch.new('b', [('0x02000125', 'a setup, not an icon')])
        manifest = batch.new('b', [('0x06001415', 'a key')])
        with self.assertRaises(ValueError):
            batch.add_icon(manifest, '0x06001415')
        batch.set_fields(manifest, '0x06001415', ['colour=keep'])
        self.assertEqual(batch.find(manifest, '0x06001415')['colour'], 'keep')
        for values in (['colour=green'], ['accepted=yes'], ['object']):
            with self.assertRaises(ValueError):
                batch.set_fields(manifest, '0x06001415', values)


class ImageGenClientTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.server = Path(folder.name) / 'fake_server.py'
        self.server.write_text(FAKE_SERVER, encoding='utf-8')

    def client(self):
        client = imagegen.ImageGen(command=[sys.executable, str(self.server)])
        self.addCleanup(client.close)
        return client

    def test_overlapping_calls_each_get_their_own_image(self):
        client = self.client()
        results = {}

        def generate(session):
            results[session] = client.generate('a key', [], session, 'C:/out')

        threads = [threading.Thread(target=generate, args=(name,)) for name in ('icon-a', 'icon-b')]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(timeout=30)
        self.assertEqual(results, {'icon-a': Path('C:/out/icon-a-v1.png'), 'icon-b': Path('C:/out/icon-b-v1.png')})

    def test_a_failed_call_raises_the_servers_explanation(self):
        with self.assertRaisesRegex(imagegen.ImageGenError, 'image generation is unavailable'):
            self.client().refine('broken', 'the fingers point up')

    def test_a_taken_session_name_is_told_apart_from_other_failures(self):
        with self.assertRaises(imagegen.SessionExists):
            self.client().generate('a key', [], 'taken', 'C:/out')

    def test_a_server_that_exits_fails_the_waiting_call(self):
        with self.assertRaisesRegex(imagegen.ImageGenError, 'exited'):
            self.client().generate('a key', [], 'gone', 'C:/out')

    def test_a_server_that_stops_answering_is_ended_so_later_calls_fail_at_once(self):
        client = self.client()
        with mock.patch.object(imagegen, 'CALL_TIMEOUT', 1):
            with self.assertRaisesRegex(imagegen.ImageGenError, 'did not answer'):
                client.generate('a key', [], 'silent', 'C:/out')
            # The timeout marks the server gone itself, so this refuses up front rather than racing the reader (#3742).
            with self.assertRaisesRegex(imagegen.ImageGenError, 'exited'):
                client.generate('a key', [], 'icon-a', 'C:/out')


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'Pillow unavailable (the icon pipeline is a content tool)')
class AcceptTest(unittest.TestCase):
    def test_accepting_files_the_approved_concept_and_deletes_the_other_drafts(self):
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            (folder / 'batches').mkdir()
            (folder / 'concepts').mkdir()
            (folder / 'final').mkdir()
            for version in (1, 2, 3):
                (folder / 'concepts' / f'icon-0x06001415-v{version}.png').write_bytes(b'v%d' % version)
            (folder / 'concepts' / 'icon-0x06001416-v1.png').write_bytes(b'another icon')
            (folder / 'final' / '0x06001415.png').write_bytes(b'final')
            manifest_path = folder / 'batches' / 'b.json'
            manifest = batch.new('b', [('0x06001415', 'a key')])
            batch.set_fields(manifest, '0x06001415', ['session=icon-0x06001415', 'final=final/0x06001415.png',
                                                      'concept=concepts/icon-0x06001415-v2.png'])
            pipeline.save_manifest(manifest_path, manifest)
            pipeline.main(['batch', 'accept', str(manifest_path)])
            icon = batch.load(manifest_path)['icons'][0]
            self.assertTrue(icon['accepted'])
            self.assertEqual(icon['concept'], 'concepts/0x06001415.png')
            self.assertEqual((folder / 'concepts' / '0x06001415.png').read_bytes(), b'v2')
            self.assertEqual(sorted(path.name for path in (folder / 'concepts').iterdir()),
                             ['0x06001415.png', 'icon-0x06001416-v1.png'])

    def test_an_accept_that_stopped_after_filing_the_concept_can_be_repeated(self):
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            for name in ('batches', 'concepts', 'final'):
                (folder / name).mkdir()
            (folder / 'concepts' / '0x06001415.png').write_bytes(b'v2')  # filed, but the manifest was not saved
            (folder / 'concepts' / 'icon-0x06001415-v1.png').write_bytes(b'v1')
            (folder / 'final' / '0x06001415.png').write_bytes(b'final')
            manifest_path = folder / 'batches' / 'b.json'
            manifest = batch.new('b', [('0x06001415', 'a key')])
            batch.set_fields(manifest, '0x06001415', ['final=final/0x06001415.png',
                                                      'concept=concepts/icon-0x06001415-v2.png'])
            pipeline.save_manifest(manifest_path, manifest)
            pipeline.main(['batch', 'accept', str(manifest_path), '0x06001415'])
            self.assertEqual(batch.load(manifest_path)['icons'][0]['concept'], 'concepts/0x06001415.png')
            self.assertEqual([path.name for path in (folder / 'concepts').iterdir()], ['0x06001415.png'])

    def test_accepting_an_icon_that_reuses_another_icons_accepted_concept_copies_it(self):
        # #3267: the Banderling Head posted with the Banderling Mask's approved drawing took it from the mask.
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            for name in ('batches', 'concepts', 'final'):
                (folder / name).mkdir()
            (folder / 'concepts' / '0x06001415.png').write_bytes(b'mask')
            for did in ('0x06001415', '0x06001416'):
                (folder / 'final' / f'{did}.png').write_bytes(b'final')
            earlier = batch.new('a', [('0x06001415', 'a mask')])
            batch.set_fields(earlier, '0x06001415', ['final=final/0x06001415.png', 'concept=concepts/0x06001415.png',
                                                     'accepted=true'])
            pipeline.save_manifest(folder / 'batches' / 'a.json', earlier)
            manifest_path = folder / 'batches' / 'b.json'
            manifest = batch.new('b', [('0x06001416', 'a head')])
            batch.set_fields(manifest, '0x06001416', ['final=final/0x06001416.png', 'concept=concepts/0x06001415.png'])
            pipeline.save_manifest(manifest_path, manifest)
            pipeline.main(['batch', 'accept', str(manifest_path)])
            self.assertEqual(batch.load(manifest_path)['icons'][0]['concept'], 'concepts/0x06001416.png')
            self.assertEqual((folder / 'concepts' / '0x06001415.png').read_bytes(), b'mask')
            self.assertEqual((folder / 'concepts' / '0x06001416.png').read_bytes(), b'mask')

    def test_a_draft_another_icon_reuses_survives_its_own_icons_accept(self):
        # The puzzle posted with its basic puzzle's first draft, accepted in one run with the basic puzzle (v2).
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            for name in ('batches', 'concepts', 'final'):
                (folder / name).mkdir()
            for version in (1, 2):
                (folder / 'concepts' / f'icon-0x06001415-v{version}.png').write_bytes(b'v%d' % version)
            for did in ('0x06001415', '0x06001416'):
                (folder / 'final' / f'{did}.png').write_bytes(b'final')
            manifest_path = folder / 'batches' / 'b.json'
            manifest = batch.new('b', [('0x06001415', 'a puzzle'), ('0x06001416', 'an advanced puzzle')])
            batch.set_fields(manifest, '0x06001415', ['final=final/0x06001415.png',
                                                      'concept=concepts/icon-0x06001415-v2.png'])
            batch.set_fields(manifest, '0x06001416', ['final=final/0x06001416.png',
                                                      'concept=concepts/icon-0x06001415-v1.png'])
            pipeline.save_manifest(manifest_path, manifest)
            pipeline.main(['batch', 'accept', str(manifest_path)])
            self.assertEqual((folder / 'concepts' / '0x06001415.png').read_bytes(), b'v2')
            self.assertEqual((folder / 'concepts' / '0x06001416.png').read_bytes(), b'v1')

    def test_a_post_that_cannot_replace_every_output_puts_the_previous_set_back(self):
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            outputs = [folder / name for name in ('a.png', 'a.json')]
            staged = [path.with_name(path.name + '.new') for path in outputs]
            for path in outputs:
                path.write_bytes(b'old')
            for path in staged:
                path.write_bytes(b'new')
            real_replace = Path.replace

            def locked_report(path, target):
                if Path(target) == outputs[1] and path == staged[1]:
                    raise PermissionError(13, 'locked')  # the report is open elsewhere
                return real_replace(path, target)

            with mock.patch.object(Path, 'replace', locked_report), self.assertRaises(PermissionError):
                pipeline._replace_together(staged, outputs)
            self.assertEqual([path.read_bytes() for path in outputs], [b'old', b'old'])

    def test_generate_moves_past_a_session_name_an_earlier_run_took(self):
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            (folder / 'batches').mkdir()
            manifest_path = folder / 'batches' / 'b.json'
            pipeline.save_manifest(manifest_path, batch.new('b', [('0x06001415', 'a key')]))
            taken = {'icon-0x06001415', 'icon-0x06001415-2'}

            class Client:
                def __init__(self):
                    self.tried = []

                def generate(self, prompt, references, session, output_dir):
                    self.tried.append(session)
                    if session in taken:
                        raise imagegen.SessionExists('code: SESSION_EXISTS')
                    return Path(output_dir) / f'{session}-v1.png'

                def __enter__(self):
                    return self

                def __exit__(self, *_):
                    pass

            client = Client()

            def post(path, icon, image):
                icon['concept'], icon['final'] = str(image), 'final/0x06001415.png'
                return {'flags': [], 'applied': []}

            with mock.patch.object(pipeline.imagegen, 'ImageGen', return_value=client), \
                    mock.patch.object(pipeline, 'write_references'), mock.patch.object(pipeline, 'post_icon', post), \
                    mock.patch.object(pipeline, 'cmd_sheet'), mock.patch('sys.stdout'):
                # The same icon named twice, in two spellings, is generated once.
                pipeline.main(['generate', str(manifest_path), '0x06001415', '0x6001415'])
            self.assertEqual(client.tried, ['icon-0x06001415', 'icon-0x06001415-2', 'icon-0x06001415-3'])
            self.assertEqual(batch.load(manifest_path)['icons'][0]['session'], 'icon-0x06001415-3')

    def test_a_sheet_held_open_by_a_viewer_is_saved_once_it_is_let_go(self):
        # Twice a review sheet open in the image viewer refused the save (OSError, EINVAL).
        with tempfile.TemporaryDirectory() as root:
            out = Path(root) / 'sheet.png'
            image = Image.new('RGB', (4, 4))
            real_save = Image.Image.save
            refusals = iter([OSError(22, 'Invalid argument')] * 2)

            def held_save(self, *args, **kwargs):
                refusal = next(refusals, None)
                if refusal:
                    raise refusal
                return real_save(self, *args, **kwargs)

            with mock.patch.object(Image.Image, 'save', held_save), mock.patch.object(pipeline.time, 'sleep'):
                pipeline.save_sheet(image, out)
            self.assertTrue(out.is_file())

    def test_a_large_batch_sheet_is_split_into_pages_and_stale_pages_go(self):
        with tempfile.TemporaryDirectory() as root:
            review = Path(root)
            built = []

            def build(page):
                built.append(len(page))
                return Image.new('RGB', (2, 2))

            with mock.patch.object(pipeline, 'REVIEW', review):
                (review / 'batch-05.png').write_bytes(b'old single page')
                (review / 'batch-05-contact.png').write_bytes(b'another sheet')
                paths = pipeline.save_pages('batch-05', list(range(50)), build)
                self.assertEqual([path.name for path in paths], ['batch-05-1.png', 'batch-05-2.png', 'batch-05-3.png'])
                self.assertEqual(built, [24, 24, 2])
                self.assertEqual(sorted(path.name for path in review.iterdir()),
                                 ['batch-05-1.png', 'batch-05-2.png', 'batch-05-3.png', 'batch-05-contact.png'])
                # Smaller again: one page under the plain name, and the numbered pages are removed.
                self.assertEqual([path.name for path in pipeline.save_pages('batch-05', list(range(5)), build)],
                                 ['batch-05.png'])
                self.assertEqual(sorted(path.name for path in review.iterdir()),
                                 ['batch-05-contact.png', 'batch-05.png'])

    def test_each_fresh_generation_gets_a_new_session(self):
        self.assertEqual(pipeline.session_name({'did': '0x06001415', 'session': ''}), 'icon-0x06001415')
        self.assertEqual(pipeline.session_name({'did': '0x06001415', 'session': 'icon-0x06001415'}), 'icon-0x06001415-2')
        self.assertEqual(pipeline.session_name({'did': '0x06001415', 'session': 'icon-0x06001415-2'}), 'icon-0x06001415-3')


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'Pillow unavailable (the icon pipeline is a content tool)')
class RetailExportTest(unittest.TestCase):
    def test_icons_load_in_the_format_the_export_recorded(self):
        with tempfile.TemporaryDirectory() as folder:
            export = Path(folder)
            (export / 'textures').mkdir()
            Image.new('RGBA', (32, 32), (10, 20, 30, 0)).save(export / 'textures' / '06001415.png')
            Image.new('RGB', (32, 32), (90, 60, 30)).save(export / 'textures' / '06001416.jpg')
            (export / 'item_icons.json').write_text(json.dumps({'icons': {
                '0x06001415': 'textures/06001415.png', '0x06001416': 'textures/06001416.jpg'}}))
            with mock.patch.object(pipeline, 'EXPORT', export):
                self.assertEqual(pipeline.retail('0x6001415').getpixel((0, 0))[3], 0)
                self.assertEqual(pipeline.retail('0x06001416').getpixel((0, 0))[3], 255)
                with self.assertRaises(SystemExit):
                    pipeline.retail('0x06009999')

    def test_a_character_icon_loads_with_its_black_ground_keyed(self):
        # #7662: the skill and attribute icons are opaque on black; an item icon that is black at its edge is not.
        with tempfile.TemporaryDirectory() as folder:
            export = Path(folder)
            (export / 'textures').mkdir()
            for stem in ('06000165', '06001415'):
                Image.new('RGB', (20, 20), (0, 0, 0)).save(export / 'textures' / f'{stem}.png')
            (export / 'item_icons.json').write_text(json.dumps({'icons': {
                '0x06000165': 'textures/06000165.png', '0x06001415': 'textures/06001415.png'}}))
            (export / 'character_icons.json').write_text(json.dumps({
                'skills': [{'id': 6, 'name': 'Melee Defense', 'icon': 0x06000165}], 'attributes': [], 'vitals': []}))
            with mock.patch.object(pipeline, 'EXPORT', export), \
                    mock.patch.object(pipeline, 'CHARACTER_ICONS', export / 'character_icons.json'), \
                    mock.patch.dict(pipeline._EXPORTED, clear=True):
                self.assertEqual(pipeline.retail('0x06000165').getpixel((0, 0))[3], 0)
                self.assertEqual(pipeline.retail('0x06001415').getpixel((0, 0))[3], 255)


if __name__ == '__main__':
    unittest.main()
