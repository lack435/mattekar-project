#include "Kit/AcUiConfirmation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcConfirmationFocusScope.h"
#include "AcJournalWidget.h"
#include "AcMagicWidget.h"
#include "AcUiContrastTestHelpers.h"
#include "AcUiEscape.h"
#include "AcUiPresentation.h"
#include "AcUiTheme.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiButton.h"
#include "Kit/AcUiKitChrome.h"
#include "Kit/AcUiKitStyle.h"
#include "Kit/AcUiStepper.h"
#include "Kit/AcUiWindowFrame.h"

#include "Blueprint/WidgetTree.h"
#include "Components/EditableTextBox.h"
#include "Components/PanelWidget.h"
#include "Components/ScrollBox.h"
#include "Components/SizeBox.h"
#include "Components/Spacer.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Containers/Ticker.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Input/HittestGrid.h"
#include "InputCoreTypes.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Slate/WidgetRenderer.h"
#include "UObject/Package.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SVirtualWindow.h"
#include "Widgets/Text/STextBlock.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// ADR 0046 P3 kit: UAcUiConfirmation, the inline confirmation, and the Escape order around it
// (P3-06). A confirmation sits in a real window presented on a game viewport overlay the test owns
// (FHudLayoutTestViewport), hosted in a registered virtual window (no OS window) so Slate can focus
// its prompt; the window manager decides claims as in-world (SetKeyboardClaimStateOverride), which
// a test world never is. Keys go through Slate's own routing; clicks broadcast the buttons' own
// OnClicked; Escape runs the window manager's steps as UMattekarSettingsSubsystem::HandleEscape does.

namespace AcUiKitConfirmationTests
{
	/** Hosts the overlay in a virtual window, and puts the editor's keyboard focus back afterwards. */
	struct FFocusHost
	{
		TSharedRef<SVirtualWindow> Window;
		TWeakPtr<SWidget> PreviousFocus;

		explicit FFocusHost(const FHudLayoutTestViewport& Viewport)
			: Window(SNew(SVirtualWindow).Size(FVector2D(1920.0, 1080.0)))
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			PreviousFocus = Slate.GetKeyboardFocusedWidget();
			Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			Window->SetContent(Viewport.Layer);
			Slate.RegisterVirtualWindow(Window);
			Window->SlatePrepass(1.0f);
		}

		~FFocusHost()
		{
			FSlateApplication& Slate = FSlateApplication::Get();
			Slate.UnregisterVirtualWindow(Window);
			if (const TSharedPtr<SWidget> Previous = PreviousFocus.Pin())
			{
				Slate.SetKeyboardFocus(Previous, EFocusCause::SetDirectly);
			}
			else
			{
				Slate.ClearKeyboardFocus(EFocusCause::SetDirectly);
			}
		}
	};

	/** Press and release a key through Slate's routing; true when something handled the press. */
	bool Press(const FKey& Key)
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const FKeyEvent Event(Key, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0u, 0u);
		const bool bHandled = Slate.ProcessKeyDownEvent(Event);
		Slate.ProcessKeyUpEvent(Event);
		return bHandled;
	}

	/** A confirmation in Panel's widget tree, around a button of its own, counting its answers. */
	UAcUiConfirmation* AddConfirmation(UAcHudPanel& Panel, int32& OutConfirmed, int32& OutDismissed)
	{
		UAcUiConfirmation* Confirmation = Panel.WidgetTree->ConstructWidget<UAcUiConfirmation>(
			UAcUiConfirmation::StaticClass(), TEXT("TestPrompt"));
		UAcUiButton* Asker = Panel.WidgetTree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestAsk"));
		Asker->SetLabel(FText::FromString(TEXT("Abandon")));
		Confirmation->SetContent(Asker);
		Cast<UPanelWidget>(Panel.GetRootWidget())->AddChild(Confirmation);
		Confirmation->OnPayloadConfirmed().AddLambda([&OutConfirmed](UAcUiConfirmation&, const FAcUiPayload&)
		{
			++OutConfirmed;
		});
		Confirmation->OnPayloadDismissed().AddLambda([&OutDismissed](UAcUiConfirmation&, const FAcUiPayload&)
		{
			++OutDismissed;
		});
		return Confirmation;
	}

	void Ask(UAcUiConfirmation& Confirmation, EAcUiClaim Claim = EAcUiClaim::Confirmation)
	{
		FAcUiPayload Payload;
		Payload.Key = TEXT("Abandon");
		Payload.Id = 42;
		Confirmation.Ask(FText::FromString(TEXT("Abandon the test contract? You lose its progress.")),
			FText::FromString(TEXT("Abandon")), EAcUiButtonRole::Destructive, Payload, Claim);
	}

	/** The Escape order the window manager derives now. */
	TArray<FAcUiEscapeStep> EscapePlan(const UAcUiWindowManager& WindowManager)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager.DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager.DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		return Steps;
	}

	/**
	 * One Escape through the window steps, as HandleEscape walks them: the label of the step that
	 * consumed it, "SystemMenu(opened)" when it reached the end or a blocked close asked for the
	 * System Menu, or "" when a non-window step came first.
	 */
	FString PressEscape(UAcUiWindowManager& WindowManager)
	{
		for (const FAcUiEscapeStep& Step : EscapePlan(WindowManager))
		{
			if (Step.Kind == EAcUiEscapeStepKind::OpenSystemMenu)
			{
				return AcUiEscape::DescribeStep(Step);
			}
			UObject* Consumer = nullptr;
			bool bOpenSystemMenu = false;
			if (WindowManager.RunEscapeWindowStep(Step, Consumer, &bOpenSystemMenu))
			{
				return bOpenSystemMenu ? FString(TEXT("SystemMenu(opened)")) : AcUiEscape::DescribeStep(Step);
			}
		}
		return FString();
	}

	FString Labels(const TArray<FAcUiEscapeStep>& Steps)
	{
		TArray<FString> Each;
		for (const FAcUiEscapeStep& Step : Steps)
		{
			Each.Add(AcUiEscape::DescribeStep(Step));
		}
		return FString::Join(Each, TEXT(" | "));
	}

	bool HasFocus(const UWidget& Widget)
	{
		const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget();
		return Slate.IsValid() && FSlateApplication::Get().GetKeyboardFocusedWidget() == Slate;
	}
}

