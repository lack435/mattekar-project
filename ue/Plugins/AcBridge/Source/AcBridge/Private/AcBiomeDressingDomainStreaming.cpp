// Landblock streaming pipeline for UAcBiomeDressingDomain: build the per-landblock group plan,
// start and advance the hidden staging build, and tear committed/pending blocks back down.
// UAcBiomeDressingDomain is declared once in AcBiomeDressingDomain.h and implemented across
// several translation units; this file carries the block build/stream/destroy lifecycle. Pure
// code motion split out of AcBiomeDressingDomain.cpp -- behavior is unchanged.

#include "AcBiomeDressingMaterial.h"
#include "AcInstancedLod.h"
#include "AcTerrainGroundCoverage.h"
#include "AcHoltburgCommonStones.h"
#include "AcBiomeDressingDomain.h"
#include "AcBiomeLawnClumps.h"
#include "AcDungeonAmbientChannels.h"
#include "AcWorldStreamerHelpers.h"
#include "AcVolcanicWallDressing.h"
#include "AcBiomeAuthoredMotion.h"
#include "AcBiomeDressingCustomData.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcSpringAridity.h"
#include "AcBiomeMotionResolver.h"
#include "AcBiomeResponsePresentationResolver.h"
#include "AcBiomeMesoResolver.h"
#include "AcVegetationWind.h"
#include "AcVegetationWindDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcDomainProfile.h"
#include "AcEnvironmentInteractionDomain.h"
#include "AcFrameContext.h"
#include "AcHoldPacing.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSurfaceResponseDomain.h"
#include "AcTeleportGate.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerState.h"
#include "Util/AcFrameMath.h"
#include "Util/AcManifest.h"

#include "Async/Async.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "MattekarRenditionSubsystem.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "UObject/UObjectGlobals.h"

static constexpr int32 MaximumComponentsResident = 32768;
static constexpr int32 MaximumInstancesResident = 4000000;
// Keep travel-time population from monopolizing the game thread. The old 4096-instance
// slice measured at up to 111 ms in Tickables; 2048 still produced visible construction
// spikes in dense foliage, so keep the hidden staging pass to a smaller bounded slice.
static constexpr int32 MaximumBuildInstancesPerTick = 1024;

static TPair<int32, int32> BiomeCullDistances(EAcBiomeDressingQuality Quality)
{
	switch (Quality)
	{
	case EAcBiomeDressingQuality::Low: return {9000, 16000};
	case EAcBiomeDressingQuality::Medium: return {16000, 28000};
	case EAcBiomeDressingQuality::High: return {22000, 35000};
	case EAcBiomeDressingQuality::Ultra: return {36000, 52000};
	default: return {0, 0};
	}
}

// #3816: a sub-metre tuft is 2-5 pixels at the tier's far distances, so drawing it there costs
// base and prepass time (about 2 ms on a laptop GPU at High) for shimmer. The foliage is opaque,
// so the cut is a hard line, most visible over forest floor; lower tiers trade it for speed and
// Ultra keeps the full reach.
static TAutoConsoleVariable<float> CVarSmallCoverDistanceScale(
	TEXT("ac.biome.SmallCoverDistanceScale"), 0.0f,
	TEXT("Override for the fade distance of small ground cover (meshes under 1 m across: grass,\n")
	TEXT("weeds, flowers, pebbles) as a fraction of the biome quality tier's distance. 0 = the\n")
	TEXT("tier's own fraction (Low 0.5, Medium 0.6, High 0.8, Ultra 1). Applies live."));
static constexpr float SmallCoverRadiusCm = 100.0f;

static float SmallCoverDistanceScale(EAcBiomeDressingQuality Quality)
{
	const float Override = CVarSmallCoverDistanceScale.GetValueOnGameThread();
	if (Override > 0.0f)
	{
		return FMath::Clamp(Override, 0.05f, 1.0f);
	}
	switch (Quality)
	{
	case EAcBiomeDressingQuality::Low: return 0.5f;
	case EAcBiomeDressingQuality::Medium: return 0.6f;
	case EAcBiomeDressingQuality::High: return 0.8f;
	default: return 1.0f;
	}
}

static TPair<int32, int32> GroundCoverCullDistances(
	EAcBiomeDressingQuality Quality, const UStaticMesh* Mesh, float SmallCoverScale)
{
	const TPair<int32, int32> Tier = BiomeCullDistances(Quality);
	if (!Mesh || Mesh->GetBounds().SphereRadius > SmallCoverRadiusCm)
	{
		return Tier;
	}
	return {FMath::RoundToInt32(static_cast<float>(Tier.Key) * SmallCoverScale),
		FMath::RoundToInt32(static_cast<float>(Tier.Value) * SmallCoverScale)};
}

void UAcBiomeDressingDomain::ApplySmallCoverDistanceScaleIfChanged()
{
	const float Scale = SmallCoverDistanceScale(BiomeDressingQuality);
	if (Scale == AppliedSmallCoverDistanceScale)
	{
		return;
	}
	AppliedSmallCoverDistanceScale = Scale;
	auto Reapply = [this, Scale](AActor* Actor)
	{
		if (!Actor)
		{
			return;
		}
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Actor);
		for (UInstancedStaticMeshComponent* Component : Components)
		{
			// Volcanic walls carry their own reach (StartBlock).
			if (Component->ComponentHasTag(TEXT("volcanic-wall")))
			{
				continue;
			}
			const TPair<int32, int32> Cull = GroundCoverCullDistances(
				BiomeDressingQuality, Component->GetStaticMesh(), Scale);
			Component->SetCullDistances(Cull.Key, Cull.Value);
		}
	};
	for (TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		Reapply(Pair.Value.Actor.Get());
	}
	if (PendingBlock)
	{
		Reapply(PendingBlock->Actor.Get());
		if (PendingBlock->ReplacedBlock)
		{
			Reapply(PendingBlock->ReplacedBlock->Actor.Get());
		}
	}
}

