"""The public boundary the saved-closure validators share (#4215)."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'ue/Tools'))
from public_closure import is_public_package


class PublicClosureTest(unittest.TestCase):
    def test_shared_public_kits_are_admitted(self):
        for path in ('/Game/Mattekar/Rendition/Holtburg/Grocer/SM_Gable_plaster',
                     '/Game/Mattekar/Rendition/WorldArt/Aluvian/Plaster/M_Infill',
                     '/Game/Mattekar/RuntimeContent/MPC_AcWeather'):
            self.assertTrue(is_public_package(path), path)

    def test_private_and_unshipped_packages_are_refused(self):
        for path in ('/Game/_LocalArtAuditions/AcademyUprightTree/M_AcademyTreeCandidate',
                     '/Game/Developers/someone/M_Test',
                     '/Game/Mattekar/Rendition/BaseProof/T_P2BaseMap',
                     '/Game/Mattekar/Rendition/Local/Sets/M_Anything',
                     '/Game/Mattekar/RenditionExtra/M_Lookalike'):
            self.assertFalse(is_public_package(path), path)


if __name__ == '__main__':
    unittest.main()
