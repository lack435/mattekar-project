#include "AcUiHudSnap.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiHudZones.h"

#include "Misc/AutomationTest.h"

// ADR 0046 section 5 (P5-2, #2304): Edit HUD's snapping and overlap rules, pure. A frame takes a viewport margin,
// a neighbour's edge or centre, or its home zone within 8 units, else the 8-unit grid; an edge beats the grid;
// nothing past the threshold pulls it; the bypass leaves it where the pointer put it. Two frames overlap when
// they share more than a unit both ways, never the link status dot in the radar's corner.

namespace AcUiHudSnapTests
{
	/** A HUD element with no zone (a mod's panel): no home to snap to. */
	const FName GLoose(TEXT("Mod.SnapTest"));

	FString Describe(const FAcUiHudSnapResult& Result)
	{
		return FString::Printf(TEXT("(%.2f, %.2f) x=%s y=%s"), Result.TopLeft.X, Result.TopLeft.Y,
			AcUiHudSnap::GetTargetName(Result.X), AcUiHudSnap::GetTargetName(Result.Y));
	}

	bool Is(const FAcUiHudSnapResult& Result, const FVector2D& TopLeft, EAcUiHudSnapTarget X, EAcUiHudSnapTarget Y)
	{
		return Result.TopLeft.Equals(TopLeft, 0.001) && Result.X == X && Result.Y == Y;
	}
}

// 1080p at UI Scale 1.0: the margins (24 in), a neighbour's edge (abutting) and the grid, and the home zone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapAt1080Test,
	"Mattekar.UI.HudSnap.SnapsAt1920x1080",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapAt1080Test::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHudSnapTests;
	using EAcUiHudSnapTarget::Grid;
	using EAcUiHudSnapTarget::Margin;
	using EAcUiHudSnapTarget::Neighbour;
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Size(200.0, 100.0);
	FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, FVector2D(27.0, 501.0), Size, View, {}, false);
	TestTrue(FString::Printf(TEXT("3 off the left margin: on it, the top on the grid, %s"), *Describe(Result)),
		Is(Result, FVector2D(24.0, 504.0), Margin, Grid));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(1701.0, 1080.0 - 24.0 - 100.0 - 6.0), Size, View, {}, false);
	TestTrue(FString::Printf(TEXT("the right and bottom edges take the far margins, %s"), *Describe(Result)),
		Is(Result, FVector2D(1696.0, 956.0), Margin, Margin));

	const FAcUiHudSnapFrame Other{TEXT("Mod.Other"), FBox2D(FVector2D(600.0, 300.0), FVector2D(900.0, 400.0))};
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(905.0, 306.0), Size, View, {Other}, false);
	TestTrue(FString::Printf(TEXT("beside a neighbour: abutting its right edge, its top aligned, %s"), *Describe(Result)),
		Is(Result, FVector2D(900.0, 300.0), Neighbour, Neighbour));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(653.0, 600.0), Size, View, {Other}, false);
	TestTrue(FString::Printf(TEXT("centred under it, %s"), *Describe(Result)),
		Is(Result, FVector2D(650.0, 600.0), Neighbour, Grid));
	const FAcUiHudSnapFrame Self{GLoose, FBox2D(FVector2D(200.0, 700.0), FVector2D(400.0, 800.0))};
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(203.0, 701.0), Size, View, {Self}, false);
	TestTrue(FString::Printf(TEXT("never to its own frame, %s"), *Describe(Result)), Is(Result, FVector2D(200.0, 704.0), Grid, Grid));

	// Home: the vitals at their zone's place, from a drop 5 right and 6 up of it.
	const FVector2D VitalsSize(260.0, 131.9);
	FVector2D Home;
	if (!TestTrue(TEXT("the vitals have a home"), AcUiHudSnap::FindHomeTopLeft(TEXT("Vitals"), VitalsSize, View, Home)))
	{
		return false;
	}
	FAcUiHudZoneSlot Slot;
	AcUiHudZones::FindSlot(TEXT("Vitals"), View, Slot);
	TestTrue(TEXT("home is where the zone places the frame"),
		Home.Equals(AcUiHudZones::PlaceFrame(Slot, VitalsSize, View).Min, 0.001));
	Result = AcUiHudSnap::Snap(TEXT("Vitals"), Home + FVector2D(5.0, -6.0), VitalsSize, View, {}, false);
	TestTrue(FString::Printf(TEXT("a drop in reach goes home, %s"), *Describe(Result)), Result.IsHome() &&
		Result.TopLeft.Equals(Home, 0.001));
	// The menu bar's home beats the margins it also sits on.
	FVector2D MenuHome;
	AcUiHudSnap::FindHomeTopLeft(TEXT("MenuBar"), FVector2D(309.0, 40.0), View, MenuHome);
	Result = AcUiHudSnap::Snap(TEXT("MenuBar"), MenuHome + FVector2D(-4.0, 3.0), FVector2D(309.0, 40.0), View, {}, false);
	TestTrue(FString::Printf(TEXT("the menu bar goes home at the corner, %s"), *Describe(Result)), Result.IsHome() &&
		Result.TopLeft.Equals(FVector2D(1920.0 - 24.0 - 309.0, 1080.0 - 24.0 - 40.0), 0.001));
	return true;
}

