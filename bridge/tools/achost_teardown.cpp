// achost_teardown.cpp -- MattekarHost's ownership of its child processes: the acclient child
// state machine (its states are in achost_internal.h), the graceful teardown of the client and
// the UE app, a launch failure, the console handler, and lobby mode's re-arm. The launch
// sequence is in achost.cpp.

#include <windows.h>
#include <string>
#include <vector>
#include "achost_internal.h"
#include "achost_launch.h"
#include "host_windows.h"
#include "thwarg_filter.h"

namespace AcHostPrivate {

    // ---- child processes + graceful teardown -------------------------------
    HANDLE g_child = nullptr;   // the acclient process (hidden)
    DWORD  g_childPid = 0;
    HANDLE g_ue = nullptr;      // the UE client (Mattekar.exe) the player sees
    DWORD  g_uePid = 0;
    std::wstring g_ueDir;       // the UE bundle dir; only processes UNDER it get force-terminated
    static volatile LONG g_tearingDown = 0;  // one-shot guard: only one path tears down
    HANDLE g_teardownDone = nullptr;  // signalled when the winning teardown has finished
    // Set by CtrlHandler before it does anything else, and never cleared: the console handler is
    // the only teardown that does not run on the main thread, so while this is clear every
    // teardown so far was the main thread's own (ResetChildForNextLogin relies on that).
    volatile LONG g_shutdownRequested = 0;
    volatile LONG g_childState = CHILD_NONE;

    // CHILD_RESUMING exists because "we are about to resume" and "it is still frozen"
    // must not be the same state. ResumeThread returns as soon as the thread is
    // runnable, and wmain can then be descheduled for an unbounded time before it
    // records RUNNING -- during which the client runs freely and can reach a server
    // session. Terminating one of those is exactly the never-task-kill rule's case (a
    // live session locks the account server-side), so a teardown NEVER terminates on
    // CHILD_RESUMING: it waits for the state to settle and otherwise closes gracefully.
    // Only CHILD_FROZEN, which is left behind only by a resume that has not started or
    // has failed, permits a terminate.

    // THREE ACCEPTED RESIDUALS, all the same shape: the OS kills this host at a hard
    // deadline (a console-close handler gets ~5s) while a thread is descheduled inside a
    // few-instruction window, and the child it was mid-way through handling is left
    // suspended. Concretely:
    //   1. CreateProcessW outruns the teardown's ~1s spin, so the seal handoff never
    //      reaches wmain.
    //   2. wmain is descheduled between publishing CHILD_RESUMING and actually calling
    //      ResumeThread, so a teardown correctly refuses to terminate what may be live,
    //      and the child turns out to have been frozen after all.
    //   3. A teardown is descheduled between winning a frozen child's ownership CAS and
    //      the TerminateProcess on the next line, and the deadline expires in between.
    //
    // None is closable in user space, and they do not stack up to anything worse: each
    // needs a deschedule inside a window of a few instructions AND the host to be killed
    // during it. The only complete fix is a job object with kill-on-job-close, and a
    // process cannot leave a job afterwards -- the client would then die with the host,
    // which is exactly the property ADR 0006 does NOT want (the client deliberately
    // outlives us, and the bridge re-shows its window off the AC_HOST_PID liveness
    // handshake). All three leave a stale suspended process that the next launch or a
    // relaunch clears: no session established, no account locked, no durable state
    // touched. Under AGENTS.md's proportionality rule that is a documented gap, not a
    // blocker -- it costs a relaunch.

    // Case-insensitive "is `path` inside directory `dir`" (dir has no trailing
    // separator). Used to gate UE-tree termination to the UE bundle only.
    static bool PathUnderDir(const std::wstring& path, const std::wstring& dir) {
        if (dir.empty() || path.size() <= dir.size()) return false;
        if (_wcsnicmp(path.c_str(), dir.c_str(), dir.size()) != 0) return false;
        return path[dir.size()] == L'\\';
    }

