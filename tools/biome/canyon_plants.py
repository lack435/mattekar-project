"""Low plant colonies on a world-space lattice shared by adjacent blocks."""
import math
import random


def place(word, paint, banks):
    bx, by = divmod(word, 256)
    left, top = bx * 192, (by + 1) * 192
    height, width = paint.shape[:2]
    result = {kind: [] for kind in ('gold', 'olive', 'sage', 'rust', 'rosette', 'wood', 'lichen')}
    # Include neighbouring colony centres. Only the destination block owns a
    # sprig, even if its parent colony originated across the chunk boundary.
    for j in range((top-192-25)//13, (top+25)//13+1):
        for i in range((left-25)//13, (left+192+25)//13+1):
            rng = random.Random(217 ^ i*92821 ^ j*68917)
            cx, cy = i*13+rng.uniform(-6,6), j*13+rng.uniform(-6,6)
            ribbon = .5+.24*math.sin(cx*.028+cy*.017)+.26*math.cos(cy*.039-cx*.014)
            if rng.random() > .13+.64*ribbon**1.6:
                continue
            dominant = rng.choices(('gold','olive','sage','rust'),(.7,.8,.58,.31))[0]
            direction = rng.uniform(0,math.tau)
            c,s = math.cos(direction), math.sin(direction)
            spread = rng.uniform(2.3,5.5)
            def add(kind, a, b, scale, yaw):
                x,y = cx+c*a-s*b-left, top-(cy+s*a+c*b)
                row = [round(x,3),round(y,3),round(scale,3),round(yaw,2),rng.randrange(3)]
                if not (0<=row[0]<192 and 0<=row[1]<192):
                    return
                col, r = int(row[0]*width/192),int(row[1]*height/192)
                nx,ny = 2*banks[r,col,:2]-1
                if nx*nx+ny*ny<.45 and paint[r,col,1]<.71:
                    result[kind].append(row)
            for _ in range(rng.randint(4,12)):
                kind = dominant if rng.random()<.73 else rng.choice(('sage','rust','olive','gold'))
                add(kind,rng.gauss(0,spread),rng.gauss(0,spread*.47),rng.uniform(.52,1.1),rng.uniform(0,360))
            for kind, chance in [('rosette',.48),('wood',.17),('lichen',.55)]:
                if rng.random()<chance:
                    add(kind,rng.gauss(0,1.4),rng.gauss(0,.85),rng.uniform(.52,1.05),rng.uniform(0,360))
    return result
