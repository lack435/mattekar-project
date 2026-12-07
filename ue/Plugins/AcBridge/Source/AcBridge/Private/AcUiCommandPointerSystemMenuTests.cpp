#include "AcUiCommandPointer.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING

#include "AcLayoutProfileStore.h"
#include "AcLocalSettingsScope.h"
#include "AcSettingsModel.h"
#include "AcSettingsWidget.h"
#include "AcUiPointerTestWindow.h"
#include "AcUiWindowManager.h"
#include "AcUiZBands.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiStepper.h"
#include "MattekarSettingsSubsystem.h"
#include "Components/TextBlock.h"
#include "Widgets/Text/STextBlock.h"

#include "Blueprint/WidgetTree.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include "AcHudLayoutTestViewport.h"
#include "AcSettingsWidgetTestAccess.h"

// ADR 0046 P5-4: ac_ui presses the System Menu's controls (a shell, addressed as SystemMenu) through the same
// planning, hit test and pointer events as a panel's, so a live check can drive Settings > Interface. A control
// that quits, leaves the world, applies the player's settings or answers a layout action yes is refused unless
// the request allows it.

namespace AcUiPointerSystemMenuTests
{
	using AcUiPointerTests::FUiPointerTestWindow;

	/** Plan a left click on the menu, check the press lands on the target, and send it along Window. */
	static bool PressMenu(FAutomationTestBase& Test, UAcSettingsWidget& Menu, const FUiPointerTestWindow& Window,
		const TCHAR* WidgetName, bool bAllowDestructive = false)
	{
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Paint();
		}
		AcUiPointer::FRequest Request;
		Request.WidgetName = WidgetName;
		Request.bAllowDestructive = bAllowDestructive;
		AcUiPointer::FPlan Plan;
		const TCHAR* Refusal = AcUiPointer::PlanSystemMenuRequest(Menu, Request, Plan);
		if (!Test.TestNull(FString::Printf(TEXT("%s plans (%s)"), WidgetName, Refusal ? Refusal : TEXT("")), Refusal))
		{
			return false;
		}
		const FWidgetPath Path = Window.PathAt(Plan.Points[0]);
		AcUiPointer::FPreconditions Preconditions;
		AcUiPointer::ReadPressPreconditions(Plan, Path, &Window.Window.Get(), Preconditions);
		Test.TestFalse(FString::Printf(TEXT("%s: the hit test reaches it"), WidgetName), Preconditions.bPathMissesTarget);
		Test.TestFalse(FString::Printf(TEXT("%s: the menu counts as HUD there"), WidgetName), Preconditions.bNotOverHud);
		const AcUiPointer::FDelivery Delivery = AcUiPointer::Inject(Plan, Path, Window.Locate());
		FTSTicker::GetCoreTicker().Tick(0.0f);
		return Test.TestTrue(FString::Printf(TEXT("%s took the press and let go on the release"), WidgetName),
			Delivery.bCapturedAfterPress && Delivery.bReleaseHandled && Delivery.bCaptorReleased);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerSystemMenuShellTest,
	"Mattekar.UI.Pointer.SystemMenuShell",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerSystemMenuShellTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiPointerSystemMenuTests::PressMenu;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::ReadUiPointerTestField;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("PointerSystemMenu"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000dd");
	Scope.bWritable = true;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root);
	WindowManager->ActivateLayoutProfile(Scope, 0x50000021u);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };

	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Menu = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the System Menu is created"), Menu))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Menu);
	FAcSettingsWidgetTestAccess::SetLayoutWindowManager(*Menu, WindowManager);
	Menu->ShowSettings(true, TEXT("Interface"));
	Menu->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Menu->AddToViewport(AcUiZBands::SystemMenu);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	UWorld& World = *Viewport.World;
	FString Error;
	Window.Paint();

	// Reset HUD Layout, below the fold: scroll to it, press it, and it asks.
	TestEqual(TEXT("a scroll on the menu resolves its widget"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll SystemMenu ResetHudLayout"), Error), TEXT("result")),
		FString(TEXT("scrolled")));
	UAcUiConfirmation* Prompt = Cast<UAcUiConfirmation>(Menu->WidgetTree->FindWidget(TEXT("ResetHudLayoutPrompt")));
	if (!TestNotNull(TEXT("Reset has its confirmation"), Prompt) || !PressMenu(*this, *Menu, Window, TEXT("ResetHudLayout")))
	{
		return false;
	}
	TestTrue(TEXT("the press asked first"), Prompt->IsPending());
	// What the player reads: the painted question and answers, not only the confirmation's properties.
	Window.Paint();
	TArray<FString> Shown;
	Prompt->ForEachKitControl([&Shown](UWidget& Control)
	{
		const UTextBlock* Text = Cast<UTextBlock>(&Control);
		const UAcUiButton* Button = Cast<UAcUiButton>(&Control);
		const UTextBlock* Label = Text != nullptr ? Text : Button != nullptr ? Button->GetLabelText() : nullptr;
		const TSharedPtr<STextBlock> Slate = Label != nullptr ? StaticCastSharedPtr<STextBlock>(Label->GetCachedWidget())
			: nullptr;
		if (Slate.IsValid())
		{
			Shown.Add(Slate->GetText().ToString());
		}
	});
	TestTrue(FString::Printf(TEXT("the question shows (%s)"), *FString::Join(Shown, TEXT(" | "))),
		Shown.Contains(Prompt->GetQuestion().ToString()) && !Prompt->GetQuestion().IsEmpty());
	TestTrue(TEXT("its yes reads Reset"), Shown.Contains(TEXT("Reset")));
	TestTrue(TEXT("its no reads Keep"), Shown.Contains(TEXT("Keep")));

	// Its yes writes the player's layout: refused unless allowed, before anything else is read.
	AcUiPointer::FRequest Confirm;
	Confirm.WidgetName = TEXT("ResetHudLayoutPrompt/Confirm");
	AcUiPointer::FPlan Plan;
	TestEqual(TEXT("the confirmation's yes is destructive"),
		FString(AcUiPointer::PlanSystemMenuRequest(*Menu, Confirm, Plan)), FString(TEXT("destructive_control")));
	if (PressMenu(*this, *Menu, Window, TEXT("ResetHudLayoutPrompt/Confirm"), true))
	{
		FAcLayoutDocument Written;
		FString Text;
		FFileHelper::LoadFileToString(Text, *WindowManager->GetLayoutProfiles().GetCharacterPath(0x50000021u));
		const FTCHARToUTF8 Utf8(*Text);
		TestTrue(TEXT("allowed, it reset the character's layout"), AcLayoutProfileFormat::Parse(TArrayView<const uint8>(
			reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()), Written, Error) && !Written.bInherits);
	}

	// Through the dispatcher: Quit and Apply are refused, a drag is unsupported.
	for (const TCHAR* Line : {TEXT("click SystemMenu SystemQuit"), TEXT("click SystemMenu SettingsApply")})
	{
		const UWidget* Named = Menu->WidgetTree->FindWidget(FName(FString(Line).RightChop(17)));
		TestNotNull(FString::Printf(TEXT("%s names a control"), Line), Named);
		TestEqual(FString::Printf(TEXT("%s is refused"), Line), ReadUiPointerTestField(
			ExecuteUiPointerTestLine(World, Line, Error), TEXT("reason")), FString(TEXT("destructive_control")));
	}
	TestEqual(TEXT("a drag on the menu is unsupported"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("drag SystemMenu title 10 0"), Error), TEXT("reason")),
		FString(TEXT("unsupported_panel")));
	return true;
}

