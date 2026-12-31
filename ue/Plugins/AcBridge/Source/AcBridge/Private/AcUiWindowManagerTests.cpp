#include "AcUiPanelRegistry.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcHudLayoutTestViewport.h"
#include "AcSocialRequestWidget.h"
#include "Blueprint/DragDropOperation.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Slate/SObjectWidget.h"
#include "Slate/UMGDragDropOp.h"
#include "Widgets/SWindow.h"

// ADR 0046 P2 S8: the z-orders Present gives every registered panel. HUD elements keep the
// pre-P2 relative order (the z-6 group under the z-7 combat cluster, each in registration
// order), windows each get their own z above every HUD row in both layout modes, and a mod
// extension shares the mod band. The viewport side is Mattekar.UI.WindowManager.Present.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerBandsTest,
	"Mattekar.UI.WindowManager.Bands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerBandsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiZBands;
	const auto Resolve = [](FName Id, EAcUiPresentSource Source = EAcUiPresentSource::FirstParty)
	{
		return UAcUiWindowManager::ResolvePanelZ(Id, Source);
	};

	// Bottom to top, as the viewport painted them before P2.
	const FName HudOrder[] = {TEXT("Vitals"), TEXT("Effects"), TEXT("EffectPins"), TEXT("Fellowship"), TEXT("Radar"), TEXT("LinkStatus"), TEXT("Target"), TEXT("Chat"),
		TEXT("Chat.Combat"), TEXT("JumpBar"), TEXT("ItemShortcuts"), TEXT("ActionBar"), TEXT("MenuBar"), TEXT("Experience"),
		TEXT("WorldTooltip")};
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(HudOrder)); ++Index)
	{
		const FAcUiPanelZ Z = Resolve(HudOrder[Index]);
		const FString Id = HudOrder[Index].ToString();
		TestTrue(FString::Printf(TEXT("%s is in the HUD band"), *Id), Z.Normal >= HudFirst && Z.Normal <= HudLast);
		TestTrue(FString::Printf(TEXT("%s edits in the edited HUD band"), *Id),
			Z.LayoutEdit >= HudEditFirst && Z.LayoutEdit <= HudEditLast);
		if (Index > 0)
		{
			TestTrue(FString::Printf(TEXT("%s paints above %s"), *Id, *HudOrder[Index - 1].ToString()),
				Z.Normal > Resolve(HudOrder[Index - 1]).Normal);
		}
		if (Index > 1)
		{
			TestTrue(FString::Printf(TEXT("%s keeps its edit order"), *Id),
				Z.LayoutEdit > Resolve(HudOrder[Index - 1]).LayoutEdit);
		}
	}
	TestEqual(TEXT("Vitals takes the top edited HUD row, as before P2"),
		Resolve(TEXT("Vitals")).LayoutEdit, HudEditFirst + static_cast<int32>(EHudRow::Count) - 1);

	TSet<int32> WindowZs;
	int32 WindowCount = 0;
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		const FAcUiPanelZ Z = Resolve(Descriptor.Id);
		const FString Id = Descriptor.Id.ToString();
		switch (Descriptor.Tier)
		{
		case EAcUiTier::Hud:
			if (Descriptor.DefaultZone == EAcUiZone::Notifications)
			{
				// F6b: the centre-screen lines paint above every window, in both layout modes.
				// The messages also over everything else there, open menus included (#10470).
				const int32 Band = Id == TEXT("Notifications") ? GameMessages : AcUiZBands::Notifications;
				TestTrue(FString::Printf(TEXT("%s is in its band above the windows"), *Id),
					Z.Normal == Band && Z.LayoutEdit == Band);
				break;
			}
			if (Descriptor.Id == AcUiPanels::EditHudPanelId)
			{
				// ADR 0046 P5-1: the Edit HUD toolbar exists only while editing, over the edited HUD.
				TestTrue(TEXT("the Edit HUD toolbar is in the Edit HUD band, over the edited HUD"),
					Z.Normal == EditHudToolbar && Z.LayoutEdit == EditHudToolbar && EditHudToolbar > ModHudEdit);
				break;
			}
			TestTrue(FString::Printf(TEXT("%s has a HUD row"), *Id), Z.Normal >= HudFirst && Z.Normal <= HudLast);
			TestTrue(FString::Printf(TEXT("%s edits over every window (Q11(a))"), *Id),
				HostedUmg(Z.LayoutEdit) > HostedUmg(WindowLast) && HostedUmg(Z.LayoutEdit) > HostedUmg(Notifications));
			break;
		case EAcUiTier::Window:
		case EAcUiTier::Contextual:
			++WindowCount;
			WindowZs.Add(Z.Normal);
			TestTrue(FString::Printf(TEXT("%s is in the window band"), *Id),
				Z.Normal >= WindowFirst && Z.Normal <= WindowLast);
			TestEqual(FString::Printf(TEXT("%s stays put while editing"), *Id), Z.LayoutEdit, Z.Normal);
			break;
		case EAcUiTier::Shell:
			TestFalse(FString::Printf(TEXT("%s is a shell, not a panel"), *Id), Z.IsValid());
			break;
		}
	}
	TestEqual(TEXT("no two windows share a z"), WindowZs.Num(), WindowCount);
	TestEqual(TEXT("the first window row is the band's first z"), Resolve(TEXT("Inventory")).Normal, WindowFirst);

	const FAcUiPanelZ Mod = Resolve(TEXT("SomeMod"), EAcUiPresentSource::ModExtension);
	TestEqual(TEXT("a mod extension shares the mod band"), Mod.Normal, ModHud);
	TestEqual(TEXT("and the edited mod band"), Mod.LayoutEdit, ModHudEdit);
	TestEqual(TEXT("an unregistered first-party id joins the mod band"), Resolve(TEXT("Unregistered")).Normal, ModHud);

	TestEqual(TEXT("a mod reusing a registered id is keyed Mod.<id>"),
		UAcUiWindowManager::ResolvePresentedId(TEXT("Inventory"), EAcUiPresentSource::ModExtension),
		FName(TEXT("Mod.Inventory")));
	TestEqual(TEXT("a mod's own id is kept"),
		UAcUiWindowManager::ResolvePresentedId(TEXT("SomeMod"), EAcUiPresentSource::ModExtension),
		FName(TEXT("SomeMod")));
	TestEqual(TEXT("a first-party panel keeps its id"),
		UAcUiWindowManager::ResolvePresentedId(TEXT("Inventory"), EAcUiPresentSource::FirstParty),
		FName(TEXT("Inventory")));
	TestEqual(TEXT("a mod keyed Mod.<id> stays in the mod band"),
		Resolve(TEXT("Mod.Inventory"), EAcUiPresentSource::ModExtension).Normal, ModHud);
	return true;
}

