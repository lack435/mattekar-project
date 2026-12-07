"""Which levels of a four-level distance-LOD chain earn their memory (#4995).

Every imported LOD is resident in video memory for as long as its mesh is loaded, so a level
pays for itself only by drawing noticeably fewer triangles than the one before it.

- A weak LOD2: the authored Sho building chains and the shared fortification reductions keep
  75-86% of LOD1's triangles at LOD2. At Shoushi those LOD2s held 207 MB of vertex and index
  buffers, and drawing LOD1 through LOD2's band instead measured 0.06-0.15 ms more GPU time on an
  RTX 5070 Ti. Their LOD3 is kept: far views draw hundreds of Sho pieces there, and drawing LOD1
  instead cost up to 0.6 ms. The largest Sho meshes replace that LOD3 with a baked far proxy
  (import_sho_smith.distant_bake, #5005).
- A weak LOD3: the Gharu'ndim exteriors keep 66-77% of LOD2 at LOD3 and many of their room cells
  keep all of it. A Gharu'ndim town has a handful of large buildings, so drawing LOD2 at every
  distance measured 0.015-0.035 ms at Yaraq. Importers opt in (drop_weak_lod3), since the GPU side
  of that trade depends on how many pieces a town draws far away.
- A weak LOD1: the Sho room cells keep a median 77% of LOD0 at LOD1, 94 MB at Shoushi. A room's
  radius is about 3 m, so LOD1 took over at about 5 m and the far level at about 31 m; drawing LOD0
  through that band measured 0.04 ms more GPU time in the streets (#5005). Opt in (drop_weak_lod1).
"""

# A level stays only when it keeps at most this share of the previous kept level's triangles.
MAX_SHARE = .6
LOD2_MAX_SHARE = MAX_SHARE


def kept_levels(triangles, *, drop_weak_lod1=False, drop_weak_lod2=True, drop_weak_lod3=False):
    """Indices of the levels to import, given each level's triangle count (or reduction ratio).
    Each level a flag allows to drop goes when it keeps more than MAX_SHARE of the level kept before it."""
    if len(triangles) != 4:
        return list(range(len(triangles)))
    droppable = {1: drop_weak_lod1, 2: drop_weak_lod2, 3: drop_weak_lod3}
    levels = [0]
    for level in (1, 2, 3):
        if not (droppable[level] and triangles[level] > MAX_SHARE * triangles[levels[-1]]):
            levels.append(level)
    return levels


def narrow_band(start, end, ratio=1.25):
    """Whether a level that starts at screen size start and hands over at end barely draws: its
    whole band lies within ratio of one screen size (the Gharu'ndim bazaar's close LOD2 drew from
    .24 to .20, before its distant bake)."""
    return end > 0 and start / end < ratio