// A question claims the keyboard for its prompt: Enter answers yes, Space still reaches the game,
// and Escape answers no before anything else, leaving the window open.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationClaimTest,
	"Mattekar.UI.Kit.Confirmation.ClaimEnterConfirmsEscapeDismisses",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationClaimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->SetKeyboardClaimStateOverride(true, false);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		WindowManager->ReleaseKeyboard(Magic);
		Magic->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* Confirmation = AddConfirmation(*Magic, Confirmed, Dismissed);
	FFocusHost Host(Viewport);

	Ask(*Confirmation);
	TestTrue(TEXT("the question is asked"), Confirmation->IsPending());
	TestTrue(TEXT("and claims the keyboard for its prompt"), WindowManager->GetKeyboardClaimOwner() == Magic &&
		WindowManager->GetKeyboardClaimScope() == Confirmation->GetFocusScope());
	TestTrue(TEXT("which takes keyboard focus"), HasFocus(*Confirmation->GetFocusScope()));
	TestFalse(TEXT("Space is not the prompt's: it reaches the game"), Press(EKeys::SpaceBar));
	TestTrue(TEXT("and answers nothing"), Confirmation->IsPending() && Confirmed == 0 && Dismissed == 0);
	TestTrue(TEXT("Enter is the prompt's"), Press(EKeys::Enter));
	TestTrue(TEXT("and answers yes"), Confirmed == 1 && Dismissed == 0 && !Confirmation->IsPending());
	TestNull(TEXT("the answer gives the keyboard back"), WindowManager->GetKeyboardClaimOwner());

	Ask(*Confirmation);
	const TArray<FAcUiEscapeStep> Steps = EscapePlan(*WindowManager);
	TestTrue(TEXT("Escape reaches the prompt first (step 4a)"), Steps.Num() > 0 &&
		Steps[0].Kind == EAcUiEscapeStepKind::ClaimDismiss && Steps[0].Id == Magic->GetHudPanelId());
	TestEqual(TEXT("and answers it no"), PressEscape(*WindowManager), FString(TEXT("Magic (confirmation)")));
	TestTrue(TEXT("dismissed once"), Dismissed == 1 && Confirmed == 1 && !Confirmation->IsPending());
	TestNull(TEXT("with the keyboard given back"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("and the window still open"), Magic->IsMagicOpen());
	return true;
}

