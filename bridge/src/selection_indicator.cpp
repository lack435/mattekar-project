// selection_indicator.cpp -- retail VividTargetIndicator mirror (protocol v97).
//
// Retail draws four corner markers around the selected object, or an arrow on the screen edge
// when it is off-screen, colored like its radar pip (re/offsets/selection-indicator.md). The
// presentation is UE's; this capture publishes the client-authored inputs retail decides it
// from, so UE never re-derives colors, eligibility, or bounds.

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <string.h>

#include "selection_indicator.h"

namespace {
    // VA = RVA + 0x400000 (no ASLR). Conventions verified by on-disk disassembly.
    const uint32_t SMARTBOX_RVA             = 0x43DA58; // SmartBox* global
    const uint32_t COBJECTMAINT_RVA         = 0x442ADC; // CObjectMaint* global
    const uint32_t CPLAYER_SYSTEM_RVA       = 0x47119C; // CPlayerSystem* global
    const uint32_t SELECTED_IID_RVA         = 0x471E54; // ACCWeenieObject selected iid
    const uint32_t GET_WEENIE_OBJECT_RVA    = 0x1583F0; // cdecl ACCWeenieObject*(uint iid)
    const uint32_t IS_OWNED_BY_PLAYER_RVA   = 0x18DF90; // thiscall int(ACCWeenieObject*)
    const uint32_t GET_BLIP_COLOR_RVA       = 0x0D9070; // cdecl RGBAColor*(RGBAColor*, uint iid)
    const uint32_t GET_OBJECT_RVA           = 0x108890; // thiscall CPhysicsObj*(CObjectMaint*, uint)
    const uint32_t GET_SELECTION_SPHERE_RVA = 0x10F510; // thiscall int(CPhysicsObj*, CSphere*)
    const uint32_t VIVID_TARGETING_RVA      = 0x1D3EE0; // thiscall bool(PlayerModule*)

    const uint32_t SMARTBOX_PLAYER_IID  = 0xF4;
    const uint32_t PLAYER_MODULE_OFFSET = 0x34; // CPlayerSystem::playerModule
    const uint32_t WEENIE_CURRENT_STATE = 0x68; // ACCWeenieObject::current_state
    const uint32_t IN_CONTAINER_STATE   = 2;

    struct RgbaColor { float r, g, b, a; };
    struct SelectionSphere { AcVec3 center; float radius; };

    typedef void* (__cdecl* GetWeenieObjectFn)(uint32_t);
    typedef int (__thiscall* IsOwnedByPlayerFn)(void*);
    typedef RgbaColor* (__cdecl* GetBlipColorFn)(RgbaColor*, uint32_t);
    typedef void* (__thiscall* GetObjectFn)(void*, uint32_t);
    typedef int (__thiscall* GetSelectionSphereFn)(void*, SelectionSphere*);
    typedef bool (__thiscall* VividTargetingFn)(void*);

    AcSelectionIndicator g_last{};
    bool g_everPublished = false;

    bool IsFinite(float Value) { return _finite(Value) != 0; }

