// loader_client.h -- materialize the loader-launch client copy beside acclient.exe (#3127).
//
// MattekarHost's loader launch starts a copy of acclient.exe, named acclient_mattekar.exe, that
// imports acbridge_boot.dll (import_inject.h). The copy and the boot DLL must sit in the player's
// AC folder: the copy so its sibling runtime DLLs (MSVCR70.dll, zlib1.dll, ...) resolve by exe-dir
// search as the original's do, and the boot DLL so the loader finds it by name from that same
// folder. The original acclient.exe is never modified, so a plain retail launch is unaffected.
//
// The decision helpers (the copy's path, whether it is stale) are pure so
// bridge/tests/loader_client_test.cpp exercises them; Ensure is the file IO that applies them.
#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "import_inject.h"

namespace loader_client {

// The boot DLL the copy imports: its file name (the import), the export the loader binds, and the
// build-tree/bundle file name the host ships.
inline const char* BootDllImportName() {
    return "acbridge_boot.dll";
}
inline const char* BootExportName() {
    return "AcBridgeBoot";
}

inline std::wstring DirectoryOf(const std::wstring& Path) {
    const size_t Slash = Path.find_last_of(L"\\/");
    return Slash == std::wstring::npos ? std::wstring() : Path.substr(0, Slash);
}

// The copy's full path: acclient_mattekar.exe in the same folder as acclient.exe.
inline std::wstring CopyPath(const std::wstring& AcclientPath) {
    const std::wstring Directory = DirectoryOf(AcclientPath);
    return (Directory.empty() ? std::wstring() : Directory + L"\\") + L"acclient_mattekar.exe";
}

// Where the boot DLL must be copied: beside the copy, so the loader finds it by name.
inline std::wstring BootDllDestination(const std::wstring& AcclientPath) {
    const std::wstring Directory = DirectoryOf(AcclientPath);
    return (Directory.empty() ? std::wstring() : Directory + L"\\") + L"acbridge_boot.dll";
}

// Regenerate the copy when it is missing or older than either input (the source client or the boot
// DLL): a client patch or a new boot DLL must take effect. Times are FILETIME as uint64 ticks.
inline bool NeedsRegeneration(bool bExists, uint64_t CopyWriteTime, uint64_t SourceWriteTime,
                              uint64_t BootDllWriteTime) {
    if (!bExists) {
        return true;
    }
    return CopyWriteTime < SourceWriteTime || CopyWriteTime < BootDllWriteTime;
}

namespace detail {

inline bool ReadFileBytes(const std::wstring& Path, std::vector<unsigned char>& OutBytes) {
    HANDLE File = CreateFileW(Path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (File == INVALID_HANDLE_VALUE) {
        return false;
    }
    LARGE_INTEGER Size{};
    if (!GetFileSizeEx(File, &Size) || Size.QuadPart <= 0 || Size.QuadPart > (256 << 20)) {
        CloseHandle(File);
        return false;
    }
    OutBytes.resize(static_cast<size_t>(Size.QuadPart));
    size_t Done = 0;
    bool bOk = true;
    while (Done < OutBytes.size()) {
        DWORD Read = 0;
        const DWORD Want = static_cast<DWORD>((std::min)(static_cast<uint64_t>(OutBytes.size() - Done),
                                                         static_cast<uint64_t>(1u << 20)));
        if (!ReadFile(File, OutBytes.data() + Done, Want, &Read, nullptr) || Read == 0) {
            bOk = false;
            break;
        }
        Done += Read;
    }
    CloseHandle(File);
    return bOk;
}

// Write bytes to Path atomically: write a sibling .tmp, then replace. A partially written copy must
// never be launchable.
inline bool WriteFileAtomic(const std::wstring& Path, const std::vector<unsigned char>& Bytes) {
    const std::wstring Temp = Path + L".tmp";
    HANDLE File = CreateFileW(Temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (File == INVALID_HANDLE_VALUE) {
        return false;
    }
    size_t Done = 0;
    bool bOk = true;
    while (Done < Bytes.size()) {
        DWORD Wrote = 0;
        const DWORD Want = static_cast<DWORD>((std::min)(static_cast<uint64_t>(Bytes.size() - Done),
                                                         static_cast<uint64_t>(1u << 20)));
        if (!WriteFile(File, Bytes.data() + Done, Want, &Wrote, nullptr) || Wrote == 0) {
            bOk = false;
            break;
        }
        Done += Wrote;
    }
    CloseHandle(File);
    if (!bOk) {
        DeleteFileW(Temp.c_str());
        return false;
    }
    if (!MoveFileExW(Temp.c_str(), Path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(Temp.c_str());
        return false;
    }
    return true;
}

inline bool LastWriteTime(const std::wstring& Path, uint64_t& OutTime) {
    WIN32_FILE_ATTRIBUTE_DATA Data{};
    if (!GetFileAttributesExW(Path.c_str(), GetFileExInfoStandard, &Data)) {
        return false;
    }
    OutTime = (static_cast<uint64_t>(Data.ftLastWriteTime.dwHighDateTime) << 32) |
              Data.ftLastWriteTime.dwLowDateTime;
    return true;
}

}  // namespace detail

struct EnsureResult {
    bool bOk = false;
    std::wstring CopyPath;  // the client exe to launch when ok
    std::string Detail;     // one line, safe to log (never a credential)
};

// Ensure acclient_mattekar.exe and acbridge_boot.dll are present and current in the AC folder.
// `BootDllSource` is the host's own acbridge_boot.dll (shipped beside MattekarHost.exe). Regenerates
// the copy only when stale, so a normal launch does no file writes. `Log` takes a printf-style line.
template <typename LogType>
inline EnsureResult Ensure(const std::wstring& AcclientPath, const std::wstring& BootDllSource,
                           LogType Log) {
    EnsureResult Out;
    Out.CopyPath = CopyPath(AcclientPath);
    const std::wstring BootDest = BootDllDestination(AcclientPath);

    // Keep the boot DLL beside the copy current (copy when missing or older than the source).
    uint64_t SourceBootTime = 0;
    if (!detail::LastWriteTime(BootDllSource, SourceBootTime)) {
        Out.Detail = "the boot DLL to ship was not found next to the host";
        return Out;
    }
    uint64_t DestBootTime = 0;
    const bool bBootExists = detail::LastWriteTime(BootDest, DestBootTime);
    if (!bBootExists || DestBootTime < SourceBootTime) {
        if (!CopyFileW(BootDllSource.c_str(), BootDest.c_str(), FALSE)) {
            Out.Detail = "could not place the boot DLL in the game folder (permission?)";
            return Out;
        }
        Log("[host] placed acbridge_boot.dll in the game folder");
    }

    uint64_t SourceTime = 0;
    if (!detail::LastWriteTime(AcclientPath, SourceTime)) {
        Out.Detail = "the game client was not found";
        return Out;
    }
    uint64_t CopyTime = 0;
    const bool bCopyExists = detail::LastWriteTime(Out.CopyPath, CopyTime);
    detail::LastWriteTime(BootDest, DestBootTime);  // refresh after a possible copy
    if (!NeedsRegeneration(bCopyExists, CopyTime, SourceTime, DestBootTime)) {
        Out.bOk = true;
        Out.Detail = "loader-launch client copy is current";
        return Out;
    }

    std::vector<unsigned char> Image;
    if (!detail::ReadFileBytes(AcclientPath, Image)) {
        Out.Detail = "could not read the game client to copy it";
        return Out;
    }
    const import_inject::Result Patched =
        import_inject::AddImport(Image, BootDllImportName(), BootExportName());
    if (!Patched.bOk) {
        Out.Detail = "could not prepare the loader-launch client: " + Patched.Detail;
        return Out;
    }
    if (!detail::WriteFileAtomic(Out.CopyPath, Image)) {
        Out.Detail = "could not write the loader-launch client copy (permission?)";
        return Out;
    }
    Log("[host] wrote the loader-launch client copy acclient_mattekar.exe");
    Out.bOk = true;
    Out.Detail = "loader-launch client copy regenerated";
    return Out;
}

}  // namespace loader_client
