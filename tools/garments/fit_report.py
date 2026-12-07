"""Fit report for a worn-garment payload (ADR 0056, #4912): how its rig and weights meet a body's retail part skeleton,
from the payload alone, before the in-game test. Run it between the recipe replay and `wear set`.

    py -B -m tools.garments.fit_report --payload <dir> --body 0x0200004E [--body 0x02000001 ...] [--dat <dir>]

For each body it prints a short table and exits non-zero when any row is flagged:

- reach: the garment's shoulder to elbow, elbow to wrist and hip to knee against the body's, and the whole arm against
  the body's shoulder to wrist. The fit keeps a garment's own bone lengths and solves its arm to the body's wrist, so
  an arm short of the body's reach leaves the wearer's hand floating beyond the cuff (the robe's, before
  `garment_recipe.reach_retail_arms`). A segment is flagged only when it is short by more than a share of the body's:
  the runtime remaps each arm segment onto the body's own (MeasureWidening), so a long one is only compressed, and a
  short one stretched.
- coverage: how far the sleeve's end reaches past the wrist joint, and the collar's top past the neck joint, the joints
  the wearer's own hands and head ride. Measured in the garment's own frame against its own joints, which the fit puts
  on the wearer's; a shortfall inside the forearm is stretched by the remap, so it is scaled by the forearm's stretch.
- weights: the vertices the runtime keeps that still carry a share of weight on a part the garment does not cover (a
  hand, the head). They tear from the rim as that part moves, as the robe's cuffs did at the wrist.

The garment side is the payload's mesh.json (the creature payload format, mattekar-authored-creature-pilot-1). The body
side is each part's canonical-frame origin, read from the player's DATs with datpipe `setup-frames` (the part bones'
bind in the runtime rig). Which part a bone rides, which vertices the runtime keeps and where a part's joint bone is
mirror the UE code named at each rule below. A rig the runtime fit refuses (wrong bone count, a broken arm chain, no
hand axis) is an error, and the optional far level (lod1/mesh.json) is checked too: its sleeves, collar and weights
on the detail level's rig, rows marked lod1.
"""
import argparse
import copy
import json
import math
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))
from tools.garments import survey  # noqa: E402

# The human part order (FAcCreaturePilotLayout::Human in AcCreaturePilotFit.cpp), part index by role.
PELVIS, CHEST, HEAD = 0, 9, 16
LEFT = {'arm': 10, 'forearm': 11, 'hand': 12, 'thigh': 1, 'shin': 2}
RIGHT = {'arm': 13, 'forearm': 14, 'hand': 15, 'thigh': 5, 'shin': 6}
FIT_PARTS = 17
# The authored bones the fit requires, no more and no fewer (FAcCreaturePilotFit::Initialize).
RIG_BONES = 28
# The part each authored bone rides: FAcCreaturePilotFit::HumanoidRole (AcCreaturePilotFit.cpp) through the human
# layout. A bone outside it fails the fit ("unsupported authored correspondence").
BONE_PARTS = {
    'Hips': PELVIS, 'Spine': CHEST, 'Spine01': CHEST, 'Spine02': CHEST,
    'neck': HEAD, 'Head': HEAD, 'head_end': HEAD, 'headfront': HEAD,
    'LeftShoulder': CHEST, 'LeftArm': 10, 'LeftForeArm': 11, 'LeftHand': 12, 'LeftHand_End': 12,
    'RightShoulder': CHEST, 'RightArm': 13, 'RightForeArm': 14, 'RightHand': 15, 'RightHand_End': 15,
    'LeftUpLeg': 1, 'LeftLeg': 2, 'LeftFoot': 3, 'LeftToeBase': 4, 'LeftToe_end': 4,
    'RightUpLeg': 5, 'RightLeg': 6, 'RightFoot': 7, 'RightToeBase': 8, 'RightToe_end': 8,
}
# The parts a garment leaves to the wearer by default: the robe's cuts cover every fit part but the hands and head.
UNCOVERED = (LEFT['hand'], RIGHT['hand'], HEAD)
PART_NAMES = {PELVIS: 'pelvis', CHEST: 'chest', HEAD: 'head', 10: 'left arm', 11: 'left forearm', 12: 'left hand',
              13: 'right arm', 14: 'right forearm', 15: 'right hand', 1: 'left thigh', 2: 'left shin', 5: 'right thigh',
              6: 'right shin'}

