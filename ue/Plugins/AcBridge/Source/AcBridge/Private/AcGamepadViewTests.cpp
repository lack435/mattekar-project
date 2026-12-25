#include "AcGamepadView.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcGamepadCursor.h"
#include "AcGamepadFocus.h"
#include "AcGamepadStops.h"
#include "AcGamepadTestPointer.h"
#include "AcShellGamepad.h"
#include "AcUiSlateTestHost.h"

#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SCanvas.h"

// #9506: a picture moved under a gamepad's ring, as the Map's: how it goes, and what the buttons do there.

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadViewMotionTest, "Mattekar.Input.Gamepad.ViewIsDrawnToPlaces",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadViewMotionTest::RunTest(const FString&)
{
	constexpr float Frame = 0.016f;
	FVector2D Ring{FVector2D::ZeroVector};
	TArray<FVector2D> Places;
	TOptional<FVector2D> Kept;
	FAcGamepadView View;
	const auto Find = [&Ring, &Places](const FVector2D& Way, double Least, const FVector2D& Within)
	{
		FAcGamepadPlaceChoice Choice(Way, Least, Within);
		for (const FVector2D& Place : Places)
		{
			Choice.Consider(Place - Ring);
		}
		return Choice.Get();
	};
	const auto Run = [&](const FVector2D& Push, float Seconds)
	{
		for (float At = 0.0f; At < Seconds; At += Frame)
		{
			Ring += View.Move(Push, 1000.0, 1.0, Find, [&Ring, &Kept](const FString& Place)
			{
				return Kept && Place == TEXT("Town") ? *Kept - Ring : TOptional<FVector2D>();
			}, Frame);
		}
	};

	Run(FVector2D(1.0, 0.0), 0.2f);
	TestTrue(TEXT("pushed right it goes right"), Ring.X > 20.0 && FMath::IsNearlyZero(Ring.Y));
	Ring = FVector2D::ZeroVector;
	Run(FVector2D(0.0, 1.0), 0.2f);
	TestTrue(TEXT("pushed up it goes up"), Ring.Y < -20.0 && FMath::IsNearlyZero(Ring.X));

	Ring = FVector2D::ZeroVector;
	View.Reset();
	Places = {FVector2D(30.0, 6.0)};
	Run(FVector2D(0.3, 0.0), Frame);
	Run(FVector2D::ZeroVector, 1.5f);
	TestTrue(TEXT("let go just short of a place it settles on it"), Ring.Equals(Places[0], 0.01));
	Run(FVector2D(-0.3, 0.0), 0.1f);
	const FVector2D Left = Ring;
	TestTrue(TEXT("nudged off it leaves at once"), Left.X < Places[0].X - 0.5);
	Run(FVector2D::ZeroVector, 1.0f);
	TestTrue(TEXT("and stays off"), Ring.Equals(Left, 0.01));

	Ring = FVector2D::ZeroVector;
	View.Reset();
	Places = {FVector2D(0.0, 30.0)};
	Run(FVector2D(1.0, 0.0), Frame);
	Run(FVector2D::ZeroVector, 0.5f);
	TestTrue(TEXT("nothing to the side draws it"), FMath::IsNearlyZero(Ring.Y));
	Ring = FVector2D::ZeroVector;
	View.Reset();
	Places = {FVector2D(30.0, 20.0)};
	Run(FVector2D(1.0, 0.0), 0.1f);
	TestTrue(TEXT("nor anything while the stick is pushed far"), FMath::IsNearlyZero(Ring.Y));

	Ring = FVector2D::ZeroVector;
	View.Reset();
	Places.Reset();
	View.StepBy(FVector2D(200.0, -50.0));
	Run(FVector2D::ZeroVector, 0.1f);
	TestTrue(TEXT("a step is on its way"), Ring.X > 50.0 && Ring.X < 200.0);
	Run(FVector2D::ZeroVector, 0.6f);
	TestTrue(TEXT("and there"), Ring.Equals(FVector2D(200.0, -50.0), 0.01));
	View.StepBy(FVector2D(200.0, 0.0));
	Run(FVector2D(0.0, -0.5), Frame);
	Run(FVector2D::ZeroVector, 0.6f);
	TestTrue(TEXT("the stick takes over from it"), FMath::IsNearlyEqual(Ring.X, 200.0, 0.01));

	TestTrue(TEXT("at rest it says so"), View.IsStill());
	Places = {Ring + FVector2D(10.0, 0.0)};
	Kept = Ring + FVector2D(-40.0, 25.0);
	View.StayOn(TEXT("Town"));
	Run(FVector2D::ZeroVector, 0.6f);
	TestTrue(TEXT("what is in the ring stays in it when the picture shifts, whatever way it went"), Ring.Equals(*Kept, 1.0));
	Kept.Reset();
	const FVector2D Held = Ring;
	View.StayOn(TEXT("Town"));
	Run(FVector2D::ZeroVector, 0.6f);
	TestTrue(TEXT("gone from it, nothing else is taken instead"), Ring.Equals(Held));
	Kept = Ring + FVector2D(40.0, 0.0);
	View.StayOn(TEXT("Town"));
	Run(FVector2D(0.0, 1.0), Frame);
	TestTrue(TEXT("but not against the stick"), FMath::IsNearlyEqual(Ring.X, Held.X) && !View.IsStill());

	View.HoldZoom(1);
	TestEqual(TEXT("a zoom comes with the press"), View.TakeZoom(Frame), 1);
	TestEqual(TEXT("once"), View.TakeZoom(Frame), 0);
	int32 Steps = 0;
	for (int32 Each = 0; Each < 125; ++Each)
	{
		Steps += View.TakeZoom(Frame);
	}
	TestTrue(FString::Printf(TEXT("held it goes on, not too fast (%d in 2 s)"), Steps), Steps >= 4 && Steps <= 10);
	View.HoldZoom(0);
	TestEqual(TEXT("and stops with it"), View.TakeZoom(1.0f), 0);

	FAcGamepadPlaceChoice Choice(FVector2D(1.0, 0.0), 3.0, FVector2D(300.0, 200.0));
	Choice.Consider(FVector2D(1.0, 0.0));
	Choice.Consider(FVector2D(-20.0, 0.0));
	Choice.Consider(FVector2D(400.0, 0.0));
	TestFalse(TEXT("not where it is, behind it, or out of sight"), Choice.Get().IsSet());
	Choice.Consider(FVector2D(80.0, 90.0));
	Choice.Consider(FVector2D(120.0, 5.0));
	TestTrue(TEXT("what is straight on before what is a little nearer"), Choice.Get() == FVector2D(120.0, 5.0));
	return true;
}

