# Original View indoor cells and building portals

Behaviour of the 2015 retail renderer for ADR 0059 section 6. Addresses in
this note are retail VAs. The [outdoor pass](original-view-rendering.md) shares
the fixed-function surface, depth, fog and deferred-alpha rules.

## Scene inputs

Use the **viewer** cell, which can differ from the player's cell. The normal
camera computes its own position and transition (`SmartBox::update_viewer`,
0x453D80). A cell low word below 0x0100 selects the outdoor scene. For an EnvCell,
`SmartBox::RenderNormalMode` (0x453B40) updates the landscape viewpoint from the
camera's outdoor position if the cell has `SeenOutside`. Either kind of EnvCell
goes to the indoor entry point at 0x5A01E0. The landscape update prepares the
outdoor scene but does not submit it by itself.

The [cell record](physics-dat.md#cell-placement-and-terrain) supplies the shape,
rigid position, surface array, portal records, resident visibility candidates
and local static placements. Keep the destination portal index distinct from the
source polygon ID. A portal polygon takes its ordered vertices from the cell
shape. It has a positive or negative side, may have a non-matching opening on
the opposite side, and can lead to the outdoor sentinel. Use the drawing polygons
and the cell's own surface array for the shell and the placement frames for
objects. A PVS entry prepares a cell as a candidate for traversal. Drawing it
requires a view that survives the tests below.

## Visibility and order

1. `PView::DrawInside` (0x5A6970) gives the viewer cell the main view and prepares
   views for its resident visibility candidates. Start in the viewer cell with
   no entry portal. `PView::ConstructView` (0x5A68C0) clears prior draw and outdoor
   views, then visits the pending cells. The pending list is ordered by incoming
   distance and popped from its nearest end, with earlier arrivals winning ties
   (0x5A6060). A reciprocal portal used to enter a cell is marked as incoming.
   The initial cell visit (0x5A5C80) classifies the camera relative to each portal
   plane. The plane normal follows the polygon winding (0x539110), and the
   plane constant is the negative average of its vertex projections. A portal
   with bit 1 set is outgoing from the positive side. With the bit clear, it is
   outgoing from the negative side. The in-plane band leaves either eligible.
   The cell portal reader maps a set bit to the positive side value zero
   (0x53C810), which is also the classifier value above the plane at 0x5A5D65.
2. `PView::ClipPortals` (0x5A6630) processes eligible outgoing portals for each
   incoming view. Project the ordered opening from its cell frame, reversing
   order for the negative side, and clip it against the current view
   (`PView::GetClip`, 0x5A5430). Discard an empty opening or an unresolved
   interior destination. Where the exact-match bit is clear and an opposite
   portal index exists, intersect with the reciprocal opening from the opposite
   side (`PView::OtherPortalClip`, 0x5A6510). An empty intersection contributes no
   view. Preserve additional surviving paths to a cell. Two paths may expose
   different parts of the same room. A cell's first visit alone cannot represent
   their union.
3. A surviving outdoor portal contributes a landscape view when landscape
   drawing is enabled. The client has both projected-aperture and default-view
   variants for this branch (0x5A67C0 region in `ClipPortals`). There is no outdoor
   submission when the traversal produces no landscape view.
4. `PView::DrawCells` (0x5A5950) starts with the outdoor scene when present, enables
   sunlight for it, and flushes its alpha before the indoor passes. It walks the
   cell draw list in reverse, configuring each cell transform and surface array.
   For a visible outside exit it draws the portal polygon during this first
   phase. It then disables sunlight, walks the list in reverse again to draw
   the room shells through their views, and traverses the list for the object
   pass. The shell has a per-frame drawn flag (0x5A0280). State is restored for
   subsequent landscape work. The normal frame ends with a deferred-alpha flush.

Outdoor-to-indoor uses the building's entrance polygons (`DrawBuilding`,
0x5A03B0, and `PView::DrawPortal`, 0x5A6BC0). The entry routine at 0x5A6AB0
requires the viewer to be on the declared side of the entrance plane. Distances
in the inclusive interval [-0.0002f, +0.0002f] are in the plane and fail this
entry test. The client combines the clipped entrance with the destination cell's
view, starts traversal at the destination and marks its reciprocal as incoming.
When the viewer is outside, the rooms reached through an entrance are submitted
with the exterior building before the landscape's deferred alpha is flushed.
The outer draw also has portal-polygon-only and fallback modes. Crossing a
threshold changes the camera's scene source when it changes cells. The building
polygon supplies the aperture in the outdoor view, and the indoor cell's outside
portal supplies it in the reverse view. These are drawing rules. The simulation
continues to choose object cells and handle physical transitions independently.

