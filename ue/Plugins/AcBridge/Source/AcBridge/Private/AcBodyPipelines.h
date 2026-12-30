#pragma once

#include "HAL/Platform.h"

class UAcAssetLibrary;
class USkinnedMeshComponent;

/**
 * Compiles the pipelines creatures and characters draw with in the background, before they are first drawn.
 *
 * The engine asks for a skinned mesh's pipelines itself, but only once the mesh's data is marked ready, and only
 * loading an asset marks it. Ours are built at run time, so it never asks for any, and the frame that first draws a
 * body or its fade waits for each compile (#9445).
 *
 * These requests belong to the materials, not to the component: the engine holds a component's proxy back while its own
 * requests compile, which would blink a body on screen out when it starts to fade.
 */
namespace AcBodyPipelines
{
	/** Request what Body wears, and the masters every body and its fades share, for how Body's mesh is skinned. While other
	 *  pipelines are held back (FAcOtherPipelinesHold) the masters nobody wears yet wait with them (#9989). The first
	 *  call also asks for the joints of constructs (#9454). Call when a body gets its mesh,
	 *  and again when how it is skinned or what it wears changes before it is drawn. Each material is asked for once per kind of skinning; asking again is cheap. */
	void Request(USkinnedMeshComponent& Body, const UAcAssetLibrary* Assets);

	/** Request the rays and lava between the joints of constructs, once a run. While other pipelines are held back
	 *  (FAcOtherPipelinesHold) a body does not: the end of the hold does. */
	void RequestJoints();

	/** Ask again for what bodies wear, where the engine may have forgotten it (AcUtil::BoostWorldPipelines). */
	void AskAgainForWorn();

	/** How many of the requests for what bodies wear still compile, of every body: no component knows of them. */
	uint32 CountCompiling();

	/** The same for the masters nobody wore. Those that waited are held back no longer. */
	uint32 CountCompilingMasters();
}
