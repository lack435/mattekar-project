#include "AcBarberDomain.h"
#include "AcCharacterDomain.h"
#include "AcCharacterSheet.h"
#include "AcChatDomain.h"
#include "AcCraftingDomain.h"
#include "AcFindTargetDomain.h"
#include "AcHousingDomain.h"
#include "AcInventoryDomain.h"
#include "AcJournalDomain.h"
#include "AcJournalWidget.h"
#include "AcMagicDomain.h"
#include "AcMagicWidget.h"
#include "AcMapDomain.h"
#include "AcMapWindow.h"
#include "AcMiniGameDomain.h"
#include "AcBookDomain.h"
#include "AcMusicDomain.h"
#include "AcSocialDomain.h"
#include "AcSocialWidget.h"
#include "AcTradeDomain.h"
#include "AcUiPanelRegistry.h"
#include "MattekarFeedbackSubsystem.h"
#include "Engine/GameInstance.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"

#include "AcHudLayoutTestViewport.h"

// ADR 0046 P2 S9, on a game viewport overlay the test owns (FHudLayoutTestViewport): the window
// stack, the restack in place, the raise on a press, the Escape steps the window manager runs,
// and the Map's open/close cycle. Magic, Journal, Social and the character sheet open
// standalone without a bridge. The raise test paints the overlay once offscreen so the frames
// have real geometry; the press itself is exercised live (ac_ui click and drag).

namespace
{
	/** A presented window's host z-order on the owned overlay. */
	int32 UiStackHostZ(const FHudLayoutTestViewport& Viewport, const UAcHudPanel& Panel)
	{
		return ReadPanelHostZOrder(*Viewport.Layer, Panel);
	}

	FString UiStackIds(const UAcUiWindowManager& WindowManager)
	{
		TArray<FString> Ids;
		for (const UAcHudPanel* Panel : WindowManager.GetStack())
		{
			Ids.Add(Panel->GetHudPanelId().ToString());
		}
		return FString::Join(Ids, TEXT(","));
	}

	/**
	 * Paint the owned overlay once offscreen, as a frame in play would, so every shown
	 * panel's cached geometry is real (absolute space = the draw target's pixels).
	 */
	void PaintUiStackOverlay(const FHudLayoutTestViewport& Viewport)
	{
		FWidgetRenderer* Renderer = new FWidgetRenderer(false);
		Renderer->DrawWidget(Viewport.Layer, FVector2D(1920.0, 1080.0));
		FlushRenderingCommands();
		BeginCleanup(Renderer);
	}

