// window_hide.cpp -- hide the client's own window for the client host (ADR 0006 P1/P2).
// See window_hide.h for the rationale (why SW_HIDE keeps the mirror alive).

#include <windows.h>
#include "window_hide.h"
#include "hidden_client_policy.h"
#include "diag_log.h"

namespace {
    // Set FIRST in Stop (DllMain detach), re-checked in Start's retry loop. The
    // init thread is never joined -- DllMain only CloseHandles it -- so a real
    // FreeLibrary can run detach while Start is still spinning its retry Sleep.
    // Without this guard, a racing Start could SW_HIDE the window *after* teardown
    // and leave it hidden with the un-hider (eject tooling) already past. Mirrors
    // the volatile shutdown flag idle_guard.cpp / fps_unthrottle.cpp use. Single
    // aligned volatile store/load; no heavier sync needed.
    volatile bool g_shuttingDown = false;

    // Cached AC_BRIDGE_HIDE result (read once at Start) and the in-world edge
    // tracker for the re-assert below.
    volatile bool g_hideDesired = false;
    volatile bool g_wasInWorld = false;
    volatile bool g_hideApplied = false;
    HWND volatile g_clientWindow = nullptr;

    // Liveness handshake (ADR 0006 P2): the host orchestrator (achost.exe) passes
    // its PID via AC_HOST_PID. If the host dies while we have the client hidden,
    // nobody is left to gracefully close it and the user faces an invisible,
    // unowned client -- so we watch the host and RE-SHOW the window if it exits.
    // Opened in Start; polled (throttled) from the per-frame tick. Never closed on
    // unload (single handle; OS reclaims) to avoid a use-after-close race with the
    // tick -- the tick guards on g_shuttingDown instead. g_hostPidPresent records
    // that AC_HOST_PID was set, so the tick can RETRY the open if it transiently
    // failed at Start (otherwise a one-off OpenProcess failure would disarm the
    // re-show and could strand a hidden orphan).
    HANDLE g_hostProc = nullptr;
    volatile bool g_hostPidPresent = false;
    // True only while a LIVE achost watch is held (AC_HOST_PID was set AND its handle
    // opened). A runtime SET_RENDER_POLICY requester never displaces that; it does replace
    // an earlier runtime requester, so a stale or mistaken pid can always be corrected.
    // Deliberately keyed on the handle, not on the variable's presence: an AC_HOST_PID whose
    // OpenProcess failed owns nothing, and treating it as an owner would refuse a valid
    // runtime requester and leave a hidden client with no re-show at all.
    volatile bool g_hostWatchFromEnv = false;
    volatile LONG g_watchError = 0;
    // GetTickCount when we last POSTED a re-show (ShowWindowAsync). A hide issued before the
    // window's pump runs that show would otherwise be overtaken by it, leaving the client
    // visible while policy says hidden. The tick re-hides once inside this short window only,
    // so a deliberate dev re-show (winctl --show) at any other time is still left alone.
    volatile LONG g_showPostedAt = 0;
    const DWORD kShowPostedGraceMs = 1000;

    // The thread whose application the hidden client just took the foreground from
    // (AcBridge_WindowHideOnActivateApp); the tick hands it back. 0 = nothing pending.
    volatile LONG g_returnForegroundThread = 0;

    BOOL CALLBACK FindThreadMainWindow(HWND hwnd, LPARAM value) {
        if (IsWindowVisible(hwnd) && !GetWindow(hwnd, GW_OWNER)) {
            *reinterpret_cast<HWND*>(value) = hwnd;
            return FALSE;
        }
        return TRUE;
    }

    // Give the foreground back to `thread`'s visible top-level window, if the hidden client
    // still holds it. The client is the foreground process at this point, so Windows lets
    // it pass the foreground on.
    void ReturnForeground(DWORD thread) {
        HWND client = g_clientWindow;
        if (!client || GetForegroundWindow() != client) {
            return;   // someone else already moved it, or the client never got it
        }
        HWND target = nullptr;
        EnumThreadWindows(thread, FindThreadMainWindow, reinterpret_cast<LPARAM>(&target));
        if (target && SetForegroundWindow(target)) {
            AcBridge_DiagLog("hidden client was activated; foreground handed back");
        }
    }

