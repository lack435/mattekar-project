#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

#include <cstddef>

struct FAcNativeQueuedSoundScript
{
	uint32 Id = 0;
	double StartTime = 0.0;
	double EndTime = 0.0;
	std::size_t NextHook = 0;
};

struct FAcNativeDelayedSoundScript
{
	uint32 Id = 0;
	double ReadyTime = 0.0;
};

/** The sound scripts one object, or one local placement, is playing. */
struct FAcNativeScriptSoundQueue
{
	uint16 Instance = 0;
	uint32 DefaultSetupId = 0;
	TArray<FAcNativeQueuedSoundScript> Scripts;
	TArray<FAcNativeDelayedSoundScript> Calls;
};
