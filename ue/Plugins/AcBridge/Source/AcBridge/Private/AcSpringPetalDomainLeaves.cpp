#include "AcSpringPetalDomain.h"

#include "AcAssetLibrary.h"
#include "AcAutumnCrown.ush"
#include "AcBridgeSubsystem.h"
#include "AcPresentationFrame.h"
#include "AcPrimitiveDataSlots.h"
#include "AcSeasonAssets.h"
#include "AcSeasonDomain.h"
#include "AcWinterRoofSnow.h"
#include "AcWorldStreamer.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Math/RandomStream.h"
#include "MattekarRenditionSubsystem.h"
#include "Util/AcFrameMath.h"
#include "Util/AcMeshCollision.h"
#include "Util/AcParticleWind.h"

static TAutoConsoleVariable<int32> CVarMoundExtras(
	TEXT("ac.MoundExtras"), 1,
	TEXT("Leafy mound sound, sparse loose leaves, and winter snow puffs (#9844). 1 on (default), 0 off."));

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GMoundExtrasStatsCommand(
	TEXT("ac.MoundExtras.Stats"),
	TEXT("Print per-part GameThread microsecond cost for #9844 leafy mound extras; pass 'reset' to clear."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			UAcSpringPetalDomain* Petals = Bridge ? Bridge->GetDomain<UAcSpringPetalDomain>() : nullptr;
			const bool bReset = Args.Num() > 0 && Args[0].Equals(TEXT("reset"), ESearchCase::IgnoreCase);
			Output.Log(Petals ? *Petals->DescribeMoundPerfStats(bReset) : TEXT("mound_perf unavailable"));
		}));

TArray<AcSpringPetals::FShoot> UAcSpringPetalDomain::ReadLeafShoots(const UStaticMesh& Mesh)
{
	// The wind importer's clearance can be bigger than the little tree itself.
	// Work in the unpadded local bounds before applying the instance scale and rotation.
	FBox Bounds = Mesh.GetBoundingBox();
	Bounds.Min += Mesh.GetNegativeBoundsExtension();
	Bounds.Max -= Mesh.GetPositiveBoundsExtension();
	TArray<AcSpringPetals::FShoot> Shoots;
	if (!Bounds.IsValid || Bounds.GetSize().GetMin() <= 0.0)
	{
		return Shoots;
	}
	// Stagger points around the lower half of the rounded crown. Leave foliage
	// between the release and the silhouette even on the downwind side.
	const FVector Centre = Bounds.GetCenter();
	const FVector Extent = Bounds.GetExtent();
	FRandomStream Random(static_cast<int32>(GetTypeHash(Mesh.GetPathName())));
	constexpr int32 Count = 20;
	Shoots.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const float Phase = (Index + Random.FRand()) / Count;
		const float Angle = Phase * UE_TWO_PI;
		const float Radius = Random.FRandRange(0.48f, 0.68f);
		const FVector Offset(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), Random.FRandRange(0.10f, 0.36f));
		Shoots.Add({Centre + Offset * Extent, Phase});
	}
	return Shoots;
}

void UAcSpringPetalDomain::GatherLeafHosts(const UWorld& World, const FVector& Camera)
{
	// Cache only the nearby tree handles. Check their visibility, instance
	// transforms and range each tick, so a hidden crown takes its leaves with it.
	const FVector Absolute = Camera + FVector(World.OriginLocation);
	if (World.GetTimeSeconds() < NextLeafSearch && FVector::DistSquared(Absolute, LastSearch) < FMath::Square(300.0))
	{
		return;
	}
	LeafHosts.Reset();
	NextLeafSearch = World.GetTimeSeconds() + 0.35;
	LastSearch = Absolute;
	// The ground leaf material fades away at 32 m. Allow for wind and camera motion.
	constexpr double Range = 3500.0;
	const FBox Search = FBox::BuildAABB(Camera, FVector(Range));
	constexpr double Block = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	constexpr int32 Last = AcUtil::AcExteriorLandblockCount - 1;
	const int32 EndX = FMath::Min(Last, FMath::FloorToInt32((Absolute.X + Range) / Block));
	const int32 EndY = FMath::Min(Last, FMath::FloorToInt32((-Absolute.Y + Range) / Block));
	for (int32 X = FMath::Max(0, FMath::FloorToInt32((Absolute.X - Range) / Block)); X <= EndX; ++X)
	{
		for (int32 Y = FMath::Max(0, FMath::FloorToInt32((-Absolute.Y - Range) / Block)); Y <= EndY; ++Y)
		{
			const uint32 Word = (X << 8) | Y;
			if (!Streamer->UsesDatOutdoors(Word) && !Streamer->IsWinterClimateProtected(Word))
			{
				Streamer->VisitSeasonCrowns(Word, Search, false,
					[this, &Search](UStaticMeshComponent& Tree, const FTransform& Transform, int32 Instance)
					{
						if (Search.IsInside(Transform.GetLocation()))
						{
							LeafHosts.Add(FLeafHost{&Tree, Instance});
						}
					});
			}
		}
	}
}

