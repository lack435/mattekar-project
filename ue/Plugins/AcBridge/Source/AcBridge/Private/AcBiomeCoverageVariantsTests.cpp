#include "AcBiomeCoverageVariants.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBiomeDressingDomain.h"
#include "AcBiomeGroundFields.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcBiomeCoverageVariantsTest,
	"Mattekar.Biome.CoverageVariants",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcBiomeCoverageVariantsTest::RunTest(const FString&)
{
	using namespace AcBiomeCoverageVariants;
	const TStaticArray<double, Variants> NoShares(InPlace, 0.0);
	TStaticArray<double, Variants> AllDense(InPlace, 0.0);
	AllDense[0] = 1.0;
	TStaticArray<double, Variants> Mix(InPlace, 0.0);
	Mix[0] = 0.1;
	Mix[1] = 0.2;
	Mix[2] = 0.3;

	// Points 37 m apart fall in distinct stands, so their counts measure the shares.
	TStaticArray<int32, Variants + 1> Counts(InPlace, 0);
	int32 Unexpected = 0;
	int32 Neighbours = 0;
	int32 SameNeighbours = 0;
	FAcBiomeDigest Key;
	FAcBiomeDigest NeighbourKey;
	for (int32 Y = 0; Y < 50; ++Y)
	{
		for (int32 X = 0; X < 50; ++X)
		{
			const double Xcm = 3700.0 * X + 123.0;
			const double Ycm = 3700.0 * Y + 4567.0;
			Key.Bytes[9] = static_cast<uint8>(X * 29 + Y);
			Key.Bytes[10] = static_cast<uint8>(Y * 53 + X);
			Unexpected += Choose(Key, Xcm, Ycm, NoShares) != INDEX_NONE ? 1 : 0;
			Unexpected += Choose(Key, Xcm, Ycm, AllDense) != 0 ? 1 : 0;
			const int32 Variant = Choose(Key, Xcm, Ycm, Mix);
			++Counts[Variant + 1];
			// A tuft 40 cm away, with its own key, almost always stands in the same stand.
			NeighbourKey.Bytes[9] = static_cast<uint8>(Key.Bytes[9] + 101);
			NeighbourKey.Bytes[10] = static_cast<uint8>(Key.Bytes[10] + 67);
			++Neighbours;
			SameNeighbours += Choose(NeighbourKey, Xcm + 40.0, Ycm, Mix) == Variant ? 1 : 0;
		}
	}
	TestEqual(TEXT("no share draws plain grass; a full share draws only that variant"), Unexpected, 0);
	const double Total = 2500.0;
	TestTrue(TEXT("the dense share is a tenth"), FMath::IsNearlyEqual(Counts[1] / Total, 0.1, 0.03));
	TestTrue(TEXT("the spreading share is a fifth"), FMath::IsNearlyEqual(Counts[2] / Total, 0.2, 0.03));
	TestTrue(TEXT("the bent share is three tenths"), FMath::IsNearlyEqual(Counts[3] / Total, 0.3, 0.03));
	TestTrue(TEXT("the rest is plain grass"), FMath::IsNearlyEqual(Counts[0] / Total, 0.4, 0.03));
	TestTrue(TEXT("variants draw in stands, not per tuft"), SameNeighbours > Neighbours * 3 / 4);

	// The planner groups each variant's stands under the profile's binding for it. The golden
	// fields leave 0x1010 untouched, so it draws the world mix (the channels' neutrals).
	TArray<uint8> Bytes;
	const FString Golden = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT(".."),
		TEXT("tests"), TEXT("biome"), TEXT("p0"), TEXT("ground_fields_v1"), TEXT("golden_v1.acbg")));
	if (!TestTrue(TEXT("golden fields load"), FFileHelper::LoadFileToArray(Bytes, *Golden)))
	{
		return false;
	}
	FString Error;
	UAcBiomeDressingDomain::FBlockPlanInput Input;
	Input.Landblock = 0x1010;
	Input.GroundFields = FAcBiomeGroundFields::Parse(Bytes, Error);
	if (!TestTrue(TEXT("golden fields parse"), Input.GroundFields.IsValid()))
	{
		return false;
	}
	Input.SpeciesBindings.Add({TEXT("species/short-grass"), TEXT("plain"), TEXT("grass"), TEXT("test-static")});
	Input.SpeciesBindings.Add({TEXT("species/short-grass-spreading"), TEXT("spreading"), TEXT("grass"), TEXT("test-static")});
	Input.SpeciesBindings.Add({TEXT("species/short-grass-bent"), TEXT("bent"), TEXT("grass"), TEXT("test-static")});
	Input.SpeciesBindings.Add({TEXT("species/short-grass-dense"), TEXT("omitted"), TEXT("omitted"), TEXT("omitted"), true});
	const auto MakeCompact = []()
	{
		TArray<FAcBiomeDressingPlacement> Compact;
		for (int32 Index = 0; Index < 4096; ++Index)
		{
			FAcBiomeDressingPlacement& Row = Compact.AddDefaulted_GetRef();
			Row.SpeciesKey = TEXT("species/short-grass");
			Row.Landblock = 0x1010;
			Row.LocalXcm = (Index % 64) * 300 + 50;
			Row.LocalYcm = (Index / 64) * 300 + 50;
			Row.PlacementKey.Bytes[9] = static_cast<uint8>(Index * 7);
			Row.PlacementKey.Bytes[10] = static_cast<uint8>(Index * 13);
		}
		return Compact;
	};
	TArray<FAcBiomeDressingPlacement> Compact = MakeCompact();
	TArray<UAcBiomeDressingDomain::FGroupPlan> Groups;
	if (!TestTrue(TEXT("a mixed block groups"), UAcBiomeDressingDomain::GroupCompactPlacements(Input, Compact, Groups, Error)))
	{
		return false;
	}
	TestEqual(TEXT("plain, spreading and bent groups; the omitted dense mesh keeps the plain one"), Groups.Num(), 3);
	int32 Grouped = 0;
	int32 Plain = 0;
	TSet<int32> Bindings;
	for (const UAcBiomeDressingDomain::FGroupPlan& Group : Groups)
	{
		Grouped += Group.Placements.Num();
		Plain += Group.BindingIndex == 0 ? Group.Placements.Num() : 0;
		Bindings.Add(Group.BindingIndex);
		TestFalse(TEXT("the omitted variant draws nothing"), Group.BindingIndex == 3);
		TestFalse(TEXT("a variant keeps the short grass's shape and selection"), Group.Placements.ContainsByPredicate(
			[](const FAcBiomeDressingPlacement& Row) { return Row.SpeciesKey != TEXT("species/short-grass"); }));
	}
	TestEqual(TEXT("every tuft draws once"), Grouped, 4096);
	TestEqual(TEXT("each group has its own binding"), Bindings.Num(), Groups.Num());
	TestTrue(TEXT("most of the world's grass stays plain"), Plain > 4096 / 2);

	// Omitting plain short grass drops only the plain-grass compact placements, retaining both
	// already-grouped sparse species and any bound variants (#9878).
	Input.SpeciesBindings.Add({TEXT("species/fern-clump"), TEXT("fern"), TEXT("fern"), TEXT("test-static")});
	Input.SpeciesBindings[0].bOmitted = true;
	Compact = MakeCompact();
	Groups.Reset();
	UAcBiomeDressingDomain::FGroupPlan& SparseGroup = Groups.AddDefaulted_GetRef();
	SparseGroup.BindingIndex = 4;
	SparseGroup.Layer = EAcBiomeDressingLayer::Meso;
	SparseGroup.Placements.AddDefaulted();
	if (!TestTrue(TEXT("omitted plain short grass still groups bound variants and keeps sparse groups"),
			UAcBiomeDressingDomain::GroupCompactPlacements(Input, Compact, Groups, Error)))
	{
		return false;
	}
	TestEqual(TEXT("sparse group plus two bound variants remain"), Groups.Num(), 3);
	TestFalse(TEXT("omitted plain short grass emits no group"), Groups.ContainsByPredicate(
		[](const UAcBiomeDressingDomain::FGroupPlan& Group) { return Group.BindingIndex == 0; }));
	TestTrue(TEXT("pre-existing sparse group survives omitted plain short grass"), Groups.ContainsByPredicate(
		[](const UAcBiomeDressingDomain::FGroupPlan& Group) { return Group.BindingIndex == 4; }));
	int32 VariantGrouped = 0;
	for (const UAcBiomeDressingDomain::FGroupPlan& Group : Groups)
	{
		if (Group.BindingIndex == 1 || Group.BindingIndex == 2)
		{
			VariantGrouped += Group.Placements.Num();
		}
	}
	TestEqual(TEXT("bound variants keep their exact placement count when plain grass is omitted"),
		VariantGrouped, 4096 - Plain);

	// No fields with omitted plain short grass drops compact placements while keeping sparse groups.
	Input.GroundFields.Reset();
	Compact = MakeCompact();
	Groups.Reset();
	UAcBiomeDressingDomain::FGroupPlan& SparseOnly = Groups.AddDefaulted_GetRef();
	SparseOnly.BindingIndex = 4;
	SparseOnly.Layer = EAcBiomeDressingLayer::Meso;
	SparseOnly.Placements.AddDefaulted();
	TestTrue(TEXT("omitted plain short grass with no fields keeps sparse groups"),
		UAcBiomeDressingDomain::GroupCompactPlacements(Input, Compact, Groups, Error));
	TestTrue(TEXT("only the sparse group remains"), Groups.Num() == 1 && Groups[0].BindingIndex == 4);

	// No fields, or no variant bindings, keep the one plain group when plain short grass is bound.
	Input.SpeciesBindings[0].bOmitted = false;
	Compact = MakeCompact();
	Groups.Reset();
	TestTrue(TEXT("a block without fields groups"), UAcBiomeDressingDomain::GroupCompactPlacements(Input, Compact, Groups, Error));
	TestTrue(TEXT("without fields the grass is plain"), Groups.Num() == 1 && Groups[0].BindingIndex == 0);
	Input.SpeciesBindings.RemoveAt(0);
	Compact = MakeCompact();
	Groups.Reset();
	TestFalse(TEXT("the plain short grass must still be bound"),
		UAcBiomeDressingDomain::GroupCompactPlacements(Input, Compact, Groups, Error));
	return true;
}

#endif
