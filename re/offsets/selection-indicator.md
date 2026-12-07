# Selection indicator (VividTargetIndicator) -- RE findings

Retail draws four small corner markers around the selected object, colored like the
object's radar pip, and replaces them with an arrow on the screen edge when the object is
off-screen. They are UI elements over the 3D view (so they show through walls) under the
other UI, a fixed size on screen at any distance. Addresses below are VAs (RVA = VA -
0x400000). Mattekar mirrors the inputs (`AcSelectionIndicator`, captured in
`bridge/src/selection_indicator.cpp`) and draws its own markers
(`UAcSelectionIndicatorDomain`); no retail art is used.

## Addresses

| Function | VA | Conv | Notes |
|---|---|---|---|
| `VividTargetIndicator::SetSelected` | `0x4F6980` | thiscall(uint) | acceptance test + color |
| `VividTargetIndicator::UpdateDisplayState` | `0x4F6BF0` | thiscall | `m_bDisplayOn = PlayerModule::VividTargetingIndicator()` |
| `VividTargetIndicator::OnDraw` | `0x4F6EF0` | thiscall(id, status, RECT&, float) | layout below |
| `VividTargetIndicator::Initialized` | `0x4F78A0` | thiscall | registers `Draw` as the SmartBox targeting callback |
| `SmartBox::RenderNormalMode` | `0x453B40` | thiscall | after the world, calls the callback with `GetObjectBoundingBox` |
| `SmartBox::GetObjectBoundingBox` | `0x452E60` | thiscall(id, RECT*, float*) | 1 = on-screen rect, 2 = off-screen angle |
| `gmRadarUI::GetBlipColor(uint)` | `0x4D9070` | cdecl `RGBAColor*(RGBAColor*, uint iid)` | resolves any weenie, radar-listed or not |
| `ClientObjMaintSystem::GetWeenieObject` | `0x5583F0` | cdecl `(uint iid)` | |
| `ACCWeenieObject::IsOwnedByPlayer` | `0x58DF90` | thiscall, no args | reads `SmartBox+0xF4` without a null check |
| `PlayerModule::VividTargetingIndicator` | `0x5D3EE0` | thiscall bool | option bitfield `+0x8C` bit 15 (player option 14) |
| `CPhysicsObj::GetSelectionSphere` | `0x50F510` | thiscall `int(CSphere*)`, `ret 4` | setup sphere x object scale, object frame |

## Rules

- **Display gate:** only while the Vivid Targeting Indicator player option (14) is on.
  ACE's default character options include it, and ACE's `/config VividTargetingIndicator
  on|off` sets it server-side.
- **Target:** the selected iid (`0x471E54`), cleared if it is the player, owned by the
  player, or has `current_state == IN_CONTAINER` (2, `weenie+0x68`).
- **Color:** `gmRadarUI::GetBlipColor(iid)`, refreshed on selection and radar-look changes.
- **Bounds:** the selection sphere; with none, a 0.1 m sphere at (0, 0, 0.1).
- **On-screen** (the sphere passes the view-cone check and projects): the RECT is the
  projected sphere bounds. With corner size W x H and the screen W_s x H_s:
  `L = left - W`, `T = top - H`, `R = right`, `B = bottom`; `L,T >= 8`; `R >= W + 8`,
  `B >= H + 8`; `L <= W_s - 2W - 8`, `T <= H_s - 2H - 8`; `R <= W_s - W - 8`,
  `B <= H_s - H - 8`. Markers sit at (L,T), (R,T), (L,B), (R,B). Retail's top markers
  point up and its bottom markers down; Mattekar points each one at the middle of the
  four instead, which reads as brackets rather than an axis-aligned box.
- **Off-screen:** the angle is `450 - atan2(up, right)` degrees mod 360 -- clockwise from
  screen-up -- from the sphere center in the viewer frame; behind the viewer it is
  `atan2(0, right)`, i.e. 90 (right edge) or 270 (left edge). Retail picks one of eight
  arrow images by 45-degree octant and places the arrow along the matching edge with
  `tan`, inset 8 px, which jumps at the octant boundaries on a non-square screen. Mattekar
  intersects the ray with the inset screen rectangle instead and rotates the arrow freely.
