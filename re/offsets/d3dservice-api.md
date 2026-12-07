# D3DService COM API (Decal) -- ADR 0008 world-anchored markers

Decal's `D3DService.dll` (`C:\Program Files (x86)\Decal 3.0\D3DService.dll`) is a COM
in-proc server plugins use to draw **world-anchored 3D markers** (GoArrow's arrow,
radar/map pins, target callouts). Mattekar mirrors these into UE by intercepting this
semantic API (`bridge/src/d3dservice_hook.cpp` -> `AcMarkers` -> UE
`AcMarkerMirror.cpp`), not by capturing pixels (flat-captured world markers would
misregister against UE's camera; ADR 0008). The API map comes from the DLL's
embedded type library.

- The DLL exports only the COM entry points (`DllGetClassObject` / `DllCanUnloadNow` /
  `DllRegisterServer` / `DllUnregisterServer`).
- It links `d3dx9_30.dll` (draws via D3DX meshes/sprites/text) + `ole32`/`oleaut32`.
- Both interfaces are **dual dispinterfaces** (vtable + `IDispatch`).
- D3DService is not loaded until a plugin creates a marker.

## GUIDs

| item | guid |
|---|---|
| type library | `{8F6EF6AD-E982-40A4-B6CC-79E80B77313B}` |
| coclass `CService` (CoCreate this) | `{F0CC07A0-2C89-4FA4-9356-714665BC2F8B}` |
| dispinterface `ID3DService` | `{0BB41679-549E-4916-8B70-6A7B3CA1A31C}` |
| coclass `CD3DObj` | `{81E79859-2783-4B9A-ADC4-308073F5BB3F}` |
| dispinterface `ID3DObj` | `{68753CB9-267F-482F-9F6B-A932A70E0057}` |

## Lifecycle

Plugin `CoCreateInstance(CService)` -> `ID3DService`; a creator returns an `ID3DObj*`
(the marker handle) via its `[out,retval] ID3DObj**` (last stack arg); the plugin
configures anchor + visual + style; D3DService draws every live `ID3DObj` each frame;
`Release` (or `visible=false`) removes it. Marking is on-demand (bursts), not
per-frame, so the bridge tracks live markers by `ID3DObj*` until `Release`.

## ID3DService -- creators (all return ID3DObj*)

DISPIDs shown. Vtable order = IUnknown(3) + IDispatch(4) + declaration order.

- `PointToObject(i4 guid, i4 color)` (0x2), `PointToCoords(r4 lat, r4 lng, r4 alt, i4 color)` (0x3) -- arrow pointers
- `MarkObjectWithIcon(i4 guid, i4 icon)` (0x4), `MarkObjectWithIconFromFile(i4 guid, BSTR file)` (0x5)
- `MarkObjectWithShape(i4 guid, eShape shape, i4 color)` (0x6), `...ShapeFromFile(i4 guid, BSTR file, i4 color)` (0x7)
- `MarkObjectWith2DText(i4 guid, BSTR text, BSTR font, i4 options)` (0xd), `...With3DText(...)` (0xe)
- `MarkCoordsWithIcon(r4 lat, r4 lng, r4 alt, i4 icon)` (0x8), `...IconFromFile(..., BSTR file)` (0x9)
- `MarkCoordsWithShape(r4 lat,r4 lng,r4 alt, eShape shape, i4 color)` (0xa), `...ShapeFromFile(...)` (0xb)
- `MarkCoordsWith2DText(r4 lat,r4 lng,r4 alt, BSTR text, BSTR font, i4 options)` (0xf), `...With3DText(...)` (0x10)
- `NewD3DObj()` (0x1) -- blank marker, configured fully via ID3DObj
- `TraceOneFrame()` (0xc) -- debug

## ID3DObj -- one marker (52 methods; key ones, DISPID)

Anchor (mutually exclusive):
- `AnchorToObject(i4 guid, r4 fractHeight, r4 dx, r4 dy, r4 dz)` (0xf) -- pin to an AC
  object id at fractHeight up its height + world offset.
- `AnchorToCoords(r4 lat, r4 lng, r4 alt)` (0x10) -- pin to AC game lat/lng/alt (the
  N/S, E/W coords of the HUD readout), not raw landblock x/y.

Visual (mutually exclusive kind):
- `SetIcon(i4 icon)` (0x1) / `SetIconFromResource(i4 hmodule, i4 idr)` (0x2) / `SetIconFromFile(BSTR file)` (0x3)
- `SetShape(eShape shape)` (0x4) / `SetShapeFromResource` (0x5) / `SetShapeFromFile` (0x6)
- `Set2DText(BSTR text, BSTR font, i4 options)` (0x1c) / `Set3DText(...)` (0x1d)

Style / transform / animation (props; get+put):
- `color` (0xc, i4 ARGB), `color2` (0xd, i4)
- `SetScale(r4)` (0x7); `scaleX`/`scaleY`/`scaleZ` (0x8/0x9/0xa); `autoscale` (0xb, bool)
- `pFade` (0xe), `pBounce` (0x11), `hBounce` (0x12), `pOrbit` (0x13), `rOrbit` (0x14), `pSpin` (0x19), `AnimationPhaseOffset` (0x1e)
- `OrientToCamera(bool fTilt)` (0x15), `OrientToPlayer(bool)` (0x16), `OrientToObject(i4 guid, r4 fractHeight, bool)` (0x17), `OrientToCoords(r4 lat,r4 lng,r4 alt, bool)` (0x18)
- `visible` (0x1a, bool), `drawBackface` (0x1b, bool)

## Vtable slots the bridge hooks

| Interface | Slot | Method |
|---|---:|---|
| ID3DService | 7 | `NewD3DObj` |
| ID3DService | 8 / 9 | `PointToObject` / `PointToCoords` |
| ID3DService | 10 / 12 | `MarkObjectWithIcon` / `MarkObjectWithShape` |
| ID3DService | 14 / 15 | `MarkObjectWith2DText` / `3DText` |
| ID3DService | 16 / 18 | `MarkCoordsWithIcon` / `MarkCoordsWithShape` |
| ID3DService | 20 / 21 | `MarkCoordsWith2DText` / `3DText` |
| ID3DObj | 2 | `Release` |
| ID3DObj | 7 / 10 | `SetIcon` / `SetShape` |
| ID3DObj | 13 / 14 | `Set2DText` / `Set3DText` |
| ID3DObj | 15 | `SetScale` |
| ID3DObj | 25 / 27 | `put_color` / `put_color2` |
| ID3DObj | 30 / 31 | `AnchorToObject` / `AnchorToCoords` |
| ID3DObj | 40 / 41 / 42 / 43 | `OrientToCamera` / `OrientToPlayer` / `OrientToObject` / `OrientToCoords` |
| ID3DObj | 47 | `put_visible` |

## eShape enum

`eHArrow=0, eVArrow=1, eRing=2, eCylinder=3, eSphere=4, eCube=5, eTiltedCube=6`.

## Interception facts

- The vtables are the shared CLASS vtables: CoCreate one throwaway instance on the
  client's main thread to resolve the method code addresses, then MinHook them once;
  that intercepts every caller on any instance.
- **A raw-CoCreated instance cannot create markers:** creators return `0x8876038A`
  with a null `ID3DObj` (it is not wired to Decal's render/world context). Verify
  with a real plugin, not by self-driving markers.
- Real plugins call the **early-bound vtable**, not `IDispatch::Invoke`. `Invoke` is
  not hooked; a VB6/script plugin that hand-rolls Invoke could bypass the hooks.
- Icons (`SetIcon` = Decal's built-in atlas, `...FromFile` = plugin bitmap) are
  captured but not rendered by UE (no shape mesh); shapes and text are asset-free.
- `AnchorToCoords` is mapped with the object convention `C=(x,-y,z)*100` on a
  best-effort basis; object anchoring is the live path.

Captured radar-plugin recipe ("arrow to enemy"), per target:

```
PointToObject(guid=<target>, color=0xFFFF7F50)      // the convenience pointer creator
NewD3DObj() -> obj:                                  // + a hand-built arrow:
  SetShape(0)            // eHArrow
  SetScale(2.0)
  put_color(0xFFFF7F50)  // ARGB coral
  AnchorToObject(guid=<player>, fractH=0.8, dx=dy=dz=0)  // sits above the player
  OrientToObject(guid=<target>, fractH=0.5, tilt=1)      // points at the target
  put_visible(1) ... put_visible(0)                      // shown, hidden a few s later
```

The convenience pointer's implicit source is the player at fractional height 0.8 and
it aims at the target's midpoint (0.5); UE reproduces exactly that.

## Marker geometry (the .X meshes)

D3DService draws shapes from **DirectX text `.X` meshes embedded as resources**
(it imports `D3DXLoadMeshFromXResource`/`D3DXLoadMeshFromXW` and no
`D3DXCreateSphere/Box/Cylinder/Torus`). The `.X` magic `xof 0303txt 0032` finds 8 at
file offsets 0x27da0, 0x27f90, 0x28e28, 0x29cc8, 0x33068, 0x3bb28, 0x3c3e8, 0x3ccc0:

| # | verts | geometry | eShape |
|---|------:|----------|--------|
| 0 | 4   | flat quad, +-0.5, normal +Z | (icon/billboard quad; SetIcon/2D) |
| 1 | 44  | arrow, seven-point profile, tip at +Z, ~1.56 long | HArrow (0) |
| 2 | 44  | arrow, tip at local -Y (tip y=0, tail y=1.125) | VArrow (1) |
| 3 | 256 | torus, radii 1.12/0.88 | Ring (2) |
| 4 | 242 | sphere, r=1 | Sphere (4) |
| 5 | 24  | cube, +-0.5 | Cube (5) |
| 6 | 24  | cube rotated 45deg | TiltedCube (6) |
| 7 | 40  | circle profile extruded +-0.5 Y | Cylinder (3) |

Resource order != `eShape` order; map by geometry.

- **Extract offline only.** Do not hook D3DService's render live to grab geometry: a
  probe that created a throwaway D3D device (with the bridge injected) crashed the
  client, and D3DService issues no direct device draws anyway (it renders via
  d3dx9_30 meshes/sprites).
- Mattekar ships no Decal assets: the `.X` meshes are a proportion reference.
  Sphere/cylinder/cube/tilted cube use engine basic shapes; the arrow (seven-point
  HArrow profile, shallow extrusion; VArrow is the authored-axis transform) and ring
  (torus) are generated onto a `UProceduralMeshComponent` (`AcBuildMarkerArrow` /
  `AcBuildMarkerTorus`). `ac.MarkerTest` / `AcBridgeToolset.SpawnTestMarkers` spawns
  all 7 in front of the PIE camera.
- **PMC mobility:** a `NewObject`'d `UProceduralMeshComponent` defaults to Static;
  moving a registered Static component leaves its render proxy at the origin. Call
  `SetMobility(EComponentMobility::Movable)` before `RegisterComponent`.
- **Units:** the `.X` coords are ~meters; build procedural meshes at the engine basic
  shapes' 100-unit (1 m) scale, or the shared marker scale shrinks them to a
  sub-pixel speck.

Probes: `re/tools/frida/d3dservice_probe.js` / `ac_d3dservice_probe.py`,
`d3dservice_geom_probe.js` / `ac_d3dservice_geom_probe.py` (device-free draw recon).
