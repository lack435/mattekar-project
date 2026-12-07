# Render -- Rendering Layer Reference

Scope: Rendering layer -- render device wrappers, draw calls, render-state structs, D3D interaction on the client side.
Source: `Chorizite.NativeClientBootstrapper/AcClient/Render.cs`, enums from `Chorizite.NativeClientBootstrapper/AcClient/enum.cs`

All addresses are for the 2015 acclient.exe build, fixed base 0x400000, no ASLR.
VA = address in the delegate/global assignment. RVA = VA - 0x400000.

---

## Render (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | C++ type | notes |
|---|-------|---------|----------|-------|
| 0 | vfptr | `Render.Vtbl*` | `Render::Vtbl*` | vtable pointer |
| 1 | m_Config | `RenderConfig` | `RenderConfig` | embedded |
| 2 | m_nDisplayAdapter | `UInt32` | `unsigned int` | |
| 3 | m_DisplayModes | `SmartArray<RenderDisplayModeType>` | `SmartArray<RenderDisplayModeType,1>` | |

### Render.Vtbl (vtable -- no addresses; called via vptr dispatch)

| slot | name | C++ signature |
|------|------|---------------|
| +0x00 | `__vecDelDtor` | `void* __thiscall(Render*, unsigned int)` |
| +0x04..+0x20 | *(gap4[8])* | 8 reserved int slots |
| +0x24 | `CreateRenderDevice` | `RenderDevice* __thiscall(Render*)` |
| +0x28 | `InitInternal` | `int __thiscall(Render*)` |
| +0x2C | `CleanupInternal` | `void __thiscall(Render*)` |
| +0x30 | `Set3DViewInternal` | `int __thiscall(Render*, int, int, int, int)` |
| +0x34 | `SetFOVInternal` | `void __thiscall(Render*, float)` |
| +0x38 | `GetFogAdjustment` | `float __thiscall(Render*, float)` |
| +0x3C | `SetupViewportInternal` | `void __thiscall(Render*)` |
| +0x40 | `UpdateLightsInternal` | `void __thiscall(Render*)` |
| +0x44 | `SetMaterialInternal` | `void __thiscall(Render*, CMaterial*)` |
| +0x48 | `positionPushInternal` | `void __thiscall(Render*, int, Position*)` |
| +0x4C | `positionPopInternal` | `int __thiscall(Render*)` |
| +0x50 | `CalcObjectMatrixInternal` | `void __thiscall(Render*)` |
| +0x54 | `GetObjectMatrixInternal` | `Matrix4* __thiscall(Render*)` |
| +0x58 | `polyListFinishInternal` | `void __thiscall(Render*)` |
| +0x5C | `xformPointInternal` | `BoundingType __thiscall(Render*, AC1Legacy::Vector3*, Vec2D*)` |

### Render -- MouseSelectData (nested struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | bFoundPolygon | `Byte` | bool |
| 1 | fClosestPolygon | `Double` | 8-byte |
| 2 | PolygonID | `UInt32` | |
| 3 | PolygonIndex | `int` | |
| 4 | bFoundSphere | `Byte` | bool |
| 5 | fClosestSphere | `Double` | 8-byte |
| 6 | SphereID | `UInt32` | |
| 7 | SphereIndex | `int` | |

### Render -- LightingType (enum)

```
DYNAMIC_LIGHTING    = 0x0
STATIC_LIGHTING     = 0x1
FULL_LIGHTING       = 0x2
FORCE_LightingType_32_BIT = 0x7FFFFFFF
```