// #2313 / #2317 (review 23's screenshot: after Copy Layout From was answered yes, asking again showed an empty
// question with "Confirm" and "Keep"): a layout question answered yes by a real press, then asked again by a real
// press, paints its question and both answers. The user's sequence as a painted check; not run against the old code
// (the preview world has no chat domain or game viewport, where that blank may come from).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerSystemMenuAskAgainTest,
	"Mattekar.UI.Pointer.SystemMenuAskAgainAfterYes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerSystemMenuAskAgainTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiPointerSystemMenuTests::PressMenu;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::ReadUiPointerTestField;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	const FString Root = FPaths::Combine(FPaths::AutomationTransientDir(), TEXT("PointerSystemMenuAskAgain"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	FAcLocalAccountScope Scope;
	Scope.Token = TEXT("v1-00000000000000de");
	Scope.bWritable = true;
	const FString Layout = FPaths::Combine(Root, TEXT("Accounts"), TEXT("v1-00000000000000de"), TEXT("Layout"));
	FFileHelper::SaveStringToFile(TEXT("{\"schema\":\"mattekar.ui.layout\",\"version\":1,\"panels\":")
		TEXT("{\"Radar\":{\"anchor\":[0.30,0.8]}},\"character\":\"Ander\"}"), *FPaths::Combine(Layout, TEXT("50000031.json")),
		FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->GetLayoutProfiles().SetRoot(Root);
	WindowManager->ActivateLayoutProfile(Scope, 0x50000032u);
	WindowManager->GetLayoutProfiles().SetCharacterName(TEXT("Bel"), 0.0);
	ON_SCOPE_EXIT { WindowManager->OnBridgeLost(); };

	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Menu = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the System Menu is created"), Menu))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Menu);
	FAcSettingsWidgetTestAccess::SetLayoutWindowManager(*Menu, WindowManager);
	Menu->ShowSettings(true, TEXT("Interface"));
	Menu->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Menu->AddToViewport(AcUiZBands::SystemMenu);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	UWorld& World = *Viewport.World;
	FString Error;
	Window.Paint();
	// The prompt's painted words: its question and each answer's label, as Slate shows them.
	const auto Shown = [](UAcUiConfirmation& Prompt)
	{
		TArray<FString> Texts;
		Prompt.ForEachKitControl([&Texts](UWidget& Control)
		{
			const UTextBlock* Text = Cast<UTextBlock>(&Control);
			const UAcUiButton* Button = Cast<UAcUiButton>(&Control);
			const UTextBlock* Label = Text != nullptr ? Text : Button != nullptr ? Button->GetLabelText() : nullptr;
			const TSharedPtr<STextBlock> Slate = Label != nullptr ? StaticCastSharedPtr<STextBlock>(Label->GetCachedWidget())
				: nullptr;
			if (Slate.IsValid() && Label->GetCachedGeometry().GetLocalSize().X > 1.0)
			{
				Texts.Add(Slate->GetText().ToString());
			}
		});
		return Texts;
	};
	for (int32 Round = 0; Round < 2; ++Round)
	{
		TestEqual(FString::Printf(TEXT("round %d: Copy scrolls into view"), Round), ReadUiPointerTestField(
			ExecuteUiPointerTestLine(World, TEXT("scroll SystemMenu CopyLayout"), Error), TEXT("result")),
			FString(TEXT("scrolled")));
		UAcUiConfirmation* Prompt = Cast<UAcUiConfirmation>(Menu->WidgetTree->FindWidget(TEXT("CopyLayoutPrompt")));
		if (!TestNotNull(TEXT("Copy has its confirmation"), Prompt) || !PressMenu(*this, *Menu, Window, TEXT("CopyLayout")))
		{
			return false;
		}
		for (int32 Frame = 0; Frame < 3; ++Frame)
		{
			Window.Paint();
		}
		const TArray<FString> Texts = Shown(*Prompt);
		TestTrue(FString::Printf(TEXT("round %d: it asks"), Round), Prompt->IsPending());
		TestTrue(FString::Printf(TEXT("round %d: the painted question names Ander (%s)"), Round,
			*FString::Join(Texts, TEXT(" | "))), Texts.ContainsByPredicate([](const FString& Text)
			{
				return Text.Contains(TEXT("Ander"));
			}));
		TestTrue(FString::Printf(TEXT("round %d: its yes reads Copy"), Round), Texts.Contains(TEXT("Copy")));
		TestTrue(FString::Printf(TEXT("round %d: its no reads Keep"), Round), Texts.Contains(TEXT("Keep")));
		if (Round == 0)
		{
			// Answered yes by a real press: Bel's layout becomes a copy of Ander's.
			PressMenu(*this, *Menu, Window, TEXT("CopyLayoutPrompt/Confirm"), true);
			TestFalse(TEXT("the yes answered it"), Prompt->IsPending());
			for (int32 Frame = 0; Frame < 3; ++Frame)
			{
				Window.Paint();
			}
		}
		else
		{
			Prompt->Dismiss();
		}
	}
	return true;
}