The cell DAT's landblock-info record supplies the building placement and ordered
entrance table (`CLandBlockInfo::UnPack`, 0x52F900). After the record id, EnvCell
count and counted 32-byte static placements, the low half of the next u32 gives
the building count. Each building has a model id, frame, u32 leaf count and
u32 entrance count. An entrance (`CBldPortal::UnPack`, 0x53C9A0) has four u16
fields in order: flags, destination low cell id, signed destination portal index,
and stab count. The u16 stab ids follow, padded to four bytes. In a building mesh's
drawing BSP `PORT` node (0x53E8D0), each pair begins with the polygon id and ends
with the entrance table index, both read as 16-bit values.
They identify the apertures on the building's exterior frame. A cell's reverse
opening may differ from the building polygon. An exterior entrance accepts a
positive camera distance when bit 1 is set, and a negative distance when it is
clear.

### Opaque building faces

Cull the back winding on opaque building and room placements, including solid
surfaces without a texture. A face with no UV stream can still be an authored
solid face. True apertures are identified separately by the drawing BSP and
cell portal records.

The tower at 0x7E65 places building GfxObj 0x01001117 and room 0x7E650107 at
the same origin. The building's underside polygons 3-5 use solid surface
0x08000139 at local Z=0, facing down. Room polygon 25 uses stone surface
0x080001A5 at the same height, facing up. The 0x7E650109 entrance carries
the same upward stone floor at the threshold. At the held exterior camera,
stock draws the room stone continuously as the camera shifts to either side.
The live D3D9 subsets for the building and both rooms used clockwise culling,
depth writes and strict less-than depth testing, with both depth biases zero.
Drawing the underside's back face can let it win depth over the room floor.

### Live fixtures through an outdoor opening

The outside view reached through an EnvCell portal also draws resident
landscape objects. In the Shoushi doorway view, `LScape::draw` (0x506D90)
submitted the held pose of the server-placed fixture using Setup 0x020007DD.
The fixture's root is stationary and its playback rate is zero. Its 17 parts
still have distinct runtime frames and an object-specific palette. The opaque
draw at the silhouette probe pixel used GfxObj 0x01001B9A in outdoor cell
0xDA550026, through `CPhysicsPart::Draw` (0x50E270). Retail submits those parts
with their live transforms, scale and surface appearance in the clipped
landscape pass.

## Shell image detail

The room shell uses the cell surface list and the material's ImgTex image
chain. `ImgTex::GetSurfaceDID` (0x53FE40) selects the sole image in a
one-image chain. In a two-image chain it selects the first only when
the high-detail archive feature is available and the renderer's override
is clear (`Render::ShouldDropHighDetail`, 0x54D310). It otherwise selects
the second image. This choice is separate from the landscape texture
quality setting and from distance-based mip selection.

At the Shoushi wall bookmark, material 0x08000233 selected image 0x06003AD6
(128x128) from ImgTex 0x05002696. Its first image, 0x06003AD5, is 256x256.
The runtime shell archive keeps the first available image at the ordinary
ACTX key. An optional copy of the second image uses the same bound source
key with bit 29 set in the texture variant. The render snapshot carries the
client choice. Older archives and frames without the choice use the
ordinary binding.

At the Tufa wall-facing bookmark in cell 0x856E010E, opaque shell surfaces
0x08000704 and 0x08000705 use INDEX16 images 0x060041D4 and 0x060041D5.
Stock expands them to 128x128 X8R8G8B8 textures with D3DUSAGE_AUTOGENMIPMAP.
The device exposes one level and builds the remaining mip levels. The sampler
uses linear mip filtering with sRGB reads off, with wrap or clamp according to
the surface. Expand the default palette and keep the encoded-color mip chain in
the Original View shell variant. This uncompressed upload follows the ordinary
runtime texture's vertical storage convention and retains the full mip chain.
The native BC1 blocks keep their source orientation and limited mip range.

