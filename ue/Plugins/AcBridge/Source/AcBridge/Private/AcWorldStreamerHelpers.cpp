// The AcWorldStreamerPrivate helpers placed objects share across the streamer's files and their presentation
// owners: the source-model stamp, scenery components and effects holders.

#include "AcWorldStreamerHelpers.h"
#include "AcAssetLibrary.h"
#include "AcAuthoredPropComponent.h"
#include "AcAuthoredPropPolicy.h"
#include "AcBuildingPictureComponent.h"
#include "AcDarkDestinyScenery.h"
#include "AcPalisadeComponent.h"
#include "AcStretchedHideComponent.h"
#include "AcDungeonAmbientChannels.h"
#include "AcEffectsDomain.h"
#include "AcGharundimBazaarInterior.h"
#include "AcGharundimTerracePropComponent.h"
#include "AcShoSmith.h"
#include "AcShoTrader.h"
#include "AcShoArchmage.h"
#include "AcShoJeweler.h"
#include "AcShoInn.h"
#include "AcShoSmithPropComponent.h"
#include "AcGroundWindow.h"
#include "AcInstancedLod.h"
#include "AcParticlePrograms.h"
#include "AcSandstoneVariation.h"
#include "AcSeasonAssets.h"
#include "AcStaticParticles.h"
#include "AcTextureScroll.h"
#include "AcWallArtAmbient.h"
#include "AcWinterSpindrift.h"
#include "AcWorldStreamer.h"
#include "Util/AcSeasonVegetation.h"
#include "Util/AcAutumnGround.h"
#include "Util/AcMeshCollision.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

// These pool and track planes sit 10 cm below the placement origin. Many
// origins are only 5 mm above the floor. Keep buried marks out of the scene.
static bool IsRecessedStain(uint32 ModelId)
{
	return ModelId == 0x010017B7 || ModelId == 0x010017B8 || ModelId == 0x01002FBF || ModelId == 0x01002FC0;
}

static bool IsBuriedStain(const FAcScenePlacement& Placement, const UStaticMesh& Prop,
	const FAcEnvCell& Cell, UAcAssetLibrary& Assets, const UStaticMesh* DatRoom)
{
	const uint32 ModelId = Placement.ModelId;
	if (!IsRecessedStain(ModelId) && ModelId != 0x010045C9 && ModelId != 0x010045CA)
	{
		return false;
	}
	const FBox Bounds = Prop.GetBoundingBox();
	if (Bounds.GetExtent().GetMin() < 1.0)
	{
		return false; // Keep Classic flat cards intact.
	}
	const UStaticMesh* Room = DatRoom ? DatRoom : Assets.ResolveEnvCellMesh(Cell.ShapeKey);
	if (!Room)
	{
		return false;
	}
	// Room mesh coordinates are UE centimetres. Reflect the local placement
	// and its rotation across Y just as the streamer does for the cell.
	const FQuat Rotation = Cell.AcRot.Inverse() * Placement.AcRot;
	const FVector Position = Cell.AcRot.UnrotateVector(Placement.AcPos - Cell.AcPos);
	const FTransform Local(FQuat(Rotation.X, -Rotation.Y, Rotation.Z, -Rotation.W),
		Position * FVector(100.0, -100.0, 100.0));
	return !Room->GetBoundingBox().Intersect(Bounds.TransformBy(Local));
}

