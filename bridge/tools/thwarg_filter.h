#pragma once
// ThwargLauncher advanced-mode coexistence (ADR 0006 P3), opt-in.
//
// In ThwargLauncher's DEFAULT simple-launch mode, a launched Mattekar is left
// entirely alone (fire-and-forget) -- nothing here is needed. But in ADVANCED mode
// with ThwargFilter registered, ThwargLauncher expects the game process to write
// two files (a launch-response and a periodic heartbeat); if they never appear it
// kills the launched exe on a ~120s login-confirm timeout and, with AutoRelaunch
// on, spawns duplicates. Since our hosted acclient never loads ThwargFilter, the host
// emits ThwargFilter-compatible files itself so it coexists cleanly there: survives
// the timeout, registers as a live session (blocking duplicate relaunch), and shows
// the character as online in ThwargLauncher's UI.
//
// File formats/paths are ThwargFilter's (github.com/Thwargle/ThwargLauncher):
//   %AppData%\ThwargLauncher\LaunchFiles\launchResponse_ThwargFilter_<server>_<account>.txt
//   %AppData%\ThwargLauncher\Running\game_<pid>.txt   (rewritten every few seconds)
// We report the pid ThwargLauncher started: the Mattekar.exe front door's
// (MATTEKAR_FRONT_DOOR_PID), else the host's own. If it dies the heartbeat goes stale
// and Thwarg reaps that (dead) pid harmlessly, while the bridge's AC_HOST_PID liveness
// re-shows the client. The <server> name must match the ThwargLauncher server profile,
// so it is taken from MattekarHost.cfg (thwarg_server); account/character come from the login
// args. Enabled only when thwarg_server + account are known.
//
// All strings are treated as UTF-8 on disk.

#include <string>

// Set up paths + identity; returns false (disabled) if server/account missing or
// %AppData% cannot be resolved. Safe no-op when disabled.
bool ThwargFilter_Init(const std::wstring& server, const std::wstring& account,
                       const std::wstring& character);

// Write the one-time launch-response (satisfies the advanced-mode login-confirm
// wait so the launched exe is not killed at the timeout).
void ThwargFilter_WriteLaunchResponse();

// (Re)write the heartbeat with the current online state. Call every few seconds.
void ThwargFilter_WriteHeartbeat(bool online);

// Remove the heartbeat file on graceful exit so Thwarg sees the session end at once.
void ThwargFilter_Cleanup();
