"""Placement metadata for 0348 cottage rooms and shared structural timbers."""
import json
import struct
from pathlib import Path


def read_bindings(content):
    content = Path(content)
    shapes = json.loads((content/'envcell_shapes.json').read_text())['shapes']
    result = {}
    count = 0

    def add(position, row):
        key = tuple(round(v/10) for v in position)
        result.setdefault(key, []).append(dict(position=position, **row))

    with (content/'landblock_envcells.bin').open('rb') as source:
        def read(fmt):
            size = struct.calcsize(fmt)
            raw = source.read(size)
            if len(raw) != size:
                raise ValueError('Truncated envcell placements')
            return struct.unpack(fmt, raw)
        magic, version, n = read('<4sII')
        if magic != b'ACEC' or version != 5:
            raise ValueError('Expected ACEC v5')
        entries = [read('<HIQB') for _ in range(n)]
        for block, cells, offset, _ in entries:
            source.seek(offset)
            base = ((block >> 8)*19200, -(block & 255)*19200)
            for _ in range(cells):
                cell, shape = read('<HI')
                frame = read('<7f')
                ns, nv, outside = read('<HHB')
                accepted = outside and 0x03480000 <= shape <= 0x03480004
                statics = [read('<II8f') for _ in range(ns)]
                source.seek(nv*2, 1)
                k, = read('<H')
                surfaces = read('<'+'I'*k)
                if accepted:
                    count += 1
                    slots = shapes[f'0x{shape:08X}']
                    position = (base[0]+frame[0]*100,base[1]-frame[1]*100,frame[2]*100)
                    add(position,dict(shape=shape,slots={s:surfaces[i] for s,i in slots.items()}))
                for static in statics:
                    if static[1] not in (0x01000BC6,0x01000BC7):
                        continue
                    p=(base[0]+static[2]*100,base[1]-static[3]*100,static[4]*100)
                    add(p,dict(model=static[1]))
    return result,count