    // AC's visible D3D game window (same class the login script targets).
    const wchar_t* kGameWindowClass = L"Turbine Device Class";

    struct FindCtx { DWORD pid; HWND hwnd; };

    BOOL CALLBACK EnumCb(HWND hwnd, LPARAM lp) {
        auto* ctx = reinterpret_cast<FindCtx*>(lp);
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != ctx->pid) return TRUE;  // different process, keep enumerating
        wchar_t cls[64];
        if (GetClassNameW(hwnd, cls, 64) && wcscmp(cls, kGameWindowClass) == 0) {
            ctx->hwnd = hwnd;
            return FALSE;  // found ours; stop
        }
        return TRUE;
    }

    // Find THIS process's top-level game window (we are injected into acclient).
    HWND FindClientWindow() {
        FindCtx ctx{ GetCurrentProcessId(), nullptr };
        EnumWindows(EnumCb, reinterpret_cast<LPARAM>(&ctx));
        return ctx.hwnd;
    }

    // AC_BRIDGE_HIDE == "1" -> hide requested. Absent/other -> stay visible.
    bool HideRequested() {
        char buf[8] = {};
        DWORD n = GetEnvironmentVariableA("AC_BRIDGE_HIDE", buf, sizeof(buf));
        return n == 1 && buf[0] == '1';
    }

    void ApplyHide() {
        HWND hwnd = FindClientWindow();
        if (hwnd) {
            g_clientWindow = hwnd;
            ShowWindow(hwnd, SW_HIDE);
            g_hideApplied = !IsWindowVisible(hwnd);
            AcBridge_DiagLog("client window hidden (AC_BRIDGE_HIDE=1)");
        }
    }

    // Re-show is POSTED, never synchronous. Callers run on the client's main thread in the
    // middle of a loop iteration (the FrameSleep tick); a synchronous SW_SHOWNORMAL there
    // re-enters the client's WndProc (WM_SHOWWINDOW / WM_ACTIVATE / WM_SIZE ...) mid-iteration,
    // and a client re-shown that way from SIM_ONLY exited within a second (2026-09-16, no
    // dump). ShowWindowAsync queues the show for the window's own message pump, which is the
    // same safe point the out-of-process eject.py re-show lands at. SW_HIDE stays synchronous:
    // hiding from the tick is the proven ADR 0006 path.
    void ApplyShow() {
        HWND hwnd = FindClientWindow();
        if (hwnd) {
            g_clientWindow = hwnd;
            ShowWindowAsync(hwnd, SW_SHOWNORMAL);
            g_hideApplied = false;
            InterlockedExchange(&g_showPostedAt, (LONG)GetTickCount());
            AcBridge_DiagLog("client window re-show posted");
        }
    }

    // AC_HOST_PID -> a handle we can wait on to detect the host's death. Returns
    // (present, handle): present == was AC_HOST_PID set at all (vs handle == the
    // OpenProcess result, which may be null on a transient failure).
    HANDLE OpenHostProcess(bool* present) {
        char buf[16] = {};
        DWORD n = GetEnvironmentVariableA("AC_HOST_PID", buf, sizeof(buf));
        if (present) *present = (n > 0 && n < sizeof(buf));
        if (n == 0 || n >= sizeof(buf)) return nullptr;
        DWORD pid = (DWORD)strtoul(buf, nullptr, 10);
        if (pid == 0) return nullptr;
        return OpenProcess(SYNCHRONIZE, FALSE, pid);
    }
}