UAcBiomeDressingDomain::FPendingBlock::~FPendingBlock() = default;

// New ground pieces must still sit on one plane if the rendered dunes
// differ from the source used to admit their sites.
static double DesertSupportRadiusCm(const FString& Species)
{
	if (!Species.StartsWith(TEXT("species/desert-"))) { return 0.0; }
	if (Species.StartsWith(TEXT("species/desert-pavement-"))) { return 145.0; }
	if (Species.StartsWith(TEXT("species/desert-layered-slab-"))) { return 105.0; }
	if (Species.StartsWith(TEXT("species/desert-clay-pan-"))) { return 145.0; }
	if (Species.StartsWith(TEXT("species/desert-fallen-limb-"))) { return 130.0; }
	if (Species.StartsWith(TEXT("species/desert-broken-branch-"))) { return 80.0; }
	if (Species.StartsWith(TEXT("species/desert-cushion-"))) { return 70.0; }
	if (Species.StartsWith(TEXT("species/desert-succulent-"))) { return 60.0; }
	if (Species.StartsWith(TEXT("species/desert-dry-frond-"))) { return 225.0; }
	return 0.0;
}

static bool HasDesertSupport(const UAcWorldStreamer& Streamer,
	const FAcBiomeDressingPlacement& Placement, double Radius, bool bPavement, bool bClay)
{
	const double BlockCm = AcUtil::AcLandblockMeters * 100.0;
	const double East = (Placement.Landblock >> 8) * BlockCm + Placement.LocalXcm;
	const double North = (Placement.Landblock & 255) * BlockCm + Placement.LocalYcm;
	float Centre = 0.0f;
	float EastZ = 0.0f;
	float NorthZ = 0.0f;
	if (!Streamer.GetTerrainHeightAtAcCm(East, North, Centre) ||
		!Streamer.GetTerrainHeightAtAcCm(East + Radius, North, EastZ) ||
		!Streamer.GetTerrainHeightAtAcCm(East, North + Radius, NorthZ))
	{
		return false;
	}
	const double RiseX = EastZ - Centre;
	const double RiseY = NorthZ - Centre;
	const double MaximumSlope = bPavement ? 0.088 : bClay ? 0.018 : 0.287;
	if (RiseX * RiseX + RiseY * RiseY > FMath::Square(MaximumSlope * Radius))
	{
		return false;
	}
	for (int32 X = -1; X <= 1; ++X)
	{
		for (int32 Y = -1; Y <= 1; ++Y)
		{
			if ((X == 0 && Y >= 0) || (Y == 0 && X == 1)) { continue; }
			float Height = 0.0f;
			if (!Streamer.GetTerrainHeightAtAcCm(East + X * Radius, North + Y * Radius, Height) ||
				FMath::Abs(Height - (Centre + X * RiseX + Y * RiseY)) > (bPavement ? 0.25 : 0.6))
			{
				return false;
			}
		}
	}
	return true;
}

static bool IsDesertStone(const FString& Species)
{
	return Species == TEXT("species/desert-ironstone-chips") || Species == TEXT("species/desert-mineral-fragments") ||
		Species == TEXT("species/desert-weathered-slab") || Species == TEXT("species/desert-quartz-cluster");
}

static bool IsDesertLitter(const FString& Species)
{
	return Species == TEXT("species/desert-curled-leaf-litter") || Species == TEXT("species/desert-palm-frond-litter");
}

static bool IsDesertHerb(const FString& Species)
{
	return Species == TEXT("species/desert-wildflowers") || Species == TEXT("species/desert-spear-rosette") ||
		Species == TEXT("species/herb-myrrh");
}

// A failed block is not retried until the artifact, fields or quality change (a fresh block stays
// empty; a rebuild keeps its previous committed dressing), so every failure says why in the log.
static void MarkBlockFailed(TMap<uint32, FString>& FailedBlocks, uint32 Landblock, FString Reason)
{
	UE_LOG(LogAcWorldStream, Warning, TEXT("[biome] landblock 0x%04X build failed: %s"),
		Landblock, *Reason);
	FailedBlocks.Add(Landblock, MoveTemp(Reason));
}