bool UAcSpringPetalDomain::EnsureLeafMesh(UWorld& World)
{
	if (LeafMesh && IsValid(LeafMesh) && Rig && Rig->GetWorld() == &World)
	{
		return true;
	}
	UMaterialInterface* Leaves = Cast<UMaterialInterface>(FSoftObjectPath(AcSeasonAssets::AutumnLeaves).ResolveObject());
	if (!Leaves)
	{
		Leaves = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::AutumnLeaves);
	}
	if (!Leaves)
	{
		return false;
	}
	if (!Rig || Rig->GetWorld() != &World)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Rig = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!Rig)
		{
			return false;
		}
		USceneComponent* NeutralRoot = NewObject<USceneComponent>(Rig, TEXT("FoliageRigRoot"), RF_Transient);
		NeutralRoot->SetMobility(EComponentMobility::Movable);
		Rig->SetRootComponent(NeutralRoot);
		NeutralRoot->RegisterComponent();
		CachedOrigin = World.OriginLocation;
	}
	if (!Weather)
	{
		Weather = LoadObject<UMaterialParameterCollection>(nullptr, AcSeasonAssets::WeatherCollection);
	}
	LeafMesh = NewObject<UProceduralMeshComponent>(Rig, TEXT("AutumnLeafFall"), RF_Transient);
	if (Rig->GetRootComponent())
	{
		LeafMesh->SetupAttachment(Rig->GetRootComponent());
	}
	else
	{
		Rig->SetRootComponent(LeafMesh);
	}
	LeafMesh->SetMobility(EComponentMobility::Movable);
	LeafMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	LeafMesh->SetGenerateOverlapEvents(false);
	LeafMesh->SetCanEverAffectNavigation(false);
	LeafMesh->SetCastShadow(false);
	LeafMesh->SetAffectDynamicIndirectLighting(false);
	LeafMesh->SetVisibleInRayTracing(false);
	AcUtil::OptOutOfCameraCollision(*LeafMesh);
	LeafMesh->SetMaterial(0, Leaves);
	LeafMesh->RegisterComponent();
	LeafTier.Invalidate();
	return true;
}

bool UAcSpringPetalDomain::CreateLeafRig(UWorld& World)
{
	return EnsureLeafMesh(World);
}

bool UAcSpringPetalDomain::HasAnyMoundLeaf() const
{
	if (MoundLeafActiveCount > 0)
	{
		return true;
	}
	for (const AcSpringPetals::FPetal& Petal : Simulation.GetPetals())
	{
		if (Petal.MoundWinterCover.IsSet())
		{
			return true;
		}
	}
	return false;
}