## Lighting and fog

- Interior shell drawing (0x5A0280) can submit the original polygons or a built
  mesh using the cell surface slots. The normal built-mesh route supplies static
  lights in an encoded-RGB vertex emissive channel (0x59E0F0), then modulates the
  interpolated lighting with the texture. The [live room probe](../offsets/d3d-lights.md)
  describes the static point-light term (0x59D900), including its 1.3 times
  falloff radius, wrapped diffuse, metre-scale attenuation and per-light clamp.
- `Render::minimize_envcell_lighting` (0x54CD80) resets the active device slots and
  walks the dynamic object-light list in order. The room position and bounding
  radius do not filter this path. The camera update (0x453D80) submits the viewer
  light before gathering active lights from resident cells (0x52E070). The cell
  light list keeps static and dynamic sources separate (0x52BF60 and 0x52BFA0).
  A room probe measured a white viewer point light, two metres above the
  character, with intensity 2.25, range 15 m and reciprocal-linear attenuation.
  A live portal can add its own coloured device light to the shell. Both device
  contributions are distinct from the shell's static emissive term. The ambient
  colour comes from the current environment lighting. In Shoushi at phase
  0.5625 the live lighting snapshot and the device both reported `0xFF757581`.
  Opaque shell draws used the material ambient source with RGB `(1,1,1)`.
  When `CellManager::ChangePosition` (0x455AD0) enters an enclosed cell
  without `SeenOutside`, it installs white ambient at level 0.2
  (0xFF333333). The regional day-light setter can overwrite it. In the same
  Shoushi room and region, applying phase 0.5625 before entry was followed
  by the 0.2 reset, and applying it after entry restored the regional
  ambient source. Pin the phase after staging and require the device
  ambient on both held captures. The emulation uses 0xFF333333 as a
  fallback when the bridge marks the lighting snapshot invalid.
- The object path (0x54E090) fills up to eight slots, taking eligible dynamic
  lights before eligible static ones. Point-light eligibility uses an overlap
  test between the object's bounding sphere and the light's raw falloff radius,
  with `distanceSquared - combinedRadiusSquared < 0.0002f`. The device slot
  applies its own range and attenuation after selection. `Render::enable_active_lights`
  (0x54CC90) applies the enabled light classes, with sunlight a separate class.
- Opaque textured indoor placements use clockwise culling. The wall-center
  GfxObj 0x010002DB in Academy cell 0x860201B6 draws with both windings
  authored, with opposing normals and shared depth. The device draw culls
  the hidden winding. At the held view its visible face receives the white
  viewer point and two warm room point lights. The opposite normal faces
  away from all three lights and receives only ambient 0xFF333333. Keeping
  that hidden winding would let it write the depth first and suppress the
  lit face. Keep the room shell's separate baked emissive and device-light
  setup.
- The indoor traversal does not install a cell-specific fog colour or range.
  The region supplies the fixed-function parameters through `LScape::UseTime`
  (0x5062E0) and the device enable state determines whether they apply to a draw.
  Keep the selected outdoor weather/fog when viewing the landscape through a
  doorway. The device has independent user, system and alpha-pass switches
  (0x5A3F90 through 0x5A4040). Whether a particular indoor draw has fog enabled
  needs its live device state, especially in regions with a near fog start.
  In the held Disomaru room 0x8C0401AD, opaque shell subsets 0x08000374 and
  0x08000373 used the retained D3D9 fog shared with the indoor entities:
  enabled white vertex fog from 0 to 1000 m with range fog enabled. The
  selected weather snapshot in the same capture carried 0xFFC3C8DC from 0
  to 2400 m. Use the retained draw state, including its enable state, when
  the indoor shell has a fresh snapshot paired with the world frame. The
    scene weather remains the fallback and supplies landscape through exits.
  - On a fresh stock dungeon login, the device fog at the held torch
    (`0x019E0114`) and straw (`0x019E014D`) poses starts enabled and white
    with range 0 to 1000 m. With the same process outdoors at Shoushi
    `0xDA55001D` in group 15, the device uses `0xFFC3C8DC` from 150 to
    1500 m. The weather publication reports a representative 0 m start.
    Returning to the held torch pose retained the exterior device colour,
    range and enable value. The stock bridge reads those device fields
    for its frame-paired actor fog.
  - Native starts its actor fog at the observed device default. An
    exterior sample with a valid region fog interval updates the retained
    state. An enclosed sample or an interval without a new fog sample keeps
    it. Use the sky day phase for fog, since `/day` selects a lighting phase
    independently. Publish the fog with the native entity frame and use the
    existing indoor shell and actor fog selection. Landscape keeps its
    scene fog, including through a doorway.

    - Tufa building cell 0x856E010E is SeenOutside. Its neighbor 0x856E0110
      opens to the landscape. The primary held view draws no terrain because
      its camera faces into the room, while the wall-facing control sees the
      outdoor opening. Keep the same group and phase held in both backends
      while capturing either angle. Zero terrain sections in one camera
      sample do not classify a room as enclosed.

