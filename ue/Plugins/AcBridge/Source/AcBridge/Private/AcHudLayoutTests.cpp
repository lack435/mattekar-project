#include "AcCharacterSheet.h"
#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcHudPanelViewport.h"
#include "AcJournalWidget.h"
#include "AcJumpBar.h"
#include "AcMagicWidget.h"
#include "AcMapWindow.h"
#include "AcSocialWidget.h"
#include "AcUiCommand.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "AcVendorWidget.h"
#include "Kit/AcUiWindowFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetTree.h"
#include "Dom/JsonObject.h"
#include "Components/SizeBox.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SWidget.h"

#include "AcHudLayoutTestViewport.h"

/** The authored size of a panel's resizable frame, or zero when the frame is missing. */
static FVector2D ReadAuthoredFrameSize(const UUserWidget& Panel, FName FrameName)
{
	const USizeBox* Frame = Panel.WidgetTree != nullptr
		? Cast<USizeBox>(Panel.WidgetTree->FindWidget(FrameName)) : nullptr;
	return Frame != nullptr ? FVector2D(Frame->GetWidthOverride(), Frame->GetHeightOverride())
		: FVector2D::ZeroVector;
}

// Regression: a panel that sets its layout root before its resizable root never captured its
// default size, so ac.HudLayoutReset could not restore a resized window. The vendor window is
// the panel under test because its construction is null-safe without a bridge (an unbound
// window just collapses); the inventory's adds a world drop target to any live game viewport.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutDefaultResizableSizeTest,
	"Mattekar.UI.HudLayout.DefaultResizableSizeCaptured",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutDefaultResizableSizeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = CreateHudLayoutTestWorld();
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(World); };

	UAcVendorWidget* Vendor = CreateWidget<UAcVendorWidget>(World, UAcVendorWidget::StaticClass());
	if (!TestNotNull(TEXT("the vendor window is created"), Vendor))
	{
		return false;
	}
	// TakeWidget runs RebuildWidget (SetHudLayoutRoot, then SetHudResizableRoot) and then
	// NativeConstruct, exactly as AddToViewport does.
	TSharedPtr<SWidget> Slate = Vendor->TakeWidget();
	ON_SCOPE_EXIT
	{
		Vendor->ReleaseSlateResources(true);
		Slate.Reset();
	};

	const FVector2D Authored = ReadAuthoredFrameSize(*Vendor, TEXT("VendorFrame"));
	TestTrue(TEXT("the vendor frame has an authored size"), Authored.X > 0.0f && Authored.Y > 0.0f);

	const FAcHudPanelDiagnostics Diagnostics = Vendor->GetHudPanelDiagnostics();
	TestTrue(TEXT("the frame is the panel's resizable root"), Diagnostics.bResizable);
	TestTrue(TEXT("construction captured the default resizable size"),
		Diagnostics.bCapturedDefaultResizableSize);
	TestEqual(TEXT("the captured default is the authored width"),
		Diagnostics.DefaultResizableSize.X, Authored.X);
	TestEqual(TEXT("the captured default is the authored height"),
		Diagnostics.DefaultResizableSize.Y, Authored.Y);
	return true;
}

// The same construction order must not give the Map a reset size: each open sizes it from the
// viewport, and its authored 1100x760 units would overrun small viewports and high UI scales
// if ac.HudLayoutReset forced them. The reset leaves the Map's size alone, as before P1.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutMapKeepsSizeOnResetTest,
	"Mattekar.UI.HudLayout.MapKeepsSizeOnReset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutMapKeepsSizeOnResetTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = CreateHudLayoutTestWorld();
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(World); };

	UAcMapWindow* Map = CreateWidget<UAcMapWindow>(World, UAcMapWindow::StaticClass());
	if (!TestNotNull(TEXT("the map window is created"), Map))
	{
		return false;
	}
	TSharedPtr<SWidget> Slate = Map->TakeWidget();
	ON_SCOPE_EXIT
	{
		Map->ReleaseSlateResources(true);
		Slate.Reset();
	};

	const FVector2D Authored = ReadAuthoredFrameSize(*Map, TEXT("MapFrame"));
	TestTrue(TEXT("the map frame has an authored size"), Authored.X > 0.0f && Authored.Y > 0.0f);
	const FAcHudPanelDiagnostics Diagnostics = Map->GetHudPanelDiagnostics();
	TestTrue(TEXT("the map frame is resizable"), Diagnostics.bResizable);
	TestFalse(TEXT("the map captured no reset size, so ac.HudLayoutReset keeps its size"),
		Diagnostics.bCapturedDefaultResizableSize);
	return true;
}

