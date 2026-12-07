# Magic source -- spellbook and active enchantments

ADR 0035's read-only Spellbook and Effects source (`bridge/src/magic_capture.cpp`).
Module-relative RVAs in the 2015 `acclient.exe` unless stated otherwise. Mutation
paths are not implemented and need their own live proof before UE exposes them.

## Learned spells

Retail `gmSpellbookUI::UpdateFromPlayerDesc` (`0x48BD80`, RVA `0x08BD80`) obtains
the retained `PlayerDesc`, checks `CACQualities::HasSpellBook`, calls
`CACQualities::TranscribeSpells`, and inserts each returned Spell ID. The same data
is reachable from the player weenie:

- `CObjectMaint*` global: RVA `0x442ADC`.
- player `ACCWeenieObject::m_pQualities`: `+0x14C`.
- `CACQualities::_spell_book`: `+0x6C`.
- `CSpellBook::_spellbook._buckets`: `+0x0C`; table size: `+0x10`.
- `PackableHashData<uint32, SpellBookPage>`: key/Spell ID `+0x00`, next `+0x0C`.

The `list_spellbook` MCP probe uses this path (a character with every spell learned
holds about 3,660 IDs, `0x0001` through `0x18B7`).

Learned spells are not favorites. `PlayerModule::favorite_spells_[8]` starts at
`PlayerModule+0x08` (`CPlayerSystem+0x3C`) and is the ADR 0013 action-bar source.
The retail Spellbook filters are `PlayerModule::spell_filters_` at
`PlayerModule+0x94`: school bits Creature `0x0001`, Item `0x0002`, Life `0x0004`,
War `0x0008`, Void `0x2000`; level bits I-VIII are `0x0010` through `0x0800`.
Retail persists a changed mask through `CM_Character_Event_SpellbookFilterEvent`.
Mattekar's filter controls are presentation-only.

Static spell metadata comes from the `ClientMagicSystem` spell table (also used by
`action_bar_capture.cpp`): singleton RVA `0x47144C`, table pointer `+0x10`, buckets
`+0x40`, table size `+0x44`, node data `+0x08`, node next `+0x98`. `CSpellBase`
supplies name `+0x04`, description `+0x08`, school `+0x0C`, icon DID `+0x10`,
category `+0x14`, bitfield `+0x18`, base mana `+0x1C`, power `+0x2C`, recovery
interval `+0x70`, display order `+0x7C`, and target type `+0x80`. Retail sorts the
Spellbook by `display_order`.

The displayed level is `CSpellBase::InqSpellLevelByRoughHeuristic` at RVA
`0x1981D0` (returns I-VIII), published as `AcMagicSpell::icon_power_level`. It is not
the scarab level.

Since protocol v125 (#2334) each `AcMagicSpell` also carries `scarab_level`: the
spell's `SpellFormula` (`CSpellBase::InqSpellFormula`, RVA `0x197E20`) asked for
`GetPowerLevelOfPowerComponent` (RVA `0x1BDA10`), the same pair the action bar calls
(action-bar.md "Retail icon composition"). It is 1-10 and keys retail's level bubble;
it is not the spell level (live on +Rethree: every level VII spell is scarab 8, every
level VIII spell scarab 10, and a few level VI and VII spells are 7 and 9). An
unreadable formula publishes 0 (no bubble) rather than dropping the spell. Called on a
`CSpellBase` directly, without the formula, `GetPowerLevelOfPowerComponent` answers
nothing useful.

## Learned-spell removal (not implemented)

Retail `gmSpellbookUI::DeleteSpell` (`0x48C030`, RVA `0x08C030`) requires a
selected Spell ID and creates a confirmation dialog; the confirmed callback calls
`CM_Magic_Event_RemoveSpell`. This removes a learned spell, not a favorite.

## Active enchantments

The active registry is `CACQualities::_enchantment_reg` at `+0x70`:

| Offset | Field |
|---|---|
| `+0x04` | multiplicative enchantment list pointer |
| `+0x08` | additive enchantment list pointer |
| `+0x0C` | cooldown list pointer |
| `+0x10` | vitae enchantment pointer |
| `+0x14` | helpful-effect count |
| `+0x18` | harmful-effect count |

`CEnchantmentRegistry::GetEnchantmentsInEffect` (`0x5953B0`, RVA `0x1953B0`)
combines the multiplicative and additive lists. Cooldowns and vitae are separate
lifecycles and must not be presented as ordinary active effects. The retained
helpful/harmful totals are diagnostics, not a publication gate: Mattekar recomputes
totals from the mult/add rows it publishes, so a cooldown- or vitae-specific
counter policy cannot invalidate the learned-spell catalog.

Each list is a 16-byte `PackableList<Enchantment>` with head `+0x04`, tail
`+0x08`, and count `+0x0C`. Its nodes embed the 80-byte `Enchantment` at offset
zero and link to the next node at `+0x50`. Consumed fields:

| Offset | Field |
|---|---|
| `+0x04` | raw enchantment ID; low 16 bits are the Spell ID |
| `+0x08` | Spell Set ID |
| `+0x0C` | spell category |
| `+0x10` | power level |
| `+0x18` | client start time |
| `+0x20` | duration (`-1` for source-sustained effects) |
| `+0x28` | caster/source IID |
| `+0x44` | `StatMod` type |
| `+0x48` | `StatMod` key |
| `+0x4C` | `StatMod` value |

- Remaining time for a timed effect is `start_time + duration - client_time`, where
  client time is the double at RVA `0x4379A8`. UE may interpolate a countdown for
  display, but snapshots stay authoritative for expiration. The snapshot carries
  `observed_client_ms`, the client clock its countdowns were taken at (milliseconds,
  wrapping 32-bit; #2370); UE ages them by the frame's `AcLighting.game_time`, once even
  when the first read had no clock (#2387).
- Item-granted effects keep their source identity: the caster/source IID of a
  `-1` duration row is the wielded item (e.g. a ring) that grants it.
- Helpful versus harmful is not inferred from the sign of `StatMod::val`.
  `CEnchantmentRegistry::UpdateSpellTotals` resolves the low-16-bit Spell ID and
  classifies `CSpellBase::_bitfield & 0x04` as helpful; otherwise harmful. The
  retail Effects indicator reads those two retained counts.

## Safety and failure behavior

- Validate every pointer, count (maximum 4,096 learned spells and a separately
  bounded active-effect count), list topology, finite time, and spell-table lookup.
- Publish learned spells and active effects as one coherent player-scoped snapshot;
  invalid, disconnected, player-changed, or overflowed input clears prior state.
- Preserve source IID and explicit timed/source-sustained state. Never synthesize a
  source, duration, classification, or expiration from chat text or Unreal time.