    // Close the UE client (our own app -- OK to force, unlike acclient). A configured
    // staged bootstrap resolves to the inner runtime before launch, but other bundle
    // layouts may still spawn children. Act on the whole process tree: WM_CLOSE the
    // game window first, then force-terminate only surviving processes under the
    // verified UE bundle directory. Safe to call when there is no UE.
    void CloseUe(DWORD waitMs) {
        if (!g_ue) return;
        if (WaitForSingleObject(g_ue, 0) == WAIT_OBJECT_0) return;  // already gone
        std::vector<DWORD> tree = ProcessTree(g_uePid, Log);
        HWND hwnd = FindMainWindowForPids(tree);
        if (hwnd) {
            Log("[host] WM_CLOSE -> UE window (tree root pid %lu)", g_uePid);
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            WaitForSingleObject(g_ue, waitMs);  // let UE shut its tree down cleanly
        }
        // Force-terminate any still-alive tree member (UE is ours; no account-lock
        // risk). Terminating only the windowless stub would strand the game child.
        // GATE on the image path being inside the UE bundle dir: this structurally
        // excludes acclient (never task-kill it) and any process that a PID-reuse
        // race could have mis-attached to the ppid tree during the WM_CLOSE grace.
        for (DWORD pid : tree) {
            HANDLE h = OpenProcess(
                PROCESS_TERMINATE | SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!h) continue;
            if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0) {
                wchar_t path[MAX_PATH]; DWORD n = MAX_PATH;
                if (QueryFullProcessImageNameW(h, 0, path, &n) && PathUnderDir(path, g_ueDir))
                    TerminateProcess(h, 0);
            }
            CloseHandle(h);
        }
    }

    // Gracefully close the acclient (WM_CLOSE) and wait (bounded). NEVER
    // TerminateProcess it. Works on a hidden window (found by pid, not by
    // MainWindowHandle). Idempotent: only the first caller does the teardown.
    // bCloseHiddenFirst: try WM_CLOSE on the hidden window before showing it -- the normal
    // quit, where the player must not see the legacy window. Failure and console-close
    // paths show it first (the player may need to see the client; the console handler
    // has no budget for a second attempt).
    void GracefulCloseClient(DWORD waitMs, bool bCloseHiddenFirst) {
        if (InterlockedExchange(&g_tearingDown, 1) != 0) {
            // Someone else won. WAIT for them to FINISH rather than returning into a
            // caller whose next move may be ExitProcess -- that would kill this host
            // mid-teardown and leave the child behind, which is exactly the orphan this
            // function exists to prevent. Without the event (CreateEvent failed) sleep
            // instead, so the winner still gets a slice of the same budget.
            // Bounded to the CONSOLE HANDLER's budget, not ours: if the winner IS that
            // handler, the OS kills it at ~5s, so a loser waiting our full 10s would
            // still be blocked here when the process dies -- taking the fallback below
            // with it. 1500ms leaves the winner room to finish and us room to act.
            const DWORD loserWaitMs = waitMs < 1500 ? waitMs : 1500;
            if (g_teardownDone) WaitForSingleObject(g_teardownDone, loserWaitMs);
            else Sleep(loserWaitMs);
            // Our budget ran out and the caller's next move may be ExitProcess, so a
            // frozen child must not be left to outlive this host. Try to claim it
            // ourselves: the winner claims g_tearingDown BEFORE it claims the child, so
            // it may still be sitting at CHILD_FROZEN. Either outcome below means frozen
            // -- we won the claim, or the winner holds it but has not reached its own
            // TerminateProcess -- and terminating twice is harmless. Reaching either
            // state at all is what makes g_child safe to read.
            const LONG owned = InterlockedCompareExchange(&g_childState,
                                                          CHILD_OWNED_FROZEN, CHILD_FROZEN);
            if ((owned == CHILD_FROZEN || owned == CHILD_OWNED_FROZEN) && g_child) {
                Log("[host] teardown timed out over a frozen child; terminating pid %lu "
                    "before exiting", g_childPid);
                TerminateProcess(g_child, 1);
                // Reap it, bounded: returning from here leads to ExitProcess, and the
                // no-orphan guarantee is about the child being GONE, not just signalled.
                WaitForSingleObject(g_child, loserWaitMs);
            }
            return;
        }
        // CLAIM the child, moving it to a CHILD_OWNED_* state so nothing else can act on
        // it. Only a successful claim makes g_child / g_childPid safe to read (wmain
        // writes them before it publishes CHILD_FROZEN, and never again).
        //
        // The one state we cannot act on is CHILD_LAUNCHING: CreateProcess has not
        // returned, so no handle exists yet and there is physically nothing to end. Spin
        // for it, BOUNDED -- this also runs on the console-close handler, which the OS
        // kills after ~5s, and being killed mid-spin would orphan the very child we came
        // for. Past the bound we SEAL instead, which hands the cleanup to wmain: its
        // publish is itself a CAS, so it sees the seal and ends its own child.
        LONG claimed = CHILD_NONE;
        for (int spins = 0;; ) {
            const LONG now = LoadState(&g_childState);
            // Neither of these has a settled answer yet: LAUNCHING has no handle to act
            // on at all, and RESUMING may already be a live client. Spin for it.
            if ((now == CHILD_LAUNCHING || now == CHILD_RESUMING) && spins++ < 100) {
                Sleep(10);                                    // up to ~1s in total
                continue;
            }
            if (now == CHILD_LAUNCHING) {
                // Out of patience with a CreateProcess that has not returned: SEAL it.
                // wmain's publish is a CAS, so it loses and ends its own child.
                InterlockedCompareExchange(&g_childState, CHILD_SEALED, CHILD_LAUNCHING);
                continue;
            }
            if (now == CHILD_OWNED_FROZEN || now == CHILD_OWNED_LIVE || now == CHILD_SEALED)
                break;                                        // nothing left for us
            // A RESUMING that never settled is claimed as LIVE, so it falls through to
            // the graceful branch below and never the terminate: assume it is live,
            // because it may be. Only CHILD_FROZEN claims to OWNED_FROZEN, and that one
            // CAS is both the claim and the handoff a timed-out loser reads above.
            const LONG want = (now == CHILD_NONE)   ? CHILD_SEALED
                            : (now == CHILD_FROZEN) ? CHILD_OWNED_FROZEN
                                                    : CHILD_OWNED_LIVE;
            if (InterlockedCompareExchange(&g_childState, want, now) == now) {
                claimed = now;
                break;
            }
        }

        if (claimed == CHILD_FROZEN) {
            // A Ctrl/close event landed in the suspended window (or the resume itself
            // failed). This client never ran an instruction, so it holds no session and
            // there is no account to lock; ending it is the only way not to orphan it
            // frozen -- the bridge is not in yet, so its AC_HOST_PID liveness re-show
            // cannot recover it either. Terminate FIRST, log and reap after: a losing
            // teardown on the console handler is on the OS's ~5s clock and may exit the
            // host, and the kill is what must already have happened when it does. The
            // claim above already published CHILD_OWNED_FROZEN, so even a deschedule
            // right here leaves a timed-out loser able to finish the kill for us.
            TerminateProcess(g_child, 1);
            Log("[host] client pid %lu was never resumed -- terminated the frozen child",
                g_childPid);
            WaitForSingleObject(g_child, waitMs);
        } else if (claimed == CHILD_RUNNING || claimed == CHILD_RESUMING) {
            HANDLE child = g_child;
            DWORD childPid = g_childPid;
            HWND hwnd = childPid ? FindWindowForPid(childPid) : nullptr;
            DWORD remainingMs = waitMs;
            if (hwnd && bCloseHiddenFirst && child) {
                // The player already left Mattekar, so the legacy window must not pop up
                // while the client logs out (#1939). A hidden in-world client closes on
                // WM_CLOSE (verified live 2026-09-28: exited cleanly in 2.5 s); showing
                // it stays the fallback below for a client that does not.
                const DWORD hiddenMs = waitMs / 2;
                Log("[host] WM_CLOSE -> client pid %lu (hidden)", childPid);
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
                if (WaitForHostClientExit(child, childPid, hiddenMs)) {
                    hwnd = nullptr;
                    remainingMs = 0;
                } else {
                    Log("[host] client pid %lu did not close while hidden; showing it",
                        childPid);
                    remainingMs = waitMs - hiddenMs;
                    hwnd = FindWindowForPid(childPid);
                }
            }
            if (hwnd) {
                // Show the window, then close: the player can see (and answer) whatever
                // the client puts up, and a client that ignored a hidden WM_CLOSE gets
                // the path that has always closed it.
                ShowWindowAsync(hwnd, SW_SHOWNORMAL);
                Log("[host] WM_CLOSE -> client pid %lu", childPid);
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            if (child && remainingMs != 0 &&
                !WaitForHostClientExit(child, childPid, remainingMs)) {
                Log("[host] client pid %lu has not exited after graceful close", childPid);
            }
        }
        if (g_teardownDone) SetEvent(g_teardownDone);
    }

    int FailLaunch(const wchar_t* Reason) {
        Log("[host] launch failed: %s", Utf8(Reason).c_str());
        GracefulCloseClient();
        ThwargFilter_Cleanup();
        const bool ClientStillRunning = g_child &&
            WaitForSingleObject(g_child, 0) != WAIT_OBJECT_0;
        // The log sits beside this host, in the version's game folder (ADR 0047) -- not beside
        // the front door or the player's launcher -- so name it in full.
        std::wstring Message = Reason;
        Message += L"\n\nDetails (the client chosen, the injector's output) are in " + g_logPath + L".";
        if (ClientStillRunning) {
            Message += L"\n\nThe legacy client has not closed. Close its error window "
                       L"or exit the client. Mattekar will keep waiting for it to exit.";
        }
        MessageBoxW(nullptr, Message.c_str(), L"Mattekar could not start", MB_OK | MB_ICONERROR);
        // A live client is never killed and never silently abandoned on a launch
        // failure. Some native error dialogs require the player's intervention.
        while (g_child && !WaitForHostClientExit(g_child, g_childPid, 1000)) {
        }
        return 1;
    }

    BOOL WINAPI CtrlHandler(DWORD type) {
        switch (type) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_LOGOFF_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            // First, before this handler can take part in any teardown: the lobby's re-arm
            // must see it (g_shutdownRequested).
            InterlockedExchange(&g_shutdownRequested, 1);
            Log("[host] shutdown signal -> closing UE + client");
            // A console-close handler has only ~5s before the OS kills us, so keep
            // BOTH waits short (total < 5s). acclient first (the never-task-kill
            // one) so its WM_CLOSE is posted earliest; if it does not finish in time
            // the bridge's AC_HOST_PID liveness re-show still prevents a hidden orphan.
            GracefulCloseClient(1500);
            CloseUe(1500);
            ThwargFilter_Cleanup();  // remove the heartbeat file (no-op if disabled)
            // Exit from here so the main thread never races us on the handles.
            ExitProcess(0);
        default:
            return FALSE;
        }
    }

    // ---- lobby mode: re-arming the child state machine -----------------------
    // Re-arms the one-shot child state machine above for the next lobby login (ADR 0054).
    // Main thread only, and only after it performed the teardown itself (it called
    // GracefulCloseClient and won g_tearingDown) and the client is provably gone (its handle
    // signalled) or never existed. Returns false, touching nothing it has not parked, when a
    // console shutdown has started: the handler then owns the exit.
    //
    // Why this is safe. While g_shutdownRequested is clear, the console handler has not entered
    // GracefulCloseClient (it sets the flag first), so no other teardown exists, winning or
    // losing. Step 1 parks the state at CHILD_SEALED: no CAS in this file starts from SEALED,
    // so from then on a teardown that starts -- necessarily a loser, because g_tearingDown is
    // still ours -- fails its FROZEN claim and never reads g_child. Step 2 re-checks the flag
    // AFTER parking: clear means no handler got in before the park, so nothing is mid-way
    // through ending g_child, and closing it is safe; set means one may be, so we close nothing
    // and leave the process to the handler. Steps 3-5 then hand the machine back in the order
    // the first launch had it: the done event reset, the state at CHILD_NONE, and g_tearingDown
    // released LAST, so a handler arriving between steps 4 and 5 is still a (harmless) loser
    // and one arriving after step 5 is a winner that seals CHILD_NONE exactly as it would
    // before the first launch. A loser from that gap set the flag before it lost, so the next
    // launch's reservation (StartClient) reads it and begins nothing.
    bool ResetChildForNextLogin() {
        if (LoadState(&g_tearingDown) == 0 ||
            (g_child && WaitForSingleObject(g_child, 0) != WAIT_OBJECT_0)) {
            Log("[host] BUG: re-arm without a finished teardown; not re-arming");
            return false;
        }
        InterlockedExchange(&g_childState, CHILD_SEALED);                      // 1. park
        if (LoadState(&g_shutdownRequested) != 0) {                            // 2. re-check
            return false;
        }
        if (g_shared) {
            UnmapViewOfFile(g_shared);
            g_shared = nullptr;
        }
        if (g_shmemMap) {
            CloseHandle(g_shmemMap);
            g_shmemMap = nullptr;
        }
        if (g_child) {
            CloseHandle(g_child);
        }
        g_child = nullptr;
        g_childPid = 0;
        if (g_teardownDone) {
            ResetEvent(g_teardownDone);                                        // 3.
        }
        InterlockedExchange(&g_childState, CHILD_NONE);                        // 4.
        InterlockedExchange(&g_tearingDown, 0);                                // 5.
        return true;
    }

    // The console handler set g_shutdownRequested and will end the process with ExitProcess
    // after its bounded teardown; returning from wmain first could cut that teardown short.
    int AwaitConsoleShutdown() {
        Log("[host] console shutdown in progress; leaving the exit to it");
        for (;;) {
            Sleep(INFINITE);
        }
    }

} // namespace AcHostPrivate
