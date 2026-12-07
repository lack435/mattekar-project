# UI layout DAT records

The 2015 client's UI descriptors use the DAT archive encoding. The local
English archive contains layouts (`0x21xxxxxx`) and string tables
(`0x23xxxxxx`). The portal archive contains the master property table
(`0x39000001`), which is needed to read a layout, and global bitmap fonts
(`0x40xxxxxx`). Image references resolve separately from the layout record.

The layout header is anchored by `LayoutDesc::Serialize` (VA `0x69B370`).
The nested element, state, and media field order, the master property table's
top-level structure, and the Struct property encoding are inferred from the
installed DATs. These structures agree with the existing
[datpipe layout reader](../../datpipe/Dat/TableObjects.Layout.cs).
The note describes the serialized records. Widget behavior and the selection
of layout variants require additional evidence.

## Archive encoding

Fixed-width scalars are little-endian. Layout fields and nested archive
strings are packed without implicit padding. The archive count reader
(`SB_As32Bit_Compressed::Serialize`, VA `0x65BD90`) uses these forms:

| First byte | Remaining bytes | Count |
|---|---|---|
| `00..7F` | None | First byte |
| `80..BF` | One byte | Low seven bits of first byte, then next byte, most significant first |
| `C0..FF` | One byte and a little-endian u16 | Low six bits of first byte, then next byte, then u16, most significant part first |

An archive hash table starts with a u8 bucket-prime index (`0..22`) and a
compressed entry count. The entries follow as u32 key and payload pairs. The
key and an ID field inside the payload occupy separate words. An archive
string has a compressed byte count followed by Windows-1252 bytes. A wide
archive string has a compressed UTF-16 code-unit count and UTF-16LE data.
Neither string form has a terminator.

## Layout, element, and state descriptors

| Record | Fields in order |
|---|---|
| Layout | u32 layout ID, u32 reference display width, u32 reference display height, hash table of root elements |
| State | u32 state ID, u8 pass-to-children flag, u32 incorporation flags, property table, compressed media count, media entries |
| Element | Embedded State, u32 read order, u32 element ID, u32 type, u32 base element key, u32 base layout ID, u32 default state, optional placement words, four u32 edge modes (left, top, right, bottom), hash table of states, hash table of child elements |

The optional placement words are u32, each present only when its bit in the
embedded State's incorporation flags is set. Their order is X (`0x02`), Y
(`0x04`), width (`0x08`), height (`0x10`), and Z level (`0x20`). Preserve the
distinction between a missing word and an explicit zero when resolving an
element derived from another descriptor.

`LayoutDesc::InqFullDesc` (VA `0x69B400`) uses a nonzero element type as a
complete descriptor. Type zero selects the base layout and element key,
resolves that pair recursively, and incorporates the partial descriptor on
top. It tracks visited layout/key pairs and fails on an unresolved base or
repeated pair.

The class table maps type words to widget factories. Examples from retail
registration routines and the browser's type getter follow.

| Type | Element | Retail VA |
|---:|---|---|
| `0x01` | Button | `0x4722E0` |
| `0x03` | Field | `0x472880` |
| `0x05` | List box | `0x46E540` |
| `0x06` | Menu | `0x46CFA0` |
| `0x07` | Meter | `0x46FB60` |
| `0x0B` | Scrollbar | `0x4708D0` |
| `0x0C` | Text | `0x468D20` |
| `0x0D` | Viewport | `0x46BEC0` |
| `0x0E` | Browser | `0x5274A0` |
| `0x11` | Group box | `0x46B060` |

## Properties and media

`PropertyCollection::Serialize` (VA `0x682420`) reads a hash table of
properties. Each table key is followed by a u32 property name and a value.
`BaseProperty::Serialize` (VA `0x42A330`) looks up the property name in the
master table to find its value type. The layout stores neither a type tag
nor a byte length for that value. The master table starts with its object ID
and an embedded enum mapper, followed by a hash table of property descriptions.
The mapper has an object ID, base mapper ID, and an archive name table. A
property description starts with its u32 name and type and carries any typed
defaults and bounds. See the datpipe layout reader for the remaining schema
metadata.

