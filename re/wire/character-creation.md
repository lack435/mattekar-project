# Character creation

The native lobby reads the installed portal DAT. The tables supply the options
shown to the player. The verifier describes what retail accepts before sending
a result. The server still owns name availability, character slots and the
character it creates.

## Native lobby lifecycle

The native roster offers Create while the server's allowed character
count exceeds its active roster count. A soft-deleted character remains
in the deleted roster; it does not invent an active slot. The server's
existing -1 sentinel uses the native roster's 20-slot fallback; other
negative or unavailable capacities do not authorize creation. Delete is
a separate capability.

Opening the creator reads the installed CharGen, skill and clothing
tables. Appearance, attributes, skills and starting-area edits remain a
local draft using the existing first-party creator. A heritage, gender
or profession change refits dependent choices to that heritage's tables.
Cancel discards an unsent draft and returns to the same native roster.
No retail process or retail operation mailbox is involved.
The preview composes the gender's base appearance, face and hair choices,
then the selected headgear, trousers, shirt and footwear, in that order,
from the installed clothing records; a later garment covers an earlier
one. Clothing palette-template ranges use their authored offsets, and
the shade samples the selected palette set with the same
endpoint rule as face and hair.

`ClothingTable::BuildObjDesc` (`0x5A89B0`) first looks for a body entry for
the preview setup (including the client's setup aliases). If no body is
found, it returns success without changing parts, textures or palettes;
it does not apply the selected palette template alone. This matters for
nonhuman creation previews: a starter clothing style can be selectable
without having a body for that setup. Native creation preserves the
existing appearance for an unmatched body rather than rejecting the
entire preview. Matched bodies still require a valid selected palette
template and its palette sets. Malformed clothing records still fail.
This does not change barber face-choice validation.

The shared creator Appearance camera uses a height above the setup origin,
not the skeletal mesh's accumulated animation bounds. Retail's
`gmCGAppearancePage::ZoomIn` (`0x47D2B0`) places it at 1.65 m for ordinary
heritages and Gear Knight, 1.85 m for Olthoi, and 2.75 m for Olthoi Acid.
The UI retains its existing preview distances and pan/zoom controls. Mesh
bounds can grow to cover every animation pose for culling; that growth
must not move the face anchor above the figure currently shown. Body
framing and the Original View barber's room camera retain their own rules.

Create validates the settled draft, fits its profession and sends
CharacterCreate on queue 4 through the authenticated native session.
Only one creation request may be outstanding. Its server response owns
the accepted identity and name. A refusal leaves the creator open for
retry; it does not add a roster entry. A success adds the returned
identity to the native roster and selects it, ready for the ordinary
Enter path. A disconnect or an unanswered submission is indeterminate
and is never automatically resubmitted. Reconnecting obtains the
persisted roster from the server.

The account field in character requests comes from the current connection's
F658 roster, not the spelling entered at login. A test ACE login with a capital
first letter returned a lowercase account identity. Stock used that returned
identity in F656 and received success. Native previously retained the typed
spelling: the server sent no F643 for the owner's mismatched request, although
the roster login succeeded. Publishing either an immediate or deferred roster
now refreshes the account bytes used by creation and world entry. This also
keeps a new server connection independent of the preceding connection.

### Creation refusal text and diagnostics

The installed 2015 player handler at `0x55F620` and creator notice handler
at `0x4E9CC0` select these language-DAT messages. The player handler normalizes
wire results 5 and 6 to notice 5; neither is a named creator case.

| F643 result | Creator localization token (string-table enum `0x10000002`) |
|---|---|
| 1 | Success identity, no refusal |
| 3 | `ID_Character_Err_NameReserved` |
| 4 | `ID_Character_Err_NameBanned` |
| 7 | `ID_Character_Err_NameAdminDenied` |
| 0, 2, 5, 6, other | `ID_Character_Err_NameDBDown` |

The creator dispatch table is at `0x4E9DE0`; its string-token references are
`0x7C30BC`, `0x7C30A0`, `0x7C307C` and `0x7C3060`, respectively. These were
checked against the installed executable and the live creator. Native resolves
the table through the portal DAT's master enum map, then reads the player's
`client_local_English.dat` through the existing UI-string decoder. No retail
message payload is stored in the repository. Missing data uses an authored
refusal; an unknown/service result retains its numeric code in that fallback.

On the test ACE service a duplicate name and the name `Admin` both returned
result 3 immediately, including a repeated response. A one-byte and a 32-byte
name succeeded; a 33-byte name was rejected before sending. Native also
confirmed creation after entering the world and returning to the roster,
including a fully spent Aluvian female Bow Hunter starting in Holtburg.
The later captured unconfirmed attempt instead had the account-spelling mismatch
described above.

`LogAcNativeCreation` records one request line with the request ID, outgoing
opcode, queue, byte count, name and build choices, then response/result lines
with phase and mutation state. F643 is shared with restoration, so response
lines identify the opcode and carry both creation and restoration request IDs.
Local rejection, encode/send failure and the
30-second response deadline are distinguished. Malformed responses record
their size. Account bytes, passwords, authentication packets and raw message
payloads are never logged. There is no per-frame or periodic creation log.

## Portal records

CharGen (0x0E000002) starts with its object ID twice, a list of starting areas
and an archive hash keyed by u32 heritage ID. The outer serializer is
`ACCharGenData::Serialize` (VA `0x5C46B0`). The nested field layouts agree
with the installed record and the datpipe reader. All words are little-endian.
Unless otherwise specified, lists have a packed count and no implicit
alignment. Archive text is a packed byte count and that many Windows-1252
bytes, with no terminator or padding. See [physics-dat.md](physics-dat.md)
for the packed integer. An archive hash has a u8 bucket-prime index (0..22),
a packed count, then its key/value pairs in file order.

| Entry | Fields in order |
|---|---|
| Start area | archive name, list of positions (u32 cell, f32 xyz, f32 quaternion wxyz, `Position::Serialize` VA `0x5AA7A0`) |
| Heritage | archive name, icon ID, setup ID, environment setup ID, attribute budget, skill budget, primary and secondary starting-area index lists, heritage skill list, template list, archive hash of genders keyed by u32 gender ID |
| Heritage skill | u32 skill ID, i32 trained cost, i32 specialized cost (`Skill_CG::Serialize`, VA `0x5BEA90`) |
| Template | archive name, icon ID, title word, six attributes (strength, endurance, coordination, quickness, focus, self), list of trained skill IDs, list of specialized skill IDs |
| Gender | archive name, scale, setup ID, sound table, icon, base palette, skin palette set, physics, motion and combat table IDs, base ObjDesc, hair palette-set IDs, hair styles, eye palette IDs, eye strips, nose strips, mouth strips, headgear, shirts, trousers, footwear and clothing colors |
| Hair style | icon ID, u8 bald flag, alternate setup ID, ObjDesc (`HairStyle_CG::Serialize`, VA `0x5BEB50`) |
| Eye strip | normal and bald icon IDs, normal and bald ObjDesc (`EyesStrip_CG::Serialize`, VA `0x5BEC00`) |
| Nose or mouth strip | icon ID, ObjDesc (`FaceStrip_CG::Serialize`, VA `0x5BECA0`) |
| Clothing style | archive name, clothing table ID, starting item ID |

Unmarked scalars are u32. Town indices in the heritage lists are i32.
`SB_AsPackObj` (VA `0x5BE510`) aligns before the [ObjDesc](create-object.md)
(VA `0x5ACDA0`), then the cursor is again four-byte aligned. Tag 0x11
precedes three u8 counts (sub-palettes, texture changes, part changes). When
the sub-palette count is nonzero, read a base palette and then each sub-palette
as palette, u8 offset and u8 size, both in units of eight entries (size zero
means 256 units). A texture change is u8 part index and old/new surface IDs.
A part change is u8 part index and GfxObj ID. In these ID fields the type is
implied (0x04 palette, 0x05 surface, 0x01 GfxObj). The encoded offset is a
u16 unless bit 15 is set, in which case the first word's low 14 bits are
the high bits and another u16 is the low half (VA `0x6854F0`).

The SkillTable (0x0E000004), used by the verifier and the cost queries
(VAs `0x5C89D0`, `0x5C36B0`, `0x5C37B0`), starts with its ID and a packable
hash whose u32 header has the count in the low 16 bits. Each entry is a u32
skill ID, packed description and name (game-message string encoding below),
u32 icon, i32 trained and specialized costs, u32 category, CharGen use and
min level, six u32 formula words and three f64 values. Skill IDs can be sparse.

Clothing records (0x10 prefix) start with the ID and two packable hashes. The
first is keyed by setup. Each value is a u32 count of parts, each with u32
part, model, and u32 count of old/new surface pairs (each pair two u32s).
The second hash is keyed by palette-template ID. Each value is a u32 icon,
u32 sub-palette count, and entries with u32 range count, that many (u32
offset, u32 length) pairs, and a u32 palette-set ID. The verifier needs the
palette-template keys. CharGen clothing colors in a selection are template
keys, even though appearance and style choices are zero-based indices.

## Choices and credits

- Look up the heritage and its gender. The result verifier bounds the
  heritage ID to 1 through the heritage hash entry count and accepts gender
  IDs 1 and 2. Heritage 4 is gated by the caller's feature flag, as is the
  starting area named `Sanamar`. Choose a global starting area index. The
  heritage's primary and secondary lists supply choices for the UI. Retail
  randomizes from the primary list (`CharGenState::RandomizeStartArea`, VA
  `0x5C69C0`). The verifier accepts any in-range global index subject to
  the feature flag.
- Each of the six attributes is in [10, 100]. Their sum may be below the
  heritage budget. Template selection is -1 or an index within the
  heritage's templates. The verifier checks the index independently of
  the attributes and skills.
- Eyes, nose, mouth, hair color, eye color and hair style require an
  in-range selection. Headgear style -1 is allowed and skips its palette
  check. The other three styles are required. Selected clothing must
  reference a table with the chosen palette-template key. The six shades
  each fail only when below zero or above one. This includes the unused
  headgear shade. The retail x87 comparisons accept NaN.
- Skill advancement words are 0 undefined, 1 untrained, 2 trained,
  3 specialized. The verifier counts nonzero words and requires that
  count to equal the SkillTable entry count. It does not compare the
  positions of the nonzero words with the table keys. It sums the full
  trained or specialized price for each such skill, using the first
  matching heritage override, then the global skill table, then -1
  for a missing cost. The sum uses u32 modulo arithmetic and must not
  exceed the heritage's credit budget. Undefined and untrained cost
  zero. Leftover credits are allowed.
- An initial skill vector places entries at their IDs and uses zero for
  holes. Retail's reset (VA `0x5C5390`) sets a skill with nonnegative
  costs to untrained if its trained price is positive, trained if just
  its specialized price is positive, or specialized if both are zero.
  It leaves a skill with negative costs alone. Skill changes refund
  the current price and charge the new full price, refusing the change
  if the signed remaining credits would be negative (VA `0x5C4C00`).
- Applying a profession (VA `0x5C6060`) assigns its six base attributes,
  resets skills to defaults and tries each trained skill in order,
  then each specialized skill in order, leaving unaffordable choices
  alone. Retail substitutes template 0 for heritages 12 and 13 when
  applying an actual template. The core uses -1 to initialize a custom
  choice without applying a profession. It starts with the
  heritage's default skills and six equal attributes up to 50 each. If
  the heritage's budget is below 300, the equal share is rounded down.
- The creator may show a newly selected profession before its dependent
  attributes and skills have been refitted. Once the applied echo rebases
  the optimistic draft, notify the screen again: publication before that
  rebase still presents the previous dependent values. Native applies a
  proposal synchronously but acknowledges its draft on the following tick;
  that acknowledgement must refresh the screen just like the retail path.
  Submission uses the native creator's fitted choice, independently of
  this presentation refresh.
- The verifier checks a 1..32 byte name by formatting a copy and
  comparing it with the submitted name. The core takes a string of
  these bytes and rejects embedded terminators. The caller may format
  UI input before validation (`CharGenState::SetName`, VA `0x5C4CF0`).
- The final retail checks reject envoy without admin. For admin they
  require the class ID obtained by mapping one of the weenie enums
  0x10000004, 0x10000092 or 0x10000093 through `WClassIDToDataID` (VA
  `0x4BDEC0`). The verifier receives the mapped allowlist from its
  caller when administrative creation is enabled. Ordinary creation
  does not check the class ID. Slot is a wire value, with -1 used
  for an unset slot, and is not checked by the local verifier.

### English name formatting

`ACCharGenData::FormatName` (VA `0x5BE6A0`) trims trailing ASCII spaces,
then keeps ASCII letters and eligible spaces, apostrophes and hyphens.
Evaluate separators against their neighbors in the original input:

| Separator | Keep when |
|---|---|
| Space | Previous byte is present and is not a space, and a following byte is present |
| Apostrophe | Previous byte is present and is not an apostrophe, and either neighbor is a letter |
| Hyphen | Previous byte is a letter and the next is a letter or hyphen |

Bytes 0x80 and higher count as neighbors for the separator rules and are
themselves removed. The resulting first byte normally becomes uppercase
and subsequent letters lowercase. A letter just after a separator keeps
its input case. At the beginning and after every separator, the letter
after a case-insensitive De, Di, Du, Fitz, La, Le, Mac, Mc, Van or Von also
keeps its case. A run made entirely of uppercase I, V, X remains uppercase
at any word boundary. The executable scans at least 32 bytes of its name
buffer. The core formats just the supplied bytes.

### Profession for a finished custom build

`CharGenState::FitTemplateToCharacter` (VA `0x5C7110`) classifies the
current build without changing attributes or skills. With heritage and
gender selected, it scores each template from index 1 in DAT order:

| Component | Score | Fallback |
|---|---|---|
| Attributes | (sum of per-attribute minima / sum of template attributes)^2.5 / 3 | 0.25 if the template sum is nonpositive |
| Trained skills | (count trained or specialized / template trained skill count)^3 / 3 | 0.30 for an empty list |
| Specialized skills | (weight / (2 * template specialized skill count))^3.5 / 3 | 0.45 for an empty list |

Each minimum uses the build's attribute and the template's corresponding
attribute. A specialized skill contributes two to the weight, a trained
skill contributes one, and missing or lower skills contribute zero. Skills
absent from the build also count zero in the trained component.

Add the three scores. A candidate must strictly improve the best score, so
equal scores keep the earlier index. A best score below 0.75 yields index
0, including when there are no candidates. The retail profession page
updates the fit while editing (VA `0x482810`). Finish (VA `0x4E9E00`) gets
the result from `CharGenState::GetCharGenResult` (VA `0x5C5010`), which
copies the chosen index alongside the actual build. First light fits its
custom build after skill edits, before validation and encoding.

The fleet ACE service accepted a live retail Sho male Custom build with
six attributes of 50, default skills and template 0. The unfitted core
encoding of the same choices differed only in the template and checksum
words. The fitted core encoding matched all 424 bytes. In a same-account
native control, ACE sent no CharacterCreateResponse for -1 and accepted
0 with the same custom attributes and skills.

## 0xF656 CharacterCreate

`Proto_UI::SendCharGenResult` (VA `0x547630`) sends this on queue 4 in both
of its branches. `ACCharGenResult::CG_Pack` (VA `0x5C81E0`) writes the
result, with size calculated by `GetPackSize` (VA `0x5C84C0`). The response
is [0xF643](login-messages.md#fixed-character-and-enter-world-messages).

| Order | Type | Fields |
|---:|---|---|
| 1 | u32 | Opcode 0xF656 |
| 2 | packed text | Account name |
| 3 | u32 | Result version 1 |
| 4 | 8 x u32 | Heritage, gender, eyes, nose, mouth, hair color, eye color, hair style |
| 5 | 4 pairs of i32, u32 | Headgear, shirt, trousers, footwear, in each case style then palette-template ID |
| 6 | 6 x f64 | Skin, hair, headgear, shirt, trousers, footwear shades, with no extra alignment |
| 7 | 8 x i32, u32 | Template, strength, endurance, coordination, quickness, focus, self, slot, then class ID |
| 8 | u32, then that many u32s | Skill count, then skill advancement classes by index from zero |
| 9 | packed text | Character name |
| 10 | 4 x u32 | Starting area, admin, envoy, checksum |

Packed text starts with a u16 byte count (0xFFFF selects a u32 count after
it), counts no terminator and aligns to four bytes
(`PStringBase<char>::Pack`, VA `0x4FD290`). In the result, add 172 fixed
bytes, four bytes per skill, and the size of the packed name. The checksum
is the sum modulo 2^32 of the eight appearance words, four clothing styles,
template and six attributes. No other words participate.
