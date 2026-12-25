// ============================================================================
// Static-snow bindings, streamer side: binding a resident static mesh and the per-placement
// snow MIDs that carry its snow state. The bindings, their history writes and the revisioned
// delta stream live in UAcStaticSnowBindingService (AcStaticSnowBindingService.cpp).
// ============================================================================

#include "AcWorldStreamer.h"
#include "AcAuthoredPropPolicy.h"
#include "AcStaticSnowBindingService.h"
#include "AcSurfaceWeatherService.h"
#include "AcWaterTerrainGrid.h"
#include "AcWorldStreamerState.h"
#include "AcBridgeSubsystem.h"
#include "Util/AcFrameMath.h"

#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"

#include "AcBridgeLog.h"

bool UAcWorldStreamer::SetStaticSurfaceSnowHistory(uint32 LandblockWord, uint32 PlacementId,
	float History, uint8 Mode)
{
	return StaticSnow->SetHistory(LandblockWord, PlacementId, History, Mode);
}

void UAcWorldStreamer::SetStaticSurfaceSnowRestingFloor(const UMeshComponent& Mesh, float Floor)
{
	StaticSnow->SetWinterRestingFloor(Mesh, Floor);
}

bool UAcWorldStreamer::FollowsPlacementSnow(const UMeshComponent& Mesh, const UMaterialInterface& Finish) const
{
	const FAcStaticSnowBinding* Binding = StaticSnow->FindBindingForComponent(Mesh);
	return Binding && Binding->MaterialInstances.ContainsByPredicate(
		[&Finish](const TWeakObjectPtr<UMaterialInstanceDynamic>& Worn) { return Worn.Get() == &Finish; });
}

bool UAcWorldStreamer::GetStaticSurfaceSnowPlacementChanges(uint64& InOutRevision,
	bool& bOutFullSnapshot, TArray<FAcStaticSnowPlacementSample>& OutUpserts,
	TArray<uint64>& OutRemovedKeys)
{
	return StaticSnow->GetPlacementChanges(InOutRevision, bOutFullSnapshot, OutUpserts, OutRemovedKeys);
}

bool UAcWorldStreamer::GetBiomeOriginalMotionBindings(uint64& InOutRevision,
	TArray<FBiomeOriginalMotionBindingV1>& OutBindings) const
{
	return StaticSnow->GetBiomeOriginalMotionBindings(InOutRevision, OutBindings);
}

bool UAcWorldStreamer::SetBiomeOriginalMotion(
	const FBiomeOriginalMotionBindingV1& Binding, float Strength, float Archetype)
{
	return StaticSnow->SetBiomeOriginalMotion(Binding, Strength, Archetype);
}

void UAcWorldStreamer::PopulateStaticSnowPlacement(FAcStaticSnowBinding& Binding,
	uint32 LandblockWord, const FTransform& WorldTransform) const
{
	FVector AbsoluteCm = WorldTransform.GetLocation();
	if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		AbsoluteCm += FVector(World->OriginLocation);
	}
	const float WorldAcX = AbsoluteCm.X / AcUtil::AcToUe;
	const float WorldAcY = -AbsoluteCm.Y / AcUtil::AcToUe;
	const float BlockX = static_cast<float>((LandblockWord >> 8) & 0xff);
	const float BlockY = static_cast<float>(LandblockWord & 0xff);
	Binding.AcLocalOrigin = FVector(
		FMath::Clamp(WorldAcX - BlockX * AcUtil::AcLandblockMeters,
			0.0f, AcUtil::AcLandblockMeters - KINDA_SMALL_NUMBER),
		FMath::Clamp(WorldAcY - BlockY * AcUtil::AcLandblockMeters,
			0.0f, AcUtil::AcLandblockMeters - KINDA_SMALL_NUMBER),
		0.0f);
	Binding.OrientationRetention = FMath::Clamp(
		WorldTransform.GetUnitAxis(EAxis::Z).Z, 0.0f, 1.0f);
}

void UAcWorldStreamer::AddStaticSnowBinding(uint32 LandblockWord, uint32 PlacementId,
	FAcStaticSnowBinding&& Binding)
{
	StaticSnow->Add(LandblockWord, PlacementId, MoveTemp(Binding));
}

