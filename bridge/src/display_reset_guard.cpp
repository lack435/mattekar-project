// display_reset_guard.cpp -- see display_reset_guard.h. Evidence (#2943): the full dump of a
// client frozen in the dialog showed CheckForLostDevice -> RestartDevice -> ResetDevice ->
// SetupPresentation -> SelectBufferFormats -> the 0x7C dialog, with the D3DDISPLAYMODE local
// still holding stale stack words, i.e. GetAdapterDisplayMode never wrote it. The freeze came
// ten minutes into an idle session, the machine's display-off timeout.
#include "display_reset_guard.h"
#include "client_module.h"

#include <d3d9.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wtsapi32.h>

#include "MinHook.h"
#include "device_rebuild.h"
#include "diag_log.h"
#include "display_reset_policy.h"
#include "present_hook.h"

#pragma comment(lib, "wtsapi32.lib")

// acclient.exe (no ASLR; re/offsets/display-reset.md).
static const uint32_t IS_RESET_POSSIBLE_RVA = 0x1A05E0; // RenderDeviceD3D::IsResetPossible (thiscall, no args)
static const uint32_t RESTART_RENDERING_SYSTEM_RVA = 0x14E2C0; // Render::RestartRenderingSystem (cdecl, 2 args)
static const uint32_t RENDER_MANAGER_RVA = 0x46734C;    // render manager global
static const uint32_t RENDER_DEVICE_RVA = 0x470340;     // RenderDevice* (the RenderDeviceD3D)
static const uint32_t RENDER_MANAGER_DIRECT3D = 0x1C;   // its IDirect3D9*
static const uint32_t RENDERER_PRESENTATION = 0x4;      // RenderDevice::m_presentation
static const size_t PRESENTATION_SIZE = 28;             // RenderDevicePresentation
static const uint32_t RENDERER_DEVICE_LOST = 0xAD;      // RenderDevice::m_bDeviceLost (byte)
static const uint32_t RENDERER_ADAPTER = 0x304;         // RenderDeviceD3D adapter ordinal
static const uint32_t RENDERER_D3D_DEVICE = 0x468;      // RenderDeviceD3D -> IDirect3DDevice9*
// push esi; mov esi,ecx; mov eax,[esi+0x468] (IDirect3DDevice9*)
static const uint8_t IS_RESET_POSSIBLE_SIG[] = {
    0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x68, 0x04, 0x00, 0x00,
};
// mov eax,[0x86734C]; test eax,eax; je; mov ecx,[esp+8]; mov edx,[esp+4]; mov eax,[eax+8];
// push ecx; push edx; push eax -- RestartDevice(m_nDisplayAdapter, presentation, config)
static const uint8_t RESTART_RENDERING_SYSTEM_SIG[] = {
    0xA1, 0x4C, 0x73, 0x86, 0x00, 0x85, 0xC0, 0x74, 0x47, 0x8B, 0x4C, 0x24, 0x08,
    0x8B, 0x54, 0x24, 0x04, 0x8B, 0x40, 0x08, 0x51, 0x52, 0x50,
};

using IsResetPossibleFn = bool(__fastcall*)(void* Renderer, void* Edx);
// (RenderDevicePresentation&, RenderDeviceConfig&); the caller pops.
using RestartRenderingSystemFn = bool(__cdecl*)(void* Presentation, void* Config);

static void* g_target = nullptr;
static IsResetPossibleFn g_original = nullptr;
static void* g_restartTarget = nullptr;
static RestartRenderingSystemFn g_originalRestart = nullptr;
// Main thread only: the restart hold now in progress, for one log line at each edge.
static bool g_bHoldingRestart = false;
static DWORD g_holdRestartStartTick = 0;
static uint32_t g_heldRestarts = 0;
static volatile LONG g_activeDepth = 0;
static volatile LONG g_lastThreadId = 0;
static volatile LONG g_foreignThreadSeen = 0;
static volatile LONG g_unattributedThreadId = 0;
// Main thread only: the deferral now in progress, for one log line at each edge.
static bool g_bDeferring = false;
static DWORD g_deferStartTick = 0;
static uint32_t g_deferredFrames = 0;

