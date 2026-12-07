#pragma once

#include "HAL/Platform.h"

class AActor;
struct FAcCoherentPresentationFrameV1;

/** Whether ac.CreaturePilot can bind an object now and, if not, why (#4385). */
enum class EAcCreaturePilotTarget : uint8
{
	Ready,
	/** No coherent in-world presentation frame yet (PIE is still starting). */
	WorldNotStreamed,
	/** The current frame has no such object: not streamed in yet, gone, or a wrong id. */
	NotInFrame,
	/** The object is in the world but the mirror has not spawned it yet. */
	NotMirrored,
	/** Mirrored as something other than a skeletal actor (not a creature). */
	NotSkeletal,
	/** A skeletal actor whose Local runtime mesh is not built yet. */
	MeshNotBuilt,
};

/** Frame is the current presentation frame (null before the first); Mirrored is the mirror's actor for ObjectId. */
EAcCreaturePilotTarget AcClassifyCreaturePilotTarget(const FAcCoherentPresentationFrameV1* Frame, uint32 ObjectId,
	const AActor* Mirrored);
