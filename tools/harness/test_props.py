"""The placed-prop pipeline (tools/props): manifests, part-mesh props, prompts and the review page's feedback."""
import json
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

from tools.props import prompts

try:
    import numpy  # noqa: F401 -- the finish needs it
    from PIL import Image  # noqa: F401
    _HAVE_IMAGE_DEPS = True
except ImportError:
    _HAVE_IMAGE_DEPS = False
if _HAVE_IMAGE_DEPS:
    # Outside the guard: with Pillow present, a broken pipeline import must fail, not skip.
    from tools.props import pipeline
_SKIP_REASON = 'Pillow or numpy unavailable (the prop pipeline is a content tool)'


def _part(z):
    return {'vertices': [[0, 0, z], [1, 0, z], [0, 1, z]], 'triangles': [0, 1, 2], 'colors': [[1, 1, 1, 1]] * 3,
            'uvs': [[0, 0]] * 3}


class PromptTest(unittest.TestCase):
    def test_placed_and_gold_references_are_named_only_when_given(self):
        spec = {'name': 'Mug', 'description': 'A mug.', 'colours': 'pewter', 'keep': 'the strap handle'}
        plain = prompts.build(spec)
        self.assertNotIn('second reference', plain)
        both = prompts.build(spec, 'pewter tableware', placed=True, gold=True)
        self.assertIn('the strap handle', both)
        self.assertIn('pewter tableware', both)
        self.assertIn('approved prop from this set', both)

    def test_a_fixture_is_briefed_as_a_master_makers_showpiece(self):
        spec = {'name': 'Brazier', 'description': 'A brazier.', 'colours': 'iron'}
        self.assertIn('ordinary workers', prompts.build(spec))
        fixture = prompts.build(spec, grade='fixture')
        self.assertIn('master smith', fixture)
        self.assertNotIn('ordinary workers', fixture)

    def test_rejects_a_spec_without_colours(self):
        with self.assertRaises(ValueError):
            prompts.build({'name': 'Mug', 'description': 'A mug.'})


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class ManifestTest(unittest.TestCase):
    def test_new_rows_and_stages(self):
        with tempfile.TemporaryDirectory() as temp:
            props = Path(temp) / 'props'
            props.mkdir()
            (props / 'mug.json').write_text(json.dumps(
                {'schema': 'mattekar.authored-prop.v1', 'parts': {'tin': _part(0)}}), encoding='utf-8')
            with mock.patch.object(pipeline, 'ROOT', Path(temp)), mock.patch.object(pipeline, 'PROPS', props), \
                    mock.patch.object(pipeline, 'WORK', Path(temp) / 'work'):
                manifest = pipeline.new_manifest('b', ['mug:0x20000e9:mug.json', 'chalice:0x020000E5'])
                mug, chalice = manifest['props']
                self.assertEqual((mug['setup'], mug['placed']), ('0x020000E9', 'props/mug.json'))
                self.assertEqual(chalice['placed'], '')
                self.assertEqual(pipeline.stage(mug), 'refs')
                refs = pipeline.refs_dir(mug)
                refs.mkdir(parents=True)
                (refs / 'retail_threequarter.png').write_bytes(b'png')
                self.assertEqual(pipeline.stage(mug), 'describe')
                pipeline.set_fields(mug, ['description=A mug.', 'colours=pewter'])
                self.assertEqual(pipeline.stage(mug), 'generate')
                for bad in (['x:0x01000618'], ['Bad Key:0x020000E9'], ['mug:0x020000E9', 'mug:0x020000E6'],
                            ['mug:0x020000E9:missing.json']):
                    with self.assertRaises(SystemExit):
                        pipeline.new_manifest('b', bad)

    def test_part_meshes_join_into_one_prop(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / 'parts').mkdir()
            (root / 'parts' / 'a.mesh.json').write_text(json.dumps(_part(0)), encoding='utf-8')
            (root / 'parts' / 'b.mesh.json').write_text(json.dumps(_part(1)), encoding='utf-8')
            with mock.patch.object(pipeline, 'ROOT', root), mock.patch.object(pipeline, 'WORK', root / 'work'):
                prop = {'key': 'plate', 'placed': pipeline.resolve_placed('parts/a.mesh.json+parts/b.mesh.json')}
                joined = json.loads(pipeline.placed_path(prop).read_text(encoding='utf-8'))
        self.assertEqual(joined['schema'], 'mattekar.authored-prop.v1')
        self.assertEqual(sorted(joined['parts']), ['a', 'b'])

    def test_furniture_height_matches_retail(self):
        # A table's top must stay where retail's is, or the tableware settled on it sinks into the boards.
        from tools.props import export  # noqa: PLC0415
        part = {'vertices': [[0, 0, 10], [5, 0, 10], [0, 5, 116.4]]}
        stretched = export.match_height(part, 92)
        heights = [vertex[2] for vertex in stretched['vertices']]
        self.assertEqual(min(heights), 10)
        self.assertAlmostEqual(max(heights) - min(heights), 92, places=3)
        self.assertEqual([vertex[:2] for vertex in stretched['vertices']], [[0, 0], [5, 0], [0, 5]])
        with tempfile.TemporaryDirectory() as temp:
            refs = Path(temp) / 'table' / 'refs'
            refs.mkdir(parents=True)
            (refs / 'retail.json').write_text(json.dumps({'extent_m': [1.34, 1.34, 0.92]}), encoding='utf-8')
            with mock.patch.object(pipeline, 'WORK', Path(temp)):
                prop = {'key': 'table'}
                self.assertIsNone(pipeline.retail_height_cm(prop))
                pipeline.set_fields(prop, ['height=retail'])
                self.assertAlmostEqual(pipeline.retail_height_cm(prop), 92)
                pipeline.set_fields(prop, ['height=1.2'])
                self.assertAlmostEqual(pipeline.retail_height_cm(prop), 1.2)
                for bad in ('tall', '0', '-3'):
                    with self.assertRaises(SystemExit):
                        pipeline.set_fields(prop, [f'height={bad}'])

    def test_a_twisted_box_is_squared_band_by_band(self):
        # The batch-16 sandstone bench: Meshy turned its plinth one way and its seat the other, and set its body off
        # centre. A 100 x 60 box turned 0 degrees at the floor and 8 at the top, drifting 5 cm off centre as it rises.
        import math
        from tools.props import export
        vertices, normals, faces = [], [], []
        rate, slide = math.radians(8) / 100, 0.05
        for level in range(0, 101, 2):
            turn = rate * level
            cos, sin = math.cos(turn), math.sin(turn)
            for x, y in ((-50, -30), (50, -30), (50, 30), (-50, 30), (0, -30), (0, 30), (-50, 0), (50, 0)):
                vertices.append([cos * x - sin * y + slide * level, sin * x + cos * y, float(level)])
                # The true normal of a side's middle on the twisted, leaning surface: across the side, cross up it.
                face = (1 if x > 0 else -1, 0) if y == 0 else (0, 1 if y > 0 else -1) if x == 0 else None
                faces.append(face)
                if face:
                    along = (-face[1], face[0])  # the side's own direction, local
                    across = (cos * along[0] - sin * along[1], sin * along[0] + cos * along[1], 0.0)
                    up = (rate * -(sin * x + cos * y) + slide, rate * (cos * x - sin * y), 1.0)
                    normal = (across[1] * up[2] - across[2] * up[1], across[2] * up[0] - across[0] * up[2],
                              across[0] * up[1] - across[1] * up[0])
                    length = math.sqrt(sum(value * value for value in normal))
                    normals.append([value / length for value in normal])
                else:
                    normals.append([1.0, 0.0, 0.0])
        straight = export.untwist({'vertices': vertices, 'normals': normals}, least=8)
        for level in (0, 50, 100):
            ring = [vertex for vertex in straight['vertices'] if vertex[2] == level]
            xs, ys = [vertex[0] for vertex in ring], [vertex[1] for vertex in ring]
            self.assertAlmostEqual(max(xs) - min(xs), 100, delta=1.0, msg=f'square at {level} cm')
            self.assertAlmostEqual(max(ys) - min(ys), 60, delta=1.0, msg=f'square at {level} cm')
            self.assertAlmostEqual((max(xs) + min(xs)) / 2, 0, delta=0.5, msg=f'centred at {level} cm')
        # Squared up, every side is vertical: its normal points straight out of it.
        for face, normal, vertex in zip(faces, straight['normals'], straight['vertices']):
            if face and 4 <= vertex[2] <= 96:
                self.assertAlmostEqual(normal[2], 0, delta=0.02, msg=f'side {face} at {vertex[2]} cm stands upright')
                self.assertAlmostEqual(normal[0] * face[0] + normal[1] * face[1], 1, delta=0.01)
        with self.assertRaises(SystemExit):
            pipeline.set_fields({'key': 'bench'}, ['untwist=yes'])

    def test_a_wide_vessel_is_narrowed_onto_the_retail_footprint(self):
        # The decanter: fitted by its height, its round body came out 1.37x retail's width and overhung its cabinet.
        from tools.props import export  # noqa: PLC0415
        part = {'vertices': [[-20.0, -18.0, 0.0], [24.0, 18.0, 0.0], [2.0, 0.0, 42.5]],
                'normals': [[1.0, 0.0, 0.0]] * 3}
        fitted = export.match_footprint(part, (-11.0, -13.0, 0.0), (19.0, 13.0, 42.5))['vertices']
        self.assertEqual([round(min(v[0] for v in fitted), 3), round(max(v[0] for v in fitted), 3)], [-11.0, 19.0])
        self.assertEqual([round(min(v[1] for v in fitted), 3), round(max(v[1] for v in fitted), 3)], [-13.0, 13.0])
        self.assertEqual([v[2] for v in fitted], [0.0, 0.0, 42.5])
        self.assertAlmostEqual(part['normals'][0][0], 1.0, places=4)
        with self.assertRaises(SystemExit):
            pipeline.set_fields({}, ['width=wide'])

    def test_normals_follow_the_stretch_and_the_squaring(self):
        # The payload carries the fit's normals (#4194); a fit's stretch must keep them facing off their surface.
        import math  # noqa: PLC0415
        from tools.props import export  # noqa: PLC0415
        # A ramp rising 1 in 1 stretched to twice its height rises 2 in 1: its normal leans back to (-2, 0, 1).
        ramp = {'vertices': [[0, 0, 0], [10, 0, 10], [0, 5, 0]], 'normals': [[-0.7071, 0, 0.7071]] * 3}
        stretched = export.match_height(ramp, 20)['normals'][0]
        self.assertAlmostEqual(stretched[0], -2 / math.sqrt(5), places=4)
        self.assertAlmostEqual(stretched[2], 1 / math.sqrt(5), places=4)
        # A case turned 4 degrees: once squared up, its front face's normal points straight out again.
        turn = math.radians(4)
        box = [(x, y, z) for x in (-90, 90) for y in (-30, 30) for z in (0, 200)]
        spin = [[math.cos(turn), -math.sin(turn)], [math.sin(turn), math.cos(turn)]]
        vertices = [[spin[0][0] * x + spin[0][1] * y, spin[1][0] * x + spin[1][1] * y, z] for x, y, z in box]
        front = [spin[0][1] * -1, spin[1][1] * -1, 0]  # the turned (0, -1, 0)
        case = export.match_box({'vertices': vertices, 'normals': [front] * len(vertices)},
                                (-82.5, -41.0, 0.0), (82.4, -1.5, 191.5))
        nx, ny, nz = case['normals'][0]
        self.assertAlmostEqual(nx, 0, places=3)
        self.assertAlmostEqual(ny, -1, places=3)
        self.assertAlmostEqual(nz, 0, places=3)

    def test_a_wall_case_is_squared_up_onto_the_retail_box(self):
        # The bookcase: a deeper Meshy case, turned a few degrees, had sunk its back into the wall.
        import math  # noqa: PLC0415
        from tools.props import export  # noqa: PLC0415
        turn = math.radians(4)
        box = [(x, y, z) for x in (-90, 90) for y in (-30, 30) for z in (0, 200)]
        vertices = [[x * math.cos(turn) - y * math.sin(turn), x * math.sin(turn) + y * math.cos(turn) - 40, z]
                    for x, y, z in box]
        low, high = (-82.5, -41.0, -8.5), (82.4, -1.5, 191.5)
        fitted = export.match_box({'vertices': vertices}, low, high)['vertices']
        for axis in range(3):
            self.assertAlmostEqual(min(v[axis] for v in fitted), low[axis], places=2)
            self.assertAlmostEqual(max(v[axis] for v in fitted), high[axis], places=2)
        # Squared up: the case's two front corners share one depth again.
        front = sorted((v for v in fitted if v[2] < 0), key=lambda v: v[1])[:2]
        self.assertAlmostEqual(front[0][1], front[1][1], places=2)
        # Bracket tips poking 1 cm past the rails do not set the height: the rails meet retail's top and bottom.
        tipped = box + [(-90, -30, -1), (90, -30, 201)]
        rails = export.match_box({'vertices': [list(v) for v in tipped]}, low, high)['vertices']
        rail_heights = [v[2] for v in rails[:len(box)]]
        self.assertAlmostEqual(min(rail_heights), low[2], places=2)
        self.assertAlmostEqual(max(rail_heights), high[2], places=2)
        # A leaning case (top 5 cm to one side) is straightened, so stacked copies meet flush.
        leaning = [[x + 5 * z / 200, y, z] for x, y, z in box]
        straight = export.match_box({'vertices': leaning}, low, high)['vertices']
        for level in (min(v[2] for v in straight), max(v[2] for v in straight)):
            row = [v[0] for v in straight if abs(v[2] - level) < 1e-6]
            self.assertAlmostEqual(min(row), low[0], places=1)
            self.assertAlmostEqual(max(row), high[0], places=1)

    def test_a_dock_section_keeps_its_side_and_pillars(self):
        # The dock section: longer across (y) than along (x), on two pillars under one edge, a few degrees off. The
        # box fit once turned its long side onto x and sheared the deck over the pillars as if it leaned.
        import math  # noqa: PLC0415
        from tools.props import export  # noqa: PLC0415
        deck = [(x, y, z) for x in (-85, 85) for y in (-115, 115) for z in (75, 85)]
        pillars = [(x, y * side, z) for x in (-70, -50) for y in (95, 115) for side in (-1, 1) for z in (0, 75)]
        turn = math.radians(3)
        vertices = [[x * math.cos(turn) - y * math.sin(turn), x * math.sin(turn) + y * math.cos(turn), z]
                    for x, y, z in deck + pillars]
        low, high = (-83.0, -115.0, 0.0), (87.0, 115.0, 84.8)
        fitted = export.match_box({'vertices': vertices}, low, high)['vertices']
        for axis in range(3):
            self.assertAlmostEqual(min(v[axis] for v in fitted), low[axis], places=1)
            self.assertAlmostEqual(max(v[axis] for v in fitted), high[axis], places=1)
        feet = [v for v in fitted if v[2] < 1]
        tops = [v for v in fitted[len(deck):] if v[2] > 70]
        # Still under the low-x edge, and standing straight up.
        self.assertLess(max(v[0] for v in feet), -40)
        self.assertAlmostEqual(min(v[0] for v in feet), min(v[0] for v in tops), places=1)

    def test_a_single_static_mesh_is_a_one_part_prop(self):
        # The oak tables and stool are saved as one authored-static-mesh.v1 payload, not a prop of parts.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            mesh = dict(_part(0), schema='mattekar.authored-static-mesh.v1')
            (root / 'stool.json').write_text(json.dumps(mesh), encoding='utf-8')
            (root / 'other.json').write_text(json.dumps({'schema': 'something-else'}), encoding='utf-8')
            with mock.patch.object(pipeline, 'ROOT', root), mock.patch.object(pipeline, 'WORK', root / 'work'):
                prop = {'key': 'stool', 'placed': pipeline.resolve_placed('./stool.json')}
                joined = json.loads(pipeline.placed_path(prop).read_text(encoding='utf-8'))
                with self.assertRaises(SystemExit):
                    pipeline.resolve_placed('./other.json')
        self.assertEqual(joined['schema'], 'mattekar.authored-prop.v1')
        self.assertEqual(list(joined['parts']), ['stool'])
        self.assertEqual(joined['parts']['stool']['vertices'], mesh['vertices'])


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class ReviewFeedbackTest(unittest.TestCase):
    """The review page's Submit: rounds append, bad entries are refused, an earlier version can be picked."""

    def test_rounds_append_and_validate(self):
        from tools.props import review  # noqa: PLC0415 -- review imports pipeline
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp) / 'remastered-props'
            for sub in ('batches', 'concepts'):
                (base / sub).mkdir(parents=True)
            (base / 'concepts' / 'mug-v1.png').write_bytes(b'png')
            (base / 'concepts' / 'mug-v2.png').write_bytes(b'png')
            manifest = pipeline.new_manifest('batch-x', ['mug:0x020000E9', 'cup:0x020000E6'])
            manifest['props'][0]['concept'] = 'concepts/mug-v2.png'
            path = base / 'batches' / 'batch-x.json'
            pipeline.save(path, manifest)
            with mock.patch.object(pipeline, 'REVIEW', Path(temp) / 'review'):
                first = review.save_feedback(path, {'props': [{'key': 'mug', 'verdict': 'ok'}]})
                second = review.save_feedback(path, {'props': [
                    {'key': 'mug', 'verdict': 'change', 'version': 'concepts/mug-v1.png'}]})
                self.assertEqual((first['round'], second['round']), (1, 2))
                for bad in ({'key': 'mug', 'verdict': 'change'}, {'key': 'mug', 'verdict': 'maybe'},
                            {'key': 'mug', 'verdict': 'change', 'version': 'concepts/other.png'},
                            {'key': 'cup', 'verdict': 'ok'}, {'key': 'bowl', 'verdict': 'ok'}):
                    with self.assertRaises(ValueError):
                        review.save_feedback(path, {'props': [bad]})
                latest = review.latest_feedback(review.feedback_path(manifest))
                self.assertEqual([(entry['verdict'], entry['round']) for entry in latest], [('change', 2)])

    def test_retail_files_stay_inside_the_export(self):
        from tools.props import review  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp:
            base = Path(temp) / 'retail'
            (base / 'textures').mkdir(parents=True)
            (base / 'textures' / 'a.png').write_bytes(b'png')
            (Path(temp) / 'secret.png').write_bytes(b'png')
            self.assertEqual(review._inside(base, 'textures/a.png').name, 'a.png')
            with self.assertRaises(FileNotFoundError):
                review._inside(base, '../secret.png')


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class FinishTest(unittest.TestCase):
    """The pewter finish lifts only metal, repeats to the same maps, and starts over after a refit."""

    def _write(self, folder, base, metallic):
        from PIL import Image  # noqa: PLC0415
        folder.mkdir(parents=True, exist_ok=True)
        Image.new('RGB', (4, 4), base).save(folder / 'base_color.png')
        Image.new('RGB', (4, 4), (metallic,) * 3).save(folder / 'metallic.png')
        Image.new('RGB', (4, 4), (150, 150, 150)).save(folder / 'roughness.png')

    def test_repeat_and_refit(self):
        from PIL import Image  # noqa: PLC0415
        from tools.props import finish  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp:
            run = Path(temp)
            for lod in finish.LODS:
                self._write(run / lod, (80, 80, 80), 255)
            factor = finish.finish_run(run)
            once = (run / 'baked' / 'base_color.png').read_bytes()
            self.assertGreater(factor, 1.5)
            self.assertGreater(Image.open(run / 'baked' / 'base_color.png').getpixel((0, 0))[0], 150)
            self.assertEqual(finish.finish_run(run), factor)
            self.assertEqual((run / 'baked' / 'base_color.png').read_bytes(), once)
            for lod in finish.LODS:  # a refit that rewrites only metallic (the fit's --metallic-surface)
                Image.new('RGB', (4, 4), (60, 60, 60)).save(run / lod / 'metallic.png')
            self.assertLess(finish.finish_run(run), factor)
            # ...keeps the fit's own base colour as the source, never the finished one
            self.assertEqual(Image.open(run / 'baked-fit' / 'base_color.png').getpixel((0, 0)), (80, 80, 80))
            for lod in finish.LODS:  # a refit writes new, non-metal maps over the finished ones
                self._write(run / lod, (120, 60, 40), 0)
            self.assertEqual(finish.finish_run(run), 1.0)
            self.assertEqual(Image.open(run / 'baked' / 'base_color.png').getpixel((0, 0)), (120, 60, 40))

    def test_matte_floors_the_roughness_of_what_is_not_metal(self):
        import numpy as np  # noqa: PLC0415
        from tools.props import finish  # noqa: PLC0415
        base = np.full((1, 2, 3), 0.5)
        metallic = np.array([[0.0, 1.0]])
        roughness = np.array([[0.25, 0.25]])
        _, plain = finish.finish_maps(base, metallic, roughness, 1.0)
        _, matte = finish.finish_maps(base, metallic, roughness, 1.0, matte=0.6)
        self.assertAlmostEqual(plain[0, 0], 0.25)
        self.assertAlmostEqual(matte[0, 0], 0.6)  # the glossy glaze island is floored
        self.assertAlmostEqual(matte[0, 1], plain[0, 1])  # the metal keeps its polish

    def test_tone_darkens_what_is_not_metal(self):
        import numpy as np  # noqa: PLC0415
        from tools.props import finish  # noqa: PLC0415
        base = np.full((1, 2, 3), 0.4)
        metallic = np.array([[0.0, 1.0]])
        roughness = np.full((1, 2), 0.5)
        toned, _ = finish.finish_maps(base, metallic, roughness, 1.5, tone=0.5)
        self.assertAlmostEqual(toned[0, 0, 0], 0.2)  # the pale timber is halved
        self.assertAlmostEqual(toned[0, 1, 0], 0.6)  # the metal keeps its pewter lift

    def test_contrast_spreads_what_is_not_metal_about_its_mean(self):
        import numpy as np  # noqa: PLC0415
        from tools.props import finish  # noqa: PLC0415
        base = np.array([[[0.2, 0.2, 0.2], [0.4, 0.4, 0.4], [0.9, 0.9, 0.9]]])
        metallic = np.array([[0.0, 0.0, 1.0]])
        spread = finish.contrast_maps(base, metallic, 2.0)
        np.testing.assert_allclose(spread[0, 0], 0.1)  # the dark grain darkens about the timber's mean (0.3)
        np.testing.assert_allclose(spread[0, 1], 0.5)  # the light grain lightens
        np.testing.assert_allclose(spread[0, 2], 0.9)  # the metal is left alone

    def test_retail_tone_brings_grey_timber_to_retail_brown(self):
        import numpy as np  # noqa: PLC0415
        from PIL import Image  # noqa: PLC0415
        from tools.props import finish  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as folder:
            retail = Path(folder) / 'retail.png'
            Image.new('RGBA', (4, 4), (60, 45, 20, 255)).save(retail)
            base = np.full((2, 2, 3), 0.5)
            metallic = np.zeros((2, 2))
            tone = finish.retail_tone([retail], base, metallic)
            toned, _ = finish.finish_maps(base, metallic, np.full((2, 2), .5), 1.0, tone=tone)
            np.testing.assert_allclose(toned[0, 0], np.array([60, 45, 20]) / 255.0, atol=1e-6)


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class MeshyViewsTest(unittest.TestCase):
    """A prop's meshy_views go to Meshy beside its concept, the concept first (it is the texture's source)."""

    def test_the_run_builds_from_the_concept_then_its_views(self):
        from tools.props import pipeline
        from tools.items import meshy_api
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / 'batches').mkdir()
            manifest = root / 'batches' / 'batch.json'
            prop = {'key': 'pedestal', 'setup': '0x02000242', 'concept': 'concepts/pedestal-v1.png', 'accepted': True,
                    'meshy_views': 'concepts/pedestal-v1-front.png, concepts/pedestal-v1-left.png'}
            manifest.write_text(json.dumps({'version': pipeline.VERSION, 'name': 'batch', 'props': [prop]}),
                                encoding='utf-8')
            calls = []
            with mock.patch.object(pipeline, 'WORK', root / 'work'), \
                    mock.patch.object(meshy_api, '_key'), \
                    mock.patch.object(meshy_api, 'textured_low',
                                      side_effect=lambda images, budget: calls.append(images) or ({}, {'retexture': 't'})), \
                    mock.patch.object(meshy_api, 'download', return_value={'status': 'SUCCEEDED'}):
                pipeline.cmd_meshy(mock.Mock(manifest=str(manifest), keys=['pedestal'], parallel=1))
            base = root.resolve()
            self.assertEqual(calls, [[str(base / 'concepts/pedestal-v1.png'), str(base / 'concepts/pedestal-v1-front.png'),
                                      str(base / 'concepts/pedestal-v1-left.png')]])
            source = json.loads((root / 'work' / 'pedestal' / 'meshy' / 'r1' / 'source.json').read_text(encoding='utf-8'))
            self.assertEqual(source['views'], ['concepts/pedestal-v1-front.png', 'concepts/pedestal-v1-left.png'])


