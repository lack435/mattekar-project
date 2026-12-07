#include <cassert>
#include <cstdint>

#include "overlay_capture_policy.h"

int main() {
    const uint32_t Active = AC_OVERLAY_CAPTURE_ACTIVE_PERIOD_MS;
    const uint32_t Idle = AC_OVERLAY_CAPTURE_IDLE_PERIOD_MS;
    const uint32_t Hold = AC_OVERLAY_CAPTURE_ACTIVE_HOLD_MS;
    static_assert(AC_OVERLAY_CAPTURE_ACTIVE_PERIOD_MS < AC_OVERLAY_CAPTURE_IDLE_PERIOD_MS,
                  "idle must be the slower rate");

    // The first frame after install captures at once, whatever the clocks say.
    assert(AcOverlayCaptureDue(false, false, 0u, 0xFFFFFFFFu));
    assert(AcOverlayCaptureDue(true, false, 0u, 0xFFFFFFFFu));

    // Active (a recent change or input): the full rate.
    assert(!AcOverlayCaptureDue(false, true, Active - 1u, 0u));
    assert(AcOverlayCaptureDue(false, true, Active, 0u));
    assert(AcOverlayCaptureDue(false, true, Active, Hold - 1u));
    // In WORLD_SKIP the draw cadence is the capture cadence: every drawn frame is read back,
    // even one that lands a tick early on the coarse clock.
    assert(AcOverlayCaptureDue(true, true, Active - 16u, 0u));

    // Idle (the hold has run out): only every idle period, in either mode.
    assert(!AcOverlayCaptureDue(false, true, Active, Hold));
    assert(!AcOverlayCaptureDue(true, true, Idle - 1u, Hold));
    assert(AcOverlayCaptureDue(true, true, Idle, Hold));
    assert(AcOverlayCaptureDue(false, true, Idle, 0xFFFFFFFFu));

    // Forwarded mouse and keyboard count as input; other window traffic does not.
    assert(AcOverlayInputMessage(0x0200u)); // WM_MOUSEMOVE
    assert(AcOverlayInputMessage(0x0201u)); // WM_LBUTTONDOWN
    assert(AcOverlayInputMessage(0x020Au)); // WM_MOUSEWHEEL
    assert(AcOverlayInputMessage(0x0100u)); // WM_KEYDOWN
    assert(AcOverlayInputMessage(0x0102u)); // WM_CHAR
    assert(!AcOverlayInputMessage(0x000Fu)); // WM_PAINT
    assert(!AcOverlayInputMessage(0x0113u)); // WM_TIMER
    assert(!AcOverlayInputMessage(0x001Cu)); // WM_ACTIVATEAPP
    return 0;
}
