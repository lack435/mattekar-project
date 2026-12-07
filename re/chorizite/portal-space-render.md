# Portal-space rendering -- RE reference

How the retail `acclient.exe` renders the iconic teleport/recall **"portal space"** (the
swirling blue/purple wormhole with "In Portal Space -- Please Wait..."). Live-verified on the
2015 client (bridge-injected, LAN ACE) via Frida backbuffer capture + draw-call backtraces
2026-07-12. Directly relevant to the UE
reproduction of portal space.

RVAs are module-relative (`acclient.exe` base `0x400000`, no ASLR).

---

## TL;DR

Portal space is **NOT** the world renderer, and it is **NOT** a black gap. During a teleport the
world path is skipped (`viewer_cell == null` -> `RenderNormalMode` not called), the framebuffer is
cleared to black, and then a **fullscreen 3D "viewport" UI element** draws the wormhole *over* the
black during the **UI pass**. It is the same `CreatureMode` / `UIElement_Viewport` widget AC uses
for the character-creation 3D preview and paperdolls.

```
Client_UseTime (0x011FA0)
  SceneTool_StartFrame (0x03E6A0)      -> Clear(color=BLACK) + BeginScene
  SmartBox_Draw (0x055610)             -> DrawNoBlit (0x054CC0): viewer_cell==0 so RenderNormalMode SKIPPED
  SceneTool_EndFrame (0x03FCD0)
     RenderUI_RenderObjects (0x0488A0)          <-- the UI pass
        UIViewportObject_Render (0x295F50)       <-- fullscreen portal viewport element
           SetViewport(fullscreen); Clear(ZBUFFER only, keep black)
           CreatureMode_Render (0x052A10)        <-- draws the wormhole scene
              D3DPolyRender_DrawMesh -> DrawIndexedPrimitive   (tunnel: 2 subsets)
```

Backtrace proof (every wormhole draw): `DrawIndexedPrimitive <- D3DPolyRender_RenderMeshSubset <-
D3DPolyRender_DrawMesh <- D3DPolyRender_FlushAlphaList <- CreatureMode_Render <-
UIViewportObject_Render <- RenderUI_RenderObjects <- SceneTool_EndFrame`.

## Why this was easy to get wrong

