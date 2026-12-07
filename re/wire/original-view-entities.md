# Original View entity rendering

Behaviour of the 2015 retail client for in-world creatures and characters under
ADR 0059 section 6. Addresses in this note are retail VAs. The renderer needs
the simulation's resolved entity parts at the same instant as its camera and
world observations.

## Part pose and visibility

- `CPartArray::UpdateParts` (0x519C20) combines the current animation frame's
  part transform with the owner frame and the part-array scale. It updates
  indices only up to the smaller of the animation and live Setup part counts.
  The remaining parts keep their final positions. These positions are relative
  to each part's landblock and include the owner transform. A renderer consuming
  them uses the part's cell, quaternion and origin directly, without replaying
  motion or applying the owner transform a second time. Mesh vertices use the
  independent three-component `gfxobj_scale` in part space.
- A landcell draws its shadow parts through `DrawPartCell` (0x5A18B0) and
  `CShadowPart::draw` (0x6B6010). The portal path determines which EnvCell
  lists the renderer visits. A part can occur in more than one cell's list.
  `CPhysicsPart::Draw` (0x50E270) skips its individual `NODRAW_DS` bit (bit 0)
  and rejects a repeat submission for the same device frame. Draw no geometry
  for a null part or absent selected mesh. The local player is a world entity
  and can contribute body parts in third person. Camera-dependent self-hiding
  and fade belong to the simulation's presentation state.
- Wielded objects contribute their own resolved parts. At the held Tufa
  `0x856E010E` bookmark, two stock frames show the same creature's sword and
  translucent shield. Its live `CHILDLIST` links the sword to part 15, location 1,
  and the shield to part 11, location 3. Both children have visible object rows
  and independent setups. Their part poses and appearance come from the child,
  with the existing part-level no-draw check still in effect. Include these
  children in the bridge's Original View entity capture alongside actors and
  doors. A child already selected by another capture category contributes once.
- `CPhysicsPart::Draw` submits the part material, current surface array,
  effective scale and `draw_pos`. The simulation's `pos` is separate from
  `draw_pos`: the distance/facing operation below derives the latter.
- `CPhysicsObj::add_shadows_to_cells` (0x5155E0) stores the owner's
  shadow registrations and adds every non-null resolved part through
  `CPartArray::AddPartsShadow` (0x518970) for each registered live cell.
  The normal EnvCell path uses the same membership for every part in the
  array. A shadow object row is 24 bytes. Its cell pointer at byte 20 must
  be live for the draw registration to exist. The cell's current DID is
  at byte 40. The pose cell remains the origin reference for transforms.
- In an EnvCell, `CObjCell` embeds `CPartCell` at byte 56. The latter's
  count at byte 4 and pointer array at byte 8 enumerate its
  `CShadowPart` registrations. Each row points to the actual part at
  byte 12. `DrawPartCell` traverses that list and passes each non-null
  registration to `CShadowPart::draw` (0x6B6010).
- Retail tests the part's draw sphere against the active view cone before
  entering `DrawMeshInternal` (0x5A0470). The ordinary non-player part
  stamps its device frame there, after admission. A later registration
  in the same frame skips the stamped part, while an earlier cone
  rejection leaves it eligible in the next cell. The local player skips
  this stamp in the normal mesh path.
- The cone admits the built actor mesh as a whole. `Render_set_view`
  (0x54DCF0) updates the CPU cone, and ordinary `DrawMeshInternal`
  submits the constructed mesh to D3D9. Live draws for a held Ursuin
  admitted from either side of the same portal used the full 1400x868
  viewport, a centered projection, no enabled clip planes, and no
  scissor. Once admitted, the mesh uses the full view and depth test.
- The landscape and an EnvCell can both register the same actor. At the
  Academy basement entrance (player cell `0xA9B40017`, outside viewer,
  ramp cells `0xA9B40177` and `0xA9B40178`), stock still lights the whole
  actor at the recorded pedestal pose. A native trace at that pose
  showed the exterior pass incorrectly prelighting its registered
  actor against an empty room light set, turning the body solid black
  while the frame held valid outdoor ambient and sunlight.
  Portal admission affects the screen window only. A whole part
  admitted by the landscape pass uses that pass's directional and
  ambient light. A whole part admitted by an EnvCell retains the room
  light supplied to that pass. Removing the portal window must not
  change which lights the draw uses.
- `CGfxObj` takes its drawing sphere from the drawing BSP root.
  `Render_SetObjectScale` (0x50DF00) takes the maximum of the three scale
  components. `Render_viewconeCheck` (0x54CE60) uses this uniform value
  for both the sphere's center and radius before testing cone planes.
  The Original View entity bake records the sphere per selected GfxObj
  when its drawing BSP supplies one. Existing proof archives can use the
  imported mesh bounds. The same world-buffer sequence pairs actor room
  registrations with their part poses.
