"""The garment fit report (tools/garments/fit_report.py, #4912): a payload that fits a body passes, one with short
forearms is flagged on reach, one keeping a vertex weighted to the hand is flagged on weights (on either level), and a
rig the runtime fit refuses is an error, each judged against a fixture body skeleton with no DAT access."""
import contextlib
import io
import json
import math
import subprocess
import tempfile
import unittest
from pathlib import Path

from tools.garments import fit_report

BODY = 0x0200004E

# A body's first 17 part origins in the human order (cm): pelvis, left leg (4), right leg (4), chest, left arm (3),
# right arm (3), head.
JOINTS = [(0, 0, 96), (-10, 0, 96), (-10, 0, 53), (-10, 0, 9), (-10, -5, 2), (10, 0, 96), (10, 0, 53), (10, 0, 9),
          (10, -5, 2), (0, 0, 119), (-22, 0, 149), (-33, 0, 104), (-37, 0, 87), (22, 0, 149), (33, 0, 104),
          (37, 0, 87), (0, 0, 158)]

# The garment rig in world space: name -> (parent, position). It matches the body's joints.
RIG = {
    'Hips': (None, (0, 0, 96)), 'Spine': ('Hips', (0, 0, 119)), 'Spine01': ('Spine', (0, 0, 130)),
    'Spine02': ('Spine01', (0, 0, 140)), 'neck': ('Spine02', (0, 0, 158)), 'Head': ('neck', (0, 0, 165)),
    'head_end': ('Head', (0, 0, 180)), 'headfront': ('Head', (0, -8, 165)),
}
for _side, _sign in (('Left', -1), ('Right', 1)):
    RIG.update({
        f'{_side}Shoulder': ('Spine02', (10 * _sign, 0, 145)), f'{_side}Arm': (f'{_side}Shoulder', (22 * _sign, 0, 149)),
        f'{_side}ForeArm': (f'{_side}Arm', (33 * _sign, 0, 104)), f'{_side}Hand': (f'{_side}ForeArm', (37 * _sign, 0, 87)),
        f'{_side}Hand_End': (f'{_side}Hand', (38 * _sign, 0, 78)),
        f'{_side}UpLeg': ('Hips', (10 * _sign, 0, 96)), f'{_side}Leg': (f'{_side}UpLeg', (10 * _sign, 0, 53)),
        f'{_side}Foot': (f'{_side}Leg', (10 * _sign, 0, 9)), f'{_side}ToeBase': (f'{_side}Foot', (10 * _sign, -5, 2)),
        f'{_side}Toe_end': (f'{_side}ToeBase', (10 * _sign, -10, 2)),
    })


def _along(start, end, past):
    """The point past cm beyond end on the line from start."""
    axis = [b - a for a, b in zip(start, end)]
    length = sum(c * c for c in axis) ** 0.5
    return tuple(b + c / length * past for b, c in zip(end, axis))


def _mesh(rig, triangles):
    """A creature-pilot mesh.json: the rig's bones local to their parents (no rotation), and each triangle's corners as
    (position, {bone: weight})."""
    names = list(rig)
    bones = []
    for name in names:
        parent, position = rig[name]
        local = position if parent is None else tuple(a - b for a, b in zip(position, rig[parent][1]))
        bones.append([name, -1 if parent is None else names.index(parent), *local, 0.0, 0.0, 0.0, 1.0])
    vertices, indices = [], []
    for triangle in triangles:
        for position, weights in triangle:
            pairs = list(weights.items()) + [('Hips', 0.0)] * (4 - len(weights))
            vertices.append([*position, 0.0, 0.0, 1.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0,
                             *[names.index(bone) for bone, _ in pairs], *[weight for _, weight in pairs]])
            indices.append(len(vertices) - 1)
    return {'format': 'mattekar-authored-creature-pilot-1', 'bones': bones, 'vertices': vertices, 'indices': indices}


def _triangles(rig, cuff_weights=None):
    """A collar on the chest reaching above the neck, a sleeve per arm ending 3 cm past its wrist, and the mannequin's
    left hand (all on the hand, which the runtime drops). cuff_weights replaces the left sleeve end's weights."""
    collar = [((4, 0, 152), {'Spine02': 1.0}), ((-4, 0, 152), {'Spine02': 1.0}), ((0, 4, 161), {'Spine02': 1.0})]
    out = [collar]
    for side in ('Left', 'Right'):
        elbow, wrist = rig[f'{side}ForeArm'][1], rig[f'{side}Hand'][1]
        forearm = {f'{side}ForeArm': 1.0}
        end = cuff_weights if side == 'Left' and cuff_weights else forearm
        out.append([((elbow[0], 3, elbow[2]), forearm), ((elbow[0], -3, elbow[2]), forearm),
                    (_along(elbow, wrist, 3.0), end)])
    hand = {'LeftHand': 1.0}
    wrist, tip = rig['LeftHand'][1], rig['LeftHand_End'][1]
    out.append([((wrist[0], 2, wrist[2]), hand), ((wrist[0], -2, wrist[2]), hand), (_along(wrist, tip, 6.0), hand)])
    return out