void UAcSpringPetalDomain::DrawLeaves()
{
	using namespace AcSpringPetals;
	if (!LeafMesh)
	{
		return;
	}
	const TConstArrayView<FPetal> AllPetals = Simulation.GetPetals();
	int32 LeafCount = 0;
	for (const FPetal& Petal : AllPetals)
	{
		if (Petal.LeafTurn.IsSet())
		{
			++LeafCount;
		}
	}
	if (LeafCount == 0 && FloatingLeaves.IsEmpty())
	{
		LeafMesh->SetVisibility(false, false);
		return;
	}
	if (UAcAssetLibrary* Assets = LeafTier.BeginRefresh(*LeafMesh))
	{
		UMaterialInterface* Source = Cast<UMaterialInterface>(FSoftObjectPath(AcSeasonAssets::AutumnLeaves).ResolveObject());
		if (!Source)
		{
			Source = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::AutumnLeaves);
		}
		if (Source)
		{
			LeafMesh->SetMaterial(0, Assets->ResolveSurfaceShaderMaterial(Source));
		}
	}

	// One fixed section. Collapse unused cards to the first leaf instead of
	// rebuilding topology as each leaf lands. UV1 selects the cutout used in the litter.
	const int32 Capacity = MaxFallingLeaves + MaxRestingLeaves + (FloatingLeaves.IsEmpty() ? 0 : MaxFloatingLeaves);
	const bool bBuild = LeafMesh->GetNumSections() == 0 || LeafPositions.Num() != Capacity * 6;
	const FVector Origin = LeafMesh->GetComponentLocation();
	const FVector AbsoluteOrigin = Origin + FVector(LeafMesh->GetWorld()->OriginLocation);
	FVector First = FVector::ZeroVector;
	if (LeafCount > 0)
	{
		for (const FPetal& Petal : AllPetals)
		{
			if (Petal.LeafTurn.IsSet())
			{
				First = Petal.Location - Origin;
				break;
			}
		}
	}
	else
	{
		First = FloatingLeaves[0].Centre - AbsoluteOrigin;
	}
	LeafPositions.Init(First, Capacity * 6);
	LeafNormals.Init(FVector::UpVector, Capacity * 6);
	LeafColors.SetNumZeroed(Capacity * 6);
	LeafTangents.SetNum(Capacity * 6);
	int32 Vertex = 0;
	auto AddCard = [&](const FVector& Location, const FQuat& Rotation, float Length, float Curl, float Tilt, FColor Pigment)
	{
		const FVector Across = Rotation.GetAxisX();
		const FVector Along = Rotation.GetAxisY();
		const FVector Up = Rotation.GetAxisZ();
		const float Width = Length * 0.65f;
		for (int32 Row = 0; Row < 2; ++Row)
		{
			for (int32 Column = -1; Column <= 1; ++Column)
			{
				LeafPositions[Vertex] = Location + Along * ((Row - 0.5f) * Length) +
					Across * (Column * 0.5f * Width) + Up * (Column ? Curl : 0.0f);
				LeafNormals[Vertex] = (Up - Across * (Column * Tilt)).GetSafeNormal();
				LeafTangents[Vertex] = FProcMeshTangent(Across, false);
				LeafColors[Vertex++] = Pigment;
			}
		}
	};
	for (const FPetal& Leaf : AllPetals)
	{
		if (!Leaf.LeafTurn.IsSet())
		{
			continue;
		}
		if (Vertex + 6 > LeafPositions.Num())
		{
			break;
		}
		const float Flutter = FMath::Sin(Leaf.Phase + Leaf.SpinRadians * 2.3f);
		const FQuat Heading(FVector::UpVector, Leaf.SwingHeading + 0.32f * FMath::Sin(Leaf.SpinRadians));
		const FQuat Rotation = Leaf.bResting ? Heading : Heading *
			FQuat(FVector::RightVector, -0.94f * Leaf.Swing(Leaf.Age)) *
			FQuat(FVector::ForwardVector, 0.55f * Flutter + 0.28f * FMath::Sin(Leaf.Phase));
		// Each release eases away separately when leaving Autumn, before the
		// common material masks the whole batch at the bottom of the fade.
		const float FadeEnd = 0.32f + 0.14f * FMath::Sin(Leaf.Phase);
		const float Size = FSimulation::Visibility(Leaf) * FMath::SmoothStep(0.05f, FadeEnd, Season->GetAutumnWeight());
		const float Length = (16.0f + 2.8f * FMath::Cos(Leaf.Phase)) * Size;
		const bool bGold = AcAutumnIsGold(Leaf.LeafTurn.GetValue());
		const FLinearColor Color = bGold ? FLinearColor(0.82f, 0.39f, 0.034f) : FLinearColor(0.59f, 0.13f, 0.024f);
		FColor Pigment = (Color * (0.77f + 0.21f * FMath::Sin(Leaf.Phase))).ToFColor(false);
		// Alpha 0 marks airborne blown/falling leaves so M_AutumnLeaves ground scour never clips them;
		// resting leaves keep alpha 255 so they scour with the ground litter (#8503).
		Pigment.A = Leaf.bResting ? 255 : 0;
		const float Width = Length * 0.65f;
		const float Curl = Width * (Leaf.bResting ? 0.08f : 0.18f);
		AddCard(Leaf.Location - Origin, Rotation, Length, Curl, 0.28f, Pigment);
	}
	const double Time = LeafMesh->GetWorld()->GetTimeSeconds();
	for (const FFloatingLeaf& Leaf : FloatingLeaves)
	{
		if (Vertex + 6 > LeafPositions.Num())
		{
			break;
		}
		// A slow eddy carries each knot together. Individual blades turn at
		// different rates without ever travelling beyond the sampled water.
		const double Phase = Leaf.Phase + Time * 0.21;
		const double Turn = Leaf.Heading + 0.35 * FMath::Sin(Phase + Leaf.Heading);
		const FVector Drift(26.0 * FMath::Cos(Phase), 17.0 * FMath::Sin(Phase), 0.0);
		const float Length = Leaf.Length * FMath::SmoothStep(0.05f, 0.36f, Season->GetAutumnWeight());
		FColor Pigment = Leaf.Pigment;
		// Staggered per-card scour gate (0.12..0.96) so river-bend snag edges thin under the shared scour mask (#8503).
		const float Gate = FMath::Frac(FMath::Abs(Leaf.Phase * 1.6180339f + Leaf.Heading * 0.7548777f));
		Pigment.A = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(FMath::Lerp(30.0f, 245.0f, Gate)), 30, 245));
		AddCard(Leaf.Centre - AbsoluteOrigin + Drift, FQuat(FVector::UpVector, Turn), Length,
			Length * 0.046f, 0.15f, Pigment);
	}
	if (bBuild)
	{
		TArray<int32> Indices;
		TArray<FVector2D> Coordinates;
		TArray<FVector2D> Shape;
		for (int32 Card = 0; Card < Capacity; ++Card)
		{
			for (int32 Index : {0, 3, 1, 1, 3, 4, 1, 4, 2, 2, 4, 5})
			{
				Indices.Add(Card * 6 + Index);
			}
			for (int32 Index = 0; Index < 6; ++Index)
			{
				Coordinates.Emplace((Index % 3) * 0.5, Index / 3);
				Shape.Emplace(0.78, 0.05);
			}
		}
		LeafMesh->CreateMeshSection(0, LeafPositions, Indices, LeafNormals, Coordinates, Shape, {}, {},
			LeafColors, LeafTangents, false);
	}
	else
	{
		LeafMesh->UpdateMeshSection(0, LeafPositions, LeafNormals, {}, LeafColors, LeafTangents);
	}
	LeafMesh->SetVisibility(true, false);
}

static bool IsWorldArtRemasteredForMounds(const UWorld& World)
{
	const UGameInstance* Game = World.GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (!Rendition)
	{
		return false;
	}
	for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::WorldArt)
		{
			return Family.Effective == EMattekarRenditionChoiceV1::Remastered;
		}
	}
	return false;
}

void UAcSpringPetalDomain::ReleaseMoundDemand()
{
	if (EnvironmentInteraction && MoundContactLease.IsValid())
	{
		EnvironmentInteraction->ReleaseDemand(MoundContactLease);
	}
	MoundContactLease = {};
}

