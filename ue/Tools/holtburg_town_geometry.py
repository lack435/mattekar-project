"""Fit approved shallow surrounds to measured source placement frames."""
import json
import math
from pathlib import Path
import runpy
from holtburg_tavern_exterior_geometry import empty, append
from holtburg_window_sills import cottage_sill, fit, without_stone


def build(source, sills=False):
    original = runpy.run_path(str(source / 'surrounds.py'))['build']
    template = cottage_sill() if sills else None
    def surround(width, height, door=False, archrise=0):
        if sills:
            wall_depth = 0 if name in ('cottage', 'armorer') else 2 if name == 'tower' else 14
            return empty() if door else fit(template, width, wall_depth)
        return without_stone(original(width, height, door, archrise))
    eave = runpy.run_path(str(source / 'eaves.py'))['build']
    bindings = json.loads(Path(__file__).with_name('holtburg_town_bindings.json').read_text())
    rows = []
    for owner in bindings:
        name = owner['name']
        mesh = empty()
        # Cottage prefabs already carry the accepted stone. The store has its
        # own global oak surround/counter, not this town stone-sill assembly.
        if sills and name in ('repeated_north', 'repeated_south', 'upper'):
            rows.append((owner, mesh))
            continue
        if name in ('cottage', 'armorer'):
            groups = [(3254905,-3470115,6700,surround(110,150)),
                      (3255535,-3470115,6700,surround(110,150)),
                      # The retail leaf overlaps its narrower wall opening. Keep
                      # that opening/collision and omit its mismatched oak frame.
                      (3255260,-3470130,6907,empty() if sills else eave(1220))] if name == 'cottage' else [
                      (3252759.3,-3469904.2,6682,surround(144,168)),
                      (3252764.3,-3470054.2,7032,surround(72,168)),
                      (3253799.3,-3470054.2,6875,empty() if sills else eave(820,slope=.5,thatch=False))]
            q = owner['rotation']
            angle = 2*math.atan2(q[2],q[3])
            co,si = math.cos(angle),math.sin(angle)
            ox,oy,oz = owner['location']
            for x,y,z,data in groups:
                positions = [((x+vx-ox)*co+(y+vy-oy)*si,
                              -(x+vx-ox)*si+(y+vy-oy)*co,z+vz-oz)
                             for vx,vy,vz in data['vertices']]
                append(mesh,data,positions)
        else:
            placements = ((0,530,0,190,250,True,180),(425,120,0,190,250,True,90),
                          (-425,240,100,110,150,False,-90))
            if name == 'hall':
                placements = ((0,600,0,300,250,True,180),(0,-600,0,300,250,True,0))
            elif name == 'turret':
                placements = ((20,640,0,190,250,True,180),(468.4,145,0,190,250,True,90),
                              (-250,640,100,100,150,False,180),(-145,640,400,100,150,False,180),
                              (640,-350,100,100,150,False,90),(640,-150,100,100,150,False,90),
                              (640,-350,400,100,150,False,90),(640,-150,400,100,150,False,90),
                              (511.2,533.1,100,60,150,False,135.8))
            elif name == 'east':
                placements = ((-315,465,0,190,250,True,180),(315,-485,0,190,250,True,0),
                              (35,465,100,110,150,False,180),(-5,565,400,230,150,False,180))
            elif name == 'upper':
                placements = ((-580,-635,0,190,250,True,90),(-205,560,0,190,250,True,180),
                              (90,560,100,100,150,False,180),(-890,-800,400,100,150,False,0),
                              (-890,800,85,420,150,False,180,60))
            elif name == 'hill':
                placements = ((0,-1100,0,190,250,True,0),(0,1000,0,190,250,True,180))
            elif name == 'tower':
                placements = ((650,860.9,0,260,285,True,180),(50,-330,100,300,190,False,0),
                              (35,340,100,270,190,False,180),(652.5,-173.79,135,235,255,False,0),
                              (654.205,-134.5,600,173.85,252,False,0),
                              (654.205,784.5,600,173.85,252,False,180),
                              (920,295.3,600,323.4,312,False,90))
            for entry in placements:
                x,y,z,width,height,door,yaw = entry[:7]
                data = surround(width,height,door,archrise=entry[7] if len(entry)>7 else 0)
                co,si = math.cos(math.radians(yaw)),math.sin(math.radians(yaw))
                relief = 2 if name == 'tower' else 14
                positions = []
                for vx,vy,vz in data['vertices']:
                    if not sills and (name == 'turret' or (name in ('hall', 'hill', 'repeated_north', 'east') and door)):
                        # Seat the tailor frames and barn/tavern/grocer doors against the wall.
                        # Keep the front bevels and ironwork
                        # fixed; extend the rear faces through the 14 cm stand-off.
                        vy += relief * max(0, min(1, (vy+6)/6))
                    if name == 'tower' and door:
                        vy += vz*30/285
                    positions.append((x+vx*co-(vy-relief)*si,y+vx*si+(vy-relief)*co,z+vz))
                append(mesh,data,positions)
        rows.append((owner,mesh))
    return rows