bool AcWorldStreamerPrivate::ResolveStaticPosition(const FAcScenePlacement& Placement, const UStaticMesh& Prop,
	const FAcEnvCell& Cell, UAcAssetLibrary& Assets, const UStaticMesh* DatRoom, FVector& OutPosition)
{
	OutPosition = Placement.AcPos;
	if (Placement.ModelId == 0x01000D82 && AcDungeonAmbientChannels::IsAuthoredArt(Prop))
	{
		// Two coplanar placements disappear under the native 0103 tiles. A raised
		// replacement would reveal them. The other two floors leave a 5-8 cm air
		// gap under the card. Seat the rug before any chamber-specific floor lift.
		const double Clearance = Placement.AcPos.Z - Cell.AcPos.Z;
		if (Cell.ShapeKey == 0x01030000 && FMath::Abs(Clearance) < 0.0001)
		{
			return false;
		}
		if ((Cell.ShapeKey == 0x01F90003 || Cell.ShapeKey == 0x03B10019) &&
			Clearance > 0.04 && Clearance < 0.09)
		{
			// The bazaar's ochre and olive floor pieces crest 15 mm above
			// the room datum. Bare room floors have no such relief.
			const bool bBazaarTiles = Cell.ShapeKey == 0x03B10019 &&
				AcGharundimBazaarInterior::Matches(Cell.ShapeKey, Cell.Surfaces);
			OutPosition.Z = Cell.AcPos.Z + (bBazaarTiles ? 0.0155 : 0.001);
		}
	}
	return !IsBuriedStain(Placement, Prop, Cell, Assets, DatRoom);
}

bool AcWorldStreamerPrivate::IsBuriedOutdoorStain(const UAcWorldStreamer& Streamer, uint32 ModelId,
	const UStaticMesh& Prop, const FVector& AcWorld, double Scale)
{
	if (!IsRecessedStain(ModelId) || Prop.GetBounds().BoxExtent.Z < 1.0)
	{
		return false;
	}
	// Test the entire bounding square on level terrain. Leave slopes, cuts
	// and uncertain placements to the depth projection.
	const double Radius = Prop.GetBounds().SphereRadius * Scale;
	const double Top = AcWorld.Z * 100.0 + Prop.GetBoundingBox().Max.Z * Scale;
	for (double X : {-Radius, 0.0, Radius})
	{
		for (double Y : {-Radius, 0.0, Radius})
		{
			float Height = 0.0f;
			if (!Streamer.GetTerrainHeightAtAcCm(AcWorld.X * 100.0 + X, AcWorld.Y * 100.0 + Y, Height)
				|| Height < Top + 2.0)
			{
				return false;
			}
		}
	}
	return true;
}

static bool IsIceFormation(uint32 ModelId)
{
	return (ModelId >= 0x020007E1 && ModelId <= 0x020007E4) || ModelId == 0x01001B2A || ModelId == 0x01001BB2;
}

// The ice feet are several metres across. The two sides of a placement can
// lie on different terrain triangles, especially on a ridge or cell edge.
// M_IceTrees reads the ground point and four outward slopes after snow 0/1.
static void AppendIceGround(const UAcWorldStreamer& Streamer, const FVector& AbsoluteCm, TArray<float>& OutData)
{
	const double X = AbsoluteCm.X;
	const double Y = AbsoluteCm.Y;
	float Height = 0.0f;
	if (!Streamer.GetTerrainHeightAtAcCm(X, -Y, Height))
	{
		OutData.AddZeroed(7);
		return;
	}
	OutData.Add(static_cast<float>(X));
	OutData.Add(static_cast<float>(Y));
	OutData.Add(Height);
	for (const FVector2D& Direction : {FVector2D(1, 0), FVector2D(-1, 0), FVector2D(0, 1), FVector2D(0, -1)})
	{
		constexpr float RadiusCm = 220.0f;
		float Edge = 0.0f;
		const bool bFound = Streamer.GetTerrainHeightAtAcCm(
			X + Direction.X * RadiusCm, -Y - Direction.Y * RadiusCm, Edge);
		OutData.Add(bFound ? (Edge - Height) / RadiusCm : 0.0f);
	}
}

