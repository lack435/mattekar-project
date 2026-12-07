"""Reference fitter for the wide Olthoi rooms: the parity oracle of the run-time C++ generator.

The game generates these rooms at run time (AcOlthoiWideRoomGenerator, ADR 0055); this
developer-only tool writes the same fit as an ACOF file for ac.OlthoiWideRoomParity to compare
against. Its output never ships and no install step runs it.

ACOF v1: 16-byte <4sIQ header (magic, version, JSON bytes), UTF-8 index,
then independently zlib-compressed four-LOD mesh records. Each level contains
<II vertex/index counts, nine float32 values per vertex (position, UV, RGBA),
and uint32 clockwise indices. Offsets are relative to the binary body.
"""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import tempfile
import zlib

from tools.world_art import audition_olthoi_room as fitter,olthoi_room_kit as kit
from tools.world_art import olthoi_wide_room_profile as profile,survey_olthoi_room as survey
from tools.world_art import olthoi_single_mouth_gallery as gallery
from tools.world_art import olthoi_offset_gallery as offset
from tools.world_art import olthoi_gallery_floors, olthoi_general_gallery, olthoi_spine_fit as spine
from tools.world_art import olthoi_bridge_hall, olthoi_gallery_route_cache
from ue.Tools import dungeon_lod_budget as budget

REPO=Path(__file__).resolve().parents[2]
PROFILE=Path(__file__).with_name('olthoi_wide_room_profile.json')
HEADER=struct.Struct('<4sIQ')


def encode_levels(levels):
    if len(levels)!=4:raise ValueError('Wide-room meshes require four levels')
    output=bytearray()
    for mesh in levels:
        count=len(mesh['vertices'])
        indices=mesh['triangles']
        if not count or not indices or len(indices)%3 or any(i<0 or i>=count for i in indices):
            raise ValueError('Invalid wide-room indices')
        if len(mesh['uvs'])!=count or len(mesh['colors'])!=count:
            raise ValueError('Unmatched wide-room vertex channels')
        values=[v for p,uv,colour in zip(mesh['vertices'],mesh['uvs'],mesh['colors']) for v in (*p,*uv,*colour)]
        if len(values)!=count*9 or not all(math.isfinite(v) for v in values):
            raise ValueError('Invalid wide-room vertex data')
        output.extend(struct.pack('<II',count,len(indices)))
        output.extend(struct.pack('<'+str(len(values))+'f',*values))
        output.extend(struct.pack('<'+str(len(indices))+'I',*indices))
    return bytes(output)


def lod_plan(levels):
    triangles=[[[mesh['vertices'][i] for i in mesh['triangles'][at:at+3]]
                for at in range(0,len(mesh['triangles']),3)] for mesh in levels]
    moves=[budget.surface_move(a,b) for a,b in zip(triangles,triangles[1:])]
    return budget.swap_distances(moves)