	/** The centre of a panel's frame in absolute space, or false before it was laid out. */
	bool FindUiStackFrameCentre(const UAcHudPanel& Panel, FVector2D& OutCentre)
	{
		const FAcHudPanelDiagnostics Diagnostics = Panel.GetHudPanelDiagnostics();
		OutCentre = Diagnostics.FrameAbsolutePosition + Diagnostics.FrameAbsoluteSize * 0.5;
		return Diagnostics.bHasFrame && Diagnostics.FrameAbsoluteSize.X > 1.0 &&
			Diagnostics.FrameAbsoluteSize.Y > 1.0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerStackTest,
	"Mattekar.UI.WindowManager.Stack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerStackTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiZBands;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
	if (!TestTrue(TEXT("the four windows are created"), Magic && Journal && Social && Sheet))
	{
		return false;
	}
	UAcHudPanel* const Windows[] = {Magic, Journal, Social, Sheet};
	ON_SCOPE_EXIT
	{
		for (UAcHudPanel* Window : Windows)
		{
			Window->RemoveFromParent();
		}
	};
	for (UAcHudPanel* Window : Windows)
	{
		TestTrue(FString::Printf(TEXT("%s is presented"), *Window->GetHudPanelId().ToString()),
			WindowManager->Present(Window));
	}
	// As their domains do right after presenting them.
	Magic->SetMagicOpen(false);
	Journal->SetJournalOpen(false);
	Social->SetSocialOpen(false);
	Sheet->SetCharacterSheetOpen(false);
	WindowManager->ApplyStack();
	TestEqual(TEXT("closed windows are not stacked"), UiStackIds(*WindowManager), FString());

	// Opening brings each window to the front, in order.
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	Social->SetSocialOpen(true);
	Sheet->SetCharacterSheetOpen(true);
	TestEqual(TEXT("the stack is the opening order, bottom first"), UiStackIds(*WindowManager),
		FString(TEXT("Magic,Journal,Social,CharacterSheet")));
	TestEqual(TEXT("each window moves from its registry row to its stack z"), WindowManager->ApplyStack(), 4);
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Windows)); ++Index)
	{
		const FString Id = Windows[Index]->GetHudPanelId().ToString();
		TestEqual(FString::Printf(TEXT("%s is at 100 + its stack index"), *Id),
			UiStackHostZ(Viewport, *Windows[Index]), HostedUmg(WindowZ(Index)));
		TestEqual(FString::Printf(TEXT("%s reports its stack index"), *Id),
			WindowManager->GetStackIndex(Windows[Index]), Index);
	}
	TestEqual(TEXT("a settled stack restacks nothing"), WindowManager->ApplyStack(), 0);

	// Raising the second window moves it and the two above it; the bottom one stays put.
	TArray<TWeakPtr<SWidget>> Slate;
	for (UAcHudPanel* Window : Windows)
	{
		Slate.Add(Window->GetCachedWidget());
		// NativeDestruct drops the frame, so a window that still has it was not destructed.
		TestTrue(FString::Printf(TEXT("%s has its frame before the raise"), *Window->GetHudPanelId().ToString()),
			Window->MeasureLayoutFacts().bHasCanvasRoot);
	}
	const int32 Hosts = Viewport.Layer->GetNumWidgets();
	TestTrue(TEXT("focus raises an open window"), WindowManager->Activate(TEXT("Journal")) == EAcUiActivateResult::Activated);
	TestEqual(TEXT("the raised window is on top"), UiStackIds(*WindowManager),
		FString(TEXT("Magic,Social,CharacterSheet,Journal")));
	TestEqual(TEXT("only the windows whose index changed are restacked"), WindowManager->ApplyStack(), 3);
	TestEqual(TEXT("the bottom window keeps its z"), UiStackHostZ(Viewport, *Magic), HostedUmg(WindowZ(0)));
	TestEqual(TEXT("the raised window is at the top z"), UiStackHostZ(Viewport, *Journal), HostedUmg(WindowZ(3)));
	const auto PaintIndex = [&Viewport](const UAcHudPanel& Panel)
	{
		return FindOverlayChild(*Viewport.Layer, Panel.GetCachedWidget()->GetParentWidget());
	};
	TestTrue(TEXT("and paints above every other window"), PaintIndex(*Journal) > PaintIndex(*Magic) &&
		PaintIndex(*Journal) > PaintIndex(*Social) && PaintIndex(*Journal) > PaintIndex(*Sheet));
	TestTrue(TEXT("the others keep their order under it"), PaintIndex(*Magic) < PaintIndex(*Social) &&
		PaintIndex(*Social) < PaintIndex(*Sheet));
	TestEqual(TEXT("a restack adds and drops no viewport host"), Viewport.Layer->GetNumWidgets(), Hosts);
	for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Windows)); ++Index)
	{
		const FString Id = Windows[Index]->GetHudPanelId().ToString();
		TestTrue(FString::Printf(TEXT("%s keeps its Slate widget (no remove and re-add)"), *Id),
			Slate[Index].IsValid() && Windows[Index]->GetCachedWidget() == Slate[Index].Pin());
		TestTrue(FString::Printf(TEXT("%s was not destructed"), *Id),
			Windows[Index]->MeasureLayoutFacts().bHasCanvasRoot);
	}
	TestTrue(TEXT("focusing the top window succeeds"), WindowManager->Activate(TEXT("Journal")) == EAcUiActivateResult::Activated);
	TestEqual(TEXT("and moves nothing"), WindowManager->ApplyStack(), 0);
	TestTrue(TEXT("a HUD element cannot be focused as a window"), WindowManager->Activate(TEXT("Vitals")) == EAcUiActivateResult::NotOpen);

	// Closing drops a window out of the stack and closes the gap above it.
	Social->SetSocialOpen(false);
	TestEqual(TEXT("a closed window leaves the stack"), WindowManager->GetStackIndex(Social), INDEX_NONE);
	TestTrue(TEXT("a closed window cannot be focused"), WindowManager->Activate(TEXT("Social")) == EAcUiActivateResult::NotOpen);
	TestEqual(TEXT("the two windows above the gap move down"), WindowManager->ApplyStack(), 2);
	TestEqual(TEXT("the stack after the close"), UiStackIds(*WindowManager),
		FString(TEXT("Magic,CharacterSheet,Journal")));
	Social->SetSocialOpen(true);
	TestEqual(TEXT("reopening puts it on top"), WindowManager->GetStackIndex(Social), 3);

	// The Escape steps run against the live stack: the top window's own dismissal closes it.
	TArray<FAcUiEscapeWindow> EscapeWindows;
	WindowManager->DescribeEscapeWindows(EscapeWindows);
	TArray<FAcUiEscapeStep> Steps;
	AcUiEscape::BuildWindowEscapeOrder(EscapeWindows, Steps);
	TestTrue(TEXT("Escape tries the top window first, by its own dismissal"), Steps.Num() > 0 &&
		Steps[0].Id == FName(TEXT("Social")) && Steps[0].Kind == EAcUiEscapeStepKind::WindowDismiss);
	UObject* Consumer = nullptr;
	TestTrue(TEXT("the top window consumes Escape"), Steps.Num() > 0 &&
		WindowManager->RunEscapeWindowStep(Steps[0], Consumer));
	TestTrue(TEXT("the consumer is that window"), Consumer == Social);
	TestFalse(TEXT("and it closed"), Social->IsSocialOpen());
	TestFalse(TEXT("a closed window's step no longer consumes Escape"),
		Steps.Num() > 0 && WindowManager->RunEscapeWindowStep(Steps[0], Consumer));

	// Opening a window that is already open (ac_ui open with a tab) brings it to the front.
	WindowManager->ApplyStack();
	FAcUiWindowHooks MagicHooks;
	MagicHooks.Open = [Magic](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		Magic->SetMagicOpen(true);
		Outcome.Via = FString::Printf(TEXT("show tab %d"), Tab);
		return true;
	};
	MagicHooks.TabCount = 2;
	WindowManager->RegisterWindowHooks(TEXT("Magic"), MoveTemp(MagicHooks));
	FAcUiControlOutcome Outcome;
	TestTrue(TEXT("the open hook runs on the covered bottom window"), WindowManager->RunWindowHook(
		TEXT("Magic"), EAcUiControlDecision::CallShowTab, 1, Outcome));
	TestEqual(TEXT("and raises it"), UiStackIds(*WindowManager), FString(TEXT("CharacterSheet,Journal,Magic")));
	TestEqual(TEXT("the pre-tick then moves all three"), WindowManager->ApplyStack(), 3);
	TestEqual(TEXT("the raised window is at the top z"), UiStackHostZ(Viewport, *Magic), HostedUmg(WindowZ(2)));
	return true;
}

