# Particle system offsets (2015 retail client)

Non-ASLR `acclient.exe` (VA = RVA + `0x400000`). Used by
`bridge/src/particle_capture.cpp`, `particle_cell_capture.cpp`,
`particle_policy.cpp`, and `sim_view_substitute.cpp`; the UE side is
[`AcParticles.cpp`](../../ue/Plugins/AcBridge/Source/AcBridge/Private/AcParticles.cpp).

## Functions

| Function | RVA | VA | Signature |
|---|---:|---:|---|
| `Particle::Update` | `0x11CDC0` | `0x51CDC0` | thiscall: ecx=`Particle*`, arg0=type(int), arg1=immortal, arg2=`CPhysicsPart*`, arg3=parentFrame(`Frame*`) |
| `Particle::Init` | `0x11D460` | `0x51D460` | thiscall |
| `ParticleEmitter::UpdateParticles` | `0x11DCB0` | `0x51DCB0` | thiscall: ecx=`ParticleEmitter*` |
| `ParticleEmitter::ShouldEmitParticle` | `0x11D3E0` | `0x51D3E0` | thiscall: ecx=`ParticleEmitter*` |
| `ParticleEmitter::SetParenting` | `0x11CCC0` | `0x51CCC0` | thiscall |
| `CPhysicsObj::CreateParticleEmitter` | `0x10FE30` | `0x50FE30` | uint32 thiscall: owner, info DID, part index, raw `Frame*`, requested emitter ID |
| `CPhysicsObj::CreateParticleEmitterBlocking` | `0x10FE80` | `0x50FE80` | same ABI as normal Create |
| `CPhysicsObj::DestroyParticleEmitter` | `0x10FED0` | `0x50FED0` | int32 thiscall: owner, emitter ID |
| `CPhysicsObj::StopParticleEmitter` | `0x10FEF0` | `0x50FEF0` | int32 thiscall: owner, emitter ID |
| `CPhysicsObj::destroy_particle_manager` | `0x111820` | `0x511820` | void thiscall: owner |
| `CPhysicsObj` base destructor | `0x114830` | `0x514830` | void thiscall: owner; not the scalar-deleting destructor |
| `CPhysicsObj::ShouldDrawParticles` | `0x110930` | `0x510930` | bool thiscall: particle physobj, arg0=degrade distance (float); the emission gate (see "Draw-owned inputs") |
| `CPhysicsObj::UpdateViewerDistance()` | `0x111600` | `0x511600` | void thiscall: `+0x24` = distance from `Render::viewer_pos` to `m_position` via `Position::get_offset`, then `CPartArray::UpdateViewerDistance` |
| `CPhysicsObj::UpdateViewerDistanceRecursive` | `0x111720` | `0x511720` | void thiscall, no stack args: the above, then each child in `+0x44`. Prologue `57 8B F9 E8 D8 FE FF FF 8B 47 44`. Called by the bridge in SIM_ONLY / WORLD_SKIP |
| Render viewer setter (unnamed; inside Chorizite's `GetMouseSelectionPartIndex` range) | `0x14D9E0` | `0x54D9E0` | cdecl, one `Position*` stack arg: `viewer_pos.cell = arg+4`, `Frame::operator=(&viewer_pos.frame, arg+8)`, then the derived D3D view state |

## Struct offsets

From the PDB type table, cross-checked by static analysis.

| Struct | Field | Offset |
|---|---|---:|
| `Particle` | `lifetime` (double) | `+0x10` |
| `Particle` | `c` (Vec3, spin axis) | `+0x7c` |
| `CPhysicsPart` | `pos` (Position) | `+0x30` |
| `CPhysicsPart` | `pos.frame` | `+0x38` |
| `ParticleEmitter` (size `0x98`) | `parent` | `+0x04` |
| `ParticleEmitter` | `physobj` | `+0x4C` |
| `ParticleEmitter` | `info` | `+0x50` |
| `ParticleEmitter` | `particles` | `+0x54` |
| `ParticleEmitter` | `num_particles` | `+0x70` |
| `ParticleEmitterInfo` | `emitter_type` | `+0x38` |
| `ParticleEmitterInfo` | `particle_type` | `+0x3C` |
| `CPhysicsObj` | `m_position` (Position) | `+0x48` |
| `CPhysicsObj` | `m_position.frame` quat | `+0x50` |
| `CPhysicsObj` | `m_position` origin | `+0x84` |
| `CPhysicsObj` | `m_omegaVector` (Vec3, angular velocity) | `+0xF8` |

`Position` = objcell_id + `Frame` @ `+0x8`. `Frame` = quat (qw,qx,qy,qz) @ `0x0`,
`m_fl2gv[9]` @ `0x10`, `m_fOrigin` @ `0x34`; size `0x40`. Within `CPhysicsPart.pos`
that resolves to frame @ `+0x38`, `m_fl2gv` @ `+0x48`, origin @ `+0x6c`.

**Trust warning:** the type-table layout for `Particle` is flagged unverified. The
statically confirmed fields above (`lifetime` `+0x10`, `c` `+0x7c`) are the trustworthy
ones. `Particle+0x20` is **NOT** the frozen start frame -- it evolves with age.

## Executed lifecycle and census

The six owner entrypoints above are prologue-checked before native detours are
installed. Normal Create destroys
an occupied requested ID before attempting initialization, including a failed
replacement. Blocking Create leaves an occupied ID alone, even when stopped.
Stop retains the emitter; Destroy removes it. Requested ID zero is allocated by
retail and must be resolved from the return value, not guessed by the renderer.

The base destructor calls `Destroy` (`0x5145D0`), which destroys its particle
manager directly (`0x51C150`, call site `0x514623`). Observing only the public
manager-reset method misses owner teardown. Retire copies the owner pose before
the original destructor and never registers previously unseen ID-zero particle
children. A complete manager census catches natural emitter expiry; incomplete
enumeration is not an empty manager.

Additional census fields used by `bridge/src/particle_capture.cpp`:

| Structure | Fields / offsets |
|---|---|
| Owner | ID `+8`, part array `+0x10`, cached cell ID `+0x4C`, actual cell pointer `+0x90`, scale `+0x114`, particle manager `+0x128` |
| Part array | setup pointer `+0x54` (setup DID `+0x28`), count `+0x58`, pointer array `+0x5C` |
| Particle manager | buckets `+4`, bucket count `+8`; hash `(id ^ (id >> 16)) % count` |
| Hash node | next `+0`, emitter pointer `+4`, emitter ID `+8` |
| Emitter | ID `+0`, part index `+8`, raw hook frame `+0x0C`, occupied-slot pointer array `+0x5C`, degraded `+0x60`, max distance `+0x64` |
| Emitter timing | creation `+0x68`, admitted count `+0x70`, total emitted `+0x74`, last emission `+0x78`, emission origin `+0x80`, stopped `+0x8C`, last update `+0x90` |
| Emitter info | DID `+0x28`, slot capacity `+0x58`, total-emission limit `+0x60`, duration limit `+0x68` |
| Clocks (RVA) | `Timer::cur_time` `0x4379A8`, physics time `0x4EEE70`; these are distinct clocks |

`leave_cell` clears the actual cell pointer at `0x511A77` without clearing cached
cell ID. Pose presence therefore tests `+0x90`; `+0x4C` alone cannot certify a
live cell. Last-known root pose is marked explicitly and does not claim a valid
part frame from an earlier attachment.

`ShouldDrawParticles` tests the emitter's child physics object: examination byte
`+0x2C` bypasses the gates; otherwise cached distance `+0x24`, max emitter distance,
actual cell pointer `+0x90`, and the cell's `+0x68` virtual slot decide eligibility.
The verified leaves are RVA `0x1275F0` (true) and `0x1339F0` (landcell `+0x104`).
Unknown leaves remain unknown; capture does not call an unverified virtual method.
This current eligibility is separate from `degraded_out`, the last applied update.

### Script attribution (v166, #4742 S2)

Which PhysicsScript created an emitter rides its CREATE event (`AcParticleEvent.script_id`). Every script-driven
create runs inside `ScriptManager::UpdateScripts` (`0x51BFB0`, prologue `53 56 8B F1 8B 46 04 33 DB 3B C3 74`): it
loops `ScriptManager::NextHook` (`0x51BF20`, prologue `8B 41 0C 40 89 41 0C 8B D0 8B 41 04`) and executes each hook
it returns on the manager's physics object before asking for the next. `ScriptManager`: physics object `+0`,
`curr_data` (`ScriptData*`) `+4`, `last_data` `+8`, `hook_index` `+0xC`, `next_hook_time` (double) `+0x10`.
`ScriptData`: `start_time` (double) `+0`, `script` (`PhysicsScript*`) `+8`, `next_data` `+0xC`; the script's DID is
at DBObj `+0x28`. NextHook's hook always comes from `curr_data` (live-verified: town torches re-fire `0x330006DA`,
an Olthoi Worker's Create script `0x33000232`, Flame Bolt's Launch `0x3300011B` and Explode `0x3300011E`).

