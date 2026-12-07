# Routine callbacks and appraisal

All fields are little-endian. Event bodies begin after the inner u32 type in
the [GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope).
The UI queue also dispatches bare event types. The recipient and sequence
belong to the envelope. An object id in the body identifies the subject.

| Event | Body | Retail dispatch (2015 VA) |
|---|---|---|
| 0x01C8 | u32 opaque wire word (zero in both live samples) | `UIQueueManager::ProcessNetBlobData` (0x55BCD0), default return at 0x55D76A |
| 0x01CB AppraiseDone | u32 object id | `CM_Item::DispatchUI_AppraiseDone` (0x6A9400) |
| 0x01EA ReturnPing | Empty | `CM_Character::DispatchUI_ReturnPing` (0x6A1CA0) |
| 0x00C9 Appraisal response | u32 object id, AppraisalProfile | `UIQueueManager::ProcessNetBlobData`, case at 0x55C82C |
| 0x0264 Item mana response | u32 item id, f32 mana fraction, i32 success | `CM_Item::DispatchUI_QueryItemManaResponse` (0x6A9430) |

For 0x01C8, the retail switch subtracts 0xC9 and bounds its table index by
0xFE. The resulting index 0xFF falls through to the default return, which
ignores the body and calls no handler. Ordinary login traffic carries a
four-byte body. The codec requires and preserves the observed word and
identifies the event by number. ReturnPing signals a local RTT measurement
and carries no timestamp. The item mana UI treats any nonzero success word
as true (0x564D80). The codec keeps the full success word and the unscaled
float. The appraisal and mana handlers deliver UI notices (0x6B05B0 and
0x6A97F0); these query responses do not change the shadow object's durable
qualities. The core requires every field its decoder consumes, clears failed
outputs, and ignores trailing bytes.

For AppraiseDone, the retail dispatch case at 0x55CA83 calls the handler.
The handler reads the object's id and calls 0x4F1B30, which immediately returns
zero. The dispatch returns without sending an appraisal notice or changing the
examination state. Native requires the id field and consumes the event without
a UI payload. The 0x00C9 response still delivers the appraisal profile to the UI.

## 0x00C8 IdentifyObject

`CM_Item::Event_Appraise` (0x6A94A0) sends this GameAction to game queue 3.
The direct call takes an unsigned 32-bit object id and reports whether the
client sent the action. The complete message is 16 bytes:

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | GameAction envelope (0xF7B1) |
| 4 | u32 | UI action sequence |
| 8 | u32 | IdentifyObject (0x00C8) |
| 12 | u32 | Object id |

The direct call leaves retail selection, the examination panel's pending
target and the UI busy count alone. The server's 0x00C9 response carries
the requested object id and the appraisal profile's success word.
ACE also updates the player's `CurrentAppraisalTarget`, which can affect
admin commands. See the [direct appraisal observation](../offsets/client-functions.md#appraise-without-selecting).

## AppraisalProfile

`AppraisalProfile::UnPack` (0x5B4A30) reads a u32 presence mask and an i32
success word, then reads the blocks below in table order. The success word
does not control block presence. Mask bits outside the table consume no bytes.

| Mask | Block in wire order | Retail unpack VA |
|---|---|---|
| 0x0001 | Integer property table, i32 values | 0x56A410 |
| 0x2000 | Long integer property table, i64 values | 0x590EE0 |
| 0x0002 | Boolean property table, i32 wire values | 0x52FBF0 |
| 0x0004 | Floating point property table, f64 values | 0x5910D0 |
| 0x0008 | String property table, packed narrow values | 0x5923D0 |
| 0x1000 | Data id property table, u32 values | 0x591E80 |
| 0x0010 | u32 spell count, then that many u32 spell ids | 0x5B47F0, via 0x541380 |
| 0x0080 | Eight f32 armor modifiers, in order slash, pierce, bludgeon, cold, fire, acid, nether, electric | 0x5D1E20 |
| 0x0100 | Creature appraisal (below) | 0x5B7240 |
| 0x0020 | Weapon appraisal (below) | 0x5B7470 |
| 0x0040 | u32 hook flags, u32 valid locations, u32 ammo type | 0x5B75E0 |
| 0x0200 | u32 armor enchantment bits | 0x5B4A30 |
| 0x0800 | u32 weapon enchantment bits | 0x5B4A30 |
| 0x0400 | u32 resistance enchantment bits | 0x5B4A30 |
| 0x4000 | Nine i32 base armor values, in order head, chest, groin, bicep, wrist, hand, thigh, shin, foot | 0x5B4A30 |

Property tables start with a u16 entry count and u16 bucket count. Each
entry is a u32 key followed by the indicated value. A nonempty table requires
at least one bucket. Retail's tables reject duplicates. String values use
the [packed narrow format](login-messages.md#packed-text), with padding
through the next four-byte boundary. No other inter-field padding is needed.

Creature appraisal is u32 flags, u32 health, and u32 max health. Flag 0x08
adds ten u32 values in this order: strength, endurance, quickness, coordination,
focus, self, stamina, mana, max stamina, max mana. Flag 0x01 then adds a u32
enchantment bitfield. Other flags consume nothing.

Weapon appraisal is u32 damage type, i32 weapon time, u32 skill, i32
damage, then five f64 values (damage variance, damage modifier, weapon length,
max velocity, offense), then i32 max velocity estimated. Retail aligns at the
end, which consumes zero bytes here.

Retail passes the starting profile budget to each nested unpacker, ignores
their return values and checks total cursor consumption at the end. The
dispatcher also ignores the profile unpacker's return. The core checks the
remaining bytes for each block, propagates failures, and keeps raw flags,
signed boolean words, table bucket counts and the success word.

## 0xF625 ObjectDescriptionUpdate

This message is top-level in the physics queue. The body begins with a u32
object id, followed by the same [ObjDesc](create-object.md#objdesc) as
CreateObject, including its four-byte alignment, then a u16 instance timestamp
and a u16 description timestamp. `CM_Physics::DispatchSB_ObjDescEvent`
(0x6AD980) calls `ObjDesc::UnPack` (0x5ACDA0) and
`PhysicsTimestampPack::UnPack` (0x517A50). The latter aligns to four bytes,
which consumes zero bytes on this layout. The dispatcher ignores the nested
unpack results; the core requires both blocks.

`SmartBox::HandleObjDescEvent` (0x453380) queues messages for missing or future
instances and rejects old instances. For a matching instance,
`SmartBox::UpdateVisualDesc` (0x451F80) takes only a strictly newer description
stamp. If the absolute difference between two stamps is less than 0x8000,
the larger wins. Otherwise the smaller wins, including at exactly 0x8000.
The accepted appearance is applied from the object's default visual description
(0x5582A0).

The shadow projects updates onto established matching instances. An accepted
update replaces the stored wire appearance and advances its description stamp.