void AcWorldStreamerPrivate::AppendScenerySurfaceData(const UAcWorldStreamer& Streamer, uint32 LandblockWord,
	uint32 ModelId, const FVector& Position, const AcAutumnGround::FGrassField& Autumn, TArray<float>& OutData)
{
	if (IsIceFormation(ModelId))
	{
		AppendIceGround(Streamer, AcSandstoneVariation::NativeAbsoluteCentimetres(LandblockWord, Position), OutData);
	}
	else if (AcSandstoneVariation::IsSupported(ModelId))
	{
		OutData.Add(static_cast<float>(AcSandstoneVariation::PlacementSeed(ModelId,
			AcSandstoneVariation::NativeAbsoluteCentimetres(LandblockWord, Position))));
	}
	else
	{
		OutData.Add(AcSeasonVegetation::IsDustedConifer(ModelId)
			? Streamer.SampleWinterLoad(LandblockWord, Position)
			: AcSeasonVegetation::OasisWinterCover(Streamer, LandblockWord, ModelId, Position,
				Streamer.SampleWinterCover(LandblockWord, Position)));
		if (ModelId == AcSeasonVegetation::WorldFern)
		{
			OutData.Add(AcAutumnGround::RustStand(LandblockWord, Position, Autumn.Exposure(Position.X, Position.Y),
				Streamer.SampleAutumnWoodland(LandblockWord, Position)));
		}
	}
}

UInstancedStaticMeshComponent* AcWorldStreamerPrivate::CreateSceneryInstancedComponent(
	AActor& Actor, USceneComponent& Root, UStaticMesh& MeshAsset, uint32 ModelId, int32 PlacementCount, uint64 StableKey)
{
	UInstancedStaticMeshComponent* Hism = AcInstancedLod::NewComponent(Actor);
	// The crown turn, its leaf drifts (GatherCrownVariation) and every other per-instance variation follow
	// the placement, not the spawn order.
	AcInstancedLod::SeedVariation(*Hism, StableKey);
	Hism->SetStaticMesh(&MeshAsset);
	Hism->SetupAttachment(&Root);
	Hism->SetMobility(EComponentMobility::Static);
	Hism->SetGenerateOverlapEvents(false);
	Hism->SetCanEverAffectNavigation(false);
	// Terrain-generated scenery leaves the terrain as its GI proxy (#4109, #7330). On the
	// GPU-scene ISM path (AcInstancedLod::NewComponent), keeping the defaults adds tens of
	// thousands of instances to FLumenSceneData and fragments the surface-cache atlas (#7618).
	Hism->SetAffectDistanceFieldLighting(false);
	Hism->SetAffectDynamicIndirectLighting(false);
	// Terrain-generated scenery is set dressing: an authored model (a boulder, a rock, a fern) takes
	// the prop share of the traced ambient (ac.RemasteredPropWorldAmbientScale), as authored trees and
	// bushes do, not the native share sized for retail's textures. Retail meshes keep the native share.
	if (AcDungeonAmbientChannels::IsAuthoredArt(MeshAsset))
	{
		AcDungeonAmbientChannels::SelectProp(*Hism);
	}
	const uint32 PresentationModelId = AcDarkDestinyScenery::PresentationSetup(ModelId);
	if (AcSeasonVegetation::IsWaterLily(PresentationModelId))
	{
		Hism->SetCastShadow(false);
	}
	UAcWinterSpindrift::TagCrown(*Hism, PresentationModelId);
	Hism->NumCustomDataFloats = AcSandstoneVariation::IsSupported(PresentationModelId) ||
		AcSeasonVegetation::IsWinterResponsiveScenery(PresentationModelId) ? 3 : 2;
	if (IsIceFormation(PresentationModelId))
	{
		Hism->NumCustomDataFloats = 9;
		// Screen-space rays through the masked snow edge draw a dark lip
		// on the terrain below. Keep the formation's shadow map instead.
		Hism->SetCastContactShadow(false);
	}
	else
	{
		// A native tree stops the camera at its trunk, not its cut-out leaves (#8963). An ice formation's
		// cut-out snow edge is no canopy, so it keeps its render-triangle camera body.
		AcUtil::UseNativeFoliageCameraCore(MeshAsset);
		if (PresentationModelId == AcSeasonVegetation::WorldFern)
		{
			Hism->NumCustomDataFloats = AcSeasonVegetation::SceneryFernStandCustomData + 1;
		}
	}
	Hism->PreAllocateInstancesMemory(PlacementCount);
	AcInstancedLod::DeferTreeBuild(*Hism);
	AcWorldStreamerPrivate::TagSourceModel(*Hism, ModelId);
	return Hism;
}

