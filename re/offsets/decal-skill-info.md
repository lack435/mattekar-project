# Decal skill and vital info

Plugins read a character's skills through `ICharacterStats.Skill(eSkillID)` and
`EffectiveSkill`, and vitals through `Vital(eVitalID)` and `EffectiveVital`.
Virindi Tank reads every skill when it starts. Each call returns an
`ISkillInfo`. The sidecar's CharacterStats filter answers from the core's own
player state (`AcCore::FShadowState`), fed with every inbound message, and the
core's quality formulas (`AcCore::FDerivedQualities`) over the portal DAT
tables. It does not keep a second copy of the skill math.

## Evidence

- **Interface.** The installed DecalFilters type library defines `ISkillInfo`
  (Name, ShortName, Formula, Base, Current, Exp, Training, Known, Increment,
  Bonus, Buffed), `eSkillID` (AC skill ids 1 to 54), `eVitalID` (Health 2,
  Stamina 4, Mana 6) and `eTrainingType` (Unusable 0, Untrained 1, Trained 2,
  Specialized 3).
- **Oracle.** The source-only observer plugin
  (`tools/decal_plugin_host/TestPlugin`) logs every skill and vital at login
  complete and at shutdown, one row per id. Under real Decal on the retail
  client those rows are Decal's own answers. The same plugin in the sidecar
  logs the sidecar's answers. A test character was compared unbuffed and with
  61 enchantments from the server's buff command.

## Rules

| Field | Skill | Vital |
|---|---|---|
| Name | The skill table's name (portal 0x0E000004, the second string) | Health, Stamina, Mana |
| ShortName | Name without spaces | Name without spaces |
| Formula | See below | Vital formula (portal 0x0E000003) |
| Base | Core value without enchantments | Core maximum without enchantments |
| Current | 0 | Current value |
| Buffed | Core value with enchantments, as Decal counts them | Core maximum with enchantments, as Decal counts them |
| Exp | Experience spent on the skill | Experience spent on the vital |
| Training | Advancement class; Unusable when the skill table needs more than it has | 0 |
| Known | True | True |
| Increment | Ranks raised | Ranks raised |
| Bonus | Initial level (10 when specialized at creation) | Initial level |

- **Vital rows.** The test character had no vital ranks, so Exp, Increment and
  Bonus read 0 for vitals on both hosts.
- **Effective values.** `EffectiveSkill` and `EffectiveVital` equal Buffed.
- **Formula text.** `( First + Second ) / Divisor`, using Decal's attribute
  names (Strength, Endurance, Quickness, Coordination, Focus, Self). An
  attribute is named only when its factor is nonzero. A formula with no
  weighted attribute reads `Unknown` (Assess Person, Deception, Leadership,
  Loyalty, Salvaging).
- **Unusable skills.** A skill that needs training reads Training 0 and Base 0.
  Its Buffed is the skill's own bonuses and enchantments.
- **Missing skills.** On the Decal 3.0 oracle a skill id the character's
  description does not list failed with E_FAIL (0x80004005). The native host
  does not follow that: VTank reads skills every combat tick and stopped its
  macro on the failure for a player on a custom server (#7810). Every selector
  from 1 up to the highest skill the SDK (Summoning, 54), the session's own
  portal skill table or the server's description defines answers (capped at
  255); an unlisted one reads as untrained with no ranks (Unusable where the
  skill table requires training), Base and Buffed from the same formulas.
  SkillCount reports the same extent. Ids outside it still fail with E_FAIL.

## Decal's buffed values

Decal 3.0's Buffed is not the game's effective value. In the oracle session
the character carried 9% vitae and the Jack of All Trades augmentation (+5 to
all skills). With 61 enchantments active:

| | Decal 3.0 | Retail client (bridge) |
|---|---|---|
| Health, Stamina, Mana | 38, 75, 55 | 35, 68, 50 |
| Melee Defense | 147 | 143 |
| An unusable skill | 45 | 50 |

Decal's numbers are the core's with two inputs left out:

- **Vitae.** The core multiplies vitals and skills by it before the other
  enchantments; Decal does not apply it. 38 x 0.91 rounds to 35.
- **Jack of All Trades.** The core adds its +5 after the enchantments; Decal
  does not add it.

Every other input counts the same, including the attribute buffs that feed
each formula and the skill enchantments. With that rule the sidecar matched
real Decal on all 52 rows, Buffed and the effective values included. Base
already left out both, so Base matched from the start. Plugins tuned against
Decal (rebuff thresholds and the like) see the same numbers.
