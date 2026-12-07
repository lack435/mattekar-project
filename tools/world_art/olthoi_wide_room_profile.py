"""Match the accepted wide-room fit by measured geometry, finish and adjacency.

The profile contains analytic fit measurements only, like AcEnvCellProfile.
Native patch outlines and generated geometry remain in the install-local cache.
"""
from tools.world_art import olthoi_spine_fit as spine,olthoi_patch_fit as fit


def rounded(values, digits=3):
    return [round(float(v),digits) or 0. for v in values]


def ordered(rows):
    return sorted(rows,key=lambda r:(r['position'],r['room'],str(r['faces'])))


def layouts(specification):
    # A variant must match as a whole, including its lower outlet and portals.
    sections = specification['sections']
    return [ordered(specification['shared'] + [row for name in variant for row in sections[name]])
            for variant in specification['variants'].values()]


def describe(rows, frame=None):
    if frame is None:
        frame=spine.room_frame(rows)
    result=[]
    for row in rows:
        direction=fit.rotate((1,0,0),spine.rotation(row))
        facing=(fit.dot(direction,frame.x),fit.dot(direction,frame.y),direction[2])
        portals=[]
        for portal in row['portals']:
            other=next((r for r in rows if r['cell']==portal['other']),None)
            if other:
                portals.append([rounded(frame.local(spine.world_point(other,(0,0,0)))),
                                [rounded(p) for p in portal['bounds']] if portal['bounds'] else None])
        result.append(dict(room=row['room'],position=rounded(frame.local(spine.world_point(row,(0,0,0)))),
                           facing=rounded(facing,5),bounds=[rounded(p) for p in row['bounds']],
                           faces=sorted([[finish,rounded(normal,5),round(distance,3),round(area,3)]
                                         for finish,normal,distance,area in row['faces']]),
                           portals=sorted(portals,key=str)))
    return ordered(result)


def candidate(patches,surfaces):
    # A perforated horizontal hive floor is only a seed. The complete room,
    # its actual finishes and its reciprocal ramp/tunnel context must match.
    return len(patches)>1 and all(surfaces[p[0]]==fit.GROUND and p[1][2]>.999 for p in patches)
