# Original View camera modes and zoom

This describes the installed retail camera in metres. Its local axes are X
right, Y forward and Z up. Convert at the Unreal boundary. Camera targeting
and viewer collision use the [same realization path as mouse-look](original-view-right-drag.md#resolve-the-view).

## State

- Camera controls keep a local viewer offset, a normalized local aim direction,
  and target flags derived from those values and the tracked combat target.
- Temporary look-down and map share one saved offset and aim. Map can replace
  look-down without saving another copy. In-head is identified by the exact
  binary32 offset `(0, 0.18, 0)`.
- The saved stiffness preference differs from the active translation and
  rotation stiffness values. Mode changes set the active values described below.
- Zoom retains one action owner (closer or farther) and one last-adjustment
  time. Both directions share the clock.
- The viewer manager keeps the last camera update time and the previously
  realized viewer. Neither a mode change nor a zoom step starts a new viewer
  history. A different login, teleport or camera owner can establish a new
  history at the resident viewer boundary.

## Mode commands

The stock camera action dispatcher at `0x456060` routes default (`0x39`),
in-head (`0x3A`), look-down (`0x3B`) and map (`0x3C`).

| Command | Target update | Active stiffness |
| --- | --- | --- |
| Default | Exit any temporary view. Restore player-root pivot 1.50 m up, aim `(0, 1, 0)`, and offset `(0, -2.50, 0.75)` multiplied by the current camera scale. The retail gameplay UI supplies a fixed scale of 1.10, producing `(0, -2.75, 0.825)`. | Restore saved stiffness to both channels. |
| In-head | Exit any temporary view. Set aim `(0, 1, 0)` and offset `(0, 0.18, 0)`. Repeating the command also restores the level aim. | Set translation to 1. Leave rotation as it was after exiting the temporary view. |
| Enter look-down | Save the current offset and aim. Use direction `(0, 0.5, -1.8)` normalized and offset `(0, -2.00, 0.75)` with direction-only targeting. | From in-head restore saved stiffness to both channels. Otherwise preserve the active pair. |
| Enter map | Enter look-down with backward component `-450`. If look-down was already active, keep its saved pose, direction and offset X/Z. Disable fogging and distance degradation. | Set both channels to 1. |
| Exit ordinary look-down | Restore the saved offset and aim and derive target flags again. | If restoring in-head, set both channels to 1. Otherwise preserve the active pair. |
| Exit map | Restore the pre-look-down offset and aim, even for look-down -> map -> exit. Restore fogging and distance degradation. | If restoring Follow, use saved stiffness for both channels. Otherwise keep the map's immediate pair. |

Look-down toggles on or off using the active temporary bit, so pressing it
in map exits map. Map uses its own toggle bit, so pressing it in ordinary
look-down upgrades it to map. The viewer always sweeps its current sought
position through the normal resident physics world.

Editing the stiffness preference calls the setter at `0x457910`. It records
the new saved value, then examines the current offset. In-head keeps its
translation stiffness and updates rotation. All other current offsets update
both channels, including look-down and map. Map sets both to 1 when entered.

## Zoom commands

The stock keyboard route starts closer (`0x33`) or farther (`0x34`) on press
and stops that action on release. The wheel generator at `0x68A5A0` gives each
Windows wheel message one press and release at the same input timestamp. The
sign chooses closer or farther. The magnitude of the Windows wheel message
does not scale the action.

1. Admission of either zoom direction replaces the opposite held action.
   Exit look-down or map before working on the restored offset. In-head
   closer leaves the offset and stiffness alone.
2. When the adjustment timestamp is unset, seed it to `now - 1 / frame_rate`.
   The renderer at `0x43E6B0` divides 20 by the sum of its previous 20
   binary32 frame intervals before adding the newest interval. It publishes
   the estimate as binary32. Skip a step less than `0.0002 s` after the
   last adjustment. A held action runs again on the normal CameraSet update.
   A release clears that direction and the shared zoom timestamp.
3. The first farther step from in-head sets the offset to `(0, -0.60, 0.50)`
   and restores saved stiffness in both channels. Retain the old aim, including
   pitch. It selects the close offset directly, without applying the ordinary
   scale to it.
4. Otherwise scale **all three** offset components by one factor. For standard
   extent `1`, let `a = elapsed_seconds * adjustment_speed`. Closer uses
   `1 - 0.2*a` and farther uses `1 + 0.2*a`. The direct callback also accepts
   non-unit extent `e`. That route uses `a = 1/e` for closer and `a = e` for
   farther. The coefficient is binary32 `0.2f`. Cast component results to
   binary32. Commit the adjustment time even when distance limits reject the
   candidate. An accepted direct, non-held step clears the timestamp.
5. Closer refuses a candidate of length below 0.50 m. Farther refuses a
   candidate with `abs(X) > 10 m`, `abs(Y) > 10 m`, or `Z > 450 m`. Keep the
   previous complete offset on refusal. An accepted ordinary step makes both
   stiffness channels immediate when candidate `Z <= -1.8 m`, and restores
   saved stiffness otherwise. Store the offset and rederive the target flags.

For ordinary follow flags, an in-range close offset may keep an upward aim
while it is near the player. Crossing above canonical `Z = 0.75 m` can switch
to looking back at the pivot without changing the underlying aim. Shrinking
back into the range resumes that retained aim. A tracked combat target uses
the object-directed orbit with pivot-facing rotation. In-head and the temporary
views keep their own direction targeting.

## Viewer update order

Apply an input edge once at dispatch, then apply the held action once per
CameraSet update. CameraSet updates held horizontal rotation before zoom and
held vertical adjustment after zoom. The camera manager reads the resulting
state after the player physics advance. It uses two independent interpolation
weights computed from its elapsed game time and the active stiffness pair.
Its small-movement hold applies only when neither channel snaps. Then
SmartBox realizes the sought pose, providing the previous viewer for the next
camera-manager update.

## Measured controls

The hidden Rithwic callback trace records the game clock, active stiffness,
frame rate, control edges, and both sought and realized viewer poses. The
first in-head update moved its position straight to the eye offset and kept
blending rotation at 0.95. The map snapped both channels and restored the
pre-look-down viewpoint when toggled off. At adjustment speed 50 and the
fixture's 14.78673 frame-rate estimate, the ordinary and double-magnitude
outward wheel messages each multiplied the offset by about 1.67628. Held
closer repeated at the CameraSet update cadence and refused the next step
once the vector would be shorter than 0.50 m.

Native uses one player-relative target and one realized viewer history for
all four modes. It applies each wheel message at digital dispatch and uses
the 20-frame render history for the initial zoom interval. The movement worker
blends both channels and publishes the resolved pose and cell together. The
published Map pose suppresses fog and selects the first authored object detail
row (VA `0x51EFC0`), ahead of fixed-level and distance selection. Native's
scenery, entities, and particles consume this override through the frame's
existing degradation policy. The per-frame override leaves the Config values
available when the viewer exits Map. Terrain block detail is independent.

## Viewer reseed on arrival

An accepted local-player teleport sets both the realized and sought views to
the player's new physics position and rotation, with no eye-height offset. The
cell ID in both views is the destination cell. The pointer to the viewer's
render cell is cleared until the viewer sweep supplies it. The same reseed
occurs for a forced position correction that exceeds the player's autonomy
blip distance and when normal viewer resolution must fall back to the player.
For the local player, compare the full position displacement against 100 m
when the destination's low cell word is below 0x0100, or 25 m otherwise.
The comparison is strict. An equal or smaller forced correction keeps the
current viewer history.

Reseeding preserves the camera mode, its aim and offset, both stiffness
values, and the manager's last update time. The next player-physics callback
computes the current mode's target in the destination. It blends from the
reseeded pose using the ordinary manager interval and stiffness, then the
viewer sweep realizes that result. This is separate from the portal visual
transition and its overlay.

Two relocations between Tufa and Rithwic at 0.95 stiffness started at zero
horizontal distance and reached about 1.52--1.60 m after 0.058 s and 2.75 m
after 0.7 s in Follow. Replaying the manager intervals from those takes
reproduces the horizontal curve within 0.6 mm.