The obvious render trace (`SmartBox_Draw -> DrawNoBlit -> RenderNormalMode`) shows the world is
*not* drawn when `viewer_cell` is null ([smartbox-camera.md](smartbox-camera.md)), and
`SceneTool_StartFrame` clears to black -- so a naive read (and ADR 0012's original "correction #2")
concludes portal space is a black screen. It isn't: the wormhole is drawn from the **UI element
tree**, a completely separate path. It also **spins up ~640 ms into the gap** -- the *first* gap
frame really is black (the effect isn't up yet), so a single-frame capture misleads. Capture the
**whole gap as a time series** (see `portalspace_capture.js`).

## Anatomy of the scene (`CreatureMode`)

`CreatureMode` (embedded in `UIElement_Viewport` as `__base_1`) holds `creature_mode_objects`
(m_data@+0, m_num@+8), `creature_mode_lights`, `creature_cell` (@+0x18, a `CEnvCell`), and a fixed
`creature_view_frame` camera. `CreatureMode_InitializeScene` (0x052360) allocates an **empty**
`CEnvCell`; the black background is that empty cell, not a DAT environment containing the tunnel.

A corrected live `CreatureMode_Render` object walk pins the scene's sole object as Setup
**`0x02000306`**. That Setup contains two placed copies of GfxObj **`0x0100080B`**, which is the
tunnel band. The earlier zero-DID result called `GetSetupID` at a wrong RVA and led to the incorrect
"tunnel is cell environment / lone object is the player" inference. The purple player flecks are a
separate effect whose exact emitter/setup remains unpinned.

| Piece | What | Detail |
|---|---|---|
| Tunnel | Setup `0x02000306`, two placed copies of GfxObj `0x0100080B` | ordinary DAT object geometry, not the cell environment |
| Player | separate representation not yet pinned | the purple dissolve/reform flecks |
| Camera | `creature_view_frame` (ANIMATED -- see "Motion") | the "flying" is camera orbit + mesh roll over the static DAT texture, NOT a fixed camera |

## The tunnel mesh (dumped)

The wormhole uses **one VB + one IB** with **two material subsets**. The client submits that band
twice per frame (four `DrawIndexedPrimitive` calls total): outer + inner for the base transform,
then outer + inner again with the local X/Z axes negated (a 180 deg Y flip). Extracted live via
`portalspace_geom_dump.js` -> `re/assets/portal-space/`; the two-instance transform was captured
separately while matching the 352-vertex/480-triangle draw.

| | value |
|---|---|
| Vertices | **352** (VB 15488 B, `D3DPOOL_MANAGED`, usage 0 -> lockable) |
| FVF | **`0x252`** = XYZ + NORMAL + DIFFUSE + **2x UV**, stride **44** |
| Indices | **1920** 16-bit (IB 3840 B, MANAGED), 2 subsets: 160 tris (startIdx 0) + 480 tris (startIdx 480) = **640 tris** |
| Shape | a **static curved band/arch** (bbox x +/-56, y 0->56, z +/-5.5), submitted twice with the second instance X/Z-flipped; NOT a full tube |
| Animation | **VB and both source textures are byte-identical every frame** -- motion is entirely the per-frame WORLD/VIEW transforms (see "Motion"). |
| UVs | tile **~43x in U, ~7x in V** -> the concentric spiral rings |

The full-tunnel look is the two placed copies of this textured band, framed by black, with the
scene camera/FOV -- not a literal tube of geometry. DAT Setup `0x02000306` carries those two
placements directly: both use GfxObj `0x0100080B`, origin `(51,0,0)`, with the second copy rotated
relative to the first. A generic export of the complete Setup is 704 vertices / 1280 triangles.

## Motion (live-measured 2026-07-12 -- CORRECTS the earlier "static camera / texture-only" read)

An earlier draft here claimed the camera was fixed and the "flying" was purely the swirl texture.
That was **wrong**. Re-probed live by reading `GetTransform(WORLD/VIEW/PROJECTION)` at every tunnel
`DrawIndexedPrimitive` across a full Marketplace-recall gap (`portalspace_motion_probe.js`). The VB is
static, but the per-frame transforms are NOT -- the motion the player sees lives in the matrices:

| Component | What it does | Measured |
|---|---|---|
| **WORLD (mesh)** | the tunnel band **rolls steadily about its own axis** | **~60.4 deg/s**, uniform (linear fit residual +/-1 deg). VB unchanged; only the rotation block animates. Drawn TWICE/frame: base + a 180 deg-flipped instance (local X/Z negated). Translation constant `(0,51,0)`. |
| **VIEW (camera)** | a **rigid off-axis body spinning about the bore axis** by a single angle | eye **radius 0.912** + **depth 2.700**, both fixed to 3 decimals over the whole gap; **roll - orbit = 105.3 deg, stdev 0.0** (orientation rigidly locked to orbital position); **forward.z = 1.0000** (always looks straight down the axis). One spin angle theta(t) determines eye position AND roll. |
| **PROJECTION** | **fixed** for the whole gap | no in-gap FOV change (m00=1.014, m11=1.352) |

**theta(t) is NON-uniform -- the "water slide".** Sampled across a full gap (~5.7 s) the camera-spin
angular velocity swings **+88 -> 0 -> -45 -> 0 -> +277 -> ~0 -> +159 -> taper deg/s** -- ~4 direction
reversals, peaks near +/-280 deg/s, **net +334 deg (~59 deg/s average, ~= the mesh roll)**. So the base
drift matches the mesh (they co-rotate on average) and a large slow **wander** rides on top, periodically
overpowering the drift and reversing the spin. That wander is the "quick spin, slow, speed up, change
direction, like a water slide" the effect reads as -- NOT a steady orbit. (Whether retail's exact theta(t)
is deterministic or per-teleport seeded is unknown and irrelevant to our own reproduction.)

So there is **no forward dolly** (depth fixed) and it is **not** texture-only. The wormhole sensation is
the parallax of the **off-axis camera rigidly spinning** (non-uniformly) through the perspective funnel +
the **mesh rolling steadily** (the beat between them). There is **no UV or texture scroll**.

**Probe gotcha:** read the VIEW matrix INSIDE the tunnel `DrawIndexedPrimitive` hook, not at EndScene.
The scene camera is only bound transiently during `CreatureMode_Render` (the UI pass); by EndScene the
VIEW transform has been reset to a stale/unrelated value (an EndScene-time read returns a constant that
looks like a fixed camera -- a trap). PROJECTION is stable at EndScene (that is how `portalspace_exit_probe.js`
reads it), but VIEW is not.

## Exit FOV warp (live-measured -- this is the "space warps on arrival" effect)

The transition OUT of portal space (the moment `RenderNormalMode` resumes, `rnm` 0 -> 1) is a
**camera FOV animation**, captured by `portalspace_exit_probe.js` (emit PROJECTION whenever it
changes across the handoff):

- The world's projection FOV terms start near **zero** (m00/m11 ~ 0.001 => FOV ~ **180 deg**, an
  extreme wide angle) and ramp UP to the normal game projection (m00=1.014 => **~89 deg H**,
  m11=1.352 => **~73 deg V**, 4:3) over **~990 ms**.
