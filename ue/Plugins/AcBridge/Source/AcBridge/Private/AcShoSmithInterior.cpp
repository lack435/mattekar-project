#include "AcShoSmith.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoSmith::IsRoom(uint32 Shape)
{
	return Shape >= 0x03620000 && Shape <= 0x03620018;
}

TArray<FSoftObjectPath> AcShoSmith::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03620000; Shape <= 0x03620018; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(InteriorRoot) +
			FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

void AcShoSmith::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (!IsRoom(Shape) || !Source.GetStaticMesh() || !Source.GetOwner() ||
		Source.ComponentHasTag(TEXT("ShoSmithInteriorBound")))
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(InteriorRoot) +
		FString::Printf(TEXT("SM_room_%08X"), Shape));
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AssetRoot) + TEXT("M_hidden"));
	if (!Mesh || !Hidden || Mesh->GetStaticMaterials().IsEmpty() ||
		Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
	{
		return;
	}
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoSmithInteriorAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(TEXT("ShoSmithInteriorBound"));
	}
}