// 1280x720 at UI Scale 1.25 is a 1024x576 canvas: the same rules in its layout units, the home zones placed for it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapAt720ScaledTest,
	"Mattekar.UI.HudSnap.SnapsAt1280x720UiScale125",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapAt720ScaledTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHudSnapTests;
	const FVector2D View = FVector2D(1280.0, 720.0) / 1.25;
	TestTrue(TEXT("the canvas is 1024x576 units"), View.Equals(FVector2D(1024.0, 576.0), 0.001));
	const FVector2D Size(203.0, 60.0);
	FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, FVector2D(801.0, 489.0), Size, View, {}, false);
	TestTrue(FString::Printf(TEXT("its right edge on the right margin, its bottom on the bottom one, %s"), *Describe(Result)),
		Is(Result, FVector2D(1024.0 - 24.0 - 203.0, 576.0 - 24.0 - 60.0), EAcUiHudSnapTarget::Margin,
			EAcUiHudSnapTarget::Margin));
	const FVector2D MenuSize(309.0, 40.0);
	FVector2D Home;
	AcUiHudSnap::FindHomeTopLeft(TEXT("MenuBar"), MenuSize, View, Home);
	TestTrue(FString::Printf(TEXT("the menu bar's home is its corner of this canvas (%s)"), *Home.ToString()),
		Home.Equals(FVector2D(1024.0 - 24.0 - 309.0, 576.0 - 24.0 - 40.0), 0.001));
	Result = AcUiHudSnap::Snap(TEXT("MenuBar"), Home + FVector2D(6.0, -7.0), MenuSize, View, {}, false);
	TestTrue(FString::Printf(TEXT("a drop in reach goes home, %s"), *Describe(Result)), Result.IsHome() &&
		Result.TopLeft.Equals(Home, 0.001));
	// The chat lifts above the combat cluster on this canvas (the narrow rule): its home follows.
	FVector2D ChatHome;
	FBox2D ChatZone;
	AcUiHudSnap::FindHomeTopLeft(TEXT("Chat"), FVector2D(430.0, 250.0), View, ChatHome);
	AcUiHudZones::FindReservedRect(TEXT("Chat"), View, ChatZone);
	TestTrue(TEXT("the chat is lifted here"), AcUiHudZones::IsChatLifted(View));
	TestTrue(TEXT("and its home is its lifted zone"), ChatHome.Equals(ChatZone.Min, 0.001));
	return true;
}

// Past the threshold nothing pulls: 9 units from a margin, a neighbour or home, the frame takes the grid.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapThresholdTest,
	"Mattekar.UI.HudSnap.NoSnapPastTheThreshold",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapThresholdTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHudSnapTests;
	using EAcUiHudSnapTarget::Grid;
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Size(200.0, 100.0);
	FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, FVector2D(33.0, 500.0), Size, View, {}, false);
	TestTrue(FString::Printf(TEXT("9 from the margin: the grid, %s"), *Describe(Result)), Is(Result, FVector2D(32.0, 504.0), Grid, Grid));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(32.0, 500.0), Size, View, {}, false);
	TestTrue(FString::Printf(TEXT("8 from it: the margin (the threshold is inclusive), %s"), *Describe(Result)),
		Result.X == EAcUiHudSnapTarget::Margin && FMath::IsNearlyEqual(Result.TopLeft.X, 24.0));
	const FAcUiHudSnapFrame Other{TEXT("Mod.Other"), FBox2D(FVector2D(600.0, 300.0), FVector2D(900.0, 400.0))};
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(909.0, 709.0), Size, View, {Other}, false);
	TestTrue(FString::Printf(TEXT("9 from the neighbour's edge: the grid, %s"), *Describe(Result)),
		Is(Result, FVector2D(912.0, 712.0), Grid, Grid));
	FVector2D Home;
	AcUiHudSnap::FindHomeTopLeft(TEXT("Radar"), FVector2D(280.0, 304.0), View, Home);
	Result = AcUiHudSnap::Snap(TEXT("Radar"), Home + FVector2D(-9.0, 0.0), FVector2D(280.0, 304.0), View, {}, false);
	TestFalse(FString::Printf(TEXT("9 from home on one axis: not home, %s"), *Describe(Result)), Result.IsHome());
	return true;
}

