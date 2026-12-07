# Retail character source

The UE character reader defaults to the core's inbound message model for the
character sheet and vitals HUD on the retail backend. Both sources enter the
same UI models. Use `ac.DomainSources` to inspect the active source or
`ac.DomainSource.Character bridge` to switch to the retail snapshot. The
retail launch override is `-MattekarCharacterSource=bridge`.

The projection starts with a complete PlayerDescription for the current player
and follows private quality and enchantment updates. The core derives effective
attributes, skill values and vital maxima using the installed portal
DAT. It reads current vitals and advancement totals from the wire state. The
helpful and harmful breakdown uses the spells' helpful flag. Governing
attribute enchantments stay active when isolating a skill's own modifiers, and
vitae counts as harmful.

Retail still supplies the snapshot identity, advancement quotes, augmentation
catalog rows and the XP remaining until the next percentage of vitae recovers.
The existing advancement mailbox validates raise and train requests against
the retail client. A missing login record, incomplete message ring or missing
portal tables leaves the retail snapshot active.

Titles and the gameplay options in Settings have their own state channels.
Displayed burden follows the [Inventory source](inventory-presentation.md),
including when Strength changes between inventory snapshots.