class MeshyOrderTest(unittest.TestCase):
    """The reviewer's Meshy order (#4194): an untextured mesh, Meshy's remesh of it to the fit's budget, then Meshy
    textures the remeshed mesh, so the fit keeps Meshy's own UV layout."""

    def run_order(self, statuses):
        from tools.items import meshy_api  # noqa: PLC0415
        posted = []

        def request(method, path, body=None):
            if method == 'POST':
                posted.append((path, body))
                return {'result': f'task-{len(posted)}'}
            return {'status': statuses.get(path.split('/')[1], 'SUCCEEDED'), 'task_error': None}

        with tempfile.TemporaryDirectory() as directory:
            concept = Path(directory) / 'concept.png'
            concept.write_bytes(b'png')
            with mock.patch.object(meshy_api, '_request', side_effect=request):
                result = meshy_api.textured_low([str(concept)], 12000)
        return posted, result

    def test_mesh_then_remesh_then_texture(self):
        posted, (_, steps) = self.run_order({})
        self.assertEqual([path for path, _ in posted], ['/multi-image-to-3d', '/remesh', '/retexture'])
        mesh, remesh, retexture = (body for _, body in posted)
        self.assertFalse(mesh['should_texture'])
        self.assertEqual((remesh['input_task_id'], remesh['target_polycount']), ('task-1', 12000))
        self.assertEqual(retexture['input_task_id'], 'task-2')
        self.assertFalse(retexture['enable_original_uv'])
        self.assertEqual(steps, {'mesh': 'task-1', 'remesh': 'task-2', 'retexture': 'task-3'})

    def test_a_failed_step_stops_the_order(self):
        with self.assertRaisesRegex(RuntimeError, 'remesh FAILED'):
            self.run_order({'remesh': 'FAILED'})


