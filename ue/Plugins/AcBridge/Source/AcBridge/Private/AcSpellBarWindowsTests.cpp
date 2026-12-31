#include "AcSpellBarWindows.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcActionBar.h"
#include "AcActionBarDomain.h"
#include "AcActionBarSlotWidget.h"
#include "AcBridgeInputWriter.h"
#include "AcHudLayoutTestViewport.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcNativePlayerState.h"
#include "AcNotificationsDomain.h"
#include "AcSpellDragOperation.h"
#include "AcUiModel.h"
#include "AcUiWindowManager.h"
#include "Components/HorizontalBox.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiItemSlot.h"
#include "Kit/AcUiKitButton.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/SAcUiTabButton.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2590 PR3: the split spell bar. In Split mode the eight spell tabs are arranged into windows as Chat's tabs are
// (moved off the bar into windows `ActionBar.<n>`, docked, merged back), recorded in the character's profile and read
// back; each window shows a tab of its own; casts and edits on a tab that is not retail's open tab open it first.

namespace AcSpellBarTests
{
	constexpr uint32 Gid = 0x50000031u;

	/** The spell bar in magic stance, tab 1 open: tab 1 {10, 20}, tab 2 {30}, tab 3 {40, 50}, tab 4 {60}. */
	FAcUiActionBarState Bar()
	{
		FAcUiActionBarState State;
		State.bValid = true;
		State.bSpellsValid = true;
		State.bCombatValid = true;
		State.Presentation = EAcUiActionBarPresentation::Spell;
		State.ActiveTab = 0;
		State.Tabs.SetNum(8);
		const auto Fill = [&State](int32 Tab, const TArray<int64>& Ids)
		{
			for (const int64 Id : Ids)
			{
				FAcUiActionBarSpell& Spell = State.Tabs[Tab].Spells.AddDefaulted_GetRef();
				Spell.SpellId = Id;
				Spell.Name = FString::Printf(TEXT("Spell %lld"), Id);
			}
			State.Tabs[Tab].SourceCount = State.Tabs[Tab].Spells.Num();
		};
		Fill(0, {10, 20});
		Fill(1, {30});
		Fill(2, {40, 50});
		Fill(3, {60});
		return State;
	}

	/** An action bar domain with its spell bar on a painted 1920x1080 test viewport, its profile under a transient root. */
	struct FFixture
	{
		FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("SpellBarSplit"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		FHudLayoutTestViewport Viewport;
		UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
		UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
		UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
		FAcUiActionBarState Snapshot = Bar();
		UAcActionBarWidget* SpellBar = nullptr;

		/** Open with a character file holding PanelsJson (the body of "panels"). */
		explicit FFixture(const FString& PanelsJson)
		{
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000c9");
			Scope.bWritable = true;
			FFileHelper::SaveStringToFile(FString::Printf(
				TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"inherits\":true,\"panels\":{%s}}"), *PanelsJson),
				*FPaths::Combine(Root, TEXT("Accounts"), Scope.Token, TEXT("Layout"), FString::Printf(TEXT("%08X.json"), Gid)),
				FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			Manager->GetLayoutProfiles().SetRoot(Root);
			Manager->ActivateLayoutProfile(Scope, Gid);
			Domain->SetNotificationsForTesting(Notifications);
			Windows().BindForTesting(Viewport.World, Manager);
			SpellBar = CreateWidget<UAcActionBarWidget>(Viewport.World, UAcActionBarWidget::StaticClass());
			SpellBar->SetActionBarDomain(Domain);
			Manager->Present(SpellBar);
			Domain->BindForTesting(SpellBar, &Snapshot);
			SpellBar->RefreshSplitView();
			Tick();
		}

		~FFixture()
		{
			UAcUiContextMenu::CloseOpenMenu();
			Windows().Teardown();
			SpellBar->RemoveFromParent();
			Domain->BindForTesting(nullptr, nullptr);
			Manager->GetLayoutProfiles().Deactivate();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}

		UAcSpellBarWindows& Windows() const { return Domain->EnsureSpellBarWindows(); }

		void Paint() const
		{
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
			PaintHudLayoutTestViewport(Viewport, FIntPoint(1920, 1080));
		}

		/** The domain's tick (the windows follow the mode, in magic stance), then paint, place and paint. */
		void Tick() const
		{
			Windows().TickWindows(Snapshot.Presentation == EAcUiActionBarPresentation::Spell);
			Paint();
			TArray<UAcActionBarWidget*> All = {SpellBar};
			for (const FString& Key : Windows().GetWindowKeys())
			{
				All.Add(Windows().FindWindow(Key));
			}
			if (UAcActionBarWidget* Preview = Windows().GetTabDragPreview())
			{
				All.Add(Preview);
			}
			for (UAcActionBarWidget* Window : All)
			{
				if (Window != nullptr)
				{
					Window->NativeTick(Window->GetCachedGeometry(), 0.0f);
				}
			}
			Paint();
		}

		/** Every window shows the snapshot again (in play, the model's change event does this). */
		void Show() const
		{
			SpellBar->RefreshSplitView();
			for (const FString& Key : Windows().GetWindowKeys())
			{
				Windows().FindWindow(Key)->RefreshSplitView();
			}
		}

		/** The spell tabs as the profile holds them: "tab:window" each, in list order. */
		TArray<FString> Recorded() const
		{
			TArray<FString> Out;
			const FAcLayoutEntry* Entry = Manager->GetLayoutProfiles().Find(AcLayoutProfileFormat::SpellBarPanelKey);
			TArray<FAcLayoutSpellTab> Tabs;
			if (Entry != nullptr && Entry->FindSpellTabs(Tabs))
			{
				for (const FAcLayoutSpellTab& Tab : Tabs)
				{
					Out.Add(FString::Printf(TEXT("%d:%d"), Tab.Tab, Tab.Window));
				}
			}
			return Out;
		}
	};

	/** A point on Window's strip tab StripIndex, Fraction of the way across it, half way down. */
	FVector2D TabPoint(const UAcActionBarWidget& Window, int32 StripIndex, double Fraction)
	{
		const UWidget* Tab = Window.GetSpellTabStrip() != nullptr ? Window.GetSpellTabStrip()->GetTabButton(StripIndex) : nullptr;
		if (Tab == nullptr)
		{
			return FVector2D::ZeroVector;
		}
		const FGeometry& Geometry = Tab->GetCachedGeometry();
		return FVector2D(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * FVector2D(Fraction, 0.5)));
	}