static FName SourceModelTag(uint32 ModelId)
{
	return FName(*FString::Printf(TEXT("AcSource_0x%08X"), ModelId));
}

static uint32 SourceModelRevision = 1;

uint32 AcWorldStreamerPrivate::GetSourceModelRevision()
{
	return SourceModelRevision;
}

void AcWorldStreamerPrivate::TagSourceModel(USceneComponent& Component, uint32 ModelId)
{
	++SourceModelRevision;
	Component.ComponentTags.AddUnique(SourceModelTag(ModelId));
}

// Three paintings were hung off their wall or across its edges. Fit the projected
// area onto the backing. Keep the shallow depth test shared with all other rooms
// so nearby objects never become a substitute wall.
static void FitMural(uint32 FullCellId, uint32 ModelId, FTransform& OutPlacement)
{
	if (FullCellId == 0x536D0247 && ModelId == 0x02000952)
	{
		// The reverse of the moving bookcase, below the stair lintel.
		OutPlacement.AddToTranslation(FVector(0., 0., -40.));
		OutPlacement.SetScale3D(FVector(.90, 1., .90));
	}
	else if (FullCellId == 0x536D026A && ModelId == 0x02000954)
	{
		// The wall behind the mantel is 106 cm behind the painted plane.
		OutPlacement.AddToTranslation(OutPlacement.TransformVectorNoScale(FVector(0., -92., -33.)));
		OutPlacement.SetScale3D(FVector(.80, 1., .80));
	}
	else if (FullCellId == 0x482E013B && ModelId == 0x02000961)
	{
		// Hung 4.32 degrees off the hall's end wall, so its right end stood 52 cm clear and got no paint (#9189).
		OutPlacement.SetRotation(FQuat(FVector::UpVector, FMath::DegreesToRadians(-4.32)) * OutPlacement.GetRotation());
		OutPlacement.AddToTranslation(OutPlacement.TransformVectorNoScale(FVector(0., -15., 0.)));
	}
}

void AcWorldStreamerPrivate::ConfigureCellReceiver(UStaticMeshComponent& Mesh, uint32 FullCellId, uint32 ModelId)
{
	static const FName MuralSlot(TEXT("WallMuralProjection"));
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (ModelId == 0 || !Asset || Asset->GetStaticMaterials().Num() != 1 ||
		Asset->GetStaticMaterials()[0].MaterialSlotName != MuralSlot || !AcDungeonAmbientChannels::IsAuthoredArt(*Asset))
	{
		AcUtil::EnableCameraCollision(&Mesh);
		return;
	}
	// Only the wall is solid. The closed volume bounds a depth projection.
	FTransform Placement = Mesh.GetComponentTransform();
	FitMural(FullCellId, ModelId, Placement);
	Mesh.SetWorldTransform(Placement);
	Mesh.SetCastShadow(false);
	Mesh.SetEvaluateWorldPositionOffset(false);
	Mesh.SetCollisionEnabled(ECollisionEnabled::NoCollision);
	AcUtil::OptOutOfCameraCollision(Mesh);
}

