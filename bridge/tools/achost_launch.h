#pragma once

#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <string>
#include <vector>
#include "ac_bridge_protocol.h"

// A section pinned by another reader (or another client) is not our bridge.
inline bool IsHostBridgeReady(const AcBridgeControl& Control, DWORD ClientPid) {
    return Control.magic == AC_BRIDGE_MAGIC &&
        Control.version == AC_BRIDGE_PROTOCOL_VERSION &&
        Control.writer_pid == ClientPid && ClientPid != 0 &&
        (Control.status & 0x0e) == 0x0a; // hook installed, ticking, no hook failure
}

// Runs acinject.exe and relays its output; STILL_ACTIVE when it has not exited after TimeoutMs.
// The bridge injection's 20 s suits a LoadLibrary; Decal's run also waits for DecalStartup, which
// acinject itself allows 15 s + 30 s.
template <typename Logger>
inline DWORD RunHostInjector(const std::wstring& Command, Logger Log, DWORD TimeoutMs = 20000) {
    SECURITY_ATTRIBUTES Security{sizeof(Security), nullptr, TRUE};
    HANDLE Read = nullptr;
    HANDLE Write = nullptr;
    if (!CreatePipe(&Read, &Write, &Security, 0)) {
        Log("[host] injector output pipe failed: %lu", GetLastError());
        return 1;
    }
    if (!SetHandleInformation(Read, HANDLE_FLAG_INHERIT, 0)) {
        Log("[host] injector pipe inheritance failed: %lu", GetLastError());
        CloseHandle(Read);
        CloseHandle(Write);
        return 1;
    }
    HANDLE Input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &Security, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW Startup{};
    Startup.cb = sizeof(Startup);
    Startup.dwFlags = STARTF_USESTDHANDLES;
    Startup.hStdInput = Input;
    Startup.hStdOutput = Write;
    Startup.hStdError = Write;
    PROCESS_INFORMATION Process{};
    std::vector<wchar_t> Mutable(Command.begin(), Command.end());
    Mutable.push_back(0);
    const BOOL Started = CreateProcessW(nullptr, Mutable.data(), nullptr, nullptr, TRUE,
                                       CREATE_NO_WINDOW, nullptr, nullptr, &Startup, &Process);
    const DWORD StartError = GetLastError();
    CloseHandle(Write);
    if (Input != INVALID_HANDLE_VALUE) {
        CloseHandle(Input);
    }
    if (!Started) {
        Log("[host] CreateProcess(injector) failed: %lu", StartError);
        CloseHandle(Read);
        return 1;
    }
    CloseHandle(Process.hThread);
    const ULONGLONG Deadline = GetTickCount64() + TimeoutMs;
    std::string Pending;
    DWORD ExitCode = STILL_ACTIVE;
    bool bExited = false;
    for (;;) {
        // Drain while waiting so a full stdout/stderr pipe cannot stall injection.
        DWORD Available = 0;
        while (GetTickCount64() < Deadline &&
               PeekNamedPipe(Read, nullptr, 0, nullptr, &Available, nullptr) && Available) {
            char Buffer[512];
            DWORD Received = 0;
            if (!ReadFile(Read, Buffer, (std::min)(Available, DWORD(sizeof(Buffer))), &Received,
                          nullptr) || !Received) {
                break;
            }
            for (DWORD Index = 0; Index < Received; ++Index) {
                if (Buffer[Index] == '\n' || Pending.size() == 800) {
                    Log("[acinject] %s", Pending.c_str());
                    Pending.clear();
                }
                if (Buffer[Index] != '\r' && Buffer[Index] != '\n') {
                    Pending += Buffer[Index];
                }
            }
        }
        if (bExited || GetTickCount64() >= Deadline) {
            break;
        }
        const DWORD Wait = WaitForSingleObject(Process.hProcess, 20);
        if (Wait == WAIT_OBJECT_0) {
            bExited = true;
            if (!GetExitCodeProcess(Process.hProcess, &ExitCode)) {
                ExitCode = 1;
            }
            // One more drain after exit captures the CRT's final flush.
        } else if (Wait == WAIT_FAILED) {
            Log("[host] injector wait failed: %lu", GetLastError());
            break;
        }
    }
    if (!Pending.empty()) {
        Log("[acinject] %s", Pending.c_str());
    }
    if (!bExited) {
        Log("[host] injector still running after bounded wait; checking bridge readiness");
    }
    CloseHandle(Read);
    CloseHandle(Process.hProcess);
    return ExitCode;
}

