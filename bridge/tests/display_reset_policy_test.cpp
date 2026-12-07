#include <cassert>
#include <cstdint>

#include "display_reset_policy.h"

static EAcResetPace Ask(AcResetPacer& Pacer, uint32_t Now) {
    bool bEnded = true;
    const EAcResetPace Pace = AcPaceReset(Pacer, Now, bEnded);
    assert(!bEnded);
    return Pace;
}

// The W680 storm (#4934): the lost-device poll asks every frame, and a reset that runs is lost again
// at once. Starts at Start, so a start near the tick counter's wrap checks the arithmetic too.
static void TestStorm(uint32_t Start) {
    AcResetPacer Pacer;
    uint32_t Now = Start;
    for (uint32_t Index = 1u; Index < AC_RESET_STORM_RUN; ++Index, Now += 200u) {
        assert(Ask(Pacer, Now) == EAcResetPace::Reset);
    }
    assert(Ask(Pacer, Now) == EAcResetPace::StormStarted);
    assert(Pacer.StormStartTick == Now && Pacer.StormResets == AC_RESET_STORM_RUN);
    // Paced: held until the hold since the last reset has passed, then one reset and a longer hold.
    uint32_t LastReset = Now;
    uint32_t Hold = AC_RESET_STORM_FIRST_HOLD_MS;
    for (int Cycle = 0; Cycle < 6; ++Cycle) {
        for (Now += 50u; Now - LastReset < Hold; Now += 50u) {
            assert(Ask(Pacer, Now) == EAcResetPace::Hold);
        }
        assert(Ask(Pacer, Now) == EAcResetPace::Reset);
        LastReset = Now;
        Hold = Hold * 2u > AC_RESET_STORM_MAX_HOLD_MS ? AC_RESET_STORM_MAX_HOLD_MS : Hold * 2u;
    }
    assert(Pacer.HoldMs == AC_RESET_STORM_MAX_HOLD_MS);
    assert(Pacer.StormResets == AC_RESET_STORM_RUN + 6u && Pacer.StormHeld > 0u);
    // The device stays healthy (no ask) for the quiet spell: the storm ends at the next ask, which
    // runs at once and starts counting afresh.
    const uint32_t StormStart = Pacer.StormStartTick;
    Now += AC_RESET_STORM_QUIET_MS;
    bool bEnded = false;
    assert(AcPaceReset(Pacer, Now, bEnded) == EAcResetPace::Reset);
    // The ended storm's numbers survive this ask's own reset, for its log line.
    assert(bEnded && Pacer.StormStartTick == StormStart && Pacer.StormLastResetTick == LastReset);
    assert(Pacer.HoldMs == 0u);
    assert(Ask(Pacer, Now + 200u) == EAcResetPace::Reset);
}

static void TestResetPacer() {
    // World entry and logoff reset a couple of times close together: never held.
    AcResetPacer Pacer;
    assert(Ask(Pacer, 1000u) == EAcResetPace::Reset);
    assert(Ask(Pacer, 1300u) == EAcResetPace::Reset);
    // Resets more than the run gap apart are separate losses, however many there are.
    for (uint32_t Now = 5000u; Now < 60000u; Now += AC_RESET_STORM_GAP_MS) {
        assert(Ask(Pacer, Now) == EAcResetPace::Reset);
    }
    // A run broken by a gap starts again from one.
    AcResetPacer Broken;
    for (uint32_t Index = 1u; Index < AC_RESET_STORM_RUN; ++Index) {
        assert(Ask(Broken, Index * 100u) == EAcResetPace::Reset);
    }
    assert(Ask(Broken, 5000u) == EAcResetPace::Reset);
    assert(Ask(Broken, 5100u) == EAcResetPace::Reset);

    TestStorm(100000u);
    TestStorm(0xFFFFFF00u);
}

int main() {
    const int32_t DeviceLost = static_cast<int32_t>(0x88760868u);    // D3DERR_DEVICELOST
    const int32_t InvalidCall = static_cast<int32_t>(0x8876086Cu);   // D3DERR_INVALIDCALL
    const int32_t Fail = static_cast<int32_t>(0x80004005u);          // E_FAIL (no adapter)

    // A working device, and one that asks for the reset.
    assert(AcRendererCanReset(AC_D3D_OK, true, AC_D3D_OK, true));
    assert(AcRendererCanReset(AC_D3DERR_DEVICENOTRESET, true, AC_D3D_OK, true));
    // A device lost to an RDP connect or disconnect: Reset would spin, then fail.
    assert(!AcRendererCanReset(DeviceLost, true, AC_D3D_OK, true));
    // A sleeping display or a session with no adapter: the mode query fails.
    assert(!AcRendererCanReset(AC_D3D_OK, true, InvalidCall, true));
    assert(!AcRendererCanReset(AC_D3DERR_DEVICENOTRESET, true, Fail, true));
    // The display could not be asked.
    assert(!AcRendererCanReset(AC_D3D_OK, false, AC_D3D_OK, true));

    // #3937: mid RDP reconnect the device can answer "resettable" while Reset stays DEVICELOST.
    assert(!AcRendererCanReset(AC_D3DERR_DEVICENOTRESET, true, AC_D3D_OK, false));
    const uint32_t Disconnected = 4u;  // WTSDisconnected
    const uint32_t Connected = 1u;     // WTSConnected: connecting, not yet active
    // A session disconnected long after its last connect is still not settled: the connect time
    // alone does not say whether it is attached now.
    assert(!AcSessionSettled(true, Disconnected, 600000u));
    assert(!AcSessionSettled(true, Connected, 600000u));
    // Just reconnected: wait for it to settle; then reset.
    assert(!AcSessionSettled(true, AC_WTS_ACTIVE, AC_SESSION_SETTLE_MS - 1u));
    assert(AcSessionSettled(true, AC_WTS_ACTIVE, AC_SESSION_SETTLE_MS));
    // A console session, connected since logon.
    assert(AcSessionSettled(true, AC_WTS_ACTIVE, 0xFFFFFFFFu));
    // Windows did not say: never hold what cannot be seen.
    assert(AcSessionSettled(false, Disconnected, 0u));

    TestResetPacer();
    return 0;
}
