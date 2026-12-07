# Resident MoveTo at replay startup

UpdatePosition follows MoveOrTeleport (VA 0x516E30). A newer teleport
stamp or a genuinely null object cell calls the teleport hook
(VA 0x5159D0), which cancels MoveTo with reason 0x3C. A failed placement
can leave the object without a cell. The live shadow keeps this
cancellation rule.

## Startup evidence

A v3 capture opens with a message backlog and a resident startup
sample, then records physics ticks. The backlog can deliver a
MoveToPosition before the player opens the collision world in the
replay. Retail already had the other actor in a cell when it processed
those messages. A same-stamp position update can therefore cancel the
replay controller while retail retains it.

Use the ordered backlog and the [startup sample](physics-shadow-observations.md)
together. Retain the last accepted, active MoveToPosition requested
before the first native cell resolves. A CreateObject physics description
can also carry a deferred MoveToPosition. Keep it through same-instance
refreshes that preserve the movement stamp and through deferred playback.
A newer movement or a true teleport replaces that evidence. An
unresolved position update with the same teleport stamp leaves the
evidence available for a sample even though the native controller
is cancelled.

The sample must show a resolved, unparented, grounded actor with a
cyclic forward gait and no auxiliary motion. Once its sampled cell
is resident and matches native placement, reconstruct the translation
node from the wire waypoint and sampled position. The sample proves
that retail has already completed the initial turn. Build the normal
MoveTo position queue and resume at its first translation node. The
movement choice and rate still use the normal MoveTo and motion
interpreter rules (see [MoveTo](move-to.md)). Require the resulting
style and forward command to match the sample. Select the DAT cycle
and require matching animation ID, rate and bounds before setting the
cursor.

On success, use the sample's origin and support plane in that cell,
and resume ordinary MoveTo physics and wire corrections. Use the
heading held by the wire state. If any validation fails, use the
ordinary placement and startup playback paths.

## Patrol comparison

In the patrol v3 recording, MoveToPosition message 1909 reached the
replay with no resident cell. A same-clock position correction with
teleport stamp 0/0 failed placement while the actor was still
unresolved. The startup sample at 40923 shows the NPC already on
WalkForward cycle 0x0300037D at rate 36 and cursor 15.97411494.
The first comparable physics publication at 40925 advances the
cycle to 17.22526889. Recovering the sampled origin and matching
cycle reproduces the recorded XYZ on that tick.
