#include "AcBiomeDressingDomain.h"
#include "AcBiomeResponsePresentationResolver.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeWindCellTest, "Mattekar.Biome.WindCells",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcBiomeWindCellTest::RunTest(const FString&)
{
	using FGroupPlan = UAcBiomeDressingDomain::FGroupPlan;
	const auto MakeGroup = [](const TCHAR* Species, int32 Count)
	{
		FGroupPlan Group;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcBiomeDressingPlacement& Placement = Group.Placements.AddDefaulted_GetRef();
			Placement.SpeciesKey = Species;
			// Spread over the whole 192 m block, including its far edge.
			Placement.LocalXcm = (Index * 97) % 19201;
			Placement.LocalYcm = (Index * 53) % 19201;
		}
		return Group;
	};

	TArray<FGroupPlan> Groups;
	Groups.Add(MakeGroup(TEXT("species/holtburg-fine-grass"), 2000));
	Groups.Add(MakeGroup(TEXT("species/forest-moss-rock"), 2000));
	Groups.Add(MakeGroup(TEXT("species/holtburg-dry-grass"), 100));
	UAcBiomeDressingDomain::SplitDenseGroupsIntoWindCells(Groups, 128);
	int32 GrassInstances = 0;
	int32 GrassCells = 0;
	bool bCellsMatch = true;
	for (const FGroupPlan& Group : Groups)
	{
		if (Group.Placements[0].SpeciesKey != TEXT("species/holtburg-fine-grass"))
		{
			TestEqual(TEXT("still and sparse groups stay whole"), Group.WindCell, INDEX_NONE);
			continue;
		}
		++GrassCells;
		GrassInstances += Group.Placements.Num();
		for (const FAcBiomeDressingPlacement& Placement : Group.Placements)
		{
			const int32 X = FMath::Min(Placement.LocalXcm / 4800, 3);
			const int32 Y = FMath::Min(Placement.LocalYcm / 4800, 3);
			bCellsMatch &= Group.WindCell == Y * 4 + X;
		}
	}
	TestEqual(TEXT("dense swaying grass splits into 4 x 4 cells"), GrassCells, 16);
	TestEqual(TEXT("no placement is lost"), GrassInstances, 2000);
	TestTrue(TEXT("each placement lands in its own cell"), bCellsMatch);
	TestEqual(TEXT("group count"), Groups.Num(), 18);

	TArray<FGroupPlan> Tight;
	Tight.Add(MakeGroup(TEXT("species/holtburg-fine-grass"), 2000));
	UAcBiomeDressingDomain::SplitDenseGroupsIntoWindCells(Tight, 8);
	TestEqual(TEXT("a block near the component cap stays whole"), Tight.Num(), 1);

	// Every group of one landblock registers its own response key: a duplicate fails the whole
	// block, and the wind cells of one species share its other key fields (issue #1604).
	FAcBiomeSpeciesBinding Binding;
	Binding.SpeciesKey = TEXT("species/holtburg-fine-grass");
	TSet<uint64> Keys;
	const int32 Cells[] = {INDEX_NONE, 0, 5};
	for (const int32 Cell : Cells)
	{
		FGroupPlan Group;
		Group.Binding = &Binding;
		Group.WindCell = Cell;
		for (int32 Shape = 0; Shape < 3; ++Shape)
		{
			Group.ShapeIndex = Shape;
			Keys.Add(UAcBiomeResponsePresentationResolver::MakeResponseGroupKey(0xA9B4, Group));
		}
	}
	TestFalse(TEXT("all shapes have valid response keys"), Keys.Contains(0));
	TestEqual(TEXT("shapes remain distinct inside and outside wind cells"), Keys.Num(), 9);
	return true;
}
#endif