### Render -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `Begin` | 0x0054EBB0 | 0x14EBB0 | thiscall | `void Render::Begin(Render*)` |
| `CalcObjectMatrix` | 0x0054C9F0 | 0x14C9F0 | cdecl | `void Render::CalcObjectMatrix()` |
| `CheckForLostDevice` | 0x0054F4A0 | 0x14F4A0 | cdecl | `void Render::CheckForLostDevice()` |
| `End` | 0x0054EBC0 | 0x14EBC0 | thiscall | `void Render::End(Render*)` |
| `FlushGraphicsResources` | 0x0054E260 | 0x14E260 | cdecl | `bool Render::FlushGraphicsResources()` |
| `GetFogAdjustment` | 0x0058BD30 | 0x18BD30 | thiscall | `float Render::GetFogAdjustment(Render*, float fog_distance)` |
| `GetMouseSelectionObjectID` | 0x0054D560 | 0x14D560 | cdecl | `unsigned int Render::GetMouseSelectionObjectID()` |
| `GetMouseSelectionPartIndex` | 0x0054D590 | 0x14D590 | cdecl | `int Render::GetMouseSelectionPartIndex()` |
| `GetObjectMatrix` | 0x0054CA00 | 0x14CA00 | cdecl | `Matrix4* Render::GetObjectMatrix()` |
| `GetViewerBBox` | 0x0054C010 | 0x14C010 | cdecl | `void Render::GetViewerBBox(CSphere*, AC1Legacy::Vector3*, AC1Legacy::Vector3*)` |
| `Init` | 0x0054E6A0 | 0x14E6A0 | cdecl | `int Render::Init()` |
| `Set3DView` | 0x0054BE30 | 0x14BE30 | cdecl | `int Render::Set3DView(int, int, int, int)` |
| `Set3DViewInternal` | 0x0054FC80 | 0x14FC80 | thiscall | `int Render::Set3DViewInternal(Render*, int, int, int, int)` |
| `SetBuildingDetailSurface` | 0x0054C3E0 | 0x14C3E0 | cdecl | `void Render::SetBuildingDetailSurface(CSurface*)` |
| `SetBuildingDetailTiling` | 0x0054C430 | 0x14C430 | cdecl | `void Render::SetBuildingDetailTiling(float)` |
| `SetEnvironmentDetailSurface` | 0x0054C3F0 | 0x14C3F0 | cdecl | `void Render::SetEnvironmentDetailSurface(CSurface*)` |
| `SetEnvironmentDetailTiling` | 0x0054C420 | 0x14C420 | cdecl | `void Render::SetEnvironmentDetailTiling(float)` |
| `SetFOVInternal` | 0x0054BF50 | 0x14BF50 | thiscall | `void Render::SetFOVInternal(Render*, float _radians)` |
| `SetFOVRad` | 0x0054BEE0 | 0x14BEE0 | cdecl | `int Render::SetFOVRad(float _radians)` |
| `SetLandscapeDetailSurface` | 0x0054C3D0 | 0x14C3D0 | cdecl | `void Render::SetLandscapeDetailSurface(CSurface*)` |
| `SetLandscapeDetailTiling` | 0x0054C410 | 0x14C410 | cdecl | `void Render::SetLandscapeDetailTiling(float)` |
| `SetObjectDetailSurface` | 0x0054C400 | 0x14C400 | cdecl | `void Render::SetObjectDetailSurface(CSurface*)` |
| `SetObjectDetailTiling` | 0x0054C440 | 0x14C440 | cdecl | `void Render::SetObjectDetailTiling(float)` |
| `SetObjectScale` | 0x0050DF00 | 0x10DF00 | cdecl | `void Render::SetObjectScale(Vector3*)` |
| `SetOverallGraphicsQuality` | 0x0054BC30 | 0x14BC30 | cdecl | `void Render::SetOverallGraphicsQuality(unsigned int)` |
| `SetSurfaceArray` | 0x0054C3C0 | 0x14C3C0 | cdecl | `void Render::SetSurfaceArray(CSurface**)` |
| `Shutdown` | 0x0054F3B0 | 0x14F3B0 | thiscall | `void Render::Shutdown(Render*)` |
| `ShutdownRenderingSystem` | 0x0054D190 | 0x14D190 | cdecl | `void Render::ShutdownRenderingSystem()` |
| `Startup` | 0x0054F5C0 | 0x14F5C0 | thiscall | `bool Render::Startup(Render*, RenderConfig*)` |
| `StartupRenderingDevice` | 0x0054E1A0 | 0x14E1A0 | cdecl | `bool Render::StartupRenderingDevice(RenderDevicePresentation*, RenderDeviceConfig*)` |
| `StartupRenderingSystem` | 0x0054D0C0 | 0x14D0C0 | cdecl | `bool Render::StartupRenderingSystem(RenderConfig*)` |
| `add_active_light` | 0x0054CBC0 | 0x14CBC0 | cdecl | `void Render::add_active_light(int, int)` |
| `add_dynamic_light` | 0x0054E030 | 0x14E030 | cdecl | `void Render::add_dynamic_light(LIGHTINFO*, unsigned int cell_id, Frame*)` |
| `add_static_light` | 0x0054DFF0 | 0x14DFF0 | cdecl | `void Render::add_static_light(LIGHTINFO*, unsigned int cell_id, Frame*)` |
| `block_check` | 0x0054E860 | 0x14E860 | cdecl | `BoundingType Render::block_check(ViewIntervalType*, ViewIntervalType*, ViewIntervalType*, ViewIntervalType*, float, float)` |
| `clear_selection_cursor` | 0x0054C3A0 | 0x14C3A0 | cdecl | `void Render::clear_selection_cursor()` |
| `copy_view` | 0x0054EBD0 | 0x14EBD0 | cdecl | `int Render::copy_view(portal_view_type*, Vec2Dscreen**, unsigned int)` |
| `corner_plane_check` | 0x0054C540 | 0x14C540 | cdecl | `BoundingType Render::corner_plane_check(float, float, float)` |
| `enable_active_lights` | 0x0054CC90 | 0x14CC90 | cdecl | `void Render::enable_active_lights()` |
| `framePop` | 0x0054C9E0 | 0x14C9E0 | cdecl | `int Render::framePop()` |
| `framePush` | 0x0054DD60 | 0x14DD60 | cdecl | `void Render::framePush(int op, Frame*, int prevIndex)` |
| `get_clip_height` | 0x0054DC00 | 0x14DC00 | cdecl | `void Render::get_clip_height(float, float, ViewIntervalType*)` |
| `get_pt_limit` | 0x0054C450 | 0x14C450 | cdecl | `float Render::get_pt_limit(float, float, Plane*)` |
| `minimize_envcell_lighting` | 0x0054CD80 | 0x14CD80 | cdecl | `void Render::minimize_envcell_lighting(Position*, float)` |
| `obj_view_set` | 0x0054C5C0 | 0x14C5C0 | cdecl | `void Render::obj_view_set()` |
| `pick_ray` | 0x0054C220 | 0x14C220 | cdecl | `AC1Legacy::Vector3* Render::pick_ray(AC1Legacy::Vector3*, int, int)` |
| `positionPush` | 0x0054C9C0 | 0x14C9C0 | cdecl | `void Render::positionPush(int op, Position*)` |
| `remove_object_light` | 0x0054CDC0 | 0x14CDC0 | cdecl | `int Render::remove_object_light(LIGHTINFO*)` |
| `reset_active_lights_state` | 0x0054CA10 | 0x14CA10 | cdecl | `void Render::reset_active_lights_state()` |
| `restore_all_lighting` | 0x0054CE30 | 0x14CE30 | cdecl | `void Render::restore_all_lighting()` |
| `set_default_view` | 0x0054FB60 | 0x14FB60 | cdecl | `void Render::set_default_view()` |
| `set_selection_cursor` | 0x0054C360 | 0x14C360 | cdecl | `void Render::set_selection_cursor(int, int, bool)` |
| `set_vdst` | 0x0054BE50 | 0x14BE50 | cdecl | `void Render::set_vdst(float)` |
| `set_view` | 0x0054DCF0 | 0x14DCF0 | cdecl | `void Render::set_view(view_type*, int)` |
| `update_viewpoint` | 0x0054E830 | 0x14E830 | cdecl | `void Render::update_viewpoint(Frame*)` |
| `useSunlightSet` | 0x0054E060 | 0x14E060 | cdecl | `void Render::useSunlightSet(int)` |
| `viewconeCheck` | 0x0054CE60 | 0x14CE60 | cdecl | `BoundingType Render::viewconeCheck(CSphere*)` |

### Render -- Globals

