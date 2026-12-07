// retail_camera.cpp -- see retail_camera.h. Prototyped in Frida first (2026-10-11): swapping
// set_viewer's Position* held the retail camera exactly on an outside pose for 10 s (raised and
// yawed; 30 m away in the next landblock), and the chase camera eased back within 1-2 s of the
// swap stopping; the scene projection's vertical FOV followed m_fGameFOV / (aspect - 0.1).
#include "retail_camera.h"
#include "client_module.h"

#include <string.h>

#include "MinHook.h"
#include "present_hook.h"
#include "retail_camera_policy.h"

// acclient.exe (no ASLR; re/offsets/camera.md "Viewer pose override").
static const uint32_t SET_VIEWER_RVA = 0x52C80;            // SmartBox::set_viewer @ 0x452C80
static const uint32_t UPDATE_VIEWER_RVA = 0x53D80;         // SmartBox::update_viewer @ 0x453D80
static const uint32_t ADJUST_POSITION_RVA = 0x112850;      // CPhysicsObj::AdjustPosition @ 0x512850
static const uint32_t CAMERA_SPHERE_RVA = 0x43DC14;        // the low point update_viewer passes it @ 0x83DC14
static const uint32_t SMARTBOX_VIEWER_CELL = 0x50;         // SmartBox.viewer_cell (CObjCell*)
static const uint32_t SMARTBOX_GLOBAL_RVA = 0x43DA58;      // SmartBox* @ 0x83DA58
static const uint32_t RENDER_DEVICE_GLOBAL_RVA = 0x470340; // RenderDevice* @ 0x870340
static const uint32_t POSITION_VTABLE_RVA = 0x397910;      // Position's vtable @ 0x797910
static const uint32_t SMARTBOX_GAME_FOV = 0xC0;            // SmartBox.m_fGameFOV
static const uint32_t SMARTBOX_PLAYER = 0xF8;              // SmartBox.player (CPhysicsObj*)
static const uint32_t PHYSICS_POSITION_CELL = 0x4C;        // CPhysicsObj.m_position.objcell_id
static const uint32_t RENDER_DEVICE_ASPECT = 0xA8;         // RenderDevice.m_ViewportAspectRatio
// sub esp,0Ch; push ebx; mov ebx,[esp+14h] (the Position*); mov eax,[ebx+4]; push ebp
static const uint8_t SET_VIEWER_SIG[] = {
    0x83, 0xEC, 0x0C, 0x53, 0x8B, 0x5C, 0x24, 0x14, 0x8B, 0x43, 0x04, 0x55,
};
// sub esp,174h; push ebx; push ebp; push esi; push edi
static const uint8_t UPDATE_VIEWER_SIG[] = {
    0x81, 0xEC, 0x74, 0x01, 0x00, 0x00,
};

// Position: vtable, objcell_id, Frame { quaternion w x y z, m_fl2gv[9], origin x y z }.
static const size_t POSITION_SIZE = 72;
static const size_t POSITION_CELL = 4;
static const size_t POSITION_ROTATION = 8;
static const size_t POSITION_MATRIX = 24;
static const size_t POSITION_ORIGIN = 60;

// __thiscall(SmartBox*, Position*, int also_sought), reached through __fastcall's ecx/edx.
using SetViewerFn = void(__fastcall*)(void* SmartBox, void* Edx, void* Position, int bAlsoSought);
// __thiscall(SmartBox*) with no stack arguments.
using UpdateViewerFn = void(__fastcall*)(void* SmartBox, void* Edx);
// __cdecl(Position* pos, Vector3* low_pt, CObjCell** out_cell, int dont_create_cells, int search_cells):
// update_viewer's two call sites push five arguments and clean 0x14 themselves (live disassembly).
using AdjustPositionFn = int(__cdecl*)(void* Position, const void* LowPoint, void** OutCell, int bDontCreateCells,
                                       int bSearchCells);

static void* g_target = nullptr;
static SetViewerFn g_original = nullptr;
static void* g_updateTarget = nullptr;
static UpdateViewerFn g_updateOriginal = nullptr;
static volatile LONG g_activeDepth = 0;
static volatile LONG g_lastThreadId = 0;
static volatile LONG g_foreignThreadSeen = 0;
static volatile LONG g_unattributedThreadId = 0;

