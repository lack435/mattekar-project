# Animation DAT records and sequence advance

[Motion table selection](motion-tables.md) builds the animation list and
returns the number of link animations requested by each motion. This
note covers the animation data and how the runtime consumes the list.

## Animation DAT record (0x03)

`CAnimation::UnPack` (VA 0x520660, cursor after the leading DID) reads
u32 flags, u32 part count and u32 frame count. Flag 0x01 adds one root
transform per frame before the per-frame data. Retail keeps bit 0x02 as
metadata. A transform is three f32 origin components (x, y, z), then four
f32 orientation components (w, x, y, z). The core keeps the DAT axes and
quaternion order.

For each animation frame, `AnimFrame::UnPack` (VA 0x5203F0) reads one
transform per part, a u32 hook count, and that many hooks. Hooks are
appended in file order (VA 0x527540). Each hook begins with u32 type and
i32 direction. The payload lengths from the hook formats are below.
Padding up to the next four-byte boundary follows each payload.

| Payload bytes | Hook types (numeric values) |
|---:|---|
| 0 | Noop (0), AnimDone (4), DefaultScript (17) |
| 4 | Sound (1), SoundTable (2), Ethereal (6), DestroyParticle (14), StopParticle (15), NoDraw (16), DefaultScriptPart (18), SetLight (25) |
| variable | ReplaceObject (5): u8 part, then a packed known-type id of one u16 or two u16s if the first has bit 15 set (VA 0x6854F0) |
| 8 | Scale (12), CallPES (19), TextureVelocity (23) |
| 12 | Luminous (8), Diffuse (10), Transparent (20), SetOmega (22), TextureVelocityPart (24) |
| 16 | TransparentPart (7), LuminousPart (9), DiffusePart (11), SoundTweaked (21): wave, probability, priority, volume (VA 0x528380) |
| 28 | Attack (3), an AttackCone (VA 0x527C60) |
| 40 | CreateParticle (13), CreateBlockingParticle (26) |

The bounded reader preserves the payload bytes and excludes padding.
Unknown hook types have no length field and make the record invalid.
Incomplete or wrong-type records reset the result.
The unpack dispatch (VA 0x527DD0) consumes the header for type 4 but
returns no hook object. The core preserves the header and skips it
during playback. Retail's synthetic AnimDone is supplied by the
sequence, not by a DAT hook object.

## Cursor and hooks

For each visited sequence node, `CSequence::update_internal` (VA
0x5261D0) adds elapsed seconds times the signed frame rate to the double
cursor. A positive step crosses frames from the old floor up to but
excluding the new floor. A negative step visits them in descending
order, again excluding the new floor. When a step passes a clip
boundary, clamp the hook endpoint to that clip's nearest integer bound.
The boundary frame itself is therefore excluded when departing across
either end. A zero step runs no frame hooks.

`CSequence::execute_hooks` (VA 0x525430) queues hooks of direction zero
or the current direction (+1/-1) in frame/list order. At a clip boundary
the update also queues a synthetic AnimDone hook when the head is
different from the cyclic node (for example, queued links remain).
Cleanup happens after the whole tick, so multiple crossings in one
tick can each enqueue a completion signal even after reaching the loop.

Carry excess time into the next node. For forward frame motion its
numerator is cursor minus high minus one, and for backward frame motion
it is cursor minus low, with the sign of the overrun preserved. Divide
by the old rate unless its magnitude is at most 0.0002f. The direction
of *elapsed time* determines the neighbor (VA 0x525EB0), independently
of the rate sign. Forward time selects next or wraps to the cyclic node,
and starts at that node's starting cursor. Backward time selects previous
or wraps to the tail, and starts at its ending cursor. In the engine's
ordinary nonnegative time flow, a reverse-rate clip therefore plays
backward through its frames and still advances to the next list node.
An exact forward overrun of zero still enters the next node. A zero-rate
node stays where it started. After the tick, retire completed nodes
ahead of the current node (VA 0x525740). Nonfinite rates or elapsed times are outside a supported
simulation tick. The core leaves the cursor in place when they occur.