void AcWorldStreamerPrivate::ConfigureStaticModel(UStaticMeshComponent& Mesh, uint32 ModelId)
{
	TagSourceModel(Mesh, ModelId);
	UAcStretchedHideComponent::Attach(Mesh, ModelId);
	UAcBuildingPictureComponent::Attach(Mesh, ModelId);
	UAcPalisadeComponent::Attach(Mesh, ModelId);
	if (!IsRecessedStain(ModelId) && ModelId != 0x010017B6 && ModelId != 0x01002FBE &&
		ModelId != 0x01002FC5 && ModelId != 0x01003D64 && ModelId != 0x010041F4 &&
		(ModelId < 0x010045C7 || ModelId > 0x010045CC))
	{
		return;
	}
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	if (Asset && Asset->GetBounds().BoxExtent.GetMin() >= 1.0 && AcDungeonAmbientChannels::IsAuthoredArt(*Asset))
	{
		// M_Stain fades by 20 widths in local space. Include one width for the
		// bounds offset and the furthest corner, even on a scaled placement.
		const double Width = 2.0 * Asset->GetBounds().BoxExtent.X;
		Mesh.SetCullDistance(static_cast<float>(21.0 * Width * Mesh.GetComponentScale().GetAbsMax()));
	}
}

void AcWorldStreamerPrivate::AttachPlacedProps(UMeshComponent& Presented, const FAcScenePlacement& Placement,
	const TArray<FAcScenePlacement>& Placements, bool bHasTrialMesh)
{
	if (!bHasTrialMesh)
	{
		UAcAuthoredPropComponent::Attach(Presented, Placement.ModelId);
	}
	UAcGharundimTerracePropComponent::Attach(Presented, Placement.ModelId);
	if (AcShoSmith::IsSmithCorner(Placement, Placements) || AcShoTrader::IsTraderCorner(Placement, Placements) ||
		AcShoArchmage::IsArchmageCorner(Placement, Placements) || AcShoInn::IsInnCorner(Placement, Placements) ||
		AcShoJeweler::IsJewelerCorner(Placement, Placements))
	{
		UAcShoSmithPropComponent::Attach(Presented, Placement.ModelId);
	}
}

void AcWorldStreamerPrivate::SelectStaticAmbient(const UStaticMesh& Asset, uint32 ModelId,
	UStaticMeshComponent& Mesh, UMeshComponent& Presented, EStaticPlace Place)
{
	if (Place == EStaticPlace::DungeonCell)
	{
		Mesh.ComponentTags.AddUnique(AcDungeonAmbientChannels::DungeonCellTag);
	}
	if (AcDungeonAmbientChannels::IsAuthoredArt(Asset))
	{
		const bool bOutdoors = Place == EStaticPlace::Outdoors;
		AcWallArtAmbient::Select(Mesh, ModelId, bOutdoors);
		AcWallArtAmbient::Select(Presented, ModelId, bOutdoors);
	}
}

uint32 AcWorldStreamerPrivate::FindSourceModel(const USceneComponent& Component)
{
	for (const FName& Tag : Component.ComponentTags)
	{
		const FString Text = Tag.ToString();
		if (Text.StartsWith(TEXT("AcSource_0x")))
		{
			return static_cast<uint32>(FCString::Strtoui64(*Text.Mid(11), nullptr, 16));
		}
	}
	return 0;
}

bool AcWorldStreamerPrivate::HasSourceModel(const AActor& Actor, uint32 ModelId)
{
	const FName Tag = SourceModelTag(ModelId);
	TInlineComponentArray<USceneComponent*> Components(&Actor);
	return Components.ContainsByPredicate([&Tag](const USceneComponent* Component) { return Component->ComponentHasTag(Tag); });
}

