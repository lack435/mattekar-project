# Mattekar camera

## Ownership and data flow

The AC client remains authoritative for the player pose. The bridge publishes the player
object and `SmartBox.viewer` camera in each shared-memory frame. In-world, Mattekar uses
its own third-person rig:

1. `UAcBridgeSubsystem` converts the player pose to the rebased UE world and puts it in
   `FAcFrameContext`.
2. `UAcObjectMirror` updates the visible player actor.
3. `UAcWorldStreamer` realizes terrain, buildings, and EnvCells.
4. `UAcCameraDomain` derives the target from the mirrored character bounds, resolves
   camera-only collision against the now-current geometry, and updates the camera actor.
5. Marker mirroring runs afterward so camera-facing markers see the current camera.

If UE input or the player pose is unavailable, the domain falls back to the published
`SmartBox.viewer` transform. The AC camera supplies no collision; collision is a
Mattekar presentation feature. Camera orbit yaw is presentation-only and never feeds the
client's character heading.

## Framing and controls

- The target is 88 percent up the player's skeletal-mesh reference bounds (the leader
  mesh's asset bounds, which do not move with animation, so the pivot does not bob),
  then smoothed. Before the skeletal actor exists, the fallback eye height is 155 cm
  times the protocol object scale.
- Left-drag free-orbits after a six-pixel threshold; a release without a drag is
  click-to-select, and a second click within 0.35 s at the same spot is use. Both drag
  modes use the same mouse sensitivity. A reference-bounds pivot and angle-first
  smoothing keep the orbit stable. While the character moves or turns (A/D in place
  counts), the camera smoothly returns behind it once one second has passed without
  left-drag rotation; the return offset is kept character-local, so A/D turns apply at
  full rate. Right-drag keeps character turning and camera control.
- The mouse wheel changes orbit distance.
- For a shot, `ac.CameraPitchOverride` (degrees, -80..25), `ac.CameraArmOverrideCm` (120..1200)
  and `ac.CameraYawOverride` (degrees from behind the character, turning with it: 90 its left,
  -90 its right, 180 its front) replace live input; a value outside the range (-1000, -1) hands
  control back. The yaw override never turns the character, so it shows a wielded weapon from the
  side without moving the scene. `ac.CameraResetOverrides` clears all three at once and returns
  `ac.CameraShoulder` to its project setting, handing the camera back to the mouse and `V`.
- `V` cycles centered, right-shoulder, left-shoulder, then centered. Shoulder separation
  scales from the same visual height, so large races such as Lugians get a wider offset.
  `ac.CameraShoulder -1|0|1` overrides the side; `-2` restores the `V`-selected view.