The bridge detours both: UpdateScripts records its physics object for the run (restoring the outer one after), and
NextHook records the returned hook's script. A Create on that same object while it is set is that script's. An
animation hook's create (the cast windups, #4742) runs outside UpdateScripts and carries 0, as does a create the
reader's event ring missed.

### Static-parent cell snapshot

`CPhysicsObj::set_parent` at `0x516650` passes the parent's actual cell to the
child before updating the part/hook frame. A displaced hook does not choose a
different cell. For uncaptured DAT placements the bridge exports cell presence
and the verified `IsInView` result, never a guessed UE frustum/PVS result.

- SmartBox global RVA `0x43DA58`, landscape pointer `+0xB0`; landscape width `+4`
  and block pointer array `+8`. A dungeon can legitimately have a null array.
- Landblock DID `+0x28`, side-cell count `+0x48`, cell array `+0x90`; landcell
  stride `0x108`, DID `+0x28`, visibility `+0x104`. Only 8x8 blocks instantiate
  static objects (`CLandBlock::init_static_objs`, `0x531780`). Cell index is
  x-major: `x * 8 + y`, ID suffix index plus one.
- `LScape::draw_check_blocks` (`0x5069E0`) clears cell visibility every draw.
  `landcell_check` (`0x505B00`, verified in disassembly) combines view clip tests
  across views, using the block's height bounds and the 24m grid. It preserves
  nonzero visibility found by an earlier view. This is the state at EndScene.