AActor* AcWorldStreamerPrivate::SpawnMeshlessEffectsHolder(UWorld& World,
	const UAcAssetLibrary& Assets, UAcEffectsDomain* Effects, uint32 SetupId,
	const FTransform& SpawnTransform, bool bOutdoor, uint32 ParticleCellId, FName LightTag, uint32 SourceCellId)
{
	// Missing or failed art is NOT a marker: only a setup the corpus marks empty by design, and
	// that owns lights or a default particle script, gets a holder -- anything else stays skipped.
	const TSharedPtr<const FAcParticleProgramLibrary>& Programs = Assets.GetParticlePrograms();
	const FAcParticleSetupProgram* Program = Programs ? Programs->Setups.Find(SetupId) : nullptr;
	const bool bCarriesEffects = Assets.SetupLightDefs.Contains(SetupId) ||
		(Program && Program->DefaultScript != 0);
	if (!Effects || !bCarriesEffects || !Assets.IsSetupMeshEmptyByDesign(SetupId))
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	AActor* Actor = World.SpawnActor<AActor>(AActor::StaticClass(), SpawnTransform, Params);
	if (Actor == nullptr)
	{
		return nullptr;
	}
	USceneComponent* Root = NewObject<USceneComponent>(Actor);
	Actor->SetRootComponent(Root);
	Actor->SetActorTransform(SpawnTransform);
	Root->SetMobility(EComponentMobility::Static);
	TagSourceModel(*Root, SetupId);
	Root->RegisterComponent();
	// No housing mesh to treat, so no fixture treatment.
	if (!LightTag.IsNone()) Actor->Tags.Add(LightTag);
	Effects->AttachSetupLights(Actor, SetupId, /*bActive*/ true, /*OutComponents*/ nullptr,
		bOutdoor, /*bFixtureHousing*/ false, /*bCreatureLight*/ false, SourceCellId);
	Effects->AttachStaticParticleProgram(Actor, SetupId, ParticleCellId);
	return Actor;
}

UAcStaticParticleComponent* AcWorldStreamerPrivate::AttachPlacementEffects(UAcEffectsDomain& Effects, AActor& Actor,
	uint32 ModelId, bool bOutdoor, uint32 SourceCellId, uint32 ParticleCellId, const UAcAssetLibrary* Assets)
{
	const uint32 SetupId = AcAuthoredProp::EffectsSetup(ModelId);
	// A placed lava or acid floor slides its texture as retail's script sets it to (the Mag-Ma! sheet's twins).
	if (Assets)
	{
		const FVector2f Rate = Assets->FindSetupTextureVelocity(ModelId);
		if (!Rate.IsZero()) { AcTextureScroll::ApplyToActor(Actor, Rate); }
	}
	Effects.AttachSetupLights(&Actor, SetupId, /*bActive*/ true, /*OutComponents*/ nullptr, bOutdoor,
		/*bFixtureHousing*/ true, /*bCreatureLight*/ false, SourceCellId, ModelId);
	UAcStaticParticleComponent* Program = Effects.AttachStaticParticleProgram(&Actor, SetupId, ParticleCellId);
	if (Program && SetupId != ModelId) { Program->SetRelativeTransform(UAcAuthoredPropComponent::RestingMount(ModelId)); }
	return Program;
}

TOptional<uint32> AcWorldStreamerPrivate::StandaloneVariant(
	const UAcAssetLibrary& Assets, uint32 LandblockWord, const FAcScenePlacement& Placement)
{
	const bool bDungeonSpike = Placement.ModelId == 0x020008DFu || Placement.ModelId == 0x020008E0u;
	if (!IsWoodlandBroadleaf(Placement.ModelId) && !IsLavenderPrism(Placement.ModelId) && !bDungeonSpike)
	{
		return {};
	}
	return ChooseSceneryPlacementVariant(LandblockWord, Placement.ModelId,
		Placement.AcPos, Assets.GetStreamedSetupMeshVariantCount(Placement.ModelId));
}