	FPointerEvent PointerAt(const FVector2D& At, bool bHeld)
	{
		TSet<FKey> Pressed;
		if (bHeld)
		{
			Pressed.Add(EKeys::LeftMouseButton);
		}
		return FPointerEvent(0, At, At, Pressed, EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	}

	/** A strip tab's press, moves and release through its own Slate button, as the player's pointer delivers them. */
	bool DragTab(const UAcActionBarWidget& Window, int32 StripIndex, const TArray<FVector2D>& Path)
	{
		const UAcUiTabStrip* Strip = Window.GetSpellTabStrip();
		const UAcUiKitButton* Tab = Strip != nullptr ? Cast<UAcUiKitButton>(Strip->GetTabButton(StripIndex)) : nullptr;
		const TSharedPtr<SAcUiTabButton> Button = Tab != nullptr ? Tab->GetTabSlateButton() : nullptr;
		if (!Button.IsValid() || Path.IsEmpty())
		{
			return false;
		}
		const FGeometry Geometry = Tab->GetCachedGeometry();
		const FVector2D Grab = TabPoint(Window, StripIndex, 0.5);
		Button->OnMouseButtonDown(Geometry, PointerAt(Grab, true));
		for (const FVector2D& At : Path)
		{
			Button->OnMouseMove(Geometry, PointerAt(At, true));
		}
		Button->OnMouseButtonUp(Geometry, PointerAt(Path.Last(), false));
		Button->OnMouseCaptureLost(FCaptureLostEvent(0, 0));
		return true;
	}

	/** Choose the menu's entry Key as a click on it does; false when it is missing or off. */
	bool Choose(UAcUiContextMenu& Menu, FName Key)
	{
		for (const FAcUiMenuItem& Item : Menu.GetItems())
		{
			if (Item.Payload.Key == Key && Item.bEnabled)
			{
				Menu.Close();
				Menu.OnItemChosen().Broadcast(Menu, Item.Payload);
				return true;
			}
		}
		return false;
	}

	const FAcUiMenuItem* MenuItem(const UAcUiContextMenu& Menu, FName Key)
	{
		return Menu.GetItems().FindByPredicate([Key](const FAcUiMenuItem& Item) { return Item.Payload.Key == Key; });
	}

	/**
	 * #2655: Edit HUD on (bOn) or off for the scope, through the ac.HudLayoutUnlocked override (the world's Edit HUD
	 * mode, as the panels ask it), restored at the override's own priority so the test leaves no trace.
	 */
	struct FEditHudScope
	{
		IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.HudLayoutUnlocked"));
		int32 Prior = Variable != nullptr ? Variable->GetInt() : -1;
		EConsoleVariableFlags SetBy = Variable != nullptr
			? static_cast<EConsoleVariableFlags>(Variable->GetFlags() & ECVF_SetByMask) : ECVF_SetByCode;

		explicit FEditHudScope(bool bOn)
		{
			Set(bOn);
		}
		void Set(bool bOn) const
		{
			if (Variable != nullptr)
			{
				Variable->Set(bOn ? 1 : 0, SetBy);
			}
		}
		~FEditHudScope()
		{
			if (Variable != nullptr)
			{
				Variable->Set(Prior, SetBy);
			}
		}
	};
}

// Split mode as the profile holds it: the tab menu moves a tab into a window of its own (recorded: `spellTabs` and
// `ActionBar.<n>` detached, which Edit HUD lists), another docks there, each window shows a tab of its own without
// touching retail's, the windows show only in magic stance, a new session reads the same arrangement, merging puts the
// tabs back, and Single closes the windows but keeps the arrangement for the next Split.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarSplitWindowsTest,
	"Mattekar.UI.ActionBar.SplitWindows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarSplitWindowsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the split spell bar checks are skipped"));
		return true;
	}
	FFixture Fixture(TEXT(R"("ActionBar":{"spellBarMode":"split"})"));
	UAcSpellBarWindows& Windows = Fixture.Windows();
	UAcActionBarWidget* SpellBar = Fixture.SpellBar;
	TArray<uint32> TabRequests;
	Fixture.Domain->TestSpellTabSender = [&TabRequests](uint32 Tab)
	{
		TabRequests.Add(Tab);
		return 2u;
	};
	TestTrue(TEXT("Split mode, read from the profile"), Windows.IsSplit());
	TestEqual(TEXT("with no saved arrangement every tab is on the spell bar"), SpellBar->GetStripTabs(),
		TArray<int32>({0, 1, 2, 3, 4, 5, 6, 7}));
	UAcUiContextMenu* Menu = SpellBar->GetSpellTabMenu();

	// #2655: outside Edit HUD the bars are not rearranged: the tabs do not drag and the menu's moves are off, saying why.
	FEditHudScope EditHud(false);
	Fixture.Tick();
	TestFalse(TEXT("outside Edit HUD the tabs do not drag"), SpellBar->GetSpellTabStrip()->AreTabsDraggable());
	SpellBar->OpenSpellTabMenu(2, FVector2D(900.0, 900.0));
	const FAcUiMenuItem* LockedPopOut = Menu != nullptr ? MenuItem(*Menu, TEXT("SpellTabPopOut")) : nullptr;
	TestTrue(TEXT("and Move to new window is off, saying why"), LockedPopOut != nullptr && !LockedPopOut->bEnabled &&
		LockedPopOut->DisabledReason.ToString().Contains(TEXT("Edit HUD")));
	if (Menu != nullptr)
	{
		Menu->Close();
	}
	EditHud.Set(true);
	Fixture.Tick();
	TestTrue(TEXT("whose tabs drag in Split mode, in Edit HUD"), SpellBar->GetSpellTabStrip()->AreTabsDraggable());

	// The tab menu moves tab 3 into a window of its own.
	SpellBar->OpenSpellTabMenu(2, FVector2D(900.0, 900.0));
	if (!TestTrue(TEXT("the tab menu offers Move to new window"), Menu != nullptr &&
		Choose(*Menu, TEXT("SpellTabPopOut"))))
	{
		return false;
	}
	Fixture.Tick();
	UAcActionBarWidget* Third = Windows.FindWindow(TEXT("3"));
	if (!TestNotNull(TEXT("tab 3's window"), Third))
	{
		return false;
	}
	TestTrue(TEXT("a split window, panel ActionBar.3, showing tab 3 alone"), Third->IsSpellBarWindow() &&
		Third->GetHudPanelId() == FName(TEXT("ActionBar.3")) && Third->GetStripTabs() == TArray<int32>({2}) &&
		Third->GetShownActiveTab() == 2);
	TestEqual(TEXT("the spell bar keeps the rest"), SpellBar->GetStripTabs(), TArray<int32>({0, 1, 3, 4, 5, 6, 7}));
	TestEqual(TEXT("the arrangement is recorded"), Fixture.Recorded(),
		TArray<FString>({TEXT("1:0"), TEXT("2:0"), TEXT("3:0"), TEXT("4:0"), TEXT("5:0"), TEXT("6:0"), TEXT("7:0"),
			TEXT("8:0")}));
	TestTrue(TEXT("with the window's entry detached"), Fixture.Manager->IsPanelDetached(TEXT("ActionBar.3")));
	TestEqual(TEXT("so Edit HUD lists it"), Fixture.Manager->GetSpellBarWindowIds(), TArray<FName>({TEXT("ActionBar.3")}));
	Third->OpenSpellTabMenu(2, FVector2D(900.0, 600.0));
	const FAcUiMenuItem* PopOut = MenuItem(*Third->GetSpellTabMenu(), TEXT("SpellTabPopOut"));
	TestTrue(TEXT("a window's only tab is already in its own window"), PopOut != nullptr && !PopOut->bEnabled &&
		!PopOut->DisabledReason.IsEmpty());
	TestNotNull(TEXT("and its menu offers Return to spell bar"), MenuItem(*Third->GetSpellTabMenu(), TEXT("SpellTabReturn")));
	Third->GetSpellTabMenu()->Close();

	// Tab 5 docks after tab 3; the window shows either, on its own.
	TestTrue(TEXT("tab 5 docks in tab 3's window"), Windows.MoveTabToWindow(4, TEXT("3"), 1));
	Fixture.Tick();
	TestEqual(TEXT("whose strip shows 3 then 5"), Third->GetStripTabs(), TArray<int32>({2, 4}));
	TestTrue(TEXT("recorded with its window"), Fixture.Recorded().Contains(TEXT("5:3")));
	TestTrue(TEXT("the window shows tab 5"), Windows.ShowTab(TEXT("3"), 4));
	TestEqual(TEXT("its own tab"), Third->GetShownActiveTab(), 4);
	TestEqual(TEXT("selected on its strip"), Third->GetSpellTabStrip()->GetSelectedIndex(), 1);
	TestTrue(TEXT("retail's open tab is untouched: the bar still shows tab 1 and nothing was asked"),
		SpellBar->GetShownActiveTab() == 0 && TabRequests.IsEmpty());
	SpellBar->GetSpellTabStrip()->SelectTab(2);
	TestTrue(TEXT("a click on the bar's strip shows that tab there, asking nothing"),
		SpellBar->GetShownActiveTab() == 3 && TabRequests.IsEmpty());
	TestFalse(TEXT("a window shows only its own tabs"), Windows.ShowTab(TEXT("3"), 0));

	// Magic stance only: in melee the split windows hide and the bar shows its combat pane.
	Fixture.Snapshot.Presentation = EAcUiActionBarPresentation::Melee;
	Fixture.Show();
	TestEqual(TEXT("a split window is hidden in melee"), Third->GetVisibility(), ESlateVisibility::Collapsed);
	TestNotEqual(TEXT("the spell bar is not"), SpellBar->GetVisibility(), ESlateVisibility::Collapsed);
	Fixture.Snapshot.Presentation = EAcUiActionBarPresentation::Spell;
	Fixture.Show();
	TestNotEqual(TEXT("and shows again in magic stance"), Third->GetVisibility(), ESlateVisibility::Collapsed);

	// A new session (another domain on the same profile) reads the same arrangement.
	{
		UAcActionBarDomain* Next = NewObject<UAcActionBarDomain>(GetTransientPackage());
		UAcSpellBarWindows& Read = Next->EnsureSpellBarWindows();
		Read.BindForTesting(nullptr, Fixture.Manager);
		Read.TickWindows(false);
		TestEqual(TEXT("the window's tabs read back"), Read.GetWindowTabs(TEXT("3")), TArray<int32>({2, 4}));
		TestEqual(TEXT("and the bar's"), Read.GetWindowTabs(FString()), TArray<int32>({0, 1, 3, 5, 6, 7}));
		Read.Teardown();
	}

	// Split -> Single: the windows close, the arrangement stays; Single -> Split brings it back.
	Fixture.Manager->GetLayoutProfiles().SetSpellBarMode(EAcSpellBarMode::Single, FPlatformTime::Seconds());
	Fixture.Tick();
	TestTrue(TEXT("Single: no split window"), !Windows.IsSplit() && Windows.FindWindow(TEXT("3")) == nullptr);
	TestEqual(TEXT("the bar shows retail's eight again"), SpellBar->GetStripTabs(), TArray<int32>({0, 1, 2, 3, 4, 5, 6, 7}));
	TestEqual(TEXT("and retail's open tab"), SpellBar->GetShownActiveTab(), 0);
	TestFalse(TEXT("whose tabs no longer drag"), SpellBar->GetSpellTabStrip()->AreTabsDraggable());
	TestTrue(TEXT("the arrangement is kept"), Fixture.Recorded().Contains(TEXT("5:3")));
	Fixture.Manager->GetLayoutProfiles().SetSpellBarMode(EAcSpellBarMode::Split, FPlatformTime::Seconds());
	Fixture.Tick();
	UAcActionBarWidget* Restored = Windows.FindWindow(TEXT("3"));
	TestTrue(TEXT("Split again: the window comes back with its tabs"), Restored != nullptr &&
		Restored->GetStripTabs() == TArray<int32>({2, 4}));

	// Merging the window back puts its tabs at the bar's end and closes it.
	TestTrue(TEXT("the window merges into the bar"), Windows.MergeWindow(TEXT("3"), FString()));
	Fixture.Tick();
	TestNull(TEXT("its window closes"), Windows.FindWindow(TEXT("3")));
	TestEqual(TEXT("its tabs follow the bar's"), SpellBar->GetStripTabs(), TArray<int32>({0, 1, 3, 5, 6, 7, 2, 4}));
	TestFalse(TEXT("its entry is no longer detached"), Fixture.Manager->IsPanelDetached(TEXT("ActionBar.3")));
	TestTrue(TEXT("and Edit HUD lists none"), Fixture.Manager->GetSpellBarWindowIds().IsEmpty());
	TestTrue(TEXT("a tab of the bar may leave it again"), Windows.WhyCannotDetachTab(0).IsEmpty());

	// A window whose main tab leaves passes to its next tab; a window that stood at its default place leaves the
	// successor no old place of its own, and the successor's options stay.
	{
		FFixture Handoff(TEXT(R"("ActionBar":{"spellBarMode":"split","spellTabs":[{"tab":1},{"tab":3},{"tab":5,"window":3}]},)")
			TEXT(R"("ActionBar.3":{"detached":true},"ActionBar.5":{"anchor":[0.1,0.1],"options":{"scroll":"vertical"}})"));
		UAcSpellBarWindows& Read = Handoff.Windows();
		TestEqual(TEXT("one window, 3 then 5"), Read.GetWindowTabs(TEXT("3")), TArray<int32>({2, 4}));
		TestTrue(TEXT("tab 3 returns to the bar"), Read.ReturnTab(2));
		Handoff.Tick();
		TestEqual(TEXT("the window is tab 5's now"), Read.GetWindowKeys(), TArray<FString>({TEXT("5")}));
		const FAcLayoutEntry* Successor = Handoff.Manager->GetLayoutProfiles().Find(TEXT("ActionBar.5"));
		TestTrue(TEXT("detached, with no stale place, its options kept"), Successor != nullptr && Successor->bDetached &&
			!Successor->bHasAnchor && Successor->FindOption(TEXT("scroll")) == TEXT("vertical"));
		TestFalse(TEXT("and tab 3's window is gone"), Handoff.Manager->IsPanelDetached(TEXT("ActionBar.3")));
	}
	return true;
}

