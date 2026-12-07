#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Called on the native render thread after object/cursor gathering, before PublishBegin.
void AcBridge_GatherAnimationParts(const uintptr_t* owners, const AcObject* objects,
    uint32_t count, uint64_t frameIndex, AcAnimationPartFrame* out);

void AcBridge_GatherOriginalViewEntities(const uintptr_t* owners, const AcObject* objects,
    uint32_t count, uint64_t frameIndex, uint32_t localPlayer, const AcAttachmentFrame& attachments,
    AcOriginalViewEntityFrame& out, AcOriginalViewActorRoomFrame& outActorRooms);
