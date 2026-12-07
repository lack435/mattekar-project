// render_bypass.cpp -- ADR 0044 sim-only client: skip the retail render span.
// See render_bypass.h for the contract and re/offsets/client-functions.md ("Frame-loop
// anatomy", "ADR 0044 P0 gate") for the live evidence behind every address here.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <mmsystem.h>
#include "MinHook.h"
#include "render_bypass.h"

#pragma comment(lib, "winmm.lib")

namespace {
    // 2015 retail acclient.exe, fixed image base 0x400000 (no ASLR). Prologues read live
    // 2026-09-15; the repo rule: a hardcoded RVA whose bytes do not match patches nothing.
    const uint32_t STARTFRAME_RVA    = 0x3E6A0; // SceneTool::StartFrame (entry: client jump thunk to 0x43DC70)
    const uint32_t SMARTBOX_DRAW_RVA = 0x55610; // SmartBox::Draw (thiscall, no stack args)
    const uint8_t STARTFRAME_SIG[]    = { 0xE9, 0xCB, 0xF5, 0xFF, 0xFF, 0x90, 0x90, 0x90 };
    const uint8_t SMARTBOX_DRAW_SIG[] = { 0x8B, 0x81, 0xD8, 0x00, 0x00, 0x00, 0x85, 0xC0, 0x75, 0x05, 0xE9 };

    typedef void (__cdecl* StartFrameFn)();
    typedef void (__thiscall* SmartBoxDrawFn)(void* self);
    StartFrameFn   g_origStartFrame = nullptr;
    SmartBoxDrawFn g_origDraw = nullptr;
    void* g_startFrameAddr = nullptr;
    void* g_drawAddr = nullptr;
    volatile LONG g_installed = 0;
    // Set when a removal left the pair half-hooked. Installed() then reads false, so the policy
    // never selects SIM_ONLY again this session (the surviving detour passes through), and a
    // rollback's re-install is refused rather than stacking a second hook on a live one.
    volatile LONG g_broken = 0;

    // Mode state. Written on the main thread at the DoFrameSleep tick, read by the detours on
    // the same thread the next iteration; volatile LONG for the eject thread's reads.
    volatile LONG g_simOnly = 0;
    volatile LONG g_worldSkip = 0; // #1438: skip SmartBox::Draw only; StartFrame/EndFrame run
    volatile LONG g_teardown = 0;
    volatile LONG g_skipped = 0;
    volatile LONG g_devOptIn = 0; // written by the exported opt-in from any thread; read at the tick
    volatile LONG g_decalFullRender = 0; // #1438 opt-out; same contract as g_devOptIn

    // Pacing clock (QPC; monotonic, sub-ms).
    LARGE_INTEGER g_qpf = {};
    LARGE_INTEGER g_lastPace = {};
    bool g_timerPeriodRaised = false;
    // #2856: when the client last started a frame, in any mode. Main thread only.
    LARGE_INTEGER g_lastDraw = {};

    uint32_t MsSince(const LARGE_INTEGER& then, const LARGE_INTEGER& now) {
        const LONGLONG ticks = now.QuadPart - then.QuadPart;
        return ticks <= 0 ? 0u : static_cast<uint32_t>((ticks * 1000) / g_qpf.QuadPart);
    }

    // WORLD_SKIP: draw only when the overlay capture is due (render_mode_policy.h).
    bool WorldSkipDrawDue(const LARGE_INTEGER& now) {
        return AcWorldSkipDrawDue(g_lastDraw.QuadPart != 0, MsSince(g_lastDraw, now));
    }