// A question asked while the player types waits for the typing to end; answered first, it never
// takes the keyboard afterwards.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationTypingTest,
	"Mattekar.UI.Kit.Confirmation.RefusedWhileTypingRetries",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationTypingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->SetKeyboardClaimStateOverride(true, false);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Journal))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		WindowManager->ReleaseKeyboard(Magic);
		Magic->RemoveFromParent();
		Journal->RemoveFromParent();
	};
	WindowManager->Present(Journal);
	WindowManager->Present(Magic);
	Journal->SetJournalOpen(true);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* Confirmation = AddConfirmation(*Magic, Confirmed, Dismissed);
	UEditableTextBox* Typing = Journal->WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass());
	Cast<UPanelWidget>(Journal->GetRootWidget())->AddChild(Typing);
	FFocusHost Host(Viewport);

	Typing->SetKeyboardFocus();
	if (!TestTrue(TEXT("the player is typing"), Typing->HasKeyboardFocus()))
	{
		return false;
	}
	Ask(*Confirmation);
	TestNull(TEXT("a question asked while the player types does not take the keyboard"),
		WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("its claim waits"), WindowManager->GetKeyboardClaimRequestScope(Magic) == Confirmation->GetFocusScope());
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestTrue(TEXT("once the typing ends it is granted"), WindowManager->RetryKeyboardClaimRequestInState(true, false));
	TestTrue(TEXT("to the prompt"), HasFocus(*Confirmation->GetFocusScope()));
	Press(EKeys::Enter);
	TestTrue(TEXT("whose Enter answers yes"), Confirmed == 1 && !Confirmation->IsPending());

	Typing->SetKeyboardFocus();
	Ask(*Confirmation);
	Confirmation->GetCancelButton()->OnClicked.Broadcast();
	TestTrue(TEXT("answered by a click while it waits"), Dismissed == 1 && !Confirmation->IsPending());
	TestNull(TEXT("its waiting claim is dropped"), WindowManager->GetKeyboardClaimRequestScope(Magic));
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestFalse(TEXT("so the typing ending grants nothing"), WindowManager->RetryKeyboardClaimRequestInState(true, false));
	TestNull(TEXT("and no claim is held"), WindowManager->GetKeyboardClaimOwner());
	return true;
}

// Two questions in one window: answering the one that holds the claim leaves the other's waiting
// claim alone (it was asked while a shell was open, which keeps the first claim held).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationSiblingTest,
	"Mattekar.UI.Kit.Confirmation.AnswerReleasesOnlyItsOwnClaim",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationSiblingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->SetKeyboardClaimStateOverride(true, false);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		WindowManager->ReleaseKeyboard(Magic);
		Magic->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* First = AddConfirmation(*Magic, Confirmed, Dismissed);
	UAcUiConfirmation* Second = Magic->WidgetTree->ConstructWidget<UAcUiConfirmation>(
		UAcUiConfirmation::StaticClass(), TEXT("TestSecondPrompt"));
	Cast<UPanelWidget>(Magic->GetRootWidget())->AddChild(Second);

	Ask(*First);
	TestTrue(TEXT("the first question holds the claim"), WindowManager->GetKeyboardClaimScope() == First->GetFocusScope());
	WindowManager->SetKeyboardClaimStateOverride(true, true);
	Ask(*Second);
	TestTrue(TEXT("the second, asked while a shell is open, waits"),
		WindowManager->GetKeyboardClaimRequestScope(Magic) == Second->GetFocusScope());
	First->Dismiss();
	TestNull(TEXT("answering the first ends its claim"), WindowManager->GetKeyboardClaimScope());
	TestTrue(TEXT("and leaves the second's request waiting"),
		WindowManager->GetKeyboardClaimRequestScope(Magic) == Second->GetFocusScope());
	TestTrue(TEXT("which is granted once the shell closes"), WindowManager->RetryKeyboardClaimRequestInState(true, false) &&
		WindowManager->GetKeyboardClaimScope() == Second->GetFocusScope());
	return true;
}

// A question asked with no claim leaves the keyboard alone: Enter is not its, and Escape still
// answers it no before its window closes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationNoClaimTest,
	"Mattekar.UI.Kit.Confirmation.NoClaimFormNeverTakesEnter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationNoClaimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the key checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->SetKeyboardClaimStateOverride(true, false);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* Confirmation = AddConfirmation(*Magic, Confirmed, Dismissed);
	FFocusHost Host(Viewport);

	Ask(*Confirmation, EAcUiClaim::None);
	TestTrue(TEXT("the question is asked"), Confirmation->IsPending());
	TestTrue(TEXT("with no claim, held or waiting"), WindowManager->GetKeyboardClaimOwner() == nullptr &&
		WindowManager->GetKeyboardClaimRequestScope(Magic) == nullptr);
	TestFalse(TEXT("the prompt has no keyboard focus"), HasFocus(*Confirmation->GetFocusScope()));
	Press(EKeys::Enter);
	TestTrue(TEXT("so Enter answers nothing"), Confirmed == 0 && Confirmation->IsPending());
	TestEqual(TEXT("Escape answers it no as the window's own dismissal"), PressEscape(*WindowManager),
		FString(TEXT("Magic (dismiss)")));
	TestTrue(TEXT("dismissed, and the window still open"), Dismissed == 1 && Magic->IsMagicOpen());
	return true;
}