// A tab's drag through its own strip button: off every strip it becomes a window where it was released; onto another
// window's strip it docks at the gap; along the bar's strip it reorders (the bar's first tab drags alone: the bar does
// not move); a split window dragged by its first tab onto the bar's strip merges there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarTabDragTest,
	"Mattekar.UI.ActionBar.SplitTabDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarTabDragTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the split spell bar checks are skipped"));
		return true;
	}
	FFixture Fixture(TEXT(R"("ActionBar":{"spellBarMode":"split"})"));
	UAcSpellBarWindows& Windows = Fixture.Windows();
	UAcActionBarWidget* SpellBar = Fixture.SpellBar;
	const FVector2D Grab = TabPoint(*SpellBar, 2, 0.5);
	if (!TestFalse(TEXT("the bar's strip is laid out"), Grab.IsZero()))
	{
		return false;
	}
	const FVector2D Off = Grab + FVector2D(0.0, -300.0);

	// #2655: outside Edit HUD a tab dragged off the strip makes no window and moves nothing.
	FEditHudScope EditHud(false);
	Fixture.Tick();
	DragTab(*SpellBar, 2, {Grab + FVector2D(0.0, -40.0), Off});
	Fixture.Tick();
	TestTrue(TEXT("outside Edit HUD no window follows or is made"), Windows.FindWindow(TEXT("3")) == nullptr &&
		Windows.GetTabDragPreview() == nullptr && !Windows.IsTabDragActive());
	TestEqual(TEXT("the strip keeps every tab"), SpellBar->GetStripTabs(), TArray<int32>({0, 1, 2, 3, 4, 5, 6, 7}));
	TestFalse(TEXT("and nothing is recorded"), Fixture.Manager->IsPanelDetached(TEXT("ActionBar.3")));
	EditHud.Set(true);
	Fixture.Tick();

	// Tab 3 dragged up off the strip (in Edit HUD): a window of its own, where it was released.
	TestTrue(TEXT("tab 3 drags off the bar"), DragTab(*SpellBar, 2, {Grab + FVector2D(0.0, -40.0), Off}));
	Fixture.Tick();
	UAcActionBarWidget* Third = Windows.FindWindow(TEXT("3"));
	if (!TestNotNull(TEXT("tab 3 is a window"), Third))
	{
		return false;
	}
	TestNull(TEXT("no window is left following the drag"), Windows.GetTabDragPreview());
	const FVector2D ThirdTab = TabPoint(*Third, 0, 0.5);
	TestTrue(FString::Printf(TEXT("its tab is under the release (%s at %s)"), *ThirdTab.ToString(), *Off.ToString()),
		ThirdTab.Equals(Off, 4.0));
	TestEqual(TEXT("the bar keeps the rest"), SpellBar->GetStripTabs(), TArray<int32>({0, 1, 3, 4, 5, 6, 7}));
	TestTrue(TEXT("recorded"), Fixture.Manager->IsPanelDetached(TEXT("ActionBar.3")));

	// #2655: outside Edit HUD the window does not follow a drag of its first tab (unlike Chat's windows).
	FVector2D ThirdOrigin = FVector2D::ZeroVector;
	FVector2D ThirdSize = FVector2D::ZeroVector;
	Third->GetFrameScreenRect(ThirdOrigin, ThirdSize);
	EditHud.Set(false);
	Fixture.Tick();
	DragTab(*Third, 0, {ThirdTab + FVector2D(0.0, 40.0), ThirdTab + FVector2D(120.0, 160.0)});
	Fixture.Tick();
	FVector2D LockedOrigin = FVector2D::ZeroVector;
	Third->GetFrameScreenRect(LockedOrigin, ThirdSize);
	TestTrue(FString::Printf(TEXT("outside Edit HUD the window stays put (%s, was %s)"), *LockedOrigin.ToString(),
		*ThirdOrigin.ToString()), LockedOrigin.Equals(ThirdOrigin, 1.0) && !Windows.IsTabDragActive());
	EditHud.Set(true);
	Fixture.Tick();
	// In Edit HUD the same drag moves it, its tab under the release.
	const FVector2D Moved = TabPoint(*Third, 0, 0.5) + FVector2D(120.0, 160.0);
	DragTab(*Third, 0, {TabPoint(*Third, 0, 0.5) + FVector2D(0.0, 40.0), Moved});
	Fixture.Tick();
	TestTrue(FString::Printf(TEXT("in Edit HUD the window follows its first tab (%s at %s)"),
		*TabPoint(*Third, 0, 0.5).ToString(), *Moved.ToString()), TabPoint(*Third, 0, 0.5).Equals(Moved, 4.0));

	// Tab 6 (the bar's fifth) dropped after tab 3 on its window's strip docks there.
	const FVector2D AfterThree = TabPoint(*Third, 0, 0.9);
	TestTrue(TEXT("tab 6 drags to the window"), DragTab(*SpellBar, 4,
		{TabPoint(*SpellBar, 4, 0.5) + FVector2D(0.0, -40.0), AfterThree}));
	Fixture.Tick();
	TestEqual(TEXT("it docks after tab 3"), Third->GetStripTabs(), TArray<int32>({2, 5}));
	TestEqual(TEXT("and leaves the bar"), SpellBar->GetStripTabs(), TArray<int32>({0, 1, 3, 4, 6, 7}));

	// The bar's first tab dragged along its strip reorders; the bar stays where it is.
	FVector2D BarOrigin = FVector2D::ZeroVector;
	FVector2D BarSize = FVector2D::ZeroVector;
	SpellBar->GetFrameScreenRect(BarOrigin, BarSize);
	const FVector2D AfterSecond = TabPoint(*SpellBar, 1, 0.9);
	TestTrue(TEXT("tab 1 drags along the strip"), DragTab(*SpellBar, 0, {TabPoint(*SpellBar, 0, 0.5) + FVector2D(20.0, 0.0),
		AfterSecond}));
	Fixture.Tick();
	TestEqual(TEXT("it lands after tab 2"), SpellBar->GetStripTabs(), TArray<int32>({1, 0, 3, 4, 6, 7}));
	FVector2D MovedOrigin = FVector2D::ZeroVector;
	SpellBar->GetFrameScreenRect(MovedOrigin, BarSize);
	TestTrue(TEXT("and the bar did not move"), MovedOrigin.Equals(BarOrigin, 1.0));
	TestEqual(TEXT("the new order is recorded"), Fixture.Recorded()[0], FString(TEXT("2:0")));

	// The window dragged by its first tab onto the bar's strip merges there, whole.
	const FVector2D BarEnd = TabPoint(*SpellBar, 5, 0.9);
	TestTrue(TEXT("the window drags by tab 3"), DragTab(*Third, 0, {TabPoint(*Third, 0, 0.5) + FVector2D(0.0, 40.0), BarEnd}));
	Fixture.Tick();
	TestNull(TEXT("the window is gone"), Windows.FindWindow(TEXT("3")));
	TestEqual(TEXT("its tabs landed at the bar's end, in order"), SpellBar->GetStripTabs(),
		TArray<int32>({1, 0, 3, 4, 6, 7, 2, 5}));
	TestFalse(TEXT("its entry is no longer detached"), Fixture.Manager->IsPanelDetached(TEXT("ActionBar.3")));
	return true;
}

