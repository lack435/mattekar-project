# Stage 3 retail physics observations

The diagnostic observation stream pairs retail's published world poses with the
raw message ring. The bridge writes observation batches in world-frame order.
The message watermark is the raw ring epoch and last committed message sequence
at the start of the object census, before the bridge samples any pose. A bridge input applied after publication belongs to the
next frame. The two streams use the same retail Timer::cur_time clock. A queued
message can precede its dispatch, so the watermark is a record-order boundary.
Keep partial attaches, dropped records and skipped bridge frames visible when
judging the comparison.

The observation mapping is per bridge instance and independently versioned.
The reader owns the named mutex ending in `.Reader` for the lifetime of the
capture and requests observations with a renewable lease. With no reader lease,
the bridge does not copy rows or record input events. Each frame may span several
ring records; its batches carry the frame index and row range. Compare only
complete frames and preserve the raw records for local replay.

The editor renews the lease independently of its game-thread drain. Across a
game-thread stall the writer can keep producing records up to the ring's
capacity. The game thread still drains, validates and writes the capture.
Release the heartbeat before unmapping the ring or releasing the reader mutex.
An overflow or a real gap ends the capture and remains visible to replay.
To start another capture on the same writer, turn `ac.PhysicsShadow` off for
a tick and then back on. A fresh capture requests its own startup state.

## Retail source fields

