"""The batch review page (tools/icons/review.py): Submit writes the reviewer's notes for the agent, every round is
kept, and a revised final shows up as a new revision."""
import contextlib
import http.client
import io
import json
import tempfile
import threading
import unittest
from pathlib import Path
from unittest import mock

try:
    import numpy  # noqa: F401
    from PIL import Image
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:  # outside the guard: a broken project import must fail, not skip
    from tools.icons import batch, pipeline, review


@unittest.skipUnless(_HAVE_IMAGE_DEPS, 'Pillow unavailable (the icon pipeline is a content tool)')
class ReviewPageTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.art = self.root / 'remastered-icons'
        for name in ('batches', 'concepts', 'final'):
            (self.art / name).mkdir(parents=True)
        for version in (1, 2):
            Image.new('RGBA', (64, 64), (200, 40, 40, 255)).save(self.art / 'concepts' / f'icon-0x06001415-v{version}.png')
        for did in ('0x06001415', '0x06001416'):
            Image.new('RGBA', (64, 64), (200, 40, 40, 255)).save(self.art / 'final' / f'{did}.png')
        self.final = self.art / 'final' / '0x06001415.png'
        # 0x06001417 has not been generated yet.
        manifest = batch.new('batch-test', [('0x06001415', 'a key'), ('0x06001416', 'a ring'), ('0x06001417', 'a cup')])
        batch.set_fields(manifest, '0x06001415', ['final=final/0x06001415.png',
                                                  'concept=concepts/icon-0x06001415-v2.png'])
        batch.set_fields(manifest, '0x06001416', ['final=final/0x06001416.png'])
        self.manifest = self.art / 'batches' / 'batch-test.json'
        pipeline.save_manifest(self.manifest, manifest)
        patcher = mock.patch.object(pipeline, 'REVIEW', self.root / 'review')
        patcher.start()
        self.addCleanup(patcher.stop)
        self.server = review.make_server(self.manifest)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.port = self.server.server_address[1]

    def request(self, method, path, body=None, headers=None):
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=30)
        self.addCleanup(connection.close)
        headers = dict({'Content-Type': 'application/json'} if body is not None else {}, **(headers or {}))
        connection.request(method, path, body=json.dumps(body) if body is not None else None, headers=headers)
        response = connection.getresponse()
        return response.status, response.read()

    def submit(self, icons):
        status, body = self.request('POST', '/feedback', {'icons': icons})
        return status, json.loads(body)

    def test_submitting_writes_every_round_for_the_agent(self):
        status, _ = self.submit([{'did': '0x6001415', 'verdict': 'change', 'note': 'the bow is round', 'seen': 'a'},
                                 {'did': '0x06001416', 'verdict': 'ok'}])
        self.assertEqual(status, 200)
        status, _ = self.submit([{'did': '0x06001415', 'verdict': 'change', 'version': 'concepts/icon-0x06001415-v1.png'}])
        self.assertEqual(status, 200)
        record = json.loads((self.root / 'review' / 'batch-test-feedback.json').read_text(encoding='utf-8'))
        self.assertEqual(record['manifest'], str(self.manifest.resolve()))
        self.assertEqual([submitted['round'] for submitted in record['rounds']], [1, 2])
        self.assertEqual(record['rounds'][0]['icons'][0], {'did': '0x06001415', 'verdict': 'change',
                                                           'note': 'the bow is round', 'version': '', 'seen': 'a'})
        # The page shows each icon's latest entry.
        latest = {entry['did']: entry for entry in json.loads(self.request('GET', '/state')[1])['feedback']}
        self.assertEqual(latest['0x06001415']['round'], 2)
        self.assertEqual(latest['0x06001416']['verdict'], 'ok')
        # What the agent reads: only the rounds after the last one it handled.
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            review.show_feedback(self.manifest, after=1, wait=True)
        self.assertIn('round 2', out.getvalue())
        self.assertIn('[use concepts/icon-0x06001415-v1.png]', out.getvalue())
        self.assertNotIn('the bow is round', out.getvalue())

    def test_submissions_at_the_same_moment_each_keep_their_round(self):
        # A double-clicked Submit: two handler threads append at once.
        results = []
        threads = [threading.Thread(target=lambda note=note: results.append(self.submit(
            [{'did': '0x06001415', 'verdict': 'change', 'note': note}])[0])) for note in ('first', 'second', 'third')]
        for thread in threads:
            thread.start()
        for thread in threads:
            thread.join(timeout=30)
        self.assertEqual(results, [200, 200, 200])
        record = json.loads((self.root / 'review' / 'batch-test-feedback.json').read_text(encoding='utf-8'))
        self.assertEqual([submitted['round'] for submitted in record['rounds']], [1, 2, 3])
        self.assertEqual(sorted(submitted['icons'][0]['note'] for submitted in record['rounds']),
                         ['first', 'second', 'third'])

    def test_a_submission_the_agent_could_not_act_on_is_refused(self):
        for icons in ([{'did': '0x06009999', 'verdict': 'ok'}],                       # not in the batch
                      [{'did': '0x06001415', 'verdict': 'change'}],                   # a change with nothing said
                      [{'did': '0x06001415', 'verdict': 'change', 'version': '../batches/batch-test.json'}],
                      [{'did': '0x06001417', 'verdict': 'ok'}],                       # no final to accept yet
                      []):
            self.assertEqual(self.submit(icons)[0], 400, icons)
        self.assertFalse((self.root / 'review' / 'batch-test-feedback.json').exists())

    def test_a_note_on_an_accepted_icon_reopens_it(self):
        # #4172: a set-wide change after a round's OKs were accepted reaches the agent as a reopen.
        manifest = batch.load(self.manifest)
        batch.set_fields(manifest, '0x06001416', ['accepted=true'])
        pipeline.save_manifest(self.manifest, manifest)
        self.assertEqual(self.submit([{'did': '0x06001416', 'verdict': 'ok'}])[0], 400)  # nothing new to say
        # A stale ok from a page that has not polled since the accept is dropped, not the whole round.
        status, record = self.submit([{'did': '0x06001416', 'verdict': 'ok', 'version': 'concepts/pruned-at-accept.png'},
                                      {'did': '0x06001415', 'verdict': 'change', 'note': 'thicker bow'}])
        self.assertEqual(status, 200)
        self.assertEqual([entry['did'] for entry in record['icons']], ['0x06001415'])
        status, record = self.submit([{'did': '0x06001416', 'verdict': 'change', 'note': 'match the set palette'},
                                      {'did': '0x06001415', 'verdict': 'change', 'note': 'thinner bow'}])
        self.assertEqual(status, 200)
        entries = {entry['did']: entry for entry in record['icons']}
        self.assertTrue(entries['0x06001416']['reopens'])
        self.assertNotIn('reopens', entries['0x06001415'])
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            review.show_feedback(self.manifest, after=1, wait=False)
        lines = {line.split()[0]: line for line in out.getvalue().splitlines()[1:]}
        self.assertIn('match the set palette', lines['0x06001416'])
        self.assertIn('reopens an accepted icon', lines['0x06001416'])
        self.assertNotIn('reopens', lines['0x06001415'])

    def test_a_batch_name_that_is_not_a_plain_name_is_refused(self):
        manifest = batch.load(self.manifest)
        manifest['name'] = '../../escaped'
        pipeline.save_manifest(self.manifest, manifest)
        with self.assertRaises(ValueError):
            review.make_server(self.manifest)

    def test_a_second_review_on_a_busy_port_fails_instead_of_shadowing_it(self):
        # Issue 4308: on Windows the second server bound beside the first, and the page kept answering for the
        # first batch. make_server, not serve: a regression would block in serve_forever rather than fail.
        with self.assertRaises(OSError):
            review.make_server(self.manifest, self.port).server_close()
        self.assertEqual(self.request('GET', '/state')[0], 200)

    def test_only_requests_addressed_to_the_loopback_server_are_answered(self):
        rebound = {'Host': f'attacker.example:{self.port}'}
        self.assertEqual(self.request('GET', '/state', headers=rebound)[0], 403)
        foreign = {'Origin': 'http://attacker.example'}
        self.assertEqual(self.request('POST', '/feedback', {'icons': []}, foreign)[0], 403)
        status, _ = self.request('POST', '/feedback', None, {'Content-Type': 'text/plain', 'Content-Length': '0'})
        self.assertEqual(status, 415)
        # Another page's <img> or form: no Origin on a no-cors GET, but Fetch Metadata says cross-site (#3737).
        cross_site = {'Sec-Fetch-Site': 'cross-site'}
        self.assertEqual(self.request('GET', '/tile/0x06001415/retail', headers=cross_site)[0], 403)
        self.assertEqual(self.request('POST', '/feedback', {'icons': []}, cross_site)[0], 403)

    def test_the_page_and_its_tiles_cannot_be_embedded_or_framed(self):
        connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=30)
        self.addCleanup(connection.close)
        connection.request('GET', '/', headers={'Sec-Fetch-Site': 'none'})
        response = connection.getresponse()
        response.read()
        self.assertEqual(response.status, 200)
        self.assertEqual(response.getheader('X-Frame-Options'), 'DENY')
        self.assertEqual(response.getheader('Content-Security-Policy'), "frame-ancestors 'none'")
        self.assertEqual(response.getheader('Cross-Origin-Resource-Policy'), 'same-origin')
        self.assertEqual(self.request('GET', '/state', headers={'Sec-Fetch-Site': 'same-origin'})[0], 200)

    def answered_after_the_server_closes(self, body, headers=None):
        """A POST's status, read only once the server has closed its end of the connection, as a loaded machine
        often reads it."""
        closed = threading.Event()
        close = self.server.shutdown_request

        def shutdown_request(request):
            close(request)
            closed.set()

        with mock.patch.object(self.server, 'shutdown_request', shutdown_request):
            connection = http.client.HTTPConnection('127.0.0.1', self.port, timeout=30)
            self.addCleanup(connection.close)
            connection.request('POST', '/feedback', body=json.dumps(body),
                               headers={'Content-Type': 'application/json', **(headers or {})})
            self.assertTrue(closed.wait(30))
            return connection.getresponse().status

    def test_a_refusal_reaches_the_client_after_the_connection_closes(self):
        # Refused with its body still unread, the connection used to be aborted on Windows (WinError 10053) before
        # the client read the answer (#3428). A body past the server's first buffered read leaves bytes unread.
        padded = {'icons': [], 'padding': ' ' * 65536}
        self.assertEqual(self.answered_after_the_server_closes(padded, {'Origin': 'http://attacker.example'}), 403)
        self.assertEqual(self.answered_after_the_server_closes({'padding': ' ' * (review._LIMIT * 1024)}), 413)
        for malformed in ('-1', '+0', '0_0', ''):
            self.assertEqual(self.request('POST', '/feedback', None, {'Content-Length': malformed})[0], 400, malformed)
        self.assertFalse((self.root / 'review' / 'batch-test-feedback.json').exists())

    def test_a_revised_final_shows_up_with_a_new_stamp_and_its_versions(self):
        first = json.loads(self.request('GET', '/state')[1])['icons'][0]
        self.assertEqual(first['versions'], ['concepts/icon-0x06001415-v1.png', 'concepts/icon-0x06001415-v2.png'])
        status, tile = self.request('GET', f"/tile/0x06001415/s32?v={first['stamp']}")
        self.assertEqual((status, Image.open(io.BytesIO(tile)).size), (200, (32, 32)))
        Image.new('RGBA', (80, 80), (40, 40, 200, 255)).save(self.final)  # what post writes after a refine
        revised = json.loads(self.request('GET', '/state')[1])['icons'][0]
        self.assertNotEqual(revised['stamp'], first['stamp'])
        # The page asking for the earlier revision is told to refresh, not given the new pixels under its name.
        self.assertEqual(self.request('GET', f"/tile/0x06001415/s32?v={first['stamp']}")[0], 409)
        self.assertEqual(self.request('GET', f"/tile/0x06001415/s32?v={revised['stamp']}")[0], 200)
        self.assertEqual(self.request('GET', '/version/0x06001415/concepts/0x06001416.png')[0], 404)

    def test_drafts_written_in_one_timestamp_tick_list_in_version_order(self):
        # ext4 can give back-to-back drafts one mtime and list them in any order (#4682).
        listing = {'icon-0x06001415-v10.png': 7, 'icon-0x06001415-v9.png': 7, 'icon-0x06001415-v2.png': 3,
                   '0x06001415.png': 9, 'icon-0x06001416-v1.png': 1}
        self.assertEqual(review.versions(self.root, '0x06001415', listing),
                         ['concepts/icon-0x06001415-v2.png', 'concepts/icon-0x06001415-v9.png',
                          'concepts/icon-0x06001415-v10.png', 'concepts/0x06001415.png'])

    def test_a_derived_icon_shows_the_master_it_was_made_from(self):
        # Its master is accepted in an earlier batch, as a family's master usually is.
        Image.new('RGBA', (64, 64), (40, 200, 40, 255)).save(self.art / 'final' / '0x06001400.png')
        earlier = batch.new('batch-early', [('0x06001400', 'a key')])
        batch.set_fields(earlier, '0x06001400', ['final=final/0x06001400.png', 'accepted=true'])
        pipeline.save_manifest(self.art / 'batches' / 'batch-early.json', earlier)
        manifest = batch.load(self.manifest)
        batch.set_fields(manifest, '0x06001416', ['derive_from=0x06001400'])
        pipeline.save_manifest(self.manifest, manifest)
        icons = {icon['did']: icon for icon in json.loads(self.request('GET', '/state')[1])['icons']}
        self.assertEqual((icons['0x06001416']['derive_from'], icons['0x06001415']['derive_from']), ('0x06001400', ''))
        status, tile = self.request('GET', '/master/0x06001416')
        self.assertEqual(status, 200)
        self.assertEqual(Image.open(io.BytesIO(tile)).convert('RGB').getpixel((48, 48)), (40, 200, 40))
        self.assertEqual(self.request('GET', '/master/0x06001415')[0], 404)  # not derived


if __name__ == '__main__':
    unittest.main()