bool UAcBiomeDressingDomain::StartBlock(uint32 Landblock, UWorld& World)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_StartBlock);
	check(ReadyBlockPlan.IsSet() && ReadyBlockPlan->Landblock == Landblock &&
		ReadyBlockPlan->Generation == BlockPlanGeneration);
	FBlockPlanResult Plan = MoveTemp(ReadyBlockPlan.GetValue());
	ReadyBlockPlan.Reset();
	TArray<FGroupPlan> Groups = MoveTemp(Plan.Groups);
	FString Error = MoveTemp(Plan.Error);
	if (!Plan.bSucceeded)
	{
		MarkBlockFailed(FailedBlocks, Landblock, MoveTemp(Error));
		return false;
	}
	int32 InstanceCount = 0;
	for (FGroupPlan& Group : Groups)
	{
		check(SpeciesBindings.IsValidIndex(Group.BindingIndex));
		Group.Binding = &SpeciesBindings[Group.BindingIndex];
		const FString& Species = Group.Binding->SpeciesKey;
		const double Radius = DesertSupportRadiusCm(Species);
		if (Radius > 0.0)
		{
			const bool bPavement = Species.StartsWith(TEXT("species/desert-pavement-"));
			const bool bClay = Species.StartsWith(TEXT("species/desert-clay-pan-"));
			Group.Placements.RemoveAll([&](const FAcBiomeDressingPlacement& Placement)
			{
				return !Streamer || !HasDesertSupport(*Streamer, Placement, Radius, bPavement, bClay);
			});
		}
		InstanceCount += Group.Placements.Num();
	}
	Groups.RemoveAll([](const FGroupPlan& Group) { return Group.Placements.IsEmpty(); });
	// Residency may have changed while the worker ran; enforce its limits at admission.
	int32 ReplacedComponents = 0;
	int32 ReplacedInstances = 0;
	if (const FCommittedBlock* Existing = CommittedActors.Find(Landblock))
	{
		if (Existing->bRevealed)
		{
			ReplacedComponents = Existing->ComponentCount;
			ReplacedInstances = Existing->InstanceCount;
		}
	}
	const int32 BaseComponents = FMath::Max(0, CommittedComponentCount - ReplacedComponents);
	const int32 BaseInstances = FMath::Max(0, CommittedInstanceCount - ReplacedInstances);
	if (BaseComponents > MaximumComponentsResident - Groups.Num() ||
		BaseInstances > MaximumInstancesResident - InstanceCount)
	{
		MarkBlockFailed(FailedBlocks, Landblock, TEXT("biome residency cap would be exceeded"));
		return false;
	}
	const float BlockX = static_cast<float>((Landblock >> 8) & 0xFF) * AcUtil::AcLandblockMeters;
	const float BlockY = static_cast<float>(Landblock & 0xFF) * AcUtil::AcLandblockMeters;
	const FVector Location = AcUtil::AcWorldToUe(FVector(BlockX, BlockY, 0.0f), &World);
	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transient;
	AActor* Actor = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity,
		Parameters);
	if (!Actor)
	{
		MarkBlockFailed(FailedBlocks, Landblock, TEXT("cannot create staging actor"));
		return false;
	}
	Actor->SetActorHiddenInGame(true);
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Root->SetWorldLocation(Location);
	Root->SetMobility(EComponentMobility::Static);
	Root->RegisterComponent();

	PendingBlock = MakeUnique<FPendingBlock>();
	PendingBlock->Landblock = Landblock;
	PendingBlock->Actor = Actor;
	PendingBlock->Groups = MoveTemp(Groups);
	PendingBlock->Clearings = MoveTemp(Plan.Clearings);
    if (bRemasteredOnlyAdmitted && Streamer)
    {
        if (auto* Stones = AddHoltburgCommonStones(*Actor, Landblock, true, PendingBlock->Clearings))
        {
            const auto Cull = GroundCoverCullDistances(BiomeDressingQuality,
                Stones->GetStaticMesh(), SmallCoverDistanceScale(BiomeDressingQuality));
            Stones->SetCullDistances(Cull.Key, Cull.Value);
            Streamer->ApplySurfaceWeatherMaterials(Stones, Landblock, .95f, 1);
            if (VegetationWind) { VegetationWind->AddGroundCover(*Stones, false); }
        }
        for (const bool bGrass : {false, true})
        {
            if (auto* Contact = AddHoltburgContact(*Actor, Landblock, bGrass, PendingBlock->Clearings))
            {
                const auto Cull = GroundCoverCullDistances(BiomeDressingQuality,
                    Contact->GetStaticMesh(), SmallCoverDistanceScale(BiomeDressingQuality));
                Contact->SetCullDistances(Cull.Key, Cull.Value);
                const FString Species = bGrass ? TEXT("species/holtburg-fine-grass") : TEXT("species/forest-moss-rock");
                  ConfigureBiomeGrassSurface(*Contact, Species);
                // No per-instance cover here: M_BiomeFoliage reads absent float 4 as eligible, and
                // Holtburg's lawn is full-cover grassland.
                ConfigureBiomeWinterRole(*Contact, Species);
                const auto Motion = FAcBiomeAuthoredMotion::ForSpecies(Species);
                Streamer->ApplySurfaceWeatherMaterials(Contact, Landblock, .95f, 1, 0, 0, 0, 0,
                    Motion.Strength, Motion.Archetype);
                if (auto* Material = Cast<UMaterialInstanceDynamic>(Contact->GetMaterial(0)))
                {
                    ApplyBiomeDressingMaterial(*Material, Motion, Species);
                    if (Motion.bShortGrass) { RegisterNightGrassMaterial(*Material); }
                }
                if (VegetationWind)
                {
                    VegetationWind->AddGroundCover(*Contact, AcVegetationWind::HasVisibleMotion(Motion.Strength), bGrass);
                }
            }
        }
    }
	for (const FGroupPlan& Group : PendingBlock->Groups)
	{
		UInstancedStaticMeshComponent* Component = AcInstancedLod::NewComponent(*Actor);
		Component->SetupAttachment(Root);
		const bool bFineGrass=Group.Binding->SpeciesKey==TEXT("species/holtburg-fine-grass") ||
            Group.Binding->SpeciesKey==TEXT("species/holtburg-hill-grass");
		UStaticMesh* const ClumpMesh = AcBiomeLawnClumps::Mesh(Group.ClumpVariant);
		UStaticMesh* const Shape = Group.ShapeIndex == 0 ? Group.Binding->Mesh.Get() :
			Group.Binding->AlternateMeshes[Group.ShapeIndex - 1].Get();
		Component->SetStaticMesh(ClumpMesh ? ClumpMesh : Shape);
		if (ClumpMesh && (Group.ClumpVariant == 1 || Group.ClumpVariant == 2))
		{
			Component->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::BiomeLawnFlowers, 1.0f);
		}
		ConfigureBiomeGrassSurface(*Component, Group.Binding->SpeciesKey);
		const EAcBiomeWinterRole WinterRole = ConfigureBiomeWinterRole(*Component, Group.Binding->SpeciesKey);
		if (Group.Binding->Material)
		{
			Component->SetMaterial(0, Group.Binding->Material);
		}
		Component->SetMobility(Group.FlowerSlot == INDEX_NONE ? EComponentMobility::Static : EComponentMobility::Movable);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		if (IsDesertStone(Group.Binding->SpeciesKey) || IsDesertLitter(Group.Binding->SpeciesKey) ||
			IsDesertHerb(Group.Binding->SpeciesKey) || DesertSupportRadiusCm(Group.Binding->SpeciesKey) > 0.0)
		{
			Component->SetCastContactShadow(false);
		}
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		// ADR 0030: dressing stays out of the ray-tracing scene. Ray tracing runs only for
		// dungeon MegaLights (AcMegaLightsPolicy), and hundreds of thousands of grass instances
		// would otherwise be added to its acceleration structure for nothing.
		Component->bVisibleInRayTracing = false;
		const TPair<int32, int32> CullDistances = GroundCoverCullDistances(
			BiomeDressingQuality, Component->GetStaticMesh(),
			SmallCoverDistanceScale(BiomeDressingQuality));
		Component->SetCullDistances(CullDistances.Key, CullDistances.Value);
		const bool bAllowProfileShadows =
			BiomeDressingQuality == EAcBiomeDressingQuality::High ||
			BiomeDressingQuality == EAcBiomeDressingQuality::Ultra;
        // Lawn clumps shadow at High and Ultra (about 0.2 ms at 4K); the dense fine and hill
        // grass never do.
        Component->SetCastShadow(ClumpMesh ? bAllowProfileShadows :
            Group.Binding->bCastShadow && bAllowProfileShadows && !bFineGrass);
		Component->ComponentTags.Add(FName(*FString::Printf(
			TEXT("layer=%u"), static_cast<uint8>(Group.Layer))));
		Component->ComponentTags.Add(FName(*FString::Printf(
			TEXT("species=%s"), *Group.Binding->SpeciesKey)));
		Component->NumCustomDataFloats = WinterRole == EAcBiomeWinterRole::Grass ?
			GrassCustomDataFloats : DressingCustomDataFloats;
		if (!ClumpMesh && IsAutumnPasturePlant(Group.Binding->SpeciesKey))
		{
			Component->NumCustomDataFloats = PastureCustomDataFloats;
		}
		const bool bWall = AcVolcanicWall::IsSpecies(Group.Binding->SpeciesKey);
		const bool bTerrainOutcrop = Group.Binding->SpeciesKey.StartsWith(TEXT("species/terrain-outcrop-"));
		if (bTerrainOutcrop)
		{
			Component->ComponentTags.Add(TEXT("terrain-outcrop"));
			Component->SetEvaluateWorldPositionOffset(false);
			Component->bWorldPositionOffsetWritesVelocity = false;
			Component->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
		}
		// Walls and outcrops wear the landblock's terrain material (BindTerrain), so they keep its native share.
		const UStaticMesh* DrawnMesh = Component->GetStaticMesh();
		if (!bWall && !bTerrainOutcrop && DrawnMesh)
		{
			AcDungeonAmbientChannels::SelectPropIfAuthored(*Component, *DrawnMesh);
		}
		if (bWall)
		{
			Component->ComponentTags.Add(TEXT("volcanic-wall"));
			Component->NumCustomDataFloats = AcVolcanicWall::CustomDataFloats;
			const int32 FarCm = BiomeDressingQuality == EAcBiomeDressingQuality::Ultra ? 100000 : 80000;
			Component->SetCullDistances(FarCm * 3 / 4, FarCm);
		}
		if (bWall || bTerrainOutcrop)
		{
			if (!Streamer || !AcVolcanicWall::BindTerrain(*Streamer, Landblock, *Component))
			{
				Actor->Destroy();
				PendingBlock.Reset();
				return false;
			}
		}
		else
		{
			// Ground cover lies on the terrain, which stays its GI proxy. In the distance field its
			// instances stop Lumen's traces short of the terrain, and their small cards are culled,
			// so open ground read as culled or missing surface cache (#4109). Shadows are unchanged.
			Component->SetAffectDistanceFieldLighting(false);
			Component->SetAffectDynamicIndirectLighting(false);
		}
		Component->PreAllocateInstancesMemory(Group.Placements.Num());
		// The actor remains hidden through the whole staging pass. Build the HISM tree once
		// asynchronously after the group is complete instead of recapturing the growing array
		// after every AddInstances slice.
		AcInstancedLod::DeferTreeBuild(*Component);
		Component->SetVisibility(false, true);
		Component->RegisterComponent();
		if (Streamer && !bWall && !bTerrainOutcrop)
		{
			const FAcBiomeAuthoredMotion Motion = Group.Placements.IsEmpty()
				? FAcBiomeAuthoredMotion{} : FAcBiomeAuthoredMotion::ForSpecies(Group.Placements[0].SpeciesKey);
			const FString& Species = Group.Binding->SpeciesKey;
			Streamer->ApplySurfaceWeatherMaterials(Component, Landblock, 0.95f,
				/*SnowBindingClass=*/1, 0, 0, 0, 0,
				Motion.Strength, Motion.Archetype);
			if (UMaterialInstanceDynamic* Material =
				Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)))
			{
				ApplyBiomeDressingMaterial(*Material, Motion, Species);
				if (Motion.bShortGrass) { RegisterNightGrassMaterial(*Material); }
			}
			if (VegetationWind)
			{
				const bool bWinterBurial = WinterRole != EAcBiomeWinterRole::None &&
					WinterRole != EAcBiomeWinterRole::Sedge;
				VegetationWind->AddGroundCover(*Component, AcVegetationWind::HasVisibleMotion(Motion.Strength),
					bWinterBurial);
			}
		}
		PendingBlock->Components.Add(Component);
	}
	return true;
}