// The raise hook (UAcHudPanel::NativeOnPreviewMouseButtonDown -> NotifyPointerDown): a press on
// a covered window's frame raises it inside the press, with no pre-tick; any other press changes
// nothing. (The grip outside the frame only shows while the layout is unlocked; ac_ui drag
// exercises it live.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerRaiseTest,
	"Mattekar.UI.WindowManager.Raise",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerRaiseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiZBands;
	// The gate, including ShowHUD (not effectively shown), which a preview world cannot turn off.
	TestTrue(TEXT("a covered, shown window pressed on its frame raises"),
		UAcUiWindowManager::ShouldRaiseOnPress(0, 3, true, true));
	TestFalse(TEXT("the top window does not"), UAcUiWindowManager::ShouldRaiseOnPress(2, 3, true, true));
	TestFalse(TEXT("a window ShowHUD hides does not"), UAcUiWindowManager::ShouldRaiseOnPress(0, 3, false, true));
	TestFalse(TEXT("a press off the window does not"), UAcUiWindowManager::ShouldRaiseOnPress(0, 3, true, false));
	TestFalse(TEXT("a window outside the stack does not"),
		UAcUiWindowManager::ShouldRaiseOnPress(INDEX_NONE, 3, true, true));
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted raise checks are skipped"));
		return true;
	}

	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (!TestTrue(TEXT("the three windows are created"), Magic && Journal && Social))
	{
		return false;
	}
	UAcHudPanel* const Windows[] = {Magic, Journal, Social};
	ON_SCOPE_EXIT
	{
		for (UAcHudPanel* Window : Windows)
		{
			Window->RemoveFromParent();
		}
	};
	for (UAcHudPanel* Window : Windows)
	{
		WindowManager->Present(Window);
	}
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	Social->SetSocialOpen(true);
	WindowManager->ApplyStack();
	PaintUiStackOverlay(Viewport);
	FVector2D MagicCentre;
	FVector2D SocialCentre;
	if (!TestTrue(TEXT("the frames are laid out by the paint"),
		FindUiStackFrameCentre(*Magic, MagicCentre) && FindUiStackFrameCentre(*Social, SocialCentre)))
	{
		return false;
	}
	const FString Settled(TEXT("Magic,Journal,Social"));
	TestEqual(TEXT("the stack before any press"), UiStackIds(*WindowManager), Settled);

	WindowManager->NotifyPointerDown(*Magic, FVector2D(-100.0, -100.0));
	TestEqual(TEXT("a press off a covered window's frame raises nothing"), UiStackIds(*WindowManager), Settled);
	WindowManager->NotifyPointerDown(*Social, SocialCentre);
	TestEqual(TEXT("a press on the top window raises nothing"), UiStackIds(*WindowManager), Settled);

	WindowManager->NotifyPointerDown(*Magic, MagicCentre);
	TestEqual(TEXT("a press inside the bottom window's frame raises it"), UiStackIds(*WindowManager),
		FString(TEXT("Journal,Social,Magic")));
	TestEqual(TEXT("its z changes inside the press, with no pre-tick"), UiStackHostZ(Viewport, *Magic),
		HostedUmg(WindowZ(2)));
	TestEqual(TEXT("the windows it passed move down with it"), UiStackHostZ(Viewport, *Journal),
		HostedUmg(WindowZ(0)));
	TestEqual(TEXT("so the pre-tick has nothing left to move"), WindowManager->ApplyStack(), 0);

	// A closed window keeps its last geometry but is no longer stacked: a press is a no-op.
	Social->SetSocialOpen(false);
	WindowManager->ApplyStack();
	const FString AfterClose = UiStackIds(*WindowManager);
	WindowManager->NotifyPointerDown(*Social, SocialCentre);
	TestEqual(TEXT("a press on a closed window raises nothing"), UiStackIds(*WindowManager), AfterClose);
	TestEqual(TEXT("and does not stack it"), WindowManager->GetStackIndex(Social), INDEX_NONE);
	return true;
}

