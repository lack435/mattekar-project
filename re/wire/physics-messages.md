# Physics messages (SmartBox dispatch)

`ACSmartBox::DispatchSmartBoxEvent` (VA `0x55A210`; the switch over the message's first
u32) routes the physics family: 0xF745 CreateObject, 0xF746 CreatePlayer, 0xF747
DeleteObject, 0xF748 UpdatePosition, 0xF749 ParentEvent, 0xF74A PickupEvent, 0xF74B
SetState, 0xF74C UpdateMotion, 0xF74E VectorUpdate, 0xF750 SoundEvent, 0xF751
PlayerTeleport, 0xF754 PlayScriptID, 0xF755 PlayScriptType, 0xF7DB UpdateObject, 0xF619
(position plus movement), 0xF625 ObjDescEvent. A message shorter than 4 bytes is an error.

## Queue 10 opcode zero

Stage 1 observed 20 inbound queue-10 blobs with 28-byte payloads and a zero
first u32 alongside ordinary movement traffic. Queue 10 is assigned to
SmartBox by the client initializer (`0x411980`). Its dispatcher
(`0x55A210`) switches on that first word and returns `NETBLOB_ERROR` (3)
for zero without reading the remaining bytes. Movement takes the explicit
0xF74C branch.

The producer taps queue insertion (`0x542070`) after
`Indicator::SendBlobToQueue` (`0x54AD60`). This path copies fragment payload
bytes during reassembly (`0x54A580`) and finishes the blob before queueing
it. It does not synthesize a zero opcode for a UDP control packet. The
28-byte blob fits one fragment. The ring copies the blob payload as-is,
and the two readers observed the same shape without ring loss. This is a
queued payload which retail rejects without a game callback. The
sender's reason for emitting it is unknown.

The message tap excludes this exact inbound queue, length, and opcode
combination from the game-message ring. The rest of the bytes have no
defined layout. Other queues, lengths and opcodes remain visible.

## Object-instance prerequisites

SmartBox defers an instance-stamped DeleteObject, UpdatePosition, ParentEvent,
PickupEvent, SetState, UpdateMotion, VectorUpdate, position-plus-movement, or
ObjDescEvent when its object is missing or the event names a newer instance.
The instance comparison wraps at 16 bits. At exactly half range the smaller
numeric stamp is newer (VA `0x451B10`). The current instance can receive the
event and an older instance's event is discarded.

ParentEvent checks the parent's instance and also needs a child. It waits for
the parent if that instance has not arrived. Once the parent exists at that
instance, it can wait for the child. The wire carries a child position stamp,
which still has to pass the child's attachment check at delivery.

Retail appends blocked messages to an object's queue (VAs `0x451BD0`,
`0x514270`). Creating an object redispatches its queued messages in arrival
order after the descriptor has installed the object (VAs `0x454D20`,
`0x454BC0`). Dispatch checks both dependencies again. A ParentEvent whose
other object is still missing joins that object's queue after any messages
already there. The ordinary per-event timestamps are checked on delivery.
The physics and animation observers see each event at redispatch time.

The native reducer caps its pending list at 256 events and evicts the oldest
queued entry when it fills. It drops obsolete entries on dispatch and clears
the list on reset.

## 0xF747 DeleteObject

`CM_Physics::DispatchSB_DeleteObject` (VA `0x6AD600`) -> `SmartBox::HandleDeleteObject`.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF747 |
| 4 | u32 | object id |
| 8 | u16 | object instance sequence |

Retail reads the id and the sequence without checking the message size. The core
rejects a message shorter than 10 bytes.

## 0xF748 UpdatePosition

Dispatch reads the object id at +4 and passes the rest to `SmartBox::UnpackPositionEvent`
(VA `0x454360`), which unpacks a PositionPack and queues the message when the object is
not known yet.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF748 |
| 4 | u32 | object id |
| 8 | PositionPack | below |

## PositionPack

`PositionPack::UnPack` (VA `0x517240`), read from the disassembly.

