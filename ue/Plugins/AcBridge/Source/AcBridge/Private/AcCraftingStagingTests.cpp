#include "AcCraftingStaging.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

static FAcUiInventoryItem MakeStagingItem(int64 Iid, int64 ParentIid,
	int32 Ordinal, bool bContainer = false, int32 Material = 56)
{
	FAcUiInventoryItem Item;
	Item.Iid = Iid;
	Item.ParentIid = ParentIid;
	Item.Ordinal = Ordinal;
	Item.bContainerSlot = bContainer;
	if (!bContainer && Material > 0)
	{
		Item.Material = Material;
		Item.MetadataFlags = AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
	}
	return Item;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingBagExpansionTest,
	"Mattekar.Crafting.BagExpansion.CurrentEligibleLeaves",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingBagExpansionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingStaging;
	TArray<FAcUiInventoryItem> Items;
	Items.Add(MakeStagingItem(10, 1, 2, true));
	Items.Add(MakeStagingItem(11, 10, 1, false, 72));
	Items.Add(MakeStagingItem(12, 10, 0, true));
	Items.Add(MakeStagingItem(13, 12, 1));
	FAcUiInventoryItem Protected = MakeStagingItem(14, 10, 2);
	Protected.bProtected = true;
	Items.Add(Protected);
	FAcUiInventoryItem Favorite = MakeStagingItem(15, 12, 0);
	Favorite.bFavorite = true;
	Items.Add(Favorite);
	Items.Add(MakeStagingItem(16, 12, 2, false, 0));
	Items.Add(MakeStagingItem(17, 12, 3));

	const FExpansion Expansion = ExpandCurrentLeaves(Items, 10, 99, true);
	TestTrue(TEXT("Root container is present"), Expansion.bContainerFound);
	TestTrue(TEXT("Hierarchy is valid"), Expansion.bHierarchyValid);
	TestTrue(TEXT("Only current eligible leaves are expanded"),
		Expansion.EligibleLeafIids == TArray<int64>({13, 17, 11}));
	TestEqual(TEXT("Protected and favorite leaves are skipped"),
		Expansion.ExcludedLeafCount, 2);
	TestEqual(TEXT("Unclassified leaves are skipped"),
		Expansion.UnclassifiedLeafCount, 1);

	const FExpansion SingleMaterial = ExpandCurrentLeaves(Items, 10, 99, false);
	TestTrue(TEXT("Option-off expansion keeps the first material group"),
		SingleMaterial.EligibleLeafIids == TArray<int64>({13, 17}));
	TestEqual(TEXT("First material becomes the selected group"),
		SingleMaterial.SelectedMaterial, 56);
	TestEqual(TEXT("Other material groups are counted"),
		SingleMaterial.OtherMaterialLeafCount, 1);

	const FExpansion RequiredMaterial = ExpandCurrentLeaves(Items, 10, 99, false, 72);
	TestTrue(TEXT("Existing staged material constrains expansion"),
		RequiredMaterial.EligibleLeafIids == TArray<int64>({11}));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingBagExpansionSafetyTest,
	"Mattekar.Crafting.BagExpansion.SafetyBoundaries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingBagExpansionSafetyTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingStaging;
	TArray<FAcUiInventoryItem> Items;
	Items.Add(MakeStagingItem(10, 12, 0, true));
	Items.Add(MakeStagingItem(12, 10, 0, true));
	Items.Add(MakeStagingItem(20, 10, 1, false, 56));
	Items.Add(MakeStagingItem(21, 10, 2, false, 72));
	Items.Add(MakeStagingItem(22, 10, 3, false, 0));
	Items.Add(MakeStagingItem(99, 10, 4, false, 56));

	TestFalse(TEXT("Unknown container is not found"),
		ExpandCurrentLeaves(Items, 404, 99, true).bContainerFound);
	const FExpansion Cyclic = ExpandCurrentLeaves(Items, 10, 99, true);
	TestFalse(TEXT("Container cycles invalidate the hierarchy"), Cyclic.bHierarchyValid);
	TestEqual(TEXT("Active tool leaves are excluded"), Cyclic.ExcludedLeafCount, 1);

	const FMaterialSummary OneMaterial = SummarizeMaterials(Items, {20});
	TestTrue(TEXT("One classified material is consistent"),
		OneMaterial.bAllItemsFound && OneMaterial.bSingleKnownMaterial &&
		OneMaterial.KnownMaterial == 56 && OneMaterial.UnclassifiedItemCount == 0);
	TestFalse(TEXT("Two known materials are mixed"),
		SummarizeMaterials(Items, {20, 21}).bSingleKnownMaterial);
	TestEqual(TEXT("Unknown material is counted"),
		SummarizeMaterials(Items, {20, 22}).UnclassifiedItemCount, 1);
	TestFalse(TEXT("Missing staged identity is detected"),
		SummarizeMaterials(Items, {20, 404}).bAllItemsFound);

	TArray<int64> Reduced;
	TestTrue(TEXT("Unstage removes only expanded current leaves"),
		TryApplyExpansion({1, 2, 3}, {2, 3}, false, 64, Reduced));
	TestTrue(TEXT("Unstage preserves unrelated staging"),
		Reduced == TArray<int64>({1}));
	return true;
}

