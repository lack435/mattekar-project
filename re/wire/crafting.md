# Crafting, salvage and tinkering

Addresses are VAs in the 2015 retail client. The server owns recipe lookup,
item consumption, skill checks, tinker odds, and the resulting inventory.
Client-side selection and prompts can prevent a request from being sent.

## Source on target

`ItemHolder::UseObject` (`0x5898B0`) checks the source and the normal
[inventory-use conditions](native-inventory-actions.md#retail-pre-send-rules)
before offering a target. The high half of the source's useability word
selects targeted use when nonzero. A source traded away or requiring a
wield location that is absent is refused at this stage. An owned UST (item
type bit `0x20000000`) on the normal tool-use branch opens the salvage panel
locally (`0x589290`, `0x4CBF70`).

`ItemHolder::TargetCompatibleWithObject` (`0x588350`) is the shared
pair predicate. It uses useability and the source's target-type mask.
There is no local recipe table in this path. The least-restricted use in
each half of the word prefers remote, viewed, contained, wielded, then
self (bits `0x20`, `0x10`, `0x08`, `0x04`, `0x02`, `0x4FD870`/`0x4FD8F0`).
Ownership includes the player object, contained objects (also in packs),
and the player's wielded objects (`0x58DF90`, `0x58DCE0`). Check in order:

| Condition | Retail reply |
|---|---|
| Either ID is zero or either object is missing | Silent refusal |
| Source is unowned and its least restriction is contained or wielded | Must own or must wield the source, respectively |
| Target is marked in trade | Cannot use the source on an item being traded |
| Target is unowned and the least target restriction is contained | Must own the target, except self with the self-target bit |
| Target is unowned and the least target restriction is wielded | Must wield the target |
| Target is self and the self-target bit is absent | Cannot use the source on yourself |
| Source target-type mask and target item type do not intersect | Cannot use the source with the target |

`TargetAcquired` (`0x589D20`) clears the pending source before checking the
pair. On a compatible pair it announces use, then takes one of these paths:

- A mana stone (item type bit `0x00080000`) without effects bit 0 takes
  precedence over salvage. It refuses to drain a Retained target (public
  flag `0x01000000`) and otherwise offers the local drain warning (`0x566EE0`).
- For a salvage bag (item type bit `0x40000000`), when
  `UseCraftSuccessDialog` is off (first options word bit 31, `0x5D44C0`),
  the client asks whether to apply the source and warns the target may be
  destroyed (`0x567790`). It uses the two public names and removes each
  literal ` (100)` from the source name (`0x566D10`). The callback
  (`0x566700`) sends only for yes and two nonzero stored IDs. No sends nothing.
- The remaining cases send immediately. `UseObject` with an already-selected
  target uses the same compatibility predicate but sends directly from
  `0x5898B0`; use the cursor path for the interactive destruction warning.

The [GameAction](physics-messages.md#0xf7b1-gameaction-envelope) nested type
is `0x0035` (UseWithTarget, `0x6AD3E0`). The payload is u32 source ID, u32
target ID, little-endian, with no padding between words. Sending enters
local busy/use state. The [UseDone and inventory events](inventory-events.md)
are separate from the outgoing action. UseDone with zero and no inventory
change can mean that the request had no effect.

Observed on Classic GDL 1.17 (#10280), using a dye pot (item type bit `0x00400000`)
on clothing. The empty pot that a dye leaves needs a free slot in the main pack; side
packs do not count. Without one nothing is used up, and the use ends with UseDone zero.
Before that the server refuses the empty pot, an item the client was never sent:
`InventoryServerSaveFailed` (`0x00A0`) with the pot's ID and code `0x03EF`, for which
retail prints no sentence. A target the dye has no recipe for ends in UseDone zero
alone, and a combat stance in UseDone `0x0042`, which has no sentence either.
Native names all three. When a recipe works, its inventory changes come before UseDone:
seen for five dyes in a row, none of which got the "no recipe" line.

## Tinkering chance

With `UseCraftSuccessDialog` on, the interactive bag path sends UseWithTarget
and lets the server offer a type-5 [ConfirmationRequest](confirmation-events.md).
The type-5 branch (`0x564EC8`) hands the narrow prompt and opaque context to
`0x6A34E0`. The dialog (`0x4ECA50`) appends ` Continue?` to the server text.
It neither reads local skill, workmanship or prior tinkers nor calculates
a percentage. Even a compatible pair can be refused by the server, for
example for an incomplete bag. The client replies with `0x0275` using type
5 and the same context, with 0 for no or 1 for yes (`0x6A2030`), and handles
matching `0x0276` to dismiss. The confirmation can outlive UseDone, so a
session keeps the prompt context independently of the busy count.

## Salvage panel

Opening (`0x4CBF70`) remembers the tool ID, clears the strip and resets the
material lock. Closing (`0x4CBFD0`) also clears the tool ID. The panel warns
that staged items will be destroyed. Individual drops and submission have
no additional confirmation in this path.

### Decal SDK hooks

The stock public `IACHooks` Salvage methods act on the existing Ust panel for
the current character. `UseItem(ust, 0)` opens that panel. `SalvagePanelAdd`
stages an eligible owned item without sending a game action or consuming the
item. An add of zero or a duplicate does not append an entry. An add while
the panel is closed does not stage the item for a subsequent open.

`SalvagePanelSalvage()` submits the panel's current batch without a second
confirmation. A populated batch sends one `CreateTinkeringTool` action with
the open Ust's ID and distinct staged item IDs in reverse insertion order.
The panel stays open and the strip clears. Submitting with a closed panel
or an empty strip sends nothing, including on a repeat after a populated
submission. All of these measured SDK calls return `S_OK`, including no-ops.
Server inventory and result messages still determine consumption and yield.

The stock SDK control covered two eligible same-material leaves. Native SDK
staging treats its argument as a single item. The recursive inventory drag
route remains available in the gameplay UI. Both use the same suitability
checks and the active character's salvage-multiple option.

### Panel staging and submission

The drag predicate (`0x4CC240`) refuses an unresolved object, an object the
player does not own (the only drag refusal with explanatory text on a drop),
an unavailable list, or a duplicate. The cursor ignores shortcut aliases
before calling the predicate (`0x4CC330`, `0x4CC3C0`). An owned container
with contained items passes the drag predicate without checking its own
material. The drop (`0x4CC020`, `0x4CC0E0`) walks its contained-item list in
order, recursively opening nonempty children and offering resolved leaves
to `AddItem`. Missing children are skipped. A drop of a nonempty pack can
be accepted even when it adds no leaf. The recursive path applies leaf
suitability and duplicate checks without repeating the root ownership check.

`IsItemSuitable` (`0x4CBC30`) checks, in order:

1. The material must be in 1 through 77 except 3, 9, 56, 65 and 72
   (`0x5CA650`).
2. Current structure, compared unsigned, must be below 100. A partial bag
   can pass. The predicate does not reject the salvage item type itself.
3. With `SalvageMultiple` off (second options word bit 7, `0x5D4A50`), a
   nonzero panel material must match. With it on, materials may mix.
4. The public Retained flag (`0x01000000`) must be clear.

The suitability routine does not branch on wielded location, attunement,
value, or workmanship. In particular an owned wielded item is not refused
solely for being wielded, and Retained here is a public descriptor flag, not
an attunement appraisal. The server may still refuse or skip a staged ID.

`AddItem` (`0x4CBEC0`) sets the leaf's local trade state to 1 while staged,
and stores the first accepted material at the empty-to-nonempty transition.
Removal (`0x4CBBC0`) clears that flag and drops the material lock only when
the list becomes empty. The material lock survives removal of the first
item while another remains. Removal compacts later cells (`0x4E4C70`,
`0x46DE80`, `0x459590`), and adding fills the first vacant cell (`0x4E4A90`).

`gmSalvageUI::Salvage` (`0x4CC430`) scans the occupied strip from highest
slot to lowest, appending nonzero IDs to the tail (`0x48BD40`). The list packer
(`0x48B9F0`) follows that order. With a nonempty list and nonzero tool ID,
the panel releases the local trade flags, sends the batch, and clears the
strip and material lock, even on send failure. It leaves the panel open.
It does not recheck leaf suitability at submit time. The outgoing nested
type is `0x027D` (CreateTinkeringTool, `0x6AC790`). The payload after the
type is u32 tool ID, i32 count, then that many u32 item IDs, little-endian.
There is no padding in this layout. The server responds with
[SalvageOperationsResult](inventory-events.md#inbound-types), including its
chosen skill, unsuitable IDs, materials and augmentation bonus for an ordinary
salvage. In the stock ACE control, combining two partial Silver bags sent the
same `0x027D`, then received bare `0x0024` removals for both inputs and a
`0x0022` placement plus `0xF745` creation for the new bag, without `0x02B4` or
UseDone. Salvaging a piece of armour on the same connection did receive
`0x02B4`. Native also settles a bags-only combination from those inventory
updates once the submitted bags are gone and the new owned outputs account for
all submitted units by material.

The stock client writes a normal chat line (type 0) for the yield from an
ordinary salvage result. For example, a Short Sword produced
`You obtain 1 Gold (ws 6.00) using your knowledge of Item Tinkering.`
After training and raising Weapon Tinkering, a comparable roll produced
`You obtain 6 Gold (ws 6.00) using your knowledge of Weapon Tinkering.`
The result supplies the material, whole units, workmanship shown to two
decimals, and the selected skill (18 Item, 28 Weapon, 29 Armor, or 30 Magic
Item Tinkering). Native emits the yield when it receives the player's result,
including when no panel is waiting. The silent inventory-only combination
of partial bags does not supply a yield result to format.