struct HostErrorButtons {
    HWND Ok = nullptr;
    unsigned Count = 0;
};

inline BOOL CALLBACK FindHostErrorButton(HWND Window, LPARAM Parameter) {
    HostErrorButtons& Buttons = *reinterpret_cast<HostErrorButtons*>(Parameter);
    wchar_t Class[32]{};
    GetClassNameW(Window, Class, 32);
    if (_wcsicmp(Class, L"Button") == 0) {
        ++Buttons.Count;
        wchar_t Text[32]{};
        GetWindowTextW(Window, Text, 32);
        // MB_OK's sole button can have IDCANCEL (2), not IDOK (1). Match
        // the action, then send its actual id; never treat Cancel as OK.
        if (_wcsicmp(Text, L"OK") == 0 || _wcsicmp(Text, L"&OK") == 0) {
            Buttons.Ok = Window;
        }
    }
    return TRUE;
}

// Only acknowledge a client's one-button error dialog, never a confirmation.
inline BOOL CALLBACK AcknowledgeHostClientError(HWND Window, LPARAM Parameter) {
    DWORD Pid = 0;
    GetWindowThreadProcessId(Window, &Pid);
    if (Pid != static_cast<DWORD>(Parameter)) {
        return TRUE;
    }
    wchar_t Class[32]{};
    GetClassNameW(Window, Class, 32);
    if (wcscmp(Class, L"#32770") != 0) {
        return TRUE;
    }
    HostErrorButtons Buttons;
    EnumChildWindows(Window, FindHostErrorButton, reinterpret_cast<LPARAM>(&Buttons));
    if (Buttons.Count == 1 && Buttons.Ok) {
        // Deliver the actual button notification, bounded even if its thread is stuck.
        DWORD_PTR Result = 0;
        SendMessageTimeoutW(Window, WM_COMMAND,
                            MAKEWPARAM(GetDlgCtrlID(Buttons.Ok), BN_CLICKED),
                            reinterpret_cast<LPARAM>(Buttons.Ok), SMTO_ABORTIFHUNG | SMTO_BLOCK,
                            100, &Result);
    }
    return TRUE;
}

// The launch-failure text for a client that exited before its game window appeared (#1899):
// a wrong acclient= target, a client that crashes at start or one stopped by anti-virus. A
// crash's exit code is an NTSTATUS such as 0xC0000135, which reads (and searches) as hex.
inline std::wstring ClientExitedEarlyReason(const std::wstring& ClientPath, DWORD ExitCode,
                                            const std::wstring& ClientSetting) {
    wchar_t Code[16]{};
    swprintf(Code, 16, ExitCode > 0xFFFF ? L"0x%08lX" : L"%lu", ExitCode);
    return L"The legacy client " + ClientPath + L" exited before its window appeared (exit code " +
        Code + L").\n\nIt may have crashed at start (a missing runtime DLL, or game files in use "
        L"by another program) or been stopped by anti-virus software. If that file is not the "
        L"Asheron's Call client, set " + ClientSetting + L" to the full path of acclient.exe.";
}

inline bool WaitForHostClientExit(HANDLE Client, DWORD Pid, DWORD TimeoutMs) {
    const ULONGLONG Deadline = GetTickCount64() + TimeoutMs;
    do {
        if (WaitForSingleObject(Client, 0) == WAIT_OBJECT_0) {
            return true;
        }
        EnumWindows(AcknowledgeHostClientError, static_cast<LPARAM>(Pid));
        if (WaitForSingleObject(Client, 50) == WAIT_OBJECT_0) {
            return true;
        }
    } while (GetTickCount64() < Deadline);
    return false;
}
