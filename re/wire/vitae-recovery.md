# Vitae recovery quote

The Vitae panel reports the experience required to regain the next
percentage point. The current multiplier comes from the dedicated Vitae
slot of the character's enchantment registry. The integer qualities carry
these inputs:

| Property | Meaning |
| --- | --- |
| `0x81` | Accumulated recovery XP. An absent or nonpositive value contributes zero. |
| `0x8B` | Level used for Vitae recovery. |
| `0x19` | Current character level, used when `0x8B` is absent. |

For a multiplier `m` and a recovery level `L`, the stock threshold is
`floor((2.5 * L^2.5 + 20) * m^5 + 0.5)`. The quote is the threshold less
the accumulated pool, floored at zero. The penalty label still uses
`100 - floor(m * 100 + 0.5)`. An inactive penalty has no recovery quote.

The retained stock panel at level 12 and multiplier 0.8 showed a threshold
of 415 XP with an empty pool. An earlier stock control at Vitae level 275
and multiplier 0.95 showed a threshold of 2,426,010 XP. Earning 1,000,000 XP
filled the pool without changing the multiplier and left 1,426,010 XP to
recover. The [stock capture notes](../offsets/character-advancement.md#vitae-v148-3311)
document the input properties and measurements.

The native quote is a projection of the latest accepted character qualities
and enchantment state. XP awards, changes to the pool and removal of Vitae
remain server-owned.