// An edge in reach beats a nearer grid line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapEdgeBeatsGridTest,
	"Mattekar.UI.HudSnap.EdgeBeatsGrid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapEdgeBeatsGridTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHudSnapTests;
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Size(200.0, 100.0);
	FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, FVector2D(29.0, 500.0), Size, View, {}, false);
	TestTrue(FString::Printf(TEXT("5 from the margin, 3 from the grid line at 32: the margin, %s"), *Describe(Result)),
		Result.X == EAcUiHudSnapTarget::Margin && FMath::IsNearlyEqual(Result.TopLeft.X, 24.0));
	const FAcUiHudSnapFrame Other{TEXT("Mod.Other"), FBox2D(FVector2D(603.0, 300.0), FVector2D(903.0, 400.0))};
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(898.0, 650.0), Size, View, {Other}, false);
	TestTrue(FString::Printf(TEXT("5 from a neighbour's edge, 2 from the grid line at 896: the edge, %s"), *Describe(Result)),
		Result.X == EAcUiHudSnapTarget::Neighbour && FMath::IsNearlyEqual(Result.TopLeft.X, 903.0));
	return true;
}

// The bypass (Alt) leaves the frame where the pointer put it, kept inside the canvas.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapBypassTest,
	"Mattekar.UI.HudSnap.BypassModifier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapBypassTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHudSnapTests;
	using EAcUiHudSnapTarget::None;
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Size(200.0, 100.0);
	FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, FVector2D(27.0, 501.0), Size, View, {}, true);
	TestTrue(FString::Printf(TEXT("bypassed: exactly where it was put, %s"), *Describe(Result)), Is(Result, FVector2D(27.0, 501.0), None, None));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(-50.0, 2000.0), Size, View, {}, true);
	TestTrue(FString::Printf(TEXT("but inside the canvas, %s"), *Describe(Result)), Is(Result, FVector2D(0.0, 980.0), None, None));
	FVector2D Home;
	AcUiHudSnap::FindHomeTopLeft(TEXT("Vitals"), FVector2D(260.0, 131.9), View, Home);
	Result = AcUiHudSnap::Snap(TEXT("Vitals"), Home + FVector2D(2.0, 2.0), FVector2D(260.0, 131.9), View, {}, true);
	TestFalse(FString::Printf(TEXT("and not home, %s"), *Describe(Result)), Result.IsHome());
	return true;
}

// #2316: the player's grid size. At each of 4, 8, 16 and 32 a frame with no edge in reach takes that grid; Off leaves
// it where the pointer put it; at every size, Off included, the margins and a neighbour still pull within 8 (the
// threshold does not follow the grid), and the bypass still skips it all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapGridSizesTest,
	"Mattekar.UI.HudSnap.GridSizes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapGridSizesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiHudSnapTests;
	using EAcUiHudSnapTarget::Grid;
	using EAcUiHudSnapTarget::Margin;
	using EAcUiHudSnapTarget::Neighbour;
	using EAcUiHudSnapTarget::None;
	const FVector2D View(1920.0, 1080.0);
	const FVector2D Size(200.0, 100.0);
	const FVector2D Loose(1003.0, 507.0);
	struct FCase
	{
		int32 Grid;
		FVector2D Expected;
	};
	for (const FCase& Case : {FCase{4, FVector2D(1004.0, 508.0)}, FCase{8, FVector2D(1000.0, 504.0)},
		FCase{16, FVector2D(1008.0, 512.0)}, FCase{32, FVector2D(992.0, 512.0)}})
	{
		const FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, Loose, Size, View, {}, false, Case.Grid);
		TestTrue(FString::Printf(TEXT("grid %d: on it, %s"), Case.Grid, *Describe(Result)), Is(Result, Case.Expected, Grid, Grid));
	}
	FAcUiHudSnapResult Result = AcUiHudSnap::Snap(GLoose, Loose, Size, View, {}, false, 0);
	TestTrue(FString::Printf(TEXT("Off: where the pointer put it, %s"), *Describe(Result)), Is(Result, Loose, None, None));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(27.0, 501.0), Size, View, {}, false, 0);
	TestTrue(FString::Printf(TEXT("Off still takes the margin, %s"), *Describe(Result)), Is(Result, FVector2D(24.0, 501.0), Margin, None));
	const FAcUiHudSnapFrame Other{TEXT("Mod.Other"), FBox2D(FVector2D(600.0, 300.0), FVector2D(900.0, 400.0))};
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(905.0, 306.0), Size, View, {Other}, false, 0);
	TestTrue(FString::Printf(TEXT("and a neighbour's edges, %s"), *Describe(Result)), Is(Result, FVector2D(900.0, 300.0), Neighbour, Neighbour));
	FVector2D Home;
	AcUiHudSnap::FindHomeTopLeft(TEXT("Vitals"), FVector2D(260.0, 131.9), View, Home);
	Result = AcUiHudSnap::Snap(TEXT("Vitals"), Home + FVector2D(5.0, -6.0), FVector2D(260.0, 131.9), View, {}, false, 0);
	TestTrue(FString::Printf(TEXT("and its home, %s"), *Describe(Result)), Result.IsHome());
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(27.0, 501.0), Size, View, {}, false, 32);
	TestTrue(FString::Printf(TEXT("at 32 the margin still pulls from 3 away, the other axis on the grid, %s"), *Describe(Result)),
		Is(Result, FVector2D(24.0, 512.0), Margin, Grid));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(40.0, 501.0), Size, View, {}, false, 32);
	TestTrue(FString::Printf(TEXT("but not from 16 away: the threshold stays 8, %s"), *Describe(Result)),
		Is(Result, FVector2D(32.0, 512.0), Grid, Grid));
	Result = AcUiHudSnap::Snap(GLoose, FVector2D(27.0, 501.0), Size, View, {}, true, 16);
	TestTrue(FString::Printf(TEXT("the bypass skips the grid too, %s"), *Describe(Result)), Is(Result, FVector2D(27.0, 501.0), None, None));
	for (const int32 Valid : {0, 4, 8, 16, 32})
	{
		TestTrue(FString::Printf(TEXT("%d is a grid size"), Valid), AcUiHudSnap::IsGridSize(Valid));
	}
	TestFalse(TEXT("7 is not"), AcUiHudSnap::IsGridSize(7));
	return true;
}

