#include "AcShoArcanum.h"

#include "AcHoltburgPresentationComponent.h"
#include "AcShoSmith.h"
#include "AcTownDecorationAssets.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

bool AcShoArcanum::IsRoom(uint32 Shape)
{
	return Shape >= 0x04C30000 && Shape <= 0x04C30008;
}

static FString ArcanumMaterial(uint32 Identity, uint32 Surface)
{
	if (Surface == 0x08000724)
	{
		return FString(AcShoArcanum::AssetRoot) + TEXT("M_glass");
	}
	if (Identity == AcShoArcanum::ExteriorId && Surface == 0x080001A5)
	{
		return FString(); // The retained basement floor is not exterior paint.
	}
	if (Identity == 0x04C30006)
	{
		switch (Surface)
		{
		case 0x080001A5: return TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_BasementWall");
		case 0x08000372: return TEXT("/Game/Mattekar/Rendition/Holtburg/Town/GeneralStore/M_StoneFloor");
		case 0x0800037F: return TEXT("/Game/Mattekar/Rendition/Holtburg/Arcanum/M_ceiling");
		default: break;
		}
	}
	return FString(AcShoSmith::AssetRoot) + TEXT("M_hidden");
}

TArray<FSoftObjectPath> AcShoArcanum::AssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (const TCHAR* Name : {TEXT("exterior"), TEXT("roof_shop"), TEXT("roof_tower"), TEXT("roof_lantern"), TEXT("roof_bay")})
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + TEXT("SM_") + Name));
	}
	Paths.Add(AcTownDecorationAssets::ObjectPath(ArcanumMaterial(ExteriorId, 0)));
	Paths.Add(AcTownDecorationAssets::ObjectPath(ArcanumMaterial(ExteriorId, 0x08000724)));
	return Paths;
}

TArray<FSoftObjectPath> AcShoArcanum::InteriorAssetPaths()
{
	TArray<FSoftObjectPath> Paths;
	for (uint32 Shape = 0x04C30000; Shape <= 0x04C30008; ++Shape)
	{
		Paths.Add(AcTownDecorationAssets::ObjectPath(FString(AssetRoot) + FString::Printf(TEXT("SM_room_%08X"), Shape)));
	}
	for (uint32 Surface : {0u, 0x08000724u, 0x080001A5u, 0x08000372u, 0x0800037Fu})
	{
		Paths.AddUnique(AcTownDecorationAssets::ObjectPath(ArcanumMaterial(0x04C30006, Surface)));
	}
	return Paths;
}

static void AttachArcanum(UStaticMeshComponent& Source, uint32 Identity, const TArray<FString>& Names,
	const TMap<int32, uint32>& Surfaces, const FTransform& Frame, FName BoundTag)
{
	if (!Source.GetOwner() || !Source.GetStaticMesh() || Source.ComponentHasTag(BoundTag))
	{
		return;
	}
	TArray<UStaticMesh*> Meshes;
	for (const FString& Name : Names)
	{
		UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(FString(AcShoArcanum::AssetRoot) + Name);
		if (!Mesh || Mesh->GetStaticMaterials().IsEmpty() ||
			Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
		{
			return;
		}
		Meshes.Add(Mesh);
	}
	TArray<TPair<int32, UMaterialInterface*>> Materials;
	for (const TPair<int32, uint32>& Entry : Surfaces)
	{
		const FString Path = ArcanumMaterial(Identity, Entry.Value);
		if (Path.IsEmpty())
		{
			continue;
		}
		UMaterialInterface* Material = AcTownDecorationAssets::Resolve<UMaterialInterface>(Path);
		if (!Material)
		{
			return;
		}
		Materials.Emplace(Entry.Key, Material);
	}
	// Native room depth nudges differ with each room's bounds. Only the shell takes
	// that nudge; authored boards and connectors share the original building frame.
	const FTransform RelativeFrame = Frame.GetRelativeTransform(Source.GetComponentTransform());
	for (UStaticMesh* Mesh : Meshes)
	{
		if (UStaticMeshComponent* Detail = UAcHoltburgPresentationComponent::AddMesh(Source, Source, Mesh, EAcPresentationLighting::RetainSource, NAME_None, RelativeFrame))
		{
			Detail->ComponentTags.Add(TEXT("ShoArcanumAuthored"));
		}
		else
		{
			return;
		}
	}
	for (const TPair<int32, UMaterialInterface*>& Entry : Materials)
	{
		UAcHoltburgPresentationComponent::AddSurface(Source, Entry.Key, Entry.Value);
	}
	Source.ComponentTags.Add(BoundTag);
}

void AcShoArcanum::AttachExterior(UStaticMeshComponent& Source, uint32 Identity)
{
	if (Identity != ExteriorId)
	{
		return;
	}
	TMap<int32, uint32> Surfaces;
	for (int32 Slot = 0; Slot < Source.GetNumMaterials(); ++Slot)
	{
		const FString Name = Source.GetMaterialSlotNames()[Slot].ToString();
		Surfaces.Add(Slot, Name.StartsWith(TEXT("surface_0x")) ? static_cast<uint32>(FCString::Strtoui64(*Name.Right(8), nullptr, 16)) : 0);
	}
	AttachArcanum(Source, Identity, {TEXT("SM_exterior"), TEXT("SM_roof_shop"), TEXT("SM_roof_tower"),
		TEXT("SM_roof_lantern"), TEXT("SM_roof_bay")}, Surfaces, Source.GetComponentTransform(), TEXT("ShoArcanumBound"));
}

void AcShoArcanum::AttachRoom(UStaticMeshComponent& Source, uint32 Shape, const TMap<FName, int32>& Slots,
	const TArray<uint32>& Surfaces, const FTransform& UnshrunkFrame)
{
	if (!IsRoom(Shape))
	{
		return;
	}
	TMap<int32, uint32> Resolved;
	for (const TPair<FName, int32>& Slot : Slots)
	{
		const int32 Index = Source.GetMaterialIndex(Slot.Key);
		if (Index != INDEX_NONE && Surfaces.IsValidIndex(Slot.Value))
		{
			Resolved.Add(Index, Surfaces[Slot.Value]);
		}
	}
	AttachArcanum(Source, Shape, {FString::Printf(TEXT("SM_room_%08X"), Shape)}, Resolved,
		UnshrunkFrame, TEXT("ShoArcanumInteriorBound"));
}

void AcShoArcanum::ReposeRoom(UStaticMeshComponent& Source, const FTransform& UnshrunkFrame)
{
	if (!Source.ComponentHasTag(TEXT("ShoArcanumInteriorBound")))
	{
		return;
	}
	const FTransform RelativeFrame = UnshrunkFrame.GetRelativeTransform(Source.GetComponentTransform());
	for (USceneComponent* Child : Source.GetAttachChildren())
	{
		if (Child && Child->ComponentHasTag(TEXT("ShoArcanumAuthored")))
		{
			Child->SetRelativeTransform(RelativeFrame);
		}
	}
}