bool UAcSpringPetalDomain::EnsureMoundLeafRig(UWorld& World, uint32 LandblockWord)
{
	if (MoundLeafInstances && IsValid(MoundLeafInstances) && Rig && Rig->GetWorld() == &World)
	{
		if (Streamer && MoundLeafLandblock != LandblockWord)
		{
			MoundLeafLandblock = LandblockWord;
			Streamer->ApplySurfaceWeatherMaterials(MoundLeafInstances, LandblockWord, 0.95f, 1);
		}
		return true;
	}
	if (bMoundLeafRigFailed)
	{
		return false;
	}
	if (!MoundLeafMeshAsset)
	{
		MoundLeafMeshAsset = LoadObject<UStaticMesh>(nullptr, AcSeasonAssets::DarkMossLooseLeafMesh);
	}
	UMaterialInterface* SourceMat = Cast<UMaterialInterface>(
		FSoftObjectPath(AcSeasonAssets::DarkMossLooseLeafMaterial).ResolveObject());
	if (!SourceMat)
	{
		SourceMat = LoadObject<UMaterialInterface>(nullptr, AcSeasonAssets::DarkMossLooseLeafMaterial);
	}
	if (!MoundLeafMeshAsset || !SourceMat)
	{
		bMoundLeafRigFailed = true;
		return false;
	}
	if (!Rig || Rig->GetWorld() != &World)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Rig = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
		if (!Rig)
		{
			return false;
		}
		USceneComponent* NeutralRoot = NewObject<USceneComponent>(Rig, TEXT("FoliageRigRoot"), RF_Transient);
		NeutralRoot->SetMobility(EComponentMobility::Movable);
		Rig->SetRootComponent(NeutralRoot);
		NeutralRoot->RegisterComponent();
		CachedOrigin = World.OriginLocation;
	}
	if (!Weather)
	{
		Weather = LoadObject<UMaterialParameterCollection>(nullptr, AcSeasonAssets::WeatherCollection);
	}
	MoundLeafInstances = NewObject<UInstancedStaticMeshComponent>(Rig, TEXT("DarkMossLooseLeaves"), RF_Transient);
	if (Rig->GetRootComponent())
	{
		MoundLeafInstances->SetupAttachment(Rig->GetRootComponent());
	}
	else
	{
		Rig->SetRootComponent(MoundLeafInstances);
	}
	MoundLeafInstances->SetMobility(EComponentMobility::Movable);
	MoundLeafInstances->SetStaticMesh(MoundLeafMeshAsset);
	MoundLeafInstances->SetMaterial(0, SourceMat);
	MoundLeafInstances->SetNumCustomDataFloats(4);
	MoundLeafInstances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MoundLeafInstances->SetGenerateOverlapEvents(false);
	MoundLeafInstances->SetCanEverAffectNavigation(false);
	MoundLeafInstances->SetCastShadow(false);
	MoundLeafInstances->SetAffectDistanceFieldLighting(false);
	MoundLeafInstances->SetVisibleInRayTracing(false);
	MoundLeafInstances->SetComponentTickEnabled(false);
	AcUtil::OptOutOfCameraCollision(*MoundLeafInstances);
	MoundLeafInstances->RegisterComponent();

	// Pre-allocate the fixed sparse pool once so ticking never allocates or recreates render state.
	MoundLeafTransforms.Init(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector),
		AcSpringPetals::MaxMoundLooseLeaves);
	MoundLeafCoverCache.Init(-1.0f, AcSpringPetals::MaxMoundLooseLeaves);
	MoundLeafKindCache.Init(MAX_uint8, AcSpringPetals::MaxMoundLooseLeaves);
	MoundLeafInstances->AddInstances(MoundLeafTransforms, false, false);
	MoundLeafInstances->SetVisibility(false, false);
	MoundLeafActiveCount = 0;
	MoundLeafLastWinterAffinity = -1.0f;
	MoundLeafTier.Invalidate();
	MoundLeafLandblock = LandblockWord;
	if (Streamer)
	{
		Streamer->ApplySurfaceWeatherMaterials(MoundLeafInstances, LandblockWord, 0.95f, 1);
	}
	return true;
}

