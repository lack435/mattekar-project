# Local player movement and the physics clock

## Clock and input phase

`CPhysics::UseTime` (VA 0x50A420) subtracts its previous global update
time from `Timer::cur_time`. A negative delta replaces the previous time
and skips the update. A positive delta below the global interval skips
without advancing that time. The interval is the double 1/30 second
(initializer at VA 0x6FC1E0). At or above the interval the loop updates
each registered object at the current clock and then records that clock.
It does not subdivide elapsed time into 1/30-second slices.

Each object's update uses its own clock and 1/5-second upper quantum,
with the remainder rules in [object-update.md](object-update.md). Keep
the global gate separate from object update time, which can also change
on placement. Together they explain repeated player positions at
successive diagnostic publications.

The bridge publishes after simulation and records the subsequent drive
calls in order, even when they share the frame's timestamp. Apply the
drive calls after advancing the frame with that timestamp. The stage 3
v1 observation includes the publication clock. It omits physics clock
updates that occur between publications and does not preserve the clock
read at the update. For example, the tavern publications at 482157 and
482159 are 29.5105 ms apart and both show a new grounded step. Replay
can gate on the publication clock but cannot recover the physics times
from these records. Raw message watermarks describe queue admission,
with dispatch potentially later.

Scripted path playback supplies the movement mask and optional heading
before ordinary input suppression, including during free-camera capture.
The script already sets the desired run bit. The retail backend sends the
mask and steering flag through its input mailbox. The native backend sends
the same movement mask and optional heading through its session input. On
stop, the input source releases held movement and waits for physical keys
to be released before handing control back.

## Return from server movement

`ACCmdInterp::SetMotion` (VA 0x58C140) dispatches the keyboard movement
command (VA 0x6B45D0). Before applying a press,
`CommandInterpreter::TakeControlFromServer` (VA 0x6B4210) clears server
control when autonomy is enabled and the command interpreter allows it.
It marks physics autonomous, stops the current motion and interpolation,
then reapplies the command interpreter's hold-run state before the new
command. The hold-run call (VA 0x6B4310) uses the exclusive OR of the
keyboard hold and the player module's ToggleRun bit (primary options
0x400, VA 0x5D3DA0).

The bridge's HoldRun call goes directly to the motion interpreter
(VA 0x529780). It never changes the command interpreter's keyboard hold.
With the bridge as the movement input producer, that keyboard hold is
released, so a server-to-local command restores ToggleRun. The following
bridge HoldRun call can change the effective interpreter hold again.
The interpreter changes the hold key and reapplies its existing raw lanes
(VA 0x5293F0). A stand-alone hold change leaves a latched command intact.
Applying a heading through `CPhysicsObj::set_heading` (VA 0x514C60)
only changes the frame and can occur between those two calls.

The capture may start publishing drive calls long after the raw message
ring began. An accepted autonomous movement message in that backlog
records local control for initialization. The shadow does not execute
the echoed commands on the local player (VA 0x50A1ED..0x50A1FE).
In the mansion patrol startup sample, the player's interpreted forward
lane still holds BackhandMed (0x1000005F) with the SwordCombat style
(0x8000003E). Its cyclic clip is already the style's Ready loop. The
startup replay restores this settled state from the captured snapshot.
It uses the motion table to validate the cycle before seeding its cursor.

## From gait to transition

The Run skill and load produce the float rate described in
[motion-interpretation.md](motion-interpretation.md). That rate scales
the promoted RunForward command. `CMotionInterp::get_state_velocity`
(VA 0x528960) calculates sidestep, walk, or run velocity with constants
1.25, 3.12, and 4 respectively and clamps the combined magnitude to four
times the queried run rate. The leave-ground routine (VA 0x528CD0)
uses that velocity for a jump.

Grounded movement uses the part array's root offset for the elapsed
physics step (VA 0x513730). Scale its translation by object scale,
apply the position manager's adjustment, combine with the current frame,
then add inertia before submitting the target to the sphere transition
(VA 0x5161B0). The ordinary step-up, step-down, and cell membership
rules are in [sphere-transition.md](sphere-transition.md).

In the recorded Holtburg approach, frame 482172 crosses the outdoor
cell boundary from 0xA9B4001A to 0xA9B40022. Frame 482216 moves from
the entry cell 0xA9B40165 into 0xA9B40163. Both crossings retain
walkable support and the same origin height. The transition matches
both recorded steps when given the adjacent observed positions.
The full replay already differs on the approach to the first boundary.