- The ramp of the cotangent term (m11 = cot(fovV/2)) fits a **smoothstep** almost exactly
  (RMSE 0.004 vs 0.062 linear): `m11(t) = m11_normal * smoothstep(t / ~1.0s)`.
- The near/depth terms settle first (~360 ms); the FOV terms keep easing to ~990 ms.
- It is **exit-only** -- no equivalent ramp on portal ENTRY (proj was constant right up to the gap).

i.e. on arrival the world snaps in at ~180 deg FOV (a strong radial stretch) and the FOV narrows to
normal over ~1 s with an ease-out. This is the "high FOV" warp; it is a genuine projection change
applied to the WORLD render, not a screen-space blur. (Ghidra note: `SmartBox_GetOverrideFovDistance`
  already computes exactly this `1/tan((gameFOV/(aspect-0.1))*0.5)` cotangent; no mapped teleport
  function was seen animating it, so the ramp driver was outside what static analysis recovered -- but the
projection output is measured and unambiguous.)

**INCOMPLETE, not wrong -- see "The full exit arc" below (2026-07-17).** Everything above is confirmed,
but it is only the SECOND HALF of the exit. This probe sampled the world projection across the handoff,
so it could not see that an equal-and-opposite ramp runs BEFORE the handoff, inside portal space. The
"exit-only, no ramp on portal ENTRY" line still holds -- entry really is a snap. And the ramp driver is
no longer outside coverage: it is `SmartBox::m_fViewDistFOV`, and `GetOverrideFovDistance` returning it
is exactly why the world half looks like this.

## The full exit arc: ONE field drives collapse + reveal (live-measured 2026-07-17)

The exit is **not** "portal space ends, then the world unwarps". It is a single continuous FOV arc
through a central singularity, and `CreatureMode_Render` ending (`creature_mode` 1 -> 0, a.k.a. CM_OFF)
is its **MIDPOINT**, not its start:

```
  useVdst 0->1        CM_OFF (rnm 0->1)         vdst == cot_normal      useVdst 1->0
  vdst 1.3151         vdst 0.001                vdst 1.3521            vdst 0
  |---- collapse 991 ms ----|---- world reveal 992 ms ----|--- teardown ---|
  portal space (cm=1)       | the CUT, at the singularity | world (cm=0)
```

The driver is **`SmartBox::m_fViewDistFOV` (+0xC4)**, gated by **`m_bUseViewDistance` (+0xC8)**. The
field IS the projection cotangent, verbatim -- measured identical to the bound `m11` at every sample
(1.3151 / 1.0249 / 0.5710 / 0.1659 / 0.0023), not merely correlated. That matches the branch
in `CreatureMode_Render` (static analysis): when `m_bUseViewDistance` is set it calls
`Render_set_vdst(dev, m_fViewDistFOV)` and SKIPS `Render_SetFOVRad` entirely. On the world side
`SmartBox_GetOverrideFovDistance` returns the same field, which is why one field spans both halves.

