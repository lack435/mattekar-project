# Native player movement

The local actor uses the installed Setup, motion table, and animation records.
Its physics update advances the sequence and sweeps the actor in the existing
[object update](object-update.md). The published position is the resolved
landblock-relative frame. The received position and the predicted frame have
different lifetimes. See [motion messages](motion-messages.md) for wire layouts.

## Outbound state and cadence

The command interpreter starts at autonomy level 2 (VA 0x6B4D80). An
accepted keyboard motion change sends MoveToState after applying the relevant
start or stop (VA 0x6B45D0). Changing the run hold key reapplies the raw
state. The hold key also produces MoveToState if the actor is moving.
An accepted jump charge sends MoveToState (VA 0x56BCD0). Use the raw
commands on the wire and the interpreted commands and rates for the DAT
motion table. The send uses the live instance, server-control, teleport and
force-position stamps and sets contact only when both transient contact
and walkability are set (VA 0x6B55C0). It refreshes the shared last-send
clock and leaves the saved AutonomousPosition frame and plane untouched.

The regular time update checks AutonomousPosition first (VA 0x6B4B30).
It checks an active interpreter at autonomy level 2 with a player and
world (VA 0x6B5520). Send on a cell change. In the same cell, if the
last-send time plus one second is at or before now, send only if the
frame changed. Before that deadline send only if the contact plane
changed. This is an update predicate, so a stationary player sends no
periodic keepalive at this layer. Frame and plane comparisons use the
float32 tolerance 0.0002 (VAs 0x424E90 and 0x6B4D10). Translation is
inclusive per component. Quaternion components use an exclusive tolerance.
The plane uses an exclusive tolerance for its constant and inclusive
tolerances for its normal components.
The position sender itself requires a valid frame and both ground bits
(VA 0x6B56B0). It remembers the time, frame, cell and plane only on this
grounded send. No position heartbeat is emitted while airborne.

## Server updates for the local actor

An UpdatePosition for another instance does not apply to the current
actor. For the current instance, check a strictly newer force stamp
before the normal position stamp test (VA 0x454070). The force stamp
advances even when the packet's teleport stamp is too old. With an
acceptable teleport stamp, place at the server pose retaining the local
heading, copy the packet position stamp and immediately try the grounded
position sender. This branch leaves the teleport stamp as it was.

