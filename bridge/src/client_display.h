// client_display.h -- force the in-world client resolution to UE's viewport aspect (#2836).
#pragma once

#include "ac_bridge_protocol.h"

// Main thread, between frames (HookedFrameSleep): a resolution change resets the client's D3D
// device through Device::ChangePresentation, which must never run inside a scene. Reads UE's
// AcClientDisplayRequest and, per client_display_policy.h, calls the client's own
// Device::ForceDisplayResolution. Hooks nothing; an unrecognized client build is left alone.
//
// Ejecting the bridge leaves the forced size in place: the override is not persisted, the
// next bridge re-applies the same rule, and the client drops it itself when the session ends
// (character select) or the world is re-entered (the player's preference returns).
void AcBridge_ClientDisplayTick(AcBridgeShared* shared, bool in_world,
                                bool original_view_requested);
