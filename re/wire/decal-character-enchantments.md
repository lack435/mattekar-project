# Decal CharacterStats enchantments

Decal's public `ICharacterStats` exposes the local player's enchantment list.
`get_EnchantmentCount(long*)` returns `S_OK` and zero for an empty list.
`get_Enchantment(long, IEnchantment**)` indexes from zero. Retail returned
`E_FAIL` and a null result for -1 and for the index equal to the count, both
with and without active spells. The sidecar uses `E_POINTER` for null output
parameters, consistent with its other COM getters.

A generated ACE character's retail Decal list matched the 61 records in the
login `F7B0/0013` enchantment registry, including order. The multiplicative
list came first, followed by the additive list, with each list in wire order.
The sidecar exposes the core's two effect lists before family selection and
keeps vitae and cooldowns in their separate registry slots. Live
enchantment updates and removals apply to the same registry before the
sidecar dispatches the inbound message to plugins.

| `IEnchantment` property | Value |
| --- | --- |
| `SpellID` | Low 16 bits of the wire enchantment id |
| `Layer` | High 16 bits of the wire enchantment id |
| `Affected` | Stat modifier key |
| `AffectedMask` | Stat modifier type mask |
| `Family` | Spell category |
| `Adjustment` | Wire modifier float widened to a double |
| `Duration` | Wire duration in seconds |
| `TimeRemaining` | Whole seconds on the active enchantment's countdown |

The timed probe observed a near-5390-second countdown for a 5400-second spell
restored with a start offset of -10 seconds. The sidecar anchors that offset
to the packet receipt clock, rounds a positive remainder up to a whole
second, and bottoms out at zero. It reports -1 for an indefinite duration.
The countdown rounding and indefinite sentinel are sidecar conventions.
The registry stays authoritative for membership. An `IEnchantment` object
holds its record and start time from lookup, so a caller holding a reference
can still read that object after the registry changes.
