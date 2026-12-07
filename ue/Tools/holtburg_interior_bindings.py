"""Read Holtburg's explicit interior surface assignments from exported placement data."""
import json
import struct

# Stair flights and square building posts verified in the reference interiors.
STRUCTURAL_SURFACES={
    0x020001B4:(0x080002D2,0x0800032A,0x08000753),
    0x02000278:(0x080002D2,0x0800032A,0x08000753,0x080007D8),
    0x0200020E:(0x080002D2,),
}


def read_bindings(binary_path,shape_path):
    with open(shape_path,encoding='utf-8') as source:
        shapes=json.load(source)['shapes']
    bindings={}
    cells=0
    with open(binary_path,'rb') as source:
        def read(fmt):
            size=struct.calcsize(fmt)
            raw=source.read(size)
            if len(raw)!=size: raise ValueError('Truncated envcell placement data')
            return struct.unpack(fmt,raw)
        magic,version,count=read('<4sII')
        if magic!=b'ACEC' or version!=5: raise ValueError('Expected ACEC v5')
        entries=[read('<HIQB') for _ in range(count)]
        block=next((e for e in entries if e[0]==0xA9B4),None)
        if block is None: raise ValueError('Holtburg is absent from placement data')
        _,count,offset,_=block
        source.seek(offset)
        for _ in range(count):
            cell,shape=read('<HI')
            frame=read('<7f')
            statics,visible,outside=read('<HHB')
            placements=[read('<II8f') for _ in range(statics)]
            source.seek(visible*2,1)
            surface_count,=read('<H')
            surfaces=read('<'+'I'*surface_count)
            if not outside: continue
            for placement in placements:
                model=placement[1]
                if model not in STRUCTURAL_SURFACES: continue
                key=tuple(round(v,1) for v in (3244800+placement[2]*100,
                    -3456000-placement[3]*100,placement[4]*100))
                row=bindings.setdefault(key,{})
                for surface in STRUCTURAL_SURFACES[model]:
                    row[f'surface_0x{surface:08X}']=surface
            slots=shapes.get(f'0x{shape:08X}')
            if slots is None: raise ValueError(f'Missing shape 0x{shape:08X}')
            location=(3244800+frame[0]*100,-3456000-frame[1]*100,frame[2]*100)
            key=tuple(round(v,1) for v in location)
            row=bindings.setdefault(key,{})
            for slot,index in slots.items():
                if index>=len(surfaces): raise ValueError(f'Invalid slot in cell {cell:04X}')
                surface=surfaces[index]
                if slot in row and row[slot]!=surface:
                    raise ValueError('Ambiguous colocated interior surface')
                row[slot]=surface
            cells+=1
    return bindings,cells