| Order | Type | Present | Field |
|---:|---|---|---|
| 1 | u32 | always | flags |
| 2 | u32 | always | cell id (`Position::UnPackOrigin`, VA `0x5AA840`) |
| 3 | 3 x f32 | always | origin x, y, z |
| 4 | f32 | flags & 0x08 clear | rotation w (else 0) |
| 5 | f32 | flags & 0x10 clear | rotation x (else 0) |
| 6 | f32 | flags & 0x20 clear | rotation y (else 0) |
| 7 | f32 | flags & 0x40 clear | rotation z (else 0) |
| 8 | 3 x f32 | flags & 0x01 set | velocity (see below) |
| 9 | u32 | flags & 0x02 set | placement id (else 0) |
| 10 | u16 | always | instance timestamp |
| 11 | u16 | always | position timestamp |
| 12 | u16 | always | teleport timestamp |
| 13 | u16 | always | force-position timestamp |

`has_contact` is flags bit 0x04; it carries no bytes.

**Velocity: retail does not read it.** With flags & 0x01, the disassembly at
`0x5172C8..0x5172EB` stores the PositionPack's own velocity fields (`[edi+0x54..0x5C]`)
into the message buffer and advances the read pointer 12 bytes; it never loads them. `SmartBox::UnpackPositionEvent` builds the PositionPack
on its stack and `PositionPack::PositionPack` (VA `0x517080`) does not initialize the
velocity, so retail's velocity for a position that carries one is whatever was on the
stack; without the flag it is zero. The stores also overwrite those 12 bytes of the
received message. The skip happens only when the whole message is at least 12 bytes long
(`cmp ebp, 0xc` compares the message size, not the remaining bytes).