    bool PrologueMatches(const uint8_t* at, const uint8_t* sig, size_t n) {
        __try {
            for (size_t i = 0; i < n; ++i) if (at[i] != sig[i]) return false;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }

    // The detours. In SIM_ONLY neither calls its original: no BeginScene/Clear, no world
    // traversal. StartFrame not running leaves the device's in-scene flag clear, and
    // SceneTool::EndFrame + RenderDeviceD3D::EndScene early-exit on that flag, so EndScene and
    // Flip never happen either. A __fastcall detour for a __thiscall target with no stack args
    // receives `this` in ecx and a dummy in edx; nothing is left on the stack for either side.
    // In WORLD_SKIP an iteration whose overlay capture is not due skips StartFrame exactly as
    // SIM_ONLY does (no scene, EndScene or Present); SmartBox::Draw is skipped either way.
    void __cdecl HookedStartFrame() {
        if (g_simOnly) { InterlockedIncrement(&g_skipped); return; }
        LARGE_INTEGER now; QueryPerformanceCounter(&now);
        if (g_worldSkip && !WorldSkipDrawDue(now)) { InterlockedIncrement(&g_skipped); return; }
        g_lastDraw = now;
        g_origStartFrame();
    }
    void __fastcall HookedSmartBoxDraw(void* self, void* /*edx*/) {
        if (g_simOnly) return;
        if (g_worldSkip) { InterlockedIncrement(&g_skipped); return; }
        g_origDraw(self);
    }

    void RaiseTimerPeriod(bool on) {
        if (on && !g_timerPeriodRaised) { timeBeginPeriod(1); g_timerPeriodRaised = true; }
        else if (!on && g_timerPeriodRaised) { timeEndPeriod(1); g_timerPeriodRaised = false; }
    }
}

bool AcBridge_InstallRenderBypass() {
    if (g_installed) return true;
    if (g_broken) return false;
    HMODULE mod = AcClientModule();
    if (!mod) return false;
    uint8_t* sf = reinterpret_cast<uint8_t*>(mod) + STARTFRAME_RVA;
    uint8_t* dr = reinterpret_cast<uint8_t*>(mod) + SMARTBOX_DRAW_RVA;
    if (!PrologueMatches(sf, STARTFRAME_SIG, sizeof(STARTFRAME_SIG))) return false;
    if (!PrologueMatches(dr, SMARTBOX_DRAW_SIG, sizeof(SMARTBOX_DRAW_SIG))) return false;
    // All-or-none: a half-installed pair would skip the draw but still begin a scene (or the
    // reverse), which is neither mode.
    // Before either detour is live: HookedStartFrame divides by it.
    QueryPerformanceFrequency(&g_qpf);
    if (MH_CreateHook(sf, reinterpret_cast<LPVOID>(&HookedStartFrame),
                      reinterpret_cast<LPVOID*>(&g_origStartFrame)) != MH_OK) return false;
    if (MH_CreateHook(dr, reinterpret_cast<LPVOID>(&HookedSmartBoxDraw),
                      reinterpret_cast<LPVOID*>(&g_origDraw)) != MH_OK) {
        MH_RemoveHook(sf); g_origStartFrame = nullptr; return false;
    }
    if (MH_EnableHook(sf) != MH_OK) { MH_RemoveHook(dr); MH_RemoveHook(sf); g_origStartFrame = nullptr; g_origDraw = nullptr; return false; }
    if (MH_EnableHook(dr) != MH_OK) { MH_DisableHook(sf); MH_RemoveHook(dr); MH_RemoveHook(sf); g_origStartFrame = nullptr; g_origDraw = nullptr; return false; }
    g_startFrameAddr = sf;
    g_drawAddr = dr;
    InterlockedExchange(&g_installed, 1);
    return true;
}

bool AcBridge_RemoveRenderBypass() {
    if (!g_installed) return true;
    // The caller holds the render thread parked at the EndScene tail, which is inside
    // SceneTool::EndFrame -- never inside StartFrame or SmartBox::Draw -- so neither detour is
    // in flight. Mode must already be RENDER (the unload path forces it) so the originals were
    // what ran this iteration; either way the detours are safe to free here.
    InterlockedExchange(&g_simOnly, 0);
    InterlockedExchange(&g_worldSkip, 0);
    RaiseTimerPeriod(false);
    bool ok = true;
    void* targets[2] = { g_startFrameAddr, g_drawAddr };
    for (int i = 0; i < 2; ++i) {
        void* a = targets[i];
        if (!a) continue;
        const MH_STATUS d = MH_DisableHook(a);
        if (d != MH_OK && d != MH_ERROR_DISABLED) { ok = false; continue; }
        const MH_STATUS r = MH_RemoveHook(a);
        if (r != MH_OK && r != MH_ERROR_NOT_CREATED) { ok = false; continue; }
    }
    if (!ok) {
        // Half-removed: neither mode is well-defined with one detour, so retire the bypass for
        // the session (RENDER from here on; the caller refuses the unload as before).
        InterlockedExchange(&g_broken, 1);
        InterlockedExchange(&g_installed, 0);
        return false;
    }
    g_startFrameAddr = nullptr; g_drawAddr = nullptr;
    g_origStartFrame = nullptr; g_origDraw = nullptr;
    InterlockedExchange(&g_installed, 0);
    return true;
}

bool AcBridge_RenderBypassInstalled() { return InterlockedCompareExchange(&g_installed, 0, 0) != 0; }

AcRenderMode AcBridge_RenderBypassApply(AcRenderMode mode) {
    const bool sim = (mode == AC_RENDER_MODE_SIM_ONLY) && g_installed;
    const bool world = (mode == AC_RENDER_MODE_WORLD_SKIP) && g_installed;
    InterlockedExchange(&g_simOnly, sim ? 1 : 0);
    InterlockedExchange(&g_worldSkip, world ? 1 : 0);
    RaiseTimerPeriod(sim || world);
    if (!sim && !world) g_lastPace.QuadPart = 0;
    return sim ? AC_RENDER_MODE_SIM_ONLY : world ? AC_RENDER_MODE_WORLD_SKIP : AC_RENDER_MODE_RENDER;
}

bool AcBridge_RenderBypassSimOnly() { return InterlockedCompareExchange(&g_simOnly, 0, 0) != 0; }
bool AcBridge_RenderBypassWorldSkip() { return InterlockedCompareExchange(&g_worldSkip, 0, 0) != 0; }

void AcBridge_RenderBypassSetDevOptIn(bool on) { InterlockedExchange(&g_devOptIn, on ? 1 : 0); }

// Dev affordance for a client that was not launched with AC_BRIDGE_SIM_ONLY=1: flip the opt-in
// at runtime (a Frida one-liner or any in-process caller). Takes effect at the next FrameSleep
// tick through the same policy as the environment variable; nothing else changes.
extern "C" __declspec(dllexport) void __cdecl AcBridge_SetSimOnlyOptIn(int on) { InterlockedExchange(&g_devOptIn, on ? 1 : 0); }
bool AcBridge_RenderBypassDevOptIn() { return InterlockedCompareExchange(&g_devOptIn, 0, 0) != 0; }

// #1438 opt-out: with Decal loaded, keep full RENDER where the policy would pick WORLD_SKIP.
// Same two entry points as the sim-only opt-in: AC_BRIDGE_DECAL_FULL_RENDER=1 at init, or this
// export (a Frida one-liner) for an A/B on a live client.
void AcBridge_RenderBypassSetDecalFullRender(bool on) { InterlockedExchange(&g_decalFullRender, on ? 1 : 0); }
bool AcBridge_RenderBypassDecalFullRender() { return InterlockedCompareExchange(&g_decalFullRender, 0, 0) != 0; }
extern "C" __declspec(dllexport) void __cdecl AcBridge_SetDecalFullRender(int on) { InterlockedExchange(&g_decalFullRender, on ? 1 : 0); }
void AcBridge_RenderBypassSetTeardown(bool on) { InterlockedExchange(&g_teardown, on ? 1 : 0); }

bool AcBridge_RenderBypassDecalLoaded() {
    // Decal's injected payload. Checked at the mode decision, not from the EndScene-side overlay
    // bootstrap, which a client that starts in SIM_ONLY would never reach.
    return GetModuleHandleA("Inject.dll") != nullptr;
}

void AcBridge_RenderBypassPace() {
    if ((!g_simOnly && !g_worldSkip) || g_qpf.QuadPart == 0) return;
    LARGE_INTEGER now; QueryPerformanceCounter(&now);
    if (g_lastPace.QuadPart != 0) {
        const uint32_t sleepMs = AcSimOnlyPaceSleepMs(MsSince(g_lastPace, now), AC_SIM_ONLY_TARGET_PERIOD_MS);
        if (sleepMs) { Sleep(sleepMs); QueryPerformanceCounter(&now); }
    }
    g_lastPace = now;
}

LONG AcBridge_RenderBypassSkippedFrames() { return InterlockedCompareExchange(&g_skipped, 0, 0); }
