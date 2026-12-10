# Native Original View interactive camera

Original View on the native backend places its camera from the coherent local player pose.
The view controls select follow, in-head, look-down, or overhead. Cinematic playback and held
bookmarks own the camera while active. The Remastered world and the retail UI-only preview
continue to use the UE orbit camera.

The settled stock poses were sampled at 1024x768 in Disomaru and outdoors in Shoushi, including
a 90-degree player turn in Shoushi. Offsets are defined in the player's frame before rebasing
to the UE world origin.

- Follow places the pivot 1.50 m above the player origin. The default viewer is 2.75 m
  behind that pivot and 0.825 m above it, looking down by about 16.70 degrees. Interactive
  pitch and zoom use the existing view controls relative to their defaults.
- In-head places the viewer at pivot height, 0.18 m ahead. The local body is omitted.
- Overhead follows the character heading and aims down along the normalized direction
  implied by 0.5 forward and 1.8 down. Its sought origin is 450 m behind and 0.75 m above
  the eye pivot in camera axes. The sweep starts from the same pivot. At the sampled
  Disomaru pose the ceiling limits the viewer to about 4.20 m above that pivot.

The core game lens is the `Render.FieldOfView` preference in degrees (Options > Config, 10 to 160), 90 by default;
the render settings set it as the game lens whenever the preference changes. Stock divides this angle by
(viewport aspect - 0.1) for its vertical FOV. At 90 this gives about 72.973 degrees at 1024x768 and 59.488 at
1400x868. Where the quotient would reach 179 degrees or more the native camera holds it at 179.
The native camera converts that vertical lens to a horizontal angle for Unreal and uses
MaintainXFOV so the projection matrix reproduces the stock scales.
The physical viewer and lens observations are documented in [camera offsets](../offsets/camera.md).

The native interactive offsets describe a settled human camera. The native backend
clips the viewer on the movement worker using the resident retail physics world.
It publishes the resolved position and cell together for the current login,
teleport and interactive camera mode.

## Retail camera placement

`SmartBox::update_viewer` (VA `0x453D80`) resolves the viewer after controls
produce the sought pose for Follow, In-head, or Overhead. The start pivot uses
the chosen player part's frame when available and the player root otherwise.
Rotate the pivot offset with that frame. When the player is in an EnvCell, use
the visible cell containing the pivot if one is found, otherwise start in the
player's cell. Outdoors, use the player's cell directly. Express both endpoints
in the starting landblock basis.

The camera uses one sphere centred at the viewer, radius `0.30 m`, and scale 1.
The SmartBox constructor initializes that sphere at `0x83DC14`. The transition
uses viewer, path-clipped, free-rotation, and perfect-clip flags (`0x5C`, before
player flags). Free rotation supplies the sought orientation through the search.
The sphere advances by one radius per step, then by the remaining distance
(VAs `0x50AB80`, `0x50C990`). The first collision normal terminates the search.
The viewer dispatch at `0x53B53F` enters perfect clip when the BSP query
supplies an overlapping polygon, including a query without a forward hit.
The dispatcher at `0x53ADF0` records the polygon's normal after the clip
helper accepts an adjustment. The helper first estimates the tangent fraction
from the hit plane
(VA `0x538EB0`). If the starting centre is within the radius of the plane,
start the clip search with the whole step as the blocked bound. Otherwise,
the estimate solves for a signed distance of one radius on the start side.
The clip helper tests that estimate against the same BSP and bisects the
clear and blocked fractions, keeping the clear portion when the interval
falls below `0.02` or the loop reaches its bound (`0x53A950`). If the helper
rejects the adjustment, the transition keeps the previous viewer position.

The cell's environment and eligible shadow objects supply the blocker shapes.
Ignore the moving player and parented objects. Resident props contribute their
physics BSP or Setup primitives. A prop with drawing polygons alone contributes
no collision shape.

On success, publish the realized viewer position and cell. On transition
failure, `CPhysicsObj::AdjustPosition` (VA `0x512850`) attempts to resolve the
sought position's cell. This fallback searches visible cells or the outside
grid when the source cell sees outdoors. It checks membership only. If it
fails, use the player pose and clear the realized viewer-cell pointer. The
render room walk starts from the realized viewer cell on success.

