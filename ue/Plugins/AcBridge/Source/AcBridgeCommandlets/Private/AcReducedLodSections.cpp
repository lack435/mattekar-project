#include "AcReducedLodSections.h"

#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "StaticMeshResources.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"

/** A capture bake's slot (distant_bake.py): the Gharu'ndim bazaar and terrace, and the Sho buildings (#5005). */
static bool IsFarProxySlot(const FString& Name)
{
	return Name.StartsWith(TEXT("GH_Distant_")) || Name.StartsWith(TEXT("SHO_Distant_"));
}

static bool IsFarProxy(const TArray<int32>& Slots, TConstArrayView<FName> SlotNames)
{
	if (Slots.IsEmpty())
	{
		return false;
	}
	for (const int32 Slot : Slots)
	{
		if (!SlotNames.IsValidIndex(Slot) || !IsFarProxySlot(SlotNames[Slot].ToString()))
		{
			return false;
		}
	}
	return true;
}

/** The slots a LOD draws, in section order, with neighbouring repeats collapsed: an authored LOD may
 * split one material into several sections (the fine sapling), which draws the same. Repeats further
 * apart stay, so a stale map that reorders [A, B, A] into [A, A, B] is still refused. */
static TArray<int32> Collapse(const TArray<int32>& Slots)
{
	TArray<int32> Result;
	for (const int32 Slot : Slots)
	{
		if (Result.IsEmpty() || Result.Last() != Slot)
		{
			Result.Add(Slot);
		}
	}
	return Result;
}

static FString Describe(const TArray<int32>& Slots)
{
	return FString::JoinBy(Slots, TEXT(", "), [](const int32 Slot) { return FString::FromInt(Slot); });
}

/** Each authored LOD draws its own surface atlas: one slot per LOD, never shared with another LOD. */
static FString CheckPerLodAtlases(const FString& MeshName, TConstArrayView<TArray<int32>> LodSlots)
{
	TArray<int32> Atlases;
	for (int32 Lod = 0; Lod < LodSlots.Num(); ++Lod)
	{
		const TArray<int32> Slots = Collapse(LodSlots[Lod]);
		if (Slots.Num() != 1 || Atlases.Contains(Slots[0]))
		{
			return FString::Printf(TEXT("%s is marked %s=%s, but LOD%d draws material slots [%s]; each LOD must "
				"draw one surface atlas of its own (ue/Tools/import_cloud_scenery.py)."),
				*MeshName, *AcReducedLodSections::SurfacesKey.ToString(), AcReducedLodSections::PerLodAtlas, Lod,
				*Describe(LodSlots[Lod]));
		}
		Atlases.Add(Slots[0]);
	}
	return FString();
}

FString AcReducedLodSections::Check(const FString& MeshName, TConstArrayView<TArray<int32>> LodSlots,
	TConstArrayView<FName> SlotNames, const bool bPerLodAtlases)
{
	if (LodSlots.IsEmpty())
	{
		return FString::Printf(TEXT("%s has no LODs."), *MeshName);
	}
	if (bPerLodAtlases)
	{
		return CheckPerLodAtlases(MeshName, LodSlots);
	}
	const TArray<int32> Base = Collapse(LodSlots[0]);
	for (int32 Lod = 1; Lod < LodSlots.Num(); ++Lod)
	{
		if (Collapse(LodSlots[Lod]) == Base || (Lod == LodSlots.Num() - 1 && IsFarProxy(LodSlots[Lod], SlotNames)))
		{
			continue;
		}
		return FString::Printf(TEXT("%s LOD%d draws material slots [%s] where LOD0 draws [%s]; a reduced LOD "
			"must keep LOD0's sections (build it with ue/Tools/section_preserving_lods.py)."),
			*MeshName, Lod, *Describe(LodSlots[Lod]), *Describe(LodSlots[0]));
	}
	return FString();
}

FString AcReducedLodSections::Check(const UStaticMesh& Mesh)
{
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (!Render)
	{
		return FString::Printf(TEXT("%s has no render data."), *Mesh.GetPathName());
	}
	// Authored LOD imports (F38) add duplicate slots bound to the same material; those draw alike, so
	// compare each slot as the first slot sharing its material.
	const TArray<FStaticMaterial>& Materials = Mesh.GetStaticMaterials();
	TArray<int32> Canonical;
	TArray<FName> SlotNames;
	for (int32 Slot = 0; Slot < Materials.Num(); ++Slot)
	{
		const UMaterialInterface* Material = Materials[Slot].MaterialInterface;
		const int32 First = Material ? Materials.IndexOfByPredicate([Material](const FStaticMaterial& Other)
			{ return Other.MaterialInterface == Material; }) : Slot;
		Canonical.Add(First);
		SlotNames.Add(Materials[Slot].MaterialSlotName);
	}
	// Render sections carry the resolved section map, so this is what actually draws.
	TArray<TArray<int32>> LodSlots;
	for (const FStaticMeshLODResources& Level : Render->LODResources)
	{
		TArray<int32>& Slots = LodSlots.AddDefaulted_GetRef();
		for (const FStaticMeshSection& Section : Level.Sections)
		{
			Slots.Add(Canonical.IsValidIndex(Section.MaterialIndex) ? Canonical[Section.MaterialIndex] : Section.MaterialIndex);
		}
	}
	UPackage* Package = Mesh.GetPackage();
	const bool bPerLodAtlases = Package && Package->GetMetaData().GetValue(&Mesh, SurfacesKey) == PerLodAtlas;
	return Check(Mesh.GetPathName(), LodSlots, SlotNames, bPerLodAtlases);
}