// Main thread only (the tick and the detour both run on the client's single thread).
alignas(8) static uint8_t g_pose[POSITION_SIZE] = {};
// The request's own cell and origin, from which an indoor frame re-resolves the pose's cell.
static uint32_t g_requestCell = 0;
static float g_requestOrigin[3] = {};
// This update_viewer pass: skip the swap (an indoor pose in no cell) / whether set_viewer took it.
static bool g_bSkipSwap = false;
static bool g_bSwapped = false;
static volatile LONG g_holding = 0;
static uint32_t g_heldFrames = 0;
static bool g_bFovSaved = false;
static float g_savedFov = 0.0f;
static bool g_bHaveRequestSeq = false;
static uint32_t g_lastRequestSeq = 0;
static uint32_t g_lastChangeMs = 0;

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

static void __fastcall HookedSetViewer(void* SmartBox, void* Edx, void* Position, int bAlsoSought) {
    EnterDetour();
    __try {
        void* Effective = Position;
        // Only the frame's own camera: a teleport or reset (also_sought) lands on the player.
        if (bAlsoSought == 0 && !g_bSkipSwap && InterlockedCompareExchange(&g_holding, 0, 0) != 0) {
            Effective = g_pose;
            g_bSwapped = true;
            ++g_heldFrames;
        }
        if (SetViewerFn Original = g_original) {
            Original(SmartBox, Edx, Effective, bAlsoSought);
        }
    } __finally {
        InterlockedDecrement(&g_activeDepth);
    }
}

static uintptr_t ClientBase() {
    return reinterpret_cast<uintptr_t>(AcClientModule());
}

// The SmartBox, or 0 before the world exists.
static uintptr_t SmartBox(uintptr_t Base) {
    return Base ? *reinterpret_cast<const uint32_t*>(Base + SMARTBOX_GLOBAL_RVA) : 0u;
}

// Indoors, portal rendering starts from SmartBox.viewer_cell, which update_viewer takes from its own
// sweep. Resolve the cell holding the pose the way update_viewer does for an indoor player: the
// client's AdjustPosition, searching from the player's cell. The request's origin is local to its
// own landblock and a dungeon's cells may sit outside 0-192 m of theirs, so it is first moved into
// the player's landblock. On success the pose takes the resolved cell and origin; 0 when the point
// is in no cell (inside a wall).
static void* ResolveIndoorCell(uintptr_t Base, uintptr_t Box) {
    const uintptr_t Player = *reinterpret_cast<const uint32_t*>(Box + SMARTBOX_PLAYER);
    const uint32_t PlayerCell = Player ? *reinterpret_cast<const uint32_t*>(Player + PHYSICS_POSITION_CELL) : 0u;
    if ((PlayerCell & 0xFFFFu) < 0x100u) {
        return nullptr;
    }
    alignas(8) uint8_t Query[POSITION_SIZE];
    memcpy(Query, g_pose, sizeof(Query));
    float Origin[3] = {g_requestOrigin[0], g_requestOrigin[1], g_requestOrigin[2]};
    AcRetailCamera_ShiftToLandblock(g_requestCell, PlayerCell, Origin);
    memcpy(Query + POSITION_CELL, &PlayerCell, sizeof(PlayerCell));
    memcpy(Query + POSITION_ORIGIN, Origin, sizeof(Origin));
    void* Cell = nullptr;
    const AdjustPositionFn Adjust = reinterpret_cast<AdjustPositionFn>(Base + ADJUST_POSITION_RVA);
    if (!Adjust(Query, reinterpret_cast<const void*>(Base + CAMERA_SPHERE_RVA), &Cell, 0, 1) || !Cell) {
        return nullptr;
    }
    memcpy(g_pose + POSITION_CELL, Query + POSITION_CELL, sizeof(uint32_t));
    memcpy(g_pose + POSITION_ORIGIN, Query + POSITION_ORIGIN, 3 * sizeof(float));
    return Cell;
}

static void __fastcall HookedUpdateViewer(void* Box, void* Edx) {
    EnterDetour();
    __try {
        void* IndoorCell = nullptr;
        g_bSkipSwap = false;
        g_bSwapped = false;
        const uintptr_t BoxAddress = reinterpret_cast<uintptr_t>(Box);
        if (InterlockedCompareExchange(&g_holding, 0, 0) != 0) {
            const uintptr_t Base = ClientBase();
            const uintptr_t Player = *reinterpret_cast<const uint32_t*>(BoxAddress + SMARTBOX_PLAYER);
            const uint32_t PlayerCell = Player ? *reinterpret_cast<const uint32_t*>(Player + PHYSICS_POSITION_CELL) : 0u;
            if ((PlayerCell & 0xFFFFu) >= 0x100u) {
                __try {
                    IndoorCell = ResolveIndoorCell(Base, BoxAddress);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    IndoorCell = nullptr;
                }
                // A pose in no cell would render nothing: leave this frame to the client's camera.
                g_bSkipSwap = IndoorCell == nullptr;
            }
        }
        if (UpdateViewerFn Original = g_updateOriginal) {
            Original(Box, Edx);
        }
        // Only when this pass actually showed the pose (a failed sweep resets to the player instead).
        if (IndoorCell && g_bSwapped) {
            *reinterpret_cast<void**>(BoxAddress + SMARTBOX_VIEWER_CELL) = IndoorCell;
        }
        g_bSkipSwap = false;
    } __finally {
        InterlockedDecrement(&g_activeDepth);
    }
}

