#include "AcSpringPetalDomain.h"

#include "AcBridgeSubsystem.h"
#include "AcAutumnCrown.ush"
#include "AcInstancedLod.h"
#include "AcPresentationFrame.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonAssets.h"
#include "AcSeasonCover.ush"
#include "AcSeasonDomain.h"
#include "AcWaterDomain.h"
#include "AcWeatherDomain.h"
#include "AcWorldStreamer.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcFrameMath.h"
#include "Util/AcParticleWind.h"
#include "Util/AcWindGust.h"

#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshSocket.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Math/RandomStream.h"

static TAutoConsoleVariable<int32> CVarAutumnLeafFall(
	TEXT("ac.Seasons.LeafFall"), 1,
	TEXT("Allow nearby Autumn broadleaves to shed in the wind. Does not affect the settled litter."));

static TAutoConsoleVariable<int32> CVarSeasonsPetals(
	TEXT("ac.Seasons.Petals"),
	1,
	TEXT("Spring petal falls (#8031): 1 blooming crowns near the camera shed a few petals (default), 0 off."),
	ECVF_Default);

/** The placeholder petal until the crowns bring their own: a flattened basic sphere (radius 50 cm). */
static const TCHAR* const PetalMeshPath = TEXT("/Engine/BasicShapes/Sphere.Sphere");
static const TCHAR* const PetalMaterialPath = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
static constexpr double PetalMeshRadiusCm = 50.0;
/** A petal's length, width and thickness, cm: several times life size, so the placeholder reads at gameplay distance. */
static constexpr double PetalLengthCm = 9.5;
static constexpr double PetalWidthCm = 6.6;
static constexpr double PetalThicknessCm = 0.5;
/** Points a mesh without Shoot_NN sockets sheds from. */
static constexpr int32 FallbackShootCount = 16;
/** A trace that ends this close to the streamed terrain landed on the ground itself, cm. */
static constexpr float GroundToleranceCm = 25.0f;

void UAcSpringPetalDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Season = Owner.GetDomain<UAcSeasonDomain>();
	Water = Owner.GetDomain<UAcWaterDomain>();
	WeatherDomain = Owner.GetDomain<UAcWeatherDomain>();
	Streamer = Owner.GetDomain<UAcWorldStreamer>();
	EnvironmentInteraction = Owner.GetDomain<UAcEnvironmentInteractionDomain>();
}

void UAcSpringPetalDomain::Deinitialize()
{
	ReleaseMoundDemand();
	NearbyMounds.Reset();
	ActiveMoundContacts.Reset();
	MoundMovers.Reset();
	ClearBlossom();
	DestroyRig();
	Season = nullptr;
	Water = nullptr;
	WeatherDomain = nullptr;
	Streamer = nullptr;
	EnvironmentInteraction = nullptr;
}

void UAcSpringPetalDomain::OnBridgeLost()
{
	ReleaseMoundDemand();
	NearbyMounds.Reset();
	ActiveMoundContacts.Reset();
	MoundMovers.Reset();
	ClearBlossom();
	DestroyRig();
}

void UAcSpringPetalDomain::ClearBlossom()
{
	for (auto& Pair : BlockBlossoms)
	{
		if (UInstancedStaticMeshComponent* Component = Pair.Value.Component.Get())
		{
			Component->DestroyComponent();
		}
	}
	BlockBlossoms.Reset();
	if (BlossomRig)
	{
		BlossomRig->Destroy();
		BlossomRig = nullptr;
	}
	NextBlossomSearch = 0.0;
	LastBlossomResidencyRevision = MAX_uint64;
}

int32 UAcSpringPetalDomain::CountFittedBlossoms() const
{
	int32 Total = 0;
	for (const auto& Pair : BlockBlossoms)
	{
		Total += Pair.Value.InstanceCount;
	}
	return Total;
}

bool UAcSpringPetalDomain::EnsureBlossomMesh()
{
	if (BlossomMesh)
	{
		return true;
	}
	if (bTriedBlossom)
	{
		return false;
	}
	bTriedBlossom = true;
	BlossomMesh = LoadObject<UStaticMesh>(nullptr, AcSeasonAssets::AppleBlossomMesh);
	const UStaticMeshSocket* Marker = BlossomMesh ? BlossomMesh->FindSocket(TEXT("AcBlossomCrown")) : nullptr;
	if (!Marker || Marker->Tag != TEXT("species=apple"))
	{
		BlossomMesh = nullptr;
	}
	return BlossomMesh != nullptr;
}

bool UAcSpringPetalDomain::EnsureBlossomRig(UWorld& World)
{
	if (BlossomRig && BlossomRig->GetWorld() != &World)
	{
		ClearBlossom();
	}
	if (BlossomRig && BlossomRig->GetRootComponent())
	{
		return true;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	BlossomRig = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!BlossomRig)
	{
		return false;
	}
	USceneComponent* NeutralRoot = NewObject<USceneComponent>(BlossomRig, TEXT("BlossomRigRoot"), RF_Transient);
	NeutralRoot->SetMobility(EComponentMobility::Static);
	BlossomRig->SetRootComponent(NeutralRoot);
	NeutralRoot->RegisterComponent();
	return true;
}

