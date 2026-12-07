// palette_restore.cpp -- see palette_restore.h. Evidence (#3763, 2026-11-01, live): on Lack's
// 17 recolored parts every surface held a null palette while the part held its ObjDesc palette;
// a forced reset rebuilt them all from the base images' palettes (purple robe -> grey). Calling
// UsePalette(part, shiftPal) for every such part after RestoreLostResources brought them back.
#include "palette_restore.h"
#include "client_module.h"

#include <stdint.h>

#include "MinHook.h"
#include "diag_log.h"
#include "object_walk_internal.h"
#include "present_hook.h"

// acclient.exe (no ASLR; re/offsets/display-reset.md).
static const uint32_t RESTORE_LOST_RESOURCES_RVA = 0x46D80; // GraphicsResource::RestoreLostResources (cdecl, no args)
static const uint32_t USE_PALETTE_RVA = 0x10E9A0;           // CPhysicsPart::UsePalette (thiscall, Palette*; ret 4)
// mov eax,[0x8398CC] (resource count); push esi; xor esi,esi
static const uint8_t RESTORE_LOST_RESOURCES_SIG[] = {
    0xA1, 0xCC, 0x98, 0x83, 0x00, 0x56, 0x33, 0xF6,
};
// push ebx; mov ebx,[esp+8] (palette); test ebx,ebx; push esi; mov esi,ecx
static const uint8_t USE_PALETTE_SIG[] = {
    0x53, 0x8B, 0x5C, 0x24, 0x08, 0x85, 0xDB, 0x56, 0x8B, 0xF1,
};
// CPhysicsPart (CPhysicsPart::UsePalette's own reads): gfxobj array @ +0x20, its own surfaces
// @ +0xC4 (PART_SURFACES), shiftPal @ +0xD8. CGfxObj: surface count @ +0x34, shared array @ +0x38.
static const uint32_t PART_GFXOBJ_ARRAY = 0x20;
static const uint32_t PART_SHIFT_PALETTE = 0xD8;
static const uint32_t GFXOBJ_SURFACE_COUNT = 0x34;
static const uint32_t GFXOBJ_SHARED_SURFACES = 0x38;
// CSurface (CSurface::UsePalette's own test): DBObj maintainer @ +0x20, handler @ +0x5C. It
// stores the palette only on an unmaintained surface whose handler is palette-shift (2) or
// custom-DB (4, which it turns into 2).
static const uint32_t SURFACE_MAINTAINER = 0x20;
static const uint32_t SURFACE_HANDLER = 0x5C;
static const uint32_t SURFACE_HANDLER_PALSHIFT = 2;
static const uint32_t SURFACE_HANDLER_CUSTOMDB = 4;

using RestoreLostResourcesFn = bool(__cdecl*)();
using UsePaletteFn = int(__thiscall*)(void* Part, void* Palette);

static void* g_target = nullptr;
static RestoreLostResourcesFn g_original = nullptr;
static UsePaletteFn g_usePalette = nullptr;
static volatile LONG g_activeDepth = 0;
static volatile LONG g_lastThreadId = 0;
static volatile LONG g_foreignThreadSeen = 0;
static volatile LONG g_unattributedThreadId = 0;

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

