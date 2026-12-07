# Remote locomotion in the physics shadow

[MovementData](motion-messages.md#movementdata) contains either an interpreted
snapshot or a request for the [MoveTo manager](move-to.md). If the compact
outer style differs, dispatch that style as a single motion command
(VAs `0x525117`, `0x52512C`, `0x529A65`). It selects the authored style links
without redispatching the old forward, sidestep or turn commands. For a
snapshot, then apply the interpreted style and lanes from the inner state
(VAs `0x52517C`, `0x5295D0`, `0x529210`). The forward and auxiliary lanes
remain independent: a turn can publish Ready (index 3) with TurnRight (index
13), including when a left turn is represented as TurnRight with a negative
rate (VAs `0x525040`, `0x5295D0`, `0x528C20`).

Each accepted interpreted snapshot copies its movement lanes and reapplies
movement before processing its separate stamped action list (VAs
`0x5295D0`, `0x529210`). A forward-lane action can queue a new link
when the same command and speed were already stored. The movement
stamp gates the snapshot. Action stamps only gate the action list.
Style dispatch on its own does not replay the previous forward action.
When a packet changes style and carries a forward action, dispatch the
action once from the inner state. The dungeon combat capture first
exposes repeated snapshot dispatch at publication 36706.

Movement unpack cancels the previous MoveTo or TurnTo and removes the sticky
target before applying the style or dispatching the new form. It leaves the
position interpolation queue intact (VAs `0x525060`, `0x525068`,
`0x555E00`). A teleport cancels the move and clears interpolation and sticky
state through the [position correction path](object-update.md#server-corrections-for-remote-objects).

MoveTo writes its packet run rate into the interpreter before starting
motion. Turn and move lanes go through normal direction and hold-key
adjustment; for a remote weenie the fallback rate is the one supplied by
MoveTo. An interpreted RunForward snapshot also sets that fallback from
its forward speed. Interpolation uses twice the interpreter maximum,
4 times its run rate, or the current interpreted RunForward speed times
4 when the adjusted query is selected. The interpreter's speed factor
defaults to 1. With no interpreter the interpolation manager uses its
7.5 m/s fallback (VAs `0x5251EC`, `0x525258`, `0x529C20`,
`0x529210`, `0x5288C0`, `0x528910`, `0x529810`, `0x556950`).

`CPhysics::UseTime` (VA `0x50A420`) gates the whole world update on the
same 1/30-second interval, including both the player and remote objects.
Newly created objects can be placed by the message handler between ticks
(VA `0x454D20`).
Within each active object's substep, commit the pose and contact, sample
targets, and run `MovementManager::UseTime` before the position manager's
end-of-step processing (VAs `0x516489`, `0x516498`, `0x5164B3`).
MoveTo uses contact, independently of walkability. A turn waits for the
interpreter's pending motion queue, which includes cycle and style links
as well as actions (VAs `0x52B390`, `0x52A7A0`, `0x528BF0`).
A complete stop clears modifiers and returns the motion table to its
style's default cycle, including any required link. It queues a Ready
completion even when no link is needed. MoveToPosition and MoveToObject
request this stop before starting their first turn (VAs `0x52AE50`,
`0x52A290`). The StopCompletely dispatcher calls the interpreter
at VA `0x529B2D`, then checks completed motions at VA `0x529B37`.
The completion check (VA `0x510900`) drains completed motions from the
front of the queue without advancing animation. TurnToObject and
TurnToHeading use the same stop path when their StopBeforeTurn flag is set
(VAs `0x52A3E0`, `0x52B240`). An initial turn can
start in the same message when that drain leaves no pending motion.
A pending link blocks the turn until the link completes. Substeps also
drain zero-link completions after MoveTo advances (VAs
`0x524AD0`, `0x51CBE0`, `0x51CB00`).

In the v3 patrol recording, MoveToPosition messages 2345-2348 carry
consecutive movement and server-control stamps. All four are admitted
at one clock between world ticks 6865 and 6866. Apply their stop and
pending-motion checks in FIFO order, without advancing physics between
messages. The NPC already has reverse turn clip 0x0300038C before the
burst. Publication 41176 shows the same clip restarted at its reverse
bound, with the previous origin and contact.

Resolved object moves take the target's radius and height from its Setup
and track its parent when attached. Sticky targeting instead takes the
top-level object's radius. Target notifications sample the committed pose
and cached displacement velocity, with a zero initial lookahead for object
moves. The periodic check runs at half-second intervals and sends an update
when the projected target moves outside the half-metre notification radius.
A motion action that completes removes sticky targeting (VAs `0x513360`,
`0x5132E0`, `0x51B180`, `0x51B5C0`, `0x528AD0`, `0x52A290`).
Turn overshoot snaps the heading while preserving the rest of the frame
(VA `0x514C60`).

## Walkability edges

For a placed remote actor with gravity and a creature movement
interpreter, changing the walkable bit dispatches LeaveGround or
HitGround. During a physics substep the new frame and contact are already
installed when the callback runs, ahead of the movement manager's
periodic update. Collision response runs after the callback, so a
surface at the edge can reflect the new launch velocity in the same
sweep (VAs `0x511DE0`, `0x515280`, `0x524F00`, `0x524F20`,
`0x5296D0`, `0x529710`). A steep contact can be present on an
unwalkable frame. An unresolved cell or an initial animation sample
does not establish a preceding supported substep.
For wire objects with a weenie, the interpreter checks item type
bit `0x10` (VA `0x58D220`).
Teleport cancels the old route before placing the object (VA
`0x5159D0`). A teleport ends the old launch episode. It cannot
launch from the previous movement lanes or restart the cancelled
route. A supported destination can reselect the remaining movement
lanes if the previous playback was airborne.

On leaving support, derive the local velocity from the interpreted
lanes. SidestepRight contributes X at 1.25 times its rate. WalkForward
and RunForward contribute Y at 3.12 and 4 times their rates respectively.
Cap the horizontal magnitude at four times the resolved run rate. An
ordinary walk-off has zero jump extent and thus zero initial vertical
speed. When each component is smaller than 0.0002 m/s in magnitude,
retain the previous physics velocity. Transform the launch velocity
with the committed frame and use it for the next substep (VAs
`0x528960`, `0x528CD0`, `0x5286B0`, `0x511FA0`).

Both callbacks remove pending animation links and reapply the current
interpreted state. Without walkable contact, a ground-only forward
command selects Falling (index 0x15) at rate 1 and skips sidestep
dispatch. Turn dispatch still runs. Dead and Falling are valid
forward commands in air. The interpreted lanes remain available to
publish and reapply on landing (VAs `0x528E50`, `0x529210`). After
the interpreter reapplies them, HitGround lets an active MoveTo
manager begin its current node from the newly supported pose (VA
`0x52A980`).

In the v3 patrol capture, creature 0x80005338 loses support at
publication 42739, at the same committed position in retail and replay.
Retail still reports RunForward with TurnRight while the motion table
starts clip 0x03000007 at its first frame. The subsequent physics
publication shows both forward travel and vertical drop. Creature
0x8000532F shows the same edge at publication 42961 with no turn lane.

## Capture timing

The stage 3 captures contain publication times. Apparition frame 504200
still shows Ready plus TurnRight, and frame 504201 shows RunForward at the
same published origin. The Blood Shreth correction before frame 491113
is an UpdatePosition to cell `0x016201DB`; the actor is still turning.
The correction supplies translation while retaining the heading
(VA `0x556B15`). The retail turn cursor advances 1.047897935 frames at
30 fps across that update. The implied 0.034929931-second step at twice
the run-rate maximum accounts for the observed 0.499 m displacement.
The motion and correction paths consume physics substeps, so treat a
step boundary inferred from publication times as provisional until the
recorder reports the physics clock.

The raw stream in the patrol capture starts before the first physics
publication, and the Apparition is already walking at that first frame.
Advancing through distinct packet times in that prelude reproduces the
cell, contact, forward command, and auxiliary turn at frame 504200.
The remaining Y difference is 43.5 mm. The captured retail row held the
correction from message 42042, while replay had also consumed the next
correction at message 42046 before its next inferred step.

## Startup during a link

In the v3 projectile capture, movement 18908 changes the outer and inner
styles from 0x3D to 0x3C and replaces Sleeping (index 0x14) with Ready
(index 3). The style command queues the prior substate's exit and the
style transition. Retail then reaches the new Ready loop 0x030007AB after
links 0x03000383 and 0x030005DE. Redispatching Sleeping between the two
packet phases appends an extra reverse 0x03000383 before that loop. A
startup sample can resume the already selected queue, including its
current link cursor, without changing the packet's selection order.

The APSC v3 startup sample is taken after the object's last completed
update. In the mansion patrol window, two creatures had already acted on
an interpreted style change from 0x3D to 0x41. Both had animation
0x03000473 running at -30 fps, at frame 21.052. The sampled motion state
was Ready in style 0x41. The first scored update advanced the cursor
backward and applied the corresponding reversed root frames. A default
Ready cycle has no such movement.

If the raw history selects this link while the core has no resolved
cell, replay retains the queued sequence as a candidate. It restores
the candidate at startup only when the recorded clip, playback rate,
frame range, cell, style and movement lanes agree. The startup sample
supplies the origin and support while the accepted position messages
supply the orientation. Without a matching candidate, replay uses its
ordinary placement and motion reconstruction. Later observations are
used for comparison only.
