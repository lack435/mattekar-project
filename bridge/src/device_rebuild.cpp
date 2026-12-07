// device_rebuild.cpp -- see device_rebuild.h. Proven live with Frida first (2026-10-31): on a client
// whose device died in an RDP disconnect, this sequence brought rendering back, and migrating the
// meshes restored the sky and the scenery (re/offsets/display-reset.md).
#include "device_rebuild.h"
#include "client_module.h"

#include <d3d9.h>
#include <stdint.h>

#include "MinHook.h"
#include "device_rebuild_policy.h"
#include "diag_log.h"
#include "dialog_log.h"
#include "display_reset_guard.h"
#include "display_reset_policy.h"
#include "overlay_capture.h"
#include "present_hook.h"

// acclient.exe (no ASLR; re/offsets/display-reset.md).
static const uint32_t RENDER_MANAGER_RVA = 0x46734C;    // Render*
static const uint32_t RENDER_MANAGER_DIRECT3D = 0x1C;   // its IDirect3D9*
static const uint32_t RENDER_DEVICE_RVA = 0x470340;     // RenderDevice* (the RenderDeviceD3D)
static const uint32_t RENDERER_PRESENTATION = 0x4;      // RenderDevice::m_presentation
static const uint32_t RENDERER_DEVICE_LOST = 0xAD;      // RenderDevice::m_bDeviceLost (byte)
static const uint32_t RENDERER_D3D_DEVICE = 0x468;      // RenderDeviceD3D -> IDirect3DDevice9*
static const uint32_t RENDERER_TEXTURE_MEMORY = 0x814;  // RenderDeviceD3D::m_TotalVideoMemoryInBytes

// The retail functions the rebuild runs, each with the prologue that pins it.
struct AcRetailFunction {
    uint32_t Rva;
    uint8_t Signature[9];
};
static const AcRetailFunction KEYSTONE_RELEASE = {0x157B50, {0xA1, 0x2C, 0x0C, 0x87, 0x00, 0x85, 0xC0, 0x74, 0x3A}};
static const AcRetailFunction KEYSTONE_CREATE = {0x157850, {0xB8, 0x04, 0x60, 0x00, 0x00, 0xE8, 0xF6, 0x7A, 0x08}};
static const AcRetailFunction PURGE_RESOURCES = {0x046D30, {0xA1, 0xCC, 0x98, 0x83, 0x00, 0x57, 0x33, 0xFF, 0x85}};
static const AcRetailFunction SETUP_PRESENTATION = {0x1A3560, {0x83, 0xEC, 0x08, 0x53, 0x8B, 0x5C, 0x24, 0x10, 0x55}};
static const AcRetailFunction RELEASE_D3D_RESOURCES = {0x1A0C80, {0x56, 0x8B, 0xF1, 0xE8, 0x38, 0xF0, 0xFA, 0xFF, 0x8B}};
static const AcRetailFunction GET_D3D_RESOURCES = {0x1A1B40, {0x83, 0xEC, 0x08, 0x56, 0x8D, 0x54, 0x24, 0x04, 0x8B}};
static const AcRetailFunction DISPLAY_MODE_CHANGE = {0x1A2BA0, {0x83, 0xEC, 0x10, 0x53, 0x56, 0x57, 0x8B, 0xF1, 0xE8}};
static const AcRetailFunction FLUSH_RESOURCES = {0x14E260, {0xA1, 0x4C, 0x73, 0x86, 0x00, 0x85, 0xC0, 0x74, 0x53}};
// D3DPolyRender::RenderMeshSubset: its fifth stack argument is the MeshBuffer it draws.
static const AcRetailFunction RENDER_MESH_SUBSET = {0x19DA60, {0x83, 0xEC, 0x58, 0x8B, 0x0D, 0x40, 0x03, 0x87, 0x00}};

// ID3DXBaseMesh vtable slots (the D3DX statically linked into the client).
static const int MESH_RELEASE = 2;
static const int MESH_GET_FVF = 6;
static const int MESH_GET_OPTIONS = 9;
static const int MESH_GET_DEVICE = 10;
static const int MESH_CLONE_FVF = 11;