// The prompt's parts: its buttons never take keyboard focus, tooling reaches them by name, and
// its plate and question hold the kit's legibility bar in both contrast variants.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationPartsTest,
	"Mattekar.UI.Kit.Confirmation.ButtonsNotFocusable",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationPartsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* Confirmation = AddConfirmation(*Magic, Confirmed, Dismissed);
	Ask(*Confirmation);
	for (UAcUiButton* Button : {Confirmation->GetConfirmButton(), Confirmation->GetCancelButton()})
	{
		const TSharedPtr<SWidget> Slate = Button != nullptr ? Button->GetCachedWidget() : nullptr;
		TestTrue(FString::Printf(TEXT("%s takes no keyboard focus"), Button ? *Button->GetName() : TEXT("a button")),
			Slate.IsValid() && !Slate->SupportsKeyboardFocus());
	}
	TestTrue(TEXT("Confirm carries the question's label and role"),
		Confirmation->GetConfirmButton()->GetLabel().ToString() == TEXT("Abandon") &&
		Confirmation->GetConfirmButton()->GetRole() == EAcUiButtonRole::Destructive);
	TestTrue(TEXT("tooling reaches the buttons through the confirmation"),
		AcUiKitChrome::Resolve(*Magic->WidgetTree, Magic->GetWindowFrame(), TEXT("TestPrompt/Confirm")) ==
			Confirmation->GetConfirmButton() &&
		AcUiKitChrome::Resolve(*Magic->WidgetTree, Magic->GetWindowFrame(), TEXT("TestPrompt/Cancel")) ==
			Confirmation->GetCancelButton());
	TestTrue(TEXT("a confirmation is never taken for the window's frame"),
		Magic->GetWindowFrame() != nullptr && Magic->GetWindowFrame()->GetClass() != UAcUiConfirmation::StaticClass());

	using namespace AcUiContrastTest;
	const TOptional<bool> PriorOverride = AcUiPresentation::GetHighContrastOverride();
	ON_SCOPE_EXIT { AcUiPresentation::SetHighContrastOverride(PriorOverride); };
	const TSharedRef<const FAcUiResolvedTheme> Theme = AcUiTheme::GetShared();
	for (const bool bHighContrast : {false, true})
	{
		AcUiPresentation::SetHighContrastOverride(bHighContrast);
		const TCHAR* Variant = VariantName(bHighContrast);
		const FSrgb Panel = Over(FSrgb(), Theme->Get(TEXT("color.panel"), bHighContrast));
		const AcUiKitStyle::FConfirmationPaint Paint = AcUiKitStyle::ResolveConfirmation(bHighContrast);
		const FSrgb Plate = Over(Panel, Paint.Plate);
		const double Edge = Contrast(Over(Panel, Paint.Edge), Panel);
		const double Question = Contrast(Over(Plate, Paint.Question), Plate);
		TestTrue(FString::Printf(TEXT("%s: the prompt's edge stands %.2f:1 from the panel (3:1)"), Variant, Edge),
			Edge >= 3.0);
		TestTrue(FString::Printf(TEXT("%s: its question reads %.2f:1 on its plate (4.5:1)"), Variant, Question),
			Question >= 4.5);
	}
	return true;
}

// Closing a window answers its pending question no and gives the keyboard back; it does not greet
// the window's reopening.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerCloseDismissesTest,
	"Mattekar.UI.WindowManager.CloseDismissesPendingConfirmation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerCloseDismissesTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->SetKeyboardClaimStateOverride(true, false);
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestNotNull(TEXT("the window is created"), Magic))
	{
		return false;
	}
	ON_SCOPE_EXIT { Magic->RemoveFromParent(); };
	WindowManager->Present(Magic);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* Confirmation = AddConfirmation(*Magic, Confirmed, Dismissed);
	Ask(*Confirmation);
	TestTrue(TEXT("the question claims the keyboard"), WindowManager->GetKeyboardClaimOwner() == Magic);
	Magic->SetMagicOpen(false);
	TestTrue(TEXT("closing the window answers it no"), Dismissed == 1 && Confirmed == 0 && !Confirmation->IsPending());
	TestNull(TEXT("and ends its claim"), WindowManager->GetKeyboardClaimOwner());
	Magic->SetMagicOpen(true);
	TestFalse(TEXT("reopened, the window asks nothing"), Confirmation->IsPending());
	return true;
}

