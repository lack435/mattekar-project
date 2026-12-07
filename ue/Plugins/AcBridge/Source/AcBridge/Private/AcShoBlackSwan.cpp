#include "AcShoBlackSwan.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoBlackSwan::IsRoom(uint32 Shape)
{
	return Shape >= 0x03660000 && Shape <= 0x03660007;
}

TArray<FSoftObjectPath> AcShoBlackSwan::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_roof")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoBlackSwan::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03660000; Shape <= 0x03660007; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_stair_02000303")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static void AttachBlackSwanShapes(UMeshComponent& Source, const TArray<FString>& Names, FName BoundTag)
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
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoBlackSwan::AssetRoot) + Name);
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
			Detail->ComponentTags.Add(TEXT("ShoBlackSwanAuthored"));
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

void AcShoBlackSwan::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity == ExteriorId)
	{
		AttachBlackSwanShapes(Source, {TEXT("SM_exterior"), TEXT("SM_roof")}, TEXT("ShoBlackSwanBound"));
	}
}

void AcShoBlackSwan::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		AttachBlackSwanShapes(Source, {FString::Printf(TEXT("SM_room_%08X"), Shape)}, TEXT("ShoBlackSwanInteriorBound"));
	}
}
