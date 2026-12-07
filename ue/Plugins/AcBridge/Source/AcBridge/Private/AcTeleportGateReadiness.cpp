#include "AcTeleportGate.h"
#include "AcBiomeDressingDomain.h"
#include "AcBridgeLog.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDomainProfile.h"
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"

bool UAcTeleportGate::AreDestinationAssetsReady()
{
	const bool bLandblockReady = Streamer && DestLandblock != 0 &&
		Streamer->IsLandblockRealized(DestLandblock, bDestIndoors, DestCellId);
	const bool bWindowReady = Streamer && Streamer->IsPortalBulkComplete(DestLandblock);
	const bool bObjectsReady = Mirror && Mirror->AreObjectsInLandblockRealized(DestLandblock);
	const bool bBiomeReady = BiomeDressing && BiomeDressing->IsLandblockRevealSafe(DestLandblock);
	// A known character arriving Restored must not pop from Classic after the reveal.
	const bool bCharactersReady = !Characters || Characters->AreRestoredOutfitsReady(DestLandblock);
	// A destination dungeon's generated dressing builds behind the tunnel (#3398); the reveal waits
	// for it so nothing pops in.
	bool bDungeonReady = true;
	if (Streamer && bDestIndoors && DestLandblock != 0)
	{
		Streamer->PrefetchDungeonDressing(DestLandblock);
		bDungeonReady = Streamer->IsDungeonDressingReady(DestLandblock);
	}
	if (AcDomainProfile::IsEnabled())
	{
		const uint8 Mask = uint8(bLandblockReady) | (uint8(bWindowReady) << 1) |
			(uint8(bObjectsReady) << 2) | (uint8(bBiomeReady) << 3) | (uint8(bInboundExitRequested) << 4) |
			(uint8(bCharactersReady) << 5) | (uint8(bDungeonReady) << 6);
		if (Mask != LastReadinessMask || HoldStartSeconds != LastReadinessHoldStart)
		{
			UE_LOG(LogAcTeleport, Log,
				TEXT("[teleport-ready] +%.1fms landblock=%d window=%d objects=%d biome=%d characters=%d dungeon=%d exit_requested=%d"),
				(FPlatformTime::Seconds() - HoldStartSeconds) * 1000.0,
				bLandblockReady, bWindowReady, bObjectsReady, bBiomeReady, bCharactersReady, bDungeonReady, bInboundExitRequested);
			LastReadinessMask = Mask;
			LastReadinessHoldStart = HoldStartSeconds;
		}
	}
	return bLandblockReady && bWindowReady && bObjectsReady && bBiomeReady && bCharactersReady && bDungeonReady;
}