// Regression: toggling HUD layout mode moved each open panel to its other z-order by removing
// and re-adding it to the viewport. That destroyed the panel's Slate widget, so NativeDestruct
// dropped its layout roots and owner bindings: an open Inventory vanished on unlock and could
// not be reopened. The toggle now restacks the panel's viewport host in place.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutToggleKeepsPanelTest,
	"Mattekar.UI.HudLayout.LayoutToggleKeepsPanel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutToggleKeepsPanelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Unlocked =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	if (!TestNotNull(TEXT("the layout-mode override exists"), Unlocked))
	{
		return false;
	}
	// Written and restored at the override's current priority, so the test leaves no trace.
	const int32 PriorUnlocked = Unlocked->GetInt();
	const EConsoleVariableFlags SetBy =
		static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Unlocked->Set(PriorUnlocked, SetBy); };
	FHudLayoutTestViewport Viewport;
	UAcVendorWidget* Vendor =
		CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
	if (!TestNotNull(TEXT("the vendor window is created"), Vendor))
	{
		return false;
	}
	ON_SCOPE_EXIT { Vendor->RemoveFromParent(); };

	// Only the restack is under test, so the vendor takes the first HUD row's two z-orders
	// (a window's are equal), under a mod panel's host between them.
	constexpr int32 NormalZ = AcUiZBands::HudFirst;
	constexpr int32 EditZ = AcUiZBands::HudEditFirst;
	const TSharedRef<SSpacer> OtherWindow = SNew(SSpacer);
	Viewport.Layer->AddSlot(AcUiZBands::HostedUmg(AcUiZBands::ModHud))[OtherWindow];
	Unlocked->Set(0, SetBy);
	Vendor->ConfigureHudViewportZOrders(NormalZ, EditZ);
	Vendor->AddToViewport(NormalZ);
	// Weak references only, so a teardown during a toggle is observable.
	const TWeakPtr<SWidget> Slate = Vendor->GetCachedWidget();
	const TWeakPtr<SWidget> Host = Slate.IsValid() ? Slate.Pin()->GetParentWidget() : nullptr;
	const int32 HostCount = Viewport.Layer->GetNumWidgets();
	TestEqual(TEXT("the vendor is hosted at its normal z-order"),
		ReadOverlayZOrder(*Viewport.Layer, Host.Pin()), AcUiZBands::HostedUmg(NormalZ));

	// ConfigureHudViewportZOrders applies the current mode, as NativeTick's queued update does.
	Unlocked->Set(1, SetBy);
	Vendor->ConfigureHudViewportZOrders(NormalZ, EditZ);
	TestTrue(TEXT("unlocking keeps the vendor's Slate widget"),
		Slate.IsValid() && Vendor->GetCachedWidget() == Slate.Pin());
	TestEqual(TEXT("unlocking moves the same host to the edit z-order"),
		ReadOverlayZOrder(*Viewport.Layer, Host.Pin()), AcUiZBands::HostedUmg(EditZ));
	TestTrue(TEXT("the vendor now paints above the other window"),
		FindOverlayChild(*Viewport.Layer, Host.Pin()) > FindOverlayChild(*Viewport.Layer, OtherWindow));
	TestTrue(TEXT("the vendor is still resizable"), Vendor->GetHudPanelDiagnostics().bResizable);

	Unlocked->Set(0, SetBy);
	Vendor->ConfigureHudViewportZOrders(NormalZ, EditZ);
	TestTrue(TEXT("locking keeps the vendor's Slate widget"),
		Slate.IsValid() && Vendor->GetCachedWidget() == Slate.Pin());
	TestEqual(TEXT("locking moves the same host back to the normal z-order"),
		ReadOverlayZOrder(*Viewport.Layer, Host.Pin()), AcUiZBands::HostedUmg(NormalZ));
	TestTrue(TEXT("the vendor paints under the other window again"),
		FindOverlayChild(*Viewport.Layer, Host.Pin()) < FindOverlayChild(*Viewport.Layer, OtherWindow));
	TestTrue(TEXT("the vendor is still resizable after locking"),
		Vendor->GetHudPanelDiagnostics().bResizable);
	TestEqual(TEXT("the toggles add and drop no viewport host"),
		Viewport.Layer->GetNumWidgets(), HostCount);

	TestFalse(TEXT("a widget without a viewport host is left alone"),
		AcHudPanelViewport::RestackViewportHost(SNew(SSpacer), 3));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLookedPastTest, "Mattekar.UI.HudLayout.LookedPastDrawsNothing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLookedPastTest::RunTest(const FString&)
{
	FHudLayoutTestViewport Viewport;
	UAcVendorWidget* Vendor = CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
	ON_SCOPE_EXIT { Vendor->RemoveFromParent(); };
	Vendor->AddToViewport();
	Vendor->SetVisibility(ESlateVisibility::SelfHitTestInvisible);
	const TSharedPtr<SWidget> Slate = Vendor->GetCachedWidget();
	const auto IsDrawn = [&Slate]()
	{
		Slate->MarkPrepassAsDirty();
		Slate->SlatePrepass(1.0f);
		// The window's own widget, the box that settles its layout, and the box that shows it.
		TSharedPtr<SWidget> Each = Slate;
		for (int32 Depth = 0; Depth < 3 && Each; ++Depth)
		{
			if (!Each->GetVisibility().IsVisible())
			{
				return false;
			}
			Each = Each->GetChildren()->Num() > 0 ? Each->GetChildren()->GetChildAt(0).ToSharedPtr() : nullptr;
		}
		return true;
	};
	const bool bShown = Vendor->IsEffectivelyShown();
	TestTrue(TEXT("the window is drawn"), IsDrawn());
	Vendor->SetLookedPast(true);
	TestFalse(TEXT("looked past, it is not"), IsDrawn());
	TestTrue(TEXT("it is still the same open window"), Vendor->IsEffectivelyShown() == bShown && Vendor->GetCachedWidget() == Slate);
	Vendor->SetLookedPast(false);
	TestTrue(TEXT("and is drawn again after"), IsDrawn());
	return true;
}