## First stock frame after entry

The developer stock-frame path makes the hidden client restore its configured
landscape radius before publishing a new request's frames. On Intel, Tufa
returned to render mode with the camera held and reached radius readiness
1.016 s later. The Shoushi scrivener restore remained in progress when its
request cleared about 1.4 s after rendering began. In both cases the descriptor
stayed on prewarm frame 15 until the original 980 ms entry watchdog withdrew
the request, so the sweep's longer wait could not acquire a frame.

Allow 2 s without a producer sequence advance at the start of the request.
After the first advance, apply the 980 ms no-progress window again. The full
frame-acquisition leg remains capped at 2.9 s. The captured frame still has
to satisfy the same request, epoch, sequence and UI-hidden requirements.

## Room-shell texture sampling

- The built-mesh vertex writer (0x59D090) copies the selected primary UV pair
  as two 32-bit floats at 0x59D119. The room shape archive already carries
  this precision. Preserve it when building the resident room mesh so the
  sampler sees the authored texture coordinates.
- The built EnvCell mesh and ordinary object meshes share the subset draw at
  0x59DA60. During room mesh construction (0x59F0B0), the low bit for a surface
  slot is set when any polygon naming it on its positive face has a positive
  signed stippling byte. The subset draw passes this bit to the surface setup
  (0x59D520), which selects wrap for both axes when set and clamp otherwise.
  This is a slot property, independent of the material DID or sampled UV range.
