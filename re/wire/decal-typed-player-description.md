# Typed Decal PlayerDescription messages

## Public layout

The installed public Decal `messages.xml` describes `F7B0/0013` as the
`character`, `sequence` and `event` envelope, followed by `properties`,
`vectors`, `options`, `inventoryCount`, `inventory`, `equippedCount` and
`equipped`. The opcode is exposed by IMessage.Type rather than field zero.
This is a schema-derived contract. Caller-scoped stock login validation is
pending; no VTank dependency or automatic-cast fix is claimed yet.

`properties` follows CharacterPropertyData: flags and unknown1, then flagged
dword, qword, boolean, double, string, resource, link and position tables in
that order. Count and bucket words remain separate named fields. Each table
entry is named by its zero-based index and contains key and value. Position0
contains landcell, x/y/z and wQuat/xQuat/yQuat/zQuat.

`vectors` follows CharacterVectorData: flags and unknown2, optional attributes,
skills, spellbook and enchantments. AttributeData contains raised/innate/xp;
VitalData contains raised/unknown/xp/current. Skills preserve the two WORDs
raised/unknown1, then state/xp/bonus/diff and double unknown2. Enchantment fields
follow the public 64-byte record, including unknown3. Spellbook charge is a
float. Unrepresented vector flag families are unsupported rather than skipped.

`options` follows CharacterOptionData: flags/options, optional shortcuts, all
eight favorite tabs, and flagged component counts, unk20mask3, optionFlags,
optionStrings and the serialized UI archive (flag 0x200). The archive contains
typed optionProperties, windows and properties. The observed fixture uses the
0x1000008c window list, 0x1000008b window records, and 0x1000008a/89/88 property
records. BYTE fields preserve their unsigned width. Other schema-defined
numeric archive records are decoded at their published widths; title strings
and unknown archive types remain unsupported. The legacy timestamp payload
(flag 0x80) also keeps the message raw-only. Selector-only flags such as 0x400
have no additional fields in the public schema.

Inventory records contain item/type. Equipped records contain item/slot/unknown3.
All offsets and raw slices refer to the complete owned inbound message. The
appraisal tree's public member/iterator semantics and ownership apply here too.

## Native boundary

The typed parser only reads its own raw byte copy. It does not mutate world or
character state, replay login events, or change callback order. Counts are
bounded by the remaining payload. Unknown variants, truncation and unsupported
layout flags keep the complete raw message readable and typed access explicit.

Generated host fixtures cover nested properties, attributes/skills/spells,
options, inventory/equipment, and malformed payload fallback. Stock validation
must compare names, values, VARIANT types, offsets and iteration before landing.

## Caller-scoped login observation

A hidden stock capture, with the observer excluded from caller attribution,
confirmed VTank requests inventory Struct and entries 0 through 66 on the
initial PlayerDescription. It also requests properties and vectors, including
skills and spellbook. Open generic Value methods were not instrumented; this
does not claim every scalar read or prove automatic-cast causation.

The 2724-byte public payload consumes exactly to the end under messages.xml.
Properties spans offsets 16..308, vectors 308..1904 and options 1904..2168.
InventoryCount is 67 at 2168, inventory spans 2172..2708, and one equipped
record spans 2712..2724. Its options flags are 0x660, so rejecting the archive
would also hide the subsequent inventory fields. Private raw data and scoped
calls are on the LAN NAS under AC\Reports\6617\20261204-scoped-login-stock.
