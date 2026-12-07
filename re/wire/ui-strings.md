# UI string tables

How the 2015 client turns a `StringInfo` (a row id and a table enum) into the text a UI
label shows. The core implements this note in `AcUiStrings.h`; `AcUiPanel` draws a text
element's own `StringInfo` text (property `0x17`) through it, as
[ui-panels.md](ui-panels.md) describes.

## Ids

String and variable ids are a hash of an ASCII token (`compute_str_hash`, VA `0x4016B0`). Start
with `h = 0`. For each byte `c`, sign-extended, `h = (h << 4) + c`; when any of the top four
bits is set, `h = (((h & 0xF0000000) >> 24) ^ h) & 0x0FFFFFFF`. A final `0xFFFFFFFF` becomes
`0xFFFFFFFE`. For example `CUR` is `0x48A2`, `MAX` is `0x5168` and
`ID_Vitals_VitalBarLabel` is `0x059385AC`.

## Finding the table

A `StringInfo` stored in a layout already names its table by data id (`0x23000001` for the
inventory's labels); only one built in code names it by enum. A reference whose high byte is
`0x23` is therefore used as is, and any other is mapped as below.

`StringInfo::SetStringIDandTableEnum` (VA `0x42C9C0`) maps the table enum to a data id through
the enum-to-id maps (`DBCache::GetDIDFromEnum`, VA `0x413BF0`). The master map `0x25000000`
gives the map for category 4 (string tables), `0x25000004` in the installed DATs. That map's
enum `0x10000001` ("UI") is string table `0x23000001` in `client_local_English.dat`.

An enum-to-id map record is the u32 object id, then two halves. Each half is an archive hash
table of u32 enum to u32 id, then an archive hash table of u32 enum to archive string name.
The client half comes first, and it is the one the client reads.

## The string table record

`StringTable::Serialize` (VA `0x430B60`): the u32 object id, a u32 version, then an archive
hash table of rows keyed by row id. Each row (`StringTableString::Serialize`, VA `0x430620`)
holds:

| Field | Encoding |
|---|---|
| Redirect table | u32; nonzero sends the lookup to that table with the same row id |
| Pieces | u32 count, then that many archive wide strings |
| Variables | u32 count, then that many u32 variable ids |
| Names present | u8, 0 or 1 |
| Names | when present: u32 count, then that many archive wide strings |

`StringTable::GetString` (VA `0x430270`) finds a row by its id directly, with no hashing at run
time.

## Rendering

The plain composition is `piece[0] value[0] piece[1] value[1] ...` up to the last piece, where
`value[i]` is the caller's value for the row's `i`-th variable and a missing value adds
nothing. In the installed augmentation rows, a choice in the piece after a
count has the form `{singular[1]|plural}`. The preceding count selects the
first form when it is one and the other form otherwise. Both alternatives
come from the table. After the choice is resolved, `GetString(false)`
(VA `0x42E980`) cuts the text at the first `[` not escaped by
a backslash (`StripMetaLetters`, VA `0x67CAF0`) and decodes the backslash escapes
(`UnescapeString`). A backslash followed by `n` gives a line break, as used by the Character Information text and
the two-line Character Level label. Integer variables are formatted with digit grouping from the language's
settings (`NumToString`, VA `0x42F4A0`), so English values below 1000 are plain digits.

Other meta-language expressions, text tags inside `<...>`, redirects to
another table, and non-English digit grouping are outside the current parser.

## Verification

Fixture tests cover the hash, the record layouts and the rendering. On the installed DATs the
master map leads to `0x25000004`, then to `0x23000001`, and its row `0x059385AC` renders the
Vitals label `120/150` for current 120 and maximum 150.
