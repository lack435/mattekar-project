#include "AcCraftingStaging.h"

#include "ac_bridge_protocol.h" // AC_INVENTORY_META_MATERIAL_WORKMANSHIP, AC_INVENTORY_META_STRUCTURE

/** ITEM_TYPE's salvage bag (TYPE_TINKERING_MATERIAL). */
static constexpr int64 GAcCraftingSalvageBagType = 0x40000000ll;

namespace AcCraftingStaging
{
	ELeafExclusion GetLeafExclusion(
		const FAcUiInventoryItem& Item, int64 ToolIid)
	{
		if (Item.Iid <= 0 || Item.Iid > MAX_uint32)
			return ELeafExclusion::InvalidIdentity;
		if (Item.Iid == ToolIid) return ELeafExclusion::ActiveTool;
		if (Item.bWielded) return ELeafExclusion::Equipped;
		if (Item.bContainerSlot) return ELeafExclusion::Container;
		if (Item.bProtected) return ELeafExclusion::Protected;
		if (Item.bFavorite) return ELeafExclusion::Favorite;
		// Retail's gmSalvageUI::IsItemSuitable, where the bridge read the fields: a known material, and not a
		// full bag. (Its last check, a bit of the item's description bitfield, is not published: the server
		// refuses that one.)
		if ((Item.MetadataFlags & AC_INVENTORY_META_MATERIAL_WORKMANSHIP) != 0 && Item.Material <= 0)
			return ELeafExclusion::NoMaterial;
		// Retail's check reads _structure, which only a salvage bag gives at this size; the bridge publishes
		// units and uses for every item, so the rule is kept to salvage bags (TYPE_TINKERING_MATERIAL).
		if ((Item.MetadataFlags & AC_INVENTORY_META_STRUCTURE) != 0 && (Item.ItemType & GAcCraftingSalvageBagType) != 0 &&
			Item.Structure >= 100)
			return ELeafExclusion::FullBag;
		return ELeafExclusion::None;
	}

	int32 GetLocallyClassifiedMaterial(const FAcUiInventoryItem& Item)
	{
		return (Item.MetadataFlags & AC_INVENTORY_META_MATERIAL_WORKMANSHIP) != 0 &&
			Item.Material > 0 ? Item.Material : 0;
	}

	FMaterialSummary SummarizeMaterials(
		const TArray<FAcUiInventoryItem>& Items,
		const TArray<int64>& Iids)
	{
		FMaterialSummary Result;
		for (int64 Iid : Iids)
		{
			const FAcUiInventoryItem* Item = Items.FindByPredicate(
				[&](const FAcUiInventoryItem& Candidate)
				{
					return Candidate.Iid == Iid;
				});
			if (Item == nullptr)
			{
				Result.bAllItemsFound = false;
				continue;
			}
			const int32 Material = GetLocallyClassifiedMaterial(*Item);
			if (Material == 0)
			{
				++Result.UnclassifiedItemCount;
				continue;
			}
			if (Result.KnownMaterial == 0) Result.KnownMaterial = Material;
			else if (Result.KnownMaterial != Material) Result.bSingleKnownMaterial = false;
		}
		return Result;
	}

	FExpansion ExpandCurrentLeaves(
		const TArray<FAcUiInventoryItem>& Items,
		int64 ContainerIid,
		int64 ToolIid,
		bool bAllowMultipleMaterials,
		int32 RequiredMaterial)
	{
		FExpansion Result;
		Result.SelectedMaterial = RequiredMaterial > 0 ? RequiredMaterial : 0;
		const FAcUiInventoryItem* Root = Items.FindByPredicate(
			[&](const FAcUiInventoryItem& Item)
			{
				return Item.Iid == ContainerIid && Item.bContainerSlot;
			});
		if (Root == nullptr) return Result;
		Result.bContainerFound = true;

		TSet<int64> VisitedContainers;
		TSet<int64> AddedLeaves;
		TFunction<void(int64)> VisitContainer = [&](int64 ParentIid)
		{
			if (VisitedContainers.Contains(ParentIid))
			{
				Result.bHierarchyValid = false;
				return;
			}
			VisitedContainers.Add(ParentIid);
			TArray<const FAcUiInventoryItem*> Children;
			for (const FAcUiInventoryItem& Item : Items)
			{
				// What the player wears is not in a pack (the main pack's worn items are the doll's).
				if (Item.ParentIid == ParentIid && !Item.bWielded) Children.Add(&Item);
			}
			Children.Sort([](const FAcUiInventoryItem& A,
				const FAcUiInventoryItem& B)
			{
				if (A.Ordinal != B.Ordinal) return A.Ordinal < B.Ordinal;
				return A.Iid < B.Iid;
			});
			for (const FAcUiInventoryItem* Child : Children)
			{
				if (Child->bContainerSlot)
				{
					VisitContainer(Child->Iid);
					continue;
				}
				if (GetLeafExclusion(*Child, ToolIid) != ELeafExclusion::None)
				{
					++Result.ExcludedLeafCount;
					continue;
				}
				const int32 Material = GetLocallyClassifiedMaterial(*Child);
				if (Material == 0)
				{
					++Result.UnclassifiedLeafCount;
					continue;
				}
				if (!bAllowMultipleMaterials)
				{
					if (Result.SelectedMaterial == 0) Result.SelectedMaterial = Material;
					if (Material != Result.SelectedMaterial)
					{
						++Result.OtherMaterialLeafCount;
						continue;
					}
				}
				if (!AddedLeaves.Contains(Child->Iid))
				{
					AddedLeaves.Add(Child->Iid);
					Result.EligibleLeafIids.Add(Child->Iid);
				}
			}
		};
		VisitContainer(ContainerIid);
		return Result;
	}

	bool TryApplyExpansion(
		const TArray<int64>& CurrentStaging,
		const TArray<int64>& ExpandedLeafIids,
		bool bStage,
		int32 MaximumItems,
		TArray<int64>& OutStaging)
	{
		OutStaging = CurrentStaging;
		if (!bStage)
		{
			for (int64 Iid : ExpandedLeafIids) OutStaging.Remove(Iid);
			return true;
		}
		int32 AddedCount = 0;
		TSet<int64> UniqueAdditions;
		for (int64 Iid : ExpandedLeafIids)
		{
			if (!OutStaging.Contains(Iid) && !UniqueAdditions.Contains(Iid))
			{
				UniqueAdditions.Add(Iid);
				++AddedCount;
			}
		}
		if (OutStaging.Num() + AddedCount > MaximumItems) return false;
		for (int64 Iid : ExpandedLeafIids) OutStaging.AddUnique(Iid);
		return true;
	}
}
