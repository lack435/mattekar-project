# Inbound state for the stage 1 shadow reader

The shadow reader sees the arrival order of complete inbound blobs. The
[GameEvent envelope](physics-messages.md#0xf7b0-gameevent-envelope) supplies a
recipient and sequence. The physics queue supplies object ids and per-object
timestamps. All fields below are little-endian. The shadow reader retains wire
state and leaves client simulation and UI decisions with retail.

## Object identity and updates

| Type | Retail entry VA | Fields in wire order, after the u32 type |
|---|---|---|
| 0xF746 CreatePlayer | `0x6AD950` | u32 player id |
| 0xF7DB UpdateObject | `0x6AD710` | u32 object id, ObjDesc, PhysicsDesc, PublicWeenieDesc |

UpdateObject uses the same field layout and alignment as
[CreateObject](create-object.md). Both call SmartBox's creation path;
UpdateObject sets its update argument (`0x455620`). CreatePlayer selects an
identity, with the object description arriving separately. The shadow model
retains the position and movement data for the current instance. DeleteObject
only removes a matching instance and retail refuses deletion of its own
player (`0x451EE0`). Retail queues updates for future or missing instances;
the shadow's sampled comparison uses established instances. Physics and
animation advance locally and are covered by the stage 3 gate.

## Private quality updates

These go to the local player, with or without a GameEvent envelope. Each
payload starts with a u8 timestamp and a u32 key. The key begins one byte
after the timestamp. There is no padding before the key or value. Retail's
private update entry points resolve the local player through the player
system before calling the shared qualities mutator.

| Type | Retail entry VA | Value after key |
|---|---|---|
| 0x02CD | `0x6AF960` | i32 integer property |
| 0x02CF | `0x6AF9A0` | i64 long integer property |
| 0x02D1 | `0x6AF880` | i32 boolean property |
| 0x02DD | `0x6AF9F0` | Skill record |
| 0x02DF | `0x6AFAE0` | u32 skill initial level |
| 0x02E1 | `0x6AFAA0` | u32 skill advancement class |
| 0x02E3 | `0x6AF6D0` | Attribute record |
| 0x02E5 | `0x6AF840` | u32 attribute initial level |
| 0x02E7 | `0x6AF770` | SecondaryAttribute record |
| 0x02E9 | `0x6AF800` | u32 secondary attribute level selected by key |

0x02DF and 0x02E5 set the initial level (`0x593060`, `0x5CD860`), adding a
missing record, and leave the ranks and experience the player invested.

The skill, attribute and secondary attribute updates each have a public twin,
the private opcode plus one (0x02DE to 0x02EA; `0x6AFD20` to `0x6B01A0`), with
a u32 target object id between the timestamp and the key. They share the
private updates' handlers and stamps. Retail stores the value only when the
target has qualities, so the core applies them to the local player alone.

Attribute is three u32s: ranks, initial level, points spent. SecondaryAttribute
adds the current value. Skill is the 28-byte record in
[PlayerDescription](player-description.md#skills); it starts at the cursor after
the unaligned key. Primary ids 1 through 6 use PlayerDescription array order.
Secondary ids 1, 3 and 5 select the health, stamina and mana records. In a
single-field update the odd ids select the initial level, and 2, 4 and 6
select the corresponding current values (`0x5CDBA0`). Byte timestamps are per
property and the complete record uses the odd key. The complete skill record,
level and advancement-class writes share the skill's stamp. The
[quality stamper](quality-deltas.md#targets-and-stamps) accepts equal stamps,
so two field writes carrying the same stamp both apply.

## Inventory, trade and magic projection

PlayerDescription passes its two lists to ViewObjectContents and
UpdateObjectInventory (`0x564440`), seeding top-level contents and equipped
ids before all corresponding CreateObject messages need have arrived.
PutInContainer replaces an item's parent and Wield replaces it with the
local player and the new slot mask. Removal and drop remove ownership.
CreateObject and UpdateObject place the item by their description's container
(`SetWeenieDesc`, `0x558660`), with no check for an earlier removal: one handled
after InventoryRemoveObject (0x0024) brings the item back, so the
[order of the two queues](physics-shadow-observations.md#native-session-frames)
matters.
ViewContents populates a container's child ids. Container residency, slot
availability, derived burden and pending requests are local retail state.

Trade registration uses the second id as the local partner and compares the
first id to the player to identify the initiator (`0x56EE00`). Offer sides
are relative to the recipient. VendorInfo supplies the profile and rows;
bridge-derived prices, sell candidates and local close reasons have no
corresponding fields in that message.
The VendorProfile currency id names alternate currency. A wire id of zero
means ordinary currency, which the bridge publishes as Pyreal (0x111).
Compare the alternate-currency flag in either case and the id for alternate
currency only.

## Friends projection

The FriendsUpdate layouts are in [login-messages.md](login-messages.md#world-info-motd-and-friendsupdate).
The friends-list notice handler (`0x48E550`) replaces the stored list for update type 0.
Type 1 adds the first row (`0x48E1D0`). Types 2 and 3 remove a stored row when
both its id and its byte-exact narrow name match the first row in the update
(`0x48E290`, equality at `0x5BAD70`). An account added with a leading plus
and later removed without it stays in the stored list. The retail display
still drops the visible row by id. These deltas do nothing with an empty list.
Type 4 refreshes
the first row's display (`0x48DFB0`) without replacing the stored list that
the bridge samples, so the shadow comparison uses membership only. Wait for
the full list before comparing membership. Fellowship, allegiance and squelch
are separate streams.

## Titles projection

[CharacterTitleTable](first-light-messages.md#charactertitletable-0x0029)
replaces the displayed title id and list of earned titles. Compare both
against a valid, complete bridge snapshot for the same player. The comparison
uses membership and the row count. Retail's title display names come from
the catalog and are outside the wire projection.

Spellbook and enchantment changes operate on the registries seeded by
PlayerDescription. Bulk purge removes timed additive and multiplicative
entries; it preserves permanent entries (duration -1), cooldowns and vitae
(`0x595C50`). PurgeBad additionally preserves entries whose modifier type
has bit 0x02000000 set (`0x595C70`). PlayerDescription supplies the cooldown
and vitae groups explicitly. For later updates, the registry routes accepted
modifier records by the vitae (0x00800000) and cooldown (0x01000000) flags
(`0x594CE0`).
Retail starts and expires effects on its own clock. The bridge publishes
the additive and multiplicative lists, so the shadow retains cooldowns and
vitae in state and skips their absence in the bridge. Shared stable fields
are compared when the corresponding bridge rows are published.
