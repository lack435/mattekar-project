#include "AcShellGamepadTestLayer.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcUiPresentation.h"
#include "AcUiSlateTestHost.h"
#include "AcUiTheme.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiDropdown.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiListRow.h"

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SBoxPanel.h"

namespace AcUiPadLightTests
{
	/** What a control painted by itself draws, but for its focus edge. */
	struct FDrawn
	{
		/** Every plate and piece, with its place and its color, and how many gradients. */
		FString Plates;
		/** A soft light reaches out of its bounds. */
		bool bGlows = false;
	};

	static FDrawn Draw(const SWidget& Widget, const TSharedRef<SWindow>& Window, double Seconds)
	{
		const FVector2D Size(320.0, 48.0);
		FHittestGrid Grid;
		Grid.SetHittestArea(FVector2f::ZeroVector, FVector2f(Size));
		FSlateWindowElementList Elements(Window);
		Widget.Paint(FPaintArgs(nullptr, Grid, FVector2D::ZeroVector, Seconds, 0.0f),
			FGeometry::MakeRoot(Size, FSlateLayoutTransform()), FSlateRect(FVector2D::ZeroVector, Size), Elements, 0,
			FWidgetStyle(), true);
		const FLinearColor Edge = AcUiKitStyle::ShellFocusEdge(AcUiPresentation::IsHighContrast()).CopyWithNewOpacity(1.0f);
		const auto& Drawn = Elements.GetUncachedDrawElements();
		FDrawn Result;
		Result.bGlows = !Drawn.Get<static_cast<uint8>(EElementType::ET_CustomVerts)>().IsEmpty();
		for (const FSlateBoxElement& Box : Drawn.Get<static_cast<uint8>(EElementType::ET_Box)>())
		{
			// A theme's piece is known by its picture.
			Result.Plates += FString::Printf(TEXT("box %p %s %s\n"), Box.GetResourceProxy(), *Box.GetPosition().ToString(),
				*Box.GetTint().ToString());
		}
		for (const FSlateRoundedBoxElement& Box : Drawn.Get<static_cast<uint8>(EElementType::ET_RoundedBox)>())
		{
			const FLinearColor Outline = Box.GetOutlineColor();
			if (Box.GetOutlineWeight() > 1.0f && Outline.CopyWithNewOpacity(1.0f).Equals(Edge, 0.01f))
			{
				continue;
			}
			// The soft light's steps, where its material is not loaded.
			if (Box.GetPosition().X < -1.0f)
			{
				Result.bGlows = true;
				continue;
			}
			Result.Plates += FString::Printf(TEXT("rounded %s %s, edge %s\n"), *Box.GetPosition().ToString(),
				*Box.GetTint().ToString(), *Outline.ToString());
		}
		Result.Plates += FString::Printf(TEXT("%d gradients"), Drawn.Get<static_cast<uint8>(EElementType::ET_Gradient)>().Num());
		return Result;
	}
}