// Regression: the Map configured its z-order from NativeConstruct, which runs inside its own
// AddToViewport after the viewport subsystem already counts it as added. Re-adding it there
// hosted the map twice; closing removed one host, so every closed map window stayed alive.
// Present now configures it before the add.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutMapHostedOnceTest,
	"Mattekar.UI.HudLayout.MapHostedOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutMapHostedOnceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FHudLayoutTestViewport Viewport;
	UAcMapWindow* Map = CreateWidget<UAcMapWindow>(Viewport.World, UAcMapWindow::StaticClass());
	if (!TestNotNull(TEXT("the map window is created"), Map))
	{
		return false;
	}
	// UMattekarMapSubsystem::OpenMap presents a fresh window and CloseMap removes it.
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	// The hosts other than the world's shared tooltip surface, which the Map's icon controls create.
	const auto WindowHosts = [&Viewport]()
	{
		int32 Count = 0;
		FChildren* Children = Viewport.Layer->GetChildren();
		for (int32 Index = 0; Index < Children->Num(); ++Index)
		{
			const int32 ZOrder = static_cast<const SOverlay::FOverlaySlot&>(Children->GetSlotAt(Index)).GetZOrder();
			Count += ZOrder == AcUiZBands::HostedUmg(AcUiZBands::Tooltip) ? 0 : 1;
		}
		return Count;
	};
	TestTrue(TEXT("the map is presented"), WindowManager->Present(Map));
	const TWeakPtr<SWidget> Slate = Map->GetCachedWidget();
	TestEqual(TEXT("opening the map adds one viewport host"), WindowHosts(), 1);
	TestEqual(TEXT("the map is hosted in the window band"),
		ReadOverlayZOrder(*Viewport.Layer, Slate.IsValid() ? Slate.Pin()->GetParentWidget() : nullptr),
		AcUiZBands::HostedUmg(UAcUiWindowManager::ResolvePanelZ(TEXT("Map"),
			EAcUiPresentSource::FirstParty).Normal));
	TestTrue(TEXT("presenting it again adds nothing"), WindowManager->Present(Map));
	TestEqual(TEXT("still one viewport host"), WindowHosts(), 1);
	Map->RemoveFromParent();
	TestEqual(TEXT("closing the map leaves no host behind"), WindowHosts(), 0);
	TestFalse(TEXT("closing the map releases its Slate widget"), Slate.IsValid());
	return true;
}