| Property type code | Value encoding observed in layouts and defaults |
|---|---|
| `1` (Bool), `21` (TriState) | u8 |
| `2` (Integer), `6` (Color), `9` (Enum), `10` (DataFile) | u32 |
| `4` (Float) | f32 |
| `5` (Vector) | Three f32 values |
| `7` (String) | Archive string |
| `8` (StringInfo) | String reference or literal, described below |
| `16` (Bitfield64) | Two u32 words, low then high |
| `17` (Array) | u32 count followed by that many u32 property name and typed value pairs |
| `18` (Struct) | Property hash table |

`StringInfo::Serialize` (VA `0x42E0D0`) writes a u8 override kind. Kind 1 has
a wide archive string. Other kinds carry a u32 string ID followed by a u32
table ID. A u8 token-present flag follows. When set, it introduces three
archive strings for token, English text, and comment. The last field is an
archive hash table of variables, empty in datpipe's supported layout data.

Each media entry begins with two u32 type codes. The allocator's type code
comes first and agrees with the descriptor's own type code. The payload is
determined by that kind. There is no per-entry length for skipping an unknown
kind.

| Kind | Payload in order |
|---:|---|
| 1, movie | Archive filename string, u8 stretch flag |
| 2, alpha | u32 file ID |
| 3, animation | f32 duration, u32 draw mode, u32 frame count, u32 file ID per frame |
| 4, cursor | u32 file ID, u32 X hotspot, u32 Y hotspot |
| 5, image | u32 file ID, u32 draw mode |
| 6, jump | u32 item index, f32 probability |
| 7, message | u32 message ID, f32 probability |
| 8, pause | f32 minimum duration, f32 maximum duration |
| 9, sound | u32 file ID, u32 sound type |
| 10, state | u32 state ID, f32 probability |
| 11, fade | f32 start alpha, f32 end alpha, f32 duration |

## Images and bitmap fonts

An image media entry can reference a `0x06xxxxxx` RenderSurface. Its stored
header (`RenderSurface::Serialize`, VA `0x444640`) is u32 ID, u32 category,
i32 width, i32 height, u32 pixel format, and i32 payload byte count. P8 and
INDEX16 carry a palette ID after the payload rounded up to a four-byte
boundary. The existing [datpipe image reader](../../datpipe/Dat/ImageObjects.cs)
handles these surface records and the `0x04xxxxxx` palette family. datpipe
checks the high-resolution archive first when the same image ID is available
there. That is the reader's lookup policy. Retail preference-specific image
selection and media draw modes are outside this note.

The global font records present in the portal DAT are uncategorized.
`Font::Serialize` (VA `0x4437B0`) records these fields:

| Offset | Type | Field |
|---:|---|---|
| 0 | u32 | Font ID |
| 4 | u32 | Maximum character height |
| 8 | u32 | Maximum character width |
| 12 | u32 | Character count N |
| 16 | 11 bytes x N | Character descriptors |
| 16 + 11N | u32 | Horizontal border pixels |
| 20 + 11N | u32 | Vertical border pixels |
| 24 + 11N | i32 | Baseline offset |
| 28 + 11N | u32 | Foreground surface ID |
| 32 + 11N | u32 | Background surface ID |

Each character descriptor has a u16 Unicode code unit, u16 atlas X and Y,
u8 width and height, and three i8 bearings (horizontal before, horizontal
after, vertical before). The first word after the array can be unaligned.
`Font::GetSubObjects` (VA `0x443740`) resolves the foreground and background
as separate RenderSurfaces. A zero surface ID denotes an absent surface in
the portal sample. Its nonzero font surface references all resolve to A8
images (format 28). `FontLocal::GetGlobalOrLocalFont` (VA `0x44B680`) accepts
both global and local font database types. The installed English sample used
for this note supplied only the global records.

## Local checks

`dotnet run -c Release --project datpipe/datpipe.csproj -- --dat dat list-layouts`
checks that the existing reader consumes each English layout and its master
property table to the end of the record. The font record length is `36 + 11N`
bytes in the portal sample. For a structural font check, compare the embedded
ID to its directory entry and resolve each nonzero surface ID separately.