// A window's Escape answers its question no before the window closes, even once its claim ended
// automatically (the player pressed another window); a window with nothing of its own to dismiss
// closes on the same Escape.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiWindowManagerDismissFirstTest,
	"Mattekar.UI.WindowManager.EscapeDismissesKitConfirmationFirst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiWindowManagerDismissFirstTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	using namespace AcUiKitConfirmationTests;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	WindowManager->SetKeyboardClaimStateOverride(true, false);
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Journal))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Journal->RemoveFromParent();
	};
	int32 JournalCloses = 0;
	FAcUiWindowHooks Hooks;
	Hooks.Close = [Journal, &JournalCloses](FAcUiControlOutcome& Outcome)
	{
		++JournalCloses;
		Journal->SetJournalOpen(false);
		Outcome.Via = TEXT("test");
		return true;
	};
	WindowManager->RegisterWindowHooks(TEXT("Journal"), MoveTemp(Hooks));
	WindowManager->Present(Journal);
	WindowManager->Present(Magic);
	Journal->SetJournalOpen(true);
	Magic->SetMagicOpen(true);
	int32 Confirmed = 0;
	int32 Dismissed = 0;
	UAcUiConfirmation* Confirmation = AddConfirmation(*Journal, Confirmed, Dismissed);

	// The question in the window below: its claim raises it, then a press on Magic ends the claim.
	Ask(*Confirmation);
	TestTrue(TEXT("the claim brings Journal to the front"), WindowManager->GetStackIndex(Journal) == 1);
	WindowManager->NotifyPointerDown(*Magic, FVector2D(-100.0, -100.0));
	TestNull(TEXT("a press on another window ends the claim"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("and leaves the question asked"), Confirmation->IsPending());
	TestEqual(TEXT("Journal answers its question before it closes"), Labels(EscapePlan(*WindowManager)),
		FString(TEXT("Journal (dismiss) | Journal (close) | Magic (dismiss) | SystemMenu(opened)")));
	TestEqual(TEXT("so Escape dismisses the question"), PressEscape(*WindowManager), FString(TEXT("Journal (dismiss)")));
	TestTrue(TEXT("and Journal stays open"), Dismissed == 1 && Journal->IsJournalOpen() && JournalCloses == 0);

	// A dismissal that declines (the question was answered by a click since) falls to the close.
	Ask(*Confirmation);
	const TArray<FAcUiEscapeStep> Steps = EscapePlan(*WindowManager);
	Confirmation->GetCancelButton()->OnClicked.Broadcast();
	UObject* Consumer = nullptr;
	TestFalse(TEXT("with nothing left to dismiss, Journal's dismissal declines"),
		Steps.Num() > 1 && Steps[1].Kind == EAcUiEscapeStepKind::WindowDismiss &&
		WindowManager->RunEscapeWindowStep(Steps[1], Consumer));
	TestTrue(TEXT("and the same Escape reaches its Close hook"),
		Steps.Num() > 2 && Steps[2].Kind == EAcUiEscapeStepKind::WindowClose &&
		WindowManager->RunEscapeWindowStep(Steps[2], Consumer) && JournalCloses == 1 && !Journal->IsJournalOpen());
	return true;
}

// P3-14: a question can ask for a quantity. Its stepper sits in the prompt between the question and
// the buttons, runs over the range asked, and the answer's handler reads what the player chose; a
// plain question hides it again. Tooling reaches it as <Confirmation>/Quantity.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationQuantityTest,
	"Mattekar.UI.Kit.Confirmation.AskQuantity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationQuantityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UAcUiConfirmation* Prompt = NewObject<UAcUiConfirmation>(GetTransientPackage(), TEXT("TestDropPrompt"));
	Prompt->TakeWidget();
	int32 Answered = -1;
	Prompt->OnPayloadConfirmed().AddLambda([&Answered](UAcUiConfirmation& Question, const FAcUiPayload&)
	{
		Answered = Question.GetQuantity();
	});
	Prompt->AskQuantity(FText::FromString(TEXT("Drop how many Pyreals?")), FText::FromString(TEXT("Drop")), 1, 40, 20,
		FText::FromString(TEXT("quantity")), EAcUiButtonRole::Primary, FAcUiPayload(), EAcUiClaim::None);
	UAcUiStepper* Stepper = Prompt->GetQuantityStepper();
	if (!TestTrue(TEXT("it asks with a quantity"), Prompt->IsPending() && Prompt->IsAskingQuantity() && Stepper != nullptr))
	{
		return false;
	}
	TestTrue(TEXT("its stepper shows"), Stepper->IsVisible());
	TestTrue(TEXT("over the range asked"), Stepper->GetMinimum() == 1 && Stepper->GetMaximum() == 40);
	TestEqual(TEXT("from the value asked"), Prompt->GetQuantity(), 20);
	Stepper->Step(100);
	TestEqual(TEXT("clamped to the stack"), Prompt->GetQuantity(), 40);
	TestTrue(TEXT("tooling reaches it as the prompt's Quantity"), Prompt->FindKitControl(TEXT("Quantity")) == Stepper);
	Prompt->Confirm();
	TestEqual(TEXT("the answer's handler reads the chosen quantity"), Answered, 40);
	Prompt->Ask(FText::FromString(TEXT("Drop the Healing Kit?")), FText::FromString(TEXT("Drop")),
		EAcUiButtonRole::Primary, FAcUiPayload(), EAcUiClaim::None);
	TestFalse(TEXT("a plain question asks no quantity"), Prompt->IsAskingQuantity());
	TestFalse(TEXT("and hides the stepper"), Stepper->IsVisible());
	TestEqual(TEXT("so it reads none"), Prompt->GetQuantity(), 0);
	Prompt->Dismiss();
	return true;
}

