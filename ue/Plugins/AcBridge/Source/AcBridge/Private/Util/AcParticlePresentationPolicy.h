#pragma once

#include "HAL/Platform.h"

namespace AcUtil
{
	/** The settlement marker's oversized halo is omitted by the modern particle renderer.
	 *  Match both identities: other emitters and other owners keep their native appearance. */
	inline bool IsSettlementMarkerGlow(uint32 SetupId, uint32 EmitterInfoId)
	{
		return SetupId == 0x02000BA5u && EmitterInfoId == 0x32000659u;
	}
}
