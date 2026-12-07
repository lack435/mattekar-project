#include "AcShoFences.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

bool AcShoFences::IsSupported(uint32 Identity)
{
	return Identity == Straight || Identity == Diagonal || Identity == Panel || Identity == Gateway;
}

TArray<FSoftObjectPath> AcShoFences::AssetPaths(uint32 Identity)
{
	TArray<FSoftObjectPath> Paths;
	if (!IsSupported(Identity))
	{
		return Paths;
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, Identity)));
	if (Identity == Gateway)
	{
		for (const TCHAR* Name : {TEXT("banner_cloth"), TEXT("bell_0"), TEXT("bell_1")})
		{
			Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
		}
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

void AcShoFences::Attach(UStaticMeshComponent& Source, uint32 Identity)
{
	if (!IsSupported(Identity) || !Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("ShoFenceBound")))
	{
		return;
	}
	const TArray<FSoftObjectPath> Paths = AssetPaths(Identity);
	TArray<UStaticMesh*> Meshes;
	// Each identity is admitted independently; the gateway requires its moving parts too.
	for (int32 Index = 0; Index < Paths.Num() - 1; ++Index)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Paths[Index].ToString());
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() || Mesh->GetStaticMaterials().ContainsByPredicate(
			[](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return;
		}
		Meshes.Add(Mesh);
	}
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(Paths.Last().ToString());
	if (!Hidden)
	{
		return;
	}
	for (int32 Index = 0; Index < Meshes.Num(); ++Index)
	{
		UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Meshes[Index], EAcPresentationLighting::RetainSource);
		if (!Detail)
		{
			return;
		}
		Detail->ComponentTags.Add(TEXT("ShoFenceAuthored"));
		if (Index > 0)
		{
			AcUtil::OptOutOfCameraCollision(*Detail);
			const FVector Extent = Meshes[Index]->GetBounds().BoxExtent * Source.GetComponentScale().GetAbs();
			const double Padding = Index == 1 ? 52.0 : 36.0;
			Detail->SetBoundsScale(1.0 + Padding / FMath::Max(0.1, Extent.GetMin()));
		}
	}
	for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Slot, Hidden);
	}
	Source.ComponentTags.Add(TEXT("ShoFenceBound"));
}
