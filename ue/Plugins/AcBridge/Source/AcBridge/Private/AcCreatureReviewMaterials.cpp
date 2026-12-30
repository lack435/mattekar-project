#include "AcCreatureReviewMaterials.h"
#include "Components/MeshComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "AcCreatureRegionMask.h"
#include "Engine/Texture2D.h"
#include "ImageCore.h"
#include "ImageUtils.h"

bool FAcCreatureReviewMaterials::IsAvailable()
{
	if (!Master)
	{
		Master = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Engine/EngineDebugMaterials/LevelColorationUnlitMaterial.LevelColorationUnlitMaterial"));
	}
	return Master != nullptr;
}

void FAcCreatureReviewMaterials::BeginFrame()
{
	for (FSlot& Slot : Slots) { Slot.bSeen = false; }
}

void FAcCreatureReviewMaterials::Color(UMeshComponent& Mesh, int32 Index, const FLinearColor& Tint)
{
	if (!IsAvailable()) { return; }
	if (UMaterialInstanceDynamic* Material = Override(Mesh, Index, *Master))
	{
		Material->SetVectorParameterValue(TEXT("Color"), Tint);
	}
}

UMaterialInstanceDynamic* FAcCreatureReviewMaterials::Override(UMeshComponent& Mesh, int32 Index, UMaterialInterface& Material)
{
	if (Index < 0 || Index >= Mesh.GetNumMaterials()) { return nullptr; }
	FSlot* Slot = Slots.FindByPredicate([&](const FSlot& S) { return S.Mesh == &Mesh && S.Index == Index; });
	if (!Slot)
	{
		Slot = &Slots.AddDefaulted_GetRef();
		Slot->Mesh = &Mesh;
		Slot->Index = Index;
	}
	if (!Slot->Debug || Slot->Debug->Parent != &Material)
	{
		RestoreSlot(*Slot);
		Slot->Debug = UMaterialInstanceDynamic::Create(&Material, GetTransientPackage());
	}
	Slot->bSeen = true;
	if (Mesh.GetMaterial(Index) != Slot->Debug)
	{
		// Runtime re-equip/material updates win. Keep their newest override (including
		// null, meaning use the current mesh asset's material) for restoration.
		Slot->Original = Mesh.OverrideMaterials.IsValidIndex(Index) ? Mesh.OverrideMaterials[Index] : nullptr;
		Mesh.SetMaterial(Index, Slot->Debug);
	}
	return Slot->Debug;
}

bool FAcCreatureReviewMaterials::LoadRegions(const FString& Directory, FString& OutError)
{
	FImage Image;
	if (!AcLoadCreatureRegionMask(Directory, Image, OutError)) { return false; }
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Game/Mattekar/RuntimeContent/M_CreatureReviewRegions.M_CreatureReviewRegions"));
	if (!Material) { OutError = TEXT("Region review shader unavailable in this build."); return false; }
	UTexture2D* Texture = FImageUtils::CreateTexture2DFromImage(Image);
	if (!Texture) { OutError = TEXT("Cannot create region review texture."); return false; }
	RegionTexture = Texture;
	RegionMaster = Material;
	return true;
}

void FAcCreatureReviewMaterials::Regions(UMeshComponent& Mesh, int32 Index, float Gain)
{
	if (!RegionMaster || !RegionTexture) { return; }
	if (UMaterialInstanceDynamic* Material = Override(Mesh, Index, *RegionMaster))
	{
		Material->SetTextureParameterValue(TEXT("RegionMask"), RegionTexture);
		Material->SetScalarParameterValue(TEXT("Gain"), Gain);
	}
}

void FAcCreatureReviewMaterials::RestoreSlot(FSlot& Slot)
{
	if (UMeshComponent* Mesh = Slot.Mesh.Get(); Mesh && Slot.Debug && Mesh->GetMaterial(Slot.Index) == Slot.Debug)
	{
		Mesh->SetMaterial(Slot.Index, Slot.Original);
	}
}

void FAcCreatureReviewMaterials::EndFrame()
{
	for (int32 Index = Slots.Num() - 1; Index >= 0; --Index)
	{
		if (!Slots[Index].bSeen) { RestoreSlot(Slots[Index]); Slots.RemoveAt(Index); }
	}
}

void FAcCreatureReviewMaterials::Restore()
{
	for (FSlot& Slot : Slots) { RestoreSlot(Slot); }
	Slots.Reset();
	Master = nullptr;
	RegionMaster = nullptr;
	RegionTexture = nullptr;
}

void FAcCreatureReviewMaterials::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Master);
	Collector.AddReferencedObject(RegionMaster);
	Collector.AddReferencedObject(RegionTexture);
	for (FSlot& Slot : Slots)
	{
		Collector.AddReferencedObject(Slot.Original);
		Collector.AddReferencedObject(Slot.Debug);
	}
}