namespace AcGamepadViewTests
{
	/** A window with a search button over two pictures, one shown at a time, and a form that comes over it. */
	struct FTestWindow
	{
		const FVector2D Size{640.0, 360.0};
		TSharedRef<SButton> Search = SNew(SButton);
		TSharedRef<SBox> Pictures[2] = {SNew(SBox), SNew(SBox)};
		TSharedRef<SButton> Field = SNew(SButton);
		TSharedRef<SCanvas> Form = SNew(SCanvas)
			+ SCanvas::Slot().Position(FVector2D(200.0, 200.0)).Size(FVector2D(100.0, 24.0))[Field];
		TSharedRef<SCanvas> Root = SNew(SCanvas)
			+ SCanvas::Slot().Position(FVector2D(0.0, 0.0)).Size(FVector2D(200.0, 24.0))[Search]
			+ SCanvas::Slot().Position(FVector2D(0.0, 40.0)).Size(FVector2D(600.0, 300.0))[Pictures[0]]
			+ SCanvas::Slot().Position(FVector2D(0.0, 40.0)).Size(FVector2D(600.0, 300.0))[Pictures[1]]
			+ SCanvas::Slot().Position(FVector2D(0.0, 0.0)).Size(FVector2D(640.0, 360.0))[Form];
		FAcUiSlateTestHost Host{Root, Size};
		FAcGamepadCursor Cursor;
		FAcGamepadFocus Focus;
		TSharedRef<FAcTestPointerRecorder> Sent = MakeShared<FAcTestPointerRecorder>(Cursor);
		int32 Shown = 0;
		int32 Starts = 0;
		int32 Floors = 0;
		bool bFloors = false;
		bool bForm = false;
		bool bOnPlace = false;
		FVector2D Moved{FVector2D::ZeroVector};
		TOptional<FVector2D> Next;

