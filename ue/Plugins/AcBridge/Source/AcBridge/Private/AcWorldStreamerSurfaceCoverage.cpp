// ============================================================================
// Baked sky-coverage world: load and validate the ACCV v3 manifest/blob, read
// one landblock's RGBA coverage plane, and cache it as a runtime texture.
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "AcBakedTerrainReader.h"
#include "AcWorldStreamerHelpers.h"
#include "AcBridgeSubsystem.h"
#include "AcSeasonDomain.h"
#include "AcWinterDriftMesh.h"
#include "Util/AcBareCrownShelter.h"
#include "Util/AcFrameMath.h"

#include "Engine/Texture2D.h"

using AcWorldStreamerPrivate::MakeControlTexture;

// Baked sky coverage (ADR 0016 P6A). A complete, hash-matching manifest and ACCV v3 blob are one
// fail-closed contract. Sparse omission means known-open sky only after that whole contract validates.
void UAcWorldStreamer::LoadCoverageWorld()
{
	BakedTerrain->LoadCoverageWorld();
}

// Read one landblock's coverage RGBA plane: lower SDF/Z then upper SDF/Z.
// Uniform records expand to a constant plane; zlib records inflate the payload. Game-thread only.
bool UAcWorldStreamer::ReadCoveragePlane(uint32 Word, TArray<uint8>& Plane)
{
	return BakedTerrain->ReadCoveragePlane(Word, Plane);
}

UTexture2D* UAcWorldStreamer::ResolveCoverageTexture(uint32 Word)
{
	if (UTexture2D** Cached = State().CoverageTextureCache.Find(Word))
	{
		return *Cached;
	}
	TArray<uint8> Plane;
	UTexture2D* Texture = nullptr;
	if (BakedTerrain->IsCoverageWorldValid() && BakedTerrain->HasCoverageRecord(Word) &&
		ReadSeasonCoveragePlane(Word, State().bCoverageWinter, Plane))
	{
		Texture = MakeControlTexture(BakedTerrain->GetCoverageResolution(), Plane.GetData(), 4, /*bNearest=*/ false);
		if (Texture)
		{
			CoverageTextureRoots.Add(Texture);
		}
	}
	State().CoverageTextureCache.Add(Word, Texture);
	return Texture;
}

bool UAcWorldStreamer::ReadSeasonCoveragePlane(uint32 Word, bool bWinter, TArray<uint8>& Plane)
{
	if (!ReadCoveragePlane(Word, Plane))
	{
		return false;
	}
	if (bWinter)
	{
		ReleaseWinterCrownShelter(Word, Plane);
	}
	return true;
}

bool UAcWorldStreamer::SetWinterDriftShelter(uint32 Word, int32 CellX, int32 CellY, AcWinterDriftMesh::FPatch& Patch)
{
	// The control probes already loaded this block. Work on a copy so the weather
	// cache stays season-independent and neighbouring patches need no extra I/O.
	const FAcEnvironmentSurfaceSemanticTile* Tile = ResolveEnvironmentSurfaceSemanticTile(Word);
	if (!Tile || !Tile->bValid) { return false; }
	if (!Tile->bCoverageRecordPresent) { return true; }
	TArray<uint8> Plane = Tile->CoveragePlane;
	ReleaseWinterCrownShelter(Word, Plane);
	Patch.SetShelter(Plane, BakedTerrain->GetCoverageResolution(), CellX, CellY);
	return true;
}

void UAcWorldStreamer::ReleaseWinterCrownShelter(uint32 Word, TArray<uint8>& Plane)
{
	const FAcBakedTerrainReader::FAcCoverageEntry* Entry = BakedTerrain->FindCoverage(Word);
	if (!Entry || !Entry->bHasHeight)
	{
		return;
	}
	// The placed statics the producer baked (LandblockInfo Objects). A bin-mode read goes to a scratch map, so
	// it never adds a block to the scene window's cache.
	const TArray<FAcScenePlacement>* Placements = nullptr;
	TMap<uint32, TArray<FAcScenePlacement>> Scratch;
	if (const FAcDatOutdoorBlock* Block = State().DatOutdoorBlocks.Find(Word))
	{
		Placements = &Block->Placements;
	}
	else if (const TArray<FAcScenePlacement>* Cached = State().LandblockScenePlacements.Find(Word))
	{
		Placements = Cached;
	}
	else
	{
		Placements = ResolvePlacementBlock(Word, State().SceneObjectsBin, Scratch);
	}
	if (!Placements)
	{
		return;
	}
	TArray<AcBareCrownShelter::FCrown> Crowns;
	for (const FAcScenePlacement& Placement : *Placements)
	{
		const float EvergreenRadiusM = AcBareCrownShelter::EvergreenRadius(Placement.ModelId);
		if (EvergreenRadiusM > 0.0f || AcBareCrownShelter::HasBareWinterCrown(Placement.ModelId))
		{
			Crowns.Add({static_cast<float>(Placement.AcPos.X), static_cast<float>(Placement.AcPos.Y),
				static_cast<float>(Placement.AcPos.Z), Placement.Scale, EvergreenRadiusM});
		}
	}
	AcBareCrownShelter::Release(Plane, BakedTerrain->GetCoverageResolution(), Entry->RoofBaseM, Entry->RoofRangeM,
		Crowns, AcUtil::AcLandblockMeters);
}

void UAcWorldStreamer::SyncCoverageSeason()
{
	const UAcSeasonDomain* Season = Subsystem ? Subsystem->GetDomain<UAcSeasonDomain>() : nullptr;
	const bool bWinter = Season && Season->GetEffectiveSeason() == EAcSeason::Winter;
	if (bWinter != State().bCoverageWinter)
	{
		// Every resident texture heads for the new season, including any still pending for the last one.
		State().bCoverageWinter = bWinter;
		State().CoverageTextureCache.GenerateKeyArray(State().CoverageSeasonPending);
	}
	if (State().CoverageSeasonPending.IsEmpty())
	{
		return;
	}
	// About 0.04 ms a block: a 289-block window settles in roughly a dozen ticks.
	constexpr double BudgetSeconds = 0.001;
	const double Start = FPlatformTime::Seconds();
	const int32 Resolution = BakedTerrain->GetCoverageResolution();
	TArray<uint8> Baked;
	TArray<uint8> Plane;
	while (!State().CoverageSeasonPending.IsEmpty() && FPlatformTime::Seconds() - Start < BudgetSeconds)
	{
		const uint32 Word = State().CoverageSeasonPending.Pop(EAllowShrinking::No);
		UTexture2D* const* Found = State().CoverageTextureCache.Find(Word);
		UTexture2D* Texture = Found ? *Found : nullptr;
		if (!Texture || Resolution <= 0 || !ReadCoveragePlane(Word, Baked) ||
			!ReadSeasonCoveragePlane(Word, true, Plane) || Plane == Baked)
		{
			continue; // gone, or no crown here: the texture already holds both seasons' plane
		}
		const TArray<uint8>& Upload = bWinter ? Plane : Baked;
		uint8* Data = new uint8[Upload.Num()];
		FMemory::Memcpy(Data, Upload.GetData(), Upload.Num());
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, Resolution, Resolution);
		Texture->UpdateTextureRegions(0, 1, Region, static_cast<uint32>(Resolution * 4), 4, Data,
			[](uint8* SourceData, const FUpdateTextureRegion2D* Regions)
			{
				delete[] SourceData;
				delete Regions;
			});
	}
}

bool UAcWorldStreamer::IsCoverageWorldValid() const
{
	return BakedTerrain->IsCoverageWorldValid();
}
