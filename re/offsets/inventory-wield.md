# Player inventory & wield state

How the 2015 client stores the local player's inventory (wielded + pack items),
used by `bridge/src/object_walk_inventory.cpp` (GatherInventory/PublishInventory) and the
ADR 0017 inventory extension. RVAs off the fixed base `0x400000`. Anchored on the
Chorizite tables (`re/chorizite/inventory-trade.md`, `weenie-properties.md`) and
the cvdump layouts ([struct-layouts.md](struct-layouts.md)).

## Inventory items are weenie-only

Pack/wielded items are NOT in the physics object table the frame mirrors
(`CObjectMaint.object_table` @ +132); they live in the WEENIE table
(`CObjectMaint.weenie_object_table` @ +180). `ItemHolder::UseObject(iid,0,0)` (the
USE verb, [object-selection-use.md](object-selection-use.md)) resolves its target
via `ClientObjMaintSystem::GetWeenieObject`, so inventory iids are addressable by
the one-shot USE channel: using a pack weapon wields it, using a wielded one stows
it (retail double-click parity, gated client-side by
`ItemHolder::DetermineUseResult`).

## The data chain

```
player CPhysicsObj (global RVA 0x444D68)
  +300 -> ACCWeenieObject (weenie; LongHashData id @ +8)
    +0x50 -> CObjectInventory          (objInventory; also hashed by owner iid in
                                        CObjectMaint+460 object_inventory_table)
    +0x98    PublicWeenieDesc (pwd) base
    +0xA4    weenie CLASS id (wcid)    (authoritative creature-variant identity;
                                        names and scale are not substitutes)
    +0xB4    pwd._containerID          (container iid; pwd+0x1C)
    +0xB8    pwd._wielderID            (wielder iid; pwd+0x20; a wielded item
                                        has +0xB8 == player iid)
    +0xC8    pwd._itemsCapacity        (capacity count, NOT an iid; pwd+0x30)
    +0xCC    pwd._containersCapacity   (capacity count, NOT an iid; pwd+0x34)
    +0xD0    pwd.m_itemType            (ITEM_TYPE mask; InqType `mov eax,[ecx+0xd0]; ret`)
    +0x100   pwd bitfield              (DOOR/ATTACKABLE bits; 0x800000 = container)

CObjectInventory (cvdump: LongHashData base, size 76)
  +0x0C  _itemsList (IDList)       head @ +0x10, count @ +0x1C
  +0x24  _containersList (IDList)  head @ +0x28, count @ +0x34
  +0x3C  _invPlacement (PackableList<InventoryPlacement>)  head @ +0x40
```

`ItemHolder::DetermineUseResult` (VA `0x589290`) compares `[esi+0xB8]` against the
player iid (SmartBox+0xF4) and `[esi+0xB4]` against `ClientUISystem.groundObject`
(+0x18), and reads `+0xC8`/`+0xCC` only as zero/nonzero capacity tests alongside
bitfield bit `0x800000` (the `IsContainer` predicate). `+0xC8`/`+0xCC` are
capacities, never iids.

List node layouts:

- **IDList node** `{ iid @ +0, prev @ +4, next @ +8 }`; IDList itself is
  `{ vfptr, head @ +4, tail @ +8, ?, count @ +0x10, -1 @ +0x14 }`
  (ctor VA `0x5AEDB0`; `IDList::GetPlace` VA `0x5AEC50` walks `[node+8]` comparing
  `[node+0]`).
- **InventoryPlacement node** `{ PackObj vfptr @ +0, iid @ +4, loc @ +8,
  priority @ +0xC, next @ +0x10 }` (`ACCWeenieObject::GetLocationOnObject` RVA
  `0x18DC00`, `GetObjectAtLocation` RVA `0x18DC30`). `loc` is the INVENTORY_LOC
  bitmask (`re/chorizite/enums.md`): MELEE_WEAPON_LOC `0x100000`, MISSILE_WEAPON_LOC
  `0x400000`, MISSILE_AMMO_LOC `0x800000`, WEAPON_READY_SLOT_LOC composite
  `0x3500000`. **The placement list is the wielded set**: `SetPlayerWieldLocation`
  (RVA `0x18E6F0`) resolves the player weenie via `GetWeenieObject(SmartBox+0xF4)`
  and edits this list.

Accessors (RVAs; all `mov eax,[ecx+0x50]`-prefixed thiscalls):

```
InqType                    0x18D700: mov eax,[ecx+0xD0]; ret
GetNumContainedItems       0x18CCE0: eax=[ecx+0x50]; eax=[eax+0x1C]
GetContainedItemsList      0x18CD20: eax=[ecx+0x50]+0x0C
GetContainedContainersList 0x18CD30: eax=[ecx+0x50]+0x24
GetInvPlacementList        0x18CE20: eax=[ecx+0x50]+0x3C
IsContainer                0x0A48A0: [ecx+0x100]&0x800000, then [ecx+0xC8],[ecx+0xCC]
CObjectInventory ctor      0x2B5BC0: [this+8]=ownerID; IDList ctors @ +0xC/+0x24;
                                     _invPlacement vfptr @ +0x3C
```

