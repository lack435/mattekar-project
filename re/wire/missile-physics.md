# Missile physics in the resident shadow

## Entry, clock and vectors

A new server object takes its position and quaternion from PhysicsDesc.
The description applies state, scale, friction and elasticity, then velocity
and omega (CPhysicsObj::set_description, VA 0x515A40). The acceleration
vector in PhysicsDesc is a wire field. The object derives acceleration
from gravity and support, as for [ordinary objects](object-update.md#proposed-frame).
Velocity is capped at 50 m/s. The ordinary integration adds
`v * dt + a * dt^2 / 2` and advances velocity by `a * dt`. The
vertical acceleration is -9.8 m/s^2 with the gravity flag and without
walkable support. Friction is applied on walkable support only.
There is no airborne drag term in CPhysicsObj::UpdatePhysicsInternal
(VA 0x5111D0). Omega rotates the frame, and AlignPath (0x100)
faces the displacement for a translating frame (VA 0x5161B0).

Entry stamps the object with Timer::cur_time (VA 0x516C70) and enables it
if non-static. Placement for a missile disables the downward support
probe. CPhysics::UseTime (VA 0x50A420) invokes the world physics work
once at least 1/30 second has elapsed, including for missiles. Within
that tick an object uses its own activation stamp and ordinary 0.2-second
quanta. A launch between world ticks can have a short first substep.

VectorUpdate applies a strictly newer vector timestamp for the current
instance (VA 0x452200). A vector update to an already active object keeps
its clock. The setter reactivates a non-static inactive object and stamps
the current time (VA 0x511EC0). SetState likewise requires a strictly newer
state timestamp (VA 0x452110). Neither operation by itself relocates the
object. A matching DeleteObject removes the instance (VA 0x451EE0).
Impact and zero velocity can leave an object resident until that message.

## Collision and impact

CPhysicsObj::get_object_info (VA 0x512790) maps physics-state Missile
(0x40) into transition flag 0x8. CTransition::init_object (VA 0x50A910)
disables step-down for a missile. The ordinary radius subdivision and
cell ordering still apply. After validating each insert, stop the
missile sweep on a valid collision normal (VAs 0x50C8C0, 0x50CB9E).
An insert rejected at impact restores the last committed origin and
cell. The normal is carried into velocity response.

For an airborne missile, BSP collision uses the primary sphere only
(VA 0x53B1A0). A hit records the transformed polygon normal and rejects
the substep (VA 0x53ADF0). Unlike the ordinary airborne branch, it
does not search for a walkable plane under that overlap. For a primitive
sphere or cylinder the airborne missile similarly tests its primary
sphere and rejects the overlap with the obstruction normal (VAs
0x5387C0, 0x537F70, 0x53C1A0, 0x53BA10). These paths do not perform
an exact time-of-impact adjustment. The polygon and primitive helpers
also accept a distinct transition flag (0x40) for that correction,
which the ordinary physics-object update does not supply. Terrain
keeps the ordinary contact-plane test and vertical penetration
correction (VA 0x50DAE0). That can commit support on the first
collision before the missile sweep ends. Water depth still applies and
missiles can traverse an entirely wet landblock (VA 0x533C60).

Collision candidates in physics state Missile are ignored (VA 0x50D980).
The same routine excludes non-target ethereal weenies for a moving missile.
The object transition has no target ID for this update path (VA 0x50A8A0).
When the moving projectile is ethereal, a non-static object's overlap is
nonblocking even in placement. Static scenery remains eligible
(CPhysicsObj::FindObjCollisions, VA 0x50FB20).
An environment collision start and a collision with an object that reports
it clear Missile, AlignPath and PathClipped (VAs 0x513AC0, 0x513B60).
In the dynamic-object report, target state IgnoreCollisions (0x10)
skips that clear (VAs 0x513BA5, 0x513BCC, 0x513C83). The target can
still be solid and stop the sweep. Target state ReportAsEnvironment
(0x200000) delegates to the environment report before that check
(VA 0x513B70). Inelastic (0x20000) is independent and zeros velocity on
collision through the ordinary feedback path (VA 0x515280).
The next accepted server state or vector update still applies.

## Collision scale from launch scripts

The local player participates in the resident object's collision search.
The projectile uses the player's resolved pose, current physics flags, and
setup primitives, just like any other candidate. In the indoor Flame Bolt
trace, the hit was against the player's upper sphere (0.48 m radius).
Two player bodies can overlap unless either is impenetrable or they share
player-killer or player-killer-lite status. The player and status checks in
the collision candidate routine use the public weenie description flags
(VA 0x50FB20).

PlayScriptType (0xF755) resolves the script type and intensity against the
object's 0x34 script table. The first qualifying intensity threshold wins.
PlayScriptId addresses a 0x33 script directly. The script manager queues
the next script at the preceding script's end (VA 0x51BE40), and runs the
due hooks after the object's transition (VAs 0x5161B0 and 0x51BFB0).
Its due-time check reads the world timer (0x8379A8 at VA 0x51BFC0).
The object's 0.2 s catch-up loop advances a separate timer (0x8EEE70 at
VA 0x516969). A hook already due by the world tick runs after the first
sweep on that tick, even when that sweep's substep time precedes it.
The immediate Scale hook (VAs 0x527A40 and 0x5141A0) updates the sphere
scale for the next transition. The shadow reproduces these instantaneous
scripted scales for missiles.

The Flame Bolt launch uses table 0x34000005, type 4, intensity 0, which
selects script 0x3300011B. Its first hook at time 0 sets scale 2 with
zero duration. A retail trace at the bind point measured radius 0.10 m on
the first sweep and 0.20 m thereafter. The sweep step length remains bounded
by the current primary sphere radius (VA 0x50AB80).

## Recorded boundary

In the outdoor capture object 0x80002049 enters cell 0x06030032 with
velocity (-11.485421, -9.613669, -0.813933) m/s and no gravity flag.
Retail stays in that cell on frames 475349 and 475350 with the same pose.
It crosses to 0x0603002A on 475351 and holds that pose on 475352. At
475366 the server state and zero-vector updates are in the watermark.
A later delete removes the object. Pose changes between the paired
frames agree with the launch velocity. The capture stores publication
times and message watermarks, so the exact physics ticks between those
publications are unavailable. A comparison that uses publication time
as update time can choose the right destination cell at a different
publication and can stop on a different final sample when the stop
message arrives between physics ticks.

The outdoor capture first publishes object 0x80002052 on frame 477160,
after its launch, ethereal state and zero linear velocity are already
in the watermark. Retail keeps the reported launch origin and cell
0x0603002A, with no support, across all 58 eligible samples. Its angular
velocity remains nonzero in the stop message.