void UAcSpringPetalDomain::DrawMoundLeaves()
{
	using namespace AcSpringPetals;
	if (!MoundLeafInstances)
	{
		return;
	}
	const double StartTime = FPlatformTime::Seconds();
	const TConstArrayView<FPetal> AllPetals = Simulation.GetPetals();
	int32 Count = 0;
	const FVector Origin = MoundLeafInstances->GetComponentLocation();
	float MaxCover = 0.0f;
	bool bAnyDynamic = false;
	for (const FPetal& Leaf : AllPetals)
	{
		if (!Leaf.MoundWinterCover.IsSet() || Count >= MaxMoundLooseLeaves)
		{
			continue;
		}
		const float Vis = FSimulation::Visibility(Leaf);
		if (!Leaf.bResting || Vis < 0.999f)
		{
			bAnyDynamic = true;
		}
		const float Flutter = FMath::Sin(Leaf.Phase + Leaf.SpinRadians * 2.3f);
		const FQuat Heading(FVector::UpVector, Leaf.SwingHeading + 0.32f * FMath::Sin(Leaf.SpinRadians));
		const FQuat Rotation = Leaf.bResting ? Heading : Heading *
			FQuat(FVector::RightVector, -0.94f * Leaf.Swing(Leaf.Age)) *
			FQuat(FVector::ForwardVector, 0.55f * Flutter + 0.28f * FMath::Sin(Leaf.Phase));
		float BaseScale = 0.90f;
		float ScaleSpread = 0.24f;
		if (Leaf.MoundLeafKind == 1 || Leaf.MoundLeafKind == 3)
		{
			BaseScale = 0.52f;
			ScaleSpread = 0.14f;
		}
		else if (Leaf.MoundLeafKind == 2 || Leaf.MoundLeafKind == 4)
		{
			BaseScale = 0.34f;
			ScaleSpread = 0.08f;
		}
		const float Scale = (BaseScale + ScaleSpread * FMath::Cos(Leaf.Phase)) * Vis;
		MoundLeafTransforms[Count] = FTransform(Rotation, Leaf.Location - Origin, FVector(Scale));
		const float Cover = *Leaf.MoundWinterCover;
		MaxCover = FMath::Max(MaxCover, Cover);
		if (MoundLeafKindCache[Count] != Leaf.MoundLeafKind)
		{
			MoundLeafKindCache[Count] = Leaf.MoundLeafKind;
			// Custom data float 0 selects the loose-bit pigment on M_DarkMossLooseLeaf (0 = DarkMoss unchanged).
			MoundLeafInstances->SetCustomDataValue(Count, 0, static_cast<float>(Leaf.MoundLeafKind), false);
			bAnyDynamic = true;
		}
		if (!FMath::IsNearlyEqual(MoundLeafCoverCache[Count], Cover, 0.02f))
		{
			MoundLeafCoverCache[Count] = Cover;
			// Custom data float 2 feeds seasons.frost_brush (COVER_INDEX = 2) on M_DarkMossLooseLeaf.
			MoundLeafInstances->SetCustomDataValue(Count, 2, Cover, false);
			bAnyDynamic = true;
		}
		++Count;
	}
	if (Count == 0)
	{
		if (MoundLeafActiveCount > 0)
		{
			MoundLeafInstances->SetVisibility(false, false);
			MoundLeafActiveCount = 0;
		}
		MoundPerf.LeafDrawUs += (FPlatformTime::Seconds() - StartTime) * 1e6;
		return;
	}
	if (UAcAssetLibrary* Assets = MoundLeafTier.BeginRefresh(*MoundLeafInstances))
	{
		if (Streamer && MoundLeafLandblock != MAX_uint32)
		{
			Streamer->ApplySurfaceWeatherMaterials(MoundLeafInstances, MoundLeafLandblock, 0.95f, 1);
		}
		else if (UMaterialInterface* Source = Cast<UMaterialInterface>(
			FSoftObjectPath(AcSeasonAssets::DarkMossLooseLeafMaterial).ResolveObject()))
		{
			MoundLeafInstances->SetMaterial(0, Assets->ResolveSurfaceShaderMaterial(Source));
		}
	}
	const bool bCoverChanged = !FMath::IsNearlyEqual(MoundLeafLastWinterAffinity, MaxCover, 0.01f);
	if (bCoverChanged)
	{
		MoundLeafLastWinterAffinity = MaxCover;
		MoundLeafInstances->SetCustomPrimitiveDataFloat(AcPrimitiveDataSlots::WinterAffinity, MaxCover);
	}
	if (bAnyDynamic || Count != MoundLeafActiveCount)
	{
		// Collapse only slots that were active last tick so BatchUpdateInstancesTransforms stays tiny.
		const int32 UpdateCount = FMath::Max(Count, MoundLeafActiveCount);
		for (int32 Slot = Count; Slot < UpdateCount; ++Slot)
		{
			MoundLeafTransforms[Slot] = FTransform(FQuat::Identity, MoundLeafTransforms[0].GetLocation(), FVector::ZeroVector);
		}
		MoundLeafInstances->BatchUpdateInstancesTransforms(
			0, TArrayView<const FTransform>(MoundLeafTransforms.GetData(), UpdateCount), false, true, true);
	}
	if (MoundLeafActiveCount == 0)
	{
		MoundLeafInstances->SetVisibility(true, false);
	}
	MoundLeafActiveCount = Count;
	MoundPerf.LeafDrawUs += (FPlatformTime::Seconds() - StartTime) * 1e6;
}

void UAcSpringPetalDomain::RecordMoundAudioCostUs(double Microseconds)
{
	MoundPerf.AudioUs += Microseconds;
}

FString UAcSpringPetalDomain::DescribeMoundPerfStats(bool bReset)
{
	const double Ticks = static_cast<double>(FMath::Max<uint64>(MoundPerf.Ticks, 1));
	const double TotalUs = MoundPerf.GatherUs + MoundPerf.DetectUs + MoundPerf.LeafSimUs +
		MoundPerf.LeafDrawUs + MoundPerf.SnowPuffUs + MoundPerf.AudioUs;
	const FString Report = FString::Printf(
		TEXT("mound_perf ticks=%llu active=%llu total=%.3fms (gather=%.1fus detect=%.1fus leaf_sim=%.1fus leaf_draw=%.1fus snow=%.1fus audio=%.1fus)"),
		MoundPerf.Ticks, MoundPerf.ActiveTicks, (TotalUs / Ticks) * 0.001,
		MoundPerf.GatherUs / Ticks, MoundPerf.DetectUs / Ticks, MoundPerf.LeafSimUs / Ticks,
		MoundPerf.LeafDrawUs / Ticks, MoundPerf.SnowPuffUs / Ticks, MoundPerf.AudioUs / Ticks);
	if (bReset)
	{
		MoundPerf = {};
	}
	return Report;
}