// The Map window is created on each open and removed on each close; the stack never keeps the
// closed one, so reopening leaves one Map entry, on top. A window removed while still shown is
// dropped at the next restack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerMapReopenTest,
	"Mattekar.UI.WindowManager.MapReopen",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerMapReopenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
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
	// Magic's own host, plus any shared surface it registered (its close control's tooltip).
	const int32 HostsBeforeMaps = Viewport.Layer->GetNumWidgets();
	const auto CountMaps = [WindowManager]()
	{
		int32 Count = 0;
		for (const UAcHudPanel* Panel : WindowManager->GetStack())
		{
			Count += Panel->GetHudPanelId() == FName(TEXT("Map")) ? 1 : 0;
		}
		return Count;
	};
	// UMattekarMapSubsystem::OpenMap and CloseMap, without the subsystem.
	const auto OpenMap = [&Viewport, WindowManager]()
	{
		UAcMapWindow* Map = CreateWidget<UAcMapWindow>(Viewport.World, UAcMapWindow::StaticClass());
		WindowManager->Present(Map);
		Map->SetMapPresentationVisible(true);
		return Map;
	};
	UAcMapWindow* First = OpenMap();
	TestEqual(TEXT("an open map is one stack entry"), CountMaps(), 1);
	TestEqual(TEXT("on top of the window opened before it"), WindowManager->GetStackIndex(First), 1);
	First->SetMapPresentationVisible(false);
	First->RemoveFromParent();
	TestEqual(TEXT("a closed map leaves the stack"), CountMaps(), 0);
	UAcMapWindow* Second = OpenMap();
	ON_SCOPE_EXIT { Second->RemoveFromParent(); };
	TestEqual(TEXT("a reopened map is still one entry"), CountMaps(), 1);
	TestEqual(TEXT("the entry is the new window"), WindowManager->GetStackIndex(Second), 1);
	TestEqual(TEXT("the old window has none"), WindowManager->GetStackIndex(First), INDEX_NONE);
	WindowManager->ApplyStack();
	TestEqual(TEXT("the Map adds one viewport host"), Viewport.Layer->GetNumWidgets(), HostsBeforeMaps + 1);

	// The Map hides itself as it is destructed, so even a bare removal leaves the stack at once.
	Second->RemoveFromParent();
	TestEqual(TEXT("a map removed while shown leaves the stack"), WindowManager->GetStackIndex(Second), INDEX_NONE);
	TestEqual(TEXT("the stack is Magic alone"), UiStackIds(*WindowManager), FString(TEXT("Magic")));
	// Social does not: removed while shown, it leaves no visibility event, and its stale entry is
	// dropped by the next restack.
	UAcSocialWidget* Social = CreateWidget<UAcSocialWidget>(Viewport.World, UAcSocialWidget::StaticClass());
	if (TestNotNull(TEXT("the social window is created"), Social))
	{
		WindowManager->Present(Social);
		Social->SetSocialOpen(true);
		WindowManager->ApplyStack();
		Social->RemoveFromParent();
		TestEqual(TEXT("a bare removal keeps the stale entry until the restack"),
			WindowManager->GetStackIndex(Social), 1);
		TestEqual(TEXT("the restack moves nothing"), WindowManager->ApplyStack(), 0);
		TestEqual(TEXT("and drops the stale entry"), WindowManager->GetStackIndex(Social), INDEX_NONE);
	}
	// Presented once per lifetime: a removed panel is not put back.
	AddExpectedMessage(TEXT("it is not presented again"), EAutomationExpectedMessageFlags::Contains, 1);
	TestFalse(TEXT("a removed window cannot be presented again"), WindowManager->Present(Second));
	TestFalse(TEXT("so it stays off the viewport"), Second->IsInViewport());
	TestEqual(TEXT("and out of the stack"), WindowManager->GetStackIndex(Second), INDEX_NONE);
	return true;
}