// Fit multi-root plants and stone groups to the current terrain. The yaw
// is authored in AC space, whose north points along UE -Y.
static void SeatDesertDressing(const UAcWorldStreamer& Streamer,
	const FAcBiomeDressingPlacement& Placement, bool bHugGround, FTransform& InOutTransform)
{
	const double BlockCm = AcUtil::AcLandblockMeters * 100.0;
	const double East = (Placement.Landblock >> 8) * BlockCm + Placement.LocalXcm;
	const double North = (Placement.Landblock & 255) * BlockCm + Placement.LocalYcm;
	float CentreZ = 0.0f;
	if (!Streamer.GetTerrainHeightAtAcCm(East, North, CentreZ))
	{
		return;
	}
	InOutTransform.SetLocation(FVector(Placement.LocalXcm, -static_cast<double>(Placement.LocalYcm), CentreZ));
	constexpr double Reach = 48.0;
	float WestZ = 0.0f;
	float EastZ = 0.0f;
	float SouthZ = 0.0f;
	float NorthZ = 0.0f;
	if (Streamer.GetTerrainHeightAtAcCm(East - Reach, North, WestZ) &&
		Streamer.GetTerrainHeightAtAcCm(East + Reach, North, EastZ) &&
		Streamer.GetTerrainHeightAtAcCm(East, North - Reach, SouthZ) &&
		Streamer.GetTerrainHeightAtAcCm(East, North + Reach, NorthZ))
	{
		const FVector Normal = FVector(WestZ - EastZ, NorthZ - SouthZ, Reach * 2.0).GetSafeNormal();
		const FQuat Tilt = FQuat::FindBetweenNormals(FVector::UpVector, Normal);
		const FQuat Yaw(FVector::UpVector, -Placement.YawTurnI16 * (2.0 * UE_DOUBLE_PI / 32768.0));
		InOutTransform.SetRotation(Tilt * Yaw);
		if (bHugGround)
		{
			// At a convex ridge keep the underside of low stones and fallen
			// leaves below the lower of the two fitted cross sections.
			const double Seat = FMath::Min3(static_cast<double>(CentreZ),
				(WestZ + EastZ) * 0.5, (SouthZ + NorthZ) * 0.5);
			InOutTransform.AddToTranslation(FVector(0.0, 0.0, Seat - CentreZ));
		}
	}
}

