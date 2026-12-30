# MoveTo and TurnTo

[Motion messages](motion-messages.md#movementdata) carry four
server-driven forms. MovementManager resolves a target object's top-level
identity and collision size before starting the command. An unresolved
MoveToObject becomes MoveToPosition using its wire origin. An unresolved
TurnToObject becomes TurnToHeading using its separate fallback heading in
place of the desired heading. The MoveTo run-rate word updates the
[motion interpreter's](motion-interpretation.md) fallback. An actor's
coordinate adapter supplies positions in one metric frame, including the
wire origin for a position request or fallback. The manager does not
perform collision resolution.

`CPhysicsObj::MoveToObject` (VA 0x513360) supplies the addressed
object's scaled part-array radius and height, and follows its top-level
object for the target position. The part-array fallback for either
dimension is zero. `Position::heading` (VA 0x5AA5D0) derives its direction
from a landblock-relative displacement (VA 0x50AA30). Rounding two
map-wide coordinates to float first loses precision even when both
objects occupy the same block. The core keeps a shared frame anchored
to the actor's starting landblock for the duration of a move.

## Movement parameters

| Mask | Effect here |
|---|---|
| 0x00001 | Can walk |
| 0x00002 | Can run |
| 0x00010 | Can charge, which uses Run hold |
| 0x00040 | Add a final turn after MoveTo |
| 0x00080 | Stick to the resolved target after MoveToObject success |
| 0x00100 | Move away |
| 0x00200 | Move towards |
| 0x00400 | Measure distance using cylinders |
| 0x10000 | Stop completely before starting a turn |

`MovementParameters::get_command` (VA 0x52B610) returns a raw command,
the hold key, and an away/towards flag if it chose a command. With both
direction flags set (VA 0x52B5B0), prefer WalkForward towards a target
strictly beyond the desired distance. Otherwise choose WalkBackwards
away when distance minus the minimum is strictly below 0.0002f. With
only away set, walk forward *away* when distance is below the minimum.
Otherwise the default is walk forward towards a target strictly beyond
the desired distance. Away-only admits an unordered comparison and the
towards-only branch also admits it. The combined case chooses no command
for an unordered distance.

HoldRun applies with charge, or when running is allowed and either
walking is unavailable or distance minus desired distance is strictly
beyond the walk/run threshold. The differences are compared without a
float spill. The choice emits hold keys 1 (None) and 2 (Run). Turn
nodes started before the move lane use hold key 0 (inherit).
`MoveToManager::DoMotion` (VA 0x529C20) resolves an inherited key against
the interpreter's current raw hold state when it starts the command. It
passes the adjusted command and speed to interpreted movement. Changing
the global hold during an active server turn does not rescale that turn.
The move lane uses the explicit hold chosen from the current distance.
The local player runs a server move at its own run rate: `apply_run_to_command`
(VA 0x5287F0) asks the weenie first, and the received run-rate word is only
the fallback for a failed query. GDLE sends a rate that can be far below the
player's own (1.9 against 3.1 in one capture), and stops the move when its own
copy arrives: a player moved at the sent rate was stopped short of a shop it
had to slide around a wall to reach, where stock had already passed the wall.
While the player's qualities are unknown the player adapter keeps the received
word for that request, so the interpreter's adjusted rate cannot compound the
speed multiplier.
`get_desired_heading` (VA 0x52B6E0) adds 180 degrees when walking or
running forward away from a target, or walking backward towards it.

## Initial actions and target updates

A position move (VA 0x52AE50) first requests a complete stop, then
queues a turn towards its location and a movement node when the distance
requires moving. The initial decision uses origin distance because the
new distance flags are copied after that decision. The move node, if
reached, checks distance again using the new flags. With the final-turn
flag it appends an absolute heading.
It clears the sticky flag. A resolved move-to-object (VAs 0x52A290,
0x52B010) also stops first, then requests tracking with a 0.5 m
notification radius, zero initial prediction time, and waits for the
resolved target observation.
Starting a different tracked request replaces the current subscription.
The initial turn uses the predicted target origin, while distances and
steering use the actual target origin. The optional final turn is the
predicted bearing plus the requested heading. A move-to-self finishes
with a stop. A later valid observation updates actual and predicted
origins and resets the progress baselines.

A target's teleport ends the pursuit. `CPhysicsObj::teleport_hook` (VA 0x5159D0)
tells every observer, whatever the notification clock says: a MoveTo or TurnTo
cancels with 0x37 (0x38 before its first observation) and a sticky attachment is
released. `MoveOrTeleport` (VA 0x516E30) runs the hook only for a newer teleport
stamp or an object with no cell; a far correction with the same stamp does not end
the pursuit. The core leaves out the no-cell case, because its cells can be
unloaded for reasons retail did not have.

The target owns the periodic notification clock (VA 0x51B5C0). When it
commits a physics substep, it checks that clock after installing its
frame and cached displacement velocity and before running its own
movement manager (VA 0x5161B0). A pass is due when at least 0.5 seconds
have elapsed on the target's physics substep clock. Each substep advances
that clock from the object's prior update time (VA 0x516810). A due pass
records that clock even if no subscription needs a notification.
Tracking a target or gaining an observer creates a manager if needed.
Clearing a target removes the subscription and retains both managers
and their phases until the object is removed (VAs 0x50F800, 0x50F8D0,
0x50F920, 0x51B760). A new subscription immediately receives the
target's current pose and leaves the periodic
clock where it was (VA 0x51B360). Each observer has its own prediction
time, notification radius and last transmitted prediction. On the next
due pass, the target sends its committed origin and projected origin if
the projection moved strictly more than the radius from the last one it
sent (VA 0x51B1F0). During a chase the observer steers toward the actual
origin from that notification until it receives another one.

In the v3 outdoor recording, Listris first retains an extra right turn
at publication 24605. The matched pose is approximately (144.079834,
47.367729, 24.132923). The follower-clock sampling path stores the
player's origin (142.683884, 44.714115, 24.169147), which gives a
27.09-degree error at that pose. Retail has already cleared the turn.
The player's manager predates the first recorded physics tick. The v3
startup record lacks its last check time, so archived playback cannot
recover the original phase.

TurnToHeading (VA 0x52B240) uses its requested absolute heading. A
resolved TurnToObject (VAs 0x52A3E0, 0x52B160) waits for a target position.
Retail writes the requested heading to the current target frame, then
overwrites that frame with the observation. It adds the heading of the
separate sought frame, which cleanup resets to identity, so the resulting
heading is the actual target bearing. The turn node holds the original
float bits. Later TurnToObject observations do not
replace the in-progress heading. A failed target observation for the
matching object cancels a pending move or turn (VA 0x52B3E0).

## UseTime

`UseTime` (VA 0x52B390) advances an active node when the body has contact.
Entering or completing a node can start the next one immediately. Starting
a turn waits for pending motions (VA 0x52A7A0). Heading is clockwise from
+Y (VA 0x5AA5D0). Target minus current heading normalizes near zero with
0.0002f and adds 360 for a negative remainder outside that band (VA
0x529BC0). Turn right for an initial difference at most 180, left for a
larger one, with a 0.0002f tolerance near either zero or 360. No turn is
dispatched inside that tolerance.

The object substep commits its position before calling
`MovementManager::UseTime` (VA 0x524EF0 from VA 0x5161B0). The movement
manager applies motion changes in that call. The published sequence
therefore already shows the newly selected clip at its start frame if
the actor crossed its arrival threshold on that substep. The next
substep advances the selected clip.

`HandleTurnToHeading` (VA 0x52ACD0) snaps to the heading on overshoot
before stopping the turn. `heading_greater` (VA 0x529B70) compares
current and desired headings normally unless their absolute difference
exceeds 180, in which case it inverts the comparison. A left turn uses
the complement of the right-turn predicate, including at equality.
Turn progress resets the failure count when the signed heading delta
is strictly between 0.0002 and 180 degrees.

When the snapped turn has a successor, apply the turn stop before
evaluating that node. The interpreted stop enqueues Ready even when
there is no animated stop link (VA 0x529080). A following move can start
on the same substep. If the actor is already in range and skips that move,
the final turn still checks the pending motion queue before testing its
heading. This can hold an already aligned final turn until the next
substep, even if the Ready entry completes after this check. In the
Misshapen Mite retake, the body held its pose for that substep, registered
the sticky target with a synchronous sample, and applied the first
correction on the following substep.

Starting the move node chooses raw forward/backward and hold from the
current distance again (VA 0x52A610). It latches speed and away direction.
On later move ticks (VA 0x52A990), the actor steers with an auxiliary turn
only when no motions are pending. It drops that turn inside the
inclusive +/-20 degree steering band. It uses right below 180, left
otherwise. A direction change starts the replacement turn command.

`GetCurrentDistance` (VA 0x529DC0) measures the 3D origin-to-origin
distance, or the cylinder form (VA 0x5AA8A0). The latter subtracts both
radii from 3D origin distance and separately subtracts the lower
cylinder's height from vertical separation. If vertically overlapping
and radially separated, return the radial gap; if separated vertically
and radially, return the length of the two gaps. If only vertically
separated return that gap. If both overlap return the negative length
of the two penetrations.

Progress is accepted for the first second after the previous baseline
and then requires 0.25 units per second in the chosen direction from
both previous and original distances (VA 0x529D00). The previous
baseline advances when that interval passes even if the original rate
fails. A failed tick increments the stall counter only when the actor
is neither interpolating nor waiting on motions. It does not also
evaluate arrival or fail distance. A successful tick resets the stall
counter. It finishes when the distance is at most the desired distance
towards, or at least the minimum away, before checking whether the
distance travelled from the start strictly exceeds the fail distance.
An active object move can request an updated prediction quantum when
the actor's speed exceeds 0.1 and distance/speed differs from the
current quantum by more than one second.

On arrival, retail stops the forward command and clears the active
auxiliary turn before trying to start the next node (VAs `0x52ABD5`,
`0x52ABF2`, `0x52ABFF`). The final turn checks pending motions after
those stops (VA `0x52A7C3`). A pending forward stop link leaves the
turn lane clear until the link completes. A stop whose motions have
already completed lets the final turn start on the arrival substep.
The same pending-motion query covers player and remote objects. It
includes cycle and style links as well as actions.
Player prediction consults that full queue for a turn following a move
stop. The initial TurnTo admission uses its existing action gate.
In the v3 patrol capture, actor 0x80005325 shows Ready and the forward
stop link with zero auxiliary motion at publications 42789, 44479 and
44993.

Completion stops the active lanes and requests a complete stop. It
clears a resolved target and can emit a sticky attachment on success.
Cancellation (VA 0x52A540) clears the queued nodes, cleans up and
stops. The core exposes the reason to its caller (target unavailable
0x38, target lost 0x37 and fail distance 0x3D). It does not impose an
extra failure threshold on the accumulated stall count.

## Interaction turns and the Run modifier

Stock's character-scoped Run as Default Movement is PlayerOption 10
(primary PlayerModule bit 0x400). The default getter returns true.
Stock reads the saved value for held movement. With option 10 on, bare
A/D uses Run and holding the gait modifier uses Walk. With it off, those
roles reverse. A stock Rithwic control at 30 and 60 client updates per
second confirmed the interpreter changes between hold keys 1 and 2 in
both directions. The option uses the normal deferred PlayerModule save;
both native views share the loaded character value.

The motion interpreter starts with no active hold key. When the movement
request leaves the hold key inherited, the turn uses the interpreter's
current hold key at dispatch. The default gait by itself leaves the initial
hold key clear. Manual locomotion or a gait-modifier change sets the hold
key. The stock fixture retained Run after A was released, used Walk while
Shift was held, and restored Run on Shift release. Each subsequent
automatic turn inherited that value. The left turn uses the right-turn motion and
reverses its rate. Run multiplies that signed rate by 1.5. The motion
sequence contributes the turn's angular velocity and clip playback rate
from the DAT motion table. The node above chooses direction and closes the
last step at the requested heading.

In the Rithwic Apprentice Fletcher fixture, stock sent the normal Use
action before receiving TurnToObject for the player. The server requested
speed 1 and the actor turned in place at about 86 deg/s. The 90- and
180-degree cases both used clip 0x0300038C at 30 fps, reversing the clip on
the left turn. At this scale, the heading samples are consistent with a
constant angular rate until the last step. The camera followed behind the
body's heading and continued settling after the body stopped.

From the same stock character, holding A or D in Run used 45 fps on that
clip, and Walk used 30 fps. The actor's rotation and clip rate changed
together. Compare the body's heading and the rendered camera separately
when checking a turn's duration.

The matched Shoushi Give to a player also sent the standard inventory
request before TurnToObject. The stock client was running in simulation
mode with the Remastered inventory attached. Its interpreter had Run
active before the Give and retained it through the turn. The same
speed-1 server turn played the clip at 45 fps and rotated at about
129 deg/s. The actor's origin remained fixed. A speed-1 server request
can therefore yield either turn rate, depending on the interpreter's
hold key when the motion is dispatched.