// A confirmation taken out of its panel and added back while its Slate tree is still held (a window
// rebuilding its content from inside the prompt's own Confirm click, as the Character sheet does when
// abandoning is refused at once) still asks in place of its content and puts it back (P3-22 review).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationReaddedWhileHeldTest,
	"Mattekar.UI.Kit.Confirmation.ReaddedWhileHeld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationReaddedWhileHeldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	UVerticalBox* Root = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestRoot"));
	Tree->RootWidget = Root;
	UAcUiConfirmation* Prompt = Tree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("TestPrompt"));
	Root->AddChildToVerticalBox(Prompt);
	UAcUiButton* Action = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestAction"));
	Action->SetLabel(FText::FromString(TEXT("Abandon")));
	Prompt->SetContent(Action);
	const TSharedRef<SWidget> RootSlate = Root->TakeWidget();
	ON_SCOPE_EXIT { Prompt->ReleaseSlateResources(true); };
	// Visible: the Slate widget is in the tree and neither it nor any parent up to the prompt is collapsed.
	const auto Shown = [Prompt](const TSharedPtr<SWidget>& Widget)
	{
		const TSharedPtr<SWidget> PromptSlate = Prompt->GetCachedWidget();
		for (TSharedPtr<SWidget> Walk = Widget; Walk.IsValid(); Walk = Walk->GetParentWidget())
		{
			if (Walk->GetVisibility() == EVisibility::Collapsed)
			{
				return false;
			}
			if (Walk == PromptSlate)
			{
				return true;
			}
		}
		return false;
	};
	{
		// The click's widget path holds the prompt's tree while the window takes it out and adds it back.
		const TSharedPtr<SWidget> EventPath = Prompt->GetCachedWidget();
		Root->RemoveChild(Prompt);
		Root->AddChildToVerticalBox(Prompt);
	}
	Prompt->Ask(FText::FromString(TEXT("Abandon it?")), FText::FromString(TEXT("Abandon")),
		EAcUiButtonRole::Destructive, FAcUiPayload(), EAcUiClaim::None);
	RootSlate->SlatePrepass(1.0f);
	TestFalse(TEXT("asking hides the content it wraps"), Shown(Action->GetCachedWidget()));
	TestTrue(TEXT("and shows the question"), Shown(Prompt->GetConfirmButton()->GetCachedWidget()));
	Prompt->Dismiss();
	TestTrue(TEXT("an answer puts the content back"), Shown(Action->GetCachedWidget()));
	TestFalse(TEXT("and hides the question"), Shown(Prompt->GetConfirmButton()->GetCachedWidget()));
	return true;
}

