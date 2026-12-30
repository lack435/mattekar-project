#include "AcQuietVolcanicGround.h"

#include "AcDryGround.h"
#include "AcGroundCards.h"
#include "AcRegionalScenery.h"
#include "Components/MeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/SoftObjectPath.h"

static TAutoConsoleVariable<bool> CVarSplitQuietGround(TEXT("ac.Terrain.SplitQuietGround"), true,
	TEXT("Draw the cells of a volcanic block that show no volcanic surface with a cheaper material (applies as blocks stream in)."));

// Snow, obsidian, transition rock, lava and ash: the types terrain_splat_volcanic.py gives a surface.
static bool IsVolcanic(uint8 Type)
{
	constexpr uint32 VolcanicTypes = 1u << 2 | 1u << 6 | 1u << 14 | 1u << 25 | 1u << 26;
	return Type < 32 && ((VolcanicTypes >> Type) & 1u) != 0;
}

bool AcQuietVolcanicGround::HasVolcanicType(TConstArrayView<uint8> Types)
{
	return Types.ContainsByPredicate(&IsVolcanic);
}

bool AcQuietVolcanicGround::IsSplitEnabled()
{
	return CVarSplitQuietGround.GetValueOnGameThread();
}

uint64 AcQuietVolcanicGround::FindCells(
	const TArray<uint8>& ControlIdx, int32 ControlRes, int32 ControlPadding, int32 BytesPerTexel)
{
	const int32 PaddedRes = ControlRes + 2 * ControlPadding;
	if (ControlRes < 8 || ControlRes % 8 != 0 || ControlPadding < 1 || BytesPerTexel < 2 ||
		ControlIdx.Num() < PaddedRes * PaddedRes * BytesPerTexel)
	{
		return 0;
	}
	const int32 CellTexels = ControlRes / 8;
	uint64 Quiet = AllCells;
	for (int32 Y = -1; Y <= ControlRes; ++Y)
	{
		for (int32 X = -1; X <= ControlRes; ++X)
		{
			const int32 Offset = ((Y + ControlPadding) * PaddedRes + X + ControlPadding) * BytesPerTexel;
			if (!IsVolcanic(ControlIdx[Offset]) && !IsVolcanic(ControlIdx[Offset + 1]))
			{
				continue;
			}
			for (int32 CellX = FMath::Max(X - 1, 0) / CellTexels; CellX <= FMath::Min(X + 1, ControlRes - 1) / CellTexels; ++CellX)
			{
				for (int32 CellY = FMath::Max(Y - 1, 0) / CellTexels; CellY <= FMath::Min(Y + 1, ControlRes - 1) / CellTexels; ++CellY)
				{
					Quiet &= ~(1ull << (CellX * 8 + CellY));
				}
			}
		}
	}
	return Quiet;
}

FSoftObjectPath AcQuietVolcanicGround::FindVariantPath(const FSoftObjectPath& Full)
{
	FString Folder = Full.GetLongPackageName();
	FString Name;
	if (!Folder.Split(TEXT("/"), &Folder, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
	{
		return FSoftObjectPath();
	}
	FString Tier;
	if (Name.Split(TEXT("MI_AcSurfaceTerrain_"), nullptr, &Tier) && !Tier.Contains(TEXT("_")))
	{
		Name = TEXT("MI_AcSurfaceTerrain_Quiet_") + Tier;
	}
	else if (Name.ReplaceInline(TEXT("_Volcanic_"), TEXT("_Quiet_"), ESearchCase::CaseSensitive) == 0)
	{
		return FSoftObjectPath();
	}
	return FSoftObjectPath(FString::Printf(TEXT("%s/%s.%s"), *Folder, *Name, *Name));
}

void AcQuietVolcanicGround::SetMaterial(UMeshComponent& Surface, UMaterialInstanceDynamic& Full)
{
	const bool bHasQuiet = Surface.GetNumMaterials() > QuietSlot && FAcDryGround::DrawsSlot(Surface, QuietSlot);
	const bool bHasDrawnSlot = Surface.GetNumMaterials() > FAcDryGround::DrawnSlot;
	UMaterialInstanceDynamic* Quiet = &Full;
	const FSoftObjectPath Path = bHasQuiet && Full.Parent ? FindVariantPath(FSoftObjectPath(Full.Parent)) : FSoftObjectPath();
	if (UMaterialInterface* Variant = Path.IsValid()
		? LoadObject<UMaterialInterface>(nullptr, *Path.ToString(), nullptr, LOAD_NoWarn | LOAD_Quiet) : nullptr)
	{
		Quiet = UMaterialInstanceDynamic::Create(Variant, Full.GetOuter());
		Quiet->CopyMaterialUniformParameters(&Full);
	}
	// Null to leave what it draws with as it is.
	UMaterialInstanceDynamic* Drawn = &Full;
	const UWorld* World = Surface.GetWorld();
	if (UAcRegionalScenerySubsystem* Scenery = World ? World->GetSubsystem<UAcRegionalScenerySubsystem>() : nullptr)
	{
		UMaterialInterface* const DrawnParent = bHasDrawnSlot ? Scenery->GetDryGround().Choose(Surface, Full) : Full.Parent.Get();
		if (DrawnParent && DrawnParent != Full.Parent)
		{
			Drawn = UMaterialInstanceDynamic::Create(DrawnParent, Full.GetOuter());
			Drawn->CopyMaterialUniformParameters(&Full);
		}
		else if (!DrawnParent)
		{
			Drawn = nullptr;
		}
		Scenery->GetGroundCards().PrepareChange(Surface, {Drawn ? Drawn->Parent.Get() : Full.Parent.Get(), Quiet->Parent.Get()});
	}
	Surface.SetMaterial(FullSlot, &Full);
	if (bHasQuiet)
	{
		Surface.SetMaterial(QuietSlot, Quiet);
	}
	if (bHasDrawnSlot && Drawn)
	{
		Surface.SetMaterial(FAcDryGround::DrawnSlot, Drawn);
	}
}

void AcQuietVolcanicGround::Write(UMeshComponent& Surface, TFunctionRef<void(UMaterialInstanceDynamic&)> Writer)
{
	// A procedural mesh counts its sections, so it reports no slots while its ground is still being built.
	const int32 SlotCount = FMath::Max(Surface.GetNumMaterials(), FullSlot + 1);
	for (int32 Slot = 0; Slot < SlotCount; ++Slot)
	{
		if (UMaterialInstanceDynamic* Material = Cast<UMaterialInstanceDynamic>(Surface.GetMaterial(Slot)))
		{
			Writer(*Material);
		}
	}
}

bool FAcQuietGroundLoads::IsLoaded(const UMaterialInterface& Full, UMaterialInterface*& OutQuiet)
{
	OutQuiet = nullptr;
	const FSoftObjectPath Path = AcQuietVolcanicGround::FindVariantPath(FSoftObjectPath(&Full));
	if (!Path.IsValid())
	{
		return true;
	}
	TSharedPtr<FStreamableHandle>& Load = Loads.FindOrAdd(Path);
	if (!Load)
	{
		Load = UAssetManager::GetStreamableManager().RequestAsyncLoad(Path);
	}
	if (Load && Load->IsLoadingInProgress())
	{
		return false;
	}
	OutQuiet = Cast<UMaterialInterface>(Path.ResolveObject());
	return true;
}