The objects, cells, and landblock-local positions are from the bridge's ordinary
object walk. The same walk reads CPhysicsObj transient state at offset 172.
Bit 0 is contact, bit 1 is on walkable ground, and bit 3 is water contact. The contact plane at offset
304 and its cell at offset 320 are meaningful when contact is set. See
[the object layout](../offsets/struct-layouts.md#cphysicsobj--size--376-bytes)
and [the transition notes](sphere-transition.md). A parented object is not an
independent update. The observation includes the parent and cell-presence
predicates so the caller can account for exclusions.

Motion uses the ordinary interpreted bridge fields. The animation sample includes
the original double cursor as well as the animation ID and cyclic bit.
Retail resolves the discrete frame by flooring the double cursor.

The modern bridge movement path records its successful local calls to
ACCmdInterp::SetMotion (VA 0x58C140) and CPhysicsObj::set_heading (VA 0x514C60).
The bridge's hold-run and jump inputs have distinct records. These input
observations cover the bridge drive path. Actions injected by another input
producer require a separate observation before counting those scenarios.

## Physics clock

The world update in `CPhysics::UseTime` (VA 0x50A420) runs when the difference
between `Timer::cur_time` (VA 0x8379A8) and the previous world update
(VA 0x842BB0) reaches the double interval at VA 0x842C08. The live probe
matched 195 advances of the saved world clock and observed all object callbacks
inside the gated update. The world tick record is written before its callbacks.
The object update (VA 0x516810) and static animation pass (VA 0x5148F0) each
subtract the object's saved double clock at +0xD8 from the current timer. Their
timing records carry both clocks and distinguish the two callbacks. The object
update uses the [per-object quanta](object-update.md#clock-and-activity). The
static animation pass waits at least 1/30 second and advances its sequence once
for elapsed times up to two seconds.

A successful world entry (VA 0x516C70) or inactive-to-active edge (VA 0x510710)
records the preceding or executing world tick, the object's saved time, and its
current animation clip, double cursor, bounds, rate, and cyclic bit. When
activation occurs inside an object update, the activation comes first and the
update carries the reset clock that retail used. Replay seeds the first
activation cursor if its native clip matches, then advances the native
sequence from its own state. Ongoing pose samples are comparisons.

## SmartBox event order

`Client::UseTime` (VA 0x411FA0) refreshes the retail timer at the start
of the frame, services the network, then calls `SmartBox::UseTime`
(VA 0x4554B0). The client initializer assigns queue 10 to SmartBox
(VA 0x411980). The SmartBox frame calls `CPhysics::UseTime` at VA 0x455547,
then dequeues and dispatches events through the SmartBox virtual handler
at VA 0x4555D3. The AC handler (VA 0x55A210) includes UpdateMotion,
UpdatePosition and the other queue 10 physics messages. A queue 10
admission with the same retail clock as the physics tick belongs to
the FIFO after physics. Queue 10 retains its order within that phase.
An admission from a previous frame is eligible before this tick.
Other queues have their own consumers and keep their recorded order.
World and per-object updates for a clock keep that phase open, including
same-clock activity edges from `set_active` (VA 0x510710). An explicit
world-entry observation from the event handler follows the phase and
applies after draining its message watermark. Input and publication
observations also follow the phase.

Applying a recorded local input updates the published playback cursor
immediately, including frame zero of a start or stop link. A publication
between that input and the next object callback shows the selected clip
at its current cursor. Only the recorded object callback advances time
and movement.

In the dungeon-entry window, the MoveTo is admitted at the tick clock
and the first publication shows the turn at its initial cursor. The
next update advances it. An unconditional delay inside the MoveTo
manager changes older admissions too, including the tavern and
follow-peer moves. Live shadow and file replay both have the admission
queue and clock in each raw record, so both can order this phase before
passing the bytes to the same predictor.

### Native session frames

The native worker advances physics at least 1/30 second apart, matching
retail's CPhysics::UseTime (VA 0x50A420, interval at VA 0x842C08). The
transport poll keeps its independent 25 ms ceiling. The session admits messages
as transport delivers them. A queue 10 message admitted while in world is
assigned to the next physics service pass. That pass samples the monotonic
clock, advances the existing motion, then dispatches its admitted messages
in FIFO order with the same clock. A message admitted after that pass belongs
to the following one. A later wake runs a single pass at the sampled clock.
World entry and other queues still dispatch when transport delivers them, except
a UI message (queue 9) that arrives while queue 10 messages wait: it joins them
and is handled in arrival order after the same pass. In retail
`UIQueueManager::UseTime` (VA 0x55E050) also runs once a frame, called by
`gmClient::UseTime` (VA 0x4017C0) before `Client::UseTime` reads the network. An
item's queue 10 update and its queue 9 removal that arrive together are
therefore handled update first; the other way round the update puts the removed
item back in its container ([shadow state](shadow-state.md)). A session that
stops its physics passes (a confirmed logoff, a close, an ended connection)
hands over what waits at once.
The native socket cutoff and the retail observer's recorded admission clocks
both apply the same queue and frame rule.

## Capture-start state

An object can already be active when the observation reader attaches. Its
earlier activation and ticks are absent even if the raw ring still has the
login backlog. The reader requests one startup snapshot per lease. The bridge
writes the first complete in-world publication as a startup batch instead of
an ordinary frame. It captures the current world tick and a row per object
in the census. The row carries the observed motion, animation identity,
exact cursor, clip bounds, rate, cycle marker and saved per-object update clock.
The startup batch and next ordinary publication use consecutive frame indices.

Version 4 also snapshots the target manager's last periodic check on each
resident object, including the local player and managers with no current
observers. The retail target-manager pointer is at CPhysicsObj +0x124
(VAs 0x50F800 and 0x50F8D0). A nonnull manager stores the last check as
float64 at +0x10 (VAs 0x51AF50 and 0x51B5C0). The initial value can be
zero before its first check. A presence flag distinguishes zero from a
missing manager. The saved value is on the source physics substep clock.
The v4 live ring has its own mapping name.

Replay applies the ordinary packet and tick prelude and initializes its
existing clips and available sender clocks from this batch. It seeds the cursor only when its clip
identity, bounds, rate, and cycle agree. It compares later publications
without further phase corrections. Clip-selection differences remain
observable after startup, and the startup publication itself is excluded
from the comparison.

## Local capture

Run `py -B -m stack.physics_shadow_capture --instance N --seconds 60 --record out/stage3.apsc`
after the selected bridge has opened its mappings. If capture starts after
world entry, the raw ring must still contain the login backlog. The capture
keeps the inbound payloads, the outbound sequence markers,
and the physics records. It omits outbound payloads. Preserve the capture locally.

The little-endian file starts with the four bytes `APSC` and a uint32 version
(currently 4). Each record has a uint32 epoch, uint32 sequence, uint32 payload size,
uint8 direction, uint8 reserved, uint16 queue id, float64 retail time, and the
payload. Type 1 is inbound, type 2 is an outbound marker, type 3 is a frame
batch, and type 4 is a local input. Version 2 adds the world tick (type 5),
object callback (type 6), and activation (type 7). The corresponding ring owns
the epoch and sequence. A reader applies raw records up to each physics
record's raw epoch and message sequence. Run comparisons on complete frame
batches only. Version 1 captures use the publication clock for replay.
Version 2 captures use recorded ticks without a startup snapshot.

Version 3 adds type 8. Its frame batch header appends a uint64 world tick.
Each ordinary object row appends a float64 saved clock, float32 playback
rate, int32 low frame, int32 high frame and a zero uint32. It can span
multiple records with the same frame index and tick. A version 3 capture
requires one complete startup publication.

Version 4 keeps the 48-byte type 8 header and the full 104-byte version 3 row
as a prefix. It appends a float64 last target-manager check, a uint32 flags word
(bit 0 means a target manager was present), and a zero uint32. When the flag
is clear the appended clock is zero. Ordinary rows and all older record types
keep their layout. Readers select the startup row size from the file version.

The three timing payloads start with a uint64 world tick, uint32 raw epoch,
and uint32 raw sequence. The world payload ends there. The object payload
adds a float64 previous clock, uint32 object ID, and uint32 flags (bit 0 for
the static callback). The activation payload adds float64 saved clock and
cursor, uint32 object and animation IDs, float32 rate, int32 low and high
frames, and three uint32 words for playback flags, activation flags (bit 0
for world entry), and zero padding. The record header time is the outer
client clock. Callbacks without an object ID have no corresponding replay
object. They do not emit a per-object record.

A final type 255 record contains eight uint32 loss counters in order: partial
raw attach, raw laps, raw epoch changes, raw producer drops, physics laps,
physics epoch changes, physics producer drops, and skipped or incomplete frame
batches. A missing trailer or any nonzero counter marks an incomplete capture.
