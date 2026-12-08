# Original View particle passes

## Geometry and facing

The native simulation owns each occupied slot, its unscaled frame, scale and
diffuse material alpha. An emitter has a child physics object with a part
for each occupied slot. Use the hardware GfxObj. Keep the slot order inside
each emitter, and respect the child's visibility and the part's no-draw
flag. An occupied slot can be hidden while its emitter is degraded out.

`CPhysicsObj::UpdateViewerDistance` (0x511600) chooses between a distance
and heading shared by all the child's parts, and a heading measured to
each transformed GfxObj sort center. The shared case is selected with
horizontal child-to-viewer distance, then uses the full 3D offset. The
degrade selector (0x51EFC0) uses part distance divided by scale Z, with
retail's distance offset and bias. Equality with a threshold advances
to the next level. The selected level supplies both the mesh and the
facing mode.

Facing mode 1 preserves the simulated frame. Mode 2 points local AC +Y
from the viewer toward the selected center and constructs a zero-roll
frame. Modes 3 through 5 preserve the local X, Y or Z axis respectively.
They aim the preceding cyclic axis at the heading projected into its
rotation plane. A projected direction shorter than 0.0002 leaves the
frame alone. At a center within 0.0002 m of the viewer, use world +Z
as the heading. Reflect AC Y when converting the frame to UE.

## Render policy

Retail's world degrade policy is adaptive. Each frame `Render::CalcDegLevel`
moves a level by frame timing, clamped to [-1, 1]. `Render::SetDegradeLevelInternal`
(0x54CFD0) stores the level as the degrade bias and sets two shared-distance
thresholds from it: 25+17q and 16+8q metres below zero, 25+25q and 16+9q at
or above. The second is the particle threshold. The fixed level (-1 for
automatic) and the 50 m distance offset do not move with it. A retail client
rendering at the Shoushi parity bookmark settles at level 1: bias 1, particle
threshold 25 m (625 m squared). A hidden client that skips its render span
settles at -1 (8 m).

### Config preference mapping

The stock Config page edits three independent inputs through its live draft.
`Render.AutomaticDegrades` selects the source of effective bias. When on,
the bridge reads the adaptive bias (VA `0x86731C`). When off, it reads
`Render.GraphicsPerformance` directly (-1 for Speed, +1 for Detail, VA
`0x867318`). `Render.DegradeDistance` is the world distance offset in metres,
0 for Close and 100 for Far (VA `0x81FC68`). The normal-world force-highest
flag and fixed level come from independent state. In the cases below the
policy was valid, force-highest was clear, and fixed level was -1.

The shared particle threshold is a separate cache (VA `0x86C208`) derived from
the last adaptive level by `SetDegradeLevelInternal`. Switching to manual
bias leaves that threshold at its last value. The distance slider changes
the offset without changing the cached threshold. In the hidden stock
fixture at Sanamar, after the adaptive bias settled at -1, the published
policy gave these values without clicking Apply:

| Automatic | Graphics Performance | Degrade Distance | Effective bias | Particle threshold (m squared) |
|---|---:|---:|---:|---:|
| Off | -1 | 0 | -1 | 64 |
| Off | +1 | 100 | +1 | 64 |
| On | +1 | 100 | -1 | 64 |
| On (Reset) | 0 | 50 | -1 | 64 |

The native backend represents retail's settled rendering state without
depending on the timing of a particular UE frame. It uses the settled
adaptive level +1 and its 625 m squared particle threshold. The option
selects that level or the manual bias, and the distance slider supplies the
offset. Manual bias and distance never change the threshold. The stock
bridge continues to publish the actual adaptive level and cached threshold.
Native Config drafts update the next in-world policy snapshot. Reset and
leaving Config restore the saved values. Apply saves them to the existing
`UserPreferences.ini` keys and subsequent frames use those committed values.
`ac.ParticleNativeStats` reports the policy the native effects consumer reads.

Without a valid policy no emitter takes the shared case and every degrade
selects the first level, including Original View's scenery, whose ordinary
threshold is recovered from the particle one (`original-view-rendering.md`).
At the Shoushi static bookmark that drew 1,133 static parts instead of
retail's 645, mostly the skyline trees. The sky's emitter children are about
126 m from the Shoushi camera horizontally, beyond either threshold, so all
their cards face the viewer from the emitter, as retail's do (issue 5840).

## World cells

`CPhysicsObj::ShouldDrawParticles` (0x510930) bypasses admission for
examination objects. For world particles it requires the emitter child
to pass its distance cap, have an actual cell pointer, and be in a cell
admitted to draw. The cached cell ID can outlive the actual pointer.
`ParticleEmitter::UpdateParticles` (0x51DCB0) uses that result to hide
the child and advance the emitter. Persistent slots can remain present
while hidden. The existing native census distinguishes occupied, hidden,
and missing slots.