**Ammo gotcha:** ammunition carries TYPE_MISSILE_WEAPON too but wields at
MISSILE_AMMO_LOC. "A missile weapon is wielded" checks must gate on
WEAPON_READY_SLOT_LOC (`0x3500000`), not on any nonzero loc.

## Weenie hash lookup (per-iid, no full-table walk)

`CObjectMaint::GetWeenieObject` RVA `0x1088E0` (thiscall on the CObjectMaint at
global RVA `0x442ADC`):

```
table   = objmaint + 180          ; weenie_object_table (LongHash<CWeenieObject>)
mask    = [table+4]               ; buckets-1 (power of two)
shift   = [table+8]
buckets = [table+12]
bucket  = ((iid >> shift) ^ iid) & mask
node    = buckets[bucket]         ; node { next @ +4, id @ +8 } == the weenie
```

Same intrusive node shape as the physics table.

## Bridge publication

- `AcInventory` (diagnostic list channel): `AcInventoryItem { iid, wield_loc,
  item_type, container_iid }`; SEH-guarded gather each frame: placement list
  (wielded, with loc), then `_itemsList` (top level), then `_containersList` and
  each pack's `_itemsList`; a type pass resolves `pwd.m_itemType` via the hash
  above. Republished only when the gathered set changes.
- The ADR 0017 inventory extension (`AcInventorySnapshot`) carries the full owned
  graph.
- Protocol v102 adds the player's HeritageGroup (STypeInt `0xBC`, 188) and
  AetheriaBitfield (STypeInt `0x142`, 322) to the snapshot header, read each frame
  with `CBaseQualities::InqInt` (RVA `0x190C20`, VA `0x590C20`) on the player weenie's
  qualities (`+0x14C`, then `+0x38`), the same call the burden read uses. Retail's
  readers: `gmPaperDollUI::UpdateAetheria` (VA `0x4A41C0`; a missing 0x142 leaves its
  local 0, i.e. no sigil unlocked; bit 1 blue = sigil one `0x10000000`, bit 2 yellow =
  sigil two `0x20000000`, bit 4 red = sigil three `0x40000000`),
  `gmPaperDollUI::RecvNotice_PlayerDescReceived` (VA `0x4A4750`, reads 0xBC and 0x142)
  and `CPlayerSystem::IsOlthoi` (VA `0x560F80`, heritage 12/13).
- `tools/harness/equip_harness.py` reads the channel, issues USE on a chosen
  weapon, and polls until the wield state confirms (`--ensure
  fists|melee|missile`, `--use-iid`, `--list`).

## Clothing priority (protocol v140, #2914)

`PublicWeenieDesc._priority` sits at ACCWeenieObject `+0xBC`, the word before `_valid_locations`
(`+0xC0`): the item's coverage layers (ACE's CoverageMask, retail's ClothingPriority). Live-verified
2026-10-10 on +Refive: Doublet `0x8` (worn at `0x6`), Pants `0x16` (valid `0xC4`), Shoes
`0x10000`, Academy Coat `0x3C00`; zero for jewellery, weapons and anything not worn. Retail's
`CPlayerSystem::AutoWearIsLegal` (VA `0x55FCB0`) refuses a piece only when
`_priority & clothingPriorityMask` (the worn set's layers) is nonzero, which is why Pants go on over
a Doublet although both are worn at the abdomen (`0x4`); `InventoryPlacement::DetermineHigherPriority`
(VA `0x4A4820`) ranks the outer piece by the higher value. The doll's shirt and pants slots show only
what is worn at `0x2` and `0x40` (`gmPaperDollUI::SetUIItemIntoLocation`, VA `0x4A6300`).

## Paper-doll drop, swap and unequip (ADR 0046 P3-20a)

Retail's doll drop onto a slot is `gmPaperDollUI::AcceptDragObject` (VA `0x4A3E80`): the slot's
location must meet the item's `_valid_locations` (a melee weapon, `0x100000`, is also valid on the
shield slot `0x200000`, and then the side is LEFT); a slot in `0x80001FF` (head, hands, feet,
clothing, cloak) goes to `AutoWear`, any other to `AutoWield(id, side, 0, 1, 0, 0)`. The bridge's
`EQUIP_SLOT` (protocol v99, `bridge/src/inventory_operation_dispatch.cpp`) makes the same two calls.

