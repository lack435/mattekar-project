#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcOverlayComposite.h"
#include "AcUiZBands.h"
#include "Layout/WidgetPath.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SVirtualWindow.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDecalWindowOrderTest,
	"Mattekar.UI.Decal.NativeWindowOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeDecalWindowOrderTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Fixture;
	UGameViewportClient* Viewport = Fixture.World->GetGameViewport();
	const TGuardValue<TObjectPtr<UGameViewportClient>> GameViewportGuard(GEngine->GameViewport, Viewport);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow);
	Window->SetContent(Fixture.Layer);
	const TSharedRef<SBox> Hud = SNew(SBox);
	const TSharedRef<SBox> LiftedWindow = SNew(SBox);
	const TSharedRef<SBox> EditHud = SNew(SBox);
	const TSharedRef<SBox> Menu = SNew(SBox);
	Viewport->AddViewportWidgetContent(Hud, AcUiZBands::HostedUmg(AcUiZBands::HudFirst));
	Viewport->AddViewportWidgetContent(LiftedWindow, AcUiZBands::HostedUmg(AcUiZBands::DraggedPanel));
	Viewport->AddViewportWidgetContent(EditHud, AcUiZBands::HostedUmg(AcUiZBands::HudEditFirst));
	Viewport->AddViewportWidgetContent(Menu, AcUiZBands::KitMenu);

	UAcOverlayComposite* Overlay = NewObject<UAcOverlayComposite>();
	Overlay->bNativeSource = true;
	Overlay->OverlayWidget = SNew(SBox).Visibility(EVisibility::HitTestInvisible);
	Overlay->PlaceOverlayWidget();
	ON_SCOPE_EXIT { Overlay->Deinitialize(); };
	const auto Hit = [&Window, &Fixture](const TSharedRef<SWidget>& Child)
	{
		FArrangedChildren Arranged(EVisibility::All);
		Arranged.AddWidget(FArrangedWidget(Window, FGeometry()));
		Arranged.AddWidget(FArrangedWidget(Fixture.Layer, FGeometry()));
		Arranged.AddWidget(FArrangedWidget(Child, FGeometry()));
		return FWidgetPath(Window, Arranged);
	};
	const auto PaintsAbove = [&Fixture, Overlay](const TSharedRef<SWidget>& Child)
	{
		return FindOverlayChild(*Fixture.Layer, Overlay->OverlayWidget) > FindOverlayChild(*Fixture.Layer, Child);
	};
	TestFalse(TEXT("the resting overlay sits below the HUD"), PaintsAbove(Hud));
	TestTrue(TEXT("the resting HUD wins the overlapping hit"), Overlay->IsHitAboveOverlay(Hit(Hud)));

	Overlay->NotePointerPress(true);
	TestTrue(TEXT("a Decal press lifts the overlay over the HUD"), PaintsAbove(Hud));
	TestTrue(TEXT("even a lifted window is under the raised overlay"), PaintsAbove(LiftedWindow));
	TestFalse(TEXT("the raised overlay wins the overlapping window hit"), Overlay->IsHitAboveOverlay(Hit(LiftedWindow)));
	TestFalse(TEXT("Edit HUD and the menu still paint above it"), PaintsAbove(EditHud) || PaintsAbove(Menu));
	TestTrue(TEXT("Edit HUD and the menu still win their hits"),
		Overlay->IsHitAboveOverlay(Hit(EditHud)) && Overlay->IsHitAboveOverlay(Hit(Menu)));

	Overlay->HideOverlay();
	TestTrue(TEXT("withdrawing the pixels does not lower the layer"), Overlay->IsRaisedOverMattekar());
	Overlay->SetLegacyViewActive(true);
	Overlay->NotePointerPress(false);
	TestEqual(TEXT("Original View uses its own layer"), ReadOverlayZOrder(*Fixture.Layer, Overlay->OverlayWidget),
		AcUiZBands::DecalOverOriginalView);
	Overlay->SetLegacyViewActive(false);
	TestTrue(TEXT("returning to Remastered keeps its chosen layer"), PaintsAbove(LiftedWindow));

	Overlay->NotePointerPress(false);
	TestFalse(TEXT("a Mattekar press returns the overlay below the HUD"), PaintsAbove(Hud));
	TestTrue(TEXT("the HUD again wins the overlapping hit"), Overlay->IsHitAboveOverlay(Hit(Hud)));
	return true;
}

#endif