static void EnterDetour() {
    InterlockedIncrement(&g_activeDepth);
    const LONG ThreadId = static_cast<LONG>(GetCurrentThreadId());
    InterlockedExchange(&g_lastThreadId, ThreadId);
    const DWORD RenderThreadId = AcBridge_GetRenderThreadId();
    if (RenderThreadId == 0u) {
        const LONG First = InterlockedCompareExchange(&g_unattributedThreadId, ThreadId, 0);
        if (First != 0 && First != ThreadId) {
            InterlockedExchange(&g_foreignThreadSeen, 1);
        }
    } else if (ThreadId != static_cast<LONG>(RenderThreadId)) {
        InterlockedExchange(&g_foreignThreadSeen, 1);
    }
}

// The last device and display answers AcBridge_IsRendererReady saw -- the restart hold asks them
// right before every retail reset -- written on the render thread and read by the dialog log.
// LONGs, so each field is read whole.
static volatile LONG g_LastCheckTick = 0;
static volatile LONG g_LastCooperative = E_POINTER;
static volatile LONG g_LastDisplayMode = E_POINTER;
static volatile LONG g_LastAdapter = 0;

void AcBridge_DescribeLastDeviceCheck(char* OutText, size_t Size) {
    const LONG Tick = InterlockedCompareExchange(&g_LastCheckTick, 0, 0);
    if (Tick == 0) {
        _snprintf_s(OutText, Size, _TRUNCATE, "no device check yet");
        return;
    }
    _snprintf_s(OutText, Size, _TRUNCATE,
                "last device check %lu ms ago: TestCooperativeLevel 0x%08lX, GetAdapterDisplayMode(adapter %ld) 0x%08lX",
                static_cast<unsigned long>(GetTickCount() - static_cast<DWORD>(Tick)),
                static_cast<unsigned long>(InterlockedCompareExchange(&g_LastCooperative, 0, 0)),
                InterlockedCompareExchange(&g_LastAdapter, 0, 0),
                static_cast<unsigned long>(InterlockedCompareExchange(&g_LastDisplayMode, 0, 0)));
}

static void NoteDeviceCheck(HRESULT Cooperative, HRESULT DisplayMode, uint32_t Adapter) {
    InterlockedExchange(&g_LastCooperative, static_cast<LONG>(Cooperative));
    InterlockedExchange(&g_LastDisplayMode, static_cast<LONG>(DisplayMode));
    InterlockedExchange(&g_LastAdapter, static_cast<LONG>(Adapter));
    const DWORD Now = GetTickCount();
    InterlockedExchange(&g_LastCheckTick, static_cast<LONG>(Now ? Now : 1u));
}

HRESULT AcBridge_QueryRendererDisplayMode(void* Renderer, uint32_t& OutAdapter, bool& bOutQueried) {
    OutAdapter = 0;
    bOutQueried = false;
    __try {
        const uintptr_t Base = reinterpret_cast<uintptr_t>(AcClientModule());
        const uintptr_t Manager = Base ? *reinterpret_cast<const uint32_t*>(Base + RENDER_MANAGER_RVA) : 0;
        if (!Manager) {
            return S_OK;
        }
        IDirect3D9* Direct3D = *reinterpret_cast<IDirect3D9* const*>(Manager + RENDER_MANAGER_DIRECT3D);
        if (!Direct3D) {
            return S_OK;
        }
        const uint32_t Adapter = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(Renderer) + RENDERER_ADAPTER);
        OutAdapter = Adapter;
        D3DDISPLAYMODE Mode{};
        const HRESULT Result = Direct3D->GetAdapterDisplayMode(Adapter, &Mode);
        // Only once the call has returned: a fault inside it is not an answer.
        bOutQueried = true;
        return Result;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return S_OK;
    }
}