namespace
{
	FAcUiEscapeWindow UiEscapeWindow(const TCHAR* Id, bool bShown = true, bool bDismissable = true,
		bool bHasClose = true, bool bPendingConfirmation = false)
	{
		FAcUiEscapeWindow Window;
		Window.Id = Id;
		Window.bEffectivelyShown = bShown;
		Window.bDismissable = bDismissable;
		Window.bHasCloseHook = bHasClose;
		Window.bHasPendingConfirmation = bPendingConfirmation;
		return Window;
	}

	/** Each step's label, in order, joined by " | ". */
	FString UiEscapeLabels(const TArray<FAcUiEscapeStep>& Steps)
	{
		TArray<FString> Labels;
		for (const FAcUiEscapeStep& Step : Steps)
		{
			Labels.Add(AcUiEscape::DescribeStep(Step));
		}
		return FString::Join(Labels, TEXT(" | "));
	}
}

// ADR 0046 P2 S9, P3: the Escape order derived from what is open. Windows are tried top first,
// only while effectively shown, each by its own dismissal and then its Close hook (so a window
// with nothing of its own to dismiss closes on the same Escape); a drag-drop and open menus come
// before any window; nothing consumed opens the System Menu.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerEscapeOrderTest,
	"Mattekar.UI.WindowManager.EscapeOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerEscapeOrderTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	TArray<FAcUiEscapeStep> Steps;
	AcUiEscape::BuildWindowEscapeOrder({UiEscapeWindow(TEXT("Inventory")), UiEscapeWindow(TEXT("Magic")),
		UiEscapeWindow(TEXT("Journal"))}, Steps);
	TestEqual(TEXT("windows are tried top first (the stack's last window first), each dismissed then closed"),
		UiEscapeLabels(Steps), FString(TEXT("Journal (dismiss) | Journal (close) | Magic (dismiss) | Magic (close) | "
			"Inventory (dismiss) | Inventory (close)")));

	Steps.Reset();
	AcUiEscape::BuildWindowEscapeOrder({UiEscapeWindow(TEXT("Inventory")),
		UiEscapeWindow(TEXT("Magic"), false), UiEscapeWindow(TEXT("Journal"), false)}, Steps);
	TestEqual(TEXT("a window that is not effectively shown (hidden, or ShowHUD off) is skipped"),
		UiEscapeLabels(Steps), FString(TEXT("Inventory (dismiss) | Inventory (close)")));

	Steps.Reset();
	AcUiEscape::BuildWindowEscapeOrder({UiEscapeWindow(TEXT("HousingContext"), true, false, false),
		UiEscapeWindow(TEXT("ExternalContainer"), true, false, true),
		UiEscapeWindow(TEXT("CraftingSalvage"), true, true, true)}, Steps);
	TestEqual(TEXT("DismissForEscape before the Close hook; a window with neither is skipped"),
		UiEscapeLabels(Steps), FString(TEXT("CraftingSalvage (dismiss) | CraftingSalvage (close) | ExternalContainer (close)")));
	TestTrue(TEXT("the steps carry their kinds"), Steps.Num() == 3 &&
		Steps[0].Kind == EAcUiEscapeStepKind::WindowDismiss && Steps[1].Kind == EAcUiEscapeStepKind::WindowClose &&
		Steps[2].Kind == EAcUiEscapeStepKind::WindowClose);

	// A window with nothing of its own to dismiss (on the kit) is closed, unless a kit
	// confirmation in it is asking: that is dismissed first.
	Steps.Reset();
	AcUiEscape::BuildWindowEscapeOrder({UiEscapeWindow(TEXT("Journal"), true, false, true)}, Steps);
	TestEqual(TEXT("a kit window with nothing pending is closed"), UiEscapeLabels(Steps),
		FString(TEXT("Journal (close)")));
	Steps.Reset();
	AcUiEscape::BuildWindowEscapeOrder({UiEscapeWindow(TEXT("Journal"), true, false, true, true)}, Steps);
	TestEqual(TEXT("its pending confirmation is dismissed before it closes"), UiEscapeLabels(Steps),
		FString(TEXT("Journal (dismiss) | Journal (close)")));

	FAcUiEscapeInputs Inputs;
	Inputs.SurfacesTopFirst = {TEXT("Chat"), TEXT("PreWorld")};
	Inputs.WindowsBottomFirst = {UiEscapeWindow(TEXT("Inventory")), UiEscapeWindow(TEXT("Map"))};
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestEqual(TEXT("surfaces newest first, windows top first, then the System Menu opens"), UiEscapeLabels(Steps),
		FString(TEXT("Chat | PreWorld | Map (dismiss) | Map (close) | Inventory (dismiss) | Inventory (close) | "
			"SystemMenu(opened)")));
	TestTrue(TEXT("a surface step indexes the surface list"),
		Steps[1].Kind == EAcUiEscapeStepKind::Surface && Steps[1].SurfaceIndex == 1);

	// ADR 0046 section 6: 4a, the window holding the keyboard claim dismisses its prompt first
	// (even below the top window); 4b, text entry in a window hands the keyboard back.
	Inputs.SurfacesTopFirst.Reset();
	Inputs.KeyboardClaimOwner = TEXT("Inventory");
	Inputs.TextEntryWindow = TEXT("Map");
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestEqual(TEXT("the claim owner's prompt, then text entry, then the windows top first"), UiEscapeLabels(Steps),
		FString(TEXT("Inventory (confirmation) | Map text entry | Map (dismiss) | Map (close) | Inventory (dismiss) | "
			"Inventory (close) | SystemMenu(opened)")));
	TestTrue(TEXT("the claim and text entry steps carry their kinds"), Steps.Num() > 1 &&
		Steps[0].Kind == EAcUiEscapeStepKind::ClaimDismiss && Steps[1].Kind == EAcUiEscapeStepKind::TextEntry);
	Inputs.WindowsBottomFirst = {UiEscapeWindow(TEXT("Inventory"), false), UiEscapeWindow(TEXT("Map"), false)};
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestEqual(TEXT("a claim or text entry in a window that is not effectively shown is skipped"),
		UiEscapeLabels(Steps), FString(TEXT("SystemMenu(opened)")));
	Inputs.KeyboardClaimOwner = NAME_None;
	Inputs.TextEntryWindow = NAME_None;
	Inputs.SurfacesTopFirst = {TEXT("Chat")};

	Inputs.bMenusVisible = true;
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestEqual(TEXT("an open menu is dismissed before any surface or window"), UiEscapeLabels(Steps),
		FString(TEXT("Menus(dismissed)")));
	Inputs.bDragDropping = true;
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestEqual(TEXT("a drag-drop in flight passes Escape through for Slate to cancel"), UiEscapeLabels(Steps),
		FString(TEXT("DragDrop(passed)")));
	Inputs.bSystemMenuOpen = true;
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestEqual(TEXT("an open System Menu takes Escape before everything"), UiEscapeLabels(Steps),
		FString(TEXT("SystemMenu(handled)")));

	AcUiEscape::BuildEscapePlan(FAcUiEscapeInputs(), Steps);
	TestEqual(TEXT("with nothing open Escape opens the System Menu"), UiEscapeLabels(Steps),
		FString(TEXT("SystemMenu(opened)")));
	return true;
}

