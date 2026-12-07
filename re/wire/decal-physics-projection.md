# Decal physics projection

The x86 Decal hook `IACHooks.GetPhysicsObjectPtr(id)` returns a process-local
pointer for a positioned actor. Installed VTank's waypoint logic asks for
the local player and reads the cell id and landblock-local origin before
calling `SetAutorun`. An isolated sidecar probe supplying those fields
reached the same movement call as retail. UtilityBelt Nametags reads the
distance field for the actor it just requested.

| Byte offset | Type | Field |
| --- | --- | --- |
| `0x08` | uint32 | Object id |
| `0x10` | pointer | Part array, including the setup's collision shapes below |
| `0x20` | float | Distance to the local player in metres |
| `0x4C` | uint32 | Cell id |
| `0x50`, `0x54`, `0x58`, `0x5C` | float | Quaternion W, X, Y, Z |
| `0x60`..`0x80` | float[9] | Cached rotation matrix, consecutive rows |
| `0x84`, `0x88`, `0x8C` | float | Landblock-local X, Y, Z |
| `0xA8` | uint32 | Physics state word |
| `0xC4` | pointer | Movement manager; the local player's only (below) |
| `0x114` | float | Uniform object scale |

Retail reads for the local player reported zero distance. Nearby actors
reported the Euclidean distance between their origins. Translate X and Y by
192 metres for each landblock step before comparing origins in different
landblocks. The cell id's high byte indexes east and the next byte indexes
north.

The sidecar projects its latest accepted actor position into read-only bytes
at those offsets. A lookup samples the distance against the current player
position. Pose updates refresh the quaternion, cached matrix and origin together.
Unspecified bytes are zero. The address belongs to that live actor
in this sidecar, and the caller must look it up again after the actor leaves
the world. A missing actor or player pose returns `S_OK` and a null pointer.
An absent output parameter returns `E_POINTER`.

VTank's private geometry lookup names position-relative offsets and authored
dimension callbacks over this projection; see
[the geometry boundary](decal-vtank-geometry.md).

## Physics state word

Installed VTank decides whether a door is open by reading the 16-bit value at
`0xA8` and testing `0x4`, the Ethereal state flag. Its automatic door and
lockpick logic and its object diagnostics share that test. A stock
observation on the 2015 client created a door (setup `0x0200024F`) and read
the same object's state before and after two ordinary uses: `0x00010018`,
`0x0001001C`, `0x00010018`. The test therefore reads closed, open, closed.
Private proof is retained under `Y:\AC\Reports\7006`.

The sidecar publishes the whole 32-bit state word at `0xA8`. A create object
message sets it from its physics description, including a repeated create at
the same instance, which keeps the published pointer. A SetState
message (`0xF74B`; [physics messages](physics-messages.md)) replaces it only
when its instance timestamp equals the object's current instance and its
state timestamp is not older than the object's state timestamp, compared with
16-bit wraparound; an equal timestamp is accepted. An accepted update also
records its state timestamp. A SetState for an unknown object, a stale
instance or an older state timestamp leaves the word unchanged. Replay of the
sidecar's message log applies the same rule, so a replayed session ends with
the same word as the live one.

## Player motion state

UtilityBelt 0.2.7's Movement tool (its movement HUD, drawn every frame while
enabled, and the `getmotion` expression) reads the local player's motion
state through this pointer. The stock chain is qualified in
[the bridge hot path](../offsets/bridge-hot-path.md#motion-state-anim_state):
`0xC4` addresses the movement manager, whose first word is the motion
interpreter. Interpreter fields:

| Byte offset | Type | Field |
| --- | --- | --- |
| `0x08` | pointer | The physics object |
| `0x18` | uint32 | Raw current hold key (1 none, 2 run) |
| `0x1C`, `0x20` | uint32 | Raw style and forward command |
| `0x48` | uint32 | Interpreted style |
| `0x4C`, `0x50` | uint32, float | Interpreted forward command and speed |
| `0x54`, `0x58` | uint32, float | Interpreted sidestep command and speed |
| `0x5C`, `0x60` | uint32, float | Interpreted turn command and speed |

The interpreted lanes are the raw lanes after hold-key and run-rate
adjustment: running reads RunForward with the run rate as its speed, and a
left turn or sidestep reads the right command with a negative speed.

For the local player only, the sidecar publishes a host-owned manager and
interpreter, stable for the session. It takes the raw state from the
player's latest outbound MoveToState (`0xF61C`) and interprets it as native
movement does, with the run rate from the player's effective Run skill and
burden. Before the first MoveToState it reads at rest: NonCombat style,
Ready, no sidestep or turn, unit speeds, hold key none. Other actors keep a
null pointer. Releasing a sidestep or turn clears its command but keeps that
lane's last speed, as stock does. Not yet followed: server-controlled moves (a
MoveTo while using an object). The transient state at `0xAC` stays zero
(stock read 0x83 throughout).