Otherwise require a strictly newer position stamp and a teleport stamp
at least as new as the last accepted one. With a strictly newer teleport
stamp, place at the supplied frame, stop interpolation and motion
targets, clear inertial velocity and rebase the distance constraint.
With the same teleport stamp refresh the constraint from the server
pose. At autonomy level 2 a routine UpdatePosition does not interpolate
the local player (VA 0x6B4A80). The comparisons are the wraparound tests
in [object update](object-update.md#server-corrections-for-remote-objects).

The local teleport and force-correction paths call the sliding-enabled
`SetPositionSimple` (VAs 0x4539B0 and 0x4539E0). Use the destination
placement solver to establish the pose, support, and sliding normal.
Discard the previous position's sliding normal even if the destination
uses the same resident collision rows. The accepted position cell and
the support plane's cell can differ, as at the outdoor landing on a
landcell boundary in the dungeon-entry recording. A landing can restore
held movement, including a release that arrived in portal space.

In the Rithwic waypoint comparison, both clients received PlayerTeleport
(0xF751) and UpdatePosition (0xF748) and settled at the same supported
position. Stock sent a Ready MoveToState and an AutonomousPosition there
before LoginComplete, then sent a fresh MoveToState for the forward press
and an advancing AutonomousPosition. Native's stalled runs also sent the
fresh MoveToState, and server motion echoes arrived even in a loss-free
session. The destination had no new blocking contact. A stale sliding
normal from the old position projected a forward step into a zero-length
step before testing destination geometry.

The retail world update consumes a one-shot completed-teleport flag
(VA 0x451C80) and calls the same LoginComplete notifier as initial
login (call at VA 0x4D8102, through VAs 0x563C30 and 0x6A22A0).
After resolving a new teleport destination, the core sends LoginComplete
once on the shared GameAction sequence, ahead of resumed motion reports.
A destination whose cell has not resolved does not complete the teleport.

For UpdateMotion and the motion half of UpdatePositionAndMovement
(VA 0x50A160), require the matching instance and a strictly newer
movement stamp. Consume the movement stamp before rejecting an old
server-control stamp. Accept equal or newer server-control stamps and
record them even when the autonomous byte is nonzero. Skip that
autonomous echo on the local actor. With a zero byte, apply the supplied
motion, including MoveTo and TurnTo, and yield command ownership.
A new local movement press takes control back (VAs 0x6B40B0, 0x6B4210
and 0x6B45D0). A release while server-controlled clears the held command
without retaking control. Held commands can take control again once
server motion and pending transitions finish (VA 0x6B4B30).

## Suppressed input and server turns

Retail's `MoveToManager::DoMotion` (VA 0x529C30) adjusts a turn's command
and speed through `CMotionInterp::adjust_motion` (VA 0x528C20). The
movement parameters inherit the interpreter's current hold key. Run
multiplies a turn's rate by 1.5, including server-driven pre-cast turns;
see [motion interpretation](motion-interpretation.md).

Mattekar uses Run as its default idle modifier. Background, chat and modal
input suppression releases forward, sidestep, turn and jump input, while
preserving that idle Run state. The retail writer already publishes this
state. The native input conversion must do the same, with input disabled
and no heading override, rather than changing the inherited gait to walk.
It must not regain local control from a server turn or start autorun.

## Jump

Jump charge is separate from release. Retail starts the charge clock
when the charge request succeeds (VAs 0x56BCD0 and 0x528DD0). A
grounded Ready actor without turn or sidestep enters standing-long-jump
mode. It keeps that mode in MoveToState while held. During standing charge
the selected forward motion is Ready and sidestep is suppressed.
For autonomy level 2, release calculates extent from elapsed seconds
divided by one second (0.8 for style 0x80000046), clamped to [0, 1] and
floored to 0.001 (VAs 0x56BB20 and 0x56BE50). No jump action is sent
if there is no pending charge or the jump is refused. With a successful
release it first clears walkability and applies the leave-ground
velocity, then sends Jump with the pre-flight position and local-frame
inertial velocity (VAs 0x529390, 0x529710, 0x512C10 and 0x56BF83).
The normal ground-gated position sender resumes on landing.

Retail's SmartBox vector handler (VA 0x452200) consumes a newer vector
stamp for the player before checking UsePositionFromServer (VA
0x6B4A80). Local autonomy level 2 keeps its own velocity and angular
velocity. The server can echo the Jump launch vector after gravity has
already slowed the ascent, so applying it would restart that part of
the flight. Remote actors still take the server's vectors.

The horizontal launch input is the interpreted sidestep rate times
1.25 m/s and the forward rate times 3.12 m/s for WalkForward or 4 m/s
for RunForward. Cap the horizontal length at 4 times the queried run
multiplier before adding the vertical component (VAs 0x528960 and
0x528CD0). Rotate the initial velocity by the actor frame for inertial
integration. Use the falling cycle in the air, retaining the turn lane,
and reapply movement on hitting walkable ground (VAs 0x529210 and
0x5296D0).

The same leave-ground velocity applies whenever a gravity creature stops
being walkable without a jump: running off an edge, or the bounce after a
landing (VA 0x529710 from the walkable setter). The vertical part is zero
then. When the interpreted motion has no ground velocity (every component
below 0.0002 in magnitude), the current physical velocity carries on.
Native does this from the object update's walkability hook (#7301).

The player queries Jump skill 22 and burden. The ordinary takeoff height
is `max(0.35f, (skill / (skill + 1300) * 22.2f + 0.05f) * load * extent)`
(VA 0x6B1880). The load multiplier is one below burden 1, then
`2 - burden` below burden 2. The vertical speed is the square root of
height times 19.6 (VA 0x593904). Jump charge requires burden below 2
(VA 0x592850), and release also checks stance, pending motion,
walkable contact and the distance constraint.

At 200% burden, a stationary stock player pressing Space received
`You're too loaded down to jump` once (type `0x1A`, on screen). Holding
Space and releasing it left the message count unchanged. A jump at 150%
produced no burden notice. The native input path reports the burden refusal
on that press using the same text and destination as error `0x0049`.

A press is refused with `0x0048` ("You can't jump from this position")
from Fallen, crouching, sitting or sleeping (VA 0x528DD0). It is accepted
in the air. The release (VA 0x56BE50) tests, in this order: no walkable
contact, `0x0024` ("You can't jump while in the air"); the distance
constraint, silent; a pending motion that forbids a jump, `0x0048`;
burden, `0x0049`; a forward command that forbids a jump, `0x0048`.

A motion forbids a jump (VA 0x5285E0) when it is a cast windup
(`0x1000006F`-`0x10000078`, `0x1000012B`-`0x10000134`), a cast gesture
(`0x4000001E`-`0x40000039`), `0x10000057`, `0x1000019B`, a reload, unload
or pickup (`0x40000016`-`0x40000018`), Fallen (`0x40000008`) or a held
pose (`0x41000012`-`0x41000014`). A swing, a flinch or an emote does not.
Only the oldest unfinished motion counts, by what was stored as it was
queued (VA 0x528F70): its own command and, unless it is an action, the
forward command; a change to or from server control out of a motion that
forbids a jump also stores `0x0048` (VA 0x528A50, 0x5295D0). A lane's stop
always stores zero (the add_to_queue call in StopInterpretedMotion). The
forward command held now is then tested as well, whatever the oldest motion
said (the second motion_allows_jump call in jump_is_allowed). Native does
the same (`AcCore::MotionCommand::AllowsJump`, `FMotionSequence::SetJumpPolicy`).

Chosen difference (#9712): a press while crouching, sitting or sleeping
stands the character up and jumps, so it shows no refusal.