    // Returns 1 with *Out gathered (possibly a valid snapshot without a target) or -1 on a
    // fault, which keeps the last published snapshot. POD-only locals so __try is legal.
    int Gather(uintptr_t Base, AcSelectionIndicator* Out) {
        __try {
            Out->flags = AC_SELECTION_INDICATOR_VALID;
            uint8_t* PlayerSystem = *reinterpret_cast<uint8_t**>(Base + CPLAYER_SYSTEM_RVA);
            if (PlayerSystem) {
                VividTargetingFn Vivid = reinterpret_cast<VividTargetingFn>(Base + VIVID_TARGETING_RVA);
                if (Vivid(PlayerSystem + PLAYER_MODULE_OFFSET)) {
                    Out->flags |= AC_SELECTION_INDICATOR_DISPLAY_ON;
                }
            }

            const uintptr_t SmartBox = *reinterpret_cast<uintptr_t*>(Base + SMARTBOX_RVA);
            void* ObjectMaint = *reinterpret_cast<void**>(Base + COBJECTMAINT_RVA);
            const uint32_t Target = *reinterpret_cast<uint32_t*>(Base + SELECTED_IID_RVA);
            if (!SmartBox || !ObjectMaint || !Target) return 1;

            // VividTargetIndicator::SetSelected: never the player, anything the player owns, or
            // anything inside a container.
            if (Target == *reinterpret_cast<uint32_t*>(SmartBox + SMARTBOX_PLAYER_IID)) return 1;
            GetWeenieObjectFn GetWeenie = reinterpret_cast<GetWeenieObjectFn>(Base + GET_WEENIE_OBJECT_RVA);
            uint8_t* Weenie = static_cast<uint8_t*>(GetWeenie(Target));
            if (!Weenie) return 1;
            IsOwnedByPlayerFn IsOwned = reinterpret_cast<IsOwnedByPlayerFn>(Base + IS_OWNED_BY_PLAYER_RVA);
            if (IsOwned(Weenie) ||
                *reinterpret_cast<uint32_t*>(Weenie + WEENIE_CURRENT_STATE) == IN_CONTAINER_STATE) {
                return 1;
            }

            // SmartBox::GetObjectBoundingBox anchors on the physics object; without one retail
            // reports ObjectNotFound and places nothing.
            GetObjectFn GetObject = reinterpret_cast<GetObjectFn>(Base + GET_OBJECT_RVA);
            void* Physics = GetObject(ObjectMaint, Target);
            if (!Physics) return 1;

            RgbaColor Color{};
            GetBlipColorFn GetBlipColor = reinterpret_cast<GetBlipColorFn>(Base + GET_BLIP_COLOR_RVA);
            GetBlipColor(&Color, Target);
            SelectionSphere Sphere{};
            GetSelectionSphereFn GetSphere =
                reinterpret_cast<GetSelectionSphereFn>(Base + GET_SELECTION_SPHERE_RVA);
            if (!GetSphere(Physics, &Sphere)) {
                // Retail's fallback when the setup has no selection sphere.
                Sphere.center.x = 0.0f;
                Sphere.center.y = 0.0f;
                Sphere.center.z = 0.1f;
                Sphere.radius = 0.1f;
            }
            if (!IsFinite(Color.r) || !IsFinite(Color.g) || !IsFinite(Color.b) ||
                !IsFinite(Color.a) || !IsFinite(Sphere.center.x) || !IsFinite(Sphere.center.y) ||
                !IsFinite(Sphere.center.z) || !IsFinite(Sphere.radius) || Sphere.radius < 0.0f) {
                return 1; // fail closed: a malformed target presents no indicator
            }

            Out->flags |= AC_SELECTION_INDICATOR_HAS_TARGET;
            Out->target_iid = Target;
            Out->color_rgba[0] = Color.r;
            Out->color_rgba[1] = Color.g;
            Out->color_rgba[2] = Color.b;
            Out->color_rgba[3] = Color.a;
            Out->sphere_center = Sphere.center;
            Out->sphere_radius = Sphere.radius;
            return 1;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return -1;
        }
    }

    // Publish iff the payload changed: seq doubles as the reader's dirty tick.
    void Publish(AcBridgeShared* Shared, const AcSelectionIndicator& Snapshot) {
        const size_t PayloadOffset = offsetof(AcSelectionIndicator, flags);
        if (g_everPublished &&
            memcmp(reinterpret_cast<const uint8_t*>(&Snapshot) + PayloadOffset,
                   reinterpret_cast<const uint8_t*>(&g_last) + PayloadOffset,
                   sizeof(AcSelectionIndicator) - PayloadOffset) == 0) {
            return;
        }
        AcSelectionIndicator* Dst = &Shared->selection_indicator;
        AcBridge_SelectionIndicatorBegin(Dst);
        memcpy(reinterpret_cast<uint8_t*>(Dst) + PayloadOffset,
               reinterpret_cast<const uint8_t*>(&Snapshot) + PayloadOffset,
               sizeof(AcSelectionIndicator) - PayloadOffset);
        AcBridge_SelectionIndicatorEnd(Dst);
        g_last = Snapshot;
        g_everPublished = true;
    }
}

void AcBridge_UpdateSelectionIndicator(AcBridgeShared* shared, uint32_t player_iid) {
    if (!shared) return;
    AcSelectionIndicator Snapshot{};
    if (player_iid != 0) {
        HMODULE Module = AcClientModule();
        if (!Module) return;
        if (Gather(reinterpret_cast<uintptr_t>(Module), &Snapshot) < 0) return;
    }
    Publish(shared, Snapshot); // player_iid == 0 publishes the INVALID (all-zero) snapshot
}
