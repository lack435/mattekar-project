#include "Kit/AcUiContextMenu.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcInventoryWidget.h"
#include "AcLegacyViewDomain.h"
#include "AcUiEscape.h"
#include "AcUiPresentation.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/SAcUiContextMenuHost.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-20d kit: UAcUiContextMenu. The menu lives in its window's tree (here the Inventory's item
// menu, its first user) and shows above every window on the game viewport's overlay, which the test owns
// and paints (FHudLayoutTestViewport); presses are handed to the menu as its press watcher hands them.

struct FAcUiContextMenuTestAccess
{
	static void Press(UAcUiContextMenu& Menu, const FVector2D& ScreenPosition) { Menu.HandlePress(ScreenPosition); }
	static bool IsWatchingPresses(const UAcUiContextMenu& Menu) { return Menu.IsWatchingPresses(); }
};

namespace AcUiKitContextMenuTests
{
	TArray<FAcUiMenuItem> ThreeEntries()
	{
		TArray<FAcUiMenuItem> Entries;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FAcUiMenuItem& Entry = Entries.AddDefaulted_GetRef();
			Entry.Label = FText::FromString(FString::Printf(TEXT("Entry %d"), Index));
			Entry.Payload.Key = TEXT("entry");
			Entry.Payload.Id = 100 + Index;
		}
		Entries[1].bEnabled = false;
		Entries[1].DisabledReason = FText::FromString(TEXT("Not now."));
		Entries[2].bSeparatorBefore = true;
		return Entries;
	}

	/** The Inventory (its item menu hosts the test's entries), open with nothing in it. */
	struct FMenuWindow
	{
		FHudLayoutTestViewport Viewport;
		UAcInventoryDomain* Domain = nullptr;
		UAcUiWindowManager* WindowManager = nullptr;
		UAcInventoryWidget* Inventory = nullptr;
		UAcUiContextMenu* Menu = nullptr;

		bool Open(FAutomationTestBase& Test)
		{
			Inventory = AcInventoryWidgetTests::OpenInventory(Test, Viewport, Domain, WindowManager);
			Menu = Inventory != nullptr ? FAcInventoryWidgetTestAccess::ItemMenu(*Inventory) : nullptr;
			if (Menu == nullptr)
			{
				return false;
			}
			AcInventoryWidgetTests::Publish(*Domain->GetModel(), {});
			Menu->SetItems(ThreeEntries());
			return true;
		}

		~FMenuWindow()
		{
			if (Menu != nullptr)
			{
				Menu->Close();
			}
			if (Inventory != nullptr)
			{
				Inventory->RemoveFromParent();
			}
		}
	};
}

