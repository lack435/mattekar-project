#include "AcBridgeInput.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcBridgeInputPreprocessor.h"
#include "AcHudPanel.h"
#include "AcMagicDomain.h"
#include "AcMagicModel.h"
#include "AcMagicWidget.h"
#include "AcUiWindowManager.h"

#include "Blueprint/WidgetTree.h"
#include "Components/ScrollBox.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/Reply.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

#include "AcBridgeInputTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// #2430: a mouse wheel over Mattekar UI never zooms the camera, even where the UI leaves it unhandled (a scroll
// box at its end bubbles it to the viewport, and Enhanced Input's camera.zoom took it); over the world it still
// zooms; and the controls that use the wheel (a scrolling list, the spell bar) still take it first. The wheel goes
// through the real game preprocessor (FAcGameInputPreprocessor), then the game viewport client's question
// (UAcBridgeInput::IsWheelKeyOverHud, which UMattekarGameViewportClient asks as each wheel event arrives), then
// camera.zoom's catalog callback as Enhanced Input calls it with the frame's summed wheel.


namespace AcWheelInputTests
{
	FPointerEvent WheelAt(const FVector2D& Screen, float Notches)
	{
		return FPointerEvent(0, Screen, Screen, TSet<FKey>(), EKeys::Invalid, Notches, FModifierKeysState());
	}

	FVector2D CentreOf(const UWidget& Widget)
	{
		const FGeometry& Geometry = Widget.GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(FVector2D(Geometry.GetLocalSize()) * 0.5));
	}

	/** One wheel notch toward the end (down, or right on a horizontal list) delivered to a scroll box's Slate widget. */
	bool WheelScrollBox(const UScrollBox& Box)
	{
		const TSharedPtr<SWidget> Slate = Box.GetCachedWidget();
		if (!Slate.IsValid())
		{
			return false;
		}
		const FGeometry& Geometry = Box.GetCachedGeometry();
		return Slate->OnMouseWheel(Geometry, WheelAt(CentreOf(Box), -1.0f)).IsEventHandled();
	}

	/**
	 * One wheel notch toward the player at Screen, as the game routes it when the UI under it leaves it unhandled:
	 * the preprocessor sees it first (and never consumes it, so the UI scrolls first), then the game viewport
	 * client, which passes it to the player's input unless it is over Mattekar UI. The notches it passed on.
	 */
	float RouteWheel(FAutomationTestBase& Test, UAcBridgeInput& Input, const FVector2D& Screen)
	{
		FAcGameInputPreprocessor Preprocessor(&Input);
		Test.TestFalse(TEXT("the preprocessor leaves the wheel to the UI"), Preprocessor.HandleMouseWheelOrGestureEvent(
			FSlateApplication::Get(), WheelAt(Screen, -1.0f), nullptr));
		const bool bAxisDropped = Input.IsWheelKeyOverHud(EKeys::MouseWheelAxis);
		Test.TestEqual(TEXT("the viewport treats the scroll key as it treats the axis"),
			Input.IsWheelKeyOverHud(EKeys::MouseScrollDown), bAxisDropped);
		return bAxisDropped ? 0.0f : -1.0f;
	}

	/** Enhanced Input's camera.zoom for a frame whose wheel summed to Notches (none fires at 0): the arm's change in cm. */
	float ZoomCamera(UAcBridgeInput& Input, int32 ZoomBinding, float Notches)
	{
		const float Before = Input.GetCameraArmLengthCm();
		if (Notches != 0.0f)
		{
			FAcBridgeInputTestAccess::Trigger(Input, ZoomBinding, Notches);
		}
		return Input.GetCameraArmLengthCm() - Before;
	}

	/** One notch at Screen, alone in its frame: the arm's change in cm. */
	float WheelCamera(FAutomationTestBase& Test, UAcBridgeInput& Input, int32 ZoomBinding, const FVector2D& Screen)
	{
		return ZoomCamera(Input, ZoomBinding, RouteWheel(Test, Input, Screen));
	}

	void Paint(const FHudLayoutTestViewport& Viewport)
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}
	}

	TArray<FAcMagicSpellValue> LearnedSpells(int32 Count)
	{
		TArray<FAcMagicSpellValue> Spells;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcMagicSpellValue& Spell = Spells.AddDefaulted_GetRef();
			Spell.SpellId = 1000 + Index;
			Spell.School = 1 + Index % 5;
			Spell.Level = 1 + Index % 8;
			Spell.bLearned = true;
			Spell.Name = FString::Printf(TEXT("Test spell %d"), Index);
		}
		return Spells;
	}

	FAcUiActionBarState SpellBar(int32 Count)
	{
		FAcUiActionBarState Bar;
		Bar.bValid = true;
		Bar.bSpellsValid = true;
		Bar.Presentation = EAcUiActionBarPresentation::Spell;
		Bar.ActiveTab = 0;
		Bar.Tabs.SetNum(8);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FAcUiActionBarSpell& Spell = Bar.Tabs[0].Spells.AddDefaulted_GetRef();
			Spell.SpellId = 100 + Index;
			Spell.Name = FString::Printf(TEXT("Spell %d"), Index + 1);
		}
		Bar.Tabs[0].SourceCount = Count;
		return Bar;
	}
}

