# UI paper doll: the Inventory window's figure

How the 2015 client draws the character figure in the Inventory window (layout `0x21000024`, owner
`gmPaperDollUI`): which object it draws, in what pose, from which camera, under which light, and onto
what. The figure fills the viewport element `0x100001D5` (`UIElement_Viewport`, type `0xD`, 224 x 214);
the button `0x100001D6` (100 x 214 at 51,0 inside the doll area) over it takes its clicks and drops, and
its hidden child `0x1000046D` is the drag-over mark. Window art, lists and slots are in
[ui-panels.md](ui-panels.md) and [ui-items.md](ui-items.md). Original View implements this note in
`AcOriginalView::FPaperDoll` (`AcOriginalViewPaperDoll.h`) through the entity path, with the pose
from `FAcRetailUiLibrary::FindPaperDollPose`.

Space below is AC frame space: +X right, +Y forward, +Z up. A frame with identity rotation looks along
+Y with +Z up; heading `h` degrees gives the forward vector `(sin h, cos h, 0)` (`Frame::set_heading`,
VA `0x536B80`).

## The object

`gmPaperDollUI::RedressCreature` (VA `0x4A3F30`), the first time it runs with a player, clones the
player's physics object with `CPhysicsObj::makeObject(CPhysicsObj*)` (VA `0x514FB0`) and adds the clone
to the viewport's private scene (`CreatureMode::AddObject`, VA `0x4557F0`), in a private empty cell at
the default placement frame. The clone keeps the player's setup, part-array scale, per-part physics
parts and palettes, and translucency. It is made once and redressed after: every redress ends with
`CPhysicsObj::DoObjDescChangesFromDefault(clone, the player's visual desc)` (VA `0x510480`), so worn and
wielded visuals come only from the player's ObjDesc. A redress follows `PostInit` and the notice that
the player's ObjDesc changed (VA `0x4A46C0`).

- **Heading** `191.3679` degrees (float bits `0x433F5E2F`), set once through `CPhysicsObj::set_heading`
  (VA `0x514C60`): forward `(-0.197, -0.980)`, the figure facing the camera turned 11.37 degrees toward
  the viewer's left.
- **Position**: the origin of the private cell; the doll code never moves it.
- **Pose**: `CPhysicsObj::set_sequence_animation(animation, clear 1, low frame 1, framerate 0.0)` (VA
  `0x5101C0`) holds **frame 1** of one animation, static. The animation is the data id enum-to-id map
  category 7 names for `0x10000005` (constructor, VA `0x4A4430`); `gmPaperDollUI::UpdateForRace` (VA
  `0x4A4240`) replaces it with `0x10000011` for heritage 12 and `0x10000013` for heritage 13.
- **Parts**: each part's frame is the object frame combined with the held animation frame's part frame,
  its origin first scaled by the part-array scale (`CPartArray::UpdateParts`, VA `0x519C20`, through
  `Frame::combine`, VA `0x519B00`): origin `R_obj (s * o_part) + o_obj`, rotation `q_obj * q_part`.

## Camera and projection

The viewport is a `CreatureMode` with its own camera, lights, ambient and field of view
(`CreatureMode::InitializeScene`, VA `0x452360`).

- `PostInit` (VA `0x4A56D0`) sets the camera at **(0.12, -2.4, 0.88)** with no rotation: it looks along
  +Y with +Z up. `UpdateForRace` moves it by heritage (quality `0xBC`; jump table at VA `0x4A4404`); a
  heritage outside 6..13 leaves it as it was.

  | Heritage | Camera |
  |---|---|
  | 6, 7 | (0.12, -3.0, 0.88) |
  | 8 | (0.12, -3.4, 1.0) |
  | 9, 12, 13 | (0.12, -3.4, 0.88) |
  | any other | (0.12, -2.4, 0.88) |

  There is no fitting to the figure's bounds; the clone's own scale is all that changes its size.
- **Field of view**: `CreatureMode`'s constructor (VA `0x454430`) sets 45 degrees (`0x3F490FDB`) and the
  doll never asks for the game's, so `Render::SetFOVRad(0.7853982)` (VA `0x54BEE0`) sets near 0.1 and
  builds the standard left-handed perspective with **45 degrees vertical** over the element's own aspect
  (the viewport is set with the exact-aspect flag, `RenderDevice::ComputeAspectForViewport`, VA
  `0x54FD60`). Far does not matter here.
- The device viewport is the element's rectangle (`UIViewportObject::Render`, VA `0x695F50`).