| name | VA | RVA | type |
|------|----|-----|------|
| `znear` | 0x0081FC94 | 0x41FC94 | `float*` |
| `portal_npnts` | 0x00847060 | 0x447060 | `int*` |
| `selection_x` | 0x00867324 | 0x467324 | `int*` |
| `s_rDegradeDistance` | 0x0081FC68 | 0x41FC68 | `float*` |
| `tx` | 0x00847058 | 0x447058 | `long double*` |
| `PolyList` | 0x008471C8 | 0x4471C8 | `polyListEntry***` |
| `PolyNext` | 0x008672E8 | 0x4672E8 | `polyListEntry**` |
| `FramePushCount` | 0x00867338 | 0x467338 | `int*` |
| `check_curr_object` | 0x00867348 | 0x467348 | `bool*` |
| `environment_detail_tiling` | 0x0081FCBC | 0x41FCBC | `float*` |
| `ymin` | 0x008470CC | 0x4470CC | `float*` |
| `dynamic_light_used` | 0x00867248 | 0x467248 | `int**` (array[10]) |
| `yinvscale` | 0x008672F0 | 0x4672F0 | `long double*` |
| `particle_distance_2dsq` | 0x0086C208 | 0x46C208 | `float*` |
| `force_level` | 0x0081FC7C | 0x41FC7C | `int*` |
| `deg_mul` | 0x0086731C | 0x46731C | `float*` |
| `m_pRenderer` | 0x0086734C | 0x46734C | `Render**` |
| `zfar` | 0x0081FC98 | 0x41FC98 | `float*` |
| `local_object_radius` | 0x00867270 | 0x467270 | `float*` |
| `bh` | 0x008672E0 | 0x4672E0 | `long double*` |
| `environment_detail_surface` | 0x0086736C | 0x46736C | `CSurface**` |
| `portal_vertex` | 0x00847050 | 0x447050 | `view_vertex**` |
| `check_selection` | 0x0086734A | 0x46734A | `bool*` |
| `portal_obj_plane` | 0x00870088 | 0x470088 | `Plane**` (array[32]) |
| `prevLightUsage` | 0x00867278 | 0x467278 | `HWLightUsage**` (array[8]) |
| `xinvscale` | 0x008672D8 | 0x4672D8 | `long double*` |
| `bw` | 0x008672F8 | 0x4672F8 | `long double*` |
| `check_curr_object_polys` | 0x00867349 | 0x467349 | `bool*` |
| `curLightUsage` | 0x00847068 | 0x447068 | `HWLightUsage**` (array[8]) |
| `s_rUserSuppliedDegradeBias` | 0x00867318 | 0x467318 | `float*` |
| `object_distance_2dsq` | 0x00867414 | 0x467414 | `float*` |
| `vdst` | 0x0081FC90 | 0x41FC90 | `float*` |
| `viewer_pos` | 0x0081FF10 | 0x41FF10 | `Position*` |
| `world_lights` | 0x008682B0 | 0x4682B0 | `LightParms*` |
| `pushLevelOffset` | 0x0086733C | 0x46733C | `int*` |
| `fov` | 0x0081FC88 | 0x41FC88 | `float*` |
| `scale` | 0x0081FC8C | 0x41FC8C | `float*` |
| `building_detail_tiling` | 0x0081FCC0 | 0x41FCC0 | `float*` |
| `auto_update_deg_mul` | 0x0081FC78 | 0x41FC78 | `bool*` |
| `object_scale` | 0x0081FC84 | 0x41FC84 | `float*` |
| `selection_y` | 0x00867328 | 0x467328 | `int*` |
| `building_detail_surface` | 0x00867368 | 0x467368 | `CSurface**` |
| `xmax` | 0x008470D0 | 0x4470D0 | `float*` |
| `static_light_used` | 0x008470D8 | 0x4470D8 | `int**` (array[60]) |
| `FrameEra` | 0x00867340 | 0x467340 | `int*` |
| `landscape_detail_tiling` | 0x0081FCB8 | 0x41FCB8 | `float*` |
| `object_detail_tiling` | 0x0081FCC4 | 0x41FCC4 | `float*` |
| `object_detail_surface` | 0x00867370 | 0x467370 | `CSurface**` |
| `ty` | 0x00867310 | 0x467310 | `long double*` |
| `useSunlight` | 0x00867344 | 0x467344 | `int*` |
| `landscape_detail_surface` | 0x00867364 | 0x467364 | `CSurface**` |

---

## RenderConfig (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_GraphicsDriver | `GraphicsDriver` | enum UInt32 |

---

## RenderDisplayModeType (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | nWidth | `UInt32` | |
| 1 | nHeight | `UInt32` | |
| 2 | Format | `PixelFormatID` | enum UInt32 |
| 3 | nRefreshRate | `UInt32` | |

---

## RenderDevice (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | `RenderDevice.Vtbl*` | vtable pointer |
| 1 | m_presentation | `RenderDevicePresentation` | embedded |
| 2 | m_config | `RenderDeviceConfig` | embedded |
| 3 | m_caps | `RenderDeviceCaps` | embedded |
| 4 | m_displayInfo | `RenderDeviceDisplayInfo` | embedded |
| 5 | m_viewportX | `UInt32` | |
| 6 | m_viewportY | `UInt32` | |
| 7 | m_viewportWidth | `UInt32` | |
| 8 | m_viewportHeight | `UInt32` | |
| 9 | m_RenderTargetWidth | `UInt32` | |
| 10 | m_RenderTargetHeight | `UInt32` | |
| 11 | m_DisplayAspectRatio | `Single` | |
| 12 | m_ViewportAspectRatio | `Single` | |
| 13 | m_bOpenScene | `Byte` | bool |
| 14 | m_bDeviceLost | `Byte` | bool |
| 15 | m_nFrameStamp | `UInt32` | |
| 16 | m_pFrameBufferSurface | `RenderSurface*` | |
| 17 | m_pDepthStencilSurface | `RenderSurface*` | |
| 18 | m_pRenderTarget | `RenderSurface*` | |
| 19 | m_pDepthStencilTarget | `RenderSurface*` | |
| 20 | m_WireframeMode | `Byte` | bool |
| 21 | m_ReverseCulling | `Byte` | bool |
| 22 | m_GState | `RenderDevice.GraphicsStatesType` | embedded -- holds matrices + fog + lights |
| 23 | m_pDebugFont | `TextureBasedFont*` | |
| 24 | m_DebugFontWidth | `UInt32` | |
| 25 | m_DebugFontHeight | `UInt32` | |

### RenderDevice.GraphicsStatesType (nested struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | ModelToWorldMatrix | `Matrix4` | |
| 1 | WorldToViewMatrix | `Matrix4` | |
| 2 | ViewToClipMatrix | `Matrix4` | |
| 3 | AmbientLight | `RGBAColor` | |
| 4 | DistanceFogColor | `RGBAColor` | |
| 5 | DistanceFogNear | `Single` | |
| 6 | DistanceFogFar | `Single` | |
| 7 | DistantSpriteOpacityNear | `Single` | |
| 8 | DistantSpriteOpacityRange | `Single` | |
| 9 | OpacityFogNearDistance | `Single` | |
| 10 | OpacityFogRange | `Single` | |
| 11 | pMPLightSource | `RenderLight*` | |
| 12 | pMPLightProjectorTexture | `RenderTexture*` | |
| 13 | FFLightSources | `SmartArray<RenderLight>` | |
| 14 | ChangedFFLightSources | `Byte` | bool |
| 15 | FrameBufferBloomRGBAmount | `RGBAColor` | |
| 16 | PixelFilterTexCoords | `fixed int[60]` | 15*4 ints |
| 17 | BSVLightOriginAndExtrusionOffset | `Vector4` | |
| 18 | FrameBufferViewportOffsetX | `Single` | |
| 19 | FrameBufferViewportOffsetY | `Single` | |
| 20 | FrameBufferViewportScaleX | `Single` | |
| 21 | FrameBufferViewportScaleY | `Single` | |

### RenderDevice.Vtbl (vtable -- no absolute addresses; called via vptr dispatch)