// #2392, #2397: a Settings toggle row's kit check box takes the player's left click through ac_ui: the press flips the
// row's draft value, a second press flips it back, and nothing is committed. A right click lands (a kit control) and
// changes nothing; a press that asks to persist stays refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerSystemMenuToggleTest,
	"Mattekar.UI.Pointer.SystemMenuSettingsToggle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerSystemMenuToggleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiPointerSystemMenuTests::PressMenu;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::ReadUiPointerTestField;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Menu = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the System Menu is created"), Menu))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Menu);
	// A settings subsystem of the test's own: the toggle drafts into its model (no preview, nothing saved).
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	Model->SetCommitted(FMattekarLocalSettingsValues());
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Menu->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Menu->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
	};
	Menu->ShowSettings(true, TEXT("Interface"));
	Menu->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Menu->AddToViewport(AcUiZBands::SystemMenu);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	UWorld& World = *Viewport.World;
	FString Error;
	Window.Paint();

	const TCHAR* Toggle = TEXT("FloatingCombatTextMissesCheck");
	TestEqual(TEXT("the toggle scrolls into view"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll SystemMenu FloatingCombatTextMissesCheck"), Error), TEXT("result")),
		FString(TEXT("scrolled")));
	const bool bCommitted = Model->GetCommitted().bFloatingCombatTextMisses;
	TestEqual(TEXT("the draft starts at the committed value"), Model->GetDraft().bFloatingCombatTextMisses, bCommitted);
	for (int32 Press = 1; Press <= 2; ++Press)
	{
		if (!PressMenu(*this, *Menu, Window, Toggle))
		{
			return false;
		}
		const bool bExpected = Press == 1 ? !bCommitted : bCommitted;
		TestEqual(FString::Printf(TEXT("press %d flips the draft"), Press), Model->GetDraft().bFloatingCombatTextMisses,
			bExpected);
		TestEqual(FString::Printf(TEXT("press %d leaves the committed value"), Press),
			Model->GetCommitted().bFloatingCombatTextMisses, bCommitted);
	}

	// A kit check box takes a right press and ignores it; a shell's press never records anything as the player's.
	AcUiPointer::FRequest Right;
	Right.WidgetName = Toggle;
	Right.Button = AcUiPointer::EButton::Right;
	AcUiPointer::FPlan RightPlan;
	const TCHAR* RightRefusal = AcUiPointer::PlanSystemMenuRequest(*Menu, Right, RightPlan);
	if (TestNull(FString::Printf(TEXT("a right click on the toggle plans (%s)"), RightRefusal ? RightRefusal : TEXT("")),
		RightRefusal))
	{
		AcUiPointer::Inject(RightPlan, Window.PathAt(RightPlan.Points[0]), Window.Locate());
		FTSTicker::GetCoreTicker().Tick(0.0f);
	}
	TestEqual(TEXT("a persisting click on the toggle is refused"), ReadUiPointerTestField(ExecuteUiPointerTestLine(World,
		TEXT("click SystemMenu FloatingCombatTextMissesCheck persist=true"), Error), TEXT("reason")),
		FString(TEXT("persist_needs_edit_hud")));
	TestEqual(TEXT("and neither changed the draft"), Model->GetDraft().bFloatingCombatTextMisses, bCommitted);
	TestEqual(TEXT("nor the committed value"), Model->GetCommitted().bFloatingCombatTextMisses, bCommitted);
	return true;
}

