#include "AcShoFletcher.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static bool IsFletcherMeshReady(const UStaticMesh* Mesh)
{
	return Mesh && !Mesh->GetStaticMaterials().IsEmpty() &&
		!Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; });
}

bool AcShoFletcher::IsRoom(uint32 Shape)
{
	return Shape >= 0x034D0000 && Shape <= 0x034D000F;
}

TArray<FSoftObjectPath> AcShoFletcher::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoFletcher::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x034D0000; Shape <= 0x034D000F; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static void AttachFletcherShape(UMeshComponent& Source, const FString& Name, FName BoundTag)
{
	if (!Source.GetOwner() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoFletcher::AssetRoot) + Name);
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!IsFletcherMeshReady(Mesh) || !Hidden)
	{
		return;
	}
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoFletcherAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(BoundTag);
	}
}

void AcShoFletcher::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity == ExteriorId)
	{
		AttachFletcherShape(Source, TEXT("SM_exterior"), TEXT("ShoFletcherBound"));
	}
}

void AcShoFletcher::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		AttachFletcherShape(Source, FString::Printf(TEXT("SM_room_%08X"), Shape), TEXT("ShoFletcherInteriorBound"));
	}
}