TOptional<uint32> AcWorldStreamerPrivate::ChooseSceneryPlacementVariant(
	uint32 LandblockWord, uint32 ModelId, const FVector& AcPos, uint32 VariantCount)
{
	if (VariantCount <= 1u)
	{
		return {};
	}
	// Quantize AC landblock-local meters to 10 cm buckets so tiny float noise cannot flip a tree's
	// variant while nearby placements several meters apart hash independently.
	const uint64 Qx = static_cast<uint64>(static_cast<uint32>(FMath::RoundToInt(AcPos.X * 10.0)));
	const uint64 Qy = static_cast<uint64>(static_cast<uint32>(FMath::RoundToInt(AcPos.Y * 10.0)));
	const uint64 Qz = static_cast<uint64>(static_cast<uint32>(FMath::RoundToInt(AcPos.Z * 10.0)));
	uint64 H = (static_cast<uint64>(LandblockWord) << 32) ^ static_cast<uint64>(ModelId);
	auto Mix = [](uint64 X) -> uint64
	{
		X += 0x9E3779B97F4A7C15ull;
		X = (X ^ (X >> 30)) * 0xBF58476D1CE4E5B9ull;
		X = (X ^ (X >> 27)) * 0x94D049BB133111EBull;
		return X ^ (X >> 31);
	};
	H = Mix(H ^ Mix(Qx));
	H = Mix(H ^ Mix(Qy));
	H = Mix(H ^ Mix(Qz));
	const uint32 Index = static_cast<uint32>(H % static_cast<uint64>(VariantCount));
	return Index == 0u ? TOptional<uint32>() : TOptional<uint32>(Index);
}

void AcWorldStreamerPrivate::BuildSceneryBatchGroups(const TArray<FAcScenePlacement>& Placements,
	const TSet<uint32>& AnimatedModels,
	TFunctionRef<bool(uint32)> HasBareTreeMeshFn,
	TFunctionRef<float(uint32, const FVector&)> SampleWinterCoverFn,
	TFunctionRef<bool(uint32, const FVector&)> IsOasisCrownFn, TArray<FSceneryBatchGroup>& OutGroups)
{
	BuildSceneryBatchGroups(0u, Placements, AnimatedModels,
		[](uint32) { return 1u; },
		[&HasBareTreeMeshFn](uint32 ModelId, TOptional<uint32>) { return HasBareTreeMeshFn(ModelId); },
		SampleWinterCoverFn, IsOasisCrownFn, OutGroups);
}

