#include "AcShoJeweler.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoJeweler::IsRoom(uint32 Shape)
{
	return Shape >= 0x03550000 && Shape <= 0x0355000E;
}

bool AcShoJeweler::IsReady()
{
	return AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_exterior")) &&
		AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_roof")) &&
		AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
}

bool AcShoJeweler::MatchesCorner(const FVector& Position)
{
	// The two hip roofs' native corner fittings, in building-local centimetres.
	const FVector Absolute(FMath::Abs(Position.X), FMath::Abs(Position.Y), Position.Z);
	return Absolute.Equals(FVector(1075, 825, 360), 1.0) || Absolute.Equals(FVector(625, 625, 680), 1.0);
}

bool AcShoJeweler::IsJewelerCorner(const FAcScenePlacement& Prop, const TArray<FAcScenePlacement>& Placements)
{
	if (Prop.ModelId != AcShoSmith::CornerId)
	{
		return false;
	}
	for (const FAcScenePlacement& Building : Placements)
	{
		if (Building.ModelId == ExteriorId && Building.Scale > 0)
		{
			const FVector Local = Building.AcRot.UnrotateVector(Prop.AcPos - Building.AcPos) * (100.0 / Building.Scale);
			if (MatchesCorner(FVector(Local.X, -Local.Y, Local.Z)))
			{
				return true;
			}
		}
	}
	return false;
}

TArray<FSoftObjectPath> AcShoJeweler::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_roof")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoJeweler::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03550000; Shape <= 0x0355000E; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_stair_02000291")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static void AttachJewelerShapes(UMeshComponent& Source, const TArray<FString>& Names, FName BoundTag)
{
	if (!Source.GetOwner() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!Hidden)
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FString& Name : Names)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoJeweler::AssetRoot) + Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return;
		}
		Meshes.Add(Mesh);
	}
	for (UStaticMesh* Mesh : Meshes)
	{
		if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
		{
			Detail->ComponentTags.Add(TEXT("ShoJewelerAuthored"));
		}
		else
		{
			return;
		}
	}
	for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
	}
	Source.ComponentTags.Add(BoundTag);
}

void AcShoJeweler::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity == ExteriorId)
	{
		AttachJewelerShapes(Source, {TEXT("SM_exterior"), TEXT("SM_roof")}, TEXT("ShoJewelerBound"));
	}
}

void AcShoJeweler::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		AttachJewelerShapes(Source, {FString::Printf(TEXT("SM_room_%08X"), Shape)}, TEXT("ShoJewelerInteriorBound"));
	}
}
