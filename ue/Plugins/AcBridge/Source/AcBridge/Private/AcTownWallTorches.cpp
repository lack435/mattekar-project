#include "AcTownWallTorches.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcPrefabLightSlots.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

// Native prefab-local centimetres: every rotated stamp shares this mounting face.
static bool AcWallTorchMount(uint32 Shape, FTransform& OutMount)
{
	FVector Mount = FVector::ZeroVector;
	double Yaw = 0;
	switch (Shape)
	{
	case 0x04C60005: Mount = FVector(-210, -397.5, -240); break;
	case 0x04C70005: Mount = FVector(380, 285.1, -190); Yaw = 180; break;
	case 0x033D0009: Mount = FVector(-136, .1, -190); Yaw = 180; break;
	case 0x034E0003: Mount = FVector(499.9, -162.5, 185); Yaw = -90; break;
	case 0x034F0004: Mount = FVector(201.5, 1050.1, 180); Yaw = 180; break;
	default: return false;
	}
	OutMount = FTransform(FRotator(0, Yaw, 0), Mount);
	return true;
}

bool AcTownWallTorches::Supports(uint32 Shape)
{
	FTransform Mount;
	return AcWallTorchMount(Shape, Mount);
}

void AcTownWallTorches::Attach(UStaticMeshComponent& Source, uint32 Shape)
{
	FTransform Mount;
	if (!AcWallTorchMount(Shape, Mount) || !Source.GetOwner() || !Source.GetStaticMesh() ||
		Source.ComponentHasTag(TEXT("TownWallTorchAttached"))) { return; }
	// A room the prefab light slots own (#2927) gets its torch from them, per copy.
	if (FAcPrefabLightTable::Shipped().FindRoom(Shape)) { return; }
	for (const TCHAR* Role : {TEXT("wood"), TEXT("iron"), TEXT("twine"), TEXT("flame")})
	{
		if (!AcTownDecorationAssets::Resolve<UStaticMesh>(FString(TEXT("/Game/Mattekar/Rendition/Holtburg/Tavern/WallDecor/SM_torch_")) + Role))
		{ return; }
	}
	UAcHoltburgPresentationComponent::AddWallTorch(Source, Mount);
	Source.ComponentTags.Add(TEXT("TownWallTorchAttached"));
}

void AcTownWallTorches::Refresh(UStaticMeshComponent& Source, uint32 Shape)
{
	FTransform Mount;
	if (!Source.ComponentHasTag(TEXT("TownWallTorchAttached")))
	{
		Attach(Source, Shape);
		return;
	}
	if (!FAcPrefabLightTable::Shipped().FindRoom(Shape) || !AcWallTorchMount(Shape, Mount)) { return; }
	UAcHoltburgPresentationComponent::RemoveWallTorch(Source, Mount);
	Source.ComponentTags.Remove(TEXT("TownWallTorchAttached"));
}