// ADR 0046 P2 S8: Present puts each panel in its band (AcUiZBands.h) once, and applies the mod
// id rule. The vendor window is the null-safe window; a third jump bar stands in for an unframed
// mod extension that reuses a first-party id (a framed one is a window, in the window band).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerPresentTest,
	"Mattekar.UI.WindowManager.Present",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerPresentTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiZBands;
	IConsoleVariable* Unlocked =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	if (!TestNotNull(TEXT("the layout-mode override exists"), Unlocked))
	{
		return false;
	}
	const int32 PriorUnlocked = Unlocked->GetInt();
	const EConsoleVariableFlags SetBy =
		static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Unlocked->Set(PriorUnlocked, SetBy); };
	Unlocked->Set(0, SetBy);
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(Viewport.World, UAcJumpBarWidget::StaticClass());
	UAcJumpBarWidget* EditedJumpBar =
		CreateWidget<UAcJumpBarWidget>(Viewport.World, UAcJumpBarWidget::StaticClass());
	UAcVendorWidget* Vendor = CreateWidget<UAcVendorWidget>(Viewport.World, UAcVendorWidget::StaticClass());
	UAcJumpBarWidget* ModPanel = CreateWidget<UAcJumpBarWidget>(Viewport.World, UAcJumpBarWidget::StaticClass());
	if (!TestTrue(TEXT("the panels are created"), JumpBar && EditedJumpBar && Vendor && ModPanel))
	{
		return false;
	}
	UUserWidget* const Panels[] = {JumpBar, EditedJumpBar, Vendor, ModPanel};
	ON_SCOPE_EXIT
	{
		for (UUserWidget* Panel : Panels)
		{
			Panel->RemoveFromParent();
		}
	};

	TestTrue(TEXT("the jump bar is presented"), WindowManager->Present(JumpBar));
	TestTrue(TEXT("the vendor is presented"), WindowManager->Present(Vendor));
	TestTrue(TEXT("the mod panel is presented"),
		WindowManager->Present(ModPanel, EAcUiPresentSource::ModExtension));
	TestEqual(TEXT("a HUD element takes its row"), ReadPanelHostZOrder(*Viewport.Layer, *JumpBar),
		HostedUmg(HudZ(EHudRow::JumpBar)));
	const int32 VendorZ = ReadPanelHostZOrder(*Viewport.Layer, *Vendor);
	TestTrue(TEXT("a window is in the window band"),
		VendorZ >= HostedUmg(WindowFirst) && VendorZ <= HostedUmg(WindowLast));
	TestEqual(TEXT("at its registry row"), VendorZ, HostedUmg(UAcUiWindowManager::ResolvePanelZ(
		TEXT("Vendor"), EAcUiPresentSource::FirstParty).Normal));
	TestEqual(TEXT("a mod extension is in the shared mod band"),
		ReadPanelHostZOrder(*Viewport.Layer, *ModPanel), HostedUmg(ModHud));
	TestEqual(TEXT("a mod reusing a first-party id is keyed Mod.<id>"),
		ModPanel->GetHudPanelId(), FName(TEXT("Mod.JumpBar")));
	TestEqual(TEXT("the first-party panel keeps its id"), Vendor->GetHudPanelId(), FName(TEXT("Vendor")));
	const auto IndexOf = [&Viewport](const UUserWidget& Panel)
	{
		const TSharedPtr<SWidget> Slate = Panel.GetCachedWidget();
		return FindOverlayChild(*Viewport.Layer, Slate.IsValid() ? Slate->GetParentWidget() : nullptr);
	};
	TestTrue(TEXT("the HUD paints under the mod band, and the mod band under windows"),
		IndexOf(*JumpBar) < IndexOf(*ModPanel) && IndexOf(*ModPanel) < IndexOf(*Vendor));

	const int32 Hosts = Viewport.Layer->GetNumWidgets();
	const TWeakPtr<SWidget> VendorSlate = Vendor->GetCachedWidget();
	TestTrue(TEXT("presenting a panel again succeeds"), WindowManager->Present(Vendor));
	TestEqual(TEXT("and adds no host"), Viewport.Layer->GetNumWidgets(), Hosts);
	TestTrue(TEXT("and keeps its Slate widget"),
		VendorSlate.IsValid() && Vendor->GetCachedWidget() == VendorSlate.Pin());
	TestTrue(TEXT("the manager knows what it presented"), WindowManager->IsPresented(Vendor));

	// A second jump bar, so the first leaves (one panel per id is on the viewport).
	JumpBar->RemoveFromParent();
	Unlocked->Set(1, SetBy);
	TestTrue(TEXT("a HUD element is presented while editing"), WindowManager->Present(EditedJumpBar));
	TestEqual(TEXT("at its edit row"), ReadPanelHostZOrder(*Viewport.Layer, *EditedJumpBar),
		HostedUmg(HudEditZ(EHudRow::JumpBar)));
	TestFalse(TEXT("nothing is presented without a panel"), WindowManager->Present(nullptr));
	return true;
}

