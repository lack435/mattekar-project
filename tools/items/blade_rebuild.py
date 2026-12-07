"""Rebuild a generated blade as a clean swept surface (numpy only; blender_align.py runs it inside Blender).

Meshy blades come back with beads along the cutting edge and wavy or bowed faces. Smoothing the existing
vertices cannot clean an outline that beaded, so the fit measures the blade instead and builds a new one: the
outline on each side, a cross-section that may change slowly along the length (a fuller that stops, a ricasso)
and a flat mid-plane. The hilt keeps its generated geometry, and the bake carries the generated colour onto the
new blade. Every parameter is measured, so a refit reproduces the same blade.

Frame: x across the blade's width, y through its thickness, z along its length with the tip at the lowest z.
An axe head is measured the same way in its own frame (axe_frame, plan_axe): z along the haft, x out from the
haft to the cutting edge, so the edge is one side of the outline and the socket the hilt beside it.
"""
import warnings

import numpy as np

# Width fractions the cross-section is measured at, edge to edge.
FRACTIONS = np.linspace(-1.0, 1.0, 41)
# Thinnest edge, as a fraction of the local peak thickness.
EDGE = 0.025
# An outline end measured at least this thick (of the peak) is a spine, not a cutting edge.
SPINE = 0.35


class BladeRebuildError(Exception):
    """The mesh does not measure as a blade this rebuild can handle; the caller keeps the generated blade."""


def blade_frame(triangles):
    """A rotation (rows x, y, z) taking item coordinates into the blade frame. The long axis runs tip to hilt; the
    tip is the end farther from the Setup origin, where the hand holds a wielded item; y is the thinnest axis."""
    centres = triangles.mean(axis=1)
    areas = 0.5 * np.linalg.norm(np.cross(triangles[:, 1] - triangles[:, 0], triangles[:, 2] - triangles[:, 0]),
                                 axis=1)
    weights = areas / max(areas.sum(), 1e-12)
    mean = (centres * weights[:, None]).sum(axis=0)
    offset = centres - mean
    values, vectors = np.linalg.eigh((offset * weights[:, None]).T @ offset)
    order = np.argsort(values)[::-1]
    long_axis, normal = vectors[:, order[0]], vectors[:, order[2]]
    along = offset @ long_axis
    origin = -mean @ long_axis
    # z points from the tip toward the hilt.
    if abs(along.max() - origin) > abs(along.min() - origin):
        long_axis = -long_axis
    width_axis = np.cross(normal, long_axis)
    return np.array([width_axis, normal, long_axis])


def _segments(triangles, z):
    """The slice z = const through a triangle soup, as (n, 2, 3) line segments."""
    hits = np.full((len(triangles), 3, 3), np.nan)
    for edge, (a, b) in enumerate(((0, 1), (1, 2), (2, 0))):
        selected = (triangles[:, a, 2] - z) * (triangles[:, b, 2] - z) < 0
        start, end = triangles[selected, a], triangles[selected, b]
        hits[selected, edge] = start + (end - start) * ((z - start[:, 2]) / (end[:, 2] - start[:, 2]))[:, None]
    valid = np.isfinite(hits[:, :, 0]).sum(axis=1) == 2
    return hits[valid][np.isfinite(hits[valid, :, 0])].reshape(-1, 2, 3)


def _intervals(segments):
    """Merged x-ranges of a slice's segments: each closed outline becomes one interval."""
    spans = np.sort(segments[:, :, 0], axis=1)
    spans = spans[np.argsort(spans[:, 0])]
    merged = [list(spans[0])]
    for lo, hi in spans[1:]:
        if lo <= merged[-1][1] + 1e-7:
            merged[-1][1] = max(merged[-1][1], hi)
        else:
            merged.append([lo, hi])
    return merged


def _section(segments, lo, hi):
    """Front and back surface heights at FRACTIONS across [lo, hi]."""
    return _heights(segments, lo + (hi - lo) * np.clip((FRACTIONS + 1) * 0.5, 0.002, 0.998))


def _heights(segments, x):
    """Front and back surface heights of a slice at the positions x across it (NaN where it has none)."""
    a, b = segments[:, 0], segments[:, 1]
    crossing = (a[:, None, 0] - x[None]) * (b[:, None, 0] - x[None]) <= 0
    span = np.where(np.abs(b[:, 0] - a[:, 0]) < 1e-12, 1e-12, b[:, 0] - a[:, 0])
    y = a[:, None, 1] + (b[:, None, 1] - a[:, None, 1]) * ((x[None] - a[:, None, 0]) / span[:, None])
    front = np.where(crossing, y, -np.inf).max(axis=0)
    back = np.where(crossing, y, np.inf).min(axis=0)
    missing = ~np.isfinite(front) | ~np.isfinite(back)
    front[missing], back[missing] = np.nan, np.nan
    return front, back


def measure(triangles, count=500):
    """Slice the item from its tip toward the hilt. Each slice keeps only the outline that continues the blade
    from the slice before it, so a quillon tip beside the blade does not widen it. Returns per-slice arrays."""
    tip = float(triangles[:, :, 2].min())
    top = float(triangles[:, :, 2].max())
    tip_vertex = triangles.reshape(-1, 3)[np.argmin(triangles[:, :, 2])]
    z = np.linspace(tip, top, count + 2)[1:-1]
    left, right, front, back = [], [], [], []
    centre = float(tip_vertex[0])
    for height in z:
        segments = _segments(triangles, float(height) + 1e-9)
        if not len(segments):
            break
        intervals = _intervals(segments)
        lo, hi = min(intervals, key=lambda s: 0.0 if s[0] <= centre <= s[1] else min(abs(s[0] - centre),
                                                                                     abs(s[1] - centre)))
        inside = (segments[:, :, 0].max(axis=1) >= lo - 1e-7) & (segments[:, :, 0].min(axis=1) <= hi + 1e-7)
        f, b = _section(segments[inside], lo, hi)
        left.append(lo)
        right.append(hi)
        front.append(f)
        back.append(b)
        centre = 0.5 * (lo + hi)
    n = len(left)
    return {'tip': tip, 'tip_x': float(tip_vertex[0]), 'z': z[:n], 'left': np.array(left), 'right': np.array(right),
            'front': np.array(front), 'back': np.array(back)}


