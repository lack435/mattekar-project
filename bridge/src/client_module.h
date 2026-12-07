// client_module.h -- the retail client's own module, under either of its file names.
//
// The bridge reads and hooks acclient at its fixed base (no ASLR; re/offsets), and resolves that
// base from the module list. A plain launch runs acclient.exe; MattekarHost's loader launch
// (#3127) runs a copy of it beside the original, named AC_LOADER_CLIENT_FILE_NAME, that imports
// the boot DLL. Every lookup accepts both names, and is null in any other process.
#pragma once

#include <windows.h>
#include <wchar.h>  // _wcsicmp

// The loader launch's copy of acclient.exe, in the player's game folder beside the original.
#define AC_LOADER_CLIENT_FILE_NAME_A "acclient_mattekar.exe"
#define AC_LOADER_CLIENT_FILE_NAME L"acclient_mattekar.exe"

inline HMODULE AcClientModule() {
    if (HMODULE Module = GetModuleHandleA("acclient.exe")) {
        return Module;
    }
    return GetModuleHandleA(AC_LOADER_CLIENT_FILE_NAME_A);
}

// True for either of the client's file names (a bare name, compared case-insensitively).
inline bool AcIsClientFileName(const wchar_t* FileName) {
    return FileName && (_wcsicmp(FileName, L"acclient.exe") == 0 ||
                        _wcsicmp(FileName, AC_LOADER_CLIENT_FILE_NAME) == 0);
}