The core decodes the 12 bytes as `WireVelocity` and reports `bHasWireVelocity`.
Retail's player handler leaves the velocity argument unused, and the remote handler
forwards it to `MoveOrTeleport`, which also leaves it unused. The core keeps
`WireVelocity` out of physics. See [UpdatePosition velocity](sphere-transition.md#updateposition-velocity).

The bounds checks in `Position::UnPackOrigin` also compare the whole message size (16
bytes for the cell, 12 for the origin), not what remains. The core checks what remains
and rejects a truncated PositionPack.

**A rotation that is not a number.** ACE can send one: turning a player toward a target on the player's own spot
normalizes a zero-length direction, and the result is stored as the character's heading and sent at its next login.
Retail does not refuse it: `CPhysicsObj::set_frame` (VA `0x514B90`) finds the frame valid except for its heading
(`Frame::IsValidExceptForHeading`, VA `0x535D20`: a finite origin, a NaN in the quaternion), clears the quaternion and
places the object. The core reads such a rotation as the identity, here and in PhysicsDesc, and keeps the value sent in
`BadRotation` for the log. An UpdatePosition whose origin is not finite is refused, and a new description of a known
object with one keeps the known position, so the last good place stands.

## 0xF749 ParentEvent

`CM_Physics::DispatchSB_ParentEvent` (VA `0x6ADA50`) -> `SmartBox::HandleParentEvent`
(VA `0x453610`) -> `SmartBox::DoParentEvent` (VA `0x4522D0`).

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF749 |
| 4 | u32 | parent object id |
| 8 | u32 | child object id |
| 12 | u32 | location id on the parent |
| 16 | u32 | placement id on the child |
| 20 | u16 | parent instance timestamp |
| 22 | u16 | child parent-event timestamp |

The parent comes first. Retail checks the instance timestamp against the parent and
requires the child to be known. `DoParentEvent` applies the attachment and placement
only when its second timestamp is newer than the child's position timestamp, then
advances that timestamp. A later accepted position event can release the parent
(`SmartBox::HandleReceivedPosition`, VA `0x454070`). The dispatcher's length-check
behavior is described under PhysicsTimestampPack below.

## 0xF74A PickupEvent

`CM_Physics::DispatchSB_PickupEvent` (VA `0x6ADB10`) -> `SmartBox::HandlePickupEvent`.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF74A |
| 4 | u32 | object id |
| 8 | u16 | instance timestamp |
| 10 | u16 | pickup timestamp |

Retail requires the current object instance. `SmartBox::DoPickupEvent` (VA `0x452280`)
requires a newer position timestamp, then advances it, releases any parent and
removes the object from its world cell. The dispatcher's length-check behavior is
described under PhysicsTimestampPack below.

## 0xF74B SetState

`CM_Physics::DispatchSB_SetState` (VA `0x6ADBE0`) -> `SmartBox::HandleSetState`.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF74B |
| 4 | u32 | object id |
| 8 | u32 | physics state flags |
| 12 | u16 | instance timestamp |
| 14 | u16 | state timestamp |

The dispatcher's length-check behavior is described under PhysicsTimestampPack below.

On an accepted change to the Hidden bit (0x4000), retail's
`CPhysicsObj::set_state` calls `set_hidden`. The object resolves Hidden (0x76)
when the bit is set and UnHide (0x75) when it clears through its physics script
table at full intensity. During Primary Portal Recall, UnHide stops the portal
emitters on the same actor after arrival. Native dispatches the same scripts
from the state transition, including when an update was deferred until its
object arrived. Duplicate or stale updates do not replay the scripts.

## 0xF74E VectorUpdate

`CM_Physics::DispatchSB_VectorUpdate` (VA `0x6ADC80`) -> `SmartBox::HandleVectorUpdate`
-> `SmartBox::DoVectorUpdate` (VA `0x452200`).

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF74E |
| 4 | u32 | object id |
| 8 | 3 x f32 | velocity x, y, z |
| 20 | 3 x f32 | angular velocity x, y, z |
| 32 | u16 | instance timestamp |
| 34 | u16 | vector timestamp |

The disassembly of `AC1Legacy_Vector3::UnPack` (VA `0x517040`) loads all three
components from the message. It requires 12 remaining bytes and leaves the cursor and
destination alone on failure. The dispatcher ignores both vector unpack results, so a
failed vector read can leave the timestamp cursor at the start of that vector, and the
handler can receive uninitialized vectors. The core requires both vectors and the two
timestamps.

## PhysicsTimestampPack

`PhysicsTimestampPack::UnPack` (VA `0x517A50`) reads two little-endian u16s. On fewer
than four remaining bytes it returns failure without advancing the cursor or writing
the timestamps. Its constructor (VA `0x5179F0`) initializes both timestamps to zero.
The unpacker aligns the cursor to four bytes, zeroing any padding (`PackObj::ALIGN_PTR`,
VA `0x4FD1B0`). These messages end on a four-byte boundary relative to the buffer, so
no padding is needed in retail's aligned message buffers.

ParentEvent, PickupEvent, SetState and VectorUpdate read their fixed leading fields
without checking their length beyond the SmartBox dispatcher's four-byte type check.
Each passes the remaining length as an unsigned subtraction, which can wrap if the
fixed fields were already truncated. Each ignores the timestamp unpack result, so
when the fixed fields are present but the timestamp pack is short, the handler can
receive zero timestamps. The core rejects every truncated layout and ignores any
bytes after the required fields.

## 0xF750 SoundEvent

`CM_Physics::DispatchSB_SoundEvent` (VA `0x6AD6C0`) -> `SmartBox::HandleSoundEvent`.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF750 |
| 4 | u32 | object id |
| 8 | u32 | sound type |
| 12 | f32 | volume |

Retail passes the last word as raw float bits (`0x6AD6F4`) and does not check the
payload length in the handler dispatch. The core requires 16 bytes.

The handler queues the message for an object not yet created (`HandleSoundEvent`,
VA `0x452000`), then `CPhysicsObj::play_sound` (VA `0x50FF30`) plays the type through
the object's SoundTable. That table comes from the physics description's sound table
id only, with no Setup fallback. `PlaySoundA__2` (VA `0x551700`) then:

- picks the type's set from the table's root and its entry `trunc((n - 1) * roll)`
  (`GetSound`, VA `0x551290`);
- keeps it when `rand() * 3.0518509e-05f` is under the entry's probability
  (`PlayProbability`, VA `0x550CF0`; a probability of 1 always plays);
- places it from the player (`PlaySoundInternal`, VA `0x550D80`; `GetAttenuation`,
  VA `0x550C30`). The level is the message's volume (not the entry's) within 5 m,
  `25 * volume / d^2` beyond, capped at 1, then `ceil(6.0206 * log2(level))` dB. It does
  not play under -50 dB. The pan is `trunc(-15 * sin(delta))`, applied only from 5 m:
  `delta` is the bearing from the sound to the player less the player's heading, in
  (-360, 180]. The degree scale is the float `0.0174532924f`, so a right angle pans 14.

The two scales are set at startup. Read live from the retail client: `0x870414` = 25.0
and `0x870418` = 1/ln 2. The image's static bytes differ, so read them live.

