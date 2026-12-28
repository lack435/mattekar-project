// ============================================================================
// Streaming ahead of the player: which blocks' terrain control data and placements the workers read, and when (#9385).
// ============================================================================

#include "AcAssetLibrary.h"
#include "AcBakedTerrainReader.h"
#include "AcGroundWindow.h"
#include "AcPresentationFrame.h"
#include "AcTerrainControlPadding.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcWorldStreamerTick.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/App.h"
#include "Tasks/Task.h"

// A player at a full run covers this in about four seconds; the strip of blocks behind an edge takes the workers
// well under one.
static constexpr double TerrainPrefetchMarginMeters = 64.0;
// A prepared block is kept to a wider margin, so walking along the start of the margin does not prepare it twice.
static constexpr double TerrainPrefetchKeepMarginMeters = 80.0;
// Blocks prepared ahead of the spawn loop while a whole window is missing (an arrival), about 0.25 MB each.
static constexpr int32 TerrainPrefetchMaxMissing = 48;

bool UAcWorldStreamer::UsesTerrainControl(uint32 LandblockWord) const
{
	return !UsesDatOutdoorTerrain(LandblockWord) && Assets && Assets->SplatMaterial && BakedTerrain->HasReadableControl();
}

int32 UAcWorldStreamer::GetTerrainControlPadding(uint32 LandblockWord) const
{
	// #8264 / #8579: settled winter snow blends terrain-type cover across seams and finds paved plazas with
	// filters over the control texels (AcTerrainControlPadding.h). Keep their neighbour gutter on every
	// non-uniform landblock so neighbouring blocks compute the same values at their shared edge.
	const int32 Resolution = BakedTerrain->GetControlResolution();
	return FindVolcanicGroundEnvelope(LandblockWord)
		? FMath::Clamp(FMath::CeilToInt(Resolution * (60.0f / 192.0f)) + 2, SeasonControlPadding, Resolution)
		: FMath::Min(SeasonControlPadding, Resolution);
}

void UAcWorldStreamer::RequestTerrainControl(uint32 LandblockWord, bool bHeld)
{
	if (UsesDatOutdoorTerrain(LandblockWord))
	{
		if (FAcDatGroundPrefetch* Ground = FindDatGround())
		{
			Ground->Request(LandblockWord, GetDatGroundCodes(LandblockWord));
		}
		return;
	}
	if (FindRenderTerrain(LandblockWord) && UsesTerrainControl(LandblockWord))
	{
		BakedTerrain->ControlPrefetch.Request(LandblockWord, GetTerrainControlPadding(LandblockWord),
			FindVolcanicGroundEnvelope(LandblockWord) != nullptr, bHeld);
	}
}

namespace
{
	/** Parts of one placement blob to read. */
	struct FAcBlobSpans
	{
		FString Path;
		TArray<FAcPlacementBin::FSpan> Spans;
	};
}

void UAcWorldStreamer::WarmPlacementBlocks(const TSet<uint32>& Approaching)
{
	// The game thread reads some fifty of these blocks in the frame of a crossing. From the system's file cache
	// that is a fraction of a millisecond; from the disk it was 11 ms, so a worker reads them once beforehand.
	TArray<FAcBlobSpans> Blobs;
	const auto Collect = [this, &Approaching, &Blobs](const FAcPlacementBin& Bin, bool bBuildingsOnly)
	{
		FAcBlobSpans Blob;
		for (const uint32 Word : Approaching)
		{
			const FAcPlacementBin::FSpan* Span = State().WarmedPlacementBlocks.Contains(Word) ? nullptr : Bin.Table.Find(Word);
			if (Span && Span->Bytes > 0 && (Span->bHasBuildings || !bBuildingsOnly)) { Blob.Spans.Add(*Span); }
		}
		if (!Blob.Spans.IsEmpty())
		{
			Blob.Path = Bin.Path;
			Blobs.Add(MoveTemp(Blob));
		}
	};
	Collect(State().SceneObjectsBin, false);
	Collect(State().SceneryBin, false);
	Collect(State().EnvCellsBin, true);
	State().WarmedPlacementBlocks = Approaching;
	if (Blobs.IsEmpty())
	{
		return;
	}
	UE::Tasks::Launch(UE_SOURCE_LOCATION, [Blobs = MoveTemp(Blobs)]()
	{
		TArray<uint8> Scratch;
		for (const FAcBlobSpans& Blob : Blobs)
		{
			const TUniquePtr<IFileHandle> File(FPlatformFileManager::Get().GetPlatformFile().OpenRead(*Blob.Path, true));
			for (const FAcPlacementBin::FSpan& Span : Blob.Spans)
			{
				// A failed read is reported by the game thread's own, which is the one that counts.
				Scratch.SetNumUninitialized(Span.Bytes, EAllowShrinking::No);
				if (!File || !File->Seek(Span.Offset) || !File->Read(Scratch.GetData(), Span.Bytes)) { break; }
			}
		}
	}, UE::Tasks::ETaskPriority::BackgroundNormal);
}