- `m_bUseViewDistance` **rising edge = the collapse start** -- the only signal for it; nothing else moves.
- Baseline `cot_normal` = **1.3521** = `1/tan((m_fGameFOV/(aspect-0.1))*0.5)` with `m_fGameFOV` = 1.5708
  (pi/2, constant throughout). Normalised warp = `1 - m_fViewDistFOV/cot_normal`.
- `CreatureMode::m_fFOVRadians` (+0x68) is a RED HERRING: pinned at pi/4 and off the live path entirely,
  since `m_bUseSmartboxFOV` is 1. Do not reach for it.

**Two read-site traps, both live-verified -- these decide what is implementable:**

1. **The projection is NOT readable at EndScene during portal space.** `GetTransform(PROJECTION)` there
   stays pinned at the normal world projection (1.0141/1.3521) through the entire collapse, because the
   creature-mode projection is bound transiently inside `CreatureMode_Render` and reset before EndScene.
   This is the same trap this file already documents for VIEW, one matrix over -- and the "PROJECTION is
   stable at EndScene" note above is true only on the WORLD side. To read the ramp from D3D you must be
   inside the tunnel's `DrawIndexedPrimitive`.
2. **The SmartBox FIELDS *are* readable at EndScene** -- they are plain struct memory, not device state,
   so they do not share that staleness. This is what makes an EndScene poll (the bridge's read site)
   viable at all, and it was measured, not assumed.

**`DAT_0083da58` is a SmartBox global** (`+0xBC` creature_mode, `+0xC0` m_fGameFOV, `+0xC4`
m_fViewDistFOV, `+0xC8` m_bUseViewDistance -- offsets match the struct exactly). ADR 0012 P2 states
"there is no SmartBox global RVA" and therefore latches the pointer from `HandlePlayerTeleport`'s
`thisptr`, carrying a dangling-pointer hazard and a "login has no 0xF751" caveat. That premise is false,
and was never even novel: it is RVA `0x43DA58` in [globals.md](../offsets/globals.md) and
[client-functions.md](../offsets/client-functions.md) ("SmartBox -- the client hub"), it is in this
directory's own README and smartbox-camera.md, and **the bridge already reads it** in `lighting_apply.cpp`
and `object_walk.cpp`. The latch was never necessary; removing it is unfinished work, not a constraint.

## The tunnel is LIT -- one directional light (live-measured 2026-07-18)

Portal space is **not** an unlit/emissive scene. Read off the device INSIDE the tunnel's
`DrawIndexedPrimitive` (`portalspace_renderstate_probe.js`, `portalspace_d3dlight_probe.js`):

```
LIGHTING = TRUE      COLORVERTEX = TRUE      AMBIENT = 0xff4d4d4d (0.302 grey)
SHADEMODE = 2 (D3DSHADE_GOURAUD)             stage0 = MODULATE(TEXTURE, DIFFUSE)
ALPHABLENDENABLE = FALSE, SRCBLEND=ONE DESTBLEND=ZERO  (opaque)   FOG = on, 0xff171725
material: diffuse (1,1,1,1)  ambient (1,1,1,1)  emissive (0,0,0,0)  power 0
exactly ONE enabled light -- index 0:
  type DIRECTIONAL   diffuse (2,2,2)   ambient (0,0,0)   dir (0.1478, 0.3201, -0.9358)
```

So the tunnel's shading is exactly **`texture * (0.302 + 2.0 * max(0, N.L))`**, Gouraud (per-VERTEX,
colour interpolated), using the VB's own normals.

**The light is the house-standard UI viewport light.** `(0.3, 1.9, 0.65)` normalised is
`(0.1478, 0.9358, 0.3202)`; under AC->D3D `(x,y,z) -> (x, z, -y)` that is `(0.1478, 0.3201, -0.9358)` --
the measured vector exactly. Intensity 2.0 matches too. It is the same
`UIElement_Viewport_SetLight(DISTANT_LIGHT, 2.0, {0.3,1.9,0.65})` that chargen (`gmCG3DView`),
the paperdoll and examination set.

