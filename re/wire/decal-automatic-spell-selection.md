# Decal automatic attack-spell selection

## Evidence boundary

These observations use the installed VTank as a black box, its public chat
diagnostics, the source-only message observer, and normal client actions. No
plugin or server implementation was inspected. The stock and native sessions
used the same generated character in Arwic on the same server endpoint.

## Matched control

The profile selects the owned Training Wand explicitly. Its default monster
rule enables attacks with Fire damage, disables streak preference and all
debuffs, and uses a keep-all loot profile. Navigation and buffing are disabled.
The three component reserve thresholds are zero. The saved monster-rule and
profile-selection rows agree before and after the stock control.

On both clients, `/vt testspell 27` describes Flame Bolt I with translated
family 121, quality 1, difficulty 1, range 75 m and War Magic skill 9720. It
reports Success and Castable=True for both hunting and buffing thresholds.

On stock with real Decal, enabling combat and looting, starting the macro and
creating a Drudge Skulker causes an automatic cast. Observed inbound speech is
`Zojak Quaguz`; the combat result is `Drudge Skulker is reduced to cinders!`.
There is no manual cast in this sequence.

On native, the automatic loop instead reports no usable Fire attack spell.
The bolt-only profile can also report no ammunition for the requested damage
types and fall back to an unusable Pierce spell. No host process exit occurs.
Disabling arcs and lowering reserve thresholds do not settle the difference.

## Required parity and open boundary

A spell that the installed plugin can automatically select and cast on stock
must be selectable and castable through the native host with the same profile
and authoritative character state. Agreement of the explicit castability
diagnostic alone does not prove the automatic path.

The source-only observer compared the public Adapter `CharacterFilter.SpellBook`
collection, `IsSpellKnown`, and the underlying COM `ICharacterStats` APIs at
LoginComplete and again three seconds later. Stock returned these 13 ids from
both the collection and `SpellbookArray`:

`2,5,6,23,24,25,27,28,58,64,75,86,92`

Native returned `NotImplementedException` (0x80004001) from both bulk getters.
Both clients reported TotalSpells=13 and identical membership for ids 0, 1, 2,
5, 6, 23, 25, 27, 28 and 65535. Thus a successful individual spell query does
not imply that a plugin can enumerate its attack candidates.

`SpellbookArray` must return a caller-owned, one-dimensional zero-based signed
32-bit integer array of learned spell ids, in the observed ascending id order.
It uses the same current authoritative spellbook as TotalSpells and membership.
Learning, forgetting, character changes and logoff must be reflected by the
next call. A returned array must remain an independent snapshot. An empty
spellbook returns an empty array; a null output pointer is an invalid call.

The sibling count and membership paths agree with stock. Favorites and
augmentation arrays carry different data and remain separate projection gaps.
The fix must cover the whole learned-spell family, including another element
and an unavailable-spell boundary; it must not special-case Flame Bolt I or the
generated character.

The fixed host's live retake returns the same 13 ids from both bulk APIs at
login and after settling. Its automatic loop still reports no usable Fire or
Pierce attack spell. The bulk projection is therefore a stock-verified API fix,
but another automatic-selection input remains to be identified. FileService
spell metadata and caster properties are the next comparison boundary.

## Public FileService and caster control

The next stock observer reads only public installed SDK properties. Its
FileService SpellTable has Length=6266. GetById succeeds for the 13 learned
ids and the unlearned id 1; GetById(65535) returns null. All public spell
property reads succeed, including the component sequence and school identity.

| Property | Flame Bolt I (27) | Frost Bolt I (28) |
| --- | --- | --- |
| Family | 121 | 119 |
| Type / Flags | 2 / 3 | 2 / 3 |
| School id / name | 1 / War Magic | 1 / War Magic |
| Difficulty / Mana | 1 / 5 | 1 / 5 |
| IsOffensive / IsDebuff | true / false | true / false |
| TargetMask | 16 | 16 |
| Unknown1 / Unknown2 | 30 / 0.7 | 30 / 0.7 |

Flame Bolt I's component ids are `1,15,34,46,55`. Its Speed=0, Duration=-1,
CasterEffect=0, TargetEffect=0, Generation=1 and SortKey=3352. These are
observed public FileService values, not inferred wire-field meanings.

At login and after settling, the owned Training Wand has ObjectClass=31,
Category=0x8000, Behavior=0x12 and HasIdData=true. Container is the player.
The public LongValues include key 5=50, key 10=0x01000000 and key 19=25;
DoubleValues key 29 is 1. Explicit appraisal succeeds. The retained capture
also records every reported long/bool key and every public double-key query.

The matching native capture returns the same table length and every observed
spell field, including the unknown-id null result. The wand remains identified,
with matching class, category, behavior and container. Its key enumeration and
several direct object-property getters differ; those observations and the
remaining sibling comparison are in [WorldObject properties](decal-world-object-properties.md).
Agreement of the FileService inputs does not settle the automatic-selection
failure.