// #2397: a Settings choice row is a kit stepper in Choice mode. ac_ui presses its arrow by the stepper's own name
// (WorldTooltipAnchorChoice/Increase): the press moves the row's draft, never the committed value, and the stepper
// then shows the draft's choice.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiPointerSystemMenuChoiceTest,
	"Mattekar.UI.Pointer.SystemMenuSettingsChoice",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiPointerSystemMenuChoiceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using AcUiPointerSystemMenuTests::PressMenu;
	using AcUiPointerTests::ExecuteUiPointerTestLine;
	using AcUiPointerTests::FUiPointerTestWindow;
	using AcUiPointerTests::ReadUiPointerTestField;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted pointer checks are skipped"));
		return true;
	}
	AddExpectedMessage(TEXT("is not a valid local player"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains,
		-1, false);
	FHudLayoutTestViewport Viewport;
	UAcSettingsWidget* Menu = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestNotNull(TEXT("the System Menu is created"), Menu))
	{
		return false;
	}
	ON_SCOPE_EXIT { Menu->RemoveFromParent(); };
	FAcSettingsWidgetTestAccess::Initialize(*Menu);
	UGameInstance* GameInstance = NewObject<UGameInstance>();
	UMattekarSettingsSubsystem* Settings = NewObject<UMattekarSettingsSubsystem>(GameInstance);
	UAcSettingsModel* Model = NewObject<UAcSettingsModel>(Settings);
	FMattekarLocalSettingsValues Committed;
	Committed.WorldTooltipAnchor = EAcWorldTooltipAnchor::BottomRight;
	Model->SetCommitted(Committed);
	FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, Model);
	Menu->SetSettingsSubsystem(Settings);
	ON_SCOPE_EXIT
	{
		Menu->SetSettingsSubsystem(nullptr);
		FAcSettingsWidgetTestAccess::SetSubsystemModel(*Settings, nullptr);
	};
	Menu->ShowSettings(true, TEXT("Interface"));
	Menu->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
	Menu->AddToViewport(AcUiZBands::SystemMenu);
	const FUiPointerTestWindow Window(Viewport.Layer, FIntPoint(1920, 1080));
	UWorld& World = *Viewport.World;
	FString Error;
	Window.Paint();

	const TCHAR* Arrow = TEXT("WorldTooltipAnchorChoice/Increase");
	TestEqual(TEXT("the choice row scrolls into view"), ReadUiPointerTestField(
		ExecuteUiPointerTestLine(World, TEXT("scroll SystemMenu WorldTooltipAnchorChoice"), Error), TEXT("result")),
		FString(TEXT("scrolled")));
	const UAcUiStepper* Stepper = Cast<UAcUiStepper>(Menu->WidgetTree->FindWidget(TEXT("WorldTooltipAnchorChoice")));
	if (!TestNotNull(TEXT("the row is a kit stepper"), Stepper))
	{
		return false;
	}
	TestTrue(TEXT("in Choice mode"), Stepper->GetMode() == EAcUiStepperMode::Choice);
	const FString Before = Stepper->GetChoiceText().ToString();
	if (!PressMenu(*this, *Menu, Window, Arrow))
	{
		return false;
	}
	TestTrue(TEXT("the press moves the draft"), Model->GetDraft().WorldTooltipAnchor == EAcWorldTooltipAnchor::AtCursor);
	TestTrue(TEXT("and leaves the committed value"),
		Model->GetCommitted().WorldTooltipAnchor == EAcWorldTooltipAnchor::BottomRight);
	TestNotEqual(FString::Printf(TEXT("the stepper shows the draft's choice (was %s)"), *Before),
		Stepper->GetChoiceText().ToString(), Before);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING
