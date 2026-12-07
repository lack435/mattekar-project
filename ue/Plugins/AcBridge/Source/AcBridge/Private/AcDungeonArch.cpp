#include "AcDungeonArch.h"

#include "AcFurnishedChamber.h"
#include "AcHoltburgPresentationComponent.h"
#include "AcTownDecorationAssets.h"
#include "AcWorldStreamerTypes.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcMeshCollision.h"

static FString DungeonArchAsset(const TCHAR* Name)
{
	return FString(AcFurnishedChamber::AssetRoot) + TEXT("Arches/") + Name;
}

bool AcDungeonArch::IsStyled(const FAcEnvCell& Cell)
{
	const FAcEnvCellArch& Arch = Cell.Arch;
	if ((Arch.Profile != 1 && Arch.Profile != 2) || Arch.StyleSlots.IsEmpty() ||
		!Cell.Surfaces.IsValidIndex(Arch.FloorSlot) || Cell.Surfaces[Arch.FloorSlot] != 0x08000373u)
	{
		return false;
	}
	// The mineral/slate finish family, resolved through THIS cell's actual surface list.
	return !Arch.StyleSlots.ContainsByPredicate([&Cell](uint16 Slot)
	{
		return !Cell.Surfaces.IsValidIndex(Slot) || Cell.Surfaces[Slot] != 0x08000374u;
	});
}

TArray<FSoftObjectPath> AcDungeonArch::AssetPaths()
{
	TArray<FSoftObjectPath> Result;
	for (const TCHAR* Name : {TEXT("SM_ArchWide"), TEXT("SM_ArchNarrow"), TEXT("M_ArchHidden")})
	{
		Result.Add(AcTownDecorationAssets::ObjectPath(DungeonArchAsset(Name)));
	}
	return Result;
}

bool AcDungeonArch::Attach(UStaticMeshComponent& Shell, const FAcEnvCell& Cell,
	const TMap<FName, int32>& Slots)
{
	if (!IsStyled(Cell) || Shell.ComponentHasTag(TEXT("MattekarDungeonArchBound")))
	{
		return false;
	}
	const FAcEnvCellArch& Arch = Cell.Arch;
	UStaticMesh* Mesh = AcTownDecorationAssets::Resolve<UStaticMesh>(DungeonArchAsset(
		Arch.Profile == 1 ? TEXT("SM_ArchWide") : TEXT("SM_ArchNarrow")));
	UMaterialInterface* Hidden = AcTownDecorationAssets::Resolve<UMaterialInterface>(DungeonArchAsset(TEXT("M_ArchHidden")));
	if (!Mesh || !Hidden || Mesh->GetStaticMaterials().Num() != 3 ||
		Mesh->GetStaticMaterials().ContainsByPredicate([](const FStaticMaterial& Slot) { return !Slot.MaterialInterface; }))
	{
		return false;
	}
	TArray<int32> MaskMaterials;
	for (const uint16 MaskSlot : Arch.MaskSlots)
	{
		bool bFound = false;
		for (const TPair<FName, int32>& Slot : Slots)
		{
			if (Slot.Value == MaskSlot)
			{
				const int32 Index = Shell.GetMaterialIndex(Slot.Key);
				if (Index == INDEX_NONE || !Shell.GetMaterial(Index))
				{
					return false;
				}
				MaskMaterials.AddUnique(Index);
				bFound = true;
			}
		}
		if (!bFound || MaskSlot == Arch.FloorSlot)
		{
			return false;
		}
	}
	if (MaskMaterials.IsEmpty())
	{
		return false;
	}
	const FVector Position(Arch.Center.X * 100.0, -Arch.Center.Y * 100.0, Arch.Center.Z * 100.0);
	const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(-Arch.Normal.Y, Arch.Normal.X));
	const FTransform Transform(FRotator(0.0, Yaw, 0.0), Position);
	UStaticMeshComponent* Addition = UAcHoltburgPresentationComponent::AddMesh(Shell, Shell, Mesh, EAcPresentationLighting::RetainSource, NAME_None, Transform);
	if (!Addition)
	{
		return false;
	}
	// The native shell continues to own camera obstruction and gameplay collision.
	AcUtil::OptOutOfCameraCollision(*Addition);
	Addition->ComponentTags.Add(TEXT("MattekarDungeonArch"));
	for (const int32 Index : MaskMaterials)
	{
		UAcHoltburgPresentationComponent::AddSurface(Shell, Index, Hidden);
	}
	Shell.ComponentTags.Add(TEXT("MattekarDungeonArchBound"));
	return true;
}