// Overlap: shared area both ways counts, abutting does not, nor the link status dot in the radar's corner. The
// #2245 case: a saved item shortcuts bar over the menu bar flags both, and nothing else.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiHudSnapOverlapTest,
	"Mattekar.UI.HudSnap.OverlapFlag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiHudSnapOverlapTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcUiHudSnapFrame First{TEXT("Mod.A"), FBox2D(FVector2D(0.0, 0.0), FVector2D(100.0, 100.0))};
	const FAcUiHudSnapFrame Abutting{TEXT("Mod.B"), FBox2D(FVector2D(100.0, 0.0), FVector2D(200.0, 100.0))};
	const FAcUiHudSnapFrame Over{TEXT("Mod.C"), FBox2D(FVector2D(50.0, 50.0), FVector2D(150.0, 150.0))};
	TestFalse(TEXT("abutting frames do not overlap"), AcUiHudSnap::AreOverlapping(First, Abutting));
	TestTrue(TEXT("frames sharing area do"), AcUiHudSnap::AreOverlapping(First, Over));
	TestTrue(TEXT("both ways"), AcUiHudSnap::AreOverlapping(Over, First));

	const FVector2D View(1920.0, 1080.0);
	TArray<FAcUiHudSnapFrame> Frames;
	for (const TCHAR* Id : {TEXT("Vitals"), TEXT("Radar"), TEXT("LinkStatus"), TEXT("ActionBar"), TEXT("MenuBar")})
	{
		FAcUiHudSnapFrame Frame;
		Frame.Id = Id;
		AcUiHudZones::FindReservedRect(Frame.Id, View, Frame.Rect);
		Frames.Add(Frame);
	}
	TestEqual(TEXT("the default zones overlap nowhere (the link status dot sits in the radar by design)"),
		AcUiHudSnap::FindOverlapping(Frames).Num(), 0);
	// A saved centre anchor over the bottom-right corner, as #2245's player had it.
	FBox2D MenuBar;
	AcUiHudZones::FindReservedRect(TEXT("MenuBar"), View, MenuBar);
	const FVector2D ShortcutsSize(362.0, 84.8);
	const FVector2D Centre = MenuBar.GetCenter() + FVector2D(-60.0, -20.0);
	Frames.Add({TEXT("ItemShortcuts"), FBox2D(Centre - ShortcutsSize * 0.5, Centre + ShortcutsSize * 0.5)});
	const TArray<FName> Overlapping = AcUiHudSnap::FindOverlapping(Frames);
	TestTrue(FString::Printf(TEXT("the bar over the menu bar flags both (%d flagged)"), Overlapping.Num()),
		Overlapping.Num() == 2 && Overlapping.Contains(FName(TEXT("ItemShortcuts"))) && Overlapping.Contains(FName(TEXT("MenuBar"))));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
