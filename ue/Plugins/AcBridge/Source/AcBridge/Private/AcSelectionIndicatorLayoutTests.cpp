#include "AcSelectionIndicatorLayout.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

namespace AcSelectionIndicatorLayoutTestPrivate
{
	const FVector2f Screen(800.0f, 600.0f);
	const FVector2f Marker(12.0f, 12.0f);
	constexpr float Margin = 8.0f;

	bool NearlyEqual(const FVector2f& A, const FVector2f& B)
	{
		return A.Equals(B, 0.01f);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSelectionIndicatorCornersTest,
	"AcBridge.SelectionIndicator.Corners", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcSelectionIndicatorCornersTest::RunTest(const FString& Parameters)
{
	using namespace AcSelectionIndicatorLayoutTestPrivate;
	using AcSelectionIndicatorLayout::FCorners;
	using AcSelectionIndicatorLayout::PlaceCorners;

	const FCorners Inside = PlaceCorners(FBox2f(FVector2f(100, 100), FVector2f(200, 180)), Marker, Screen, Margin);
	TestTrue(TEXT("markers sit just outside the rect corners"),
		NearlyEqual(Inside.TopLeft, FVector2f(88, 88)) && NearlyEqual(Inside.TopRight, FVector2f(200, 88)) &&
		NearlyEqual(Inside.BottomLeft, FVector2f(88, 180)) && NearlyEqual(Inside.BottomRight, FVector2f(200, 180)));

	const FCorners LeftEdge = PlaceCorners(FBox2f(FVector2f(-50, 100), FVector2f(30, 180)), Marker, Screen, Margin);
	TestTrue(TEXT("a target past the left edge pins its left markers to the margin"),
		NearlyEqual(LeftEdge.TopLeft, FVector2f(8, 88)) && NearlyEqual(LeftEdge.TopRight, FVector2f(30, 88)));

	const FCorners Beyond = PlaceCorners(FBox2f(FVector2f(790, 560), FVector2f(900, 700)), Marker, Screen, Margin);
	TestTrue(TEXT("a target past the lower-right corner keeps both columns and rows on screen"),
		NearlyEqual(Beyond.TopLeft, FVector2f(768, 548)) && NearlyEqual(Beyond.BottomRight, FVector2f(780, 580)));

	const FCorners Distant = PlaceCorners(FBox2f(FVector2f(400, 300), FVector2f(400, 300)), Marker, Screen, Margin);
	TestTrue(TEXT("a point-sized target closes the markers into touching corners"),
		NearlyEqual(Distant.TopLeft, FVector2f(388, 288)) && NearlyEqual(Distant.BottomRight, FVector2f(400, 300)));

	FVector2f Directions[4];
	const float Diagonal = UE_INV_SQRT_2;
	AcSelectionIndicatorLayout::PointCornersInward(Inside, Marker, Directions);
	TestTrue(TEXT("markers point at the middle of the box"),
		NearlyEqual(Directions[0], FVector2f(0.7727f, 0.6348f)) &&
		NearlyEqual(Directions[3], FVector2f(-0.7727f, -0.6348f)));
	AcSelectionIndicatorLayout::PointCornersInward(Distant, Marker, Directions);
	TestTrue(TEXT("touching markers still point inward"),
		NearlyEqual(Directions[1], FVector2f(-Diagonal, Diagonal)) &&
		NearlyEqual(Directions[2], FVector2f(Diagonal, -Diagonal)));
	AcSelectionIndicatorLayout::PointCornersInward(LeftEdge, Marker, Directions);
	TestTrue(TEXT("markers pinned to an edge still point into the box"),
		Directions[0].X > 0.0f && Directions[0].Y > 0.0f && Directions[1].X < 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSelectionIndicatorArrowTest,
	"AcBridge.SelectionIndicator.OffscreenArrow", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcSelectionIndicatorArrowTest::RunTest(const FString& Parameters)
{
	using namespace AcSelectionIndicatorLayoutTestPrivate;
	using AcSelectionIndicatorLayout::OffscreenAngleDegrees;
	using AcSelectionIndicatorLayout::PlaceArrow;
	const FVector2f Arrow(22.0f, 22.0f);

	TestTrue(TEXT("up rides the top edge"), NearlyEqual(PlaceArrow(0.0f, Arrow, Screen, Margin), FVector2f(400, 19)));
	TestTrue(TEXT("right rides the right edge"), NearlyEqual(PlaceArrow(90.0f, Arrow, Screen, Margin), FVector2f(781, 300)));
	TestTrue(TEXT("down rides the bottom edge"), NearlyEqual(PlaceArrow(180.0f, Arrow, Screen, Margin), FVector2f(400, 581)));
	TestTrue(TEXT("left rides the left edge"), NearlyEqual(PlaceArrow(270.0f, Arrow, Screen, Margin), FVector2f(19, 300)));
	TestTrue(TEXT("a diagonal meets the nearer (top) edge of a wide screen"),
		NearlyEqual(PlaceArrow(45.0f, Arrow, Screen, Margin), FVector2f(681, 19)));

	TestTrue(TEXT("above the view center is 0"), FMath::IsNearlyEqual(OffscreenAngleDegrees(0.0, 5.0, 10.0), 0.0f));
	TestTrue(TEXT("right of the view center is 90"), FMath::IsNearlyEqual(OffscreenAngleDegrees(5.0, 0.0, 10.0), 90.0f));
	TestTrue(TEXT("below-left is 225"), FMath::IsNearlyEqual(OffscreenAngleDegrees(-5.0, -5.0, 10.0), 225.0f, 0.01f));
	TestTrue(TEXT("behind and right points right"), FMath::IsNearlyEqual(OffscreenAngleDegrees(3.0, 9.0, -10.0), 90.0f));
	TestTrue(TEXT("behind and left points left"), FMath::IsNearlyEqual(OffscreenAngleDegrees(-3.0, 9.0, -10.0), 270.0f));

	const FVector2f RetailArrow(24.0f, 24.0f);
	const AcSelectionIndicatorLayout::FRetailArrow Top = AcSelectionIndicatorLayout::PlaceRetailArrow(
		0.0f, RetailArrow, Screen);
	TestEqual(TEXT("retail selects the north sprite"), Top.Image, 6u);
	TestTrue(TEXT("retail centers 24 physical pixels on the top edge"),
		NearlyEqual(Top.TopLeft, FVector2f(388, 8)));
	TestEqual(TEXT("retail keeps north until 23 degrees"),
		AcSelectionIndicatorLayout::PlaceRetailArrow(22.9f, RetailArrow, Screen).Image, 6u);
	TestEqual(TEXT("retail changes to northeast at 23 degrees"),
		AcSelectionIndicatorLayout::PlaceRetailArrow(23.0f, RetailArrow, Screen).Image, 7u);
	const AcSelectionIndicatorLayout::FRetailArrow PastDiagonal = AcSelectionIndicatorLayout::PlaceRetailArrow(
		46.0f, RetailArrow, Screen);
	TestEqual(TEXT("the art stays northeast beyond the edge transition"), PastDiagonal.Image, 7u);
	TestTrue(TEXT("retail switches edges at 45 degrees even on a wide viewport"),
		NearlyEqual(PastDiagonal.TopLeft, FVector2f(768, 8)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSelectionIndicatorLockBracketsTest,
	"AcBridge.SelectionIndicator.LockBrackets", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcSelectionIndicatorLockBracketsTest::RunTest(const FString&)
{
	using namespace AcSelectionIndicatorLayout;
	const FVector2f Marker(12.0f, 12.0f);
	const FCorners Near = PlaceCorners(FBox2f(FVector2f(300, 200), FVector2f(500, 400)), Marker, FVector2f(800, 600), 8.0f);
	const FBox2f Open = PlaceLockBrackets(Near, Marker, 0.0f);
	const FBox2f Half = PlaceLockBrackets(Near, Marker, 0.5f);
	const FBox2f Closed = PlaceLockBrackets(Near, Marker, 1.0f);
	TestTrue(TEXT("they start where the markers are"), Open.Min.Equals(Near.TopLeft) && Open.Max.Equals(Near.BottomRight + Marker));
	TestTrue(TEXT("and close in evenly"), Open.IsInside(Half) && Half.IsInside(Closed) &&
		Closed.GetCenter().Equals(Open.GetCenter(), 0.01f));
	const FCorners Far = PlaceCorners(FBox2f(FVector2f(400, 300), FVector2f(401, 301)), Marker, FVector2f(800, 600), 8.0f);
	const FVector2f Smallest = PlaceLockBrackets(Far, Marker, 1.0f).GetSize();
	TestTrue(TEXT("a far target's do not touch"), Smallest.X > 18.0f && Smallest.Y > 18.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSelectionIndicatorRetailTintTest,
	"AcBridge.SelectionIndicator.RetailTint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FAcSelectionIndicatorRetailTintTest::RunTest(const FString&)
{
	const FLinearColor RadarTint(1.0f, 1.0f, 0.5f, 0.75f);
	TestEqual(TEXT("Yellow NPC tint truncates the encoded blue byte"),
		AcSelectionIndicatorLayout::TintRetailPixel(FColor(255, 255, 129), RadarTint), FColor(255, 255, 64));
	TestEqual(TEXT("Dark texels use the same multiplier and retain coverage"),
		AcSelectionIndicatorLayout::TintRetailPixel(FColor(31, 31, 31, 46), RadarTint), FColor(31, 31, 15, 46));
	TestEqual(TEXT("Cyan tint leaves green and blue unchanged"),
		AcSelectionIndicatorLayout::TintRetailPixel(FColor(125, 180, 252), FLinearColor(0, 1, 1)),
		FColor(0, 180, 252));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
