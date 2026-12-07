"""Cottage fitting of original oak and corner-stone generators, in centimetres."""
import runpy
from holtburg_tavern_exterior_geometry import empty, append


def build(source):
    fascia = runpy.run_path(str(source / 'eave/fascia.py'))['build']
    corner = runpy.run_path(str(source / 'eave/exterior_corner.py'))['build']
    result = {'timber': empty(), 'stone': empty(), 'mortar': empty()}
    # Eave-side plates sit against the wall beneath the thick thatch skirt.
    for sign in (-1, 1):
        data = fascia(1110, depth=17, height=23)
        append(result['timber'], data,
               [(sign * 425 + y, -580 + x, 262 + z) for x, y, z in data['vertices']], reverse=True)
    # Gable plates stop at the eave plates with simple butt joints.
    for wall_y in (-580, 530):
        data = fascia(833, depth=17, height=23)
        append(result['timber'], data,
               [(-416.5 + x, wall_y + y, 284 + z) for x, y, z in data['vertices']])
    for i, (x, y, sx, sy) in enumerate(((-425,530,-1,1),(425,530,1,1),
                                        (425,-580,1,-1))):
        for role, data in corner(52,52,280,seed=765+i,study=source/'study').items():
            append(result[role], data,
                   [(x+sx*(7-a),y+sy*(7-b),-5+c) for a,b,c in data['vertices']], reverse=sx*sy<0)
    return result
