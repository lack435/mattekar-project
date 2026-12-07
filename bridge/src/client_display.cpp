// client_display.cpp -- the hidden client's in-world resolution follows UE's viewport (#2836).

#include <windows.h>
#include "client_module.h"
#include <d3d9.h>
#include <stdint.h>

#include "client_display.h"
#include "client_display_policy.h"
#include "diag_log.h"
#include "dialog_log.h"
#include "display_reset_guard.h"

// 2015 retail acclient.exe, fixed image base (re/offsets/client-display-resolution.md).
static const uint32_t FORCE_DISPLAY_RESOLUTION_RVA = 0x3A990u; // Device::ForceDisplayResolution
static const uint32_t GET_DISPLAY_WIDTH_RVA = 0x14FD20u;       // RenderDevice::GetDisplayWidth
static const uint32_t GET_DISPLAY_HEIGHT_RVA = 0x14FD30u;      // RenderDevice::GetDisplayHeight
static const uint32_t RENDER_GLOBAL_RVA = 0x46734Cu;           // Render* (0 before the render system)
static const uint32_t ENGINE_STARTED_RVA = 0x438196u;          // byte: graphics engine started
static const uint32_t FORCED_RVA = 0x4381A0u;                  // byte: 0, retail's 1, a bridge's 2
static const uint32_t FORCED_WIDTH_RVA = 0x418B04u;
static const uint32_t FORCED_HEIGHT_RVA = 0x418B08u;
static const uint32_t RENDER_DEVICE_GLOBAL_RVA = 0x470340u;    // RenderDevice*
static const size_t RENDER_DEVICE_FRAME_BUFFER_OFFSET = 0xB4u; // RenderDevice -> frame buffer surface
static const size_t SURFACE_WIDTH_OFFSET = 0xA0u;
static const size_t SURFACE_HEIGHT_OFFSET = 0xA4u;
// Through `mov ecx, [RenderDevice*]`: the prologue reads every global named above, so a
// match also pins their addresses.
static const uint8_t FORCE_DISPLAY_RESOLUTION_SIG[] = {
    0x8B, 0x54, 0x24, 0x08, 0x8A, 0x44, 0x24, 0x04, 0x8A, 0x0D, 0xA0, 0x81, 0x83, 0x00,
    0x89, 0x15, 0x04, 0x8B, 0x81, 0x00, 0x8B, 0x54, 0x24, 0x0C, 0x89, 0x15, 0x08, 0x8B,
    0x81, 0x00, 0x8B, 0x15, 0x4C, 0x73, 0x86, 0x00, 0x83, 0xEC, 0x1C, 0x85, 0xD2, 0xA2,
    0xA0, 0x81, 0x83, 0x00, 0x74, 0x12, 0x8A, 0x15, 0x96, 0x81, 0x83, 0x00, 0x84, 0xD2,
    0x74, 0x79, 0x84, 0xC0, 0x75, 0x08, 0x84, 0xC9, 0x75, 0x2E, 0x83, 0xC4, 0x1C, 0xC3,
    0x8B, 0x0D, 0x40, 0x03, 0x87, 0x00
};
// The accessors pin the frame buffer offsets the bridge reads directly.
static const uint8_t GET_DISPLAY_WIDTH_SIG[] = {
    0x8B, 0x81, 0xB4, 0x00, 0x00, 0x00, 0x8B, 0x80, 0xA0, 0x00, 0x00, 0x00, 0xC3
};
static const uint8_t GET_DISPLAY_HEIGHT_SIG[] = {
    0x8B, 0x81, 0xB4, 0x00, 0x00, 0x00, 0x8B, 0x80, 0xA4, 0x00, 0x00, 0x00, 0xC3
};

// cdecl (bool force, uint width, uint height); the caller pops. The force argument's low byte is
// stored as the flag (AC_CLIENT_DISPLAY_FORCE_BRIDGE). Retail's own callers are gmGamePlayUI
// (800x600 for character select) and the ForceDisplayResolution console command.
using ForceDisplayResolutionFn = void(__cdecl*)(uint32_t, uint32_t, uint32_t);

// A file-local type: the one place an anonymous namespace is the right tool.
namespace {
    enum class EInitState { Unknown, Ready, Unsupported };
}
static EInitState g_InitState = EInitState::Unknown;
static uintptr_t g_ClientBase = 0u;
static ForceDisplayResolutionFn g_ForceDisplayResolution = nullptr;

