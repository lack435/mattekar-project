// The ac_ui pointer tests for tooling and layout: tooling never records the player's layout, a title
// drag triggers on the title, scroll-into-view, and a program's cursor move not counting as input.
#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AcUiCommandPointerTestHelpers.h"
#include "AcCharacterSheet.h"
#include "AcCharacterSheetTestAccess.h"
#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"
#include "AcUiPointerTestWindow.h"
#include "AcHudPanel.h"
#include "AcMagicWidget.h"
#include "AcJumpBar.h"
#include "AcUiTooltipPreview.h"
#include "AcUiWindowManager.h"
#include "AcChat.h"
#include "AcChatDomain.h"
#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Layout/WidgetPath.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SVirtualWindow.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

namespace
{
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::UiPointerTestCentre;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::ReadUiPointerTestField;
	using AcUiPointerTests::FUiPointerTestLayoutLock;
	using AcUiPointerTests::ReadUiPointerTestPair;
	using AcUiPointerTests::UiPointerConsoleTokens;
}

// Tooling never writes the player's layout profile: a title drag and a grip resize sent by the op
// move and size the windows for this session, but record nothing and queue no write. A Chat tab's
// tear-off, the gesture tooling runs, records neither its detached flag nor, a tick later, the
// detached window's drop point, and a tab tooling adds is not recorded either. The player's own
// commits still record.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerToolingLayoutTest,
	"Mattekar.UI.Pointer.ToolingNeverWritesTheLayoutProfile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerToolingLayoutTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	// The windows' own layout is unlocked for the test; the sheet resizes by its frame's grip.
	FUiPointerTestLayoutLock Unlocked(1);
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("ToolingLayout"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	FAcLayoutProfileStore& Profiles = WindowManager->GetLayoutProfiles();
	Profiles.SetRoot(Root);
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000dd");
	Scope.bWritable = true;
	WindowManager->ActivateLayoutProfile(Scope, 0x50000003u);
	ON_SCOPE_EXIT { Profiles.Deactivate(); };
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
	UAcChatDomain* ChatDomain = NewObject<UAcChatDomain>();
	ChatDomain->BindForTesting(Viewport.World, WindowManager);
	ChatDomain->EnsureWindowsForTesting();
	UAcChatWidget* Chat = ChatDomain->GetPrimaryWindow();
	if (!TestTrue(TEXT("the profile is writable and the windows are created"),
		Profiles.IsWritable() && Magic && Sheet && Chat))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Sheet->RemoveFromParent();
		ChatDomain->OnBridgeLost();
	};
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	WindowManager->Present(Sheet);
	Sheet->SetCharacterSheetOpen(true);
	// The windows take their default placements (the cascade keeps Magic's title bar clear).
	for (UAcHudPanel* Panel : {static_cast<UAcHudPanel*>(Magic), static_cast<UAcHudPanel*>(Sheet)})
	{
		Panel->NativeTick(FGeometry::MakeRoot(FVector2D(1920.0, 1080.0), FSlateLayoutTransform()), 0.0f);
	}
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	const auto ExpectNothingRecorded = [this, &Profiles, &Root](const TCHAR* Id, const TCHAR* When)
	{
		TestNull(FString::Printf(TEXT("%s: nothing is recorded for %s"), When, Id), Profiles.Find(Id));
		TestFalse(FString::Printf(TEXT("%s: no write is queued"), When), Profiles.HasPendingWrite());
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *Root, TEXT("*"), true, false);
		TestEqual(FString::Printf(TEXT("%s: no profile file is written"), When), Files.Num(), 0);
	};

	// A title drag through the op's injection path.
	AcUiPointer::FRequest Move;
	Move.bDrag = true;
	Move.DeltaUnits = FVector2D(-200.0, 40.0);
	AcUiPointer::FPlan MovePlan;
	if (!TestNull(TEXT("Magic's title drag plans"), AcUiPointer::PlanRequest(*Magic, Move, MovePlan)))
	{
		return false;
	}
	const FAcHudPanelLayoutFacts BeforeMove = Magic->MeasureLayoutFacts();
	const AcUiPointer::FDelivery Moved = AcUiPointer::Inject(MovePlan, Window.PathAt(MovePlan.Points[0]), Window.Locate());
	TestTrue(TEXT("the title bar took the press and let go"), Moved.bCapturedAfterPress && Moved.bReleaseHandled &&
		Moved.bCaptorReleased);
	const FAcHudPanelLayoutFacts AfterMove = Magic->MeasureLayoutFacts();
	TestTrue(TEXT("the window moved for this session"), AfterMove.bHasSavedAnchor &&
		!(BeforeMove.bHasSavedAnchor && AfterMove.SavedAnchor.Equals(BeforeMove.SavedAnchor, 0.001)));
	ExpectNothingRecorded(TEXT("Magic"), TEXT("a tooling title drag"));

	// A grip resize through the same path.
	AcUiPointer::FRequest Resize;
	Resize.bDrag = true;
	Resize.Handle = AcUiPointer::EHandle::Grip;
	Resize.DeltaUnits = FVector2D(-120.0, -40.0);
	AcUiPointer::FPlan ResizePlan;
	if (!TestNull(TEXT("the sheet's grip plans"), AcUiPointer::PlanRequest(*Sheet, Resize, ResizePlan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Resized =
		AcUiPointer::Inject(ResizePlan, Window.PathAt(ResizePlan.Points[0]), Window.Locate());
	FVector2D Size = FVector2D::ZeroVector;
	TestTrue(TEXT("the grip took the press and let go"), Resized.bCapturedAfterPress && Resized.bReleaseHandled &&
		Resized.bCaptorReleased);
	TestTrue(FString::Printf(TEXT("the window was sized for this session (%s, from %s)"), *Size.ToString(),
		*ResizePlan.StartSize.ToString()), Sheet->GetResizableSize(Size) && !Size.Equals(ResizePlan.StartSize, 0.5));
	ExpectNothingRecorded(TEXT("CharacterSheet"), TEXT("a tooling resize"));

	// A Chat tab's tear-off: the domain records the detached flag through the window manager inside
	// the op, and the detached window records its drop point on its first tick, after it.
	const FVector2D Drop = FVector2D(Chat->GetCachedGeometry().GetAbsolutePosition()) + FVector2D(300.0, -200.0);
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		ChatDomain->DetachTab(AcChatTabs::CombatTabId, &Drop);
	}
	UAcChatWidget* Combat = ChatDomain->FindTabWindow(AcChatTabs::CombatTabId);
	if (!TestNotNull(TEXT("the tear-off opens the tab's window"), Combat))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	Combat->NativeTick(Combat->GetCachedGeometry(), 0.0f);
	TestTrue(TEXT("the detached window is placed at its drop point"), Combat->MeasureLayoutFacts().bHasSavedAnchor);
	TestFalse(TEXT("a tooling tear-off is not recorded"), WindowManager->IsPanelDetached(TEXT("Chat.Combat")));
	ExpectNothingRecorded(TEXT("Chat.Combat"), TEXT("a tooling tear-off"));
	// A tab tooling adds lasts the session only.
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		TestFalse(TEXT("tooling adds a tab"), ChatDomain->AddTab().IsEmpty());
	}
	TArray<FAcLayoutChatTab> RecordedTabs;
	TestFalse(TEXT("which is not recorded"), WindowManager->GetChatTabs(RecordedTabs));
	ExpectNothingRecorded(TEXT("Chat"), TEXT("a tooling tab add"));
	// P3-27c: the op's tab drag, dropped on the strip, reorders for the session only; dropped off it,
	// the window that followed the drag is the tab's one window, recorded nowhere.
	const FString AddedTab = ChatDomain->GetAttachedTabIds().Last();
	Window.Paint();
	Window.Paint();
	const UAcUiTabStrip* ChatStrip = Cast<UAcUiTabStrip>(Chat->WidgetTree->FindWidget(TEXT("ChatTabs")));
	if (TestTrue(TEXT("the added tab is on the strip"), ChatStrip != nullptr && ChatStrip->GetTabCount() == 2))
	{
		const FGeometry& FirstGeometry = ChatStrip->GetTabButton(0)->GetCachedGeometry();
		const FVector2D Target(FirstGeometry.LocalToAbsolute(FirstGeometry.GetLocalSize() * FVector2D(0.1, 0.5)));
		AcUiPointer::FRequest Reorder;
		Reorder.bDrag = true;
		Reorder.Handle = AcUiPointer::EHandle::Widget;
		Reorder.WidgetName = TEXT("ChatTabs/Tab1");
		Reorder.DeltaUnits = Target - UiPointerTestCentre(*ChatStrip->GetTabButton(1)->GetCachedWidget());
		AcUiPointer::FPlan ReorderPlan;
		if (TestNull(TEXT("a tooling reorder plans"), AcUiPointer::PlanRequest(*Chat, Reorder, ReorderPlan)))
		{
			AcUiPointer::Inject(ReorderPlan, Window.PathAt(ReorderPlan.Points[0]), Window.Locate());
			TestEqual(TEXT("the tooling drag reorders"), ChatDomain->GetAttachedTabIds()[0], AddedTab);
			TestFalse(TEXT("for the session only"), WindowManager->GetChatTabs(RecordedTabs));
			ExpectNothingRecorded(TEXT("Chat"), TEXT("a tooling reorder"));
		}
		Window.Paint();
		Window.Paint();
		// The strip's second tab (its first moves Chat): Main, after the reorder.
		AcUiPointer::FRequest TearOff = Reorder;
		TearOff.WidgetName = TEXT("ChatTabs/Tab1");
		TearOff.DeltaUnits = FVector2D(200.0, -300.0);
		AcUiPointer::FPlan TearOffPlan;
		const FString TornTab = AcChatTabs::MainTabId;
		UAcChatWidget* TornWindow = nullptr;
		if (TestNull(TEXT("a tooling tear-off plans"), AcUiPointer::PlanRequest(*Chat, TearOff, TearOffPlan)))
		{
			AcUiPointer::Inject(TearOffPlan, Window.PathAt(TearOffPlan.Points[0]), Window.Locate());
			TornWindow = ChatDomain->FindTabWindow(TornTab);
			TestTrue(TEXT("the tab is its own window, the one that followed the drag"), TornWindow != nullptr &&
				ChatDomain->GetTabDragPreview() == nullptr && !TornWindow->IsDragPreview());
			Window.Paint();
			Window.Paint();
			if (TornWindow != nullptr)
			{
				TornWindow->NativeTick(TornWindow->GetCachedGeometry(), 0.0f);
			}
			TestFalse(TEXT("a tooling tear-off is not recorded"), WindowManager->IsPanelDetached(UAcChatDomain::TabPanelId(TornTab)));
			ExpectNothingRecorded(*UAcChatDomain::TabPanelId(TornTab).ToString(), TEXT("a tooling drag's tear-off"));
		}
		// P3-27c: that window's tab (its main tab) dragged onto Combat's window's strip docks the whole window
		// there, for the session only.
		Window.Paint();
		Window.Paint();
		const UAcUiTabStrip* CombatStrip = Cast<UAcUiTabStrip>(Combat->WidgetTree->FindWidget(TEXT("ChatTabs")));
		const UAcUiTabStrip* TornStrip = TornWindow != nullptr ? Cast<UAcUiTabStrip>(TornWindow->WidgetTree->FindWidget(TEXT("ChatTabs"))) : nullptr;
		if (TestTrue(TEXT("both windows have their strips"), CombatStrip != nullptr && TornStrip != nullptr &&
			CombatStrip->GetTabButton(0) != nullptr && TornStrip->GetTabButton(0) != nullptr))
		{
			const FGeometry& CombatGeometry = CombatStrip->GetTabButton(0)->GetCachedGeometry();
			const FVector2D AfterCombat(CombatGeometry.LocalToAbsolute(CombatGeometry.GetLocalSize() * FVector2D(0.9, 0.5)));
			AcUiPointer::FRequest Dock = Reorder;
			Dock.WidgetName = TEXT("ChatTabs/Tab0");
			Dock.DeltaUnits = AfterCombat - UiPointerTestCentre(*TornStrip->GetTabButton(0)->GetCachedWidget());
			AcUiPointer::FPlan DockPlan;
			if (TestNull(TEXT("a tooling dock plans"), AcUiPointer::PlanRequest(*TornWindow, Dock, DockPlan)))
			{
				AcUiPointer::Inject(DockPlan, Window.PathAt(DockPlan.Points[0]), Window.Locate());
				TestEqual(TEXT("the tooling drag docks it after Combat"), ChatDomain->GetWindowTabIds(AcChatTabs::CombatTabId),
					TArray<FString>({AcChatTabs::CombatTabId, TornTab}));
				TestFalse(TEXT("for the session only"), WindowManager->GetChatTabs(RecordedTabs));
				ExpectNothingRecorded(TEXT("Chat"), TEXT("a tooling dock"));
				ExpectNothingRecorded(*UAcChatDomain::TabPanelId(TornTab).ToString(), TEXT("a tooling dock"));
			}
		}
	}

	// The player's own tear-off records both, and the player's own move records its place.
	{
		const FAcUiToolingLayoutScope ToolingLayout;
		ChatDomain->ReattachTab(AcChatTabs::CombatTabId);
	}
	const FVector2D PlayerDrop = Drop + FVector2D(40.0, 0.0);
	ChatDomain->DetachTab(AcChatTabs::CombatTabId, &PlayerDrop);
	Combat = ChatDomain->FindTabWindow(AcChatTabs::CombatTabId);
	if (!TestNotNull(TEXT("the player's tear-off opens the tab's window"), Combat))
	{
		return false;
	}
	Window.Paint();
	Window.Paint();
	Combat->NativeTick(Combat->GetCachedGeometry(), 0.0f);
	const FAcLayoutEntry* CombatEntry = Profiles.Find(TEXT("Chat.Combat"));
	TestTrue(TEXT("a player's tear-off records the detached window and its place"),
		WindowManager->IsPanelDetached(TEXT("Chat.Combat")) && CombatEntry != nullptr && CombatEntry->bHasAnchor);
	WindowManager->RecordPanelPlacement(TEXT("Magic"), FVector2D(0.3, 0.4), nullptr);
	TestNotNull(TEXT("a player's move records"), Profiles.Find(TEXT("Magic")));
	TestTrue(TEXT("and queues a write"), Profiles.HasPendingWrite());
	return true;
}

