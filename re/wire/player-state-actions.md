# Character options, shortcuts and spellbook actions

Addresses are VAs in the 2015 retail client. Actions use the
[GameAction envelope](physics-messages.md#0xf7b1-gameaction-envelope). All
numbers are little-endian. The following fields start at byte 12.

| Type | Payload | Retail sender |
|---|---|---|
| 0x0005 | u32 PlayerOption ID, i32 enabled (0 or 1) | 0x6A2330 |
| 0x019C | i32 slot, u32 object ID, u32 spell ID (zero for an item shortcut) | 0x6A1CD0, data pack 0x4A3880 |
| 0x019D | i32 slot | 0x6A25E0 |
| 0x01A1 | PlayerModule, described below | 0x6A1EE0 |
| 0x01A8 | u32 spell ID | 0x6A4040 |
| 0x01E3 | u32 spell ID, u32 insertion position, i32 bar | 0x6A1D90 |
| 0x01E4 | u32 spell ID, i32 bar | 0x6A26B0 |
| 0x0224 | u32 component data ID, i32 desired level | 0x6A3170 |
| 0x0286 | u32 spellbook filter word | 0x6A2850 |

No fixed payload has extra padding. Each sender obtains an order stamp and
returns it to the counter on a failed send. The UI generally ignores the
result and retains the optimistic local edits described below.

## Character options

PlayerModule::Pack (0x5D5640, header at 0x5D5520) writes the same structure
decoded in [PlayerDescription](player-description.md#character-options-and-favorites).
In an outgoing snapshot the mask always has 0x460. Add 0x001 if the shortcut
manager exists, 0x008 if the desired-component table exists, 0x100 if the
generic options object exists, and 0x200 if the gameplay property collection
contains any entries. Empty allocated shortcut, component and generic blocks
still count as present. There is no 0x080 legacy timestamp block. The
timestamp string setter (0x5D5880) stores it in generic string key 1.

Write the mask and primary options word, optional shortcuts (ascending slot
order, 0x5D6820), eight lists of counted favorite spell IDs, optional
desired-component hash table, spellbook filters, secondary options word,
optional generic options, then the optional gameplay archive. Zero-fill
to a four-byte boundary after the last block. The gameplay property archive
is byte-packed with no preceding size. Its
[fields and version footer](player-description.md#gameplay-options-archive)
are shared with PlayerDescription. A writer can compute the footer offset
from the new serialized size. A decoded archive retains wire entry order,
version header reserved bits and compressed count widths, including long
forms for small values, so encoding an unchanged archive reproduces its
bytes. Retail's outbound writer walks the in-memory property hash buckets
and emits the normal compressed widths (0x429760, 0x401A80). It opens a
fresh archive with inline Core version 2, even when the archive received
at login used a different version header or had a footer. Packed generic
and desired-component tables likewise traverse their own hash buckets.
The packable-table reader prepends each entry to its bucket, so repacking
reverses the input order of keys that hash to the same bucket. Updating a
desired level changes the value in place. Adding a key prepends it.

The boolean setter (0x5D4F20) changes the corresponding bit only if the
value changes, then invokes the player-option callback (0x59B8F0). The
option getter is 0x5D4AF0. Indexed by ID 0 through 52, the primary/secondary
word bits are given below. Add 32 to a secondary word bit number.

```text
 1  2  3 17 16 32  6  7  8  9 10 11 12 13 15 18
19 20 29 21 22 23 25 26 27 28 31 30 33 37 34 35
36 38 39 40 41 42 43 44 45 46 47 48 49 50 51 52
53 54 55 56 57
```

The immediate IDs (0x59B600) are 0, 1, 2, 15-18, 25, 27, 35-39, 42,
43, 46, 47 and 49-52. The callback emits 0x0005 with the current value.
The callbacks for IDs 2 (ignore fellowship requests) and 18 (auto-accept)
clear the other through its setter only when enabling their own flag.
Disabling a flag does not clear its peer. Each changed setter sends after
its nested callback returns. Enabling 18 while 2 is set therefore clears
2 and retains 18, sending (2,0) then (18,1). The reverse change retains 2
and clears 18. A generated stock Options take verified both the displayed
checkboxes and the client-authored option snapshot for the 2-to-18 change;
the prior interpretation that recursion cleared both flags was incorrect.

Other changed booleans mark the module dirty for a 0x01A1 snapshot.
Setting a gameplay property (0x5D6410) or successfully setting a per-chat
window property (0x5D66C0) changes the collection and triggers the same
dirty state (0x59B8A0). Checkbox, bitfield and slider apply paths select
between PlayerOption, gameplay property and local preference storage.
Local preferences have their own notification and do not mark the module
dirty. The first dirty change records the current timer time. Later
changes do not postpone the send. The in-world player tick sends when
that time plus 480 seconds is reached (0x563EB0 -> 0x59B720). Saving
the option page (0x4F3370) or logging off (0x5642C0) flushes dirty state
through 0x59B670. That helper can also be called with force. Retail clears
dirty after attempting the send.

## Item shortcuts

The toolbar has slots 0..17. The persistent shortcut manager accepts
only those slots (0x5D68A0, 0x5D67A0). A newly installed entry replaces
the prior entry for that slot. The stored manager preserves either ID in
login records, including a spell ID.

CreateShortcutToItem (0x4BE750) rejects zero or unresolved object IDs.
The eligibility helper (0x4BDE60) rejects an object with public flag 0x4
or item type bit 0x10 unless its ownership virtual returns true. It also
rejects an object whose nonzero immediate container is the active vendor.
The create routine then requires ownership or, for a pickup-enabled drop,
a successful request to place the item in the backpack. The server still
owns the transfer. The ordinary shortcut notice (0x4BF620) disallows
pickup and suppresses the refusal text.

With requested slot -1 the create routine rejects an existing shortcut
to the same ID or a full toolbar. For explicit placement it first removes
any prior shortcut to the same object, sending 0x019D for that slot. The
low-level add (0x4BE630) chooses the first empty slot for an out-of-range
request and sends nothing when no such slot exists. With a valid slot it
can replace a cell directly. It flushes the UI cell, installs the object
(or marks its unresolved UI item for later resolution), sends 0x019C and
stores the entry. An explicit remove (0x4BE180 -> 0x4BE0E0) needs an occupied
cell with a nonzero object ID. Removal by object finds the first matching
cell and can remove its alias even if the object itself no longer resolves.
The UI clears the cell and any live object's shortcut number, sends 0x019D
and removes the entry from the manager.

On an inventory drop the UI removes the destination first, attempts create
with pickup enabled and, if the displaced item differs from the incoming
one, adds it to the next empty slot to the right with wraparound
(0x4BF450, 0x4BE1F0). Other alias kinds do nothing. Moving a toolbar alias
removes the source on drag begin and can put a displaced item into that
now-empty source cell. This path uses the low-level add. It does not
repeat the ownership predicate. These steps can produce multiple actions.

## Spell bars and spellbook

There are eight bars, numbered 0..7 (0x4C68F0, 0x5D5460, 0x5D5A60).
Adding from a spellbook selection normally starts with a learned spell.
The by-ID add path (0x4C7C50) requires a nonzero ID and a player module.
It does not test spellbook membership. A spell-table lookup supplies tooltip
text only. The in-world magic system must exist to finish the add. A normal
add to a bar that already contains the ID is ignored. The same ID can
appear on a different bar. Drag/drop forces the add. A forced insertion
first removes the existing matching row on that bar with 0x01E4 and
decrements a requested position strictly to the right of that row.
Starting a drag from a bar also removes the source before drop
(0x4C7F50). A direct remove (0x4C74E0) needs a nonzero ID in the visible
bar, removes the first matching favorite and clears that selection.

The favorites list is variable-length. The insert routine (0x5D5320)
inserts before the requested element, or appends when the unsigned index
reaches or exceeds the list length. The add UI (0x4C7C50) replaces the
append sentinel -1 with the count **after** adding the new row. An explicit
position is sent after the reorder adjustment without clamping the wire
word. The normal UI supplies a hovered row or the append sentinel
(0x4C8520). There is no separate hotkey count limit on this list.

Spellbook deletion asks for confirmation (0x48C030). The callback
(0x48BEF0) sends only on yes with the stored nonzero ID. It does not
recheck membership at confirmation time. The request does not remove a
spell locally. The server owns the learned spellbook and the inbound
RemoveSpell (0x568630) drives the spellbook and favorite UI refresh.

The filter UI (0x48B8C0) sets or clears the selected bit, preserves other
bits, and sends the entire word only when it changed. It updates PlayerModule
before sending. Creature, Item, Life and War use 0x1, 0x2, 0x4 and 0x8,
Void uses 0x2000, and levels 1..8 use 0x10 through 0x800.
The input listener (0x48C3A6) then rebuilds the live copy of the spellbook
(0x48BDD0, which calls the checkbox reset routine) and scrolls its list at
page +0x5FC to row zero (0x46ED00).

## Desired component levels

The component panel commits a displayed component row only if its parsed
signed level is 0..5000 inclusive (0x48A7A1). It sends even when the
requested amount equals the old one. The row stores the purchasable
weenie class, not the formula component's table key. The class is sent as-is,
and the PlayerModule setter (0x5D5A90) inserts or overwrites the amount,
including zero. A panel refresh writes zero locally and sends zero when a
row's stored level is outside the supported range (0x48A413). The separate
communication clear path (0x570C25) sends component ID zero and level -1
and clears the local table. Server persistence and any component purchase outcomes
are server-owned.

The desired levels table pointer is at PlayerModule +0x88 and is null
before allocation. The table's bucket array and bucket count are at +8
and +0x0C. Each entry holds the weenie class, signed level and next pointer
at offsets 0, 4 and 8 (0x5D5760). The visible component row refresh at
0x48A310 accepts one weenie class. The stock edit sends 0x0224 before
calling the local setter.
