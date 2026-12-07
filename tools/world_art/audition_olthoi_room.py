"""Generate install-local fitted Olthoi patches for a bounded editor audition.

Usage: python -m tools.world_art.audition_olthoi_room survey.json --ramp 0xCELL
The survey is local measurement data, not a source-art or redistributable input.
"""
import argparse
import json
import math
from pathlib import Path

from tools.world_art import olthoi_patch_fit as fit
from ue.Tools.manifest_io import write_json_atomic

REPO = Path(__file__).resolve().parents[2]
MAPS = REPO / "ue/SourceArt/Mattekar/Rendition/WorldArt/Dungeons/OlthoiHive/Recipe/exports"
CORNER_PLANES = (
    (fit.WALL,(0,-1,0),-5,7.5),
    (fit.WALL,(.2248595,-.899438,-.3747658),-5.6214876,13.341664),
    (fit.WALL,(.5547002,-.8320503,0),-4.1602516,5.408327),
    (fit.WALL,(.899438,-.2248595,-.3747658),-5.6214876,13.341664),
    (fit.WALL,(.8320503,-.5547002,0),-4.1602511,5.408327),
    (fit.WALL,(1,0,0),-5,7.5),
    (fit.GROUND,(.3244428,-.4866643,.8111071),0,9.246621),
    (fit.GROUND,(.4866643,-.3244428,.8111071),0,9.246621),
    (fit.GROUND,(0,-.5144957,.8574929),0,29.154758),
    (fit.GROUND,(0,0,1),0,25),
    (fit.GROUND,(.5144957,0,.8574929),0,29.154758))
CORNER_ROOF_PLANES = (
    (fit.ROOF,(.5144957,0,-.8574929),-2.5724788,14.57738),
    (fit.ROOF,(.6172134,-.1543033,-.7715167),-2.3145502,19.442223),
    (fit.ROOF,(0,-.5144957,-.8574929),-2.5724788,14.57738),
    (fit.ROOF,(.1543033,-.6172134,-.7715167),-2.3145502,19.442223),
    (fit.ROOF,(0,0,-1),-3,25))


def reusable_group(row):
    """Recognize the existing corner kit's analytic planes, independent of ids."""
    for planes,name,height in ((CORNER_PLANES,"CornerC",6),(CORNER_ROOF_PLANES,"CornerCRoof",3)):
        if len(row["faces"]) != len(planes):
            continue
        if any(abs(a-b)>.002 for actual,expected in zip(row["bounds"],((-5,-5,0),(5,5,height))) for a,b in zip(actual,expected)):
            continue
        if all(any(f[0] == finish and max(abs(a-b) for a,b in zip(f[1],normal))<.0001 and abs(f[2]-distance)<.001 and abs(f[3]-area)<.005
                   for f in row["faces"]) for finish,normal,distance,area in planes):
            direction = fit.rotate((1,0,0),row.get("rotation",(1,0,0,0)))
            quadrant = round(math.atan2(-direction[1],direction[0])/(math.pi*.5)) % 4
            return "Corner"+"ABCD"[quadrant]+("Roof" if name.endswith("Roof") else "")
    return None


def height_sampler():
    from PIL import Image, ImageFilter

    fields = {}
    for role, folder in (("floor", "olthoi-worked-floor-v2"), ("crown", "olthoi-pincer-crown-v1"), ("wall", "olthoi-wall-relief-v8")):
        image = Image.open(MAPS / folder / "surface.png").convert("RGB")
        # Geometry carries broad mineral form. Leave the fine sculpt to the
        # material so the coarser grids do not alias it into regular blocks.
        repeat, width = {"floor":(300.,12.),"crown":(450.,8.),"wall":(750.,3.)}[role]
        fields[role] = image.filter(ImageFilter.GaussianBlur(image.width*width/repeat))
    def sample(role, u, v):
        image = fields[role]
        x, y = (u % 1)*(image.width-1), (v % 1)*(image.height-1)
        ix, iy = math.floor(x), math.floor(y)
        fx, fy = x-ix, y-iy
        # The source's macro channel, at its accepted physical repeat.
        values = [image.getpixel((min(ix+dx,image.width-1),min(iy+dy,image.height-1)))[1]/255
                  for dy in range(2) for dx in range(2)]
        return (values[0]*(1-fx)+values[1]*fx)*(1-fy)+(values[2]*(1-fx)+values[3]*fx)*fy
    return sample


def fit_surfaces(rows, selected, ramps=()):
    # Include neighbouring room patches in the edge test even when another kit
    # already owns them. Only the requested cells receive new meshes.
    patches = fit.describe([row for row in rows if row["room"] or row["cell"] in ramps], ramps)
    boundaries = [fit.exposed_edges(patch, patches) for patch in patches]
    sample = height_sampler()
    owners = {}
    for row in selected:
        groups = {}
        for role in ("floor", "wall", "crown"):
            selected_patches = [(p,b) for p,b in zip(patches,boundaries) if p["cell"] == row["cell"] and p["role"] == role]
            if selected_patches:
                groups[role] = [fit.combine([fit.build(p, step, sample, b) for p,b in selected_patches])
                                for step in (12.5,25.,50.,100.)]
        owners[row["cell"]] = dict(shape=row["shape"], position=row["position"], rotation=row["rotation"], bounds=row["bounds"],
                                   reuse_group=reusable_group(row), central_roof=len(row["faces"]) == 1 and row["faces"][0][0] == fit.ROOF,
                                   groups=groups)
        print(row["cell"], {role:[len(level["triangles"])//3 for level in levels] for role,levels in groups.items()}, flush=True)
    return owners


def generate(rows, ramps):
    owners = fit_surfaces(rows, [row for row in rows if row["room"] or row["cell"] in ramps], ramps)
    from tools.world_art.olthoi_spine_fit import extend, room_frame, world_point
    # Assign the wall and light donors in the entrance frame, so rotating a
    # complete gallery keeps the same entrance and rear wall material joins.
    frame = room_frame(rows)
    for owner in owners.values():
        group = owner["reuse_group"]
        if group:
            x, y, _ = frame.local(world_point(owner, (0, 0, 0)))
            corner = ("C" if y > 0 else "B") if x > 0 else ("D" if y > 0 else "A")
            owner["reuse_group"] = "Corner" + corner + ("Roof" if group.endswith("Roof") else "")
    result = extend(owners,rows)
    from tools.world_art import olthoi_floor_growth
    olthoi_floor_growth.fit(result, rows)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("survey", type=Path)
    parser.add_argument("--ramp", action="append", default=[])
    parser.add_argument("--output", type=Path, default=REPO/"out/olthoi-room-3398/fit.json")
    args = parser.parse_args()
    # Native-derived output is deliberately restricted to the ignored local out tree.
    if not args.output.resolve().is_relative_to((REPO/"out").resolve()):
        raise ValueError("Native-derived preview output must stay in the local out directory")
    rows = json.loads(args.survey.read_text(encoding="ascii"))
    owners = generate(rows, args.ramp)
    args.output.parent.mkdir(parents=True, exist_ok=True)
    write_json_atomic(args.output,owners,encoding="ascii",allow_nan=False)


if __name__ == "__main__":
    main()