static void RestoreFov(uintptr_t Base) {
    if (!g_bFovSaved) {
        return;
    }
    g_bFovSaved = false;
    __try {
        if (const uintptr_t Box = SmartBox(Base)) {
            *reinterpret_cast<float*>(Box + SMARTBOX_GAME_FOV) = g_savedFov;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void Release(uintptr_t Base) {
    InterlockedExchange(&g_holding, 0);
    RestoreFov(Base);
}

static void BuildPose(uintptr_t Base, const AcRetailCameraRequest& Request) {
    float Rotation[4];
    AcRetailCamera_Normalize(Request.rotation, Rotation);
    float Matrix[9];
    AcRetailCamera_FrameMatrix(Rotation, Matrix);
    const uint32_t Vtable = static_cast<uint32_t>(Base + POSITION_VTABLE_RVA);
    memcpy(g_pose, &Vtable, sizeof(Vtable));
    memcpy(g_pose + POSITION_CELL, &Request.objcell_id, sizeof(Request.objcell_id));
    memcpy(g_pose + POSITION_ROTATION, Rotation, sizeof(Rotation));
    memcpy(g_pose + POSITION_MATRIX, Matrix, sizeof(Matrix));
    memcpy(g_pose + POSITION_ORIGIN, Request.origin, sizeof(Request.origin));
    g_requestCell = Request.objcell_id;
    memcpy(g_requestOrigin, Request.origin, sizeof(g_requestOrigin));
}

// Writes the FOV for the request: its vertical FOV converted, or the client's own when it asks
// for none. Main thread; RenderNormalMode reads the field on the next frame.
static void ApplyFov(uintptr_t Base, uintptr_t Box, float VerticalFov) {
    if (VerticalFov == 0.0f) {
        RestoreFov(Base);
        return;
    }
    __try {
        const uintptr_t Device = *reinterpret_cast<const uint32_t*>(Base + RENDER_DEVICE_GLOBAL_RVA);
        if (!Device) {
            return;
        }
        float GameFov = 0.0f;
        if (!AcRetailCamera_GameFov(VerticalFov, *reinterpret_cast<const float*>(Device + RENDER_DEVICE_ASPECT),
                                    &GameFov)) {
            return;
        }
        float* Field = reinterpret_cast<float*>(Box + SMARTBOX_GAME_FOV);
        if (!g_bFovSaved) {
            g_savedFov = *Field;
            g_bFovSaved = true;
        }
        *Field = GameFov;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// The indoor half: without it an indoor request is refused (REFUSED_INDOOR) and outdoors works on.
static void InstallUpdateViewerHook(uint8_t* Client) {
    uint8_t* Target = Client + UPDATE_VIEWER_RVA;
    __try {
        for (size_t Index = 0; Index < sizeof(UPDATE_VIEWER_SIG); ++Index) {
            if (Target[Index] != UPDATE_VIEWER_SIG[Index]) {
                return; // prologue drifted -> hook nothing
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (MH_CreateHook(Target, reinterpret_cast<LPVOID>(&HookedUpdateViewer),
                      reinterpret_cast<LPVOID*>(&g_updateOriginal)) != MH_OK) {
        g_updateOriginal = nullptr;
        return;
    }
    if (MH_EnableHook(Target) != MH_OK) {
        MH_RemoveHook(Target);
        g_updateOriginal = nullptr;
        return;
    }
    g_updateTarget = Target;
}

bool AcBridge_InstallRetailCameraHook() {
    if (g_target) {
        return true;
    }
    HMODULE Client = AcClientModule();
    if (!Client) {
        return false;
    }
    uint8_t* Target = reinterpret_cast<uint8_t*>(Client) + SET_VIEWER_RVA;
    __try {
        for (size_t Index = 0; Index < sizeof(SET_VIEWER_SIG); ++Index) {
            if (Target[Index] != SET_VIEWER_SIG[Index]) {
                return false; // prologue drifted -> hook nothing
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (MH_CreateHook(Target, reinterpret_cast<LPVOID>(&HookedSetViewer),
                      reinterpret_cast<LPVOID*>(&g_original)) != MH_OK) {
        g_original = nullptr;
        return false;
    }
    if (MH_EnableHook(Target) != MH_OK) {
        MH_RemoveHook(Target);
        g_original = nullptr;
        return false;
    }
    g_target = Target;
    InstallUpdateViewerHook(reinterpret_cast<uint8_t*>(Client));
    return true;
}

bool AcBridge_RemoveRetailCameraHook(DWORD RenderThreadId) {
    if (!g_target) {
        return true;
    }
    const LONG LastThreadId = InterlockedCompareExchange(&g_lastThreadId, 0, 0);
    const LONG UnattributedThreadId = InterlockedCompareExchange(&g_unattributedThreadId, 0, 0);
    if (RenderThreadId == 0u ||
        InterlockedCompareExchange(&g_activeDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreignThreadSeen, 0, 0) != 0 ||
        (UnattributedThreadId != 0 && UnattributedThreadId != static_cast<LONG>(RenderThreadId)) ||
        (LastThreadId != 0 && LastThreadId != static_cast<LONG>(RenderThreadId))) {
        return false;
    }
    // The eject release has already let go; a call that slips in before removal passes through.
    InterlockedExchange(&g_holding, 0);
    if (g_updateTarget) {
        const MH_STATUS UpdateRemoved = MH_RemoveHook(g_updateTarget);
        if (UpdateRemoved != MH_OK && UpdateRemoved != MH_ERROR_NOT_CREATED) {
            return false;
        }
        g_updateTarget = nullptr;
        g_updateOriginal = nullptr;
    }
    const MH_STATUS Removed = MH_RemoveHook(g_target);
    if (Removed != MH_OK && Removed != MH_ERROR_NOT_CREATED) {
        return false;
    }
    g_target = nullptr;
    g_original = nullptr;
    return true;
}

void AcBridge_RetailCameraTick(AcBridgeShared* Shared, bool bInWorld) {
    if (!Shared) {
        return;
    }
    AcRetailCameraRequest Request{};
    const uint32_t NowMs = GetTickCount();
    if (!AcBridge_ReadRetailCameraRequest(&Shared->retail_camera.request, &Request)) {
        // UE is mid-write: keep last frame's decision, unless the last coherent request is
        // already stale (a writer that died mid-write leaves the word odd for good).
        if (InterlockedCompareExchange(&g_holding, 0, 0) != 0 && AcRetailCamera_IsStale(NowMs, g_lastChangeMs)) {
            Release(ClientBase());
            AcBridge_WriteRetailCameraStatus(&Shared->retail_camera.status, AC_RETAIL_CAMERA_STATE_IDLE,
                                             g_lastRequestSeq, g_heldFrames);
        }
        return;
    }
    if (!g_bHaveRequestSeq || Request.seq != g_lastRequestSeq) {
        g_bHaveRequestSeq = true;
        g_lastRequestSeq = Request.seq;
        g_lastChangeMs = NowMs;
    }
    const uintptr_t Base = ClientBase();
    uintptr_t Box = 0u;
    bool bHavePlayer = false;
    bool bPlayerIndoors = false;
    __try {
        Box = SmartBox(Base);
        const uintptr_t Player = Box ? *reinterpret_cast<const uint32_t*>(Box + SMARTBOX_PLAYER) : 0u;
        if (Player) {
            const uint32_t PlayerCell = *reinterpret_cast<const uint32_t*>(Player + PHYSICS_POSITION_CELL);
            bHavePlayer = PlayerCell != 0u;
            bPlayerIndoors = (PlayerCell & 0xFFFFu) >= 0x100u;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        bHavePlayer = false;
    }
    const uint32_t State = AcRetailCamera_Decide(
        g_target != nullptr, bInWorld && bHavePlayer, (Request.flags & AC_RETAIL_CAMERA_ENABLED) != 0u,
        AcRetailCamera_IsStale(NowMs, g_lastChangeMs), bPlayerIndoors && !g_updateTarget,
        AcRetailCamera_IsValidPose(Request));
    if (State == AC_RETAIL_CAMERA_STATE_HOLDING) {
        BuildPose(Base, Request);
        ApplyFov(Base, Box, Request.vertical_fov);
        InterlockedExchange(&g_holding, 1);
    } else {
        Release(Base);
    }
    AcBridge_WriteRetailCameraStatus(&Shared->retail_camera.status, State, Request.seq, g_heldFrames);
}

void AcBridge_RestoreRetailCamera() {
    Release(ClientBase());
}
