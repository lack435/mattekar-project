#pragma once

#include "AcCore/AcEnchantmentRegistry.h"
#include "AcCore/AcPlayerDescription.h"
#include "HAL/Platform.h"

/** An owned copy of the native player's character-sheet inputs. */
struct FAcNativeCharacterData
{
	uint32 PlayerId = 0;
	AcCore::FPlayerDescriptionQualities Qualities;
	AcCore::FEnchantmentRegistry Enchantments;
};

struct FAcNativeCharacterAdvanceRequest
{
	uint64 RequestId = 0;
	uint32 SessionEpoch = 0;
	uint32 PlayerId = 0;
	uint32 Revision = 0;
	uint32 Operation = 0;
	uint32 TargetId = 0;
	uint32 Cost = 0;
};

struct FAcNativeCharacterAdvanceResult
{
	FAcNativeCharacterAdvanceRequest Request;
	uint32 Sequence = 0;
	uint32 Revision = 0;
	uint32 State = 0;
	uint32 Error = 0;
};
