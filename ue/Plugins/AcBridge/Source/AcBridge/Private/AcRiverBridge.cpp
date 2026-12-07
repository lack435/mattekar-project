#include "AcRiverBridge.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"

static constexpr uint32 BridgeIdentities[] = {0x01000D72, 0x01000D6F, 0x01000D70, 0x01000D71};

bool AcRiverBridge::IsSupported(uint32 ModelId)
{
	for (uint32 Identity : BridgeIdentities)
	{
		if (Identity == ModelId) { return true; }
	}
	return false;
}

TArray<FSoftObjectPath> AcRiverBridge::AssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Identity : BridgeIdentities)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString::Printf(TEXT("%sSM_%08X"), AssetRoot, Identity)));
	}
	return Paths;
}

void AcRiverBridge::Attach(UStaticMeshComponent& Source, uint32 ModelId)
{
	if (!IsSupported(ModelId) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("RiverBridgeAttached"))) { return; }
	// Keep the connected span native if any part of its optional bundle is absent.
	for (const FSoftObjectPath& Path : AssetPaths())
	{
		const UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(Path.ToString());
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty()) { return; }
		for (const FStaticMaterial& Finish : Mesh->GetStaticMaterials())
		{
			if (!Finish.MaterialInterface) { return; }
		}
	}
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(
		FString::Printf(TEXT("%sSM_%08X"), AssetRoot, ModelId));
	UStaticMeshComponent* Shell = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource);
	if (!Shell) { return; }
	UAcHoltburgPresentationComponent::ReplaceSource(Source, nullptr, EAcPresentationLighting::RetainSource);
	Source.ComponentTags.Add(TEXT("RiverBridgeAttached"));
}
