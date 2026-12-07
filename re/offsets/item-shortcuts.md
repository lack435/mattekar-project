# Item shortcuts

ADR 0017 P8 (`bridge/src/item_shortcut.cpp`). Module-relative RVAs from
`acclient.exe` unless stated otherwise.

## Authoritative state

`CPlayerSystem*` is the global at RVA `0x47119C`. Its player module owns the
shortcut manager at `+0x38`. The manager stores exactly 18 `ShortCutData*`
entries beginning at `+0x04`.

The manager is lazily allocated: a null `+0x38` on a clean profile is an
authoritative complete all-empty state, not a malformed read. The bridge publishes
18 indexed EMPTY slots; the first normal `CreateShortcutToItem` call allocates and
persists the manager.

One `ShortCutData` has:

| Offset | Type | Meaning |
|---|---:|---|
| `+0x04` | `uint32` | slot index, 0 through 17 |
| `+0x08` | `uint32` | object IID |
| `+0x0C` | `uint32` | spell ID |

All 18 slots are ordinary shortcuts. Slot 0 is retail's first, the toolbar cell
labelled 1 (key 1), and slot 17 its last; v52 took slot 0 for an inventory/backpack
alias and hid it, which was wrong (#2585). Verified live 2026-10-04 on +Rethree with a
read-only Frida probe of the manager: slot 0 held a Pyreal coin stack (`0x8000288F`,
WCID 273), slot 1 was null, slots 2 and 3 held arrowshaft bundles; retail's toolbar
showed the Pyreals in cell 1, cell 2 empty and the arrowshafts in cells 3 and 4.
Nonzero spell IDs are preserved only as unsupported
source data; Mattekar's shortcut surface is item-only.

## Native toolbar actions

The active `gmFloatyToolbarUI` is found in the UI manager global at RVA
`0x43E03C`, whose element SmartArray begins at `+0x14`; match exactly one element
with the toolbar vtable RVA `0x3B5650`.

| RVA | Function | Signature/use |
|---|---|---|
| `0x0BE750` | `CreateShortcutToItem` | `thiscall void(toolbar, iid, slot, true, false)` |
| `0x0BE630` | `AddShortcut` | internal persisted add/update path |
| `0x0BE180` | `RemoveShortcutInSlotNum` | `thiscall uint32(toolbar, slot, true)` |
| `0x0BDFE0` | `UseShortcut` | retail shortcut activation path |

`CreateShortcutToItem` reaches `AddShortcut`, persists the assignment (it
survives relog), and emits the normal character event. The bridge uses the native
create/remove paths for edits. UE activation reuses the serialized ADR 0017
inventory Use action so item mutation stays on the single inventory-operation
pipeline. Consuming the final item destroys the object and the client clears the
shortcut itself.

## Availability and cooldown

The shortcut item is resolved through `CObjectMaint` (global RVA `0x442ADC`).
Relevant `ACCWeenieObject` fields:

| Offset | Type | Meaning |
|---|---:|---|
| `+0x7C` | `uint32` | shortcut number |
| `+0x80` | `bool` | client ghosted/unavailable |
| `+0x134` | `uint32` | cooldown ID |
| `+0x138` | `double` | cooldown duration |
| `+0x14C` | pointer | qualities |

The player's qualities point to the enchantment registry at `+0x70`; its
cooldown list is at `+0x0C`. A list record carries enchant ID at `+0x04`,
start time at `+0x18`, duration at `+0x20`, and next pointer at `+0x50`.
For cooldown IDs below `0x8000`, the matching active enchant ID is
`0x18000 | cooldown_id` (the registry's `0x10000` namespace bit plus `0x8000`;
e.g. cooldown 3 -> `0x18003`). Larger IDs fail closed rather than carrying into
another namespace. Client time is the double at RVA `0x4379A8`.

Every item tile, not only a shortcut, shows its group's cooldown (v135, #2679): retail's
`UIElement_UIItem::UpdateCooldownDisplay` (`0x4E2AB0`) asks the player's registry
(`CEnchantmentRegistry::OnCooldown`, `_cooldown_id + 0x8000` in its namespace) for any item
element's weenie. The bridge publishes each inventory node's `+0x134` as
`AcInventoryNode.cooldown_id` (`AC_INVENTORY_META_COOLDOWN`) and every running item group from
the same cooldown list as `AcItemCooldowns` (each record whose enchant ID is `0x18000 | id`), so
UE reads one list for the shortcut bar, the pack, the paper doll and the loot window. Retail
draws the share in ten 10% steps (`m_elem_Icon_Cooldown_10..100`) on a 1 s heartbeat; Mattekar's
Remastered tiles keep the kit's continuous scrim, and Original View's hosted retail windows draw retail's steps
([re/wire/ui-item-cooldowns.md](../wire/ui-item-cooldowns.md)).

Client ghosting is published separately from cooldown. Remaining time is
`start + duration - client_time`, clamped to `[0, duration]`. Invalid list shape,
unreadable pointers, non-finite values, or contradictory counts fail closed and
retain the last complete shortcut snapshot.

## Bridge contract

The protocol carries an independently seqlocked snapshot, a non-coalescing
assignment/removal mailbox, a retained-result control, and a terminal result.
Edits are bound to the shortcut bridge epoch, player epoch, and snapshot
generation; assignment also requires that the IID still exists in the complete
authoritative inventory snapshot. The bridge calls the native toolbar path on the
client render thread and reconciles the slot before publishing one retained
terminal result.
