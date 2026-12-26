# Native spell cast requests

The [spell rules](spell-rules.md) describe the retail spell and component
tables, formula selection, target checks and cast payloads. The native
session uses those tables from the installed portal DAT and the last
server-confirmed character state.

The spellbook and favorite entry points require a learned spell. Before
sending, the transport owner checks the component requirement (player
boolean `0x44`, default true), school augmentations and the classes in
the owned inventory tree. The account comes from the login session. The
selection comes from the native character session, and a stack count from
a newer stack update takes precedence over the object's description.
Native selection uses the descriptor's selectable bit. A selection that
needs the separate retail virtual targetability check is refused until
the native core can evaluate that check.

When required components are missing, the retail preflight screen notice is
`You do not have all of this spell's components` (no trailing punctuation).
The native preflight uses the same notice and sends no cast request. The
check does not spend mana or consume any component.

A target the spell cannot take is refused in this order (`0x567FD0`):
`You cannot cast this spell upon yourself`, nothing at all when the object is
gone, `Cannot cast spell on a stack of items.`, then `This spell cannot be cast
on %s` with the object's name. Native uses the same lines, and says that the
target is no longer available where retail is silent.

A cast is sent on the existing game queue as TargetedCastSpell or
UntargetedCastSpell. Client-side refusals produce a visible notice. No cast
request predicts a mana debit, consumed components, damage or enchantment
changes. The spellbook is built from the PlayerDescription and subsequent
spell additions and removals, with static metadata from the portal DAT.

Native cast admission closes when character logoff is requested. The
outgoing world can remain visible while logoff completes, but a cast
requested in that interval is refused before it enters the gameplay queue.

Server cast refusals can arrive in [UseDone](inventory-events.md), including
insufficient mana (`0x0401`). The native session presents that authoritative
error using the retail sentence and chat type. It does not invent a local
mana threshold or change the server's debit and component decisions.

Casting a targeted spell from the equipped wand's spell slot sends the item's
`UseWithTarget` request. Stock displays the type `0x1A` notice
`Using the Society Wand Of Fire with the Gladiator Diemos` when submitting
that combination. The line acknowledges the attempt. Its outcome and any
costs come from the server.

The same snapshot carries the Effects tab. It lists the winners of the
[registry's unfiltered category selection](qualities.md#selection-and-application).
Timed and item-sustained effects compete in the same category. The registry keeps
surpassed records, so a lower rank becomes visible when the winner is removed.
The full enchantment ID, caster, wire category and spell set travel with the
row. The low 16 bits of the ID find its portal DAT metadata, including the
helpful flag. Metadata for an effect without a learned spell is included
without adding a learned spellbook entry. Vitae and item cooldowns are
separate channels.

Native dispatch supplies its monotonic time to the registry, including the
login snapshot. On reading the Magic snapshot a timed row has remaining
seconds `clamp(start + duration - now, 0, duration)`. A source-sustained row
(wire duration `-1`) has no countdown. Ordinary effects stay in the list
until the server removes, dispels or purges them, including when the displayed
countdown reaches zero.

For display, retail's icon level routine (`0x5981D0`) gets the power of
the first base-formula component (`0x5BDA10`, `0x5BE310`). The scarab
value stays distinct from the display level. Values below 7 are unchanged,
7 and 8 are reduced by one, and 9 and 10 by two.