uint64 UAcSpringPetalDomain::HashBlossomPlacements(const TArray<FBlossomPlacement>& Placements, const FVector& Origin)
{
	uint64 Hash = static_cast<uint64>(Placements.Num()) * 0x9E3779B97F4A7C15ull;
	auto Mix = [&Hash](uint64 Value)
	{
		Hash ^= Value + 0x9E3779B97F4A7C15ull + (Hash << 6) + (Hash >> 2);
	};
	for (const FBlossomPlacement& Entry : Placements)
	{
		const FVector AbsLoc = Entry.Transform.GetLocation() + Origin;
		const FQuat Rot = Entry.Transform.GetRotation();
		const FVector Scale = Entry.Transform.GetScale3D();
		Mix(Entry.HostHash);
		Mix(static_cast<uint64>(FMath::RoundToInt64(AbsLoc.X)));
		Mix(static_cast<uint64>(FMath::RoundToInt64(AbsLoc.Y)));
		Mix(static_cast<uint64>(FMath::RoundToInt64(AbsLoc.Z)));
		Mix(static_cast<uint64>(FMath::RoundToInt64(Rot.Z * 1000.0)));
		Mix(static_cast<uint64>(FMath::RoundToInt64(Scale.X * 1000.0)));
		Mix(static_cast<uint64>(FMath::RoundToInt64(Entry.Window * 10000.0)));
	}
	return Hash;
}

