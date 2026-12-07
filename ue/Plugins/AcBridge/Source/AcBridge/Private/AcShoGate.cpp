#include "AcShoGate.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Engine/World.h"
#include "Util/AcMeshCollision.h"

namespace
{
	struct FAcShoGateBellEntry
	{
		TWeakObjectPtr<UStaticMeshComponent> Bell;
		int32 Index = 0;
	};
}

// Every bell Attach presented, in any world. Game thread only; entries prune as their gates unload.
static TArray<FAcShoGateBellEntry>& ShoGateBells()
{
	static TArray<FAcShoGateBellEntry> Bells;
	return Bells;
}

TArray<FSoftObjectPath> AcShoGate::AssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (const TCHAR* Name : {TEXT("architecture"), TEXT("banner_cloth"), TEXT("bell_0"), TEXT("bell_1")})
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

void AcShoGate::Attach(UStaticMeshComponent& Source, uint32 Model)
{
	if (Model != Identity || !Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(TEXT("ShoGateBound")))
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	const TArray<FSoftObjectPath> Paths = AssetPaths();
	// Admit architecture and decorations together. Missing optional content
	// retains the original gate instead of leaving a partly replaced assembly.
	for (int32 Index = 0; Index < 4; ++Index)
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
		Detail->ComponentTags.Add(TEXT("ShoGateAuthored"));
		if (Index >= 2)
		{
			ShoGateBells().Add(FAcShoGateBellEntry{Detail, Index - 2});
		}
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
	Source.ComponentTags.Add(TEXT("ShoGateBound"));
}

void AcShoGate::ForEachBell(const UWorld& World, TFunctionRef<void(UStaticMeshComponent& Bell, int32 Index)> Visit)
{
	TArray<FAcShoGateBellEntry>& Bells = ShoGateBells();
	Bells.RemoveAllSwap([](const FAcShoGateBellEntry& Entry) { return !Entry.Bell.IsValid(); });
	for (const FAcShoGateBellEntry& Entry : Bells)
	{
		UStaticMeshComponent* Bell = Entry.Bell.Get();
		if (Bell->GetWorld() == &World)
		{
			Visit(*Bell, Entry.Index);
		}
	}
}
