#pragma once

#include <windows.h>

// Hide the client's own top-level window so the player only ever sees the UE app
// (ADR 0006 P1 -- "host from the very beginning"). Gated on the AC_BRIDGE_HIDE
// environment variable (set to "1" by the host/launcher that spawns acclient) so
// ordinary dev injection leaves the window visible by default.
//
// Verified live: EndScene keeps firing at full rate while the window is SW_HIDE'd
// -- AC renders WINDOWED D3D9 (no device-lost on hide/minimize) and the bridge
// already defeats the background-FPS cap (fps_unthrottle) and the idle auto-logout
// (idle_guard, own timer thread). So SW_HIDE is the cleanest hide (no taskbar /
// alt-tab / screen presence) and the mirror stays live. See re/offsets/.
//
// Start is called from the bridge init thread (hides at char-select if requested,
// and opens the AC_HOST_PID handle for the liveness check below).
// Tick is called from the publish path every frame with the in-world flag; it (a)
// re-asserts the hide on the char-select -> in-world rising edge (a fallback: the
// client's own re-show is normally filtered, see OnStyleChanging below), and (b) re-shows the window if the
// host orchestrator (achost.exe) has died, so the client is never left hidden and
// unowned. Stop (DllMain detach) only flips a shutdown flag so a racing Start/Tick
// bails -- it deliberately does NOT re-show the window, because ShowWindow under
// the loader lock re-enters the client's WndProc (deadlock/crash vector).
// Re-showing on a dev eject is done out-of-process by bridge/tools/eject.py.
void AcBridge_StartWindowHide();
void AcBridge_WindowHideTick(int in_world);
void AcBridge_StopWindowHide();

// WM_STYLECHANGING as the hooked Device::WndProc sees it (legacy_input.cpp), before the
// client's own handler. Device::ChangePresentation -- the character list, world entry, and
// the way back -- rewrites the window style WITH WS_VISIBLE, which would show a hidden
// client (#1939), and a hidden launch patches that bit out, which would hide a client the
// bridge re-showed. This makes every such rewrite keep the window's current visibility
// (hidden_client_policy.h AcClientStyle), so only ShowWindow decides it. The in-world edge
// re-hide in the tick stays as the fallback when the WndProc hook is not installed.
void AcBridge_WindowHideOnStyleChanging(HWND hwnd, WPARAM which, LPARAM style);
// WM_ACTIVATEAPP, the same way: ChangePresentation's SetWindowPos activates the hidden
// window on world entry and the way back, taking the keyboard from Mattekar. While the hide
// policy holds, the next tick hands the foreground back to the application it came from
// (the thread in lParam), if the hidden client still has it.
void AcBridge_WindowHideOnActivateApp(HWND hwnd, WPARAM active, LPARAM otherThread);

// Active additionally requires the owned window to be invisible, so a deliberate
// dev re-show disables hidden-only behavior. PolicyOwned remains true across the
// client's one-shot preworld -> in-world re-show until WindowHideTick re-hides it.
// Host death clears both before the window is re-shown.
bool AcBridge_WindowHideActive();
bool AcBridge_WindowHidePolicyOwned();

// ADR 0044 SET_RENDER_POLICY: adopt (hide=true) or drop (hide=false) the hide policy on a LIVE
// client, the runtime form of AC_BRIDGE_HIDE. MUST run on the client's own window thread (the
// DoFrameSleep tick, where the action mailbox dispatches) so ShowWindow never crosses threads.
// requester_pid (0 = none) is watched like AC_HOST_PID when no host is already watched: if
// that process exits while the window is hidden, the tick re-shows it so a hidden client is
// never left unowned. Returns false when the game window cannot be found or the hide did not
// take. A re-show is POSTED (ShowWindowAsync -- a synchronous show from mid-iteration took the
// client down) and reports true once it is queued; the window is visible when the client
// next pumps messages.
bool AcBridge_RequestWindowHide(bool hide, unsigned long requester_pid);
// True while a liveness watch (AC_HOST_PID or a runtime requester) is open.
bool AcBridge_WindowHideWatchArmed();
// GetLastError from the last runtime-requester OpenProcess that failed (0 = none). Reported
// back through the action result so a refused watch names its own cause.
unsigned long AcBridge_WindowHideWatchError();
