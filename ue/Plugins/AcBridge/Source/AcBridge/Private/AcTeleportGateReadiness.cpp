#include "AcTeleportGate.h"
#include "AcAssetLibrary.h"
#include "AcBiomeDressingDomain.h"
#include "AcBridgeLog.h"
#include "AcCharacterPresentationDomain.h"
#include "AcCharacterSceneGrounds.h"
#include "AcDomainProfile.h"
#include "AcGroundWindow.h"
#include "AcObjectMirror.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamer.h"
#include "Components/StaticMeshComponent.h"

#include "Engine/World.h"
#include "Util/AcPlacePipelines.h"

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

// Compiling pipelines and ground hold portal space no longer than this, counted from its start: the way out takes 2 s more,
// and must be over before the session ends the teleport by itself after 30 s (FAcNativeTeleportHold).
static constexpr double LongestPipelineHoldSeconds = 27.0;

// How long background PSO compiles may hold a destination that is otherwise ready (#8607). The
// player would rather wait in a smooth tunnel than reveal onto frames that stall on pipeline
// creation; the bound keeps a driver that never finishes a compile from trapping them.
static constexpr double PsoDrainGraceSeconds = 8.0;

bool UAcTeleportGate::ResolvePsoReadiness(uint32 PendingPsoPrecaches, bool bOthersReady, double NowSeconds)
{
	if (IsWorldShowing())
	{
		return true;
	}
	const bool bDrained = PendingPsoPrecaches == 0;
	if (bDrained && PsoWaitStartSeconds > 0.0 && PsoWaitHoldStart == HoldStartSeconds)
	{
		UE_LOG(LogAcTeleport, Log, TEXT("[teleport] PSO precache drained for lb=0x%04X after holding %.0f ms"),
			DestLandblock, (NowSeconds - PsoWaitStartSeconds) * 1000.0);
	}
	if (bDrained || !bOthersReady || bFastHold || PsoWaitHoldStart != HoldStartSeconds)
	{
		PsoWaitHoldStart = HoldStartSeconds;
		PsoWaitStartSeconds = 0.0;
		bPsoGraceLogged = false;
		if (bDrained || !bOthersReady || bFastHold)
		{
			return bDrained || bFastHold;
		}
	}
	if (PsoWaitStartSeconds <= 0.0)
	{
		PsoWaitStartSeconds = NowSeconds;
	}
	if (NowSeconds - PsoWaitStartSeconds < PsoDrainGraceSeconds && NowSeconds - HoldStartSeconds < LongestPipelineHoldSeconds)
	{
		return false;
	}
	if (!bPsoGraceLogged)
	{
		UE_LOG(LogAcTeleport, Warning,
			TEXT("[teleport] %u PSO precache request(s) still compiling for lb=0x%04X after %.1f s; no longer waiting for them"),
			PendingPsoPrecaches, DestLandblock, NowSeconds - PsoWaitStartSeconds);
		bPsoGraceLogged = true;
	}
	return true;
}

bool UAcTeleportGate::ResolveGroundReadiness(bool bHolesCovered, bool bFinished, double NowSeconds) const
{
	if (IsWorldShowing())
	{
		return true;
	}
	// The blocks' own ground takes 27 to 45 s on a new driver cache, on a fast machine. After the limit portal space opens
	// onto the ground that stands in, which changes once. With neither it stays until the session or the gate's own longest
	// hold ends it: the ground that stands in is asked for on the server list, so that takes a driver that never finishes it.
	return bHolesCovered && (bFinished || bFastHold || NowSeconds - HoldStartSeconds >= LongestPipelineHoldSeconds);
}

/** The bits of the readiness mask. The unnamed one is the exit request, which holds nothing. */
static const TCHAR* const ReadinessParts[] = {
	TEXT("landblock"), TEXT("window"), TEXT("objects"), TEXT("biome"), nullptr, TEXT("characters"), TEXT("dungeon"), TEXT("pipelines")};

void UAcTeleportGate::NoteOpenParts(uint8 ReadyMask, uint32 PendingPipelines, double NowSeconds)
{
	if (PartsHoldStart != HoldStartSeconds)
	{
		PartsHoldStart = HoldStartSeconds;
		for (double& LastOpen : PartLastOpenSeconds)
		{
			LastOpen = HoldStartSeconds;
		}
	}
	OpenParts = 0;
	for (int32 Part = 0; Part < UE_ARRAY_COUNT(ReadinessParts); ++Part)
	{
		if (ReadinessParts[Part] && !(ReadyMask & (1 << Part)))
		{
			OpenParts |= 1 << Part;
			PartLastOpenSeconds[Part] = NowSeconds;
		}
	}
	LastPendingPipelines = PendingPipelines;
}