- Indoor doors use the owner shadow rooms from the existing door roster.
  In held Disomaru room 0x8C0401AD, cave door 0x78C04033 registered in
  0x8C0401B4, 0x8C0401AD and 0x8C0401B1. Its five poses all used 0x8C0401B4
  as their coordinate reference. In the 0x8C0401AD view, built-mesh draws
  for GfxObj 0x01001779 entered at 0x5A0470 and overwrote the room shell
  at all four sampled foreground pixels. Feed each part's owner rooms
  into indoor cone admission and the per-frame submission stamp. Retain
  its pose reference for the transform. An outdoor viewer keeps the
  exterior entrance's room selection for doors posed in a landcell.
  - At the outdoor A9B4 grocer door (IID 0x7A9B401F, Setup 0x020019FF),
    stock draws the entire leaf when it swings out of the opening. At the
    saved outdoor viewer pose in 0xA9B40019, the settled open leaf extends
    below the projected threshold. The landscape and building still depth
    test against the leaf. The door part uses the selected entrance's
    aperture for admission, then submits with the room lighting and the
    full viewport, like the indoor registered parts above. Applying the
    aperture to its pixels cuts off the bottom of the open leaf.

## Appearance

- `CPartArray::DoObjDescChanges` (0x519D40) applies part changes, then texture
  changes, then palette ranges. A replacement addresses an existing Setup
  slot (`CPartArray::SetPart`, 0x5190B0), replaces its GfxObj and loads that
  object's degrade chain (`CPhysicsPart::SetPart`, 0x50F1D0). The slot retains
  its simulation pose. The degrade table belongs to the applied GfxObj, which
  need not be the mesh drawn at close range.
- Each texture change addresses one part index and an original SurfaceTexture
  DID (`CPartArray::SetTextureMap`, 0x519110). The part makes a private copy of
  its first mesh's surface array and replaces every matching original DID
  (`CPhysicsPart::SetTextureMap`, 0x50E900). The surface stores the new indexed
  texture DID and releases its previous palette (`CSurface::UseTextureMap`,
  0x537020). A texture change on one part has no effect on another part that
  uses the same original DID. The part's surface array is installed for every
  selected degrade mesh. Geometry material indices therefore identify slots
  in that array, which is sized from the first mesh in the chain.
- `CPartArray::SetPalette` (0x519940) builds a modified palette from the base
  DID and subpalette ranges, then visits parts whose original palette DID
  matches. `CPhysicsPart::UsePalette` (0x50E9A0) copies the surface array if
  still shared and offers the composed palette to each surface.
  `CSurface::UsePalette` (0x536C60) applies it to eligible private surfaces.
  For an indexed image use the resulting palette to expand indices to encoded
  texels before filtering. Each part's composed palette is independent of a
  cache key used for another entity or texture. An ordinary non-indexed image
  uses its own texels.
- `ImgTex::GetSurfaceDID` (0x53FE40) selects the only image in a one-level
  source chain. In a two-level chain, `Render::ShouldDropHighDetail`
  (0x54D310) selects the second image when the high-detail feature is
  unavailable or the renderer's standard object detail override is set. The held
  standard-detail Ursuin used 128x128 texels from ImgTex 0x050019CA and
  64x128 from ImgTex 0x050019C7, 0x050019CB and 0x050019CC. The first
  images in those chains are twice as large on each axis. The part and
  its composed palette remain the same across the image choice. For mesh
  surface bindings, use the image and palette-index map at the object
  detail preference from the same frame. Save the alternate records under
  the bound source DID with texture variant bit 29, as for room images.
  An archive without the alternate retains its ordinary image and map.
- `ImgTex::GetD3DTexture` (0x53F310) requests automatic mip generation
  when the staged texture has one level, its format permits generation,
  and the device advertises support. The held opaque actor palette draws
  used X8R8G8B8 with D3DUSAGE_AUTOGENMIPMAP and linear generation and
  mip filtering. The D3D9 level count exposes the top level in this path.
  Retail stage zero sampled encoded RGB with sRGB conversion disabled.
  For power-of-two opaque actor palette images, expand the composed
  palette at the selected detail first, then build the chain with linear
  half-size filtering in encoded colour.
