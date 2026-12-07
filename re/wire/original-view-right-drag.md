# Retail right-drag camera

This describes retail coordinates, with local +Y forward and +Z up. Convert
coordinate axes at the UE boundary. Validate the native port against the
stock input and viewer callbacks described below.

## State and clocks

| Owner | State |
| --- | --- |
| Input poll | Current and previous client cursor position, mouse-look capture, last nonzero input time. |
| Mouse filter | Previous filtered X and Y, previous filter time, consecutive nonzero count for each axis. |
| Camera controls | Viewer offset vector from the eye pivot, aim vector, target flags, mode, horizontal and vertical adjustment clocks, last movement report time. |
| Player motion | Held mouse-look steering mode, current signed turn motion and rate, the ordinary run/walk hold and translation commands. |
| Camera manager | Last update time, translation and rotation stiffness, sought pose, previously realized viewer pose and cell. |

The input poll, player physics callback, and viewer realization have separate
boundaries. The input poll supplies one difference between cursor positions per
poll, after collecting device data. The camera manager's elapsed time is from
its own last update on the game clock. Physics admits an update when at least
1/30 s has elapsed. The mouse filter uses a local timer for its blend window.
Adjustment clocks use the game clock. Their first step is seeded with the
reciprocal of the current renderer frame-rate estimate.

## Press, sample, and release

- The stock world right-button route (`0x4E6390`, `0x4E64B0`) enters and leaves
  mouse-look when the mouse-turn option is set. The alternate camera control
  enters mouse-look on press and ends it on release, even with that option
  off. The world right-button release takes the examine route with mouse
  turning disabled when no other world gesture owns it.
- Entering mouse-look switches the capture/input mode, sets the steering hold
  when enabled, resets both qualification counters, and starts the 0.2 s
  idle window. The filter history is separate. On release the capture ends and
  the interpreter stops the mouse turn. The camera retains its offset and aim.
  The ordinary camera update continues from the latest realized viewer toward
  the same target.
- While held, `0x68A830` emits one signed `(dx, dy)` if the cursor moved and
  records the game time. After dispatch it recenters and uses that center as
  the next baseline. A poll with no movement emits nothing unless more than
  0.2 s has elapsed since the last input event. After that it dispatches zero
  until motion resumes. With steering enabled the zero sample stops the
  current mouse turn before filtering.
- Filter each component at `0x457650`. At or within 0.25 s, mix the previous filtered
  component into the new count with weight `smoothing / 2`. Outside the window
  use the current count. Store the resulting floats and this filter time.
- Multiply the filtered sample by `sensitivity / 15`. The factory sensitivity
  is 0.25 and smoothing is zero. Inversion negates both axes. A zero component
  resets its own counter. A nonzero component increments its counter and
  reaches the camera on its sixth and subsequent consecutive samples. The
  horizontal operation runs first when both components qualify. The installed
  client accepts fractional extents. With sensitivity 0.25 and smoothing zero,
  six (24, 24) samples qualified both axes and the sixth changed the Follow
  elevation by 0.8 degrees with steering enabled.

## Apply a qualified component

For Follow, the control uses the absolute qualified component as the extent.
An extent exactly equal to `1.0` selects the time-based adjustment path.
Other extents are already the per-call quantity. The time-based quantity is
`elapsed_seconds * Camera.AdjustmentSpeed`, default 40. An adjustment needs
at least 0.0002 s on its own clock. The one-shot action normally clears that
clock after applying, while the early rejection paths have to be checked at
the limits. Horizontal and vertical adjustment have independent clocks.

### Horizontal

With steering active, Follow's positive X requests TurnLeft and negative X
requests TurnRight. For magnitude below 0.02, stop the mouse turn. Otherwise
request the interpreter's turn motion with rate `min(2 * extent, 1.5)` after
resolving the unit-extent case. Use the ordinary movement interpreter so the
run/walk hold and in-progress forward or side movement still apply. The mouse
path requests a movement report when its previous report is more than 0.5 s
old. It also reports the hold transitions. Do not apply the pointer to player
heading as a direct yaw assignment.

With steering disabled, a qualified Follow sample rotates the horizontal
viewer offset around the eye pivot by eight degrees times the effective
extent. The local Z and total radius are retained. Restore straight-ahead
local aim and derive the target flags from the resulting offset. The
in-head mode reverses the horizontal direction. Without steering it requests
a player heading eight degrees away from the current heading in the sample's
direction. The ordinary turn-to-heading motion may still be completing when
the next sample replaces its target.

### Vertical

In Follow, preserve the current radius and azimuth of the viewer offset. Change
its elevation by eight degrees times the effective extent, with one quarter of
that extent when mouse steering is enabled. A positive sample lowers the
offset and a negative sample raises it. Reconstruct the vector on the sphere.
The raise path rejects a change that crosses either horizontal axis from its
nonzero side. The lower path rejects a candidate with negative Z and
horizontal radius below 1.2 m. A rejected step retains the entire previous
offset. These are offset-dependent limits. The accepted lower path sets full
stiffness at or below Z = -1.8 m. Accepted raises above that height restore the
configured stiffness. An accepted step restores straight-ahead local aim and
recomputes target flags.

In head, change the aim vector's Z by one signed 0.2 step per qualified sample,
clamp that component to [-0.8, 0.8], and normalize the result. The step is
independent of the magnitude. It leaves player heading unchanged.

## Resolve the view

1. Input samples and the movement interpreter update control targets. The
   local player's physics update advances the pose before the camera callback.
