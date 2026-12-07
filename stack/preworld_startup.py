"""Bounded startup wait before the developer launcher attaches the bridge."""

import time


STALL_SECONDS = 15.0
STALL_ERROR_PREFIX = "pre-world stall:"


def wait_for_startup(observe, deadline):
    """Wait for readiness or 15 continuous seconds awaiting the cookie confirmation."""
    pending_since = None
    while True:
        phase, player = observe()
        now = time.monotonic()
        if phase in ("ready", "disconnected", "exited", "in-world"):
            return phase, player
        if phase == "cookie-pending":
            if pending_since is None:
                pending_since = now
            elif now - pending_since >= STALL_SECONDS:
                return "stalled", None
        else:
            pending_since = None
        if now >= deadline:
            return "timeout", None
        time.sleep(min(0.25, deadline - now))
