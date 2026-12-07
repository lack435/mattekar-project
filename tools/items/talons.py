"""Talon heads: planning for rebuilding a generated item's prong head (numpy only; blender_talons.py applies it).

Meshy cannot count prongs around an end (the Atlan mace's three talons came back as two talons and two spikes),
and a re-roll is expensive, so the head is rebuilt from the best prong it did make: a wedge of the head around that
prong is copied evenly about the shaft (blender_talons.py). The rest (proportions, the middle between the prongs)
is Blender work by eye, started from measure's comparison with retail. Everything is measured in a shaft frame: f is the place along the item
(0 at the far end, 1 at the prong tips) and r the distance from the shaft axis, both as fractions of the length.
"""
import numpy as np

SECTORS = 12


class Frame:
    """The shaft frame of a long item whose widest end is its prong head, or its narrowest when narrow is set (a
    spear's small talon cap at the butt, the spearhead being wider). ring re-centres the axis on the round band at
    that f (a collar), which the prongs are copied about."""

    def __init__(self, points, ring=None, narrow=False):
        centre = points.mean(axis=0)
        axis = np.linalg.eigh(np.cov((points - centre).T))[1][:, -1]
        along = (points - centre) @ axis
        radius = np.linalg.norm(points - centre - np.outer(along, axis), axis=1)
        # Ends and shaft by length, not by vertex count: a mesh is often densest at its head.
        low, span = along.min(), np.ptp(along)
        if (radius[along <= low + 0.1 * span].max() < radius[along >= low + 0.9 * span].max()) != narrow:
            axis, along = -axis, -along  # the head sits at the low end
            low = along.min()
        # The axis and centre of the bare shaft (0.4 to 0.8 of the length from the head): an uneven head must not
        # tilt them.
        middle = (along > low + 0.4 * span) & (along < low + 0.8 * span)
        shaft = np.linalg.eigh(np.cov((points[middle] - points[middle].mean(axis=0)).T))[1][:, -1]
        axis = shaft if shaft @ axis > 0 else -shaft
        centre = points[middle].mean(axis=0)
        along = (points - centre) @ axis
        self.axis, self.high, self.length = axis, float(along.max()), float(np.ptp(along))
        self.centre = centre
        helper = np.array([0.0, 0.0, 1.0]) if abs(axis[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
        self.u = np.cross(axis, helper) / np.linalg.norm(np.cross(axis, helper))
        self.w = np.cross(axis, self.u)
        if ring is not None:
            band = np.abs(self.cylinder(points)[0] - ring) < 0.01
            self.centre = centre + (points[band] - centre - np.outer((points[band] - centre) @ axis, axis)).mean(axis=0)

    def cylinder(self, points):
        """(f, r, theta in degrees) of each point."""
        offset = points - self.centre
        along = offset @ self.axis
        across = offset - np.outer(along, self.axis)
        theta = np.degrees(np.arctan2(across @ self.w, across @ self.u)) % 360
        return (self.high - along) / self.length, np.linalg.norm(across, axis=1) / self.length, theta

    def point(self, f, r, theta):
        """The point at (f, r, theta); arrays broadcast."""
        f, r, angle = np.asarray(f, float), np.asarray(r, float), np.radians(theta)
        across = np.multiply.outer(np.cos(angle), self.u) + np.multiply.outer(np.sin(angle), self.w)
        return (self.centre + np.multiply.outer(self.high - f * self.length, self.axis)
                + across * (r * self.length)[..., None])

    def direction(self, theta):
        angle = np.radians(theta)
        return self.u * np.cos(angle) + self.w * np.sin(angle)


def roundness(frame, points, f, low, high):
    """How round the band low..high is, about the band's own centre (a slightly tilted axis must not make a round
    collar look lopsided): the smallest sector's reach over the largest, 0 when a sector is empty."""
    band = (f >= low) & (f < high)
    if band.sum() < SECTORS:
        return 0.0
    offset = points[band] - frame.centre
    across = offset - np.outer(offset @ frame.axis, frame.axis)
    u, w = across @ frame.u, across @ frame.w
    u, w = u - (u.max() + u.min()) / 2, w - (w.max() + w.min()) / 2  # the extent's centre: blind to vertex density
    r = np.hypot(u, w)
    theta = np.degrees(np.arctan2(w, u)) % 360
    reach = [r[(theta >= s * 360 / SECTORS) & (theta < (s + 1) * 360 / SECTORS)].max(initial=0.0)
             for s in range(SECTORS)]
    return min(reach) / max(reach) if max(reach) > 0 else 0.0


def find_cut(frame, points, step=0.01, round_enough=0.97):
    """The f of the first round band below the prongs, scanning from the tips toward the far end: the collar the
    rebuilt head starts from."""
    f = frame.cylinder(points)[0]
    for high in np.arange(1.0, 0.3, -step):
        if roundness(frame, points, f, high - step, high) >= round_enough:
            return float(high - step / 2)
    raise ValueError('no round band below the prongs')


def best_prong(frame, points, cut):
    """The angle of the prong that reaches farthest from the shaft beyond the cut."""
    f, r, theta = frame.cylinder(points)
    head = f > cut
    first = theta[head][np.argmax(r[head])]
    near = head & (np.abs((theta - first + 180) % 360 - 180) < 45)
    far = near & (r >= np.percentile(r[near], 98))
    angle = np.radians(theta[far])
    return float(np.degrees(np.arctan2(np.sin(angle).mean(), np.cos(angle).mean())) % 360)


def profile(frame, points, step=0.02, low=0.5):
    """Rows (f, widest r, roundness) from low to the tips, for comparing a head with retail's."""
    f, r, theta = frame.cylinder(points)
    rows = []
    for start in np.arange(low, 1.0, step):
        band = (f >= start) & (f < start + step)
        if band.any():
            rows.append((round(float(start), 3), round(float(r[band].max()), 4),
                         round(roundness(frame, points, f, start, start + step), 2)))
    return rows
