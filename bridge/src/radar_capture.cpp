// radar_capture.cpp -- retail gmRadarUI semantic mirror (protocol v32).

#include <windows.h>
#include "client_module.h"
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "radar_capture.h"

namespace {
    const uint32_t RADAR_PRIMARY_VTABLE_RVA = 0x3BED30;
    const uint32_t RADAR_NOTICE_VTABLE_RVA  = 0x3BEA88;
    const uint32_t RADAR_QUALITY_VTABLE_RVA = 0x3BEA7C;
    const uint32_t SMARTBOX_RVA             = 0x43DA58;
    const uint32_t COBJECTMAINT_RVA         = 0x442ADC;
    const uint32_t CPLAYER_SYSTEM_RVA       = 0x47119C;
    const uint32_t CLIENT_UI_SYSTEM_RVA     = 0x471354;
    const uint32_t UI_RADAR_BLACKOUT        = 0x41;
    const uint32_t SELECTED_IID_RVA         = 0x471E54;
    const uint32_t GET_OBJECT_RVA           = 0x108890;
    const uint32_t GET_HEADING_RVA          = 0x112010;
    const uint32_t TO_PLAYER_RVA            = 0x052DE0;
    const uint32_t GET_OBJECT_NAME_RVA      = 0x18F510;
    const uint32_t INQ_PLAYER_COORDS_RVA    = 0x160E00;
    const uint32_t COORDS_ON_RADAR_RVA      = 0x1D40C0;

    const uint32_t RADAR_UI_SIZE      = 0x680;
    const uint32_t UI_NOTICE_VTABLE   = 0x5F8;
    const uint32_t UI_QUALITY_VTABLE  = 0x5FC;
    const uint32_t UI_RANGE           = 0x600;
    const uint32_t UI_INFOS           = 0x604;
    const uint32_t RADAR_INFO_SIZE    = 24;
    const uint32_t RI_OBJECT          = 0;
    const uint32_t RI_COLOR           = 4;
    const uint32_t RI_SHAPE           = 20;

    const uint32_t WEENIE_IID         = 0x08;
    const uint32_t WEENIE_RADAR_ENUM  = 0x108;
    const uint32_t PHYS_POSITION_CELL = 0x4C;
    const uint32_t PHYS_CELL          = 0x90;
    const uint32_t SMARTBOX_PLAYER_IID  = 0xF4;
    const uint32_t SMARTBOX_PLAYER_PHYS = 0xF8;
    const uint32_t PLAYER_MODULE_OFFSET = 0x34; // CPlayerSystem::playerModule.__base_1
    const uint32_t MAX_SOURCE_CONTACTS  = 1024;
    const DWORD    RESCAN_INTERVAL_MS   = 1000;

    typedef void* (__thiscall *GetObjectFn)(void*, uint32_t);
    typedef float (__thiscall *GetHeadingFn)(void*);
    typedef int (__thiscall *ToPlayerFn)(void*, void*, AcVec3*);
    typedef const char* (__thiscall *GetObjectNameFn)(void*, int, int);
    typedef bool (__thiscall *InqPlayerCoordsFn)(void*, double*, double*);
    typedef bool (__thiscall *CoordinatesOnRadarFn)(void*);

    uintptr_t g_radarUi = 0;
    DWORD g_lastScanTick = 0;