The Academy witness starts in `0x860201B0` at `(22.320482, -23.202543,
0.005000)`. In Follow at quaternion `(0.999373, 0, 0, -0.035406)`, retail's
viewer reaches `0x860201B1` while the player stays in `0x860201B0`. At quaternion
`(0.23549917, 0, 0, 0.97187455)`, it reaches the sought pose past the tree at
`(23.022, -21.840, 0.005)` and stays in `0x860201B0`. At quaternion
`(0.70710678, 0, 0, 0.70710678)`, a solid wall clips the viewer by about
`0.133 m` from the sought pose and keeps it in `0x860201B0`. These are held
stock viewer reads with drawing skipped.

## Follow response

The stock player physics callback advances the chase camera after updating the player.
`CPhysics::UseTime` waits at least 1/30 s between physics passes. On each pass, ordinary
Follow uses the elapsed camera callback time. `Camera.Stiffness` defaults to 0.45.
The Rithwic witness used a saved value of 0.95 for translation and rotation.
The blend weight is `min(1, 10 * stiffness * elapsed_seconds)` except at full
stiffness, where it is 1 even on short intervals. The sought origin
interpolates linearly from the previously realized viewer to the new chase target. The
rotation uses the shortest quaternion arc with the same weight. The camera holds its
sought pose between physics updates and continues to settle after the character stops.

The Rithwic A/D run and walk trace verified the active stiffness, callback clock, and
both poses over 218 callbacks at nominal 30 and 60 client updates/s. In the open-air
fixture, replaying the blend reproduced the stock rotation within 0.007 deg and origin
within 0.6 mm. Game-loop cadence and camera callback cadence differed in both takes.

Native advances from the timestamp paired with the worker's player movement
snapshot. A new render frame can reuse that snapshot, so repeating it retains
the sought pose. The worker stores camera history in absolute coordinates
across world-origin rebases. A new camera owner, world entry or teleport seeds
a new history. Mode and zoom commands update the target within that history.

## Camera preferences

- `Camera.Stiffness` accepts 0.2857 through 1 in Options. The setting callback at
  `0x4565B0` copies the preference to the active camera set. Ordinary Follow uses
  it for both translation and rotation. The in-head mode keeps immediate
  translation. The manager snaps a channel when its stiffness exceeds 0.9998.
- `Camera.AdjustmentSpeed` accepts 5 through 80 and defaults to 40. For the held
  camera actions, the target increment uses this value times seconds since the
  action's last step. Explicit non-unit analog extents supply the increment
  directly, including the non-unit extents passed by the mouse-look filter.
- `Camera.AlignToSlope` defaults on. The manager considers the plane only when
  the current target enables plane alignment. It keeps five physics velocity
  samples and requires both horizontal components of the normalized average
   to have magnitude at least 0.0002. The installed 2015 client checks these
   components independently at `0x456BA8` and `0x456BBB`, so travel exactly
   along either horizontal axis leaves alignment off. While grounded, the
   normal is the contact plane's normal. In the air it derives an up direction
   from the averaged velocity with its vertical component attenuated to a tenth. The player
  forward axis is projected onto that plane to orient the pivot's look frame.
  With negligible motion or a degenerate projection, the ordinary player
  frame supplies the look direction. The viewer offset rotates with the look
  frame before collision. When looking at the pivot, the final view aims from
  that offset back at the pivot.

At Rithwic, a 699 ms held turn at the factory 0.45 stiffness left the viewer
about 24.2 deg behind the player at release. It settled on the player's 91.7 deg
turn. Two held orbit takes measured 122.7 deg/s at adjustment speed 15 and
564.7 deg/s at 70 once the viewer was moving. These bracket the existing
325 deg/s target rate at adjustment speed 40. On the diagonal North Bank
route, slope alignment off held the pitch at -16.7 deg. With alignment on,
the camera reached +19.2 to +20.1 deg over the steady uphill section.

The editor accepts `-MattekarRetailPreferences=<path>` for a disposable INI
fixture. Options and the live preference readers use that same file in the
editor process, so the fixture can exercise both saved and missing values.

## Local rig visibility

Stock uses the settled viewer's three-dimensional distance to the eye pivot
1.50 m above the local player's origin. In the Tufa room 0x856E010E, the held
camera at 1.65 m above the origin hid all 34 player parts and the one held
item part at either sampled yaw. A camera more than 0.20 m from the pivot
draws the rig with translucency `(0.45 m - distance) / 0.25 m`, clamped to
zero beyond 0.45 m. Within 0.20 m the client sets the per-part no-draw flag
independently of the last translucency value. The object's physics state stays
the same. A 0.16 m horizontal shift at 1.65 m height measured 0.9227 translucency.
At 1.85 m directly above the origin it measured 0.4000, and at 1.95 m it was
opaque. A camera below the pivot follows the same distance rule.