- `CEnvCell::GetVisible` (`0x52E870`) reads buckets RVA `0x41ED9C`, bucket count
  `0x41EDA4`, element count `0x41EDA8`; nodes are ID/next/cell at `+0/+4/+8`.
  Present env cells use the always-true `IsInView` leaf, not `DrawnThisFrame`.
- Lower-resolution blocks are deliberately excluded from this static-parent
  snapshot.

Capture is bounded, guarded and all-or-nothing, with separate fault/truncation
flags. It executes on the existing EndScene thread before the world publication
guard opens. No extra hooks, native calls, or IPC pointers are introduced.

World degrade settings come from fixed row RVA `0x41FC7C`, distance offset
`0x41FC68`, byte auto-selector `0x41FC78`, manual bias `0x467318`, adaptive bias
`0x46731C`, and shared-sort XY distance squared `0x46C208`. Temporary creature
view uses SmartBox's saved world-disable state (`+0xD4` when `+0xBC` is active),
not the UI-overridden global at RVA `0x4452F4`. Pointer identity checks against
SmartBox's object-maint and player anchors guard these reads.

## Draw-owned inputs to the emission gate

Emitter creation is simulation-side: every create observed in `RENDER` and `SIM_ONLY`
came from `CPhysics::UseTime` (`0x50A420`) -> `CPhysicsObj::update_object` (`0x516810`) ->
`UpdateObjectInternal` -> `ScriptManager::UpdateScripts` (`0x51BFB0`) ->
`CreateParticleHook::Execute` (`0x527AC0`) -> `create_particle_emitter`, and
`ParticleManager::UpdateParticles` (`0x51C330`, which drives `ParticleEmitter::UpdateParticles`
`0x51DCB0` and its `ShouldDrawParticles` call at `0x51DCD6`) runs from the same `UseTime`,
never from `SmartBox::Draw`. What the draw owns is what `ShouldDrawParticles` reads:

