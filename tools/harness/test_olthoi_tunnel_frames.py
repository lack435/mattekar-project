"""Mirror check: runtime brace frames must match the authored payload's frames."""
import ast
import json
from pathlib import Path
import re
import unittest

ROOT = Path(__file__).resolve().parents[2]


@unittest.skipUnless((ROOT/'ue/SourceArt/Mattekar/Rendition/WorldArt').is_dir(),
                     'Code-only public export omits authored World Art payloads')
class OlthoiTunnelFrameTests(unittest.TestCase):
    def test_runtime_frames_match_authored_frames(self):
        source = ROOT/'ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiTunnel/vein_frames.json'
        runtime = ROOT/'ue/Plugins/AcBridge/Source/AcBridge/Private/AcOlthoiTunnelData.inl'
        expected = json.loads(source.read_text(encoding='ascii'))
        # This initializer is data in a restricted C++ subset: strings, numbers,
        # vectors, boxes and aggregate arrays. Parse its values, not source words.
        data = runtime.read_text(encoding='ascii').split('=', 1)[1].strip().removesuffix(';')
        data = re.sub(r'TEXT\("([^"]*)"\)', r'"\1"', data)
        data = data.replace('FVector(', '[').replace('FBox(', '[').replace(')', ']')
        data = data.replace('{', '[').replace('}', ']')
        profiles = ast.literal_eval(data)
        actual = {}
        for name, _bounds, _faces, _openings, walls in profiles:
            actual[name] = {part: dict(length=length, stations=stations, anchors=anchors, ports=ports)
                            for part, length, stations, anchors, ports in walls}
        self.assertEqual(actual.keys(), expected.keys())
        for profile, walls in expected.items():
            self.assertEqual(actual[profile].keys(), walls.keys())
            for part, frame in walls.items():
                with self.subTest(profile=profile, part=part):
                    saved = actual[profile][part]
                    self.assertAlmostEqual(saved['length'], frame['length'], places=6)
                    for field in ('stations', 'anchors', 'ports'):
                        self.assertEqual(len(saved[field]), len(frame[field]))
                        for first, second in zip(saved[field], frame[field]):
                            pairs = zip(first, second) if isinstance(first, list) else [(first, second)]
                            for value, wanted in pairs:
                                self.assertAlmostEqual(value, wanted, places=6)


if __name__ == '__main__':
    unittest.main()
