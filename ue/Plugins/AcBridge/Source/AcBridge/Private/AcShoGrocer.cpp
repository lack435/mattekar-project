#include "AcShoGrocer.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcAuthoredPropComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/MeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoGrocer::IsRoom(uint32 Shape)
{
	return Shape >= 0x03840000 && Shape <= 0x03840008;
}

bool AcShoGrocer::IsShingledRoom(uint32 Shape)
{
	return Shape >= 0x04D30000 && Shape <= 0x04D30008;
}

bool AcShoGrocer::IsExterior(uint32 Identity)
{
	return Identity == ExteriorId || Identity == ShingledExteriorId;
}

static FString GrocerExteriorName(bool bShingled)
{
	return bShingled ? TEXT("Shingled/SM_exterior") : TEXT("SM_exterior");
}

static FString GrocerRoomName(uint32 Shape)
{
	// The stair fascia is identical in both versions.
	if (Shape == 0x04D30002)
	{
		return TEXT("SM_room_03840002");
	}
	const FString Name = FString::Printf(TEXT("SM_room_%08X"), Shape);
	return AcShoGrocer::IsShingledRoom(Shape) ? TEXT("Shingled/") + Name : Name;
}

TArray<FSoftObjectPath> AcShoGrocer::AssetPaths(bool bShingled)
{
	return {AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + GrocerExteriorName(bShingled)),
		AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_roof_lower")),
		AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_roof_upper")),
		AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden"))};
}

TArray<FSoftObjectPath> AcShoGrocer::InteriorAssetPaths(bool bShingled)
{
	TArray<FSoftObjectPath> Paths;
	const uint32 FirstShape = bShingled ? 0x04D30000 : 0x03840000;
	for (uint32 Shape = FirstShape; Shape <= FirstShape + 8; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + GrocerRoomName(Shape)));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_stair_0200030C")));
	Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AcShoSmith::AssetRoot) + TEXT("M_hidden")));
	return Paths;
}

static void AttachGrocerShapes(UMeshComponent& Source, const TArray<FString>& Names, FName BoundTag)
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
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoGrocer::AssetRoot) + Name);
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
			Detail->ComponentTags.Add(TEXT("ShoGrocerAuthored"));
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

void AcShoGrocer::AttachExterior(UMeshComponent& Source, uint32 Identity)
{
	if (IsExterior(Identity) && !Source.ComponentHasTag(TEXT("ShoGrocerBound")))
	{
		AttachGrocerShapes(Source, {GrocerExteriorName(Identity == ShingledExteriorId), TEXT("SM_roof_lower"), TEXT("SM_roof_upper")}, TEXT("ShoGrocerBound"));
		if (Source.ComponentHasTag(TEXT("ShoGrocerBound")))
		{
			if (UWorld* World = Source.GetWorld())
			{
				UAcAuthoredPropComponent::RefreshShoLanternMounts(*World);
			}
		}
	}
}

void AcShoGrocer::AttachRoom(UStaticMeshComponent& Source, uint32 Shape)
{
	if ((IsRoom(Shape) || IsShingledRoom(Shape)) && Source.GetStaticMesh())
	{
		AttachGrocerShapes(Source, {GrocerRoomName(Shape)}, TEXT("ShoGrocerInteriorBound"));
	}
}
