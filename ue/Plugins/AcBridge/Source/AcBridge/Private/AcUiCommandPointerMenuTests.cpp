#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcInventoryItemWidget.h"
#include "AcInventoryWidget.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiItemSlot.h"

#include "Dom/JsonObject.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"
#include "AcInventoryTestAccess.h"

// ADR 0046 P3-20d: ac_ui's reach into kit menus. A right click may press an item slot (its right press opens
// its window's kit menu, never focused, nothing captured), and while a kit menu is open the one press it
// does not refuse (menu_open) is on one of its own entries. As in AcUiCommandPointerTests.cpp, the panels
// sit on a test-owned game viewport overlay painted in an offscreen window whose hit test routes the events.

namespace AcUiPointerMenuTests
{
	/** An offscreen window over Content, painted with its own hit grid, that routes a test's events. */
	struct FTestWindow
	{
		TSharedRef<SVirtualWindow> Window;
		TSharedRef<FHittestGrid> Grid = MakeShared<FHittestGrid>();
		FIntPoint Size;

		FTestWindow(const TSharedRef<SWidget>& Content, const FIntPoint& InSize)
			: Window(SNew(SVirtualWindow).Size(FVector2D(InSize)))
			, Size(InSize)
		{
			Window->SetContent(Content);
		}

		void Paint() const
		{
			FWidgetRenderer* Renderer = new FWidgetRenderer(true);
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(FVector2D(Size), TF_Bilinear, true);
			Renderer->DrawWindow(Target, *Grid, Window, 1.0f, FVector2D(Size), 0.0f);
			FlushRenderingCommands();
			BeginCleanup(Renderer);
		}

		FWidgetPath PathAt(const FVector2D& Point) const
		{
			return FWidgetPath(Grid->GetBubblePath(Point, 0.0f, false));
		}

		AcUiPointer::FLocatePath Locate() const
		{
			return [this](const FVector2D& Point) { return PathAt(Point); };
		}
	};

	/** The refusal the console line gets (the overlay has no game viewport, so a plan that passes stops at no_game_viewport). */
	FString Refusal(UWorld& World, const TCHAR* Line)
	{
		TArray<FString> Tokens;
		FString(Line).ParseIntoArrayWS(Tokens);
		FJsonObject Params;
		AcUiCommand::FUiActionResult Result;
		FString Error;
		FString Reason;
		if (AcUiCommand::ParseConsoleArgs(Tokens, Params) && AcUiCommand::Execute(World, Params, Result, Error) &&
			Result.Json.IsValid())
		{
			Result.Json->TryGetStringField(TEXT("reason"), Reason);
		}
		return Reason;
	}

	constexpr int64 KitIid = 0x80000031;
}