bool AcBridge_QuerySession(uint32_t& OutState, uint32_t& OutConnectedMs) {
    OutState = AC_WTS_ACTIVE;
    OutConnectedMs = 0xFFFFFFFFu;
    WTSINFOW* Info = nullptr;
    DWORD Bytes = 0;
    if (!WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, WTSSessionInfo,
                                     reinterpret_cast<LPWSTR*>(&Info), &Bytes) || !Info) {
        return false;
    }
    OutState = static_cast<uint32_t>(Info->State);
    // ConnectTime is the LAST connect, so it says nothing about a session disconnected since: the
    // state does (AcSessionSettled).
    const LONGLONG Elapsed = Info->CurrentTime.QuadPart - Info->ConnectTime.QuadPart;
    WTSFreeMemory(Info);
    const LONGLONG Ms = Elapsed > 0 ? Elapsed / 10000 : 0; // 100 ns units
    OutConnectedMs = Ms > 0xFFFFFFFFLL ? 0xFFFFFFFFu : static_cast<uint32_t>(Ms);
    return true;
}

// Asked every frame while a reset is held, and each answer is a call into the Remote Desktop
// service, so a "not settled" answer is reused for 100 ms: holding a little longer is harmless. A
// "settled" answer is never reused: it authorizes a reset, and a session can drop between frames.
// Render thread only, like every caller here.
//
// A query that fails (the session counts as settled then) or takes SESSION_QUERY_SLOW_MS or more is
// logged once when that starts and once when the query answers promptly again (#4934: in a reset
// storm with the video subsystem hung, the guard never held and logged nothing, so what Windows
// answered is unknown).
static const DWORD SESSION_QUERY_SLOW_MS = 100u;
static bool g_bSessionQueryTrouble = false;
static DWORD g_sessionQueryTroubleTick = 0u;
static uint32_t g_sessionQueryTroubleCount = 0u;
static DWORD g_sessionQuerySlowestMs = 0u;

static void NoteSessionQuery(bool bKnown, DWORD Error, DWORD ElapsedMs, uint32_t State, uint32_t ConnectedMs) {
    const bool bTrouble = !bKnown || ElapsedMs >= SESSION_QUERY_SLOW_MS;
    if (bTrouble) {
        ++g_sessionQueryTroubleCount;
        g_sessionQuerySlowestMs = ElapsedMs > g_sessionQuerySlowestMs ? ElapsedMs : g_sessionQuerySlowestMs;
        if (!g_bSessionQueryTrouble) {
            g_bSessionQueryTrouble = true;
            g_sessionQueryTroubleTick = GetTickCount();
            g_sessionQueryTroubleCount = 1u;
            g_sessionQuerySlowestMs = ElapsedMs;
            if (bKnown) {
                AcBridge_DiagLogf("display reset guard: the session query took %lu ms (state %u, connected %lu ms ago)",
                                  static_cast<unsigned long>(ElapsedMs), State,
                                  static_cast<unsigned long>(ConnectedMs));
            } else {
                AcBridge_DiagLogf("display reset guard: the session query failed after %lu ms (error %lu); "
                                  "the guard counts an unanswered session as settled",
                                  static_cast<unsigned long>(ElapsedMs), static_cast<unsigned long>(Error));
            }
        }
        return;
    }
    if (g_bSessionQueryTrouble) {
        g_bSessionQueryTrouble = false;
        AcBridge_DiagLogf("display reset guard: the session query answers again after %lu ms "
                          "(%u failed or slow, slowest %lu ms)",
                          static_cast<unsigned long>(GetTickCount() - g_sessionQueryTroubleTick),
                          g_sessionQueryTroubleCount, static_cast<unsigned long>(g_sessionQuerySlowestMs));
    }
}

