#include "AcTraderShack.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

bool AcTraderShack::IsSupported(uint32 ModelOrShape)
{
	return ModelOrShape == ExteriorId || ModelOrShape == RoomId;
}

void AcTraderShack::Attach(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	if (!IsSupported(ModelOrShape) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("TraderShackAttached")))
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const TCHAR* Name : {TEXT("oak"), TEXT("deck"), TEXT("roof"), TEXT("interior")})
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AssetRoot) + TEXT("SM_") + Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty())
		{
			return;
		}
		for (const FStaticMaterial& Material : Mesh->GetStaticMaterials())
		{
			if (!Material.MaterialInterface)
			{
				return;
			}
		}
		Meshes.Add(Mesh);
	}
	// Exterior and room keep separate streaming owners, sharing one complete
	// admitted kit. No source rendering changes if any part or finish is missing.
	const bool bExterior = ModelOrShape == ExteriorId;
	for (int32 Index = bExterior ? 0 : 3; Index < (bExterior ? 3 : 4); ++Index)
	{
		UAcHoltburgPresentationComponent::AddMesh(Source, Source, Meshes[Index], EAcPresentationLighting::RetainSource);
	}
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("TraderShackAttached"));
}
