# Original View outdoor world rendering

Behaviour of the 2015 retail client. This covers outdoor land and placed static objects
for ADR 0059 section 6. Addresses below are retail VAs. This is a specification from
the renderer routines and their instructions. Frame comparisons are a separate
measurement. They need
the same camera projection, world viewport rectangle, day group, lighting phase,
detail preferences and output encoding on both renderers.

## Drawing a frame

`SmartBox::RenderNormalMode` (0x453B40) sets the camera and selects the outdoor path
when the viewer cell's low word is below 0x0100. It also looks outdoors through
eligible indoor cells, which have a [separate portal traversal](original-view-indoor-visibility.md).
`LScape::draw` (0x506D90) draws
the base sky before the land, marks the visible landblocks and cells, then walks
its block draw list in reverse index order. The second sky draw is weather and is
gated on the weather flag. The scene goes to the device target directly. There is
no filmic curve, bloom, temporal resolve, exposure, or other world post pass.

The base sky draw (`GameSky::Draw`, 0x507A50) uses the realized sky objects in
slot order with depth always passing and no depth writes. For ordinary clear
outdoor sky, fog is off. The four Dereth background-colour meshes are
0x010015EE, 0x010015F0, 0x010015F1 and 0x010015F2. They draw from the origin of
the viewer's landblock. In the clear Shoushi trace the first mesh's heading
was 270 degrees, giving a 90-degree positive AC Z rotation before mirroring
the AC Y axis. Its opaque pass clamped both texture axes and its emissive
material produced white vertex modulation. The following cloud mesh used
source-alpha blending, wrap addressing and a time-dependent texture matrix.

`GameSky::MakeObject` (0x507940) installs the authored texture velocities when
it creates a sky object. The physics texture tick (0x50A2F0) advances a pair of
offsets per GfxObj with elapsed physics seconds and the two rates. Before each
addition it subtracts one from a prior offset at or above one. Negative offsets
can keep accumulating, and device wrap handles their whole periods. Changing
the day fraction affects the sky object selection and pose while the UV tick
keeps its own phase.

The tick sends the U and V offsets to `CGfxObj::TexVelocity` (0x534F10). The
receiver's mesh buffer at +0x6C takes the valid byte at +0x15 and the floats at
+0x18/+0x1C. Live instruction and argument inspection on dantop confirmed this
layout. The caller's return address is 0x50A3B8 and its ESI points to the velocity
row, whose first word is the GfxObj ID. The comparison probe uses those facts
to hold the cloud matrix while leaving the physics integrator free to advance.
The cloud draw applies the offset to the DAT U and V in texture stage zero
before wrap sampling. At the clear Shoushi benchmark both backdrop draws used
linear mip filtering, anisotropic magnification and minification up to 16,
and encoded colour with sRGB sampling disabled. The dome disabled the texture
transform and used clamp on both axes. The cloud enabled its transform and used
source alpha / inverse source alpha for the colour blend.

The realized physics-object array starts at GameSky +0x0C with the same order
as the position rows. Its count can retain the previous group's span; the clear
Shoushi probe switched from 19 position rows to seven and still reported 19
physics-object slots. Read only the paired prefix. In the observed cloud, the
object's +0x10 part array had one part (+0x58 count, +0x5C pointer); the part's
+0x20 points to its GfxObj
array. The GfxObj ID at +0x28 matches the cloud position row. The mesh buffer
UV fields above give the phase in the image without estimating elapsed time.

For a repeatable local capture, run the `original_view_cloud_phase` Frida probe
alongside the parity capture. It holds the cloud UV transform at (0.25, -0.375)
for the duration of the probe. The day clock and cloud physics remain active.

The clear exterior control separates the cloud from later sky draws. With the
dome already drawn, the cloud adds one source-alpha contribution. The preview's
seven cloud meshes each store twelve pairs of opposite windings with the same
positions, surface and texture coordinates. Cull the reverse winding when
sampling these translucent clouds. Their always-passing depth test and disabled
depth writes allow both windings to blend if neither is culled.

`DrawBlock` (0x5A28D0, device virtual slot 0x50) updates the visible cells' object
parts before drawing the cells. It sorts each shadow-part list by descending
camera-space forward coordinate with stable ties (`CShadowPart::insertion_sort`,
0x6B6070). Each cell submits land, then object parts. An intervening alpha flush is
possible after a cell when its flush fraction is below 1. The frame finishes with
an unconditional flush (fraction zero).

Resident landscape setups can add translucent parts through their default
particle scripts. At the Shoushi static bookmark, the placed Standing Lantern
(Setup 0x0200071A) has a single stationary, camera-facing additive halo
(emitter 0x32000829, GfxObj 0x010016FD). Suppressing that mesh during the
deferred alpha flush removed the two bright ground patches. Original View
includes these resident glow cards in the direct outdoor deferred alpha pass.
Through an indoor aperture it draws the same cards clipped to the aperture,
before foreground room geometry.

The outdoor shadow-part list also contains solid fixtures placed by the
server. At the Shoushi ground pose, the Well at cell 0xDA55001D,
landblock-local [78.12, 101.52, 20.00] m, supplies the roof and stone
ring at the right edge. Its Setup 0x02000180 has one rigid part with
the same mesh at the first three degrade entries. The exterior landblock
placement feed alone has no instance at this transform.