class RankTest(unittest.TestCase):
    """The prop ranking's town landblocks and its 'already remastered' check."""

    def test_town_centre_landblock_from_map_coordinates(self):
        from tools.props import rank  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp:
            catalog = Path(temp) / 'pois.json'
            catalog.write_text(json.dumps({'records': [
                {'id': 'ac:city:holtburg', 'category': 'city', 'name': 'Holtburg', 'east_west': 33.6,
                 'north_south': 42.1}]}), encoding='utf-8')
            self.assertEqual(rank.town_landblock('holtburg', catalog), (0xA9, 0xB4))
            with self.assertRaises(SystemExit):
                rank.town_landblock('nowhere', catalog)
        self.assertEqual(len(rank.town_words((0xA9, 0xB4), 1)), 9)
        self.assertIn(0xA9B4, rank.town_words((0xA9, 0xB4), 1))

    def test_identities_with_or_without_0x_but_not_inside_hashes(self):
        from tools.props import rank  # noqa: PLC0415
        text = ('"native_identity": "020003BA", case 0x01002E2A:, '
                '"sha256": "ab02000121cd0102000F2Cee"')
        found = {int(match, 16) for match in rank._IDENTITY.findall(text)}
        self.assertEqual(found, {0x020003BA, 0x01002E2A})

    def test_a_discarded_town_prop_payload_claims_nothing(self):
        from tools.props import rank  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp:
            source, payloads = Path(temp) / 'Source', Path(temp) / 'SourceArt'
            source.mkdir()
            (payloads / 'Town' / 'Props').mkdir(parents=True)
            # Only the town table's global rows claim: the Holtburg-only chain stays a candidate everywhere else.
            (source / 'AcHoltburgTradeProps.h').write_text(
                '{0x020000F8, TEXT("necklace"), true},\n\t{0x01000E0E, TEXT("hanging_chain")},', encoding='utf-8')
            for name, model in (('necklace', '020000F8'), ('anvil', '020000A7')):
                (payloads / 'Town' / 'Props' / f'{name}.json').write_text(json.dumps(
                    {'schema': 'mattekar.town-prop.v1', 'name': name, 'model': model}), encoding='utf-8')
            (payloads / 'role-meshy.json').write_text('{"native_identity": "020003BA"}', encoding='utf-8')
            self.assertEqual(rank.claimed_ids(source, payloads), {0x020000F8, 0x020003BA})

    def test_bare_audit_finds_unmapped_parts_and_unlit_fixtures(self):
        from tools.props import rank  # noqa: PLC0415
        policy = """inline constexpr FRoleEntry RoleEntries[] =
{
	{0x02000001, ERole::Rug},
	{0x02000002, ERole::Barrel}, {0x02000003, ERole::Barrel},  // upright, and laid on its side
	{0x02000004, ERole::Torch}, {0x01000004, ERole::Torch},
	{0x02000005, ERole::Mushroom}, {0x02000006, ERole::Mushroom}, {0x01000005, ERole::Mushroom},
	{0x02000007, ERole::Rack},
};
inline uint32_t EffectsSetup(uint32_t ModelId)
{
	switch (ModelId)
	{
	default: return ModelId;
	}
}
"""

        def inspect(parts, origin='0,0,0', rotation='1,0,0,0', lights=0):
            lines = [f'  effects: lights={lights} defaultScript=0x00000000 scriptTable=0x00000000',
                     '  placement[101] (Resting):', f'    frame[0] origin=({origin}) quat(w,x,y,z)=({rotation})']
            return '\n'.join(lines + [f'  part[{index}] = 0x{part:08X}' for index, part in enumerate(parts)]) + '\n'
        setups = {0x02000001: inspect([0x01000001], '0,1,0', '0,0,0.707,-0.707'),
                  0x02000002: inspect([0x01000002]), 0x02000003: inspect([0x01000002], '0,0.5,0.35', '0.707,0.707,0,0'),
                  0x02000004: inspect([0x01000004], lights=1),
                  0x02000005: inspect([0x01000005], lights=1), 0x02000006: inspect([0x01000005]),
                  0x02000007: inspect([0x01000007, 0x01000008])}
        placed = {0x01000001: 3, 0x01000004: 2, 0x01000005: 9, 0x01000007: 4, 0x02000003: 5, 0x01000009: 1}
        rows = rank.bare_audit(placed, policy, lambda setup: rank.setup_summary(setups[setup]))
        found = {(row['kind'], row['part']) for row in rows}
        # The rug's bare part, in its Resting frame, and the torch's dark bare part. Not the barrel laid on its side (a
        # twin's mount derives from the part tables, #4467), the mushroom (one setup leaves it dark) nor the rack (two parts).
        self.assertEqual(found, {('bare', '0x01000001'), ('unlit', '0x01000004')})
        rug = next(row for row in rows if row['kind'] == 'bare')
        self.assertEqual((rug['setup'], rug['placements'], rug['frame']), ('0x02000001', 3, ((0, 1, 0), (0, 0, .707, -.707))))
        # Listed in the role's entries and lit by EffectsSetup: nothing is left.
        fixed = policy.replace('\t{0x02000001, ERole::Rug},', '\t{0x02000001, ERole::Rug}, {0x01000001, ERole::Rug},').replace(
            '\tdefault: return ModelId;', '\tcase 0x01000004: return 0x02000004;\n\tdefault: return ModelId;')
        self.assertEqual(rank.bare_audit(placed, fixed, lambda setup: rank.setup_summary(setups[setup])), [])
        # A part another system draws is its own.
        self.assertNotIn(('bare', '0x01000001'), {(row['kind'], row['part']) for row in rank.bare_audit(
            placed, policy, lambda setup: rank.setup_summary(setups[setup]), claimed={0x01000001})})

    def test_twin_audit_finds_a_role_model_duplicated_under_another_id(self):
        from tools.props import rank, twins  # noqa: PLC0415

        def gfxobj(ident, surface='0x08000130', physics=6, sort='-0.33,0.02,-0.14', polys=('V=[0,1,2,3]',)):
            lines = [f'GfxObj 0x{ident:08X}: flags=11  verts=8  polys={len(polys)}  physicsPolys={physics}  '
                     f'surfaces=1  sortCenter=({sort})', f'  DIDDegrade = 0x11{ident & 0xFFFFFF:06X}',
                     f'  surface[0] = {surface}']
            return '\n'.join(lines + [f'  poly[{index}] pts=4 sides=Single posSurf={surface} {poly}'
                                      for index, poly in enumerate(polys)]) + '\n'
        prints = {0x01000001: twins.fingerprint(gfxobj(0x01000001)),
                  # The bookcase without its collision, under its own id: the same geometry.
                  0x01000002: twins.fingerprint(gfxobj(0x01000002, physics=0)),
                  0x01000003: twins.fingerprint(gfxobj(0x01000003, surface='0x08000999')),
                  0x01000004: twins.fingerprint(gfxobj(0x01000004, polys=('V=[0,1,2,3]', 'V=[4,5,6,7]')))}
        self.assertEqual(prints[0x01000001], prints[0x01000002])
        self.assertNotEqual(prints[0x01000001], prints[0x01000003])
        self.assertIsNone(twins.fingerprint('Setup 0x02000001\n'))

        def inspect(parts, origin='0,0,0', rotation='1,0,0,0', lights=0):
            lines = [f'  effects: lights={lights} defaultScript=0x00000000 scriptTable=0x00000000',
                     '  placement[101] (Resting):', f'    frame[0] origin=({origin}) quat(w,x,y,z)=({rotation})']
            return '\n'.join(lines + [f'  part[{index}] = 0x{part:08X}' for index, part in enumerate(parts)]) + '\n'
        setups = {0x02000001: inspect([0x01000001]),                                       # the role's Setup
                  0x02000002: inspect([0x01000002], '0,0,0.197', '0.707,-0.707,0,0'),      # toppled, on the twin
                  0x02000003: inspect([0x01000003]),                                       # another surface
                  0x02000004: inspect([0x01000004]),                                       # another shape
                  0x02000005: inspect([0x01000002], lights=1)}                             # a lit twin
        policy = 'inline constexpr FRoleEntry RoleEntries[] =\n{\n\t{0x02000001, ERole::Bookcase},\n};\n' \
                 'inline uint32_t EffectsSetup(uint32_t ModelId)\n{\n\tdefault: return ModelId;\n}\n'
        placed = {0x02000001: 50, 0x02000002: 7, 0x02000003: 4, 0x02000004: 3, 0x02000005: 2,
                  0x01000002: 5, 0x01000001: 9}

        def audit(policy_text=policy, claimed=frozenset()):
            return twins.twin_audit(placed, policy_text, lambda setup: rank.setup_summary(setups[setup]), prints.get,
                                    claimed)
        rows = {row['model']: row for row in audit()}
        # The toppled twin, the lit twin and the twin part placed bare; the role's own part placed bare is --bare's.
        self.assertEqual(set(rows), {'0x02000002', '0x02000005', '0x01000002'})
        toppled = rows['0x02000002']
        self.assertEqual((toppled['kind'], toppled['role'], toppled['twin_of'], toppled['placements'], toppled['lit_differs']),
                         ('setup', 'Bookcase', '0x02000001', 7, False))
        self.assertEqual(toppled['frame'], ((0, 0, .197), (.707, -.707, 0, 0)))
        # The copy and the original it stands for: AcAuthoredProp::OriginalPart's row.
        self.assertEqual(toppled['copies'], [('0x01000002', '0x01000001')])
        self.assertEqual(rows['0x01000002']['copies'], [('0x01000002', '0x01000001')])
        self.assertTrue(rows['0x02000005']['lit_differs'])
        self.assertEqual(rows['0x01000002']['kind'], 'part')
        # A twin Setup drawing its one part at another scale is the model at another size: RestingMount carries the
        # part scale, so it is reported, marked scaled.
        scaled = {**setups, 0x02000002: setups[0x02000002].replace('= 0x01000002', '= 0x01000002  scale=(1.5,1.5,1.5)')}
        self.assertEqual(twins.part_scales(scaled[0x02000002]), ((1.5, 1.5, 1.5),))
        # datpipe prints a part's scale only when the Setup gives one: an explicit unit scale is no scale.
        self.assertEqual(twins.part_scales(setups[0x02000002].replace('= 0x01000002', '= 0x01000002  scale=(1,1,1)')),
                         twins.part_scales(setups[0x02000002]))
        unit_role = {**setups, 0x02000001: setups[0x02000001].replace('= 0x01000001', '= 0x01000001  scale=(1,1,1)')}
        unit_rows = {row['model']: row for row in twins.twin_audit(
            placed, policy, lambda setup: rank.setup_summary(unit_role[setup]), prints.get,
            scales=lambda setup: twins.part_scales(unit_role[setup]))}
        self.assertFalse(unit_rows['0x02000002']['scaled'])
        self.assertIn('0x01000002', unit_rows)  # a role part at an explicit unit scale still matches bare copies
        scaled_rows = {row['model']: row for row in twins.twin_audit(
            placed, policy, lambda setup: rank.setup_summary(scaled[setup]), prints.get,
            scales=lambda setup: twins.part_scales(scaled[setup]))}
        self.assertTrue(scaled_rows['0x02000002']['scaled'])
        self.assertFalse(toppled['scaled'])
        # A copy whose exported geometry differs from its original's (inspect prints no vertex positions) is dropped.
        rejected = {row['model'] for row in twins.twin_audit(
            placed, policy, lambda setup: rank.setup_summary(setups[setup]), prints.get,
            same_geometry=lambda copy, original: False)}
        self.assertEqual(rejected, set())
        # Mapped in the role's entries, a twin is no longer reported; one only named in the source is, marked.
        mapped = policy.replace('ERole::Bookcase},', 'ERole::Bookcase}, {0x02000002, ERole::Bookcase},')
        self.assertNotIn('0x02000002', {row['model'] for row in audit(mapped)})
        self.assertTrue(next(row for row in audit(claimed={0x02000005}) if row['model'] == '0x02000005')['named'])


    def test_twin_geometry_compares_every_vertex_and_uv_of_the_exports(self):
        import struct  # noqa: PLC0415
        from tools.props import twins  # noqa: PLC0415

        def export(folder, positions, uvs):
            folder.mkdir()
            blob = struct.pack(f'<{len(positions)}f', *positions) + struct.pack(f'<{len(uvs)}f', *uvs)
            (folder / 'mesh.bin').write_bytes(blob)
            gltf = {'buffers': [{'uri': 'mesh.bin', 'byteLength': len(blob)}],
                    'bufferViews': [{'buffer': 0, 'byteOffset': 0, 'byteLength': 4 * len(positions)},
                                    {'buffer': 0, 'byteOffset': 4 * len(positions), 'byteLength': 4 * len(uvs)}],
                    'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': len(positions) // 3, 'type': 'VEC3'},
                                  {'bufferView': 1, 'componentType': 5126, 'count': len(uvs) // 2, 'type': 'VEC2'}],
                    'meshes': [{'primitives': [{'attributes': {'POSITION': 0, 'TEXCOORD_0': 1}}]}]}
            path = folder / 'mesh.gltf'
            path.write_text(json.dumps(gltf), encoding='utf-8')
            return twins.mesh_arrays(path)
        box = [0, 0, 0, 1.65, 0, 0, 1.65, .4, 0, 0, .4, 2]
        uvs = [0, 0, 1, 0, 1, 1, 0, 1]
        with tempfile.TemporaryDirectory() as temp:
            original = export(Path(temp) / 'a', box, uvs)
            self.assertEqual((len(original), len(original[0][0]), len(original[0][1])), (1, 12, 8))
            self.assertAlmostEqual(original[0][0][3], 1.65, places=5)
            self.assertTrue(twins.same_arrays(original, export(Path(temp) / 'b', box, uvs)))
            # The same topology and texture, one box a little deeper: not the same model.
            deeper = box[:7] + [.45] + box[8:]
            self.assertFalse(twins.same_arrays(original, export(Path(temp) / 'c', deeper, uvs)))
            # Retail's UVs are not the kit's: a copy shifted in UV only is still the same model.
            self.assertTrue(twins.same_arrays(original, export(Path(temp) / 'd', box, [0, 0, 1, 0, 1, .5, 0, 1])))


class IntakeTest(unittest.TestCase):
    """The batch intake check (#4567): a prop's fire, its same-model twins and its bare parts."""

    def test_a_lit_prop_its_unmapped_twin_and_a_clean_prop(self):
        from tools.props import intake  # noqa: PLC0415

        def inspect(part, lights=0, script=0):
            return (f'  effects: lights={lights} defaultScript=0x{script:08X} scriptTable=0x00000000\n'
                    f'  part[0] = 0x{part:08X}\n')
        texts = {0x02000010: inspect(0x01000010, lights=1, script=0x33000001),
                 0x02000011: inspect(0x01000010, lights=1), 0x02000020: inspect(0x01000020)}
        users = {0x01000010: 'setup 0x02000010 part[0] (of 1)\nsetup 0x02000011 part[0] (of 1)\n'
                             'setup 0x02000012 part[1] (of 2)\n3 reference(s) to 0x01000010\n',
                 0x01000020: 'setup 0x02000020 part[0] (of 1)\n'}
        # The torch's script draws a blue flame and calls a nested script (which calls it back) for smoke and a spark.
        # Only the hardware GfxObj draws: the torch emitter's software orange flame is not reported.
        programs = {
            'scripts': {'0x33000001': {'operations': [{'op': 'create', 'emitter_info': '0x32000001'},
                                                      {'op': 'call_pes', 'script': '0x33000002'}]},
                        '0x33000002': {'operations': [{'op': 'create', 'emitter_info': '0x32000002'},
                                                      {'op': 'create', 'emitter_info': '0x32000003'},
                                                      {'op': 'call_pes', 'script': '0x33000001'}]}},
            'emitter_infos': {'0x32000001': {'gfx_id': '0x01000100', 'hw_gfx_id': '0x01000103'},
                              '0x32000002': {'gfx_id': '0x00000000', 'hw_gfx_id': '0x01000101'},
                              '0x32000003': {'gfx_id': '0x01000102', 'hw_gfx_id': '0x01000102'}},
            'meshes': {'0x01000100': {'tex': '0x060038E8'}, '0x01000101': {'tex': '0x060038AE'},
                       '0x01000102': {'tex': '0x06001234'}, '0x01000103': {'tex': '0x060038E9'}}}
        bare_rows = [{'kind': 'unlit', 'part': '0x01000010', 'setup': '0x02000010', 'role': 'Torch', 'placements': 4},
                     {'kind': 'bare', 'part': '0x01000099', 'setup': '0x02000099', 'role': 'Rug', 'placements': 2}]
        props = [{'key': 'torch', 'setup': '0x02000010'}, {'key': 'stone', 'setup': '0x02000020'}]
        torch, stone = intake.check(
            props, lambda setup: intake.effects_summary(texts[setup]), {0x02000010: 7, 0x02000011: 3},
            lambda gfx: intake.part_users_from(users[gfx]), programs, {0x02000010: 'Torch'}, set(), bare_rows)

        self.assertEqual(torch['fire'], {'lights': 1, 'script': 0x33000001, 'kinds': {
            'flame': ['0x060038E9 (blue magical flame)'], 'smoke': ['0x060038AE'], 'other': ['0x06001234']}})
        # The two-part user of the model is no twin; the lit single-part one is, mapped by nothing.
        self.assertEqual(torch['twins'], [{'setup': 0x02000011, 'placements': 3, 'role': '', 'claimed': False,
                                           'fire': {'lights': 1, 'script': 0, 'kinds': {}}}])
        self.assertEqual([row['part'] for row in torch['bare']], ['0x01000010'])
        self.assertEqual((stone['fire'], stone['twins'], stone['bare']), (None, [], []))
        lines = intake.report([torch, stone])
        self.assertTrue(any('0x02000011' in line and 'UNMAPPED' in line for line in lines))
        self.assertTrue(lines[-1].endswith('clean'))

    def test_a_failed_datpipe_lookup_stops_the_report(self):
        from tools.props import intake  # noqa: PLC0415
        failed = subprocess.CompletedProcess([], 1, stdout='', stderr='no such setup')
        with mock.patch.object(intake.subprocess, 'run', return_value=failed),                 self.assertRaisesRegex(SystemExit, 'no such setup'):
            intake.run({'props': [{'key': 'torch', 'setup': '0x02000010'}]})


if __name__ == '__main__':
    unittest.main()


@unittest.skipUnless(_HAVE_IMAGE_DEPS, _SKIP_REASON)
class PieceTest(unittest.TestCase):
    """A prop that is one piece of a Setup whose pieces stand apart (the wall fountain's basin and its face block)."""

    def test_a_piece_is_cut_from_the_setup_by_its_surfaces(self):
        from tools.props import export  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp, mock.patch.object(pipeline, 'WORK', Path(temp)), \
                mock.patch.object(pipeline, 'ROOT', Path(temp)):
            face = {'key': 'face', 'setup': '0x02000115'}
            pipeline.set_fields(face, ['surfaces=0x080001a0', 'facing=270'])
            for bad in ('surfaces=0x02000115', 'surfaces=0x080001A0;0x08000102', 'facing=north'):
                with self.assertRaises(SystemExit):
                    pipeline.set_fields(face, [bad])
            with self.assertRaises(SystemExit):
                pipeline.piece_gltf(face)  # nothing exported yet
            retail = pipeline.retail_dir(face)
            retail.mkdir(parents=True)
            (retail / 'setup_0x02000115.gltf').write_text(json.dumps({
                'materials': [{'name': 'surface_0x08000102'}, {'name': 'surface_0x080001A0'}],
                'meshes': [{'primitives': [{'material': 0, 'attributes': {'POSITION': 0}}]},
                           {'primitives': [{'material': 0, 'attributes': {'POSITION': 0}},
                                           {'material': 1, 'attributes': {'POSITION': 1}}]}],
                'nodes': [{'mesh': 0}, {'mesh': 1}],
                'accessors': [{'min': [-0.36, 0, -0.725], 'max': [0.372, 0.978, 0.725]},
                              {'min': [-0.36, 1.49, -0.2], 'max': [-0.2, 1.79, 0.2]}]}), encoding='utf-8')
            cut = json.loads(pipeline.piece_gltf(face).read_text(encoding='utf-8'))
            # Only the face's primitive is left; the mesh that held none of it is gone, and its node draws nothing.
            self.assertEqual([[p['material'] for p in mesh['primitives']] for mesh in cut['meshes']], [[1]])
            self.assertEqual(cut['nodes'], [{}, {'mesh': 0}])
            # The box the export stretches the piece onto is its own, not the whole Setup's.
            low, high = export.retail_box(pipeline.piece_gltf(face))
            for got, want in zip(low + high, [-36, -20, 149, -20, 20, 179]):
                self.assertAlmostEqual(got, want, places=4)
            self.assertIsNone(pipeline.piece_gltf({'key': 'whole', 'setup': '0x02000115'}))
            with self.assertRaises(SystemExit):
                pipeline.piece_gltf({'key': 'face', 'setup': '0x02000115', 'surfaces': '0x08FFFFFF'})
            # The pieces of one Setup number their Meshy runs alike, so each keeps its own fit folder.
            self.assertEqual(pipeline.item_run(face, Path('r1')).name, 'face-r1')
            self.assertEqual(pipeline.item_run({'key': 'whole', 'setup': '0x02000115'}, Path('r1')).name, 'r1')

    def test_a_piece_is_cut_by_its_distance_from_the_axis(self):
        """The Viamontian fountain's horns are one surface of one part, crowning both its column and its rim."""
        import numpy  # noqa: PLC0415
        from tools.props import export  # noqa: PLC0415
        with tempfile.TemporaryDirectory() as temp, mock.patch.object(pipeline, 'WORK', Path(temp)):
            column = {'key': 'column', 'setup': '0x0200123A'}
            rim = {'key': 'rim', 'setup': '0x0200123A'}
            pipeline.set_fields(column, ['radius=in:2.5', 'surfaces=0x0800083C'])
            pipeline.set_fields(rim, ['radius=out:2.5'])
            for bad in ('radius=2.5', 'radius=in:0', 'radius=across:2', 'radius=in:-1'):
                with self.assertRaises(SystemExit):
                    pipeline.set_fields(column, [bad])
            self.assertTrue(pipeline.is_piece(rim))
            # Horns: a triangle on the column's top (1 m out) and one on the rim (4 m out); the floor, another surface,
            # spans the axis. glTF Y up.
            horns = numpy.array([[1, 3.9, 0], [1, 4.2, 0], [0.8, 4.2, 0.2], [4, 2.3, 0], [4, 2.6, 0], [4, 2.6, 0.3]],
                                '<f4')
            floor = numpy.array([[-4, -0.27, -4], [4, -0.27, -4], [0, -0.27, 4]], '<f4')
            blobs = [horns, numpy.arange(6, dtype='<u4'), floor, numpy.arange(3, dtype='<u4')]
            views, offset = [], 0
            for blob in blobs:
                views.append({'buffer': 0, 'byteOffset': offset, 'byteLength': blob.nbytes})
                offset += blob.nbytes
            for prop in (column, rim):
                retail = pipeline.retail_dir(prop)
                retail.mkdir(parents=True)
                (retail / 'setup_0x0200123A.bin').write_bytes(b''.join(blob.tobytes() for blob in blobs))
                (retail / 'setup_0x0200123A.gltf').write_text(json.dumps({
                    'buffers': [{'uri': 'setup_0x0200123A.bin', 'byteLength': offset}],
                    'bufferViews': views,
                    'accessors': [{'bufferView': 0, 'componentType': 5126, 'count': 6, 'type': 'VEC3',
                                   'min': horns.min(axis=0).tolist(), 'max': horns.max(axis=0).tolist()},
                                  {'bufferView': 1, 'componentType': 5125, 'count': 6, 'type': 'SCALAR'},
                                  {'bufferView': 2, 'componentType': 5126, 'count': 3, 'type': 'VEC3',
                                   'min': floor.min(axis=0).tolist(), 'max': floor.max(axis=0).tolist()},
                                  {'bufferView': 3, 'componentType': 5125, 'count': 3, 'type': 'SCALAR'}],
                    'materials': [{'name': 'surface_0x0800083C'}, {'name': 'surface_0x080000DF'}],
                    'meshes': [{'primitives': [{'material': 0, 'attributes': {'POSITION': 0}, 'indices': 1},
                                               {'material': 1, 'attributes': {'POSITION': 2}, 'indices': 3}]}],
                    'nodes': [{'mesh': 0}]}), encoding='utf-8')
            # The column keeps its own horn and not the floor's other surface; the box is the horn's alone (UE cm).
            low, high = export.retail_box(pipeline.piece_gltf(column))
            for got, want in zip(low + high, [80, 0, 390, 100, 20, 420]):
                self.assertAlmostEqual(got, want, places=3)
            # The rim keeps the far horn, and the floor, whose centre lies 1.33 m out, goes with the column's side.
            cut = json.loads(pipeline.piece_gltf(rim).read_text(encoding='utf-8'))
            self.assertEqual([p['material'] for p in cut['meshes'][0]['primitives']], [0])
            low, high = export.retail_box(pipeline.piece_gltf(rim))
            for got, want in zip(low + high, [400, 0, 230, 400, 30, 260]):
                self.assertAlmostEqual(got, want, places=3)
            self.assertEqual(pipeline.item_run(rim, Path('r1')).name, 'rim-r1')
            # Nothing on a side is a mistake in the spec, not an empty piece.
            pipeline.set_fields(rim, ['radius=out:9'])
            with self.assertRaises(SystemExit):
                pipeline.piece_gltf(rim)

    def test_a_role_in_pieces_promotes_whole_or_not_at_all(self):
        basin = {'key': 'fountain-basin', 'role': 'fountain', 'surfaces': '0x08000102'}
        face = {'key': 'fountain-face', 'role': 'fountain', 'surfaces': '0x080001A0'}
        mug = {'key': 'mug', 'role': 'mug'}
        manifest = {'props': [basin, face, mug, {'key': 'whole-concept', 'role': ''}]}
        # Named in any order, the pieces go out in the manifest's: PropParts lists them that way.
        self.assertEqual(pipeline.by_role(manifest, [mug, face, basin]), {'mug': [mug], 'fountain': [basin, face]})
        # One piece alone would replace the role's payload with half a fountain.
        with self.assertRaises(SystemExit):
            pipeline.by_role(manifest, [face])
        with self.assertRaises(SystemExit):
            pipeline.by_role(manifest, [{'key': 'unnamed'}])
        # Two whole props cannot share a role: neither says which piece of the Setup it is.
        twins = [{'key': 'a', 'role': 'chair'}, {'key': 'b', 'role': 'chair'}]
        with self.assertRaises(SystemExit):
            pipeline.by_role({'props': twins}, twins)

    def test_pieces_that_share_a_role_promote_as_one_payload(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            props = root / 'props'
            props.mkdir()
            pieces = [{'key': 'fountain-basin', 'setup': '0x02000115', 'role': 'fountain', 'surfaces': '0x08000102'},
                      {'key': 'fountain-face', 'setup': '0x02000115', 'role': 'fountain', 'surfaces': '0x080001A0'}]
            with mock.patch.object(pipeline, 'WORK', root / 'work'), mock.patch.object(pipeline, 'PROPS', props):
                for height, piece in enumerate(pieces):
                    part = piece['key'].replace('-', '_')
                    out = pipeline.work_dir(piece) / 'export'
                    out.mkdir(parents=True)
                    (out / f'{part}.json').write_text(json.dumps(
                        {'schema': 'mattekar.authored-prop.v1', 'spdx_license': 'MIT', 'parts': {part: _part(height)}}),
                        encoding='ascii')
                    for channel in ('base', 'normal', 'mr'):
                        (out / f'{part}-{channel}.png').write_bytes(f'{part}-{channel}'.encode('ascii'))
                    (pipeline.meshy_dir(piece) / 'r1').mkdir(parents=True)
                provenance = {'files': {}, 'assets': [{'role': 'fountain', 'file': 'stale.json'}, {'role': 'mug'}]}
                written = pipeline.promote_role(pieces, provenance, 'source/assets/remastered-props')
            payload = json.loads((props / 'fountain-meshy.json').read_text(encoding='ascii'))
            self.assertEqual(list(payload['parts']), ['fountain_basin', 'fountain_face'])
            self.assertEqual(payload['parts']['fountain_face']['vertices'][0][2], 1)
            self.assertEqual(len(written), 7)
            self.assertEqual((props / 'fountain_face-mr.png').read_bytes(), b'fountain_face-mr')
            self.assertEqual(len(provenance['files']), 6)
            self.assertEqual([entry['role'] for entry in provenance['assets']], ['mug', 'fountain'])
            self.assertEqual(provenance['assets'][1]['source'],
                             'source/assets/remastered-props/meshy/fountain-basin-r1.glb+'
                             'source/assets/remastered-props/meshy/fountain-face-r1.glb')