// Entries are pooled kit buttons named Item0..N in order; each click carries its payload back, after the
// menu has closed; a disabled entry says why; the walks and tooling reach the entries by their names; and
// the plate opens beside its anchor, flipped or moved to stay in the viewport.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitContextMenuItemsTest,
	"Mattekar.UI.Kit.ContextMenu.ItemsCarryPayload",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitContextMenuItemsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitContextMenuTests;
	FMenuWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiContextMenu& Menu = *Window.Menu;
	TestFalse(TEXT("a menu starts closed"), Menu.IsOpen());
	TestFalse(TEXT("and a closed menu's anchor is not shown (its entries can't be pressed)"), Menu.IsVisible());
	Menu.OpenAt(FVector2D(200.0, 200.0));
	TestTrue(TEXT("it opens"), Menu.IsOpen() && Menu.IsVisible() && UAcUiContextMenu::GetOpenMenu() == &Menu);
	TestEqual(TEXT("three entries"), Menu.GetItemCount(), 3);
	UAcUiButton* Second = Menu.GetItemButton(1);
	TestTrue(TEXT("named by place"), Menu.GetItemButton(0) != nullptr && Menu.GetItemButton(0)->GetName() == TEXT("Item0"));
	TestTrue(TEXT("the disabled entry is off"), Second != nullptr && !Second->GetIsEnabled());
	TestTrue(TEXT("tooling resolves an entry by the menu's name"), AcUiKitChrome::Resolve(*Window.Inventory->WidgetTree,
		Window.Inventory->GetWindowFrame(), TEXT("InventoryItemMenu/Item2")) == Menu.GetItemButton(2));
	bool bWalked = false;
	AcUiKitChrome::ForEachWidgetAndKitControl(*Window.Inventory->WidgetTree, [&bWalked, &Menu](UWidget& Widget)
	{
		bWalked |= &Widget == Menu.GetItemButton(2);
	});
	TestTrue(TEXT("the audio and conformance walk visits the entries"), bWalked);

	int32 Closed = 0;
	FAcUiPayload Chosen;
	bool bOpenWhenChosen = true;
	Menu.OnClosed().AddLambda([&Closed](UAcUiContextMenu&) { ++Closed; });
	Menu.OnItemChosen().AddLambda([&Chosen, &bOpenWhenChosen](UAcUiContextMenu& Source, const FAcUiPayload& Payload)
	{
		Chosen = Payload;
		bOpenWhenChosen = Source.IsOpen();
	});
	Menu.GetItemButton(2)->OnClicked.Broadcast();
	TestEqual(TEXT("the chosen entry's payload comes back"), Chosen.Id, static_cast<int64>(102));
	TestFalse(TEXT("after the menu closed"), bOpenWhenChosen);
	TestEqual(TEXT("which it says once"), Closed, 1);
	TestNull(TEXT("no kit menu is open"), UAcUiContextMenu::GetOpenMenu());
	Menu.Close();
	TestEqual(TEXT("closing a closed menu says nothing"), Closed, 1);

	// Placement: below and right of the pointer; flipped left and above near the viewport's far edges.
	const FVector2D Host(1000.0, 600.0);
	const FVector2D Size(200.0, 150.0);
	TestEqual(TEXT("at the pointer, down and right"), SAcUiContextMenuHost::PlaceMenu(Host, Size,
		FSlateRect(100.0f, 100.0f, 100.0f, 100.0f), false), FVector2D(100.0, 100.0));
	TestEqual(TEXT("near the right and bottom edges, left of and above it"), SAcUiContextMenuHost::PlaceMenu(Host, Size,
		FSlateRect(950.0f, 550.0f, 950.0f, 550.0f), false), FVector2D(750.0, 400.0));
	TestEqual(TEXT("under a control, its right edge on the control's"), SAcUiContextMenuHost::PlaceMenu(Host, Size,
		FSlateRect(500.0f, 20.0f, 540.0f, 50.0f), true), FVector2D(340.0, 50.0));
	TestEqual(TEXT("never off the viewport"), SAcUiContextMenuHost::PlaceMenu(Host, FVector2D(1200.0, 900.0),
		FSlateRect(10.0f, 10.0f, 10.0f, 10.0f), false), FVector2D(0.0, 0.0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitContextMenuTextScaleTest,
	"Mattekar.UI.Kit.ContextMenu.TextScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitContextMenuTextScaleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted menu scale checks are skipped"));
		return true;
	}
	const TOptional<float> PriorScale = AcUiPresentation::GetTextScaleOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorScale); };
	AcUiPresentation::SetTextScaleOverride(1.0f);
	AcUiKitContextMenuTests::FMenuWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	// A separate kit menu: Inventory dismisses its item menu when a refresh finds no item.
	UAcUiContextMenu& Menu = *NewObject<UAcUiContextMenu>(Window.Inventory);
	Menu.TakeWidget();
	ON_SCOPE_EXIT { Menu.ReleaseSlateResources(true); };
	TArray<FAcUiMenuItem> Items = AcUiKitContextMenuTests::ThreeEntries();
	Items[0].Label = FText::FromString(TEXT("A longer context menu entry"));
	Menu.SetItems(Items);
	Menu.OpenAt(FVector2D(1800.0, 1000.0));
	const auto Paint = [&Window](const FIntPoint& Size = FIntPoint(1920, 1080))
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			PaintHudLayoutTestViewport(Window.Viewport, Size);
		}
	};
	Paint();
	UAcUiButton* Button = Menu.GetItemButton(0);
	if (!TestTrue(TEXT("the menu has a painted label"), Button && Button->GetLabelText()))
	{
		return false;
	}
	const UTextBlock& Label = *Button->GetLabelText();
	const double BeforeTextHeight = Label.GetCachedGeometry().GetAbsoluteSize().Y;
	const double BeforeRowHeight = Button->GetCachedGeometry().GetAbsoluteSize().Y;
	FSlateRect BeforeRect{};
	TestTrue(TEXT("the menu is painted at scale 1"), Menu.GetOpenRect(BeforeRect));
	TestTrue(TEXT("the label has positive height"), BeforeTextHeight > 0.0);

	AcUiPresentation::SetTextScaleOverride(1.5f);
	Paint();
	const double AfterTextHeight = Label.GetCachedGeometry().GetAbsoluteSize().Y;
	FSlateRect AfterRect{};
	TestTrue(TEXT("the open menu is painted at scale 1.5"), Menu.GetOpenRect(AfterRect));
	TestTrue(FString::Printf(TEXT("the painted label grows with Text Scale (%.1f -> %.1f)"),
		BeforeTextHeight, AfterTextHeight), AfterTextHeight >= BeforeTextHeight * 1.4);
	TestTrue(TEXT("the row grows to fit the label"), Button->GetCachedGeometry().GetAbsoluteSize().Y > BeforeRowHeight);
	TestTrue(TEXT("the menu grows to fit its widest row"), AfterRect.GetSize().X > BeforeRect.GetSize().X);
	TestTrue(TEXT("the enlarged menu stays within the viewport"), AfterRect.Left >= 0.0f && AfterRect.Top >= 0.0f &&
		AfterRect.Right <= 1920.0f && AfterRect.Bottom <= 1080.0f);
	AddInfo(FString::Printf(TEXT("Painted text height %.1f -> %.1f; menu width %.1f -> %.1f"),
		BeforeTextHeight, AfterTextHeight, BeforeRect.GetSize().X, AfterRect.GetSize().X));

	Paint(FIntPoint(160, 240));
	FSlateRect NarrowRect{};
	TestTrue(TEXT("a menu wider than the viewport is clamped to it"), Menu.GetOpenRect(NarrowRect) &&
		NarrowRect.Left >= 0.0f && NarrowRect.Right <= 160.0f);
	const FGeometry& NarrowLabel = Label.GetCachedGeometry();
	TestTrue(TEXT("the long label fits within the clamped menu"), NarrowLabel.GetAbsolutePosition().X >= 0.0f &&
		NarrowLabel.GetAbsolutePosition().X + NarrowLabel.GetAbsoluteSize().X <= 160.0f);

	Menu.Close();
	AcUiPresentation::SetTextScaleOverride(1.0f);
	Menu.OpenAt(FVector2D(1800.0, 1000.0));
	Paint();
	TestTrue(TEXT("reopening at scale 1 restores the painted text height"),
		FMath::IsNearlyEqual(Label.GetCachedGeometry().GetAbsoluteSize().Y, BeforeTextHeight, 1.0));
	return true;
}

