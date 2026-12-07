# Decal character statistics

## Identity before character login

The installed CharacterFilter exposes the accepted server and account identity
when a plugin starts at the character roster. `Character` is zero and `Name` is
the literal `LoginNotComplete`; `Server` is the WorldInfo name and `AccountName`
is the character-list account name. After login, `Character` and `Name` identify
the selected character. Returning to the roster restores the name placeholder
while retaining the server and account identity.

The native sidecar must populate this metadata before plugin Startup. It reads
only valid inbound WorldInfo and character-list records from the captured
attach backlog, or from its complete replay log after a ring wrap. This preview
does not enter a character, apply its description or inventory, emit events, or
advance the normal replay reader. The same messages and character callbacks
remain available to the ordinary ring pump after plugins subscribe. Identity is
never inferred from a local profile filename or credential storage.

## Burden

The installed Decal CharacterFilter exposes two integer getters:

- `BurdenUnits` is the player's current integer quality 5 (encumbrance).
- `Burden` is the current burden load as an integer percentage, discarding the
  fractional part. It includes the effective Strength and carrying augmentation
  already described in [qualities.md](qualities.md#burden).

Observed with real Decal on a generated character in Arwic: 1460 burden units
reported 97 percent before Strength Self I, then 48 percent with that enchantment.
The units stayed 1460. Thus the percentage must use current effective capacity,
not a fixed capacity or the base attribute alone.

A second generated character reported 25 percent / 1900 units, 21 percent / 1900
after level-one beneficial buffs, and 25 percent / 1900 again after dispelling.

The native host reads its current shadow qualities and enchantment registry and
uses the core burden calculation. The percentage multiplies the core float load
by 100 before integer conversion. No DAT formula table is needed for burden.
Private weight updates and enchantment additions/removals affect the next getter
call; the host does not retain a second cached burden value. A cleared character
reports zero, and null COM output pointers return `E_POINTER`.

The host surface fixture drives a player description, weight updates and a
Strength enchantment through the shadow reducer, then reads both COM getters.
This document records the installed API and observed results, without server
implementation material.

## Vital and skill information

`CharacterFilter.Vitals[...]` (ICharacterStats `get_Vital`) and `EffectiveVital`
project a vital from its PlayerDescription record (ranks, initial level, points
spent, current value) and the DAT vital formula. Stock leaves the record's
initial level out of the vital's values:

- `Base` is the vital's unbuffed maximum (the formula over the base attributes,
  the ranks and, for Health, the character's health-bonus qualities) without the
  initial level.
- `Bonus` is 0.
- `Buffed` is the same maximum, still without the initial level, computed with
  the enchantments CharacterFilter counts (all but vitae): attribute
  enchantments feed the formula, then vital enchantments apply to the result.
  `EffectiveVital` equals `Buffed`.
- `Current` is the record's current value. `Increment` is the ranks.

IACHooks `Vital` is a different view: its maximum includes the initial level
and every enchantment, vitae included. Only the initial level and vitae are
observed to separate the two views; the observation below has no health-bonus
qualities and no enchantments but vitae, so those terms follow the host's
maximum calculation and are not separately observed.

Observed on a server-modified generated character (#6734) whose vitals carried
initial levels of 94803 (Health) and 89804 (Stamina, Mana), with 196 ranks,
Endurance and Self 9999, and 5% vitae. Stock CharacterFilter reported Health
Base = Buffed = Effective = 5196 (9999 / 2 rounded, plus 196), Stamina and Mana
10195 (9999 + 196), Bonus 0, Current 94999. IACHooks reported a maximum and
current of 94999 for each (99999 with the 5% vitae). Ordinary characters
carry no vital initial level, so there `Base` matches the server's unbuffed maximum.

Skills are different: a skill's `Bonus` is its initial level and its `Base`
includes it. The same character's magic skills reported Base 10226 =
(9999 + 9999) / 4 rounded, plus 226 ranks, plus Bonus 5000.

`Exp` (the observer's XP) is the record's 32-bit points or experience spent,
read as a signed integer, so a value above 2^31 - 1 reads negative. Stock
reported -9537099 for each vital and -194476858 for each magic skill, not a
saturated maximum.

Private evidence: `Z:\AC\Reports\6617\20261203-all-vitals\`.