void UAcBiomeDressingDomain::AdvancePendingBlock()
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_AdvancePendingBlock);
	if (!PendingBlock)
	{
		return;
	}
	int32 Remaining = AcHoldPacing::ScaleCount(MaximumBuildInstancesPerTick, HoldBudgetScale);
#if WITH_DEV_AUTOMATION_TESTS
	if (TestBuildInstancesPerTick > 0)
	{
		Remaining = TestBuildInstancesPerTick;
	}
#endif
	while (Remaining > 0 && PendingBlock->GroupIndex < PendingBlock->Groups.Num())
	{
		FGroupPlan& Group = PendingBlock->Groups[PendingBlock->GroupIndex];
		UInstancedStaticMeshComponent* Component =
			PendingBlock->Components[PendingBlock->GroupIndex].Get();
		if (!Component)
		{
			if (AActor* Actor = PendingBlock->Actor.Get())
			{
				Actor->Destroy();
			}
			MarkBlockFailed(FailedBlocks, PendingBlock->Landblock, TEXT("staged component was destroyed"));
			PendingBlock.Reset();
			return;
		}
		const EAcBiomeWinterRole WinterRole = ResolveBiomeWinterRole(Group.Binding->SpeciesKey);
		while (Remaining > 0 && PendingBlock->PlacementIndex < Group.Placements.Num())
		{
			const int32 BatchCount = FMath::Min(
				Remaining, Group.Placements.Num() - PendingBlock->PlacementIndex);
			const int32 FirstPlacementIndex = PendingBlock->PlacementIndex;
			const int32 FirstInstanceIndex = Component->GetInstanceCount();
			TArray<FTransform> VisibleTransforms;
			TArray<float> CustomData;
			VisibleTransforms.Reserve(BatchCount);
			CustomData.Reserve(BatchCount * Component->NumCustomDataFloats);
			const bool bWallGroup = AcVolcanicWall::IsSpecies(Group.Binding->SpeciesKey);
			const FString& Species = Group.Binding->SpeciesKey;
			const bool bHugGround = IsDesertStone(Species) || IsDesertLitter(Species) ||
				DesertSupportRadiusCm(Species) > 0.0;
			const bool bDesertPlant = Species == TEXT("species/desert-wind-grass") ||
				Species == TEXT("species/dry-tuft") || Species == TEXT("species/desert-shrub") ||
				Species == TEXT("species/desert-dead-scrub") || IsDesertHerb(Species);
			const bool bPasture = !bWallGroup && Component->NumCustomDataFloats == PastureCustomDataFloats;
			const bool bMeadow = WinterRole == EAcBiomeWinterRole::Grass || bPasture;
			const AcAutumnGround::FGrassField Autumn(PendingBlock->Landblock, bMeadow ? Streamer.Get() : nullptr);
			for (int32 Offset = 0; Offset < BatchCount; ++Offset)
			{
				const FAcBiomeDressingPlacement& Placement =
					Group.Placements[FirstPlacementIndex + Offset];
				VisibleTransforms.Add(Placement.MakeLocalTransform());
				if ((bDesertPlant || bHugGround) && Streamer)
				{
					SeatDesertDressing(*Streamer, Placement, bHugGround, VisibleTransforms.Last());
				}
				CustomData.Add(0.0f);
				CustomData.Add(1.0f);
				CustomData.Add(Placement.Variation01);
				if (bWallGroup)
				{
					AcVolcanicWall::AppendCustomData(CustomData,
						Group.Binding->SpeciesKey, VisibleTransforms.Last());
				}
				else
				{
					CustomData.Add(Placement.FieldTint);
					// WinterCoverCustomData: keep the load above one for grass burial (ADR 0062).
					// Seating changes only Z. Keep the ground root for meadow meshes with a visual lift.
					const double RootHeightCm = (bDesertPlant || bHugGround)
						? VisibleTransforms.Last().GetLocation().Z : Placement.LocalZcm;
					const FVector RootMeters(Placement.LocalXcm * 0.01, Placement.LocalYcm * 0.01, RootHeightCm * 0.01);
					const float Load = Streamer ? Streamer->SampleWinterLoad(PendingBlock->Landblock, RootMeters) : 0.0f;
					const float Arid = Streamer ? Streamer->SampleSpringAridity(
						(PendingBlock->Landblock >> 8) * AcSpringAridity::BlockMeters + Placement.LocalXcm * 0.01,
						(PendingBlock->Landblock & 0xff) * AcSpringAridity::BlockMeters + Placement.LocalYcm * 0.01)
						: 0.0f;
					// Tufts can survive on the edge of packed town paths. Fade the
					// oasis response with the same wear curve as the terrain splat.
					const float Unworn = 1.0f - AcSeasonSmoothStep(0.025f, 0.55f, Placement.FieldWear);
					const float Oasis = bMeadow && Streamer && Unworn > 0.0f ?
						Streamer->SampleOasisGrass(PendingBlock->Landblock, RootMeters, Arid) * Unworn : 0.0f;
					const float North = (PendingBlock->Landblock & 255) * 192.0f + static_cast<float>(RootMeters.Y);
					const float MeadowLoad = FMath::Max(Load, AcSeasonSiteCover(AcOasisWinter(0.0f, Oasis),
						North, static_cast<float>(RootMeters.Z)));
					CustomData.Add(BiomePathWinterLoad(WinterRole, MeadowLoad, Placement.FieldWear));
					CustomData.Add(Arid * (1.0f - Oasis));
					if (bMeadow)
					{
						const float Exposure = AcOasisAutumn(Autumn.Exposure(RootMeters.X, RootMeters.Y), Oasis);
						const float Woodland = Streamer ? Streamer->SampleAutumnWoodland(PendingBlock->Landblock, RootMeters) : 0.0f;
						CustomData.Add(Exposure);
						CustomData.Add(Woodland);
						if (bPasture)
						{
							CustomData.Add(AcAutumnGround::RustStand(PendingBlock->Landblock, RootMeters, Exposure, Woodland));
						}
					}
				}
			}
			Component->AddInstances(VisibleTransforms, false, false, false);
			const int32 LastInstanceIndex = Component->GetInstanceCount() - 1;
			if (LastInstanceIndex - FirstInstanceIndex + 1 != BatchCount ||
				!static_cast<UInstancedStaticMeshComponent*>(Component)->SetCustomData(
					FirstInstanceIndex, LastInstanceIndex, CustomData, false))
			{
				if (AActor* Actor = PendingBlock->Actor.Get())
				{
					Actor->Destroy();
				}
				MarkBlockFailed(FailedBlocks, PendingBlock->Landblock,
					TEXT("staged instance batch did not commit atomically"));
				PendingBlock.Reset();
				return;
			}
			if (Group.Layer == EAcBiomeDressingLayer::Meso)
			{
				for (int32 Offset = 0; Offset < BatchCount; ++Offset)
				{
					const FAcBiomeDressingPlacement& Placement =
						Group.Placements[FirstPlacementIndex + Offset];
					FPendingBlock::FMesoInstance& Meso =
						PendingBlock->MesoInstances.AddDefaulted_GetRef();
					Meso.Component = Component;
					Meso.InstanceIndex = FirstInstanceIndex + Offset;
					Meso.VisibleTransform = VisibleTransforms[Offset];
					Meso.PlannerInput.PlacementKey = Placement.PlacementKey;
					Meso.PlannerInput.WorldXcm =
						static_cast<int64>((PendingBlock->Landblock >> 8) & 0xFFu) *
						static_cast<int64>(AcUtil::AcLandblockMeters * AcUtil::AcToUe) +
						Placement.LocalXcm;
					Meso.PlannerInput.WorldYcm =
						static_cast<int64>(PendingBlock->Landblock & 0xFFu) *
						static_cast<int64>(AcUtil::AcLandblockMeters * AcUtil::AcToUe) +
						Placement.LocalYcm;
					Meso.PlannerInput.WorldZcm = Placement.LocalZcm;
				}
			}
			PendingBlock->PlacementIndex += BatchCount;
			PendingBlock->AddedInstances += BatchCount;
			Remaining -= BatchCount;
		}
		if (PendingBlock->PlacementIndex == Group.Placements.Num())
		{
			AcInstancedLod::MatchComponentSwaps(*Component);
			AcInstancedLod::BuildTree(*Component);
			Component->MarkRenderStateDirty();
			++PendingBlock->GroupIndex;
			PendingBlock->PlacementIndex = 0;
		}
	}
	if (PendingBlock->GroupIndex != PendingBlock->Groups.Num())
	{
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	const uint64 CommitStartCycles = FPlatformTime::Cycles64();
#endif
	AActor* Actor = PendingBlock->Actor.Get();
	if (!Actor)
	{
		if (PendingBlock->bAwaitingResponseRegistration)
		{
			DestroyBlock(PendingBlock->Landblock, true);
			RestoreReplacedBlock(PendingBlock->Landblock, PendingBlock->ReplacedBlock);
		}
		MarkBlockFailed(FailedBlocks, PendingBlock->Landblock, TEXT("staged actor was destroyed"));
		PendingBlock.Reset();
		return;
	}
	if (!PendingBlock->bAwaitingResponseRegistration)
	{
		if (!ResponsePresentation)
		{
			Actor->Destroy();
			MarkBlockFailed(FailedBlocks, PendingBlock->Landblock,
				TEXT("biome response registration failed: resolver unavailable"));
			PendingBlock.Reset();
			return;
		}
		// If rebuilding a resident block in place, unregister the old response handles now so the
		// replacement can claim the same StableGroupKey, but keep the old block intact (visible
		// actor and Meso registration) until the replacement reveals -- and restore it on failure (#8219).
		FCommittedBlock OldBlock;
		if (CommittedActors.RemoveAndCopyValue(PendingBlock->Landblock, OldBlock))
		{
			if (OldBlock.bRevealed)
			{
				CommittedComponentCount -= OldBlock.ComponentCount;
				CommittedInstanceCount -= OldBlock.InstanceCount;
			}
			ResponsePresentation->UnregisterResponseGroups(OldBlock);
			PendingBlock->ReplacedBlock = MakeUnique<FCommittedBlock>(MoveTemp(OldBlock));
		}
		FCommittedBlock& Staged = CommittedActors.Add(PendingBlock->Landblock);
		Staged.Actor = Actor;
		Staged.Clearings = MoveTemp(PendingBlock->Clearings);
		for (int32 Index = 0; Index < PendingBlock->Groups.Num(); ++Index)
		{
			if (PendingBlock->Groups[Index].Layer == EAcBiomeDressingLayer::Meso)
			{
				Staged.MesoComponents.Add(PendingBlock->Components[Index]);
			}
			const FGroupPlan& Group = PendingBlock->Groups[Index];
			if (Group.FlowerSlot != INDEX_NONE)
			{
				FCommittedBlock::FFlowerGroup& Flower = Staged.Flowers.AddDefaulted_GetRef();
				Flower.Component = PendingBlock->Components[Index];
				Flower.BindingIndex = Group.BindingIndex;
				Flower.Slot = Group.FlowerSlot;
			}
		}
		Staged.MesoInstances = MoveTemp(PendingBlock->MesoInstances);
		Staged.ComponentCount = PendingBlock->Components.Num();
		Staged.InstanceCount = PendingBlock->AddedInstances;
		FString ResponseError;
		if (!ResponsePresentation->RegisterResponseGroups(
				PendingBlock->Landblock, *PendingBlock, Staged, ResponseError))
		{
			CommittedActors.Remove(PendingBlock->Landblock);
			Actor->Destroy();
			RestoreReplacedBlock(PendingBlock->Landblock, PendingBlock->ReplacedBlock);
			MarkBlockFailed(FailedBlocks, PendingBlock->Landblock,
				FString::Printf(TEXT("biome response registration failed: %s"), *ResponseError));
			PendingBlock.Reset();
			return;
		}
		PendingBlock->bAwaitingResponseRegistration = true;
	}
	FCommittedBlock& Committed = CommittedActors.FindChecked(PendingBlock->Landblock);
	if (ResponsePresentation) { ResponsePresentation->RefreshResponseRegistrations(CommittedActors); }
	if (SurfaceResponse &&
		SurfaceResponse->GetEnvironmentPresentationState().bSpatialServicesValid &&
		Committed.ResponseGroups.ContainsByPredicate(
			[](const FCommittedBlock::FResponseGroup& Group)
			{
				// A group a full response table deferred gets its spatial handle only once it
				// registers, so it cannot hold the reveal.
				return Group.SurfaceHandle.IsValid() && !Group.SpatialHandle.IsValid();
			}))
	{
		// ADR 0029's per-frame mutation cap is transient. Keep the actor atomically hidden and
		// retry on later frames instead of converting temporary pressure into a permanent block fail.
		return;
	}
	UpdateFlowers(PendingBlock->Landblock, Committed);
	for (int32 Index = 0; Index < PendingBlock->Components.Num(); ++Index)
	{
		if (UInstancedStaticMeshComponent* Component =
			PendingBlock->Components[Index].Get())
		{
			Component->SetVisibility(
				PendingBlock->Groups[Index].Layer == EAcBiomeDressingLayer::Micro, true);
		}
	}
	Actor->SetActorHiddenInGame(false);
	RevealHoltburgStoneCamera(*Actor);
	if (PendingBlock->ReplacedBlock)
	{
		RetireReplacedBlock(PendingBlock->Landblock, *PendingBlock->ReplacedBlock, true);
	}
	Committed.bRevealed = true;
	CommittedComponentCount += PendingBlock->Components.Num();
	CommittedInstanceCount += PendingBlock->AddedInstances;
	MesoResolver->RegisterCommittedBlock(PendingBlock->Landblock, Committed);
#if WITH_DEV_AUTOMATION_TESTS
	LastCommitMilliseconds = static_cast<float>(FPlatformTime::ToMilliseconds64(
		FPlatformTime::Cycles64() - CommitStartCycles));
#endif
	PendingBlock.Reset();
}

