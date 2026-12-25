#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/IConsoleManager.h"

/**
 * Streamable delegates run inside their request, not the frame after, for the guard's lifetime: a test that waits for
 * a load within one frame would otherwise never hear that it finished.
 */
struct FNoStreamableDelegateDelay
{
	IConsoleVariable* Delay = IConsoleManager::Get().FindConsoleVariable(TEXT("s.StreamableDelegateDelayFrames"));
	int32 Previous = Delay ? Delay->GetInt() : 0;

	FNoStreamableDelegateDelay()
	{
		if (Delay)
		{
			Delay->Set(0, ECVF_SetByCode);
		}
	}
	~FNoStreamableDelegateDelay()
	{
		if (Delay)
		{
			Delay->Set(Previous, ECVF_SetByCode);
		}
	}
};

#endif
