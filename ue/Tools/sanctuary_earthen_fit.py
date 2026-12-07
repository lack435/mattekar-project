"""Authored scalar room fit, in building centimetres; no install inputs.

The independent grids/profiles come from the public art payload. These simple
envelopes keep openings and per-cell ownership explicit. UVs below are a new
whole-wall mural projection; neither native triangles nor native UVs are read.
"""
import unreal


def frame(normal, distance, low, high, role=0):
    normal = unreal.Vector(*normal)
    up = unreal.Vector(0, 0, 1) if abs(normal.z) < .25 else unreal.Vector(0, 1, 0)
    right = unreal.MathLibrary.cross_vector_vector(up, normal)
    up = unreal.MathLibrary.cross_vector_vector(normal, right)
    return dict(normal=normal, right=right, up=up, distance=distance,
                low=list(low), high=list(high), uv_origin=low,
                uv_first=((390-low[0])/760, (-80-low[1])/440) if role == 1 else (0, 0),
                slopes=[(-1/760, 0), (0, -1/440)] if role == 1 else [(0, 0), (0, 0)])


def rooms():
    left = {0: [frame((1,0,0), -390, (-980,-520), (-510,-80)),
                frame((0,0,-1), 80, (190,-980), (390,-510))],
            1: [frame((0,1,0), -980, (190,-520), (390,-80), 1)],
            2: [frame((0,0,1), -520, (-390,-980), (-190,-510))]}
    middle = {0: [frame((0,-1,0), 510, (90,-520), (170,-80)),
                  frame((0,-1,0), 510, (-190,-520), (-110,-80)),
                  frame((0,0,-1), 80, (-170,-980), (190,-510))],
              1: [frame((0,1,0), -980, (-170,-520), (190,-80), 1)],
              2: [frame((0,0,1), -520, (-190,-980), (170,-510))]}
    right = {0: [frame((-1,0,0), -370, (510,-520), (980,-80)),
                 frame((0,0,-1), 80, (-370,-980), (-170,-510))],
             1: [frame((0,1,0), -980, (-370,-520), (-170,-80), 1)],
             2: [frame((0,0,1), -520, (170,-980), (370,-510))]}
    east = {0: [frame((1,0,0), 170, (-510,-600), (170,-80)),
                frame((0,-1,0), -170, (170,-600), (370,-80)),
                frame((0,0,-1), 80, (-370,-510), (-170,170)),
                frame((-1,0,0), -370, (-170,-600), (510,-80)),
                frame((0,1,0), -510, (-370,-600), (-170,-520))], 1: [], 2: []}
    west = {0: [frame((-1,0,0), 190, (-170,-600), (510,-80)),
                frame((0,-1,0), -170, (-390,-600), (-190,-80)),
                frame((0,0,-1), 80, (190,-510), (390,170)),
                frame((0,1,0), -510, (190,-600), (390,-520)),
                frame((1,0,0), -390, (-510,-600), (170,-80))], 1: [], 2: []}
    return [('03E2000E', left), ('03E20006', east), ('03E20007', west),
            ('03E2000C', middle), ('03E2000D', right)]