# A segment this share shorter than the body's is flagged. The promoted robe's upper arm is 17% short of the Aluvian
# female's (its elbow sits 7.6 cm above AC's) and draws cleanly through the remap.
SEGMENT_SHORT_SHARE = 0.2
# A whole arm this much shorter than the body's shoulder to wrist leaves the hand visibly clear of the cuff (cm).
REACH_SHORT_CM = 2.0
# A sleeve end or collar top this far short of its joint is flagged (cm).
COVERAGE_SHORT_CM = 1.0
# The collar is the kept cloth within this share of the shoulder span from the neck's axis.
COLLAR_RADIUS_SHARE = 0.3
# The part each fit part hangs from (the human order's chains), whose joint bone starts it.
PARENT_PARTS = {1: PELVIS, 2: 1, 3: 2, 4: 3, 5: PELVIS, 6: 5, 7: 6, 8: 7, CHEST: PELVIS, 10: CHEST, 11: 10, 12: 11,
                13: CHEST, 14: 13, 15: 14, HEAD: CHEST}
# How far an uncovered part turns about its joint in ordinary motion: a wrist bends about a right angle, the head nods
# and turns less.
BEND_DEGREES = {LEFT['hand']: 90.0, RIGHT['hand']: 90.0, HEAD: 45.0}
DEFAULT_BEND_DEGREES = 90.0
# A kept vertex with a share of weight on an uncovered part is pulled off the garment by share x its distance from that
# part's joint x the bend; past this (cm) it tears. A ring at the joint itself barely moves: the robe's under-sleeve
# keeps 0.3 of the hand within 3 cm of the wrist (1.3 cm), and its collar up to 0.16 of the head 12 cm from the neck
# (1.5 cm), both clean in game (docs/remastered-worn-clothing.md, "Nothing a garment keeps rides the hand").
PULL_CM = 2.0


def _quat_multiply(first, second):
    """first * second (x, y, z, w), as FQuat's operator*: second is applied first."""
    ax, ay, az, aw = first
    bx, by, bz, bw = second
    return (aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz)


def _rotate(quat, vector):
    x, y, z, w = quat
    tx, ty, tz = 2 * (y * vector[2] - z * vector[1]), 2 * (z * vector[0] - x * vector[2]), 2 * (x * vector[1] - y * vector[0])
    return (vector[0] + w * tx + y * tz - z * ty, vector[1] + w * ty + z * tx - x * tz, vector[2] + w * tz + x * ty - y * tx)


def _check_format(mesh):
    if mesh.get('format') != 'mattekar-authored-creature-pilot-1':
        raise ValueError(f'not a garment payload mesh (format {mesh.get("format")!r})')


def _sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def _dot(a, b):
    return sum(x * y for x, y in zip(a, b))


