# Original View coarse outdoor terrain

## Grid selection

`LScape::get_block_orient` (0x5059F0) takes the block's indices in the
loaded landscape array. Subtract the array's middle radius from both
indices. The larger absolute offset selects the stride into the original
8x8 cell grid.

| Distance in blocks | Source stride | Rendered cells per side |
| --- | ---: | ---: |
| 0 or 1 | 1 | 8 |
| 2 | 2 | 4 |
| 3 or 4 | 4 | 2 |
| 5 and above | 8 | 1 |

The loaded centre follows the player. The viewer cell controls traversal
and visibility separately. In the live Shoushi landscape centred on
0xDA55, radius three held 8x8 blocks through distance one, then 4x4 and
2x2 blocks on the next two rings. The developer preview uses the
[landscape preference and cache extent](original-view-terrain-extent.md)
to select which rings to draw.

`CLandBlockStruct::generate` (0x5338F0) rebuilds the vertex grid when the
stride or transition direction changes. `ConstructVertices` (0x533610)
samples every `stride`-th entry on both axes of the column-major 9x9 height
grid. The X/Y spacing is `192 m / rendered cell count`. `ConstructPolygons`
(0x532A50) hashes the reduced grid coordinates added to the usual
`landblock * 8` origin when choosing each diagonal. It uses the reduced
coordinates even though the source corners are farther apart.

## Transition edges

For a 4x4 or 2x2 block, `TransAdjust` (0x533110) uses the signed offsets
whose absolute value equals the stride to mark the outward edges. On each
marked edge, each odd rendered vertex takes the average height of the
adjacent even rendered vertices. East/west select the high/low X edge and
north/south select the high/low Y edge. A corner block can select both.
The 2x2 blocks at distance three have no transition direction.

A 4x4 block with exactly one outward edge also adjusts its opposite edge
against the 8x8 neighbour. At each odd rendered vertex on the inward edge,
take the minimum of its original height and two slopes extrapolated to it
from the full-detail samples on either side. Each extrapolation is
`2 * adjacent height - next height`. The endpoints of every edge stay at
their source heights. The live Shoushi trace observed both averaging up
and down on the outward edges, and downward adjustments on inward edges.
The sampled rules matched every vertex in the sixteen 4x4 blocks around
Shoushi, including the 40 vertices changed by edge adjustment.

## Surface selection

`GetCellRotation` (0x532EB0) reads SW, SE, NE and NW corners `stride`
samples apart. The corner packing and wrap condition are the same as in
the [full-detail path](original-view-rendering.md#terrain-texture-compositing).
In a texture-merge region the cache key has size divisor 1 in bits 28 and
up for full detail, or 4 at every reduced geometry stride. The texture
merge divides the preference-adjusted size before applying its minimum
size. Very High at Shoushi uses 1024x1024 for full detail and 256x256 for
reduced detail. Both use the existing encoded BGRA mip chain and the same
clamp or wrap sampler. Palette-shift regions use their own merge path.

### Filling a reduced composite

`ImgTex::TileCSI` (0x53F4A0) copies whole source rows at their original
size into the texture merge's shared scratch buffer. The destination
pitch is the requested composite width. The outer loop advances by one
source width and the inner loop by one source height times the pitch.
When source rows are wider than a reduced tile, writes overlap. The
upload consumes only the leading square of the scratch buffer. For
example, the Shoushi 512-wide grass texture tiles twice into a 256-wide
composite. Its first rows correspond to source rows 0, 1, 0, 1, 2, 3.

`ImgTex::MergeTexture` (0x53F5D0) reads the overlay's source texels at
unit steps. The alpha mask controls whether the overlay wraps. If the
mask is larger than the composite, advance to every `mask width / tile
width`-th byte on each axis, from the rotated corner. If the mask is
smaller, repeat each texel `tile width / mask width` times and wrap the
overlay across its source dimensions. The encoded channel blend is the
same as for full detail. This is a CPU composition step before the GPU
generates the composite's mip chain. All eight captured Shoushi source
composites matched all of their encoded RGB bytes with these rules.

ACOV version 3 introduced mixed sizes in the local `terrain.bin` bake.
The header names the full-detail size. Each key selects the size of the
mip chain immediately after it. Single-size caches use the full grid.