// The split dispatch: a cast from a window whose tab is not retail's open tab sends the tab switch, then (once it
// answered and the bar shows the tab open) the favorite cast, in that order; a tab that moved meanwhile, or a refused
// switch, sends no cast; a cast on the open tab goes at once; a place on another tab, or a move between windows, is
// one PLACE_IN_TAB (v133) with no switch. Single mode queues nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarDispatchTest,
	"Mattekar.UI.ActionBar.SplitDispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarDispatchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarTests;
	FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("SpellBarDispatch"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	UAcUiWindowManager* Manager = NewObject<UAcUiWindowManager>();
	{
		FAcLocalAccountScope Scope;
		Scope.Token = TEXT("v1-00000000000000ca");
		Scope.bWritable = true;
		Manager->GetLayoutProfiles().SetRoot(Root);
		Manager->ActivateLayoutProfile(Scope, Gid);
	}
	ON_SCOPE_EXIT
	{
		Manager->GetLayoutProfiles().Deactivate();
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	};
	UAcActionBarDomain* Domain = NewObject<UAcActionBarDomain>(GetTransientPackage());
	UAcNotificationsDomain* Notifications = NewObject<UAcNotificationsDomain>(GetTransientPackage());
	Domain->SetNotificationsForTesting(Notifications);
	int32 Posted = 0;
	Notifications->OnPosted().AddLambda([&Posted](const FText&) { ++Posted; });
	FAcUiActionBarState Snapshot = Bar();
	Domain->BindForTesting(nullptr, &Snapshot);
	// One log of everything sent, in order.
	TArray<FString> Sent;
	uint32 NextSeq = 2u;
	Domain->TestSpellTabSender = [&Sent, &NextSeq](uint32 Tab)
	{
		Sent.Add(FString::Printf(TEXT("tab %u"), Tab));
		const uint32 Seq = NextSeq;
		NextSeq += 2u;
		return Seq;
	};
	Domain->TestFavoriteSender = [&Sent, &NextSeq](uint32 Op, uint32 SpellId, uint32 Tab, uint32 Position, uint32 Count,
		uint32 SourceTabPlusOne)
	{
		if (Op == AC_SPELL_FAVORITE_OP_PLACE_IN_TAB)
		{
			// v133: one request on any tab; "from n" names the source it moves out of.
			Sent.Add(FString::Printf(TEXT("place-in-tab %u tab %u at %u count %u%s"), SpellId, Tab, Position, Count,
				SourceTabPlusOne != 0u ? *FString::Printf(TEXT(" from %u"), SourceTabPlusOne - 1u) : TEXT("")));
		}
		else
		{
			Sent.Add(FString::Printf(TEXT("%s %u tab %u at %u"), Op == AC_SPELL_FAVORITE_OP_PLACE ? TEXT("place")
				: Op == AC_SPELL_FAVORITE_OP_REMOVE ? TEXT("remove") : TEXT("append"), SpellId, Tab, Position));
		}
		const uint32 Seq = NextSeq;
		NextSeq += 2u;
		return Seq;
	};
	Domain->TestSpellCastSender = [&Sent](int64 SpellId)
	{
		Sent.Add(FString::Printf(TEXT("cast %lld"), SpellId));
		return true;
	};
	Domain->TestSpellSelectionSender = [&Sent](int64 SpellId)
	{
		Sent.Add(FString::Printf(TEXT("select %lld"), SpellId));
		return true;
	};
	const auto Answer = [Domain](uint32 Result)
	{
		FAcSpellFavoriteAckState Ack;
		Ack.RequestSeq = Domain->FavoriteEdit.GetPendingSeq();
		Ack.Result = Result;
		Domain->SettleFavoriteEdit(true, Ack, FPlatformTime::Seconds());
	};
	UAcSpellBarWindows& Windows = Domain->EnsureSpellBarWindows();
	Windows.BindForTesting(nullptr, Manager);

	Windows.TickWindows(true);
	TestFalse(TEXT("Single mode queues nothing"), Windows.CastOnTab(1, 30));
	TestTrue(TEXT("and sends nothing"), Sent.IsEmpty());
	Manager->GetLayoutProfiles().SetSpellBarMode(EAcSpellBarMode::Split, FPlatformTime::Seconds());
	Windows.TickWindows(true);
	TestTrue(TEXT("Split mode"), Windows.IsSplit());

	// A cast on the open tab goes at once.
	TestTrue(TEXT("a cast on the open tab"), Windows.CastOnTab(0, 20));
	TestEqual(TEXT("goes at once, no switch"), Sent, TArray<FString>({TEXT("cast 20")}));
	Sent.Reset();

	// A cast on tab 2 (not open): the switch, then the cast once it answered and the bar shows tab 2.
	TestTrue(TEXT("a cast on tab 2 is queued"), Windows.CastOnTab(1, 30));
	TestEqual(TEXT("the switch goes first"), Sent, TArray<FString>({TEXT("tab 1")}));
	TestTrue(TEXT("a second sequence waits for the first"), !Windows.CastOnTab(2, 40) && Windows.IsDispatchPending());
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("answered, but the bar still shows tab 1: no cast yet"), Sent.Num(), 1);
	Snapshot.ActiveTab = 1;
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("the bar shows tab 2: the cast goes, after the switch"), Sent,
		TArray<FString>({TEXT("tab 1"), TEXT("cast 30")}));
	TestTrue(TEXT("its latency is measured"), Windows.GetLastCastLatencyMs() >= 0.0 && !Windows.IsDispatchPending());
	Sent.Reset();

	// A double-click on another tab's slot: its click's selection waits for the switch, and the cast takes its place.
	Snapshot.ActiveTab = 0;
	TestTrue(TEXT("a click on tab 4's spell"), Windows.SelectOnTab(3, 60));
	TestTrue(TEXT("and the double-click's cast"), Windows.CastOnTab(3, 60));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Snapshot.ActiveTab = 3;
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("the switch, then the cast alone"), Sent, TArray<FString>({TEXT("tab 3"), TEXT("cast 60")}));
	Sent.Reset();
	Snapshot.ActiveTab = 1;

	// The open tab moves elsewhere before the cast goes: nothing is cast, and the player is told.
	TestTrue(TEXT("a cast on tab 3"), Windows.CastOnTab(2, 40));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Snapshot.ActiveTab = 5;
	const int32 PostedBefore = Posted;
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("a moved tab casts nothing"), Sent, TArray<FString>({TEXT("tab 2")}));
	TestTrue(TEXT("says why once, and the sequence ends"), Posted == PostedBefore + 1 && !Windows.IsDispatchPending());
	Sent.Reset();

	// A switch the bridge refuses casts nothing (the domain says why).
	TestTrue(TEXT("a cast on tab 4"), Windows.CastOnTab(3, 60));
	Answer(AC_SPELL_FAVORITE_RESULT_STALE);
	Snapshot.ActiveTab = 3;
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("a refused switch casts nothing"), Sent, TArray<FString>({TEXT("tab 3")}));
	TestFalse(TEXT("and ends the sequence"), Windows.IsDispatchPending());
	Sent.Reset();
	Snapshot.ActiveTab = 0;

	// The bar never comes to show the tab: the step gives up, sending nothing.
	TestTrue(TEXT("a selection on tab 2"), Windows.SelectOnTab(1, 30));
	Answer(AC_SPELL_FAVORITE_RESULT_UNCHANGED);
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestTrue(TEXT("it waits for the bar to show the tab"), Windows.IsDispatchPending());
	Windows.TickDispatch(FPlatformTime::Seconds() + 5.0);
	TestEqual(TEXT("no snapshot shows it: nothing selected"), Sent, TArray<FString>({TEXT("tab 1")}));
	TestFalse(TEXT("and the sequence ends"), Windows.IsDispatchPending());
	Sent.Reset();

	// v133: a place on a tab that is not open is one PLACE_IN_TAB, no switch; a move between windows is one too, its
	// source named in the same request.
	TestTrue(TEXT("a place on tab 3 (tab 1 open)"), Windows.PlaceOnTab(2, 70, 1));
	TestEqual(TEXT("one request on that tab, no switch"), Sent,
		TArray<FString>({TEXT("place-in-tab 70 tab 2 at 1 count 2")}));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestFalse(TEXT("which ends it"), Windows.IsDispatchPending());
	Sent.Reset();
	TestTrue(TEXT("a move from tab 3 to tab 1 (tab 1 open)"), Windows.MoveSpellBetweenTabs(2, 0, 40, 0));
	TestEqual(TEXT("one request: placed on tab 1 out of tab 3"), Sent,
		TArray<FString>({TEXT("place-in-tab 40 tab 0 at 0 count 2 from 2")}));
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestFalse(TEXT("one request, then done"), Windows.IsDispatchPending());
	TestEqual(TEXT("nothing else was sent"), Sent.Num(), 1);
	Sent.Reset();
	// A drop on another tab's number: appended (past the end) out of its source, still one request.
	TestTrue(TEXT("a move onto tab 4's number"), Windows.MoveSpellBetweenTabs(2, 3, 50, INDEX_NONE));
	TestEqual(TEXT("appended at the target's count"), Sent,
		TArray<FString>({TEXT("place-in-tab 50 tab 3 at 1 count 1 from 2")}));
	// A refused move ends the sequence: nothing follows it (the bridge refused before removing anything).
	const int32 PostedBeforeMove = Posted;
	Answer(AC_SPELL_FAVORITE_RESULT_ALREADY_IN_TAB);
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestTrue(TEXT("a refusal says why once and ends it"), Posted == PostedBeforeMove + 1 && !Windows.IsDispatchPending());
	TestEqual(TEXT("and sends nothing more"), Sent.Num(), 1);
	Sent.Reset();
	TestFalse(TEXT("a move onto its own tab is refused"), Windows.MoveSpellBetweenTabs(2, 2, 40, 0));
	TestTrue(TEXT("and sends nothing"), Sent.IsEmpty());

	// Native split-bar drops clear Steps right away and wait on PendingCellsTab until the bar reflects the new order:
	// a second drop must be refused until those pending cells settle.
	Domain->TestNativeFavoriteSender = [&Sent](const FAcNativeFavoriteEdit& Edit)
	{
		Sent.Add(FString::Printf(TEXT("native %u at %d"), Edit.SpellId, Edit.Position));
		return true;
	};
	TestTrue(TEXT("a native split drop starts with pending cells"), Windows.PlaceOnTab(0, 70, 1, {10, 0, 70, 20}));
	TestTrue(TEXT("steps cleared while pending cells wait"), !Windows.IsDispatchPending() && Windows.IsEditPending() &&
		Windows.GetPendingCellsTab() == 0);
	TestFalse(TEXT("a second PlaceOnTab is refused while pending cells wait"), Windows.PlaceOnTab(0, 80, 0, {80, 10, 20}));
	TestFalse(TEXT("AppendToTab is refused while pending cells wait"), Windows.AppendToTab(1, 80));
	TestFalse(TEXT("MoveSpellBetweenTabs is refused while pending cells wait"), Windows.MoveSpellBetweenTabs(1, 0, 30, 0, {30, 10, 20}));
	TestEqual(TEXT("only the first native drop was sent"), Sent, TArray<FString>({TEXT("native 70 at 1")}));
	TestEqual(TEXT("pending cells tab is unchanged"), Windows.GetPendingCellsTab(), 0);
	const TArray<FAcUiActionBarSpell> OriginalTab0 = Snapshot.Tabs[0].Spells;
	FAcUiActionBarSpell AddedSpell;
	AddedSpell.SpellId = 70;
	Snapshot.Tabs[0].Spells.Insert(AddedSpell, 1);
	Snapshot.Tabs[0].SourceCount = Snapshot.Tabs[0].Spells.Num();
	Windows.ReconcileCells(Snapshot);
	TestFalse(TEXT("once the bar shows the new order, pending cells settle"), Windows.IsEditPending());
	Snapshot.Tabs[0].Spells = OriginalTab0;
	Snapshot.Tabs[0].SourceCount = OriginalTab0.Num();
	Domain->TestNativeFavoriteSender = nullptr;
	Sent.Reset();
	Snapshot.ActiveTab = 2;

	// Back to Single while a switch is in flight: what was queued in Split never goes.
	TestTrue(TEXT("a cast on tab 1"), Windows.CastOnTab(0, 10));
	Manager->GetLayoutProfiles().SetSpellBarMode(EAcSpellBarMode::Single, FPlatformTime::Seconds());
	Answer(AC_SPELL_FAVORITE_RESULT_APPLIED);
	Snapshot.ActiveTab = 0;
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("Single mode: the switch went, the cast does not"), Sent, TArray<FString>({TEXT("tab 0")}));
	TestFalse(TEXT("and the sequence is dropped"), Windows.IsDispatchPending());
	Windows.Teardown();
	return true;
}

