"""Work out how a lamp's own housing shades its light, as an IES light profile.

For each direction from the flame: the share of the flame that sees past the housing. The profile is a mask (1 is a clear
view), so a light that wears it is as bright as before wherever the housing is not in the way.

    python ue/Tools/lamp_light_profile.py [lamp ...]

writes those profiles, or all of LAMPS (needs numpy; up to a few minutes each). A lamp without a payload needs its housing
exported first (lamp_housing_glow.py export). The .ies files are committed; import_holtburg_fixtures.py and
lamp_housing_glow.py import them.
"""
import json
import math
import sys
from pathlib import Path

import numpy

# Degrees from straight down, and round the post. IES type C: 0 vertical is straight down.
VERTICAL_STEP = 3
HORIZONTAL_STEP = 5
UE = Path(__file__).resolve().parents[1]
SOURCE = UE / 'SourceArt/Mattekar/Rendition'
HOUSINGS = UE / 'Saved/LampHousings'
FULL = {'floor': .04, 'bars': .15, 'edge': 11, 'depth': 2.6}
# In a room the full shade leaves the floor under the lantern black: the same shape keeps at least 45% of the light.
GENTLE = dict(FULL, floor=.472)
# Flame: base, height and width in cm, as AcFire's profile for the lamp. Shade: see profile().
LAMPS = {
    'street-lamp': {'folder': 'Holtburg', 'payload': 'holtburg-fixtures.json', 'mesh': 'iron', 'flame': (165, 20, 3.4),
                    'shade': FULL},
    'wall-lantern': {'folder': 'Holtburg', 'flame': (-44.6, 17.8, 5), 'shade': GENTLE},
    'gharundim-lamp': {'folder': 'WorldArt/Gharundim/BazaarInterior', 'flame': (113, 12, 3), 'shade': FULL},
    'gharundim-hanging-lantern': {'folder': 'WorldArt/Gharundim/HangingLantern', 'flame': (14, 12, 3), 'shade': GENTLE},
}


def flame_points(base, height, width, count=48):
    """Points spread through a flame: a spiral up a teardrop, widest a third of the way up."""
    share = (numpy.arange(count) + .5) / count
    radius = width / 2 * numpy.sin(math.pi * share ** .63) * numpy.sqrt((numpy.arange(count) * .618) % 1)
    turn = numpy.arange(count) * 2.39996
    return numpy.stack([radius * numpy.cos(turn), radius * numpy.sin(turn), base + height * share], axis=1)


def clear_share(vertices, triangles, points, directions):
    """For each direction, the share of points whose ray along it meets no triangle."""
    corners = numpy.asarray(vertices, float)[numpy.asarray(triangles, int).reshape(-1, 3)]
    first, one, two = corners[:, 0], corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0]
    result = numpy.zeros(len(directions))
    for index, direction in enumerate(directions):
        side = numpy.cross(direction, two)
        volume = (one * side).sum(1)
        usable = numpy.abs(volume) > 1e-9
        inverse = numpy.where(usable, 1 / numpy.where(usable, volume, 1), 0)
        offset = points[:, None] - first[None]
        across = (offset * side).sum(2) * inverse
        turned = numpy.cross(offset, one[None])
        along = (turned * direction).sum(2) * inverse
        distance = (turned * two).sum(2) * inverse
        hit = usable & (across >= 0) & (along >= 0) & (across + along <= 1) & (distance > .01)
        result[index] = 1 - hit.any(1).mean()
    return result


def soften(share, degrees):
    """The share by vertical angle, its edges widened by a Gaussian of this many degrees."""
    if degrees <= 0:
        return share
    reach = int(3 * degrees / VERTICAL_STEP) + 1
    weight = numpy.exp(-.5 * (numpy.arange(-reach, reach + 1) * VERTICAL_STEP / degrees) ** 2)
    return numpy.convolve(numpy.pad(share, reach, mode='reflect'), weight / weight.sum(), mode='valid')


def profile(vertices, triangles, points, floor, bars, edge, depth):
    """Rows by horizontal angle, columns by vertical: the clear share, never under floor (light the housing sheds back).

    bars is how much of the uprights' own shade stays: 1 all of it, 0 none, which leaves the roof and the tray.
    edge widens the shade of roof and tray, in degrees; depth above 1 darkens that shade without dimming the sides.
    """
    vertical = numpy.radians(numpy.arange(0, 180 + VERTICAL_STEP, VERTICAL_STEP))
    horizontal = numpy.radians(numpy.arange(0, 360 + HORIZONTAL_STEP, HORIZONTAL_STEP))
    rows = []
    for angle in horizontal[:-1]:
        # Where the engine reads this row, for a light that points straight down and turns with its lamp.
        turn = math.radians(270) - angle
        rows.append(clear_share(vertices, triangles, points, numpy.stack([
            numpy.sin(vertical) * math.cos(turn), numpy.sin(vertical) * math.sin(turn), -numpy.cos(vertical)], axis=1)))
    # A flame wavers and the glass scatters: a little blur keeps thin bars from drawing lines.
    table = numpy.array(rows)
    around = (table + numpy.roll(table, 1, 0) + numpy.roll(table, -1, 0)) / 3
    table = around.copy()
    table[:, 1:-1] = (around[:, :-2] + 2 * around[:, 1:-1] + around[:, 2:]) / 4
    table[:, 0] = table[:, 0].mean()
    table[:, -1] = table[:, -1].mean()
    clear = table.max(0)
    uprights = numpy.where(clear > 0, table / numpy.where(clear > 0, clear, 1), 1)
    shape = soften(clear / clear.max(), edge) ** depth
    table = shape / shape.max() * (1 - bars * (1 - uprights))
    table = floor + (1 - floor) * table
    return numpy.vstack([table, table[:1]])


def ies_text(table, name):
    """An LM-63 file whose brightest direction is 1000 candela."""
    rows, columns = table.shape
    peak = table.max()
    lines = ['IESNA:LM-63-2002', '[TEST] ' + name, '[MANUFAC] Mattekar', 'TILT=NONE',
             '1 1000 1 %d %d 1 2 0 0 0' % (columns, rows), '1 1 0',
             ' '.join(str(index * VERTICAL_STEP) for index in range(columns)),
             ' '.join(str(index * HORIZONTAL_STEP) for index in range(rows))]
    lines += [' '.join('%.1f' % (1000 * value / peak) for value in row) for row in table]
    return '\n'.join(lines) + '\n'


def write(name):
    lamp = LAMPS[name]
    if 'payload' in lamp:
        mesh = json.loads((SOURCE / lamp['folder'] / lamp['payload']).read_text())['meshes'][lamp['mesh']]
    else:
        mesh = json.loads((HOUSINGS / (name + '.json')).read_text())
    table = profile(mesh['vertices'], mesh['triangles'], flame_points(*lamp['flame']), **lamp['shade'])
    (SOURCE / lamp['folder'] / (name + '.ies')).write_text(ies_text(table, name), newline='\n')


if __name__ == '__main__':
    for lamp_name in sys.argv[1:] or LAMPS:
        write(lamp_name)
