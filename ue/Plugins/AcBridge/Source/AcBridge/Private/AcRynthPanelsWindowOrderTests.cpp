#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcRynthLink.h"
#include "AcHudLayoutTestViewport.h"
#include "AcRynthPanelsDomain.h"
#include "AcUiZBands.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SVirtualWindow.h"

namespace RynthFrames = AcCore::RynthLink;

static bool RynthPendingContainsEvent(const std::vector<uint8>& Pending, uint8 EventKind)
{
	size_t Offset = 0;
	while (Offset < Pending.size())
	{
		const uint8 Kind = Pending[Offset++];
		if (Kind == EventKind)
		{
			return true;
		}
		switch (Kind)
		{
		case RynthFrames::Ui::MousePosition:
		case RynthFrames::Ui::Wheel:
			Offset += 8;
			break;
		case RynthFrames::Ui::MouseButton:
			Offset += 2;
			break;
		case RynthFrames::Ui::KeyEvent:
			Offset += 3;
			break;
		case RynthFrames::Ui::Character:
			Offset += 4;
			break;
		case RynthFrames::Ui::FocusLost:
			break;
		default:
			return false;
		}
	}
	return false;
}

static FPointerEvent MakeRynthPointerEvent(const FVector2D& ScreenPosition, const FKey& Button = EKeys::Invalid,
	float WheelDelta = 0.0f)
{
	TSet<FKey> Pressed;
	if (Button.IsValid())
	{
		Pressed.Add(Button);
	}
	return FPointerEvent(0, 0, ScreenPosition, ScreenPosition, Pressed, Button, WheelDelta, FModifierKeysState());
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcRynthPanelsWindowOrderTest,
	"Mattekar.UI.RynthPanels.WindowOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcRynthPanelsWindowOrderTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	UGameViewportClient* Viewport = Fixture.World->GetGameViewport();
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow);
	Window->SetContent(Fixture.Layer);
	const TSharedRef<SVirtualWindow> PopupWindow = SNew(SVirtualWindow);
	const TSharedRef<SBox> PopupContent = SNew(SBox);
	PopupWindow->SetContent(PopupContent);

	const TSharedRef<SBox> Hud = SNew(SBox);
	const TSharedRef<SBox> KitWindow = SNew(SBox);
	const TSharedRef<SBox> LiftedWindow = SNew(SBox);
	const TSharedRef<SBox> EditHud = SNew(SBox);
	const TSharedRef<SBox> Menu = SNew(SBox);
	const TSharedRef<SBox> Settings = SNew(SBox);
	Viewport->AddViewportWidgetContent(Hud, AcUiZBands::HostedUmg(AcUiZBands::HudFirst));
	Viewport->AddViewportWidgetContent(KitWindow, AcUiZBands::HostedUmg(AcUiZBands::WindowFirst));
	Viewport->AddViewportWidgetContent(LiftedWindow, AcUiZBands::HostedUmg(AcUiZBands::DraggedPanel));
	Viewport->AddViewportWidgetContent(EditHud, AcUiZBands::HostedUmg(AcUiZBands::HudEditFirst));
	Viewport->AddViewportWidgetContent(Menu, AcUiZBands::KitMenu);
	Viewport->AddViewportWidgetContent(Settings, AcUiZBands::HostedUmg(AcUiZBands::SystemMenu));

	UAcRynthPanelsDomain* Panels = NewObject<UAcRynthPanelsDomain>();
	Panels->EnsureOverlay(*Viewport);
	Panels->bShowing = true;
	Panels->TestAreaOrigin = FVector2D::ZeroVector;
	Panels->TestAreaSize = FVector2D(1280.0, 720.0);
	const TSharedRef<RynthFrames::FUiFrame> CapturedFrame = MakeShared<RynthFrames::FUiFrame>();
	CapturedFrame->Flags = RynthFrames::Ui::PointerCaptured;
	// One Rynth window under every point below.
	RynthFrames::FUiCommand WindowContents;
	WindowContents.ClipX0 = 100.0f;
	WindowContents.ClipY0 = 100.0f;
	WindowContents.ClipX1 = 400.0f;
	WindowContents.ClipY1 = 300.0f;
	WindowContents.ElementCount = 3;
	RynthFrames::FUiDrawList WindowList;
	WindowList.Vertices.resize(3);
	WindowList.Indices = {0, 1, 2};
	WindowList.Commands.push_back(WindowContents);
	CapturedFrame->Lists.push_back(WindowList);
	Panels->Brushes.Add(0, FSlateBrush());
	Panels->Frame = CapturedFrame;
	ON_SCOPE_EXIT { Panels->Deinitialize(); };

	const auto HitChild = [&Window, &Fixture](const TSharedRef<SWidget>& Child)
	{
		FArrangedChildren Arranged(EVisibility::All);
		Arranged.AddWidget(FArrangedWidget(Window, FGeometry()));
		Arranged.AddWidget(FArrangedWidget(Fixture.Layer, FGeometry()));
		Arranged.AddWidget(FArrangedWidget(Child, FGeometry()));
		return FWidgetPath(Window, Arranged);
	};
	const auto HitWorld = [&Window]()
	{
		FArrangedChildren Arranged(EVisibility::All);
		Arranged.AddWidget(FArrangedWidget(Window, FGeometry()));
		return FWidgetPath(Window, Arranged);
	};
	const auto HitPopup = [&PopupWindow, &PopupContent]()
	{
		FArrangedChildren Arranged(EVisibility::All);
		Arranged.AddWidget(FArrangedWidget(PopupWindow, FGeometry()));
		Arranged.AddWidget(FArrangedWidget(PopupContent, FGeometry()));
		return FWidgetPath(PopupWindow, Arranged);
	};
	const auto PaintsAbove = [&Fixture, Panels](const TSharedRef<SWidget>& Child)
	{
		return FindOverlayChild(*Fixture.Layer, Panels->Overlay) > FindOverlayChild(*Fixture.Layer, Child);
	};

	// 1. Resting order: below HUD, kit windows, Edit HUD, menus, Settings and popups.
	TestFalse(TEXT("resting Rynth panels sit below the HUD"), PaintsAbove(Hud));
	TestFalse(TEXT("resting Rynth panels sit below kit windows"), PaintsAbove(KitWindow));
	TestFalse(TEXT("open viewport space does not cover Rynth panels"), Panels->IsHitAboveOverlay(HitWorld()));
	TestTrue(TEXT("resting HUD covers Rynth panels"), Panels->IsHitAboveOverlay(HitChild(Hud)));
	TestTrue(TEXT("resting kit window covers Rynth panels"), Panels->IsHitAboveOverlay(HitChild(KitWindow)));
	TestTrue(TEXT("Settings covers Rynth panels"), Panels->IsHitAboveOverlay(HitChild(Settings)));
	TestTrue(TEXT("a separate popup window covers Rynth panels"), Panels->IsHitAboveOverlay(HitPopup()));

	FWidgetPath ActiveHit = HitWorld();
	Panels->TestLocatePath = [&ActiveHit](const FVector2D&, int32) { return ActiveHit; };

	// Move over uncovered plugin area -> forwards mouse position.
	Panels->PendingInput.clear();
	Panels->HandlePointerMove(MakeRynthPointerEvent(FVector2D(120.0, 140.0)));
	TestTrue(TEXT("uncovered pointer move reaches Rynth"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::MousePosition));

	// Move onto Settings over the plugin -> sends leave position once, and click/wheel do NOT go to Rynth.
	ActiveHit = HitChild(Settings);
	Panels->PendingInput.clear();
	Panels->HandlePointerMove(MakeRynthPointerEvent(FVector2D(300.0, 260.0)));
	TestTrue(TEXT("moving onto covering Settings sends a hover-leave move"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::MousePosition));
	Panels->PendingInput.clear();
	Panels->HandlePointerMove(MakeRynthPointerEvent(FVector2D(305.0, 265.0)));
	TestTrue(TEXT("further moves under Settings do not spam Rynth"), Panels->PendingInput.empty());
	TestFalse(TEXT("left click over Settings is not taken by Rynth"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(305.0, 265.0), EKeys::LeftMouseButton), true));
	TestFalse(TEXT("wheel over Settings is not taken by Rynth"),
		Panels->HandleWheel(MakeRynthPointerEvent(FVector2D(305.0, 265.0), EKeys::Invalid, 1.0f)));
	TestFalse(TEXT("no mouse button event queued while covered by Settings"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::MouseButton));
	TestFalse(TEXT("TakesPointerPressAt is false under Settings"),
		Panels->TakesPointerPressAt(FVector2D(305.0, 265.0), EKeys::LeftMouseButton));

	// Resting kit window covering the plugin also keeps clicks from Rynth.
	ActiveHit = HitChild(KitWindow);
	TestFalse(TEXT("left click over a covering kit window is not taken by resting Rynth"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(320.0, 260.0), EKeys::LeftMouseButton), true));

	// 2. Clicking an uncovered plugin area delivers to Rynth and raises Rynth above HUD/kit windows.
	ActiveHit = HitWorld();
	Panels->PendingInput.clear();
	TestTrue(TEXT("TakesPointerPressAt is true on uncovered plugin area"),
		Panels->TakesPointerPressAt(FVector2D(120.0, 140.0), EKeys::LeftMouseButton));
	TestTrue(TEXT("left press on uncovered plugin area goes to Rynth"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(120.0, 140.0), EKeys::LeftMouseButton), true));
	TestTrue(TEXT("mouse button press is queued for Rynth"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::MouseButton));
	TestTrue(TEXT("clicking Rynth raises it over HUD and lifted windows"),
		PaintsAbove(Hud) && PaintsAbove(KitWindow) && PaintsAbove(LiftedWindow));
	TestFalse(TEXT("raised Rynth stays below Edit HUD, menus and Settings"),
		PaintsAbove(EditHud) || PaintsAbove(Menu) || PaintsAbove(Settings));

	// Release the held button (even if dragged onto Settings, the matching release goes to Rynth).
	ActiveHit = HitChild(Settings);
	Panels->PendingInput.clear();
	TestTrue(TEXT("release of a Rynth-owned press still goes to Rynth"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(300.0, 260.0), EKeys::LeftMouseButton), false));
	TestTrue(TEXT("release queued mouse button up"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::MouseButton));

	// 3. While raised: kit windows underneath yield to Rynth; Settings, Edit HUD, Menu and Popups still win.
	ActiveHit = HitChild(KitWindow);
	TestFalse(TEXT("kit window under raised Rynth does not cover it"), Panels->IsHitAboveOverlay(ActiveHit));
	TestTrue(TEXT("wheel on raised Rynth over a kit window goes to Rynth"),
		Panels->HandleWheel(MakeRynthPointerEvent(FVector2D(320.0, 260.0), EKeys::Invalid, 1.0f)));

	for (const TPair<const TCHAR*, FWidgetPath>& Higher : TArray<TPair<const TCHAR*, FWidgetPath>>{
		{TEXT("Settings"), HitChild(Settings)},
		{TEXT("Menu"), HitChild(Menu)},
		{TEXT("EditHud"), HitChild(EditHud)},
		{TEXT("Popup"), HitPopup()},
	})
	{
		ActiveHit = Higher.Value;
		Panels->PendingInput.clear();
		TestTrue(FString::Printf(TEXT("%s still covers raised Rynth"), Higher.Key),
			Panels->IsHitAboveOverlay(ActiveHit));
		TestFalse(FString::Printf(TEXT("click on %s is not taken by raised Rynth"), Higher.Key),
			Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(320.0, 260.0), EKeys::LeftMouseButton), true));
		TestFalse(FString::Printf(TEXT("wheel on %s is not taken by raised Rynth"), Higher.Key),
			Panels->HandleWheel(MakeRynthPointerEvent(FVector2D(320.0, 260.0), EKeys::Invalid, -1.0f)));
		TestTrue(FString::Printf(TEXT("pressing %s keeps Rynth raised"), Higher.Key), Panels->IsRaisedOverMattekar());
	}

	// 4. Outside press while Rynth holds keyboard capture releases keyboard focus.
	CapturedFrame->Flags = RynthFrames::Ui::PointerCaptured | RynthFrames::Ui::KeyboardCaptured;
	ActiveHit = HitChild(Menu);
	Panels->PendingInput.clear();
	TestFalse(TEXT("click on menu while Rynth has keyboard is not consumed"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(320.0, 260.0), EKeys::LeftMouseButton), true));
	TestTrue(TEXT("outside press sends FocusLost to release Rynth keyboard capture"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::FocusLost));

	// 5. Shell modal (System Menu / Settings) blocks all Rynth input even on uncovered areas.
	ActiveHit = HitWorld();
	CapturedFrame->Flags = RynthFrames::Ui::PointerCaptured | RynthFrames::Ui::KeyboardCaptured;
	Panels->PendingInput.clear();
	Panels->SetShellModalActive(true);
	TestTrue(TEXT("entering shell modal sends FocusLost"),
		RynthPendingContainsEvent(Panels->PendingInput, RynthFrames::Ui::FocusLost));
	Panels->PendingInput.clear();
	TestFalse(TEXT("shell modal blocks uncovered Rynth mouse press"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(120.0, 140.0), EKeys::LeftMouseButton), true));
	TestFalse(TEXT("shell modal blocks uncovered Rynth wheel"),
		Panels->HandleWheel(MakeRynthPointerEvent(FVector2D(120.0, 140.0), EKeys::Invalid, 1.0f)));
	TestFalse(TEXT("shell modal blocks Rynth keys"),
		Panels->HandleKey(FKeyEvent(EKeys::A, FModifierKeysState(), 0, false, 'a', 'A'), true));
	TestTrue(TEXT("shell modal queues no Rynth input"), Panels->PendingInput.empty());

	// Leaving shell modal restores uncovered Rynth clicks.
	Panels->SetShellModalActive(false);
	TestTrue(TEXT("after closing shell modal, uncovered plugin click goes to Rynth again"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(120.0, 140.0), EKeys::LeftMouseButton), true));
	TestTrue(TEXT("matching release goes to Rynth"),
		Panels->HandleMouseButton(MakeRynthPointerEvent(FVector2D(120.0, 140.0), EKeys::LeftMouseButton), false));

	// 6. Lowering returns Rynth below HUD and kit windows.
	Panels->NotePointerPress(false);
	TestFalse(TEXT("a Mattekar press returns Rynth below the HUD"), PaintsAbove(Hud));
	TestTrue(TEXT("the HUD again covers resting Rynth"), Panels->IsHitAboveOverlay(HitChild(Hud)));
	return true;
}

#endif