class Garment:
    """A garment payload's rig and weights as the runtime reads them (AcReadCreaturePilotPayload): bones as
    [name, parent, px, py, pz, qx, qy, qz, qw] local to their parent, vertices as 20 or 21 numbers with four bone
    indices at 12-15 and their weights at 16-19, and triangle indices."""

    def __init__(self, mesh):
        _check_format(mesh)
        self.names, self.parents, self.rest = [], [], []
        rotations = []
        for name, parent, px, py, pz, qx, qy, qz, qw in mesh['bones']:
            parent = int(parent)
            if parent < -1 or parent >= len(self.names):
                raise ValueError(f'the runtime fit refuses this rig: {name} comes before its parent')
            # The rest is Pose * Rest[parent] (UAcWornGarments::FindPayload): the parent's rotation turns the local pose.
            if parent < 0:
                rotations.append((qx, qy, qz, qw))
                self.rest.append((px, py, pz))
            else:
                turned = _rotate(rotations[parent], (px, py, pz))
                rotations.append(_quat_multiply(rotations[parent], (qx, qy, qz, qw)))
                self.rest.append(tuple(a + b for a, b in zip(turned, self.rest[parent])))
            self.names.append(name)
            self.parents.append(parent)
        unknown = [name for name in self.names if name not in BONE_PARTS]
        if unknown:
            raise ValueError(f'the fit refuses bones outside the humanoid rig: {", ".join(unknown)}')
        self.bone_parts = [BONE_PARTS[name] for name in self.names]
        self._check_rig()
        self._read_geometry(mesh)

    def _check_rig(self):
        """The rig checks the runtime fit makes before it places a garment at all (FAcCreaturePilotFit::Initialize):
        a rig it refuses would pass every other check here and still never draw."""
        def refuse(why):
            raise ValueError(f'the runtime fit refuses this rig: {why}')

        if len(self.names) != RIG_BONES:
            refuse(f'it has {len(self.names)} bones, not the {RIG_BONES} authored bones')
        index = {name: bone for bone, name in enumerate(self.names)}
        if 'Hips' not in index:
            refuse('it has no Hips (the pelvis)')
        for side in ('Left', 'Right'):
            chain = [index.get(side + suffix) for suffix in ('Arm', 'ForeArm', 'Hand')]
            for joint, bone in enumerate(chain):
                if bone is None or (joint > 0 and (self.parents[bone] != chain[joint - 1] or
                                                   math.dist(self.rest[bone], self.rest[chain[joint - 1]]) < 0.001)):
                    refuse(f'its {side.lower()} arm chain (Arm, ForeArm, Hand) is missing or degenerate')
            hand_end = index.get(side + 'Hand_End')
            if hand_end is None or self.parents[hand_end] != chain[2] or \
                    math.dist(self.rest[hand_end], self.rest[chain[2]]) < 1e-6:
                refuse(f'it has no {side.lower()} hand axis ({side}Hand_End under {side}Hand)')
            for suffix in ('UpLeg', 'Leg', 'Foot', 'ToeBase', 'Toe_end'):
                if side + suffix not in index:
                    refuse(f'it has no {side}{suffix}')
            upper, lower, foot = (self.rest[index[side + suffix]] for suffix in ('UpLeg', 'Leg', 'Foot'))
            if math.dist(upper, lower) < 0.001 or math.dist(lower, foot) < 0.001:
                refuse(f'its {side.lower()} leg chain (UpLeg, Leg, Foot) is degenerate')
        # The upper body hangs from the pelvis through the head's chain.
        bone = index.get('Head')
        while bone is not None and bone >= 0 and self.parents[bone] != index['Hips']:
            bone = self.parents[bone]
        if bone is None or bone < 0:
            refuse('it has no chain from the Head to a child of the Hips')
        # Not mirrored: the fit's final solve at the body's bind (SolveAttached), which the in-game test still covers.

    def _read_geometry(self, mesh):
        self.positions = [tuple(row[0:3]) for row in mesh['vertices']]
        # Each vertex's weight per part, summed over its bones' influences (AcWornGarments::Bake's PartWeights).
        self.part_weights = []
        for row in mesh['vertices']:
            weights = {}
            for influence in range(4):
                weight = row[16 + influence]
                if weight > 0:
                    part = self.bone_parts[int(row[12 + influence])]
                    weights[part] = weights.get(part, 0.0) + weight
            self.part_weights.append(weights)
        self.indices = mesh['indices']

    def coarse_level(self, mesh):
        """The same rig drawing a coarser level's geometry (lod1/mesh.json), baked against this level's rest as the
        runtime does (UAcWornGarments::FindPayload); None when its bones differ, as the runtime then draws this level
        everywhere."""
        _check_format(mesh)
        if [(bone[0], int(bone[1])) for bone in mesh['bones']] != list(zip(self.names, self.parents)):
            return None
        level = copy.copy(self)
        level._read_geometry(mesh)
        return level

    def joint(self, part, parent_part):
        """The garment bone where a part starts: the first bone riding part whose parent rides parent_part
        (MeasureWidening's JointBone in AcWornGarments.cpp); its rest position, or None."""
        for bone, parent in enumerate(self.parents):
            if self.bone_parts[bone] == part and parent >= 0 and self.bone_parts[parent] == parent_part:
                return self.rest[bone]
        return None

    def kept(self, covered):
        """The vertices the runtime keeps (AcWornGarments::Bake): a triangle stays when any corner's dominant part,
        the part most of its weight rides, is covered; every corner of a kept triangle is kept."""
        dominant = [max(weights, key=weights.get) if weights else None for weights in self.part_weights]
        keep = set()
        for corner in range(0, len(self.indices) - 2, 3):
            triangle = self.indices[corner:corner + 3]
            if any(dominant[index] in covered for index in triangle):
                keep.update(triangle)
        return sorted(keep), dominant