// Each window-owning domain registers its hooks, and the hooks cover exactly what the registry
// lets tooling do with the window; the window manager calls the hook a decision names.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerHooksTest,
	"Mattekar.UI.WindowManager.Hooks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerHooksTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	// Initialize registers them; with no bridge the test registers them directly.
	NewObject<UAcInventoryDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcCharacterDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcMagicDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcSocialDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcJournalDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcCraftingDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcHousingDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcMapDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcFindTargetDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcChatDomain>()->RegisterChatSettingsHooks(*WindowManager);
	NewObject<UAcMusicDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcBarberDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcTradeDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcMiniGameDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UAcBookDomain>()->RegisterWindowHooks(*WindowManager);
	NewObject<UMattekarFeedbackSubsystem>(NewObject<UGameInstance>(GetTransientPackage()))->RegisterWindowHooks(*WindowManager);
	for (const FAcUiPanelDescriptor& Descriptor : AcUiPanels::GetDescriptors())
	{
		if (Descriptor.Tier != EAcUiTier::Window && Descriptor.Tier != EAcUiTier::Contextual)
		{
			continue;
		}
		const FString Id = Descriptor.Id.ToString();
		const FAcUiWindowHooks* Hooks = WindowManager->FindWindowHooks(Descriptor.Id);
		switch (Descriptor.Control)
		{
		case EAcUiPanelControl::OpenClose:
			TestTrue(FString::Printf(TEXT("%s has open, close and toggle hooks"), *Id),
				Hooks != nullptr && Hooks->Open && Hooks->Close && Hooks->Toggle);
			break;
		case EAcUiPanelControl::ToggleOnly:
			TestTrue(FString::Printf(TEXT("%s has open-on-tab, close and toggle hooks"), *Id),
				Hooks != nullptr && Hooks->Open && Hooks->Close && Hooks->Toggle && Hooks->TabCount > 0);
			break;
		case EAcUiPanelControl::CloseOnly:
			TestTrue(FString::Printf(TEXT("%s has a close hook and no open"), *Id),
				Hooks != nullptr && Hooks->Close && !Hooks->Open);
			break;
		case EAcUiPanelControl::ReadOnly:
			TestNull(FString::Printf(TEXT("%s has no hooks until P3"), *Id), Hooks);
			break;
		}
	}
	const auto Tabs = [WindowManager](const TCHAR* Id)
	{
		const FAcUiWindowHooks* Hooks = WindowManager->FindWindowHooks(Id);
		return Hooks != nullptr ? Hooks->TabCount : INDEX_NONE;
	};
	TestEqual(TEXT("Magic has 2 tabs"), Tabs(TEXT("Magic")), 2);
	TestEqual(TEXT("Social has 4 tabs"), Tabs(TEXT("Social")), 4);
	TestEqual(TEXT("Journal has 3 tabs"), Tabs(TEXT("Journal")), 3);
	TestEqual(TEXT("the character sheet has every sheet tab"), Tabs(TEXT("CharacterSheet")),
		static_cast<int32>(EAcCharacterSheetTab::Luminance) + 1);
	TestEqual(TEXT("Inventory has no tabs (the paper doll is above its grid)"), Tabs(TEXT("Inventory")), 0);

	// Dispatch: a replaced set of hooks records what the manager calls.
	TArray<FString> Calls;
	FAcUiWindowHooks Recorder;
	Recorder.Open = [&Calls](int32 Tab, FAcUiControlOutcome& Outcome)
	{
		Calls.Add(FString::Printf(TEXT("open:%d"), Tab));
		Outcome.Via = TEXT("open");
		return true;
	};
	Recorder.Close = [&Calls](FAcUiControlOutcome&) { Calls.Add(TEXT("close")); return true; };
	Recorder.Toggle = [&Calls](FAcUiControlOutcome&) { Calls.Add(TEXT("toggle")); return true; };
	WindowManager->RegisterWindowHooks(TEXT("Journal"), MoveTemp(Recorder));
	FAcUiControlOutcome Outcome;
	TestTrue(TEXT("CallOpen runs Open"), WindowManager->RunWindowHook(TEXT("Journal"),
		EAcUiControlDecision::CallOpen, INDEX_NONE, Outcome));
	TestEqual(TEXT("and names the owner function"), Outcome.Via, FString(TEXT("open")));
	WindowManager->RunWindowHook(TEXT("Journal"), EAcUiControlDecision::CallShowTab, 2, Outcome);
	WindowManager->RunWindowHook(TEXT("Journal"), EAcUiControlDecision::CallClose, INDEX_NONE, Outcome);
	WindowManager->RunWindowHook(TEXT("Journal"), EAcUiControlDecision::CallToggle, INDEX_NONE, Outcome);
	TestFalse(TEXT("no decision calls nothing"), WindowManager->RunWindowHook(TEXT("Journal"),
		EAcUiControlDecision::None, INDEX_NONE, Outcome));
	TestEqual(TEXT("each decision ran its hook once, in order"), FString::Join(Calls, TEXT(",")),
		FString(TEXT("open:-1,open:2,close,toggle")));
	TestFalse(TEXT("a window without hooks is refused"), WindowManager->RunWindowHook(TEXT("Vitals"),
		EAcUiControlDecision::CallClose, INDEX_NONE, Outcome));
	TestFalse(TEXT("a close-only window cannot be opened"), WindowManager->RunWindowHook(
		TEXT("CraftingSalvage"), EAcUiControlDecision::CallOpen, INDEX_NONE, Outcome));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