static bool IsSessionSettled() {
    static DWORD s_UnsettledTick = 0u;
    static bool s_bUnsettled = false;
    const DWORD Now = GetTickCount();
    if (s_bUnsettled && Now - s_UnsettledTick < 100u) {
        return false;
    }
    uint32_t State = 0u;
    uint32_t ConnectedMs = 0u;
    const bool bKnown = AcBridge_QuerySession(State, ConnectedMs);
    const DWORD Error = bKnown ? 0u : GetLastError();
    NoteSessionQuery(bKnown, Error, GetTickCount() - Now, State, ConnectedMs);
    s_bUnsettled = !AcSessionSettled(bKnown, State, ConnectedMs);
    s_UnsettledTick = Now;
    return !s_bUnsettled;
}

void AcBridge_DescribeSession(char* OutText, size_t Size) {
    uint32_t State = 0u;
    uint32_t ConnectedMs = 0u;
    const char* Where = GetSystemMetrics(SM_REMOTESESSION) ? "remote" : "local";
    if (!AcBridge_QuerySession(State, ConnectedMs)) {
        _snprintf_s(OutText, Size, _TRUNCATE, "%s session, state unknown", Where);
        return;
    }
    const char* StateName = State == AC_WTS_ACTIVE ? "active" : State == 4u ? "disconnected" : "connecting";
    _snprintf_s(OutText, Size, _TRUNCATE, "%s session %s (state %u), connected %lu ms ago", Where,
                StateName, State, static_cast<unsigned long>(ConnectedMs));
}

