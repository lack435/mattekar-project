# Inventory, container, vendor and trade game messages

The [GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope) puts the
following inbound payloads at offset 16. The
[GameAction envelope](physics-messages.md#0xf7b1-gameaction-envelope) puts the
outbound payloads at offset 12. Fields are little-endian. Offsets in the
payload descriptions below are relative to the payload start.

## Inbound types

### Weapon-ready replacement

`CPlayerSystem::AutoWield` (`0x5617D0`) treats the melee, missile, caster
and two-handed location bits (`0x03500000`) as one weapon-ready group.
These conflict even when their individual location bits do not overlap.
Its blocker branch (followed by the move completion in
`RecvNotice_ServerSaysMoveItem` at `0x564000`) remembers the desired item,
stows the current weapon and retries after the server confirms the move.

Live stock bow-to-wand, wand-to-sword and sword-to-bow replacements on ACE
each sent `F7B1/0019` (old item, player container, slot 0) before
`F7B1/001A` (new item, location), on queue 3. A wield request alone does
not ask the server to perform that client-side preparation. The observed
stock callback also repeated the stow during its unblock update; native
waits for the first matching server placement instead of duplicating it.

In a live stock two-handed swap, using the Bronze Greataxe (location
`0x02000000`) with a Dagger and Buckler equipped stowed both items before
the axe was wielded. Ammo in `0x00800000` remained equipped. With the axe
already wielded, using the Buckler instead reported that a shield may not
be worn with the axe and left the axe equipped.

Native retains the item to equip while the blocker is being stowed. A
matching successful placement schedules a replan from server-confirmed
inventory. The replan keeps the requested weapon slot and selects the
jewellery side again. It can stow another blocker, equip the desired item,
or report changed ownership, availability or capacity. Failure, timeout,
logout and disconnect cancel the continuation. The inventory changes only
on the server reply. The UI operation remains pending until the final wield
is confirmed. Decal AutoWield [returns once its first request is sent](decal-vtank-auto-wield.md#native-route).

### Explicit off-hand placement

On live stock, dropping a second Dagger on the shield slot wielded it at
`0x00200000` even though its description advertised melee `0x00100000`
only. An occupied off hand was stowed first. The same slot also swapped a
Buckler back in for the dagger. The main-hand weapon and ammo stayed put
in both directions. Use the requested off-hand location for an explicit
shield slot drop of a one-handed melee weapon. When that slot is occupied,
wait for the old item's placement before wielding the new one.

With the Bronze Greataxe already wielded, stock refused both exact
off-hand requests and kept the axe and ammo equipped. It showed
`The Dagger can't be wielded` for the melee weapon and
`A shield may not be worn with the Bronze Greataxe` for the shield.
Both notices used type `0x1A` and appeared on screen.

### Automatic wrist and finger selection

The wrist and finger pairs describe alternative places to wear one item. The
public valid-locations mask can contain both places. An ordinary inventory
Use chooses one location before sending GetAndWield (`F7B1/001A`).

- With both wrists empty, stock double-click on a Bracelet with valid mask
  `0x00030000` sent `0x00020000`. The next Bracelet sent `0x00010000` without
  moving the first one.
- With both fingers empty, stock double-click on a Ring with valid mask
  `0x000C0000` sent `0x00080000`. The next Ring sent `0x00040000` without
  moving the first one.

Each Wield reply and final location matched its request. No stow was needed
while either place in the pair was free. With both wrists occupied, ordinary
Use left the incoming Bracelet in the pack. It sent no inventory request and
reported `You're already wearing jewelry on both wrists.`

An explicit drag to an empty left wrist sent `0x00010000`. Dragging another
Bracelet to that occupied left wrist stowed its occupant in the main pack
at position zero (`0x0019`, then `0x0022`) and named the item it was moving.
Stock chose the new Bracelet's side again after the stow. With both wrists
then free, it sent `0x001A`
at `0x00020000` and received the same right-wrist location in `0x0023`.

The outbound location and the final location are separate observations. The
client stores the server's Wield event mask (`F7B0/0023`) as the item location.
Equipment slots display that mask. Multi-region clothing and armour retain
their coverage bits and can occupy several places.

### Clothing coverage and conflicts

Clothing priority describes coverage layers. Two pieces may share a body
location when their priority masks do not overlap. Stock permits Pants
(priority `0x16`) over a Doublet (priority `0x08`) at the shared abdomen
location `0x04`. See [the measured coverage fields](../offsets/inventory-wield.md#clothing-priority-protocol-v140-2914).

Stock double-click on Flared Shirt (WCID 2588, valid locations `0x1E`) while
wearing Shirt (WCID 130, current location `0x1E`) displayed the type `0x1A`
notice `You must remove your Shirt to wear that`. It sent neither PutInContainer
nor GetAndWield. The first shirt remained worn and the Flared Shirt remained in
the pack. This is a local coverage refusal; it does not wait for an inventory
reply.

Stock double-click on Chainmail Hauberk (WCID 71, valid locations `0x1E00`)
also refused locally while Leather Pauldrons covered `0x0800`, using the
same notice with the pauldrons' name. With the pauldrons stowed, the
hauberk sent GetAndWield at `0x1E00`; the Wield event and final location
were both `0x1E00`. The ability to occupy several body locations is part of
the item. A stock drop on a clothing, head, hands, feet or cloak place uses
the item's coverage after validating the selected place. See [doll drop behavior](../offsets/inventory-wield.md#paper-doll-drop-swap-and-unequip-adr-0046-p3-20a).

### Launcher and shield compatibility

Retail's ready-weapon check (0x55E100) treats an ammo-using missile
launcher (CombatUse 2 with nonzero AmmoType), two-handed weapon
(CombatUse 5), or caster item (type bit 15) as a shield blocker. An
incoming shield is rejected before sending a wield request when this
weapon is already ready. The local notice is `A shield may not be worn
with the %s`, with the ready weapon's name, type 0x1A. The reverse request
can stow the shield and retry the launcher after the confirmed move.
Retail clears an incompatible ammo stack in that direction; matching
ammo remains equipped. A missile item with no required ammo is not a
shield blocker by its missile location alone. The ordering follows the
installed client's ready-slot legality and auto-wield checks at
0x55FAD0 and 0x5617D0. Paired live tests should include the ordinary
and explicit-slot routes.

InventoryFailure with code zero still completes the outstanding action
as failed. The retail item callback (0x58F910) uses the pending action
to display a sentence such as `The %s can't be wielded` or `The %s can't
be put in the container`, with no error suffix for code zero. It emits
the line as a type 0x1A screen notice. The communication error switch
does not additionally display a line for code zero.

UI dispatch (VA `0x55BCD0`) handles inventory and container changes inline,
routes vendor info to ClientUISystem, and calls the CM_Inventory salvage and
CM_Trade dispatchers. Tables give the wire order after the nested type.
The Set Stack Size row records the core's existing padded GameEvent layout.

| Type | Event | Retail case or handler VA | Payload in wire order |
|---|---|---|---|
| 0x0022 | Put item in container | `0x55BE98` | u32 item id, u32 container id, i32 slot, u32 container properties |
| 0x0023 | Wield item | `0x55BF4C` | u32 item id, u32 wield location mask |
| 0x0024 | Remove item | `0x55BFA5` | u32 item id |
| 0x0052 | Close container | `0x55BE57` | u32 container id |
| 0x0062 | Vendor info | `0x566AB0` | u32 vendor id, VendorProfile, ItemProfile list |
| 0x00A0 | Inventory failure | `0x55C012` | u32 item id, u32 error code |
| 0x0196 | View contents | `0x55C732` | u32 container id, ContentProfile list |
| 0x0197 | Set stack size | `0x55C7DA` | u32 timestamp slot, u32 item id, u32 stack size, u32 value |
| 0x019A | Drop item | `0x55C498` | u32 item id |
| 0x01C7 | Use done | `0x6A9470` | u32 error code (zero for success) |
| 0x01FD | Register trade | `0x6ADE80` | u32 initiator id, u32 partner id, f64 trade stamp |
| 0x01FE | Open trade | `0x6ADE50` | u32 open notice word |
| 0x01FF | Close trade | `0x6ADDF0` | u32 close notice word |
| 0x0200 | Add to trade | `0x6ADD80` | u32 item id, u32 side, u32 slot |
| 0x0201 | Remove from trade | `0x6ADEE0` | u32 item id, u32 side |
| 0x0202 | Accept trade | `0x6ADD50` | u32 acceptor id |
| 0x0203 | Decline trade | `0x6ADE20` | u32 decliner id |
| 0x0205 | Reset trade | `0x6ADF10` | u32 reset notice word |
| 0x0207 | Trade failure | `0x6ADF40` | u32 item id, u32 error code |
| 0x0208 | Clear trade acceptance | `0x6ADDC0` | empty |
| 0x02B4 | Salvage operations result | `0x6AD580` | u32 skill id, object id list, SalvageResult list, i32 augmentation bonus |

UseDone also carries a displayable failure. A rendered stock Heal Self I cast
with insufficient mana received `0x01C7` with error `0x0401` and displayed
`You don't have enough Mana to cast this spell.` as chat type `0x1A`, on the
screen notice surface. Native formats a nonzero local-player UseDone error
through the same retail sentence table as WeenieError. Zero is silent; an
uncased code is logged without a notice. This presentation is independent of
whether a plugin or an item operation is waiting for completion. A matching
item operation still receives the original error code, without an additional
generic refusal notice for that same UseDone.

The installed client's UseDone handler (`0x5656A0`) calls the shared failure
handler (`0x572760`) for every nonzero code, passing the fixed empty string
object at `0x83774C` as its argument. There is no UseDone-specific sentence
switch or target-name lookup. For example, code `0x0437` selects `0x5734C3`,
which displays `Either you or one of the items involved does not pass the
requirements for this craft interaction.` as type `0x1A`. The server can also
send a more specific chat line, such as `The material is not complete!`;
that separate line does not replace the code's client sentence. Rows with a
string placeholder receive the empty UseDone argument, as the retail handler
does; native does not infer a target name or suppress the shared handler.
A live display-only call of that handler, reusing the receiver and empty
argument observed during a real insufficient-mana UseDone, confirmed both
`0x0437`'s generic sentence and `0x004E`'s `You fail to affect  because you
cannot affect anyone!` (the target slot is empty). The latter is type `7`
chat rather than a screen notice. No gameplay action was synthesized for
these two display checks.

For 0x0022, the handler gives the slot to ServerSaysMoveItem
(`0x58E9E0`). It passes the container properties to ServerSaysContainID
(`0x58CC70`) when the item is not loaded, using nonzero to select the pack
list. For 0x0023, retail looks up the player id locally. In 0x00A0 the retail
handler substitutes its pending inventory item id when one is set. The core
preserves the wire item id. In 0x0197 the timestamp occupies a four-byte
slot, but only the first byte is used by UpdateStackSize (`0x5587E0`).
The core also keeps the three unused bytes in the high part of the wire word
for the existing padded GameEvent form. The bare layout is below.
Trade sides 1 and 2 mean self and partner. The open, close and reset
handlers forward their words to their respective notices. The register
stamp is an unaligned double after the two ids, with no eight-byte padding.

### Bare inventory messages

The queue 9 UI dispatcher (`0x55BCD0`) also receives these records directly,
with the type in the first four bytes and no preceding GameEvent header.

| Opcode | Retail case VA | Fields after opcode | Total bytes |
|---|---|---|---:|
| 0x0024 Remove Item | `0x55BFA5` | u32 item id | 8 |
| 0x0197 Set Stack Size | `0x55C7DA` | u8 stamp, u32 item id, u32 stack size, u32 value | 17 |

On ACE, a split returned the bare 17-byte SetStackSize. Merging all units
sent the bare 8-byte Remove for the consumed stack and SetStackSize for the
destination.

The retail stack-size case advances one byte after the stamp before reading
the item id. This dispatcher sees the opcode directly after any GameEvent
envelope has been stripped. The core retains its padded GameEvent decoder
for existing callers. The bare codec leaves the high stamp bytes zero.
Both forms use the integer stack-size stamp described in
[Quality deltas](quality-deltas.md#targets-and-stamps).
Retail accepts the stamp before checking the object's maximum stack size.
An accepted in-range update changes both the public count and value.
The Remove Item case looks up the item id, removes the loaded object from
its container, and clears ownership for an unloaded item. The shadow detaches
the item from its owned graph in either form.

The ContentProfile list uses the [PlayerDescription layout](player-description.md#inventory-contents-and-equipment):
i32 count followed by u32 object id and u32 container properties per item.
The salvage object id list (`0x48BCE0`) is an i32 count followed by the ids
that could not be salvaged. The SalvageResult list (`0x5CA950`) is an i32 count
followed by 16-byte entries (`0x5CA850`): u32 material, f64 workmanship,
i32 units, with no padding. The outer unpacker (`0x5CA770`) checks nested
results but supplies the original size to both lists. Its dispatcher ignores
its return value. The core checks all nested reads against the remaining
bytes. All these lists, including the vendor item list, treat a negative
count as empty, consuming just the count.

### VendorProfile

VendorProfile::UnPack (VA `0x5D2D20`) reads these fields after the vendor id.

| Offset within profile | Type | Field |
|---:|---|---|
| 0 | u32 | item type mask |
| 4 | i32 | minimum value |
| 8 | i32 | maximum value |
| 12 | i32 | magic item policy word |
| 16 | f32 | buy price multiplier |
| 20 | f32 | sell price multiplier |
| 24 | u32 | alternate currency data id |
| 28 | i32 | alternate currency count |
| 32 | packed narrow string | alternate currency name |

The currency name uses [legacy packed text](login-messages.md#packed-text),
including alignment to four. Shop mode and any pending item to sell are local
UI state, selected by Handle_VendorInfo; neither is on the wire.

### ItemProfile list

PackableList<ItemProfile>::UnPack (VA `0x4C1D10`) reads an i32 count then the
following records (ItemProfile::UnPack, VA `0x5D2910`).

| Offset within record | Type | Field |
|---:|---|---|
| 0 | u32 | signed 24-bit amount in bits 0-23, description tag in bits 24-31 |
| 4 | u32 | item id |
| 8 | variable | 0xff: modern [PublicWeenieDesc](create-object.md#publicweeniedesc); 0x01: old description; other tags: absent |

The reader sign-extends the amount; for example 0xFFFFFF means -1. The packer
(`0x5D2890`) writes tag 0 or 0xff. The list reader reuses a temporary item and
the item reader can size-check against the previous description; it also
ignores the inner description reader's result. The core independently reads
each record, checks its nested result and retains the raw tag.

The old description reader (`0x6B8250`) consumes the data and retail discards
the resulting object. The core keeps the bytes as a wire field. After the u32
presence mask are a packed narrow name, u16 class id, u16 icon suffix, u32 item
type and u32 description flags. There is no secondary mask. Optional fields
follow in this order, with no interior padding except the packed plural name.

| Mask bit(s), in wire order | Type | Field(s), in wire order |
|---|---|---|
| 0 | packed narrow string | plural name |
| 1, 2 | i8 each | item and container capacity |
| 3, 4, 5, 19, 7 | four bytes each | value, usability, use radius (f32), target type, effects |
| 8, 9 | u8 each | ammo type, combat use |
| 10, 11, 12, 13 | u16 each | structure, max structure, stack size, max stack size |
| 14, 15, 16, 17, 18 | u32 each | container, wielder, valid locations, location, priority |
| 20, 23 | u8 each | radar color, radar behavior |
| 24 | f32 | obvious distance |
| 21, 22 | u16 each | vendor class id and spell id |
| 25 | u32 | house owner id |
| 27 | u16 | physics script |
| 26 | RestrictionDB | [header and counted entries](create-object.md#restrictiondb) |
| 28 | u16 | hook type |
| 29, 6 | u32 each | hook item types, monarch id |
| 30 | u16 | icon overlay suffix |
| 31 | u32 | material type |

The old description ends at the next four-byte boundary. All alignment
in this family is relative to the message start; both envelopes and all
starting offsets for the aligned records are multiples of four.

## Outbound types

These are the retail inventory, vendor and trade requests corresponding to
the flows above. The decoder reads the complete GameAction and leaves order
management to its caller.

| Type | Action | Retail builder VA | Payload in wire order |
|---|---|---|---|
| 0x0019 | Put item in container | `0x6ACC80` | u32 item id, u32 container id, i32 slot |
| 0x001A | Get and wield item | `0x6AC950` | u32 item id, u32 wield location mask |
| 0x001B | Drop item | `0x6AC880` | u32 item id |
| 0x0035 | Use with target | `0x6AD3E0` | u32 tool id, u32 target id |
| 0x0036 | Use | `0x6AD310` | u32 target id |
| 0x0054 | Merge stacks | `0x6ACDD0` | u32 source id, u32 destination id, i32 amount |
| 0x0055 | Split stack to container | `0x6AD030` | u32 source id, u32 container id, i32 slot, i32 amount |
| 0x0056 | Split stack to ground | `0x6ACF20` | u32 source id, i32 amount |
| 0x005F | Buy | `0x6AB050` | u32 vendor id, ItemProfile list, u32 currency data id |
| 0x0060 | Sell | `0x6AAF60` | u32 vendor id, ItemProfile list |
| 0x00CD | Give object | `0x6ACA60` | u32 recipient id, u32 item id, u32 amount |
| 0x0195 | Stop viewing contents | `0x6ACBB0` | u32 container id |
| 0x019B | Split stack to wield | `0x6AD1C0` | u32 source id, u32 wield location mask, i32 amount |
| 0x01F6 | Open trade negotiations | `0x6AE260` | u32 target id |
| 0x01F7 | Close trade negotiations | `0x6AE140` | empty |
| 0x01F8 | Add to trade | `0x6AE030` | u32 item id, u32 slot |
| 0x01FA | Accept trade | `0x6ADF70` | Trade record |
| 0x01FB | Decline trade | `0x6AE1D0` | empty |
| 0x0204 | Reset trade | `0x6AE330` | empty |
| 0x027D | Create tinkering tool | `0x6AC790` | u32 tool id, i32 count and u32 item ids |

A partial equip of 7 from a pack stack of 20 arrows sent queue-3 `0x019B`
with the source IID, ammo location `0x00800000` and amount 7. The server sent
`0x0197` with 13 remaining on the source IID, then `0x0023` with the new
equipped IID and `0xF745` describing its stack of 7. Equipping all 20 sent
`0x001A`, and the `0x0023` response kept the source IID.
The toolbar Use button with 7 selected sent the same split action and received
the same server response sequence as the drag.

The Trade record (Trade::Pack, VA `0x5BB130`) has a 28-byte fixed prefix
followed by two ContentProfile lists. In order: u32 partner id, f64 trade
stamp, u32 status, i32 initiator word, i32 accepted word, i32 partner accepted
word, then the self and partner lists. The stamp starts four bytes into the
record. There is no padding inside the record. The boolean words are preserved
as sent. The trade snapshot accompanies acceptance; the acceptor id in the
inbound notice belongs to a different layout. The retail trade routes above
have no corresponding outbound item removal or inbound 0x0206 case.

The core rejects a wrong envelope, an unrelated type or any truncated
required field and clears the result. After the complete known payload,
extra bytes are ignored. Remove Item and Set Stack Size feed the same shadow
inventory model from either wire form.