The native backend uses the streamed cell membership for its local DAT
fixture programs. An EnvCell needs its room data and a live actor from a
completed stream build. A fully realized exterior block admits its 64
landcells while the overworld is present. The Effects tick reads the prior
streamer tick from the same world and accepted teleport, then wakes
programs when the membership changes.
The retail-backed path uses the paired bridge cell census above.

### Scripts on unplaced clothing

In rendered stock Arwic, Impenetrability I on the player dispatched script
type 142 to the player and both worn clothing items. All three physics-script
calls returned success. The Shirt and Wide Breeches objects each had no
physics parent, cell ID zero, a null cell pointer, and origin (0,0,0); the
player had an actual Arwic cell. A successful script call on those clothing
objects does not admit their particles to the world draw.

Native keeps these requests in its raw script history. Contained clothing
(item type bit `0x4`) with neither a world cell nor a physics parent has no
world presentation owner, so its presentation ticket is skipped explicitly
instead of timing out while waiting for an actor. This does not retarget the
effect to the wearer. Placed clothing, physics attachments, and other item
types keep the normal particle-consumer path.

## Placed world-object programs

The Shoushi inn portal (Setup 0x020001B3) runs default script 0x3300067A.
Its first CreateParticle hook attaches emitter 0x320002CD to part 0 at
(0, 0, 0.15) m. That part has a 60-frame, 15 fps loop (0x03000235).
The emitter uses hardware mesh 0x010016C8. The second hook, for
0x320002D6, has only a software GfxObj and does not create an emitter in
the hardware path. A placed burning candle (Setup 0x02000BE9) starts
0x32000665 through its default script 0x33000C07. Its part-0 hook is
(0, 0.25, 0.6) m, with hardware mesh 0x01001689.

On the native backend, an admitted placed world object runs its installed
Setup default program with the same queue and slot simulation used by DAT
fixtures. A live rig supplies the part transform when it has one; a
static placement uses its Setup frame. Keep the program across view and
rendition switches. Use its occupied slots for Original View and use
their drawable hardware material for the Remastered portal replacement.
One program owns a world object's default emitters within an object and
actor lifetime. It retires with the owner, and a hidden or unadmitted
cell does not produce a card. Original View collects occupied slots from
the retained census on either backend, then adds native placed-program
slots to the same cell lists before depth sorting.

At the Shoushi scrivener bookmark in cell 0xDB550103, the retail census
attributes the occupied portal-window cards to a stationary creature
placement in upstairs cell 0xDB550106. Its Setup 0x0200196F directly
declares default script 0x33001256. The retail event stream records all
five time-zero creates from that script: two each of 0x320009CE and
0x320009CF on part 16, and one of 0x320009D0 on part 0. Each passes
requested emitter ID zero and receives a separate persistent slot group.
The children and visible parts belong to the upstairs cell. The held
ground-floor camera drew 50 sections from the retail-backed census.
Stationary creature placements with an installed Setup default script
use the same native placed program as other resident world objects.
Keep the creature's part frames and the cell window for its own cards.

## Wielded item programs

For the Flaming Scimitar (Setup 0x0200053B), the installed default script
0x3300034D creates three 0x3200026E emitters at (0, 0, 0.2), (0, 0, 0.4),
and (0, 0, 0.6) m and one 0x32000270 at (0, 0, 0.2) m. All four hooks
name the weapon's part 0. The resting part frame (placement 101) is
rotated relative to the blade's wield placement. The part frame, followed
by the hook offset, determines the emitter origin.

In the stock Shoushi witness, the held scimitar used placement 1. All
four slots reported the same part frame, about (0.027, 0, -0.013) m
relative to the weapon root with identity rotation. The Frost War Axe
and Hammer of Lightning reported eight and two emitters respectively,
also on their own part 0, about (0.028, 0, 0) m from the weapon root.

The native program uses the published child placement and its corresponding
part frame for both local and remote wielders. An object, actor host,
wielder, holding location, or child placement change ends the old program.
The next admitted wield starts the Setup's default program. An animation
DefaultScriptPart for that same default resolves to the child and completes
its presentation ticket without starting a second particle program for the
mount. Explicit script requests still run. A view switch keeps the program.
Original View uses the client child frame, while
Remastered seats the same local part frame on the drawn weapon. The
census carries the part before the hook so the element replacement can
solve its position with the same emitter identity as the retail backend.

## World particle draws

