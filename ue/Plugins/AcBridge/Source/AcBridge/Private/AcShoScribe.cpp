#include "AcShoScribe.h"

#include "AcAuthoredPropComponent.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

static bool IsScribeMeshReady(const UStaticMesh* Mesh)
{
	return Mesh && !Mesh->GetStaticMaterials().IsEmpty() &&
		!Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; });
}

bool AcShoScribe::IsRoom(uint32 Shape)
{
	return Shape >= 0x03650000 && Shape <= 0x0365000A;
}

TArray<FSoftObjectPath> AcShoScribe::AssetPaths()
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_exterior")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoScribe::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x03650000; Shape <= 0x0365000A; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static void AttachScribeShape(UMeshComponent& Source, const FString& Name, FName BoundTag)
{
	if (!Source.GetOwner() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoScribe::AssetRoot) + Name);
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"));
	if (!IsScribeMeshReady(Mesh) || !Hidden)
	{
		return;
	}
	if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource))
	{
		Detail->ComponentTags.Add(TEXT("ShoScribeAuthored"));
		for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
		{
			UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
		}
		Source.ComponentTags.Add(BoundTag);
	}
}

void AcShoScribe::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (Identity == ExteriorId && !Source.ComponentHasTag(TEXT("ShoScribeBound")))
	{
		AttachScribeShape(Source, TEXT("SM_exterior"), TEXT("ShoScribeBound"));
		if (Source.ComponentHasTag(TEXT("ShoScribeBound")))
		{
			if (UWorld* World = Source.GetWorld()) { UAcAuthoredPropComponent::RefreshShoLanternMounts(*World); }
		}
	}
}

void AcShoScribe::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if (IsRoom(Shape) && Source.GetStaticMesh())
	{
		AttachScribeShape(Source, FString::Printf(TEXT("SM_room_%08X"), Shape), TEXT("ShoScribeInteriorBound"));
	}
}