| slot | name | C++ signature |
|------|------|---------------|
| +0x00 | `__vecDelDtor` | `void* __thiscall(RenderDevice*, unsigned int)` |
| +0x04..+0x30 | *(gap4[12])* | 12 reserved int slots |
| +0x34 | `CreateSurface` | `RenderSurface* __thiscall(RenderDevice*)` |
| +0x38 | `CreateTexture` | `RenderTexture* __thiscall(RenderDevice*)` |
| +0x3C | `CreateIndexBuffer` | `RenderIndexBuffer* __thiscall(RenderDevice*)` |
| +0x40 | `CreateVertexBuffer` | `RenderVertexBuffer* __thiscall(RenderDevice*)` |
| +0x44 | `BeginScene` | `void __thiscall(RenderDevice*)` |
| +0x48 | `EndScene` | `void __thiscall(RenderDevice*)` |
| +0x4C | `Flip` | `void __thiscall(RenderDevice*)` |
| +0x50 | `Clear` | `void __thiscall(RenderDevice*, unsigned int, RGBAColor*, float)` |
| +0x54 | `IsResetPossible` | `bool __thiscall(RenderDevice*)` |
| +0x58 | `SetRenderTarget` | `void __thiscall(RenderDevice*, unsigned int, RenderSurface*, RenderSurface*)` |
| +0x5C | `ResetDevice` | `bool __thiscall(RenderDevice*, RenderDevicePresentation*)` |
| +0x60 | `GenerateSurfaceFromFrontBuffer` | `RenderSurface* __thiscall(RenderDevice*)` |
| +0x64 | `SetViewport` | `void __thiscall(RenderDevice*, unsigned int, unsigned int, unsigned int, unsigned int, bool)` |
| +0x68 | `SetLandscape` | `void __thiscall(RenderDevice*, LScape*)` |
| +0x6C | `DrawInside` | `void __thiscall(RenderDevice*, CEnvCell*)` |
| +0x70 | `DrawPortal` | `void __thiscall(RenderDevice*, CPortalPoly*, int, int)` |
| +0x74 | `DrawBlock` | `void __thiscall(RenderDevice*, CLandBlock*)` |
| +0x78 | `DrawLandCell` | `void __thiscall(RenderDevice*, CLandCell*)` |
| +0x7C | `DrawSortCell` | `void __thiscall(RenderDevice*, CSortCell*)` |
| +0x80 | `DrawEnvCell` | `void __thiscall(RenderDevice*, CEnvCell*)` |
| +0x84 | `DrawObjCell` | `void __thiscall(RenderDevice*, CObjCell*)` |
| +0x88 | `DrawObjCellForDummies` | `void __thiscall(RenderDevice*, CObjCell*)` |
| +0x8C | `DrawBuilding` | `void __thiscall(RenderDevice*, CBuildingObj*)` |
| +0x90 | `DrawBuildingLeaf` | `void __thiscall(RenderDevice*, unsigned int)` |
| +0x94 | `DrawMesh` | `ObjectDrawStatus __thiscall(RenderDevice*, CGfxObj*, Position*, bool)` |
| +0x98 | `DrawDetailMesh` | `void __thiscall(RenderDevice*, CGfxObj*, Position*)` |

### RenderDevice -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `GetDisplayHeight` | 0x0054FD30 | 0x14FD30 | thiscall | `unsigned int RenderDevice::GetDisplayHeight(RenderDevice*)` |
| `GetDisplayWidth` | 0x0054FD20 | 0x14FD20 | thiscall | `unsigned int RenderDevice::GetDisplayWidth(RenderDevice*)` |
| `GetUISurfaceFormat` | 0x0054FE80 | 0x14FE80 | thiscall | `PixelFormatID RenderDevice::GetUISurfaceFormat(RenderDevice*)` |

### RenderDevice -- Globals

| name | VA | RVA | type |
|------|----|-----|------|
| `render_device` | 0x00870340 | 0x470340 | `RenderDevice**` |

---

## RenderDeviceD3D (struct)

Wraps RenderDevice; adds D3D9 device pointer.
Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | RenderDevice | `RenderDevice` | embedded base |
| 1 | m_AdapterID | `uint` | |
| 2 | m_D3DDeviceType | `uint` | |
| 3 | m_D3DCaps | `_D3DCAPS9` | embedded |
| 4 | m_PresentSourceRect | `tagRECT` | |
| 5 | m_PresentDestRect | `tagRECT` | |
| 6 | m_hPresentWindow | `HWND__*` | |
| 7 | m_nFrontBufferWidth | `uint` | |
| 8 | m_nFrontBufferHeight | `uint` | |
| 9 | m_pDirect3DDevice | `IDirect3DDevice9*` | the raw D3D9 device |

---

## _D3DCAPS9 (struct)

Standard D3D9 caps struct; 64 fields. All int/uint/float (4-byte). Key fields:

| # | field | C# type |
|---|-------|---------|
| 0 | DeviceType | `uint` |
| 1 | AdapterOrdinal | `uint` |
| 2-9 | Caps/Caps2/Caps3/PresentationIntervals/CursorCaps/DevCaps/PrimitiveMiscCaps/RasterCaps | `int` |
| 10-17 | ZCmpCaps..LineCapas (compare/blend/shade caps) | `int` |
| 18-19 | MaxTextureWidth/Height | `int` |
| 46 | VertexShaderVersion | `int` |
| 48 | PixelShaderVersion | `int` |
| 54-57 | VS20Caps/PS20Caps | `_D3DVSHADERCAPS2_0` |
| ... | etc. | ... |

---

## _D3DVSHADERCAPS2_0 (struct)

| # | field | C# type |
|---|-------|---------|
| 0 | Caps | `int` |
| 1 | DynamicFlowControlDepth | `int` |
| 2 | NumTemps | `int` |
| 3 | StaticFlowControlDepth | `int` |

---

## RenderDeviceConfig (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | hFocusWindow | `HWND__*` | |
| 1 | bUseStencilBuffer | `Byte` | bool |
| 2 | bSoftwareVertexProcessing | `Byte` | bool |
| 3 | bUsePureDevice | `Byte` | bool |

---

## RenderDevicePresentation (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | hRenderWindow | `HWND__*` | |
| 1 | Width | `UInt32` | |
| 2 | Height | `UInt32` | |
| 3 | FullScreen | `Byte` | bool |
| 4 | FSRefreshRate | `UInt32` | |
| 5 | FSBitsPerPixel | `UInt32` | |
| 6 | FSTripleBuffering | `Byte` | bool |
| 7 | FSSyncToDisplayRefresh | `Byte` | bool |
| 8 | Antialiasing | `Byte` | bool |

### RenderDevicePresentation -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `__Ctor` | 0x00439140 | 0x039140 | thiscall | `void RenderDevicePresentation::RenderDevicePresentation(RenderDevicePresentation*)` |

---

## RenderDeviceCaps (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | MaxTextureWidth | `UInt32` | |
| 1 | MaxTextureHeight | `UInt32` | |
| 2 | MaxSimultaneousTextures | `UInt32` | |
| 3 | MaxTextureBlendStages | `UInt32` | |
| 4 | MaxSimultaneousRenderTargets | `UInt32` | |
| 5 | MaxActiveLights | `UInt32` | |
| 6 | MaxUserClipPlanes | `UInt32` | |
| 7 | bCanDoSinglePassDetailing | `Byte` | bool |
| 8 | bTexOpDotProduct3 | `Byte` | bool |
| 9 | bTexOpBumpEnvMap | `Byte` | bool |
| 10 | bDestinationAlpha | `Byte` | bool |
| 11 | bSquareTexturesOnly | `Byte` | bool |
| 12 | b3DTextures | `Byte` | bool |
| 13 | bCubeTextures | `Byte` | bool |
| 14 | bColorWriteControl | `Byte` | bool |
| 15 | bHardwareVertexProcessing | `Byte` | bool |
| 16 | bOcclusionQueries | `Byte` | bool |
| 17 | bSimpleNonPowerOfTwoTextures | `Byte` | bool |
| 18 | bPointSprites | `Byte` | bool |
| 19 | bAutoGenMipMaps | `Byte` | bool |
| 20 | bDynamicTextures | `Byte` | bool |
| 21 | bSlopeScaleDepthBias | `Byte` | bool |
| 22 | bBlendOp | `Byte` | bool |
| 23 | bTwoSidedStencil | `Byte` | bool |
| 24 | bCompressedTextures | `Byte` | bool |

