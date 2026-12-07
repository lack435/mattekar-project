"""The Remastered sign pipeline: reading banner art out of datpipe's reports, batch manifests and prompts
(tools/signs/catalog.py, pipeline.py, prompts.py)."""
import json
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.signs import catalog, prompts

try:
    from PIL import Image
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:
    # Outside the guard: with Pillow present, a broken pipeline import must fail, not skip.
    from tools.signs import pipeline
_SKIP_REASON = 'Pillow unavailable (the sign pipeline is a content tool)'

INSPECT = '''Setup 0x020006EF
  part[0] = 0x010019A5
    GfxObj 0x010019A5: flags=HasDrawing  verts=60  polys=62  physicsPolys=0  surfaces=3
      surface[0] = 0x080001C9
      surface[1] = 0x08000D13
      surface[2] = 0x080001C8
      poly[0] pts=3 sides=None stip=Positive posSurf=0x080001C9 negSurf=0x080001C9 V=[0,1,2]
      poly[32] pts=4 sides=None stip=None posSurf=0x08000D13 negSurf=0x08000D13 V=[32,33,34,35]
      poly[37] pts=3 sides=None stip=None posSurf=0x080001C8 negSurf=0x080001C8 V=[36,37,38]
'''

INSPECT_GHARUNDIM = '''Setup 0x020006E1
  part[0] = 0x01001988
    GfxObj 0x01001988: flags=HasDrawing, HasDIDDegrade  verts=120  polys=129  physicsPolys=0  surfaces=3
      surface[0] = 0x08000D1D
      surface[1] = 0x08000D62
      surface[2] = 0x08000D63
      poly[0] pts=3 sides=None stip=Positive posSurf=0x08000D1D negSurf=0x00000000 V=[0,1,2]
      poly[1] pts=4 sides=None stip=None posSurf=0x08000D62 negSurf=0x08000D62 V=[3,4,5,6]
'''

INSPECT_SURFACE = r'''=== surface 0x08000D62 (Surface) ===
  Type          = Base1Image
  SurfaceTexture 0x05001850: Textures=[0x06005D59,0x06005D59]  (datpipe uses [0])
    [0] 0x06005D59: portal=True highres=False
        -> out\probe_tex\06005D59_portal.png  (+raw 32768B)
    [1] 0x06005D59: portal=True highres=False
        -> out\probe_tex\06005D59_portal.png  (+raw 32768B)
=== surface 0x08000D63 (Surface) ===
  Type          = Base1ClipMap
    [0] 0x060050EB: portal=False highres=True
        -> out\probe_tex\060050EB_highres.png  (+raw 16384B)
    [1] 0x060050EC: portal=True highres=False
        -> out\probe_tex\060050EC_portal.png  (+raw 4096B)
'''


class CatalogTest(unittest.TestCase):
    def test_setup_surfaces_in_part_order(self):
        self.assertEqual(catalog.setup_surfaces(INSPECT), ['0x080001C9', '0x08000D13', '0x080001C8'])

    def test_a_listed_surface_no_polygon_draws_is_not_a_sign(self):
        # Every Gharu'ndim banner's GfxObj lists a clip-map medallion surface that no polygon uses.
        self.assertEqual(catalog.setup_surfaces(INSPECT_GHARUNDIM), ['0x08000D1D', '0x08000D62'])

    def test_surface_textures_take_the_first_decoded_png(self):
        found = catalog.surface_textures(INSPECT_SURFACE)
        self.assertEqual(found['0x08000D62'], {'type': 'Base1Image', 'png': r'out\probe_tex\06005D59_portal.png'})
        self.assertEqual(found['0x08000D63']['png'], r'out\probe_tex\060050EB_highres.png')

    def test_own_surfaces_drop_shared_frame_and_cloth(self):
        own = catalog.own_surfaces({
            'arwic': ['0x080001C9', '0x08000CF6', '0x080001C8'],
            'holtburg': ['0x080001C9', '0x08000D13', '0x080001C8'],
            'al-arqas': ['0x08000D1D', '0x08000D62'],
            'yaraq': ['0x08000D1D', '0x08000D22'],
        })
        self.assertEqual(own, {'arwic': ['0x08000CF6'], 'holtburg': ['0x08000D13'],
                               'al-arqas': ['0x08000D62'], 'yaraq': ['0x08000D22']})

    def test_shop_face_is_the_rig_texture_change(self):
        report = '{"clothing_base":"0x100000C8","setup":"0x02000290","texture_changes":[{"part":0,"old":83891055,"new":83889906}]}'
        self.assertEqual(catalog.face_texture(report), '0x05000EF2')
        with self.assertRaises(ValueError):
            catalog.face_texture('{"texture_changes":[]}')

    def test_every_banner_town_is_listed_once(self):
        setups = [setup for setup, _, _ in catalog.TOWN_BANNERS]
        self.assertEqual(len(setups), len(set(setups)))
        self.assertTrue({culture for _, _, culture in catalog.TOWN_BANNERS} <= set(catalog.CULTURES))


