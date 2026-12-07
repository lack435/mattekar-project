# Decal sidecar graphics and hotkey lifecycle

The installed Decal Core type library exposes `IDecalRender` with separate
window, device and reset notifications. Virindi View Service 1.0.0.47
subscribes to the service initialization phase in its COM bootstrap and
loads its runtime when that phase completes. Ordinary service phase
callbacks alone leave its Direct3D state unset.

The VVS bootstrap forwards `ChangeDirectX` to the runtime. The runtime
loads `inject.dll` and dereferences the data exports `BeginSceneO` and
`EndSceneO` as pointers to D3D9 scene callbacks before requesting
`IDirect3DDevice9` from `IDecalCore.GetD3DDevice`. Each callback uses the
x86 D3D9 calling convention and takes the device pointer. The sidecar can
publish those two exports from its own module and forward each call to its
own audit device. `ChangeHWND` and `PostReset` publish window and device
state through the other callbacks. These operations complete before
GoArrow enables or removes a VVS HUD.

In an offline GoArrow audit without graphics notifications, VVS threw
first while toggling a view whose DirectX HUD was absent. Removal later
reached a partially initialized HUD bar and threw again. With a device
and the notifications alone, the runtime stopped at the missing scene
callbacks before it queried `GetD3DDevice`. The teardown
depends on successful graphics initialization. The installed service and
plugin remain the test subjects.

A null-reference Direct3D9 device reached the device query but could not
provide the back buffer or state block VVS requests. A windowed hardware
device on a hidden sidecar-owned window provided both. The audit drives
device and window notifications without presenting frames.

## Hotkey delivery

The installed Decal Hotkey System registers an `IWindowsMessageSink`
through `IInjectService.InitPlugin`. It enables key processing on
`ICharacterStatsEvents.Login` (DISPID 1, character ID) and disables it
on `Logoff` (DISPID 14, `PlayerLogoffType`). The x86 Decal type library
defines the authorized logoff value as 1. A CharacterList received after
PlayerDescription marks that transition for the ring-driven sidecar.
The host forwards Win32 key messages to the registered sink while a
character is logged in and completes each dispatch with
`WindowMessageEnd`. It stops forwarding keys at the character-list
transition, so stale hotkeys cannot reach the previous session.
