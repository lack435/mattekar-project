# Magic presentation on the retail backend

The core's [PlayerDescription spellbook and enchantments](player-description.md)
and [inbound updates](magic-combat-events.md) supply the learned spell IDs and
ordinary enchantment records. The retail snapshot supplies spell definitions,
helpful/harmful classification and the observed client clock used for remaining
time. The reader pairs the data by player, learned roster and raw enchantment ID.
After an ordinary timed enchantment update, the next projection waits for a
retail observation from a later client clock tick.
Timed effects may expire on the retail clock before a wire removal arrives, and
a degrading modifier can change locally between wire updates. Version-0
enchantments omit the spell set, so the paired retail row supplies that field.

`FPlayerStateActions` seeds the eight favorite lists from PlayerDescription.
The retail outbound message tap feeds the core's [player-state actions](player-state-actions.md),
including the add and remove that implement reorder. Inbound spellbook removal
also clears that spell's favorites. The reader pairs each ordered wire list with
the same retail tab and supplies the live metadata, selection and cooldowns
from that snapshot. Combat controls and wielded-caster endowment remain retail.

The paired reads require a complete retail snapshot and an intact, seeded
message ring. `ac.DomainSource.Magic` and `ac.DomainSource.SpellBars` can select
`bridge` independently.
