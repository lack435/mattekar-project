# Creature death and corpse handoff

## Wire identity

`UpdateMotion` (`0xF74C`) can put a world creature into the Dead motion.
Resolve the current sequence through the creature's installed motion table.
The motion's animation, frame range and rate come from that table. The
animation's root frames supply any translation and rotation along the clip.
`DeleteObject` (`0xF747`) carries the old object's IID and instance stamp.
An accepted matching delete removes the creature from the live object table,
selection, targeting and collision immediately.

A corpse arrives as its own `CreateObject` (`0xF745`) with a different IID,
its own position and appearance, and the corpse flag in the public weenie
description. The decoded create description has no field linking a corpse to
the deleted instance. Corpse interaction follows that object's own lifetime.
See [CreateObject](create-object.md) and [force placement](force-placement.md).

## Retail observation

In the paired Sanamar test, stock and native started death animation
`0x030000EF` at 30 frames per second on the same subjects. Stock advanced
past frame 36 on a Drudge Skulker whose native figure disappeared near frame
9. Stock reached and held authored frame 39 on a Creeper Mosswart whose
native figure disappeared near frame 24. Another Skulker reached frame 38 on
native before disappearing. In a separate stock control, a Skulker moved
0.89 m during the death clip and the corpse appeared at the final root.
When a Mosswart died during a combat stance, stock began the death clip
directly. Native had queued a reverse stance transition ahead of it.
These are animation cursor and pose observations. They
establish the visible cutoff, with packet ordering inferred separately from
the decoded message behavior.

In the follow-up Sanamar control, the first sampled stock corpse already
held the authored death pose at zero playback speed. The wasp held
`0x03000A62` frame 14, and the drudge and mosswart held `0x030000EF`
frame 39. Native could expose the new corpse with no playback cursor for
one movement interval, drawing its setup pose before switching to Dead.

In the Mannikin Foundry stock control, a Bronze Statue of a Drudge went
straight from idle `0x0300057D` or fidget `0x03000585` to `0x030000EF` at
30 frames per second. Its corpse first appeared at frame 39 after about
1.33 seconds, in the same sample that removed the live statue. The live
statue and corpse both carried the bronze texture swaps and palette
`0x04001351`. An attacking Drudge Prowler in Sanamar also started the death
clip immediately. Its reported forward motion returned to Ready while the
death clip was still advancing. The active clip and the requested motion
are independent at the handoff.

In the native reproduction, the same-stance death request left the fidget
queued ahead of Dead. The delete arrived during `0x030000F3`, the middle
clip of the installed fidget action `0x10000053`. Native held that clip
after the corpse arrived. The motion table supplies `0x030000EF` in a
separate link to Dead.

## Native presentation

When a creature enters Dead, drop superseded action and stance links even
if the stance stays the same. Keep the death link from the installed motion
table. Tag active clips with the destination motion they came from so a
queued Dead state cannot turn an older fidget or an exit link into a tail.

On an accepted delete for a placed non-player creature already playing its
death clip, keep its last pose and appearance in presentation until the
authored terminal frame. Continue the fractional cursor at the sequence's
rate and continue the authored root motion from its last world pose at the
creature's scale. Preserve the palette, palette ranges, texture swaps and
part changes from the removed instance. Clamp
to the clip range and retire the visual after its terminal
sample. If a render tick crosses the clip end, a body already on screen can
submit that terminal pose once on the next tick. A stale delete, ordinary
despawn, completed death clip, world exit
or replacement instance must leave no lingering visual. The tail owns no
gameplay object, collision, pick target or network messages.

Both renderers use the same lifetime. If a unique newly created corpse
matches by setup, cell and nearby position, defer only its drawing until the
tail has reached its last frame. The corpse is available for normal gameplay
as soon as it arrives. If several deaths or corpses are equally plausible,
let the server's corpse presentation take precedence. A missing or late
corpse cannot extend the animation. Reveal the corpse through the normal
renderer, including the Remastered corpse appearance substitution.

Initialize a placed corpse's recorded Dead pose on receipt of its create.
Publish that pose with the new instance, even when the create is dispatched
after physics and the next movement tick has yet to run. Keep the corpse's
own transform and appearance. Corpses without a decoded Dead motion use
the ordinary publication path.