// #2205: a question asked at a scroll box's fold (the control it replaces just in view at the bottom edge)
// scrolls the box the least that shows the whole question and both answers, once laid out; an answer then
// leaves the box where it is. Painted offscreen at Text Scale 1.5, the narrow column wrapping the question
// so it is taller than the button it replaces.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationAskedAtTheFoldTest,
	"Mattekar.UI.Kit.Confirmation.AskedAtTheFoldScrollsIntoView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationAskedAtTheFoldTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted scroll checks are skipped"));
		return true;
	}
	const TOptional<float> PriorTextScale = AcUiPresentation::GetTextScaleOverride();
	AcUiPresentation::SetTextScaleOverride(1.5f);
	ON_SCOPE_EXIT { AcUiPresentation::SetTextScaleOverride(PriorTextScale); };
	const FVector2D Size(560.0, 240.0);
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	USizeBox* Root = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TestRoot"));
	Root->SetWidthOverride(static_cast<float>(Size.X));
	Root->SetHeightOverride(static_cast<float>(Size.Y));
	Tree->RootWidget = Root;
	UScrollBox* Scroll = Tree->ConstructWidget<UScrollBox>(UScrollBox::StaticClass(), TEXT("TestScroll"));
	Root->SetContent(Scroll);
	UVerticalBox* Column = Tree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("TestColumn"));
	Scroll->AddChild(Column);
	USpacer* Above = Tree->ConstructWidget<USpacer>(USpacer::StaticClass(), TEXT("TestAbove"));
	Above->SetSize(FVector2D(10.0, 500.0));
	Column->AddChildToVerticalBox(Above);
	UAcUiConfirmation* Prompt = Tree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("TestPrompt"));
	UAcUiButton* Asker = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestAsk"));
	Asker->SetLabel(FText::FromString(TEXT("Abandon")));
	Prompt->SetContent(Asker);
	Column->AddChildToVerticalBox(Prompt);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
	Window->SetContent(SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top)[Root->TakeWidget()]);
	ON_SCOPE_EXIT { Root->ReleaseSlateResources(true); };
	const TSharedRef<FHittestGrid> Grid = MakeShared<FHittestGrid>();
	// A frame: the core ticker (where the prompt brings itself into view), then a paint.
	const auto Paint = [&Window, &Grid, &Size](int32 Times)
	{
		for (int32 Each = 0; Each < Times; ++Each)
		{
			FTSTicker::GetCoreTicker().Tick(0.016f);
			FWidgetRenderer* Renderer = new FWidgetRenderer(true);
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Size, TF_Bilinear, true);
			Renderer->DrawWindow(Target, *Grid, Window, 1.0f, Size, 0.016f);
			FlushRenderingCommands();
			BeginCleanup(Renderer);
		}
	};
	// Whether Widget lies whole inside the scroll box's view, as last painted.
	const auto InView = [Scroll](const UWidget& Widget)
	{
		const FGeometry& View = Scroll->GetCachedGeometry();
		const FGeometry& Each = Widget.GetCachedGeometry();
		const double Top = Each.GetAbsolutePosition().Y;
		const double Bottom = Top + Each.GetAbsoluteSize().Y;
		return Each.GetLocalSize().Y > 1.0 && Top >= View.GetAbsolutePosition().Y - 0.5 &&
			Bottom <= View.GetAbsolutePosition().Y + View.GetAbsoluteSize().Y + 0.5;
	};
	Paint(2);
	// Scrolled just far enough to see the button: it sits on the bottom edge.
	Scroll->SetScrollOffset(Scroll->GetScrollOffsetOfEnd());
	Paint(2);
	const float FoldOffset = Scroll->GetScrollOffset();
	if (!TestTrue(TEXT("the button is in view at the bottom edge"), FoldOffset > 0.0f && InView(*Asker)))
	{
		return false;
	}
	Prompt->Ask(FText::FromString(TEXT("Abandon your property? Its storage and guest list go with it, and it can't be undone.")),
		FText::FromString(TEXT("Abandon")), EAcUiButtonRole::Destructive, FAcUiPayload(), EAcUiClaim::None);
	Paint(6);
	const UWidget* Question = Prompt->GetFocusScope();
	TestTrue(FString::Printf(TEXT("the question is taller than the button it replaced (%.0f, button %.0f)"),
		Question != nullptr ? Question->GetCachedGeometry().GetLocalSize().Y : 0.0,
		Asker->GetCachedGeometry().GetLocalSize().Y), Question != nullptr &&
		Question->GetCachedGeometry().GetLocalSize().Y > Asker->GetCachedGeometry().GetLocalSize().Y + 1.0);
	TestTrue(FString::Printf(TEXT("the box scrolled on (offset %.1f, was %.1f)"), Scroll->GetScrollOffset(), FoldOffset),
		Scroll->GetScrollOffset() > FoldOffset + 1.0f);
	TestTrue(TEXT("the whole question is in view"), Question != nullptr && InView(*Question));
	TestTrue(TEXT("its Abandon answer is in view"), InView(*Prompt->GetConfirmButton()));
	TestTrue(TEXT("its Keep answer is in view"), InView(*Prompt->GetCancelButton()));
	TestTrue(FString::Printf(TEXT("the offset is within the box's end (%.1f of %.1f)"), Scroll->GetScrollOffset(),
		Scroll->GetScrollOffsetOfEnd()), Scroll->GetScrollOffset() <= Scroll->GetScrollOffsetOfEnd() + 0.5f);
	return true;
}

