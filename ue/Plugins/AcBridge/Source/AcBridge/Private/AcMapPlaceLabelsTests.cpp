#include "AcMapPlaceLabels.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

// ADR 0026: which locations the world map names at a zoom, and how it fades a name in over the last zoom step.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapPlaceLabelLevelsTest,
	"Mattekar.UI.Map.PlaceLabels.Levels",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapPlaceLabelLevelsTest::RunTest(const FString&)
{
	using namespace AcMapPlaceLabels;
	TestEqual(TEXT("a town is named from a region's scale in"), MaximumLabelLevel(TEXT("city"), EAcMapPoiOrigin::Canonical), 6);
	TestEqual(TEXT("a dungeon only close in"), MaximumLabelLevel(TEXT("dungeon"), EAcMapPoiOrigin::Canonical), 2);
	TestEqual(TEXT("a seen portal closer than a town's portal hub"),
		MaximumLabelLevel(TEXT("portal_hub"), EAcMapPoiOrigin::Seen), 1);
	TestEqual(TEXT("a vendor only closest"), MaximumLabelLevel(TEXT("vendor"), EAcMapPoiOrigin::Seen), 0);
	TestEqual(TEXT("a region is a name already"), MaximumLabelLevel(TEXT("region"), EAcMapPoiOrigin::Canonical),
		static_cast<int32>(INDEX_NONE));
	TestEqual(TEXT("whole at its level"), LabelAlpha(6, 6.0), 1.0f);
	TestEqual(TEXT("whole closer in"), LabelAlpha(2, -1.0), 1.0f);
	TestEqual(TEXT("half way through the step out"), LabelAlpha(6, 6.5), 0.5f);
	TestEqual(TEXT("gone a step further out"), LabelAlpha(6, 7.0), 0.0f);
	TestEqual(TEXT("never for an unnamed kind"), LabelAlpha(INDEX_NONE, 0.0), 0.0f);
	TestTrue(TEXT("a town's name wins over a dungeon's"),
		LabelPriority(TEXT("city"), EAcMapPoiOrigin::Canonical) < LabelPriority(TEXT("dungeon"), EAcMapPoiOrigin::Canonical));
	TestTrue(TEXT("a town's portal hub wins over a seen portal"),
		LabelPriority(TEXT("portal_hub"), EAcMapPoiOrigin::Canonical) < LabelPriority(TEXT("portal_hub"), EAcMapPoiOrigin::Seen));
	return true;
}

static AcMapPlaceLabels::FCandidate Candidate(int32 Index, double X, double Y, int32 Priority, bool bEmphasized = false)
{
	AcMapPlaceLabels::FCandidate Result;
	Result.Index = Index;
	Result.Anchor = FVector2D(X, Y);
	Result.IconHalf = 6.0;
	Result.TextSize = FVector2D(60.0, 12.0);
	Result.Priority = Priority;
	Result.bEmphasized = bEmphasized;
	return Result;
}

static const AcMapPlaceLabels::FPlacement* FindPlacement(const TArray<AcMapPlaceLabels::FPlacement>& Placements, int32 Index)
{
	return Placements.FindByPredicate([Index](const AcMapPlaceLabels::FPlacement& Placement) { return Placement.Index == Index; });
}

// ADR 0026: names go beside their symbols, the more important first; one that would cover another name or another
// location's symbol, or leave the map, moves to the other side or is left out.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcMapPlaceLabelLayoutTest,
	"Mattekar.UI.Map.PlaceLabels.Layout",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcMapPlaceLabelLayoutTest::RunTest(const FString&)
{
	using namespace AcMapPlaceLabels;
	const FVector2D Surface(400.0, 300.0);
	TArray<FPlacement> Placements;

	// Alone, a name goes to the right of its symbol, centred on it.
	Place({Candidate(0, 100.0, 100.0, 0)}, {}, Surface, Placements);
	if (TestEqual(TEXT("one name placed"), Placements.Num(), 1))
	{
		TestEqual(TEXT("right of its symbol"), Placements[0].Position, FVector2D(109.0, 94.0));
	}

	// Two towns side by side: the first named keeps the right, the second's right would cover it, so it goes left.
	Place({Candidate(0, 100.0, 100.0, 0), Candidate(1, 140.0, 100.0, 5)}, {}, Surface, Placements);
	const FPlacement* Town = FindPlacement(Placements, 0);
	const FPlacement* Dungeon = FindPlacement(Placements, 1);
	TestTrue(TEXT("the town keeps the right"), Town && Town->Position.X > 100.0);
	TestTrue(TEXT("the dungeon's name is left out where both sides are taken"), Dungeon == nullptr);

	// The less important is left out when both its sides are taken; the more important is named first whatever the order.
	Place({Candidate(1, 140.0, 100.0, 5), Candidate(0, 100.0, 100.0, 0)}, {}, Surface, Placements);
	TestNotNull(TEXT("the town is still named when listed second"), FindPlacement(Placements, 0));

	// A hovered location is named first, over a town.
	Place({Candidate(0, 100.0, 100.0, 0), Candidate(1, 140.0, 100.0, 5, true)}, {}, Surface, Placements);
	TestNotNull(TEXT("the hovered dungeon is named"), FindPlacement(Placements, 1));

	// Another town's symbol to the right: the name goes left.
	const FBox2D Symbol(FVector2D(150.0, 90.0), FVector2D(162.0, 102.0));
	Place({Candidate(0, 100.0, 100.0, 0)}, {{Symbol, 0}}, Surface, Placements);
	if (TestEqual(TEXT("one name placed beside a symbol"), Placements.Num(), 1))
	{
		TestEqual(TEXT("left of its symbol"), Placements[0].Position, FVector2D(31.0, 94.0));
	}
	// A vendor's purse there: a town's name ranks before it and covers it; a vendor's name does not cover a town's.
	Place({Candidate(0, 100.0, 100.0, 0)}, {{Symbol, 9}}, Surface, Placements);
	TestTrue(TEXT("a town's name covers a vendor's purse"),
		Placements.Num() == 1 && Placements[0].Position == FVector2D(109.0, 94.0));
	Place({Candidate(0, 100.0, 100.0, 9)}, {{Symbol, 0}}, Surface, Placements);
	TestTrue(TEXT("a vendor's name steps round a town"), Placements.Num() == 1 && Placements[0].Position.X < 100.0);
	// The player's arrow and a region's name are never covered, by any name.
	Place({Candidate(0, 100.0, 100.0, 0)}, {{Symbol, FObstacle::AlwaysClear}}, Surface, Placements);
	TestTrue(TEXT("a town's name steps round the arrow"), Placements.Num() == 1 && Placements[0].Position.X < 100.0);

	// At the map's right edge the name goes left; with no room either side it is left out.
	Place({Candidate(0, 380.0, 100.0, 0)}, {}, Surface, Placements);
	TestTrue(TEXT("left at the right edge"), Placements.Num() == 1 && Placements[0].Position.X < 380.0);
	Place({Candidate(0, 380.0, 100.0, 0)}, {{FBox2D(FVector2D(320.0, 95.0), FVector2D(330.0, 105.0)), 0}}, Surface,
		Placements);
	TestEqual(TEXT("no room either side"), Placements.Num(), 0);
	return true;
}

#endif