2. The camera manager resolves the eye pivot and aim from the new player
   frame and the current target flags. Without a separate object target, it
   may project forward onto the movement plane before applying the local aim.
   The existing [retail camera spec](original-view-camera.md) describes the
   five-sample velocity history and contact plane. For Follow, an offset with
   X in [-1, 1] and Y behind zero permits slope alignment. In that range the
   forward-direction flag needs Y behind -0.5 m and Z at least -0.5 m. The
   camera aims at the pivot when the offset is outside the slope-aligned
   range or Z is outside [-0.5, 0.75] m. Rotate the offset in the resolved aim
   frame, then compute the view rotation from the aim or from eye to pivot.
3. Interpolate once from the **previously realized** viewer to the new target
   origin and rotation. Each channel uses `min(1, 10 * stiffness * dt)` and
   snaps at stiffness greater than `1 - 0.0002`. Blend origin linearly and
   rotation along the shortest quaternion arc. When one minus the absolute
   endpoint dot product is less than 0.0002, use the sign-corrected linear
   quaternion blend. When both channels blend and
   the result moves less than 0.0004 m with all quaternion component changes
   below 0.0002, keep the previous viewer. The callback writes the sought pose.
4. Viewer realization resolves the sought pose with the existing 0.30 m
   retail transition sphere and publishes position, rotation, and cell.
   The next camera callback starts from that realized pose. A render update
   that reuses a player physics sample does not integrate stiffness again.

Native sends player-relative camera controls to the movement worker. For
Follow and in-head, the worker resolves the target from the current player
step, uses the previous realized pose, and publishes the new player and
viewer in one snapshot. Reusing controls when a render frame is skipped
does not skip the camera update. An explicit view change invalidates old
controls and poses through their view generation and teleport stamp.

The same camera manager and preferences apply while held and after release.
The input filter, movement interpreter and pose interpolation explain their
different visible phases. The native port should replace the gesture's fixed
hold/release easing and scalar pitch clamp with this control and pose path.

## Installed-client evidence

A stock logical-delivery take with stiffness 0.95 and adjustment speed 50
sent twelve (96, 24) samples with steering disabled. Seven samples changed
the offset. The realized yaw changed by about 80.7 degrees by release and
89.6 degrees at the end of the recorded tail, while player heading stayed
fixed. This take exercised the camera handler and viewer realization through
the installed client.

A visible stock Follow take used steering and inversion, sensitivity 0.70,
zero smoothing, stiffness 0.95, and adjustment speed 50. It recorded a
physical press, one nonzero callback per delivered move across 18 moves, and
one release. X qualified on move six. Y qualified independently on move 15,
the sixth move with vertical counts. The first of 30 idle zeros came 201.4 ms
after the last motion. At release camera yaw had changed 79.5 degrees and
player heading 80.2 degrees. At one second after release camera yaw had
reached 80.2 degrees and player heading held. This take also changed realized
horizontal radius from 1.31 m to 2.72 m while turning through the scene.

At factory settings with steering off, holding the alternate camera key
produced one press and one release 1.42 s later. Eighteen nonzero samples
turned the camera about 19.3 degrees by release and 21.1 degrees after it
settled. Player heading held. The sought and realized poses agreed throughout
this take. A physical right-button drag at the same settings produced no
mouse-look arm, samples, or meaningful camera turn.

## Matched trace checks

- Repeat the actual right-button route with factory settings, recording the
  button transitions, timestamp, effective cursor delta per poll, and whether
  the initial sample is already centered. Compare the sixth-sample behavior
  to the earlier direct handler take. Check exact-zero axis behavior, idle
  stop, and the first step after reentry into mouse-look.
- Log unmodified deltas, qualified extents, active adjustment and stiffness,
  player heading, target offset, sought and realized viewer transforms, and
  the ordinals of input polls and physics callbacks. Read the unit-extent
  control and pitch limits with small as well as large packets, since rejected
  samples can leave the action clock set. Confirm which clock drives first
  step timing under hidden sim-only operation.
- Validate horizontal, vertical and diagonal sequences while stationary and
  while moving, slow and fast, with inversion varied. Exercise factory and
  non-default stiffness and adjustment speed, plus release before and after
  the idle timeout and both Follow pitch limits. Include at least two input
  and physics cadences. Compare equivalent callback boundaries and report yaw,
  pitch, viewer radius, and player heading separately. Proposed max errors in
  the matched unobstructed fixture are 0.25 degrees per angle and 0.02 m for
  radius. Require identical accepted/rejected steps and gesture transitions;
  measure wall time in addition to matching by callback.
- Report realized orbit azimuth versus camera yaw separately from camera yaw
  versus player heading. The stationary held-key control found stock
  orbit-to-camera error up to 0.123 degrees, with about 5 degrees
  of player-to-camera lag at 15 Hz and 7.5 to 7.8 degrees at 60 Hz. Native's
  collision result and rendered rotation must come from the same viewer
  request. Include the request and realized pose ordinals in the native trace
  so the comparison can distinguish this from player-to-camera lag.

The developer stock witness `original_view_right_drag_trace.js` records
the input poll, mouse-look callback, player physics callback and viewer
resolution independently. Keep playback deliveries distinct from ordinary
device input in the raw record. For `right_drag_trace_compare.py`, normalize
both captures to JSON Lines with one row per matched sample. Use
case, phase (`press`, `held`, `release`, `settle`), poll and physics ordinals
relative to the same initial state. Include elapsed milliseconds, deltas
and accepted-axis booleans, player heading, viewer yaw and pitch, horizontal
radius and orbit azimuth. Native rows also carry the position and rotation
request ordinals. The comparison fails on a missing sample, a changed input
decision, a mismatched pose request, or an error above a field's tolerance.