static AcClientDisplaySize g_Target = {0u, 0u};
static DWORD g_TargetSinceMs = 0u;
// A change waits while the device could not take it (IsDeviceReady), then for the settle time.
static bool g_bHolding = false;
static DWORD g_HoldStartMs = 0u;
static bool g_bSettling = false;
static DWORD g_ReadySinceMs = 0u;

static bool MatchesSignature(const uint8_t* Bytes, const uint8_t* Signature, size_t Size) {
    for (size_t Index = 0; Index < Size; ++Index) {
        if (Bytes[Index] != Signature[Index]) {
            return false;
        }
    }
    return true;
}

static bool VerifyClientBuild(uintptr_t ClientBase) {
    __try {
        const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(ClientBase);
        return MatchesSignature(Bytes + FORCE_DISPLAY_RESOLUTION_RVA,
                   FORCE_DISPLAY_RESOLUTION_SIG, sizeof(FORCE_DISPLAY_RESOLUTION_SIG)) &&
            MatchesSignature(Bytes + GET_DISPLAY_WIDTH_RVA,
                GET_DISPLAY_WIDTH_SIG, sizeof(GET_DISPLAY_WIDTH_SIG)) &&
            MatchesSignature(Bytes + GET_DISPLAY_HEIGHT_RVA,
                GET_DISPLAY_HEIGHT_SIG, sizeof(GET_DISPLAY_HEIGHT_SIG));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static bool Initialize() {
    if (g_InitState == EInitState::Unknown) {
        const HMODULE Client = AcClientModule();
        if (Client && VerifyClientBuild(reinterpret_cast<uintptr_t>(Client))) {
            g_ClientBase = reinterpret_cast<uintptr_t>(Client);
            g_ForceDisplayResolution = reinterpret_cast<ForceDisplayResolutionFn>(
                g_ClientBase + FORCE_DISPLAY_RESOLUTION_RVA);
            g_InitState = EInitState::Ready;
        } else {
            g_InitState = EInitState::Unsupported;
            AcBridge_DiagLog("client display: unrecognized client build; its resolution "
                             "is left alone");
        }
    }
    return g_InitState == EInitState::Ready;
}

// The client's display state, or false when any pointer on the way is unreadable.
static bool ReadClientDisplay(AcClientDisplayState& OutState) {
    __try {
        const uintptr_t Base = g_ClientBase;
        OutState.engine_started =
            *reinterpret_cast<const uint32_t*>(Base + RENDER_GLOBAL_RVA) != 0u &&
            *reinterpret_cast<const uint8_t*>(Base + ENGINE_STARTED_RVA) != 0u;
        OutState.forced = *reinterpret_cast<const uint8_t*>(Base + FORCED_RVA);
        OutState.forced_size.width = *reinterpret_cast<const uint32_t*>(Base + FORCED_WIDTH_RVA);
        OutState.forced_size.height = *reinterpret_cast<const uint32_t*>(Base + FORCED_HEIGHT_RVA);
        OutState.current.width = 0u;
        OutState.current.height = 0u;
        const uintptr_t Device = *reinterpret_cast<const uintptr_t*>(Base + RENDER_DEVICE_GLOBAL_RVA);
        if (Device) {
            const uintptr_t Surface = *reinterpret_cast<const uintptr_t*>(
                Device + RENDER_DEVICE_FRAME_BUFFER_OFFSET);
            if (Surface) {
                OutState.current.width = *reinterpret_cast<const uint32_t*>(
                    Surface + SURFACE_WIDTH_OFFSET);
                OutState.current.height = *reinterpret_cast<const uint32_t*>(
                    Surface + SURFACE_HEIGHT_OFFSET);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Whether retail's reset can take a new size now (#3473; display_reset_policy.h). The guard would
// hold a change the device cannot take, but the bridge does not start one then: it waits and
// forces the size once the device answers. A device or display the bridge cannot read is not
// ready either (E_POINTER in the log): the point is never to reset blind.
static bool IsDeviceReady(HRESULT& OutCooperative, HRESULT& OutDisplayMode, uint32_t& OutAdapter) {
    void* Renderer = nullptr;
    __try {
        Renderer = *reinterpret_cast<void* const*>(g_ClientBase + RENDER_DEVICE_GLOBAL_RVA);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Renderer = nullptr;
    }
    return AcBridge_IsRendererReady(Renderer, OutCooperative, OutDisplayMode, OutAdapter);
}

// The bridge's forced change, bracketed so a retail dialog it raises says so in the log
// (dialog_log.cpp names every retail dialog, #4079).
static void ForceWithDialogLog(uint32_t Width, uint32_t Height) {
    AcBridge_DialogLogNoteForcedChange(true);
    g_ForceDisplayResolution(AC_CLIENT_DISPLAY_FORCE_BRIDGE, Width, Height);
    AcBridge_DialogLogNoteForcedChange(false);
}

void AcBridge_ClientDisplayTick(AcBridgeShared* shared, bool in_world,
                                bool original_view_requested) {
    if (!shared || !Initialize()) {
        return;
    }
    uint32_t ViewWidth = 0u;
    uint32_t ViewHeight = 0u;
    if (!AcBridge_ReadClientDisplayRequest(&shared->client_display, &ViewWidth, &ViewHeight)) {
        return;
    }
    const DWORD Now = GetTickCount();
    // This process is the client, so these are the (DPI-virtualized) metrics its own windowed
    // presentation check compares the backbuffer against.
    const uint32_t ScreenWidth = static_cast<uint32_t>(GetSystemMetrics(SM_CXSCREEN));
    const uint32_t ScreenHeight = static_cast<uint32_t>(GetSystemMetrics(SM_CYSCREEN));
    const AcClientDisplaySize Target =
        AcClientDisplay_Fit(ViewWidth, ViewHeight, ScreenWidth, ScreenHeight);
    if (Target.width != g_Target.width || Target.height != g_Target.height) {
        g_Target = Target;
        g_TargetSinceMs = Now;
    }

    AcClientDisplayState State = {};
    if (!ReadClientDisplay(State)) {
        return;
    }
    State.target = g_Target;
    State.target_stable_ms = Now - g_TargetSinceMs;
    State.in_world = in_world ? 1 : 0;
    State.original_view_requested = original_view_requested ? 1 : 0;
    if (!AcClientDisplay_ShouldApply(&State)) {
        // A new target (or none) starts its own hold.
        g_bHolding = false;
        g_bSettling = false;
        return;
    }

    HRESULT Cooperative = D3D_OK;
    HRESULT DisplayMode = D3D_OK;
    uint32_t Adapter = 0u;
    if (!IsDeviceReady(Cooperative, DisplayMode, Adapter)) {
        if (!g_bHolding) {
            g_bHolding = true;
            g_HoldStartMs = Now;
            char Session[96];
            AcBridge_DescribeSession(Session, sizeof(Session));
            AcBridge_DiagLogf("client display: holding %ux%u: TestCooperativeLevel 0x%08lX, "
                              "GetAdapterDisplayMode(adapter %u) 0x%08lX, %s; "
                              "a reset now would end in retail's Game Error",
                              g_Target.width, g_Target.height,
                              static_cast<unsigned long>(Cooperative), Adapter,
                              static_cast<unsigned long>(DisplayMode), Session);
        }
        g_bSettling = false;
        return;
    }
    if (g_bHolding) {
        g_bHolding = false;
        g_bSettling = true;
        g_ReadySinceMs = Now;
        AcBridge_DiagLogf("client display: the device answered after %lu ms",
                          static_cast<unsigned long>(Now - g_HoldStartMs));
    }
    // After a hold the display may still be reconfiguring: it has to stay ready for the same
    // settle time a viewport size does.
    if (g_bSettling) {
        if (Now - g_ReadySinceMs < AC_CLIENT_DISPLAY_SETTLE_MS) {
            return;
        }
        g_bSettling = false;
    }

    AcBridge_DiagLogf("client display: forcing %ux%u (was %ux%u; UE viewport %ux%u; screen %ux%u; "
                      "%s session)", g_Target.width, g_Target.height, State.current.width,
                      State.current.height, ViewWidth, ViewHeight, ScreenWidth, ScreenHeight,
                      GetSystemMetrics(SM_REMOTESESSION) ? "remote" : "local");
    ForceWithDialogLog(g_Target.width, g_Target.height);

    AcClientDisplayState After = {};
    if (!ReadClientDisplay(After)) {
        return;
    }
    if (After.current.width != g_Target.width || After.current.height != g_Target.height) {
        AcBridge_DiagLogf("client display: the device stayed at %ux%u; not retrying %ux%u",
                          After.current.width, After.current.height,
                          g_Target.width, g_Target.height);
    } else {
        AcBridge_DiagLogf("client display: now %ux%u after %lu ms", g_Target.width,
                          g_Target.height, static_cast<unsigned long>(GetTickCount() - Now));
    }
}