def _row(check, where, garment, body, gap, flagged):
    return {'check': check, 'where': where, 'garment': garment, 'body': body, 'gap': gap, 'flagged': flagged}


def report(garment, joints, uncovered=UNCOVERED):
    """The fit rows for one body, joints its part origins (cm, index by part, at least FIT_PARTS)."""
    if len(joints) < FIT_PARTS:
        raise ValueError(f'the body has {len(joints)} parts; a garment fits the first {FIT_PARTS} of the human order')
    covered = set(range(FIT_PARTS)) - set(uncovered)
    rows = []
    forearms = {}
    for side, parts in (('left', LEFT), ('right', RIGHT)):
        shoulder = garment.joint(parts['arm'], CHEST)
        elbow = garment.joint(parts['forearm'], parts['arm'])
        wrist = garment.joint(parts['hand'], parts['forearm'])
        hip = garment.joint(parts['thigh'], PELVIS)
        knee = garment.joint(parts['shin'], parts['thigh'])
        if None in (shoulder, elbow, wrist, hip, knee):
            raise ValueError(f'the garment has no {side} arm or leg chain')
        segments = (('upper arm', shoulder, elbow, parts['arm'], parts['forearm']),
                    ('forearm', elbow, wrist, parts['forearm'], parts['hand']),
                    ('thigh', hip, knee, parts['thigh'], parts['shin']))
        lengths = {}
        for name, start, end, body_start, body_end in segments:
            length = math.dist(start, end)
            body = math.dist(joints[body_start], joints[body_end])
            lengths[name] = (length, body)
            rows.append(_row('reach', f'{side} {name}', length, body, length - body,
                             length < body * (1.0 - SEGMENT_SHORT_SHARE)))
        arm = lengths['upper arm'][0] + lengths['forearm'][0]
        body_arm = math.dist(joints[parts['arm']], joints[parts['hand']])
        rows.append(_row('reach', f'{side} shoulder to wrist', arm, body_arm, arm - body_arm,
                         arm < body_arm - REACH_SHORT_CM))
        forearms[side] = (elbow, wrist, *lengths['forearm'])
    kept, dominant = garment.kept(covered)
    for side, parts in (('left', LEFT), ('right', RIGHT)):
        if parts['forearm'] not in covered:
            continue
        elbow, wrist, length, body = forearms[side]
        axis = tuple(c / length for c in _sub(wrist, elbow))
        sleeve = [index for index in kept if dominant[index] in (parts['forearm'], parts['hand'])]
        end = max((_dot(_sub(garment.positions[index], elbow), axis) for index in sleeve), default=None)
        overhang = None if end is None else end - length
        if overhang is not None and overhang < 0:
            overhang *= body / length
        rows.append(_row('coverage', f'{side} sleeve end past wrist', None, None, overhang,
                         overhang is None or overhang < -COVERAGE_SHORT_CM))
    if CHEST in covered:
        neck = garment.joint(HEAD, CHEST)
        chest = garment.joint(CHEST, PELVIS)
        if neck is None or chest is None:
            raise ValueError('the garment has no chest-to-neck chain')
        up = _sub(neck, chest)
        up = tuple(c / math.sqrt(_dot(up, up)) for c in up)
        radius = COLLAR_RADIUS_SHARE * math.dist(garment.joint(LEFT['arm'], CHEST), garment.joint(RIGHT['arm'], CHEST))
        top = None
        for index in kept:
            if dominant[index] not in (CHEST, HEAD):
                continue
            offset = _sub(garment.positions[index], neck)
            height = _dot(offset, up)
            across = math.sqrt(max(0.0, _dot(offset, offset) - height * height))
            if across <= radius and (top is None or height > top):
                top = height
        rows.append(_row('coverage', 'collar top past neck', None, None, top, top is None or top < -COVERAGE_SHORT_CM))
    for part in sorted(uncovered):
        joint = garment.joint(part, PARENT_PARTS[part]) if part in PARENT_PARTS else None
        if joint is None:
            raise ValueError(f'part {part} has no joint in the garment to leave uncovered')
        bend = math.radians(BEND_DEGREES.get(part, DEFAULT_BEND_DEGREES))
        pulls, worst_share = [], 0.0
        for index in kept:
            share = garment.part_weights[index].get(part, 0.0)
            if share > 0.0:
                worst_share = max(worst_share, share)
                pulls.append(share * math.dist(garment.positions[index], joint) * bend)
        torn = [pull for pull in pulls if pull > PULL_CM]
        rows.append({'check': 'weights', 'where': f'{PART_NAMES.get(part, f"part {part}")} (part {part})',
                     'vertices': len(torn), 'worst_pull': max(pulls, default=0.0), 'max_share': worst_share,
                     'flagged': bool(torn)})
    return rows


