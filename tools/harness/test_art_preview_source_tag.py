"""Art preview selectors: the editor tool and the runtime name one identity tag and one part bone."""

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PRIVATE = ROOT / "ue/Plugins/AcBridge/Source/AcBridge/Private"


class SourceTagMirrorTest(unittest.TestCase):
    def setUp(self):
        self.session = (ROOT / "ue/Tools/art_preview_session.py").read_text()

    def test_session_selects_the_tag_the_streamer_writes(self):
        # Mirror check (#2563): TagSourceModel writes the tag that Session.find matches.
        streamer = (PRIVATE / "AcWorldStreamerPlacements.cpp").read_text()
        written = re.search(r'TEXT\("(AcSource_[^"]*)"\), ModelId\)', streamer).group(1)
        matched = re.search(r'return "(AcSource_[^"]*)" % identity', self.session).group(1)
        self.assertEqual(written, matched)

    def test_session_attaches_parts_to_the_bones_the_rig_builds(self):
        # Mirror check (#2750): the runtime rig names part bones that parts preview attaches to.
        assembly = (PRIVATE / "AcRuntimeSkeletalAssembly.cpp").read_text()
        built = re.search(r'FString::Printf\(TEXT\("(Part%[^"]*)"\), PartIndex\)', assembly).group(1)
        attached = re.search(r'return "(Part%[^"]*)" % index', self.session).group(1)
        self.assertEqual(built, attached)

    def test_session_tags_the_camera_body_the_blocker_check_accepts(self):
        # Mirror check (#4009): AcUtil::IsOpaqueCameraBlocker keeps a hidden source with this tag.
        collision = (PRIVATE / "Util/AcMeshCollision.h").read_text()
        accepted = re.search(r'ArtPreviewCameraBodyTag = TEXT\("([^"]*)"\)', collision).group(1)
        tagged = re.search(r'^CAMERA_BODY = "([^"]*)"', self.session, re.MULTILINE).group(1)
        self.assertEqual(accepted, tagged)


if __name__ == "__main__":
    unittest.main()
