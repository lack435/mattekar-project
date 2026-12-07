// Shared file-local helpers for the UAcEffectsDomain translation units (AcObjectMirrorEffects.cpp and
// AcObjectMirrorEffectsEvents.cpp): the tracked-emitter cap and the part-attachment bone resolver, used
// by both the emitter-attach path and the event consumers. Split out so the event consumers can live in
// their own TU. Behavior is unchanged.
#pragma once
#include "CoreMinimal.h"
class USkeletalMeshComponent;
namespace AcEffectsDomainPrivate
{
	constexpr int32 MaxTrackedEffectEmitters = 1024;
	FName ResolvePartAttachmentBone(const USkeletalMeshComponent* Mesh, int32 PartIndex);
}