void UAcSpringPetalDomain::SyncBlossomBlocks(UWorld& World, bool bSpring, const TSet<uint32>& PlacedBlocks,
	TFunctionRef<void(uint32, TArray<FBlossomPlacement>&)> GatherBlock,
	TFunctionRef<void(UInstancedStaticMeshComponent&, uint32)> StyleComponent)
{
	if (!bSpring)
	{
		if (!BlockBlossoms.IsEmpty() || BlossomRig != nullptr)
		{
			ClearBlossom();
		}
		return;
	}

	// Retire blossom components for any landblock that has unloaded.
	for (auto It = BlockBlossoms.CreateIterator(); It; ++It)
	{
		if (!PlacedBlocks.Contains(It.Key()))
		{
			if (UInstancedStaticMeshComponent* Component = It.Value().Component.Get())
			{
				Component->DestroyComponent();
			}
			It.RemoveCurrent();
		}
	}

	const FVector Origin(World.OriginLocation);
	TArray<FBlossomPlacement> Placements;
	TArray<FTransform> Transforms;
	TArray<float> Windows;
	for (const uint32 Word : PlacedBlocks)
	{
		Placements.Reset();
		GatherBlock(Word, Placements);
		if (Placements.IsEmpty())
		{
			FBlockBlossom Removed;
			if (BlockBlossoms.RemoveAndCopyValue(Word, Removed))
			{
				if (UInstancedStaticMeshComponent* Component = Removed.Component.Get())
				{
					Component->DestroyComponent();
				}
			}
			continue;
		}
		const uint64 Signature = HashBlossomPlacements(Placements, Origin);
		if (const FBlockBlossom* Existing = BlockBlossoms.Find(Word);
			Existing && Existing->Component && Existing->Signature == Signature)
		{
			continue;
		}
		if (!EnsureBlossomMesh() || !EnsureBlossomRig(World))
		{
			continue;
		}
		if (FBlockBlossom* Existing = BlockBlossoms.Find(Word); Existing && Existing->Component)
		{
			Existing->Component->DestroyComponent();
			Existing->Component = nullptr;
		}
		UInstancedStaticMeshComponent* Comp = AcInstancedLod::NewComponent(*BlossomRig);
		AcInstancedLod::SeedVariation(*Comp, (0xB10550ull << 32) | static_cast<uint64>(Word));
		Comp->SetupAttachment(BlossomRig->GetRootComponent());
		Comp->SetMobility(BlossomRig->GetRootComponent()->Mobility);
		Comp->SetStaticMesh(BlossomMesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetGenerateOverlapEvents(false);
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(true);
		Comp->SetAffectDistanceFieldLighting(false);
		Comp->SetAffectDynamicIndirectLighting(false);
		Comp->SetVisibleInRayTracing(false);
		Comp->NumCustomDataFloats = 1;
		Comp->PreAllocateInstancesMemory(Placements.Num());
		BlossomRig->AddInstanceComponent(Comp);
		// Register before AddInstances(bWorldSpace=true) so ComponentToWorld matches BlossomRig
		// even after a world-origin rebase (otherwise instances get offset by the rebase delta).
		Comp->RegisterComponent();

		Transforms.Reset(Placements.Num());
		Windows.Reset(Placements.Num());
		for (const FBlossomPlacement& Entry : Placements)
		{
			Transforms.Add(Entry.Transform);
			Windows.Add(Entry.Window);
		}
		Comp->AddInstances(Transforms, false, /*bWorldSpace=*/true, false);
		Comp->SetCustomData(0, Transforms.Num() - 1, Windows, false);
		StyleComponent(*Comp, Word);
		AcInstancedLod::MatchComponentSwaps(*Comp);
		AcInstancedLod::BuildTree(*Comp);
		Comp->MarkRenderStateDirty();

		FBlockBlossom& Slot = BlockBlossoms.FindOrAdd(Word);
		Slot.Component = Comp;
		Slot.Signature = Signature;
		Slot.InstanceCount = Placements.Num();
	}

	if (BlockBlossoms.IsEmpty() && BlossomRig)
	{
		BlossomRig->Destroy();
		BlossomRig = nullptr;
	}
}

void UAcSpringPetalDomain::UpdateBlossom(const FAcFrameContextV2& Ctx)
{
	// Petal motion may be disabled independently of the fitted art.
	const bool bSpring = Ctx.bInWorld && Ctx.World && Streamer && Season &&
		Season->GetEffectiveSeason() == EAcSeason::Spring;
	if (!bSpring)
	{
		if (!BlockBlossoms.IsEmpty() || BlossomRig != nullptr)
		{
			ClearBlossom();
		}
		return;
	}
	const uint64 ResidencyRevision = Streamer->GetResidencyRevision();
	const double Now = Ctx.World->GetTimeSeconds();
	if (ResidencyRevision == LastBlossomResidencyRevision && Now < NextBlossomSearch)
	{
		return;
	}
	LastBlossomResidencyRevision = ResidencyRevision;
	NextBlossomSearch = Now + 0.5;

	TSet<uint32> PlacedBlocks;
	Streamer->GetPlacedBlocks(PlacedBlocks);
	const FVector Origin(Ctx.World->OriginLocation);
	SyncBlossomBlocks(*Ctx.World, true, PlacedBlocks,
		[this, &Origin](uint32 Word, TArray<FBlossomPlacement>& OutPlacements)
		{
			Streamer->VisitOrchardBlossomHosts(Word,
				[&Origin, &OutPlacements](const UStaticMeshComponent& Host, const FTransform& Tree, int32 Instance)
				{
					const FVector Absolute = Tree.GetLocation() + Origin;
					const float Stage = AcSeasonSpringStageAtUe(
						static_cast<float>(Absolute.Y), static_cast<float>(Absolute.Z));
					const float Window = AcSeasonSpringBloom(AC_SPRING_SPECIES_APPLE, Stage);
					if (Window <= 0.0f)
					{
						return;
					}
					FBlossomPlacement& Entry = OutPlacements.AddDefaulted_GetRef();
					Entry.Transform = Tree;
					Entry.Window = Window;
					Entry.HostHash = (static_cast<uint64>(Host.GetUniqueID()) << 32) |
						static_cast<uint32>(Instance);
				});
		},
		[this](UInstancedStaticMeshComponent& Comp, uint32 Word)
		{
			Streamer->ApplySurfaceWeatherMaterials(&Comp, Word, 0.95f, 1);
		});
}

bool UAcSpringPetalDomain::IsEnabled(const FAcFrameContextV2& Ctx) const
{
	if (!Ctx.bInWorld || !Ctx.World || !Season || !Streamer)
	{
		return false;
	}
	// Neither weight is positive in Default or Original View.
	const bool bSpring = Season->GetSpringWeight() > 0.0f && CVarSeasonsPetals.GetValueOnGameThread() != 0;
	const bool bAutumn = Season->GetAutumnWeight() > 0.0f && CVarAutumnLeafFall.GetValueOnGameThread() != 0 &&
		WeatherDomain && WeatherDomain->GetEffectiveQuality() > 0 && !Ctx.WorldPresentation().bEnclosedInteriorKnown;
	if (!bSpring && !bAutumn)
	{
		return false;
	}
	if (UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion())
	{
		return false;
	}
	return AcUtil::IsOutdoorParticleCell(Ctx.WorldPresentation().PlayerCellId);
}

void UAcSpringPetalDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	UpdateBlossom(Ctx);
	const bool bReducedMotion = UMattekarPlayerSettings::Get()->GetReduceEnvironmentalMotion();
	UWorld* WorldPtr = Ctx.bInWorld ? Ctx.World : nullptr;
	const APlayerController* Controller = WorldPtr ? WorldPtr->GetFirstPlayerController() : nullptr;
	const APlayerCameraManager* Camera = Controller ? Controller->PlayerCameraManager.Get() : nullptr;
	bool bMoundExtrasAllowed = false;
	if (WorldPtr && Camera)
	{
		FollowOrigin(*WorldPtr);
		bMoundExtrasAllowed = UpdateMoundInteractions(Ctx, *WorldPtr, Camera->GetCameraLocation(), bReducedMotion);
	}
	else
	{
		ActiveMoundContacts.Reset();
		NearbyMounds.Reset();
		NearbyMoundsUnion.Init();
		MoundMovers.Reset();
		ReleaseMoundDemand();
	}
	bEnabled = WorldPtr && Camera && IsEnabled(Ctx);
	const bool bMoundLeavesActive = bMoundExtrasAllowed && !bReducedMotion && HasAnyMoundLeaf();
	CrownCount = 0;
	PeakBloom = 0.0f;
	if (!bEnabled && !bMoundLeavesActive)
	{
		if (!Simulation.GetPetals().IsEmpty() || !FloatingLeaves.IsEmpty() || MoundLeafActiveCount > 0)
		{
			Clear();
		}
		return;
	}
	UWorld& World = *WorldPtr;
	if (bEnabled)
	{
		if (!EnsureRig(World))
		{
			Clear();
			return;
		}
	}
	CachedCrowns.Reset();
	FVector Wind = FVector::ZeroVector;
	if (bEnabled)
	{
		Wind = GatherCrowns(World, Camera->GetCameraLocation(), Camera->GetCameraRotation().Vector(), CachedCrowns);
		if (LeafMesh && Water && Season->GetAutumnWeight() > 0.0f)
		{
			GatherFloatingLeaves(World, Camera->GetCameraLocation());
		}
	}
	else if (UMaterialParameterCollectionInstance* Collection = Weather ? World.GetParameterCollectionInstance(Weather) : nullptr)
	{
		FLinearColor RawWind = FLinearColor::Transparent;
		if (Collection->GetVectorParameterValue(TEXT("BiomeWind"), RawWind))
		{
			Wind = FVector(RawWind.R, RawWind.G, 0.0) * AcUtil::AcToUe;
		}
	}
	CrownCount = CachedCrowns.Num();
	for (const AcSpringPetals::FCrown& Crown : CachedCrowns)
	{
		PeakBloom = FMath::Max(PeakBloom, Crown.Bloom);
	}
	const double SimStart = (!bEnabled && bMoundLeavesActive) ? FPlatformTime::Seconds() : 0.0;
	Simulation.Tick(World.GetTimeSeconds(), Dt, CachedCrowns, Wind, true,
		[this, &World](const FVector& From, float& OutGroundZ) { return FindGround(World, From, OutGroundZ); });
	if (SimStart > 0.0)
	{
		MoundPerf.LeafSimUs += (FPlatformTime::Seconds() - SimStart) * 1e6;
	}
	Draw();
}