A point `(x, y, z)` lands in the `W x H` element at `px = W/2 (1 + (x - Cx) / (d t W/H))`,
`py = H/2 (1 - (z - Cz) / (d t))`, with `d = y - Cy` and `t = tan 22.5`.

## Lighting

- One directional light (`UIElement_Viewport::SetLight`, VA `0x46BE40`, from `PostInit`): white,
  intensity **2.0**, direction (0.3, 1.9, 0.65) normalized to (0.1478, 0.9358, 0.3201). The device light
  (`config_hardware_light`, VA `0x59BD40`) has diffuse colour times intensity, (2, 2, 2), no specular or
  ambient, and that direction as the way the light travels.
- Ambient **0.3 grey** (`CreatureMode` constructor), which the device takes through a byte: 77/255.
- `CreatureMode::Render` (VA `0x452A10`) switches the sun and every world light off for the doll and puts
  them back after.
- Per-part material lighting is the part's own, as anywhere else (`CPhysicsPart::SetLighting`, VA
  `0x50EED0`). The only change is the selection flash below.

## Background and drawing

- **No colour clear.** `UIViewportObject::Render` clears depth only (mask 4, depth 1.0), so the window's
  own art behind the viewport shows wherever the figure does not cover it.
- The figure draws straight into the back buffer during the UI pass: opaque parts with no blending,
  depth tested; translucent parts through the alpha list, flushed at the end of the doll draw. UI drawn
  after the viewport in the window's order (its button and the button's mark) draws over the figure.
- **Sharp mode** (`CreatureMode::UseSharpMode`, VA `0x4523D0`): while the texture filtering preference is
  below 2, every sampler's mip LOD bias is **-1.4** for the doll draw; at 2 the world already uses -1.4,
  and at 3 the doll keeps the world's. Original View samples as the anisotropic preference does
  (16x, no bias; [original-view-rendering.md](original-view-rendering.md)), so the doll draws with no bias.
- The figure is drawn again every UI frame while the viewport shows; the static pose makes that
  invisible.
- Original View prepares the complete figure while the Inventory page is closed. The page itself owns its
  equipment and backdrop, and the figure composites over it with transparent coverage. The renderer keeps the
  last complete figure while a new dress is loading, and publishes a new target only after its first draw
  reaches the render thread. If there is no complete figure yet, the equipment and backdrop show on their own.

## Slots, selection flash, clicks and drops

- The Slots check box `0x100005BE` shows the viewport and its button and hides the nine armour places
  while its attribute `0xE` is false, and the reverse while true.
- **Selection flash** (`BeginPartSelectionLighting`, VA `0x4A4FC0`; `UpdatePartSelectionLighting`, VA
  `0x4A46D0`): when an item the player wears, or the player, becomes selected, the parts it covers show
  luminosity 0.99 and diffuse 1.0 for 0.2 s, then luminosity 0 and diffuse 0.35 for 0.2 s, then their own
  lighting again. There is no hover highlight.
- **Clicks** sample a click-map image (enum `0x1000000C`, category 7) under the pointer for a body region
  (`GetPaperDollItemUnderMouse`, VA `0x4A4C90`). The image is sampled in pixels relative to the button's
  top left. Opaque blue, green, red, cyan, magenta, yellow, dark blue, dark green and dark red encode
  head, chest, abdomen, upper arms, lower arms, upper legs, lower legs, hands and feet respectively.
  Dark channels are 128. The native float comparison allows 0.0002 per channel, below one byte step.
  A colored region picks the outermost item worn there or falls through to the player; a blank pixel
  has no selection. A double click examines the pick and a drag can lift the worn item. A right click
  selects and examines the pick (observed on the stock client: the shirt over the chest, the player over
  a bare head).
- **Drops** on the button mark `0x1000046D` Accept (`0x10000040`) while the dragged item can be worn
  (`CPlayerSystem::AutoWearIsLegal`), Reject (`0x10000041`) when it cannot for no stated reason, and
  nothing (`0x1000003F`) on leave; a drop wears the item.

## Original View's drawing

The figure is a frame of its own through the entity path: the player's published parts with their
appearance (applied GfxObj, surfaces, palette and texture changes, scale), each placed by the held
frame at the doll's heading, seen from the heritage's camera under the one light. The target starts as
the window's art under the viewport rather than a colour clear, and is shown over the window at one
texel per pixel.

The retail Inventory surface reads the installed click map to route presses and drags to the inventory
actions. Selection applies the two-phase lighting to the chosen parts of the figure only. A figure
drop uses the same automatic-wear request as the native Inventory, and the authored drop mark has
its own surface above the figure.

The figure draws while the client publishes the player's entity parts; the viewport shows the window's
art while those parts are unavailable.