// ADR 0046 P2 (C5): the five windows hosted their viewport-sized UserWidget Visible, so the
// whole viewport under an open Magic, Journal, Social, CharacterSheet or HousingContext took
// clicks meant for Inventory and the world. Open, only the frame takes clicks. Housing opens
// only from a live housing context and shares the change; the four here open standalone.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutWindowRootsPassClicksTest,
	"Mattekar.UI.HudLayout.WindowRootsPassClicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutWindowRootsPassClicksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWorld* World = CreateHudLayoutTestWorld();
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(World); };

	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(World, UAcJournalWidget::StaticClass());
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(World, UAcSocialWidget::StaticClass());
	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(World, UAcCharacterSheetWidget::StaticClass());
	if (!TestTrue(TEXT("the four windows are created"), Magic && Journal && Social && Sheet))
	{
		return false;
	}
	UAcHudPanel* const Windows[] = {Magic, Journal, Social, Sheet};
	TArray<TSharedPtr<SWidget>> Slate;
	ON_SCOPE_EXIT
	{
		for (UAcHudPanel* Window : Windows)
		{
			Window->ReleaseSlateResources(true);
		}
		Slate.Reset();
	};
	for (UAcHudPanel* Window : Windows)
	{
		Slate.Add(Window->TakeWidget());
	}
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	Social->SetSocialOpen(true);
	Sheet->SetCharacterSheetOpen(true);
	for (UAcHudPanel* Window : Windows)
	{
		const FString Id = Window->GetHudPanelId().ToString();
		TestTrue(FString::Printf(TEXT("%s is shown once open"), *Id), Window->IsVisible());
		TestTrue(FString::Printf(TEXT("%s's root passes clicks to what lies under it"), *Id),
			Window->GetVisibility() == ESlateVisibility::SelfHitTestInvisible);
		TestTrue(FString::Printf(TEXT("%s reports no hit-testable root"), *Id),
			Window->MeasureLayoutFacts().RootHitTestWidget.IsNone());
	}
	// The layout check's fact sees the old defect.
	Magic->SetVisibility(ESlateVisibility::Visible);
	TestEqual(TEXT("a Visible root is reported by the panel's class"),
		Magic->MeasureLayoutFacts().RootHitTestWidget, FName(TEXT("AcMagicWidget")));
	return true;
}

// The jump bar showed its viewport-sized root Visible while the layout was unlocked, the mode
// users drag panels in, so it swallowed every press outside the other panels' frames. The
// injected grip carries its drag.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutUnlockedJumpBarPassesClicksTest,
	"Mattekar.UI.HudLayout.UnlockedJumpBarPassesClicks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutUnlockedJumpBarPassesClicksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Unlocked =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	if (!TestNotNull(TEXT("the layout-mode override exists"), Unlocked))
	{
		return false;
	}
	const int32 PriorUnlocked = Unlocked->GetInt();
	const EConsoleVariableFlags SetBy =
		static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Unlocked->Set(PriorUnlocked, SetBy); };
	Unlocked->Set(1, SetBy);
	UWorld* World = CreateHudLayoutTestWorld();
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(World); };
	UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(World, UAcJumpBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the jump bar is created"), JumpBar))
	{
		return false;
	}
	TSharedPtr<SWidget> Slate = JumpBar->TakeWidget();
	ON_SCOPE_EXIT
	{
		JumpBar->ReleaseSlateResources(true);
		Slate.Reset();
	};
	JumpBar->SetChargeState(false, 0.0f);
	TestTrue(TEXT("the unlocked jump bar is shown"), JumpBar->IsVisible());
	TestTrue(TEXT("its root passes clicks to what lies under it"),
		JumpBar->GetVisibility() == ESlateVisibility::SelfHitTestInvisible);
	TestTrue(TEXT("it reports no hit-testable root"), JumpBar->MeasureLayoutFacts().RootHitTestWidget.IsNone());
	return true;
}