`CPhysicsPart::Draw` (0x50E270) skips a hidden part, picks the active
degrade mesh, binds its material, surfaces and scale, and submits the
part's composed draw frame. `RenderDeviceD3D::DrawMeshInternal`
(0x5A0470) sends the constructed mesh to the normal draw path and marks
the part drawn for the frame. A stationary fixture with its authored
pose can use the same outdoor geometry and sunlight pass as landscape
placements, with its current server-provided origin, rotation and scale.

A server fixture has one geometry owner per frame. When its object emits
entity geometry after visibility and resource checks, draw those parts and
omit the whole-Setup landscape fallback for that object. Entity parts carry
the current ObjDesc texture changes, keyed by part and original texture;
each change substitutes the bound texture rather than adding a coplanar
surface. The fallback remains
available when no entity geometry is emitted, including pending or missing
resources. Distinct server object identities remain separate even when their
Setups and poses match. A matching DAT placement can still cover a fixture;
independently authored DAT placements and other objects using the same Setup
keep their own draws.
This ownership rule applies to Original View's landscape/entity composition;
Remastered's component materials use their separate appearance path.

Door leaves use the live part pose. At the Shoushi static bookmark, the
building's clipped room pass sorts and draws the object parts in cell
0xDA550178, including two copies of GfxObj 0x01000DFD. Their owners have
Setups 0x02000312 and 0x02000313 and a landscape cell (0xDA55002D), and the
room has no authored static placements. Their closed positions are a
snapshot of the same animation-part path that moves them when they open.
The native part draws for both leaves ran with room lighting. Each
owner's shadow registrations contained both the landscape cell and
the entrance room. The exterior preview uses the visible room
registration to select the portal window and room lighting, while the
part pose still supplies its world transform.

## Raster positions