**TRAP -- do not measure the wrapper, measure the DEVICE.** Hooking `Render_add_static_light` AND
`Render_add_dynamic_light` reports **zero** calls during portal space, and `CreatureMode_Render` zeroes
the static/dynamic light counts and leaves the sunlight set disabled (`useSunlightSet(...,0)`). All true,
and all irrelevant: D3D light state is device-global and **STICKY**. The light is set once and stays
enabled; nothing re-adds it per frame. Two separate probes concluded "portal space has no lights at all"
from the wrapper before the device was asked. `creature_mode_lights` really is empty here (only
`UIElement_Viewport_SetLight` fills it, and portal space is not among its call sites) -- but the DEVICE
still has light 0 on.

## Tunnel vertex format -- FVF 0x252 (live-measured)

`GetFVF` at the tunnel draw returns **`0x252` = `XYZ | NORMAL | DIFFUSE | TEX2`**, i.e. 12+12+4+8+8 =
**44 bytes**, matching the `GetStreamSource` stride. That pins the layout the dumps had only inferred:

| offset | field | notes |
|---|---|---|
| `0x00` | POSITION (3f) | torus: radius 45.4..56.5 about Z, tube +-5.56 |
| `0x0C` | **NORMAL (3f)** | all 352 unit length, 322 distinct, **zero** flat-shaded triangles |
| `0x18` | DIFFUSE (D3DCOLOR) | white with two alphas: `0xFFFFFFFF` x256, `0xBFFFFFFF` x96 |
| `0x1C` | TEXCOORD0 (2f) | tiles ~43x U / ~7x V |
| `0x24` | TEXCOORD1 (2f) | **byte-identical to TEXCOORD0** -- no second mapping |

`SetFVF` also creates an **implicit vertex declaration**, and reading it back
(`GetVertexDeclaration` -> `decl->GetDeclaration`) corroborates the FVF from a second, independent API --
5 elements, all stream 0, matching the table above exactly:

```
POSITION FLOAT3   @ 0     NORMAL FLOAT3 @ 12   COLOR D3DCOLOR @ 24
TEXCOORD FLOAT2   @ 28 (index 0)               TEXCOORD FLOAT2 @ 36 (index 1)
```

(An earlier revision of this section claimed the opposite -- that an FVF-bound draw has "no declaration"
and `GetVertexDeclaration` returns "an uninitialised leftover (`stream: 35200`, every element
`POSITION FLOAT1`)". That was **not D3D behaviour and not a measurement**: the probe called decl vtable
**3 = `GetDevice`**, believing it was `GetDeclaration` (**4**). `GetDevice` returned S_OK and wrote a
device POINTER into the element buffer, so the walk decoded that pointer's low half as `stream` (35200)
and `Memory.alloc`'s zeroes as 64 `POSITION FLOAT1` entries. The garbage was ours, and it got written
here as a fact about D3D. See the incident note below -- and never promote an incoherent read to a
documented claim; suspect the read.)

**INCIDENT -- device vtable indices (2026-07-18): this cost a DEAD CLIENT and a fabricated "fact".**
Transcribe indices from `Windows Kits/10/Include/*/shared/d3d9.h`; do not retype them from memory and do
not "adjust" them. Verified correct:

| interface | index | method |
|---|---|---|
| `IDirect3DDevice9` | 82 / 64 / 58 / 50 / 52 / 54 / 45 | DrawIndexedPrimitive / GetTexture / GetRenderState / GetMaterial / GetLight / GetLightEnable / GetTransform |
| `IDirect3DDevice9` | 88 / 90 / 101 | GetVertexDeclaration / GetFVF / GetStreamSource |
| `IDirect3DVertexDeclaration9` | **3 / 4** | **GetDevice** / **GetDeclaration** |

Three ways this bit, all in one probe:

1. It guessed `GetFVF 71` and reported a plausible `fvf = 0x0` -- read off an unrelated function.
2. "Fixing" that, it invented an off-by-one rule from `GetTexture 64` and `GetStreamSource 101` -- which
   are simply the CORRECT standard indices, evidence of nothing. (This file's "`GetTexture` is vtable
   **64**, not 65" corrects a common misreading; it does NOT mean this client's table is shifted.)
   Shifting -1 turned both reads into WRITES: `SetFVF (89)`, `SetVertexDeclaration (87)`, called with a
   garbage pointer mid-draw. **Dead client.**
3. It called decl vtable `3` as `GetDeclaration`. That is `GetDevice`; it returned S_OK, wrote a device
   pointer into the element buffer, and the fabricated output was documented here as D3D behaviour.

**A wrong vtable index does not fault -- it ANSWERS.** A success return proves nothing about which
function ran. The neighbour of a getter is its SETTER, so an off-by-one guess is a coin flip between a
wrong answer and silent device corruption. And when a read comes back incoherent, suspect the READ.

## DAT route and normals

The diagnostic VB dump proved the vertex layout and exposed why the first imported approximation
looked faceted: its one-off converter had omitted NORMAL. That converter is no longer a production
input. The shippable path exports Setup `0x02000306` through the normal DAT runtime-content exporter,
which preserves the GfxObj normals and both Setup placements in the same runtime StaticMesh record.

## The swirl textures (dumped)

Two textures (stage 0), one per subset. Their D3D objects live in **`D3DPOOL_DEFAULT`**, but that does
**not** make their pixels dynamic. Read back via
`GetSurfaceLevel -> CreateRenderTarget -> StretchRect -> GetRenderTargetData -> Lock`
(`portalspace_tex_grab.js`); `GetRenderTargetData` directly on the DEFAULT texture fails
(`D3DERR_INVALIDCALL`). Format `D3DFMT_X8R8G8B8` (**alpha byte is undefined -- reads 0, ignore it**).

Repeated live readbacks at widely separated portal frames produced identical checksums for each
texture, and the device reports texture transforms disabled (`D3DTTFF_DISABLE`, texcoord index 0).
Pixel hashes then matched the captures exactly to ordinary DAT images:

| Subset | Size | Look | File |
|---|---|---|---|
| 480-tri (outer body) | 128x128 | dark teal/blue wispy turbulence | image `0x06004D8C` (`swirl_outer_128.png` is byte-equivalent pixels) |
| 160-tri (inner) | 32x32 | purple + bright glow | portal image `0x06003F2A` via surface texture `0x05000E0F` (`swirl_inner_32.png` is byte-equivalent pixels) |

The generic high-resolution sibling chooser can select `0x06003F29` (64x64) for the inner surface;
retail's live portal binds the portal-resolution `0x06003F2A` (32x32), so this route requests that DID
explicitly. All perceived swirl movement comes from the rolling mesh and orbiting camera.

## Captured artifacts (`re/assets/portal-space/`)

`tunnel.obj` (+ `tunnel_vb.bin`/`tunnel_ib.bin`/`subsets.json`), `swirl_outer_128.png`,
`swirl_inner_32.png`, `reference_gap15.png` (a full wormhole backbuffer frame from the live client).

## Tools (`re/tools/frida/`)

| Tool | What |
|---|---|
| `ac_portalspace_capture.py` / `portalspace_capture.js` | backbuffer time-series across the gap + per-frame draw/blit counts (the "is it black?" resolver). Fires a recall, samples every ~150 ms. |
| `ac_portalspace_geom_dump.py` / `portalspace_geom_dump.js` | lock the tunnel VB/IB -> OBJ + raw + subsets |
| `ac_portalspace_tex_grab.py` / `portalspace_tex_grab.js` | RT-route grab of the DEFAULT-pool swirl textures |
| `portalspace_motion_probe.js` | per-frame WORLD/VIEW/PROJECTION at each tunnel draw across the gap -> the in-gap motion (mesh roll + camera orbit). Self-fires a recall; run via `run_frida_probe`. |
| `portalspace_exit_probe.js` | PROJECTION across the portal->world handoff -> the exit FOV warp (180 deg -> normal smoothstep). Only the SECOND half of the arc -- see `portalspace_collapse_probe.js`. Run via `run_frida_probe`. |
| `portalspace_collapse_probe.js` | tunnel-draw WORLD/VIEW/PROJECTION + an EndScene-time PROJECTION for comparison -> found the in-portal collapse ramp, and proved PROJECTION is stale at EndScene during portal space. |
| `portalspace_fov_field_probe.js` | hooks `CreatureMode_Render` and watches the SmartBox/CreatureMode FOV fields -> identified `m_fViewDistFOV` as the driver and ruled out `m_fFOVRadians`. |
| `portalspace_vdst_endscene_probe.js` | polls the SmartBox FOV fields from EndScene across the WHOLE transition -> proved the fields are live at EndScene and that one field spans collapse + world reveal. The design gate for driving UE's warp from acclient's own FOV. |
| `portalspace_light_probe.js` | hooks `Render_add_static_light` + `Render_add_dynamic_light` -> **0 calls** during portal space. A true result that means nothing on its own: the wrapper is not the device state. Kept as the record of that trap. |
| `portalspace_renderstate_probe.js` | blend/depth/lighting/fog/texture-stage state at the tunnel draw -> found `LIGHTING=TRUE`, `SHADEMODE=GOURAUD`, `MODULATE(TEXTURE,DIFFUSE)`, opaque. |
| `portalspace_d3dlight_probe.js` | `GetLightEnable`/`GetLight`/`GetMaterial` at the tunnel draw -> **the** answer: one DIRECTIONAL light, diffuse (2,2,2), dir (0.1478,0.3201,-0.9358) = the chargen/paperdoll viewport light. |
| `portalspace_vfmt_probe.js` | `GetFVF` at the tunnel draw -> `0x252` (XYZ\|NORMAL\|DIFFUSE\|TEX2), pinning the 44-byte layout. **Read its vtable incident note before writing any device-vtable probe.** |

All fire the client's own recall events `Event_TeleToLifestone` (0x2A29B0) / `Event_TeleToMarketplace`
(0x2A2A40) on the EndScene main-thread pump, then observe. Recall to an **outdoor** lifestone to
isolate the portal env (no destination env-cells). NOTE: `GetTexture` is device vtable **64**, not 65
(65 is `SetTexture` -- calling it as GetTexture corrupts state and crashes the client).

## Key functions

| Function | RVA | Note |
|---|---|---|
| `UIViewportObject_Render` | `0x295F50` | fullscreen portal viewport render host; Z-only clear then CreatureMode. (A live FUZZY backtrace showed the neighboring `sub_006959B0` @ `0x2959B0`, which is actually `UISurfaceObject::~` -- a stale-frame artifact; the real render host is `0x295F50`.) |
| `CreatureMode_Render` | `0x052A10` | draws the scene's objects; its allocated host cell is empty; thiscall, `this` in ECX |
| `CreatureMode_InitializeScene` | `0x052360` | allocs an empty `CEnvCell` for the scene |
| `RenderUI_RenderObjects` | `0x0488A0` | the UI pass that hosts the viewport element |
| `SmartBox_RenderNormalMode` | `0x053B40` | the WORLD path -- NOT called during portal space (rnm==0) |
| `CEnvCell_UnPack` | `0x12E0D0` | env DID = `id \| 0x0D000000`, cellstruct index |
| `CPhysicsObj_GetSetupID` / `GetDataID` | `0x10F430` / `0x10F460` | read a scene object's asset DID. (The scene-read probe mistakenly called `0x0F430`/`0x0F460` -- missing the `0x100000` bit -- so its "returns 0" was a wrong-function artifact; use the corrected RVAs to actually read the portal object's DID.) |

## Implication for ADR 0012 P2

Reproduce in UE as a **fullscreen viewport**, gated by the load handshake, over black: resolve Setup
`0x02000306` and exact images `0x06004D8C` / `0x06003F2A` from the user's DAT-derived cookless Local
archive, apply the measured fixed-function light, and add the separately bounded player-dissolve
effect. The in-world portal object's swirl emitter (`0x320002CD`) is a *different* thing and not
involved. Diagnostic files in this directory remain RE-only and are not product inputs.

**Drive the motion per "Motion" above, NOT a fixed camera:** roll the exact asymmetric Setup mesh and
orbit the capture eye off-axis (radius ~0.9 at the reproduction scale, ~60 deg/s) with a view roll --
no texture scroll and no forward dolly. **Final reveal implementation:** keep the portal capture live,
collapse the native DAT tunnel in 3D, and apply the same screen-space radial UV remap to the portal
composite and loaded world. There is no camera-FOV ramp, frozen capture, zoom blur, or flat crossfade;
the hand-off is a hard cut at peak distortion (ADR 0012 P2 exit-sync).