- On the Intel retail device, opaque palette mips used a recursive 2x2
  average rounded to the nearest byte. Half-code ties rounded down except
  at 127.5, where the result was 128. A texture-only draw with point sampling
  and the minimum LOD pinned to one or two isolated the generated bytes.
  The Intel rule matched 99.93% and 99.99% of sampled Disomaru pixels at
  those levels. Rounding every tie up matched 49.59% and 19.85%. The sampled
  head and hand draws used zero LOD bias, minimum mip zero, and 16x
  anisotropy with linear mip filtering. The few tie exceptions can differ
  between devices. See [world texture sampling](original-view-rendering.md#sampling)
  for the RTX 5070 Ti X8R8G8B8 results.
- Disabling only the retail actor's mip filter on the held Disomaru
  benchmark reduced the stable body MAE from 0.1486 to 0.0586 against a
  one-level emulation. Head part 16 went from 1.1819 to 0.1376. The
  same hardware state changed fewer than 0.0001 MAE on the Ursuin body
  from the closer viewpoint.
- `D3DPolyRender::ConstructMesh` (0x59FBA0) passes the GfxObj polygons
  to the shared mesh builder (0x59F0B0). Its subset address bit is set
  when a polygon names the slot on its positive face and the signed
  stippling byte is positive. The subset draw (0x59DA60) passes the bit
  to the surface setter (0x59D520). Use wrap on both axes for a set bit
  and clamp for a clear one. Read the flag from the selected degrade
  geometry and map its slots through the part's surface array. When a
  baked section folds several slots with one surface DID, use wrap if
  any contributing slot sets the bit. The held Ursuin head and fur draws
  used clamp and encoded colour with anisotropy 16.
- A sampler metadata record uses the entity-surface kind with bit 31
  set in the mesh variant key. It lists the clamped surface DIDs of
  that exact mesh binding. The ordinary surface table has variant zero.
  An older archive's absent sampler record retains the wrap fallback.
- The mesh vertex copy (0x59D090) writes the selected corner's texture
  coordinates into the device stream. In the held Ursuin and Disomaru
  draws, the primary and secondary coordinates were D3DDECLTYPE_FLOAT2
  at offsets 28 and 36. Keep the archive's 32-bit coordinates in the
  runtime entity mesh. For the sampled Ursuin head surface 0x0800082D,
  a bilinear sampler model with full-precision coordinates and 8-bit
  subtexel weights matched a texture-only retail draw to 0.0056 MAE.
  Packing the coordinates to half precision raised that to 0.1961.

## Distance and lighting

- Use the [world rendering distance rules](original-view-rendering.md#distance-and-degrade-models).
  `CPhysicsObj::UpdateViewerDistance` (0x511600) chooses between the per-part
  scaled sort-centre offset strictly inside the ordinary horizontal threshold
  and the shared three-dimensional owner offset at or beyond it. Both part
  paths (0x50EB00 and 0x50EC70) divide the range in metres by effective part Z
  scale. The selected record includes the mesh and facing mode. If a part has
  no chain, or its owner is the local player, use slot zero and the authored
  orientation. `SmartBox::init_player` (0x453D20) publishes the local player's
  object ID for that exception. See `GfxObjDegradeInfo::get_degrade`
  (0x51EFC0) and `CPhysicsPart::calc_draw_frame` (0x50EA70).
- The world part pass installs the part's own material before drawing the mesh.
  `RenderDeviceD3D::SetCurrentMaterial` (0x5A0FF0) selects material diffuse
  and ambient sources when the part has a material, otherwise the default
  material and vertex colour sources. Use the scene's fixed-function outdoor
  per-vertex lighting and range fog. Outdoor parts use the same region sunlight
  and object ambient as placed meshes (`Render::useSunlightSet`, 0x54E060).
  When that set is disabled, `Render::minimize_object_lighting` (0x54E090)
  selects up to eight lights, starting with eligible object lights, then static
  lights. Point light eligibility uses the mesh's range-expanded bounding
  sphere. See [indoor lighting](original-view-indoor.md) for that pass.
- The material and surface state feed the same encoded texture, alpha and
  fog stages as world meshes. Draw the entity in the world's depth buffer;
  an opaque part can hide and be hidden by land, statics and other parts.
- `RenderDeviceD3D::SetCullMode` (0x5A3D80) installs the winding rejection
  in the device rasterizer. In the held Ursuin and Celdon Girth shots, the
  indexed opaque mesh draws issued from `CPhysicsPart::Draw` all used
  clockwise culling, strict LESS depth testing and depth writes. Sampled
    draws had alpha testing and alpha blending disabled. Apply clockwise
    culling to entity mesh faces through each surface pass. The mesh's front
    and back entries carry their own winding and, where authored, their own
    surface. The runtime mesh archive emits those windings separately.
- A part fade on an opaque surface retains this winding rejection. At the
  Tufa bookmark in `0x856E010E`, shield GfxObj `0x01000450` has a single opaque
  image surface and a live part translucency of 0.5. Its deferred indexed
  draw uses clockwise culling, strict LESS depth testing with depth writes
  disabled, material alpha 0.5, source-alpha/inverse-source-alpha blending,
  and no alpha test. Verified on stock at `RenderMeshSubset` (0x59DA60) by
  matching the shield's built mesh pointer from `CPhysicsPart::Draw` to the
  actual D3D9 submission. Retain the opaque winding when the part opacity
  moves the draw to the alpha pass.
- The deferred shield draw reads its material diffuse and ambient and uses
  the installed directional light. In the same stock frame, the opaque sword
  and bed use the viewer and room point lights. Both passes read the current
  device ambient. An opaque entity surface promoted to the standard-alpha
  queue therefore uses the scene's directional lighting path instead of
  baking in the selected room point lights before the deferred draw.
  - At the outdoor Life Stone bookmark in `0x7D64000D`, stock draws the three
    opaque supports (`0x01000D00`, `0x01000D02`, `0x01000D06`) before the
    rotating inner mesh (`0x01000CFA`, surface `0x080011DE`). Both passes use
    clockwise culling and strict LESS. The inner mesh uses ordinary
    source-alpha/inverse-source-alpha blending, with alpha test and depth
    writes disabled. The nearby rotating portal's `0x010001EC` triangles
    use that same deferred state. Its `0x0100168B` clipmapped section also
    culls clockwise while retaining alpha testing and depth writes.

## Observation inputs

### Retained indoor actor fog

- The indoor traversal retains the fixed-function range and colour from the
  retail RenderDeviceD3D. Entering an enclosed cell does not choose a new fog
  range. One pair of held actor draws used white from 0 to 1000 m. After an
  outdoor visit, an opaque actor in the same room used 0xFFC3C8DC from 150 to
  1500 m, including after setting the same clear group and day phase. The
  same colour and distances were present in the device cache during sim-only.
- The renderer pointer is at 0x870340. Its logical fixed-function enable byte
  at +0x4BC is the result of the user and system gates in SetFFFogEnable
  (0x5A3F90). GetFFFogEnable (0x5A1560) reads this byte. SetFFFogProperties
  (0x5A4080) packs the colour to encoded D3D9 bytes from the floating-point
  RGBA cached at +0x4AC and stores the start at +0x4C4 and end at +0x4C0 in
  metres. Publish these values with the paired actor snapshot.
- For a mesh surface, SetSurface (0x59D520) suppresses fog when logical fog
  is off or the surface sets bit 0x10000 (additive). It sets the temporary
  alpha disable independently at 0x5A4040. Use the current surface bit and
  logical enable, since the temporary byte can describe the previous draw.
  Ordinary actor draws use linear vertex fog from eye-space range and mix
  the encoded RGB after texture modulation.

### Pose and appearance

| Per entity | Per part | Per changed surface |
| --- | --- | --- |
| Object and Setup identity, origin, current cell | Slot, final simulation pose, effective mesh scale | Part and surface slot, replacement SurfaceTexture DID |
| World draw eligibility | Draw state, applied GfxObj, composed palette | |

The existing animation-part channel publishes a retained suffix during active
playback and the whole pose during held playback. Its missing prefix is not a
set of hidden parts. The existing texture-override channel drops the part
index, and the close-range swap identity can differ from the applied GfxObj.
Keep those contracts for their existing readers. An entity draw source needs
final poses and part-specific appearance independent of those flattened views.

### Native entity inputs

The native client publishes appearance under the world snapshot lock. Its
render consumer pairs that appearance with the same world frame index and
reads the entity parts from the player's Portal DAT. Setup slots define mesh
identity and the three part-scale components. A direct GfxObj is a single slot
at the object origin. The native playback cursor selects the DAT animation
frame; its integral frame index selects the held part pose. Parts without a
frame use the selected Setup placement and fall back to placement zero.
Compose the local offset and rotation with the native root frame, scaling the
offset and the mesh by the object's scale.

Apply the authoritative part substitutions before selecting the render degrade
chain, and match texture substitutions by part index and the first mesh's
bound source texture. Apply the composed palette on eligible indexed surfaces.
The paper doll uses the same native meshes and appearance, then places them in
the doll's held animation. The native inventory projection publishes the
player-description heritage and aetheria values through the shared inventory
traits policy. Heritage selects the doll's held animation and camera.

The native collision scene supplies the registered shadow cells, paired with
the active object's instance and pose cell. An outdoor registration admits
the outdoor pass as well as any registered rooms. Door registrations go
through the existing entrance-room selection. The root's pose cell stays the
coordinate reference in every admitted room.
