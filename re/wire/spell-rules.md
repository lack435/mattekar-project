# Spell tables and client cast rules

Addresses are VAs in the 2015 retail client. Gameplay changes come back over
the [magic and combat messages](magic-combat-events.md). The cast decision
described here is the normal spellbook and quickslot path.

## Portal DAT records

The [DAT container](physics-dat.md#container) supplies little-endian records.
The spell table is `0x0E00000E` (`CSpellTable::UnPack`, `0x5984C0`).
The component table is `0x0E00000F` (`PackableHashTable<SpellComponentBase>::UnPack`,
`0x5BD6B0`). Each starts with the u32 record ID and a u32 hash header.
The low 16 bits of the header count entries. The high 16 bits size the retail
hash table. Each entry starts with a u32 key.

`CSpellBase::UnPack` (`0x598200`) reads the following fields after the key.
The two strings use legacy packed text (`0x4FD460`), a u16 byte count
(`FFFF` selects a u32 count), counted bytes and four-byte alignment.
Decode each content byte by swapping its nibbles. The decoded text is
Windows-1252, which the core retains as bytes.

| Fields in order | Storage |
|---|---|
| Name, description | Two padded strings |
| School, icon, category, flags, base mana | Four u32s and one i32 |
| Base range, range per skill point, power, economy modifier, formula version, component loss | Two f32s, i32, f32, u32, f32 |
| Meta spell | u32 type and u32 inner spell ID. Types 1 and 12 add f64 duration and two f32 degrade values. Type 7 adds f64 portal lifetime. Other types through 15 have no extra bytes. |
| Formula | Eight u32 slots |
| Caster effect, target effect, fizzle effect | Three u32s |
| Recovery interval, recovery amount, display order, non-component target type, mana per target | f64, f32, i32, u32, i32 |

The spell table ends with the equipment spell sets, which the core reads
past. Their header uses the low 24 bits as count (`0x5990A0`). Each set
has a u32 ID and u32 tier count. Each tier holds a u32 piece count, u32
spell count, and that many u32 spell IDs (`0x5BE290`, `0x5BE200`).

`SpellComponentBase::UnPack` (`0x5BCFA0`) reads a swapped name string,
four u32s (category, icon, type, gesture command), f32 gesture time,
a swapped incantation string, and f32 component difficulty modifier. The
gesture command is the full motion command, including its upper bits.

`SpellComponentTable::SCIDtoWCID` (`0x5BD3C0`) uses the enum-ID map
`0x27000002`. `SchoolOfMagic2WCID` (`0x5BD2C0`) uses `0x27000003`.
After the u32 record ID, each map has four archive hash tables in order:
client IDs, client names, internal IDs, internal names (`0x416890`).
For each table, an initial u8 bucket-prime index is followed by a packed
entry count using the same integer format as the
[physics DAT](physics-dat.md#collision-geometry-and-shapes). The key is u32.
ID values are u32. Name values have a packed byte count followed by bytes
without padding. `EnumIDMap::EnumToDID` (`0x415C10`) tries client IDs
first, then internal IDs, and the callers default to class ID zero.

The core bounds nested reads and refuses wrong record IDs, duplicate spell
or component IDs, and incomplete records. It follows the message decoder
convention of ignoring bytes after all required fields.

## Formula selection

`CSpellBase::InqSpellFormula` (`0x597E20`) subtracts
`(Hash(name) % 0x12107680) + (Hash(description) % 0xBEADCF45)` from each
nonzero formula slot, with u32 wrap. The hashes of valid legacy strings are
below those moduli. The hash (`0x4FE440`) starts at zero and stops at the
first NUL. For each signed byte, multiply by 16 and add the byte. If the
result has a nonzero top nibble, XOR the top nibble shifted right by 24
and keep the low 28 bits.

`ClientMagicSystem::GetAppropriateSpellFormula` (`0x568AF0`) uses the
scarab-only variant when the school's augmentation count is positive or
the player owns the school's magic pack. If the player's object is absent
it uses the customized formula without attempting either lookup. The
augment quality IDs for school 1 through 5 are `0x129`, `0x128`,
`0x127`, `0x126`, `0x148`. These are signed integer qualities.

The scarab-only routine (`0x597FC0`) scans until the first empty slot.
It keeps the component IDs in 1..6, 110..112, and 192..193 in
order. Power levels 1..6 come from components 1..6, and levels 7..10
from 110, 112, 192, and 193 respectively (`0x5BE310`). Take the highest
power level and append component 188 this many times, limited by the
eight-slot capacity:

| Highest power | Copies |
|---|---|
| 1 | 1 |
| 2 | 2 |
| 3, 4, 7 | 3 |
| 5, 6, 8, 9, 10 | 4 |
| 0 | 0 |

The customized formula uses the account ID from `CPlayerSystem+0x1C` and
the same narrow-string hash. The player system singleton is at VA
`0x87119C`, and its player IID is at `+0x1E8`. The account ID is a
`PStringBase<char>`: its reference buffer has the length including the
terminating NUL at `+0x08` and the bytes at `+0x14`. A generated retail login launched
outside the lobby verified the player IID and that the retained string
produces the same seed through the stock hash routine. The bridge publishes
only the seed, with its player IID and inventory login epoch, under the
retail UI layout seqlock. `InqCustomizedSpellFormula`
(`0x597F70`) calls the version selector (`0x5BE120`). Use unsigned
32-bit arithmetic throughout. Let `c[0..7]` be the original slots,
`h = Hash(account)`, and `T(x) = 63 + x % 12` (lowest taper
`0x5BE460`). Other versions leave the slots unchanged.

- Version 1 (`0x5BDC40`): let `n` count all nonzero slots,
  `p = c[0]`, `q = c[n > 5 ? 2 : 1]`, and
  `i = 2 + (n > 5) + (n > 6)`. Let `r = c[i]`, `s = c[i+1]`,
  `t = c[i+2+(n > 7)]` and `k = h % 0x13D573`.
  For `n > 5`, set `p = 1` if `p+q == 0` and write
  `T(r+p+t+2*q+s)` to slot 1. For `n > 6`, set `p = 1` if
  `p+r+s == 0` and write `T((k/(p+r+s)) * (t+2*(r+s)+q+p))`
  to slot 3. For `n > 7`, set `p = 1` if `p+t == 0` and write
  `T((k/(p+t)) * (r+p+q+s+2*t))` to slot 6. A power substitution
  carries forward within this calculation only.
- Version 2 (`0x5BDE10`): slot 3 becomes
  `T(c[7]+3*c[0]+2*c[5]*c[4]+c[2]+c[1])`. Slot 6 becomes
  `T(((h % 0x13D573)/(c[7]*c[1]+2*c[4])) *
  (c[7]+3*c[2]*c[0]+2*c[5]+c[4]))`. The retail routine uses a
  hardware division with no zero-divisor guard. The core rejects that
  malformed input.
- Version 3 (`0x5BDEF0`): define `a,b,d,e,f,g` as
  `(c[i] + h % prime) % 12` for slots `0,1,2,4,5,7` and
  moduli `13D573,4AEFD,96A7F,100A03,EB2EF,121E7D` (all hex).
  Let `sum = a+b+d+e+f`. Slot 3 becomes
  `T((e+1)*g + a*b + d*f + sum)`. Slot 6 becomes
  `T(11*d*f + 5*a*b + ((a*b*d*f+7)*e+1)*g + h%0x65039 + sum)`.

## Before sending

`gmSpellcastingUI::Cast` (`0x4C6C40`) starts with a spell picked from the
player's spell list or favorite slots. With no selected spell it displays a
selection prompt. `ClientMagicSystem::CastSpell` (`0x568DE0`) itself
uses the installed spell table and silently returns for unknown IDs.
Spellbook membership is an input-selection concern. The by-ID action can
send a DAT-known spell the character has yet to learn.

The default is to require components. The player's bool quality `0x44`
can opt out (`0x568930`). The cast checks the chosen formula before
checking the target. It counts all nonzero slots (`0x5BD990`) and checks
that many slots starting at slot 0, including any interior holes. Each
slot maps through the component class table. The component tracker
(`0x5872B0`) checks for a class entry. It treats two references to the
same component as two presence checks, so one owned unit satisfies
both. A missing entry triggers the missing-components notice and stops
the send. The client performs no predicted component removal.

Flag bit 3 directs the cast to the player, irrespective of selection
and of the formula's type. Otherwise `CSpellBase::InqTargetType`
(`0x5981A0`) uses the base formula, before customization. It returns
zero if any of the first five slots is empty (`0x5BD950`). A complete
formula uses slot 4 and advances through consecutive nonzero slots
5..7 (`0x5BD9E0`). The last slot's component is mapped by `0x5BD070`:

| Last component | Target mask |
|---|---|
| 0x31..0x38, 0x3C..0x3E, 0xBE | 0x10 |
| 0x39 | 0x00088B8F |
| 0x3B | 0x10010000 |
| Other | 0 |

A zero mask sends the untargeted action even with a selection.
A nonzero mask with no selection gives the type `0x1A` screen notice
`You must select a suitable target before casting this spell` and sends
no cast.
With a selection, `ObjectCompatibleWithSpellTargetType` (`0x567FD0`)
checks in order:

1. If the mask has none of bits `0x8107`, selecting the player gives the
   cannot-target-self notice.
2. If the selected object no longer resolves, refuse silently.
3. A stack size above one gives the cannot-target-stack notice.
4. The target must match the type mask or the mask must intersect
   `0x8107`. The target must also pass the client weenie's virtual
   `IsPlayer` predicate (slot `0x10`, descriptor bit `0x08`) or have bit
   `0x10` in the public descriptor flags, and have no pet owner. Failure gives the
   incompatible-target notice with the target name.
5. If the local player object no longer resolves, refuse silently.

Selection-based casts that pass the local checks show the type `0x1A`
screen notice `Casting <spell name>`, including when the server later
refuses for range or busy. A stock Acid Arc VII cast at the protected
Tufa target was followed immediately by a second request, which produced
`You're too busy!` in the same screen channel. The
self and untargeted branches send without that notice. In all sending
branches, `FreeHandsAndCastSpell` (`0x567C90`) frees hands, sends
`0x48` for target zero or `0x4A` otherwise, then increments UI busy.
The server answers with UseDone (`0x01C7`, `0x1656A0`), which decrements
busy. This counter drives UI feedback and does not gate the send.

## Appraisal and server results

Spell examination (`0x4B6E30`) passes the signed base mana and signed
mana-per-target fields directly to the display routine (`0x4B6A60`).
The display shows zero for a nonpositive base and includes the additional
per-target amount only if positive. The display does not query Mana
Conversion. Range appraisal (`0x4AD7D0`) uses
`min(75, baseRange + rangePerSkill * currentSchoolSkill)` in meters.
Schools 1..5 use skill IDs 34, 33, 32, 31, 43 (`0x597950`). An
unrecognized school uses the greatest of those five current skills.
Missing skill values start at zero.

Cast requests carry no range, mana, conversion, component losses, or
motion. The retail send path has no gate on current mana, range, or
stance. The core leaves the effective mana debit (including conversion),
range validation, component consumption, and fizzle or resist outcomes
to the server and its updates. A spell's DAT component gestures are
available for inspection. The actual windup is the server's motion
stream, read using [motion-messages.md](motion-messages.md), in the same
way as other server actions. The cast request itself starts no local
casting gesture.
