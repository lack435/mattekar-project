# Motion messages

All words are little-endian. Alignment in retail is to the next four-byte pointer
boundary. The core uses the offset from the start of the message, or from the
start of the separately allocated CreateObject movement block. It requires padding
bytes, skips their contents, and never writes to a received buffer. The senders
write zero padding, like retail's PackObj alignment routine (VA 0x4FD1B0).

## Inbound motion envelopes

ACSmartBox::DispatchSmartBoxEvent (VA 0x55A210) reads the type and object id.

| Type | Fields in wire order after the type and object id |
|---|---|
| 0xF74C UpdateMotion | u16 instance timestamp, then the movement envelope below |
| 0xF619 UpdatePositionAndMovement | [PositionPack](physics-messages.md#positionpack), then the movement envelope below |

The F619 position is the same pack read by SmartBox::UnpackPositionEvent
(VA 0x454360) for UpdatePosition. It carries its own instance timestamp and
can carry the 12 velocity bytes that retail skips and overwrites. There is no
additional motion instance timestamp after it.

| Type | Field |
|---|---|
| u16 | movement timestamp |
| u16 | server control timestamp |
| u8 | autonomous movement byte |
| align | one byte for F74C, three for F619 |
| MovementData | below |

CPhysics::SetObjectMovement (VAs 0x50A260, 0x50A160) reads these fields and
zeroes the padding without checking the remaining length. The second routine
stores the autonomous byte zero-extended. Before applying motion it checks the
movement and server-control timestamps and whether the object is locally
controlled. F74C also checks the instance before this call, and F619 only makes
this call after its position passes the instance check. These are object
application rules. The decoder reports the timestamps and raw autonomous byte.

## MovementData

CPhysicsObj::unpack_movement (VA 0x512B10) calls
MovementManager::unpack_movement (VA 0x525040). The branch table at 0x525364
selects the five forms below. Each begins with a u16 type and flags, followed
by a u16 compact current style. The low eight bits of the first word are the
type. Other than the noted flags, the high byte adds no fields. The core
keeps the entire word. Retail rejects types 1 through 5 and values above 9.

| Value | Type | Fields after the two common words |
|---:|---|---|
| 0 | InterpretedMotionState | interpreted state pack, aligned at its end, then u32 sticky target id if type and flags bit 0x0100 is set |
| 6 | MoveToObject | u32 target object id, origin position, MoveTo parameters, f32 run rate |
| 7 | MoveToPosition | origin position, MoveTo parameters, f32 run rate |
| 8 | TurnToObject | u32 target object id, f32 fallback heading, TurnTo parameters |
| 9 | TurnToHeading | TurnTo parameters |

For type 0, flag 0x0200 sets standing-long-jump, independent of whether
there is a sticky target. A sticky id of zero is still present on the wire
when 0x0100 is set. Retail only attaches to a nonzero id. Both bits are
ignored for other types. The outer style and any inner style in the
interpreted pack are separate fields.

An origin position is a u32 cell id and three f32 origin components x, y, z
(Position::UnPackOrigin, VA 0x5AA840). It carries no quaternion.
MovementParameters' variant reader (VA 0x52B860) reads the following wire
subsets, with no padding between fields.

| Order | MoveTo parameters (28 bytes) | TurnTo parameters (12 bytes) |
|---:|---|---|
| 1 | u32 flags | u32 flags |
| 2 | f32 distance to object | f32 speed |
| 3 | f32 minimum distance | f32 desired heading |
| 4 | f32 fail distance | |
| 5 | f32 speed | |
| 6 | f32 walk/run threshold | |
| 7 | f32 desired heading | |

For MoveTo, the retail reader stores word 4 at receiver offset +0x18
(fail distance, instruction VA 0x52B8CE) and word 6 at +0x1C (walk/run
threshold, instruction VA 0x52B8E8). The walk/run decision compares
+0x1C as a float (VA 0x52B6B6). The context id at +0x20 comes from the
receiver's defaults and has no field in this variant.

Retail uses MoveToObject's origin as a fallback when it cannot resolve the
target. For TurnToObject the extra heading at VA 0x5252A2 replaces the
parameters' desired heading in that fallback. With a resolved target the
extra heading is discarded. The core exposes both values. MoveTo's last
float is stored in the motion interpreter's run-rate field. Retail ignores
the nested unpack results and passes the original size to each sub-pack.
The core bounds each read by the bytes remaining.

### InterpretedMotionState

InterpretedMotionState::Pack (VA 0x51FCE0) and UnPack (VA 0x51FF10).

| Order | Type | Field | Presence in the u32 flags | Default when absent |
|---:|---|---|---|---|
| 1 | u32 | flags | always | |
| 2 | u16 | style index | 0x01 | 0x3D |
| 3 | u16 | forward command index | 0x02 | 0x03 |
| 4 | u16 | sidestep command index | 0x08 | 0 |
| 5 | u16 | turn command index | 0x20 | 0 |
| 6 | f32 | forward speed | 0x04 | 1 |
| 7 | f32 | sidestep speed | 0x10 | 1 |
| 8 | f32 | turn speed | 0x40 | 1 |
| 9 | count x MotionAction | actions | bits 7 through 11 give the count | |
| 10 | align | end of the interpreted state | always | |

The four command fields are packed together before the three speeds.
MotionAction is u16 compact command index, u16 stamp and flags, and f32
speed. Stamp and flags holds a 15-bit action stamp in the low bits and the
autonomous bit at 0x8000. Actions are in list order. A two-byte alignment gap
after the actions is necessary when the number of present u16 command
fields is odd, including when a sticky target follows.

Retail expands compact style and action/command indices using the command
table at 0x7C8AF0. Its lookup is unchecked. The reader exposes the full
u16 indices directly, with no lookup or truncation to u8. Defaults 0x3D and
0x03 represent retail's 0x8000003D style and 0x41000003 forward command.

### CreateObject integration

[PhysicsDesc](create-object.md#physicsdesc) has a u32 count and a counted
MovementData block, starting at the type and flags word. There is no motion
envelope inside it. Retail copies the bytes into a separate allocation in
PhysicsDesc::UnPack (VA 0x51E8E0), then CPhysicsObj::set_description
(VA 0x515A40) passes that allocation and its count to the same movement
reader. A zero count carries neither MovementData nor the following u32
autonomous field. The core retains the raw block and exposes the decoded
data for a nonempty block. Reads inside it cannot consume the following
autonomous word or physics fields. Extra bytes inside the count are ignored
by the movement reader and retained in the raw block.

## Outbound motion actions

All four senders use [GameAction](physics-messages.md#0xf7b1-gameaction-envelope).
OrderHdr::Pack at VA 0x6B4010 writes 0xF7B1 and the u32 UI sequence. This
includes AutonomousPosition: its 0xF753 is at offset 8, not at offset 0.

| Action type | Name and retail sender VA | Payload Pack / UnPack VA | Payload after the action type |
|---|---|---|---|
| 0xF61C | MoveToState, 0x6B0AD0 | 0x5173F0 / 0x5174B0 | RawMotionState, full Position, four timestamps, u8 flags, align |
| 0xF753 | AutonomousPosition, 0x6B0660 | 0x5175F0 / 0x5176A0 | full Position, four timestamps, u8 contact, align |
| 0xF61B | Jump, 0x6B0940 | 0x517810 / 0x5178F0 | f32 extent, three f32 velocity components x, y, z, full Position, four timestamps |
| 0xF7C9 | Jump_NonAutonomous, 0x6B0A00 | inline in sender | f32 extent |

Full Position (VAs 0x5AA6F0 / 0x5AA740) is a u32 cell id, then the Frame
(VAs 0x535E70 / 0x535EE0) of three f32 origin components x, y, z and four
f32 quaternion components w, x, y, z. It occupies 32 bytes. Unlike PositionPack
it has no presence flags. Position::UnPack returns the result of frame
validation (VA 0x535C10) and the three pack readers check it. The wire reader
retains the components without evaluating or caching the transform, as in
CreateObject. Unlike PositionPack, Jump's vector actually loads all three
floats from the buffer.

The four u16 timestamps, in order, are instance, server control, teleport,
force position. MoveToState flag 0x01 means contact and 0x02 means long-jump
mode. Retail ignores its upper six bits. AutonomousPosition treats any
nonzero contact byte as true. The decoder preserves both raw bytes and the
interpreted booleans. The encoders use the booleans and write only these
defined bits. Both byte-bearing actions have three bytes of padding; Jump
and Jump_NonAutonomous already end aligned.

### RawMotionState

RawMotionState::Pack (VA 0x51F820) and UnPack (VA 0x51FAD0).

| Order | Type | Field | Presence in the u32 flags | Default when absent |
|---:|---|---|---|---|
| 1 | u32 | flags | always | |
| 2 | u32 | current hold key | 0x001 | 1 (None) |
| 3 | u32 | style | 0x002 | 0x8000003D |
| 4 | u32 | forward command | 0x004 | 0x41000003 |
| 5 | u32 | forward hold key | 0x008 | 0 (Invalid) |
| 6 | f32 | forward speed | 0x010 | 1 |
| 7 | u32 | sidestep command | 0x020 | 0 |
| 8 | u32 | sidestep hold key | 0x040 | 0 (Invalid) |
| 9 | f32 | sidestep speed | 0x080 | 1 |
| 10 | u32 | turn command | 0x100 | 0 |
| 11 | u32 | turn hold key | 0x200 | 0 (Invalid) |
| 12 | f32 | turn speed | 0x400 | 1 |
| 13 | count x MotionAction | actions | bits 11 through 15 give the count | |

Unlike the fixed command fields, the action commands still use u16 indices;
MotionAction is identical to the interpreted form. There is no extra
padding, as every field is a multiple of four bytes in length. The raw pack
starts its flags from the supplied buffer size and replaces only the low
16 bits, so retail can leak the size's upper half into the flags. Those
bits carry no payload and are preserved by the decoder. The encoder clears
them, as an exact-sized retail send does for representable action lists.
Retail packs presence by comparison to each default and truncates the
action count and each stamp to their encoded widths. The core derives
presence the same way, refuses more than 31 actions to avoid shifting the
following Position, and masks the stamp to 15 bits.