def pack_record(record,groups,body):
    result=dict(pieces=kit.saved_pieces(record,groups),lights=kit.lights(record,groups),
                replace_source=bool(record.get('reuse_group')),whole_room=bool(record['groups']))
    fallback = record.get('gallery_fallback', False)
    if fallback:
        result.update(gallery_fallback=True, whole_room=False)
    generated=record['groups']|{'spine_'+name:levels for name,levels in record.get('spines',{}).items()}
    if 'floor_fillet' in record:
        generated['floor_fillet'] = record['floor_fillet']
    growth = record.get('growth', {})
    for name,levels in (generated | growth).items():
        if name=='wall' and record.get('reuse_group'):continue
        if not fallback:
            print('WIDE_ROOM_MESH',name,len(levels[0]['triangles'])//3,flush=True)
        raw=encode_levels(levels)
        compressed=zlib.compress(raw)
        plan=record.get('spine_lods',{}).get(name.removeprefix('spine_'))
        if fallback:
            # All LODs cover the same clipped planes. Their maximum normal
            # separation is bounded by the fitter's full relief envelope.
            envelope = {'floor':12., 'wall':10.5, 'crown':30.}[name]
            swaps = budget.swap_distances([envelope]*3)
        else:
            swaps=plan['swaps_cm'] if plan else lod_plan(levels)
        material='mucus' if name=='spine_ramp_mucus' else 'chitin' if name.startswith('spine_ramp_') else None
        material=kit.WIDE+'M_'+material if material else kit.ROOT+'OlthoiTunnel/M_floor' if name.startswith('spine_') else kit.WIDE+'M_'+name
        result['pieces'].append(dict(name=name,material=material,offset=len(body),size=len(compressed),
                                     raw_size=len(raw),swaps_cm=swaps,structure=not name.startswith('spine_')))
        if name == 'wall':
            result['pieces'][-1].update(record.get('wall_binding', {}))
        if name == 'floor_fillet':
            result['pieces'][-1].update(material=kit.WIDE+'M_floor', structure=False)
        if record.get('sanctuary_canopy') and name in ('spine_crown','spine_throat','spine_jambs'):
            result['pieces'][-1]['material'] = kit.WIDE+'M_canopy_spine'
            if name == 'spine_jambs':
                result['pieces'][-1]['parameters'] = dict(JambRise=1.)
        if name in growth:
            finish = {'growth_chitin':'chitin','growth_film':'floor_film','growth_light':'floor_light'}[name]
            result['pieces'][-1].update(material=kit.WIDE+'M_'+finish, structure=False, no_shadow=name!='growth_chitin')
        body.extend(compressed)
    return result


def generation_key(rows):
    # Local deduplication includes native patch outlines and the mapping phase.
    # It does not become an authored selector or a shipped geometry fingerprint.
    labels={r['cell']:str(i) for i,r in enumerate(sorted(rows,key=lambda r:r['cell']))}
    data=[]
    for row in sorted(rows,key=lambda r:r['cell']):
        data.append(dict(row,cell=labels[row['cell']],portals=[dict(p,other=labels.get(p['other'],'outside')) for p in row['portals']]))
    return hashlib.sha256(json.dumps(data,sort_keys=True).encode('ascii')).digest()


def build(assets,output,*,data=None,accepted=None,generate=fitter.generate):
    data=survey.load(assets) if data is None else data
    layouts = json.loads(PROFILE.read_text(encoding='ascii'))
    named_layouts = dict(zip(layouts['variants'], profile.layouts(layouts), strict=True))
    if accepted is None:
        accepted=list(named_layouts.values())
    gallery_specification=json.loads(gallery.PROFILE.read_text(encoding='ascii'))
    bank_layouts = [json.loads(offset.PROFILE.read_bytes()), offset.dressed_gallery(offset.STEPPED_PROFILE)]
    descending_layout = offset.dressed_gallery(offset.DESCENDING_PROFILE)
    groups=kit.manifest()
    cells,records,body={},[],bytearray()
    generated={}
    for seed,(shape,surfaces) in data[1].items():
        patches=data[3].get(shape,[])
        closed_bank=gallery.candidate(patches,surfaces)
        offset_bank=offset.candidate(patches,surfaces)
        if not (closed_bank or offset_bank or profile.candidate(patches,surfaces)):continue
        try:
            rows=survey.survey_data(data,seed)
            gallery_groups = gallery.select(rows,seed,gallery_specification) if closed_bank else {}
            if not gallery_groups:
                if closed_bank or offset_bank:
                    frame, bank_layout = offset.match(rows, seed, [descending_layout] if closed_bank else bank_layouts)
                    if bank_layout is None:continue
                else:
                    layout = profile.describe(rows)
                    if layout not in accepted:continue
        except (ValueError,KeyError):
            continue
        key=generation_key(rows)
        if key not in generated:
            if gallery_groups:
                fitted=gallery.generate(rows,gallery_groups)
            elif closed_bank or offset_bank:
                fitted=offset.generate(rows,frame,bank_layout)
            else:
                from tools.world_art import olthoi_ramp_spine_fit as ramp
                context=ramp.context(rows)
                if not context:continue
                fitted=generate(rows,(context[0]['cell'],))
                kit.fit_wall_spans(fitted, rows)
                if layout == named_layouts["ramp_away_short_y_outlet"]:
                    olthoi_gallery_floors.bank(fitted, spine.room_frame(rows))
            generated[key]={cell:len(records)+i for i,cell in enumerate(fitted)}
            for record in fitted.values():records.append(pack_record(record,groups,body))
            generated[key]=[generated[key].get(r['cell']) for r in sorted(rows,key=lambda r:r['cell'])]
        for row,record in zip(sorted(rows,key=lambda r:r['cell']),generated[key]):
            if record is None:continue
            cells[str(int(row['cell'],0))]=dict(record=record,shape=row['shape'],surfaces=[int(s,0) for s in row['surfaces']],
                position=row['position'],rotation=row['rotation'],neighbors=sorted(int(p['other'],0)&65535 for p in row['portals']))
        print('WIDE_ROOM_MATCH',f'{seed:08X}',len(rows),flush=True)
    olthoi_bridge_hall.add_rooms(data, cells, records, body, groups)
    olthoi_general_gallery.add_rooms(data, cells, records, body, groups, pack_record)
    olthoi_gallery_route_cache.add_routes(data, cells, records, body, groups, encode_levels, lod_plan)
    write_cache(output, cells, records, body)
    return dict(cells=len(cells),records=len(records))


def write_cache(output, cells, records, body):
    index=json.dumps(dict(cells=cells,records=records),separators=(',',':'),allow_nan=False).encode('utf-8')
    output=Path(output)
    output.parent.mkdir(parents=True,exist_ok=True)
    handle,temporary=tempfile.mkstemp(prefix=output.name+'.',suffix='.tmp',dir=output.parent)
    try:
        with os.fdopen(handle,'wb') as stream:
            stream.write(HEADER.pack(b'ACOF',1,len(index)))
            stream.write(index)
            stream.write(body)
        os.replace(temporary,output)
    finally:
        if os.path.exists(temporary):os.unlink(temporary)
    print('WIDE_ROOM_CACHE',len(cells),'cells',len(records),'shared owner records',output.stat().st_size,'bytes',flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--assets',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    destination=args.output.resolve()
    if destination.is_relative_to(REPO) and not destination.is_relative_to(REPO/'out'):
        raise ValueError('Native fit output must stay in local ignored content (out/)')
    build(args.assets,args.output)


if __name__=='__main__':main()