int32 UAcSpringPetalDomain::ShakeCrowns(UWorld& World, const FVector& AbsoluteCm, const FVector& Direction,
	float RangeCm, bool bStrong)
{
	if (!bEnabled || !Rig || Rig->GetWorld() != &World || CachedCrowns.IsEmpty() || RangeCm <= 0.0f)
	{
		return 0;
	}
	const FVector Strike = AbsoluteCm - FVector(World.OriginLocation);
	const double RangeSquared = FMath::Square(static_cast<double>(RangeCm));
	const FVector Flight = FVector(Direction.X, Direction.Y, 0.0).GetSafeNormal();
	const bool bAutumn = Season && Season->GetAutumnWeight() > 0.0f;
	const int32 MaxBurst = bAutumn ? (bStrong ? 6 : 4) : (bStrong ? 9 : 6);
	const double PushSpeed = bStrong ? 380.0 : 260.0;
	const double Now = World.GetTimeSeconds();
	int32 Total = 0;
	for (const AcSpringPetals::FCrown& Crown : CachedCrowns)
	{
		if (Crown.Shoots.IsEmpty())
		{
			continue;
		}
		FVector Centre{FVector::ZeroVector};
		for (const AcSpringPetals::FShoot& Shoot : Crown.Shoots)
		{
			Centre += Shoot.Location;
		}
		Centre /= static_cast<double>(Crown.Shoots.Num());
		if (FVector::DistSquared2D(Strike, Centre) > RangeSquared || FMath::Abs(Strike.Z - Centre.Z) > 850.0)
		{
			continue;
		}
		const FVector Outward = FVector(Centre.X - Strike.X, Centre.Y - Strike.Y, 0.0).GetSafeNormal();
		const FVector Push = (Outward + Flight * 0.5).GetSafeNormal() * PushSpeed;
		Total += Simulation.ShakeCrown(Now, Crown, MaxBurst, Push,
			[this, &World](const FVector& From, float& OutGroundZ) { return FindGround(World, From, OutGroundZ); });
	}
	if (Total > 0)
	{
		Draw();
	}
	return Total;
}

int32 UAcSpringPetalDomain::ScatterAutumnLeaves(UWorld& World, const FVector& GroundAbsoluteCm,
	const FVector& Direction, float LitterDensity, bool bForceWind, float Turn, bool bTrail,
	float RadiusOverrideCm, int32 MaxBurstOverride)
{
	if (!bEnabled || !LeafMesh || !Rig || Rig->GetWorld() != &World || !Season || Season->GetAutumnWeight() <= 0.0f ||
		LitterDensity <= 0.0f)
	{
		return 0;
	}
	const FVector OriginUe = GroundAbsoluteCm - FVector(World.OriginLocation);
	const float Scale = FMath::Clamp(LitterDensity, 0.35f, 1.0f);
	const int32 Burst = MaxBurstOverride > 0
		? FMath::Max(1, FMath::RoundToInt(MaxBurstOverride * Scale))
		: FMath::Max(2, FMath::RoundToInt((bForceWind ? 13.0f : 7.0f) * Scale));
	const float RadiusCm = RadiusOverrideCm > 0.0f ? RadiusOverrideCm : (bForceWind ? 180.0f : 115.0f);
	const int32 Scattered = Simulation.ScatterGroundLeaves(OriginUe, Direction, RadiusCm, Burst, bForceWind, Turn,
		[this, &World](const FVector& From, float& OutGroundZ) { return FindGround(World, From, OutGroundZ); }, bTrail);
	if (Scattered > 0)
	{
		Draw();
	}
	return Scattered;
}

int32 UAcSpringPetalDomain::ScatterSpringMeadowPetals(UWorld& World, const FVector& GroundAbsoluteCm,
	const FVector& Direction, float RadiusCm, int32 MaxBurst, bool bStrong, bool bTrail)
{
	if (!bEnabled || !Instances || !Rig || Rig->GetWorld() != &World || !Season || Season->GetSpringWeight() <= 0.0f ||
		MaxBurst <= 0)
	{
		return 0;
	}
	const FVector OriginUe = GroundAbsoluteCm - FVector(World.OriginLocation);
	const int32 Scattered = Simulation.ScatterGroundPetals(OriginUe, Direction, RadiusCm, MaxBurst, bStrong, bTrail,
		[this, &World](const FVector& From, float& OutGroundZ) { return FindGround(World, From, OutGroundZ); });
	if (Scattered > 0)
	{
		Draw();
	}
	return Scattered;
}

