# Native fixture light and placement state

## Stable placement

The retail bridge classifies a non-door object without the EDGE_SLIDE
physics bit (0x400000) as a static-placement candidate. Ethereal objects
such as a portal can qualify. This rule is independent of camera
collision. The producer waits 500 ms after the last bitwise change to
the cell, origin, quaternion or scale before publishing
`AC_OBJ_STATIC_PLACEMENT`. It clears the flag on the first changed
sample, and forgets a candidate after absence. On native, use the
final published pose after prediction, and restart the timer when the
server replaces an instance at the same object ID.

## Registered lights

The bridge reads `CPartArray::lights` at offset 0x70 for
`AC_OBJ_LIGHTS_ACTIVE`. `CPhysicsObj::set_lights` (0x5107C0) sets or
clears the LIGHTING_ON physics bit (0x800) and calls
`CPartArray::InitLights` (0x519730) or `DestroyLights` (0x519CE0).
InitLights requires a parent and a nonzero authored Setup light count
(Setup offset 0x90). A LIGHTING_ON bit without a Setup light list does
not register an emitter. A Setup light list by itself does not turn
the object on.

An accepted SetState changes the bit through `CPhysicsObj::set_state`
(0x5158D0). `SetLightHook::Execute` (0x527BD0) reads its 32-bit value
at hook offset 0x0C, calls the same set_lights routine and uses zero
for off. The installed timed script 0x33000109 executes that off hook
at time zero. The Flame Bolt table 0x34000005 selects it for the
ProjectileCollision script type (0x5A). A typed request uses the
object's supplied script table, falling back to the Setup default.
Preserve the hook's result across unrelated network messages and
same-instance description refreshes without a newer state stamp.
A newer state or a new instance supplies its own physics state.

The day and dusk rendering schedule is a presentation concern.
It changes how a registered light is drawn without changing the
published registration bit.

In Shoushi, the outdoor portal at 0xDA550014 and the indoor portal
at 0xDA5501EB both published registered lights and static placement at
held day fractions 0.30 and 0.74. A live Flame Bolt in the indoor
cell registered its one Setup light at creation and cleared it on
collision before removal.