// The injected ':::' grip sits 18 units above the frame, outside the frame's pointer blocker, so
// a press on it reached world input (camera orbit, and selection on release). It is a blocker too.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutDragHandleBlocksTest,
	"Mattekar.UI.HudLayout.DragHandleBlocksWorldInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutDragHandleBlocksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Unlocked =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	if (!TestNotNull(TEXT("the layout-mode override exists"), Unlocked))
	{
		return false;
	}
	const int32 PriorUnlocked = Unlocked->GetInt();
	const EConsoleVariableFlags SetBy =
		static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Unlocked->Set(PriorUnlocked, SetBy); };
	Unlocked->Set(1, SetBy);
	UWorld* World = CreateHudLayoutTestWorld();
	ON_SCOPE_EXIT { DestroyHudLayoutTestWorld(World); };
	// The jump bar: an unframed HUD element keeps the injected grip (the windows adopted the window frame).
	UAcJumpBarWidget* JumpBar = CreateWidget<UAcJumpBarWidget>(World, UAcJumpBarWidget::StaticClass());
	if (!TestNotNull(TEXT("the jump bar is created"), JumpBar))
	{
		return false;
	}
	TSharedPtr<SWidget> Slate = JumpBar->TakeWidget();
	ON_SCOPE_EXIT
	{
		JumpBar->ReleaseSlateResources(true);
		Slate.Reset();
	};
	JumpBar->SetChargeState(false, 0.0f);
	UAcHudPanel* Panel = JumpBar;
	Panel->NativeTick(FGeometry(), 0.0f);
	UWidget* Handle = JumpBar->WidgetTree->FindWidget(TEXT("HudDragHandle"));
	if (!TestNotNull(TEXT("the frame has the injected grip"), Handle))
	{
		return false;
	}
	TestTrue(TEXT("the grip is shown while the layout is unlocked"), Handle->IsVisible());
	TestTrue(TEXT("the shown grip is a HUD pointer blocker"), UAcHudPanel::IsHudPointerBlockerRegistered(Handle));
	// The last reference to the panel's Slate widget runs NativeDestruct.
	JumpBar->ReleaseSlateResources(true);
	Slate.Reset();
	TestFalse(TEXT("destruction drops the grip's blocker"), UAcHudPanel::IsHudPointerBlockerRegistered(Handle));
	return true;
}

static TSharedPtr<FJsonObject> RunUiPointerCommand(UWorld& World, const TCHAR* Line, FString& OutError)
{
	TArray<FString> Tokens;
	FString(Line).ParseIntoArrayWS(Tokens);
	FJsonObject Params;
	AcUiCommand::FUiActionResult Result;
	if (!AcUiCommand::ParseConsoleArgs(Tokens, Params) ||
		!AcUiCommand::Execute(World, Params, Result, OutError))
	{
		return nullptr;
	}
	return Result.Json;
}

static FString ReadUiPointerReason(const TSharedPtr<FJsonObject>& Json)
{
	FString Result;
	FString Reason;
	if (!Json.IsValid() || !Json->TryGetStringField(TEXT("result"), Result) ||
		!Json->TryGetStringField(TEXT("reason"), Reason))
	{
		return FString();
	}
	return Result + TEXT(":") + Reason;
}