void UAcBiomeDressingDomain::RetireBlockActor(AActor& Actor)
{
	AcWorldStreamerPrivate::RetireStreamedActor(&Actor, RetiredBlockActors);
}

void UAcBiomeDressingDomain::DrainRetiredBlocks(bool bUnbounded)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_Retire);
	AcWorldStreamerPrivate::DrainRetiredStreamActors(
		RetiredBlockActors, bUnbounded ? 0.0 : FPlatformTime::Seconds() + 0.002);
}

void UAcBiomeDressingDomain::DestroyBlock(uint32 Landblock, bool bDeferDestruction)
{
	CSV_SCOPED_TIMING_STAT_EXCLUSIVE(AcBiome_DestroyBlock);
	FCommittedBlock Committed;
	if (!CommittedActors.RemoveAndCopyValue(Landblock, Committed))
	{
		return;
	}
	if (Committed.bRevealed)
	{
		CommittedComponentCount -= Committed.ComponentCount;
		CommittedInstanceCount -= Committed.InstanceCount;
	}
	if (ResponsePresentation) { ResponsePresentation->UnregisterResponseGroups(Committed); }
	if (Committed.StreamGeneration != 0)
	{
		MesoResolver->StreamOutLandblock(Landblock, Committed.StreamGeneration);
	}
	if (AActor* Resolved = Committed.Actor.Get())
	{
		if (!AcWorldTeardown::IsWorldTearingDown(Resolved->GetWorld()))
		{
			if (bDeferDestruction) { RetireBlockActor(*Resolved); }
			else { Resolved->Destroy(); }
		}
	}
}

