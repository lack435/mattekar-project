"""Thin redundant wall plates using their fitted, projected footprints."""

import math


def cross(a,b,p):
    return (b[0]-a[0])*(p[1]-a[1])-(b[1]-a[1])*(p[0]-a[0])


def hull(points):
    points=sorted(set(points))
    halves=[]
    for sequence in (points,reversed(points)):
        half=[]
        for point in sequence:
            while len(half)>1 and cross(half[-2],half[-1],point)<=0:
                half.pop()
            half.append(point)
        halves.append(half[:-1])
    return halves[0]+halves[1]


def area(poly):
    return abs(sum(a[0]*b[1]-b[0]*a[1] for a,b in zip(poly,poly[1:]+poly[:1])))*.5


def intersection(subject,clip):
    for a,b in zip(clip,clip[1:]+clip[:1]):
        output=[]
        if not subject:
            return []
        previous=subject[-1]
        before=cross(a,b,previous)
        for point in subject:
            after=cross(a,b,point)
            if (before>=0)!=(after>=0):
                t=before/(before-after)
                output.append(tuple(previous[i]+t*(point[i]-previous[i]) for i in range(2)))
            if after>=0:
                output.append(point)
            previous,before=point,after
        subject=output
    return subject


STUDY_ORIGIN_CM = (3560000, -4630000)


def refine(samples, origin=STUDY_ORIGIN_CM):
    """Thin overlapping plates by fitted footprint. ``origin`` is an absolute AC position near
    the samples (the study origin, or a landblock's corner for the world kit) that keeps the
    area subtraction numerically stable; it does not change which plates survive."""
    from tools.biome.volcanic_wall_v1 import mesh_vertices,rotate
    footprints=[]
    for ordinal,row in enumerate(samples):
        pitch,roll,yaw=map(math.radians,(row['pitch'],row['roll'],row['yaw']))
        center=(row['position'][0]-origin[0],row['position'][1]-origin[1])
        points=[]
        for vertex in mesh_vertices(row['asset']):
            delta=rotate(tuple(v*s for v,s in zip(vertex,row['scale'])),pitch,roll,yaw)
            points.append((center[0]+delta[0],center[1]+delta[1]))
        poly=hull(points)
        bounds=tuple(fn(p[axis] for p in poly) for fn in (min,max) for axis in (0,1))
        # Deterministic priority varies which of the existing silhouettes leads.
        salt=(round(row['position'][0])*73856093 ^ round(row['position'][1])*19349663)&65535
        score=math.sqrt(area(poly))*(.75+.5*salt/65535)
        if row['asset']=='shelf':
            score*=.85
        footprints.append((score,ordinal,poly,bounds,area(poly)))
    kept=[]
    for candidate in sorted(footprints,key=lambda item:(-item[0],item[1])):
        _,index,poly,bounds,size=candidate
        overlaps=[]
        for _,other,other_poly,other_bounds,other_size in kept:
            if (bounds[2]<=other_bounds[0] or other_bounds[2]<=bounds[0] or
                    bounds[3]<=other_bounds[1] or other_bounds[3]<=bounds[1]):
                continue
            overlap=area(intersection(poly,other_poly))/min(size,other_size)
            limit=.38 if samples[index]['asset']==samples[other]['asset'] else .62
            if overlap>limit:
                break
            overlaps.append(overlap)
        else:
            # Several modest overlaps can still bury a piece under a pile of seams.
            if sum(overlaps)<=.8:
                kept.append(candidate)
    indices={row[1] for row in kept}
    return [row for index,row in enumerate(samples) if index in indices]