void UAcWorldStreamer::CommitStaticSnowBindings(
	TMap<uint64, FAcStaticSnowBinding>& Bindings)
{
	StaticSnow->Commit(Bindings);
}

uint64 UAcWorldStreamer::AllocateStaticSnowStreamGeneration()
{
	return StaticSnow->AllocateStreamGeneration();
}

// Hand-placed copies of what the world also scatters in its water: they match their scattered neighbours.
static bool BelongsInWater(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x01000A6F: case 0x0100369E: case 0x0100369F: case 0x010036AD: case 0x010036E6: case 0x010036E7:
	case 0x010036E8: case 0x010036E9: case 0x020003C6: case 0x020003CB: case 0x020003D1: case 0x020003D2:
	case 0x020003D3: case 0x020003E0: case 0x020003E3: case 0x020003F7: case 0x020004BF: case 0x02000585:
	case 0x020005C9: case 0x02000686: case 0x02000A38: case 0x020014A1: case 0x020014A2: case 0x020014A3:
	case 0x020014AF: case 0x020014B0: case 0x020014B1: case 0x020014B5: case 0x020014B6:
		return true;
	default:
		break;
	}
	const AcAuthoredProp::ERole Role = AcAuthoredProp::Role(ModelId);
	return Role == AcAuthoredProp::ERole::RockPile || Role == AcAuthoredProp::ERole::RockPileLight ||
		Role == AcAuthoredProp::ERole::DarkRockPile || Role == AcAuthoredProp::ERole::FlatRock;
}

TOptional<FAcShoreSnowSite> UAcWorldStreamer::FindShoreSnowSite(const UStaticMeshComponent& Mesh, uint32 ModelId) const
{
	constexpr double ClearOfWaterCm = 5.0;
	const UStaticMesh* Asset = Mesh.GetStaticMesh();
	const int32 Cells = State().WorldVertexDim - 1;
	if (!Asset || Cells <= 0 || BelongsInWater(ModelId)) { return {}; }
	FVector OriginCm = Mesh.GetComponentLocation();
	// Placements are posed before they register, so their component bounds are not built yet: take the asset's.
	double TopCm = Asset->GetBounds().GetBox().TransformBy(Mesh.GetComponentTransform()).Max.Z;
	if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr)
	{
		OriginCm += FVector(World->OriginLocation);
		TopCm += World->OriginLocation.Z;
	}
	float WaterCm = 0.0f;
	if (!GetWaterSurfaceHeightAtAcCm(OriginCm.X, -OriginCm.Y, WaterCm) || TopCm < WaterCm + ClearOfWaterCm) { return {}; }

	const double CellCm = State().WorldCellSizeM * AcUtil::AcToUe;
	const FVector2D Origin(OriginCm.X / CellCm, -OriginCm.Y / CellCm);
	const FIntPoint Center(FMath::RoundToInt32(Origin.X), FMath::RoundToInt32(Origin.Y));
	TOptional<FAcShoreSnowSite> Nearest;
	double NearestSquared = FMath::Square(static_cast<double>(Cells)); // a landblock's width
	for (int32 X = FMath::Max(0, Center.X - Cells); X <= Center.X + Cells; ++X)
	{
		for (int32 Y = FMath::Max(0, Center.Y - Cells); Y <= Center.Y + Cells; ++Y)
		{
			const double Squared = FVector2D::DistSquared(FVector2D(X, Y), Origin);
			if (Squared >= NearestSquared || X / Cells > 0xff || Y / Cells > 0xff) { continue; }
			FAcShoreSnowSite Site;
			Site.LandblockWord = (static_cast<uint32>(X / Cells) << 8) | static_cast<uint32>(Y / Cells);
			Site.AcLocalOrigin = FVector(X % Cells, Y % Cells, 0.0) * State().WorldCellSizeM;
			uint8 Type = 0;
			if (!SampleTerrainType(Site.LandblockWord, Site.AcLocalOrigin, Type) ||
				AcWaterTerrainGrid::IsWaterTerrainType(Type))
			{
				continue;
			}
			NearestSquared = Squared;
			Nearest = Site;
		}
	}
	return Nearest;
}