Root transforms are decoded for the physics consumer. Cursor and hook
advance can run independently of the caller's position integration.

## Sound hooks

The three sound hooks play through the SoundManager's positional path. That path is
the attenuation and pan in physics-messages.md "0xF750 SoundEvent", measured from the
object's position:

- `SoundHook::Execute` (VA 0x527620) plays its wave by id at the volume preference's
  full level, with no probability gate.
- `SoundTableHook::Execute` (VA 0x5276B0) plays a sound type through the object's
  SoundTable. The table entry's own probability and volume apply, not a caller's.
- `SoundTweakedHook::Execute` (VA 0x527680) plays its wave at its own probability and
  volume. The SoundManager drops its priority.

The native session collects these from the player's and the other objects'
advances. After each movement frame it publishes them into the same sound ring as
server sounds (#5848).

## Terminal part translucency

`TransparentPartHook::Execute` (VA 0x5278C0) passes the part, start, end
and duration to `CPhysicsObj::SetPartTranslucency` (VA 0x512200). The part
setter (VA 0x50F140) compares the new translucency to exactly 1.0. On that
value it sets bit 0 of the part's draw state and returns before storing the
new translucency. A later value below one clears the bit and stores the
value again. The setter leaves both fields alone while the owner is cloaked.
Keep the last stored translucency while the part is undrawn.

The bridge counts `NODRAW_DS` for each non-null part. Publish object NoDraw
when every live part is undrawn, independently of server state and the
separate explicit NoDraw animation hook. In Holtburg, using the monument's
one-part leaf left the last translucency sample below one and parked the
leaf undrawn at the end of its ramp. The exact last sample depends on the
update cadence.

On the Holtburg Pedestal Weak Spot (Setup `0x02000D55`), opening and
closing use part-0 `TransparentPart` hooks. The authored ramp lasts
approximately 0.267 seconds in each direction. Stock recordings show
intermediate levels on both edges before the object settles open or closed.
Original View uses the native movement sample's per-part draw value, paired
with the same world frame and instance. A terminal hidden part is omitted
while visible siblings keep their own base or animated translucency.

Returning to the pedestal after crossing can recreate the leaf while it is
still ethereal. The part fade and collision are distinct. Stock sends a second
Use to close the ethereal fixture after return. That Use is acknowledged with
UseDone success and SetState clears Ethereal. The transition sweep qualifies a
closed pedestal only when it is visible and solid.

## Motion completion

`MotionTableManager::add_to_queue` (VA 0x51CB10) enqueues each accepted
motion's command and authored transition count, including zero. Successful
stops and initialization enqueue Ready. A new redundant pending style
or non-modifier cycle can clear the newer entries' counts and remove
that many links immediately before the cyclic tail (VAs 0x51CA20,
0x51C7D0, 0x5257E0). Skips over entries with zero links do not form a
barrier for cycle lookup. A nonzero style, modifier or action is a
barrier for cycle lookup, and a nonzero cycle, modifier or action is a
barrier for style lookup. When the removed link was the active node,
the cyclic node becomes current at its start.

`MotionTableManager::AnimationDone` (VA 0x51C810) increments its
unsigned counter when a pending motion exists. It drains all queue
heads whose link count is at most that counter, subtracting their counts
and preserving FIFO order. Each action completion also pops the oldest
action. When the queue becomes empty any surplus counter is discarded.
Each synthetic AnimDone hook supplies one signal.
The per-tick UseTime flush (VAs 0x51CB00, 0x51C900) drains leading
zero-count motions without consuming a link. Exiting or dropping links
(VA 0x51CAD0) reports queued motions as unsuccessful in FIFO order.

The core emits motion-done records for the consumer. In retail the
physics object forwards each result through MovementManager to its
interpreter (VA 0x528AD0). The latter pops one pending input motion and,
for an action, clears the first raw and interpreted actions and unsticks
the object. The queue can retain other motions after a single result.
