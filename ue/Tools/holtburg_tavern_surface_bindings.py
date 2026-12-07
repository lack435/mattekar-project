"""Saved material assignments for the measured, approved tavern parts."""
import json
from pathlib import Path

LOFT = ((0, 0, 625), (225, 0, 500), (-225, 0, 500), (0, -475, 475), (0, 475, 475))
PIERS = [((-950, -500, 73), (-850, -450, 310)),
         ((440, -500, 73), (540, -450, 310))]
for x in (-250, 200):
    for y, end in ((-500, -400), (400, 450)):
        PIERS.append(((x, y, 73), (x+50, end, 310)))


def rows():
    data = json.loads(Path(__file__).with_name('holtburg_tavern_bindings.json').read_text())
    roles = {'surface_0x0800032A': 0, 'surface_0x080006E8': 0,
             'surface_0x08000371': 1, 'surface_0x080006E7': 5,
             'surface_0x080007E4': 5, 'surface_0x080007E3': 6,
             'surface_0x080008DE': 6, 'surface_0x080002D2': 0, 'surface_0x08000753': 0}
    result = []
    for i, part in enumerate(data['parts']):
        center = tuple(part['center'])
        slots = {}
        for slot, name in enumerate(part['slots']):
            kind = roles.get(name)
            if kind is not None:
                slots[slot] = 'Surface_'+str(kind)
            if center == (0, 0, 625) and name in ('surface_0x0800074E', 'surface_0x080007E3', 'surface_0x080007E5'):
                slots[slot] = 'EntryPlaster'
            if ((center == (0, 775, 625) and name == 'surface_0x080007E3') or
                    (center in ((0, 675, 155), (0, 970, 155)) and name == 'surface_0x080007E2')):
                slots[slot] = 'EntryRoom'
            if center in LOFT and name in ('surface_0x0800032A', 'surface_0x080006E8'):
                slots[slot] = 'Loft_'+str(LOFT.index(center))
        regions = [(low, high) for low, high in PIERS if not any(
            center[axis]+part['extent'][axis] < low[axis]-.5 or
            center[axis]-part['extent'][axis] > high[axis]+.5 for axis in range(3))]
        if regions:
            for slot, name in list(slots.items()):
                if name == 'Surface_1':
                    slots[slot] = 'StoneCutout_'+str(i)
        result.append(dict(center=center, slots=slots, regions=regions, index=i))
    return result