The native session runs this path for each applied SoundEvent (#5819) and publishes
each play in the bridge's sound ring (wave, type, volume, the entry's priority, the pan
and dB as DirectSound hundredths, `AC_SOUND_TYPED`), with a nonzero epoch per session.
The audio domain arms ownership directly on native, since there is no client audio to
hand off from, and renders the ring as it renders the bridge's.

## 0xF751 PlayerTeleport

`CM_Physics::DispatchSB_PlayerTeleport` (VA `0x6AD690`) ->
`SmartBox::HandlePlayerTeleport` (VA `0x452190`).

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF751 |
| 4 | u16 | teleport timestamp |

The player is implicit. This notice carries no object id or destination. Retail reads
the timestamp without a payload length check. The core requires six bytes.

A stamp equal to the player's current one is accepted; only an older one is
ignored. The handler starts the wait (`waiting_for_teleport`) and applies no
stamp itself. ACE sends the arrival's stamp. GDLE sends the one the player still
has when they enter a portal, and the arrival's position carries a newer one, so
the wait must end on that position and never on the cell the player stands in.
`SmartBox::DoSetState` (VA `0x452110`) also ends it: an accepted state that shows
the player (no Hidden bit) clears the wait.

Two differences in the core: while a notice is still waiting for its arrival, a
second one must carry a newer stamp than the first (a repeat changes nothing), and
an un-hidden state ends the wait only before the arrival has been accepted.

## 0xF754 PlayScriptID

`CM_Physics::DispatchSB_PlayScriptID` (VA `0x6ADBA0`) -> `SmartBox::HandlePlayScriptID`.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF754 |
| 4 | u32 | object id |
| 8 | u32 | script data id |

The disassembly loads the data id directly from the wire as a full word. Retail does
not check the payload length. The core requires 12 bytes.

## 0xF755 PlayScriptType

`CM_Physics::DispatchSB_PlayScriptType` (VA `0x6AD640`) -> `SmartBox::HandlePlayScriptType`.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | message type, 0xF755 |
| 4 | u32 | object id |
| 8 | u32 | script type |
| 12 | f32 | intensity |

Retail passes the last word as raw float bits (`0x6AD674`) and uses it for the script
table lookup. It does not check the payload length. The core requires 16 bytes.

The native session puts both messages in the bridge's two script rings (#5818). The
script-type ring takes each PlayScriptType (object, type and intensity as speed). The
script ring takes the script that played. For PlayScriptID that is its data id. For
PlayScriptType, `FPlayerMovement::ResolveScript` looks it up in the object's
PhysicsScriptTable (else its Setup's default table) for the type at the intensity, as
retail's `play_script_type` does. A type that resolves to nothing plays no script.
UE's script consumers read these rings the same way on either backend: the object
mirror plays the script's particles, and the spell and nameplate domains read speeds
and TargetEffects. A message for an object the world has not created waits until the
object exists, like the other physics messages.

## 0xF7B0 GameEvent envelope

`WOrderHdr::UnPack` (VA `0x6B19B0`) reads the first 12 bytes. The caller at
`0x55DD80` passes the advanced cursor to the UI event dispatcher at `0x55BCD0`,
which reads the next u32 as the event type.

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | envelope type, 0xF7B0 |
| 4 | u32 | object id |
| 8 | u32 | sequence |
| 12 | u32 | event type |
| 16 | variable | payload selected by event type |

The retail header reader has no length check and restores the cursor if the
type does not match, letting the caller at `0x55DF17` dispatch an unwrapped event.
The UI event dispatcher in the disassembly also reads the event type before checking
its length. The core requires all 16 envelope bytes and leaves the payload to the
event-specific decoder.

## 0xF7B1 GameAction envelope

`OrderHdr::UnPack` (VA `0x6B4040`) reads the first eight bytes. The retail
`CM_Game::Event_MovePass` builder (VA `0x6A9BF0`) writes its u32 action type
immediately after `OrderHdr::Pack` (VA `0x6B4010`).

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | envelope type, 0xF7B1 |
| 4 | u32 | sequence |
| 8 | u32 | action type |
| 12 | variable | payload selected by action type |

The retail header reader checks for at least four bytes and then reads the sequence
without a second size check. It restores the cursor on an opcode mismatch. The core
requires all 12 envelope bytes and leaves the payload to the action-specific decoder.
