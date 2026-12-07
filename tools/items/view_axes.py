"""The camera axes the reference and compare renders frame an item by (blender_ref_render.py, blender_compare.py)."""


def view_axes(extent):
    """(long, thin, mid) axis indices of a bounding-box extent: up is the long axis, the front view looks down the
    thin axis and the edge-on views down the mid axis. Always three distinct axes, so a Setup whose extents all
    tie (a placeholder cube) still renders; on any other tie the first axis wins, as it always has."""
    long_axis = max(range(3), key=lambda i: extent[i])
    thin_axis = min((i for i in range(3) if i != long_axis), key=lambda i: extent[i])
    return long_axis, thin_axis, 3 - long_axis - thin_axis