---

## RenderDeviceDisplayInfo (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | bStencilBuffer | `Byte` | bool |
| 1 | bTextureRenderTargets | `Byte` | bool |
| 2 | bMultiSampling | `Byte` | bool |
| 3 | bMultiSample_2_Samples | `Byte` | bool |
| 4 | bMultiSample_4_Samples | `Byte` | bool |
| 5 | pfRenderTargets | `PixelFormatID` | enum |
| 6 | pfDepthBuffers | `PixelFormatID` | |
| 7 | pfRGBTextures | `PixelFormatID` | |
| 8 | pfARGBTextures | `PixelFormatID` | |
| 9 | pfAlphaTextures | `PixelFormatID` | |
| 10 | pfRGBSurfaces | `PixelFormatID` | |
| 11 | pfARGBSurfaces | `PixelFormatID` | |
| 12 | pfAlphaSurfaces | `PixelFormatID` | |
| 13 | pfLowRGBSurfaces | `PixelFormatID` | |
| 14 | pfLowARGBSurfaces | `PixelFormatID` | |
| 15 | pfLowAlphaSurfaces | `PixelFormatID` | |

---

## ViewIntervalType (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | bound | `fixed int[32]` | 32 ints |

---

## polyListEntry (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | poly | `CPolygon*` | |
| 1 | planeMask | `int` | |

---

## HWLightUsage (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | carryOver | `Byte` | bool |
| 1 | lightClass | `int` | |
| 2 | index | `int` | |

---

## LightParms (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | ambient_color | `RGBColor` | embedded |
| 1 | sunlight_color | `RGBColor` | embedded |
| 2 | sunlight | `AC1Legacy.Vector3` | embedded |
| 3 | m_bSunlightValid | `Byte` | bool |
| 4 | m_Sunlight | `RenderLight` | embedded |
| 5 | num_static_lights | `int` | |
| 6 | static_lights | `fixed int[60]` | array of RenderLight* (or index) |
| 7 | sorted_static_lights | `fixed int[60]` | |
| 8 | num_dynamic_lights | `int` | |
| 9 | dynamic_lights | `fixed int[10]` | |
| 10 | sorted_dynamic_lights | `fixed int[10]` | |

---

## RenderLight (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | d3dLight | `_D3DLIGHT9` | embedded D3D9 light |
| 1 | d3dLightIndex | `int` | |
| 2 | cellID | `UInt32` | |
| 3 | info | `LIGHTINFO` | embedded |
| 4 | distancesq | `Single` | |

---

## _D3DLIGHT9 (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | Type | `_D3DLIGHTTYPE` | enum |
| 1 | Diffuse | `_D3DCOLORVALUE` | RGBA float4 |
| 2 | Specular | `_D3DCOLORVALUE` | |
| 3 | Ambient | `_D3DCOLORVALUE` | |
| 4 | Position | `_D3DVECTOR` | xyz |
| 5 | Direction | `_D3DVECTOR` | |
| 6 | Range | `Single` | |
| 7 | Falloff | `Single` | |
| 8 | Attenuation0 | `Single` | |
| 9 | Attenuation1 | `Single` | |
| 10 | Attenuation2 | `Single` | |
| 11 | Theta | `Single` | |
| 12 | Phi | `Single` | |

---

## _D3DVECTOR (struct)

| # | field | C# type |
|---|-------|---------|
| 0 | x | `Single` |
| 1 | y | `Single` |
| 2 | z | `Single` |

---

## RenderIndexBuffer (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | `RenderIndexBuffer.Vtbl*` | |
| 1 | m_nNumIndices | `UInt32` | |
| 2 | m_nActualNumIndices | `UInt32` | |
| 3 | indexSize | `char` | 2 or 4 byte indices |
| 4 | indices | `char*` | raw index data |
| 5 | staticData | `Byte` | bool |
| 6 | m_OnlyWriteOnce | `Byte` | bool |
| 7 | locked | `Byte` | bool |
| 8 | needRefresh | `Byte` | bool |
| 9 | m_bUseIndexCaching | `Byte` | bool |
| 10 | m_nMinVertexIndex | `UInt32` | |
| 11 | m_nMaxVertexIndex | `UInt32` | |
| 12 | m_bNeedRecalcMinMax | `Byte` | bool |

### RenderIndexBuffer.Vtbl

| slot | name | C++ signature |
|------|------|---------------|
| +0x00 | `__vecDelDtor` | `void* __thiscall(RenderIndexBuffer*, unsigned int)` |
| +0x04 | `Startup` | `bool __thiscall(RenderIndexBuffer*, unsigned int, char, bool, bool, bool)` |
| +0x08 | `Shutdown` | `void __thiscall(RenderIndexBuffer*)` |
| +0x0C | `Duplicate` | `RenderIndexBuffer* __thiscall(RenderIndexBuffer*)` |

---

## TextureBasedFont (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | `Turbine_RefCount` | base ref-count |
| 1 | m_SourceFontDID | `UInt32` | DAT font DID |
| 2 | m_pTexture | `RenderTexture*` | |
| 3 | m_pMaterial | `RenderMaterial*` | |
| 4 | m_FirstUnicodeCharacter | `UInt16` | |
| 5 | m_LastUnicodeCharacter | `UInt16` | |
| 6 | m_MaxCharacterHeight | `UInt32` | |
| 7 | m_HorizontalSpacing | `UInt32` | |
| 8 | m_VerticalSpacing | `UInt32` | |
| 9 | m_Characters | `FixedArray<TextureBasedFontCharacter>` | |
| 10 | m_IsReadyToRender | `Byte` | bool |
| 11 | m_QueuedTextUsesScaling | `Byte` | bool |

---

## TextureBasedFontCharacter (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_U0 | `Single` | UV rect |
| 1 | m_V0 | `Single` | |
| 2 | m_U1 | `Single` | |
| 3 | m_V1 | `Single` | |
| 4 | m_Width | `char` | |
| 5 | m_Height | `char` | |
| 6 | m_HorizontalOffsetBefore | `char` | |
| 7 | m_HorizontalOffsetAfter | `char` | |
| 8 | m_VerticalOffsetBefore | `char` | |

---

## RenderMaterial (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | `DBObj` | base |
| 1 | m_IsInstance | `Byte` | bool |
| 2 | properties | `MaterialModifier` | embedded |
| 3 | layers | `SmartArray<PTR<MaterialLayer>>` | |
| 4 | m_MaterialShaderConstantNames | `SmartArray<PStringBase<char>>` | |
| 5 | m_MaterialShaderConstants | `SmartArray<MaterialShaderConstant>` | |
| 6 | m_IsOptimized | `Byte` | bool |
| 7 | m_SupportsLighting | `Byte` | bool |
| 8 | m_SupportsMultiPassLighting | `Byte` | bool |
| 9 | m_SupportsCombinedAmbientPass | `Byte` | bool |
| 10 | m_SupportsGlowing | `Byte` | bool |
| 11 | m_NeedsAlphaBlendPass | `Byte` | bool |
| 12 | m_UsesVideoPost | `Byte` | bool |
| 13 | m_Opacity | `Single` | |
| 14 | *(m_LayerIndices)* | `char[45][8][3]` | NOTE: Chorizite marks this `(ERR)` -- layout is approximate |