void UAcWorldStreamer::BindStaticSurfaceSnow(UMeshComponent* Mesh, uint32 LandblockWord,
	uint32 PlacementId, const TOptional<FAcShoreSnowSite>& ShoreSite)
{
	if (!Mesh) { return; }
	FAcStaticSnowBinding Binding;
	Binding.Component = Mesh;
	Binding.Mode = PlacementId != 0 ? 1 : 0;
	Binding.StableGroupKey = StaticSnowKey(LandblockWord, PlacementId);
	Binding.StreamGeneration = AllocateStaticSnowStreamGeneration();
	Binding.GroupPlacementCount = PlacementId != 0 ? 1 : 0;
	Binding.SpatialKind = EAcStaticSnowSpatialKindV1::StaticComponent;
	Binding.ShoreSite = ShoreSite;
	PopulateStaticSnowPlacement(Binding, LandblockWord, Mesh->GetComponentTransform());
	AddStaticSnowMaterials(*Mesh, Binding);
	if (PlacementId != 0 && Binding.MaterialInstances.Num() > 0)
	{
		AddStaticSnowBinding(LandblockWord, PlacementId, MoveTemp(Binding));
	}
}

void UAcWorldStreamer::AddStaticSnowMaterials(UMeshComponent& Mesh, FAcStaticSnowBinding& Binding, bool bWrappedOnly)
{
	for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot) { AddStaticSnowMaterial(Mesh, Slot, Binding, bWrappedOnly); }
}

UMaterialInstanceDynamic* UAcWorldStreamer::AddStaticSnowMaterial(UMeshComponent& Mesh, int32 Slot,
	FAcStaticSnowBinding& Binding, bool bWrappedOnly)
{
	// Never flatten a transient dissolve override into this per-placement binding: see
	// ResolveStableSurfaceSource. Its parent is a dissolve master, so the flattening below would
	// leave the mesh wearing a frozen fade with no albedo under it.
	UMaterialInterface* Current = ResolveStableSurfaceSource(Mesh.GetMaterial(Slot));
	if (!Current || (bWrappedOnly && !SurfaceWeather->FindSurfaceWeatherKey(Current))) { return nullptr; }
	// ApplySurfaceWeatherMaterials normally leaves a cached runtime MID in this slot. UE does
	// not permit a MID to parent another MID. Flatten the per-placement instance onto the
	// wrapper's legal material/MIC parent, then copy every runtime override so source textures,
	// palette/override state, coverage, and response parameters survive intact.
	UMaterialInterface* ValidParent = Current;
	UMaterialInstanceDynamic* WeatherMID = Cast<UMaterialInstanceDynamic>(Current);
	if (WeatherMID && WeatherMID->Parent) { ValidParent = WeatherMID->Parent; }
	if (Cast<UMaterialInstanceDynamic>(ValidParent))
	{
		UE_LOG(LogAcWorldStream, Error,
			TEXT("AC surface snow: refusing nested MID parent on slot %d of %s"),
			Slot, *GetNameSafe(&Mesh));
		return nullptr;
	}
	UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(ValidParent, this);
	if (!MID) { return nullptr; }
	if (WeatherMID) { MID->CopyParameterOverrides(WeatherMID); }
	// A part joining a live binding takes the placement's current history.
	MID->SetScalarParameterValue(TEXT("SurfaceSnowHistory"), Binding.History);
	MID->SetScalarParameterValue(TEXT("SurfaceSnowHistoryMode"), static_cast<float>(Binding.Mode));
	Mesh.SetMaterial(Slot, MID);
	Binding.MaterialInstances.Add(MID);
	SurfaceWeather->RegisterStaticSnowWrapper(*MID, *Current);
	return MID;
}

void UAcWorldStreamer::RemoveStaticSnowBindings(uint32 LandblockWord,
	EAcStaticSnowSpatialKindV1 SpatialKind)
{
	TSet<uint32> Words;
	Words.Add(LandblockWord);
	RemoveStaticSnowBindings(Words, SpatialKind);
}

void UAcWorldStreamer::RemoveStaticSnowBindings(const TSet<uint32>& LandblockWords,
	EAcStaticSnowSpatialKindV1 SpatialKind)
{
	StaticSnow->Remove(LandblockWords, SpatialKind);
}