- The three opaque BC1 shell surfaces at the Shoushi wall control used four
  mip levels, 16x anisotropic minification, linear magnification and mip
  interpolation, and zero LOD bias or minimum LOD. The two wrapped surfaces
  were 0x08000233 and 0x08000427, and 0x080006C8 clamped. The stage reads
  encoded colour. Shared ImgTex staging is described in
  [Original View rendering](original-view-rendering.md#samples-depth-and-alpha).
- Original View's opaque shell variant keeps the authored BC1 top level and
  texel order, builds the lower levels in encoded colour, and uses a four-mip
  view. The shape manifest carries wrapped representative slot indices. If
  the exported mesh collapses several aliases into one section, that section
  wraps when any alias wraps. Older local packs retain their texture and
  sampler fallback when the additional data is absent.

### Placed room objects

The Shoushi inn's placed Setup 0x02000398 draws standard-detail BC1 images
on surfaces 0x080001F5, 0x080001F6 and 0x080001F7 when the client's object
texture preference selects the standard images. The device sizes were
128x128, 128x128 and 64x64 respectively, each with four mip levels. These
are ordinary object surfaces. The room uses the placed object's own
material and light selection and can take standard authored images from
the same regional Original View texture bake used by outdoor objects.

In the held Ursuin cave view, placed Setup 0x02000115 draws GfxObj 0x010006E4.
Surfaces 0x08000102 and 0x080001A2 use standard-detail INDEX16 images
0x060038E0 (64x64) and 0x060039F0 (128x128). Retail expands each image with
its default palette into one opaque X8R8G8B8 level. The fallback high-detail
bindings are larger BC1 images with mip chains. The regional texture bake
preserves the standard indexed images as single-level BGRA8, and placed room
draws use those images when standard object textures are selected.

## Live portal particles

The portal's active particle rows belong to the world cell of each drawn
part. Their authoritative census supplies the occupied slot, part transform,
material alpha and root sort center. Use the current view for the emitter's
distance cap, the GfxObj degrade level and facing. Submit a row through the
view of its own cell. The room shell depth still occludes that row.

The Shoushi room probe measured the effect cards in the final deferred flush
after `PView::DrawCells(0)`. The repeated card draws each submitted four
triangles with clockwise culling and LESS depth comparison. Depth writes and
fog were disabled. The blend operation used source alpha and destination one.
Stage zero modulated texture and diffuse alpha. The diffuse material alpha
varied per card; unit emissive RGB made the particle texture unshaded. Both
axes clamped, with anisotropic minification (16x) and linear magnification
and mip filtering.

The full-opacity additive cards at the Shoushi room and wall bookmarks
(surfaces 0x08000106 and 0x0800013F) source 24-bit RGB images. Both bind a
single 64x64 A8R8G8B8 level in retail. The texture creator (0x53FB10) supplies
one level for a source pixel format without the mipmap flag. The R8G8B8
descriptor (0x43D290) has RGB masks and no mipmap flag. Keep the source RGB
codes in the Original View particle texture. For both samples the staged
RGB bytes matched the authored RGB byte for byte, and every staged alpha was
255. Material opacity and the existing additive blend still apply per draw.

The [room phase probe](../tools/frida/original_view_room_portal_phase.js)
holds the Shoushi inn portal's current particles during a paired capture.
`ParticleEmitter::UpdateParticles` (0x51DCB0) reads the physics clock at
0x8EEE70 to compute the elapsed step and emission deadlines. For the emitter
0x320002CD in the inn's portal Setup 0x020001B3, the probe substitutes the
last completed update time during that call. It restores the normal clock
when the call returns. Other emitters use the normal clock.

Start the probe with `run_frida_probe` before taking the room's retail
repeat and emulation frames. Wait for a `portal_phase` sample, then keep
the probe attached through both paths. Check that the occupied-part hash
stays constant and that the two full retail frames are byte-identical.
Score the emulation against either frame on the original repeat-stable
pixel mask. Three held phases gave 0.02172, 0.08802 and 0.08041 RGB MAE over 46,911 pixels
against a cross-adapter retail difference of 0.12327.

## Static room glow

The room's deferred flush also draws particles started by DAT static
placements. The Shoushi room probe attributed the full-opacity draw on
surface 0x08000106 to GfxObj 0x01001749. Its owner is the room's placement
of Setup 0x020005BB in cell 0xDA5501EB. The source is the setup's default
script 0x330006EF, which creates emitter 0x320003A6 at time zero at the
placement origin. It starts with no particles and can occupy one slot.
The birth interval is 1/30 second and each particle lives one second. The
particle has no displacement, keeps scale six and holds unit material alpha.

The full-facing card contributes encoded RGB through source alpha and a
destination factor of one. Its measured draw used clockwise culling, LESS
depth comparison and fog disabled. Use occupied particles from the resident
static script and the same facing, distance degradation, shell depth and cell
window as the other room particle draws. The static program owns birth and
retirement even when a different rendition hides its world-space primitive.

### Exterior glow through a doorway

The indoor-to-outdoor draw also admits static glow cards from outdoor cells.
At the Shoushi doorway, the camera was in cell 0xDA5501EB and the aperture
plane was at landblock Y 180.754. Two placements of Setup 0x0200071A in
outdoor cell 0xDA550028 create emitter 0x32000829. Its occupied parts draw
GfxObj 0x010016FD on surface 0x0800013F at (99.832, 177.799, 23.185) and
(104.342, 177.980, 23.240). Both came after the landscape pass, with
source-alpha/one blending, LESS depth testing, depth writes disabled and fog
off. Their material alpha and emissive RGB were one. Submit the cards through
the visible outside apertures, testing the landscape depth. The later room
draws can cover the cards. The retail program still has occupied glow rows
at daylight phase 0.5625. The exterior dusk schedule belongs to the
Restored and Remastered presentation.

## Measurement

Hold the same rendered camera and projection on both paths and verify the retail
camera resolved the intended cell. Use one room shot that shows the effect of
authored lights and one through an opening to the landscape. Record encoded RGB
MAE, RMS and pixel-max p95 using native-size frames. Measure retail repeats at
both poses. Keep retail frames and delta images on their capture machine.