The part enters the draw through its cell's shadow-part traversal
(`RenderDeviceD3D::DrawPartCell`, 0x5A18B0). Indoor draws use that
cell's portal windows. The measured portal cards enter the second
deferred list and are drawn by the final `FlushAlphaList(0)` after
`PView::DrawCells(0)`. Room shell depth still occludes the cards. See
[the indoor particle trace](original-view-indoor.md#live-portal-particles)
and [the batch queues](original-view-rendering.md#samples-depth-and-alpha).

The short Flame Bolt impact card (emitter 0x32000177, GfxObj
0x01000FBF) follows the deferred world route. The native trace attributed
its six held draws to the alpha flush, farthest to nearest in view depth.
Surface 0x080000E6 is Base1Image with Alpha. Its source and destination
factors are SRC_ALPHA and INV_SRC_ALPHA, and stage zero multiplies
texture alpha by diffuse material alpha. The device keeps world fog and
LESS depth testing, disables both depth writes and alpha testing, and
culls clockwise faces. The sampler clamps both axes with anisotropy 16
and linear magnification and mip interpolation. It uses the 64x64
A8R8G8B8 image at 0x060038AF. Its UVs span the unit square. A hit
splatter's card (GfxObj 0x010014E3's single triangle) spans U 0.69 to
2.31 and V 0.90 to 1.90 and shows its blob only under wrap; Original View
clamps a card inside one tile and wraps one that leaves it, the rule it
uses for placed clip-maps (#7430). Keep these alpha-over cards in world depth
order within their cell. Additive portal cards use the same depth test
with fog suppressed, and are occluded by their room shell.

The Training Academy fountain (Setup 0x0200027B, cell 0x860201B0) uses
two additive card batches. Both use SRC_ALPHA/ONE with sRGB sampling
and writes disabled, and modulate the texture by fixed-function vertex
lighting. Their diffuse and ambient material RGB are white. The bubbles
(emitter 0x32000227, GfxObj 0x010016C0, surface 0x080001EE) have zero
RGB emissive. The other batch (emitter 0x3200000B, GfxObj 0x0100173E,
surface 0x0800003F) has full RGB emissive. At these draws the device had
enclosed ambient 0xFF333333 and one directional light, with no local
point lights. The torch and portal control cards and the Flame Bolt
impact also report full emissive. Carry the world ambient, directional
light and authored emissive into each card's vertex colour instead of
replacing that colour with white. The blend factors and opacity remain
independent of the lighting.

Retail preserves the prepared landcell order in the alpha flush. Its
landblocks choose their cell order around the cell nearest the viewer
(`CLandBlock::calc_draw_order`, 0x531040). Emulated outdoor particles follow
the current landscape traversal: descending landblocks and ascending cell
IDs within each block, with far-to-near particle depth order in each cell.

Keep the native A8R8G8B8 card channels straight through sampling. The
developer Original View sky bake supplies an uncompressed BGRA8 variant.
Its flipped top level matches the source bytes and its lower levels
average the straight channels. The ordinary particle cache remains the
texture source when the optional Original View archive is absent.

## Before-landscape sky

`GameSky::Draw(0)` (0x507A50) starts before landscape, in increasing
sky-object slot order. It draws each admitted root and recurses through
its children (`CPhysicsObj::DrawRecursive`, 0x511760). The pass sets
depth comparison ALWAYS and disables depth writes. Clear group 0
disables fog in this pass. Normal world depth and fog are restored on
return.

At the Shoushi exterior control, slot 5 holds Setup 0x02000714 with
object ID zero. Its default PhysicsScript 0x330007DB starts emitters
0x32000455 through 0x32000457. Each emitted three visible parts with
hardware GfxObj IDs 0x01001A61, 0x01001A62 and 0x01001A63 respectively.
Those nine draws occurred after the dome and moving cloud and before
landscape. The depth buffer was disabled on the device, with comparison
ALWAYS and writes off. Clockwise culling was active. Both texture axes
clamped, with anisotropic minification (16x), linear magnification and
linear mip filtering. Stage zero modulated both texture and diffuse
alpha, then the blend operation used SRC_ALPHA and ONE. All nine parts
shared the viewing heading measured to their emitter children, at
(0, 0, 250) m in the held landblock.

Observe the sky roots under the paired world frame seqlock. Preserve their
child and part order and pass their native poses into the same facing and
degrade policy used by world particles. Put them in the immediate sky
draws so opaque landscape can cover them. The developer sky archive
includes geometry and textures reached from the sky scripts' particle hooks.

The sky draw normally refreshes the anonymous children's viewer distances
before drawing them. Freshly realized emitters had FLT_MAX in those fields
while the world draw was suppressed, even though their cells admitted draws.
The draw substitute applies retail's recursive viewer-distance update to
the sky roots with particle managers. A live probe reduced the first
child's distance to 261.322 m and the next census contained all nine rows.