// ac_ui click and drag refuse before sending anything when the panel or widget cannot be
// pressed, and name why. The owned overlay never paints, so nothing here has geometry and no
// pointer event is ever sent from this test. It lives here, not beside the pure Pointer.* tests
// in AcUiCommandPointerTests.cpp, for FHudLayoutTestViewport's owned game viewport.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerPanelRefusalsTest,
	"Mattekar.UI.Pointer.PanelRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerPanelRefusalsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	IConsoleVariable* Unlocked =
		IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
	if (!TestNotNull(TEXT("the layout-mode override exists"), Unlocked))
	{
		return false;
	}
	const int32 PriorUnlocked = Unlocked->GetInt();
	const EConsoleVariableFlags SetBy =
		static_cast<EConsoleVariableFlags>(Unlocked->GetFlags() & ECVF_SetByMask);
	ON_SCOPE_EXIT { Unlocked->Set(PriorUnlocked, SetBy); };
	Unlocked->Set(0, SetBy);
	FHudLayoutTestViewport Viewport;
	UWorld& World = *Viewport.World;
	FString Error;

	TestNull(TEXT("click without a widget is malformed"),
		RunUiPointerCommand(World, TEXT("click CharacterSheet"), Error).Get());
	TestTrue(TEXT("the error names widget"), Error.Contains(TEXT("widget")));
	TestNull(TEXT("drag without dy is malformed"),
		RunUiPointerCommand(World, TEXT("drag CharacterSheet title 5"), Error).Get());
	TestNull(TEXT("a drag handle other than title, grip or widget is malformed"),
		RunUiPointerCommand(World, TEXT("drag CharacterSheet corner 5 5"), Error).Get());
	TestNull(TEXT("a drag beyond 10000 units is malformed"),
		RunUiPointerCommand(World, TEXT("drag CharacterSheet title 20000 5"), Error).Get());
	TestNull(TEXT("an unknown panel id is an error"),
		RunUiPointerCommand(World, TEXT("click NoSuchPanel Button"), Error).Get());
	TestEqual(TEXT("a registered panel that is not built"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("click CharacterSheet WindowClose"), Error)),
		FString(TEXT("refused:panel_missing")));

	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
	if (!TestNotNull(TEXT("the character sheet is created"), Sheet))
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Sheet);
	TestEqual(TEXT("a closed window"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("click CharacterSheet WindowClose"), Error)),
		FString(TEXT("refused:panel_not_visible")));
	Sheet->SetCharacterSheetOpen(true);
	TestEqual(TEXT("a widget the panel does not have"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("click CharacterSheet NoSuchWidget"), Error)),
		FString(TEXT("refused:widget_missing")));
	TestEqual(TEXT("a widget that is not a button (the frame's title)"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("click CharacterSheet WindowTitle"), Error)),
		FString(TEXT("refused:not_clickable")));
	const TSharedPtr<FJsonObject> Unpainted =
		RunUiPointerCommand(World, TEXT("click CharacterSheet WindowClose"), Error);
	TestEqual(TEXT("a button that was never laid out"), ReadUiPointerReason(Unpainted),
		FString(TEXT("refused:no_geometry")));
	TestFalse(TEXT("a refusal sends nothing, so it has no OS report"),
		Unpainted.IsValid() && Unpainted->HasField(TEXT("os_cursor_unchanged")));
	TestEqual(TEXT("a framed window drags with the HUD layout locked: its title bar was never laid out"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("drag CharacterSheet title 5 5"), Error)),
		FString(TEXT("refused:no_geometry")));

	// A panel not on the window frame (Chat, a HUD element) moves only with the HUD layout unlocked.
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>();
	ChatDomain->BindForTesting(Viewport.World, NewObject<UAcUiWindowManager>());
	ChatDomain->EnsureWindowsForTesting();
	if (!TestNotNull(TEXT("the chat window is created"), ChatDomain->GetPrimaryWindow()))
	{
		return false;
	}
	ON_SCOPE_EXIT { ChatDomain->OnBridgeLost(); };
	TestEqual(TEXT("an unframed panel's drag while the HUD layout is locked"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("drag Chat title 5 5"), Error)),
		FString(TEXT("refused:layout_locked")));
	Unlocked->Set(1, SetBy);
	TestEqual(TEXT("an unlocked drag whose handle was never laid out"),
		ReadUiPointerReason(RunUiPointerCommand(World, TEXT("drag Chat title 5 5"), Error)),
		FString(TEXT("refused:no_geometry")));
	return true;
}