class PromptTest(unittest.TestCase):
    def test_lettering_is_spelled_and_gold_named(self):
        text = prompts.build({'subject': 'arches over hills', 'lettering': 'Arwic'}, 'aluvian', gold=True)
        self.assertIn('spell exactly "Arwic"', text)
        self.assertIn('SECOND reference', text)
        self.assertNotIn('SECOND reference', prompts.build({'subject': 'x'}, 'sho'))

    def test_rejects_a_bad_spec(self):
        with self.assertRaises(ValueError):
            prompts.build({}, 'aluvian')
        with self.assertRaises(ValueError):
            prompts.build({'subject': 'x', 'colour': 'red'}, 'aluvian')
        with self.assertRaises(ValueError):
            prompts.build({'subject': 'x'}, 'viamontian')


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class ManifestTest(unittest.TestCase):
    ROWS = [
        {'setup': '0x020006EA', 'town': 'Arwic', 'culture': 'aluvian', 'surface': '0x08000CF6'},
        {'setup': '0x020006EF', 'town': 'Holtburg', 'culture': 'aluvian', 'surface': '0x08000D13'},
        {'setup': '0x020006E1', 'town': 'Al-Arqas', 'culture': 'gharundim', 'surface': '0x08000D62'},
    ]

    def test_new_takes_faces_of_a_culture_minus_skipped(self):
        manifest = pipeline.new_manifest('b', self.ROWS, skip={'0x020006EF'})
        self.assertEqual([s['town'] for s in manifest['signs']], ['Arwic', 'Al-Arqas'])
        self.assertEqual([s['town'] for s in pipeline.new_manifest('b', self.ROWS, 'gharundim')['signs']],
                         ['Al-Arqas'])
        self.assertEqual(manifest['signs'][0]['lettering'], 'Arwic')
        # A catalog exported before drawn-only surfaces still carries an undrawn medallion row.
        legacy = self.ROWS + [{'setup': '0x020006E1', 'town': 'Al-Arqas', 'culture': 'gharundim',
                               'surface': '0x08000D63', 'role': 'medallion'}]
        self.assertEqual([s['surface'] for s in pipeline.new_manifest('b', legacy, 'gharundim')['signs']],
                         ['0x08000D62'])

    def test_stages(self):
        sign = pipeline.new_manifest('b', self.ROWS)['signs'][0]
        self.assertEqual(pipeline.stage(sign), 'describe')
        pipeline.set_fields(sign, ['subject=arches'])
        self.assertEqual(pipeline.stage(sign), 'generate')
        sign['final'] = 'final/x.png'
        self.assertEqual(pipeline.stage(sign), 'review')
        pipeline.set_fields(sign, ['accepted=true'])
        self.assertEqual(pipeline.stage(sign), 'accepted')
        with self.assertRaises(SystemExit):
            pipeline.set_fields(sign, ['town=Elsewhere'])

    def test_post_files_the_concept_and_keeps_the_retail_aspect(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp) / 'remastered-signs'
            (base / 'batches').mkdir(parents=True)
            export = Path(temp) / 'export'
            export.mkdir()
            Image.new('RGB', (128, 256)).save(export / '0x08000CFB.png')
            Image.new('RGB', (900, 1700), (40, 90, 40)).save(Path(temp) / 'sign-v1.png')
            sign = {'surface': '0x08000CFB'}
            with mock.patch.object(pipeline, 'EXPORT', export):
                pipeline.post(base / 'batches' / 'b.json', sign, Path(temp) / 'sign-v1.png')
            self.assertEqual(sign, {'surface': '0x08000CFB', 'concept': 'concepts/sign-v1.png',
                                    'final': 'final/0x08000CFB.png'})
            with Image.open(base / sign['final']) as final:
                self.assertEqual(final.size, (512, 1024))
            self.assertTrue((base / sign['concept']).is_file())


    def test_a_portrait_gets_a_canvas_weave_and_a_landscape_panel_is_shown_upright(self):
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp) / 'remastered-signs'
            (base / 'batches').mkdir(parents=True)
            export = Path(temp) / 'export'
            export.mkdir()
            # A landscape frame stores its picture a quarter-turn round; the pipeline works on it upright.
            Image.new('RGB', (256, 512)).save(export / '0x0800161F.png')
            (export / 'catalog.json').write_text(json.dumps({'signs': [
                {'surface': '0x0800161F', 'culture': 'portrait', 'rotate': -90}]}), encoding='utf-8')
            Image.new('RGB', (1700, 900), (120, 120, 120)).save(Path(temp) / 'sign-v1.png')
            sign = {'surface': '0x0800161F', 'culture': 'portrait'}
            with mock.patch.object(pipeline, 'EXPORT', export):
                self.assertEqual(pipeline.retail('0x0800161F').size, (512, 256))
                pipeline.post(base / 'batches' / 'b.json', sign, Path(temp) / 'sign-v1.png')
            with Image.open(base / sign['final']) as final:
                self.assertEqual(final.size, (1024, 512))
                grey = final.convert('L')
                values = list(grey.getdata())
            mean = sum(values) / len(values)
            spread = (sum((v - mean) ** 2 for v in values) / len(values)) ** .5
            # The flat grey concept comes back woven, at about its own brightness.
            self.assertGreater(spread, 5)
            self.assertAlmostEqual(mean, 120, delta=6)

    def test_the_canvas_weave_keeps_a_highlight_bright(self):
        from tools.signs import canvas  # noqa: PLC0415
        woven = canvas.apply(Image.new('RGB', (256, 256), (240, 240, 240))).convert('L')
        values = list(woven.getdata())
        self.assertAlmostEqual(sum(values) / len(values), 240, delta=3)


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class ReviewFeedbackTest(unittest.TestCase):
    """The review page's Submit: rounds append, bad entries are refused, an earlier version can be picked."""

    def test_rounds_append_and_validate(self):
        from tools.signs import review  # noqa: PLC0415 -- review imports pipeline
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp) / 'remastered-signs'
            for sub in ('batches', 'concepts', 'final'):
                (base / sub).mkdir(parents=True)
            (base / 'concepts' / 'sign-0x08000CF6-v1.png').write_bytes(b'png')
            (base / 'final' / '0x08000CF6.png').write_bytes(b'png')
            manifest = pipeline.new_manifest('batch-x', ManifestTest.ROWS[:1])
            manifest['signs'][0].update(subject='arches', concept='concepts/sign-0x08000CF6-v1.png',
                                        final='final/0x08000CF6.png')
            path = base / 'batches' / 'batch-x.json'
            pipeline.save(path, manifest)
            with mock.patch.object(pipeline, 'REVIEW', Path(temp) / 'review'):
                first = review.save_feedback(path, {'signs': [{'surface': '0x08000CF6', 'verdict': 'ok'}]})
                second = review.save_feedback(path, {'signs': [{
                    'surface': '0x08000cf6', 'verdict': 'change', 'version': 'concepts/sign-0x08000CF6-v1.png'}]})
                self.assertEqual((first['round'], second['round']), (1, 2))
                self.assertEqual(second['signs'][0]['surface'], '0x08000CF6')
                for bad in ({'surface': '0x08000CF6', 'verdict': 'change'},
                            {'surface': '0x08000CF6', 'verdict': 'maybe'},
                            {'surface': '0x08000CF6', 'verdict': 'change', 'version': 'concepts/other.png'},
                            {'surface': '0x08000D13', 'verdict': 'ok'}):
                    with self.assertRaises(ValueError):
                        review.save_feedback(path, {'signs': [bad]})
                latest = review.latest_feedback(review.feedback_path(manifest))
                self.assertEqual([(entry['verdict'], entry['round']) for entry in latest], [('change', 2)])


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class ReviewServerGuardTest(unittest.TestCase):
    """The review server serves retail art, so only its own page may read or frame it."""

    def test_cross_site_requests_are_refused(self):
        import http.client  # noqa: PLC0415
        import threading  # noqa: PLC0415
        from tools.signs import review  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / 'remastered-signs' / 'batches' / 'batch-x.json'
            path.parent.mkdir(parents=True)
            pipeline.save(path, pipeline.new_manifest('batch-x', ManifestTest.ROWS[:1]))
            server = review.make_server(path)
            thread = threading.Thread(target=server.serve_forever, daemon=True)
            thread.start()
            port = server.server_address[1]
            try:
                def get(headers):
                    connection = http.client.HTTPConnection('127.0.0.1', port, timeout=10)
                    connection.request('GET', '/', headers={'Host': f'127.0.0.1:{port}', **headers})
                    response = connection.getresponse()
                    response.read()
                    connection.close()
                    return response
                own = get({'Sec-Fetch-Site': 'same-origin'})
                self.assertEqual(own.status, 200)
                self.assertEqual(own.getheader('X-Frame-Options'), 'DENY')
                self.assertEqual(own.getheader('Cross-Origin-Resource-Policy'), 'same-origin')
                self.assertEqual(get({}).status, 200)  # direct navigation from an older browser
                self.assertEqual(get({'Sec-Fetch-Site': 'cross-site'}).status, 403)
                self.assertEqual(get({'Origin': 'http://evil.example'}).status, 403)
                self.assertEqual(get({'Host': 'evil.example'}).status, 403)
            finally:
                server.shutdown()
                server.server_close()


if __name__ == '__main__':
    unittest.main()