FString UAcSpringPetalDomain::DescribeStatus() const
{
	int32 MoundLeaves = 0;
	for (const AcSpringPetals::FPetal& Petal : Simulation.GetPetals())
	{
		if (Petal.MoundWinterCover.IsSet())
		{
			++MoundLeaves;
		}
	}
	const bool bAutumnActive = LeafMesh && bEnabled && Season && Season->GetAutumnWeight() > 0.0f;
	return FString::Printf(
		TEXT("petals enabled=%d crowns=%d peak_bloom=%.2f falling=%d resting=%d fitted=%d blossom_blocks=%d leaves=%d floating=%d mounds=%d mound_bodies=%d mound_leaves=%d"),
		bEnabled ? 1 : 0, CrownCount, PeakBloom, Simulation.CountFalling(), Simulation.CountResting(),
		CountFittedBlossoms(), BlockBlossoms.Num(),
		bAutumnActive ? 1 : 0, FloatingLeaves.Num(),
		NearbyMounds.Num(), ActiveMoundContacts.Num(), MoundLeaves);
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GSeasonsPetalsStatusCommand(
	TEXT("ac.Seasons.Petals.Status"),
	TEXT("Print Spring petal or Autumn leaf counts, in the air and at rest."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			const UAcSpringPetalDomain* Petals = Bridge ? Bridge->GetDomain<UAcSpringPetalDomain>() : nullptr;
			Output.Log(Petals ? *Petals->DescribeStatus() : TEXT("petals unavailable (no bridge world)"));
		}));