void UAcSpringPetalDomain::GatherNearbyMounds(const UWorld& World, const FVector& Camera)
{
	const FVector Absolute = Camera + FVector(World.OriginLocation);
	const double Now = World.GetTimeSeconds();
	if (Now < NextMoundSearch && FVector::DistSquared(Absolute, LastMoundSearch) < FMath::Square(400.0))
	{
		return;
	}
	const double StartTime = FPlatformTime::Seconds();
	NearbyMounds.Reset();
	NearbyMoundsUnion.Init();
	NextMoundSearch = Now + 0.75;
	LastMoundSearch = Absolute;
	if (!Streamer)
	{
		return;
	}
	constexpr double RangeCm = 2400.0;
	const FBox Search = FBox::BuildAABB(Camera, FVector(RangeCm));
	constexpr double Block = AcUtil::AcLandblockMeters * AcUtil::AcToUe;
	constexpr int32 Last = AcUtil::AcExteriorLandblockCount - 1;
	const int32 EndX = FMath::Min(Last, FMath::FloorToInt32((Absolute.X + RangeCm) / Block));
	const int32 EndY = FMath::Min(Last, FMath::FloorToInt32((-Absolute.Y + RangeCm) / Block));
	for (int32 X = FMath::Max(0, FMath::FloorToInt32((Absolute.X - RangeCm) / Block)); X <= EndX; ++X)
	{
		for (int32 Y = FMath::Max(0, FMath::FloorToInt32((-Absolute.Y - RangeCm) / Block)); Y <= EndY; ++Y)
		{
			const uint32 Word = (X << 8) | Y;
			if (Streamer->UsesDatOutdoors(Word))
			{
				continue;
			}
			Streamer->VisitLeafyMounds(Word, Search,
				[this, Word](const UStaticMeshComponent& Comp, const FTransform& Transform, int32, float Cover, float Frost)
				{
					const UStaticMesh* Mesh = Comp.GetStaticMesh();
					if (!Mesh)
					{
						return;
					}
					FBox Local = Mesh->GetBoundingBox();
					Local.Min += Mesh->GetNegativeBoundsExtension();
					Local.Max -= Mesh->GetPositiveBoundsExtension();
					if (!Local.IsValid)
					{
						return;
					}
					// Precompute expanded world AABB and inverse transform once per gather so per-frame
					// overlap tests never touch UStaticMeshComponent or ISM transforms.
					const FBox UnpaddedWorld = Local.TransformBy(Transform);
					const FBox WorldBounds = UnpaddedWorld.ExpandBy(FVector(75.0, 75.0, 60.0));
					const FVector Scale = Transform.GetScale3D().GetAbs();
					const AcSeasonVegetation::ELeafyMoundKind Kind =
						AcSeasonVegetation::ClassifyLeafyMoundMeshName(Mesh->GetFName());
					NearbyMoundsUnion += WorldBounds;
					NearbyMounds.Add(FMoundHost{WorldBounds, Transform.Inverse(), Local, Scale,
						static_cast<float>(UnpaddedWorld.Max.Z), Cover, Frost, Word, Kind});
				});
		}
	}
	MoundPerf.GatherUs += (FPlatformTime::Seconds() - StartTime) * 1e6;
}

int32 UAcSpringPetalDomain::ScatterMoundLeaves(UWorld& World, const FVector& BodyAbsoluteCm,
	const FVector& VelocityCmPerSec, float BodyRadiusCm, float WinterCover, float FrostCover, uint32 LandblockWord,
	AcSeasonVegetation::ELeafyMoundKind Kind, float MoundTopWorldZCm)
{
	if (!AcSeasonVegetation::ShouldEmitLooseMoundBits(Kind, WinterCover))
	{
		return 0;
	}
	if (!Season || !EnsureMoundLeafRig(World, LandblockWord))
	{
		return 0;
	}
	const float Speed = static_cast<float>(FVector2D(VelocityCmPerSec.X, VelocityCmPerSec.Y).Size());
	const float Speed01 = FMath::Clamp((Speed - 45.0f) / 480.0f, 0.0f, 1.0f);
	const float SizeScale = FMath::Clamp(BodyRadiusCm / 38.0f, 0.7f, 1.35f);
	const bool bWinterMound = WinterCover >= 0.20f;
	const bool bFlowering = Kind != AcSeasonVegetation::ELeafyMoundKind::DarkMoss;
	// Keep mound leaves sparse; in winter DarkMoss sheds a few frosted leaves while flowering mounds use snow puffs only.
	const int32 MaxCap = bWinterMound ? 8 : AcSpringPetals::MaxMoundLooseLeaves;
	const int32 Burst = bFlowering
		? FMath::Clamp(FMath::RoundToInt(FMath::Lerp(1.0f, 1.8f, Speed01) * SizeScale), 1, 2)
		: (bWinterMound ? 1 : FMath::Clamp(FMath::RoundToInt(FMath::Lerp(1.0f, 2.5f, Speed01) * SizeScale), 1, 3));
	const uint8 BaseLeafKind = Kind == AcSeasonVegetation::ELeafyMoundKind::VioletFlowering ? 1
		: (Kind == AcSeasonVegetation::ELeafyMoundKind::GoldFlowering ? 3 : 0);
	const FVector OriginUe = BodyAbsoluteCm - FVector(World.OriginLocation);
	float MinZ = 76.0f;
	float MaxZ = 122.0f;
	if (bFlowering && MoundTopWorldZCm > OriginUe.Z)
	{
		const float HeightCm = static_cast<float>(MoundTopWorldZCm - OriginUe.Z);
		MinZ = FMath::Clamp(HeightCm * 0.45f, 18.0f, 76.0f);
		MaxZ = FMath::Clamp(HeightCm * 0.92f, 34.0f, 122.0f);
	}
	const double StartTime = FPlatformTime::Seconds();
	const int32 Emitted = Simulation.ScatterMoundLeaves(
		OriginUe, VelocityCmPerSec, BodyRadiusCm, Burst, FrostCover, static_cast<float>(OriginUe.Z), MaxCap,
		BaseLeafKind, MinZ, MaxZ);
	MoundPerf.LeafSimUs += (FPlatformTime::Seconds() - StartTime) * 1e6;
	return Emitted;
}

