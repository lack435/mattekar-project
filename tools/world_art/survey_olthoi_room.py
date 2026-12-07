"""Measure one wide connected hive room from the player's existing exports.

All native-derived output stays local under ignored out/. Narrow tunnel portals
stop room discovery. One-hop neighbors retain transitions; a sloping ramp also
retains its cap and lower outlet for the bounded connection fit.
"""
import argparse
from pathlib import Path

from tools.lighting.prefab_light_inventory import read_envcells
from tools.world_art import envcell_profile as profile
from tools.world_art.olthoi_patch_fit import FINISHES
from ue.Tools.manifest_io import write_json_atomic


def load(assets):
    """Read the install once when discovering multiple room occurrences.

    Cells are grouped by landblock: a room never leaves its own, and a survey per seed
    would otherwise rescan every cell in the world (#4303).
    """
    cells = {}
    for w,i,shape,position,rotation,_,statics in read_envcells(assets/"landblock_envcells.bin"):
        row = dict(shape=shape,position=position,rotation=rotation)
        if any(model == 0x02000222 for model,_,_ in statics):
            row["timber_bridge"] = True
        cells.setdefault(w,{})[(w<<16)|i] = row
    bindings = profile.read_cells((assets/"landblock_envcells.bin").read_bytes())
    boxes, patches, adjacency = profile.read_portals((assets/"landblock_envcell_portals.bin").read_bytes(),include_neighbors=True)
    return cells,bindings,boxes,patches,adjacency


def survey_data(data, seed):
    landblocks,bindings,boxes,patches,adjacency = data
    cells = landblocks.get(seed >> 16, {})
    def is_hive(cell):
        shape,surfaces = bindings[cell]
        return bool(patches[shape]) and all(surfaces[p[0]] in FINISHES for p in patches[shape])
    if seed not in cells or not is_hive(seed):
        raise ValueError("Choose a cell whose actual patches use the hive finishes")
    room = {seed}
    queue = list(room)
    for cell in queue:
        for polygon,other in adjacency.get(cell,[]):
            box = boxes[cells[cell]["shape"]].get(polygon)
            if not box or other not in cells or other in room or not is_hive(other):
                continue
            low,high = box
            if max(high[i]-low[i] for i in range(2)) < 9.5:
                continue
            room.add(other)
            queue.append(other)
            if len(room) > 100:
                raise ValueError("Wide portal discovery crossed too many cells; scope the room manually")
    near = room | {o for c in room for _,o in adjacency.get(c,[]) if o in cells}
    # A floor aperture's ramp owns neither its rear cap nor the lower outlet.
    # Keep those immediate neighbors for fitting, without exploring the tunnel.
    ramps = [c for c in near-room if any(bindings[c][1][p[0]]==0x08000112 and .7<p[1][2]<.95
                                        for p in patches[cells[c]["shape"]])]
    near |= {o for c in ramps for _,o in adjacency.get(c,[]) if o in cells}
    return measured_rows(data, room, near)


def measured_rows(data, room, near):
    landblocks,bindings,boxes,patches,adjacency = data
    result = []
    for cell in sorted(near):
        cells = landblocks[cell >> 16]
        shape,surfaces = bindings[cell]
        polygons = [p for p,_ in adjacency.get(cell,[])]
        low,high,faces,openings = profile.profile(patches[shape],surfaces,boxes[shape],polygons)
        result.append(dict(cell=f"0x{cell:08X}",room=cell in room,**cells[cell],
                           surfaces=[f"0x{s:08X}" for s in surfaces],bounds=[low,high],faces=faces,
                           portals=[dict(polygon=p,other=f"0x{o:08X}",bounds=boxes[shape].get(p)) for p,o in adjacency.get(cell,[])],
                           patches=patches[shape]))
    return result


def survey(assets, seed):
    return survey_data(load(assets),seed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("seed",type=lambda s:int(s,0))
    parser.add_argument("--assets",type=Path,default=profile.DEFAULT_ASSETS)
    parser.add_argument("--output",type=Path,default=profile.REPO/"out/olthoi-room-3398/room-survey.json")
    args = parser.parse_args()
    if not args.output.resolve().is_relative_to((profile.REPO/"out").resolve()):
        raise ValueError("Native measurements must stay in the local out directory")
    rows = survey(args.assets,args.seed)
    write_json_atomic(args.output,rows,indent=2,encoding="ascii",allow_nan=False)
    print("OLTHOI_ROOM_SURVEY",sum(r["room"] for r in rows),"room cells;",len(rows),"with neighbors")


if __name__ == "__main__":
    main()