FVector UAcSpringPetalDomain::GatherCrowns(UWorld& World, const FVector& Camera, const FVector& Forward,
	TArray<AcSpringPetals::FCrown>& OutCrowns, bool bRequireRecentlyRendered)
{
	struct FCandidate
	{
		double DistanceSquared = 0.0;
		AcSpringPetals::FCrown Crown;
	};
	TArray<FCandidate> Candidates;
	const FVector Origin(World.OriginLocation);
	const float SpringWeight = Season ? Season->GetSpringWeight() : 0.0f;
	const bool bAutumn = Season && Season->GetAutumnWeight() > 0.0f;
	AcWindGust::FState Field;
	if (UMaterialParameterCollectionInstance* Collection = Weather ? World.GetParameterCollectionInstance(Weather) : nullptr)
	{
		FLinearColor Wind = FLinearColor::Transparent;
		FLinearColor Phase = FLinearColor::Transparent;
		Collection->GetVectorParameterValue(TEXT("BiomeWind"), Wind);
		Collection->GetVectorParameterValue(TEXT("WindPhaseOffset"), Phase);
		Collection->GetScalarParameterValue(TEXT("SnowWindBlend"), Field.SnowBlend);
		Field.Wind = FVector2D(Wind.R, Wind.G);
		Field.PhaseOffset = FVector2D(Phase.R, Phase.G);
	}
	const bool bGatherBlossoms = SpringWeight > 0.0f && !BlockBlossoms.IsEmpty();
	const bool bGatherLeaves = bAutumn && LeafMesh != nullptr;
	if (!bGatherBlossoms && !bGatherLeaves)
	{
		return FVector(Field.Wind, 0.0) * AcUtil::AcToUe;
	}
	const float Rain = WeatherDomain ? WeatherDomain->GetSurfaceRainIntensity() : 0.0f;
	const float LeafWeight = bGatherLeaves ? Season->GetAutumnWeight() *
		(1.0f - 0.65f * FMath::Clamp(Rain, 0.0f, 1.0f)) : 0.0f;
	auto Consider = [&](const UStaticMeshComponent& Component, const FTransform& Transform, int32 Instance, bool bAsLeaf)
	{
		const FVector Location = Transform.GetLocation();
		const double DistanceSquared = FVector::DistSquared(Location, Camera);
		if (DistanceSquared > FMath::Square(AcSpringPetals::NearDistanceCm))
		{
			return;
		}
		// A crown well behind the camera sheds unseen; one beside it still drops petals into view.
		const FVector ToCrown = Location - Camera;
		if (DistanceSquared > FMath::Square(1500.0) && FVector::DotProduct(ToCrown.GetSafeNormal(), Forward) < 0.25)
		{
			return;
		}
		const FVector Absolute = Location + Origin;
		constexpr double BlockSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
		const int32 X = FMath::FloorToInt32(Absolute.X / BlockSize);
		const int32 Y = FMath::FloorToInt32(-Absolute.Y / BlockSize);
		if (X < 0 || Y < 0 || X >= AcUtil::AcExteriorLandblockCount || Y >= AcUtil::AcExteriorLandblockCount)
		{
			return;
		}
		const uint32 Word = (X << 8) | Y;
		if (Streamer && Streamer->IsWinterClimateProtected(Word) && (bAsLeaf || !Streamer->IsOasisRoot(Word,
			FVector(Absolute.X - X * BlockSize, -Absolute.Y - Y * BlockSize, 0.0) / AcUtil::AcToUe)))
		{
			return;
		}
		const float Bloom = bAsLeaf ? LeafWeight : SpringWeight * AcSeasonSpringBloom(AC_SPRING_SPECIES_APPLE,
			AcSeasonSpringStageAtUe(static_cast<float>(Absolute.Y), static_cast<float>(Absolute.Z)));
		if (Bloom <= 0.0f)
		{
			return;
		}
		FCandidate& Candidate = Candidates.AddDefaulted_GetRef();
		Candidate.DistanceSquared = DistanceSquared;
		Candidate.Crown.Id = Component.GetUniqueID();
		if (Instance != INDEX_NONE)
		{
			Candidate.Crown.Id = (Candidate.Crown.Id << 32) | static_cast<uint32>(Instance);
		}
		if (bAsLeaf)
		{
			Candidate.Crown.LeafTurn = AcAutumnRootTurn(FMath::RoundToInt(Absolute.X * .01), FMath::RoundToInt(-Absolute.Y * .01));
		}
		Candidate.Crown.Bloom = Bloom;
		const double Strength = Field.Wind.Size();
		const FVector Air = AcWindGust::AirVelocity(Field, FVector2D(Absolute), World.GetTimeSeconds());
		if (Strength > 0.20 && Air.Size() >= Strength * (AcWindGust::SteadyAirCmPerSecond + 0.60 * AcWindGust::GustAirCmPerSecond))
		{
			Candidate.Crown.Crest = Air;
			// Front strength is 0.15 + 0.85 * U^2. The 85th percentile is 0.764.
			// Allow a little for the previous pulse's tail, then apply the field's storm lift.
			const float Amount = static_cast<float>(Strength);
			const float Lift = AcWindStrongFronts(AcWindGust::SmoothStep(0.2f, 0.9f, Amount),
				AcWindGust::StormAmount(Amount));
			const float Peak = 0.78f + 0.11f * Lift;
			Candidate.Crown.bStrongFront = Strength >= 0.45 &&
				Air.Size() >= Strength * (AcWindGust::SteadyAirCmPerSecond + Peak * AcWindGust::GustAirCmPerSecond);
		}
		for (const AcSpringPetals::FShoot& Shoot : FindLocalShoots(*Component.GetStaticMesh(), bAsLeaf))
		{
			// The material opens a fan over the next six percent of bloom.
			if (bAsLeaf || Bloom >= Shoot.Opening * .94f + .06f)
			{
				Candidate.Crown.Shoots.Add({Transform.TransformPosition(Shoot.Location), Shoot.Phase});
			}
		}
	};
	if (bGatherBlossoms)
	{
		// Falling petals stay near the player: only inspect blossom blocks around the camera.
		const FVector CamAbs = Camera + Origin;
		constexpr double BlockSize = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
		const int32 BlockX = FMath::FloorToInt32(CamAbs.X / BlockSize);
		const int32 BlockY = FMath::FloorToInt32(-CamAbs.Y / BlockSize);
		for (int32 X = FMath::Max(0, BlockX - 1); X <= FMath::Min(AcUtil::AcExteriorLandblockCount - 1, BlockX + 1); ++X)
		{
			for (int32 Y = FMath::Max(0, BlockY - 1); Y <= FMath::Min(AcUtil::AcExteriorLandblockCount - 1, BlockY + 1); ++Y)
			{
				const uint32 Word = (X << 8) | Y;
				const FBlockBlossom* Block = BlockBlossoms.Find(Word);
				const UInstancedStaticMeshComponent* Mesh = Block ? Block->Component.Get() : nullptr;
				if (!Mesh || !Mesh->IsVisible() || (bRequireRecentlyRendered && !Mesh->WasRecentlyRendered(0.5f)))
				{
					continue;
				}
				const int32 InstanceCount = Mesh->GetInstanceCount();
				for (int32 Index = 0; Index < InstanceCount; ++Index)
				{
					FTransform InstanceTransform = FTransform::Identity;
					if (Mesh->GetInstanceTransform(Index, InstanceTransform, true))
					{
						Consider(*Mesh, InstanceTransform, Index, /*bAsLeaf=*/false);
					}
				}
			}
		}
	}
	if (bGatherLeaves && LeafWeight > 0.0f)
	{
		VisitLeafHosts(World, Camera,
			[&Consider, bRequireRecentlyRendered](const UStaticMeshComponent& Mesh, const FTransform& Transform, int32 Instance)
			{
				if (!bRequireRecentlyRendered || Mesh.WasRecentlyRendered(0.5f))
				{
					Consider(Mesh, Transform, Instance, /*bAsLeaf=*/true);
				}
			});
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.DistanceSquared < B.DistanceSquared; });
	const int32 Count = FMath::Min(Candidates.Num(), AcSpringPetals::MaxCrowns);
	OutCrowns.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		OutCrowns.Add(MoveTemp(Candidates[Index].Crown));
	}
	return FVector(Field.Wind, 0.0) * AcUtil::AcToUe;
}

void UAcSpringPetalDomain::VisitLeafHosts(const UWorld& World, const FVector& Centre,
	TFunctionRef<void(const UStaticMeshComponent&, const FTransform&, int32)> Visit)
{
	if (!Streamer)
	{
		return;
	}
	GatherLeafHosts(World, Centre);
	for (const FLeafHost& Host : LeafHosts)
	{
		const UStaticMeshComponent* Mesh = Host.Tree.Get();
		if (!Mesh || !Mesh->IsRegistered() || !Mesh->GetStaticMesh() || !Mesh->IsVisible() ||
			Mesh->bHiddenInGame || !Mesh->GetOwner() || Mesh->GetOwner()->IsHidden())
		{
			continue;
		}
		FTransform Transform = Mesh->GetComponentTransform();
		if (Host.Instance != INDEX_NONE && !CastChecked<UInstancedStaticMeshComponent>(Mesh)->GetInstanceTransform(
			Host.Instance, Transform, true))
		{
			continue;
		}
		Visit(*Mesh, Transform, Host.Instance);
	}
}

