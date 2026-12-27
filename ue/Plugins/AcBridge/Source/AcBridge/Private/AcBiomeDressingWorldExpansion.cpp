// Biome planning dispatch: immutable artifacts, species metadata and settings go to
// one worker. Only a current result can proceed to UObject creation on the game thread.

#include "AcBiomeDressingDomain.h"
#include "AcBiomeCoverageVariants.h"
#include "AcSeasonDomain.h"
#include "AcBiomeLawnClumps.h"
#include "AcRegionalScenery.h"
#include "AcWorldStreamer.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "MattekarContentBootstrap.h"
#include "Util/AcSpringAridity.h"

#include "Async/Async.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

// ADR 0049's authoring loop: `py -m tools.biome.ground_cover_rebake_v1` rewrites the fields and
// re-bakes the world-tier chunks a density or share edit touched; reloading here reopens all
// three tiers and every resident block re-plans.
static FAutoConsoleCommandWithWorld GAcBiomeReloadGroundFieldsCommand(
	TEXT("ac.biome.ReloadGroundFields"),
	TEXT("Reopen the ground-cover fields and world biome tiers and re-stream the biome dressing."),
	FConsoleCommandWithWorldDelegate::CreateLambda([](UWorld* World)
	{
		UAcBridgeSubsystem* Subsystem = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
		UAcBiomeDressingDomain* Domain = Subsystem ? Subsystem->GetDomain<UAcBiomeDressingDomain>() : nullptr;
		if (!Domain)
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("ac.biome.ReloadGroundFields: no biome dressing domain"));
			return;
		}
		FString Error;
		TSharedPtr<const FAcBiomeGroundFields, ESPMode::ThreadSafe> Fields =
			FAcBiomeGroundFields::OpenTier(FMattekarContentBootstrap::GetInstalledContentRoot(), Error);
		if (!Error.IsEmpty())
		{
			UE_LOG(LogAcWorldStream, Warning, TEXT("ac.biome.ReloadGroundFields: %s; fields left as they were"), *Error);
			return;
		}
		UE_LOG(LogAcWorldStream, Display, TEXT("ac.biome.ReloadGroundFields: %d block(s) steered"),
			Fields ? Fields->GetBlockCount() : 0);
		Domain->ReloadGroundCoverForAuthoring(MoveTemp(Fields));
	}));

// How far a mesh reaches from its pivot (the placement root) horizontally: the farthest corner of
// its bounds box, so the reach holds at any yaw.
static float MeshHorizontalReachCm(const UStaticMesh* Mesh)
{
	if (!Mesh)
	{
		return 0.0f;
	}
	const FBox Box = Mesh->GetBounds().GetBox();
	const double ReachX = FMath::Max(FMath::Abs(Box.Min.X), FMath::Abs(Box.Max.X));
	const double ReachY = FMath::Max(FMath::Abs(Box.Min.Y), FMath::Abs(Box.Max.Y));
	return static_cast<float>(FMath::Sqrt(ReachX * ReachX + ReachY * ReachY));
}

// The widest mesh that can draw a species' placements: its own, a short-grass stand variant's
// (drawn under the short grass's rows), or a resident lawn clump's (drawn under a grass tuft's).
static float SpeciesFootprintRadiusCm(const TArray<FAcBiomeSpeciesBinding>& Bindings, const FAcBiomeSpeciesBinding& Binding)
{
	float Reach = MeshHorizontalReachCm(Binding.Mesh);
	if (Binding.SpeciesKey == TEXT("species/short-grass"))
	{
		for (int32 Variant = 0; Variant < AcBiomeCoverageVariants::Variants; ++Variant)
		{
			const TCHAR* const Key = AcBiomeCoverageVariants::SpeciesKey(Variant);
			if (const FAcBiomeSpeciesBinding* Stand = Bindings.FindByPredicate(
					[Key](const FAcBiomeSpeciesBinding& Candidate) { return Candidate.SpeciesKey == Key; }))
			{
				Reach = FMath::Max(Reach, MeshHorizontalReachCm(Stand->Mesh));
			}
		}
	}
	else if (AcBiomeLawnClumps::IsClumpSpecies(Binding.SpeciesKey))
	{
		for (int32 Variant = 0; Variant < AcBiomeLawnClumps::Variants; ++Variant)
		{
			Reach = FMath::Max(Reach, MeshHorizontalReachCm(AcBiomeLawnClumps::Mesh(Variant)));
		}
	}
	return Reach;
}

bool UAcBiomeDressingDomain::HasCompactBlock(uint32 Landblock) const
{
	return bRemasteredOnlyAdmitted && CompactCoverageArtifact &&
		CompactCoverageArtifact->HasBlock(Landblock);
}

bool UAcBiomeDressingDomain::HasFamilyBlock(uint32 Landblock) const
{
	return bRemasteredOnlyAdmitted && FamilyDressingArtifact &&
		FamilyDressingArtifact->HasBlock(Landblock);
}