void UAcWorldStreamer::PrefetchApproachingBlocks(const FAcWorldStreamerTickState& Tick)
{
	FAcTerrainControlPrefetch& Prefetch = BakedTerrain->ControlPrefetch;
	const bool bAhead = !Tick.bIndoors && Tick.bHavePlayerLandblock && FApp::CanEverRender();
	const int32 Radius = AcGroundWindow::GetRadius();
	TSet<uint32> Approaching;
	if (bAhead)
	{
		FAcTerrainControlPrefetch::CollectApproachingBlocks(Tick.PlayerLandblock,
			Tick.Presentation->PlayerAcLocalOrigin, TerrainPrefetchMarginMeters, Radius, Approaching);
		for (const uint32 Word : Approaching)
		{
			// One the player left moments ago may still hold its actor; it retires before it could be wanted again.
			RequestTerrainControl(Word, Tick.bPortalBulk);
		}
	}
	WarmPlacementBlocks(Approaching);
	Prefetch.DropSuperseded();
	if (GetPrefetchedTerrainCount() == 0)
	{
		return;
	}
	if (bAhead)
	{
		FAcTerrainControlPrefetch::CollectApproachingBlocks(Tick.PlayerLandblock,
			Tick.Presentation->PlayerAcLocalOrigin, TerrainPrefetchKeepMarginMeters, Radius, Approaching);
	}
	const auto Keep = [this, bAhead, Radius, &Approaching, Center = Tick.PlayerLandblock](uint32 Word)
	{
		return bAhead && (Approaching.Contains(Word) ||
			(AcGroundWindow::IsNear(Word, Center, Radius) && !State().TerrainActors.Contains(Word)));
	};
	Prefetch.Prune(Keep);
	if (State().DatGround) { State().DatGround->Prune(Keep); }
}

int32 UAcWorldStreamer::GetPrefetchedTerrainCount() const
{
	return BakedTerrain->ControlPrefetch.Num() + (State().DatGround ? State().DatGround->Num() : 0);
}

bool UAcWorldStreamer::IsTerrainControlReady(uint32 LandblockWord) const
{
	if (UsesDatOutdoorTerrain(LandblockWord))
	{
		return !FApp::CanEverRender() || !State().DatGround || State().DatGround->IsReady(LandblockWord);
	}
	return !FApp::CanEverRender() || !FindRenderTerrain(LandblockWord) || !UsesTerrainControl(LandblockWord) ||
		BakedTerrain->ControlPrefetch.IsReady(LandblockWord);
}

void UAcWorldStreamer::PrefetchMissingTerrainControl(const FAcWorldStreamerTickState& Tick)
{
	if (!FApp::CanEverRender())
	{
		return;
	}
	const auto Request = [this, bHeld = Tick.bPortalBulk](uint32 Word)
	{
		if (!State().TerrainActors.Contains(Word) && !State().PendingTerrainBuilds.Contains(Word))
		{
			RequestTerrainControl(Word, bHeld);
		}
	};
	// The spawn loop's order: the player's block, then the window as the set holds it.
	if (Tick.bHavePlayerLandblock && Tick.DesiredTerrain.Contains(Tick.PlayerLandblock))
	{
		Request(Tick.PlayerLandblock);
	}
	for (const uint32 Word : Tick.DesiredTerrain)
	{
		// One already asked for is asked again: a hold may have to prepare it anew.
		if (GetPrefetchedTerrainCount() >= TerrainPrefetchMaxMissing && !BakedTerrain->ControlPrefetch.IsRequested(Word)) { continue; }
		Request(Word);
	}
}

bool UAcWorldStreamer::ReadControlPlanes(uint32 Word, TArray<uint8>& IdxPlane, TArray<uint8>& WtPlane,
	FAcControlReadScratch& Scratch)
{
	return BakedTerrain->ReadControlPlanes(Word, IdxPlane, WtPlane, Scratch);
}