bool UAcSpringPetalDomain::UpdateMoundInteractions(const FAcFrameContextV2& Ctx, UWorld& World,
	const FVector& Camera, bool bReducedMotion)
{
	++MoundPerf.Ticks;
	ActiveMoundContacts.Reset();
	if (CVarMoundExtras.GetValueOnGameThread() == 0 || !Ctx.bInWorld || !Streamer || !Season ||
		!AcUtil::IsOutdoorParticleCell(Ctx.WorldPresentation().PlayerCellId) || !IsWorldArtRemasteredForMounds(World))
	{
		NearbyMounds.Reset();
		NearbyMoundsUnion.Init();
		MoundMovers.Reset();
		ReleaseMoundDemand();
		return false;
	}
	GatherNearbyMounds(World, Camera);
	if (NearbyMounds.IsEmpty())
	{
		MoundMovers.Reset();
		ReleaseMoundDemand();
		return true;
	}
	const double DetectStart = FPlatformTime::Seconds();
	if (EnvironmentInteraction)
	{
		static const FName MoundLeaseOwner(TEXT("LeafyMounds"));
		FEnvironmentContactDemandV1 Demand;
		Demand.bPlayerBodySweep = true;
		Demand.bCreatureBodySweeps = true;
		Demand.CreatureRadiusCm = 1800.0f;
		Demand.CreatureCount = 4;
		if (!MoundContactLease.IsValid() ||
			!EnvironmentInteraction->RefreshDemand(MoundContactLease, Demand, MoundContactLease))
		{
			MoundContactLease = EnvironmentInteraction->AcquireDemand(MoundLeaseOwner, Demand);
		}
	}
	if (!EnvironmentInteraction)
	{
		MoundPerf.DetectUs += (FPlatformTime::Seconds() - DetectStart) * 1e6;
		return true;
	}
	const FAcEnvironmentContactFrame& Contacts = EnvironmentInteraction->GetContactFrame();
	if (!Contacts.bValid || Contacts.Movers.IsEmpty())
	{
		MoundPerf.DetectUs += (FPlatformTime::Seconds() - DetectStart) * 1e6;
		return true;
	}
	const double Now = World.GetTimeSeconds();
	const FVector Origin(World.OriginLocation);
	const uint32 PlayerGuid = Ctx.PresentationFrame().PlayerGuid;
	const float WinterSeasonCover = UAcWinterRoofSnow::SeasonCover(Season->GetWinterWeight());
	for (const FAcEnvironmentMoverContactV1& Mover : Contacts.Movers)
	{
		if (Mover.Confidence == EAcEnvironmentContactConfidenceV1::Invalid)
		{
			continue;
		}
		const FVector BodyUe = Mover.EndAbsoluteCm - Origin;
		// Cheap union-AABB reject: zero transform math when nobody is inside any nearby mound.
		if (!NearbyMoundsUnion.IsInsideOrOn(BodyUe))
		{
			if (FMoundMoverState* Existing = MoundMovers.Find(Mover.SourceObjectId))
			{
				Existing->bInsideLastTick = false;
				Existing->SmoothedSpeedCmPerSec = 0.0f;
				Existing->StrideDistanceCm = 0.0f;
				Existing->NextStrideDistanceCm = 0.0f;
				Existing->LastSeenSeconds = Now;
				Existing->bHasLastPosition = true;
				Existing->LastAbsoluteCm = Mover.EndAbsoluteCm;
				Existing->LastPositionSeconds = Now;
			}
			continue;
		}
		const float BodyRadius = FMath::Max(Mover.RadiusCm, 25.0f);
		float BestWinterCover = -1.0f;
		float BestFrostCover = 0.0f;
		uint32 BestLandblock = 0;
		AcSeasonVegetation::ELeafyMoundKind BestKind = AcSeasonVegetation::ELeafyMoundKind::DarkMoss;
		float BestTopWorldZCm = 0.0f;
		for (const FMoundHost& Mound : NearbyMounds)
		{
			if (!Mound.WorldBounds.IsInsideOrOn(BodyUe))
			{
				continue;
			}
			const FVector Local = Mound.InverseWorldTransform.TransformPosition(BodyUe);
			const double LocalPadX = BodyRadius / FMath::Max(Mound.WorldScale.X, 0.1);
			const double LocalPadY = BodyRadius / FMath::Max(Mound.WorldScale.Y, 0.1);
			const double LocalPadZTop = 45.0 / FMath::Max(Mound.WorldScale.Z, 0.1);
			const double LocalPadZBottom = 60.0 / FMath::Max(Mound.WorldScale.Z, 0.1);
			if (Local.Z > Mound.LocalBounds.Max.Z + LocalPadZTop || Local.Z < Mound.LocalBounds.Min.Z - LocalPadZBottom)
			{
				continue;
			}
			if (Local.X < Mound.LocalBounds.Min.X - LocalPadX || Local.X > Mound.LocalBounds.Max.X + LocalPadX ||
				Local.Y < Mound.LocalBounds.Min.Y - LocalPadY || Local.Y > Mound.LocalBounds.Max.Y + LocalPadY)
			{
				continue;
			}
			const float Cover = Mound.WinterCover * WinterSeasonCover;
			if (Cover > BestWinterCover)
			{
				BestWinterCover = Cover;
				BestFrostCover = Mound.FrostCover;
				BestLandblock = Mound.LandblockWord;
				BestKind = Mound.Kind;
				BestTopWorldZCm = Mound.TopWorldZCm;
			}
		}
		if (BestWinterCover < 0.0f)
		{
			if (FMoundMoverState* Existing = MoundMovers.Find(Mover.SourceObjectId))
			{
				Existing->bInsideLastTick = false;
				Existing->SmoothedSpeedCmPerSec = 0.0f;
				Existing->StrideDistanceCm = 0.0f;
				Existing->NextStrideDistanceCm = 0.0f;
				Existing->LastSeenSeconds = Now;
				Existing->bHasLastPosition = true;
				Existing->LastAbsoluteCm = Mover.EndAbsoluteCm;
				Existing->LastPositionSeconds = Now;
			}
			continue;
		}
		FMoundMoverState& State = MoundMovers.FindOrAdd(Mover.SourceObjectId);
		State.LastSeenSeconds = Now;
		const double SampleDt = State.bHasLastPosition ? (Now - State.LastPositionSeconds) : 0.0;
		FVector Velocity = Mover.VelocityCmPerSecond;
		if (Contacts.bDiscontinuity || !Mover.bHasSweep)
		{
			Velocity = FVector::ZeroVector;
			if (State.bHasLastPosition && SampleDt > 0.001 && SampleDt < 0.5)
			{
				const FVector Delta = Mover.EndAbsoluteCm - State.LastAbsoluteCm;
				if (Delta.SizeSquared2D() <= FMath::Square(600.0))
				{
					Velocity = Delta / SampleDt;
				}
			}
		}
		double StepDistCm = 0.0;
		if (State.bHasLastPosition && SampleDt > 0.0 && SampleDt < 0.5)
		{
			const FVector Delta = Mover.EndAbsoluteCm - State.LastAbsoluteCm;
			const double DistSq = Delta.SizeSquared2D();
			if (DistSq <= FMath::Square(600.0))
			{
				StepDistCm = FMath::Sqrt(DistSq);
			}
		}
		State.bHasLastPosition = true;
		State.LastAbsoluteCm = Mover.EndAbsoluteCm;
		State.LastPositionSeconds = Now;

		// Smooth discrete server/physics step spikes while dropping cleanly to zero when stopped.
		const float RawSpeed2D = FMath::Clamp(static_cast<float>(FVector2D(Velocity.X, Velocity.Y).Size()), 0.0f, 1200.0f);
		if (RawSpeed2D < 20.0f && StepDistCm < 0.5)
		{
			State.SmoothedSpeedCmPerSec = 0.0f;
		}
		else if (State.SmoothedSpeedCmPerSec <= 1.0f || SampleDt <= 0.0 || SampleDt >= 0.4)
		{
			State.SmoothedSpeedCmPerSec = RawSpeed2D;
		}
		else
		{
			const float Alpha = 1.0f - FMath::Exp(static_cast<float>(-SampleDt / 0.10));
			State.SmoothedSpeedCmPerSec = FMath::Lerp(State.SmoothedSpeedCmPerSec, RawSpeed2D, Alpha);
		}
		const float Speed2D = State.SmoothedSpeedCmPerSec;
		const bool bFreshEntry = !State.bInsideLastTick;
		State.bInsideLastTick = true;

		bool bStrideEvent = false;
		if (Speed2D >= 45.0f)
		{
			const float Speed01 = FMath::Clamp((Speed2D - 45.0f) / 480.0f, 0.0f, 1.0f);
			// Running takes longer strides faster in time; keep a physical floor so bursts never chatter.
			const float BaseStrideCm = FMath::Lerp(118.0f, 178.0f, Speed01);
			const double BaseMinInterval = FMath::Lerp(0.40, 0.24, Speed01);
			if (State.NextStrideDistanceCm <= 0.0f)
			{
				State.NextStrideDistanceCm = BaseStrideCm * FMath::FRandRange(0.88f, 1.14f);
			}
			State.StrideDistanceCm += static_cast<float>(StepDistCm);
			if ((bFreshEntry || State.StrideDistanceCm >= State.NextStrideDistanceCm) && Now >= State.NextStrideSeconds)
			{
				bStrideEvent = true;
				State.StrideDistanceCm = 0.0f;
				const float Jitter = FMath::FRandRange(0.86f, 1.16f);
				State.NextStrideDistanceCm = BaseStrideCm * Jitter;
				State.NextStrideSeconds = Now + BaseMinInterval * Jitter;
			}
		}
		else
		{
			State.StrideDistanceCm = 0.0f;
			State.NextStrideDistanceCm = 0.0f;
		}

		ActiveMoundContacts.Add(FAcMoundBodyContact{
			Mover.SourceObjectId, BodyUe, Speed2D, BodyRadius, BestWinterCover,
			Mover.SourceObjectId == PlayerGuid, bStrideEvent});

		if (bReducedMotion || Speed2D < 45.0f)
		{
			continue;
		}
		const float Speed01 = FMath::Clamp((Speed2D - 45.0f) / 480.0f, 0.0f, 1.0f);
		if (bFreshEntry || Now >= State.NextLeafSeconds)
		{
			ScatterMoundLeaves(World, Mover.EndAbsoluteCm, Velocity, BodyRadius, BestWinterCover, BestFrostCover,
				BestLandblock, BestKind, BestTopWorldZCm);
			State.NextLeafSeconds = Now + FMath::Lerp(0.80, 0.36, Speed01);
		}
		if (BestWinterCover >= 0.20f && Speed2D >= 55.0f && (bFreshEntry || Now >= State.NextSnowSeconds))
		{
			const double SnowStart = FPlatformTime::Seconds();
			if (Streamer->EmitMoundSnowPuff(World, Mover.EndAbsoluteCm, Velocity, BestWinterCover, BodyRadius))
			{
				State.NextSnowSeconds = Now + FMath::Lerp(0.95, 0.55, Speed01);
			}
			MoundPerf.SnowPuffUs += (FPlatformTime::Seconds() - SnowStart) * 1e6;
		}
	}
	if (!ActiveMoundContacts.IsEmpty())
	{
		++MoundPerf.ActiveTicks;
	}
	if (!MoundMovers.IsEmpty())
	{
		for (auto It = MoundMovers.CreateIterator(); It; ++It)
		{
			if (Now - It.Value().LastSeenSeconds > 4.0)
			{
				It.RemoveCurrent();
			}
		}
	}
	MoundPerf.DetectUs += (FPlatformTime::Seconds() - DetectStart) * 1e6;
	return true;
}
