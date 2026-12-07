// client_lighting_phase.cpp -- see client_lighting_phase.h. Direct port of
// re/tools/frida/client_lighting_phase.js; the RVAs and struct offsets are the
// same live-verified values. Unlike the probe, restore applies in a single call
// (the client rebuilds the real state on its next LScape::UseTime tick); the
// probe's extra confirm frame existed only for its async success message.
#include "client_lighting_phase.h"

#include <windows.h>

namespace {
    // acclient.exe globals / offsets (module-relative; acclient has no ASLR).
    const uint32_t GAMETIME_RVA     = 0x4EE9C8; // CGameTime* global
    const uint32_t CUR_TIME_RVA     = 0x4379A8; // double global (current client time)
    const uint32_t REGION_RVA       = 0x44247C; // CRegionDesc* global
    const uint32_t SMARTBOX_RVA     = 0x43DA58; // SmartBox* global
    const uint32_t NEXT_UPDATE_RVA  = 0x442798; // double: next GameTime update deadline
    const uint32_t NEXT_LIGHT_RVA   = 0x4427A0; // double: next lighting update deadline
    const uint32_t DAYLIGHT_MODE_RVA= 0x4427A8; // u8: 0 immediate, 1 interpolate
    const uint32_t SB_LSCAPE_OFF    = 176;      // SmartBox -> LScape*
    const uint32_t GT_DAYLENGTH_OFF = 0x0C;     // CGameTime.dayLength (float)
    const uint32_t GT_OFFSET_A_OFF  = 0x78;     // CGameTime time offsets (double)
    const uint32_t GT_OFFSET_B_OFF  = 0x80;     // (double)
    const uint32_t GT_ORIGIN_OFF    = 0x50;     // CGameTime.timeOfDayBegin (double)
    const uint32_t GT_ORIGIN2_OFF   = 0x58;     // (double)

    const uint32_t GETLIGHTING_RVA  = 0xFF440;  // CRegionDesc::GetLighting (thiscall)
    const uint32_t SETDAYLIGHT_RVA  = 0x105F30; // LScape::SetDayLight (thiscall)

    typedef void (__thiscall* SetDayLightFn)(void* lscape, float level, uint32_t ambient,
                                             float* direction, uint32_t sun);

    // Call CRegionDesc::GetLighting (this=region) through an explicit ESP save/restore.
    // Its retail prototype is only empirically known from the Frida probe, and Frida's
    // NativeFunction saves ESP around every call -- so any stack-cleanup mismatch was
    // invisible there. A direct __thiscall call does NOT save ESP, so a wrong callee
    // cleanup corrupts our frame and control never returns (the apply ran -- the sun
    // moved -- but the caller stack was wrecked). Pushing the args by hand and forcing
    // ESP back after the call makes this immune to the exact cleanup, whatever it is.
    static int SafeGetLighting(uintptr_t fn, void* region, float phase, float* level,
                               uint32_t* ambient, float* direction, uint32_t* sun) {
        int outVal = 0;
        volatile uint32_t savedEsp = 0; // EBP-relative local: a thiscall callee may clobber
                                        // EAX/ECX/EDX, so ESP must be saved in memory, not a
                                        // scratch register, or the restore reads garbage.
        __asm {
            mov  savedEsp, esp   // save caller ESP to the frame-relative local
            push sun
            push direction
            push ambient
            push level
            push phase           // float arg: pushed as its 4-byte representation
            mov  ecx, region     // this
            call fn
            mov  esp, savedEsp   // restore ESP regardless of the callee's own cleanup
            mov  outVal, eax
        }
        return outVal;
    }

    template <class T> T ReadAt(uintptr_t addr) { return *reinterpret_cast<T*>(addr); }
    template <class T> void WriteAt(uintptr_t addr, T v) { *reinterpret_cast<T*>(addr) = v; }

    struct World { void* gameTime; void* region; void* lscape; };

    bool GetWorld(uintptr_t base, World* w) {
        void* gameTime = ReadAt<void*>(base + GAMETIME_RVA);
        void* region   = ReadAt<void*>(base + REGION_RVA);
        void* smartBox  = ReadAt<void*>(base + SMARTBOX_RVA);
        if (!gameTime || !region || !smartBox) return false;
        void* lscape = ReadAt<void*>(reinterpret_cast<uintptr_t>(smartBox) + SB_LSCAPE_OFF);
        if (!lscape) return false;
        w->gameTime = gameTime; w->region = region; w->lscape = lscape;
        return true;
    }

    void ForceRecompute(uintptr_t base) {
        WriteAt<double>(base + NEXT_UPDATE_RVA, 0.0);
        WriteAt<double>(base + NEXT_LIGHT_RVA, 0.0);
    }
}

bool AcBridge_ApplyClientLightingPhase(uintptr_t base, float phase) {
    if (!base) return false;
    if (!(phase >= 0.0f) || !(phase < 1.0f)) return false; // also rejects NaN
    bool ok = false;
    __try {
        World w;
        if (!GetWorld(base, &w)) return false;
        const uintptr_t gt = reinterpret_cast<uintptr_t>(w.gameTime);
        const float dayLength = ReadAt<float>(gt + GT_DAYLENGTH_OFF);
        const double effectiveNow = ReadAt<double>(base + CUR_TIME_RVA)
                                   + ReadAt<double>(gt + GT_OFFSET_A_OFF)
                                   + ReadAt<double>(gt + GT_OFFSET_B_OFF);
        WriteAt<double>(gt + GT_ORIGIN_OFF, effectiveNow - (double)phase * dayLength);
        WriteAt<double>(gt + GT_ORIGIN2_OFF, 0.0);
        ForceRecompute(base);

        float level = 0.0f; uint32_t ambient = 0; float direction[3] = {0,0,0}; uint32_t sun = 0;
        if (SafeGetLighting(base + GETLIGHTING_RVA, w.region, phase,
                            &level, &ambient, direction, &sun) != 1) return false;

        // Immediate mode: SetDayLight rebuilds composed object lights + terrain vertex
        // lighting now (interpolation mode ignores the direction).
        WriteAt<uint8_t>(base + DAYLIGHT_MODE_RVA, 0);
        SetDayLightFn setDayLight = reinterpret_cast<SetDayLightFn>(base + SETDAYLIGHT_RVA);
        setDayLight(w.lscape, level, ambient, direction, sun);
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}

bool AcBridge_RestoreClientLightingPhase(uintptr_t base) {
    if (!base) return false;
    bool ok = false;
    __try {
        World w;
        if (!GetWorld(base, &w)) return false;
        const uintptr_t gt = reinterpret_cast<uintptr_t>(w.gameTime);
        WriteAt<double>(gt + GT_ORIGIN_OFF, -1.0); // invalidate the temporary day origin
        WriteAt<double>(gt + GT_ORIGIN2_OFF, 0.0);
        ForceRecompute(base);
        WriteAt<uint8_t>(base + DAYLIGHT_MODE_RVA, 1); // back to interpolated day/night
        ok = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = false;
    }
    return ok;
}
