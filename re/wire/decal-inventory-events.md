# Decal inventory projection

Observed with a source-only Adapter observer on rendered stock, real installed
Decal, a generated character in Arwic. These are plugin callbacks and ordinary
client/server traffic; no server implementation is a reference.

## Owned container moves

A full Yellow Taper stack moved between the player's main pack and an owned
Sack through four-argument `Actions.MoveItem(item, pack, slot, stack)`.
With `stack=false` and the selected count equal to the stack size, the client
sent PutInContainer (`F7B1/0x19`).

The accepted move produced two `WorldFilter.ChangeObject(StorageChange)`
callbacks. They correspond to separate incoming records, in this order:

1. Bare public instance-id update `0x2DA`, quality 2 (container), with the new
   container ID. The callback already reads the new container.
2. The ordered PutInContainer event `F7B0/0x22`. Its callback also reads the new
   container, even though the preceding quality update already placed it there.

Neither record is a physics move. The host projects a StorageChange for each
accepted record, rather than a MoveObject callback or an invented duplicate.
Public quality updates use the core's existing byte-stamp comparison; an older
update does not change placement or raise a callback. A missing object stays
missing when a public container quality arrives.

### Typed PutInContainer message

The installed Decal 2.9.8.3 schema exposes the inbound `F7B0/0022` message as
seven DWORD fields in wire order. `character`, `sequence`, and `event` are at
offsets 4, 8, and 12. `item`, `container`, `slot`, and `type` are at offsets
16, 20, 24, and 28. The type word carries the placement information for the
item or pack list. Each public `IMessage.Value` returns `VT_I4`, with all 32
bits preserved, and `RawValue` exposes the corresponding four-byte slice.

Twelve retained generated stock packets were 32 bytes and included both type
0 and type 1. An offline x86 replay through the installed Adapter returned the
seven typed fields and raw slices for both shapes. A generated `0xFFFFFFFF`
slot read as -1. The Adapter rejected a packet truncated before `type`. Native
keeps truncations raw-only and does not publish partial fields.

