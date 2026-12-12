#include "AcMagicComponentView.h"

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

using AcMagicComponentView::EFilter;
using AcMagicComponentView::ESort;
using AcMagicComponentView::FEntry;

static TArray<FEntry> AcComponentViewSample()
{
	// Out of name order on purpose; Hyssop and Amaranth tie on Desired, Prismatic Taper and Lead Scarab on Carried.
	return {
		{4u, TEXT("Prismatic Taper"), 50, 0},
		{1u, TEXT("Lead Scarab"), 50, 2},
		{2u, TEXT("hyssop"), 0, 10},
		{3u, TEXT("Amaranth"), 3, 10},
		{5u, TEXT("Yellow Taper"), 0, 0},
	};
}

static TArray<uint32> AcComponentViewIds(EFilter Filter, ESort Sort)
{
	TArray<FEntry> Entries = AcComponentViewSample();
	AcMagicComponentView::Arrange(Entries, Filter, Sort);
	TArray<uint32> Ids;
	for (const FEntry& Entry : Entries)
	{
		Ids.Add(Entry.Id);
	}
	return Ids;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicComponentViewArrangeTest,
	"Mattekar.UI.Magic.Components.FilterAndSort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicComponentViewArrangeTest::RunTest(const FString& Parameters)
{
	TestEqual(TEXT("All, by name (case ignored)"), AcComponentViewIds(EFilter::All, ESort::Name),
		TArray<uint32>({3u, 2u, 1u, 4u, 5u}));
	TestEqual(TEXT("In inventory keeps what is carried"), AcComponentViewIds(EFilter::Carried, ESort::Name),
		TArray<uint32>({3u, 1u, 4u}));
	TestEqual(TEXT("Desired keeps an amount over 0"), AcComponentViewIds(EFilter::Desired, ESort::Name),
		TArray<uint32>({3u, 2u, 1u}));
	TestEqual(TEXT("most desired first, ties by name"), AcComponentViewIds(EFilter::All, ESort::Desired),
		TArray<uint32>({3u, 2u, 1u, 4u, 5u}));
	TestEqual(TEXT("most carried first, ties by name"), AcComponentViewIds(EFilter::All, ESort::Carried),
		TArray<uint32>({1u, 4u, 3u, 2u, 5u}));
	TestEqual(TEXT("a filter and a sort combine"), AcComponentViewIds(EFilter::Desired, ESort::Carried),
		TArray<uint32>({1u, 3u, 2u}));

	TArray<FEntry> None;
	AcMagicComponentView::Arrange(None, EFilter::Carried, ESort::Desired);
	TestTrue(TEXT("nothing to arrange"), None.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMagicComponentViewOptionsTest,
	"Mattekar.UI.Magic.Components.SavedOptions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMagicComponentViewOptionsTest::RunTest(const FString& Parameters)
{
	for (const EFilter Filter : {EFilter::All, EFilter::Carried, EFilter::Desired})
	{
		TestTrue(TEXT("a filter reads back"),
			AcMagicComponentView::ParseFilter(AcMagicComponentView::FilterValue(Filter)) == Filter);
	}
	for (const ESort Sort : {ESort::Name, ESort::Carried, ESort::Desired})
	{
		TestTrue(TEXT("a sort reads back"), AcMagicComponentView::ParseSort(AcMagicComponentView::SortValue(Sort)) == Sort);
	}
	TestTrue(TEXT("the default filter saves as no option"), AcMagicComponentView::FilterValue(EFilter::All).IsEmpty());
	TestTrue(TEXT("the default sort saves as no option"), AcMagicComponentView::SortValue(ESort::Name).IsEmpty());
	TestTrue(TEXT("case is ignored"), AcMagicComponentView::ParseFilter(TEXT("Desired")) == EFilter::Desired);
	TestTrue(TEXT("a later build's filter is All"), AcMagicComponentView::ParseFilter(TEXT("favorites")) == EFilter::All);
	TestTrue(TEXT("a later build's sort is by name"), AcMagicComponentView::ParseSort(TEXT("burden")) == ESort::Name);
	return true;
}

#endif
