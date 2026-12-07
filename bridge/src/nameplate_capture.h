#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

// Build the v128 nameplate roster (#2340) from this frame's world walk: objects[i] and its
// CPhysicsObj physicsNodes[i] for i < count, as GatherObjects left them. Called only on the
// client's render thread, after the walk and before the shared-frame publish window. Out is
// fully rewritten (frame_index excepted: the publisher stamps it); out of world, or when the
// client's globals do not validate, it is an empty roster without AC_NAMEPLATE_FRAME_VALID.
void AcBridge_CaptureNameplates(uintptr_t moduleBase, const uintptr_t* physicsNodes,
    const AcObject* objects, uint32_t count, bool inWorld, AcNameplateFrame* out);