// A title drag moves the window only once the pointer travels the drag distance, and the plan's
// expected_units says so: a nudge short of it plans no move, and the window does not move.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerTitleDragTriggerTest,
	"Mattekar.UI.Pointer.TitleDragShortOfTheDragDistancePlansNoMove",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerTitleDragTriggerTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	const float Trigger = FSlateApplication::Get().GetDragTriggerDistance();
	const FVector2D From(400.0, 300.0);
	TestFalse(TEXT("short of the drag distance is not a move"),
		UAcHudPanel::HasTravelledLayoutDragDistance(From, From + FVector2D(Trigger - 0.1, 0.0)));
	TestTrue(TEXT("the drag distance is"), UAcHudPanel::HasTravelledLayoutDragDistance(From, From + FVector2D(0.0, Trigger)));

	FHudLayoutTestViewport Viewport;
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the magic window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	NewObject<UAcUiWindowManager>()->Present(Magic);
	Magic->SetMagicOpen(true);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	// Twice, so the frame has settled where the second paint puts it.
	Window.Paint();
	Window.Paint();
	UWorld& World = *Viewport.World;
	FString Error;
	const FAcHudPanelLayoutFacts Before = Magic->MeasureLayoutFacts();
	if (!TestTrue(TEXT("the frame is laid out"), Before.bHasLiveRect))
	{
		return false;
	}
	const FVector2D TopLeft = Before.LiveRectLocal.Min;
	const FVector2D Nudged = ReadUiPointerTestPair(ExecuteUiPointerTestLine(World, TEXT("drag Magic title 2 1"), Error),
		TEXT("expected_units"));
	TestTrue(FString::Printf(TEXT("a nudge short of the drag distance plans no move (%s, at %s)"), *Nudged.ToString(),
		*TopLeft.ToString()), Nudged.Equals(TopLeft, 0.1));
	const FVector2D Dragged = ReadUiPointerTestPair(ExecuteUiPointerTestLine(World, TEXT("drag Magic title -60 40"), Error),
		TEXT("expected_units"));
	TestTrue(FString::Printf(TEXT("a drag past it plans the move (%s)"), *Dragged.ToString()),
		Dragged.Equals(TopLeft + FVector2D(-60.0, 40.0), 0.1));

	// The panel does what the plan says: the nudge sent through the injection path moves nothing.
	AcUiPointer::FRequest Request;
	Request.bDrag = true;
	Request.DeltaUnits = FVector2D(2.0, 1.0);
	AcUiPointer::FPlan Plan;
	if (!TestNull(TEXT("the nudge plans"), AcUiPointer::PlanRequest(*Magic, Request, Plan)))
	{
		return false;
	}
	const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Window.PathAt(Plan.Points[0]), Window.Locate());
	TestTrue(TEXT("the title bar took the press and let go"), Delivery.bCapturedAfterPress && Delivery.bReleaseHandled &&
		Delivery.bCaptorReleased);
	Window.Paint();
	const FVector2D After = Magic->MeasureLayoutFacts().LiveRectLocal.Min;
	TestTrue(FString::Printf(TEXT("and the window stays where the plan said (%s)"), *After.ToString()),
		After.Equals(Plan.Expected, 0.5));
	return true;
}