Apply this to the local body and its direct wielded children in native
Original View, using the camera actually rendered after collision or bookmark
playback. The desktop view selection does not decide this distance.

## Camera mode controls

The stock camera input map dispatches the four mode controls through
`CameraManager::OnAction` (`0x456060`). The controls can be distinguished by
the target they set and by which target the next key restores.

- Num 0 resets the direction to the player heading and restores the default
  follow offset. Num Decimal selects the in-head target even when it is already
  active. It resets the view direction forward, clears look-down, and makes
  translation immediate. Rotation retains the active stiffness.
- Num 5 toggles look-down. It remembers the previous target direction and
  offset and restores them when turned off, including when the previous
  view was in-head. Its temporary view direction has forward and downward
  components of 0.5 and 1.8, respectively. Its offset is 2.00 m back and
  0.75 m up in that view frame.
- Num Enter toggles map mode. Map mode uses the look-down direction, makes
  both channels immediate, and extends the sought backward offset to 450 m.
  It disables distance degradation and fog while active. Turning map mode off
  restores the pre-look-down view, including when map mode was activated from
  ordinary look-down.
- Moving the camera toward or away from the player first dismisses look-down
  or map mode. In-head ignores movement toward the player. On the first
  outward step it returns to a close follow offset of 0.60 m back and 0.50 m
  up, then subsequent outward steps apply the usual zoom.

The in-head camera offset points along the full aim vector. At a 26.565-degree
upward tilt and a stationary north-facing Rithwic pose, stock sought an offset
of 0.1610 m forward and 1.5805 m above the player origin. That is the eye pivot
at 1.50 m plus 0.18 m along the tilted aim.

The first outward step keeps that aim and rotates the new close offset through
the same pitch. At 26.565 degrees the sought position is approximately 0.76 m
behind and 1.679 m above the actor, still looking up at 26.565 degrees. Both
camera blend channels resume the saved stiffness. The realized viewer covered
90 percent of this displacement in about 202 ms at stiffness 0.95.

Close zoom scales the local offset as a vector. Once the local Z component
exceeds 0.75 m, the camera looks at the eye pivot. At local offset
(0, -0.9072, 0.7560), the same upward aim yielded a realized pitch of -13.19
degrees. Moving closer below the threshold restored the retained upward aim.
The inward step refuses a candidate offset shorter than 0.50 m, keeping the
last accepted distance. These were logical stock zoom callbacks in the hidden
client, measured separately from the earlier physical mouse-wheel curve.

In the stationary Rithwic take with 0.95 camera stiffness, look-down settled
0.187 m ahead of the character and 3.628 m above its origin at -74.47 degrees.
It reached 90 percent of the spatial transition 183-211 ms after the press.
Map mode reached its overhead target on the first observed callback. Its
exit restored the stored follow orbit, as did the second Num 5 press.
Returning from look-down to in-head restored the in-head offset and set both
channels to full stiffness. The [mode and zoom state rules](original-view-camera-modes.md)
describe the callback order, distance limits and clock used to replay these
transitions. Resident physics resolves the viewer used by rendering.

### Keep Target in View

The combat system applies character option 7 on load and when the option
changes. A new selection or stance reevaluates tracking. Melee and missile
track a placed attackable selection using the normal attack-target rules,
including resolving a selected attachment to its owner. Peace and magic do
not activate tracking.

The orbit frame points from the player's eye pivot to the target's root plus
0.50 m along its local up axis. Tracking uses this direction without the
player-relative direction or slope adjustment. The current viewer offset is
applied in this frame, and the viewer points back at the player's eye pivot.
The ordinary camera stiffness and viewer collision still apply. In-head,
look-down and map keep their own pose rules. Leaving a physical-combat stance,
clearing the target or switching off the option restores the normal aim.

The hidden Rithwic stock take kept the ordinary follow pose when a creature
was selected in peace. Entering melee made the viewer orbit toward the
creature. Num Decimal moved to the 0.18 m in-head offset with the combat
target retained. Num 0 restored the tracked orbit. Leaving melee restored
ordinary follow while the option remained enabled.

