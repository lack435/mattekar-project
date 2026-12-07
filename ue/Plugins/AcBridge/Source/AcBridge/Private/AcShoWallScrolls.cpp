#include "AcShoWallScrolls.h"

#include "AcBridgeSubsystem.h"
#include "AcRuntimeContentCacheDomain.h"
#include "Components/MeshComponent.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

uint32 AcShoWallScrolls::PaintingSurface(uint32 ModelId)
{
	switch (ModelId)
	{
	case 0x01000E9Fu:
	case 0x01000EB7u:
	case 0x02000E87u:
		return 0x08000223u;
	case 0x01000EB9u:
	case 0x01000EB8u:
	case 0x02000E88u:
		return 0x08000228u;
	default:
		return 0;
	}
}

UTexture* AcShoWallScrolls::FindPainting(uint32 ModelId, UAcRuntimeContentCacheDomain& Cache)
{
	const uint32 Surface = PaintingSurface(ModelId);
	UMaterialInterface* Native = Surface ? Cache.FindRuntimeSurfaceMaterial(Surface) : nullptr;
	UTexture* Painting = nullptr;
	if (Native)
	{
		Native->GetTextureParameterValue(TEXT("BaseColor"), Painting);
	}
	return Painting;
}

bool AcShoWallScrolls::Bind(UMeshComponent& Source, uint32 ModelId, UTexture& Painting)
{
	const uint32 Surface = PaintingSurface(ModelId);
	if (!Surface)
	{
		return false;
	}
	const FName SlotName(*FString::Printf(TEXT("native_painting_0x%08X"), Surface));
	const int32 Slot = Source.GetMaterialIndex(SlotName);
	if (Slot == INDEX_NONE)
	{
		// Classic/Restored meshes have surface_0x slots and retain their own materials.
		return false;
	}
	UMaterialInterface* Current = Source.GetMaterial(Slot);
	if (!Current)
	{
		return false;
	}
	UTexture* Existing = nullptr;
	if (Current->GetTextureParameterValue(TEXT("Painting"), Existing) && Existing == &Painting)
	{
		return true;
	}
	UMaterialInstanceDynamic* Material = Source.CreateAndSetMaterialInstanceDynamic(Slot);
	if (!Material)
	{
		return false;
	}
	Material->SetTextureParameterValue(TEXT("Painting"), &Painting);
	return true;
}

void AcShoWallScrolls::Attach(UMeshComponent& Source, uint32 ModelId)
{
	if (!PaintingSurface(ModelId))
	{
		return;
	}
	UWorld* World = Source.GetWorld();
	UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcRuntimeContentCacheDomain* Cache = Bridge ? Bridge->GetDomain<UAcRuntimeContentCacheDomain>() : nullptr;
	if (UTexture* Painting = Cache ? FindPainting(ModelId, *Cache) : nullptr)
	{
		Bind(Source, ModelId, *Painting);
	}
}