void UAcBiomeDressingDomain::CancelPendingLoadsForTeardown()
{
	TownGroundLoad.Reset();
	LawnClumpLoad.Reset();
	++BlockPlanGeneration;
	ReadyBlockPlan.Reset();
}

void UAcBiomeDressingDomain::FlushDepartedBlocks()
{
	TArray<uint32> Remove;
	for (const TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		if (!WantedLandblocks.Contains(Pair.Key)) { Remove.Add(Pair.Key); }
	}
	for (const uint32 Landblock : Remove) { DestroyBlock(Landblock, true); }
}

void UAcBiomeDressingDomain::RetireReplacedBlock(
	uint32 Landblock, FCommittedBlock& Replaced, bool bDeferDestruction)
{
	if (Replaced.StreamGeneration != 0)
	{
		MesoResolver->StreamOutLandblock(Landblock, Replaced.StreamGeneration);
	}
	if (AActor* Resolved = Replaced.Actor.Get())
	{
		if (!AcWorldTeardown::IsWorldTearingDown(Resolved->GetWorld()))
		{
			if (bDeferDestruction) { RetireBlockActor(*Resolved); }
			else { Resolved->Destroy(); }
		}
	}
}

void UAcBiomeDressingDomain::RestoreReplacedBlock(
	uint32 Landblock, TUniquePtr<FCommittedBlock>& Replaced)
{
	if (!Replaced)
	{
		return;
	}
	FCommittedBlock& Restored = CommittedActors.Add(Landblock, MoveTemp(*Replaced));
	Replaced.Reset();
	if (Restored.bRevealed)
	{
		CommittedComponentCount += Restored.ComponentCount;
		CommittedInstanceCount += Restored.InstanceCount;
	}
	if (ResponsePresentation)
	{
		ResponsePresentation->RefreshResponseRegistrations(CommittedActors);
	}
}