def _running_median(values, window):
    half = max(1, window // 2)
    padded = np.pad(values, half, mode='edge')
    return np.array([np.nanmedian(padded[i:i + 2 * half + 1]) for i in range(len(values))])


def _moving_average(values, window):
    half = max(1, window // 2)
    padded = np.pad(values, half, mode='edge')
    kernel = np.ones(2 * half + 1) / (2 * half + 1)
    return np.convolve(padded, kernel, mode='valid')


def find_cut(slices, min_blade=0.2):
    """The height where the blade meets its hilt, searched beyond `min_blade` of the item. The guard is the first
    sharp step out in width, or a step up in thickness well past any ridge an ornate blade has. A dagger with no
    guard ends where its thickness steps up into a bolster or its width falls away into the grip, held over 3% of
    the item. A collar just below the guard (a habaki) is a short thick run contiguous with it and belongs to
    the hilt."""
    z, width = slices['z'], slices['right'] - slices['left']
    thickness = np.nanmax(slices['front'] - slices['back'], axis=1)
    thickness = np.where(np.isfinite(thickness), thickness, 0.0)
    span = z[-1] - slices['tip']
    step = z[1] - z[0]
    window = max(3, int(0.08 * span / step))
    first = max(window, int(np.searchsorted(z, slices['tip'] + min_blade * span)))

    def first_step(hold, test):
        for i in range(first, len(z) - hold):
            if test(slice(i, i + hold), slice(i - window, i)):
                return i
        return None

    guard = first_step(max(2, int(0.005 * span / step)), lambda ahead, behind:
                       (width[ahead] > 1.8 * np.median(width[behind])).all()
                       or (thickness[ahead] > 2.2 * np.median(thickness[behind])).all())
    if guard is None:
        guard = first_step(max(2, int(0.03 * span / step)), lambda ahead, behind:
                           (thickness[ahead] > 1.7 * np.median(thickness[behind])).all()
                           or (width[ahead] < 0.7 * width[behind].max()).all())
        if guard is None:
            raise BladeRebuildError('no guard, bolster or grip found along the blade')
        return float(z[max(guard - 1, 0)])
    blade = z[guard] - slices['tip']
    middle = (z > slices['tip'] + 0.4 * blade) & (z < slices['tip'] + 0.8 * blade)
    typical = np.median(thickness[middle])
    collar = guard
    while collar > 0 and thickness[collar - 1] > 1.35 * typical:
        collar -= 1
    if z[guard] - z[collar] < 0.08 * blade:
        guard = collar
    return float(z[max(guard - 1, 0)])


def find_top(slices, cut, length):
    """How far the rebuilt blade reaches past the cut, hidden in the hilt: up to the guard bar when the cut is at a
    langet that hangs below it (the first sustained step out in width within 10% of the blade), else just past
    the cut. Meshy's blade surface beside the langet is replaced too, so none of it shows. A langet thickens the
    middle of the section well past the blade while leaving its edges as thin as below the cut; anything else
    there (a collar, or just the blade thickening toward its hilt) is left as Meshy made it, and the blade stops
    at the cut."""
    z, width = slices['z'], slices['right'] - slices['left']
    at_cut = int(np.searchsorted(z, cut))
    if at_cut >= len(z):
        return cut
    reference = width[at_cut]
    step = z[1] - z[0]
    hold = max(2, int(0.005 * length / step))
    bar = None
    for i in range(at_cut, len(z) - hold):
        if z[i] > cut + 0.1 * length:
            break
        if (width[i:i + hold] > 1.5 * reference).all():
            bar = i
            break
    if bar is None or bar <= at_cut:
        return cut
    # Thickness 70% of the way out to each edge, and at its thickest, below the cut and between it and the bar.
    section = slices['front'] - slices['back']
    edges, peak = np.nanmean(section[:, [6, 34]], axis=1), np.nanmax(section, axis=1)
    below = slice(max(0, at_cut - int(0.05 * length / step)), at_cut)
    if below.stop - below.start < 1:
        return cut
    langet = (np.nanmedian(peak[at_cut:bar]) > 1.5 * np.nanmedian(peak[below])
              and np.nanmedian(edges[at_cut:bar]) < 1.25 * np.nanmedian(edges[below]))
    return float(z[bar]) if langet else cut


def _local_quadratic(z, x, sigma, iterations=3, floor=0.0):
    """Robust Gaussian-weighted local quadratic regression of x(z); sigma may vary per sample. Quadratic keeps a
    curve's bend that a plain average flattens; bisquare reweighting lets a spike or bead stand out of the fit
    instead of pulling it. A `floor` on the reweighting scale keeps an outline that is already clean (residuals
    of rounding error) from losing every weight at a free end."""
    offsets = (z[None] - z[:, None]) / np.broadcast_to(sigma, z.shape)[:, None]
    gauss = np.exp(-0.5 * offsets ** 2)
    design = np.stack([np.ones_like(offsets), offsets, offsets ** 2], axis=-1)
    robust = np.ones(len(z))
    for _ in range(iterations):
        w = gauss * robust[None]
        normal = np.einsum('ij,ijk,ijl->ikl', w, design, design) + np.eye(3) * 1e-9
        rhs = np.einsum('ij,ijk,j->ik', w, design, x)
        fit = np.linalg.solve(normal, rhs[..., None])[:, 0, 0]
        residual = x - fit
        scale = max(6 * np.median(np.abs(residual)) + 1e-12, floor)
        robust = np.clip(1 - (residual / scale) ** 2, 0, None) ** 2
    return fit


def _turning(z, x, reach):
    """The angle between least-squares lines through the `reach` samples before and after each sample."""
    turning = np.zeros(len(z))
    for i in range(reach, len(z) - reach):
        before = np.polyfit(z[i - reach:i + 1], x[i - reach:i + 1], 1)[0]
        after = np.polyfit(z[i:i + reach + 1], x[i:i + reach + 1], 1)[0]
        turning[i] = abs(np.arctan(after) - np.arctan(before))
    return turning


def _corners(z, smooth, scale, threshold):
    """Indices where the outline turns by more than `threshold` within `scale` either side: a clipped tip, a
    ricasso shoulder, a flame wave's crest. A tight curve such as a khopesh hook turns about twice as far over
    twice the reach, a corner about as far, so a turn that keeps growing does not count. One corner per
    2 x scale."""
    reach = max(2, int(scale / (z[1] - z[0])))
    near, far = _turning(z, smooth, reach), _turning(z, smooth, 2 * reach)
    corners = []
    for i in np.argsort(near)[::-1]:
        if near[i] < threshold:
            break
        if far[i] < 1.7 * near[i] and all(abs(i - c) > 2 * reach for c in corners):
            corners.append(int(i))
    return sorted(corners)


def smooth_outline(z, x, length, corner_angle, hilt=True):
    """One side's outline, smoothed, as (heights, x) with its corners' heights. Each run between corners is
    smoothed on its own, so a corner turning more than `corner_angle` (radians) stays sharp: a clipped tip, a
    shoulder, a flame wave's crest. Within a run the smoothing is wide, about 6% of the blade, which takes out
    beads, spikes and the long wobble Meshy leaves along a straight edge while keeping a curved blade's sweep;
    it narrows to 2.5% toward the point, whose shape changes fastest. Over the last 3% before the cut the outline
    returns to a fine fit of Meshy's, so it meets the hilt where the hilt is. Without a hilt at the top (an axe
    head, whose top is a horn) the smoothing narrows toward both ends instead. Each corner sits where the two
    runs' end tangents meet."""
    step = z[1] - z[0]
    corners = _corners(z, _local_quadratic(z, x, 0.025 * length), 0.03 * length, corner_angle)
    from_end = z - z[0] if hilt else np.minimum(z - z[0], z[-1] - z)
    sigma = length * (0.025 + 0.035 * np.clip(from_end / (0.15 * length), 0.0, 1.0))
    bounds = [0, *corners, len(z) - 1]
    floor = 0.0 if hilt else 1e-4 * length
    runs = [_local_quadratic(z[a:b + 1], x[a:b + 1], sigma[a:b + 1], floor=floor) for a, b in zip(bounds, bounds[1:])]
    if hilt:
        a = bounds[-2]
        fine = _local_quadratic(z[a:], x[a:], 0.008 * length)
        meet = np.clip((z[a:] - (z[-1] - 0.03 * length)) / (0.03 * length), 0.0, 1.0)
        runs[-1] = runs[-1] + (fine - runs[-1]) * meet
    heights, values = z.astype(float).copy(), np.concatenate([run[:-1] for run in runs] + [runs[-1][-1:]])
    reach = max(2, int(0.01 * length / step))
    for k, c in enumerate(corners):
        before, after = runs[k][-reach - 1:], runs[k + 1][:reach + 1]
        slope_a, offset_a = np.polyfit(z[c - len(before) + 1:c + 1], before, 1)
        slope_b, offset_b = np.polyfit(z[c:c + len(after)], after, 1)
        meet = (offset_b - offset_a) / (slope_a - slope_b) if abs(slope_a - slope_b) > 1e-9 else z[c]
        # The corner replaces its own sample, between its neighbours.
        heights[c] = float(np.clip(meet, z[c - 1] + 0.1 * step, z[c + 1] - 0.1 * step))
        values[c] = slope_a * heights[c] + offset_a
    return heights, values, heights[corners]


def _symmetric_outline(z, left, right, length, corner_angle):
    """A double-edged blade's two sides, built from one smoothed half-width either side of one centreline, so the
    edges mirror each other and share their corners (smoothing each side on its own gave one side a corner the
    other lacked). A centreline that strays from a gentle curve by under 0.5% of the blade becomes that curve; a flame
    blade's centreline, which carries its waves, is smoothed like an outline instead."""
    centre, half = 0.5 * (left + right), 0.5 * (right - left)
    half_z, half_x, corners = smooth_outline(z, half, length, corner_angle)
    # A straight or gently curved blade's centreline is a quadratic.
    straight = np.polyval(np.polyfit(z, centre, 2), z)
    if np.abs(centre - straight).max() < 0.005 * length:
        centre_z, centre_x = z, straight
    else:
        centre_z, centre_x, centre_corners = smooth_outline(z, centre, length, corner_angle)
        corners = np.unique(np.r_[corners, centre_corners])
    heights = np.unique(np.r_[half_z, centre_z])
    middle, width = np.interp(heights, centre_z, centre_x), np.interp(heights, half_z, half_x)
    return heights, middle - width, corners, heights, middle + width, corners


def _envelope(values):
    """Upper concave hull: the cross-section with its fullers filled in."""
    hull = []
    for i, value in enumerate(values):
        while len(hull) > 1:
            a, b = hull[-2], hull[-1]
            if (values[b] - values[a]) / (b - a) >= (value - values[b]) / (i - b):
                break
            hull.pop()
        hull.append(i)
    return np.interp(np.arange(len(values)), hull, values[hull])


def _finish_profile(profile, symmetric, edge=None):
    """A measured cross-section, evened. `edge` names the end that is always a cutting edge (an axe's: Meshy
    leaves it blunt); otherwise either end that is thin enough is one."""
    profile = np.nan_to_num(profile, nan=0.5)
    if symmetric:
        profile = (profile + profile[::-1]) * 0.5
    for _ in range(2):
        profile[1:-1] = (profile[:-2] + 2 * profile[1:-1] + profile[2:]) * 0.25
    profile = np.maximum(profile, EDGE)
    if edge is not None:
        profile[edge] = EDGE
        return profile
    # A cutting edge closes to a thin edge; a single-edged blade's spine stays as thick as it was measured.
    for end in (0, -1):
        if profile[end] < SPINE:
            profile[end] = EDGE
    return profile


def _pick_fractions(profiles, count):
    """The `count` width fractions that best carry the profiles of every slice (edges, ridges and fuller walls
    first). The worst slice decides, so a fuller along only part of the blade still gets its columns."""
    keep = {0, profiles.shape[1] - 1, profiles.shape[1] // 2}
    while len(keep) < count:
        ordered = sorted(keep)
        worst, worst_error = None, -1.0
        for a, b in zip(ordered, ordered[1:]):
            if b - a < 2:
                continue
            t = (np.arange(a + 1, b) - a) / (b - a)
            error = np.abs(profiles[:, a + 1:b] - (profiles[:, a:a + 1] + (profiles[:, b:b + 1] - profiles[:, a:a + 1]) * t)).max(axis=0)
            i = int(np.argmax(error))
            if error[i] > worst_error:
                worst, worst_error = a + 1 + i, error[i]
        if worst is None:
            break
        keep.add(worst)
    return FRACTIONS[sorted(keep)]


def plan(triangles, corner_angle=np.radians(12)):
    """Measure the blade and choose everything the rebuild needs. `corner_angle` is the least turn the outline
    keeps as a sharp corner; a larger one smooths more (a Meshy sawtooth along a spine turns 13-19 deg, a flame
    blade's waves about 20). Raises BladeRebuildError when the mesh does not measure as a single plane blade with
    a hilt."""
    slices = measure(triangles)
    if len(slices['z']) < 50:
        raise BladeRebuildError('the item does not slice into a continuous blade')
    cut = find_cut(slices)
    tip, tip_x = slices['tip'], slices['tip_x']
    length = cut - tip
    top = find_top(slices, cut, length)
    body = slices['z'] <= cut
    z = slices['z'][body]
    left, right = slices['left'][body], slices['right'][body]
    front, back = slices['front'][body], slices['back'][body]
    if np.any(right - left <= 0):
        raise BladeRebuildError('the blade outline crosses itself')
    half = (front - back) * 0.5
    peaks = np.nanmax(half, axis=1)
    normalised = half / np.maximum(peaks[:, None], 1e-9)
    middle = (z > tip + 0.2 * length) & (z < cut - 0.05 * length)
    if middle.sum() < 10:
        raise BladeRebuildError('the blade is too short to measure')
    overall = np.nanmedian(normalised[middle], axis=0)
    asymmetry = float(np.nanmean(np.abs(overall - overall[::-1])) / max(np.nanmean(overall), 1e-9))
    symmetric = asymmetry < 0.045
    step = z[1] - z[0]
    # The cross-section may change along the blade (a fuller that stops short); a running median over 20% of
    # the blade keeps such changes and drops face waves, and a running mean over 15% evens what is left, since
    # polished steel shows any wobble along the length. Near the tip the slices are too narrow to trust, so
    # the profile closes to its fuller-free envelope there.
    window = max(5, int(0.2 * length / step))
    local = np.array([_finish_profile(np.nanmedian(normalised[max(0, i - window // 2):i + window // 2 + 1], axis=0),
                                      symmetric) for i in range(len(z))])
    local = np.stack([_moving_average(column, max(3, int(0.15 * length / step))) for column in local.T], axis=1)
    roof = _envelope(_finish_profile(overall, symmetric))
    blend = np.clip(((z - tip) / length - 0.06) / 0.09, 0.0, 1.0)
    blend = blend * blend * (3 - 2 * blend)
    local = roof[None] * (1 - blend[:, None]) + local * blend[:, None]
    median_peak = float(np.nanmedian(peaks[middle]))
    depth = _moving_average(_running_median(np.nan_to_num(peaks, nan=median_peak), max(3, int(0.1 * length / step))),
                            max(3, int(0.15 * length / step)))
    depth = np.clip(depth, 0.5 * median_peak, 1.5 * median_peak)
    # A blade usually narrows to a point, where its thickness tapers out too. One whose end is cut square or
    # truncated keeps its width and thickness there and is capped instead.
    blunt = bool(np.mean((right - left)[:3]) > 0.25 * np.median((right - left)[middle]))
    if not blunt:
        depth = np.minimum(depth, median_peak * np.maximum(EDGE, (z - tip) / (0.12 * length)))
    mids = (front + back) * 0.5
    centre_y = float(np.nanmedian(mids[middle]))
    if symmetric:
        left_z, smooth_left, left_corners, right_z, smooth_right, right_corners = _symmetric_outline(
            z, left, right, length, corner_angle)
    else:
        left_z, smooth_left, left_corners = smooth_outline(z, left, length, corner_angle)
        right_z, smooth_right, right_corners = smooth_outline(z, right, length, corner_angle)
    end_left, end_right = (smooth_left[0], smooth_right[0]) if blunt else (tip_x, tip_x)
    outline_left = (np.r_[tip, left_z], np.r_[end_left, smooth_left])
    outline_right = (np.r_[tip, right_z], np.r_[end_right, smooth_right])
    # Near the point both edges converge, and smoothing can carry one a hair past the other on a curved tip;
    # there they meet on their centreline instead. A crossing anywhere else means the outline was not measured.
    point = 0.05 * length
    met = []
    for side, other, sign in ((outline_left, outline_right, -1.0), (outline_right, outline_left, 1.0)):
        near = side[0] < tip + point
        centre = 0.5 * (side[1][near] + np.interp(side[0][near], *other))
        met.append((side, near, centre + sign * np.maximum(sign * (side[1][near] - centre), 1e-6 * length)))
    for side, near, values in met:
        side[1][near] = values
    heights = np.unique(np.r_[left_z, right_z])
    if np.any(np.interp(heights, *outline_right) <= np.interp(heights, *outline_left)):
        raise BladeRebuildError('the smoothed outline crosses itself')
    cleanup = max(float(np.abs(np.interp(z, *outline_left) - left).max()),
                  float(np.abs(np.interp(z, *outline_right) - right).max()))
    # Beads and spikes move the outline by a few percent of the blade at most; far more means what was measured
    # is not a plain blade (an axe head sliced along its haft).
    if cleanup > 0.05 * length:
        raise BladeRebuildError(f'the outline would move by {100 * cleanup / length:.0f}% of the blade')
    return {'kind': 'blade', 'tip': tip, 'tip_x': tip_x, 'cut': cut, 'top': top, 'end': cut, 'hidden_top': True,
            'length': length, 'z': z,
            'raw_left': left,
            'raw_right': right,
            'left': outline_left, 'right': outline_right, 'corners': np.unique(np.r_[left_corners, right_corners]),
            'profiles': local, 'depth': depth, 'centre_y': centre_y,
            'symmetric': symmetric, 'asymmetry': asymmetry, 'blunt': blunt, 'max_outline_cleanup': cleanup}


def axe_frame(triangles):
    """A rotation (rows x, y, z) taking item coordinates into an axe head's frame: z along the haft from the head
    toward the grip, y through the head's thickness, x from the haft toward the cutting edge. The haft is the line
    through the centres of the grip end's cross-sections (the 40% of the item farthest from the head); the head's
    plane is the item's thinnest axis, made square to the haft."""
    frame = blade_frame(triangles)
    local = triangles @ frame.T
    lowest, span = float(local[:, :, 2].min()), float(np.ptp(local[:, :, 2]))
    heights, centres = [], []
    for height in np.linspace(lowest + 0.6 * span, lowest + 0.95 * span, 12):
        segments = _segments(local, float(height))
        if len(segments):
            # The centroid of the cross-section's outline, each segment weighted by its length.
            lengths = np.linalg.norm(segments[:, 1] - segments[:, 0], axis=1)
            heights.append(height)
            centres.append((segments[:, :, :2].mean(axis=1) * lengths[:, None]).sum(axis=0) / max(lengths.sum(), 1e-12))
    if len(heights) < 3:
        raise BladeRebuildError('no haft found')
    slope = np.polyfit(np.array(heights), np.array(centres), 1)[0]
    haft = np.r_[slope, 1.0] / np.linalg.norm(np.r_[slope, 1.0])
    normal = np.array([0.0, 1.0, 0.0]) - haft * haft[1]
    normal /= np.linalg.norm(normal)
    rows = np.array([np.cross(normal, haft), normal, haft]) @ frame
    points = triangles.reshape(-1, 3) @ rows.T
    haft_x = np.median(points[points[:, 2] > points[:, 2].min() + 0.6 * np.ptp(points[:, 2]), 0])
    if haft_x - points[:, 0].min() > points[:, 0].max() - haft_x:
        rows = rows * np.array([[-1.0], [-1.0], [1.0]])
    return rows


def _smooth_stepped(z, x, length, corner_angle):
    """smooth_outline for an axe head's side, which may run nearly square to the haft for a moment (where its top
    meets the collar): the outline jumps between two slices there, by more than 2% of the head at over 80 deg. Each
    piece between jumps is smoothed on its own and the jump stays a sharp straight step, its two ends kept as
    corners."""
    jump = np.abs(np.diff(x))
    steps = np.flatnonzero((jump > np.tan(np.radians(80)) * np.diff(z)) & (jump > 0.02 * length))
    bounds = [0, *(steps + 1), len(z)]
    heights, values, corners = [], [], []
    for a, b in zip(bounds, bounds[1:]):
        if b - a < 8:
            piece = (z[a:b].astype(float), x[a:b].astype(float), np.zeros(0))
        else:
            piece = smooth_outline(z[a:b], x[a:b], length, corner_angle, hilt=False)
        heights.append(piece[0])
        values.append(piece[1])
        corners.append(piece[2])
    corners.append(np.r_[z[steps], z[steps + 1]])
    return np.concatenate(heights), np.concatenate(values), np.unique(np.concatenate(corners))


def _axe_cut(columns, thickness, edge, haft):
    """Where an axe head meets its socket or collar: walking in from the cutting edge (past its bevel, a fifth of
    the way), the first sustained step in thickness past 1.3 times the head's just outward of it, over 8% of the
    way. A head's own taper toward its edge thickens far slower than that."""
    profile = np.array([np.median(c[np.isfinite(c)]) if np.isfinite(c).any() else np.nan for c in thickness.T])
    inward = (edge - columns) / (edge - haft)
    hold = max(2, int(0.02 * len(columns)))
    window = max(3, int(0.08 * len(columns)))
    for j in range(len(columns) - window - 1, hold - 1, -1):
        if inward[j] < 0.2:
            continue
        outward = np.nanmedian(profile[j + 1:j + 1 + window])
        if (profile[j - hold + 1:j + 1] > 1.3 * outward).all():
            return float(columns[j])
    raise BladeRebuildError('no socket or collar found beside the axe head')


def plan_axe(triangles, corner_angle=np.radians(12), count=500):
    """Measure an axe head (in axe_frame) and choose everything the rebuild needs. The item is sliced along the
    haft; in each slice the head is the interval reaching farthest toward the cutting edge, so the edge is one
    side of the outline (beads and spikes removed, corners kept) and the socket side or the head's top and bottom
    contour the other. Where the head runs into its socket or collar the outline stops just inside it, at a cut
    found as a step in thickness; the haft and socket keep their generated geometry. The cross-section is
    measured from the cut to the edge, a wedge that closes to a thin cutting edge. Both ends along the haft are
    horns (points) or, measured wide, flat. Raises BladeRebuildError when no head or socket is found."""
    lowest, highest = float(triangles[:, :, 2].min()), float(triangles[:, :, 2].max())
    z = np.linspace(lowest, highest, count + 2)[1:-1]
    step = z[1] - z[0]
    # A bead or sliver along the edge can sit just apart from the head in a slice; it belongs to the head.
    gap = 0.005 * (highest - lowest)
    spans, kept = [], []
    for height in z:
        segments = _segments(triangles, float(height) + 1e-9)
        if not len(segments):
            spans.append((np.nan, np.nan))
            kept.append(None)
            continue
        intervals = _intervals(segments)
        lo, hi = intervals[-1]
        for other_lo, other_hi in reversed(intervals[:-1]):
            if lo - other_hi > gap:
                break
            lo = other_lo
        inside = (segments[:, :, 0].max(axis=1) >= lo - 1e-7) & (segments[:, :, 0].min(axis=1) <= hi + 1e-7)
        spans.append((lo, hi))
        kept.append(segments[inside])
    raw_lo, raw_hi = np.array(spans).T
    grip = (z > lowest + 0.6 * (highest - lowest)) & np.isfinite(raw_hi)
    if grip.sum() < 10:
        raise BladeRebuildError('no haft found')
    haft = float(np.median(0.5 * (raw_lo + raw_hi)[grip]))
    radius = float(np.median(0.5 * (raw_hi - raw_lo)[grip]))
    # The head: the run of slices reaching well past the haft, around the one that reaches farthest.
    reach = np.nan_to_num(raw_hi, nan=-np.inf) > haft + 3 * radius
    if not reach.any():
        raise BladeRebuildError('no head stands out from the haft')
    first = last = int(np.argmax(np.where(reach, raw_hi, -np.inf)))
    while first > 0 and reach[first - 1]:
        first -= 1
    while last < len(z) - 1 and reach[last + 1]:
        last += 1
    if last - first < 50:
        raise BladeRebuildError('the head does not slice into a continuous blade')
    head = range(first, last + 1)
    bottom = lowest if first == 0 else float(z[first] - 0.5 * step)
    top = highest if last == len(z) - 1 else float(z[last] + 0.5 * step)
    length = top - bottom
    edge = float(np.nanmax(raw_hi[first:last + 1]))
    columns = np.linspace(haft, edge, 200)
    thickness = np.full((len(head), len(columns)), np.nan)
    for row, i in enumerate(head):
        inside = (columns >= raw_lo[i]) & (columns <= raw_hi[i])
        if inside.any():
            front, back = _heights(kept[i], columns[inside])
            thickness[row, inside] = front - back
    cut = _axe_cut(columns, thickness, edge, haft)
    # Where the head runs into the socket its outline stops just inside it, so the join hides there.
    wall = cut - 0.01 * length
    z = z[first:last + 1]
    left, right = np.maximum(raw_lo[first:last + 1], cut), raw_hi[first:last + 1]
    if np.any(right - left <= 0):
        raise BladeRebuildError('the head does not reach past its socket')
    # The cross-section runs from the cut to the edge in every slice, so the thickness follows the head's taper
    # from the socket out to the edge; a slice that starts at the head's top or bottom contour takes the part of
    # it past that contour (a squared edge there). Where the head runs past the cut into the socket it keeps its
    # thickness at the cut, inside the socket.
    sections = [_section(kept[i], cut, raw_hi[i]) for i in head]
    front, back = np.array([s[0] for s in sections]), np.array([s[1] for s in sections])
    half = (front - back) * 0.5
    from_end = np.minimum(z - bottom, top - z)
    middle = from_end > 0.15 * length
    if middle.sum() < 10:
        raise BladeRebuildError('the head is too short to measure')
    # A running median over 20% of the head drops face waves and warts; a running mean over 15% evens what is left.
    window = max(5, int(0.2 * length / step))
    with warnings.catch_warnings():
        # Toward a horn no slice in the window reaches the cut; those columns are filled from the rest below.
        warnings.simplefilter('ignore', RuntimeWarning)
        local = np.array([np.nanmedian(half[max(0, i - window // 2):i + window // 2 + 1], axis=0)
                          for i in range(len(z))])
    for row in local:
        known = np.flatnonzero(np.isfinite(row))
        row[:] = np.interp(np.arange(len(row)), known, row[known]) if len(known) else np.nanmedian(half[middle])
    local = np.stack([_moving_average(column, max(3, int(0.15 * length / step))) for column in local.T], axis=1)
    # The head thickens into its socket; over the first 5% from the cut it keeps the thickness it has there, a
    # little under the socket's, so it meets the socket at a shoulder rather than standing proud of it.
    near_cut = FRACTIONS < -0.9
    local[:, near_cut] = local[:, [int(np.argmax(~near_cut))]]
    depth = np.maximum(local.max(axis=1), 1e-9)
    local = np.array([_finish_profile(row / peak, False, edge=-1) for row, peak in zip(local, depth)])
    centre_y = float(np.nanmedian(((front + back) * 0.5)[middle]))
    width = right - left
    blunt = [bool(np.mean(width[:3]) > 0.25 * np.median(width[middle])),
             bool(np.mean(width[-3:]) > 0.25 * np.median(width[middle]))]
    left_z, smooth_left, left_corners = _smooth_stepped(z, np.maximum(raw_lo[first:last + 1], wall), length,
                                                        corner_angle)
    right_z, smooth_right, right_corners = _smooth_stepped(z, right, length, corner_angle)
    # A horn is a point midway across the end slice; a flat end keeps its smoothed width.
    points = [0.5 * (left[0] + right[0]), 0.5 * (left[-1] + right[-1])]
    ends = [(smooth_left[k], smooth_right[k]) if blunt[e] else (points[e], points[e]) for e, k in ((0, 0), (1, -1))]
    outline_left = (np.r_[bottom, left_z, top], np.r_[ends[0][0], smooth_left, ends[1][0]])
    outline_right = (np.r_[bottom, right_z, top], np.r_[ends[0][1], smooth_right, ends[1][1]])
    # Toward a horn both sides converge and may cross by a hair; there they meet on their centreline.
    near_end = 0.05 * length
    met = []
    for side, other, sign in ((outline_left, outline_right, -1.0), (outline_right, outline_left, 1.0)):
        near = ((side[0] < bottom + near_end) & (not blunt[0])) | ((side[0] > top - near_end) & (not blunt[1]))
        centre = 0.5 * (side[1][near] + np.interp(side[0][near], *other))
        met.append((side, near, centre + sign * np.maximum(sign * (side[1][near] - centre), 1e-6 * length)))
    for side, near, values in met:
        side[1][near] = values
    heights = np.unique(np.r_[left_z, right_z])
    if np.any(np.interp(heights, *outline_right) <= np.interp(heights, *outline_left)):
        raise BladeRebuildError('the smoothed outline crosses itself')
    cleanup = max(float(np.abs(np.interp(z, *outline_left) - np.maximum(raw_lo[first:last + 1], wall)).max()),
                  float(np.abs(np.interp(z, *outline_right) - right).max()))
    if cleanup > 0.05 * length:
        raise BladeRebuildError(f'the outline would move by {100 * cleanup / length:.0f}% of the head')
    return {'kind': 'axe', 'tip': bottom, 'tip_x': points[0], 'end': top, 'end_x': points[1], 'cut': cut,
            'top': top, 'hidden_top': False, 'blunt': blunt[0], 'top_blunt': blunt[1], 'length': length, 'z': z,
            'raw_left': left, 'raw_right': right, 'left': outline_left, 'right': outline_right,
            'corners': np.unique(np.r_[left_corners, right_corners]), 'profiles': local, 'depth': depth,
            'centre_y': centre_y, 'symmetric': False, 'max_outline_cleanup': cleanup}


def build(blade, tri_budget):
    """The rebuilt blade as (vertices, triangles) with about tri_budget triangles: a ring of 2 x columns at each
    row, an apex at the point (or a cap on a blunt end) and a cap hidden inside the guard. An axe head has a horn
    (or a flat top) at its top instead of the hidden cap. Columns go where the profile bends."""
    columns = 15 if tri_budget >= 2400 else 7
    fractions = _pick_fractions(blade['profiles'], columns)
    ring = 2 * len(fractions)
    rows = max(8, int(tri_budget / (2 * ring)))
    tip, end, length = blade['tip'], blade['end'], blade['length']
    top_point = not blade['hidden_top'] and not blade['top_blunt']
    # A blade reaches on past its cut into the guard.
    overlap = [max(blade['top'], end) + 0.004 * length] if blade['hidden_top'] else []
    # Rows fall on every outline corner (so it stays sharp) and evenly between them, within the budget.
    corners = blade['corners']
    even = np.linspace(tip if blade['blunt'] else tip + 0.002 * length, end - 0.002 * length if top_point else end,
                       max(8, rows - len(corners)))
    heights = np.unique(np.r_[even, corners, overlap])
    if blade['kind'] == 'axe':
        # An outline step's corners fall a slice apart, often beside an even row; rows a hair apart would make
        # a sliver strip whose shading shows as a line across the head. Corner rows stay (they keep the outline
        # sharp); a row a hair from one, or from the row before it, goes.
        gap = 0.001 * length
        kept = list(corners[np.r_[True, np.diff(corners) > gap]]) if len(corners) else []
        for height in heights:
            if all(abs(height - other) > gap for other in kept):
                kept.append(height)
        heights = np.sort(np.array(kept))
    lo = np.interp(np.minimum(heights, end), *blade['left'])
    hi = np.interp(np.minimum(heights, end), *blade['right'])
    if np.any(hi <= lo):
        raise BladeRebuildError('the smoothed outline crosses itself')
    z = blade['z']
    vertices = []
    for height, a, b in zip(heights, lo, hi):
        clamped = min(height, end)
        i = int(np.clip(np.searchsorted(z, clamped), 1, len(z) - 1))
        t = (clamped - z[i - 1]) / max(z[i] - z[i - 1], 1e-12)
        xs = a + (b - a) * (fractions + 1) * 0.5
        along = fractions
        if blade['kind'] == 'axe':
            # An axe head's columns sit at the same distance from the cut in every row, so where the outline
            # steps (its contour meeting the socket) the rows either side line up instead of shearing across the
            # head; columns that would fall outside a row bunch just inside its outline. Its cross-section runs
            # from the cut to the edge, wherever the row's outline starts; a row running into the socket starts
            # inside it, its first column only.
            cut = blade['cut']
            xs = np.maximum(cut + (b - cut) * (fractions + 1) * 0.5, a + 0.02 * (b - a) * (fractions + 1) * 0.5)
            xs[0] = a
            along = np.clip(2 * (xs - blade['cut']) / (b - blade['cut']) - 1, -1.0, 1.0)
        profile = np.interp(along, FRACTIONS, blade['profiles'][i - 1] * (1 - t) + blade['profiles'][i] * t)
        depth = float(np.interp(clamped, z, blade['depth']))
        for sign, order in ((1.0, range(len(fractions))), (-1.0, range(len(fractions) - 1, -1, -1))):
            vertices += [(xs[j], blade['centre_y'] + sign * depth * profile[j], height) for j in order]
    faces = []
    for row in range(len(heights) - 1):
        for j in range(ring):
            k = (j + 1) % ring
            a, b, c, d = row * ring + j, row * ring + k, (row + 1) * ring + k, (row + 1) * ring + j
            faces += [(a, c, b), (a, d, c)]
    apex = len(vertices)
    if blade['blunt']:
        vertices.append((0.5 * (lo[0] + hi[0]), blade['centre_y'], tip))
    else:
        vertices.append((blade['tip_x'], blade['centre_y'], tip))
    faces += [(apex, j, (j + 1) % ring) for j in range(ring)]
    top = (len(heights) - 1) * ring
    centre = len(vertices)
    if top_point:
        vertices.append((blade['end_x'], blade['centre_y'], end))
    else:
        vertices.append((0.5 * (lo[-1] + hi[-1]), blade['centre_y'], heights[-1]))
    faces += [(centre, top + (j + 1) % ring, top + j) for j in range(ring)]
    return np.array(vertices), np.array(faces)


def cut_plane(blade):
    """The plane (point, normal) the generated mesh is split along before the blade's faces are picked: across
    the hilt at the blade's top, or beside the socket at an axe head's cut."""
    if blade['kind'] == 'axe':
        return (blade['cut'], 0.0, 0.0), (1.0, 0.0, 0.0)
    return (0.0, 0.0, blade['top']), (0.0, 0.0, 1.0)


def past_cut(points, blade, margin=0.0):
    """Which points lie on the blade's side of its cut by at least `margin`: below it on a blade, beyond it
    toward the cutting edge on an axe head."""
    if blade['kind'] == 'axe':
        return points[:, 0] > blade['cut'] + margin
    return points[:, 2] < blade['cut'] - margin


def in_blade(points, blade, margin=0.005):
    """Which points (in the blade frame) lie on Meshy's blade: below the cut, inside its raw outline band, widened
    a little; between the cut and the top, also on the blade's own surface (within its thickness), so a langet or
    collar there stays. A quillon tip that hangs below the cut beside the blade is outside the band and stays.
    On an axe head: beyond the cut, within the head's span along the haft and its raw outline band."""
    if blade['kind'] == 'axe':
        z = blade['z']
        # The head's contour can jump between two slices where it meets the socket; the band takes the nearer of
        # the slices either side, so the contour's own faces there go too.
        reach = 2 * (z[1] - z[0])
        lo = np.minimum.reduce([np.interp(points[:, 2] + d, z, blade['raw_left']) for d in (-reach, 0.0, reach)])
        hi = np.maximum.reduce([np.interp(points[:, 2] + d, z, blade['raw_right']) for d in (-reach, 0.0, reach)])
        pad = margin * blade['length'] + 0.05 * (hi - lo)
        span = (points[:, 2] >= blade['tip'] - margin * blade['length']) & \
               (points[:, 2] <= blade['end'] + margin * blade['length'])
        # Between the cut and the outline, a fillet Meshy hung from the socket under the head's contour goes too:
        # anything there within the head's own thickness.
        slab = np.abs(points[:, 1] - blade['centre_y']) <= 1.3 * float(np.max(blade['depth']))
        return span & past_cut(points, blade) & (points[:, 0] <= hi + pad) & ((points[:, 0] >= lo - pad) | slab)
    z, cut = blade['z'], blade['cut']
    lo = np.interp(points[:, 2], z, blade['raw_left'])
    hi = np.interp(points[:, 2], z, blade['raw_right'])
    # A loose sliver along the edge may sit just outside the measured outline.
    pad = margin * blade['length'] + 0.15 * (hi - lo)
    band = (points[:, 0] >= lo - pad) & (points[:, 0] <= hi + pad)
    surface = np.abs(points[:, 1] - blade['centre_y']) <= 1.3 * float(np.interp(cut, z, blade['depth']))
    return band & ((points[:, 2] < cut) | ((points[:, 2] < blade['top']) & surface))


def report(blade):
    """The rebuild's measurements for the fit report."""
    if blade['kind'] == 'axe':
        return {'kind': 'axe', 'cut_m': round(blade['cut'], 4), 'head_span_m': round(blade['length'], 4),
                'blunt_ends': [bool(blade['blunt']), bool(blade['top_blunt'])],
                'outline_corners': len(blade['corners']),
                'max_outline_cleanup_pct_len': round(100 * blade['max_outline_cleanup'] / blade['length'], 2)}
    return {'cut_m': round(blade['cut'], 4), 'top_m': round(blade['top'], 4), 'blade_length_m': round(blade['length'], 4),
            'symmetric': bool(blade['symmetric']), 'asymmetry': round(blade['asymmetry'], 3), 'blunt': blade['blunt'],
            'outline_corners': len(blade['corners']),
            'max_outline_cleanup_pct_len': round(100 * blade['max_outline_cleanup'] / blade['length'], 2)}