| Function | RVA | Prototype (proved) |
|---|---:|---|
| `CPlayerSystem::AutoWield` | `0x1617D0` | thiscall `bool(uint iid, UI_SLOT_SIDE side, int quiet, int unblock, int autoSort, int retry)`; `ret 0x18` |
| `CPlayerSystem::AutoWear` | `0x160F30` | thiscall `bool(uint iid, int* alreadyWorn, int quiet)`; `ret 0xc` |
| `CPlayerSystem::AutoWearIsLegal` | `0x15FCB0` | thiscall `bool(uint iid, int* alreadyWorn, int quiet)` |
| `CPlayerSystem::RecvNotice_ServerSaysMoveItem` | `0x164000` | retries the wield after the blocker moved |

`this` is the `CPlayerSystem` singleton at global RVA `0x47119C`. `UI_SLOT_SIDE`: 0 none, 1 left,
2 right (wrist and finger slots pick their side; the doll passes left for the shield slot).

**Left-hand Tether (#9547).** A tethered weapon keeps `_valid_locations` `0x100000`; the server sets bit
`0x40000000` (wield left) in the weenie bitfield (`+0x100`) and Bool 130. `ItemHolder::DetermineUseResult` (VA
`0x589290`) then answers 8 instead of 3, and the jump table in `CPlayerSystem::UsingItem` (VA `0x563D10`) sends 8 to
`AutoWield(iid, LEFT, 0, 1, 0, 1)`: `0x200000`, moving the off hand's occupant to the pack first. Only a use reads the
bit; a direct `AutoWield` with side 0 still takes the main hand. The description was read live on native against ACE
(2026-12-24, before and after a relog); the two functions by disassembly.

Live-verified against ACE on 2026-09-27 with `re/tools/frida/equip_swap_probe.js` (the `ret`
immediates first, then one call on the main thread from a `Client::UseTime` listener), and again
through the bridge's `EQUIP_SLOT` and `MOVE_EXACT` from the editor:

- **Swap:** with a club wielded, `AutoWield(mace, 0, 0, 1, 0, 0)` returns 1; the client moves the
  club to the main pack (`ItemHolder::AttemptToPlaceInContainer(club, player, 0, ...)`, place 0,
  "... to your backpack"), then retries `AutoWield(mace, ..., retry=1)` on each
  `ServerSaysMoveItem`; the mace ends wielded at `0x100000`. One foreign attempt-failed notice
  arrives during the retry (the bridge reports it flagged foreign).
- **Dual wield:** `AutoWield(club, LEFT, 0, 1, 0, 0)` with a mace wielded wields the club at
  `0x200000`.
- **Armour overlap:** a coat (`0x1E00`) on the chest slot with pauldrons (`0x800`) worn: AutoWield
  wields it at the free chest bit, and ACE refuses the whole coat ("You must remove your Studded
  Leather Pauldrons to wield Academy Coat", then "... can't be wielded" and the attempt-failed
  notice). Two pants: `AutoWear` returns 0 at once (`AutoWearIsLegal` quiet: legal 0, alreadyWorn
  0 -- another worn piece covers it) and the client names the blocker.
- **Unequip:** `UIAttemptPutInContainer(container, place)` (RVA `0x18E4B0`) on a WORN item makes
  ACE unequip it into that pack at that place (a club into a sack at place 1 landed at ordinal 1).
  `MOVE_EXACT` therefore accepts a worn source (`slot_kind` WIELDED); `SPLIT` still does not.
- **Picking up a ground pack (#3491):** `UIAttemptPutInContainer(player, place)` on a pack lying on
  the landblock picks it up into that container slot, the server walking the character to it first
  (seconds, not frames). Live (2026-10-24, ACE, +Re): the empty pack `0x80001B99` dropped with
  `UIAttemptPutIn3D` (container `+0xB4` read 0 after ~310 frames), then `(player, place 0)`, was back at
  ordinal 0 a few seconds later. A pack's weenie reads stack `+0xF8` 0 and max stack `+0xFC` 0 (not 1),
  item type `+0xD0` `0x200` (container), items capacity `+0xC8` 24, containers capacity `+0xCC` 0, on
  the ground as in the pack.
- **Picking up from the 3D view (#3490):** the same whole take, started by a drag past the orbit
  threshold on a loose object (placed, not a creature, player, door, house hook or SOLID fixture). The
  bridge refuses a single object whose weenie bitfield `+0x100` has Stuck `0x4` (a chest reads `0x15`,
  a door `0x1014`: `object_walk_internal.h`), so a portal or another ethereal fixture never reaches the
  client's put. Since v153 the world-name answer carries the same bitfield (`AcWorldNameArt.weenie_bitfield`),
  so UE never starts that drag on a stuck object and the press stays the camera's orbit (#3516).
- **Rearranging side packs (#3487):** the same call on a side pack with the player as the container
  and a container-slot place moves the pack there, as retail's pack-column drop does
  (`UIElement_ItemList_AcceptDragObject` -> `ItemHolder_AttemptToPlaceInContainer(pack, player, ..,
  newSlot)`). Live (2026-10-24, ACE, +Re, seven packs filling ordinals 0-6): pack `0x80001B99` at 0
  called `(player, place 3)` at the EndScene entry landed at ordinal 3 and the three packs before it
  shifted down one; called back `(player, place 0)` restored the order. An occupied place is an
  insert, as for items; `MOVE_EXACT` takes a container source whose destination is the player, with
  the place checked against the container capacity.

The editor's live-certification console commands drive the same entry points as a drop or a
double-click: `ac.Inventory.DropOn <iid> <pack or item> [after]`, `ac.Inventory.EquipSlot <iid>
<slot>`, `ac.Inventory.DoubleClick <iid>` (ac_ui cannot start an inventory drag).

## Taking part of a ground stack (#2290)

Retail takes part of any stack it is told to place, a stack on the ground included:
`ItemHolder::AttemptToPlaceInContainer` (RVA `0x188F70`, the drag-into-pack handler) compares the
split quantity (global RVA `0x41D7EC`, set by the split control) with the dragged stack's count
(global RVA `0x41D7F0`). Below it, it calls
`ACCWeenieObject::UIAttemptSplitToContainer(containerIid, place, amount)` (RVA `0x18E600`) on the
dragged weenie, whoever holds it; otherwise `UIAttemptPutInContainer`. The split forwards to
`CM_Inventory::Event_StackableSplitToContainer` (RVA `0x2AD030`) behind
`IsPlayerReadyToMakeInventoryRequest` (static analysis; Chorizite's entrypoint table agrees on
both addresses).

- **Prototype:** thiscall, `ret 0xc` (three stack words). Entry bytes
  `56 6A 00 8B F1 E8 76 F8 FF FF` (`push esi; push 0; mov esi, ecx; call` the readiness check at
  RVA `0x18DE80`), read live.
- **Live (2026-10-02, ACE):** on a 25-Pyreal ground stack (`@create 273 25`, no container, no
  wielder), one call `(player, place 0, 5)` at the EndScene entry
  (`re/tools/frida/ground_split_probe.js`) gave a new 5-Pyreal item at the main pack's place 0
  (a new server id) and left 20 on the ground (the weenie's `_stackSize`, `+0xF8`, updated by the
  server). The owned Pyreal total rose by exactly 5 and the inventory generation advanced once.
  The split globals read 5/5 afterwards.
- A ground stack has container `+0xB4` and wielder `+0xB8` both 0. The bridge's `SPLIT_FROM_WORLD`
  checks that, the stack (`+0xF8`) and the max stack (`+0xFC`) on the weenie before it calls.
- **From an open chest or corpse (#2300):** `AttemptToPlaceInContainer` takes the split for any dragged
  weenie, a loot-window item included, so the same call serves. Live (2026-10-02, ACE, +Rethree): a
  chest (`@create 143`, `0x8000326A`) opened with `use_object`, seeded with 25 Pyreals by one owned split
  `(chest, place 0, 25)`; then one call on the chest's stack (`0x80003263`, container `0x8000326A`)
  `(player, place 0, 5)` at the EndScene entry (`ground_split_probe.js`, `from: 'container'`) gave a new
  5-Pyreal item at the main pack's place 0 (`0x80003264`, a new server id), and the chest's stack read 20
  in both the weenie and the external snapshot. The owned Pyreal total rose by exactly 5. The permission
  system allowed the call. The bridge's v123 `SPLIT_FROM_WORLD` accepts such a source when its weenie is
  held by the open container's root or one of the root's packs.
- **The whole stack (#2942, v141):** at a split quantity equal to the count, `AttemptToPlaceInContainer`
  calls `ACCWeenieObject::UIAttemptPutInContainer(containerIid, place)` (RVA `0x18E4B0`, the call
  `MOVE_EXACT` and `TAKE_EXACT` make) instead, and the bridge's `SPLIT_FROM_WORLD` does the same.
  Live (2026-10-11, ACE, protocol v141): on a 50-Pyreal ground stack (`@create 273 50`), a 10 split
  then the remaining 40 through `ac_inventory take_preferred`; the 40 moved into the main pack under
  the stack's own id (`0x80002C6E`, cell 0 afterwards) and nothing was refused. A second stack of 30
  taken with no quantity (its count from the name query) did the same.

## Item identity across relogs

Player and item IIDs are stable across graceful relogs, but a destroyed IID could
be recycled and cannot be told apart from a reused one between snapshots. So item
bindings are not persisted, and manual slots, Favorite, and Protected are cleared
on every authoritative inventory generation change (not just bridge/player epoch
changes). Only generic presentation preferences cross a relog or inventory
mutation.