Native resolves selection, stance, and the current instance's placed target
from the same transport step that resolves player movement and the viewer.
The target's current predicted pose takes precedence over the last network
placement when available. A parked or absent target releases the camera.

## The alternate camera keys

The held-key clocks and target steps are described in
[Original View held camera keys](original-view-camera-keys.md).

The factory keymap's CameraControls section (input map 5) binds F2 and Num / to `CameraActivateAlternateMode`
(action `0x3E`, activation 3: press and release). `CameraManager::OnAction` (`0x456060`) handles it as a hold:
- On the press it registers input map 6 (`CameraAlternateControls`) at priority 2000, above the movement map
  (map 4 at 1000). On the release it unregisters map 6. Checked live: dispatching the press added map 6 at 2000 to
  `CInputManager::m_inputMapList`; the release removed it.
- Map 6 binds the arrow keys: Left `0x35` and Right `0x36` (rotate the camera), Up `0x37` (raise) and Down `0x38`
  (lower), the same camera actions as the numpad keys. While the key is held, the arrows turn the camera, not the
  character.
- The press and the release also call `CameraSet::ToggleMouseLook` (`0x4575B0`) with the press state, so mouse-look is
  on while the key is held and off when it is let go.

It is not a latch: releasing F2 returns the arrows to movement at once.

## Physical numpad keys

The owner's stock keyboard control keeps the numpad camera working in either
NumLock state. Windows reports Num 4/6/8/2/0/decimal as VK_NUMPAD4/6/8/2/0/DECIMAL
when NumLock is on. With it off, the same physical keys report Left/Right/Up/Down/
Insert/Delete, with the extended-key bit clear. Dedicated navigation keys have
that bit set. Home/End/PageUp/PageDown/Clear similarly identify Num 7/1/9/3/5.

The native input translator records this distinction before Slate discards it,
then normalizes only numpad-origin navigation events to their numpad keys. Text
fields retain ordinary navigation and numeric typing. A translated press keeps
its matching release even if focus moves to a text field. Dedicated navigation
keys and the NumLock toggle keep their own bindings.
Either VK form may end a hold that began in the other NumLock state. New presses
are normalized inside the owning game's viewport/layers and while either binding
editor is capturing a chord. Other Slate UI and text fields retain their input.

Bound numpad digital actions run through the game input preprocessor rather than
the viewport's Enhanced Input mappings. Holds stop on release or input reset;
auto-repeat cannot retrigger a view toggle. The normal modifier, combat-mode,
text-entry and modal/focus suppression rules apply. Both presentation views use
the same normalized physical identity; the retail-backed Original View still
receives its normal client key messages.

## Keyboard orbit response

The stock follow camera continues moving after the orbit target stops on key-up.
In a stationary outdoor test at the default camera adjustment setting, the
viewer turned a further 58.2 deg after holding rotate right for 0.800 s. Short
raise (0.160 s) and lower (0.096 s) pulses left 34.5 deg and 24.3 deg of tilt
after release. Most of this motion settles in about 0.7 s. These are viewer
angles, measured from the release frame. In UE coordinates the right-orbit
and raise actions decrease yaw and pitch, respectively.

