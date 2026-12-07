#include "Kit/AcUiColorWheel.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Kit/SAcUiColorWheel.h"

#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Layout/Geometry.h"
#include "Misc/AutomationTest.h"

// ADR 0046 P3-27c kit: the colour wheel's HSV mapping round-trips every opaque colour it is given, and a
// press on its disc or strip picks the colour under the pointer, follows the pointer while held and
// commits on release, holding no capture after it.

struct FAcUiColorWheelTestAccess
{
	static TSharedPtr<SAcUiColorWheel> Slate(UAcUiColorWheel& Wheel)
	{
		Wheel.TakeWidget();
		return Wheel.MyWheel;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitColorWheelMappingTest,
	"Mattekar.UI.Kit.ColorWheel.Mapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitColorWheelMappingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	// Every channel level through each channel, and mixes, come back exactly.
	int32 Mismatches = 0;
	for (int32 Level = 0; Level < 256; Level += 5)
	{
		for (const FColor& Color : {FColor(Level, 0, 0), FColor(0, Level, 0), FColor(0, 0, Level), FColor(Level, Level, Level),
			FColor(Level, 255 - Level, 128), FColor(17, Level, 200)})
		{
			Mismatches += UAcUiColorWheel::ColorFromHsv(UAcUiColorWheel::HsvFromColor(Color)) == Color ? 0 : 1;
		}
	}
	TestEqual(TEXT("colours round-trip through HSV"), Mismatches, 0);
	// Retail's colours too.
	for (const FColor& Color : {FColor(0x80, 0xff, 0x7f), FColor(0xff, 0xff, 0x3f), FColor(0x3f, 0xbf, 0xff), FColor(0xee, 0x92, 0x1e)})
	{
		TestTrue(FString::Printf(TEXT("#%02x%02x%02x round-trips"), Color.R, Color.G, Color.B),
			UAcUiColorWheel::ColorFromHsv(UAcUiColorWheel::HsvFromColor(Color)) == Color);
	}
	// The disc: red to the right, hue turning with y down (the engine's picture), saturation out from the centre.
	TestTrue(TEXT("red is at the right edge"),
		UAcUiColorWheel::DiscOffsetFromHsv(UAcUiColorWheel::HsvFromColor(FColor::Red)).Equals(FVector2D(1.0, 0.0), 0.001));
	TestTrue(TEXT("white is at the centre"),
		UAcUiColorWheel::DiscOffsetFromHsv(UAcUiColorWheel::HsvFromColor(FColor::White)).Equals(FVector2D::ZeroVector, 0.001));
	TestTrue(TEXT("hue 90 is straight down"),
		UAcUiColorWheel::DiscOffsetFromHsv(FLinearColor(90.0f, 0.5f, 1.0f)).Equals(FVector2D(0.0, 0.5), 0.001));
	const FLinearColor Picked = UAcUiColorWheel::HsvFromDiscOffset(FVector2D(0.0, 0.5), 0.8f);
	TestTrue(TEXT("the disc's point maps back"), FMath::IsNearlyEqual(Picked.R, 90.0f, 0.01f) &&
		FMath::IsNearlyEqual(Picked.G, 0.5f, 0.001f) && FMath::IsNearlyEqual(Picked.B, 0.8f, 0.001f));
	const FLinearColor Outside = UAcUiColorWheel::HsvFromDiscOffset(FVector2D(-3.0, 0.0), 1.0f);
	TestTrue(TEXT("a point past the edge is the edge"), FMath::IsNearlyEqual(Outside.R, 180.0f, 0.01f) &&
		FMath::IsNearlyEqual(Outside.G, 1.0f, 0.001f));

	// A grey keeps the hue the wheel showed; a black its saturation too.
	UAcUiColorWheel* Wheel = NewObject<UAcUiColorWheel>();
	Wheel->SetColor(FColor(0, 0, 200));
	const float Hue = Wheel->GetHsv().R;
	Wheel->SetColor(FColor(0, 0, 0));
	TestTrue(TEXT("black keeps the hue and saturation"), FMath::IsNearlyEqual(Wheel->GetHsv().R, Hue, 0.01f) &&
		FMath::IsNearlyEqual(Wheel->GetHsv().G, 1.0f, 0.001f) && Wheel->GetColor() == FColor(0, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitColorWheelPointerTest,
	"Mattekar.UI.Kit.ColorWheel.Pointer",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitColorWheelPointerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the pointer checks are skipped"));
		return true;
	}
	UAcUiColorWheel* Wheel = NewObject<UAcUiColorWheel>();
	Wheel->SetColor(FColor(255, 255, 255));
	const TSharedPtr<SAcUiColorWheel> Slate = FAcUiColorWheelTestAccess::Slate(*Wheel);
	if (!TestTrue(TEXT("the Slate wheel is built"), Slate.IsValid()))
	{
		return false;
	}
	TArray<TPair<FColor, bool>> Changes;
	Wheel->OnColorChanged().AddLambda([&Changes](UAcUiColorWheel&, const FColor& Color, bool bCommitted)
	{
		Changes.Emplace(Color, bCommitted);
	});
	const FVector2f Size(SAcUiColorWheel::DiscSize + SAcUiColorWheel::StripGap + SAcUiColorWheel::StripWidth,
		SAcUiColorWheel::DiscSize);
	const FGeometry Geometry = FGeometry::MakeRoot(FVector2D(Size), FSlateLayoutTransform(FVector2f(100.0f, 50.0f)));
	const auto At = [](float X, float Y) { return FVector2D(100.0 + X, 50.0 + Y); };
	const auto Event = [](const FVector2D& Point, bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, Point, Point, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	};
	const float Radius = SAcUiColorWheel::DiscSize * 0.5f;

	// A press outside the disc and the strip is not the wheel's.
	TestFalse(TEXT("a press in the gap is not taken"),
		Slate->OnMouseButtonDown(Geometry, Event(At(SAcUiColorWheel::DiscSize + 2.0f, 2.0f), true)).IsEventHandled());

	// Press at the disc's right edge (red), move down (hue 90), release: the colour follows the pointer exactly.
	const FReply Press = Slate->OnMouseButtonDown(Geometry, Event(At(Radius * 2.0f - 0.5f, Radius), true));
	TestTrue(TEXT("a press on the disc is taken, capturing the pointer"), Press.IsEventHandled() && Press.GetMouseCaptor().IsValid());
	TestFalse(TEXT("it never takes keyboard focus"), Press.GetUserFocusRecepient().IsValid() || Slate->SupportsKeyboardFocus());
	TestTrue(TEXT("the press picks red, not committed"), Changes.Num() == 1 && !Changes[0].Value &&
		Changes[0].Key.R > 250 && Changes[0].Key.G < 5 && Changes[0].Key.B < 5);
	TestTrue(TEXT("it is dragging"), Slate->IsDragging());
	Slate->OnMouseMove(Geometry, Event(At(Radius, Radius * 1.5f), true));
	TestTrue(TEXT("the move follows the pointer: hue 90, half saturation"), Changes.Num() == 2 && !Changes[1].Value &&
		FMath::IsNearlyEqual(Wheel->GetHsv().R, 90.0f, 1.0f) && FMath::IsNearlyEqual(Wheel->GetHsv().G, 0.5f, 0.02f));
	const FReply Release = Slate->OnMouseButtonUp(Geometry, Event(At(Radius, Radius * 1.5f), false));
	TestTrue(TEXT("the release commits"), Changes.Num() == 3 && Changes[2].Value);
	TestTrue(TEXT("and lets the pointer go (no warp, no hidden cursor)"), Release.ShouldReleaseMouse() &&
		!Release.GetRequestedMousePos().IsSet() && !Slate->IsDragging());
	Slate->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestEqual(TEXT("a capture lost after the release commits nothing more"), Changes.Num(), 3);
	Slate->OnMouseMove(Geometry, Event(At(Radius, Radius), false));
	TestEqual(TEXT("a move after the release changes nothing"), Changes.Num(), 3);

	// The strip: full value at the top, black at the bottom; a capture lost mid-drag commits.
	const float StripX = SAcUiColorWheel::DiscSize + SAcUiColorWheel::StripGap + SAcUiColorWheel::StripWidth * 0.5f;
	Slate->OnMouseButtonDown(Geometry, Event(At(StripX, SAcUiColorWheel::DiscSize), true));
	TestTrue(TEXT("the strip's bottom is black"), Wheel->GetColor() == FColor(0, 0, 0) && FMath::IsNearlyEqual(Wheel->GetHsv().R, 90.0f, 1.0f));
	Slate->OnMouseMove(Geometry, Event(At(StripX, 0.0f), true));
	TestTrue(TEXT("its top is full value, the hue kept"), FMath::IsNearlyEqual(Wheel->GetHsv().B, 1.0f, 0.001f));
	Slate->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
	TestTrue(TEXT("a capture lost mid-drag commits"), Changes.Last().Value && !Slate->IsDragging());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
