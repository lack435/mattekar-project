// host_log.h -- keep the previous launch's MattekarHost.log (#1938).
//
// The host opens its log for writing on every start, so a player who retries after a
// failed launch used to overwrite the only record of that failure. Before opening it,
// the host moves the last run's log aside to MattekarHost.previous.log (one generation:
// the failure a player is asking about is almost always the launch before the retry).
#pragma once

#include <windows.h>
#include <string>

namespace host_log {

inline constexpr wchar_t kPreviousLogName[] = L"MattekarHost.previous.log";

enum class Rotation {
    Rotated,        // the last run's log is now at PreviousPath
    NothingToKeep,  // there was no log yet (a first launch)
    Failed          // the move failed (e.g. another host still has the log open); the
                    // previous copy, if any, is unchanged and the new run overwrites LogPath
};

// Move LogPath to PreviousPath, replacing an older previous log. OutError receives
// GetLastError() when the result is Failed, else 0.
inline Rotation RotateLog(const std::wstring& LogPath, const std::wstring& PreviousPath,
                          DWORD& OutError) {
    OutError = 0;
    if (MoveFileExW(LogPath.c_str(), PreviousPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return Rotation::Rotated;
    }
    const DWORD Error = GetLastError();
    if (Error == ERROR_FILE_NOT_FOUND) {
        return Rotation::NothingToKeep;
    }
    OutError = Error;
    return Rotation::Failed;
}

// The log file of the game holding bridge instance `Instance` (#4238): `FileName` itself for
// instance 0, so one game logs where it always did; otherwise ".i<n>" after its first stem, so
// a second game on the machine never truncates the first one's log (MattekarHost.log ->
// MattekarHost.i1.log, MattekarHost.previous.log -> MattekarHost.i1.previous.log).
inline std::wstring InstanceLogName(const std::wstring& FileName, unsigned Instance) {
    if (Instance == 0u) {
        return FileName;
    }
    const size_t Dot = FileName.find(L'.');
    const std::wstring Suffix = L".i" + std::to_wstring(Instance);
    return Dot == std::wstring::npos ? FileName + Suffix : FileName.substr(0, Dot) + Suffix +
        FileName.substr(Dot);
}

} // namespace host_log