// The palette a part needs back, or null. Only parts that already own their surfaces: a part
// still on its CGfxObj's shared array has no recolor applied, and UsePalette would copy them.
// UsePalette(part, part->shiftPal) releases the part's reference before taking the new one; the
// surfaces' references keep the palette alive across that, so at least one surface must be one
// CSurface::UsePalette stores it on.
static void* ReadPartPalette(uintptr_t Part) {
    using namespace ObjectWalkPrivate;
    __try {
        if (!Part) {
            return nullptr;
        }
        void* const Palette = *reinterpret_cast<void* const*>(Part + PART_SHIFT_PALETTE);
        const uintptr_t GfxArray = *reinterpret_cast<const uintptr_t*>(Part + PART_GFXOBJ_ARRAY);
        const uintptr_t Gfx = GfxArray ? *reinterpret_cast<const uintptr_t*>(GfxArray) : 0u;
        if (!Palette || !Gfx) {
            return nullptr;
        }
        const uintptr_t Surfaces = *reinterpret_cast<const uintptr_t*>(Part + PART_SURFACES);
        const uintptr_t Shared = *reinterpret_cast<const uintptr_t*>(Gfx + GFXOBJ_SHARED_SURFACES);
        const uint32_t SurfaceCount = *reinterpret_cast<const uint32_t*>(Gfx + GFXOBJ_SURFACE_COUNT);
        if (!Surfaces || Surfaces == Shared || SurfaceCount > MAX_SURFACES_PER_PART) {
            return nullptr;
        }
        for (uint32_t Index = 0u; Index < SurfaceCount; ++Index) {
            const uintptr_t Surface = reinterpret_cast<const uintptr_t*>(Surfaces)[Index];
            if (!Surface || *reinterpret_cast<void* const*>(Surface + SURFACE_MAINTAINER)) {
                continue;
            }
            const uint32_t Handler = *reinterpret_cast<const uint32_t*>(Surface + SURFACE_HANDLER);
            if (Handler == SURFACE_HANDLER_PALSHIFT || Handler == SURFACE_HANDLER_CUSTOMDB) {
                return Palette;
            }
        }
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The table's bucket array and size, or false when CObjectMaint is absent or unreadable.
static bool ReadObjectTable(uintptr_t*& OutBuckets, uint32_t& OutSize) {
    using namespace ObjectWalkPrivate;
    OutBuckets = nullptr;
    OutSize = 0u;
    __try {
        const uintptr_t Base = reinterpret_cast<uintptr_t>(AcClientModule());
        const uintptr_t ObjectMaint = Base ? *reinterpret_cast<const uintptr_t*>(Base + COBJECTMAINT_RVA) : 0u;
        if (!ObjectMaint) {
            return false;
        }
        const uintptr_t Table = ObjectMaint + OBJMAINT_TABLE;
        const uint32_t Size = *reinterpret_cast<const uint32_t*>(Table + HB_SIZE);
        if (Size == 0u || Size > 65536u || (Size & (Size - 1u)) != 0u ||
            *reinterpret_cast<const uint32_t*>(Table + HB_MASK) != Size - 1u) {
            return false;
        }
        OutBuckets = *reinterpret_cast<uintptr_t* const*>(Table + HB_BUCKETS);
        OutSize = Size;
        return OutBuckets != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The node after Node in its bucket and Node's parts, or false when the node is unreadable.
static bool ReadObjectNode(uintptr_t Node, uintptr_t& OutNext, uintptr_t& OutParts, uint32_t& OutPartCount) {
    using namespace ObjectWalkPrivate;
    OutNext = 0u;
    OutParts = 0u;
    OutPartCount = 0u;
    __try {
        OutNext = *reinterpret_cast<const uintptr_t*>(Node + N_NEXT);
        const uintptr_t PartArray = *reinterpret_cast<const uintptr_t*>(Node + P_PARTARRAY);
        if (PartArray) {
            OutPartCount = *reinterpret_cast<const uint32_t*>(PartArray + PA_NUM_PARTS);
            OutParts = *reinterpret_cast<const uintptr_t*>(PartArray + PA_PARTS);
            if (OutPartCount > MAX_PARTS_PER_OBJ || !OutParts) {
                OutPartCount = 0u;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static uintptr_t ReadPart(uintptr_t Parts, uint32_t Index) {
    __try {
        return reinterpret_cast<const uintptr_t*>(Parts)[Index];
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

// Only the reads are guarded: UsePalette moves palette references, which cannot be rolled back
// after a fault, so a fault inside it is not swallowed.
static void ReapplyPartPalettes() {
    uintptr_t* Buckets = nullptr;
    uint32_t Size = 0u;
    if (!g_usePalette || !ReadObjectTable(Buckets, Size)) {
        return;
    }
    uint32_t Objects = 0u;
    uint32_t Reapplied = 0u;
    uint32_t Refused = 0u;
    for (uint32_t Bucket = 0u; Bucket < Size; ++Bucket) {
        uintptr_t Node = 0u;
        __try {
            Node = Buckets[Bucket];
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return;
        }
        uint32_t Guard = 0u;
        while (Node && Guard++ < 2000u) {
            uintptr_t Next = 0u;
            uintptr_t Parts = 0u;
            uint32_t PartCount = 0u;
            if (!ReadObjectNode(Node, Next, Parts, PartCount)) {
                break;
            }
            bool bRecolored = false;
            for (uint32_t Index = 0u; Index < PartCount; ++Index) {
                const uintptr_t Part = ReadPart(Parts, Index);
                if (void* const Palette = ReadPartPalette(Part)) {
                    bRecolored = true;
                    if (g_usePalette(reinterpret_cast<void*>(Part), Palette) != 0) {
                        ++Reapplied;
                    } else {
                        ++Refused;
                    }
                }
            }
            Objects += bRecolored ? 1u : 0u;
            Node = Next;
        }
    }
    if (Reapplied != 0u || Refused != 0u) {
        AcBridge_DiagLogf("palette restore: graphics reset; re-applied %u part palettes on %u objects "
                          "(%u refused)", Reapplied, Objects, Refused);
    }
}

static bool __cdecl HookedRestoreLostResources() {
    EnterDetour();
    bool bResult = false;
    __try {
        bResult = g_original();
        ReapplyPartPalettes();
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

bool AcBridge_InstallPaletteRestore() {
    if (g_target) {
        return true;
    }
    HMODULE Client = AcClientModule();
    if (!Client) {
        return false;
    }
    uint8_t* const Base = reinterpret_cast<uint8_t*>(Client);
    uint8_t* const Target = Base + RESTORE_LOST_RESOURCES_RVA;
    uint8_t* const UsePalette = Base + USE_PALETTE_RVA;
    if (!MatchesSignature(Target, RESTORE_LOST_RESOURCES_SIG, sizeof(RESTORE_LOST_RESOURCES_SIG)) ||
        !MatchesSignature(UsePalette, USE_PALETTE_SIG, sizeof(USE_PALETTE_SIG))) {
        return false; // prologue drifted -> hook nothing
    }
    g_usePalette = reinterpret_cast<UsePaletteFn>(UsePalette);
    if (MH_CreateHook(Target, reinterpret_cast<LPVOID>(&HookedRestoreLostResources),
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
    return true;
}

bool AcBridge_RemovePaletteRestore(DWORD renderThreadId) {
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
    const MH_STATUS Removed = MH_RemoveHook(g_target);
    if (Removed != MH_OK && Removed != MH_ERROR_NOT_CREATED) {
        return false;
    }
    g_target = nullptr;
    g_original = nullptr;
    return true;
}