// #3514: the world a drag's operation belongs to ending cancels the drag, so its picture never paints art
// that world's teardown freed; another world ending leaves the drag alone. A real Slate drag, started as a
// slot starts one, from a widget hosted in a transient (never shown) window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerCancelDragInWorldTest,
	"Mattekar.UI.WindowManager.CancelDragInWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerCancelDragInWorldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized() || FSlateApplication::Get().IsDragDropping())
	{
		AddInfo(TEXT("Slate is not initialized, or a drag is already in flight; no drag can be started here."));
		return true;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	FHudLayoutTestViewport Viewport;
	UWorld* Other = CreateHudLayoutTestWorld(EWorldType::GamePreview);
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(Other); };
	UAcSocialRequestWidget* Source = CreateWidget<UAcSocialRequestWidget>(Viewport.World,
		UAcSocialRequestWidget::StaticClass());
	if (!TestNotNull(TEXT("the drag's source widget"), Source))
	{
		return false;
	}
	const TSharedRef<SWindow> Window = SNew(SWindow)
		.ClientSize(FVector2D(200.0, 200.0))
		.SizingRule(ESizingRule::FixedSize)
		[
			Source->TakeWidget()
		];
	Slate.AddWindow(Window, false);
	ON_SCOPE_EXIT
	{
		if (Slate.IsDragDropping())
		{
			Slate.CancelDragDrop();
		}
		Slate.RequestDestroyWindow(Window);
	};
	Window->SlatePrepass(1.0f);
	const TSharedPtr<SObjectWidget> SourceWidget = StaticCastSharedPtr<SObjectWidget>(Source->GetCachedWidget());
	if (!TestTrue(TEXT("the source is built"), SourceWidget.IsValid()))
	{
		return false;
	}
	// A window that is never shown is not on Slate's path search; a drag starts with only a path under the
	// pointer (its window), and an empty event path routes the start's drag-enter to no widget.
	FArrangedChildren Arranged(EVisibility::Visible);
	Arranged.AddWidget(FArrangedWidget(Window, Window->GetWindowGeometryInScreen()));
	const FWidgetPath UnderPointer(Window, Arranged);

	UDragDropOperation* Operation = NewObject<UDragDropOperation>(Viewport.World);
	const FVector2D At(10.0, 10.0);
	const FPointerEvent Press(0, At, At, TSet<FKey>{EKeys::LeftMouseButton}, EKeys::LeftMouseButton, 0.0f,
		FModifierKeysState());
	const TSharedRef<FUMGDragDropOp> Drag = FUMGDragDropOp::New(Operation, Press.GetPointerIndex(), At, At, 1.0f,
		SourceWidget);
	Slate.ProcessReply(FWidgetPath(), FReply::Handled().BeginDragDrop(Drag), &UnderPointer, &Press, Press.GetUserIndex());
	if (!TestTrue(TEXT("the drag is in flight"), Slate.IsDragDropping()))
	{
		return false;
	}
	TestFalse(TEXT("another world ending does not cancel it"), UAcUiWindowManager::CancelDragInWorld(*Other));
	TestTrue(TEXT("so it is still in flight"), Slate.IsDragDropping());
	TestTrue(TEXT("its own world ending cancels it"), UAcUiWindowManager::CancelDragInWorld(*Viewport.World));
	TestFalse(TEXT("and no drag is left to paint"), Slate.IsDragDropping());
	TestFalse(TEXT("with none in flight there is nothing to cancel"),
		UAcUiWindowManager::CancelDragInWorld(*Viewport.World));
	return true;
}

#endif
