# Native presentation accounting

The native session counts presentation requests at their existing dispatch points,
before handing them to UE. The game-thread consumer acknowledges the same request
only after starting its script, applying its particle operation, starting an audio
voice, or entering the portal-space presentation. This is in-process diagnostics;
it changes no wire or shared-memory layout and makes no gameplay decisions.

The six reported families are direct PlayScriptId (0xF754), typed PlayScriptType
effects (0xF755), executed particle animation hooks (including casting wind-up
and projectile hooks), SoundEvent (0xF750), player teleport, and character logout.
There is deliberately no expectation for every cast request: refusal, missing
components and interruption can legitimately produce no projectile. The server's
scripts and the animation hooks it actually drives are the presentation sources.

Each request gets a session-local ticket. Particle events carry that ticket;
sounds correlate through their native ring ordinal, and portal phases through
their teleport sequence or world-entry sequence. Object IDs alone are not enough:
two scripts on the same actor must produce two acknowledgements. Tickets cannot
be acknowledged twice. Changing views does not reset the accounting.

The pending window holds at most 512 requests. Ordinary requests expire after five
seconds; portal requests allow 45 seconds for destination loading. Expiry and
overflow count as unmatched, not success. Eight recent failure examples retain
the family, object, detail and reason. Totals survive character logout for a final
report, and die with the native session. No packets or player text are retained.

`ac.Native.PresentationReport` prints received, started, policy-skipped, pending
and unmatched counts by family. `reset` clears the window for a bounded live
fixture. Sound probability, inaudibility and deliberate voice policy rejection
are explicit skips; unresolved content or a missing consumer is unmatched. A
script-table entry that does not exist is a skip, matching retail's no-op. A
script is acknowledged only when its queue start time is reached, not at enqueue
behind a running predecessor. That does not prove every later branch or pixel
was rendered. A particle-create hook must actually create
or retain its blocking emitter. Stop/destroy hooks acknowledge application, not
creation. Asset draw/cull correctness and long-lived emitter cleanup are separate
checks.

Deterministic fixtures require zero unmatched events and exercise missing
delivery as well as successful delivery. A missing particle consumer (the #6043
failure) leaves native script/hook tickets unmatched even when the old script
ring still contains those requests. An audio policy skip is reported separately
and must not be mistaken for a voice that started; a device refusal is unmatched.