// A press anywhere outside the open menu closes it (the press goes on to what it hit); one on the menu,
// or on the control it opened under (whose own click toggles it), does not. The menu watches presses
// only while open.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitContextMenuClickOutsideTest,
	"Mattekar.UI.Kit.ContextMenu.ClickOutsideDismisses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitContextMenuClickOutsideTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitContextMenuTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted menu checks are skipped"));
		return true;
	}
	FMenuWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	UAcUiContextMenu& Menu = *Window.Menu;
	Menu.OpenAt(FVector2D(300.0, 300.0));
	PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	FSlateRect Rect;
	if (!TestTrue(TEXT("the open menu is laid out beside the pointer"), Menu.GetOpenRect(Rect) &&
		FMath::IsNearlyEqual(Rect.Left, 300.0f, 1.0f) && FMath::IsNearlyEqual(Rect.Top, 300.0f, 1.0f)))
	{
		return false;
	}
	// Opened again elsewhere while open: until it is laid out there, it claims no place (its plate's cached
	// geometry is still the old place); once painted it is at the new anchor.
	Menu.OpenAt(FVector2D(700.0, 500.0));
	FSlateRect Moved;
	TestFalse(TEXT("re-anchored, it has no place until it is laid out again"), Menu.GetOpenRect(Moved));
	PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	TestTrue(TEXT("then it is at the new anchor"), Menu.GetOpenRect(Moved) &&
		FMath::IsNearlyEqual(Moved.Left, 700.0f, 1.0f) && FMath::IsNearlyEqual(Moved.Top, 500.0f, 1.0f));
	Menu.OpenAt(FVector2D(300.0, 300.0));
	PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	TestTrue(TEXT("its plate stops a press from reaching the world"),
		UAcHudPanel::IsPointerOverHud(FVector2D(Rect.GetCenter())));
	TestTrue(TEXT("it watches presses while open"), FAcUiContextMenuTestAccess::IsWatchingPresses(Menu));
	FAcUiContextMenuTestAccess::Press(Menu, FVector2D(Rect.GetCenter()));
	TestTrue(TEXT("a press on the menu leaves it open"), Menu.IsOpen());
	FAcUiContextMenuTestAccess::Press(Menu, FVector2D(Rect.Right + 40.0f, Rect.Bottom + 40.0f));
	TestFalse(TEXT("a press outside it closes it"), Menu.IsOpen());
	TestFalse(TEXT("and it stops watching"), FAcUiContextMenuTestAccess::IsWatchingPresses(Menu));
	TestFalse(TEXT("its plate no longer holds the pointer (the window is elsewhere)"),
		UAcHudPanel::IsPointerOverHud(FVector2D(Rect.GetCenter())));

	// Opened under a control: a press on that control is the control's own (its click toggles the menu).
	const UAcUiButton* Settings = AcInventoryWidgetTests::Find<UAcUiButton>(*Window.Inventory, TEXT("InventorySettings"));
	if (!TestNotNull(TEXT("the settings button"), Settings))
	{
		return false;
	}
	Menu.OpenBelow(*Settings, true);
	const FGeometry& Button = Settings->GetCachedGeometry();
	const FVector2D OnButton = FVector2D(Button.LocalToAbsolute(FVector2D(Button.GetLocalSize()) * 0.5));
	FAcUiContextMenuTestAccess::Press(Menu, OnButton);
	TestTrue(TEXT("a press on the control it opened under leaves it to that control"), Menu.IsOpen());
	Menu.Close();
	return true;
}

