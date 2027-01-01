#include "AcSettingsWidget.h"
#include "AcTestScratch.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcInputActionCatalog.h"
#include "AcLocalSettingsScope.h"
#include "AcSettingsModel.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "AcSettingsBindingButton.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiTextField.h"
#include "MattekarSettingsSubsystem.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/ScrollBox.h"
#include "Components/Slider.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "Widgets/Text/STextBlock.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

// #2333 (review 24): Settings pages rebuilt while Slate shows them. A rebuild must leave one set of rows on screen,
// each layout row with its button, and the UI Scale readout must follow its slider during a drag. Painted in a
// 1920 x 1080 test window, with the first build before Slate exists and every later one while it shows. A choice
// row's value (a kit stepper's, #2397) shows once too.

namespace AcSettingsRowsRebuildTests
{
	using AcUiPointerTests::FUiPointerTestWindow;

	/** Child is Ancestor or lies under it in the painted Slate tree. */
	static bool IsUnder(const SWidget& Child, const SWidget& Ancestor)
	{
		for (const SWidget* Widget = &Child; Widget != nullptr; Widget = Widget->GetParentWidget().Get())
		{
			if (Widget == &Ancestor)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * Every visible text block's words under Widget in the Slate tree, as Slate shows them. Rows below the scroll
	 * box's fold are not arranged, so this reads the tree, not the geometry.
	 */
	static void CollectShownText(const TSharedRef<SWidget>& Widget, TArray<FString>& OutTexts)
	{
		if (Widget->GetType() == FName(TEXT("STextBlock")))
		{
			OutTexts.Add(StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString());
		}
		FChildren* Children = Widget->GetChildren();
		for (int32 Index = 0; Children != nullptr && Index < Children->Num(); ++Index)
		{
			const TSharedRef<SWidget> Child = Children->GetChildAt(Index);
			if (Child->GetVisibility().IsVisible())
			{
				CollectShownText(Child, OutTexts);
			}
		}
	}

	/** The Settings shell on its Interface page, built before Slate, then shown in a painted window. */
	struct FShell
	{
		FString Root = FPaths::Combine(AcTestScratch::Dir(), TEXT("SettingsRowsRebuild"),
			FGuid::NewGuid().ToString(EGuidFormats::Digits));
		UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
		FHudLayoutTestViewport Viewport;
		UAcSettingsWidget* Widget = nullptr;
		TUniquePtr<FUiPointerTestWindow> Window;

		FShell()
		{
			FAcLocalAccountScope Scope;
			Scope.Token = TEXT("v1-00000000000000c3");
			Scope.bWritable = true;
			WindowManager->GetLayoutProfiles().SetRoot(Root);
			WindowManager->ActivateLayoutProfile(Scope, 0x50000041u);
			Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
			if (Widget != nullptr)
			{
				FAcSettingsWidgetTestAccess::Initialize(*Widget);
				FAcSettingsWidgetTestAccess::SetLayoutWindowManager(*Widget, WindowManager);
			}
		}

		/** Show a page (the first build, before Slate), then add the shell to a window painted Frames times. */
		void Show(FName Category = TEXT("Interface"), int32 Frames = 3)
		{
			Widget->ShowSettings(false, Category);
			Widget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
			Widget->AddToViewport(AcUiZBands::SystemMenu);
			Window = MakeUnique<FUiPointerTestWindow>(Viewport.Layer, FIntPoint(1920, 1080));
			Paint(Frames);
		}

		/** #2425: the System Menu closed and opened again, as the settings subsystem keeps it, on its root. */
		void Reopen() const
		{
			Widget->RemoveFromParent();
			Widget->AddToViewport(AcUiZBands::SystemMenu);
			Widget->ShowSystemRoot();
			Paint();
		}

		void Paint(int32 Frames = 3) const
		{
			for (int32 Frame = 0; Frame < Frames && Window.IsValid(); ++Frame)
			{
				Window->Paint();
			}
		}

		~FShell()
		{
			if (Widget != nullptr)
			{
				Widget->RemoveFromParent();
			}
			WindowManager->OnBridgeLost();
			IFileManager::Get().DeleteDirectory(*Root, false, true);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowsReopenTest,
	"Mattekar.UI.Settings.Rows.ReopenKeepsOneSetOfRows",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsRowsReopenTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted row checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	// A settings subsystem of the test's own, so the choice rows show a value (#2397: a kit stepper's).
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed;
	Committed.WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	Shell.Show();
	struct FRow
	{
		const TCHAR* Button;
		const TCHAR* Label;
	};
	const FRow Rows[] = {
		{TEXT("EditHudRow"), TEXT("Edit HUD")},
		{TEXT("ResetHudLayout"), TEXT("Reset HUD Layout")},
		{TEXT("RevertLayout"), TEXT("Revert to Account Default")},
		{TEXT("SaveDefaultLayout"), TEXT("Save as Account Default")},
		{TEXT("CopyLayout"), TEXT("Copy Layout From")},
	};
	// The user's sequence: Interface, back to the menu, Interface again, then a category switch and back, then the
	// menu closed on Interface and opened again (#2425: the same menu, kept), and Interface once more.
	const TFunction<void()> Steps[] = {
		[]() {},
		[&Shell]() { Shell.Widget->ShowSystemRoot(); Shell.Paint(); Shell.Widget->ShowSettings(false, TEXT("Interface")); },
		[&Shell]() { Shell.Widget->ShowSystemRoot(); Shell.Paint(); Shell.Widget->ShowSettings(false, TEXT("Interface")); },
		[&Shell]() { FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Audio")); },
		[&Shell]() { FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Interface")); },
		[&Shell]() { Shell.Reopen(); Shell.Widget->ShowSettings(false, TEXT("Interface")); },
	};
	int32 StepIndex = 0;
	for (const TFunction<void()>& Step : Steps)
	{
		Step();
		Shell.Paint();
		UVerticalBox* SettingsRows = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
		const TSharedPtr<SWidget> RowsSlate = SettingsRows != nullptr ? SettingsRows->GetCachedWidget() : nullptr;
		if (!TestTrue(FString::Printf(TEXT("step %d: the rows are painted"), StepIndex), RowsSlate.IsValid()))
		{
			return false;
		}
		TestEqual(FString::Printf(TEXT("step %d: Slate shows exactly the rows' children"), StepIndex),
			RowsSlate->GetChildren()->Num(), SettingsRows->GetChildrenCount());
		const bool bInterface = Shell.Widget->GetActiveCategory() == FName(TEXT("Interface"));
		if (!bInterface)
		{
			++StepIndex;
			continue;
		}
		TArray<FString> Shown;
		CollectShownText(RowsSlate.ToSharedRef(), Shown);
		for (const FRow& Row : Rows)
		{
			const UAcUiButton* Button = Cast<UAcUiButton>(Shell.Widget->WidgetTree->FindWidget(Row.Button));
			const TSharedPtr<SWidget> ButtonSlate = Button != nullptr ? Button->GetCachedWidget() : nullptr;
			TestTrue(FString::Printf(TEXT("step %d: %s has an on-screen kit button"), StepIndex, Row.Button),
				ButtonSlate.IsValid() && IsUnder(*ButtonSlate, *RowsSlate));
			const UTextBlock* Label = Button != nullptr ? Button->GetLabelText() : nullptr;
			const TSharedPtr<SWidget> LabelSlate = Label != nullptr ? Label->GetCachedWidget() : nullptr;
			TestTrue(FString::Printf(TEXT("step %d: %s's label is shown in it"), StepIndex, Row.Button),
				LabelSlate.IsValid() && ButtonSlate.IsValid() && IsUnder(*LabelSlate, *ButtonSlate));
			// Its heading and its button's label, and nothing left over from an earlier build.
			const int32 Count = Shown.FilterByPredicate([&Row](const FString& Text) { return Text == Row.Label; }).Num();
			TestEqual(FString::Printf(TEXT("step %d: \"%s\" shows once as the heading, once on the button"),
				StepIndex, Row.Label), Count, 2);
		}
		// A choice row's value is its kit stepper's, painted once in its row: no stepper left over from an earlier
		// build still shows one (#2397).
		const UAcUiStepper* Choice = Cast<UAcUiStepper>(
			Shell.Widget->WidgetTree->FindWidget(TEXT("WorldTooltipAnchorChoice")));
		const TSharedPtr<SWidget> ChoiceSlate = Choice != nullptr ? Choice->GetCachedWidget() : nullptr;
		TestTrue(FString::Printf(TEXT("step %d: the World Tooltip row is an on-screen kit stepper"), StepIndex),
			ChoiceSlate.IsValid() && IsUnder(*ChoiceSlate, *RowsSlate));
		const int32 Values = Shown.FilterByPredicate(
			[](const FString& Text) { return Text == TEXT("Bottom Right"); }).Num();
		TestEqual(FString::Printf(TEXT("step %d: its value \"Bottom Right\" is painted once"), StepIndex), Values, 1);
		++StepIndex;
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowsPagesKeptTest,
	"Mattekar.UI.Settings.Rows.PagesKeptAcrossVisits",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2509: a page's rows are built the first time it shows and kept: shown again (a page switch, Settings entered
 * again from the menu, the menu closed and opened) it is the same widgets, painted, with the values the model holds
 * now. Only the shown page is visible, no widget is shared by two pages, and a rebuild (a text scale change) builds
 * the shown page afresh and drops the rest.
 */
bool FAcSettingsRowsPagesKeptTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted page checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed;
	Committed.WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	Shell.Show();
	UVerticalBox* Interface = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
	const UWidget* Choice = Shell.Widget->WidgetTree->FindWidget(TEXT("WorldTooltipAnchorChoice"));
	if (!TestTrue(TEXT("Interface is built"), Interface != nullptr && Choice != nullptr))
	{
		return false;
	}
	// Painted as it is shown again: the same rows, on screen, alone, showing Value once.
	const auto ExpectInterface = [this, &Shell, Interface, Choice](const TCHAR* Step, const TCHAR* Value)
	{
		Shell.Paint();
		TestTrue(FString::Printf(TEXT("%s: Interface's rows are the kept ones"), Step),
			FAcSettingsWidgetTestAccess::Rows(*Shell.Widget) == Interface &&
			Shell.Widget->WidgetTree->FindWidget(TEXT("WorldTooltipAnchorChoice")) == Choice);
		const TSharedPtr<SWidget> RowsSlate = Interface->GetCachedWidget();
		const TSharedPtr<SWidget> ChoiceSlate = Choice->GetCachedWidget();
		TestTrue(FString::Printf(TEXT("%s: they are painted"), Step), RowsSlate.IsValid() && ChoiceSlate.IsValid() &&
			IsUnder(*ChoiceSlate, *RowsSlate) && RowsSlate->GetVisibility().IsVisible());
		const UVerticalBox* Pages = FAcSettingsWidgetTestAccess::Pages(*Shell.Widget);
		int32 Visible = 0;
		for (int32 Index = 0; Pages != nullptr && Index < Pages->GetChildrenCount(); ++Index)
		{
			Visible += Pages->GetChildAt(Index)->IsVisible() ? 1 : 0;
		}
		TestEqual(FString::Printf(TEXT("%s: one page is visible"), Step), Visible, 1);
		if (RowsSlate.IsValid())
		{
			TArray<FString> Shown;
			CollectShownText(RowsSlate.ToSharedRef(), Shown);
			TestEqual(FString::Printf(TEXT("%s: the World Tooltip row shows \"%s\" once"), Step, Value),
				Shown.FilterByPredicate([Value](const FString& Text) { return Text == Value; }).Num(), 1);
		}
	};
	// Every other page once, then Interface again: nothing of Interface's is rebuilt.
	const TCHAR* Others[] = {TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"), TEXT("Accessibility"),
		TEXT("Audio"), TEXT("Gameplay")};
	TMap<FString, UVerticalBox*> Built;
	for (const TCHAR* Category : Others)
	{
		FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, Category);
		Shell.Paint(1);
		Built.Add(Category, FAcSettingsWidgetTestAccess::Rows(*Shell.Widget));
	}
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Interface"));
	ExpectInterface(TEXT("a page switch"), TEXT("Bottom Right"));
	// A value changed while another page shows is the value the kept page shows.
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Audio"));
	TestTrue(TEXT("Audio shows its kept rows"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget) == Built.FindRef(TEXT("Audio")));
	Committed.WorldTooltipAnchor = EAcWorldTooltipAnchor::AtCursor;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Interface"));
	ExpectInterface(TEXT("a value changed elsewhere"), TEXT("At Cursor"));
	// Back to the menu and Settings again, and the menu closed and opened again.
	Shell.Widget->ShowSystemRoot();
	Shell.Paint();
	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	ExpectInterface(TEXT("Settings entered again"), TEXT("At Cursor"));
	Shell.Reopen();
	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	ExpectInterface(TEXT("the menu opened again"), TEXT("At Cursor"));
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Controls"));
	Shell.Paint(1);
	TestTrue(TEXT("a page kept over a close shows its kept rows"),
		FAcSettingsWidgetTestAccess::Rows(*Shell.Widget) == Built.FindRef(TEXT("Controls")) &&
		Built.FindRef(TEXT("Controls"))->GetCachedWidget().IsValid());

	// No widget is under two pages (a name two pages share would rebuild the first page's widget in the second).
	TSet<const UWidget*> Seen;
	TArray<FString> Shared;
	const UVerticalBox* Pages = FAcSettingsWidgetTestAccess::Pages(*Shell.Widget);
	for (int32 Index = 0; Pages != nullptr && Index < Pages->GetChildrenCount(); ++Index)
	{
		TArray<UWidget*> Widgets;
		UWidgetTree::GetChildWidgets(Pages->GetChildAt(Index), Widgets);
		for (const UWidget* Widget : Widgets)
		{
			bool bAlreadySeen = false;
			Seen.Add(Widget, &bAlreadySeen);
			if (bAlreadySeen)
			{
				Shared.Add(Widget->GetName());
			}
		}
	}
	TestEqual(FString::Printf(TEXT("no widget is under two pages (%s)"), *FString::Join(Shared, TEXT(", "))), Shared.Num(), 0);

	// A rebuild (a text scale change) builds the shown page afresh and drops the rest (#2511: the pages the menu
	// builds ahead again meanwhile are new ones).
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Interface"));
	FAcSettingsWidgetTestAccess::RebuildRows(*Shell.Widget);
	Shell.Paint();
	TestTrue(TEXT("a rebuild builds Interface's rows afresh"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget) != Interface &&
		Shell.Widget->WidgetTree->FindWidget(TEXT("WorldTooltipAnchorChoice")) != Choice);
	int32 Earlier = 0;
	for (int32 Index = 0; Pages != nullptr && Index < Pages->GetChildrenCount(); ++Index)
	{
		const UWidget* Page = Pages->GetChildAt(Index);
		Earlier += Page == Interface ? 1 : 0;
		for (const TPair<FString, UVerticalBox*>& Kept : Built)
		{
			Earlier += Kept.Value == Page ? 1 : 0;
		}
	}
	TestEqual(TEXT("and keeps no earlier page"), Earlier, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowsPagesBuiltAheadTest,
	"Mattekar.UI.Settings.Rows.PagesBuiltAhead",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2511: while the System Menu shows, the pages not built yet are built ahead, at most one page's widgets a frame,
 * and put in the tree collapsed with their Slate built. Entering Settings and showing each page then shows the page
 * built ahead (no new rows box), painted and alone, and Controls' binding buttons already carry their labels.
 */
bool FAcSettingsRowsPagesBuiltAheadTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted page checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(FMattekarLocalSettingsValues());
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	// The menu opened on its root: no page is built yet.
	Shell.Widget->ShowSystemRoot();
	Shell.Widget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Shell.Widget->AddToViewport(AcUiZBands::SystemMenu);
	Shell.Window = MakeUnique<FUiPointerTestWindow>(Shell.Viewport.Layer, FIntPoint(1920, 1080));
	TestEqual(TEXT("no page is built before the menu paints"), FAcSettingsWidgetTestAccess::PagesBuilt(*Shell.Widget), 0);
	const TCHAR* Categories[] = {TEXT("Interface"), TEXT("Presentation"), TEXT("Graphics"), TEXT("Controls"),
		TEXT("Gamepad"), TEXT("Accessibility"), TEXT("Audio"), TEXT("Gameplay")};
	const UVerticalBox* Pages = FAcSettingsWidgetTestAccess::Pages(*Shell.Widget);
	int32 Built = FAcSettingsWidgetTestAccess::PagesBuilt(*Shell.Widget);
	int32 MostInAFrame = 0;
	for (int32 Frame = 0; Frame < 2000 && (Pages == nullptr || Pages->GetChildrenCount() < UE_ARRAY_COUNT(Categories));
		++Frame)
	{
		Shell.Paint(1);
		const int32 Now = FAcSettingsWidgetTestAccess::PagesBuilt(*Shell.Widget);
		MostInAFrame = FMath::Max(MostInAFrame, Now - Built);
		Built = Now;
	}
	TestTrue(TEXT("at most one page's widgets are built in a frame"), MostInAFrame <= 1);
	if (!TestEqual(TEXT("every page is built ahead and in the tree"), Pages != nullptr ? Pages->GetChildrenCount() : -1,
		static_cast<int32>(UE_ARRAY_COUNT(Categories))))
	{
		return false;
	}
	TMap<FString, UVerticalBox*> Ahead;
	for (const TCHAR* Category : Categories)
	{
		UVerticalBox* Page = FAcSettingsWidgetTestAccess::PageRows(*Shell.Widget, Category);
		Ahead.Add(Category, Page);
		TestTrue(FString::Printf(TEXT("%s is built ahead, collapsed, with its Slate"), Category), Page != nullptr &&
			!Page->IsVisible() && Page->GetCachedWidget().IsValid());
	}
	// Controls' binding buttons have their words before it shows: showing it sets none.
	TArray<FString> LabelsAhead;
	TArray<UAcSettingsBindingButton*> BindingButtons;
	UWidgetTree::ForWidgetAndChildren(Ahead.FindRef(TEXT("Controls")), [&LabelsAhead, &BindingButtons](UWidget* Widget)
	{
		if (UAcSettingsBindingButton* Button = Cast<UAcSettingsBindingButton>(Widget))
		{
			BindingButtons.Add(Button);
			LabelsAhead.Add(Button->GetLabel().ToString());
		}
	});
	TestTrue(TEXT("Controls has its binding buttons"), BindingButtons.Num() > 0 && BindingButtons.Num() % 2 == 0);
	Shell.Widget->ShowSettings(false, TEXT("Interface"));
	for (const TCHAR* Category : Categories)
	{
		FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, Category);
		Shell.Paint(1);
		UVerticalBox* Shown = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
		TestTrue(FString::Printf(TEXT("%s shows the page built ahead, painted"), Category),
			Shown != nullptr && Shown == Ahead.FindRef(Category) && Shown->IsVisible() &&
			Shown->GetCachedWidget().IsValid() && Shown->GetCachedWidget()->GetVisibility().IsVisible());
		int32 Visible = 0;
		for (int32 Index = 0; Index < Pages->GetChildrenCount(); ++Index)
		{
			Visible += Pages->GetChildAt(Index)->IsVisible() ? 1 : 0;
		}
		TestEqual(FString::Printf(TEXT("%s: one page is visible"), Category), Visible, 1);
	}
	bool bLabelsKept = BindingButtons.Num() == LabelsAhead.Num();
	for (int32 Index = 0; bLabelsKept && Index < BindingButtons.Num(); ++Index)
	{
		bLabelsKept = BindingButtons[Index]->GetLabel().ToString() == LabelsAhead[Index];
	}
	TestTrue(TEXT("showing Controls kept its binding buttons' labels"), bLabelsKept);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowsPageShownMidBuildTest,
	"Mattekar.UI.Settings.Rows.PageShownMidBuildIsWhole",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2511: a page shown while it is still being built ahead (Controls, its binding rows part added) is finished in the
 * frame it shows: every binding row, in the tree, painted, alone, and the page built ahead is the one shown.
 */
bool FAcSettingsRowsPageShownMidBuildTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted page checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	Shell.Widget->ShowSystemRoot();
	Shell.Widget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Shell.Widget->AddToViewport(AcUiZBands::SystemMenu);
	Shell.Window = MakeUnique<FUiPointerTestWindow>(Shell.Viewport.Layer, FIntPoint(1920, 1080));
	// The keyboard's two columns for each action it can have: the pad's columns and own actions are on the Gamepad page.
	int32 ControlsButtons = 0;
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		ControlsButtons += AcInputActionCatalog::IsListedInSettings(Definition) && !Definition.bGamepadPlay ? 2 : 0;
	}
	const auto CountBindingButtons = [](UVerticalBox* Page)
	{
		int32 Count = 0;
		UWidgetTree::ForWidgetAndChildren(Page, [&Count](UWidget* Widget)
		{
			Count += Cast<UAcSettingsBindingButton>(Widget) != nullptr ? 1 : 0;
		});
		return Count;
	};
	// Painted until Controls' binding rows are part built ahead, then shown at once.
	const UVerticalBox* Pages = FAcSettingsWidgetTestAccess::Pages(*Shell.Widget);
	UVerticalBox* Controls = nullptr;
	int32 BuiltAhead = 0;
	for (int32 Frame = 0; Frame < 400; ++Frame)
	{
		Shell.Paint(1);
		Controls = FAcSettingsWidgetTestAccess::PageRows(*Shell.Widget, TEXT("Controls"));
		BuiltAhead = Controls != nullptr ? CountBindingButtons(Controls) : 0;
		if (BuiltAhead > 0 || (Controls != nullptr && Controls->GetParent() == Pages))
		{
			break;
		}
	}
	if (!TestTrue(TEXT("Controls' binding rows are part built ahead when it shows"), Controls != nullptr &&
		BuiltAhead > 0 && BuiltAhead < ControlsButtons && Controls->GetParent() != Pages))
	{
		return false;
	}
	Shell.Widget->ShowSettings(false, TEXT("Controls"));
	Shell.Paint(1);
	TestTrue(TEXT("Controls shows the page begun ahead, painted"), FAcSettingsWidgetTestAccess::Rows(*Shell.Widget) ==
		Controls && Controls->GetParent() == Pages && Controls->IsVisible() && Controls->GetCachedWidget().IsValid());
	TestEqual(TEXT("with every binding row"), CountBindingButtons(Controls), ControlsButtons);
	int32 Visible = 0;
	for (int32 Index = 0; Pages != nullptr && Index < Pages->GetChildrenCount(); ++Index)
	{
		Visible += Pages->GetChildAt(Index)->IsVisible() ? 1 : 0;
	}
	TestEqual(TEXT("one page is visible"), Visible, 1);
	// Built ahead on, the rest of the pages join it, and Controls keeps its rows.
	Shell.Paint(200);
	TestEqual(TEXT("no binding row is added twice"), CountBindingButtons(Controls), ControlsButtons);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsUiScaleDragLabelTest,
	"Mattekar.UI.Settings.Rows.UiScaleLabelFollowsDrag",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsUiScaleDragLabelTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted drag checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	// A settings subsystem of the test's own, its draft at 90%. Its model is detached before any capture ends: the
	// drag's end resumes the preview, which would otherwise apply the draft to this editor's own UI Scale.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed;
	Committed.UiScale = 0.9f;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Shell.Widget->SetSettingsSubsystem(Settings);
	FSlateApplication& Slate = FSlateApplication::Get();
	const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
	Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		if (Slate.HasAnyMouseCaptor())
		{
			Slate.ReleaseAllPointerCapture();
		}
		Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	Shell.Show();

	for (int32 Round = 0; Round < 2; ++Round)
	{
		if (Round == 1)
		{
			// Reopened: back to the menu and Interface again, every row rebuilt while Slate shows them.
			Shell.Widget->ShowSystemRoot();
			Shell.Paint();
			Shell.Widget->ShowSettings(false, TEXT("Interface"));
			Shell.Paint();
		}
		USlider* Slider = FAcSettingsWidgetTestAccess::UiScaleSlider(*Shell.Widget);
		const TSharedPtr<SWidget> SliderSlate = Slider != nullptr ? Slider->GetCachedWidget() : nullptr;
		UVerticalBox* SettingsRows = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
		const TSharedPtr<SWidget> RowsSlate = SettingsRows != nullptr ? SettingsRows->GetCachedWidget() : nullptr;
		if (!TestTrue(FString::Printf(TEXT("round %d: the slider is painted"), Round), SliderSlate.IsValid() &&
			RowsSlate.IsValid()))
		{
			return false;
		}
		// The player's press on the slider takes the mouse, as a drag starts.
		const FVector2D Press = AcUiPointerTests::UiPointerTestCentre(*SliderSlate);
		const TSet<FKey> Held = {EKeys::LeftMouseButton};
		const FPointerEvent Down(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Press, Press, Held,
			EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		Slate.RoutePointerDownEvent(Shell.Window->PathAt(Press), Down);
		if (!TestTrue(FString::Printf(TEXT("round %d: the slider holds the mouse"), Round), SliderSlate->HasMouseCapture()))
		{
			return false;
		}
		Slider->SetValue(1.5f);
		Shell.Paint();
		TArray<FString> Painted;
		CollectShownText(RowsSlate.ToSharedRef(), Painted);
		TestTrue(FString::Printf(TEXT("round %d: the draft follows the drag"), Round),
			FMath::IsNearlyEqual(Model->GetDraft().UiScale, 1.5f));
		TestTrue(FString::Printf(TEXT("round %d: the painted label reads 150%% during the drag (%s)"), Round,
			*FString::Join(Painted, TEXT(" | "))), Painted.Contains(TEXT("150%")));
		TestFalse(FString::Printf(TEXT("round %d: and no painted label still reads 90%%"), Round),
			Painted.Contains(TEXT("90%")));

		// Let go with the model detached (nothing previews), then put the draft back at 90% for the next round.
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		const FPointerEvent Up(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Press, Press,
			TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
		Slate.RoutePointerUpEvent(Shell.Window->PathAt(Press), Up);
		TestFalse(FString::Printf(TEXT("round %d: the release lets go"), Round), Slate.HasAnyMouseCaptor());
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
		Model->SetCommitted(Committed);
	}
	return true;
}

// A slider's drag lands on the row's step and the handle goes with it (#3908). Without this a drag saved whatever the
// pointer's position gave (a Frame Rate Limit of 117.073) while the row read "117 FPS". A value saved off the step reaches
// the step on its next drag, which MouseUsesStep's steps from the current value alone would never do. A move that crosses
// no step fires nothing: a mouse sends over a hundred moves in a frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsSliderDragStepTest,
	"Mattekar.UI.Settings.Rows.SliderDragLandsOnStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsSliderDragStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the slider checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	// A settings subsystem of the test's own, its preview suspended so no draft reaches this editor's audio or UI Scale.
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed;
	Committed.MusicVolume = 0.6372f;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	const auto Drag = [&Shell](const TCHAR* SliderName, float Value)
	{
		USlider* Slider = Shell.Widget->WidgetTree->FindWidget<USlider>(SliderName);
		if (Slider)
		{
			Slider->SetValue(Value);
		}
		return Slider;
	};
	const auto Expect = [this](const TCHAR* What, const USlider* Slider, float Draft, float Expected)
	{
		if (TestNotNull(FString::Printf(TEXT("%s: the row is built"), What), Slider))
		{
			TestEqual(FString::Printf(TEXT("%s: the draft"), What), Draft, Expected, 0.0005f);
			TestEqual(FString::Printf(TEXT("%s: the handle"), What), Slider->GetValue(), Expected, 0.0005f);
		}
	};

	Shell.Show(TEXT("Graphics"));
	const USlider* FrameRate = Drag(TEXT("FrameRateLimitSlider"), 64.4f);
	Expect(TEXT("frame rate"), FrameRate, Model->GetDraftEngine().FrameRateLimit, 64.0f);
	FrameRate = Drag(TEXT("FrameRateLimitSlider"), 3.0f);
	Expect(TEXT("frame rate under the floor"), FrameRate, Model->GetDraftEngine().FrameRateLimit, 10.0f);
	FrameRate = Drag(TEXT("FrameRateLimitSlider"), 0.2f);
	// #9358: Match display at the start and Unlimited at the end, so the handle and the limit are not the same number.
	TestEqual(TEXT("the slider's start is Match display"), Model->GetDraftEngine().FrameRateLimit,
		MattekarFrameRate::MatchDisplay);
	TestEqual(TEXT("its handle is at the start"), FrameRate->GetValue(), FrameRate->GetMinValue());
	const UTextBlock* FrameRateText = Shell.Widget->WidgetTree->FindWidget<UTextBlock>(TEXT("FrameRateLimitValue"));
	if (TestNotNull(TEXT("the frame rate readout"), FrameRateText))
	{
		TestTrue(TEXT("the readout names the display's rate"),
			FrameRateText->GetText().ToString().StartsWith(TEXT("Match display (60)")));
	}
	FrameRate = Drag(TEXT("FrameRateLimitSlider"), 248.0f);
	TestEqual(TEXT("the slider's end is Unlimited"), Model->GetDraftEngine().FrameRateLimit, 0.0f);
	TestEqual(TEXT("its handle is at the end"), FrameRate->GetValue(), FrameRate->GetMaxValue());
	if (FrameRateText)
	{
		TestTrue(TEXT("the readout says Unlimited"), FrameRateText->GetText().ToString().StartsWith(TEXT("Unlimited")));
	}
	const auto Step = [&Shell](const TCHAR* Name)
	{
		if (UAcUiButton* Button = Shell.Widget->WidgetTree->FindWidget<UAcUiButton>(Name))
		{
			Button->OnClicked.Broadcast();
		}
	};
	Step(TEXT("FrameRateLimitDown"));
	TestEqual(TEXT("one step under Unlimited is the highest number"), Model->GetDraftEngine().FrameRateLimit, 240.0f);
	Step(TEXT("FrameRateLimitUp"));
	TestEqual(TEXT("and one step up is Unlimited again"), Model->GetDraftEngine().FrameRateLimit, 0.0f);
	Drag(TEXT("FrameRateLimitSlider"), 10.0f);
	Step(TEXT("FrameRateLimitDown"));
	TestEqual(TEXT("one step under the lowest number is Match display"), Model->GetDraftEngine().FrameRateLimit,
		MattekarFrameRate::MatchDisplay);
	const USlider* Background = Drag(TEXT("BackgroundFrameRateLimitSlider"), 29.7f);
	Expect(TEXT("background frame rate"), Background, Model->GetDraftEngine().BackgroundFrameRateLimit, 30.0f);
	const USlider* Scale = Drag(TEXT("ResolutionScaleSlider"), 73.4f);
	Expect(TEXT("resolution scale"), Scale, Model->GetDraftEngine().ResolutionScale, 73.0f);

	// The pointer's own path: a press between two whole values, as the player's drag starts and moves.
	USlider* Pressed = Shell.Widget->WidgetTree->FindWidget<USlider>(TEXT("FrameRateLimitSlider"));
	const TSharedPtr<SWidget> PressedSlate = Pressed != nullptr ? Pressed->GetCachedWidget() : nullptr;
	if (!TestTrue(TEXT("the frame rate slider is painted"), PressedSlate.IsValid()))
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const bool bPriorHandleInactive = Slate.GetHandleDeviceInputWhenApplicationNotActive();
	Slate.SetHandleDeviceInputWhenApplicationNotActive(true);
	ON_SCOPE_EXIT
	{
		if (Slate.HasAnyMouseCaptor())
		{
			Slate.ReleaseAllPointerCapture();
		}
		Slate.SetHandleDeviceInputWhenApplicationNotActive(bPriorHandleInactive);
	};
	const FGeometry& Geometry = PressedSlate->GetTickSpaceGeometry();
	const FVector2D Point(Geometry.LocalToAbsolute(Geometry.GetLocalSize() * FVector2f(0.373f, 0.5f)));
	const FPointerEvent Down(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Point, Point,
		TSet<FKey>({EKeys::LeftMouseButton}), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	Slate.RoutePointerDownEvent(Shell.Window->PathAt(Point), Down);
	TestTrue(TEXT("the press takes the mouse"), PressedSlate->HasMouseCapture());
	const float PressedLimit = Model->GetDraftEngine().FrameRateLimit;
	TestTrue(FString::Printf(TEXT("the press sets a limit (%f)"), PressedLimit), PressedLimit > 10.0f);
	TestEqual(TEXT("a press lands on a whole limit"), PressedLimit, FMath::RoundToFloat(PressedLimit));
	TestEqual(TEXT("and the handle is on it"), Pressed->GetValue(), PressedLimit);
	UTextBlock* ValueProbe = NewObject<UTextBlock>(GetTransientPackage());
	FScriptDelegate OnValue;
	OnValue.BindUFunction(ValueProbe, TEXT("SetRenderOpacity"));
	Pressed->OnValueChanged.Add(OnValue);
	ON_SCOPE_EXIT { Pressed->OnValueChanged.Remove(OnValue); };
	const float NothingFired = 0.123f;
	ValueProbe->SetRenderOpacity(NothingFired);
	const FVector2D Near = Point + FVector2D(0.1, 0.0);
	PressedSlate->OnMouseMove(Geometry, FPointerEvent(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
		Near, Point, TSet<FKey>({EKeys::LeftMouseButton}), EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
	TestEqual(TEXT("a move within a step fires nothing"), ValueProbe->GetRenderOpacity(), NothingFired);
	const FVector2D Far = Point + FVector2D(60.0, 0.0);
	PressedSlate->OnMouseMove(Geometry, FPointerEvent(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex,
		Far, Near, TSet<FKey>({EKeys::LeftMouseButton}), EKeys::LeftMouseButton, 0.0f, FModifierKeysState()));
	const float MovedLimit = Model->GetDraftEngine().FrameRateLimit;
	TestTrue(FString::Printf(TEXT("a move across steps moves the limit (%f from %f)"), MovedLimit, PressedLimit),
		MovedLimit > PressedLimit);
	TestEqual(TEXT("to a whole limit"), MovedLimit, FMath::RoundToFloat(MovedLimit));
	const FPointerEvent Up(Slate.GetUserIndexForMouse(), FSlateApplication::CursorPointerIndex, Point, Point,
		TSet<FKey>(), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	Slate.RoutePointerUpEvent(Shell.Window->PathAt(Point), Up);

	// A volume saved off the step reaches it on its first drag, and the range's end stays reachable.
	Shell.Widget->ShowSettings(false, TEXT("Audio"));
	Shell.Paint();
	const USlider* Music = Drag(TEXT("MusicVolumeSlider"), 0.3728f);
	Expect(TEXT("a volume saved off the step"), Music, Model->GetDraft().MusicVolume, 0.37f);
	Music = Drag(TEXT("MusicVolumeSlider"), 0.996f);
	Expect(TEXT("a volume near the end"), Music, Model->GetDraft().MusicVolume, 1.0f);
	return true;
}

// #9379: keyboard and gamepad single-step navigation on Frame Rate Limit crosses the 0..10 and 240..250 gaps cleanly
// in both directions, while drags and Match display's 60 FPS floor stay unchanged. Runs headless (no renderer needed).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsFrameRateSliderStepTest,
	"Mattekar.UI.Settings.FrameRateLimit.SliderStep",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsFrameRateSliderStepTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Widget = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the Settings widget is built"), Widget))
	{
		return false;
	}
	FAcSettingsWidgetTestAccess::Initialize(*Widget);
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Settings->SetPreviewSuspended(true);
	Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Widget->SetSettingsSubsystem(nullptr);
	};
	Widget->ShowSettings(false, TEXT("Graphics"));
	USlider* FrameRate = Widget->WidgetTree->FindWidget<USlider>(TEXT("FrameRateLimitSlider"));
	if (!TestNotNull(TEXT("FrameRateLimitSlider is built"), FrameRate))
	{
		return false;
	}
	const auto MoveTo = [FrameRate](float Value)
	{
		FrameRate->SetValue(Value);
	};
	MoveTo(64.4f);
	TestEqual(TEXT("drag snaps to whole FPS"), Model->GetDraftEngine().FrameRateLimit, 64.0f);
	MoveTo(3.0f);
	TestEqual(TEXT("drag under floor stays at 10 FPS"), Model->GetDraftEngine().FrameRateLimit, 10.0f);
	// Initial mouse-down fires OnMouseCaptureBegin before Slate captures the mouse; it must behave as a drag, not a step.
	FrameRate->OnMouseCaptureBegin.Broadcast();
	MoveTo(9.0f);
	TestEqual(TEXT("mouse click at 9 from 10 stays at 10 FPS"), Model->GetDraftEngine().FrameRateLimit, 10.0f);
	FrameRate->OnMouseCaptureEnd.Broadcast();
	MoveTo(9.0f);
	TestEqual(TEXT("single step left from 10 reaches Match display"), Model->GetDraftEngine().FrameRateLimit,
		MattekarFrameRate::MatchDisplay);
	TestEqual(TEXT("Match display handle sits at min"), FrameRate->GetValue(), FrameRate->GetMinValue());
	TestEqual(TEXT("Match display never caps below 60"), MattekarFrameRate::MatchDisplayLimit(30.0f), 60.0f);
	MoveTo(1.0f);
	TestEqual(TEXT("single step right from Match display returns to 10"), Model->GetDraftEngine().FrameRateLimit, 10.0f);
	TestEqual(TEXT("10 FPS handle sits at 10"), FrameRate->GetValue(), 10.0f);
	MoveTo(240.0f);
	FrameRate->OnMouseCaptureBegin.Broadcast();
	MoveTo(241.0f);
	TestEqual(TEXT("mouse click at 241 from 240 stays at 240 FPS"), Model->GetDraftEngine().FrameRateLimit, 240.0f);
	FrameRate->OnMouseCaptureEnd.Broadcast();
	MoveTo(241.0f);
	TestEqual(TEXT("single step right from 240 reaches Unlimited"), Model->GetDraftEngine().FrameRateLimit, 0.0f);
	TestEqual(TEXT("Unlimited handle sits at max"), FrameRate->GetValue(), FrameRate->GetMaxValue());
	MoveTo(249.0f);
	TestEqual(TEXT("single step left from Unlimited returns to 240"), Model->GetDraftEngine().FrameRateLimit, 240.0f);
	TestEqual(TEXT("240 FPS handle sits at 240"), FrameRate->GetValue(), 240.0f);
	return true;
}

// Another setting's change does not walk Controls' binding rows (#3908): that took 65 ms a move, so dragging the look
// sensitivities on that page lagged badly. They follow the bindings' own changes: an edit, and the draft's restore.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsBindingRowsRefreshTest,
	"Mattekar.UI.Settings.Rows.BindingRowsFollowOnlyBindings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsBindingRowsRefreshTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the binding row checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	Model->SetBindingsCommitted(Modern);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	FAcSettingsWidgetTestAccess::SetBindingsWritable(*Settings);
	Settings->SetPreviewSuspended(true);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	Shell.Show(TEXT("Controls"));
	const TArray<FString> ShownModern = FAcSettingsWidgetTestAccess::BindingLabels(*Shell.Widget);
	USlider* Look = Shell.Widget->WidgetTree->FindWidget<USlider>(TEXT("LookHorizontalSlider"));
	if (!TestTrue(TEXT("the page has binding rows"), ShownModern.Num() > 0) ||
		!TestNotNull(TEXT("and the look slider"), Look))
	{
		return false;
	}

	// The set changes behind the revision, as no real caller can: only a walk of the rows could show it.
	const_cast<FAcInputBindingSet&>(Model->GetDraftBindings()).ResetToPreset(EAcInputPreset::Classic);
	Look->SetValue(1.5f);
	TestEqual(TEXT("a sensitivity's drag updates its own row"), Model->GetDraft().LookHorizontalSensitivity, 1.5f, 0.0005f);
	TestTrue(TEXT("and does not walk the binding rows"),
		FAcSettingsWidgetTestAccess::BindingLabels(*Shell.Widget) == ShownModern);

	Model->EditDraftBindings([](FAcInputBindingSet& Bindings) { Bindings.ResetToPreset(EAcInputPreset::Classic); });
	Model->RefreshDirty();
	TestTrue(TEXT("a binding edit does"), FAcSettingsWidgetTestAccess::BindingLabels(*Shell.Widget) != ShownModern);

	Model->RestoreDraft();
	TestTrue(TEXT("and so does restoring the draft"), FAcSettingsWidgetTestAccess::BindingLabels(*Shell.Widget) == ShownModern);

	UWidgetTree* Tree = Shell.Widget->WidgetTree;
	UAcUiStepper* Profile = Tree->FindWidget<UAcUiStepper>(TEXT("SettingsBindingProfile"));
	UAcUiButton* SaveAs = Tree->FindWidget<UAcUiButton>(TEXT("SettingsSaveBindingProfileAs"));
	UAcUiTextField* Name = Tree->FindWidget<UAcUiTextField>(TEXT("SettingsBindingProfileName"));
	if (!TestNotNull(TEXT("profile selector"), Profile) || !TestNotNull(TEXT("Save As"), SaveAs) ||
		!TestNotNull(TEXT("profile name field"), Name))
	{
		return false;
	}
	Profile->Step(1);
	const TArray<FString> ShownClassic = FAcSettingsWidgetTestAccess::BindingLabels(*Shell.Widget);
	TestTrue(TEXT("choosing Classic updates the displayed bindings"), ShownClassic != ShownModern);
	SaveAs->OnClicked.Broadcast();
	Name->SetText(FText::FromString(TEXT("My Classic")));
	Name->OnTextCommitted.Broadcast(Name->GetText(), ETextCommit::OnEnter);
	TestEqual(TEXT("Save As selects the new name in the UI"), Profile->GetChoiceText().ToString(),
		FString(TEXT("My Classic")));
	TestTrue(TEXT("the new profile has the selected Classic bindings"),
		FAcSettingsWidgetTestAccess::BindingLabels(*Shell.Widget) == ShownClassic);
	return true;
}

// A preview runs on every mouse move of a drag, so it must not check the key bindings (#3908): that took 32 ms a move in
// the editor and locked it up. It can leave them alone only because a preview never changes them. An apply still gives
// them, and so does a preview for an input source that has had none, as nothing else would.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsPreviewBindingsTest,
	"Mattekar.UI.Settings.PreviewLeavesBindingsAlone",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcSettingsPreviewBindingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	ON_SCOPE_EXIT { FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr); };
	FAcInputBindingSet Modern;
	Modern.ResetToPreset(EAcInputPreset::Modern);
	FAcInputBindingSet Classic;
	Classic.ResetToPreset(EAcInputPreset::Classic);
	if (!TestFalse(TEXT("the two presets differ, so a change is seen"), Modern.Equals(Classic)))
	{
		return false;
	}

	UAcBridgeInput* Input = NewObject<UAcBridgeInput>(GetTransientPackage());
	Model->SetBindingsCommitted(Modern);
	FAcSettingsWidgetTestAccess::ApplyInputValues(*Settings, Input, false);
	const uint64 Applied = Input->GetCommittedBindingsGeneration();
	Model->SetBindingsCommitted(Classic);
	FAcSettingsWidgetTestAccess::ApplyInputValues(*Settings, Input, true);
	TestEqual(TEXT("a preview leaves the bindings alone"), Input->GetCommittedBindingsGeneration(), Applied);
	FAcSettingsWidgetTestAccess::ApplyInputValues(*Settings, Input, false);
	TestTrue(TEXT("an apply gives them"), Input->GetCommittedBindingsGeneration() > Applied);

	UAcBridgeInput* NewInput = NewObject<UAcBridgeInput>(GetTransientPackage());
	const uint64 NewInputStart = NewInput->GetCommittedBindingsGeneration();
	FAcSettingsWidgetTestAccess::ApplyInputValues(*Settings, NewInput, true);
	TestTrue(TEXT("a preview gives them to an input source that has had none"),
		NewInput->GetCommittedBindingsGeneration() > NewInputStart);
	return true;
}

namespace AcSettingsRowsRebuildTests
{
	/**
	 * The painted rect of every shown widget under the page's rows, by name, and of each choice stepper's arrows
	 * (built inside the stepper, outside the tree). A row below the fold keeps the geometry of its last paint.
	 */
	static TMap<FString, FBox2D> PaintedRects(const UAcSettingsWidget& Shell)
	{
		TMap<FString, FBox2D> Rects;
		UVerticalBox* SettingsRows = FAcSettingsWidgetTestAccess::Rows(Shell);
		if (SettingsRows == nullptr)
		{
			return Rects;
		}
		TArray<UWidget*> Widgets;
		UWidgetTree::GetChildWidgets(SettingsRows, Widgets);
		for (int32 Index = 0, Count = Widgets.Num(); Index < Count; ++Index)
		{
			if (const UAcUiStepper* Stepper = Cast<UAcUiStepper>(Widgets[Index]))
			{
				Widgets.Add(Stepper->GetDecreaseButton());
				Widgets.Add(Stepper->GetIncreaseButton());
			}
		}
		for (const UWidget* Widget : Widgets)
		{
			if (Widget == nullptr || !Widget->GetCachedWidget().IsValid() || !Widget->IsVisible())
			{
				continue;
			}
			const FGeometry& Geometry = Widget->GetCachedGeometry();
			const FVector2D Position(Geometry.GetAbsolutePosition());
			const FString Name = Widget->GetOuter() != nullptr && Widget->GetOuter()->IsA<UAcUiStepper>()
				? Widget->GetOuter()->GetName() + TEXT("/") + Widget->GetName() : Widget->GetName();
			Rects.Add(Name, FBox2D(Position, Position + FVector2D(Geometry.GetAbsoluteSize())));
		}
		return Rects;
	}

	static FBox2D RectOf(const TMap<FString, FBox2D>& Rects, const TCHAR* Name)
	{
		const FBox2D* Found = Rects.Find(Name);
		return Found != nullptr ? *Found : FBox2D(ForceInit);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowsSettleOnFirstPaintTest,
	"Mattekar.UI.Settings.Rows.SettleOnFirstPaint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2468 (review 26): a page shown, or switched to, lays out on its first paint and stays there. The user watched
 * Graphics' rows overlap and then spread out (wrapping text wrapped a frame late) and Presentation's steppers slide
 * right (the scroll bar left a frame late). One paint per step, so a page that settles over two or three paints fails.
 */
bool FAcSettingsRowsSettleOnFirstPaintTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted settle checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(FMattekarLocalSettingsValues());
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	// The user's sequence: Settings opened on Presentation, then Graphics, then Presentation again; then Interface.
	struct FStep
	{
		const TCHAR* Category;
		const TCHAR* Description;
		const TCHAR* Stepper;
	};
	const FStep Steps[] = {
		{TEXT("Presentation"), TEXT("PresentationWorldArtDescription"), TEXT("PresentationWorldArtChoice")},
		{TEXT("Graphics"), TEXT("DisplayModeDescription"), TEXT("DisplayModeChoice")},
		{TEXT("Presentation"), TEXT("PresentationWorldArtDescription"), TEXT("PresentationWorldArtChoice")},
		// #2534: a page that starts with a section heading.
		{TEXT("Interface"), TEXT("WorldTooltipAnchorDescription"), TEXT("WorldTooltipAnchorChoice")},
	};
	for (int32 StepIndex = 0; StepIndex < UE_ARRAY_COUNT(Steps); ++StepIndex)
	{
		const FStep& Step = Steps[StepIndex];
		if (StepIndex == 0)
		{
			Shell.Show(Step.Category, 1);
		}
		else
		{
			FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, Step.Category);
			Shell.Paint(1);
		}
		const TMap<FString, FBox2D> First = PaintedRects(*Shell.Widget);
		Shell.Paint(2);
		const TMap<FString, FBox2D> Settled = PaintedRects(*Shell.Widget);
		const FBox2D Description = RectOf(First, Step.Description);
		const FBox2D Stepper = RectOf(First, Step.Stepper);
		if (!TestTrue(FString::Printf(TEXT("step %d (%s): the first paint lays out a description and a stepper"),
			StepIndex, Step.Category), Description.bIsValid && Description.GetSize().X > 1.0 &&
			Stepper.bIsValid && Stepper.GetSize().X > 1.0))
		{
			return false;
		}
		if (FCString::Strcmp(Step.Category, TEXT("Graphics")) == 0)
		{
			// The step exercises a wrapped description: Upscaler's runs to two lines on its first paint.
			const FBox2D Upscaler = RectOf(First, TEXT("UpscalerDescription"));
			TestTrue(FString::Printf(TEXT("step %d: Upscaler's description is wrapped on the first paint (%.1f tall, one line %.1f)"),
				StepIndex, Upscaler.GetSize().Y, Description.GetSize().Y),
				Upscaler.bIsValid && Upscaler.GetSize().Y > 1.5 * Description.GetSize().Y);
		}
		TArray<FString> Moved;
		for (const TPair<FString, FBox2D>& Pair : First)
		{
			const FBox2D* Later = Settled.Find(Pair.Key);
			if (Later == nullptr || !Later->Min.Equals(Pair.Value.Min, 0.5) || !Later->Max.Equals(Pair.Value.Max, 0.5))
			{
				Moved.Add(FString::Printf(TEXT("%s %s -> %s"), *Pair.Key, *Pair.Value.ToString(),
					Later != nullptr ? *Later->ToString() : TEXT("gone")));
			}
		}
		TestEqual(FString::Printf(TEXT("step %d (%s): nothing moves after the first paint (%s)"), StepIndex,
			Step.Category, *FString::Join(Moved, TEXT("; ")).Left(1500)), Moved.Num(), 0);
		// A known wrap width never exceeds its column, or the text would rewrap a frame later as it did before.
		TArray<UWidget*> Widgets;
		UWidgetTree::GetChildWidgets(FAcSettingsWidgetTestAccess::Rows(*Shell.Widget), Widgets);
		for (const UWidget* Widget : Widgets)
		{
			const UTextBlock* Text = Cast<UTextBlock>(Widget);
			const FBox2D* Painted = Text != nullptr ? Settled.Find(Text->GetName()) : nullptr;
			if (Painted != nullptr && Text->GetWrapTextAt() > 0.0f && Painted->GetSize().X > 1.0)
			{
				TestTrue(FString::Printf(TEXT("step %d: %s wraps at %.1f inside its %.1f column"), StepIndex,
					*Text->GetName(), Text->GetWrapTextAt(), Painted->GetSize().X),
					Text->GetWrapTextAt() <= Painted->GetSize().X + 0.5);
			}
		}
	}
	// Graphics' toggle and choice rows end their controls on one right edge (#2474's review): VSync's check box
	// and Display Mode's increase arrow.
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Graphics"));
	Shell.Paint(1);
	const TMap<FString, FBox2D> Graphics = PaintedRects(*Shell.Widget);
	const FBox2D Check = RectOf(Graphics, TEXT("VSyncCheck"));
	const FBox2D Arrow = RectOf(Graphics, TEXT("DisplayModeChoice/Increase"));
	if (TestTrue(TEXT("Graphics paints VSync's check box and Display Mode's arrows"), Check.bIsValid && Arrow.bIsValid))
	{
		TestTrue(FString::Printf(TEXT("the check box's right edge (%.1f) is the arrows' (%.1f)"), Check.Max.X,
			Arrow.Max.X), FMath::IsNearlyEqual(Check.Max.X, Arrow.Max.X, 0.5));
	}
	return true;
}

namespace AcSettingsRowsRebuildTests
{
	/** A widget's painted rect in the shell, by name; invalid when it is not painted. */
	static FBox2D PaintedRectOf(const UAcSettingsWidget& Shell, const TCHAR* Name)
	{
		const UWidget* Widget = Shell.WidgetTree->FindWidget(Name);
		if (Widget == nullptr || !Widget->GetCachedWidget().IsValid() || !Widget->IsVisible())
		{
			return FBox2D(ForceInit);
		}
		const FGeometry& Geometry = Widget->GetCachedGeometry();
		const FVector2D Position(Geometry.GetAbsolutePosition());
		return FBox2D(Position, Position + FVector2D(Geometry.GetAbsoluteSize()));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcSettingsRowsSwitchKeepsPageScrollTest,
	"Mattekar.UI.Settings.Rows.SwitchKeepsPageScroll",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

/**
 * #2591 (replacing #2561's top on every switch): every page shares one scroll box, and each page keeps its own offset.
 * A page shown for the first time starts at its top; a page shown again is where it was left, on its first paint and
 * with nothing moving after it; a click on the page shown keeps its place; a menu close and reopen keeps the offsets;
 * a rebuild of the pages drops the other kept pages' offsets (they start at the top again) and the page shown keeps
 * its place.
 */
bool FAcSettingsRowsSwitchKeepsPageScrollTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcSettingsRowsRebuildTests;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FShell Shell;
	if (!TestNotNull(TEXT("the Settings shell is built"), Shell.Widget))
	{
		return false;
	}
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(FMattekarLocalSettingsValues());
	// Every gameplay option the client offers, so Gameplay has its four sections.
	Model->SetGameplaySnapshot(7u, 3u, 0x50000016u, 11u,
		(static_cast<uint64>(AC_PLAYER_OPTION_SUPPORTED_HI) << 32) | AC_PLAYER_OPTION_SUPPORTED_LO, 0u, 0u);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Shell.Widget->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
		Shell.Widget->SetSettingsSubsystem(nullptr);
	};
	UScrollBox* Scroll = Cast<UScrollBox>(Shell.Widget->WidgetTree->FindWidget(TEXT("SettingsScroll")));
	if (!TestNotNull(TEXT("the pages' scroll box is built"), Scroll))
	{
		return false;
	}
	Shell.Show(TEXT("Interface"));
	const FBox2D ScrollRect = PaintedRectOf(*Shell.Widget, TEXT("SettingsScroll"));

	// The shown page's rows' painted top: where the page sits under the scroll box.
	const auto ShownRowsTop = [&Shell]()
	{
		const UVerticalBox* Rows = FAcSettingsWidgetTestAccess::Rows(*Shell.Widget);
		return Rows != nullptr && Rows->GetCachedWidget().IsValid()
			? Rows->GetCachedGeometry().GetAbsolutePosition().Y : TNumericLimits<float>::Max();
	};
	// Scroll the shown page to Fraction of its range; its offset, or 0 when it cannot scroll.
	const auto ScrollShownTo = [&Shell, Scroll](float Fraction)
	{
		Scroll->ScrollToEnd();
		Shell.Paint();
		const float Offset = FMath::RoundToFloat(Scroll->GetScrollOffset() * Fraction);
		Scroll->SetScrollOffset(Offset);
		Shell.Paint();
		return Offset;
	};
	// Switch to Category and check its first paint shows it at Offset (its rows' top at RowsTop, when given), with
	// nothing moving over the next frames.
	const auto ExpectShownAt = [this, &Shell, Scroll, &ShownRowsTop](const TCHAR* What, FName Category, float Offset,
		float RowsTop)
	{
		FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, Category);
		Shell.Paint(1);
		const float FirstTop = ShownRowsTop();
		TestEqual(FString::Printf(TEXT("%s: the offset on the first paint"), What), Scroll->GetScrollOffset(), Offset, 0.5f);
		if (RowsTop != TNumericLimits<float>::Max())
		{
			TestEqual(FString::Printf(TEXT("%s: the page sits where it was left on the first paint"), What), FirstTop,
				RowsTop, 0.5f);
		}
		Shell.Paint(2);
		TestEqual(FString::Printf(TEXT("%s: nothing moves after the first paint"), What), ShownRowsTop(), FirstTop, 0.5f);
		return FirstTop;
	};

	// Interface scrolled part way, as the user left it among its Nameplates rows.
	const float InterfaceY = ScrollShownTo(0.5f);
	const float InterfaceTop = ShownRowsTop();
	if (!TestTrue(FString::Printf(TEXT("Interface scrolls at 1920 x 1080 (offset %.1f)"), InterfaceY), InterfaceY > 1.0f))
	{
		return false;
	}
	// The page already shown, clicked again, keeps its place.
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Interface"));
	Shell.Paint();
	TestEqual(TEXT("a click on the page shown keeps its offset"), Scroll->GetScrollOffset(), InterfaceY, 0.5f);

	// Gameplay, shown for the first time, starts at its top.
	ExpectShownAt(TEXT("Gameplay, first shown"), TEXT("Gameplay"), 0.0f, TNumericLimits<float>::Max());
	const FBox2D GameplayFirst = PaintedRectOf(*Shell.Widget, TEXT("GameplaySection8Heading"));
	if (TestTrue(TEXT("Gameplay's first heading is painted"), GameplayFirst.bIsValid && ScrollRect.bIsValid))
	{
		TestTrue(FString::Printf(TEXT("Gameplay's first heading (top %.1f) shows at the scroll box's top (%.1f)"),
			GameplayFirst.Min.Y, ScrollRect.Min.Y),
			GameplayFirst.Min.Y >= ScrollRect.Min.Y - 0.5 && GameplayFirst.Min.Y < ScrollRect.Min.Y + 48.0);
	}
	const float GameplayZ = ScrollShownTo(0.75f);
	const float GameplayTop = ShownRowsTop();
	if (!TestTrue(FString::Printf(TEXT("Gameplay scrolls at 1920 x 1080 (offset %.1f)"), GameplayZ),
		GameplayZ > 1.0f && !FMath::IsNearlyEqual(GameplayZ, InterfaceY, 1.0f)))
	{
		return false;
	}

	// Back and forth: each page where it was left.
	ExpectShownAt(TEXT("Interface, shown again"), TEXT("Interface"), InterfaceY, InterfaceTop);
	ExpectShownAt(TEXT("Gameplay, shown again"), TEXT("Gameplay"), GameplayZ, GameplayTop);

	// Gameplay moved, then the menu closed on it and opened again: Settings entered on Gameplay, then Interface, each
	// where it was left.
	const float GameplayW = ScrollShownTo(0.25f);
	const float GameplayWTop = ShownRowsTop();
	TestFalse(TEXT("Gameplay moved before the close"), FMath::IsNearlyEqual(GameplayW, GameplayZ, 1.0f));
	Shell.Reopen();
	Shell.Widget->ShowSettings(false, TEXT("Gameplay"));
	Shell.Paint(1);
	const float ReopenedTop = ShownRowsTop();
	TestEqual(TEXT("reopened on Gameplay: its offset on the first paint"), Scroll->GetScrollOffset(), GameplayW, 0.5f);
	TestEqual(TEXT("reopened on Gameplay: the page sits where it was left on the first paint"), ReopenedTop,
		GameplayWTop, 0.5f);
	Shell.Paint(2);
	TestEqual(TEXT("reopened on Gameplay: nothing moves after the first paint"), ShownRowsTop(), ReopenedTop, 0.5f);
	ExpectShownAt(TEXT("Interface, after a reopen"), TEXT("Interface"), InterfaceY, InterfaceTop);

	// A rebuild (a text scale change, a key rebound) drops the kept pages, and their offsets with them; the page shown
	// keeps its place, and keeps it when it next goes.
	FAcSettingsWidgetTestAccess::RebuildRows(*Shell.Widget);
	Shell.Paint();
	TestEqual(TEXT("the page shown keeps its place over a rebuild"), Scroll->GetScrollOffset(), InterfaceY, 0.5f);
	ExpectShownAt(TEXT("Gameplay, after a rebuild"), TEXT("Gameplay"), 0.0f, TNumericLimits<float>::Max());
	ExpectShownAt(TEXT("Interface, after a rebuild"), TEXT("Interface"), InterfaceY, TNumericLimits<float>::Max());

	// Closed on Interface, reopened on Gameplay: Interface, built ahead into the tree again (#2511), must not show
	// under Gameplay (it stacked there, still visible from the close, and the scroll range ran on through it).
	const float GameplayEnd = [&Shell, Scroll]()
	{
		Shell.Widget->ShowSettings(false, TEXT("Gameplay"));
		Shell.Paint();
		return Scroll->GetScrollOffsetOfEnd();
	}();
	FAcSettingsWidgetTestAccess::SetCategory(*Shell.Widget, TEXT("Interface"));
	Shell.Paint();
	Shell.Reopen();
	Shell.Widget->ShowSettings(false, TEXT("Gameplay"));
	UVerticalBox* Pages = FAcSettingsWidgetTestAccess::Pages(*Shell.Widget);
	for (int32 Frame = 0; Frame < 600 && Pages->GetChildrenCount() < 2; ++Frame)
	{
		Shell.Paint(1);
	}
	Shell.Paint();
	int32 VisiblePages = 0;
	for (int32 Index = 0; Index < Pages->GetChildrenCount(); ++Index)
	{
		const UWidget* Page = Pages->GetChildAt(Index);
		VisiblePages += Page != nullptr && Page->IsVisible() ? 1 : 0;
	}
	TestTrue(FString::Printf(TEXT("Interface is built ahead into the tree again (%d pages)"), Pages->GetChildrenCount()),
		Pages->GetChildrenCount() >= 2);
	TestEqual(TEXT("one page shows after a reopen"), VisiblePages, 1);
	TestEqual(TEXT("Gameplay's scroll range is its own after a reopen"), Scroll->GetScrollOffsetOfEnd(), GameplayEnd,
		0.5f);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