// Retail's IsItemSuitable (gmSalvageUI), where the bridge read the fields: an item the game gave no material,
// or a salvage bag already at 100 units, is not staged, alone or from a container; 99 units still is.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingRetailSuitabilityTest,
	"Mattekar.Crafting.BagExpansion.RetailSuitability",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingRetailSuitabilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingStaging;
	FAcUiInventoryItem NoMaterial = MakeStagingItem(21, 10, 0, false, 0);
	NoMaterial.MetadataFlags = AC_INVENTORY_META_MATERIAL_WORKMANSHIP;
	FAcUiInventoryItem FullBag = MakeStagingItem(22, 10, 1);
	FullBag.MetadataFlags |= AC_INVENTORY_META_STRUCTURE;
	FullBag.ItemType = 0x40000000ll; // TYPE_TINKERING_MATERIAL: a salvage bag
	FullBag.Structure = 100;
	// Units or uses on anything but a salvage bag decide nothing (a kit with 150 uses still salvages).
	FAcUiInventoryItem Kit = FullBag;
	Kit.ItemType = 0;
	Kit.Structure = 150;
	TestTrue(TEXT("a non-bag with many uses"), GetLeafExclusion(Kit, 99) == ELeafExclusion::None);
	FAcUiInventoryItem Bag = FullBag;
	Bag.Iid = 23;
	Bag.Ordinal = 2;
	Bag.Structure = 99;
	TestTrue(TEXT("no material the game can salvage"), GetLeafExclusion(NoMaterial, 99) == ELeafExclusion::NoMaterial);
	TestTrue(TEXT("a full bag"), GetLeafExclusion(FullBag, 99) == ELeafExclusion::FullBag);
	TestTrue(TEXT("a bag one unit short"), GetLeafExclusion(Bag, 99) == ELeafExclusion::None);
	TestTrue(TEXT("unread fields decide nothing (the server does)"),
		GetLeafExclusion(MakeStagingItem(24, 10, 3, false, 0), 99) == ELeafExclusion::None);

	const TArray<FAcUiInventoryItem> Items = {MakeStagingItem(10, 1, 0, true), NoMaterial, FullBag, Bag};
	const FExpansion Expansion = ExpandCurrentLeaves(Items, 10, 99, true);
	TestTrue(TEXT("a container stages only the bag short of its units"), Expansion.EligibleLeafIids == TArray<int64>({23}));
	TestEqual(TEXT("the others are skipped"), Expansion.ExcludedLeafCount, 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingBagExpansionCapacityTest,
	"Mattekar.Crafting.BagExpansion.AtomicCapacityBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingBagExpansionCapacityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingStaging;
	TArray<int64> Existing;
	for (int64 Iid = 1; Iid <= 63; ++Iid) Existing.Add(Iid);
	TArray<int64> Result;
	TestTrue(TEXT("One unique leaf may fill the batch exactly"),
		TryApplyExpansion(Existing, {64}, true, 64, Result));
	TestEqual(TEXT("Exact boundary contains 64 items"), Result.Num(), 64);
	TestFalse(TEXT("An overflowing expansion is rejected atomically"),
		TryApplyExpansion(Existing, {64, 65}, true, 64, Result));
	TestTrue(TEXT("Rejected expansion leaves the original staging unchanged"),
		Result == Existing);
	return true;
}

#endif