// Escape closes an open menu and only that: the window it belongs to stays open (ADR 0046 section 7:
// menus before any window's own step), and the next Escape reaches the window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitContextMenuEscapeTest,
	"Mattekar.UI.Kit.ContextMenu.EscapeClosesMenuOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitContextMenuEscapeTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitContextMenuTests;
	FMenuWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Menu->OpenAt(FVector2D(300.0, 300.0));
	const auto EscapePlan = [&Window]()
	{
		FAcUiEscapeInputs Inputs;
		Window.WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		Window.WindowManager->DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		return Steps;
	};
	TArray<FAcUiEscapeStep> Steps = EscapePlan();
	if (!TestTrue(TEXT("with a menu open, Escape's first step closes menus"), !Steps.IsEmpty() &&
		Steps[0].Kind == EAcUiEscapeStepKind::DismissMenus))
	{
		return false;
	}
	UObject* Consumer = nullptr;
	TestTrue(TEXT("the step takes the Escape"), Window.WindowManager->RunEscapeWindowStep(Steps[0], Consumer));
	TestFalse(TEXT("the menu closed"), Window.Menu->IsOpen());
	TestTrue(TEXT("the window stays open"), Window.Inventory->IsInventoryOpen());
	Steps = EscapePlan();
	TestTrue(TEXT("the next Escape is the window's"), !Steps.IsEmpty() && Steps[0].Kind != EAcUiEscapeStepKind::DismissMenus);
	TestFalse(TEXT("closing menus with none open takes nothing"), UAcUiWindowManager::DismissAllMenus());
	return true;
}

// The menu never takes the keyboard (ADR 0046 section 6): opening it leaves the focus where it was,
// and neither its entries nor its plate can hold it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitContextMenuKeyboardTest,
	"Mattekar.UI.Kit.ContextMenu.NeverTakesKeyboard",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitContextMenuKeyboardTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitContextMenuTests;
	FMenuWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const uint32 User = Slate.GetUserIndexForKeyboard();
	const TSharedPtr<SWidget> Before = Slate.GetUserFocusedWidget(User);
	Window.Menu->OpenAt(FVector2D(300.0, 300.0));
	if (FApp::CanEverRender())
	{
		PaintHudLayoutTestViewport(Window.Viewport, FIntPoint(1920, 1080));
	}
	TestTrue(TEXT("opening the menu leaves the keyboard where it was"), Slate.GetUserFocusedWidget(User) == Before);
	for (int32 Index = 0; Index < Window.Menu->GetItemCount(); ++Index)
	{
		const UAcUiButton* Entry = Window.Menu->GetItemButton(Index);
		TestTrue(FString::Printf(TEXT("entry %d takes no keyboard"), Index), Entry != nullptr && !Entry->GetIsFocusable());
	}
	const TSharedPtr<SWidget> Plate = Window.Menu->GetPlate() != nullptr ? Window.Menu->GetPlate()->GetCachedWidget() : nullptr;
	TestTrue(TEXT("nor does its plate"), Plate.IsValid() && !Plate->SupportsKeyboardFocus());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcOriginalViewMenuCleanupTest,
	"Mattekar.UI.OriginalView.ClosesContextMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcOriginalViewMenuCleanupTest::RunTest(const FString& Parameters)
{
	AcUiKitContextMenuTests::FMenuWindow Window;
	if (!Window.Open(*this))
	{
		return false;
	}
	Window.Menu->OpenAt(FVector2D(300.0, 300.0));
	TestTrue(TEXT("Inventory menu starts open"), UAcUiContextMenu::GetOpenMenu() == Window.Menu);
	UAcLegacyViewDomain* Legacy = NewObject<UAcLegacyViewDomain>();
	Legacy->PrepareMattekarUiForEntry();
	TestNull(TEXT("Original View entry dismisses the detached kit menu"), UAcUiContextMenu::GetOpenMenu());
	TestFalse(TEXT("The menu no longer watches presses"), FAcUiContextMenuTestAccess::IsWatchingPresses(*Window.Menu));
	TestTrue(TEXT("Inventory's own open state is preserved"), Window.Inventory->IsInventoryOpen());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