### RenderMaterial -- Functions (verified addresses only)

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `CopyInto` | 0x00449A60 | 0x049A60 | thiscall | `bool RenderMaterial::CopyInto(RenderMaterial*, DBObj*)` |
| `End` | 0x00449970 | 0x049970 | thiscall | `void RenderMaterial::End(RenderMaterial*)` |

---

## MaterialModifier (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | a0 | `DBObj` | base |
| 1 | properties | `SmartArray<PTR<MaterialProperty>>` | |

---

## MaterialProperty (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | name | `PStringBase<char>` | |
| 1 | nameID | `UInt32` | |
| 2 | dataType | `RMDataType` | enum |
| 3 | dataLength | `UInt32` | |
| 4 | data | `void*` | |
| 5 | dataName | `PStringBase<char>` | |
| 6 | m_IsShaderConstant | `Byte` | bool |
| 7 | fields | `SmartArray<PTR<MaterialField>>` | |
| 8 | m_pCachedTexture | `RenderTexture*` | |

---

## MaterialField (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | fieldType | `RMFieldType` | enum |
| 1 | dataType | `RMDataType` | enum |
| 2 | layerIndex | `UInt32` | |
| 3 | tcIndex | `UInt32` | union: stageIndex / modifierIndex |

---

## MaterialLayer (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_Options | `UInt32` | |
| 1 | m_TrueFlags | `UInt32` | |
| 2 | m_FalseFlags | `UInt32` | |
| 3 | m_RenderPass | `RenderPassType` | enum |
| 4 | m_ShaderResources | `SmartArray<ShaderResourceType>` | |
| 5 | m_Stages | `SmartArray<PTR<LayerStage>>` | |
| 6 | m_FFModifiers | `SmartArray<PTR<LayerModifier>>` | |
| 7 | m_SourceBlend | `BlendMode` | enum |
| 8 | m_DestBlend | `BlendMode` | enum |
| 9 | m_BlendOp | `BlendOpType` | enum |
| 10 | m_DepthTest | `DepthTestMode` | enum |
| 11 | m_DepthWrite | `Byte` | bool |
| 12 | m_CullMode | `CullModeType` | enum |
| 13 | m_AlphaTest | `Byte` | bool |
| 14 | m_AlphaTestRef | `Waveform` | embedded |
| 15 | m_cDiffuse | `RGBAColor` | |
| 16 | m_cSpecular | `RGBAColor` | |
| 17 | m_wSpecularPower | `Waveform` | embedded |
| 18 | m_cDye | `RGBAColor` | |

### MaterialLayer -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `Begin` | 0x0044A930 | 0x04A930 | thiscall | `void MaterialLayer::Begin(MaterialLayer*)` |
| `End` | 0x0044A4F0 | 0x04A4F0 | thiscall | `void MaterialLayer::End(MaterialLayer*)` |
| `SetDiffuse` | 0x0043DC50 | 0x03DC50 | thiscall | `void MaterialLayer::SetDiffuse(MaterialLayer*, RGBAColor*)` |

---

## MaterialShaderConstant (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_PropertyType | `UInt32` | |
| 1 | m_pPropertyValue | `BasePropertyValue*` | |

---

## ShaderResourceType (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | Version | `ShaderVersionType` | enum: 1.1 or 2.0 |
| 1 | VertexShaderFunctionName | `PStringBase<char>` | |
| 2 | PixelShaderFunctionName | `PStringBase<char>` | |
| 3 | BinaryVertexShaderData | `SmartBuffer` | |
| 4 | BinaryPixelShaderData | `SmartBuffer` | |

---

## LayerStage (struct)

Offsets follow x86 (4-byte ptr) natural alignment; embedded structs expand inline.

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | m_SamplerName | `PStringBase<char>` | |
| 1 | m_TextureFileName | `PStringBase<char>` | |
| 2 | m_TextureDID | `UInt32` | DAT texture DID |
| 3 | m_pTexture | `RenderTexture*` | |
| 4 | m_SpecialTexture | `UInt32` | |
| 5 | m_AddressModeU | `TexAddress` | enum |
| 6 | m_AddressModeV | `TexAddress` | enum |
| 7 | m_MinFilterMode | `TexFilterMode` | enum |
| 8 | m_MagFilterMode | `TexFilterMode` | enum |
| 9 | m_MipFilterMode | `TexFilterMode` | enum |
| 10 | m_FFColorOp | `TextureOp` | enum |
| 11 | m_FFColorArg1 | `UInt32` | |
| 12 | m_FFColorArg2 | `UInt32` | |
| 13 | m_FFAlphaOp | `TextureOp` | enum |
| 14 | m_FFAlphaArg1 | `UInt32` | |
| 15 | m_FFAlphaArg2 | `UInt32` | |
| 16 | m_FFTexCoordIndex | `UInt32` | |
| 17 | m_FFUseProjection | `Byte` | bool |

### LayerStage -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `ReleaseSubObjects` | 0x00447F60 | 0x047F60 | thiscall | `bool LayerStage::ReleaseSubObjects(LayerStage*)` |

---

## LayerModifier (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | vfptr | `LayerModifier.Vtbl*` | |

### LayerModifier.Vtbl

| slot | name | C++ signature |
|------|------|---------------|
| +0x00 | `_GetType` | `LayerModType __thiscall(LayerModifier*)` |
| +0x04 | `GetSize` | `unsigned int __thiscall(LayerModifier*)` |
| +0x08 | `DoesModifyVertex` | `bool __thiscall(LayerModifier*)` |
| +0x0C | `Copy` | `LayerModifier* __thiscall(LayerModifier*)` |
| +0x10 | `Apply` | `void __thiscall(LayerModifier*, void*, VertexFormatInfo*)` |
| +0x14 | `ApplyTextureTransform` | `void __thiscall(LayerModifier*, Matrix4*)` |
| +0x18 | `Serialize` | `void __thiscall(LayerModifier*, Archive*)` |
| +0x1C | `LoadFromFileNode` | `bool __thiscall(LayerModifier*, PFileNode*, RenderMaterial*, unsigned int, unsigned int)` |
| +0x20 | `SaveToFileNode` | `bool __thiscall(LayerModifier*, PFileNode*, RenderMaterial*, unsigned int, unsigned int)` |

---

## Waveform (struct)

| # | field | C# type | notes |
|---|-------|---------|-------|
| 0 | type | `WaveformType` | enum |
| 1 | _base | `Single` | |
| 2 | base_vel | `Single` | |
| 3 | amplitude | `Single` | |
| 4 | amplitude_vel | `Single` | |
| 5 | phase | `Single` | |
| 6 | phase_vel | `Single` | |
| 7 | frequency | `Single` | |
| 8 | frequency_vel | `Single` | |
| 9 | roughness | `Single` | |
| 10 | roughness_vel | `Single` | |

