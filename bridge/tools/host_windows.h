#pragma once
// The host's window and process lookups (moved out of achost.cpp unchanged): the hidden client's
// game window by pid, the UE client's process tree and main window, whether a UE client candidate
// is a 64-bit image, and the diagnostic enter-world click.
#include <windows.h>
#include <tlhelp32.h>
#include <stdio.h>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

#include "host_config.h"

// ---- window lookup -----------------------------------------------------
inline constexpr wchar_t kGameWindowClass[] = L"Turbine Device Class";
struct FindCtx { DWORD pid; HWND hwnd; };

inline BOOL CALLBACK EnumCb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != ctx->pid) return TRUE;
    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) && wcscmp(cls, kGameWindowClass) == 0) {
        ctx->hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

inline HWND FindWindowForPid(DWORD pid) {
    FindCtx ctx{ pid, nullptr };
    EnumWindows(EnumCb, reinterpret_cast<LPARAM>(&ctx));
    return ctx.hwnd;
}

// The process tree rooted at `root` (root + all descendants), from a Toolhelp
// snapshot. The UE client (Modern\Mattekar.exe, the renamed bootstrap) is a
// launcher STUB that spawns the real game as a child
// (AC\Binaries\Win64\AC.exe) -- so closing the UE client
// means acting on the whole tree, not just the stub we launched.
template <typename LoggerType>
inline std::vector<DWORD> ProcessTree(DWORD root, LoggerType Log) {
    std::vector<DWORD> tree{ root };
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        // Degrades to "just the root" -> could strand a game child; log so a
        // future orphan is diagnosable from MattekarHost.log (the no-console record).
        Log("[host] WARNING: process snapshot failed (%lu); UE tree limited to root",
            GetLastError());
        return tree;
    }
    std::vector<std::pair<DWORD, DWORD>> all;  // (pid, ppid)
    PROCESSENTRY32W pe; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do { all.push_back({ pe.th32ProcessID, pe.th32ParentProcessID }); }
        while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    for (bool added = true; added; ) {  // BFS: pull in children of known members
        added = false;
        for (auto& pp : all) {
            bool parentKnown = std::find(tree.begin(), tree.end(), pp.second) != tree.end();
            bool have = std::find(tree.begin(), tree.end(), pp.first) != tree.end();
            if (parentKnown && !have) { tree.push_back(pp.first); added = true; }
        }
    }
    return tree;
}

// First visible, non-owned top-level window owned by ANY pid in `pids`,
// regardless of window class -- the UE game window lives on a descendant of the
// stub we launched, and we do not assume its class.
struct FindSetCtx { const std::vector<DWORD>* pids; HWND hwnd; };
inline BOOL CALLBACK EnumMainSetCb(HWND hwnd, LPARAM lp) {
    auto* ctx = reinterpret_cast<FindSetCtx*>(lp);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (std::find(ctx->pids->begin(), ctx->pids->end(), pid) != ctx->pids->end()
        && IsWindowVisible(hwnd) && GetWindow(hwnd, GW_OWNER) == nullptr) {
        ctx->hwnd = hwnd;
        return FALSE;
    }
    return TRUE;
}

inline HWND FindMainWindowForPids(const std::vector<DWORD>& pids) {
    FindSetCtx ctx{ &pids, nullptr };
    EnumWindows(EnumMainSetCb, reinterpret_cast<LPARAM>(&ctx));
    return ctx.hwnd;
}

// Whether the file at `path` is a 64-bit executable (host_config::IsWin64Image).
inline bool IsWin64File(const std::wstring& path) {
    unsigned char bytes[4096]{};
    size_t read = 0;
    if (FILE* f = _wfopen(path.c_str(), L"rb")) {
        read = fread(bytes, 1, sizeof(bytes), f);
        fclose(f);
    }
    return host_config::IsWin64Image(bytes, read);
}

// ---- enter-world click (window messages; AC menus consume these) --------
inline void PostEnterClick(HWND hwnd, int x, int y) {
    LPARAM lp = (LPARAM)((y << 16) | (x & 0xFFFF));
    PostMessageW(hwnd, WM_MOUSEMOVE, 0, lp);          Sleep(30);
    PostMessageW(hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp); Sleep(30);
    PostMessageW(hwnd, WM_LBUTTONUP, 0, lp);          Sleep(50);
    PostMessageW(hwnd, WM_LBUTTONDBLCLK, MK_LBUTTON, lp); Sleep(30);
    PostMessageW(hwnd, WM_LBUTTONUP, 0, lp);
}
