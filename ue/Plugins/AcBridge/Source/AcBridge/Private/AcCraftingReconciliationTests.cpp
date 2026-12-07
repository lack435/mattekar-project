#include "AcCraftingReconciliation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

namespace
{
	FAcUiInventoryItem MakeBag(int64 Iid, int32 Material, float Workmanship,
		const TCHAR* Name, bool bCompleteMetadata = true)
	{
		FAcUiInventoryItem Item;
		Item.Iid = Iid;
		Item.ItemType = 0x40000000ll;
		Item.Material = Material;
		Item.Workmanship = Workmanship;
		Item.Name = Name;
		Item.MetadataFlags = bCompleteMetadata
			? AC_INVENTORY_META_NAME | AC_INVENTORY_META_MATERIAL_WORKMANSHIP
			: AC_INVENTORY_META_NAME;
		return Item;
	}

	AcCraftingResultRow MakeExpected(uint32 Material, uint32 Units, double Workmanship)
	{
		AcCraftingResultRow Row{};
		Row.material = Material;
		Row.units = Units;
		Row.workmanship = Workmanship;
		return Row;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageUnitParserTest,
	"Mattekar.Crafting.SalvageReconciliation.ParseBagUnits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageUnitParserTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	uint32 Units = 0;
	TestTrue(TEXT("Parses the final positive unit suffix"),
		AcCraftingReconciliation::TryParseSalvageUnits(TEXT("Iron Salvage (100)"), Units));
	TestEqual(TEXT("Parsed unit count"), Units, 100u);
	TestFalse(TEXT("Rejects missing suffix"),
		AcCraftingReconciliation::TryParseSalvageUnits(TEXT("Iron Salvage"), Units));
	TestFalse(TEXT("Rejects zero units"),
		AcCraftingReconciliation::TryParseSalvageUnits(TEXT("Iron Salvage (0)"), Units));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageReconciliationTest,
	"Mattekar.Crafting.SalvageReconciliation.DeliveryAndCapacityBoundary",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageReconciliationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingReconciliation;

	bool bBaselineComplete = false;
	const TArray<FBagObservation> Baseline = CaptureBags({
		MakeBag(100, 9, 10.0f, TEXT("Iron Salvage (40)"))
	}, bBaselineComplete);
	bool bCurrentComplete = false;
	const TArray<FBagObservation> Current = CaptureBags({
		MakeBag(100, 9, 10.0f, TEXT("Iron Salvage (40)")),
		MakeBag(101, 9, 10.0f, TEXT("Iron Salvage (100)")),
		MakeBag(102, 9, 10.0f, TEXT("Iron Salvage (62)"))
	}, bCurrentComplete);
	const FResult Delivered = Reconcile({MakeExpected(9, 162, 10.0)},
		Baseline, bBaselineComplete, Current, bCurrentComplete);
	TestTrue(TEXT("Complete snapshots provide complete evidence"), Delivered.bCompleteEvidence);
	TestEqual(TEXT("Pre-existing unchanged bag is excluded"), Delivered.GetObservedUnits(), 162u);
	TestFalse(TEXT("All calculated output was observed"), Delivered.HasPotentiallyUndelivered());

	bool bGrowthComplete = false;
	const TArray<FBagObservation> Grown = CaptureBags({
		MakeBag(100, 9, 10.0f, TEXT("Iron Salvage (55)"))
	}, bGrowthComplete);
	const FResult Growth = Reconcile({MakeExpected(9, 15, 10.0)},
		Baseline, bBaselineComplete, Grown, bGrowthComplete);
	TestEqual(TEXT("Positive growth of an existing bag counts as delivered"),
		Growth.GetObservedUnits(), 15u);

	bool bReusedComplete = false;
	const TArray<FBagObservation> Reused = CaptureBags({
		MakeBag(100, 7, 8.0f, TEXT("Granite Salvage (75)"))
	}, bReusedComplete);
	const FResult ReusedIid = Reconcile({MakeExpected(7, 75, 8.0)},
		Baseline, bBaselineComplete, Reused, bReusedComplete);
	TestEqual(TEXT("A reused IID with changed output identity contributes its full units"),
		ReusedIid.GetObservedUnits(), 75u);

	const FResult Missing = Reconcile({MakeExpected(7, 75, 8.0)},
		Baseline, bBaselineComplete, Current, bCurrentComplete);
	TestEqual(TEXT("Missing output observes no units"), Missing.GetObservedUnits(), 0u);
	TestTrue(TEXT("Missing output is potentially undelivered"), Missing.HasPotentiallyUndelivered());

	bool bPartialComplete = false;
	const TArray<FBagObservation> PartialBags = CaptureBags({
		MakeBag(201, 7, 8.0f, TEXT("Granite Salvage (50)"))
	}, bPartialComplete);
	const FResult Partial = Reconcile({
		MakeExpected(7, 50, 8.0), MakeExpected(7, 25, 8.0)
	}, {}, true, PartialBags, bPartialComplete);
	TestEqual(TEXT("Equivalent result rows aggregate their expected units"),
		Partial.Rows.Num(), 1);
	TestEqual(TEXT("Partial capacity delivery retains observed units"),
		Partial.GetObservedUnits(), 50u);
	TestEqual(TEXT("Partial capacity delivery retains all expected units"),
		Partial.GetExpectedUnits(), 75u);
	TestTrue(TEXT("Partial capacity delivery remains potentially undelivered"),
		Partial.HasPotentiallyUndelivered());

	bool bIncomplete = true;
	CaptureBags({MakeBag(200, 7, 8.0f, TEXT("Granite Salvage (75)"), false)}, bIncomplete);
	TestFalse(TEXT("Missing material/workmanship metadata is incomplete evidence"), bIncomplete);
	uint32 ParsedUnits = 0;
	TestFalse(TEXT("Rejects non-integer unit suffixes"),
		TryParseSalvageUnits(TEXT("Iron Salvage (1.5)"), ParsedUnits));

	TestFalse(TEXT("The pre-submit generation is never inspected"),
		ShouldInspectGeneration(10, 10, 10));
	TestTrue(TEXT("The result-observed generation is inspected inclusively"),
		ShouldInspectGeneration(10, 11, 11));
	TestFalse(TEXT("A generation older than the result observation is skipped"),
		ShouldInspectGeneration(10, 12, 11));
	TestTrue(TEXT("A later generation remains eligible"),
		ShouldInspectGeneration(10, 11, 12));
	return true;
}

// Review S2: a bag's units are its structure (v104) when the bridge knows it, so a bag named without a "(N)"
// suffix (retail's empty "Ceramic Salvaged") is a complete observation; the name's suffix is the fallback.
// The latest snapshot decides whether the pack was read in full, and a bag that came in empty has no count yet.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcCraftingSalvageStructureUnitsTest,
	"Mattekar.Crafting.SalvageReconciliation.StructureUnits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcCraftingSalvageStructureUnitsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCraftingReconciliation;
	auto WithStructure = [](FAcUiInventoryItem Bag, int32 Units)
	{
		Bag.MetadataFlags |= AC_INVENTORY_META_STRUCTURE;
		Bag.Structure = Units;
		Bag.MaxStructure = 100;
		return Bag;
	};

