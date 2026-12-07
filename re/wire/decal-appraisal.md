# Decal appraisal callbacks

## Admitting equipment into the plugin profile

On the Items Add click, VTank reads the selected id and `IWorldObject`'s
`LongExists(keyEquipableSlots, ...)` (`0x0D00000E`). Stock returned
`0x01000000` for Training Wand. This is the eligible slot mask, independent
of whether the wand is wielded. It comes from the public weenie description's
`ValidLocations` (presence bit 16). `keyEquippedSlots` is the item's current
wield location instead.

## Request and result

VTank's Items Add uses `IACHooks::put_CallerRefInstanceInternal(long)`, slot
93 including the IUnknown and IDispatch prefix. A passive trace of stock
Decal 2.9.8.3 matched the live vtable entry to `Decal.dll` RVA `0x24390`.
Clicking Add with a wand selected called that entry and
sent `F7B1/00C8` for the selected wand. The server replied with `F7B0/00C9`.
Stock selection had already sent a separate `F7B1/0263` mana query before
the click.

The member takes an encoded 32-bit object reference. Its initial state in
that build is `0x43218765` (`Decal.dll` data RVA `0x44048`). For each call:

```text
object_id = state XOR encoded
state = state XOR (encoded << 5) XOR (encoded arithmetic-right-shift 13)
```

Both shifts operate on 32-bit words. The right shift extends the sign and the
left shift discards overflowing bits. The state advances on every call and
belongs to the running host. A stock trace confirmed the recovered object id
at `CM_Item::Event_Appraise` (retail VA `0x6A94A0`). Native VTank startup
requests use the same sequence even before there is a UI selection.

The native sidecar sends the decoded object id through its existing Appraise
action, with the native session authoritative for sending IdentifyObject.
The callback returns `S_OK` like the stock member. The return value is separate
from the eventual appraisal result.

An accepted `F7B0/00C9` updates the matching Decal world object before firing
`IWorldEvents.ChangeObject(object, wevtIdentReceived)` (DISPID 3, enum value
2). `HasIdData` reflects the received profile. Integer and floating-point
queries can read the returned property tables. Updated public fields such as
stack size and placement continue to come from the world-object stream.
Rejected responses and responses for unknown objects do not publish data.
The appraisal is tied to the life of that world object in the sidecar.

See [routine callbacks](routine-callbacks.md) for the request and reply bytes.