// #2655 (review 31: "an option to hide spell tabs outside of edit mode, that lets players make sleeker bars"): a window's
// element option `tabs` (Show tabs: Always / Only in Edit HUD) hides its strip outside Edit HUD and its room collapses;
// in Edit HUD the strip shows again. It is the window's own (the spell bar keeps its strip), read from its profile entry,
// and the tab keys still step the window's tab while the strip is hidden.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarShowTabsTest,
	"Mattekar.UI.ActionBar.SplitShowTabsOption",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarShowTabsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the split spell bar checks are skipped"));
		return true;
	}
	FEditHudScope EditHud(false);
	FFixture Fixture(TEXT(R"("ActionBar":{"spellBarMode":"split","spellTabs":[{"tab":1},{"tab":3},{"tab":5,"window":3}]},)")
		TEXT(R"("ActionBar.3":{"detached":true,"anchor":[0.5,0.4],"options":{"tabs":"edit_hud"}})"));
	UAcSpellBarWindows& Windows = Fixture.Windows();
	UAcActionBarWidget* Third = Windows.FindWindow(TEXT("3"));
	if (!TestNotNull(TEXT("tab 3's window, from the profile"), Third))
	{
		return false;
	}
	TArray<FAcHudElementOption> Options;
	Third->GetElementOptions(Options);
	const FAcHudElementOption* Tabs = Options.FindByPredicate([](const FAcHudElementOption& Option)
	{
		return Option.Key == TEXT("tabs");
	});
	TestTrue(TEXT("the element menu offers Show tabs: Always, Only in Edit HUD"), Tabs != nullptr &&
		Tabs->Choices.Num() == 2 && Tabs->Choices[0].Label.ToString() == TEXT("Always") &&
		Tabs->Choices[1].Label.ToString() == TEXT("Only in Edit HUD"));
	TestEqual(TEXT("the window's entry chose Only in Edit HUD"), Third->GetElementOptionChoice(TEXT("tabs")), 1);
	TestEqual(TEXT("the spell bar's has no option: Always"), Fixture.SpellBar->GetElementOptionChoice(TEXT("tabs")), 0);

	// Outside Edit HUD: the window is its slots alone; the spell bar keeps its strip.
	FVector2D Origin = FVector2D::ZeroVector;
	FVector2D Hidden = FVector2D::ZeroVector;
	Third->GetFrameScreenRect(Origin, Hidden);
	TestTrue(TEXT("outside Edit HUD the window shows no tabs"), !Third->AreSpellTabsShown() &&
		!Third->TabIndicators->IsVisible());
	TestTrue(TEXT("and no header"), !Third->IsSpellHeaderShown());
	TestTrue(TEXT("the spell bar still shows its strip"), Fixture.SpellBar->AreSpellTabsShown() &&
		Fixture.SpellBar->IsSpellHeaderShown());
	TestEqual(TEXT("a tab number takes no drop while hidden"), Third->GetSpellTabAt(Origin + Hidden * 0.5), INDEX_NONE);
	TestTrue(TEXT("the tab keys still step the window's tab"), Windows.StepShownTab(TEXT("3"), EAcSpellTabStep::Next) &&
		Windows.GetShownTab(TEXT("3")) == 4);

	// In Edit HUD the strip is back, and the window is taller by it.
	EditHud.Set(true);
	Fixture.Tick();
	FVector2D Shown = FVector2D::ZeroVector;
	Third->GetFrameScreenRect(Origin, Shown);
	TestTrue(TEXT("in Edit HUD the window shows its tabs"), Third->AreSpellTabsShown() && Third->IsSpellHeaderShown() &&
		Third->TabIndicators->IsVisible());
	TestTrue(FString::Printf(TEXT("and the header's room (%.1f tall, was %.1f)"), Shown.Y, Hidden.Y), Shown.Y > Hidden.Y + 4.0);

	// Out again: the room collapses back.
	EditHud.Set(false);
	Fixture.Tick();
	FVector2D Again = FVector2D::ZeroVector;
	Third->GetFrameScreenRect(Origin, Again);
	TestTrue(FString::Printf(TEXT("out of Edit HUD it is as short as before (%.1f, was %.1f)"), Again.Y, Hidden.Y),
		FMath::IsNearlyEqual(Again.Y, Hidden.Y, 1.0) && !Third->IsSpellHeaderShown());
	return true;
}

