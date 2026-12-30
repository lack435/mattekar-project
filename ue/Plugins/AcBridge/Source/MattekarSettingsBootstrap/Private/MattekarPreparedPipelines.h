#pragma once

#include "Containers/UnrealString.h"
#include "HAL/Platform.h"

/**
 * #10366: the engine prepares a pipeline ahead, lets go of it once it is compiled, and counts on the driver's cache to
 * have it at the first draw. AMD's driver can compile it all over again there, and the frame waits: up to 1.7 s. On AMD
 * the game can therefore keep what it prepared (D3D12.PSOPrecache.KeepLowLevel). Nothing frees it again, about 0.4 GB
 * of system and of video memory after 38 stops in 14 minutes, so for now only test builds do it, and only with more than 8 GB of
 * video memory. #10379 has the condition for beta and the engine change that would free it.
 */
namespace MattekarPreparedPipelines
{
	/**
	 * Whether the game turns the switch on (bOutTurnOn), and why or why not, as the log says it. A value from the
	 * player's ini or command line (bSetByPlayer) is always left as it is.
	 */
	const TCHAR* Decide(bool bSetByPlayer, uint32 VendorId, int64 DedicatedVideoMemory, const FString& Channel, bool& bOutTurnOn);
}