// #2313: SetCancelLabel may be called at any time. On a prompt that was asked, answered and painted, a label set
// right before the next Ask still paints that question and both labels: the painted Slate text, not only the
// confirmation's properties, and the question is laid out with room (not measured empty while collapsed).
// A behaviour check of that contract, not a reproduction: the blank prompt #2313 saw in PIE never reproduced
// here or live (the old code passes this too), so it guards the sequence, not the original cause.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKitConfirmationCancelLabelBeforeAskTest,
	"Mattekar.UI.Kit.Confirmation.CancelLabelBeforeAskPaintsPrompt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKitConfirmationCancelLabelBeforeAskTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FApp::CanEverRender())
	{
		AddWarning(TEXT("No renderer: the painted prompt checks are skipped"));
		return true;
	}
	const FVector2D Size(720.0, 120.0);
	UWidgetTree* Tree = NewObject<UWidgetTree>(GetTransientPackage());
	USizeBox* Root = Tree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("TestRoot"));
	Root->SetWidthOverride(static_cast<float>(Size.X));
	Tree->RootWidget = Root;
	UAcUiConfirmation* Prompt = Tree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(),
		TEXT("TestPrompt"));
	UAcUiButton* Asker = Tree->ConstructWidget<UAcUiButton>(UAcUiButton::StaticClass(), TEXT("TestAsk"));
	Asker->SetLabel(FText::FromString(TEXT("Copy Layout From")));
	Prompt->SetContent(Asker);
	Root->SetContent(Prompt);
	const TSharedRef<SVirtualWindow> Window = SNew(SVirtualWindow).Size(Size);
	Window->SetContent(SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top)[Root->TakeWidget()]);
	ON_SCOPE_EXIT { Root->ReleaseSlateResources(true); };
	const TSharedRef<FHittestGrid> Grid = MakeShared<FHittestGrid>();
	const auto Paint = [&Window, &Grid, &Size](int32 Times)
	{
		for (int32 Each = 0; Each < Times; ++Each)
		{
			FTSTicker::GetCoreTicker().Tick(0.016f);
			FWidgetRenderer* Renderer = new FWidgetRenderer(true);
			UTextureRenderTarget2D* Target = FWidgetRenderer::CreateTargetFor(Size, TF_Bilinear, true);
			Renderer->DrawWindow(Target, *Grid, Window, 1.0f, Size, 0.016f);
			FlushRenderingCommands();
			BeginCleanup(Renderer);
		}
	};
	// The painted text of a text block, and its laid-out width.
	const auto Painted = [](const UTextBlock* Text, double& OutWidth)
	{
		const TSharedPtr<STextBlock> Slate = Text != nullptr ? StaticCastSharedPtr<STextBlock>(Text->GetCachedWidget())
			: nullptr;
		OutWidth = Text != nullptr ? Text->GetCachedGeometry().GetLocalSize().X : 0.0;
		return Slate.IsValid() ? Slate->GetText().ToString() : FString();
	};
	// Asked, answered and painted once, so the prompt is built and has painted collapsed.
	Paint(2);
	Prompt->Ask(FText::FromString(TEXT("Save this layout?")), FText::FromString(TEXT("Save")), EAcUiButtonRole::Primary,
		FAcUiPayload(), EAcUiClaim::None);
	Paint(2);
	Prompt->Dismiss();
	Paint(2);

	Prompt->SetCancelLabel(FText::FromString(TEXT("Keep")));
	const FString Question(TEXT("Replace this character's layout with a copy of Ander's?"));
	Prompt->Ask(FText::FromString(Question), FText::FromString(TEXT("Copy")), EAcUiButtonRole::Destructive,
		FAcUiPayload(), EAcUiClaim::None);
	Paint(2);
	const UTextBlock* QuestionText = nullptr;
	Prompt->ForEachKitControl([&QuestionText](UWidget& Control)
	{
		QuestionText = QuestionText != nullptr ? QuestionText : Cast<UTextBlock>(&Control);
	});
	double QuestionWidth = 0.0;
	double ConfirmWidth = 0.0;
	double CancelWidth = 0.0;
	const FString ShownQuestion = Painted(QuestionText, QuestionWidth);
	const FString ShownConfirm = Painted(Prompt->GetConfirmButton() ? Prompt->GetConfirmButton()->GetLabelText() : nullptr,
		ConfirmWidth);
	const FString ShownCancel = Painted(Prompt->GetCancelButton() ? Prompt->GetCancelButton()->GetLabelText() : nullptr,
		CancelWidth);
	TestEqual(TEXT("the painted question is the one asked"), ShownQuestion, Question);
	TestTrue(FString::Printf(TEXT("and it is laid out with room (%.0f wide)"), QuestionWidth), QuestionWidth > 100.0);
	TestEqual(TEXT("the painted yes is the one asked"), ShownConfirm, FString(TEXT("Copy")));
	TestEqual(TEXT("the painted no is the label set before it"), ShownCancel, FString(TEXT("Keep")));
	TestTrue(TEXT("both answers are laid out"), ConfirmWidth > 1.0 && CancelWidth > 1.0);

	// While it asks, a new label paints at once, and the question stays.
	Prompt->SetCancelLabel(FText::GetEmpty());
	Paint(1);
	TestEqual(TEXT("an empty label paints the default"), Painted(Prompt->GetCancelButton()->GetLabelText(), CancelWidth),
		FString(TEXT("Cancel")));
	TestEqual(TEXT("and the question is untouched"), Painted(QuestionText, QuestionWidth), Question);
	// A label set before the prompt is ever built is the one its first question shows.
	UAcUiConfirmation* Fresh = Tree->ConstructWidget<UAcUiConfirmation>(UAcUiConfirmation::StaticClass(), TEXT("TestFresh"));
	Fresh->SetCancelLabel(FText::FromString(TEXT("Keep")));
	Fresh->Ask(FText::FromString(TEXT("Drop it?")), FText::FromString(TEXT("Drop")), EAcUiButtonRole::Primary,
		FAcUiPayload(), EAcUiClaim::None);
	TestTrue(TEXT("an unbuilt prompt keeps the label for its question"), Fresh->GetCancelButton() != nullptr &&
		Fresh->GetCancelButton()->GetLabelText() != nullptr &&
		Fresh->GetCancelButton()->GetLabelText()->GetText().ToString() == TEXT("Keep"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
