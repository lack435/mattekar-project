"""Prefab-relative fitting of original tavern roof, foundation and deck trim.

Coordinates are centimetres in the approved comparison frame, relative to the
source placement origin. The importer rotates this frame into model space.
"""
import math
import runpy

PERIMETER = [(-1050,-500),(-950,-500),(-950,-750),(-580,-1125),(75,-1125),
             (450,-750),(450,-500),(1050,-500),(1050,500),(1050,800),
             (750,1100),(450,1100),(-550,1100),(-550,500),(-1050,500)]


def empty():
    return dict(vertices=[], triangles=[], colors=[], uvs=[])


def append(batch, data, positions=None, reverse=False):
    offset = len(batch['vertices'])
    batch['vertices'].extend(data['vertices'] if positions is None else positions)
    indices = data['triangles']
    if reverse:
        indices = [v for i in range(0,len(indices),3)
                   for v in (indices[i],indices[i+2],indices[i+1])]
    batch['triangles'].extend(i+offset for i in indices)
    batch['colors'].extend(data['colors'])
    batch['uvs'].extend(data['uvs'])


def roof(source):
    build = runpy.run_path(str(source/'roof/shingles_runtime.py'))['build']
    length = math.hypot(500,650)
    zones = []
    for sign in (-1,1):
        for boundary in ([(-1150,0),(-550,0),(-50,length),(-1150,length)],
                         [(450,0),(1150,0),(1150,length),(-50,length)]):
            zones.append((boundary,(0,sign*500,350),(1,0,0),(0,-sign*500/length,650/length),'main'))
    for side in (-1,1):
        for boundary in ([(-500,0),(-600,length),(0,length)],
                         [(500,0),(1200,0),(1200,length),(0,length)]):
            zones.append((boundary,(-50+side*500,0,350),(0,1,0),(-side*500/length,0,650/length),'cross'))
    for sign in (-1,1):
        zones.append(([(-1150,0),(1150,0),(1150,24),(-1150,24)],(0,0,1005),(1,0,0),(0,sign*500/length,-650/length),'main_cap'))
        zones.append(([(-600,0),(1200,0),(1200,24),(-600,24)],(-50,0,1006),(0,1,0),(sign*500/length,0,-650/length),'cross_cap'))
    result = empty()
    for zone,(boundary,origin,u,v,kind) in enumerate(zones):
        data = build(boundary,seed=19+zone)
        normal = (u[1]*v[2]-u[2]*v[1],u[2]*v[0]-u[0]*v[2],u[0]*v[1]-u[1]*v[0])
        if normal[2]<0:
            normal = tuple(-q for q in normal)
        positions = []
        for a,b,h in data['vertices']:
            p = [origin[i]+u[i]*a+v[i]*b+normal[i]*(h+1.5) for i in range(3)]
            if kind.startswith('main'):
                p[2] += max(0,(abs(p[0])-1050)/100)*(25 if kind.endswith('cap') else 20+5*b/length)
            else:
                p[2] += max(0,(p[1]-1100)/100)*(25 if kind.endswith('cap') else 20+5*b/length)
                if p[1]<-500:
                    p[2] += (-p[1]-500)*.25
                if kind=='cross':
                    p[2] += 20*(1-b/length)*max(0,min(1,(-a-460)/40))
            p[0] += 50  # Roof envelope origin is 50 cm east of the placement origin.
            positions.append(p)
        append(result,data,positions,u[0]*v[1]-u[1]*v[0]<0)
    return result


def direction(a,b):
    length = math.dist(a,b)
    return ((b[0]-a[0])/length,(b[1]-a[1])/length)


def fascia(source):
    """Accepted upper-wall band; balcony recess retains its existing deck rim."""
    build = runpy.run_path(str(source/'eave/fascia.py'))['build']
    edge = [(450,-500),(1050,-500),(1050,500),(450,500),(450,1100),
            (-550,1100),(-550,500),(-1050,500),(-1050,-500),(-550,-500)]
    result = empty()
    for i, (a,b) in enumerate(zip(edge,edge[1:])):
        u = direction(a,b)
        sm = miter(direction(edge[i-1],a),u) if i else 0
        em = -miter(u,direction(b,edge[i+2])) if i+2 < len(edge) else 0
        data = build(math.dist(a,b),start_miter=sm,end_miter=em)
        positions = [(50+a[0]+u[0]*x-u[1]*y, a[1]+u[1]*x+u[0]*y, 337+z)
                     for x,y,z in data['vertices']]
        append(result,data,positions)
    return result


def miter(u,v):
    return (u[0]*v[1]-u[1]*v[0])/(1+u[0]*v[0]+u[1]*v[1])


def corners(source):
    """Accepted masonry corners; the timber-bay junction remains unwrapped."""
    build = runpy.run_path(str(source/'eave/exterior_corner.py'))['build']
    result = {'stone': empty(), 'mortar': empty()}
    for i, (x,y,sx,sy) in enumerate(((-1000,-500,-1,-1),(-1000,500,-1,1),
                                     (1100,-500,1,-1),(-500,1100,-1,1))):
        for role,data in build(70,70,254,seed=751+i,study=source/'study').items():
            points = [(x+sx*(10-a),y+sy*(10-b),70+c) for a,b,c in data['vertices']]
            append(result[role],data,points,reverse=sx*sy<0)
    return result


def foundation(source):
    build = runpy.run_path(str(source/'study/foundation.py'))['build']
    result = empty()
    distance = 0
    for i,a in enumerate(PERIMETER):
        b = PERIMETER[(i+1)%len(PERIMETER)]
        u = direction(a,b)
        length = math.dist(a,b)
        sm = -miter(direction(PERIMETER[i-1],a),u)
        em = -miter(u,direction(b,PERIMETER[(i+2)%len(PERIMETER)]))
        spans = [(0,length,sm,em)]
        if a[0]==b[0] and abs(a[0])==1050 and min(a[1],b[1])<-95 and max(a[1],b[1])>95:
            # The 190 cm opening has 12 cm timber posts on each side.
            # Stop the stone 1 cm outside those posts, rather than running its
            # face through the timber at the doorway edge.
            door = sorted((y-a[1])/u[1] for y in (-108,108))
            spans = [(0,door[0],sm,0),(door[1],length,0,em)]
        for start,end,m0,m1 in spans:
            data = build(end-start,seed=100+i*13+int(start),start_miter=m0,end_miter=m1,uv_start=distance+start)
            positions = [(50+a[0]+u[0]*(start+x)-u[1]*y,
                          a[1]+u[1]*(start+x)+u[0]*y,z) for x,y,z in data['vertices']]
            append(result,data,positions)
        distance += length
    return result


def balcony(source):
    build = runpy.run_path(str(source/'study/balcony_rim_runtime.py'))['build']
    points = PERIMETER[1:7]
    result = []
    for i,(a,b) in enumerate(zip(points,points[1:])):
        u = direction(a,b)
        sm = miter(direction(points[i-1],a),u) if i else 0
        em = miter(u,direction(b,points[i+2])) if i+2<len(points) else 0
        data = build(math.dist(a,b),start_miter=sm,end_miter=em,joint=i==2)
        # Preserve each span's local normal frame for the analytic iron domes.
        result.append((data,(a[0]+50,a[1],350),math.degrees(math.atan2(u[1],u[0]))))
    return result
