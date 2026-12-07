// idle_guard.cpp -- defeat the client's input-idle auto-logout WITHOUT patching
// acclient.exe on disk.
//
// Mechanism (2015 acclient.exe, fixed image base 0x400000; see re/offsets/globals.md):
//   A periodic tick (FUN_00565f90) computes
//       elapsed = Timer::cur_time - CInputManager::GetLastInputTimestamp()
//   and when elapsed > 1200.0 seconds (20 min) calls CPlayerSystem::RequestLogOff()
//   (0x5642c0), which sets CPlayerSystem.loggingOff; the next CPlayerSystem::UseTime
//   (0x563eb0) then runs the "Logging off..." finalize (0x563b70), dropping the
//   player back to character select while the UDP session stays alive.
//
//   GetLastInputTimestamp is vtable[5] (@0x431d00) = `FLD qword [ECX+0x10]; RET`,
//   i.e. it returns m_ttLastInputEvent, a double at instance offset +0x10 that the
//   client normally writes on every real mouse/keyboard event. The input manager
//   singleton pointer lives at the module global 0x837ff4; Timer::cur_time (the
//   matching master clock, double seconds) lives at 0x8379a8.
//
// Fix (data-only, reversible): leave the timestamp alone until idle is *near* the
// logout threshold, then write
//       inputMgr->m_ttLastInputEvent = Timer::cur_time
//   to reset elapsed to ~0. We only intervene once elapsed >= RESET_THRESHOLD
//   (1100 s, i.e. 100 s of margin before the 1200 s logout), so the normal idle
//   window (e.g. the ~40 s idle action and anything else keyed off
//   m_ttLastInputEvent) is left untouched for the first ~1100 s. A user- or
//   server-initiated logout is unaffected: those call RequestLogOff directly rather
//   than going through the idle timestamp.
//
// Cadence: checked synchronously at startup and by the existing frame pump so
// a new input manager cannot enter with a stale timestamp while waiting for the
// first timer check. The dedicated timer thread remains necessary: logout
// is wall-clock based (off Timer::cur_time, advanced by the client's sim loop),
// which can keep running while rendering is stalled (window minimized / D3D9
// device-lost). Pinning the reset to EndScene would miss that case -- exactly when
// the user is idle. The timer ticks every CHECK_INTERVAL_MS; with a 100 s margin
// that is ~20 checks of slack, so even heavy scheduling jitter cannot let elapsed
// reach 1200 during steady state.

#include <windows.h>
#include "client_module.h"
#include <cstdint>
#include "idle_guard.h"

namespace {
    // RVAs off the 0x400000 image base -- see re/offsets/globals.md.
    const uint32_t INPUTMGR_GLOBAL_RVA = 0x437ff4; // global holding CInputManager*
    const uint32_t TIMER_CURTIME_RVA   = 0x4379a8; // Timer::cur_time (double seconds)
    const uint32_t LASTINPUT_OFFSET    = 0x10;     // CInputManager::m_ttLastInputEvent (double)

    // The client logs out at elapsed > 1200 s (double @ 0x7ceb70). Reset short of
    // that with generous margin (100 s); the timer below re-checks far more often.
    const double RESET_THRESHOLD   = 1100.0;
    const DWORD  CHECK_INTERVAL_MS = 5000; // 5 s; 20 checks within the 100 s margin

    uintptr_t g_base       = 0;       // acclient.exe base, resolved before thread start
    HANDLE    g_thread     = nullptr;
    HANDLE    g_stopEvent  = nullptr;
    volatile bool g_shuttingDown = false; // set by Stop; blocks a late Start (see below)

    // One reset cycle. POD-only locals so the SEH guard is safe (no C++ unwinding),
    // matching the gather path in object_walk.cpp.
    void Tick() {
        if (!g_base) return;
        __try {
            void* inputMgr = *reinterpret_cast<void**>(g_base + INPUTMGR_GLOBAL_RVA);
            if (!inputMgr) return; // singleton not constructed yet (pre-login)
            double* lastInput = reinterpret_cast<double*>(
                reinterpret_cast<uintptr_t>(inputMgr) + LASTINPUT_OFFSET);
            double now = *reinterpret_cast<double*>(g_base + TIMER_CURTIME_RVA);
            // Only intervene as idle approaches the logout threshold, so normal idle
            // behavior is preserved until then. m_ttLastInputEvent is 8-byte aligned
            // (operator-new object + 0x10), so this store is atomic on x86; the
            // client's input thread may also write it, but a torn cross-thread read
            // by the idle tick is bounded harmless by the 100 s margin (it can't push
            // observed elapsed past 1200), and the reset only ever lowers elapsed.
            if (now - *lastInput >= RESET_THRESHOLD)
                *lastInput = now;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // transient teardown race on the singleton -- ignore; retried next tick
        }
    }

    DWORD WINAPI GuardThread(LPVOID) {
        // Wait-with-timeout loop: wakes immediately on stop, else ticks each interval.
        while (WaitForSingleObject(g_stopEvent, CHECK_INTERVAL_MS) == WAIT_TIMEOUT)
            Tick();
        return 0;
    }
}

void AcBridge_IdleGuardTick() {
    if (!g_shuttingDown) {
        Tick();
    }
}

void AcBridge_StartIdleGuard() {
    if (g_thread || g_shuttingDown) return; // already running, or unload beat us here
    // Resolve the module base here (off the loader lock) so the thread body never
    // calls GetModuleHandleA -- that keeps Stop's join free of loader-lock deadlock.
    // GetModuleHandleA itself takes the loader lock, so it can block behind an
    // in-progress DETACH; re-check g_shuttingDown afterward so a Stop that ran
    // during that wait prevents us from spawning an unstoppable post-unload thread.
    g_base = reinterpret_cast<uintptr_t>(AcClientModule());
    if (!g_base || g_shuttingDown) return;
    // Mailbox entry produces no real input event. Do not wait five seconds to
    // bring its zero timestamp onto the already-running game clock.
    Tick();
    g_stopEvent = CreateEventA(nullptr, TRUE /*manual reset*/, FALSE, nullptr);
    if (!g_stopEvent) return;
    g_thread = CreateThread(nullptr, 0, GuardThread, nullptr, 0, nullptr);
    if (!g_thread) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
}

void AcBridge_StopIdleGuard() {
    g_shuttingDown = true; // set first: stops a concurrent/late Start (see above)
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_thread) {
        // Safe to join under the loader lock: the thread does no loader-lock work
        // (no GetModuleHandle/LoadLibrary), only memory ops + the wait, so it always
        // runs to exit. Tick is a few memory ops, so this returns near-instantly.
        if (WaitForSingleObject(g_thread, 2000) == WAIT_OBJECT_0) {
            CloseHandle(g_thread);
            if (g_stopEvent) CloseHandle(g_stopEvent);
            g_thread = nullptr; g_stopEvent = nullptr;
        }
        // else: join timed out (effectively unreachable). Deliberately leak the
        // handles rather than CloseHandle out from under a thread still waiting on
        // g_stopEvent; process teardown reclaims them.
        return;
    }
    if (g_stopEvent) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
}
