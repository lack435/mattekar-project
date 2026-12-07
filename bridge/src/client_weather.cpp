// client_weather.cpp -- see client_weather.h. Prototyped in Frida first (2026-10-09): an
// onLeave write of 12 over SkyDesc::CalcPresentDayGroup's result held the group through
// ~200 calls/s on the main thread, the realized sky array dropped the rain PhysicsScript rows
// (0x33000428 / 0x3300042C / 0x33000453), and they returned within a frame of releasing it.
#include "client_weather.h"
#include "client_module.h"

#include "MinHook.h"
#include "client_weather_policy.h"
#include "present_hook.h"

// acclient.exe (no ASLR; re/offsets/weather.md).
static const uint32_t CALC_PRESENT_DAY_GROUP_RVA = 0x101990; // SkyDesc::CalcPresentDayGroup (thiscall, no args)
static const uint32_t REGION_DESC_RVA = 0x44247C;            // CRegionDesc* global
static const uint32_t REGION_SKY_INFO = 0x50;                // CRegionDesc.sky_info (SkyDesc*)
static const uint32_t SKY_PRESENT_DAY_GROUP = 0x00;          // SkyDesc.present_day_group
static const uint32_t SKY_DAY_GROUP_COUNT = 0x20;            // SkyDesc.day_groups.m_num
// push ecx; mov eax,[0x8EE9C8] (CGameTime*); test eax,eax; push esi; push edi; mov esi,ecx
static const uint8_t CALC_PRESENT_DAY_GROUP_SIG[] = {
    0x51, 0xA1, 0xC8, 0xE9, 0x8E, 0x00, 0x85, 0xC0, 0x56, 0x57, 0x8B, 0xF1,
};

using CalcPresentDayGroupFn = void(__fastcall*)(void* Sky, void* Edx);

static void* g_target = nullptr;
static CalcPresentDayGroupFn g_original = nullptr;
static volatile LONG g_pinnedGroup = static_cast<LONG>(AC_CLIENT_WEATHER_NO_PIN);
static volatile LONG g_lastComputedGroup = 0;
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

static void PinComputedGroup(void* Sky) {
    __try {
        uint32_t* Group = reinterpret_cast<uint32_t*>(reinterpret_cast<uintptr_t>(Sky) + SKY_PRESENT_DAY_GROUP);
        const uint32_t Count = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(Sky) + SKY_DAY_GROUP_COUNT);
        const uint32_t Computed = *Group;
        InterlockedExchange(&g_lastComputedGroup, static_cast<LONG>(Computed));
        const uint32_t Pinned = static_cast<uint32_t>(InterlockedCompareExchange(&g_pinnedGroup, 0, 0));
        const uint32_t Effective = AcClientWeather_EffectiveGroup(Pinned, Computed, Count);
        if (Effective != Computed) {
            *Group = Effective;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

static void __fastcall HookedCalcPresentDayGroup(void* Sky, void* Edx) {
    EnterDetour();
    __try {
        if (CalcPresentDayGroupFn Original = g_original) {
            Original(Sky, Edx);
        }
        if (Sky) {
            PinComputedGroup(Sky);
        }
    } __finally {
        InterlockedDecrement(&g_activeDepth);
    }
}

bool AcBridge_InstallClientWeatherHook() {
    if (g_target) {
        return true;
    }
    HMODULE Client = AcClientModule();
    if (!Client) {
        return false;
    }
    uint8_t* Target = reinterpret_cast<uint8_t*>(Client) + CALC_PRESENT_DAY_GROUP_RVA;
    __try {
        for (size_t Index = 0; Index < sizeof(CALC_PRESENT_DAY_GROUP_SIG); ++Index) {
            if (Target[Index] != CALC_PRESENT_DAY_GROUP_SIG[Index]) {
                return false; // prologue drifted -> hook nothing
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (MH_CreateHook(Target, reinterpret_cast<LPVOID>(&HookedCalcPresentDayGroup),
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

bool AcBridge_RemoveClientWeatherHook(DWORD renderThreadId) {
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
    // The client's next CalcPresentDayGroup runs unhooked and recomputes its own group.
    InterlockedExchange(&g_pinnedGroup, static_cast<LONG>(AC_CLIENT_WEATHER_NO_PIN));
    return true;
}

bool AcBridge_ApplyClientWeatherDayGroup(uintptr_t base, uint32_t group, AcClientWeatherApply* out) {
    if (out) {
        *out = AcClientWeatherApply{};
    }
    if (!base || !g_target) {
        return false;
    }
    __try {
        const uintptr_t Region = *reinterpret_cast<const uint32_t*>(base + REGION_DESC_RVA);
        if (!Region) {
            return false;
        }
        const uintptr_t Sky = *reinterpret_cast<const uint32_t*>(Region + REGION_SKY_INFO);
        if (!Sky) {
            return false;
        }
        const uint32_t Count = *reinterpret_cast<const uint32_t*>(Sky + SKY_DAY_GROUP_COUNT);
        uint32_t* Present = reinterpret_cast<uint32_t*>(Sky + SKY_PRESENT_DAY_GROUP);
        // Before the first hooked call the field still holds the client's own choice.
        const bool bPinnedBefore =
            static_cast<uint32_t>(InterlockedCompareExchange(&g_pinnedGroup, 0, 0)) != AC_CLIENT_WEATHER_NO_PIN;
        const uint32_t Computed = bPinnedBefore
            ? static_cast<uint32_t>(InterlockedCompareExchange(&g_lastComputedGroup, 0, 0))
            : *Present;
        if (out) {
            out->day_group_count = Count;
            out->computed_group = Computed;
        }
        if (!AcClientWeather_CanPin(group, Count)) {
            return false;
        }
        InterlockedExchange(&g_pinnedGroup, static_cast<LONG>(group));
        // Same thread as GameSky::UseTime: this frame's publish already sees the pinned group.
        *Present = group;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        InterlockedExchange(&g_pinnedGroup, static_cast<LONG>(AC_CLIENT_WEATHER_NO_PIN));
        return false;
    }
}

void AcBridge_RestoreClientWeather() {
    InterlockedExchange(&g_pinnedGroup, static_cast<LONG>(AC_CLIENT_WEATHER_NO_PIN));
}