A sim-only stock qualification (private, `Y:\AC\Reports\7022`) confirmed the
chain is stable across rest, run, sidestep and turn, and that `0x08` matches
the owner. Hold key read 1 at rest and 2 after RunLock, staying 2 after
stopping; Ready read speed 1, Run 3.71; a right sidestep read speed 3 and a
right turn 1.5. Its hidden input moved the player without sending a
MoveToState, so that run does not prove the outbound source; native's owned
projection from MoveToState stays the source until a live input run does.

UtilityBelt's movement tool also calls the client directly (#7191). The
sidecar answers both entries in its UtilityBelt compatibility layer:

- `getmotion` calls `CObjectMaint::GetObjectA` (`0x00508890`, thiscall) on
  `*(0x00842ADC)`. The sidecar returns the same physics projection as
  `GetPhysicsObjectPtr`, or null. Only the player's projection has a movement
  manager, so `getmotion` on another actor still reads a null chain.
- `setmotion` and `clearmotions` call `ACCmdInterp::SetMotion` (`0x0058C140`,
  thiscall) with a motion and on/off, on the interpreter at
  `*(*(0x0083DA58) + 0xB8)`. The sidecar publishes a readable root there and
  keeps the held set of the movement tool's motions: WalkForward and
  WalkBackwards (forward and backward), TurnLeft, TurnRight, SideStepLeft and
  SideStepRight. It ignores any other motion and logs it.
- UB's `Walk` pseudo-motion stores the raw hold key at `0x18` (1 walk, 2 run)
  and then re-issues its held motions. The sidecar reports a value there that
  differs from the player's own last request as the plugin's walk or run, and
  holds run until the plugin asks to walk.

Each change to the held set goes to the session as the `SetMotion` action
([native-decal-actions.md](native-decal-actions.md)): a mask of
`AcInputButtons` directions plus run. The session treats the plugin's
directions as held keys alongside the player's own. With none of the player's
own directions held, the plugin's walk or run applies. Stop ends the plugin's
held directions as it ends held keys, until the plugin releases and holds them
again. The session releases them when the set empties, the character resets or
the sidecar process ends.

## Collision shapes behind the part array

A stock automatic-cast observation on the installed 2015 client followed
VTank's physics pointer into its part array and setup. The consumer read the
part-array state word, the setup's cylinder count, and the sphere-array storage.
At the observed sphere access, the JIT instructions copy a complete 16-byte
record with two 8-byte loads. This establishes collision-shape consumption;
whether the missing chain explains native spell rejection requires a separate
automatic-cast acceptance.

| Owner | Byte offset | Type | Field |
| --- | --- | --- | --- |
| Part array | `0x00` | uint32 | State; observed zero for this setup-backed actor |
| Part array | `0x54` | pointer | Setup |
| Part array | `0x60`..`0x68` | float[3] | Object scale X, Y, Z |
| Setup | `0x28` | uint32 | Setup data id |
| Setup | `0x48` | uint32 | Cylinder count |
| Setup | `0x4C` | pointer | Contiguous cylinder records |
| Setup | `0x50` | uint32 | Sphere count |
| Setup | `0x54` | pointer | Contiguous sphere records |

A sphere is 16 bytes: center X/Y/Z followed by radius. A runtime cylinder is
20 bytes: low point X/Y/Z, height, then radius. The installed client's
`CCylSphere::UnPack` at `0x0053B6C0` reads radius before height from the packed
stream but stores them at runtime offsets `0x10` and `0x0C`, respectively.
The DAT decoder's radius/height declaration order must therefore be converted.

The observed setup `0x020007DD` had no cylinders and two spheres. Its object
and part-array scale were both 0.95, while the sphere records retained authored
setup coordinates and radii. The projection likewise keeps shapes unscaled;
applying the scale to both the records and the part array would double-scale
the consumer's geometry. The separate height/radius callbacks remain scaled.

The host owns each setup's decoded shape storage and each published part array.
Pointers remain stable across repeated lookups and pose updates. Empty arrays
have count zero and a null data pointer. A missing DAT setup leaves the part
array pointer null and is retried on a later lookup. Session reset invalidates
these process-local pointers along with the existing physics receiver contract.
Private runtime traces are retained under
`Y:\AC\Reports\6617\pointer-read-20261204\`.

The retail global `CPhysicsObj::player_object` (`0x00844D68`) names the local
player's physics object, and a UtilityBelt feature reads it directly rather than
asking `GetPhysicsObjectPtr` (#5625). Where the sidecar maps UtilityBelt's
compatibility image, it serves that global from a read-only data page. While the
player has a pose, the global points at a sidecar-owned copy of the player's
projection, refreshed before and after each frame's dispatch. Out of world it is
null. The copy outlives the actor, so the global never points at a released
actor; bytes past the projection read as zero.