void AcWorldStreamerPrivate::BuildSceneryBatchGroups(uint32 LandblockWord, const TArray<FAcScenePlacement>& Placements,
	const TSet<uint32>& AnimatedModels,
	TFunctionRef<uint32(uint32)> VariantCountFn,
	TFunctionRef<bool(uint32, TOptional<uint32>)> HasBareTreeMeshFn,
	TFunctionRef<float(uint32, const FVector&)> SampleWinterCoverFn,
	TFunctionRef<bool(uint32, const FVector&)> IsOasisCrownFn, TArray<FSceneryBatchGroup>& OutGroups)
{
	TMap<uint32, TArray<FAcScenePlacement>> PlacementsByModel;
	for (const FAcScenePlacement& Placement : Placements)
	{
		PlacementsByModel.FindOrAdd(Placement.ModelId).Add(Placement);
	}
	TArray<uint32> ModelIds;
	PlacementsByModel.GetKeys(ModelIds);
	ModelIds.Sort();
	OutGroups.Reset();
	OutGroups.Reserve(ModelIds.Num());

	const auto EmitGroup = [&OutGroups](uint32 ModelId, TOptional<uint32> PlacementVariant,
		bool bDefaultAnimated, bool bLeafySplit, TArray<FAcScenePlacement>&& GroupPlacements)
	{
		FSceneryBatchGroup& Group = OutGroups.AddDefaulted_GetRef();
		Group.ModelId = ModelId;
		Group.PlacementVariant = PlacementVariant;
		Group.bDefaultAnimated = bDefaultAnimated;
		Group.bLeafySplitBatch = bLeafySplit;
		Group.Placements = MoveTemp(GroupPlacements);
		for (const FAcScenePlacement& Placement : Group.Placements)
		{
			Group.StablePlacementCount += Placement.PlacementId != 0 ? 1u : 0u;
		}
	};

	const auto EmitModelSlice = [&](uint32 ModelId, TOptional<uint32> PlacementVariant,
		bool bDefaultAnimated, TArray<FAcScenePlacement>&& SlicePlacements)
	{
		const uint32 PresentationModelId = AcDarkDestinyScenery::PresentationSetup(ModelId);
		const bool bBroadleaf = !bDefaultAnimated && AcSeasonVegetation::IsWinterBroadleaf(PresentationModelId);
		if (bBroadleaf)
		{
			// #8578: the crown flag is per component, so oasis trees that turn in a sheltered block get their own batch.
			TArray<FAcScenePlacement> Oasis;
			TArray<FAcScenePlacement> Rest;
			for (const FAcScenePlacement& Placement : SlicePlacements)
			{
				(IsOasisCrownFn(PresentationModelId, Placement.AcPos) ? Oasis : Rest).Add(Placement);
			}
			if (Oasis.Num() > 0)
			{
				EmitGroup(ModelId, PlacementVariant, false, false, MoveTemp(Oasis));
				if (Rest.IsEmpty())
				{
					return;
				}
				SlicePlacements = MoveTemp(Rest);
			}
		}
		if (bBroadleaf && SlicePlacements.Num() > 1 && HasBareTreeMeshFn(ModelId, PlacementVariant))
		{
			TArray<FAcScenePlacement> BareEligible;
			TArray<FAcScenePlacement> LeafyOnly;
			for (const FAcScenePlacement& Placement : SlicePlacements)
			{
				if (SampleWinterCoverFn(PresentationModelId, Placement.AcPos) >= AcSeasonVegetation::BareTreeRootCoverThreshold)
				{
					BareEligible.Add(Placement);
				}
				else
				{
					LeafyOnly.Add(Placement);
				}
			}
			if (BareEligible.Num() > 0 && LeafyOnly.Num() > 0)
			{
				EmitGroup(ModelId, PlacementVariant, false, false, MoveTemp(BareEligible));
				EmitGroup(ModelId, PlacementVariant, false, true, MoveTemp(LeafyOnly));
				return;
			}
		}
		EmitGroup(ModelId, PlacementVariant, bDefaultAnimated, false, MoveTemp(SlicePlacements));
	};

	for (const uint32 ModelId : ModelIds)
	{
		const bool bDefaultAnimated = AnimatedModels.Contains(ModelId);
		TArray<FAcScenePlacement> ModelPlacements = MoveTemp(PlacementsByModel.FindChecked(ModelId));
		const uint32 VariantCount = bDefaultAnimated ? 1u : FMath::Max(1u, VariantCountFn(ModelId));
		if (VariantCount <= 1u)
		{
			EmitModelSlice(ModelId, {}, bDefaultAnimated, MoveTemp(ModelPlacements));
			continue;
		}
		TArray<TArray<FAcScenePlacement>> VariantBuckets;
		VariantBuckets.SetNum(static_cast<int32>(VariantCount));
		for (FAcScenePlacement& Placement : ModelPlacements)
		{
			const TOptional<uint32> Chosen =
				ChooseSceneryPlacementVariant(LandblockWord, ModelId, Placement.AcPos, VariantCount);
			VariantBuckets[static_cast<int32>(Chosen.Get(0u))].Add(MoveTemp(Placement));
		}
		for (uint32 VariantIdx = 0u; VariantIdx < VariantCount; ++VariantIdx)
		{
			TArray<FAcScenePlacement>& Bucket = VariantBuckets[static_cast<int32>(VariantIdx)];
			if (Bucket.IsEmpty())
			{
				continue;
			}
			const TOptional<uint32> Variant = VariantIdx == 0u ? TOptional<uint32>() : TOptional<uint32>(VariantIdx);
			EmitModelSlice(ModelId, Variant, false, MoveTemp(Bucket));
		}
	}
}

double AcWorldStreamerPrivate::GetNextMeshPassSeconds()
{
	constexpr double SceneMeshPassSeconds = 0.05;
	return AcGroundWindow::IsScene() ? FPlatformTime::Seconds() + SceneMeshPassSeconds : 0.0;
}
