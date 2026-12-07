# Player qualities

[PlayerDescription](player-description.md#qualities) supplies the initial
qualities. The [magic events](magic-combat-events.md#spellbook-and-enchantment-events)
update or remove enchantments. The addresses below identify routines in the
2015 retail client.

## Enchantment registry

The registry snapshot unpacker (`0x594E60`) replaces each of the three lists
and the vitae slot, clearing absent blocks. List unpack (`0x4B8910`) appends
at the tail, preserving wire order. Every received record stores its start
and last-degraded times as the corresponding wire offsets plus the receiving
client clock (`0x5CBF70`). The core takes the receive timestamp from the
caller. Queries involving time use the same clock, in seconds.

| Modifier type bit | Registry meaning |
|---|---|
| 0x00000001 | Primary attribute |
| 0x00000002 | Secondary attribute |
| 0x00000010 | Skill |
| 0x00002000 | All keys of a selected quality type |
| 0x00004000 | Multiplicative list and operation |
| 0x00008000 | Additive list and operation |
| 0x00010000 | Attack skill group |
| 0x00020000 | Defense skill group |
| 0x00800000 | Vitae slot |
| 0x01000000 | Cooldown list |
| 0x02000000 | Exempt from bad-enchantment purge |

Update (`0x594CE0`) accepts odd parity across bits 14, 15 and 24
(multiplicative, additive and cooldown). A vitae update (`0x594890`) replaces
the dedicated slot. Other updates first try the cooldown list if bit 24
is set, then the multiplicative list if bit 14 is set, otherwise the
additive list if bit 15 is set. Replace all records of the same full u32
ID in the first matching list, in place (`0x594A20`, equality `0x6B0D80`).
If no full ID matches, insert into the first applicable list in that same
order.

Insertion (`0x594C60`, `0x594B70`) first tries a timed refresh. An
incoming duration greater than zero (or unordered) replaces the first
entry with the same low 16-bit spell ID and strictly positive duration
in the destination list. Otherwise insert at the head. Permanent item
enchantments (duration -1) and timed creature enchantments can therefore
coexist even with the same spell ID. The upper ID bits remain part of
record identity. Caster and spell set IDs do not break ties.

Remove and dispel use the full ID. Remove (`0x595350`) stops after the
first success, searching vitae, cooldowns, multipliers, then additives.
Remove-multiple and dispel-multiple process IDs in wire order. A purge
(`0x595C50`) collects IDs from the multiplicative list and then from the
additive list, calling the same remover in reverse list order for each
list. Duration exactly -1 protects an entry from collection. Bad purge
(`0x595C70`) additionally protects entries with bit 25 set. Neither
purge collects IDs directly from the vitae or cooldown slots.

Cooldown lookup (`0x595230`) finds the first matching low 16-bit ID.
It reports start + duration - current time and removes that entry at or
below zero. ID zero never matches. Ordinary quality evaluation
(`0x5952E0`) does not compare clocks or degrade values. Timed effects
stay in the registry until a server removal or purge, even when their
expected duration has elapsed. The client clock drives cooldown expiry,
while server event ordering drives normal enchantment expiry.

The presence query (`0x594DF0`) returns false for spell ID 0. Spell ID 666
checks the vitae slot. All other IDs are compared to the low 16 bits of
records in the cooldown, multiplicative and additive lists
(`0x594A70`), in that order.

### Selection and application

For a quality, visit the multipliers and then the additives, both from
head to tail (`0x5952E0`). A record must intersect the requested type
mask and either match the requested key, have the all-keys bit, or match
its flagged attack/defense skill group. The attack IDs (`0x5CBD10`) are
33, 34, 41, 43, 44, 45, 46, 47 and 49. The defense IDs (`0x5CBD60`)
are 6, 7, 15 and 48. The unfiltered effects query (`0x5953B0`) uses the
same traversal without the type/key test. Both queries exclude cooldowns
and vitae.

Matching records duel in one output list across both source lists
(`0x595120`, `0x5CBC10`). Only records with the same spell category
duel. Higher signed power wins. At equal power the incumbent wins only
if its start time is strictly later. Equal or unordered times therefore
favor the incoming candidate. The incumbent's ID is removed from the
output list before appending the winning candidate at the tail. A zero
incumbent ID skips removal. The output order affects the result.

Apply winners in output order (`0x5949C0`). The per-record operation
(`0x5CBC40`) adds with bit 15, else multiplies with bit 14, and rounds
the working value to float32 after each operation. A record with
neither operation bit leaves the value alone. The primary attribute query
(`0x5953E0`) skips vitae. The skill query (`0x595620`) and the secondary
attribute query after its quality-filter gate (`0x5954E0`) apply the vitae
record before the regular winners, through the same operation bits and
without a key test. The standalone multiplier query returns the slot value
or 1 when absent (`0x594790`).

Movement derives Run and Jump from the current player enchantment
registry. A PlayerDescription initializes the registry. Later enchantment
messages update it in receive order, even when the physics object has
yet to initialize. In a replay the packet prelude can therefore change
the effective skills used for the first movement frame. The predictor
uses the receive clock for enchantment timestamps, including timestamps
from the prelude, and refreshes derived movement values when the
character's qualities or enchantments change.

## Derived numbers

All rank, initial-level and augmentation additions use the low 32 bits.
Raw queries keep trained ranks and apply the raw bonuses listed below.
Missing inputs remain distinguishable from zero.
The live 2015 integer quality filter (`0x6B2E40`) clears the burden
and augmentation keys used below, so their stored values are used directly.

### Primary attributes and shared formulas

For IDs 1 through 6, the attribute cache (`0x5CD430`) adds the recorded
ranks to the initial level. It requires the corresponding record.
The effective query (`0x592700`, `0x5953E0`) with a registry converts
the unsigned sum to float32, applies winners for the attribute key, and
clamps to a minimum of 10 if the original sum is at least 10, else 1.
It then adds 0.5 in wider precision and truncates to the low 32 bits.
Without a registry, both paths leave the sum as an integer.

The shared skill and vital formula (`0x592660`) reads six u32 fields
named W, X, Y, Z, Attribute1 and Attribute2. It computes
`X * attribute1 + Y * attribute2 + W` modulo 2^32, divides the unsigned
result by Z, and rounds to the nearest integer with ties up. Z zero
fails. An attribute ID of zero or an absent attribute contributes zero.
Both attributes follow the enclosing query's raw/effective flag.

### Vitals

Odd IDs 1, 3 and 5 query maximum health, stamina and mana
(`0x592D20`, formula lookup `0x592A20`). Start with the corresponding
formula result. Add the vital record's initial level and ranks when
present. If the record is absent, a nonzero formula-plus-augmentation
result still succeeds. Max health additionally adds integer quality
379 and twice positive integer quality 390. Even IDs 2, 4 and 6
read the current u32 directly from the vital record (`0x5CD520`).
The setter's bounds check (`0x592E00`) applies when storing current
values, so a query uses the stored value as received.

The secondary quality filter (`0x5CCBC0`, called from `0x5954E0`)
enables registry evaluation for 1, 3 and 5. The live 2015 client
reported filter entries 0 through 6 as 0, 1, 0, 1, 0, 1, 0. For an
enabled ID, apply vitae, then other winners, to the unsigned sum in
float32. The floor is 5 if the original sum is at least 5, else 1.
Round as for primary attributes. Current values do not pass the filter.

### Skills

The base formula lookup (`0x592E60`) requires a skill table row. A
missing skill record defaults to untrained (1). A class below the row's
minimum returns a successful zero base formula. Classes 1, 2 and 3 are
untrained, trained and specialized. On unpack (`0x5CB930`, `0x5CBA30`)
retail normalizes any other class to 1 and recomputes skill ranks from
spent XP. For a version-0 record, add its initial level to spent XP,
saturating at UINT32_MAX (`0x5CB8D0`), and clear the initial level. Use
rank zero when untrained. For the other classes the rank is the
greatest index whose cumulative XP threshold is at most the spent XP
(`0x5C9420`, `0x5CACB0`), bounded by the table's maximum.

The final query (`0x593380`) adds normalized ranks and initial level
to the formula result when a record is present. It applies these
integer property bonuses in order:

| Key | Effect | Raw query includes it |
|---:|---|---|
| 365 | Add its positive value to every skill | Yes |
| 302 | Add 10 to skills 31, 32, 33, 34 and 43 when positive | Yes |
| 300 | Add 10 to skills 41, 44, 45, 46 and 49 when positive | Yes |
| 301 | Add 10 to skill 47 when positive | Yes |
| 390 | Add its positive value if a skill record exists and its class is not untrained | Yes |
| 326 | Add 5 when positive, after the registry pass | No |
| 344 | Add twice its positive value for specialized skills, after the registry pass | No |

The effective query uses effective governing attributes and applies
vitae and regular skill modifiers before the last two bonuses. With a
registry, the working value treats the pre-modifier u32 as signed and
uses float32. Values at or below 0.5 become zero before rounding
(`0x595620`). This makes exactly 0.5 produce zero, unlike the shared
formula's half-up rounding. A non-finite or out-of-signed-64 range
rounding result has zero in the low 32 bits, as for attributes and
vitals.

### Burden

The load query (`0x58FF60`) reads effective strength, defaulting to
10 if absent, the signed burden augmentation at integer key 230,
and the signed burden at integer key 5. Absent integer properties
are zero. Capacity (`0x4FD7A0`) is zero for non-positive strength.
Otherwise it is strength times `150 + clamp(augmentation * 30, 0, 150)`.
Retail wraps the multiplication by 30 before the signed clamp and the
final multiplication before the signed capacity query.

Load (`0x4FD7E0`) is 3 for non-positive capacity and 0 for negative
burden with positive capacity. Otherwise divide the integers in wider
precision, then convert to float32. The movement multiplier
(`0x4FD810`) is 1 below load 1, `2 - load` from 1 up to 2, and 0 at
2 and above. Jump eligibility also ends at load 2 (`0x592850`).

### Formula and experience records in client_portal.dat

| DAT record | Binary layout used by the core |
|---|---|
| 0x0E000003 | u32 record ID and three shared formulas, in health, stamina, mana order |
| 0x0E000004 | u32 record ID, u16 entry count, u16 bucket count, then skill rows |
| 0x0E000018 | u32 record ID, five u32 maximum ranks, then the corresponding arrays |

A skill row contains a u32 skill ID, two legacy packed strings
(description then name, each aligned to four bytes), five u32 words
(icon, trained cost, specialized cost, category, chargen use), u32
minimum class, one shared formula, and three f64 words (upper and lower
bounds, learning modifier). The core reads the minimum class and
formula. The experience maxima and arrays are ordered attribute,
vital, trained skill, specialized skill and character level. Each
array holds maximum plus one values. The first four arrays are u32
XP values. The last array holds u64 XP per level, then another array
of u32 skill credits per level. The core uses the trained and
specialized arrays.