bool AcBridge_IsRendererReady(void* Renderer, HRESULT& OutCooperative, HRESULT& OutDisplayMode,
                              uint32_t& OutAdapter) {
    OutCooperative = E_POINTER;
    OutDisplayMode = E_POINTER;
    OutAdapter = 0u;
    if (!Renderer) {
        return false;
    }
    __try {
        IDirect3DDevice9* Device = *reinterpret_cast<IDirect3DDevice9* const*>(
            reinterpret_cast<uintptr_t>(Renderer) + RENDERER_D3D_DEVICE);
        if (!Device) {
            return false;
        }
        OutCooperative = Device->TestCooperativeLevel();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    bool bQueried = false;
    const HRESULT DisplayMode = AcBridge_QueryRendererDisplayMode(Renderer, OutAdapter, bQueried);
    if (bQueried) {
        OutDisplayMode = DisplayMode;
    }
    NoteDeviceCheck(OutCooperative, OutDisplayMode, OutAdapter);
    return AcRendererCanReset(OutCooperative, bQueried, OutDisplayMode, IsSessionSettled());
}

// Main thread only: the reset pacer (AcPaceReset, #4934) and when its storm last logged progress.
static AcResetPacer g_resetPacer;
static DWORD g_stormLogTick = 0u;
static const DWORD STORM_LOG_INTERVAL_MS = 60000u;

// What the guard sees now, for a storm's first line: the device, the display and the session.
static void DescribeGuardInputs(void* Renderer, uint32_t Adapter, HRESULT DisplayMode, char* OutText, size_t Size) {
    HRESULT Cooperative = E_POINTER;
    __try {
        IDirect3DDevice9* Device = *reinterpret_cast<IDirect3DDevice9* const*>(
            reinterpret_cast<uintptr_t>(Renderer) + RENDERER_D3D_DEVICE);
        if (Device) {
            Cooperative = Device->TestCooperativeLevel();
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Cooperative = E_POINTER;
    }
    char Session[96];
    AcBridge_DescribeSession(Session, sizeof(Session));
    _snprintf_s(OutText, Size, _TRUNCATE,
                "TestCooperativeLevel 0x%08lX, GetAdapterDisplayMode(adapter %u) 0x%08lX, %s",
                static_cast<unsigned long>(Cooperative), Adapter, static_cast<unsigned long>(DisplayMode),
                Session);
}

// The last check before retail's lost-device reset: false holds it because the device has been
// reset and lost again over and over (a reset storm; display_reset_policy.h AcPaceReset).
static bool PaceReset(void* Renderer, uint32_t Adapter, HRESULT DisplayMode) {
    const DWORD Now = GetTickCount();
    bool bStormEnded = false;
    const EAcResetPace Pace = AcPaceReset(g_resetPacer, Now, bStormEnded);
    if (bStormEnded) {
        AcBridge_DiagLogf("display reset guard: the reset storm is over: %u resets and %u held polls over "
                          "%lu ms; the device then went %lu ms without asking for a reset",
                          g_resetPacer.StormResets, g_resetPacer.StormHeld,
                          static_cast<unsigned long>(g_resetPacer.StormLastResetTick - g_resetPacer.StormStartTick),
                          static_cast<unsigned long>(Now - g_resetPacer.StormLastResetTick));
    }
    if (Pace == EAcResetPace::StormStarted) {
        g_stormLogTick = Now;
        char Inputs[256];
        DescribeGuardInputs(Renderer, Adapter, DisplayMode, Inputs, sizeof(Inputs));
        AcBridge_DiagLogf("display reset guard: reset storm: %u resets in a row, each within %u ms of the "
                          "last; resets are paced from %u ms apart up to %u ms; %s",
                          g_resetPacer.Run, AC_RESET_STORM_GAP_MS, AC_RESET_STORM_FIRST_HOLD_MS,
                          AC_RESET_STORM_MAX_HOLD_MS, Inputs);
    } else if (g_resetPacer.HoldMs != 0u && Now - g_stormLogTick >= STORM_LOG_INTERVAL_MS) {
        g_stormLogTick = Now;
        char Inputs[256];
        DescribeGuardInputs(Renderer, Adapter, DisplayMode, Inputs, sizeof(Inputs));
        AcBridge_DiagLogf("display reset guard: reset storm still on after %lu ms: %u resets, %u held polls; %s",
                          static_cast<unsigned long>(Now - g_resetPacer.StormStartTick), g_resetPacer.StormResets,
                          g_resetPacer.StormHeld, Inputs);
    }
    return Pace != EAcResetPace::Hold;
}

static bool GuardResetPossible(void* Renderer) {
    const IsResetPossibleFn Original = g_original;
    const bool bRetailPossible = Original ? Original(Renderer, nullptr) : true;
    if (!Renderer) {
        return bRetailPossible;
    }
    if (!bRetailPossible) {
        // Lost: Reset cannot run. A device lost to an adapter change never comes back, so the
        // rebuild replaces it once that is the sure answer; either way there is nothing to reset.
        AcBridge_DeviceRebuildOnLost(Renderer);
        return false;
    }
    AcBridge_DeviceRebuildOnResettable();
    uint32_t Adapter = 0;
    bool bQueried = false;
    const HRESULT Query = AcBridge_QueryRendererDisplayMode(Renderer, Adapter, bQueried);
    // A display the bridge could not ask (bQueried false) does not hold the reset by itself; a
    // display that fails the query does, and so does a session that has not settled. A failed
    // query already holds the reset, so the session is not asked then.
    const bool bDisplayFailed = bQueried && FAILED(Query);
    const bool bSessionSettled = bDisplayFailed || IsSessionSettled();
    if (bDisplayFailed || !bSessionSettled) {
        if (!g_bDeferring) {
            g_bDeferring = true;
            g_deferStartTick = GetTickCount();
            g_deferredFrames = 0;
            char Session[96];
            AcBridge_DescribeSession(Session, sizeof(Session));
            AcBridge_DiagLogf("display reset guard: holding the lost-device reset: "
                              "GetAdapterDisplayMode(adapter %u) 0x%08lX, %s; retail resets once the "
                              "display answers and the session has settled",
                              Adapter, static_cast<unsigned long>(bQueried ? Query : S_OK), Session);
        }
        ++g_deferredFrames;
        return false;
    }
    if (g_bDeferring) {
        g_bDeferring = false;
        AcBridge_DiagLogf("display reset guard: the device can be reset after %lu ms (%u checks); retail resets it",
                          static_cast<unsigned long>(GetTickCount() - g_deferStartTick), g_deferredFrames);
    }
    return PaceReset(Renderer, Adapter, bQueried ? Query : E_POINTER);
}

static bool __fastcall HookedIsResetPossible(void* Renderer, void* Edx) {
    (void)Edx;
    EnterDetour();
    bool bResult = true;
    __try {
        bResult = GuardResetPossible(Renderer);
    } __finally {
        InterlockedDecrement(&g_activeDepth);
    }
    return bResult;
}

// True when the restart was held: the device cannot take a reset now, so the requested
// presentation waits on the device for the lost-device poll. False lets retail restart, including
// when the bridge cannot read the device or display: it never holds what it cannot see.
static bool HoldRestart(void* Presentation) {
    void* Renderer = nullptr;
    __try {
        Renderer = *reinterpret_cast<void* const*>(
            reinterpret_cast<uintptr_t>(AcClientModule()) + RENDER_DEVICE_RVA);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!Renderer || !Presentation) {
        return false;
    }
    HRESULT Cooperative = E_POINTER;
    HRESULT DisplayMode = E_POINTER;
    uint32_t Adapter = 0u;
    const bool bReady = AcBridge_IsRendererReady(Renderer, Cooperative, DisplayMode, Adapter);
    if (bReady || Cooperative == E_POINTER || DisplayMode == E_POINTER) {
        if (g_bHoldingRestart) {
            g_bHoldingRestart = false;
            AcBridge_DiagLogf("display reset guard: the device answered after %lu ms (%u restarts held); "
                              "retail resets it",
                              static_cast<unsigned long>(GetTickCount() - g_holdRestartStartTick),
                              g_heldRestarts);
        }
        return false;
    }
    uint32_t Width = 0u;
    uint32_t Height = 0u;
    __try {
        uint8_t* Device = reinterpret_cast<uint8_t*>(Renderer);
        memcpy(Device + RENDERER_PRESENTATION, Presentation, PRESENTATION_SIZE);
        Device[RENDERER_DEVICE_LOST] = 1u;
        Width = *reinterpret_cast<const uint32_t*>(Device + RENDERER_PRESENTATION + 4u);
        Height = *reinterpret_cast<const uint32_t*>(Device + RENDERER_PRESENTATION + 8u);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    ++g_heldRestarts;
    if (!g_bHoldingRestart) {
        g_bHoldingRestart = true;
        g_holdRestartStartTick = GetTickCount();
        g_heldRestarts = 1u;
        char Session[96];
        AcBridge_DescribeSession(Session, sizeof(Session));
        AcBridge_DiagLogf("display reset guard: holding a %ux%u restart: TestCooperativeLevel 0x%08lX, "
                          "GetAdapterDisplayMode(adapter %u) 0x%08lX, %s; the lost-device poll "
                          "resets once the device can take it",
                          Width, Height, static_cast<unsigned long>(Cooperative), Adapter,
                          static_cast<unsigned long>(DisplayMode), Session);
    }
    return true;
}

static bool __cdecl HookedRestartRenderingSystem(void* Presentation, void* Config) {
    EnterDetour();
    bool bResult = false;
    __try {
        bResult = HoldRestart(Presentation) || g_originalRestart(Presentation, Config);
    } __finally {
        InterlockedDecrement(&g_activeDepth);
    }
    return bResult;
}

static bool MatchesSignature(const uint8_t* Target, const uint8_t* Signature, size_t Size) {
    __try {
        for (size_t Index = 0; Index < Size; ++Index) {
            if (Target[Index] != Signature[Index]) {
                return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool InstallHook(uint8_t* Target, const uint8_t* Signature, size_t SignatureSize,
                        LPVOID Detour, LPVOID* OutOriginal) {
    if (!MatchesSignature(Target, Signature, SignatureSize)) {
        return false; // prologue drifted -> hook nothing
    }
    if (MH_CreateHook(Target, Detour, OutOriginal) != MH_OK) {
        *OutOriginal = nullptr;
        return false;
    }
    if (MH_EnableHook(Target) != MH_OK) {
        MH_RemoveHook(Target);
        *OutOriginal = nullptr;
        return false;
    }
    return true;
}

bool AcBridge_InstallDisplayResetGuard() {
    if (g_target) {
        return true;
    }
    HMODULE Client = AcClientModule();
    if (!Client) {
        return false;
    }
    uint8_t* const Base = reinterpret_cast<uint8_t*>(Client);
    if (!InstallHook(Base + IS_RESET_POSSIBLE_RVA, IS_RESET_POSSIBLE_SIG, sizeof(IS_RESET_POSSIBLE_SIG),
                     reinterpret_cast<LPVOID>(&HookedIsResetPossible), reinterpret_cast<LPVOID*>(&g_original))) {
        return false;
    }
    g_target = Base + IS_RESET_POSSIBLE_RVA;
    if (InstallHook(Base + RESTART_RENDERING_SYSTEM_RVA, RESTART_RENDERING_SYSTEM_SIG,
                    sizeof(RESTART_RENDERING_SYSTEM_SIG), reinterpret_cast<LPVOID>(&HookedRestartRenderingSystem),
                    reinterpret_cast<LPVOID*>(&g_originalRestart))) {
        g_restartTarget = Base + RESTART_RENDERING_SYSTEM_RVA;
    } else {
        AcBridge_DiagLog("display reset guard: RestartRenderingSystem hold unavailable (prologue drift?); "
                         "a display change on a lost device can still end the client");
    }
    return true;
}

bool AcBridge_RemoveDisplayResetGuard(DWORD renderThreadId) {
    if (!g_target) {
        return true;
    }
    const LONG LastThreadId = InterlockedCompareExchange(&g_lastThreadId, 0, 0);
    const LONG UnattributedThreadId = InterlockedCompareExchange(&g_unattributedThreadId, 0, 0);
    if (renderThreadId == 0u ||
        InterlockedCompareExchange(&g_activeDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreignThreadSeen, 0, 0) != 0 ||
        (UnattributedThreadId != 0 && UnattributedThreadId != static_cast<LONG>(renderThreadId)) ||
        (LastThreadId != 0 && LastThreadId != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    uint8_t* const RestartTarget = static_cast<uint8_t*>(g_restartTarget);
    if (RestartTarget) {
        const MH_STATUS Removed = MH_RemoveHook(RestartTarget);
        if (Removed != MH_OK && Removed != MH_ERROR_NOT_CREATED) {
            return false;
        }
        g_restartTarget = nullptr;
        g_originalRestart = nullptr;
        g_bHoldingRestart = false;
    }
    const MH_STATUS Removed = MH_RemoveHook(g_target);
    if (Removed != MH_OK && Removed != MH_ERROR_NOT_CREATED) {
        // Refused half way: put the restart hold back, so the guard stays whole for the rollback.
        if (RestartTarget && InstallHook(RestartTarget, RESTART_RENDERING_SYSTEM_SIG,
                sizeof(RESTART_RENDERING_SYSTEM_SIG), reinterpret_cast<LPVOID>(&HookedRestartRenderingSystem),
                reinterpret_cast<LPVOID*>(&g_originalRestart))) {
            g_restartTarget = RestartTarget;
        }
        return false;
    }
    g_target = nullptr;
    g_original = nullptr;
    g_bDeferring = false;
    return true;
}