	bool bComplete = false;
	const TArray<FBagObservation> Empty = CaptureBags({
		WithStructure(MakeBag(300, 1, 5.0f, TEXT("Ceramic Salvaged")), 0)
	}, bComplete);
	TestTrue(TEXT("A bag with a known structure and no unit suffix is complete"), bComplete);
	TestTrue(TEXT("and observed at its structure"), Empty.Num() == 1 && Empty[0].Units == 0u);

	const TArray<FBagObservation> Structured = CaptureBags({
		WithStructure(MakeBag(301, 64, 7.0f, TEXT("Steel Salvage (1)")), 3)
	}, bComplete);
	TestTrue(TEXT("The structure is the unit count over the name"), bComplete &&
		Structured.Num() == 1 && Structured[0].Units == 3u);

	FAcUiInventoryItem Unfilled = MakeBag(302, 64, 7.0f, TEXT("Steel Salvage (4)"));
	Unfilled.MetadataFlags |= AC_INVENTORY_META_STRUCTURE;
	const TArray<FBagObservation> Fallback = CaptureBags({Unfilled}, bComplete);
	TestTrue(TEXT("With no maximum the structure isn't known and the name's count stands"), bComplete &&
		Fallback.Num() == 1 && Fallback[0].Units == 4u);

	CaptureBags({MakeBag(303, 64, 7.0f, TEXT("Steel Salvaged"))}, bComplete);
	TestFalse(TEXT("Neither structure nor a count leaves the snapshot incomplete"), bComplete);

	FResult Best;
	Best.bCompleteEvidence = false;
	FResult Early = Reconcile({MakeExpected(64, 3, 7.0)}, {}, true, {}, false);
	MergeBest(Best, Early);
	TestFalse(TEXT("An incomplete snapshot alone is incomplete evidence"), Best.bCompleteEvidence);
	const TArray<FBagObservation> Later = CaptureBags({
		WithStructure(MakeBag(304, 64, 7.0f, TEXT("Steel Salvage (2)")), 2)
	}, bComplete);
	MergeBest(Best, Reconcile({MakeExpected(64, 3, 7.0)}, {}, true, Later, bComplete));
	TestTrue(TEXT("A later complete snapshot makes it complete"), Best.bCompleteEvidence);
	TestEqual(TEXT("and keeps what it saw"), Best.GetObservedUnits(), 2u);
	TestTrue(TEXT("a real shortfall stays undelivered"), Best.HasPotentiallyUndelivered());
	MergeBest(Best, Reconcile({MakeExpected(64, 3, 7.0)}, {}, true, {}, false));
	TestFalse(TEXT("A later incomplete snapshot leaves the delivery unknown again"), Best.bCompleteEvidence);
	TestEqual(TEXT("keeping the best it saw"), Best.GetObservedUnits(), 2u);

	const TArray<FBagObservation> EmptyNew = CaptureBags({
		WithStructure(MakeBag(305, 64, 7.0f, TEXT("Steel Salvage")), 0)
	}, bComplete);
	const FResult CameInEmpty = Reconcile({MakeExpected(64, 3, 7.0)}, {}, true, EmptyNew, bComplete);
	TestFalse(TEXT("A bag that came in empty has no count yet: incomplete, not missing"), CameInEmpty.bCompleteEvidence);
	const FResult KnownEmpty = Reconcile({MakeExpected(64, 3, 7.0)}, Empty, true, Empty, true);
	TestTrue(TEXT("An empty bag already in the pack is a real zero"), KnownEmpty.bCompleteEvidence);
	return true;
}

#endif