		FTestWindow()
		{
			Cursor.SetInterfaceForTest(FBox2D(FVector2D::ZeroVector, Size));
			FSlateApplication::Get().RegisterInputPreProcessor(Sent, 0);
			Cursor.Follow(true, true, {this});
			Focus.Follow(Cursor, {this}, false);
			for (int32 Each = 0; Each < 4; ++Each)
			{
				Frame();
			}
		}
		~FTestWindow()
		{
			Cursor.Dismiss();
			FSlateApplication::Get().UnregisterInputPreProcessor(Sent);
		}

		FAcGamepadFocus::FScene Scene()
		{
			FAcGamepadFocus::FScene Out;
			FAcGamepadFocus::FWindow& Each = Out.Windows.AddDefaulted_GetRef();
			Each.Id = this;
			Each.Name = TEXT("Test");
			Each.Root = bForm ? TSharedPtr<SWidget>(Form) : TSharedPtr<SWidget>(Root);
			Each.Place = FBox2D(FVector2D::ZeroVector, Size);
			if (bForm)
			{
				Each.Offer.Over = Form;
				return Out;
			}
			Each.Offer.Panes = {{Search}, {Pictures[0], 0, [this]() { Shown = 0; }}, {Pictures[1], 0, [this]() { Shown = 1; }}};
			Each.Offer.bShouldersTakePanes = true;
			Each.Offer.StartPane = 1 + Shown;
			FAcGamepadWindow::FView& View = Each.Offer.View.Emplace();
			View.Root = Pictures[Shown];
			View.Start = [this]() { ++Starts; };
			View.Move = [this](const FVector2D& Way) { Moved += Way; };
			View.FindPlace = [this](const FVector2D&, double Least, const FVector2D&) { return Least > 1.0 ? Next : TOptional<FVector2D>(); };
			View.Place = bOnPlace ? TEXT("Town") : TEXT("");
			View.PressLabel = bOnPlace ? INVTEXT("Select") : FText::GetEmpty();
			if (bFloors)
			{
				View.StepFloor = [this](int32 Way) { Floors += Way; };
			}
			return Out;
		}
		void Frame()
		{
			Form->SetVisibility(bForm ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
			for (int32 Each = 0; Each < 2; ++Each)
			{
				Pictures[Each]->SetVisibility(Each == Shown ? EVisibility::Visible : EVisibility::Collapsed);
			}
			Host.Prepass();
			Host.Paint(Size);
			Focus.Tick([this]() { return Scene(); }, Cursor, 0.2f, 0.016f);
		}
		void Press(const FKey& Key)
		{
			Focus.Press(Key, false);
			Frame();
			Focus.Release(Key);
			Frame();
			Frame();
		}
		bool HasRing() { return Focus.FindRing(Scene()).IsSet(); }
		bool IsOn(const TSharedRef<SWidget>& Widget) const
		{
			const TOptional<FBox2D> Mark = Focus.GetMark();
			return Mark && AcGamepadStops::FindRect(Widget->GetTickSpaceGeometry()).IsInside(Mark->GetCenter());
		}
		bool Says(const FKey& Key, const TCHAR* Words)
		{
			TArray<FAcGamepadHint> Hints;
			Focus.DescribeButtons(Scene(), Hints);
			return Hints.ContainsByPredicate([&Key, Words](const FAcGamepadHint& Hint) { return Hint.Key == Key && Hint.Label.ToString() == Words; });
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcGamepadViewFocusTest, "Mattekar.Input.Gamepad.ViewIsMovedUnderTheRing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcGamepadViewFocusTest::RunTest(const FString&)
{
	using namespace AcGamepadViewTests;
	FTestWindow Test;
	const FKey A = EKeys::Gamepad_FaceButton_Bottom;
	const TOptional<FAcGamepadRing> Ring = Test.Focus.FindRing(Test.Scene());
	TestTrue(TEXT("it opens on the picture, with the ring in its middle"), Ring && Ring->At.Equals(FVector2D(300.0, 190.0), 1.0));
	TestEqual(TEXT("told so once"), Test.Starts, 1);
	Test.Sent->Take();
	Test.Press(A);
	TestTrue(TEXT("with nothing in the ring A does nothing"), Test.Sent->Take().IsEmpty() && !Test.Says(A, TEXT("Select")));
	Test.bOnPlace = true;
	Test.Press(A);
	TestEqual(TEXT("with something it presses there, once"), Test.Sent->Take(), FString(TEXT("down up")));
	TestTrue(TEXT("and says so"), Test.Says(A, TEXT("Select")));

	Test.Focus.NoteStick(EKeys::Gamepad_LeftX, 1.0f);
	for (int32 Each = 0; Each < 10; ++Each)
	{
		Test.Frame();
	}
	Test.Focus.NoteStick(EKeys::Gamepad_LeftX, 0.0f);
	Test.Frame();
	TestTrue(TEXT("the stick moves the picture, not the mark"), Test.Moved.X > 5.0 && Test.HasRing());
	Test.Moved = FVector2D::ZeroVector;
	Test.Next = FVector2D(70.0, 10.0);
	Test.Press(EKeys::Gamepad_DPad_Right);
	for (int32 Each = 0; Each < 60; ++Each)
	{
		Test.Frame();
	}
	TestTrue(TEXT("the D-pad goes to the next place"), Test.Moved.Equals(FVector2D(70.0, 10.0), 0.1));
	Test.bFloors = true;
	Test.Moved = FVector2D::ZeroVector;
	Test.Focus.Press(EKeys::Gamepad_DPad_Right, false);
	Test.Focus.Release(EKeys::Gamepad_DPad_Right);
	Test.Frame();
	Test.Frame();
	TestTrue(TEXT("a second step is still on its way"), Test.Moved.X > 0.1 && Test.Moved.X < 60.0);
	Test.Moved = FVector2D::ZeroVector;
	Test.Press(EKeys::Gamepad_DPad_Down);
	for (int32 Each = 0; Each < 30; ++Each)
	{
		Test.Frame();
	}
	TestTrue(TEXT("or a floor down, where there are several, and doesn't go on as it went on the last"),
		Test.Floors == 1 && Test.Moved.IsNearlyZero(0.1));

	Test.Sent->Wheel = 0.0f;
	Test.Press(EKeys::Gamepad_RightTrigger);
	TestTrue(TEXT("a trigger zooms by one"), Test.Sent->Wheel == 1.0f && Test.HasRing());

	Test.Focus.Press(EKeys::Gamepad_DPad_Right, false);
	Test.Focus.Release(EKeys::Gamepad_DPad_Right);
	Test.Frame();
	Test.Press(EKeys::Gamepad_RightShoulder);
	TestTrue(TEXT("a shoulder button goes to the next part, and shows it"), Test.Shown == 1 && Test.HasRing());
	Test.Moved = FVector2D::ZeroVector;
	for (int32 Each = 0; Each < 30; ++Each)
	{
		Test.Frame();
	}
	TestTrue(TEXT("a step on the first picture doesn't go on on the second"), Test.Moved.IsNearlyZero(0.1));
	Test.Press(EKeys::Gamepad_RightShoulder);
	TestTrue(TEXT("round to the first, where there is a mark"), Test.IsOn(Test.Search) && !Test.HasRing());
	Test.Press(EKeys::Gamepad_LeftShoulder);
	TestTrue(TEXT("and back"), Test.HasRing());

	Test.bForm = true;
	Test.Frame();
	Test.Frame();
	TestTrue(TEXT("a form over it is stepped through instead"), Test.IsOn(Test.Field) && !Test.HasRing());
	TestTrue(TEXT("which B cancels"), Test.Says(EKeys::Gamepad_FaceButton_Right, TEXT("Cancel")));
	Test.bForm = false;
	Test.Frame();
	Test.Frame();
	TestTrue(TEXT("and gives the picture back, not started again"), Test.HasRing() && Test.Starts == 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