// ADR 0046 P3: a closed window collapses at the panel, and a collapsed panel does not tick, so its
// pointer blockers stayed registered, visible, and painted where the window had been: a world click
// there was taken for a click on the HUD. A blocker counts only while its panel is shown.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutClosedWindowBlockersTest,
	"Mattekar.UI.HudLayout.ClosedWindowStopsBlocking",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutClosedWindowBlockersTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted blocker checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UAcHudPanel* Panel = Magic;
	Panel->NativeTick(Magic->GetCachedGeometry(), 0.0f);
	PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
	UAcUiWindowFrame* Frame = Magic->GetWindowFrame();
	if (!TestNotNull(TEXT("Magic has its frame"), Frame))
	{
		return false;
	}
	const FGeometry& FrameGeometry = Frame->GetCachedGeometry();
	const FVector2D Centre = FVector2D(FrameGeometry.LocalToAbsolute(FVector2D(FrameGeometry.GetLocalSize()) * 0.5));
	// A widget inside the window registered on its own, as the action bar's slots are.
	UWidget* SubBlocker = Frame;
	UAcHudPanel::RegisterHudPointerBlocker(SubBlocker);
	ON_SCOPE_EXIT { UAcHudPanel::UnregisterHudPointerBlocker(SubBlocker); };
	TArray<UWidget*> Blockers;
	UAcHudPanel::FindPointerBlockersAt(Centre, Blockers);
	TestTrue(TEXT("the open window's centre is over the HUD"), UAcHudPanel::IsPointerOverHud(Centre));
	TestTrue(TEXT("its sub-blocker is under the point"), Blockers.Contains(SubBlocker));
	TestTrue(TEXT("every blocker there belongs to Magic"), Blockers.Num() > 0 && !Blockers.ContainsByPredicate(
		[Magic](const UWidget* Blocker) { return UAcHudPanel::FindBlockerOwner(*Blocker) != Magic; }));

	// Close with no tick in between: the blockers are still registered, but no longer count.
	Magic->SetMagicOpen(false);
	TestFalse(TEXT("the window is closed"), Magic->IsEffectivelyShown());
	TestTrue(TEXT("its sub-blocker is still registered"), UAcHudPanel::IsHudPointerBlockerRegistered(SubBlocker));
	TestFalse(TEXT("the closed window's place is not over the HUD"), UAcHudPanel::IsPointerOverHud(Centre));
	UAcHudPanel::FindPointerBlockersAt(Centre, Blockers);
	TestEqual(TEXT("no blocker is under the point"), Blockers.Num(), 0);

	Magic->SetMagicOpen(true);
	TestTrue(TEXT("reopened, the window blocks again"), UAcHudPanel::IsPointerOverHud(Centre));
	return true;
}

// ADR 0046 P3: `ac.Ui hit <x> <y>` parses its point as numbers and needs both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcHudLayoutHitArgsTest,
	"Mattekar.UI.Command.HitArguments",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcHudLayoutHitArgsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FJsonObject Params;
	TestTrue(TEXT("hit 12.5 40 parses"), AcUiCommand::ParseConsoleArgs({TEXT("hit"), TEXT("12.5"), TEXT("40")}, Params));
	double X = 0.0;
	double Y = 0.0;
	TestTrue(TEXT("x is a number"), Params.TryGetNumberField(TEXT("x"), X) && FMath::IsNearlyEqual(X, 12.5));
	TestTrue(TEXT("y is a number"), Params.TryGetNumberField(TEXT("y"), Y) && FMath::IsNearlyEqual(Y, 40.0));
	FJsonObject PressParams;
	TestTrue(TEXT("press 30 41 parses as a point too"),
		AcUiCommand::ParseConsoleArgs({TEXT("press"), TEXT("30"), TEXT("41")}, PressParams) &&
		PressParams.TryGetNumberField(TEXT("x"), X) && PressParams.TryGetNumberField(TEXT("y"), Y) &&
		FMath::IsNearlyEqual(X, 30.0) && FMath::IsNearlyEqual(Y, 41.0));
	FHudLayoutTestViewport Viewport;
	for (const TCHAR* Line : {TEXT("hit 10"), TEXT("hit id=Magic")})
	{
		FString Error;
		TSharedPtr<FJsonObject> Json = RunUiPointerCommand(*Viewport.World, Line, Error);
		TestFalse(FString::Printf(TEXT("'%s' is refused"), Line), Json.IsValid());
		TestFalse(FString::Printf(TEXT("'%s' says why"), Line), Error.IsEmpty());
	}
	return true;
}

#endif
