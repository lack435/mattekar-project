"""Golem Vent's surface distribution in metres. CPU scatter and terrain share the same field."""
import math
import random
from math import floor, pi, sin, sqrt

# Each wave has an amplitude, a wavelength along and across the flow, and a phase.
# Oblique interfering bands form broad lenses and splayed deposits rather than a regular cell grid.
FIELDS = {
    "bendX": ((5.4, 81, 147, .40), (2.2, -51, 33, 1.70)),
    "bendY": ((4.3, -95, 75, 2.43), (2.1, 37, 48, -.73)),
    "fracture": ((.49, 103, 47, 1.00), (.27, -57, 69, .59), (.17, 40, 32, -1.20), (.07, 15, -23, 2.10)),
    "debris": ((.52, -136, 59, -.20), (.31, 71, 37, 1.65), (.13, 29, -36, .27), (.06, 15, 12, -.80)),
    "fines": ((.44, 85, -73, -1.49), (.35, 140, 45, .27), (.17, -38, 53, 2.11), (.06, 19, 32, .73)),
    "margin": ((.51, 4.1, -7.2, .73), (.29, -8.8, 3.6, 1.6), (.18, 2.3, 2.9, -.41)),
}

def smooth(low, high, value):
    x = min(1.0,max(0.0,(value-low)/(high-low)))
    return x*x*(3-2*x)

def wave(name, x, y):
    return sum(a*sin(2*pi*(x/lx+y/ly)+ph) for a,lx,ly,ph in FIELDS[name])

def noise(x,y):
    """The native obsidian shader's interpolated integer hash, sampled on the ground plane."""
    def value(i,j):
        bits=((i*1597334677)^(j*3812015801)^97)&0xffffffff
        bits=((bits^(bits>>16))*2246822519)&0xffffffff
        return ((bits^(bits>>13))&65535)/65535.
    i,j=floor(x),floor(y)
    a,b=smooth(0,1,x-i),smooth(0,1,y-j)
    return ((1-a)*value(i,j)+a*value(i+1,j))*(1-b)+((1-a)*value(i,j+1)+a*value(i+1,j+1))*b

def weights(x, y):
    """Mirror sheet, fractured plates, crushed glass and fine cinders, summing to one."""
    u,v=.84*x-.5426*y,.5426*x+.84*y
    s=u+wave("bendX",u,v)+3.7*(noise(u/15+3,v/15+9)-.5)
    t=v+wave("bendY",u,v)+4.9*(noise(u/11-8,v/11+6)-.5)
    edge=.46*wave("margin",s,t)+1.40*(noise(s/2.9,t/2.9)-.5)+.50*(noise(s/.93,t/.93)-.5)
    plates=smooth(-.22,.18,wave("fracture",s,t)+.10*edge)
    # An asymmetric tongue of crushed material reaches the west foot of the vent.
    throat=1-smooth(.32,1.17,sqrt(((u+1.9)/7.5)**2+((v+.8)/3.8)**2)+.09*edge)
    coarse=max(throat,smooth(-.10,.44,wave("debris",s,t)+.24*edge))
    dust=smooth(.23,.66,wave("fines",s,t)+.13*coarse+.13*edge-.44*throat)
    loose=(1-dust)*coarse
    solid=(1-dust)*(1-coarse)
    return solid*(1-plates),solid*plates,loose,dust


def scatter(cx, cy, fit):
    rng=random.Random(710351)
    for iy in range(-39,40):
        for ix in range(-39,40):
            px=(ix+rng.uniform(-.46,.46))*2.1
            py=(iy+rng.uniform(-.46,.46))*2.1
            if px*px+py*py>79**2:
                continue
            _,plate,coarse,_=weights(px,py)
            tabular=plate>coarse
            chance=.17*plate**2 if tabular else .47*coarse**2
            if rng.random()>chance:
                continue
            for _ in range(rng.randrange(2,6) if tabular else rng.randrange(4,15)):
                xx=px+rng.gauss(0,.65); yy=py+rng.gauss(0,.46)
                _,pl,cr,_=weights(xx,yy)
                if (pl if tabular else cr)<.42:
                    continue
                east, north = cx + xx, -cy - yy
                z = fit(east, north)
                if z is None:
                    continue
                slot=rng.randrange(4,7) if tabular else rng.randrange(4)
                length=rng.uniform(.35,.93) if tabular else .10+.41*rng.random()**2
                yaw=rng.uniform(-30,30)-32 if tabular else rng.uniform(-180,180)
                roll, pitch = rng.uniform(-6,6), rng.uniform(-6,6)
                yield slot, east, north, z, yaw, roll, pitch, length, length*rng.uniform(.74,1.17)
