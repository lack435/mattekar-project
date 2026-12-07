# Character title updates

## AddOrSetCharacterTitle (0x002B)

CM_Social::DispatchUI_AddOrSetCharacterTitle (0x6A6420) checks the type and
passes the next two words to ClientUISystem::Handle_Social_AddOrSetCharacterTitle
(0x565000). Fields are little-endian, with no padding. Offsets start at the
type. For the ordered form, add 12 bytes for the standard GameEvent envelope
(u32 0xF7B0, u32 object ID, u32 sequence).

| Offset | Type | Field |
|---|---|---|
| 0 | u32 | Type 0x002B |
| 4 | u32 | Title ID |
| 8 | u32 | Display flag |

Retail always sends the AddCharacterTitle notice (0x6A67E0). Any nonzero
display flag also sends the SetDisplayCharacterTitle notice (0x6A6970) for
the same ID. The flag is a full word. The dispatch reads both words without
checking the supplied length. The core requires both words, clears the result
on failure, and ignores trailing bytes.

The retail title table's add listener (0x49AC00) inserts the ID before the
current first entry (0x49A870) only if the ID is absent. The display listener
(0x49AFC0) stores the ID as the displayed title and also ensures it is present
in the list. Neither listener validates the ID before updating the table.

The [CharacterTitleTable](first-light-messages.md#charactertitletable-0x0029)
supplies the baseline for shadow comparison. A delta on its own cannot
establish the full earned list or the login table's version.