FString UAcTeleportGate::DescribeOpenParts() const
{
	if (PartsHoldStart != HoldStartSeconds)
	{
		return TEXT("open: the player's arrival");
	}
	if (OpenParts == 0)
	{
		return FString();
	}
	FString Open;
	FString Closed;
	for (int32 Part = 0; Part < UE_ARRAY_COUNT(ReadinessParts); ++Part)
	{
		if (!ReadinessParts[Part])
		{
			continue;
		}
		if (OpenParts & (1 << Part))
		{
			Open += FString::Printf(TEXT(" %s"), ReadinessParts[Part]);
		}
		else
		{
			Closed += FString::Printf(TEXT(" %s +%.1fs"), ReadinessParts[Part], PartLastOpenSeconds[Part] - HoldStartSeconds);
		}
	}
	return FString::Printf(TEXT("open:%s; last open:%s; %u pipelines compiling"), *Open, *Closed, LastPendingPipelines);
}

void UAcTeleportGate::CompileArrivalGrounds()
{
	const AActor* Terrain = Streamer && !bDestIndoors ? Streamer->GetTerrainActorForBiome(DestLandblock) : nullptr;
	const UStaticMeshComponent* Surface = Terrain ? Terrain->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	const UAcRegionalScenerySubsystem* Scenery = GetWorld() ? GetWorld()->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr;
	if (!Surface || !Scenery)
	{
		return;
	}
	if (!ArrivalGrounds)
	{
		ArrivalGrounds = MakeShared<FAcCharacterSceneGrounds>();
	}
	const FAcCharacterSceneGrounds::FArea Area{DestLandblock, AcGroundWindow::GetPlayerRadius()};
	ArrivalGrounds->Update(*Streamer, *Scenery, Surface, {Area}, FAcCharacterSceneGrounds::EPace::SideBySide);
}

bool UAcTeleportGate::AreDestinationAssetsReady()
{
	CompileArrivalGrounds();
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
	// Last, the pipelines the destination draws with finish compiling. Only those: on a new driver cache the game compiles
	// some two thousand others meanwhile, and portal space stood seconds longer for them (#9672). The count takes in what
	// FAcOtherPipelinesHold holds back, which the engine's own leaves out, and moves the destination's ahead of the rest.
	const UWorld* World = GetWorld();
	const uint32 PendingPipelines = (World ? AcUtil::BoostWorldPipelines(*World) : 0) +
		(Assets ? Assets->CountSnowPipelines() : 0);
	const bool bOthersReady = bLandblockReady && bWindowReady && bObjectsReady && bCharactersReady && bDungeonReady && bBiomeReady;
	const bool bGroundReady = ResolveGroundReadiness(!Streamer || Streamer->AreGroundHolesCovered(),
		!Streamer || Streamer->CountGroundStandIns() == 0, FPlatformTime::Seconds());
	const bool bPsosReady = ResolvePsoReadiness(PendingPipelines, bOthersReady, FPlatformTime::Seconds()) && bGroundReady;
	const uint8 Mask = uint8(bLandblockReady) | (uint8(bWindowReady) << 1) |
		(uint8(bObjectsReady) << 2) | (uint8(bBiomeReady) << 3) | (uint8(bInboundExitRequested) << 4) |
		(uint8(bCharactersReady) << 5) | (uint8(bDungeonReady) << 6) | (uint8(bPsosReady) << 7);
	NoteOpenParts(Mask, PendingPipelines, FPlatformTime::Seconds());
	if (AcDomainProfile::IsEnabled())
	{
		if (Mask != LastReadinessMask || HoldStartSeconds != LastReadinessHoldStart)
		{
			UE_LOG(LogAcTeleport, Log,
				TEXT("[teleport-ready] +%.1fms landblock=%d window=%d objects=%d biome=%d characters=%d dungeon=%d psos=%d exit_requested=%d"),
				(FPlatformTime::Seconds() - HoldStartSeconds) * 1000.0,
				bLandblockReady, bWindowReady, bObjectsReady, bBiomeReady, bCharactersReady, bDungeonReady, bPsosReady, bInboundExitRequested);
			LastReadinessMask = Mask;
			LastReadinessHoldStart = HoldStartSeconds;
		}
	}
	return bLandblockReady && bWindowReady && bObjectsReady && bBiomeReady && bCharactersReady && bDungeonReady
		&& bPsosReady;
}