// #10353: while the pad leads, its place is the strongest mark of the screen: a light stands around the button it is on,
// the chosen row steps back and the main button's own glow goes out. The keyboard and the mouse see none of it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPadLightTest, "Mattekar.UI.Kit.PadIsTheStrongestMark",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPadLightTest::RunTest(const FString&)
{
	using namespace AcShellGamepadTests;
	using namespace AcUiPadLightTests;
	const TOptional<EAcUiStyle> PriorStyle = AcUiPresentation::GetUiStyleOverride();
	const TOptional<bool> PriorContrast = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT
	{
		AcUiPresentation::SetUiStyleOverride(PriorStyle);
		AcUiPresentation::SetHighContrastOverride(PriorContrast);
	};
	struct FLook
	{
		const TCHAR* Name;
		EAcUiStyle Style;
		bool bHighContrast;
	};
	for (const FLook& Look : {FLook{TEXT("dark"), EAcUiStyle::Mattekar, false}, FLook{TEXT("high contrast"), EAcUiStyle::Mattekar, true},
		FLook{TEXT("Classic"), EAcUiStyle::Classic, false}, FLook{TEXT("ACUI"), EAcUiStyle::Acui, false}})
	{
		AcUiPresentation::SetUiStyleOverride(Look.Style);
		AcUiPresentation::SetHighContrastOverride(Look.bHighContrast);
		UAcUiListRow* Chosen = NewObject<UAcUiListRow>();
		Chosen->SetPadFocusable(true);
		Chosen->SetSelected(true);
		UAcUiListRow* Other = NewObject<UAcUiListRow>();
		Other->SetPadFocusable(true);
		// A window's list in the world, which no shell's pad moves over.
		UAcUiListRow* InWindow = NewObject<UAcUiListRow>();
		InWindow->SetSelected(true);
		UAcUiButton* Button = NewObject<UAcUiButton>();
		Button->SetShellFocusable(true);
		UAcUiDropdown* Dropdown = NewObject<UAcUiDropdown>();
		Dropdown->SetShellFocusable(true);
		UAcUiButton* Main = NewObject<UAcUiButton>();
		Main->SetRole(EAcUiButtonRole::Primary);
		Main->SetShellFocusable(true);
		Main->SetLuminous(true, true);
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (UWidget* Control : TArray<UWidget*>{Chosen, Other, InWindow, Button, Dropdown, Main})
		{
			Box->AddSlot()[Control->TakeWidget()];
		}
		FAcUiSlateTestHost Host(Box);
		double Seconds = 1.0;
		const auto DrawNow = [&](UWidget& Control)
		{
			// What eases into its place gets the time to.
			const TSharedRef<SWidget> Widget = Control.TakeWidget();
			for (int32 Frame = 0; Frame < 60; ++Frame)
			{
				Seconds += 1.0 / 60.0;
				Draw(*Widget, Host.Window, Seconds);
			}
			return Draw(*Widget, Host.Window, Seconds);
		};
		const auto Say = [&Look](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Look.Name, What); };

		const FScopedPad Pad(true);
		FTestLayer Layer;
		Layer.Device = EAcInputDevice::MouseKeyboard;
		Layer.Frame();
		Button->SetKeyboardFocus();
		const FDrawn ChosenAtRest = DrawNow(*Chosen);
		const FDrawn OtherAtRest = DrawNow(*Other);
		const FDrawn InWindowAtRest = DrawNow(*InWindow);
		const bool bMainGlowsAtRest = DrawNow(*Main).bGlows;
		TestFalse(Say(TEXT("the keyboard's button has no light around it")), DrawNow(*Button).bGlows);
		// ACUI marks it by the piece's picture alone, which is not loaded without a renderer.
		if (Look.Style != EAcUiStyle::Acui || FApp::CanEverRender())
		{
			TestNotEqual(Say(TEXT("a chosen row is marked")), ChosenAtRest.Plates, OtherAtRest.Plates);
		}
		// The luminous plate is the dark theme's own.
		TestEqual(Say(TEXT("the main button's own glow")), bMainGlowsAtRest, Look.Style == EAcUiStyle::Mattekar && !Look.bHighContrast);

		// The pad can take over with no focus moving, which a cached paint would not follow.
		TestTrue(Say(TEXT("a shell's chosen row paints anew each frame")), Chosen->TakeWidget()->IsVolatile());
		TestFalse(Say(TEXT("a window's need not")), InWindow->TakeWidget()->IsVolatile());

		Layer.Device = EAcInputDevice::Gamepad;
		Layer.Frame();
		Button->SetKeyboardFocus();
		TestTrue(Say(TEXT("a light around the pad's button")), DrawNow(*Button).bGlows);
		TestTrue(Say(TEXT("and its edge")), FFocusMark::DrawsEdge(*Button->TakeWidget(), Host.Window));
		TestFalse(Say(TEXT("none around the main button meanwhile")), DrawNow(*Main).bGlows);
		const FString StepsBack = DrawNow(*Chosen).Plates;
		TestNotEqual(Say(TEXT("the chosen row steps back")), StepsBack, ChosenAtRest.Plates);
		TestNotEqual(Say(TEXT("and stays recognizable")), StepsBack, OtherAtRest.Plates);
		TestEqual(Say(TEXT("the other rows stay as they are")), DrawNow(*Other).Plates, OtherAtRest.Plates);
		TestEqual(Say(TEXT("and so does a window's chosen row")), DrawNow(*InWindow).Plates, InWindowAtRest.Plates);

		Dropdown->SetKeyboardFocus();
		TestTrue(Say(TEXT("a light around the pad's dropdown")), DrawNow(*Dropdown).bGlows);
		TestFalse(Say(TEXT("and none around the button left")), DrawNow(*Button).bGlows);
		Chosen->SetKeyboardFocus();
		TestEqual(Say(TEXT("the pad on the chosen row: as chosen as ever")), DrawNow(*Chosen).Plates, ChosenAtRest.Plates);
		Main->SetKeyboardFocus();
		TestEqual(Say(TEXT("the pad on the main button: its glow again")), DrawNow(*Main).bGlows, true);

		Button->SetKeyboardFocus();
		Layer.Device = EAcInputDevice::MouseKeyboard;
		Layer.Frame();
		TestEqual(Say(TEXT("the mouse takes over: chosen as before")), DrawNow(*Chosen).Plates, ChosenAtRest.Plates);
		TestEqual(Say(TEXT("and the main button's glow")), DrawNow(*Main).bGlows, bMainGlowsAtRest);
		TestFalse(Say(TEXT("and no light around the focus")), DrawNow(*Button).bGlows);
	}
	return true;
}

#endif
