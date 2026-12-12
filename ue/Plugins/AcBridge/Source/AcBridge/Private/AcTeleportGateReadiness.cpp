#include "AcTeleportGate.h"
#include "AcBiomeDressingDomain.h"
#include "AcBridgeLog.h"
#include "AcCharacterPresentationDomain.h"
#include "AcDomainProfile.h"
#include "AcObjectMirror.h"
#include "AcWorldStreamer.h"

// How long the ground cover alone may hold a destination that is otherwise ready. A background editor
// at ~10 fps built the nine blocks around Holtburg about 8 s after the rest; this bounds a tier that
// stalls or never builds.
static constexpr double BiomeRevealGraceSeconds = 10.0;

bool UAcTeleportGate::ResolveBiomeReadiness(bool bBiomeReady, bool bOthersReady, double NowSeconds)
{
	if (bBiomeReady || !bOthersReady || BiomeWaitHoldStart != HoldStartSeconds)
	{
		BiomeWaitHoldStart = HoldStartSeconds;
		BiomeWaitStartSeconds = 0.0;
		bBiomeGraceLogged = false;
		if (bBiomeReady || !bOthersReady)
		{
			return bBiomeReady;
		}
	}
	if (BiomeWaitStartSeconds <= 0.0)
	{
		BiomeWaitStartSeconds = NowSeconds;
	}
	if (NowSeconds - BiomeWaitStartSeconds < BiomeRevealGraceSeconds)
	{
		return false;
	}
	if (!bBiomeGraceLogged)
	{
		UE_LOG(LogAcTeleport, Warning,
			TEXT("[teleport] ground cover around lb=0x%04X not built after %.1f s; revealing without it"),
			DestLandblock, BiomeRevealGraceSeconds);
		bBiomeGraceLogged = true;
	}
	return true;
}

bool UAcTeleportGate::AreDestinationAssetsReady()
{
	const bool bLandblockReady = Streamer && DestLandblock != 0 &&
		Streamer->IsLandblockRealized(DestLandblock, bDestIndoors, DestCellId);
	const bool bWindowReady = Streamer && Streamer->IsPortalBulkComplete(DestLandblock);
	const bool bObjectsReady = Mirror && Mirror->AreObjectsInLandblockRealized(DestLandblock);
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
	// The ground cover around the arrival point builds behind the tunnel too, bounded so a tier
	// that never builds cannot trap the player.
	const bool bBiomeReady = ResolveBiomeReadiness(
		BiomeDressing && BiomeDressing->IsLandblockRevealSafe(DestLandblock),
		bLandblockReady && bWindowReady && bObjectsReady && bCharactersReady && bDungeonReady,
		FPlatformTime::Seconds());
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
