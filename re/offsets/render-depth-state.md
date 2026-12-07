# Retail raster/depth configuration

How the retail client configures the D3D9 depth buffer and rasterizer for world
geometry, and what that means for Mattekar's EnvCell rendering. Read live with
`re/tools/frida/depth_format_probe.js` and confirmed statically. Companion to
[camera.md](camera.md) (VIEW/PROJECTION from the same `EndScene` device).

Retail uses a **24-bit fixed-point** depth buffer, a **`LESSEQUAL`** depth test,
and **zero depth bias**. World mesh subsets normally use **clockwise backface
culling**; the two-sided state sampled at `EndScene` belongs to the UI pass.
Mattekar's float32 reversed-Z depth is ~65x finer at 10 m, so coplanar duplicate
geometry can also behave differently even when its visible sides agree.

## Device state

```
depthStencil    D3DFMT_D24S8   1024x768, D3DMULTISAMPLE_NONE
presentParams   AutoDepthStencilFormat = D3DFMT_D24S8, EnableAutoDepthStencil = 1
renderStates    CULLMODE = 1 (D3DCULL_NONE, after the UI pass)
                DEPTHBIAS = 0, SLOPESCALEDEPTHBIAS = 0
viewport        MinZ = 0, MaxZ = 1          -- standard range, NOT reversed-Z
projection      near = 0.100 m, far = 3994.7 m   (derived from m22/m32)
```

Vtable indices (IDirect3DDevice9): `GetSwapChain=14`, `GetDepthStencilSurface=40`,
`GetTransform=45`, `GetViewport=48`, `GetRenderState=58`;
`IDirect3DSwapChain9::GetPresentParameters=9`; `IDirect3DSurface9::GetDesc=12`.
Resolve `EndScene` at run time -- **never hardcode a `d3d9.dll` RVA** (see
[camera.md](camera.md)).

> Render states sampled at `EndScene` are after the 2D UI pass, so
> `ZENABLE`/`ZWRITEENABLE`/`ZFUNC` read as the UI's `0/0/ALWAYS`, not the world
> pass. `CULLMODE` likewise does not describe the world pass. The world pass
> sets `RenderDeviceD3D_SetDepthBufferMode(dev, DEPTHTEST_LESSEQUAL, 1)`.

## Static confirmation

- `RenderDeviceD3D_SetCullMode` (VA `0x5A3D80`) is called during world rendering.
  A live Arcanum probe observed 67,047 requests for `CULLMODE_CW` from the mesh
  subset path (return address `0x59DB3D`) and 8,483 `CULLMODE_NONE` requests from
  the UI path (`0x5A2441`) in the same sample. Device-state caching can elide a
  redundant D3D call; an `EndScene` sample cannot establish the draw-time policy.
  `D3DPolyRender_RenderMeshSubset` (`0x59DA60`) chooses CW unless the override at
  `0x8EE070` is enabled; that override was zero in the live capture.
- **Depth bias**: `RenderDeviceD3D_SetDepthBias` is called once, with 0.
  No per-surface or per-cell bias exists.
- `MaterialLayer_Begin` defaults `m_CullMode = CULLMODE_CW`, but that field is never
  read back into a device call: it belongs to the `render_base` material-layer
  system, not the world path. It is not the effective cull state.
- `RenderDeviceD3D_SelectBufferFormats` is not recovered statically (hence the live
  depth read); its windowed display-mode query is traced in
  [display-reset.md](display-reset.md).
- `sides_type` also affects rendering. `D3DPolyRender_ConstructMesh` (`0x59F0B0`)
  emits one winding for type 0, adds the reverse winding with the same surface
  for type 1, and uses the separate negative surface/UV stream for type 2.
  Its allocation pass (`0x59F256` onward) counts both sides for types 1 and 2.
  Positive/negative null UV pointers select UV index zero (`0x59F2F0` and
  `0x59F382`); `NoPos`/`NoNeg` are not object solid-colour visibility gates.
  These instructions were also read from the current live client's executable.
  `D3DPolyRender_DrawPolyInternal` (`0x59E8D0`) selects no culling for type 1 and
  CW otherwise (unless its diagnostic override is enabled).

## Building helper surfaces

`RenderDeviceD3D_DrawBuilding` (`0x5A03B0`) first draws portals, then sets the
building-pass flag at `0x8EE3D4` around the exterior mesh draw.
`D3DPolyRender_DrawMesh` (`0x59E5B0`) skips surfaces without either `Base1Image`
(`0x2`) or `Base1ClipMap` (`0x4`) in this pass. Ordinary objects retain their
untextured solid-colour surfaces. The EnvCell mesh path requests the same
image-only behavior through its final argument. The normal render gate at
`0x821E40` was enabled in the live capture.