// #2655 (review 31: "in edit hud, the cursor should change to the four headed arrow to show it can be moved from
// there"): in Edit HUD the spell bar's and a split window's name bar show the move cursor and the bar's grip the
// resize one (its top-right corner: NESW); over the slots, and outside Edit HUD, nothing is leased.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarEditHudCursorTest,
	"Mattekar.UI.ActionBar.EditHudCursorRoles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarEditHudCursorTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the split spell bar checks are skipped"));
		return true;
	}
	FEditHudScope EditHud(true);
	FFixture Fixture(TEXT(R"("ActionBar":{"spellBarMode":"split","spellTabs":[{"tab":1},{"tab":3}]},)")
		TEXT(R"("ActionBar.3":{"detached":true,"anchor":[0.5,0.4]})"));
	Fixture.Tick();
	UAcActionBarWidget* SpellBar = Fixture.SpellBar;
	UAcActionBarWidget* Third = Fixture.Windows().FindWindow(TEXT("3"));
	if (!TestNotNull(TEXT("tab 3's window"), Third))
	{
		return false;
	}
	FVector2D Handle = FVector2D::ZeroVector;
	TSharedPtr<SWidget> HandleWidget;
	float Scale = 0.0f;
	TestTrue(TEXT("the spell bar's name bar is laid out"), SpellBar->FindLayoutDragPoint(Handle, HandleWidget, Scale));
	TestEqual(TEXT("over it: the move cursor"), SpellBar->GetLayoutCursorRoleAt(Handle), uint32(AC_CURSOR_ROLE_DRAG));
	FAcHudPanelResizeFacts Grip;
	TSharedPtr<SWidget> GripWidget;
	TestTrue(TEXT("its grip is laid out"), SpellBar->FindLayoutResizePoint(Grip, GripWidget));
	TestEqual(TEXT("over the top-right grip: the NE-SW resize cursor"), SpellBar->GetLayoutCursorRoleAt(Grip.PressScreen),
		uint32(AC_CURSOR_ROLE_RESIZE_NESW));
	const UWidget* FirstSlot = SpellBar->GetSpellSlot(0);
	const FVector2D OverSlot = FirstSlot != nullptr
		? FVector2D(FirstSlot->GetCachedGeometry().LocalToAbsolute(FirstSlot->GetCachedGeometry().GetLocalSize() * 0.5))
		: FVector2D::ZeroVector;
	TestEqual(TEXT("over a spell: no layout cursor"), SpellBar->GetLayoutCursorRoleAt(OverSlot),
		uint32(AC_CURSOR_ROLE_UNKNOWN));
	FVector2D WindowHandle = FVector2D::ZeroVector;
	TestTrue(TEXT("the split window's name bar is laid out"), Third->FindLayoutDragPoint(WindowHandle, HandleWidget, Scale));
	TestEqual(TEXT("over it: the move cursor"), Third->GetLayoutCursorRoleAt(WindowHandle), uint32(AC_CURSOR_ROLE_DRAG));

	EditHud.Set(false);
	Fixture.Tick();
	TestEqual(TEXT("outside Edit HUD the name bar's place shows none"), SpellBar->GetLayoutCursorRoleAt(Handle),
		uint32(AC_CURSOR_ROLE_UNKNOWN));
	TestEqual(TEXT("nor the grip's"), SpellBar->GetLayoutCursorRoleAt(Grip.PressScreen), uint32(AC_CURSOR_ROLE_UNKNOWN));
	TestEqual(TEXT("and the bar leases nothing"), SpellBar->GetLeasedLayoutCursorRole(), uint32(AC_CURSOR_ROLE_UNKNOWN));
	return true;
}

