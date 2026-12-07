# Public Decal allegiance reads

The host projects the current character's accepted `AllegianceUpdate` (`F7B0/20`)
into `ICharacterStats`. The existing shadow decoder validates the complete
[profile](social-events.md#allegiance-profile). Queried info responses, another
recipient's update and malformed messages do not replace this projection.

Before a character description, the getters return `E_FAIL` without writing an
output value. With a described character but no corresponding record,
`MyAllegiance`, `Patron` and `Monarch` return `S_FALSE` and null. Successful
lookups return `S_OK` with a referenced `IAllegianceInfo` snapshot. The root
character has neither a Patron nor a Monarch result. The local record is still
available through MyAllegiance.

VassalCount counts direct children; Vassal indexes those children in profile
order. Negative and out-of-range indices return `E_FAIL`. Followers is the
profile's total-vassals word. MonarchFollowers is its total-members word,
including the monarch, not that count minus one. The two-member stock control
returned zero direct vassals, zero Followers and two MonarchFollowers.

The value object copies its record. Its fields remain valid across a replacement
profile, character entry/reset, and release of the filter. A fresh lookup observes
the new profile. No getter changes the hierarchy or sends an allegiance action.

## Record fields

| IAllegianceInfo getter | Source |
|---|---|
| Name, GUID, TreeParent | record name, character IID, parent IID |
| Loyalty, Leadership | the two unsigned 16-bit skill values |
| Gender, Race | unsigned demographic bytes |
| Rank | low byte of the rank word |
| Type | cached XP, named `pendingXP` in the installed Decal schema |
| XP | low 32 bits of the schema's `exp` value: modern tithed XP |
| XP_64 | the schema's `exp` QWORD: modern tithed XP followed by flags |
| Unknown | the schema's legacy double field, described below |

These legacy names must not be reinterpreted as a node kind or a corrected
experience total. Installed DecalFilters.dll reads Type from its copied
`pendingXP`, XP from the low word of `exp`, and XP_64 from both words. The current
messages.xml treats `exp` as QWORD although the modern wire has adjacent tithed-XP
and flags DWORDs. The positive control returned XP zero while XP_64 contained
29 in its high word for self and 13 for the online patron/monarch, matching their
wire flags. The getter RVAs in that installed build are `0x6EEA0`, `0x6EE80` and
`0x6EE60` respectively.

Unknown (`0x6EDA0`) copies the schema's double unchanged. For modern nodes with
integer-time flag 0x04, that field contains the raw bits of online-time followed
by allegiance-age DWORDs; it is not a numeric conversion of seconds. For the
older time encoding the decoded legacy double is returned directly. Rank follows
the schema's BYTE read rather than widening its skipped high byte.

The live positive profile used the modern level/time layout and empty officer
and title tables. The old schema's behavior on other historical layouts and
variable header extensions was not measured by this control. The native codec
continues to validate those layouts using the actual wire format; this projection
does not copy unchecked reads or expose pointers into a packet buffer.