// #2201: a control below a scroll box's fold (the Property tab's Abandon) is out of a click's reach until
// ac_ui scroll brings it into view, with no pointer event; to=start puts the box back at its top. A widget
// outside any scroll box, or one that does not exist, is refused with nothing changed.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerScrollIntoViewTest,
	"Mattekar.UI.Pointer.ScrollBringsAControlBelowTheFoldIntoView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerScrollIntoViewTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcCharacterSheetTestData;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	const FScopedTestPreferences Preferences;
	UAcCharacterDomain* Domain = FAcUiModelTestAccess::MakeCharacterDomain();
	UAcTitleModel* Titles = NewObject<UAcTitleModel>(GetTransientPackage());
	UAcHousingModel* Housing = NewObject<UAcHousingModel>(GetTransientPackage());
	UAcCharacterSheetWidget* Sheet = MakeSheet(*this, Viewport, *NewObject<UAcUiWindowManager>(), Domain, Preferences);
	if (Sheet == nullptr)
	{
		return false;
	}
	ON_SCOPE_EXIT { Sheet->RemoveFromParent(); };
	Sheet->SetCharacterSheetOpen(true);
	FillCharacter(*Domain->GetModel());
	FAcCharacterSheetWidgetTestAccess::SetTitleAndHousingModels(*Sheet, Titles, Housing);
	FillHouse(*Housing);
	// Enough guests that the Danger zone is well below the fold of the sheet's default size.
	TArray<FAcHousingGuestValue> Guests;
	for (int32 Index = 0; Index < 12; ++Index)
	{
		Guests.Add(Guest(0x50000100 + Index, *FString::Printf(TEXT("Guest %d"), Index), false));
	}
	FAcUiModelTestAccess::SetHousingAccess(*Housing, false, true, false, Guests);
	Sheet->SelectTab(EAcCharacterSheetTab::Property);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	Window.Paint();
	Window.Paint();
	UWorld& World = *Viewport.World;

	const auto RunScroll = [this, &World, &Window](const TCHAR* Line) -> TSharedPtr<FJsonObject>
	{
		FJsonObject Params;
		AcUiCommand::FUiActionResult Result;
		FString Error;
		if (!AcUiCommand::ParseConsoleArgs(UiPointerConsoleTokens(Line), Params) ||
			!AcUiCommand::Execute(World, Params, Result, Error))
		{
			AddError(FString::Printf(TEXT("%s: %s"), Line, *Error));
			return nullptr;
		}
		// The settle frames: the box applies the offset on its next tick (in a paint here), and the
		// paint after places the widget, whose text above it may settle its height only once shown.
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Paint();
		}
		if (Result.OnSettled)
		{
			Result.OnSettled(*Result.Json);
		}
		return Result.Json;
	};
	const auto ReadNumber = [](const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		double Value = -1.0;
		return Json.IsValid() && Json->TryGetNumberField(Field, Value) ? Value : -1.0;
	};
	const auto ReadBool = [](const TSharedPtr<FJsonObject>& Json, const TCHAR* Field)
	{
		bool bValue = false;
		return Json.IsValid() && Json->TryGetBoolField(Field, bValue) && bValue;
	};

	// Whether Abandon lies wholly inside the sheet's scroll box, as painted (its buttons are off here,
	// with no bridge, so no press is planned: the geometry is the check).
	const UWidget* Abandon = Sheet->WidgetTree->FindWidget(TEXT("CharacterAbandon"));
	const UWidget* ScrollBox = Sheet->WidgetTree->FindWidget(TEXT("CharacterSheetScroll"));
	if (!TestTrue(TEXT("the sheet has Abandon and its scroll box"), Abandon != nullptr && ScrollBox != nullptr))
	{
		return false;
	}
	const auto IsAbandonInView = [Abandon, ScrollBox]()
	{
		const FSlateRect Box = ScrollBox->GetCachedGeometry().GetLayoutBoundingRect().ExtendBy(FMargin(0.5f));
		return FSlateRect::IsRectangleContained(Box, Abandon->GetCachedGeometry().GetLayoutBoundingRect());
	};
	FString Error;
	TestFalse(TEXT("Abandon starts below the fold"), IsAbandonInView());

	const TSharedPtr<FJsonObject> Scrolled = RunScroll(TEXT("scroll CharacterSheet CharacterAbandon"));
	TestEqual(TEXT("scroll reports its op"), ReadUiPointerTestField(Scrolled, TEXT("result")), FString(TEXT("scrolled")));
	TestEqual(TEXT("from the top"), ReadNumber(Scrolled, TEXT("offset_before")), 0.0);
	TestTrue(TEXT("the box scrolled down"), ReadNumber(Scrolled, TEXT("offset_after")) > 0.0);
	TestTrue(TEXT("and says Abandon is in view"), ReadBool(Scrolled, TEXT("in_view")));
	TestTrue(FString::Printf(TEXT("as painted (Abandon %s, box %s, offset %.1f of %.1f)"),
		*Abandon->GetCachedGeometry().GetLayoutBoundingRect().ToString(),
		*ScrollBox->GetCachedGeometry().GetLayoutBoundingRect().ToString(),
		ReadNumber(Scrolled, TEXT("offset_after")), ReadNumber(Scrolled, TEXT("offset_end"))), IsAbandonInView());
	TestTrue(TEXT("within the box's end"),
		ReadNumber(Scrolled, TEXT("offset_after")) <= ReadNumber(Scrolled, TEXT("offset_end")));

	const TSharedPtr<FJsonObject> Start = RunScroll(TEXT("scroll CharacterSheet CharacterAbandon to=start"));
	TestTrue(TEXT("to=start begins from the scrolled box"), ReadNumber(Start, TEXT("offset_before")) > 0.0);
	TestEqual(TEXT("and puts it at its top"), ReadNumber(Start, TEXT("offset_after")), 0.0);
	TestFalse(TEXT("to=start does not report in_view"), Start.IsValid() && Start->HasField(TEXT("in_view")));

	TestEqual(TEXT("a widget outside any scroll box is refused"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll CharacterSheet WindowClose"), Error), TEXT("reason")),
		FString(TEXT("not_in_scroll_box")));
	TestEqual(TEXT("a widget the panel does not have is refused"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll CharacterSheet NoSuchWidget"), Error), TEXT("reason")),
		FString(TEXT("widget_missing")));
	TestNull(TEXT("to takes view or start only"),
		ExecuteUiPointerTestLine(World, TEXT("scroll CharacterSheet CharacterAbandon to=end"), Error).Get());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerCursorMoveCountsTest,
	"Mattekar.UI.Pointer.CursorMoveCounts",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// #3489: the user-input excuse rests on a program's cursor move not counting as input. If it ever
// did, the guard would go blind to the engine moving the cursor (FSceneViewport::OnMouseMove takes
// this same platform-cursor path). Moves the real cursor one pixel and back, unless the user has
// moved it since. Each move's window is microseconds wide, so the user's input lands in one only by
// chance; an input tick on every attempt means the move itself counts, which fails.
bool FAcUiPointerCursorMoveCountsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const TSharedPtr<ICursor> Cursor = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetPlatformCursor() : nullptr;
	if (!Cursor.IsValid())
	{
		AddWarning(TEXT("No platform cursor: skipped"));
		return true;
	}
	constexpr int32 Attempts = 5;
	for (int32 Attempt = 0; Attempt < Attempts; ++Attempt)
	{
		const AcUiPointer::FOsPointerState Before = AcUiPointer::ReadOsPointerState();
		if (!Before.bValid)
		{
			AddWarning(TEXT("OS pointer state unreadable (locked or secure desktop): skipped"));
			return true;
		}
		const FIntPoint Target(Before.Cursor.X + 1, Before.Cursor.Y);
		Cursor->SetPosition(Target.X, Target.Y);
		const AcUiPointer::FOsPointerState After = AcUiPointer::ReadOsPointerState();
		if (AcUiPointer::ReadOsPointerState().Cursor == Target)
		{
			Cursor->SetPosition(Before.Cursor.X, Before.Cursor.Y);
		}
		if (After.Cursor == Before.Cursor)
		{
			AddWarning(TEXT("The cursor did not move (clipped, or a remote session): skipped"));
			return true;
		}
		const AcUiPointer::FOsPointerDiff Diff = AcUiPointer::CompareOsPointerState(Before, After);
		if (!Diff.bUserInput)
		{
			TestTrue(TEXT("a program's cursor move is a cursor difference"), Diff.bCursor);
			return true;
		}
		FPlatformProcess::Sleep(0.01f);
	}
	AddError(TEXT("Every cursor move advanced the last-input tick: a program's move now counts as input"));
	return true;
}

#endif