- When collision or manual zoom brings the camera inside 220 cm of its pivot, the local
  character dissolves so head and armor do not obscure the view, reaching the maximum
  fade at 140 cm (covering the 120 cm closest zoom even with a shoulder offset). Once the
  camera clears the zone the opaque materials are restored immediately. A wall that pushes the
  camera on into the head (inside 100 cm) hides the character completely by 50 cm, so no ghost
  of the near face, ears or helm fills the view (#8286).
  `ac.CameraFadeStartCm`, `ac.CameraFadeEndCm`, and `ac.CameraFadeMax` tune it. Camera
  fade combines with script-authored portal/recall dissolves, so it cannot reveal a
  character an AC effect is hiding. The fade draws the character's nearest surface as smooth
  transparency (front-surface twins, #4750; docs/asset-pipeline.md "Fades and translucency") and
  keeps its full shadow; a portal or recall ramp still draws the temporal dither.
- Shoulder selection and proximity-fade defaults are under Project Settings > Plugins >
  AC Bridge > Camera. Saved values bake into `DefaultGame.ini` and apply in packaged
  builds; console overrides take precedence for live experiments.

## Cinematic camera

For marketing capture (the trailer and still tooling),
`UAcCinematicCameraDomain` plays a JSON camera path. It runs just before `UAcCameraDomain`
and only computes the pose; the camera domain applies it to its own camera actor (no second
actor, no view-target change), so rain, shelter, lightning, markers and the audio listener
follow the cinematic view. Collision and the proximity fade are off while a path plays, and
the follow camera cuts straight back on Stop. A path stops when the character leaves the
world or the bridge is lost.

Console (through `AcBridgeToolset.ExecConsole` during PIE; a refusal fails the call):

- `ac.Cine.Check <absolute path>` parses a file and prints `AC_CINE_CHECK ok ...`.
- `ac.Cine.Play <absolute path>` starts it; `ac.Cine.Stop` hands the view back. The path runs on
  real time, not game time: for a clip dumped frame by frame, play a one-pose path per frame instead.
- `ac.Cine.Status` prints `AC_CINE state=idle|playing|done|free t=.. duration=.. progress=..`
  followed by the move, the file and `clean_feed=0|1|2`. The end of a path holds its last pose
  (`done`) until Stop.
- `ac.Cine.Bookmark [label]` prints `AC_CINE_BOOKMARK {json}` for the current camera:
  `t` (0; set it when adding the bookmark to a multi-key path), `camera_absolute_cm`, `rotation_pitch_yaw_roll`, `fov_degrees`, `world_origin_cm` (the
  `docs/art-bookmarks/*.json` names, so it pastes in as a world keyframe) and `player_local`
  (`offset_cm`, `yaw_deg`, `pitch_deg`) for a player-anchored keyframe. It works while a path
  plays and while the free camera flies.
- `ac.Cine.Free 1` flies the camera from where the view is now: WASD fly along the view, Q/E
  down/up (world vertical), right-drag looks (the cursor hides and the mouse is captured, so a
  turn never stops at the screen edge; `ac.Cine.FreeLookRate`, degrees per mouse-axis unit,
  default 1.5, tunes it live), the mouse wheel steps
  the speed (x1.5 a notch, 1/16x to 16x of 8 m/s, shown briefly on screen and kept between
  flights), and Shift is four times faster. It publishes its pose
  through the same seam as a path, so it overrides the follow camera the same way; Free and Play
  are mutually exclusive (starting one stops the other). While it flies,
  `UAcBridgeInput::SetCinematicInputBlocked` suppresses gameplay input (its own flag, independent
  of the review panel's), so the keys move only the camera. `ac.Cine.Free 0` or `ac.Cine.Stop`
  hands the view back and releases input (keys still held must be released first); leaving the
  world or losing the bridge does the same. Status reports `state=free`.
  **F8 toggles it during Play in the editor** (`AcFreeCameraCommand.cpp`; Unreal's Possess or Eject
  Player is on Shift+F8, `ue/Config/DefaultEditorSettings.ini`; both can be rebound in Editor
  Preferences). F8 does nothing before the character is in the world or while a text field has the
  keyboard; in a packaged game it stays the Attributes key. The picture is the follow camera's at
  that place: the same field of view and no depth of field (a playing path keeps its lens). The
  character does not fade near this camera, so its armour can be looked at closely; after a take-off
  from first person it stays hidden until the camera has left the head. Two things follow the camera
  instead of the character: the rain or snow around it, and whether the view counts as indoors for
  exposure.
  **The Original View key (`G` or F7) works in flight** (#10564): the camera keeps its place, direction and field of
  view in both directions, as often as wanted, so a building or creature can be compared by switching back and forth.
  The lens is that of the view the flight began in. Indoors, Original View draws from the room the camera is in.
  The two pictures lie on top of each other while Original View's 3D window fills the viewport, as it does by default;
  a window the player has made smaller shows the same view, scaled to that window. F8 off hands over to the player
  camera of the view then shown.
- `ac.Cine.CleanFeed 1` hides the HUD panels (`AHUD::bShowHUD`, which `AcHudVisibility` honours),
  nameplates (`ac.Nameplates 0`), the selection markers and off-screen arrow
  (`ac.SelectionIndicator 0`), damage numbers (`ac.FloatingCombatText 0`) and the cursor (a hidden
  `cinematic` visibility lease, below the Settings shell). `2` is the same but keeps damage numbers
  for combat shots; `0` restores each piece as it was, the variables with their original set-by
  priority (`Util/AcConsoleVariableOverride.h`, which `ac_object_shot`'s A/B also uses). Leaving
  the world or losing the bridge restores it too; Status reports `clean_feed=N`. In Original View
  the clean feed also hides the original client's own UI (protocol v155: UE sets
  `AC_LEGACY_CONTROL_HIDE_CLIENT_UI` on its request and the bridge clears
  `SceneTool.RenderUIObjects` until it clears; re/offsets/client-functions.md). What plugins draw
  hides too in both modes and both views: Decal's and RynthCore's windows, which then take no
  input, and their marks in the world (`AcHudVisibility::IsCleanFeedActive`).
- `ac.Cine.HoldCells 0x019E [more...]` keeps every cell of those landblocks built wherever the
  player stands (a cell id names its landblock), so a camera flying through a dungeon never meets
  an unbuilt room: the streamer otherwise builds only the player's cell and its PVS. The cells go
  through the normal build path (`UAcWorldStreamer::TickEnvCellSystem`, beside the coverage
  audit's probes), so their kits and lights are the ones play shows. `off` releases them; no
  arguments prints `AC_CINE_HOLDCELLS held=0x019E:built/total`. The set survives a teleport or
  relog and is kept until `off` or the end of Play. Server objects (creatures, doors) still arrive only from the
  server, so park the character, cloaked, near the middle of the flown area.

Paths are files on an explicit absolute path (shot files live in the marketing repository).
Version 1:

```json
{"version": 1, "move": "keyframes", "duration_s": 12, "ease": "in_out", "fov_deg": 50,
 "anchor": {"kind": "world"},
 "look_at": {"kind": "player", "offset_cm": [0, 0, 150]},
 "keyframes": [
   {"t": 0, "camera_absolute_cm": [3254547, -3461361, 10170], "rotation_pitch_yaw_roll": [-16, 58, 0]},
   {"t": 12, "camera_absolute_cm": [3254900, -3461000, 10300], "fov_degrees": 40}]}
```

- `move`: `keyframes` (Catmull-Rom position, slerped rotation, linear FOV; the eased time
  maps onto the keyframe `t`; one keyframe is a still framing), `orbit` (`radius_cm`,
  `height_cm`, `start_yaw_deg`, `sweep_deg` over `duration_s`, `look_at_offset_cm`) or
  `follow` (`offset_cm`, `lag_s`, `look_at_offset_cm`; no `duration_s` follows until Stop).
- `ease`: `linear`, `in`, `out`, `in_out`.
- `anchor`: `world` (keyframes in absolute world cm, independent of origin rebasing; the
  keyframe default), `player` (the character frame: x its front, y right, z up, from the actor
  root; keyframes use `offset_cm` and `yaw_deg`/`pitch_deg` relative to its facing; the orbit
  and follow default) or `point` with `absolute_cm`. An orbit `start_yaw_deg` of 0 puts the
  camera in front of the character, as `ac_object_shot` does. Keyframe and orbit moves
  sample the anchor once at Play, so the same orbit works at every location; a follow tracks
  it every frame.
- `look_at` (optional): `player` with `offset_cm`, or `point` with `absolute_cm`. It overrides
  keyframe rotations and the move's own look offset, and tracks every frame.
- Parse rejects a wrong `version`, an unknown move/ease/anchor, keyframe `t` that does not
  increase, an empty keyframe list and non-finite numbers.

The world streamer still follows the player, not the camera: keep framings near the
character, or distant terrain and buildings will be missing.

### Retail camera match (Original View)

While the cinematic camera owns the view (a path playing or held, or the free camera),
`UAcRetailCameraDomain` sends the Mattekar camera's pose and FOV to the hidden retail client every
tick (protocol v142 `retail_camera`, indoors v143; #2892 P3), so toggling Original
View mid-shot shows the same picture, old and new. The bridge swaps that pose into the client's
per-frame `SmartBox::set_viewer` call and sets its FOV to match (re/offsets/camera.md "Viewer pose
override"); when the cinematic camera stops, or 500 ms after the requests stop, the client's own
chase camera eases back and its FOV returns.

- `ac.Cine.MatchRetail 0` leaves the retail camera alone (default 1).
- `ac.Cine.RetailLeadMs <ms>` (capture only; default 0, off) moves a player-anchored follow move's
  retail pose that many ms of the character's motion ahead. The retail client draws the character
  where its simulation has it now, while the Mattekar camera followed a pose a round trip (and the
  character interpolation delay) older, so without the lead a running character sits further out
  in Original View than in Remastered. Orbits, keyframes and the free camera never lead. Tune it
  against a running test; the Original View take then runs that much ahead of the Remastered one,
  which the edit offsets.
- `ac.Cine.RetailCamera` prints `AC_CINE_RETAIL publishing=0|1 state=idle|holding|refused_pose|
  refused_indoor|unavailable request_seq=.. held_frames=.. cell=.. origin=..`.
- Indoors (a dungeon, a house interior) the retail renderer starts portal rendering from
  `SmartBox.viewer_cell`, so the bridge also resolves the EnvCell holding the pose each frame, with
  the client's own `CPhysicsObj::AdjustPosition` from the player's cell, and sets `viewer_cell` to
  it. A frame whose pose is inside a wall (in no cell) is left to the client's own camera.
  `refused_indoor` now means only that the bridge could not install that hook.
- The retail frame keeps its own aspect; with the client display sized to the viewport (v136) the
  two agree. The FOV sent is the vertical FOV UE actually renders, read off the engine's own
  projection: under the engine default `MaintainYFOV` that is the camera's FOV at its own
  AspectRatio, not at the viewport's (#2965).

## Character autopilot

For capture, `UAcAutopilotDomain` walks the player character through a JSON waypoint path
(docs/marketing-capture-plan.md piece 3 has the format): `ac.Auto.Play <absolute path>`,
`ac.Auto.Stop`, `ac.Auto.Status` (`AC_AUTO state=idle|starting|playing|done|failed waypoint=i/n
progress=.. remaining_cm=.. endpoint_cm=.. reason=..`), and `ac.Auto.Record start` / `stop <absolute path>` to turn
a played walk into a path. A waypoint counts as reached within the path's `arrive_cm` or once the
character is past it, so it never circles back; the character then slows to a stop past the last
point (about 30 cm at a walk, 60 cm at a run). `endpoint_cm` is where a finished walk actually
settled, measured from the last point until the next play. It steers the way the mouse-look keys do: `UAcBridgeInput` publishes
forward (and run) with mouse-look at the heading toward the next waypoint (UE yaw of travel + 90,
the bridge's heading convention), so the authoritative client moves the character. While it walks
it overrides the player's input and any gameplay suppression (the free camera, no focus); Stop,
arrival, failure or leaving the world hand the character back.

`ac.Auto.Attack <nearest|selected|0xIID> [height=high|medium|low] [power=0-1] [seconds=N]
[reach_cm=N] [gait=run|walk] [steer=on|off]` fights one creature through the same input (`FAcAutopilotAttack`):
it selects the creature, draws the weapon once if the character is at peace (the combat toggle), runs
in until it is within reach (`reach_cm`, default 150 melee or 2500 missile, past the creature's
mirrored bounds), faces it and works the combat bar: hold `AC_IN_ATTACK` for `power` x 0.8 s (retail's
full charge), release, and press again once the bar is idle. On the native backend the attack goes
in as a combat-bar press. `steer=off` leaves the heading alone once in reach: every turn is player
input, which ends a server approach (MoveToObject), so a large `reach_cm` with `steer=off` presses
from where the character stands and lets the server walk it in, as a player who only presses attack. With retail's auto-repeat option on, the
client keeps swinging after the first press and the loop just waits. `nearest` is the nearest creature
the nameplate roster marks attackable. It finishes `done` with `target_dead`, `target_gone` or `time`,
and fails on `no_target_..`, `no_combat_stance` (nothing to draw within 5 s), `magic_stance` (a caster)
or `stuck_approaching`. Ending with the creature alive (time, Stop, a failure) deselects it, which
cancels retail's auto-repeat as clicking empty ground does
(`ClientCombatSystem::RecvNotice_SelectionChanged` sends `Event_CancelAttack`); in combat stance
retail's auto-target may select the nearest creature again, without swinging. The character keeps
its stance afterwards. The status line adds `mode=walk|attack target=.. swings=.. phase=..`, and an
attack's progress is its share of `seconds`.

## Camera collision

Camera blockers use `ECC_Camera` only. Imported meshes have no simple collision, so the
streamer and object mirror enable complex render-triangle queries for terrain,
buildings, EnvCells, procedural scenery, and static solid fixtures (scenery HISMs
participate in the camera query only; they stay non-colliding for gameplay physics).
Creatures and the player do not block the camera, and nor does anything that has been a
missile (`AC_OBJ_IS_MISSILE`, latched per object). An animated door blocks while
`AC_OBJ_SOLID` and drawn; an animated fixture with no motion table blocks while SOLID once
it has been drawn, through a later NODRAW as its static body would
(`UAcObjectMirror::AnimatedFixtureBlocksCamera`). A spell's projectile has no motion table
either and reads SOLID and undrawn before it first flies and again where it lands, each for
a while: a Frost Bolt landing at the player's head pushed the camera off it at every cast.

Remastered art follows one rule (`Util/AcMeshCollision.h`, #2804), and the camera, audio
occlusion and picking all read it through `AcUtil::IsOpaqueCameraBlocker`:

- A drawn Remastered mesh owns a camera body by default, in every presentation owner:
  `AcUtil::PrepareCameraBody` builds the two-sided render-triangle body, `ECC_Camera` only, and
  `AcUtil::SetDrawnWithCameraBody` keeps the query live only while the mesh is drawn. Not stopping
  the camera is an explicit, commented decision per piece: `AcUtil::OptOutOfCameraCollision` tags
  it `MattekarNoCameraCollision`. Today's opt-outs are flames, smoke and the life stone's energy arcs,
  lamps and wall torches on Holtburg shells, cloth banners, turning sails and swinging signs, grass
  tufts, road paving (flush on terrain that already blocks), the default-animated rig and Remastered
  items.
- A cloth hung on a wall opts out too, so it never bumps the camera, but the camera does not rest behind
  it (#9780): when a wall stops the camera and the resting place is inside or behind such a cloth
  (`UAcWallMountClearanceComponent::IsRodHungCloth`), `UAcCameraDomain::ResolveCollision` stops in front of
  the cloth, easing in and out as the view turns past its edge (`ac.CameraWallCloth 0` turns it off). Remastered cloth hangs farther off its wall than the camera's own clearance; retail's is a
  flat card its camera always stays in front of.
- A hidden mesh blocks only if it carries `MattekarCameraProxy`, used where the drawn art cannot
  carry a body: the Holtburg building shell under its fast-built detail mesh, the static mesh under a
  default-animated rig, and the native prop under an authored prop. Any other source a remaster hides (`ReplaceSource`, the town well) hands the camera to its
  replacement, so the camera agrees with what is drawn. It leaves `ECC_Camera` queries entirely while
  hidden (`AcUtil::ReleaseSourceCamera`; weather shelter keeps it): rejecting its hit is not enough,
  because the camera's walk steps a centimetre past a rejected hit and so skips a replacement face laid
  on the same surface, as the Cragstone hall's ceiling is.
- So an owner that hides its source and opts out every drawn piece leaves nothing to stop the camera.
  Architecture the player stands in or walks past (the Gharu'ndim tents' canvas, the Gharu'ndim cave's
  exterior and boulder, #3682) keeps its drawn body; an opt-out there needs the source kept as the
  proxy instead. Dressing laid on a source that stays drawn (cave talus, dungeon arches, floor
  decorations) can opt out, because the shell under it still blocks.
- Enforcement. Each owner's automation test draws its Remastered state and calls
  `ExpectCameraBodies` (`AcCameraBodyTestHelpers.h`), which fails on any visible mesh with neither a
  body nor the opt-out; a new owner's test calls it too. Since that accepts every opt-out, an owner of
  architecture also calls `ExpectCameraBlocker`, which fails unless some drawn mesh or camera proxy on
  the actor answers camera queries. A drawn Holtburg addition in the same state
  also logs `has no camera body and no opt-out` at run time. `Mattekar.Rendering.Presentation.CameraCollision`
  covers the rule itself.
- Packaged builds. A cooked game cannot cook collision on demand, so the camera can trace a saved mesh
  only if its triangles were cooked. Every static mesh under `/Game/Mattekar/Rendition` must keep them
  in the cook (a body setup, not simple-as-complex, not "never cook", collision triangles in its
  collision LOD), unless it carries a simple-as-complex core such as the foliage trunk core below. The data validator `UAcAuthoredMeshCollisionValidator` checks this on save; to audit
  everything already saved, run Validate Assets on that folder.
  `Mattekar.Rendering.Presentation.AuthoredMeshCollision` tests the rule on a probe mesh and one saved
  sample, not the whole content set.
- Foliage: trunks block, leaves do not. A mesh with any `MSM_TwoSidedFoliage` material slot (trees,
  palms, ferns, shrubs, rushes, their winter `SM_Bare_*` variants) would otherwise stop the camera on
  every leaf card, frond and twig, which made it pop constantly under trees. Saving such a mesh under
  `/Game/Mattekar/Rendition` derives a trunk core instead (`AcFoliageCameraCore`, the same save hook):
  horizontal slices of LOD0 are chained upward from the base into solid trunk and limb loops at least
  8 cm in radius, and each chain becomes convex hulls named `MattekarTrunkCore`, simple-as-complex.
  A plant with no such trunk (fern, shrub, rush) gets an empty core and the camera passes through it.
  An authored simple-as-complex core (a capsule an importer built) is kept. The validator refuses
  foliage that still traces render triangles; `Mattekar.Rendering.Presentation.FoliageCameraCore`
  tests the derivation on a synthetic tree. Masked two-sided art that is not foliage-shaded (doors,
  reed shades, town dressing) keeps its render-triangle body. The leaves still keep the rain off: the
  same save stores a canopy (`UAcFoliageCanopy`, the lowest and highest leaf over a 16x16 grid of the
  leaf footprint), and the weather shelter test and rain drops find a tree by its trunk body on
  `WeatherBlocker` and test its canopy (`FAcWeatherCanopies`); the validator also refuses foliage with
  no canopy. A trunkless plant has no body to be found by, so it is no cover (it is lower than the
  shelter test's head-height start anyway).
- Native foliage (#8963). DAT-exported scenery (`Rendition/Local`) is built at run time and never saved.
  Its leaves, fronds and needles are cut-out (masked) surfaces, so a native scenery mesh with a masked
  section is a plant: the world streamer's first scenery placement of it derives the same trunk core
  (`AcFoliageTrunkCore`, shared with the save hook) from all of its triangles and cooks it at run time
  (`AcUtil::UseNativeFoliageCameraCore`). The geometry decides, not the sections: many retail trees draw
  their trunk in opaque bark, but small broadleafs share the leaves' cut-out texture, and crossed-card
  trees have no closed trunk at all (their core is empty). The cut-out triangles become the mesh's
  canopy, so weather still finds the crown. Character collision stays with the client. Scene objects
  (the landblock's placed statics) keep their render-triangle body, since doors, grilles and reed
  shades are masked too. `Mattekar.Rendering.Presentation.NativeFoliageCamera` covers the rule.
- Collision LOD (#3510). The cooked body is a second copy of the collision LOD's triangles, so a mesh
  over 10,000 triangles cooks it from its deepest LOD that keeps a twentieth of LOD0's triangles
  (`AcAuthoredMeshCollision::WantedCollisionLod`; never a distant bake). The camera does not need
  LOD0's detail, and LOD0 collision was ~40% of a big building's cooked package. The share was a fifth
  until #4807; many buildings' coarsest LOD keeps 20-30% of LOD0, so they still cooked town-scale
  bodies (the Chaos trimesh is about 92 bytes a triangle). Saving a mesh under
  `/Game/Mattekar/Rendition` in the editor applies it, whichever importer or editor action wrote the
  mesh (#3891: a rebuild recreates its meshes at LOD 0, and most importers never applied the rule); the
  validator enforces it, and `ue/Tools/collision_lod.py` brings saved meshes in line
  without a rebuild.
- No navigation data (#4807). Nothing uses Unreal navigation (the AC client moves everything), but a
  static mesh keeps navigation data by default, so every saved mesh carried a `UNavCollision`: about
  160 MB in a packaged town. Saving a mesh anywhere under `/Game/Mattekar` drops it
  (`AcAuthoredMeshCollision::ClearNavigationData`, the same save hook); `ue/Tools/navigation_data.py`
  reports or resaves the meshes that still have it. The camera body is untouched.

Render triangles are not physical boundaries. EnvCell data has drawing polygons, portal
polygon references into the drawing set, and a separate physics polygon set and BSP.
Portal apertures use translucent, `NoPos` drawing polygons, which would pull the camera
inward if traced. So:

- The EnvCell exporter omits `NoPos` positive faces (`Exporter.CellDrawFaces`), matching
  their missing positive UV stream and the client render. It emits both authored sides
  when present, preserving each side's material and UVs.
- Object meshes (GfxObj / Setup parts) do NOT share that rule: there `NoPos` only means
  the face has no UVs, so a solid-colour face still draws. `Exporter.ObjectDrawFaces`
  omits fully transparent surfaces and missing streams on drawing-BSP portal polygons
  (doorways and windows, many with an opaque surface that would render as a black quad).
  Textured portal streams still draw, including a type-2 negative stream on a `NoPos`
  polygon. Type 1 repeats the positive stream in reverse; type 2 preserves each stream.
- The camera trace still passes through render-only faces and ignores hits on invisible
  components or translucent material sections before choosing the nearest real
  occluder. `ac.CameraCollisionDebug 1` logs accepted and rejected hits (actor,
  component, face index, distance, mesh path; two reports per second; `face=-1` is a simple body), and the pivot's own
  overlaps (`camera collision pivot PUSH`), which push the camera with no hit along the arm. `datpipe inspect-cell`
  prints a cell's drawing, portal and physics polygon counts and portal flags (cell
  `0x016C01C3` is a good test: four translucent `NoPos` portal polygons).

Open improvement: export a dedicated EnvCell collision mesh from
`CellStruct.PhysicsPolygons` and use it instead of render-mesh collision. It would
reproduce AC's physical boundaries directly and cut the EnvCell collision-cook cost, but
it needs a versioned asset/manifest change and a full content rebuild.
