#pragma once

#include "HAL/Platform.h"

/**
 * The video memory Windows grants this process on the GPU the renderer draws with, and what the process uses of it
 * now: DXGI's local segment (QueryVideoMemoryInfo). The budget shrinks when other programs use the GPU, so it is what a
 * warning should compare against, not the card's size. Read straight from Windows, so it works in Shipping builds,
 * where the engine's own RHI memory stats are not kept (#4679).
 */
struct FAcVideoMemoryReading
{
	uint64 BudgetBytes = 0;
	uint64 UsageBytes = 0;
	bool IsValid() const { return BudgetBytes > 0; }
};

namespace AcVideoMemory
{
	/** Any thread: the reading now; invalid off Windows, before the renderer has picked its GPU, or when DXGI fails. */
	FAcVideoMemoryReading Read();
}