| Input | Written by (draw) | Read by |
|---|---|---|
| `Render::viewer_pos` (static `Position`, RVA `0x41FF10`; cell id `+4`, `Frame` `+8`) | `SmartBox::RenderNormalMode` `0x453BCF`: `lea edx,[esi+8]; push edx; call 0x54D9E0` -- the SmartBox viewer Position (SmartBox `+8`, the camera the bridge already publishes) | `CPhysicsObj::UpdateViewerDistance()`, `CPhysicsPart::UpdateViewerDistance`, `CLandCell::GetViewerDistance`, `Render::viewconeCheck`, the D3D light/position push |
| `CPhysicsObj +0x24` cached viewer distance (and the part viewer/degrade fields, `deg_level`) | `RenderDeviceD3D::UpdateObjCell` / `DrawBlock` -> `CPhysicsObj::UpdateViewerDistance(CYpt, Vector3*)` per drawn object; `LScape` -> `UpdateViewerDistanceRecursive` for statics | `ShouldDrawParticles` (distance vs `ParticleEmitterInfo` max), `ShouldEmitParticle`, degrade selection |
| `CLandCell +0x104` visibility (dword) | `LScape::draw_check_blocks` `0x506A2B` clears to 0 every draw; `landcell_check` `0x505B2B` sets 1 for cells in the client frustum | `ShouldDrawParticles` through the landcell `IsInView` leaf (`0x5339F0`); the bridge's particle-cell channel |

With the world draw skipped (`SIM_ONLY`), none of these inputs advance: a new
emitter's particle physobj keeps `+0x24 = FLT_MAX` (it has id 0, is not in
CObjectMaint and not in its owner's `+0x44` child list, so owner-recursive updates
never reach it -- only the draw does), `Render::viewer_pos` stays at the last drawn
camera, and new landcells read 0, so every emitter is `degraded_out` and emits
nothing. `bridge/src/sim_view_substitute.cpp` supplies the three inputs from the
publish walk while the world draw is skipped. Static landblock objects (DAT
placements outside CObjectMaint) are not updated; the mirror does not read their
emitters.

Probe gotcha: Frida `Interceptor.attach` on an address the bridge already MinHooks
(`create_particle_emitter`, `SceneTool::StartFrame`, `SmartBox::Draw`) never fires; hook a
pristine callee (`ParticleManager::CreateParticleEmitter` `0x51C1F0`) or a caller instead.
MCP tool calls serialize behind a running probe, so drive the trigger (cast, teleport) from
inside the probe or issue it immediately before the probe starts.

## Verified simulation behavior

Birth and update behavior is read from `Particle::Init` and `Particle::Update` in
the executable (not only `ACE.Server.Physics`). The UE motion/component tests
exercise these rules; they are not a byte-for-byte trajectory comparison.

- `Particle::Init` seeds **no** random initial rotation.
- Birth rotation is type-selective: rotate A for types 2/3/4/5/8/9, B for 8/9,
  and C for 9. Types 4/9/11 inherit the selected parent quaternion before their
  axis-angle spin; that does not make every stored spin vector local.
