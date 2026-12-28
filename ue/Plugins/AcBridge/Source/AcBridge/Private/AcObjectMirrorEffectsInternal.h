// Shared file-local helpers for the UAcEffectsDomain translation units (AcObjectMirrorEffects.cpp and
// AcObjectMirrorEffectsEvents.cpp): the tracked-emitter cap, the part-attachment bone resolver and the setup
// emitters' mount, used by both the emitter-attach path and the event consumers. Split out so the event
// consumers can live in their own TU.
#pragma once
#include "CoreMinimal.h"
class AActor;
class USceneComponent;
class USkeletalMeshComponent;
struct FAcEmitterSpec;
namespace AcEffectsDomainPrivate
{
	constexpr int32 MaxTrackedEffectEmitters = 1024;
	FName ResolvePartAttachmentBone(const USkeletalMeshComponent* Mesh, int32 PartIndex);

	/** What a setup's own emitter hangs from. */
	struct FAcSetupEmitterMount
	{
		USceneComponent* Parent = nullptr;
		/** The posed part's bone, or none when it hangs from the actor's root. */
		FName Bone = NAME_None;
		/** The part's frame under Parent: the resting one from the root, nothing under the part's own bone. */
		FTransform PartRelative = FTransform::Identity;
	};
	/** Retail hangs an emitter from the part its hook names, so it follows the body's pose: an Empyrean's eye glow stays
	 *  on the eyes as the head turns (#10017). An actor with no bone for that part takes the resting frame. */
	FAcSetupEmitterMount ResolveSetupEmitterMount(AActor& Actor, const FAcEmitterSpec& Spec);
}