Arwic Arcanum exterior `0x01002383` contains a downward-facing floor cap
(polygon 212, surface `0x080000DF`) covering the basement stair opening. It is
not listed among the drawing BSP portals. Exporting it as an ordinary solid
section made its back face cover the stairs in Mattekar (#2249). Culling that
section confirms the downward-view symptom, but retaining the cap would still
obstruct an upward view and camera traces. The runtime cache therefore omits
non-image sections for sources marked as landblock buildings, before raster,
collision, distance-field and Lumen-card construction. It uses surface type,
not black colour, a model allowlist, or a material-opacity workaround.

## Depth precision vs. coplanar duplicates

AC dungeon cells each carry the **full** shared wall quad, so adjacent cells hold
bit-identical copies of the wall between them, fanned along **opposite diagonals**
when the placements differ by a rotation (and with world-mirrored UVs). Mattekar's
backface-culling materials rasterize the explicitly exported sides. Visibility
also depends on authored side types and the cell PVS.

Depth resolution at distance `z` is `q * z^2 / near`:

| | near | depth format | quantum at 10 m |
|---|---|---|---|
| retail | 0.100 m | D24 fixed, MinZ 0 -> 1, far 3994.7 m | **~60 um** |
| Mattekar (UE5) | 0.100 m (10 uu) | float32 reversed-Z, infinite far | **~0.9 um** |

The two copies land **0-25 um** apart when the placements differ by a rotation and
**tie exactly on every pixel** when they do not (`ac.EnvCellDepthProbe`). In retail
D24 units the worst case is 0.19 LSB, so retail always ties and `LESSEQUAL` awards a
stable last-drawn winner. In UE the same difference is 0-25 LSB: resolved on part
of the face, tied on the rest, with the split moving with the view. Coarse depth
explains stability where both copies draw; it does not establish which sides
retail draws. The exporter and runtime materials preserve the per-polygon
positive/negative streams and culling together.

## Rules for EnvCell rendering

- **Do not drop the duplicate face at export.** It is only redundant while the other
  copy is on screen, and AC's PVS is per-cell and deeply asymmetric: adjacent never
  implies co-resident (in `0x545A`, 61 viewpoints render `0x0111` without `0x010B`).
  Gated on residency, only about a quarter of drops survive world-wide.
  `datpipe envcell-dedupe-audit <landblock>|--all` reports what a pass would drop
  and why the rest is refused, without writing.
- **Two-sided shading normal:** do not multiply the normal by `TwoSidedSign` (UE
  already flips the tangent-basis normal on back faces of a two-sided material; the
  two flips cancel, and a shared wall's neighbour copy shades with the neighbour
  room's lighting -- a "lit rectangle"). A winding-based flip cannot work either.
  The masters decide the visible side against the rasterized triangle's own plane
  (`cross(ddx, ddy)` of the camera-relative position, oriented toward the camera)
  and then apply it to the smoothed normal (`surface_weather_graph.visible_side_normal`).
  Testing the *smoothed* normal against the camera flips it into the surface wherever
  AC's smoothing leans it away (a dark ellipse that follows the camera on floors).
  Both copies of a shared wall share one plane, so they shade identically;
  `ac.ActorNormalProbe` reads a few percent "facing away" at smooth silhouettes by
  design.
- **Winding and tangent sign:** emit the AC corner order unchanged. UE's front-face
  normal is already the reversed cross product (`Cross(P2-P0, P1-P0)`), so reversing
  the AC order to compensate the `(x,-y,z)` mirror is a third flip. With the order
  correct, do not apply a post-MikkTSpace `BinormalSigns *= -1`: MikkTSpace reports
  its sign against the triangle's UV winding, so that flip only compensated the
  reversed order and otherwise inverts the basis. `ac.EnvCellShell <cell> faces`
  reports built vs ground-truth handedness; check on an asymmetric shape (envcell
  `0x03480000` is 87 right-handed / 60 left-handed), since a symmetric one cannot
  tell them apart. Collision is unaffected (runtime meshes set
  `BodySetup->bDoubleSidedGeometry = true`).
- **The shell shrink orders the residual.** Each cell's shell is scaled very slightly
  toward its own bounds centre (`ac.EnvCellDepthNudgeMm`, **default 0.3 mm; do not go
  below**), so no viewpoint is holed and the room you stand in wins. It pivots on the
  bounds centre, which is only "my room's interior" for a convex cell: world-wide,
  9,447 of 72,415 coplanar cross-cell pairs (13%) are misordered (an L-shaped cell
  pushed into its neighbour; no cvar value changes the sign) and 2,937 (4%) are
  under-separated at 1 mm (these scale away with a larger value). Canonical
  triangulation would not help: rotated pairs differ by transform rounding, not
  diagonal choice.
- **The shrink bounds the terrain cutout gap:** ADR 0003 clips the landscape to a
  `SeenOutside` cell's unshrunk floor outline, so the gap is at most the cvar value
  (horizontal ring and floor lift); a large A/B value opens a visible ring.

Shrink magnitude (`ac.EnvCellDepthProbe`, two named pairs in `0x545A`, 16-19 m):

| cvar | different-mesh pair | same-mesh mirrored pair | expected (linear) |
|---|---|---|---|
| 0.1 mm | 61 um, clean | **2.4 um, 24% ties, fighting** | 130 um |
| 0.2 mm | 138 um | 339 um | 260 um |
| 0.3 mm | 197 um | 363 um | 390 um |
| 1 mm | 1,280 um | 1,390 um | 1,300 um |
| 5 mm | 3,087 um | 7,285 um | 6,500 um |

Linear from 0.2 mm up. At 0.1 mm two placements of the same mesh collapse to the
raw fight even though the game-thread transform and scene proxy hold the scale; the
loss is between the proxy and the vertex shader (mechanism not identified). A
vertex-shader or pixel-depth offset would not have this floor.

> **Trap: re-posing a Static, registered component.** The shrink cvar is
> live-tunable, which re-poses shells that are Static and registered.
> `AActor::SetActorTransform` routes scale through `SetWorldScale3D` (no mobility
> check) and location through `SetWorldTransform` (checked), so the transform lands
> half applied (the cell shrinks about its component origin) and the call still
> **returns true**. Go `Movable` across the move and back, and verify
> `GetActorTransform()` rather than the return value. (Same family as the
> procedural-mesh mobility trap in [d3dservice-api.md](d3dservice-api.md).)