void UAcBiomeDressingDomain::MarkResidentBlocksForRebuild()
{
	TownGroundLoad.Reset();
	LawnClumpLoad.Reset();
	++BlockPlanGeneration;
	ReadyBlockPlan.Reset();
	if (PendingBlock)
	{
		if (PendingBlock->bAwaitingResponseRegistration)
		{
			DestroyBlock(PendingBlock->Landblock, true);
			RestoreReplacedBlock(PendingBlock->Landblock, PendingBlock->ReplacedBlock);
		}
		else if (AActor* Actor = PendingBlock->Actor.Get())
		{
			RetireBlockActor(*Actor);
		}
		PendingBlock.Reset();
	}
	for (TPair<uint32, FCommittedBlock>& Pair : CommittedActors)
	{
		Pair.Value.bNeedsRebuild = true;
	}
	FailedBlocks.Reset();
}

void UAcBiomeDressingDomain::DestroyAll()
{
	TownGroundLoad.Reset();
	LawnClumpLoad.Reset();
	DrainRetiredBlocks(true);
	++BlockPlanGeneration;
	ReadyBlockPlan.Reset();
	// Do not wait for the old worker. It owns only immutable snapshots, and its
	// generation will be rejected when it finishes.
	if (PendingBlock)
	{
		if (!PendingBlock->bAwaitingResponseRegistration)
		{
			if (AActor* Actor = PendingBlock->Actor.Get())
			{
				AcWorldTeardown::DestroyActorUnlessTearingDown(Actor);
			}
		}
		if (PendingBlock->ReplacedBlock)
		{
			RetireReplacedBlock(PendingBlock->Landblock, *PendingBlock->ReplacedBlock, false);
		}
		PendingBlock.Reset();
	}
	// The world left for the character list goes a slice at a time behind its cover, the ground cover with it (#9567).
	const bool bInSlices = Streamer && TeleportGate && TeleportGate->HidesWorldLeft();
	TArray<uint32> Landblocks;
	CommittedActors.GetKeys(Landblocks);
	for (uint32 Landblock : Landblocks)
	{
		FCommittedBlock& Block = CommittedActors.FindChecked(Landblock);
		AActor* Actor = bInSlices ? Block.Actor.Get() : nullptr;
		if (Actor)
		{
			Block.Actor.Reset();
			Streamer->RetireDepartedActor(*Actor);
		}
		DestroyBlock(Landblock);
	}
	CommittedActors.Reset();
	CommittedComponentCount = 0;
	CommittedInstanceCount = 0;
}