const TArray<AcSpringPetals::FShoot>& UAcSpringPetalDomain::FindLocalShoots(const UStaticMesh& Mesh, bool bLeafMode)
{
	TMap<TObjectKey<UStaticMesh>, TArray<AcSpringPetals::FShoot>>& Cache = bLeafMode ? LocalLeafShoots : LocalShoots;
	if (const TArray<AcSpringPetals::FShoot>* Found = Cache.Find(&Mesh))
	{
		return *Found;
	}
	return Cache.Add(&Mesh, bLeafMode ? ReadLeafShoots(Mesh) : ReadLocalShoots(Mesh));
}

TArray<AcSpringPetals::FShoot> UAcSpringPetalDomain::ReadLocalShoots(const UStaticMesh& Mesh)
{
	TArray<AcSpringPetals::FShoot> Shoots;
	for (const UStaticMeshSocket* Socket : Mesh.Sockets)
	{
		if (!Socket || !Socket->SocketName.ToString().StartsWith(TEXT("Shoot_")))
		{
			continue;
		}
		AcSpringPetals::FShoot& Shoot = Shoots.AddDefaulted_GetRef();
		Shoot.Location = Socket->RelativeLocation;
		FString Phase;
		if (FParse::Value(*Socket->Tag, TEXT("phase="), Phase))
		{
			Shoot.Phase = FMath::Frac(FCString::Atof(*Phase));
		}
		FParse::Value(*Socket->Tag, TEXT("opening="), Shoot.Opening);
	}
	if (Shoots.Num() > 0)
	{
		return Shoots;
	}
	// No authored shoots: spread points through the crown, the upper part of the bounds pulled in from the edge.
	const FBox Bounds = Mesh.GetBoundingBox();
	if (!Bounds.IsValid)
	{
		return Shoots;
	}
	const FVector Size = Bounds.GetSize();
	const FVector Centre(Bounds.GetCenter().X, Bounds.GetCenter().Y, Bounds.Min.Z + Size.Z * 0.72);
	const FVector Reach(Size.X * 0.36, Size.Y * 0.36, Size.Z * 0.22);
	FRandomStream Random(static_cast<int32>(GetTypeHash(Mesh.GetPathName())));
	for (int32 Index = 0; Index < FallbackShootCount; ++Index)
	{
		const FVector Direction = Random.GetUnitVector();
		const float Depth = FMath::Sqrt(Random.FRandRange(0.35f, 1.0f));
		Shoots.Add({Centre + Direction * Reach * Depth, Random.FRand()});
	}
	return Shoots;
}

bool UAcSpringPetalDomain::FindGround(const UWorld& World, const FVector& From, float& OutGroundZ) const
{
	const FVector Absolute = From + FVector(World.OriginLocation);
	float TerrainZ = 0.0f;
	if (!Streamer || !Streamer->GetTerrainHeightAtAcCm(Absolute.X, -Absolute.Y, TerrainZ))
	{
		return false;
	}
	const float GroundZ = TerrainZ - static_cast<float>(World.OriginLocation.Z);
	if (GroundZ >= From.Z)
	{
		return false;
	}
	// The terrain counts only where nothing stands on it: a roof, a wall top, a bench or the tree's own trunk takes
	// the petal out of the air instead.
	FCollisionQueryParams Params(SCENE_QUERY_STAT(AcSpringPetalGround), false);
	if (Rig)
	{
		Params.AddIgnoredActor(Rig);
	}
	FHitResult Hit;
	const FVector End(From.X, From.Y, GroundZ - GroundToleranceCm);
	if (World.LineTraceSingleByChannel(Hit, From, End, ECC_Visibility, Params) &&
		FMath::Abs(Hit.ImpactPoint.Z - GroundZ) > GroundToleranceCm)
	{
		return false;
	}
	OutGroundZ = GroundZ + 0.2f;
	return true;
}

void UAcSpringPetalDomain::FollowOrigin(const UWorld& World)
{
	if (World.OriginLocation != CachedOrigin)
	{
		Simulation.Shift(FVector(CachedOrigin - World.OriginLocation));
		CachedOrigin = World.OriginLocation;
		NextMoundSearch = 0.0;
	}
}