Native held orbit and tilt keys adjust the camera targets. The Follow viewer
resolves those targets on the player physics step using the retail camera
manager response described in [Retail right-drag camera](original-view-right-drag.md#resolve-the-view).

## Mouse look and wheel response

Stock measurements used a stationary character outdoors in Cragstone, the factory
mouse bindings and camera adjustment setting, and a 1024 x 768 render viewport.
The saved mouse-inversion value was not recorded for this physical capture.
Each drag held one button, moved right eight times by 8 px and down by 2 px at the
same time, and then released the button. The moves were 50 ms apart.

- A left-button drag across the open world left the character and camera angles
  fixed. The left button selects on a click and also supports dragging items from
  the world into Inventory.
- Right and middle drags both turned the character and the camera. For the right
  drag, the character turned 11.46 deg right by release. The camera had turned
  6.89 deg at release, 11.20 deg after 0.25 s, and 11.46 deg after 0.70 s. The
  tilt reached 0.65 deg down. Middle drag measured 11.46 deg of character turn
  and 11.46 deg of settled viewer turn with the same input.

The scroll wheel moved the camera toward the character on wheel up and away on
wheel down. The horizontal radius at the default pose was 2.75 m. An isolated
notch near that pose moved the viewer about 0.08-0.12 m, with about 70-78 percent
of the distance covered in the first 0.10 s and 97-99 percent by 0.30 s. The
settled horizontal radius was bounded by 0.490 m and 9.984 m. An outward notch
from the near limit moved 0.0143 m. An inward notch from the far limit moved
0.4570 m. Compare horizontal radius in open terrain so collision does not shorten
the camera's travel.

The [wheel dispatch and blend](original-view-camera-modes.md#zoom-commands)
use the current frame interval and scale the full camera offset. Remastered
retains its own camera distance when switching presentations.

### Follow mouse input

The retail input pump at 0x68A830 passes current minus previous client X and
Y. The camera handler at 0x458EA0 scales those deltas by mouse sensitivity
divided by 15. It keeps the scaled values as floats. Each
axis independently admits input starting at its sixth consecutive nonzero
sample. An axis that returns to zero must qualify again. Starting a new
mouse-look gesture clears the two counters. The saved inversion option reverses
both scaled axes. The settings are `Input.MouseLookSensitivity` (factory 0.25),
`Input.MouseLookSmoothingAmount` (factory zero), and `Input.InvertMouseLookYAxis`
(factory off). Within 0.25 s of the previous sample, smoothing mixes the previous
filtered value into the new delta with half the configured smoothing amount as
its weight.

With mouse turning enabled in Follow, positive qualified X selects TurnLeft
(0x6500000E) and negative X selects TurnRight (0x6500000D), as issued by the
installed camera routine at 0x458430. The raw turn motion rate is twice the
qualified magnitude, capped at 1.5. A magnitude below 0.02 stops the turn.
The player's hold key still participates in motion interpretation. The client
input pump sends an idle event after 0.2 s without mouse input. Ending the drag
also stops steering. In follow, camera-only input rotates the orbit at 8 degrees
per qualified unit. The vertical target step uses 8 degrees per unit with
camera-only input and 2 degrees per unit while turning the character.

On the hidden Rithwic fixture, at sensitivity 0.70 with no smoothing, the
first player-heading change followed the sixth logical mouse sample in all
four turn sequences. Eight (8, 2) deltas 50 ms apart with inversion on turned
the player 20.05 degrees and tilted the viewer down 0.56 degrees in one take.
An inversion-off control with the same positive deltas turned the player
20.05 degrees left and tilted the viewer up 0.56 degrees. A zero vertical
sample after five diagonal samples reset only the vertical counter, and the
sixth horizontal sample still applied. These inputs were delivered to the
installed mouse handler, with its input-idle timestamp refreshed at each delivery.

Native collects pointer deltas and consumes their sum once per input poll.
Filtering and qualification run on that sample and on subsequent idle samples.
The qualified samples change the orbit or pass a turn direction and rate to the
movement interpreter. The physics step resolves the Follow viewer from the
current player pose and the previous realized viewer using the same stiffness
while held and after release. See [Retail right-drag camera](original-view-right-drag.md)
for the gesture and update order.

### In-head mouse input

In-head uses the same preferences and six-sample filter. The horizontal
direction reverses relative to Follow. With mouse turning enabled, positive
qualified X starts or updates TurnRight and negative X starts or updates
TurnLeft. The steering rate and idle stop are the same as Follow.

With mouse turning disabled, the in-head viewer still turns with the player.
Each qualified X requests a heading 8 degrees from the current player heading,
in the sign of the qualified sample. The installed camera routes it to the
ordinary TurnToHeading command at 0x6B54B0, with speed 1 and no forced run hold.
The command takes time to reach its target, so a later sample can replace it
before the prior turn completes. On the hidden fixture an isolated sixth
sample settled at 8 degrees. Three qualified samples spaced 130 ms apart
settled at 24 degrees, or -24 degrees with inversion. At 50 ms spacing the
same three positive samples settled at 18.86 degrees.

Each qualified vertical sample adds 0.2 in its direction to the Z component
of the current normalized aim vector. It clamps Z to [-0.8, 0.8] and
normalizes again. This is one step per sample, independent of its magnitude
or the steering option. From level, the sixth through eighth positive
samples aim up 11.31, 22.00 and 31.78 degrees. Twelve qualified samples
reached 52.90 degrees. Negative samples give the corresponding downward
angles. Pure vertical input leaves player heading unchanged.
