"""Bake independent, cell-owned dressing over already packed gallery surfaces."""
import hashlib
import json
import runpy
import struct
import zlib

from tools.world_art import olthoi_entrance_fit as entrance, olthoi_gallery_dressing as dressing
from tools.world_art import olthoi_general_gallery as gallery, olthoi_room_kit as kit
from tools.world_art import olthoi_spine_fit as spine, survey_olthoi_room as survey


def first_level(piece, body):
    offset = piece["offset"]
    raw = zlib.decompress(body[offset:offset+piece["size"]])
    count,indices = struct.unpack_from("<II",raw)
    return dict(vertices=[row[:3] for row in struct.iter_unpack("<9f",memoryview(raw)[8:8+36*count])],
                triangles=struct.unpack_from(f"<{indices}I",raw,8+36*count))


def bind(template, rows, room, data, cells, records):
    for index,spec in template:
        c=int(rows[index]["cell"],0)
        record=len(records)
        records.append(dict(spec,route_hosts=[host & 65535 for host in room]))
        if str(c) in cells:
            cells[str(c)].setdefault("routes",[]).append(record)
        else:
            cells[str(c)]=dict(data[0][c>>16][c],surfaces=data[1][c][1],record=record,
                               neighbors=sorted(o & 65535 for _,o in data[4][c]))


def add_routes(data, cells, records, body, groups, encode, lod_plan, *, rooms=None):
    rooms = gallery.chambers(data) if rooms is None else rooms
    meshes = {}
    source = entrance.SOURCE / "geometry.mesh.json"
    donor = None
    form = None
    stats = {}
    templates={}
    for room in rooms:
        if not all(str(c) in cells and records[cells[str(c)]["record"]].get("gallery_fallback") for c in room):
            continue
        near = set(room) | {o for c in room for _,o in data[4].get(c,()) if o in data[0][c>>16]}
        rows = survey.measured_rows(data,set(room),near)
        rows.sort(key=lambda r:(r["position"],r["shape"],r["rotation"],r["cell"]))
        labels={row["cell"]:i for i,row in enumerate(rows)}
        # Equal placed surfaces and openings give the same support and dressing.
        # Rebind their streaming owners in this room's own landblock.
        key=tuple((r["shape"],tuple(r["surfaces"]),tuple(r["position"]),tuple(r["rotation"]),
                   cells[str(int(r["cell"],0))]["record"] if r["room"] else None,
                   tuple((p["polygon"],labels.get(p["other"])) for p in r["portals"])) for r in rows)
        if key in templates:
            template,details=templates[key]
            bind(template,rows,room,data,cells,records)
            stats[room[0]]=details
            print("GALLERY_ROUTES",hex(room[0]),details,flush=True)
            continue
        matches = entrance.entrances(rows)
        if form is None:
            form = runpy.run_path(str(spine.SOURCE/"section.py"))
            network = json.loads((spine.SOURCE/"network.json").read_bytes())
        if matches and donor is None:
            payload=json.loads((entrance.SOURCE/"payload.json").read_bytes())
            raw=source.read_bytes()
            if hashlib.sha256(raw).hexdigest()!=payload["files"][source.name]:
                raise ValueError("Gallery entrance donor does not match its payload")
            original=json.loads(raw)
            jambs=[entrance.risers(level) for level in original["floor_spines_MouthB"]]
            canopy=original["floor_spines_CeilingB"]
            vertices=[p for level in canopy for p in level["vertices"]]
            corners=[(x,y,z) for x in (min(p[0] for p in vertices),max(p[0] for p in vertices))
                     for y in (min(p[1] for p in vertices),max(p[1] for p in vertices))
                     for z in (min(p[2] for p in vertices),max(p[2] for p in vertices))]
            donor=(jambs,canopy,dict(jambs=lod_plan(jambs),throat=lod_plan(canopy)),corners)
        if matches:
            matches=[m for m in matches if entrance.canopy_fits(m,donor[3])]
        surfaces=[]
        for cell in room:
            for piece in records[cells[str(cell)]["record"]]["pieces"]:
                if piece["name"] in ("wall","floor","crown"):
                    surfaces.append((piece["name"],first_level(piece,body),f"0x{cell:08X}"))
        owners,details = dressing.dress(rows,surfaces,matches,form,network)
        if matches:
            entrance.fit_ports(owners,matches,donor[0],donor[1])
        mesh_names=[]
        template=[]
        for label,owner in owners.items():
            if not owner.get("spines"):
                continue
            pieces=kit.saved_pieces(owner,groups)
            for name,levels in owner["spines"].items():
                raw=encode(levels)
                digest=hashlib.sha256(raw).digest()
                if digest not in meshes:
                    packed=zlib.compress(raw)
                    meshes[digest]=dict(offset=len(body),size=len(packed),raw_size=len(raw))
                    body.extend(packed)
                swaps=(donor[2][name] if name in ("jambs","throat") else owner["spine_lods"][name]["swaps_cm"])
                material=kit.WIDE+"M_canopy_spine" if name in ("crown","rise","throat") else kit.ROOT+"OlthoiTunnel/M_floor"
                pieces.append(dict(meshes[digest],name="spine_"+name,material=material,swaps_cm=swaps,structure=False))
                mesh_names.append(name)
            template.append((labels[label],dict(pieces=pieces,lights=kit.lights(owner,groups),whole_room=False,replace_source=False)))
        details.update(mouths=len(matches),pieces=len(mesh_names),tendrils=mesh_names.count("tendrils"))
        templates[key]=template,details
        bind(template,rows,room,data,cells,records)
        stats[room[0]]=details
        print("GALLERY_ROUTES",hex(room[0]),details,flush=True)
    return stats
