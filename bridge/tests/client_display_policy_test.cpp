#include <cassert>
#include <cstdint>

#include "client_display_policy.h"

static void AssertFitOnScreen(uint32_t ViewWidth, uint32_t ViewHeight, uint32_t ScreenWidth,
                              uint32_t ScreenHeight, uint32_t Width, uint32_t Height) {
    const AcClientDisplaySize Size =
        AcClientDisplay_Fit(ViewWidth, ViewHeight, ScreenWidth, ScreenHeight);
    assert(Size.width == Width);
    assert(Size.height == Height);
}

// On a 4K screen only the transports bound the size.
static void AssertFit(uint32_t ViewWidth, uint32_t ViewHeight, uint32_t Width, uint32_t Height) {
    AssertFitOnScreen(ViewWidth, ViewHeight, 3840u, 2160u, Width, Height);
}

static AcClientDisplayState InWorldNeedingChange() {
    AcClientDisplayState State = {};
    State.target = AcClientDisplaySize{1920u, 804u};
    State.target_stable_ms = AC_CLIENT_DISPLAY_SETTLE_MS;
    State.in_world = 1;
    State.engine_started = 1;
    State.current = AcClientDisplaySize{1024u, 768u};
    return State;
}

int main() {
    // The ceiling is the smaller of the two full-frame transports.
    assert(AC_CLIENT_DISPLAY_MAX_W == 1920u);
    assert(AC_CLIENT_DISPLAY_MAX_H == 1080u);

    // A viewport the transports carry is matched exactly.
    AssertFit(1920u, 1080u, 1920u, 1080u);
    AssertFit(1496u, 732u, 1496u, 732u);
    AssertFit(1024u, 768u, 1024u, 768u);
    // Larger viewports keep their aspect inside the ceiling: 4K halves, ultrawide and 16:10
    // are bound by width and height respectively.
    AssertFit(3840u, 2160u, 1920u, 1080u);
    AssertFit(2560u, 1440u, 1920u, 1080u);
    AssertFit(3440u, 1440u, 1920u, 804u);
    AssertFit(2560u, 1600u, 1728u, 1080u);
    // Below retail's 800x600 floor the size grows with its aspect.
    AssertFit(640u, 480u, 800u, 600u);
    AssertFit(1000u, 500u, 1200u, 600u);
    // An aspect too extreme for both bounds keeps the ceiling and the floor.
    AssertFit(5120u, 1440u, 1920u, 600u);
    AssertFit(400u, 1000u, 800u, 1080u);
    // No request.
    AssertFit(0u, 1080u, 0u, 0u);
    AssertFit(1920u, 0u, 0u, 0u);

    // The client refuses a windowed backbuffer larger than the screen it measures (DPI-virtualized:
    // a 1080p display at 125% reads 1536x864), so the screen is part of the ceiling.
    AssertFitOnScreen(1920u, 1080u, 1536u, 864u, 1536u, 864u);
    AssertFitOnScreen(1496u, 732u, 1536u, 864u, 1496u, 732u);
    AssertFitOnScreen(3440u, 1440u, 2560u, 1080u, 1920u, 804u);
    // Never past the screen, even below retail's floor.
    AssertFitOnScreen(640u, 480u, 800u, 480u, 800u, 480u);
    // An unknown screen is no request.
    AssertFitOnScreen(1920u, 1080u, 0u, 0u, 0u, 0u);

    // In world with a settled request the client is forced.
    AcClientDisplayState State = InWorldNeedingChange();
    assert(AcClientDisplay_ShouldApply(&State));
    // Re-entering the world clears the client's force flag (gmGamePlayUI restores the player's
    // preference); the bridge applies its size again.
    State.forced = 0u;
    State.forced_size = State.target;
    assert(AcClientDisplay_ShouldApply(&State));
    // A resize replaces any bridge-forced size: the flag, not this bridge's memory, says who
    // forced it, so a size forced by a bridge ejected before this one (a hot-swap) is replaced
    // too -- even 800x600, the size retail forces itself.
    State.forced = AC_CLIENT_DISPLAY_FORCE_BRIDGE;
    State.forced_size = AcClientDisplaySize{1920u, 1080u};
    assert(AcClientDisplay_ShouldApply(&State));
    State.forced_size = AcClientDisplaySize{800u, 600u};
    assert(AcClientDisplay_ShouldApply(&State));

    // Nothing to do, or not now.
    State = InWorldNeedingChange();
    State.current = State.target;
    assert(!AcClientDisplay_ShouldApply(&State));
    State = InWorldNeedingChange();
    State.target = AcClientDisplaySize{0u, 0u};
    assert(!AcClientDisplay_ShouldApply(&State));
    State = InWorldNeedingChange();
    State.in_world = 0;
    assert(!AcClientDisplay_ShouldApply(&State));
    State = InWorldNeedingChange();
    State.original_view_requested = 1;
    assert(!AcClientDisplay_ShouldApply(&State));
    State = InWorldNeedingChange();
    State.engine_started = 0;
    assert(!AcClientDisplay_ShouldApply(&State));
    // A window drag waits for the size to settle.
    State = InWorldNeedingChange();
    State.target_stable_ms = AC_CLIENT_DISPLAY_SETTLE_MS - 1u;
    assert(!AcClientDisplay_ShouldApply(&State));
    // The device refused the forced size: one reset per target, not one per tick.
    State = InWorldNeedingChange();
    State.forced = AC_CLIENT_DISPLAY_FORCE_BRIDGE;
    State.forced_size = State.target;
    assert(!AcClientDisplay_ShouldApply(&State));
    // The session is ending: the client forced character select's 800x600 itself (flag 1).
    State = InWorldNeedingChange();
    State.forced = 1u;
    State.forced_size = AcClientDisplaySize{800u, 600u};
    assert(!AcClientDisplay_ShouldApply(&State));
    assert(!AcClientDisplay_ShouldApply(nullptr));
    return 0;
}
