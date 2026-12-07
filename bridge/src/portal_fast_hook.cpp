// portal_fast_hook.cpp -- end the client's fixed portal-space timers for a survey tool's teleport.
// See portal_fast_hook.h; the state machine and its timers are in re/offsets/client-functions.md
// ("Load-complete handshake"), live-verified by Frida 2026-11-26 (a warm @teleloc acked at 6.70 s with
// retail timing, at 0.04 s with every timed phase ended).

#include <windows.h>
#include <stdint.h>
#include "MinHook.h"
#include "load_gate_policy.h"
#include "portal_fast_hook.h"

namespace {
    // 2015 retail acclient.exe, fixed image base 0x400000 (no ASLR).
    const uint32_t USETIME_RVA = 0x0D7A90; // gmSmartBoxUI::UseTime, __fastcall(this), plain ret
    // push ebp; mov ebp,esp; and esp,-8; sub esp,0xB0 -- a leading 0xE9 means someone else detoured it.
    const uint8_t USETIME_SIG[] = { 0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8, 0x81, 0xEC, 0xB0, 0x00, 0x00, 0x00 };
    const uint32_t CUR_TIME_RVA = 0x4379A8; // Timer::cur_time (double seconds), the clock UseTime reads
    const uint32_t STATE_OFFSET = 0x638;    // gmSmartBoxUI portal state, 0 idle .. 6 exit done
    const uint32_t PHASE_START_OFFSET = 0x660; // double, Timer::cur_time when the state began

    // this in ecx; edx is unused by the callee and only completes the __fastcall shape.
    typedef void (__fastcall* UseTimeFn)(void* self, void* edx);
    UseTimeFn g_origUseTime = nullptr;
    void* g_useTimeAddr = nullptr;
    uintptr_t g_base = 0;
    // Written by the publish tick and read by the detour, both on the client's main thread.
    volatile bool g_fast = false;

    void EndTimedPhase(void* self) {
        __try {
            const uintptr_t ui = reinterpret_cast<uintptr_t>(self);
            const int state = *reinterpret_cast<const int*>(ui + STATE_OFFSET);
            double* phaseStart = reinterpret_cast<double*>(ui + PHASE_START_OFFSET);
            const double now = *reinterpret_cast<const double*>(g_base + CUR_TIME_RVA);
            *phaseStart = AcFastPortalPhaseStart(state, now, *phaseStart);
        } __except (EXCEPTION_EXECUTE_HANDLER) { }
    }

    void __fastcall HookedUseTime(void* self, void* edx) {
        // Read once: removal (eject, render thread unparked) clears the trampoline after unpatching.
        const UseTimeFn original = g_origUseTime;
        if (g_fast && self) {
            EndTimedPhase(self);
        }
        if (original) {
            original(self, edx);
        }
    }

    bool PrologueMatches(const uint8_t* at) {
        __try {
            for (size_t i = 0; i < sizeof(USETIME_SIG); ++i) {
                if (at[i] != USETIME_SIG[i]) { return false; }
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
}

bool AcBridge_InstallPortalFastHook() {
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!g_base || g_useTimeAddr) { return false; }
    void* addr = reinterpret_cast<void*>(g_base + USETIME_RVA);
    if (!PrologueMatches(reinterpret_cast<const uint8_t*>(addr))) { return false; }
    if (MH_CreateHook(addr, &HookedUseTime, reinterpret_cast<LPVOID*>(&g_origUseTime)) != MH_OK) {
        return false;
    }
    if (MH_EnableHook(addr) != MH_OK) {
        MH_RemoveHook(addr);
        g_origUseTime = nullptr;
        return false;
    }
    g_useTimeAddr = addr;
    return true;
}

bool AcBridge_RemovePortalFastHook() {
    g_fast = false;
    if (!g_useTimeAddr) { return true; }
    const MH_STATUS removed = MH_RemoveHook(g_useTimeAddr);
    if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) { return false; }
    g_useTimeAddr = nullptr;
    g_origUseTime = nullptr;
    return true;
}

void AcBridge_SetPortalFast(bool enabled) {
    g_fast = enabled;
}