void AcBridge_StartWindowHide() {
    g_hideDesired = HideRequested();
    g_hideApplied = false;
    g_clientWindow = nullptr;
    if (!g_hideDesired) return;
    bool present = false;
    g_hostProc = OpenHostProcess(&present);  // may be null (dev inject, or transient)
    g_hostPidPresent = present;
    g_hostWatchFromEnv = g_hostProc != nullptr;  // ownership follows the handle, not the variable
    // The window exists by injection time; retry briefly (~2s) only to be robust
    // against a race with very early client startup. Bail immediately if a real
    // FreeLibrary began unloading us mid-loop (see g_shuttingDown).
    HWND hwnd = nullptr;
    for (int i = 0; i < 40 && !hwnd; ++i) {
        if (g_shuttingDown) return;
        hwnd = FindClientWindow();
        if (!hwnd) Sleep(50);
    }
    if (!hwnd) {
        AcBridge_DiagLog("window-hide: game window not found");
        return;
    }
    if (g_shuttingDown) return;  // do not hide once teardown has started
    g_clientWindow = hwnd;
    ShowWindow(hwnd, SW_HIDE);
    g_hideApplied = !IsWindowVisible(hwnd);
    AcBridge_DiagLog("client window hidden (AC_BRIDGE_HIDE=1)");
}

void AcBridge_WindowHideTick(int in_world) {
    // Called from the publish path (object_walk) every frame, on the client's own
    // window thread -- so ShowWindow here is a same-thread, deadlock-free call.
    if (g_shuttingDown || !g_hideDesired) return;

    // (a) Re-assert the hide on the char-select -> in-world rising edge. The client
    // re-shows its OWN window on world entry (Device::ChangePresentation); normally
    // AcBridge_WindowHideOnStyleChanging keeps that show from happening at all, and this
    // is the fallback for a client whose Device::WndProc hook is not installed.
    // Edge-triggered, so a dev `winctl --show` used while already in-world is NOT undone.
    bool now = in_world != 0;
    bool was = g_wasInWorld;
    g_wasInWorld = now;
    if (now && !was) ApplyHide();

    // (a2) A re-show we posted has landed, but policy asked for hidden again before the
    // window's pump ran it (a visible -> hidden flip inside one queued show). Re-hide ONCE,
    // and only within the grace window after that post, so a deliberate dev re-show
    // (winctl --show) at any other time is still left alone exactly as before.
    const LONG showPostedAt = InterlockedCompareExchange(&g_showPostedAt, 0, 0);
    if (showPostedAt != 0 && (GetTickCount() - (DWORD)showPostedAt) < kShowPostedGraceMs) {
        HWND hwnd = g_clientWindow;
        if (hwnd && IsWindow(hwnd) && IsWindowVisible(hwnd)) {
            InterlockedExchange(&g_showPostedAt, 0);
            ApplyHide();
        }
    }

    // (a3) The hidden client took the foreground (ChangePresentation activates it): hand it
    // back to the application it came from.
    const LONG returnThread = InterlockedExchange(&g_returnForegroundThread, 0);
    if (returnThread != 0) {
        ReturnForeground((DWORD)returnThread);
    }

    // (b) Liveness: if the host orchestrator died while we hold the client hidden,
    // re-show the window so it is never left invisible-and-unowned (the user would
    // otherwise Task-Manager-kill it -> account lock). Throttled -- a WaitForSingle
    // Object(0) syscall every frame is wasteful; ~ twice a second is plenty.
    static unsigned tick = 0;
    if (g_hostPidPresent && (++tick & 31u) == 0u) {
        if (!g_hostProc) {
            // Retry a transient AC_HOST_PID open failure. Only a handle we actually got makes
            // achost the owner again -- until then a runtime requester is free to take the
            // watch, which is better than a hidden client nobody would re-show.
            g_hostProc = OpenHostProcess(nullptr);
            if (g_hostProc) g_hostWatchFromEnv = true;
        }
        if (g_hostProc && WaitForSingleObject(g_hostProc, 0) == WAIT_OBJECT_0) {
            g_hideDesired = false;   // stop hiding; host is gone
            // Drop the dead watch (same thread as every other reader of it) so a later
            // SET_RENDER_POLICY can install a new requester instead of re-showing at once.
            CloseHandle(g_hostProc);
            g_hostProc = nullptr;
            g_hostPidPresent = false;
            g_hostWatchFromEnv = false;
            ApplyShow();
        }
    }
}

