// display_reset_guard.h -- hold retail's lost-device reset until the display can answer
// (issues #1792, #2943; re/offsets/display-reset.md).
//
// Every frame Render::CheckForLostDevice asks RenderDeviceD3D::IsResetPossible whether a lost
// device may be reset. Retail answers "no" only while TestCooperativeLevel reports
// D3DERR_DEVICELOST. When the display sleeps, the device can come back as resettable while
// IDirect3D9::GetAdapterDisplayMode still fails for its adapter. The reset that follows reads
// that query's output unchecked, raises the modal "256 color" Game Error (freezing the main
// thread), and exits the process once both reset attempts fail. The bridge hooks
// IsResetPossible and also answers "no" while that query fails, or while the session is not
// settled (#3937: through an RDP reconnect cycle the device can answer "resettable" while Reset
// returns D3DERR_DEVICELOST until retail raises its fatal "Could not initialize Direct3D"). That
// is the state retail already handles for a lost device: it keeps running and polls again next
// frame, so the reset runs once the display answers and the session has settled. It also paces a
// reset storm, a device that is reset and lost again frame after frame (#4934, AcPaceReset), and
// logs what it saw of the device, display and session when one starts.
//
// Every retail reset goes through Render::RestartRenderingSystem: that lost-device poll, and
// Device::ChangePresentation (world entry, logoff, a display preference, the bridge's forced size).
// ChangePresentation never asks whether the device can take it, so a change while the device is
// lost -- every RDP connect or disconnect gives the session a new display adapter -- spins in Reset
// and exits. The guard also hooks RestartRenderingSystem: while the device cannot reset, it keeps
// the requested presentation on the device, marks the device lost and reports success, and the
// lost-device poll runs the real reset with that presentation once the device can take it.
#pragma once

#include <windows.h>
#include <stdint.h>

// The query retail's SelectBufferFormats makes, against the renderer's IDirect3D9 and adapter
// (RenderDeviceD3D*, e.g. the RenderDevice global). bOutQueried is false when the client state
// was unreadable and nothing was asked: that alone does not hold the lost-device guard (an
// unsettled session still does), while the bridge's own forced display change
// (client_display.cpp) waits.
HRESULT AcBridge_QueryRendererDisplayMode(void* Renderer, uint32_t& OutAdapter, bool& bOutQueried);
// This session's connect state (WTS_CONNECTSTATE_CLASS) and milliseconds since it last connected
// (an RDP connect or reconnect, or the console logon). False when Windows did not say.
bool AcBridge_QuerySession(uint32_t& OutState, uint32_t& OutConnectedMs);
// "remote session active, connected 1200 ms" and the like, for a hold's log line.
void AcBridge_DescribeSession(char* OutText, size_t Size);
// What the guard last saw of the device and display, and how long ago, for a log line written
// where Direct3D must not be called (a retail dialog raised mid-reset, dialog_log.cpp).
void AcBridge_DescribeLastDeviceCheck(char* OutText, size_t Size);
// Whether retail's reset can take a presentation now (AcRendererCanReset, the session included),
// with both answers for the log. A device or display the bridge could not read leaves its HRESULT
// at E_POINTER.
bool AcBridge_IsRendererReady(void* Renderer, HRESULT& OutCooperative, HRESULT& OutDisplayMode,
                              uint32_t& OutAdapter);
// Install the hooks at attach. False (prologue drift, MinHook refusal) leaves retail's reset path
// untouched; the RestartRenderingSystem hold is best-effort beside IsResetPossible.
bool AcBridge_InstallDisplayResetGuard();
// Remove them under the eject park. Refuses (false) while a call is in flight or when a thread
// other than the render thread was ever seen in one.
bool AcBridge_RemoveDisplayResetGuard(DWORD renderThreadId);
