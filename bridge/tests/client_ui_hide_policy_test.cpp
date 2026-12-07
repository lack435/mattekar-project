#include <cassert>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "client_ui_hide_policy.h"

int main() {
    // Nothing asked: the byte is the client's.
    AcClientUiHideState State = {};
    assert(AcClientUiHide_Step(&State, 0, 1u) == -1);
    assert(State.applied == 0u);

    // Asked: clear it once, then leave it while it stays clear.
    assert(AcClientUiHide_Step(&State, 1, 1u) == 0);
    assert(State.applied == 1u && State.saved == 1u);
    assert(AcClientUiHide_Step(&State, 1, 0u) == -1);
    // The client turned it back on while hidden: clear it again, still restoring its first value.
    assert(AcClientUiHide_Step(&State, 1, 1u) == 0);
    assert(State.saved == 1u);

    // Released: the client's value comes back once.
    assert(AcClientUiHide_Step(&State, 0, 0u) == 1);
    assert(State.applied == 0u);
    assert(AcClientUiHide_Step(&State, 0, 1u) == -1);

    // A client that already had its UI off keeps it off, and nothing is restored over it.
    State = {};
    assert(AcClientUiHide_Step(&State, 1, 0u) == -1);
    assert(State.applied == 1u && State.saved == 0u);
    assert(AcClientUiHide_Step(&State, 0, 0u) == -1);

    // A value the client set while the bridge held it is kept on release.
    State = {};
    assert(AcClientUiHide_Step(&State, 1, 1u) == 0);
    assert(AcClientUiHide_Step(&State, 0, 2u) == -1);
    assert(State.applied == 0u);

    // UE's control flags: the hide rides only on a live request.
    assert(AcBridge_LegacyControlFlags(0, 1, 7u, 1) == AC_LEGACY_CONTROL_NONE);
    assert(AcBridge_LegacyControlFlags(1, 0, 7u, 1) == AC_LEGACY_CONTROL_CONSUMER_READY);
    assert(AcBridge_LegacyControlFlags(1, 1, 0u, 1) == AC_LEGACY_CONTROL_CONSUMER_READY);
    assert(AcBridge_LegacyControlFlags(1, 1, 7u, 0) ==
           (AC_LEGACY_CONTROL_CONSUMER_READY | AC_LEGACY_CONTROL_REQUESTED));
    assert(AcBridge_LegacyControlFlags(1, 1, 7u, 1) ==
           (AC_LEGACY_CONTROL_CONSUMER_READY | AC_LEGACY_CONTROL_REQUESTED |
            AC_LEGACY_CONTROL_HIDE_CLIENT_UI));
    return 0;
}
