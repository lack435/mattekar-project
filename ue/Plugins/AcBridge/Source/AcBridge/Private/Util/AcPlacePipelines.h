#pragma once

#include "Async/TaskGraphInterfaces.h"
#include "Util/AcConsoleVariableOverride.h"

class USceneComponent;
class UWorld;

namespace AcUtil
{
	/**
	 * How much of World still waits for pipelines the graphics driver compiles; those go before every other. The engine's
	 * own count (PipelineStateCache::NumActivePrecacheRequests) takes in the whole process: on a new driver cache three
	 * quarters of it is nothing World draws, and a place that waited for it was ready long before (#9672).
	 *
	 * Takes in World's components, and what we ask for ourselves because no component does: bodies (AcBodyPipelines), water,
	 * far terrain, horizon and canyon cliffs. Not the engine's own passes. Looks only while anything compiles at all. Game thread only.
	 * OutCompiling: one of those components, for the log; left as it is when none of them waits.
	 */
	uint32 BoostWorldPipelines(const UWorld& World, const USceneComponent** OutCompiling = nullptr);

	/** The material a component draws with, or what it is, for the log. */
	FString DescribeCompiling(const USceneComponent* Component);

	/** The same for a character scene, which also waits for what the first view has still to ask for, once its materials
	 *  have loaded: the engine knows nothing of those. Portal space does not wait for them. */
	uint32 BoostScenePipelines(const UWorld& World, const USceneComponent** OutCompiling = nullptr);

	/** While FAcOtherPipelinesHold holds the rest back on the way into World, what World itself draws goes on compiling. */
	void KeepWorldFromHold(const UWorld& World);

	/** How many of Pipelines still compile; forgets the others. */
	uint32 CountCompiling(FGraphEventArray& Pipelines);
}

/**
 * Lets the driver compile, for a while, only what something on screen waits for (#9672): what a place, a body or a part of
 * portal space draws with. On a new driver cache the engine asks for thousands of pipelines for later, and they take the
 * threads a place needs (#9989). They stay in the queue, and go on once nothing waits. Game thread only.
 */
class FAcOtherPipelinesHold final
{
public:
	~FAcOtherPipelinesHold() { Release(); }

	/** Asked every frame. bPlaceAwaited: the player waits for a place to stand; one that never does holds the rest back
	 *  only so long. bEnters: a character is on the way into the world, until portal space has had time for its first draw. */
	void Update(bool bPlaceAwaited, bool bEnters, double NowSeconds);
	void Release();

	/** Whether a hold is on. */
	static bool IsHeld();

private:
	FAcConsoleVariableOverride Threshold;
	/** Since when a place is awaited; 0 while none is. */
	double PlaceSeconds = 0.0;
	double EnterSeconds = 0.0;
	double EnteredSeconds = 0.0;
};
