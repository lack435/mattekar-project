#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"

struct FAcNativeTitleSnapshot
{
	uint32 PlayerId = 0;
	uint32 DisplayTitleId = 0;
	TArray<uint32> TitleIds;
};