- The world viewport uses D3D9's integer pixel centers. In an API with half-integer
  pixel centers, move the projected world triangles half a pixel right and down
  to evaluate them at the same samples. Apply this in clip space before the
  perspective divide. The normalized offset is (1 / width, -1 / height).
  See [D3D9 rasterization rules](https://learn.microsoft.com/en-us/windows/win32/direct3d9/rasterization-rules).
- The land pass lowers its submitted vertices by 0.01 m along world Z. Both
  detail branches of `ACRender::landPolyDraw` (0x6B7260) subtract the float at
  0x836B64 before writing the vertex position. The land normal and lighting
  computed at the authored positions stay the same. The offset and the
  submitted vertices were checked at the live terrain draw on dantop.
- The opaque textured building pass uses clockwise face culling. The
  outdoor Holtburg building draw for GfxObj 0x01000C17 used
  D3DCULL_CW on its ordinary wrapped BC1 surface. Both authored
  windings are present in the exported mesh with opposite normals.
  Apply the retail raster cull so the visible side supplies the
  lighting normal when the triangles coincide.

## Lighting and fog

- `LScape::UseTime` (0x5062E0) advances the sky on the region's sky tick. It samples
  the region lighting schedule on the independent light tick, including the region
  override blend, and publishes ambient level, ambient RGB, directional RGB and
  direction to the landscape. An ambient override may clamp to the region minimum.
- Land RGB is computed at vertices on the CPU (`CLandBlockStruct::calc_lighting`,
  0x532440). Sum unit triangle-plane normals incident to a vertex in that block,
  giving each face equal weight. Normalize, using +Z if the length is below 0.0002.
  Multiply the ambient RGB by ambient level, add directional RGB times the positive
  part of the dot product with the supplied light vector, and cap each channel at 1.
  Use the vector as supplied, pointing from the surface toward the light. Its
  magnitude is part of the light. Do not normalize the vector. Colour
  bytes are divided by 255 without colour-space conversion. The land draw
  (0x6B7260) truncates the resulting channels times 255 to packed vertex colour,
  disables device lighting, and modulates by this interpolated diffuse colour.
  Normals at block borders use only faces in the owning block. The x86 lighting
  has 53-bit intermediates and single-precision stores for normalized components;
  the unrolled dot sums Z and Y first except for the second vertex in each group of
  four and the tail, which sum Z and X first.
- The outdoor object light set (`Render::useSunlightSet`, 0x54E060) resets the active
  slots and installs the directional region light as the only active light. The
  object draw uses fixed-function per-vertex material lighting. Its ambient level
  is the landscape's ambient level plus 0.2 times the direction vector's length
  (`LScape::set_landscape_lighting`, 0x505F30), applied to the ambient colour.
  The authored surface luminosity contributes directly to the emissive RGB.
  The Standing Lantern housing surface 0x0800049D carries Base1Image alone
  (0x2) and luminosity 0.800781. Its night draw binds that coefficient as
  emissive RGB with unit material ambient and diffuse, and uses ordinary
  opaque, fogged depth-writing state.
  Indoor object and environment-cell paths pick local lights and can fill up to
  eight device slots (0x54E090, 0x54CD80, 0x54CC90). They need their own parity work.
- Fog setup uses range-based linear **vertex** fog; table fog is disabled. See
  the D3D defaults in `SetDefaultD3DStates` and the switch in
  `SetFFFogEnable` (0x5A3F90). With fog active, interpolate the per-vertex visibility
  `clamp((far - distance) / (far - near), 0, 1)`, where distance is eye-space range.
  Mix the fragment RGB after texture-stage modulation with fog RGB in the target's
  byte colour space, before blending against the framebuffer. `LScape::UseTime`
  reads the start, end and colour from the current region and day fraction and
  applies the region blend; a failed region lookup leaves the previous values.
  `SetFFFogProperties` stores raw float start and end distances in world metres and
  an 8-bit-per-channel fog colour. `SetFFFogAlphaDisabled` (0x5A4040) can suppress fog
  for a particular alpha pass. A clear zone, sky pass or fog-disabled render is
  not evidence for a constant outdoor fog range.
- `SkyDesc::GetWorldFog` (0x501860) chooses the last keyframe at or before the
  day fraction and the next keyframe, starting with the first pair before the
  first key. The last key wraps to the first key at phase 1. Both endpoints must
  enable fog. Interpolate the distances and the three encoded byte channels and
  truncate the colour channels before packing. An interval without fog data
  retains the previous device fog. The clear Shoushi baseline used 150 to
  2400 m at phase 0.5625.

## Samples, depth and alpha

The D3D state defaults disable sRGB writes and sRGB reads for all samplers. Filter,
modulate, fog and blend the encoded RGB channels. The resulting UNORM values are
display codes; do one transfer at most when composing them into a modern viewport.
Sampler defaults wrap in U and V, with linear min/mag and point mip sampling. Render
preferences and individual passes can replace those filters and addressing.

`D3DPolyRender::SetSurface` (0x59D520) sets an additive blend operation. The factors
below are in source, destination order, verified at the call to `SetBlendFunction`
(0x5A3CA0). `A` is source alpha. Read alpha as UNORM and compare with **greater than
or equal**, including equality. Device setup starts at a reference of 1, with the
test off. Surface setup is authoritative for a draw, so the setup value alone is
not a cutout threshold.

| Surface state | Factors | Depth write |
|---|---|---|
| Solid | 1, 0 | On |
| Source-alpha/translucent | A, 1-A | Off |
| Inverse-alpha | 1-A, A | Off |
| Additive with source alpha enabled | A, 1 | Off |
| Additive with inverse alpha enabled | 1-A, 1 | Off |
| Additive alone | 1, 1 | Off |
| Clipmapped, no other blend selection | 1-A, 1, with alpha test | On |

The clipmapped branch of that routine supplies a reference of 100 for a textured
surface with the alpha route present, or 200 on its alternate path. A render flag
or a material alpha pass can also select ordinary source-alpha blending. The
ordinary base surface depth comparison starts at LESS; individual routes can
override it. The optional landscape detail texture uses LEQUAL when applied as a
second pass. It fades in vertex alpha using forward eye-space Z, full below 10 m
and zero beyond 50 m (0x6B7170); this is distinct from fog.

`AddMeshToAlphaList` (0x59D240) enqueues transformed mesh batches in two lists of at
most 3,000 entries each. The batch dispatcher (0x59E5B0) queues the extra pass for
multi-pass clipmapping in the first list and still draws the base pass immediately.
Otherwise, if the batch flags intersect the deferred mask, it queues batch flag
0x08 in the first list and other matches in the second. The material-alpha
fallback also uses the second list. `FlushAlphaList` (0x59E3F0) waits until either list meets
3,000 times the requested fraction, then drains the first list before the second,
both in insertion order. The transform saved at submission is restored for each
transformed draw. The flush does no further depth sort; the world traversal and
per-cell part sorting determine order before submission. A mesh may therefore
blend differently under a global distance sort.

At the Shoushi static bookmark, the deferred draw of Base1ClipMap surface
0x08000000 used an alpha reference of 200, GREATER_EQUAL alpha, LESS depth
with depth writes, fog, and source/destination factors ONE and
INV_SRC_ALPHA. The texture stage multiplied texture alpha by diffuse
alpha. The same combination appeared on the other sampled DXT5 scenery
surfaces, including 0x08000001, 0x08000007 and 0x08000018. Most draws
clamped in U and V, with some wrapping. The sampler used anisotropy 16
and linear mip filtering. A different Base1ClipMap surface, 0x08000BB0,
ran outside the deferred loop with NOTEQUAL alpha at reference zero
and depth writes off. The authored surface flag alone cannot identify
the deferred state. Every alpha-tested draw at reference 200 (ONE and
INV_SRC_ALPHA, depth writes on) ran with clockwise culling: 261 such draws
over three frames of a rendering client, sampled through the device's own
render state (issue 5853). Foliage cards therefore show only their front
face. Their back winding, where authored, is a separate entry.

  The placed Setup 0x02000186 in EnvCell 0x8C0401AD takes the deferred
  route on the held character view. The draw's world translation in
  retail coordinates is (14.8804, -26.7879, 0.61) m, with GfxObj
  0x0100061D in degrade slot zero and Base1ClipMap surface 0x080002D6.
  Standard object detail binds the 64x128 indexed image 0x06003BCD
  through ImgTex 0x05000B58. High detail uses the 128x256 image
  0x06003BCC. The material sets clamp on both axes, 16x anisotropy and
  linear mip filtering with zero minimum LOD. This draw uses an
  A8R8G8B8 texture with hardware-generated mipmaps, clockwise culling,
  LESS depth with writes, GREATER_EQUAL alpha at 200, ONE and
  INV_SRC_ALPHA blending, and the retained indoor fixed-function fog.
  The flush restores the queued material and world transform. The draw
  uses the directional light and device ambient installed at flush time.
  There was one enabled directional light and no enabled point light on
  the held draw. The ordinary indoor mesh draw's selected point lights
  do not describe the deferred batch.

  The straw GfxObj 0x0100069A placed in EnvCell 0x019E014D draws six
  triangles with Base1ClipMap surface 0x0800012A. A read-only device
  trace scoped to that mesh captured 48 draws with the same deferred
  alpha, depth, fog and cull states as the placed quad above. Its texture
  is a 128x128 A8R8G8B8 autogen texture populated from indexed image
  0x0600604E. Stage zero modulates texture and diffuse color and alpha
  with no texture coordinate transform. U and V both wrap. The straw's
  authored UVs span U 0.887 to 2.113 and V -1.036 to 0.036 in stock row
  order. The clamped quad above spans the unit square on both axes.
  Original View wraps a placed indexed clip-map section when its UVs
  leave the unit square, preserving clamp at the edges of a single tile.

  The Academy flower GfxObj 0x0100113A uses Base1ClipMap surface
  0x080011AB and a 128x128 DXT5 source image. At the saved EnvCell
  0x860201B6 pose, its draw uses alpha reference 200, ONE/INV_SRC_ALPHA,
  clockwise culling, depth writes, fog, and the directional light set.
  The opaque vase beside it uses the local point lights. The bound Setup
  archive also carries placed DXT5 clip maps under texture variant bit 27,
  preserving the authored top-level blocks and texel order.

  For indexed clip-map expansion, ImgTex::CopyIntoData (0x53F9C0)
  writes zero ARGB at indices below 8. At every other index it copies
  the full palette entry returned by Palette::get_color32 (0x53EDB0).
  This applies to both one-byte and two-byte source indices. The bound
  Setup archive carries these Original View images under texture variant
  bit 27, with bit 29 selecting the alternate standard image where present.
  The bound 64x128 placed quad uses A8R8G8B8 with
  `D3DUSAGE_AUTOGENMIPMAP` (0x400), linear mip sampling, and sampler
  MaxMipLevel zero. `ImgTex::GetD3DTexture` (0x53F310) enables this
  path when a format without its own mip levels has a single staging
  level and the device supports autogeneration. The driver generates
  the sublevels from the uploaded top level and exposes only that
  level to `GetLevelCount`. The indexed variants bake the full chain
  for the emulation sampler. See
  [D3D9 automatic mipmaps](https://learn.microsoft.com/en-us/windows/win32/direct3d9/automatic-generation-of-mipmaps)
  and [GetLevelCount](https://learn.microsoft.com/en-us/windows/win32/api/d3d9/nf-d3d9-idirect3dbasetexture9-getlevelcount).

For authored-mip formats, ImgTex::CreateD3DTexture (0x53FB10) creates
up to four staging mip levels, blits
the source into its staging top level, then filters from that level with
D3DX box filtering and the three mirror flags (0x70005). The flags request
no sRGB transfer. RenderTextureD3D::LoadTexture (0x696B00) uploads the
staging texture. The 512x512 DXT5 top level for 0x08000000 matched all
262,144 authored bytes in a read-only staging comparison. The allocated
levels were 512, 256, 128 and 64 pixels square. Fully transparent texels
retain RGB in the lower levels. The source RGB contributes to the box
filter independently of alpha.

### Attached clip-map particles

On a stock Acid Partizan (setup `0x020013B9`), script `0x33000F03` creates
four falling emitters (`0x32000275`) and two vapor emitters (`0x32000274`).
The stock hardware drips use `0x01001132` with Base1ClipMap surface
`0x08000313`. The active stock rows carry a changing material alpha while
the shape remains visible as a drip. The vapor hardware mesh uses a separate
source-alpha surface.

In a matched Native Original View hold, both families had active, admitted
particles, but the drip surface was discarded when its binding selected the
masked route. For world particles, submit that texture's coverage through
the deferred source-alpha pass with the particle's lifetime opacity. A
fixed alpha-test threshold on the faded value would discard otherwise
covered particles as they age. This rule applies to world particle cards.

## Distance and degrade models

Terrain visibility begins with the topology radius preference, then block and cell
tests against the active view intervals and block elevation range (0x5069E0).
Landscape topology and the object-draw-distance preference are independent. The
viewer-centred draw list is rebuilt when the viewer cell changes (0x506D30), with a
separate indication for crossing a landblock. Terrain is reduced farther out;
coarse land has fewer cell polygons and no full-detail landscape texture pass.

`LScape::SetMidRadius` (0x505660) stores the topology radius and a side width
of twice that radius plus one. The static Shoushi trace read radius 25 and width
51. `DrawBlock` then submits shadow parts through its landcells after the
block and cell visibility tests. It has no 192 m placement-centre circle.
The held static bookmark submitted 1,217 distinct outdoor parts, including
663 whose placement origins were farther than 192 m horizontally. They came
from five blocks already covered by the pilot's radius-two terrain bake.

`CLandBlock::init_static_objs` (0x531780) creates authored statics and
generated scenery only when the owning block uses its full 8x8 grid.
`CLandBlock::init_buildings` (0x530AC0) uses the same grid test. The block
size-change path (0x531000) releases objects and destroys its statics and
buildings before their next initialization. The full-detail ring follows
the loaded player block, one block in each axis. At the held elevated west
Shoushi bookmark, all 12 drawn coarse blocks had zero resident statics and
buildings. Across six full-detail blocks, retail retained 609 statics and
53 buildings. An object from a full-detail block can cover coarse terrain
in the view.

`GfxObjDegradeInfo::get_degrade` (0x51EFC0) chooses the first entry whose interpolated
threshold strictly exceeds `max(0, abs(distance) - 50 m)`, or the last entry if
none does. On the nonnegative quality-factor branch, the threshold is the linear
interpolation from ideal to max. On the negative branch it is `ideal + (ideal -
min) * factor`. The returned record includes its degrade mode as well as its mesh.
Force-high wins, then a fixed level clamped to the last entry, then the dynamic
selection. `Render::SetDegradeLevelInternal` (0x54CFD0) also changes non-mesh
distance/count controls. `CPhysicsObj::UpdateViewerDistance` (0x511600) compares
horizontal distance squared with a threshold that selects near-part detail or
the distance-and-heading path. First interpolate the distance in metres between
8/25/50 at levels -1/0/1, then square it. Particle emitters use 8/16/25 instead.
Do not use an Unreal screen-size LOD threshold as a substitute for this decision.

Inside the ordinary object's threshold, each part computes its distance and
heading from the first GfxObj's scaled, transformed sort centre (0x50EB00). At
and beyond the threshold the object supplies its three-dimensional distance
and heading to every part (0x50EC70). Both paths divide distance by the part's
effective Z scale before degrade selection. That scale includes the Setup part
scale and the placed scenery scale.

The landscape draw shares a different distance and heading for distant
landcell shadow objects. The cell supplies the planar viewer offset from
the center of its 24 m square (0x533E80). The object-cell updater (0x5A17A0)
uses that distance and normalized horizontal heading when the distance
exceeds 50 m. At or below 50 m it runs the ordinary per-object updater.
The shared cell distance still passes through each part's scale and
degrade policy. Original View applies this rule to generated scenery.
At the Shoushi doorway, a tree in landcell 0xDA54001F uses 219.947662 m
before its scale and the distance offset, selecting GfxObj 0x01003AF0
for its canopy.

The two cached thresholds share the same adaptive input. Their positive roots
are 25+17q and 16+8q when q is negative, and 25+25q and 16+9q otherwise. The
particle threshold can therefore recover the ordinary threshold to floating
point precision over the retail setting range. The manual selection bias can
differ from the adaptive input.

An entry with a zero mesh draws nothing. The draw frame (0x50EA70) keeps its
authored orientation with mode 1. Mode 2 takes the viewer-to-part heading on
its local +Y axis with zero roll. Modes 3, 4 and 5 preserve the authored local
X, Y and Z axis respectively, with the preceding cyclic axis taking the
projected heading.

At the held Shoushi static bookmark, Setup 0x02000240 selected GfxObj
0x0100376F at part distance 184.47 m. Setup 0x020004BE selected 0x010037EC
at 365.49 m. Both selected band 2 and mode 1. Twelve of the 1,217 observed
parts used mode 5 elsewhere in the shot.

Building draws call the individual part distance update before either pass.
The distance comes from the first mesh's scaled sort centre in the part's
world frame. This route does not switch to the object's shared far distance.
At the Shoushi static bookmark the building whose closest mesh is 0x01000D36
selected 0x01000E49 at band 3. Its draw overlapped 2,385 of the 2,502 stable
error pixels with a channel difference of at least eight codes in the tile
x=1300..1399, y=200..299.

## Ordinary object textures

`ImgTex::GetSurfaceDID` (0x53FE40) uses the only entry of a one-row image list.
For a two-row list it uses the first entry only if HiFi is available and the
ordinary texture detail word is zero (`Render::ShouldDropHighDetail`, 0x54D310).
Otherwise it uses the second entry. The ordinary detail word at 0x81FFAC is
independent of the landscape detail word at 0x81FFA8.

The stock client tries to attach the HiFi device at DAT interrogation when
the server's ProductId has bit 0x4 set. Native checks that bit and opens the
installed `client_highres.dat` to verify availability. It reads
`[Render] EnvironmentTextureDetail` from the retail UserPreferences.ini at
that point. Native selects the detail image at VeryHigh when HiFi is available.
A missing or unknown setting, a lower preset, or unavailable HiFi selects the
standard image. Native publishes the existing standard-object-texture frame bit
for the same room and entity selectors used by retail-backed emulation.

`ImgTex::CreateD3DTexture` (0x53FB10) computes top-level dimensions from the
selected image. A per-class downshift divides each extent by a power of two,
bounded by the top-level dimensions and configured minimum. It stages the
source pixel format, with at most four levels for formats that support mips.
The D3DX copy and recursive box filtering use flags 0x70005 in encoded colour.
`ImgTex::GetD3DTexture` (0x53F310) uploads the staged dimensions, format and levels.

In the held Shoushi ground shot both detail words and the downshift were zero.
The four sampled two-row sources selected their portal DAT entries. Their stage
sizes were 128x128 or 128x256. The sampled one-row source stayed at 512x512.
All five ordinary stage-zero textures used DXT1 and exactly four levels. Their
top levels matched 172,032 authored compressed bytes. Min and mag filters were
anisotropic at up to 16, mip interpolation was linear, and sRGB reads were off.

The local outdoor pilot bakes the portal source for eligible opaque DXT1
statics. It preserves the top blocks and their authored row order, and samples
the first four levels. The default developer bake uses the portable
recursive encoder below for opaque, power-of-two textures. The optional
Windows reference uses the installed x86 library. HiFi selection and the
per-subset texture address mode are separate from this pilot texture bake.

The scenery cache builds its meshes with full-precision texture
coordinates. Facade UVs can span many repeats of one texture, and a
half-precision vertex buffer can move those coordinates by a fraction
of a texel before the pixel shader samples them.

### Indexed object textures

An INDEX16 object image has no mip levels of its own. Retail expands the
selected portal entry with its default palette into one X8R8G8B8 level and
creates it with `D3DUSAGE_AUTOGENMIPMAP` (see the auto-generated mip note under
"Samples, depth and alpha"). `GetLevelCount` reports one level, but the driver
builds the box-filtered chain and the sampler reads it with linear mip
filtering. The Shoushi standing lantern housing (GfxObj `0x01001A6A`, surface
`0x0800049D`, texture `0x05000BA7`) shows this at a distance: one unfiltered
level aliases its panes, and the bound corpus's 64x128 HiFi chain blurs them.

The scenery archive stores each such image as variant `0x60000000`: the
expanded portal image with a full chain, stored bottom row first like the
other BGRA8 variants. Original View uses it for every placed object surface
that has one, indoors and out, ahead of the BC1 variant `0x20000000`. Near
surfaces sample the top level as before. At the night Shoushi static bookmark
(phase 0.0625, 1920x797) the two lantern crops fell from 0.398 and 0.623 RGB
MAE to 0.065 and 0.232. The midday control was unchanged on repeat-stable
pixels (0.284 against 0.285).

### BC1 mip reference

For the full-resolution, unshifted path, keep the bytes and block layout of
the authored top level. Each lower level starts from the **compressed** level
immediately above it. Decode the BC1 endpoints as normalized RGB565 and derive
the selector colours in that same space. The next texel averages a 2 by 2 box
in encoded colour, with the mirror edge flags and no sRGB conversion. The
compression consumes the floating-point box result. Converting the box result
to 8-bit channels first changes the lower blocks.

The x86 reference expands each endpoint channel by multiplying the integer
code by a binary32 reciprocal of 31 or 63, then storing the result in
binary32. For a four-colour block it interpolates from the first endpoint
toward the second with binary32 constants for one third and two thirds.
Evaluate the difference in binary64 for the one-third colour and for red
in the two-thirds colour. Round the green and blue differences to binary32
before computing the two-thirds colour. Store each palette colour in
binary32. A three-colour block uses the endpoint midpoint and transparent
black as its last two colours.

The box adds top left, top right, bottom left and bottom right. The blue
sum rounds to binary32 after the first two terms, and the red sum after
the first three. Green stays wide until the destination texel. Multiply
the resulting sum by one quarter and store binary32. This reproduced the
floating-point box result for all 747,516 texels in the 103 Shoushi
textures' exposed lower levels.

When a mip extent is smaller than four texels, the encoder fills a BC1
block by repeating that extent. An 8x2 level repeats its two rows as
0, 1, 0, 1 within each block. This is the padding fed to the encoder
after filtering.

The 32-bit Microsoft Direct3D 9 utility library versions 24 through 31, with
the floating-point environment preserved, produce the same complete chains
for the sampled Shoushi textures. Versions 32 through 43 and the 64-bit
library have different endpoint and selector rounding. The standalone version
24 reproduced 3,499 lower-mip blocks from the earlier in-process filter
replay. Separately, 13 Shoushi BC1 uploads with a matching authored top level
also matched the standalone bake at every lower level. The upload comparison
reads the system-memory source passed to `UpdateTexture` at 0x696B72.

The portable encoder snaps the fit input to RGB565, fits a perceptually
weighted axis with four palette steps, and projects the original filtered
values onto the packed endpoints to select codes. The fit biases the endpoint
quantizer down by 1e-7. For selector projection, decode and perceptually
weight the packed endpoints using binary32 weights and store the weighted
endpoints in binary32. Subtract in endpoint-word order and store the red and
blue differences in binary32. Compute the slope in binary64, then store all
three slope components in binary32. Weight the original filtered red and
blue with the binary64 luminance ratios, using the binary32 green constant
as denominator. Store weighted red in binary32. Project the sample relative
to the first endpoint in binary64, add 0.5, then clamp and truncate. The
endpoint fit and the red and blue selector arithmetic remain approximate.

For opaque blocks whose two packed endpoints differ only in green, the
measured final selector projection decodes the packed green codes to binary32
with the binary32 reciprocal of 63. In endpoint-word order, let `d` be
second minus first. Evaluate `d * (3 / (d * d))` in binary64 and store the
slope in binary32. In binary64, subtract the first decoded green from the
original filtered green, multiply by the stored slope, and add 0.5.
Clamp to [0, 3], truncate, and map steps to BC1 selectors [0, 2, 3, 1].
This matched all 54,432 synthetic near-threshold probes across the green
endpoint range and all 3,264 green-only selector decisions in the measured
Shoushi corpus. Red and blue projection still have unresolved rounding.

With the reference preceding levels and the exact box inputs, the earlier
portable encoder agreed on 45,798 of 46,723 exposed lower-mip blocks.
Of the remaining blocks, 662 had different endpoints and 263 had different
selectors with matching endpoints. Using the revised projection with the
oracle endpoints supplied leaves 47 selector disagreements over 743,760
decisions. The recursive bake on the same corpus now agrees on 45,518
exposed blocks, up from 45,190. Of the previously exact blocks, 26 differ
after this change. On the expanded 111-texture corpus, the count rises
from 47,471 to 47,847 of 49,117 with 28 previously exact blocks differing.
The revised projection can choose the opposite side of a step boundary
and the next mip's box then averages colors from that changed block.

Preserve the blue fit's unweighted product in binary64 through the final
RGB565 rounding. Red and green keep their binary32 inputs to that step.
For the synthetic 8x8 opaque fixture that filters to blue codes 0, 6, and
10, this gives the measured packed endpoints 9 and 0. The expanded
recursive corpus matches 47,888 of 49,117 exposed blocks with this
change. The fit and selector projection still have unresolved ties.

Each measured endpoint disagreement passed
within 1e-5 of a tie in the relative diagonal scores, a palette-step
boundary, or half an RGB565 code in the portable fit.
When the x86 oracle used 24-bit x87 precision, 1,282 full blocks changed
from the 53-bit run. The 64-bit x87 run matched all 46,723 blocks.

Fit ties can depend on the order of the extrema. One synthetic opaque block
has zero red and green and four, eight, and four texels whose blue codes
are 2, 6, and 10 respectively. The inputs use the normalized RGB values as
binary32. With all code-2 texels before all code-10 texels in row-major
order, the oracle writes blue endpoint codes 11 and 3. With all code-10
texels before all code-2 texels, it writes 9 and 1. Moving the midpoint
texels with the extrema in the same order kept the endpoint pair in this
probe. Across 13 order-sensitive blue triplets, a constant nonzero red
preserved the effect, and red varying with the blue shades removed it.

[D3DX filter flags](https://learn.microsoft.com/en-us/windows/win32/direct3d9/d3dx-filter)
[DirectXTex compression background](https://github.com/microsoft/DirectXTex/wiki)

## Terrain texture compositing

The texture-merge region path (`LandSurf::SelectTerrain`, 0x503AD0) caches by the
unrotated packed surface code. `CLandBlockStruct::GetCellRotation` (0x532EB0) packs
the four terrain-type fields at bits 15, 10, 5, 0 and the four two-bit road fields
at 26, 24, 22, 20, in SW, SE, NE, NW order. Bits 28 and up carry the size divisor
(1 for full detail, 4 for coarse texture-merge cells). A terrain corner comes from
the landblock's column-major 9x9 grid. Palette-shift regions use a different path.

### Sampling

`GetCellRotation` writes the wrap byte at 0x5330C4. It enables wrap only
when all four road fields are equal and either their common value is
nonzero or all four terrain types are equal. `D3DPolyRender::SetSurface`
(addressing at 0x59D609) applies the input to both axes. The live Shoushi
trace wrapped roadless uniform terrain. It clamped transitions and mixed
road fields.

The full-detail landscape draw used X8R8G8B8 at 1024x1024 in the Very High
scene, with sRGB disabled and zero LOD bias. The outer coarse blocks in
the same trace used 256x256 textures. Draw-state inspection recorded
linear magnification, 16x anisotropic minification, and linear mip
filtering on both wrapped and clamped terrain.

The textures used D3DUSAGE_AUTOGENMIPMAP with D3DTEXF_LINEAR. D3D9 reports
one level through GetLevelCount for these resources. A pixel shader
reading explicit LODs confirmed the lower levels in the sampler. Their
encoded RGB bytes use recursive 2x2 averaging. On the RTX 5070 Ti,
half-integer ties round down except just below multiples of 16 up to 112.
That rule matched all ten generated levels of a synthetic X8R8G8B8
texture covering every 2x2 sum. On the same GPU, D3D9 sampling of that
kind of generated chain matched D3D11-on-D3D12 sampling of the baked
chain to within 0.0051 mean RGB levels across tested wrap, clamp and
perspective gradients. Switching off mip filtering in the native draw
moved the unlit sample toward the base-only preview by over 3 RGB levels
of mean absolute error in the pure-terrain part of the ground bookmark.

The same promoted filters applied to ordinary textured meshes. The
Shoushi native sample retained detailed state for 397 draws and saw
anisotropy 16 with the sRGB read disabled in every sampled draw. Wrap
and clamp were both observed. The indexed mesh route at 0x59DA60 supplies
the low bit of the native subset flags as the address input.

### CPU texture merge

1. `TexMerge::MakeNewSurface` (0x505410) uses a square output, with size
   `max(8, (base_size >> shift) / divisor)` for the normal preference table.
   The shifts are 0, 1, 2, 4, 8 in table order. The texture data is assembled in
   bytes on the CPU before upload. This size is part of the requested parity input.
2. `GetTerrain` (0x504820) chooses a repeated terrain type as the base, falling
   back to SW when all types differ. Other corners are layered in traversal order.
   In the repeated-base case consecutive same-type overlay corners combine into
   one side mask; a separated pair is two masks. `GetTerrainTex` (0x5043A0) uses
   the first matching description, or the first description if no type matches.
3. For a fully road-covered cell, substitute terrain descriptor type 32 and skip
   the overlays. Otherwise compose the terrain layers first, then up to two roads.
   Road bits are reduced to corner presence. Three-corner masks 7, 11, 13, 14 split
   into (3,6), (9,3), (9,12), (6,12) in that order. All other nonzero non-full masks
   are looked up directly, including diagonals 5 and 10. A terrain mask lookup failure
   fails the fill; a road mask lookup failure skips that road. A missing individual
   overlay texture does not abort a fill (0x504320, 0x504EB0).
4. Find a map using the wrapping unsigned 32-bit draw
   `h = surface_code * 0x523AA99E - 0x51C9E74A`. The starting index is the floor of
   `h * 2^-32 * map_count`. Terrain uses the corner list for 1, 2, 4 or 8 and the
   side list otherwise; it tests only the drawn map with a float-rounded count.
   Roads start at the drawn index and walk the whole road list cyclically until a
   map works. For either lookup, rotate the map code by a four-bit left rotate until
   it matches, trying at most four angles (0x504060, 0x504160).
5. Copy and tile the native mip's encoded texels before mixing (`ImgTex::CopyCSI`,
   0x540030). Missing base data makes the fallback green in the temporary buffer,
   and the caller reports a failed fill. `ImgTex::MergeTexture` (0x53F5D0) reads the
   alpha mask in the selected quarter-turn orientation and tiles the overlay
   texels in the unrotated output. Texture U is east, texture V is south. Rotation
   advances the mask's corners SW, SE, NE, NW. Alpha 255 preserves the previous
   RGB and alpha 0 replaces it. Otherwise increment alpha by 1 if greater than
   128, then compute `(overlay * (256 - alpha) + previous * alpha) >> 8` per encoded
   channel. Apply each layer to the previous 8-bit result. Do not mix floating-point
   splat weights or apply an sRGB decode at the merge.
6. Upload the composite through `ImgTex::CreateLScapeTexture` (0x5411D0) and apply
   device filtering to the merged image. Separate per-layer filtering before the
   byte merge produces a different image. A byte comparison should pin the chosen
   mip size and format and compare the CPU image before the device upload.


### Installed run-time tiles

A player install has no developer bake. `AcCore::ComposeOriginalViewTerrainTile`
composes a tile from the installed portal DAT by the rules above, for one
surface code at a time. It reads the region's TexMerge, the terrain textures
(A8R8G8B8) and the alpha masks (one-byte landscape alpha or A8). It returns the
BGRA8 levels down to 1x1, in the order `datpipe bake-original-view-terrain`
stores them in `terrain.bin`:
- Full-detail tiles sample each layer at the texel centre and are stored north
  row first.
- Coarse tiles copy the base at source size into the destination pitch, merge
  overlays by nearest mask texel, and are not flipped.
- Each smaller level is the recursive 2x2 average with the tie rule above.

A missing base texture or terrain mask fails the tile. A missing overlay texture
skips its layer. The bake is the parity oracle: the composed levels must match
its tiles byte for byte (the `Mattekar.OriginalView.Terrain.GeneratedParity`
automation test checks every tile of a local `terrain.bin` when one exists).

Original View composes each code the first time a cell needs it, on the thread
pool, at the Very High texture detail. A cell whose tile is still composing is
skipped, and the status line counts it as `terrain_pending`. Resident tiles
are capped at 1 GiB (`terrain_resident_mb`); the least recently drawn go first,
and a tile drawn in the last two frames always stays. Generated tiles
exist for any code, so the landscape covers whatever blocks the streamer has
loaded; there is no bake extent. A local `terrain.bin` in
`Saved/OriginalViewProof` overrides generation (`terrain_source=developer`)
for developer work. If the player's landblock is outside a recorded bake extent
or a needed surface code is absent, Original View logs the fallback and uses
installed-DAT terrain for the rest of the play session. A player install never
has or creates a developer bake.

### Surface entrances

Full-detail Original View terrain uses the retained ACTX triangles from the
streamer's shared terrain-ground cache. Each triangle stays inside its source
heightmesh split, preserving the cell's texture coordinates and reconstructed
height, including the retail one-centimetre land lowering. The cut is static;
opening a door reveals the passage without rebuilding terrain. Coarse blocks
retain their reduced grids, where the corresponding buildings are not drawn.

At Holtburg's statue (Pedestal Weak Spot, WCID 16919), the descending Mannikin
Foundry entrance intersects the land in A9B4. A full height grid seals that
passage even with its door open. The supplied cut already excludes it;
Remastered terrain and ground cover use that same cut.

When a requested entry is refused, Remastered displays a short local notice
about the blocker. An entry that expires waiting for landscape, a room, or
entity content identifies that content in the notice. A second toggle while
entry is pending cancels the request.
## Original View object draw report

`ac.OriginalView.ReportObject 0x<instance-id>` records the next submitted
Original View frame for one object. The log reports prepared entity parts,
submitted entity sections, culls of prepared entity parts, and the object's
retained particle emitters.
Each emitter reports its occupied particle slots and submitted sections
separately for the landscape and room passes. These are frame counts.

The report names the actual admission decisions. A missing child cell,
distance or emitter eligibility, hidden row, invisible cell, missing model,
unavailable geometry/asset, or incompatible blend can prevent submission.
A truncated source particle range reports the capture budget. An emitter
capture fault is reported even if earlier particle geometry remains retained.
The report only attributes particles with an object owner in the retained
census and limits the logged emitter rows to 64 across the two passes.

The old world-particle path submitted Masked sections to the blend filter
without converting them to source alpha. That decision reports
`filtered: Masked blend`. An admitted section means geometry was submitted
to the rasterizer. Use a matched screenshot or pixel comparison to verify
visible output.
