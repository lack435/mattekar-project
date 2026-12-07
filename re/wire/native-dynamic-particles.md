# Native dynamic particle presentation

## Inputs and ownership

The native movement sequence executes the installed animation's hooks. Particle
hooks must leave that execution path just as sound hooks do; sampling a rendered
animation cursor cannot recover hooks crossed between presentation frames.
Keep the ordered CreateParticle (13), DestroyParticle (14), StopParticle (15),
DefaultScript (17), DefaultScriptPart (18), CallPES (19), and
CreateBlockingParticle (26) hooks. The raw payload layouts are the animation
layouts in `animation-sequence.md`: create has emitter-info DID, part index,
28-byte AC frame and emitter ID; stop/destroy have an emitter ID; CallPES has a
script DID and float pause. Direction filtering belongs to the motion sequence.

Server PlayScriptID and PlayScriptType resolve through the object's installed
script table, as described in `physics-messages.md`. Retain resolved scripts and
executed animation hooks in one bounded session stream, with object instance and
monotonic sequence. Session teardown discards the stream. A presentation reader
must not replay a cursor twice or attach an old instance's event to a reused IID.
Pair the read cutoff with the native world copy under the session mutex; events
received after that copy wait for the next frame. DefaultScript resolves the
object's default type and intensity through its script table. DefaultScriptPart
selects the attached child at that parent part (retail 0x513E00), then resolves
the child's default; it does not play the parent's Setup script.

## Presentation

Use the existing DAT particle program queue and slot simulation, including
CreateBlocking, replacement, Stop tails, Destroy, and delayed CallPES. A server
request is not evidence that an emitter started: publish the emitter census only
after its create operation succeeds. Carry the creating script DID with the
instance so the existing Remastered aura classifier sees the same input as on
the retail backend. Animation-created hand trails have no creating script.

The same executed census and occupied slots feed Original View and Remastered.
View switches change presentation, not the simulation or event cursor. The
shared-memory ABI is unchanged: native session events are process-local, while
the retail backend continues to consume the paired bridge census.

The static-program catalog intentionally omits Setups with no default script or
table, including human Setup 0x0200004E (34 parts). For dynamic execution on such
an owner, take the real part count from the paired native animation-part frame
and attach to the live rig. Do not invent a default script or add generation to
the player's export. The local simulator already follows that drawn rig; its
sampled rows must not receive the retail newest-to-drawn transform a second time.
Likewise, a missile's stopped/NoDraw body does not hide its impact particle child.

The paired Yaraq Heal Self I check found casting and its incantation on native
with no particle owners; retail published hand-trail emitters and rendered its
stars. Dungeon torch programs are a separate Original View draw gap: they are
already executing on both backends.

Original View must collect all occupied cards from those static programs, not
only still, constant-scale, fully opaque glow sprites. The EnvCell torch at
0x019E0114 uses Setup 0x020001E5 (default script 0x3300000A) and a second torch
Setup 0x0200026E (0x3300000C). Their changing scale/alpha and ordinary flame
particles use the same current-slot transform and opacity as other local
programs. Cell admission applies before collection; server-owned programs stay
on their separate census/placed-object path to avoid drawing them twice.
Within each cell, collect the current cards back-to-front by camera-forward
depth, with stable admission order at equal depth. Gather static programs and
session/census cards into the same cell list before that one ordering step;
sorting each source separately would still impose a fixed cross-source blend
order. Slot or program order alone does not define the source-alpha blend order.