def body_joints(body, dat, run=subprocess.run):
    """Each part's canonical-frame origin on a body (cm), from the DATs (datpipe setup-frames)."""
    listing = survey._datpipe_json(dat, ['setup-frames', f'0x{body:08X}'], run)
    return [tuple(part['origin']) for part in sorted(listing['parts'], key=lambda part: part['part'])]


def _number(value):
    return '-' if value is None else f'{value:6.1f}'


def format_table(body, rows):
    lines = [f'body 0x{body:08X}', f'  {"check":<9}{"where":<34}{"garment":>9}{"body":>9}{"gap":>9}  flag']
    for row in rows:
        flag = 'FLAG' if row['flagged'] else 'ok'
        if row['check'] == 'weights':
            detail = (f'{row["vertices"]} kept pulled > {PULL_CM:.1f} cm (worst {row["worst_pull"]:.1f} cm, '
                      f'share {row["max_share"]:.2f})')
            lines.append(f'  {row["check"]:<9}{row["where"]:<34}{detail}  {flag}')
        else:
            lines.append(f'  {row["check"]:<9}{row["where"]:<34}{_number(row["garment"]):>9}{_number(row["body"]):>9}'
                         f'{_number(row["gap"]):>9}  {flag}')
    return '\n'.join(lines)


def load_garment(payload):
    path = Path(payload) / 'mesh.json'
    if not path.is_file():
        raise FileNotFoundError(f'no {path}')
    return Garment(json.loads(path.read_text(encoding='utf-8')))


def load_coarse(payload, garment):
    """The payload's optional far level (lod1/mesh.json) on garment's rig, or None when it has none or the runtime
    would not draw it (other bones: a note on stderr)."""
    path = Path(payload) / 'lod1' / 'mesh.json'
    if not path.is_file():
        return None
    coarse = garment.coarse_level(json.loads(path.read_text(encoding='utf-8')))
    if coarse is None:
        print(f'garment fit report: {path} has other bones; the runtime draws the detail level everywhere',
              file=sys.stderr)
    return coarse


def body_rows(garment, coarse, joints, uncovered=UNCOVERED):
    """Every row for one body: the detail level's, then the far level's sleeves, collar and weights (its rig and so its
    reach are the detail level's)."""
    rows = report(garment, joints, uncovered)
    if coarse is not None:
        rows += [dict(row, where=f'lod1 {row["where"]}') for row in report(coarse, joints, uncovered)
                 if row['check'] != 'reach']
    return rows


def main(argv=None, joints_for=None):
    """joints_for(body) gives a body's part origins; by default they are read from the DATs."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--payload', type=Path, required=True, help='the garment payload directory (its mesh.json)')
    parser.add_argument('--body', type=lambda text: int(text, 0), action='append', required=True,
                        help='a body Setup to fit (repeatable)')
    parser.add_argument('--uncovered', type=lambda text: sorted({int(part, 0) for part in text.split(',') if part}),
                        default=list(UNCOVERED), help='the fit parts the garment leaves to the wearer, comma-separated '
                        '(default the hands and head, 12,15,16)')
    parser.add_argument('--dat', type=Path, default=ROOT / 'dat')
    args = parser.parse_args(argv)
    if joints_for is None:
        def joints_for(body):
            return body_joints(body, args.dat)
    try:
        garment = load_garment(args.payload)
        coarse = load_coarse(args.payload, garment)
        flagged = False
        for body in args.body:
            rows = body_rows(garment, coarse, joints_for(body), args.uncovered)
            print(format_table(body, rows))
            flagged |= any(row['flagged'] for row in rows)
    except (LookupError, OSError, ValueError) as error:
        print(f'garment fit report: {error}', file=sys.stderr)
        return 2
    return 1 if flagged else 0


if __name__ == '__main__':
    sys.exit(main())
