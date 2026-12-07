# Local server-interpreted combat movement

The server-controlled player path accepts an interpreted MovementData block
from UpdateMotion (0xF74C) or a combined position and movement update.
Instance, movement and server-control stamps gate acceptance as described
in [motion messages](motion-messages.md). The local interpreter consumes
the accepted state at dispatch time.

## Forward command

Retail expands each present u16 interpreted motion index through the
command table at VA 0x7C8190 while unpacking the state (VA 0x51FF10).
The outer movement style uses the identical table at VA 0x7C8AF0.
The command table entries contain both the compact index and the command
category and attributes. The absent forward field defaults to Ready
(0x41000003). Valid forward indices include moving commands, Ready and
combat commands. For example, 0x005F expands to 0x1000005F (BackhandMed),
and 0x003E expands to 0x8000003E (SwordCombat style). The core uses its
shared compact command lookup and defaults to Ready for an index outside
the known table.

The interpreter cancels MoveTo, copies the interpreted lanes and applies
them (VAs 0x5295D0 and 0x529210). The forward command and its speed go
to the current style's motion table. An action-category command can
appear directly in the forward field with an empty action list. The
selector appends the action's link and puts the cursor at the link's
initial bound when there is no preceding link. The next physics tick
advances the cursor and applies its motion. Each newly accepted
interpreted update dispatches its forward action, including a repeat
of the last command and speed (VA 0x528F70). Physics advances the queued
action between dispatches. See
[animation sequence](animation-sequence.md) and
[SmartBox event ordering](physics-shadow-comparison.md).

An interpreted attack can arrive while the old TurnToObject is still
rotating the player. Cancelling that move must update the sequence before
selecting the forward action. Some turn cycles have no transition into
the attack, even though the ready cycle has one. The same ordering applies
to a translating MoveToObject. An action takes its return cycle from the
selector's current substate, so stopping the controller alone can leave
the approach's RunForward loop under the action. Apply the cancellation's
stop to the motion selector before selecting the interpreted lanes. Keep
the authored stop and action links and let them complete normally.

In a standalone native Shoushi control, two of eight lethal Short Sword swings received a
BackhandMed update during the turn. The former ordering switched to
sword Ready with no queued swing, even though the server reported the kill
about 228 ms after the attack motion. The paired rendered stock pack
played the swing before each of ten kills, including four
where the previous sample still showed the turn cycle.

In the Tufa Skulker pack, stock received a server MoveToObject followed
by a sticky BackhandMed in SwordCombat, with forward speed 2.0. The
last swing clip (`0x03000438`) gave way to SwordCombat Ready
(`0x0300043D`) after the kill. Auto Target selected another Skulker. The
player moved 0.283 m within 5.27 s of the death notice and stopped, with
no subsequent attack or approach. The broken native run received the same
forms and rates, but queued combat RunForward (`0x03000002`, 202.5 fps)
as the swing's cyclic tail. It travelled 92.878 m in the same window even
though the MoveTo was inactive and AttackDone had arrived. Fixing the
stop ordering addresses the remaining cyclic motion without manipulating
velocity or binding locomotion to the kill notice or Auto Target.

## Run-hold change during a forward action

`set_hold_run` (VA 0x529780) changes the raw hold key and reapplies the
current movement on a Run press or release. `apply_current_movement`
(VA 0x529480) chooses the interpreted lanes while movement is under
server control. It dispatches the retained interpreted forward command
and its original speed through the same animation selector. An action
in that lane appends its link even when another instance is playing.
The active cursor stays on its current link until physics crosses the
link boundary, then the time overrun advances the queued link.

The player core handles the same edge from the recorded HoldRun input
and the native live input state. A Run-only edge during a server
interpreted forward action retains that action's authority. A new
directional or jump command can still take local control on the same
input update. The refresh uses the current interpreted lanes and
keeps the existing sticky target.

In the v3 dungeon-combat capture, the last BackhandMed UpdateMotion is
message 1451. The Run press follows publication 37780, when clip
0x03000438 is already at frame 43.6760717. At publication 37786 the
previous cursor 47.9608322 crosses frame 48 at 33.75 fps and contributes
1.7360589 frames to the queued BackhandMed link. The position and
support remain continuous across the boundary.

## Sticky target

Movement unpack cancels the old MoveTo and clears the previous sticky
target before applying the new state (VA 0x525040 calls VAs 0x510CC0 and
0x50F5B0). This includes a new MoveTo or TurnTo command. For interpreted
movement, bit 0x0100 carries a u32 target ID
after the aligned state. Retail installs a nonzero target after selecting
movement (VA 0x525189). An omitted field, zero ID or missing object leaves
the mover unbound. The target lookup uses the object's immediate parent
when attached and takes radius and height from that object's part array
(VA 0x5132E0). A new target subscription immediately delivers the
target's position (VA 0x51B360). Each sticky substep prefers the target's
current physics pose and falls back to the last target sample
(VA 0x556050). The core has a resolved shadow pose for resident actors.
When only a wire position is available, it supplies the initial target
sample. The actual offset follows the usual
[sticky offset rules](object-update.md).

An action completion releases the sticky target at the end of the motion
substep. Retail processes animation hooks after computing that step's
frame; the action's MotionDone (VA 0x528AD0) calls UnStick (VAs 0x50F5B0,
0x556020) before a subsequent step can track the target. The actor keeps
its realized heading. Grounding changes can remove pending action links
(VAs 0x5296D0, 0x529710, 0x51CAD0). The resulting unsuccessful
MotionDone follows the same release path, since the interpreter checks
the pending command's action bit without testing the completion status.
In the Rithwic test a turn put the actor 62.6 deg
off the creature, then melee brought it back to the creature's heading.
MotionDone released the target about 0.56 s after binding and just before
AttackDone 0x36. The viewer settled to the realized heading with no return
to its pre-attack direction.

A turn press during the swing still reaches the command interpreter.
Local takeover stops MoveTo and resets the movement lanes (VAs 0x6B4210,
0x528A50), and MovePlayer accepts the turn (VA 0x6B4E80). The pending
action retains its sticky target and continues to set the heading until
MotionDone. A turn released before then leaves no residual turn. A turn
still held after release takes effect on the subsequent motion step.

A target's accepted DeleteObject (0xF747) also releases the matching
sticky target. Retail's object exit (VA 0x515960) sends an ExitWorld target
update through the target manager (VA 0x51B290). The sticky manager
(VA 0x5563A0) clears the target and cancels any pending MoveTo immediately.
The active action link continues to its normal MotionDone. The core uses
the shadow state's accepted deletion indication so a stale instance's
delete cannot clear the current target. Physics keeps the realized
heading instead of falling back to an earlier sample of the removed object.

In the v3 dungeon-combat capture, queue 10 message 1364 first changes
playback at frame 37167. Its interpreted forward is 0x005F at speed
0.9375 in style 0x003E, with no action rows and sticky ID 0x80003AD7.
Retail starts clip 0x03000438 at cursor zero. The transition first
changes position at frame 37169, from cell 0x016201C7 into 0x016201BE.
