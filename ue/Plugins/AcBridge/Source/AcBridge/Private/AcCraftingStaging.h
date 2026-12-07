#pragma once

#include "CoreMinimal.h"
#include "AcUiInventoryModel.h"

namespace AcCraftingStaging
{
	enum class ELeafExclusion : uint8
	{
		None,
		ActiveTool,
		Equipped,
		Container,
		Protected,
		Favorite,
		/** Retail's IsItemSuitable: no material the game can salvage. */
		NoMaterial,
		/** Retail's IsItemSuitable: a salvage bag already full (100 units). */
		FullBag,
		InvalidIdentity,
	};

	struct FExpansion
	{
		bool bContainerFound = false;
		bool bHierarchyValid = true;
		int32 ExcludedLeafCount = 0;
		int32 UnclassifiedLeafCount = 0;
		int32 OtherMaterialLeafCount = 0;
		int32 SelectedMaterial = 0;
		TArray<int64> EligibleLeafIids;
	};

	struct FMaterialSummary
	{
		bool bAllItemsFound = true;
		bool bSingleKnownMaterial = true;
		int32 KnownMaterial = 0;
		int32 UnclassifiedItemCount = 0;
	};

	ELeafExclusion GetLeafExclusion(
		const FAcUiInventoryItem& Item, int64 ToolIid);
	int32 GetLocallyClassifiedMaterial(const FAcUiInventoryItem& Item);
	FMaterialSummary SummarizeMaterials(
		const TArray<FAcUiInventoryItem>& Items,
		const TArray<int64>& Iids);
	FExpansion ExpandCurrentLeaves(
		const TArray<FAcUiInventoryItem>& Items,
		int64 ContainerIid,
		int64 ToolIid,
		bool bAllowMultipleMaterials,
		int32 RequiredMaterial = 0);
	bool TryApplyExpansion(
		const TArray<int64>& CurrentStaging,
		const TArray<int64>& ExpandedLeafIids,
		bool bStage,
		int32 MaximumItems,
		TArray<int64>& OutStaging);
}
