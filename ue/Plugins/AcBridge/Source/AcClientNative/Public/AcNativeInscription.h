#pragma once

#include "AcCore/AcInscription.h"
#include "HAL/Platform.h"

struct FAcNativeInscriptionCommand
{
	uint32 PlayerId = 0;
	uint32 ItemId = 0;
	uint32 AppraisalGeneration = 0;
	uint32 Sequence = 0;
	std::string Text;
};

struct FAcNativeInscriptionResult
{
	uint32 Sequence = 0;
	uint32 ItemId = 0;
	uint32 Result = 0;
	uint32 Refusal = 0;
};
