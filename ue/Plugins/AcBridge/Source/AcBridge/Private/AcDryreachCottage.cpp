#include "AcDryreachCottage.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

bool AcDryreachCottage::IsSupported(uint32 ModelOrShape)
{
	return ModelOrShape == ExteriorId || (ModelOrShape >= FirstRoomId && ModelOrShape <= LastRoomId);
}

TArray<FSoftObjectPath> AcDryreachCottage::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	Result.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, ExteriorId)));
	for (uint32 Shape = FirstRoomId; Shape <= LastRoomId; ++Shape)
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, Shape)));
	}
	return Result;
}

FSoftObjectPath AcDryreachCottage::CoalBedPath()
{
	return AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_oven_coal_bed"));
}

void AcDryreachCottage::Attach(UStaticMeshComponent& Source, uint32 ModelOrShape)
{
	if (!IsSupported(ModelOrShape) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("DryreachCottageAttached")))
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		UStaticMesh* Mesh = Cast<UStaticMesh>(Path.ResolveObject());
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
	// Admit the complete cottage before changing any source presentation. Each
	// room retains its own streaming owner and the native gameplay collision.
	const int32 Index = ModelOrShape == ExteriorId ? 0 : 1 + static_cast<int32>(ModelOrShape - FirstRoomId);
	// A room piece dresses its EnvCell, which stays in Lumen while hidden as the room's GI proxy. Its own
	// distance field only duplicated the room, and a thin face its cards missed was what Lumen hit
	// first: the uncovered strip inside the door (#4111). The exterior keeps its own representation.
	const EAcPresentationLighting Lighting =
		ModelOrShape == ExteriorId ? EAcPresentationLighting::RetainSource : EAcPresentationLighting::SourceProxy;
	if (UAcHoltburgPresentationComponent::AddMesh(Source, Source, Meshes[Index], Lighting))
	{
		UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
		Source.ComponentTags.Add(TEXT("DryreachCottageAttached"));
	}
}
