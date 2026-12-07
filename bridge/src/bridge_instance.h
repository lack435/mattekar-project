// bridge_instance.h -- which bridge instance a client owns, so several clients can run on one
// machine (#4238). Shared by the injected bridge (dllmain.cpp) and MattekarHost (achost.cpp).
//
// An instance is claimed by creating the named mutex AC1Bridge.Instance.v<N>.<n>. Only its
// EXISTENCE matters (nobody waits on it): CreateMutex atomically reports ERROR_ALREADY_EXISTS
// when another handle is open, so two claimers can never both win, and Windows closes a
// claimer's handle when its process exits. The host claims one before it starts the client and
// hands it to the client and the UE game in AC_BRIDGE_INSTANCE_ENV; the bridge then opens the
// same name (already existing: that is expected) to keep it held for the client's lifetime. A
// bridge whose client has no such variable (the dev stack, a manual injection) claims the first
// free one itself. Either way the bridge writes the instance back into its own process's
// environment, so a reloaded bridge (rebuild_bridge) keeps the names its readers already know.
#pragma once

#include <windows.h>
#include <stdio.h>
#include <initializer_list>

#include "ac_bridge_protocol.h"

// The claim object's name for `instance` in `scope` ("Global" or "Local").
inline bool AcBridgeInstance_ClaimName(char* out, size_t capacity, const char* scope,
                                       unsigned instance) {
    return _snprintf_s(out, capacity, _TRUNCATE, "%s\\AC1Bridge.Instance.v%u.%u", scope,
                       static_cast<unsigned>(AC_BRIDGE_PROTOCOL_VERSION), instance) > 0;
}

// Opens (creating if needed) the claim object for `instance`, Global first and Local when the
// Global namespace is refused, like the shared section. *bOutExisted says whether another handle
// was already open. Null when neither namespace would create it.
inline HANDLE AcBridgeInstance_Open(unsigned instance, bool* bOutExisted) {
    *bOutExisted = false;
    for (const char* scope : {"Global", "Local"}) {
        char name[64];
        if (!AcBridgeInstance_ClaimName(name, sizeof(name), scope, instance)) {
            continue;
        }
        HANDLE claim = CreateMutexA(nullptr, FALSE, name);
        if (claim) {
            *bOutExisted = GetLastError() == ERROR_ALREADY_EXISTS;
            return claim;
        }
    }
    return nullptr;
}

// Claims the first instance at or above `first` that nobody holds. False when every one is taken
// (or none could be created); the outputs are left alone then.
inline bool AcBridgeInstance_ClaimFree(unsigned first, unsigned* outInstance, HANDLE* outClaim) {
    for (unsigned instance = first; instance < AC_BRIDGE_MAX_INSTANCES; ++instance) {
        bool bExisted = false;
        HANDLE claim = AcBridgeInstance_Open(instance, &bExisted);
        if (!claim) {
            continue;
        }
        if (bExisted) {
            CloseHandle(claim);
            continue;
        }
        *outInstance = instance;
        *outClaim = claim;
        return true;
    }
    return false;
}

// The instance AC_BRIDGE_INSTANCE_ENV names in this process's environment; false when it is
// absent or not a valid instance.
inline bool AcBridgeInstance_FromEnvironment(unsigned* outInstance) {
    char text[16] = {};
    const DWORD length = GetEnvironmentVariableA(AC_BRIDGE_INSTANCE_ENV, text, sizeof(text));
    if (length == 0u || length >= sizeof(text)) {
        return false;
    }
    return AcBridge_ParseInstance(text, outInstance) != 0;
}

// Writes `instance` into this process's environment (inherited by every child created after).
inline void AcBridgeInstance_SetEnvironment(unsigned instance) {
    char text[16] = {};
    _snprintf_s(text, sizeof(text), _TRUNCATE, "%u", instance);
    SetEnvironmentVariableA(AC_BRIDGE_INSTANCE_ENV, text);
}