class FitReportTest(unittest.TestCase):
    def run_report(self, mesh, coarse=None):
        with tempfile.TemporaryDirectory() as folder:
            Path(folder, 'mesh.json').write_text(json.dumps(mesh), encoding='utf-8')
            if coarse is not None:
                Path(folder, 'lod1').mkdir()
                Path(folder, 'lod1', 'mesh.json').write_text(json.dumps(coarse), encoding='utf-8')
            output, errors = io.StringIO(), io.StringIO()
            with contextlib.redirect_stdout(output), contextlib.redirect_stderr(errors):
                status = fit_report.main(['--payload', folder, '--body', hex(BODY)], joints_for=lambda body: JOINTS)
            if status == 2:
                return status, set(), errors.getvalue()
            garment = fit_report.load_garment(folder)
            rows = fit_report.body_rows(garment, fit_report.load_coarse(folder, garment), JOINTS)
        return status, {row['where'] for row in rows if row['flagged']}, output.getvalue()

    def test_a_fitting_garment_passes(self):
        status, flagged, output = self.run_report(_mesh(RIG, _triangles(RIG)))
        self.assertEqual((status, flagged), (0, set()))
        self.assertIn('body 0x0200004E', output)

    def test_short_forearms_are_flagged(self):
        rig = dict(RIG)
        for side in ('Left', 'Right'):
            # The wrist (and the hand's end) 8 cm down the forearm instead of the body's 17.5.
            elbow, wrist = rig[f'{side}ForeArm'][1], rig[f'{side}Hand'][1]
            short = _along(elbow, wrist, 8.0 - math.dist(elbow, wrist))
            rig[f'{side}Hand'] = (f'{side}ForeArm', short)
            rig[f'{side}Hand_End'] = (f'{side}Hand', _along(elbow, short, 9.0))
        status, flagged, _ = self.run_report(_mesh(rig, _triangles(rig)))
        self.assertEqual(status, 1)
        self.assertEqual(flagged, {'left forearm', 'left shoulder to wrist', 'right forearm', 'right shoulder to wrist'})

    def test_a_kept_vertex_weighted_to_the_hand_is_flagged(self):
        # The sleeve end rides the hand more than the forearm; its triangle stays (two corners on the forearm).
        status, flagged, _ = self.run_report(_mesh(RIG, _triangles(RIG, {'LeftForeArm': 0.4, 'LeftHand': 0.6})))
        self.assertEqual((status, flagged), (1, {'left hand (part 12)'}))

    def test_a_rig_the_runtime_fit_refuses_is_an_error(self):
        # Without a hand axis, or with a bone too few, the runtime never places the garment at all.
        no_axis = {name: bone for name, bone in RIG.items() if name != 'RightHand_End'}
        status, _, errors = self.run_report(_mesh(no_axis, _triangles(no_axis)))
        self.assertEqual(status, 2)
        self.assertIn('refuses this rig', errors)
        detached = dict(RIG, LeftHand_End=('LeftForeArm', RIG['LeftHand_End'][1]))
        status, _, errors = self.run_report(_mesh(detached, _triangles(detached)))
        self.assertEqual(status, 2)
        self.assertIn('left hand axis', errors)
        # A foot on its knee leaves the leg nothing to bend.
        folded = dict(RIG, LeftFoot=('LeftLeg', RIG['LeftLeg'][1]))
        status, _, errors = self.run_report(_mesh(folded, _triangles(folded)))
        self.assertEqual(status, 2)
        self.assertIn('left leg chain', errors)

    def test_the_far_level_is_checked_on_its_own_geometry(self):
        # The detail level fits; the far level keeps a cuff riding the hand, which tears when it is drawn.
        coarse = _mesh(RIG, _triangles(RIG, {'LeftForeArm': 0.4, 'LeftHand': 0.6}))
        status, flagged, output = self.run_report(_mesh(RIG, _triangles(RIG)), coarse)
        self.assertEqual((status, flagged), (1, {'lod1 left hand (part 12)'}))
        self.assertIn('lod1 left sleeve end past wrist', output)

    def test_body_joints_read_the_datpipe_listing(self):
        listing = {'setup': BODY, 'parts': [{'part': 1, 'gfxobj': 2, 'origin': [1.0, 2.0, 3.0]},
                                            {'part': 0, 'gfxobj': 1, 'origin': [0.0, 0.0, 96.0]}]}

        def run(command, **_):
            self.assertEqual(command[-2:], ['setup-frames', '0x0200004E'])
            return subprocess.CompletedProcess(command, 0, json.dumps(listing), '')

        self.assertEqual(fit_report.body_joints(BODY, Path('dat'), run), [(0.0, 0.0, 96.0), (1.0, 2.0, 3.0)])


if __name__ == '__main__':
    unittest.main()