### Waveform -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `__Ctor(float)` | 0x005B2280 | 0x1B2280 | thiscall | `void Waveform::Waveform(Waveform*, float _base)` |
| `__Ctor()` | 0x005B2250 | 0x1B2250 | thiscall | `void Waveform::Waveform(Waveform*)` |
| `GetTypeString` | 0x005B27A0 | 0x1B27A0 | thiscall | `void Waveform::GetTypeString(Waveform*, PStringBase<char>*)` |
| `GetValue` | 0x005B2230 | 0x1B2230 | thiscall | `float Waveform::GetValue(Waveform*, long double time)` |
| `GetValueForPhase` | 0x005B2010 | 0x1B2010 | thiscall | `float Waveform::GetValueForPhase(Waveform*, float p, long double time)` |
| `Output` | 0x005B28A0 | 0x1B28A0 | thiscall | `void Waveform::Output(Waveform*, PFileNode*)` |
| `Parse` | 0x005B2300 | 0x1B2300 | thiscall | `bool Waveform::Parse(Waveform*, PFileNode*)` |
| `Serialize` | 0x005B22C0 | 0x1B22C0 | thiscall | `void Waveform::Serialize(Waveform*, Archive*)` |
| `SetDefaults` | 0x005B1FE0 | 0x1B1FE0 | thiscall | `void Waveform::SetDefaults(Waveform*)` |
| `ToString` | 0x005B2C30 | 0x1B2C30 | thiscall | `PStringBase<char>* Waveform::ToString(Waveform*)` |

### Waveform -- Globals

| name | VA | RVA | type |
|------|----|-----|------|
| `perlinNoise` | 0x008EF144 | 0x4EF144 | `PerlinNoise*` |

---

## PerlinNoise (struct)

No fields declared (opaque).

### PerlinNoise -- Functions

| function | VA | RVA | conv | C++ signature |
|----------|----|-----|------|---------------|
| `Init` | 0x005B38D0 | 0x1B38D0 | thiscall | `void PerlinNoise::Init(PerlinNoise*)` |
| `Noise` | 0x005B3980 | 0x1B3980 | thiscall | `float PerlinNoise::Noise(PerlinNoise*, long double)` |
| `fBm1` | 0x005B3A10 | 0x1B3A10 | thiscall | `float PerlinNoise::fBm1(PerlinNoise*, long double, long double, long double, long double)` |

---

## Enums

### GraphicsDriver : UInt32
```
GDRIVER_NULL     = 0x0
GDRIVER_DIRECT3D = 0x1
```

### BoundingType : UInt32
```
OUTSIDE          = 0x0
PARTIALLY_INSIDE = 0x1
ENTIRELY_INSIDE  = 0x2
```

### ObjectDrawStatus : UInt32
```
UNKNOWN_ODS           = 0x0
OUTSIDE_VIEWCONE_ODS  = 0x1
INSIDE_VIEWCONE_ODS   = 0x2
UNDER_CURSOR_ODS      = 0x3
```

### PixelFormatID : UInt32
```
PFID_UNKNOWN     = 0x0
PFID_R8G8B8      = 0x14
PFID_A8R8G8B8    = 0x15
PFID_X8R8G8B8    = 0x16
PFID_R5G6B5      = 0x17
PFID_X1R5G5B5    = 0x18
PFID_A1R5G5B5    = 0x19
PFID_A4R4G4B4    = 0x1A
PFID_R3G3B2      = 0x1B
PFID_A8          = 0x1C
PFID_A8R3G3B2    = 0x1D
PFID_X4R4G4B4    = 0x1E
PFID_A2B10G10R10 = 0x1F
PFID_A8B8G8R8    = 0x20
PFID_X8B8G8R8    = 0x21
PFID_A2R10G10B10 = 0x23
PFID_A8P8        = 0x28
PFID_P8          = 0x29
PFID_L8          = 0x32
PFID_A8L8        = 0x33
... (additional PFID values exist; see enum.cs line 192+)
```

### BlendMode : UInt32
```
BLEND_ZERO           = 0x1
BLEND_ONE            = 0x2
BLEND_SRCCOLOR       = 0x3
BLEND_INVSRCCOLOR    = 0x4
BLEND_SRCALPHA       = 0x5
BLEND_INVSRCALPHA    = 0x6
BLEND_DSTALPHA       = 0x7
BLEND_INVDSTALPHA    = 0x8
BLEND_DSTCOLOR       = 0x9
BLEND_INVDSTCOLOR    = 0xA
BLEND_SRCALPHASAT    = 0xB
BLEND_BOTHSRCALPHA   = 0xC
BLEND_BOTHINVSRCALPHA = 0xD
BLEND_BLENDFACTOR    = 0xE
BLEND_INVBLENDFACTOR = 0xF
BLEND_INVALID        = 0x7FFFFFFF
```

### BlendOpType : UInt32
```
BLENDOP_ADD        = 0x1
BLENDOP_SUBTRACT   = 0x2
BLENDOP_REVSUBTRACT = 0x3
BLENDOP_MIN        = 0x4
BLENDOP_MAX        = 0x5
BLENDOP_INVALID    = 0x7FFFFFFF
```

### TextureOp : UInt32
```
TEXOP_DISABLE                = 0x1
TEXOP_SELECTARG1             = 0x2
TEXOP_SELECTARG2             = 0x3
TEXOP_MODULATE               = 0x4
TEXOP_MODULATE2X             = 0x5
TEXOP_MODULATE4X             = 0x6
TEXOP_ADD                    = 0x7
TEXOP_ADDSIGNED              = 0x8
TEXOP_ADDSIGNED2X            = 0x9
TEXOP_SUBTRACT               = 0xA
TEXOP_ADDSMOOTH              = 0xB
TEXOP_BLENDDIFFUSEALPHA      = 0xC
TEXOP_BLENDTEXTUREALPHA      = 0xD
TEXOP_BLENDFACTORALPHA       = 0xE
TEXOP_BLENDTEXTUREALPHAPM    = 0xF
TEXOP_BLENDCURRENTALPHA      = 0x10
TEXOP_PREMODULATE            = 0x11
TEXOP_MODULATEALPHA_ADDCOLOR = 0x12
TEXOP_MODULATECOLOR_ADDALPHA = 0x13
TEXOP_MODULATEINVALPHA_ADDCOLOR = 0x14
TEXOP_MODULATEINVCOLOR_ADDALPHA = 0x15
TEXOP_BUMPENVMAP             = 0x16
TEXOP_BUMPENVMAPLUMINANCE    = 0x17
TEXOP_DOTPRODUCT3            = 0x18
TEXOP_MULTIPLYADD            = 0x19
TEXOP_LERP                   = 0x1A
TEXOP_INVALID                = 0x7FFFFFFF
```