bool UAcBiomeDressingDomain::EnsureBlockPlanReady(uint32 Landblock)
{
	if (ReadyBlockPlan.IsSet() && ReadyBlockPlan->Landblock == Landblock &&
		ReadyBlockPlan->Generation == BlockPlanGeneration)
	{
		return true;
	}
	ReadyBlockPlan.Reset();
	if (PendingBlockPlan.IsValid())
	{
		if (!PendingBlockPlan.IsReady())
		{
			return false;
		}
		FBlockPlanResult Result = PendingBlockPlan.Consume();
		if (Result.Landblock == Landblock && Result.Generation == BlockPlanGeneration)
		{
			ReadyBlockPlan.Emplace(MoveTemp(Result));
			return true;
		}
		// A rejected dense plan can own 100k placement strings. Release those on a
		// worker too, rather than turning cancellation into another loading hitch.
		Async(EAsyncExecution::ThreadPool, [Discarded = MoveTemp(Result)]() {});
	}

	FBlockPlanInput Input;
	Input.Landblock = Landblock;
	Input.Generation = BlockPlanGeneration;
	Input.Artifact = Artifact;
	Input.CompactCoverage = HasCompactBlock(Landblock) ? CompactCoverageArtifact : nullptr;
	Input.FamilyDressing = HasFamilyBlock(Landblock) ? FamilyDressingArtifact : nullptr;
	// Every block gets the fields: one no region stores still samples the channels' neutrals,
	// which carry the world's short-grass variant mix (AcBiomeCoverageVariants).
	Input.GroundFields = GroundFields;
	if (bRemasteredOnlyAdmitted && Streamer && Season && AcSeason::IsAvailable())
	{
		Input.TerrainSide = Streamer->CopyFlowerTerrain(Landblock, Input.FlowerTerrain);
		// Snapshot the same four corners as the grass shader before planning off-thread.
		const double Side = AcSpringAridity::BlockMeters;
		const double East = (Landblock >> 8) * Side;
		const double North = (Landblock & 255) * Side;
		Input.FlowerAridity = FLinearColor(Streamer->SampleSpringAridity(East, North),
			Streamer->SampleSpringAridity(East + Side, North), Streamer->SampleSpringAridity(East, North + Side),
			Streamer->SampleSpringAridity(East + Side, North + Side));
	}
	if (UWorld* World = bRemasteredOnlyAdmitted && Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		if (const UAcRegionalScenerySubsystem* Regional = World->GetSubsystem<UAcRegionalScenerySubsystem>())
		{
			if (Regional->IsPagePending(Landblock))
			{
				return false;
			}
			Input.RegionalGrassExclusion = Regional->CopyGrassExclusion(Landblock);
			Input.RegionalMountainGroundMask = Regional->CopyMountainGroundMask(Landblock);
		}
	}
	for (const FAcBiomeSpeciesBinding& Binding : SpeciesBindings)
	{
		Input.SpeciesBindings.Add({Binding.SpeciesKey, Binding.MeshCandidateIdentity,
			Binding.MaterialCandidateIdentity, Binding.LodPolicy, Binding.bOmitted,
			SpeciesFootprintRadiusCm(SpeciesBindings, Binding)});
	}
	Input.Quality = BiomeDressingQuality;
	// Town wear steers Remastered composition only; the Restored rows keep their shape.
	Input.TownWear = bRemasteredOnlyAdmitted && Streamer ? Streamer->GetTownWear() : nullptr;
	Input.bRemasteredOnlyAdmitted = bRemasteredOnlyAdmitted;
	Input.bMesoProfileEnabled = bMesoProfileEnabled;
	// The block's own cut and its neighbours': an edge tuft can lean over a floor across the edge.
	const int32 BlockX = static_cast<int32>((Landblock >> 8) & 0xFF), BlockY = static_cast<int32>(Landblock & 0xFF);
	for (int32 DX = -1; DX <= 1 && Streamer; ++DX)
	{
		for (int32 DY = -1; DY <= 1; ++DY)
		{
			const int32 NeighborX = BlockX + DX, NeighborY = BlockY + DY;
			if (NeighborX >= 0 && NeighborX <= 0xFF && NeighborY >= 0 && NeighborY <= 0xFF)
			{
				Input.Ground[DX + 1][DY + 1] =
					Streamer->FindOpenGround(static_cast<uint32>((NeighborX << 8) | NeighborY));
			}
		}
	}
	PendingBlockPlan = Async(EAsyncExecution::ThreadPool, [Input = MoveTemp(Input)]()
	{
		FBlockPlanResult Result;
		Result.Landblock = Input.Landblock;
		Result.Generation = Input.Generation;
		Result.bSucceeded = BuildBlockPlan(Input, Result.Groups, Result.Error);
		return Result;
	});
	return false;
}