    bool IsReadableRange(uintptr_t Address, size_t Bytes) {
        if (!Address || !Bytes || Address + Bytes < Address) return false;
        MEMORY_BASIC_INFORMATION Mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(Address), &Mbi, sizeof(Mbi))) return false;
        if (Mbi.State != MEM_COMMIT || (Mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
        const uintptr_t End = reinterpret_cast<uintptr_t>(Mbi.BaseAddress) + Mbi.RegionSize;
        return Address + Bytes <= End;
    }

    bool IsWritablePrivate(const MEMORY_BASIC_INFORMATION& Mbi) {
        if (Mbi.State != MEM_COMMIT || Mbi.Type != MEM_PRIVATE) return false;
        if (Mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
        const DWORD Protect = Mbi.Protect & 0xFFu;
        return Protect == PAGE_READWRITE || Protect == PAGE_WRITECOPY ||
               Protect == PAGE_EXECUTE_READWRITE || Protect == PAGE_EXECUTE_WRITECOPY;
    }

    bool ValidateRadarUi(uintptr_t Ui, uintptr_t Base) {
        __try {
            if (!IsReadableRange(Ui, RADAR_UI_SIZE)) return false;
            if (*reinterpret_cast<uintptr_t*>(Ui) != Base + RADAR_PRIMARY_VTABLE_RVA) return false;
            if (*reinterpret_cast<uintptr_t*>(Ui + UI_NOTICE_VTABLE) !=
                Base + RADAR_NOTICE_VTABLE_RVA) return false;
            if (*reinterpret_cast<uintptr_t*>(Ui + UI_QUALITY_VTABLE) !=
                Base + RADAR_QUALITY_VTABLE_RVA) return false;

            const float Range = *reinterpret_cast<float*>(Ui + UI_RANGE);
            const uintptr_t Infos = Ui + UI_INFOS;
            const uintptr_t Data = *reinterpret_cast<uintptr_t*>(Infos);
            const uint32_t CapacityWord = *reinterpret_cast<uint32_t*>(Infos + 4);
            const uint32_t Count = *reinterpret_cast<uint32_t*>(Infos + 8);
            const uint32_t Capacity = CapacityWord & 0x7FFFFFFFu;
            if (!_finite(Range) || Range < 1.0f || Range > 500.0f) return false;
            if (Count > MAX_SOURCE_CONTACTS || Capacity < Count) return false;
            return Count == 0 || IsReadableRange(Data, (size_t)Count * RADAR_INFO_SIZE);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    uintptr_t FindRadarUi(uintptr_t Base) {
        SYSTEM_INFO Si{};
        GetSystemInfo(&Si);
        uintptr_t Cursor = reinterpret_cast<uintptr_t>(Si.lpMinimumApplicationAddress);
        const uintptr_t Limit = reinterpret_cast<uintptr_t>(Si.lpMaximumApplicationAddress);
        const uintptr_t Expected = Base + RADAR_PRIMARY_VTABLE_RVA;
        uintptr_t Match = 0;
        uint32_t Matches = 0;

        while (Cursor < Limit) {
            MEMORY_BASIC_INFORMATION Mbi{};
            if (!VirtualQuery(reinterpret_cast<const void*>(Cursor), &Mbi, sizeof(Mbi))) break;
            const uintptr_t Region = reinterpret_cast<uintptr_t>(Mbi.BaseAddress);
            const uintptr_t Next = Region + Mbi.RegionSize;
            if (Next <= Cursor) break;
            if (IsWritablePrivate(Mbi) && Mbi.RegionSize >= sizeof(uintptr_t)) {
                __try {
                    uintptr_t P = (Region + sizeof(uintptr_t) - 1) & ~(sizeof(uintptr_t) - 1);
                    const uintptr_t End = Next - sizeof(uintptr_t) + 1;
                    for (; P < End; P += sizeof(uintptr_t)) {
                        if (*reinterpret_cast<uintptr_t*>(P) == Expected &&
                            ValidateRadarUi(P, Base)) {
                            Match = P;
                            if (++Matches > 1) return 0;
                        }
                    }
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    // A region changed protection during the scan; skip it.
                }
            }
            Cursor = Next;
        }
        return Matches == 1 ? Match : 0;
    }

    uintptr_t EnsureRadarUi(uintptr_t Base) {
        if (g_radarUi && ValidateRadarUi(g_radarUi, Base)) return g_radarUi;
        g_radarUi = 0;
        const DWORD Now = GetTickCount();
        if (g_lastScanTick && Now - g_lastScanTick < RESCAN_INTERVAL_MS) return 0;
        g_lastScanTick = Now;
        g_radarUi = FindRadarUi(Base);
        return g_radarUi;
    }

    void CopyName(GetObjectNameFn GetName, void* Weenie, char* Out) {
        Out[0] = 0;
        const char* Src = GetName(Weenie, 0, 0);
        if (!Src) return;
        uint32_t I = 0;
        for (; I < AC_RADAR_NAME_MAX - 1; ++I) {
            const char C = Src[I];
            if (!C) break;
            Out[I] = C;
        }
        Out[I] = 0;
    }

    void CaptureCoordinates(uintptr_t Base, AcRadarFrame* Out) {
        __try {
            void* PlayerSystem = *reinterpret_cast<void**>(Base + CPLAYER_SYSTEM_RVA);
            if (!PlayerSystem ||
                !IsReadableRange(reinterpret_cast<uintptr_t>(PlayerSystem),
                                 PLAYER_MODULE_OFFSET + 4)) {
                return;
            }
            CoordinatesOnRadarFn CoordinatesOnRadar = reinterpret_cast<CoordinatesOnRadarFn>(
                Base + COORDS_ON_RADAR_RVA);
            if (!CoordinatesOnRadar(
                    reinterpret_cast<uint8_t*>(PlayerSystem) + PLAYER_MODULE_OFFSET)) {
                return;
            }

            Out->flags |= AC_RADAR_COORDINATES_ENABLED;
            double EastWest = 0.0;
            double NorthSouth = 0.0;
            InqPlayerCoordsFn InqPlayerCoords = reinterpret_cast<InqPlayerCoordsFn>(
                Base + INQ_PLAYER_COORDS_RVA);
            if (InqPlayerCoords(PlayerSystem, &EastWest, &NorthSouth) &&
                _finite(EastWest) && _finite(NorthSouth)) {
                Out->coordinate_east_west = static_cast<float>(EastWest);
                Out->coordinate_north_south = static_cast<float>(NorthSouth);
                Out->flags |= AC_RADAR_COORDINATES_VALID;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            // Coordinates are an optional retail presentation setting. A bad client call must
            // fail this readout closed without invalidating the independently captured radar.
            Out->flags &= ~(AC_RADAR_COORDINATES_ENABLED | AC_RADAR_COORDINATES_VALID);
            Out->coordinate_east_west = 0.0f;
            Out->coordinate_north_south = 0.0f;
        }
    }

    bool GatherRadar(uintptr_t Base, uintptr_t Ui, AcRadarFrame* Out) {
        __try {
            if (!ValidateRadarUi(Ui, Base)) return false;
            void* SmartBox = *reinterpret_cast<void**>(Base + SMARTBOX_RVA);
            void* ObjectMaint = *reinterpret_cast<void**>(Base + COBJECTMAINT_RVA);
            if (!SmartBox || !ObjectMaint ||
                !IsReadableRange(reinterpret_cast<uintptr_t>(SmartBox), SMARTBOX_PLAYER_PHYS + 4)) {
                return false;
            }

            void* PlayerPhys = *reinterpret_cast<void**>(
                reinterpret_cast<uintptr_t>(SmartBox) + SMARTBOX_PLAYER_PHYS);
            if (!PlayerPhys ||
                !IsReadableRange(reinterpret_cast<uintptr_t>(PlayerPhys), PHYS_CELL + 4)) return false;

            GetObjectFn GetObject = reinterpret_cast<GetObjectFn>(Base + GET_OBJECT_RVA);
            GetHeadingFn GetHeading = reinterpret_cast<GetHeadingFn>(Base + GET_HEADING_RVA);
            ToPlayerFn ToPlayer = reinterpret_cast<ToPlayerFn>(Base + TO_PLAYER_RVA);
            GetObjectNameFn GetName = reinterpret_cast<GetObjectNameFn>(Base + GET_OBJECT_NAME_RVA);

            const float Range = *reinterpret_cast<float*>(Ui + UI_RANGE);
            const float Heading = GetHeading(PlayerPhys);
            if (!_finite(Range) || !_finite(Heading)) return false;
            const float VisibleRange = Range - 1.0f;
            const float VisibleRangeSq = VisibleRange * VisibleRange;
            const uintptr_t Infos = Ui + UI_INFOS;
            const uintptr_t Data = *reinterpret_cast<uintptr_t*>(Infos);
            const uint32_t Count = *reinterpret_cast<uint32_t*>(Infos + 8);
            const uint32_t Selected = *reinterpret_cast<uint32_t*>(Base + SELECTED_IID_RVA);

            Out->player_object_id = *reinterpret_cast<uint32_t*>(
                reinterpret_cast<uintptr_t>(SmartBox) + SMARTBOX_PLAYER_IID);
            Out->source_count = Count;
            Out->range = Range;
            Out->heading_degrees = Heading;

            // Retail gmRadarUI::UpdateCoordinates first checks the player option, then calls
            // CPlayerSystem::InqPlayerCoords and formats NS before EW with one decimal. Mirror
            // the client-returned values instead of reconstructing them from UE world space.
            CaptureCoordinates(Base, Out);

            // The client switches this byte in CPlayerSystem::Handle_Admin_Environs.
            const uintptr_t ClientUi = *reinterpret_cast<const uintptr_t*>(Base + CLIENT_UI_SYSTEM_RVA);
            if (IsReadableRange(ClientUi, UI_RADAR_BLACKOUT + 1) &&
                    *reinterpret_cast<const uint8_t*>(ClientUi + UI_RADAR_BLACKOUT) == 1u) {
                Out->flags |= AC_RADAR_BLANK_BLIPS;
            }

            uint32_t Published = 0;
            for (uint32_t I = 0; I < Count; ++I) {
                const uintptr_t Info = Data + (size_t)I * RADAR_INFO_SIZE;
                void* Weenie = *reinterpret_cast<void**>(Info + RI_OBJECT);
                if (!Weenie || !IsReadableRange(reinterpret_cast<uintptr_t>(Weenie),
                                                 WEENIE_RADAR_ENUM + 4)) continue;
                const uint32_t Iid = *reinterpret_cast<uint32_t*>(
                    reinterpret_cast<uintptr_t>(Weenie) + WEENIE_IID);
                void* Phys = GetObject(ObjectMaint, Iid);
                if (!Phys || !IsReadableRange(reinterpret_cast<uintptr_t>(Phys), PHYS_CELL + 4)) continue;
                if (!*reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(Phys) + PHYS_CELL) ||
                    !*reinterpret_cast<uint32_t*>(
                        reinterpret_cast<uintptr_t>(Phys) + PHYS_POSITION_CELL)) continue;

                AcVec3 Relative{};
                if (!ToPlayer(SmartBox, Phys, &Relative) ||
                    !_finite(Relative.x) || !_finite(Relative.y) || !_finite(Relative.z)) continue;
                if (Relative.x * Relative.x + Relative.y * Relative.y >= VisibleRangeSq) continue;
                if (Published >= AC_BRIDGE_MAX_RADAR_CONTACTS) {
                    Out->flags |= AC_RADAR_TRUNCATED;
                    continue;
                }

                AcRadarContact* Contact = &Out->contacts[Published++];
                Contact->object_id = Iid;
                Contact->shape = *reinterpret_cast<uint32_t*>(Info + RI_SHAPE);
                Contact->radar_behavior = *reinterpret_cast<uint32_t*>(
                    reinterpret_cast<uintptr_t>(Weenie) + WEENIE_RADAR_ENUM);
                Contact->flags = Iid == Selected ? AC_RADAR_CONTACT_SELECTED : 0;
                Contact->relative = Relative;
                const float* Color = reinterpret_cast<float*>(Info + RI_COLOR);
                for (uint32_t C = 0; C < 4; ++C) {
                    if (!_finite(Color[C])) return false;
                    Contact->color_rgba[C] = Color[C];
                }
                CopyName(GetName, Weenie, Contact->name);
            }
            Out->contact_count = Published;
            Out->flags |= AC_RADAR_VALID;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }
}

void AcBridge_CaptureRadar(AcRadarFrame* Out) {
    if (!Out) return;
    memset(Out, 0, sizeof(*Out));
    HMODULE Module = AcClientModule();
    if (!Module) return;
    const uintptr_t Base = reinterpret_cast<uintptr_t>(Module);
    const uintptr_t Ui = EnsureRadarUi(Base);
    if (!Ui || !GatherRadar(Base, Ui, Out)) {
        g_radarUi = 0;
        memset(Out, 0, sizeof(*Out));
    }
}
