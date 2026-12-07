"""Common-scale planting field shared by the layout and terrain material."""

import math


# AC-local centimetres. These are visual envelopes; terrain/scenery still admit plants.
POCKETS = ((7400, 16700, 3500, 3000), (12000, 16500, 3000, 3000),
           (9600, 3500, 5200, 4700), (14200, 6200, 3400, 3500),
           (10000, -600, 5400, 3100))

def envelope(x, y):
    return max(1-smooth(.65, 1.0, math.hypot((x-cx)/rx, (y-cy)/ry))
               for cx, cy, rx, ry in POCKETS)


def _hash(x, y):
    value = ((x & 0xffffffff)*374761393 + (y & 0xffffffff)*668265263) & 0xffffffff
    value = ((value ^ (value >> 13))*1274126177) & 0xffffffff
    return ((value ^ (value >> 16)) & 65535)/65535


def noise(x, y):
    ix, iy = math.floor(x), math.floor(y)
    fx, fy = x-ix, y-iy
    fx, fy = fx*fx*(3-2*fx), fy*fy*(3-2*fy)
    low = _hash(ix, iy)*(1-fx)+_hash(ix+1, iy)*fx
    high = _hash(ix, iy+1)*(1-fx)+_hash(ix+1, iy+1)*fx
    return low*(1-fy)+high*fy


def smooth(low, high, value):
    t = max(0.0, min(1.0, (value-low)/(high-low)))
    return t*t*(3-2*t)


def density(x, y):
    # Warped metre-scale islands overlap into connected mats with worn openings.
    wx = x+180*(noise(x/510+17, y/510)-.5)
    wy = y+180*(noise(x/510, y/510+29)-.5)
    field = .72*noise(wx/240, wy/240)+.28*noise(wx/83+11, wy/83+7)
    return smooth(.30, .66, field)


# Same small integer hash and interpolated field as the offline placement recipe.
# Kept here so the material importer and production layout share their scope.
HLSL = r"""
struct HoltburgCommon {
    float hash(int2 p) {
        uint h=uint(p.x)*374761393u+uint(p.y)*668265263u;
        h=(h^(h>>13))*1274126177u;
        return float((h^(h>>16))&65535u)/65535.0;
    }
    float noise(float2 p) {
        int2 i=int2(floor(p)); float2 f=frac(p); f=f*f*(3-2*f);
        return lerp(lerp(hash(i),hash(i+int2(1,0)),f.x),
                    lerp(hash(i+int2(0,1)),hash(i+1),f.x),f.y);
    }
    float density(float2 p) {
        float2 w=p+180*(float2(noise(p/510+float2(17,0)),
                                     noise(p/510+float2(0,29)))-.5);
        float field=.72*noise(w/240)+.28*noise(w/83+float2(11,7));
        return smoothstep(.30,.66,field);
    }
    float envelope(float2 p) {
        float result=0;
""" + "\n".join(
    f"        result=max(result,1-smoothstep(.65,1.0,length((p-float2({x},{y}))/float2({rx},{ry}))));"
    for x, y, rx, ry in POCKETS
) + r"""
        return result;
    }
};
HoltburgCommon Common;
"""