using MeshReleaseFn = ULONG(__stdcall*)(void*);
using MeshGetDwordFn = DWORD(__stdcall*)(void*);
using MeshGetDeviceFn = HRESULT(__stdcall*)(void*, IDirect3DDevice9**);
using MeshCloneFvfFn = HRESULT(__stdcall*)(void*, DWORD, DWORD, IDirect3DDevice9*, void**);

static uintptr_t g_base = 0;
static bool g_bReady = false;               // every signature matched at install
static void* g_meshTarget = nullptr;
static void* g_originalRenderMeshSubset = nullptr;
// Nonzero after a rebuild: the mesh hook checks meshes only then.
static volatile LONG g_rebuildEpoch = 0;
static volatile LONG g_activeDepth = 0;
static volatile LONG g_lastThreadId = 0;
static volatile LONG g_foreignThreadSeen = 0;
// Main (render) thread only.
static bool g_bLost = false;
static DWORD g_lostSinceTick = 0;
static bool g_bAttempted = false;
static DWORD g_attemptTick = 0;
static DWORD g_displayCheckTick = 0;
static bool g_bDisplayReady = false;
static uint32_t g_migrated = 0;
static uint32_t g_migrationFailures = 0;
static bool g_bHoldUnavailableLogged = false;

static bool MatchesSignature(const AcRetailFunction& Function) {
    __try {
        const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(g_base + Function.Rva);
        for (size_t Index = 0; Index < sizeof(Function.Signature); ++Index) {
            if (Bytes[Index] != Function.Signature[Index]) {
                return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Retail calls through an explicit ESP save and restore: these prototypes come from the RE notes
// and the Frida probe, whose NativeFunction restores ESP itself, so a cleanup mismatch would have
// been invisible there (client_lighting_phase.cpp has the full story).
static uint32_t CallCdecl0(uintptr_t Function) {
    uint32_t Result = 0;
    volatile uint32_t SavedEsp = 0;
    __asm {
        mov  SavedEsp, esp
        call Function
        mov  esp, SavedEsp
        mov  Result, eax
    }
    return Result;
}

static uint32_t CallThis0(uintptr_t Function, void* Self) {
    uint32_t Result = 0;
    volatile uint32_t SavedEsp = 0;
    __asm {
        mov  SavedEsp, esp
        mov  ecx, Self
        call Function
        mov  esp, SavedEsp
        mov  Result, eax
    }
    return Result;
}

static uint32_t CallThis2(uintptr_t Function, void* Self, void* First, void* Second) {
    uint32_t Result = 0;
    volatile uint32_t SavedEsp = 0;
    __asm {
        mov  SavedEsp, esp
        push Second
        push First
        mov  ecx, Self
        call Function
        mov  esp, SavedEsp
        mov  Result, eax
    }
    return Result;
}

static uintptr_t At(const AcRetailFunction& Function) {
    return g_base + Function.Rva;
}

// A fresh IDirect3D9 that can read Adapter's display mode, or null.
static IDirect3D9* CreateUsableDirect3D(UINT Adapter, HRESULT& OutModeResult) {
    OutModeResult = E_FAIL;
    // The client's own d3d9.dll; the bridge does not link it (present_hook.cpp does the same).
    using Create9Fn = IDirect3D9*(WINAPI*)(UINT);
    const HMODULE D3D9 = GetModuleHandleA("d3d9.dll");
    const Create9Fn Create9 = D3D9 ? reinterpret_cast<Create9Fn>(GetProcAddress(D3D9, "Direct3DCreate9")) : nullptr;
    IDirect3D9* Direct3D = Create9 ? Create9(D3D_SDK_VERSION) : nullptr;
    if (!Direct3D) {
        return nullptr;
    }
    D3DDISPLAYMODE Mode = {};
    if (Adapter < Direct3D->GetAdapterCount()) {
        OutModeResult = Direct3D->GetAdapterDisplayMode(Adapter, &Mode);
    }
    if (FAILED(OutModeResult)) {
        Direct3D->Release();
        return nullptr;
    }
    return Direct3D;
}

// What retail's SelectBufferFormats asks before it accepts a windowed presentation (the display
// mode, a back buffer in that format, a depth buffer), asked again so a refusal names its HRESULTs.
// The dialogs it raised were held, so Direct3D is safe to call here.
static void LogPresentationRefused(IDirect3D9* Direct3D, const D3DDEVICE_CREATION_PARAMETERS& Creation,
                                   IDirect3DDevice9* OldDevice) {
    D3DDISPLAYMODE Mode = {};
    const HRESULT ModeResult = Direct3D->GetAdapterDisplayMode(Creation.AdapterOrdinal, &Mode);
    const HRESULT TypeResult = SUCCEEDED(ModeResult)
        ? Direct3D->CheckDeviceType(Creation.AdapterOrdinal, Creation.DeviceType, Mode.Format, Mode.Format, TRUE)
        : E_FAIL;
    const HRESULT DepthResult = SUCCEEDED(ModeResult)
        ? Direct3D->CheckDeviceFormat(Creation.AdapterOrdinal, Creation.DeviceType, Mode.Format,
                                      D3DUSAGE_DEPTHSTENCIL, D3DRTYPE_SURFACE, D3DFMT_D16)
        : E_FAIL;
    const HRESULT Cooperative = OldDevice->TestCooperativeLevel();
    AcBridge_DiagLogf("device rebuild: SetupPresentation refused the current presentation: "
                      "GetAdapterDisplayMode(adapter %u) 0x%08lX (format %u), CheckDeviceType 0x%08lX, "
                      "CheckDeviceFormat(D16) 0x%08lX; the lost device's TestCooperativeLevel 0x%08lX",
                      Creation.AdapterOrdinal, static_cast<unsigned long>(ModeResult),
                      static_cast<unsigned>(Mode.Format), static_cast<unsigned long>(TypeResult),
                      static_cast<unsigned long>(DepthResult), static_cast<unsigned long>(Cooperative));
}

// The rebuild itself; the caller has decided it is due. Returns true when the device was replaced.
// Every step before the swap backs out cleanly; after it there is nothing to go back to.
static bool Rebuild(uint8_t* Renderer) {
    uint8_t* const Render = *reinterpret_cast<uint8_t**>(g_base + RENDER_MANAGER_RVA);
    if (!Render) {
        return false;
    }
    IDirect3D9* const OldDirect3D = *reinterpret_cast<IDirect3D9**>(Render + RENDER_MANAGER_DIRECT3D);
    IDirect3DDevice9* const OldDevice = *reinterpret_cast<IDirect3DDevice9**>(Renderer + RENDERER_D3D_DEVICE);
    if (!OldDirect3D || !OldDevice) {
        return false;
    }
    D3DDEVICE_CREATION_PARAMETERS Creation = {};
    if (FAILED(OldDevice->GetCreationParameters(&Creation))) {
        AcBridge_DiagLog("device rebuild: the old device's creation parameters are unreadable");
        return false;
    }
    HRESULT ModeResult = E_FAIL;
    IDirect3D9* const FreshDirect3D = CreateUsableDirect3D(Creation.AdapterOrdinal, ModeResult);
    if (!FreshDirect3D) {
        AcBridge_DiagLogf("device rebuild: a fresh IDirect3D9 cannot read adapter %u (0x%08lX)",
                          Creation.AdapterOrdinal, static_cast<unsigned long>(ModeResult));
        return false;
    }
    // SetupPresentation and the device's later queries read the render manager's IDirect3D9; the
    // old one fails its display-mode query after an adapter change, which raises retail's Game Error.
    *reinterpret_cast<IDirect3D9**>(Render + RENDER_MANAGER_DIRECT3D) = FreshDirect3D;
    D3DPRESENT_PARAMETERS Presentation = {};
    if (!static_cast<uint8_t>(CallThis2(At(SETUP_PRESENTATION), Renderer, Renderer + RENDERER_PRESENTATION,
                                        &Presentation))) {
        *reinterpret_cast<IDirect3D9**>(Render + RENDER_MANAGER_DIRECT3D) = OldDirect3D;
        LogPresentationRefused(FreshDirect3D, Creation, OldDevice);
        FreshDirect3D->Release();
        return false;
    }
    IDirect3DDevice9* NewDevice = nullptr;
    const HRESULT Created = FreshDirect3D->CreateDevice(Creation.AdapterOrdinal, Creation.DeviceType,
        Creation.hFocusWindow, Creation.BehaviorFlags, &Presentation, &NewDevice);
    if (FAILED(Created) || !NewDevice) {
        *reinterpret_cast<IDirect3D9**>(Render + RENDER_MANAGER_DIRECT3D) = OldDirect3D;
        FreshDirect3D->Release();
        AcBridge_DiagLogf("device rebuild: CreateDevice failed 0x%08lX (adapter %u, %ux%u)",
                          static_cast<unsigned long>(Created), Creation.AdapterOrdinal,
                          Presentation.BackBufferWidth, Presentation.BackBufferHeight);
        return false;
    }

    // Retail's own release (ResetDevice's head), against the old device.
    CallCdecl0(At(KEYSTONE_RELEASE));
    CallCdecl0(At(PURGE_RESOURCES));
    CallThis0(At(RELEASE_D3D_RESOURCES), Renderer);
    // The bridge's own objects on the old device (Original View capture, the overlay targets).
    AcBridge_OverlayOnDeviceReplaced(NewDevice);

    *reinterpret_cast<IDirect3DDevice9**>(Renderer + RENDERER_D3D_DEVICE) = NewDevice;
    // Meshes not yet migrated still hold the old device; it goes when the last of them does.
    const ULONG OldReferences = OldDevice->Release();
    OldDirect3D->Release();

    // ResetDevice's tail, then the restore RestartRenderingSystem runs after a reset.
    *reinterpret_cast<uint32_t*>(Renderer + RENDERER_TEXTURE_MEMORY) = NewDevice->GetAvailableTextureMem();
    Renderer[RENDERER_DEVICE_LOST] = 0u;
    // The device is replaced either way, so the meshes must follow it.
    InterlockedIncrement(&g_rebuildEpoch);
    if (!static_cast<uint8_t>(CallThis0(At(GET_D3D_RESOURCES), Renderer))) {
        // Stop where retail's ResetDevice stops on the same failure, and hand the new (healthy)
        // device to retail's own reset: the lost-device poll runs ResetDevice on it, which releases,
        // resets and reacquires again, and takes retail's failure path if that fails too.
        Renderer[RENDERER_DEVICE_LOST] = 1u;
        AcBridge_DiagLogf("device rebuild: replaced the lost device (adapter %u), but GetD3DResources "
                          "failed; retail's reset retries on the new device", Creation.AdapterOrdinal);
        return true;
    }
    CallThis0(At(DISPLAY_MODE_CHANGE), Renderer);
    CallCdecl0(At(KEYSTONE_CREATE));
    CallCdecl0(At(FLUSH_RESOURCES));
    AcBridge_DiagLogf("device rebuild: replaced the lost device (adapter %u, %ux%u, behavior 0x%lX); "
                      "%lu references left on the old one", Creation.AdapterOrdinal,
                      Presentation.BackBufferWidth, Presentation.BackBufferHeight,
                      static_cast<unsigned long>(Creation.BehaviorFlags), static_cast<unsigned long>(OldReferences));
    return true;
}

bool AcBridge_DeviceRebuildOnLost(void* Renderer) {
    if (!g_bReady || !Renderer) {
        return false;
    }
    const DWORD Now = GetTickCount();
    if (!g_bLost) {
        g_bLost = true;
        g_lostSinceTick = Now;
        g_bDisplayReady = false;
        g_displayCheckTick = 0;
    }
    const uint32_t LostForMs = Now - g_lostSinceTick;
    if (LostForMs < AC_DEVICE_REBUILD_LOST_MS) {
        return false;
    }
    // Creating an IDirect3D9 is not free: ask about the display at most once a second.
    if (g_displayCheckTick == 0 || Now - g_displayCheckTick >= 1000u) {
        g_displayCheckTick = Now;
        IDirect3DDevice9* Device = *reinterpret_cast<IDirect3DDevice9**>(
            static_cast<uint8_t*>(Renderer) + RENDERER_D3D_DEVICE);
        D3DDEVICE_CREATION_PARAMETERS Creation = {};
        HRESULT ModeResult = E_FAIL;
        IDirect3D9* Probe = Device && SUCCEEDED(Device->GetCreationParameters(&Creation))
            ? CreateUsableDirect3D(Creation.AdapterOrdinal, ModeResult) : nullptr;
        g_bDisplayReady = Probe != nullptr;
        if (Probe) {
            Probe->Release();
        }
    }
    AcDeviceRebuildState State = {};
    State.lost_for_ms = LostForMs;
    State.display_ready = g_bDisplayReady ? 1 : 0;
    // A session disconnected since its last connect is not "connected long ago" (#3937); one
    // Windows does not describe counts as settled.
    uint32_t SessionState = 0u;
    uint32_t SessionConnectedMs = 0u;
    State.session_connected_ms = !AcBridge_QuerySession(SessionState, SessionConnectedMs)
        ? 0xFFFFFFFFu : SessionState == AC_WTS_ACTIVE ? SessionConnectedMs : 0u;
    State.attempted = g_bAttempted ? 1 : 0;
    State.since_attempt_ms = Now - g_attemptTick;
    if (!AcShouldRebuildDevice(&State)) {
        return false;
    }
    g_bAttempted = true;
    g_attemptTick = Now;
    // Retail's setup raises a modal Game Error on any failure, which stops the client's frame until
    // someone answers it (#4934). Without the hold a failed attempt is worse than waiting.
    if (!AcBridge_DialogLogHoldBegin()) {
        if (!g_bHoldUnavailableLogged) {
            g_bHoldUnavailableLogged = true;
            AcBridge_DiagLogf("device rebuild: the device has been lost %lu ms, but retail's dialogs cannot "
                              "be held (no dialog logger); not rebuilding", static_cast<unsigned long>(LostForMs));
        }
        return false;
    }
    AcBridge_DiagLogf("device rebuild: the device has been lost %lu ms with a usable display "
                      "(Reset cannot bring it back); rebuilding", static_cast<unsigned long>(LostForMs));
    bool bRebuilt = false;
    __try {
        bRebuilt = Rebuild(static_cast<uint8_t*>(Renderer));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        AcBridge_DiagLogf("device rebuild: faulted (0x%08lX)", static_cast<unsigned long>(GetExceptionCode()));
        bRebuilt = false;
    }
    const uint32_t Held = AcBridge_DialogLogHoldEnd();
    if (bRebuilt) {
        g_bLost = false;
        g_bAttempted = false;
    } else {
        AcBridge_DiagLogf("device rebuild: not rebuilt (%u retail dialog(s) held); retrying in %u s while "
                          "the device stays lost", Held, AC_DEVICE_REBUILD_RETRY_MS / 1000u);
    }
    return bRebuilt;
}

void AcBridge_DeviceRebuildOnResettable() {
    // A loss that outlasted a frame or two says when the device went and came back; a session
    // reconnect cycle loses and resets it every few frames, too often to log each one.
    if (g_bLost) {
        const DWORD LostForMs = GetTickCount() - g_lostSinceTick;
        if (LostForMs >= 1000u) {
            AcBridge_DiagLogf("device rebuild: the device was lost %lu ms and is resettable again%s",
                              static_cast<unsigned long>(LostForMs),
                              g_bAttempted ? " (after a failed rebuild)" : "");
        }
    }
    g_bLost = false;
    g_bAttempted = false;
}

// Clone MeshBuffer's ID3DXMesh onto the current device when it belongs to another one. A D3DX
// mesh issues its draws on its own device, so after a rebuild an unmigrated mesh draws nowhere.
static void MigrateMesh(void* MeshBuffer) {
    if (!MeshBuffer) {
        return;
    }
    void* const Mesh = *static_cast<void**>(MeshBuffer);
    IDirect3DDevice9* const Current = *reinterpret_cast<IDirect3DDevice9**>(
        *reinterpret_cast<uint8_t**>(g_base + RENDER_DEVICE_RVA) + RENDERER_D3D_DEVICE);
    if (!Mesh || !Current) {
        return;
    }
    void** const Vtable = *static_cast<void***>(Mesh);
    IDirect3DDevice9* Owner = nullptr;
    reinterpret_cast<MeshGetDeviceFn>(Vtable[MESH_GET_DEVICE])(Mesh, &Owner);
    if (Owner) {
        Owner->Release();
    }
    if (Owner == Current) {
        return;
    }
    const DWORD Options = reinterpret_cast<MeshGetDwordFn>(Vtable[MESH_GET_OPTIONS])(Mesh);
    const DWORD Fvf = reinterpret_cast<MeshGetDwordFn>(Vtable[MESH_GET_FVF])(Mesh);
    void* Clone = nullptr;
    const HRESULT Cloned = reinterpret_cast<MeshCloneFvfFn>(Vtable[MESH_CLONE_FVF])(Mesh, Options, Fvf, Current, &Clone);
    if (FAILED(Cloned) || !Clone) {
        if (g_migrationFailures++ == 0u) {
            AcBridge_DiagLogf("device rebuild: a mesh could not be moved to the new device (0x%08lX, options "
                              "0x%lX, FVF 0x%lX); it stops drawing", static_cast<unsigned long>(Cloned),
                              static_cast<unsigned long>(Options), static_cast<unsigned long>(Fvf));
        }
        return;
    }
    *static_cast<void**>(MeshBuffer) = Clone;
    reinterpret_cast<MeshReleaseFn>(Vtable[MESH_RELEASE])(Mesh);
    if (++g_migrated == 1u || (g_migrated % 1000u) == 0u) {
        AcBridge_DiagLogf("device rebuild: %u meshes moved to the new device", g_migrated);
    }
}

static void __cdecl OnRenderMeshSubset(void* MeshBuffer) {
    InterlockedIncrement(&g_activeDepth);
    const LONG ThreadId = static_cast<LONG>(GetCurrentThreadId());
    InterlockedExchange(&g_lastThreadId, ThreadId);
    const DWORD RenderThreadId = AcBridge_GetRenderThreadId();
    if (RenderThreadId != 0u && ThreadId != static_cast<LONG>(RenderThreadId)) {
        InterlockedExchange(&g_foreignThreadSeen, 1);
    }
    __try {
        MigrateMesh(MeshBuffer);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    InterlockedDecrement(&g_activeDepth);
}

// Prototype-agnostic: the detour reads only the MeshBuffer (the fifth stack argument) and leaves
// every register and the stack as it found them before jumping to the original.
__declspec(naked) static void RenderMeshSubsetDetour() {
    __asm {
        cmp  g_rebuildEpoch, 0
        je   original
        pushad
        pushfd
        mov  eax, [esp + 0x24 + 0x14]   // pushad (0x20) + pushfd (4) over the fifth argument
        push eax
        call OnRenderMeshSubset
        add  esp, 4
        popfd
        popad
    original:
        jmp  g_originalRenderMeshSubset
    }
}

bool AcBridge_InstallDeviceRebuild() {
    if (g_meshTarget) {
        return true;
    }
    const HMODULE Client = AcClientModule();
    if (!Client) {
        return false;
    }
    g_base = reinterpret_cast<uintptr_t>(Client);
    const AcRetailFunction* const Functions[] = {
        &KEYSTONE_RELEASE, &KEYSTONE_CREATE, &PURGE_RESOURCES, &SETUP_PRESENTATION,
        &RELEASE_D3D_RESOURCES, &GET_D3D_RESOURCES, &DISPLAY_MODE_CHANGE, &FLUSH_RESOURCES,
        &RENDER_MESH_SUBSET,
    };
    for (const AcRetailFunction* Function : Functions) {
        if (!MatchesSignature(*Function)) {
            AcBridge_DiagLogf("device rebuild unavailable: the function at RVA 0x%06X does not match "
                              "(prologue drift?)", Function->Rva);
            return false;
        }
    }
    void* const Target = reinterpret_cast<void*>(At(RENDER_MESH_SUBSET));
    if (MH_CreateHook(Target, reinterpret_cast<LPVOID>(&RenderMeshSubsetDetour),
                      &g_originalRenderMeshSubset) != MH_OK) {
        g_originalRenderMeshSubset = nullptr;
        return false;
    }
    if (MH_EnableHook(Target) != MH_OK) {
        MH_RemoveHook(Target);
        g_originalRenderMeshSubset = nullptr;
        return false;
    }
    g_meshTarget = Target;
    g_bReady = true;
    return true;
}

bool AcBridge_RemoveDeviceRebuild(DWORD renderThreadId) {
    if (!g_meshTarget) {
        return true;
    }
    const LONG LastThreadId = InterlockedCompareExchange(&g_lastThreadId, 0, 0);
    if (renderThreadId == 0u || InterlockedCompareExchange(&g_activeDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreignThreadSeen, 0, 0) != 0 ||
        (LastThreadId != 0 && LastThreadId != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    const MH_STATUS Removed = MH_RemoveHook(g_meshTarget);
    if (Removed != MH_OK && Removed != MH_ERROR_NOT_CREATED) {
        return false;
    }
    g_meshTarget = nullptr;
    g_originalRenderMeshSubset = nullptr;
    g_bReady = false;
    return true;
}