// #3209: in Split mode the endowment shows in the window holding tab 1 (wherever it sits) and nowhere else; a click on it
// selects it on that window's tab through the dispatch (its tab opens first), and a double-click casts it at once: the
// caster's use needs no open tab.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSpellBarEndowmentSplitTest,
	"Mattekar.UI.ActionBar.EndowmentSplit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSpellBarEndowmentSplitTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSpellBarTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the split spell bar checks are skipped"));
		return true;
	}
	FFixture Fixture(TEXT(R"("ActionBar":{"spellBarMode":"split","spellTabs":[{"tab":2},{"tab":1}]},)")
		TEXT(R"("ActionBar.1":{"detached":true,"anchor":[0.5,0.4]})"));
	UAcSpellBarWindows& Windows = Fixture.Windows();
	if (!TestEqual(TEXT("tab 1 sits in its own window"), Windows.GetTabWindow(0), FString(TEXT("1"))))
	{
		return false;
	}
	UAcActionBarWidget* TabOneWindow = Windows.FindWindow(TEXT("1"));
	if (!TestNotNull(TEXT("tab 1's window"), TabOneWindow))
	{
		return false;
	}
	TArray<FString> Sent;
	Fixture.Domain->TestSpellTabSender = [&Sent](uint32 Tab)
	{
		Sent.Add(FString::Printf(TEXT("tab %u"), Tab));
		return 2u;
	};
	Fixture.Domain->TestEndowmentSender = [&Sent](uint32 Operation, int32 Tab, int64 ItemIid)
	{
		Sent.Add(Operation == AC_SPELL_ENDOWMENT_OP_SELECT ? FString::Printf(TEXT("select endowment tab %d"), Tab)
			: FString::Printf(TEXT("cast endowment %lld"), ItemIid));
		return true;
	};
	Fixture.Snapshot.Endowment.bPresent = true;
	Fixture.Snapshot.Endowment.ItemIid = 0x80002F75;
	Fixture.Snapshot.Endowment.Spell.SpellId = 0x51;
	// Retail's open tab is tab 2, on the spell bar.
	Fixture.Snapshot.ActiveTab = 1;
	Fixture.SpellBar->RefreshSplitView();
	TabOneWindow->RefreshSplitView();
	Fixture.Tick();
	TestTrue(TEXT("tab 1's window shows the endowment"), TabOneWindow->IsEndowmentShown());
	TestFalse(TEXT("the spell bar does not"), Fixture.SpellBar->IsEndowmentShown());

	UAcActionBarSlotWidget* Endowment = TabOneWindow->GetEndowmentSlot();
	if (!TestNotNull(TEXT("its slot"), Endowment))
	{
		return false;
	}
	UAcUiItemSlot* Tile = const_cast<UAcUiItemSlot*>(Endowment->GetTile());
	if (!TestNotNull(TEXT("its tile"), Tile))
	{
		return false;
	}
	FAcUiPayload Payload;
	Tile->OnSlotDoubleClicked().Broadcast(*Tile, Payload);
	TestEqual(TEXT("a double-click casts it at once, no tab switch"), Sent, TArray<FString>({TEXT("cast endowment 2147495797")}));
	Sent.Reset();
	Tile->OnSlotClicked().Broadcast(*Tile, Payload);
	TestEqual(TEXT("a click opens tab 1 first"), Sent, TArray<FString>({TEXT("tab 0")}));
	FAcSpellFavoriteAckState Ack;
	Ack.RequestSeq = Fixture.Domain->FavoriteEdit.GetPendingSeq();
	Ack.Result = AC_SPELL_FAVORITE_RESULT_APPLIED;
	Fixture.Domain->SettleFavoriteEdit(true, Ack, FPlatformTime::Seconds());
	Fixture.Snapshot.ActiveTab = 0;
	Windows.TickDispatch(FPlatformTime::Seconds());
	TestEqual(TEXT("then selects the endowment on it"), Sent,
		TArray<FString>({TEXT("tab 0"), TEXT("select endowment tab 0")}));
	return true;
}

#endif