- Non-rotating types retain world-identity part orientation before draw facing,
  including parent-local particles. `makeParticleObject` sets state `0x1001`
  at VA `0x51316F`. On every parent update, `UpdateChild` calls `set_frame`, but
  its state-`0x1000` test at `0x514BF4` skips `CPartArray::SetFrame`; the same
  guard exists in `UpdatePartsInternal`. The child object frame changes without
  rotating the particle parts. Part construction initializes an identity
  quaternion (`0x50E57E`), and fixed-facing draw leaves it unchanged (`0x50EA8E`).
  Shipped emitter `0x3200052F` (setup `0x02000920`) exercises Still + parent-local
  + fixed facing; it must not inherit a later parent turn (a finite emitter under a
  rotated player part keeps part quaternion `(1,0,0,0)`).
- Spawn-offset range is `(max-min)*rand+min`; `scale_rand`/`trans_rand` apply
  per-particle jitter. Clamps verified statically against `CParticleEmitterInfo::GetRandom*`.
- **Independent emitter spin does not exist.** `m_omegaVector` is zero and the
  portal object root is static; the animated layer is the selected `CPhysicsPart`
  frame. Treating the static root as the emitter frame is a bug -- the classic
  portal's single type-9 emitter has an upright pure-yaw parent
  (`parentQ = (-0.445, 0, 0, -0.895)`) but a heavily tilted (~145 deg) particle
  physobj (`physQ = (0.298, -0.665, 0.331, 0.599)`), and that tilt is what supplies
  the rendered Z/up term.
- `ParticleEmitter.parent_offset` is identity rotation with origin `(0,0,0.15)`;
  the emitter physobj frame exactly equals the portal's live part-0
  `CPhysicsPart.pos.frame`. It does not come from the sorting sphere.

## Measured values (classic portal, setup `0x020001B3`, type 9 = ParabolicLVLALR)

The observables to re-measure against if the swirl regresses.

| Quantity | Measured |
|---|---|
| stored per-particle `c` (constant direction) | `(0.8, 0.6, 0)`, ratio ~1.32 |
| near-birth rendered quat | `~(0.44, -0.19, 0.11, 0.87)` |
| rendered rotation axis | `(-0.92, 0.22, -0.32)` -- the `-0.32` is the Z/up term |
| portal parent object quat | `(-0.445, 0, 0, -0.895)` (pure yaw, upright, static) |
| particle physobj quat | `(0.298, -0.665, 0.331, 0.599)` (tilted ~145 deg) |

Live particles carry different frozen start-frame quaternions across the 12 emission
slots -- a consequence of the animated part frame, not of any emitter spin.

**Spin sense:** `+P.C` matches acclient's counterclockwise rotation. An extra negation
runs it backwards. The AC-to-UE quaternion conversion already accounts for the
reflected Y basis, so the client's rotation vector is used unchanged.

**Material** (UE side): the additive master performs retail's gamma-space add
against the scene behind each quad, scaled by the emitter's expected overlap
(`docs/particle-fidelity.md`). The portal source
texture is 64x64 native with raw AC UVs `[0,1]`, and the mesh is the native GfxObj
at 1:1 scale.

## Inverse-alpha surface blending

Read-only executable inspection of `SetSurface` (`0x59D520`) establishes blend
precedence independently of the exporter's inverted texture representation:

- `0x59D703..0x59D765`: Alpha (`0x100`) wins over InvAlpha (`0x200`). InvAlpha
  alone selects source INVSRCALPHA, destination SRCALPHA; Additive (`0x10000`)
  changes only the destination to ONE.
- `0x59D88D..0x59D893` passes EDI as the source and EBP as the destination to
  `0x5A3CA0`. That function writes D3D render states 19 (source) and 20
  (destination), confirming the argument order rather than guessing from registers.
- The ordinary texture-stage alpha operation is MODULATE of TEXTURE and DIFFUSE.
  `SetCurrentMaterial` (`0x5A0FF0`) selects material diffuse color. For raw texture
  alpha T and material diffuse alpha A, the inverse source factor is `1 - T*A`.
  Exporting `1-T` and then multiplying by A is not equivalent while fading.