UtilityBelt [ActionQueue](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Lib/ActionQueue.cs#L47-53)
reads `event` and `item`. Its
[AutoVendor](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/AutoVendor.cs#L546-558)
also reads `container` to track completed sale rows. The typed projection uses
the existing inbound message delivery.

## Typed InventoryFailure message

The installed Decal 2.9.8.3 schema exposes inbound `F7B0/00A0` as five DWORD
fields in wire order. The `character`, `sequence`, and `event` fields are at
offsets 4, 8, and 12. The `item` IID and `reason` code are at offsets 16 and
20. Each public `IMessage.Value` returns `VT_I4` and preserves all 32 bits.
`RawValue` exposes the four bytes of each field.

Four retained generated stock vendor failures were 24 bytes with zero in both
payload fields. An offline x86 replay through the installed Adapter exposed
both zeros and preserved the high bits and raw slices in a generated nonzero
packet. A packet ending before `reason` was rejected by the Adapter. Native
keeps truncated packets raw-only.

UtilityBelt [ActionQueue](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Lib/ActionQueue.cs#L47-54)
reads `event` and `item` for pending item actions rejected by the server. The
typed projection uses the existing inventory processing and message delivery.

## Typed UseDone message

The installed schema exposes inbound `F7B0/01C7` ([UseDone](inventory-events.md))
as four DWORD fields. After `character`, `sequence`, and `event`, the use
error code is named `unknown` and sits at offset 16. It returns `VT_I4` with
all 32 bits preserved, and `RawValue` exposes its four bytes.

An offline x86 replay through the installed Adapter over generated packets
returned 0, 1201, and a high-bit code unchanged. Bytes after the code left it
unchanged. A packet ending inside the code was rejected; native keeps it
raw-only.

UtilityBelt [Looter](https://gitlab.com/utilitybelt/utilitybelt/-/blob/master/UtilityBelt/Tools/Looter.cs#L338-349)
reads `unknown` and treats 1201 (lock already open) as an opened container.
The typed projection leaves the existing UseDone presentation and completion
unchanged.

## Stack split and merge

With SelectedStackCount set to 2, a move from a 25-unit stack in the Sack into
the main pack sent SplitToContainer (`F7B1/0x55`). The server returned the new
item's placement, then a bare 17-byte SetStackSize (`0x197`) for the original
item, then CreateObject for the new two-unit stack. Plugins observed:

- ChangeObject(SizeChange) for the original, whose StackCount was already 23.
- CreateObject for the new stack, whose StackCount was 2.

Merging the entire two-unit stack into the original sent MergeStacks
(`F7B1/0x54`). Bare RemoveItem (`0x24`) produced ReleaseObject followed by
ReleaseDone for the consumed stack; the object was still queryable during
ReleaseObject and absent during ReleaseDone. The following bare SetStackSize
produced ChangeObject(SizeChange) for the surviving stack, already showing 25.

The message codec accepts both the bare and ordered inventory forms. The host
must route both through its projection. Stack updates share integer quality
12's stamp, accept equal stamps and reject older ones according to
[the existing quality ordering](quality-deltas.md#targets-and-stamps).

The Hooks selection counters can still show the prior selection's cached
maximum inside a SizeChange handler. A later settled snapshot showed the new
count and maximum. Object StackCount itself was current in the callback.
The host refreshes a selected stack's default quantity after its stack update,
while preserving an explicit plugin quantity override.

### Selection after splitting or merging

In Tufa, stock selected the newly created two-item Prismatic Taper stack after
a split from a selected stack of 50 into an owned Sack. The remainder stayed
at 48. Stock's Move to Inventory key, applied to a selected two-item fragment,
merged it into a one-item stack in the main pack and selected the surviving
three-item stack. The developer mailbox's direct merge call cleared the
selection instead.

The stock Adapter observer also saw the split select the new stack with
selected/max counts of 2/2 and the source as previous. After the two-argument
`MoveItemEx(fragment, target)` consumed that fragment, the survivor was current,
the fragment was previous, and selected/max both read the target's restored
count. The UI and Adapter use the same native inventory operation owner.

The split's ordered placement identifies the new IID at the requested
destination. It arrives before the source size acknowledgement and the new
object description. Collect placement candidates until the source size
acknowledgement. Selection follows when the matching source size and the new
stack's identity and amount are available. The acknowledged operation
can already have completed before the description arrives. For a consumed
merge, the source removal confirms the request and selection follows its
recorded target. Use the normal selection change so the source becomes previous
and the target's stack count and queries refresh. A refusal, unrelated event,
or player selection change does not retarget selection.

## Hook overload observations

The installed Adapter documentation calls the fourth argument of MoveItem a
stacking flag and the third argument of its three-argument overload move flags.
The latter is not a quantity. Observed on the same owned stacks:

- Four arguments with `stack=true` found the compatible stack in the destination
  Sack and sent MergeStacks for the selected amount.
- The two-argument overload and three-argument overload with flags 0 or 1 merged
  into an explicitly named compatible stack.
- The three-argument overload with flags 0 split the selected amount into the
  main pack when given the player ID as destination.
- The two-argument overload moved the entire selected stack from the Sack to
  the main pack at slot 0 when given the player ID as destination.
- Flags 1 and the two-argument overload returned normally but sent no action
  when given the owned Sack as destination in this capture.

The native host supports raw move flags 0 and 1 for the observed player and
explicit-stack destinations. An owned Sack destination returns request success
without an action, matching the captured stock calls (also with the Sack open).
Other raw flag values remain unsupported. Do not infer their meaning from the
integer value or treat it as the selected quantity.

## Native action requests

Private action protocol v9 appends two 32-bit words to FRequest, Quantity and
AutoStack, growing it from 40 to 48 bytes without moving existing fields.
The action pipe name moves to v9. The unchanged message ring remains v7.
ConfirmationRecord keeps its existing meaning; inventory requests leave it zero.

- MoveItem (action 15) carries item, destination container and slot in First,
  Second and Third. Quantity is the hook's SelectedStackCount. AutoStack is 1
  for the four-argument hook's stacking flag, otherwise 0.
- MergeStack (action 16) carries source and destination stack IDs in First and
  Second, the selected Quantity, and zero Third and AutoStack.

The host resolves the two shorter overloads to these observed requests. The
selected count applies only when the moved item is the current selection.
Moving an unselected stack uses its full count, including when a plugin has
explicitly set SelectedStackCount to a smaller number on another selection.
Rendered stock moved all 50 Prismatic Tapers while the player was selected,
with both the default count 1 and an explicit count 2.

The session uses its current server-confirmed world to select a compatible stack
for AutoStack, then uses the existing inventory planner and operation owner.
A partial quantity in a container move becomes SplitToContainer; the full
quantity becomes PutInContainer. Explicit stack destinations become MergeStacks.
Ownership, availability, capacity, quantity and busy-state checks remain with
the ordinary inventory route. Nothing predicts a local item move.

The host treats Busy and Refused as normal request returns, as stock does.
Transport failures remain errors. Inventory requests share the existing pending
slot with plugin item use and casts, and complete through their matching server
inventory result rather than introducing a separate queue or timeout policy.
Automatic stacking when the destination has only partial remaining stack space
has not been compared; it is outside this capture.