void AcBridge_StopWindowHide() {
    // DllMain detach runs under the loader lock. We deliberately do NOT re-show the
    // window here: ShowWindow synchronously re-enters the client's WndProc (WM_
    // SHOWWINDOW/ACTIVATE/...) on this thread, i.e. arbitrary client + USER32 work
    // under the loader lock -- the classic DllMain deadlock/crash vector, and
    // exactly what the sibling Stop functions avoid. Re-showing is instead done
    // out-of-process by the eject tooling (bridge/tools/eject.py), which has no
    // loader lock. All we do here is flip the shutdown flag so a racing Start bails.
    g_shuttingDown = true;
}

bool AcBridge_RequestWindowHide(bool hide, unsigned long requester_pid) {
    if (g_shuttingDown) return false;
    if (!hide) {
        g_hideDesired = false;   // the tick stops re-asserting; policy reads "not hidden" next tick
        ApplyShow();             // posted; the window is visible once the client pumps it
        HWND hwnd = g_clientWindow;
        return hwnd && IsWindow(hwnd);
    }
    // Watch the requester the way a hosted launch watches achost. An achost watch (from the
    // environment) is never displaced -- its liveness is the stronger ownership claim -- but
    // an earlier runtime requester is replaced, so the latest hide request owns the re-show.
    if (!g_hostWatchFromEnv) {
        if (g_hostProc) { CloseHandle(g_hostProc); g_hostProc = nullptr; }
        if (requester_pid) {
            SetLastError(0);
            g_hostProc = OpenProcess(SYNCHRONIZE, FALSE, requester_pid);
            InterlockedExchange(&g_watchError, g_hostProc ? 0 : (LONG)GetLastError());
        } else {
            InterlockedExchange(&g_watchError, 0);
        }
        g_hostPidPresent = g_hostProc != nullptr;
    }
    g_hideDesired = true;
    ApplyHide();
    return g_hideApplied;
}

bool AcBridge_WindowHideWatchArmed() {
    return g_hostProc != nullptr;
}

unsigned long AcBridge_WindowHideWatchError() {
    return (unsigned long)InterlockedCompareExchange(&g_watchError, 0, 0);
}

void AcBridge_WindowHideOnStyleChanging(HWND hwnd, WPARAM which, LPARAM style) {
    // Runs on the window thread, inside SetWindowLong: a visibility test and one field
    // write. Device::WndProc serves only the game window, so hwnd is always that window.
    if (g_shuttingDown || !style || (int)which != GWL_STYLE) {
        return;
    }
    STYLESTRUCT* change = reinterpret_cast<STYLESTRUCT*>(style);
    const bool bVisible = IsWindowVisible(hwnd) != FALSE;
    const DWORD kept = AcClientStyle(bVisible, change->styleNew);
    if (kept != change->styleNew) {
        change->styleNew = kept;
        AcBridge_DiagLog(bVisible
            ? "client style rewrite kept the window visible (WS_VISIBLE restored)"
            : "client style rewrite kept the window hidden (WS_VISIBLE stripped)");
    }
}

void AcBridge_WindowHideOnActivateApp(HWND hwnd, WPARAM active, LPARAM otherThread) {
    // Only records the thread: the WndProc is mid-activation here, so the foreground is
    // handed back from the next tick (same thread), not from inside this message.
    if (g_shuttingDown) {
        return;
    }
    if (AcShouldReturnForeground(g_hideDesired, IsWindowVisible(hwnd) != FALSE, active != 0,
                                 (uint32_t)otherThread, (uint32_t)GetCurrentThreadId())) {
        InterlockedExchange(&g_returnForegroundThread, (LONG)otherThread);
    }
}

bool AcBridge_WindowHideActive() {
    HWND hwnd = g_clientWindow;
    return g_hideDesired && g_hideApplied && hwnd && IsWindow(hwnd) &&
        !IsWindowVisible(hwnd);
}

bool AcBridge_WindowHidePolicyOwned() {
    HWND hwnd = g_clientWindow;
    return g_hideDesired && g_hideApplied && hwnd && IsWindow(hwnd);
}
