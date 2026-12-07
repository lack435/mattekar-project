"""Measured board placement recipe in the tavern comparison frame, centimetres."""
import math
import random


def placements():
    """Return key -> (position, yaw, scale, wall) instances relative to the shell."""
    result = {f'{family}_{i}': [] for family in ('floor', 'wall') for i in range(8)}

    def place(key, x, y, z, angle=0, sx=1, sy=1, wall=False):
        result[key].append(((x, y, z), angle, (sx, sy, -1 if wall else 1), wall))

    rng = random.Random(419)
    row = 0
    y = 450
    while y > -450+.01:
        width = min(rng.uniform(21, 28), y+450)
        x = -950
        lengths = [rng.uniform(100, 270)]
        while sum(lengths) < 2000:
            remaining = 2000-sum(lengths)
            length = min(rng.uniform(210, 310), remaining)
            if remaining-length < 55:
                length = remaining
            lengths.append(length)
        for j, length in enumerate(lengths):
            place(f'floor_{(row+j*3)%8}', x, y, .15, -90, width/24, length/280)
            x += length
        y -= width
        row += 1
    points = [(-850, -500), (-850, -700), (-475, -1075),
              (85, -1075), (440, -700), (440, -500)]
    for run, (a, b) in enumerate(zip(points, points[1:])):
        dx, dy = b[0]-a[0], b[1]-a[1]
        length = math.hypot(dx, dy)
        row, x = 0, 0
        while x < length-.01:
            width = min(rng.uniform(21, 27), length-x)
            place(f'wall_{(row+run*3)%8}', a[0]+x*dx/length, a[1]+x*dy/length,
                  0, math.degrees(math.atan2(dy, dx)), width/24, 271/280, True)
            x += width
            row += 1
    return result