- `0x59D807..0x59D837` replaces alpha-tested blends with ordinary alpha-over when
  material `has_alpha` is true. Non-clip inverse/additive blends are retained.
  Surface Translucent (`0x10`) also replaces an alpha-tested blend.
- `CPhysicsPart::SetTranslucency` (`0x50F140`) sets the no-draw bit at exactly
  translucency 1 before changing material alpha. Fully transparent parts remain
  hidden; inverse blending is not grounds to revive them at zero opacity.

The particle masters undo the existing ACTX texture inversion and apply blend
inversion after alpha modulation. Alpha precedence and clip fades use the raw
texture value. This does not implement the still-missing full-opacity hybrid
alpha-test/depth pass. No inverse-alpha binding occurs in the current particle
archive; verification uses constructed material fixtures, not a claimed live
retail inverse-alpha effect.

## How a particle sprite reaches the screen (darkness cards, #4657)

Read live in dungeon 02DC (`re/tools/frida/darkness_card_draw_state.js`) for the darkness
sprite GfxObj `0x01001A6F` (texture `0x06003E93`), 76 cards within reach:

- `CPhysicsPart_Draw` (`0x50E270`) runs once per part per frame; `RenderDeviceD3D_DrawMesh`
  (`0x5A1970`) returns `OUTSIDE_VIEWCONE_ODS` (1) or `INSIDE_VIEWCONE_ODS` (2). Every card
  inside the view cone was queued: `D3DPolyRender_AddMeshToAlphaList` (`0x59D240`, mesh,
  subset, surface on the stack; each list holds at most 3000 entries and drops the rest) and
  drawn by `D3DPolyRender_FlushAlphaList` (`0x59E3F0`). All 66 observed cards inside the
  cone were queued and drawn; no other cap, cell clip plane or scissor was observed (full
  viewport, `CLIPPLANEENABLE` 0, `SCISSORTESTENABLE` 0).
- Draw state: `ZENABLE` 1, `ZWRITEENABLE` 0, `ZFUNC` LESS, `ALPHABLENDENABLE` 1,
  SRCALPHA / INVSRCALPHA, no alpha test, fixed function (no shaders). Stage 0 modulates
  texture by diffuse for colour and alpha; diffuse comes from the vertex colour
  (`DIFFUSEMATERIALSOURCE` COLOR1), which is `0xFFFFFFFF`. The flush sorts the cards far to
  near, so stacked cards multiply.
- The mesh is a 1.45 x 1.4 m quad in the GfxObj's x-z plane (two faces, 4 triangles), scaled
  by the particle's scale (the world matrix rows have length 8 for scale 8).
- **The billboard faces the camera's position, not the screen.** Its normal points from the
  card to the camera, so a card off to the side or below the camera stands oblique at its
  own distance and mostly behind nearer floor and walls. Measured per card: one 4 m ahead
  darkened only the cells above its middle not hidden by nearer geometry (80-90% kept); cards
  0.3-0.5 m ahead in view depth, or behind the camera, changed no measurable pixel.
- Texture `0x06003E93`: black, alpha 59/255 in the middle, reaching 0 at 0.406 of its width,
  so the darkness reaches 0.406 x 1.45 m = 0.59 m x scale from the card's middle.

## Live probing technique

Use the ac-bridge `run_frida_probe` tool with inline JS
(`Process.getModuleByName('acclient.exe').base`).

To cap acclient to one particle per emitter for a single-quad A/B comparison, hook
`ShouldEmitParticle` @ `0x11D3E0` and in `onLeave` do `retval.replace(0)` when
`self(ecx)->num_particles(+0x70) >= 1`. This caps ~99% of emissions. The probe tool
limits each run to 30s, then restores.

Mattekar's own side has `ac.ParticleMaxAlive 1` (0 = off) to isolate a single quad;
allow ~2s to settle.