### TexAddress : UInt32
```
TEXADDRESS_WRAP       = 0x1
TEXADDRESS_MIRROR     = 0x2
TEXADDRESS_CLAMP      = 0x3
TEXADDRESS_BORDER     = 0x4
TEXADDRESS_MIRRORONCE = 0x5
TEXADDRESS_INVALID    = 0x7FFFFFFF
```

### TexFilterMode : UInt32
```
TEXFILTER_NONE          = 0x0
TEXFILTER_POINT         = 0x1
TEXFILTER_LINEAR        = 0x2
TEXFILTER_ANISOTROPIC   = 0x3
TEXFILTER_PYRAMIDALQUAD = 0x6
TEXFILTER_GAUSSIANQUAD  = 0x7
TEXFILTER_INVALID       = 0x7FFFFFFF
```

### DepthTestMode : UInt32
```
DEPTHTEST_NEVER        = 0x1
DEPTHTEST_LESS         = 0x2
DEPTHTEST_EQUAL        = 0x3
DEPTHTEST_LESSEQUAL    = 0x4
DEPTHTEST_GREATER      = 0x5
DEPTHTEST_NOTEQUAL     = 0x6
DEPTHTEST_GREATEREQUAL = 0x7
DEPTHTEST_ALWAYS       = 0x8
DEPTHTEST_INVALID      = 0x7FFFFFFF
```

### CullModeType : UInt32
```
CULLMODE_NONE    = 0x1
CULLMODE_CW      = 0x2
CULLMODE_CCW     = 0x3
CULLMODE_INVALID = 0x7FFFFFFF
```

### RenderPassType : UInt32
```
RenderPass_Default                                 = 0x0
RenderPass_DirectionalLightDiffuseAndSpecular      = 0x1
RenderPass_PointLightDiffuseAndSpecular            = 0x2
RenderPass_PointLightDiffuseAndSpecularProjector   = 0x3
RenderPass_AmbientLight_DirectionalLightDiffuseAndSpecular = 0x4
RenderPass_AmbientLight_PointLightDiffuseAndSpecular = 0x5
RenderPass_DistanceFog                             = 0x6
RenderPass_FixedFunctionGlow                       = 0x7
RenderPass_ShaderGlow                              = 0x8
RenderPass_LandscapeShadowMap                      = 0x9
RenderPass_AlphaBlend                              = 0xA
RenderPass_AL_0DL_0PL..RenderPass_AL_1DL_7PL_Fog  = 0xB..0x2C  (AL/DL/PL combination passes)
RenderPass_MaxPasses                               = 0x2D
RenderPass_Invalid                                 = 0x2E
```

### WaveformType : UInt32
```
WAVEFORM_INVALID   = 0x0
WAVEFORM_NONE      = 0x1
WAVEFORM_SPEED     = 0x2
WAVEFORM_NOISE     = 0x3
WAVEFORM_SINE      = 0x4
WAVEFORM_SQUARE    = 0x5
WAVEFORM_BOUNCE    = 0x6
WAVEFORM_PERLIN    = 0x7
WAVEFORM_FRACTAL   = 0x8
WAVEFORM_FRAMELOOP = 0x9
NUM_WAVEFORMS      = 0xA
```

### LayerModType : UInt32
```
LAYERMOD_UVTRANSLATE  = 0x1
LAYERMOD_UVROTATE     = 0x2
LAYERMOD_UVSCALE      = 0x3
LAYERMOD_UVTRANSFORM  = 0x4
LAYERMOD_INVALID      = 0x5
```

### ShaderVersionType : UInt32
```
ShaderVersion_1_1         = 0x0
ShaderVersion_2_0         = 0x1
ShaderVersion_MaxVersions = 0x2
ShaderVersion_Invalid     = 0x3
```

### RMDataType : UInt32
```
RMDATA_WAVEFORM    = 0x3E8
RMDATA_COLOR       = 0x7D0
RMDATA_TEXTURE     = 0xBB8
RMDATA_BOOL        = 0xFA0
RMDATA_TEXTURE_PTR = 0x2710
RMDATA_INVALID     = 0x7FFFFFFF
```

### RMFieldType : UInt32
```
RMFIELD_LAYER_DIFFUSE               = 0x0
RMFIELD_LAYER_SPECULAR              = 0x1
RMFIELD_LAYER_SPECULARPOWER         = 0x2
RMFIELD_LAYER_DYE                   = 0x3
RMFIELD_LAYER_CULLMODE              = 0x4
RMFIELD_LAYER_DEPTHTEST             = 0x5
RMFIELD_LAYER_DEPTHWRITE            = 0x6
RMFIELD_LAYER_ALPHATEST             = 0x7
RMFIELD_LAYER_ALPHATESTREF          = 0x8
RMFIELD_LAYER_STAGE_TEXTURE         = 0x9
RMFIELD_LAYER_STAGE_ADDRESSMODEU    = 0xA
RMFIELD_LAYER_STAGE_ADDRESSMODEV    = 0xB
RMFIELD_LAYER_MOD_ORIGIN_XTRANSLATE = 0xC
... (continues to 0x24; see enum.cs line 2216+)
RMFIELD_LAYER_MOD_UVSCALE_VSCALE    = 0x24
```

### _D3DLIGHTTYPE : UInt32
```
D3DLIGHT_POINT         = 0x1
D3DLIGHT_SPOT          = 0x2
D3DLIGHT_DIRECTIONAL   = 0x3
D3DLIGHT_PARALLELPOINT = 0x4
D3DLIGHT_FORCE_DWORD   = 0x7FFFFFFF
```

### LightClass : UInt32
```
SUNLIGHT  = 0x0
STATIC    = 0x1
DYNAMIC   = 0x2
NO_LIGHT  = 0xFFFFFFFF
```

---

## Notes / Gotchas

- **RenderDevice::EndScene vtable slot** (+0x48 in the Vtbl) is the virtual-dispatch path for the D3D9 `EndScene` call. Our bridge inline-hooks the *concrete* `EndScene` address through the vtable of the real device instance (MinHook on the shared address). This vtable layout confirms EndScene is at slot index 6 (0-based, after the 12-slot gap) relative to the vtable base.
- **RenderDeviceD3D** is the concrete subclass stored behind `Render::m_pRenderer` (RVA 0x46734C) / `RenderDevice::render_device` (RVA 0x470340). The `m_pDirect3DDevice` field is the raw IDirect3DDevice9* -- useful for D3D state inspection.
- **Render::fov** (RVA 0x41FC88) and **Render::SetFOVRad** (RVA 0x14BEE0) are the direct handles for reading/overriding the field of view.
- **Render::viewer_pos** (RVA 0x41FF10) is the static `Position*` used by the renderer -- distinct from the CPlayerSystem player position (RVA 0x47119c used by the bridge).
- **RenderMaterial::m_LayerIndices** is flagged `(ERR)` by Chorizite -- the C# binding could not represent `char[45][8][3]` correctly; treat the tail of RenderMaterial as unreliable for byte-offset calculation.
- **RenderPassType** has 45 entries (0x0..0x2E); the bulk are AL/DL/PL shader-pass permutations. Only 0x0..0xA are named singletons; the rest follow the pattern in enum.cs lines 2139-2168.