// ADR 0046 P3: Chat's tabs are the kit strip's, so ac_ui clicks one as a player does, through the window
// manager's presented Chat window: a left click on ChatTabs/Tab1 lands (captured, released, hovered) and
// selects the Combat tab (before the strip, the old tear-off gesture took the press and the click reported
// not_delivered); a right click on ChatTabs/Tab0 opens that tab's menu, taking nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerChatTabsTest,
	"Mattekar.UI.Pointer.ChatTabClickAndMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerChatTabsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiPointerMenuTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcChatDomain* Domain = NewObject<UAcChatDomain>();
	Domain->BindForTesting(Viewport.World, WindowManager);
	Domain->EnsureWindowsForTesting();
	UAcChatWidget* Chat = Domain->GetPrimaryWindow();
	if (!TestNotNull(TEXT("the Chat window is presented"), Chat))
	{
		return false;
	}
	UAcUiContextMenu* Menu = Cast<UAcUiContextMenu>(Chat->WidgetTree->FindWidget(TEXT("ChatTabMenu")));
	ON_SCOPE_EXIT
	{
		UAcUiContextMenu::CloseOpenMenu();
		Domain->OnBridgeLost();
	};
	const FTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	UWorld& World = *Viewport.World;
	TestEqual(TEXT("a click on a Chat tab plans"), Refusal(World, TEXT("click Chat ChatTabs/Tab1")),
		FString(TEXT("no_game_viewport")));

	AcUiPointer::FRequest Click;
	Click.WidgetName = TEXT("ChatTabs/Tab1");
	AcUiPointer::FPlan ClickPlan;
	if (!TestNull(TEXT("the click plan"), AcUiPointer::PlanRequest(*Chat, Click, ClickPlan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Clicked = AcUiPointer::Inject(ClickPlan, Window.PathAt(ClickPlan.Points[0]), Window.Locate());
	TestTrue(TEXT("the tab took the press and the release where it was pressed (delivered)"),
		Clicked.bCapturedAfterPress && Clicked.bReleaseHandled && Clicked.bCaptorReleased && Clicked.bHoveredAtRelease);
	TestEqual(TEXT("and the Combat tab is on view"), Domain->GetSelectedTabId(), FString(AcChatTabs::CombatTabId));

	Window.Paint();
	TestEqual(TEXT("a right click on a Chat tab plans"), Refusal(World, TEXT("click Chat ChatTabs/Tab0 button=right")),
		FString(TEXT("no_game_viewport")));
	AcUiPointer::FRequest Right;
	Right.WidgetName = TEXT("ChatTabs/Tab0");
	Right.Button = AcUiPointer::EButton::Right;
	AcUiPointer::FPlan RightPlan;
	if (!TestNull(TEXT("the right click plan"), AcUiPointer::PlanRequest(*Chat, Right, RightPlan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Opened = AcUiPointer::Inject(RightPlan, Window.PathAt(RightPlan.Points[0]), Window.Locate());
	TestTrue(TEXT("the tab took the right press"), Opened.bRouted && Opened.bPressHandled && Opened.bMenuOpened);
	TestTrue(TEXT("its menu is open"), Menu != nullptr && Menu->IsOpen() && Menu->GetItemCount() > 0);
	TestTrue(TEXT("nothing holds the mouse"), Opened.bCaptorReleased && !FSlateApplication::Get().HasAnyMouseCaptor());
	TestEqual(TEXT("and the right press selected nothing"), Domain->GetSelectedTabId(), FString(AcChatTabs::CombatTabId));
	return true;
}

// A right click on an item slot plans (a kit control's right press) and opens the Inventory's item menu for
// that item, at the slot: the delivery reports the menu opened, nothing took the mouse, and the keyboard
// stayed where it was.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerRightClickItemSlotTest,
	"Mattekar.UI.Pointer.RightClickItemSlotOpensMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerRightClickItemSlotTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiPointerMenuTests;
	using namespace AcInventoryWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FSinkWindow Inventory;
	if (!Inventory.Open(*this))
	{
		return false;
	}
	Publish(Inventory.Model(), {MakeItem(KitIid, TEXT("Healing Kit"), PlayerIid, 0)});
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Inventory.Inventory);
	ON_SCOPE_EXIT { Menu->Close(); };
	const FTestWindow Window(Inventory.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	UAcInventoryItemWidget* Slot = Inventory.Slot(KitIid);
	if (!TestNotNull(TEXT("the kit's slot"), Slot))
	{
		return false;
	}
	UWorld& World = *Inventory.Viewport.World;
	TestEqual(TEXT("a right click on an item slot plans"), Refusal(World,
		*FString::Printf(TEXT("click Inventory %s/Slot button=right"), *Slot->GetName())), FString(TEXT("no_game_viewport")));
	AcUiPointer::FRequest Request;
	Request.WidgetName = Slot->GetName() + TEXT("/Slot");
	Request.Button = AcUiPointer::EButton::Right;
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the plan"), AcUiPointer::PlanRequest(*Inventory.Inventory, Request, Plan)))
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const uint32 User = Slate.GetUserIndexForKeyboard();
	const TSharedPtr<SWidget> FocusBefore = Slate.GetUserFocusedWidget(User);
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the slot took the right press"), Delivery.bRouted && Delivery.bPressHandled);
	TestTrue(TEXT("the delivery reports a menu opened"), Delivery.bMenuOpened);
	TestTrue(TEXT("the item's menu is open"), Menu->IsOpen());
	TestEqual(TEXT("for the item, now selected"), Inventory.Inventory->GetSelectedItemIid(), KitIid);
	TestTrue(TEXT("nothing holds the mouse"), Delivery.bCaptorReleased && !Slate.HasAnyMouseCaptor());
	TestTrue(TEXT("and the keyboard stayed where it was"), Slate.GetUserFocusedWidget(User) == FocusBefore);
	return true;
}

// With a kit menu open, a press elsewhere is refused (menu_open), and one on the menu's own entries plans;
// its delivery chooses the entry, which closes the menu.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerClickInsideMenuTest,
	"Mattekar.UI.Pointer.ClickInsideTopmostMenu",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerClickInsideMenuTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiPointerMenuTests;
	using namespace AcInventoryWidgetTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	FSinkWindow Inventory;
	if (!Inventory.Open(*this))
	{
		return false;
	}
	Publish(Inventory.Model(), {MakeItem(KitIid, TEXT("Healing Kit"), PlayerIid, 0)});
	UAcUiContextMenu* Menu = FAcInventoryWidgetTestAccess::ItemMenu(*Inventory.Inventory);
	ON_SCOPE_EXIT { Menu->Close(); };
	Inventory.Inventory->OpenItemMenu(KitIid, FVector2D(300.0, 300.0));
	const FTestWindow Window(Inventory.Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	UWorld& World = *Inventory.Viewport.World;
	TestEqual(TEXT("a press elsewhere is refused while the menu is open"),
		Refusal(World, TEXT("click Inventory InventorySettings")), FString(TEXT("menu_open")));
	const FString Inspect = FString::Printf(TEXT("InventoryItemMenu/Item%d"), Menu->GetItemCount() - 1);
	TestEqual(TEXT("a press on one of its entries plans"),
		Refusal(World, *FString::Printf(TEXT("click Inventory %s"), *Inspect)), FString(TEXT("no_game_viewport")));
	AcUiPointer::FRequest Request;
	Request.WidgetName = Inspect;
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the entry's plan"), AcUiPointer::PlanRequest(*Inventory.Inventory, Request, Plan)))
	{
		return false;
	}
	TestTrue(TEXT("it is inside the open menu"), Plan.bInsideTopmostMenu);
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the entry took the click"), Delivery.bCapturedAfterPress && Delivery.bReleaseHandled);
	TestFalse(TEXT("choosing it closed the menu"), Menu->IsOpen());
	Menu->Close();
	TestEqual(TEXT("a closed menu's entry is not shown"), Refusal(World, *FString::Printf(TEXT("click Inventory %s"), *Inspect)),
		FString(TEXT("widget_not_visible")));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
