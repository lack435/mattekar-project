"""Fit the Sanctuary floor fillets in the admitted galleries' placement frames."""
import math
import runpy

from tools.world_art import audition_olthoi_room as surfaces, olthoi_spine_fit as spine

PROFILES = spine.SOURCE / "Sanctuary/floor_profiles.py"


def position_index(owners, frame):
    return {tuple(round(v) for v in frame.local(spine.world_point(r, (0, 0, 0)))): cell
            for cell, r in owners.items() if "floor" in r["groups"]}


def grid(columns, rows, point, owner_at, owners, frame, reverse=False):
    """Split a continuous surface at cell edges, sharing the exact boundary samples."""
    parts, indices = {}, {}
    samples = [point(2*i/columns-1, 2*j/rows-1)
               for j in range(rows+1) for i in range(columns+1)]
    for j in range(rows):
        for i in range(columns):
            a = j*(columns+1)+i
            b, d = a+1, a+columns+1
            c = d+1
            for triangle in ((a,b,c),(a,c,d)) if reverse else ((a,c,b),(a,d,c)):
                cell = owner_at([samples[k][0] for k in triangle])
                part = parts.setdefault(cell, spine.empty())
                lookup = indices.setdefault(cell, {})
                for k in triangle:
                    if k not in lookup:
                        location, uv, colour = samples[k]
                        lookup[k] = len(part["vertices"])
                        part["vertices"].append(frame.owner_point(owners[cell], location))
                        part["uvs"].append(uv)
                        part["colors"].append(colour)
                    part["triangles"].append(lookup[k])
    for cell, part in parts.items():
        owners[cell].setdefault("floor_fillet", []).append(part)


def mound(owners, frame):
    index = position_index(owners, frame)
    # One quadrant continues onto the independent crossing, as in the audition.
    # Its small dressing belongs to the adjacent floor; the crossing keeps its shell.
    neighbour = index[1000, 2000, 0]
    profile = runpy.run_path(str(PROFILES))["mound"]
    stone = surfaces.height_sampler()
    base = frame.world((1500.,1500.,0.))

    def point(u, v):
        x, y = (u+v)*250., (v-u)*250.
        xy = (1500.-y,1500.+x,0.)
        wx, wy, _ = frame.world(xy)
        uv = (wx/300., wy/300.)
        relief = stone("floor", *uv)
        return ((*xy[:2],profile(x,y,500.,300.,relief)),
                (uv[0]-math.floor(base[0]/300.),uv[1]-math.floor(base[1]/300.)), (relief,0.,0.,.4))

    def owner_at(points):
        cx, cy = (sum(p[i] for p in points)/3 for i in (0,1))
        return index.get((1000 if cx<1500 else 2000,1000 if cy<1500 else 2000,0),neighbour)

    for steps in (88,44,22,12):
        grid(steps,steps,point,owner_at,owners,frame)


def bank(owners, frame):
    from PIL import Image, ImageDraw, ImageFilter

    cell = position_index(owners, frame)[0,-1000,0]
    owner = owners[cell]
    shapes = runpy.run_path(str(PROFILES))
    stone = surfaces.height_sampler()
    base = frame.world((0.,-1000.,0.))
    # Protect the seated roots with the projected footprint of the final generated art.
    mask = Image.new("L",(561,181))
    draw = ImageDraw.Draw(mask)
    for levels in (owner.get("spines",{}).get("floor"),owner.get("growth",{}).get("growth_chitin"),
                   owner.get("growth",{}).get("growth_film")):
        if not levels:
            continue
        mesh = levels[0]
        points = [frame.local(spine.world_point(owner,p)) for p in mesh["vertices"]]
        pixels = [((x+560)/2,(-1000-y+180)/2) for x,y,_ in points]
        for i in range(0,len(mesh["triangles"]),3):
            draw.polygon([pixels[k] for k in mesh["triangles"][i:i+3]],fill=255)
    mask = mask.filter(ImageFilter.MaxFilter(13)).filter(ImageFilter.GaussianBlur(6))

    def point(u, v):
        along, across = u*485., v*172.
        pos = (along,-1000.-across,0.)
        x,y,_ = frame.world(pos)
        uv = (x/300.,y/300.)
        relief = stone("floor",*uv)
        free = 1.-mask.getpixel((round((along+560)/2),round((across+180)/2)))/255.
        z = shapes["bank"](along,across,.6,relief,free)
        return ((*pos[:2],z),(uv[0]-math.floor(base[0]/300.),uv[1]-math.floor(base[1]/300.)),
                (relief,0.,0.,.4*shapes["smooth"]((across+60.)/110.)))

    for columns, rows in ((92,38),(46,20),(24,10),(12,6)):
        grid(columns,rows,point,lambda _:cell,owners,frame,reverse=True)