bool UAcSpringPetalDomain::EnsureRig(UWorld& World)
{
	const bool bAutumn = Season->GetAutumnWeight() > 0.0f;
	if (Rig && Rig->GetWorld() != &World)
	{
		DestroyRig();
	}
	if (bAutumn)
	{
		return EnsureLeafMesh(World);
	}
	if (Rig && Instances)
	{
		return true;
	}
	if (bRigFailed)
	{
		return false;
	}
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, PetalMeshPath);
	UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, PetalMaterialPath);
	Weather = LoadObject<UMaterialParameterCollection>(nullptr, AcSeasonAssets::WeatherCollection);
	if (!Mesh || !Parent)
	{
		bRigFailed = true;
		return false;
	}
	if (!Rig)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Rig = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!Rig)
		{
			bRigFailed = true;
			return false;
		}
		USceneComponent* NeutralRoot = NewObject<USceneComponent>(Rig, TEXT("FoliageRigRoot"), RF_Transient);
		NeutralRoot->SetMobility(EComponentMobility::Movable);
		Rig->SetRootComponent(NeutralRoot);
		NeutralRoot->RegisterComponent();
		CachedOrigin = World.OriginLocation;
	}
	auto MakePetalIsm = [this, Mesh, Parent](const TCHAR* Name, const FColor& Tint, USceneComponent* AttachTo)
	{
		UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Parent, Rig);
		Material->SetVectorParameterValue(TEXT("Color"), FLinearColor::FromSRGBColor(Tint));
		UInstancedStaticMeshComponent* Comp = NewObject<UInstancedStaticMeshComponent>(Rig, Name);
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Mesh);
		Comp->SetMaterial(0, Material);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Comp->SetCanEverAffectNavigation(false);
		Comp->SetCastShadow(false);
		Comp->SetGenerateOverlapEvents(false);
		if (AttachTo)
		{
			Comp->SetupAttachment(AttachTo);
		}
		Comp->RegisterComponent();
		return Comp;
	};
	// Petal blush (DIRECTION.md); meadow buttercup gold and stitchwort white for Spring meadow spell trails (#8503).
	Instances = MakePetalIsm(TEXT("SpringPetals"), FColor(0xF1, 0xB7, 0xB1), Rig->GetRootComponent());
	if (!Rig->GetRootComponent())
	{
		Rig->SetRootComponent(Instances);
	}
	ButtercupInstances = MakePetalIsm(TEXT("SpringButtercupPetals"), FColor(0xF2, 0xD0, 0x4B), Instances);
	StitchwortInstances = MakePetalIsm(TEXT("SpringStitchwortPetals"), FColor(0xF7, 0xF8, 0xF3), Instances);
	return true;
}

void UAcSpringPetalDomain::Draw()
{
	if (MoundLeafInstances)
	{
		DrawMoundLeaves();
	}
	if (LeafMesh)
	{
		DrawLeaves();
	}
	if (!Instances)
	{
		return;
	}
	Instances->ClearInstances();
	if (ButtercupInstances)
	{
		ButtercupInstances->ClearInstances();
	}
	if (StitchwortInstances)
	{
		StitchwortInstances->ClearInstances();
	}
	TConstArrayView<AcSpringPetals::FPetal> Petals = Simulation.GetPetals();
	if (Petals.IsEmpty())
	{
		return;
	}
	TArray<FTransform> AppleTransforms;
	TArray<FTransform> ButtercupTransforms;
	TArray<FTransform> StitchwortTransforms;
	AppleTransforms.Reserve(Petals.Num());
	const FVector Scale = FVector(PetalLengthCm, PetalWidthCm, PetalThicknessCm) / (2.0 * PetalMeshRadiusCm);
	for (const AcSpringPetals::FPetal& Petal : Petals)
	{
		if (Petal.LeafTurn.IsSet() || Petal.MoundWinterCover.IsSet())
		{
			continue;
		}
		// A falling petal tumbles about a tilted axis; a resting one lies flat, turned by its phase.
		const FQuat Facing(FVector::UpVector, Petal.Phase);
		const FQuat Rotation = Petal.bResting ? Facing
			: FQuat(FVector(FMath::Cos(Petal.Phase), FMath::Sin(Petal.Phase), 0.4).GetSafeNormal(), Petal.SpinRadians) * Facing;
		const float Size = 1.0f + 0.10f * FMath::Cos(Petal.Phase);
		const FTransform Transform(Rotation, Petal.Location, Scale * (Size * AcSpringPetals::FSimulation::Visibility(Petal)));
		if (Petal.PetalKind == 1u && ButtercupInstances)
		{
			ButtercupTransforms.Add(Transform);
		}
		else if (Petal.PetalKind == 2u && StitchwortInstances)
		{
			StitchwortTransforms.Add(Transform);
		}
		else
		{
			AppleTransforms.Add(Transform);
		}
	}
	if (!AppleTransforms.IsEmpty())
	{
		Instances->AddInstances(AppleTransforms, false, true);
	}
	if (!ButtercupTransforms.IsEmpty() && ButtercupInstances)
	{
		ButtercupInstances->AddInstances(ButtercupTransforms, false, true);
	}
	if (!StitchwortTransforms.IsEmpty() && StitchwortInstances)
	{
		StitchwortInstances->AddInstances(StitchwortTransforms, false, true);
	}
}

void UAcSpringPetalDomain::Clear()
{
	CachedCrowns.Reset();
	LeafHosts.Reset();
	NextLeafSearch = 0.0;
	const bool bDrawn = !Simulation.GetPetals().IsEmpty() || !FloatingLeaves.IsEmpty() || MoundLeafActiveCount > 0;
	FloatingLeaves.Reset();
	NextWaterSearch = 0.0;
	Simulation.Reset();
	if (bDrawn)
	{
		Draw();
	}
}

void UAcSpringPetalDomain::DestroyRig()
{
	FloatingLeaves.Reset();
	NextWaterSearch = 0.0;
	CachedCrowns.Reset();
	Simulation.Reset();
	LocalShoots.Reset();
	LocalLeafShoots.Reset();
	if (Rig)
	{
		Rig->Destroy();
	}
	Rig = nullptr;
	Instances = nullptr;
	ButtercupInstances = nullptr;
	StitchwortInstances = nullptr;
	LeafMesh = nullptr;
	MoundLeafInstances = nullptr;
	MoundLeafMeshAsset = nullptr;
	MoundLeafActiveCount = 0;
	MoundLeafLastWinterAffinity = -1.0f;
	MoundLeafLandblock = MAX_uint32;
	bMoundLeafRigFailed = false;
	MoundLeafTransforms.Reset();
	MoundLeafCoverCache.Reset();
	LeafHosts.Reset();
	NextLeafSearch = 0.0;
}