// A window's list scrolled to its end leaves the wheel unhandled (the user's report: it then zoomed the camera);
// the camera ignores it there, and the same wheel over the world beside the window zooms.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWheelWindowScrollEndTest,
	"Mattekar.UI.WheelInput.WindowScrollEndKeepsCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWheelWindowScrollEndTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcWheelInputTests;
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No renderer: the painted window is not hit-tested"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcMagicDomain* Domain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcUiModelTestAccess::SetMagic(*Domain->GetModel(), LearnedSpells(40));
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicDomain(Domain);
	Magic->SetMagicOpen(true);
	Paint(Viewport);
	UScrollBox* Rows = Cast<UScrollBox>(Magic->WidgetTree->FindWidget(TEXT("SpellRows")));
	if (!TestTrue(TEXT("Magic shows its spell list"), Rows != nullptr && Rows->IsVisible() &&
		Rows->GetCachedGeometry().GetLocalSize().Y > 32.0f))
	{
		return false;
	}
	Rows->ScrollToEnd();
	Paint(Viewport);
	TestFalse(TEXT("at its end the list leaves the wheel unhandled, so it reaches the viewport"), WheelScrollBox(*Rows));

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	const int32 Zoom = FAcBridgeInputTestAccess::AddZoomBinding(*Input);
	TestTrue(TEXT("the list is UI under the pointer"), UAcHudPanel::IsPointerOverHud(CentreOf(*Rows)));
	TestEqual(TEXT("the wheel over it never zooms the camera"), WheelCamera(*this, *Input, Zoom, CentreOf(*Rows)), 0.0f);
	TestTrue(TEXT("and the input says it was over the UI"), Input->IsWheelOverHud());

	const FVector2D World(6.0, 6.0);
	if (!TestFalse(TEXT("the corner of the screen is the world"), UAcHudPanel::IsPointerOverHud(World)))
	{
		return false;
	}
	const float OneNotch = WheelCamera(*this, *Input, Zoom, World);
	TestTrue(TEXT("the wheel over the world zooms the camera out"), OneNotch > 0.0f);
	TestFalse(TEXT("and the input says it was over the world"), Input->IsWheelOverHud());

	// Enhanced Input sums a frame's wheel, so each event is judged as it reaches the viewport: one notch over the
	// list and one over the world in the same frame zoom by one notch, in either order.
	const FVector2D List = CentreOf(*Rows);
	const float ListThenWorld = RouteWheel(*this, *Input, List) + RouteWheel(*this, *Input, World);
	TestEqual(TEXT("the list's notch then the world's: one notch"), ZoomCamera(*Input, Zoom, ListThenWorld), OneNotch);
	const float WorldThenList = RouteWheel(*this, *Input, World) + RouteWheel(*this, *Input, List);
	TestEqual(TEXT("the world's notch then the list's: one notch"), ZoomCamera(*Input, Zoom, WorldThenList), OneNotch);
	return true;
}

// A HUD panel takes the wheel over it: the spell bar on a tab that does not scroll (its list cannot move, so it
// leaves the wheel unhandled) never zooms the camera; on a long tab the bar scrolls across with the wheel, which the
// list takes before anything else sees it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcWheelHudPanelTest,
	"Mattekar.UI.WheelInput.HudPanelKeepsCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcWheelHudPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcWheelInputTests;
	if (!FApp::CanEverRender() || !FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No renderer: the painted bar is not hit-tested"));
		return true;
	}
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	FAcUiActionBarState Snapshot = SpellBar(3);
	Domain->TestActionBar = &Snapshot;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	UAcActionBarWidget* Bar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
	if (!TestNotNull(TEXT("an action bar"), Bar))
	{
		return false;
	}
	ON_SCOPE_EXIT { Bar->RemoveFromParent(); };
	Manager->Present(Bar);
	Bar->SetActionBarDomain(Domain);
	Bar->ApplyActionBar(Snapshot);
	Paint(Viewport);
	UScrollBox* Scroll = Cast<UScrollBox>(Bar->WidgetTree->FindWidget(TEXT("SpellScroll")));
	if (!TestTrue(TEXT("the spell bar is laid out"), Scroll != nullptr && Scroll->GetCachedGeometry().GetLocalSize().X > 100.0f))
	{
		return false;
	}
	TestFalse(TEXT("three spells do not scroll, so the bar leaves the wheel unhandled"), WheelScrollBox(*Scroll));
	UAcBridgeInput* Input = NewObject<UAcBridgeInput>();
	const int32 Zoom = FAcBridgeInputTestAccess::AddZoomBinding(*Input);
	TestEqual(TEXT("the wheel over the HUD panel never zooms the camera"), WheelCamera(*this, *Input, Zoom, CentreOf(*Scroll)), 0.0f);

	Snapshot = SpellBar(20);
	Bar->ApplyActionBar(Snapshot);
	Paint(Viewport);
	if (!TestTrue(TEXT("twenty spells scroll"), Scroll->GetScrollOffsetOfEnd() > 100.0f))
	{
		return false;
	}
	Scroll->SetScrollOffset(0.0f);
	Paint(Viewport);
	TestTrue(TEXT("the spell bar takes the wheel"), WheelScrollBox(*Scroll));
	TestTrue(TEXT("and scrolls across with it"), Scroll->GetScrollOffset() > 0.0f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
