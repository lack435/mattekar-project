#include "AcCanvasPavilion.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

bool AcCanvasPavilion::IsSupported(uint32 ModelOrShape)
{
	return ModelOrShape == ExteriorId || ModelOrShape == EntryId || ModelOrShape == RoomId || IsWedding(ModelOrShape);
}

bool AcCanvasPavilion::IsWedding(uint32 ModelOrShape)
{
	return ModelOrShape == WeddingExteriorId || ModelOrShape == WeddingLeftId ||
		ModelOrShape == WeddingRightId || ModelOrShape == WeddingEntryId;
}

UStaticMeshComponent* AcCanvasPavilion::Attach(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	if (!IsSupported(ModelOrShape) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("CanvasPavilionAttached")))
	{
		return nullptr;
	}
	TArray<UStaticMesh*> Meshes;
	const bool bWedding = IsWedding(ModelOrShape);
	const TArray<const TCHAR*> Names = bWedding
		? TArray<const TCHAR*>{TEXT("exterior"), TEXT("left"), TEXT("right"), TEXT("entry")}
		: TArray<const TCHAR*>{TEXT("exterior"), TEXT("entry"), TEXT("interior")};
	for (const TCHAR* Name : Names)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
			FString(bWedding ? WeddingAssetRoot : AssetRoot) + TEXT("SM_") + Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty()) { return nullptr; }
		for (const FStaticMaterial& Material : Mesh->GetStaticMaterials())
		{
			if (!Material.MaterialInterface) { return nullptr; }
		}
		Meshes.Add(Mesh);
	}
	// Admit the complete kit, then attach only the piece owned by this native
	// shell/cell. The client keeps gameplay collision; the drawn canvas stops the camera.
	const int32 Index = bWedding
		? (ModelOrShape == WeddingExteriorId ? 0 :
			(ModelOrShape == WeddingLeftId ? 1 : (ModelOrShape == WeddingRightId ? 2 : 3)))
		: (ModelOrShape == ExteriorId ? 0 : (ModelOrShape == EntryId ? 1 : 2));
	UStaticMeshComponent* Visual = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Meshes[Index], EAcPresentationLighting::RetainSource);
	if (!Visual) { return nullptr; }
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("CanvasPavilionAttached"));
	return Visual;
}
