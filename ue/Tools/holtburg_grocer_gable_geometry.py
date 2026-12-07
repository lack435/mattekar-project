"""Fit accepted original tavern infill and oak framing to the cottage gables."""
import runpy
from holtburg_tavern_exterior_geometry import empty, append


def build(source):
    gable = runpy.run_path(str(source / 'gable/interior_gable.py'))['build']
    fascia = runpy.run_path(str(source / 'eave/fascia.py'))['build']
    result = {'plaster': empty(), 'timber': empty()}
    width, height = 850, 599
    parts = gable(width, height)
    # Scalar fitting envelopes only. The rear face leans less than the front.
    for sign, bottom, lean in ((1, 530, 78), (-1, 550, 58)):
        for role, data in parts.items():
            points = [(x - width / 2, sign * (bottom + lean * z / height + 2 - y), 300 + z)
                      for x, y, z in data['vertices']]
            append(result[role], data, points, reverse=sign > 0)
        # One deep sill seats the centre post and braces against the wall plate.
        # The rear infill is recessed 30 cm from its stone wall: cap that shelf
        # and overlap the existing wall plate instead of leaving a dark slit.
        depth, sill_height, center_z, offset = (22, 30, 314, 5) if sign > 0 else (64, 34, 310, 11)
        data = fascia(816, depth=depth, height=sill_height, bevel=2)
        points = [(x - 408, sign * (bottom + offset + y + lean * (center_z - 300 + z) / height), center_z + z)
                  for x, y, z in data['vertices']]
        append(result['timber'], data, points, reverse=sign < 0)
    return result
