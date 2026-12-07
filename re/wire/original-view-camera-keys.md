# Original View held camera keys

This describes the installed retail camera in metres. The stock tuples below
use (right, forward, up). Native stores the same offsets in Unreal local
order (forward, right, up), so stock (X, Y, Z) maps to native (Y, X, Z).
For example, the stock default offset (0, -2.75, 0.825) is stored as
(-2.75, 0, 0.825) in native. The viewer realization, collision, and
realized-history blend are shared with
[right-drag](original-view-right-drag.md#resolve-the-view).

## Dispatch and clocks

The action handler at `0x456060` sends actions `0x35` and `0x36` to the left
and right camera rotation callbacks. Actions `0x37` and `0x38` raise and
lower the camera. The alternate camera input map binds its arrow keys to these
same actions. Keyboard rotation passes the camera-only flag even with the
mouse-turning preference enabled.

The press applies the step immediately and records the direction to repeat.
The CameraSet update at `0x458C00` repeats rotation, then zoom, then elevation,
in that order. Its first check reads mouse-look through CommandInterpreter
vtable slot `0xD4`. The installed client resolves that slot to the mouse-look
getter at `0x58C9E0`. While mouse-look is active, this update leaves all three
held directions, their clocks, and current player-rig opacity alone. Direct
press and release callbacks still run, including alternate-map arrows.
The camera manager still blends and realizes its target. On the first repeat
after mouse-look, the action uses the original clock if it is still held.

The callbacks for rotation and elevation keep separate
binary64 clocks. Seed an unset clock to `now - 1 / frame_rate`, using the
[same frame-rate estimate as zoom](original-view-camera-modes.md#zoom-commands).
Reject clock deltas below binary32 `0.0002` seconds. The accepted Follow
step's extent is the elapsed time times the saved camera adjustment speed.
Each axis has its own clock even when the two presses land on the same game
frame.

Left and right are mutually exclusive in CameraSet. The rotation stop callback
clears both directions and the rotation clock. Raise and lower are mutually
exclusive, and their stop callbacks clear their own direction and the shared
elevation clock. They do not synthesize another press. After release the
target stops moving. Any continued motion comes from the viewer reaching the
stationary target with the existing position and rotation blend.

## Rotation

Rotation at `0x458430` exits a temporary view before applying a qualified
step. In Follow, rotate the horizontal offset by the extent times the binary32
radian constant `0x3E0EFA35` (8 degrees). Right applies positive rotation
to the stock X/Y vector and negative local yaw to the native X/Y vector.
Left reverses those signs. Store both transformed components as binary32.
Keep Z and the active stiffness pair. Update the rotate clock, restore
straight-ahead local aim, and derive the target flags from the new offset.

In-head rotation instead requests ordinary player heading, eight degrees
clockwise on right or counterclockwise on left in the client's heading
convention (subtract on right, add on left, wrap to 360). The turn runs through
ordinary player movement and stops at that absolute heading. In the 100 ms
stock case with mouse turning off, an admitted one-frame reversal advances
about 5.730 degrees during the turn and settles at exactly eight degrees.
Releasing the key ends repeats and lets the current request settle. The
camera offset and rotate clock retain their previous values.

Native input dispatches the press immediately and keeps that heading target
through the rest of the input frame. The transport can advance the player
before the held-key pass, so dispatching a second relative request in the same
frame would add a body substep to the desired heading. A held repeat in a
later input frame reads the current player heading, including an in-progress
turn. Follow offset steps keep their own clock and repeat independently of
the heading-request gate.

## Elevation

Raise at `0x457AA0` and lower at `0x457E10` claim their respective direction
before the clock check. In Follow, apply an eight-degree elevation change
times the extent. The mouse-turning preference quarters the extent. Preserve
the current radius and horizontal bearing and round the new offset components
to binary32. Advance the elevation clock before validating the candidate.

- Raise rejects a change across either horizontal axis from a nonzero side.
  An accepted step above Z = -1.8 m restores saved stiffness to both channels.
- Lower rejects a negative-Z candidate with horizontal radius below 1.2 m.
  An accepted step at or below Z = -1.8 m makes both channels immediate.

Such a rejection keeps the complete previous offset. Either accepted Follow
step restores straight-ahead local aim and derives the new target flags.

In-head raise subtracts 0.2 from aim Z, and lower adds 0.2. Clamp the component
to [-0.8, 0.8], then normalize the new direction. Keep the canonical eye
offset and do not advance the elevation clock.

In a temporary view, elevation edits the offset's forward component
directly (stock Y, native X). Raise subtracts 0.2 m when that component is
at least -9.8 m. Lower adds 0.2 m when it is at most 0.8 m. Neither changes
the saved base viewpoint, aim, stiffness, or elevation clock.

## Stock callback witness

The Rithwic hidden simulation took 30 edges across Follow, LookDown and
In-head. It recorded 647 rotation and elevation callbacks and the paired
viewer updates. The independent callback replay matched both held states and
timestamps exactly. Its largest offset error was 0.000001 m, and its largest
unit-aim vector error was 0.0000001. The concurrent Follow rotation and lower
sequence confirmed independent clocks. Capturing the keyboard callbacks did
not start mouse-look.
