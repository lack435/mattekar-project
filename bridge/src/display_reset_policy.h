// display_reset_policy.h -- whether retail's device reset can run now (re/offsets/display-reset.md).
//
// Pure (no Win32) so bridge/tests can check it; HRESULTs travel as int32_t.
#pragma once

#include <stdint.h>

const int32_t AC_D3D_OK = 0;
const int32_t AC_D3DERR_DEVICENOTRESET = static_cast<int32_t>(0x88760869u);

const uint32_t AC_WTS_ACTIVE = 0u;            // WTS_CONNECTSTATE_CLASS WTSActive
const uint32_t AC_SESSION_SETTLE_MS = 3000u;  // connected at least this long before a reset

// Whether the session is attached to a display and has been for a moment. An RDP disconnect takes
// the session's display adapter away and every connect brings a new one, so through a reconnect
// cycle the device can answer "resettable" for a moment while Reset returns D3DERR_DEVICELOST
// until retail gives up (#3937: the fatal 0x69 dialog, 2 x ~10 s of DEVICELOST). Not active (a
// disconnect, a session being reconnected) or connected under AC_SESSION_SETTLE_MS: not settled.
// bKnown false (Windows did not say) counts as settled: the guard never holds what it cannot see.
inline bool AcSessionSettled(bool bKnown, uint32_t State, uint32_t ConnectedMs) {
    return !bKnown || (State == AC_WTS_ACTIVE && ConnectedMs >= AC_SESSION_SETTLE_MS);
}

// RenderDeviceD3D::ResetDevice can take a presentation only when the device is not lost --
// TestCooperativeLevel D3D_OK, or D3DERR_DEVICENOTRESET, which asks for exactly that reset -- the
// adapter's display mode answers, since SelectBufferFormats consumes that query unchecked, and the
// session is settled (AcSessionSettled). A reset outside that state spins in Reset for 20 s or
// reads garbage, then ends in retail's Game Error and exit(1). bQueried false means the display
// could not be asked: not ready either.
inline bool AcRendererCanReset(int32_t Cooperative, bool bQueried, int32_t DisplayMode,
                               bool bSessionSettled) {
    return bQueried && (Cooperative == AC_D3D_OK || Cooperative == AC_D3DERR_DEVICENOTRESET) &&
        DisplayMode >= 0 && bSessionSettled;
}

// A reset storm (#4934): with the session's display stack wedged, a device can read resettable,
// reset, and be lost again at the next Present, every frame for minutes (W680: a reset every
// ~200 ms for 9 minutes, the client at 5 fps). Each reset recreates every default-pool resource
// against a compositor that is not presenting. A run of AC_RESET_STORM_RUN resets, each within
// AC_RESET_STORM_GAP_MS of the one before, is a storm. From then on the lost-device poll is held
// between resets: the first hold is AC_RESET_STORM_FIRST_HOLD_MS, and it doubles after each reset
// up to AC_RESET_STORM_MAX_HOLD_MS. Holding is retail's own lost-device state (it keeps iterating
// and asks again next frame), so a held reset is only a later one. AC_RESET_STORM_QUIET_MS with no
// reset asked for (the device stayed healthy) ends the storm.
const uint32_t AC_RESET_STORM_GAP_MS = 1000u;
const uint32_t AC_RESET_STORM_RUN = 4u;
const uint32_t AC_RESET_STORM_FIRST_HOLD_MS = 500u;
const uint32_t AC_RESET_STORM_MAX_HOLD_MS = 4000u;
const uint32_t AC_RESET_STORM_QUIET_MS = 10000u;

struct AcResetPacer {
    bool bAsked = false;          // a reset has been asked for since the last quiet spell
    uint32_t LastAskTick = 0u;    // when the lost-device poll last asked
    uint32_t LastResetTick = 0u;  // when the last reset was let through
    uint32_t Run = 0u;            // resets in a row, each within AC_RESET_STORM_GAP_MS of the last
    uint32_t HoldMs = 0u;         // the hold between resets now; 0 while not in a storm
    // The storm so far, for its log lines.
    uint32_t StormStartTick = 0u;
    uint32_t StormLastResetTick = 0u;
    uint32_t StormResets = 0u;
    uint32_t StormHeld = 0u;
};

enum class EAcResetPace : uint8_t {
    Reset,         // let this reset run
    StormStarted,  // let it run; it completes a run of AC_RESET_STORM_RUN, so later ones are paced
    Hold,          // a storm is on and the hold since the last reset has not passed
};

// Whether the reset the lost-device poll asks for at Now (a GetTickCount value; wrap-safe) runs.
// Called only once every other check has let it through. bOutStormEnded is true when this ask
// comes after a quiet spell that ended a storm; Pacer's Storm* fields still hold that storm's
// numbers for the log (the next storm overwrites them).
inline EAcResetPace AcPaceReset(AcResetPacer& Pacer, uint32_t Now, bool& bOutStormEnded) {
    bOutStormEnded = false;
    if (Pacer.bAsked && Now - Pacer.LastAskTick >= AC_RESET_STORM_QUIET_MS) {
        bOutStormEnded = Pacer.HoldMs != 0u;
        Pacer.bAsked = false;
        Pacer.Run = 0u;
        Pacer.HoldMs = 0u;
    }
    const bool bResetBefore = Pacer.bAsked && Pacer.Run != 0u;
    Pacer.bAsked = true;
    Pacer.LastAskTick = Now;
    if (Pacer.HoldMs != 0u) {
        if (Now - Pacer.LastResetTick < Pacer.HoldMs) {
            ++Pacer.StormHeld;
            return EAcResetPace::Hold;
        }
        Pacer.LastResetTick = Now;
        Pacer.StormLastResetTick = Now;
        ++Pacer.StormResets;
        Pacer.HoldMs = Pacer.HoldMs >= AC_RESET_STORM_MAX_HOLD_MS / 2u ? AC_RESET_STORM_MAX_HOLD_MS
                                                                      : Pacer.HoldMs * 2u;
        return EAcResetPace::Reset;
    }
    Pacer.Run = bResetBefore && Now - Pacer.LastResetTick < AC_RESET_STORM_GAP_MS ? Pacer.Run + 1u : 1u;
    Pacer.LastResetTick = Now;
    if (Pacer.Run < AC_RESET_STORM_RUN) {
        return EAcResetPace::Reset;
    }
    Pacer.HoldMs = AC_RESET_STORM_FIRST_HOLD_MS;
    Pacer.StormStartTick = Now;
    Pacer.StormLastResetTick = Now;
    Pacer.StormResets = Pacer.Run;
    Pacer.StormHeld = 0u;
    return EAcResetPace::StormStarted;
}
