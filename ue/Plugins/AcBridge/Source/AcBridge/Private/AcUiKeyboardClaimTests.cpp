#include "AcCharacterSheet.h"
#include "AcConfirmationFocusScope.h"
#include "AcInputActionCatalog.h"
#include "AcJournalWidget.h"
#include "AcMagicWidget.h"
#include "AcSettingsWidget.h"
#include "AcUiFocusPolicy.h"
#include "AcUiWindowManager.h"
#include "Kit/AcUiTabStrip.h"
#include "Kit/AcUiTextField.h"
#include "Kit/AcUiWindowFrame.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Blueprint/WidgetTree.h"
#include "Components/Button.h"
#include "Components/EditableTextBox.h"
#include "Components/PanelWidget.h"
#include "Framework/Application/NavigationConfig.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/Events.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/SVirtualWindow.h"

#include "AcHudLayoutTestViewport.h"
#include "AcUiModelTestAccess.h"

// ADR 0046 section 6 (P2 S10): window keyboard claims, the Escape steps they add, the Space
// rule, and the ui.window_search action. The claim tests run on a game viewport overlay the
// test owns (FHudLayoutTestViewport); the focus tests also host that overlay in a virtual
// window (no OS window, the way a widget component hosts one) so Slate can focus its widgets.

namespace
{
	/**
	 * Clears the editor's keyboard focus for the test (a claim reads where focus is: the
	 * editor's own text fields would refuse it) and puts it back when the test ends.
	 */
	struct FSavedKeyboardFocus
	{
		TWeakPtr<SWidget> PreviousFocus;

		FSavedKeyboardFocus()
		{
			if (FSlateApplication::IsInitialized())
			{
				PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
				FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
			}
		}

		~FSavedKeyboardFocus()
		{
			if (!FSlateApplication::IsInitialized())
			{
				return;
			}
			FSlateApplication& Slate = FSlateApplication::Get();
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

	/**
	 * Hosts the owned overlay in a registered virtual window so keyboard focus can reach the
	 * panels, and puts the editor's own keyboard focus back when the test ends.
	 */
	struct FKeyboardTestWindow
	{
		TSharedRef<SVirtualWindow> Window;
		FSavedKeyboardFocus SavedFocus;

		explicit FKeyboardTestWindow(const FHudLayoutTestViewport& Viewport)
			: Window(SNew(SVirtualWindow).Size(FVector2D(1920.0, 1080.0)))
		{
			Window->SetContent(Viewport.Layer);
			FSlateApplication::Get().RegisterVirtualWindow(Window);
			Prepass();
		}

		~FKeyboardTestWindow()
		{
			FSlateApplication::Get().UnregisterVirtualWindow(Window);
		}

		/** Lay the tree out again after widgets were added or shown. */
		void Prepass() const
		{
			Window->SlatePrepass(1.0f);
		}
	};

	UAcConfirmationFocusScope* AddScope(UAcHudPanel& Panel)
	{
		UAcConfirmationFocusScope* Scope =
			Panel.WidgetTree->ConstructWidget<UAcConfirmationFocusScope>(UAcConfirmationFocusScope::StaticClass());
		Cast<UPanelWidget>(Panel.GetRootWidget())->AddChild(Scope);
		return Scope;
	}

	UButton* AddButton(UAcHudPanel& Panel)
	{
		UButton* Button = Panel.WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
		Cast<UPanelWidget>(Panel.GetRootWidget())->AddChild(Button);
		return Button;
	}

	UEditableTextBox* AddTextBox(UAcHudPanel& Panel)
	{
		UEditableTextBox* Box = Panel.WidgetTree->ConstructWidget<UEditableTextBox>(UEditableTextBox::StaticClass());
		Cast<UPanelWidget>(Panel.GetRootWidget())->AddChild(Box);
		return Box;
	}

	/**
	 * The keyboard actions a key press fires under Bindings: every bound chord on Key that is the
	 * best modifier match for the held modifiers (AcInputActionCatalog::IsBestModifierMatch).
	 */
	TArray<FName> FiredActions(const FAcInputBindingSet& Bindings, const FKey& Key, const FModifierKeysState& Modifiers)
	{
		TArray<FAcInputChord> SameKey;
		for (const FAcInputBindingEntry& Entry : Bindings.Entries)
		{
			if (Entry.Device == EAcInputBindingDevice::KeyboardMouse && Entry.Chord.Key == Key)
			{
				SameKey.Add(Entry.Chord);
			}
		}
		TArray<FName> Fired;
		for (const FAcInputBindingEntry& Entry : Bindings.Entries)
		{
			if (Entry.Device == EAcInputBindingDevice::KeyboardMouse && Entry.Chord.Key == Key &&
				AcInputActionCatalog::IsBestModifierMatch(Entry.Chord, SameKey, Modifiers))
			{
				Fired.AddUnique(Entry.ActionId);
			}
		}
		return Fired;
	}

	/** Press and release plain Enter through Slate's own routing (the keyboard focus path). */
	void PressEnter()
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), Slate.GetUserIndexForKeyboard(), false, 0u, 0u);
		Slate.ProcessKeyDownEvent(Enter);
		Slate.ProcessKeyUpEvent(Enter);
	}

	bool HasSlateFocus(const UWidget& Widget)
	{
		const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget();
		return Slate.IsValid() && FSlateApplication::Get().GetKeyboardFocusedWidget() == Slate;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardClaimRuleTest,
	"Mattekar.UI.Keyboard.ClaimRule",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardClaimRuleTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FAcUiKeyboardClaimFacts Granted;
	Granted.bScopeInWindow = true;
	Granted.bWindowOpen = true;
	Granted.bEffectivelyShown = true;
	Granted.bInWorld = true;
	const auto Evaluate = [](const FAcUiKeyboardClaimFacts& Facts)
	{
		return UAcUiWindowManager::EvaluateKeyboardClaim(Facts);
	};
	TestTrue(TEXT("an open, shown window in-world with no shell may claim"),
		Evaluate(Granted) == EAcUiKeyboardClaimRefusal::None);
	FAcUiKeyboardClaimFacts Facts = Granted;
	Facts.bScopeInWindow = false;
	TestTrue(TEXT("the target must be a scope inside the window"), Evaluate(Facts) == EAcUiKeyboardClaimRefusal::NoScope);
	Facts = Granted;
	Facts.bWindowOpen = false;
	TestTrue(TEXT("a closed window may not claim"), Evaluate(Facts) == EAcUiKeyboardClaimRefusal::NotOpen);
	Facts = Granted;
	Facts.bEffectivelyShown = false;
	TestTrue(TEXT("a window ShowHUD hides may not claim"), Evaluate(Facts) == EAcUiKeyboardClaimRefusal::NotShown);
	Facts = Granted;
	Facts.bInWorld = false;
	TestTrue(TEXT("no claim out of world"), Evaluate(Facts) == EAcUiKeyboardClaimRefusal::NotInWorld);
	Facts = Granted;
	Facts.bShellOpen = true;
	TestTrue(TEXT("no claim while a shell owns the keyboard"), Evaluate(Facts) == EAcUiKeyboardClaimRefusal::ShellOpen);
	Facts = Granted;
	Facts.bTextEntryFocused = true;
	TestTrue(TEXT("no claim while the player is typing"),
		Evaluate(Facts) == EAcUiKeyboardClaimRefusal::TextEntryActive);
	return true;
}

// The claim record on real windows: refusals, the grant, Escape reaching the claim owner before
// the window on top of it, and the explicit and automatic releases.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardClaimReleaseTest,
	"Mattekar.UI.Keyboard.ClaimAndRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardClaimReleaseTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FSavedKeyboardFocus SavedFocus;
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Journal))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Journal->RemoveFromParent();
	};
	// Journal (on the kit) has nothing of its own to dismiss: Escape closes it through its Close
	// hook, as its domain's does in play.
	FAcUiWindowHooks JournalHooks;
	JournalHooks.Close = [Journal](FAcUiControlOutcome& Outcome)
	{
		Journal->SetJournalOpen(false);
		Outcome.Via = TEXT("test");
		return true;
	};
	WindowManager->RegisterWindowHooks(TEXT("Journal"), MoveTemp(JournalHooks));
	WindowManager->Present(Magic);
	WindowManager->Present(Journal);
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	UAcConfirmationFocusScope* MagicScope = AddScope(*Magic);
	UAcConfirmationFocusScope* JournalScope = AddScope(*Journal);
	int32 Cancels = 0;
	MagicScope->SetActions([]() {}, [&Cancels, WindowManager, Magic]()
	{
		++Cancels;
		WindowManager->ReleaseKeyboard(Magic);
	});

	TestTrue(TEXT("no scope is refused"),
		WindowManager->ClaimKeyboardInState(Magic, nullptr, true, false) == EAcUiKeyboardClaimRefusal::NoScope);
	TestTrue(TEXT("another window's scope is refused"),
		WindowManager->ClaimKeyboardInState(Magic, JournalScope, true, false) == EAcUiKeyboardClaimRefusal::NoScope);
	TestTrue(TEXT("out of world is refused"),
		WindowManager->ClaimKeyboardInState(Magic, MagicScope, false, false) == EAcUiKeyboardClaimRefusal::NotInWorld);
	TestTrue(TEXT("a shell open is refused"),
		WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, true) == EAcUiKeyboardClaimRefusal::ShellOpen);
	TestTrue(TEXT("the live claim reads the world: a preview world is not in-world"),
		WindowManager->ClaimKeyboard(Magic, MagicScope) == EAcUiKeyboardClaimRefusal::NotInWorld);
	TestNull(TEXT("no refused claim is recorded"), WindowManager->GetKeyboardClaimOwner());

	TestTrue(TEXT("an open window claims for its own scope"),
		WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, false) == EAcUiKeyboardClaimRefusal::None);
	TestTrue(TEXT("the claim is recorded with its scope"), WindowManager->GetKeyboardClaimOwner() == Magic &&
		WindowManager->GetKeyboardClaimScope() == MagicScope);
	TestEqual(TEXT("a granted claim brings its window to the front"), WindowManager->GetStackIndex(Magic), 1);

	// Escape 4a: with Journal opened again on top of the claim owner, its prompt is still
	// dismissed first.
	Journal->SetJournalOpen(false);
	Journal->SetJournalOpen(true);
	TestTrue(TEXT("Journal is on top again and Magic keeps the claim"), WindowManager->GetStackIndex(Journal) == 1 &&
		WindowManager->GetKeyboardClaimOwner() == Magic);
	FAcUiEscapeInputs Inputs;
	WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
	WindowManager->DescribeEscapeFocus(Inputs);
	TArray<FAcUiEscapeStep> Steps;
	AcUiEscape::BuildEscapePlan(Inputs, Steps);
	TestTrue(TEXT("Escape reaches the claim owner before the window on top"), Steps.Num() > 1 &&
		Steps[0].Kind == EAcUiEscapeStepKind::ClaimDismiss && Steps[0].Id == Magic->GetHudPanelId() &&
		Steps[1].Id == Journal->GetHudPanelId());
	UObject* Consumer = nullptr;
	TestTrue(TEXT("the claim step consumes Escape"), Steps.Num() > 0 &&
		WindowManager->RunEscapeWindowStep(Steps[0], Consumer));
	TestTrue(TEXT("by the scope's cancel, for the owner"), Cancels == 1 && Consumer == Magic);
	TestNull(TEXT("and the cancel released the claim"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("both windows are still open"), Magic->IsMagicOpen() && Journal->IsJournalOpen());

	// Explicit release: only the owner releases.
	WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, false);
	TestFalse(TEXT("another window cannot release the claim"), WindowManager->ReleaseKeyboard(Journal));
	TestTrue(TEXT("the owner releases it"), WindowManager->ReleaseKeyboard(Magic));
	TestNull(TEXT("released"), WindowManager->GetKeyboardClaimOwner());
	TestFalse(TEXT("a second release does nothing"), WindowManager->ReleaseKeyboard(Magic));

	// Automatic releases.
	WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, false);
	WindowManager->NotifyPointerDown(*Journal, FVector2D(-100.0, -100.0));
	TestNull(TEXT("a press on another panel ends the claim"), WindowManager->GetKeyboardClaimOwner());
	WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, false);
	WindowManager->NotifyPointerDown(*Magic, FVector2D(-100.0, -100.0));
	TestTrue(TEXT("a press on the owner keeps it"), WindowManager->GetKeyboardClaimOwner() == Magic);
	Magic->SetMagicOpen(false);
	TestNull(TEXT("hiding the owner ends the claim"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("a hidden window cannot claim"),
		WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, false) == EAcUiKeyboardClaimRefusal::NotOpen);
	Magic->SetMagicOpen(true);
	WindowManager->ClaimKeyboardInState(Magic, MagicScope, true, false);
	WindowManager->ClaimKeyboardInState(Journal, JournalScope, true, false);
	TestTrue(TEXT("a newer claim replaces the older one"), WindowManager->GetKeyboardClaimOwner() == Journal);
	WindowManager->ReleaseKeyboard(Journal);
	return true;
}

// Keyboard focus itself: a claim focuses its scope; an automatic release never moves focus; with
// a claim held, focusing a widget off the prompt (beside it in the same window, or in another
// panel) ends with focus on that widget (a nested focus change inside the user's own would abort
// theirs); the character sheet takes no focus.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardClaimFocusTest,
	"Mattekar.UI.Keyboard.AutomaticReleaseKeepsFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardClaimFocusTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	UAcCharacterSheetWidget* Sheet =
		CreateWidget<UAcCharacterSheetWidget>(Viewport.World, UAcCharacterSheetWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Journal && Sheet))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		WindowManager->ReleaseKeyboard(Magic);
		Magic->RemoveFromParent();
		Journal->RemoveFromParent();
		Sheet->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	WindowManager->Present(Journal);
	WindowManager->Present(Sheet);
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	UAcConfirmationFocusScope* Scope = AddScope(*Magic);
	UButton* MagicButton = AddButton(*Magic);
	UButton* JournalButton = AddButton(*Journal);
	FKeyboardTestWindow Host(Viewport);

	// The character sheet opens without taking the keyboard.
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	Sheet->SetCharacterSheetOpen(true);
	Host.Prepass();
	TestFalse(TEXT("the character sheet is not focusable"), Sheet->IsFocusable());
	TestFalse(TEXT("nor is its Slate widget"), Sheet->GetCachedWidget().IsValid() &&
		Sheet->GetCachedWidget()->SupportsKeyboardFocus());
	TestFalse(TEXT("opening the sheet takes no keyboard focus"),
		Sheet->HasKeyboardFocus() || Sheet->HasFocusedDescendants());
	Sheet->SetCharacterSheetOpen(false);

	const auto Claim = [&]()
	{
		return WindowManager->ClaimKeyboardInState(Magic, Scope, true, false) == EAcUiKeyboardClaimRefusal::None;
	};
	TestTrue(TEXT("the claim is granted"), Claim());
	if (!TestTrue(TEXT("the claim puts keyboard focus on its scope"), HasSlateFocus(*Scope)))
	{
		return false;
	}
	MagicButton->SetKeyboardFocus();
	TestNull(TEXT("focusing a control beside the prompt, in the same window, ends the claim"),
		WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("and focus stays on that control"), MagicButton->HasKeyboardFocus());

	Claim();
	JournalButton->SetKeyboardFocus();
	TestNull(TEXT("focusing another panel ends the claim"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("and focus ends on the widget the user focused"), JournalButton->HasKeyboardFocus());

	Claim();
	WindowManager->NotifyPointerDown(*Journal, FVector2D(-100.0, -100.0));
	TestNull(TEXT("a press on another panel ends the claim"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("without moving focus"), HasSlateFocus(*Scope));

	Claim();
	Magic->SetMagicOpen(false);
	TestNull(TEXT("hiding the owner ends the claim"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("without moving focus"), HasSlateFocus(*Scope));
	return true;
}

// Where the claim's keys go: Enter, routed by Slate, reaches the scope; the prompt's buttons take
// no focus; a shell opened over the prompt and closed again keeps the claim; and a prompt that
// arrives while the player types is refused, leaving focus and Enter with the text.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardClaimRoutingTest,
	"Mattekar.UI.Keyboard.ClaimFollowsFocus",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardClaimRoutingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	// A stand-in for the System Menu: the shell widget itself, hosted on the same overlay.
	UAcSettingsWidget* Shell = CreateWidget<UAcSettingsWidget>(Viewport.World, UAcSettingsWidget::StaticClass());
	if (!TestTrue(TEXT("the widgets are created"), Magic && Journal && Shell))
	{
		return false;
	}
	// The shell makes itself focusable once it has a player; the preview world has none.
	Shell->SetIsFocusable(true);
	ON_SCOPE_EXIT
	{
		WindowManager->ReleaseKeyboard(Magic);
		Magic->RemoveFromParent();
		Journal->RemoveFromParent();
		Shell->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	WindowManager->Present(Journal);
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	Shell->AddToViewport(1000);
	UAcConfirmationFocusScope* Scope = AddScope(*Magic);
	int32 Confirms = 0;
	Scope->SetActions([&Confirms]() { ++Confirms; }, []() {});
	UButton* PromptButton = Magic->WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
	Scope->SetContent(PromptButton);
	UEditableTextBox* JournalText = AddTextBox(*Journal);
	FKeyboardTestWindow Host(Viewport);

	TestTrue(TEXT("a button inside the prompt takes no keyboard focus"), PromptButton->GetCachedWidget().IsValid() &&
		!PromptButton->GetCachedWidget()->SupportsKeyboardFocus());
	const auto Claim = [&]()
	{
		return WindowManager->ClaimKeyboardInState(Magic, Scope, true, false);
	};
	TestTrue(TEXT("the claim is granted"), Claim() == EAcUiKeyboardClaimRefusal::None);
	if (!TestTrue(TEXT("the claim puts keyboard focus on its scope"), HasSlateFocus(*Scope)))
	{
		return false;
	}
	PressEnter();
	TestEqual(TEXT("Enter, routed along the focus path, reaches the scope"), Confirms, 1);

	// Opening a shell does not release, and closing it puts focus back on the scope.
	Shell->SetKeyboardFocus();
	TestTrue(TEXT("the shell takes the focus"), Shell->HasKeyboardFocus() || Shell->HasFocusedDescendants());
	TestTrue(TEXT("and the claim survives it"), WindowManager->GetKeyboardClaimOwner() == Magic);
	Scope->SetKeyboardFocus();
	TestTrue(TEXT("focus back on the scope keeps the claim"),
		HasSlateFocus(*Scope) && WindowManager->GetKeyboardClaimOwner() == Magic);
	WindowManager->ReleaseKeyboard(Magic);

	// Typing: the claim is refused, focus stays in the text, and Enter never reaches the scope.
	JournalText->SetKeyboardFocus();
	if (!TestTrue(TEXT("the text box has keyboard focus"), JournalText->HasKeyboardFocus()))
	{
		return false;
	}
	TestTrue(TEXT("a claim while the player types is refused"),
		Claim() == EAcUiKeyboardClaimRefusal::TextEntryActive);
	TestNull(TEXT("and not recorded"), WindowManager->GetKeyboardClaimOwner());
	TestTrue(TEXT("focus stays in the text box"), JournalText->HasKeyboardFocus());
	PressEnter();
	TestEqual(TEXT("Enter commits the text rather than reaching the scope"), Confirms, 1);
	return true;
}

// A prompt that arrives while the player types (a server confirmation during chat) stays pending
// and takes the keyboard once focus leaves the text; a claim the player then ends by focusing
// elsewhere is not taken again, and a pending prompt never takes it once it ends or the player
// presses another window.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardPendingClaimTest,
	"Mattekar.UI.Keyboard.PendingClaimAfterTextEntry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardPendingClaimTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the focus checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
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
	WindowManager->Present(Magic);
	WindowManager->Present(Journal);
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	UAcConfirmationFocusScope* Scope = AddScope(*Magic);
	UButton* MagicButton = AddButton(*Magic);
	UEditableTextBox* JournalText = AddTextBox(*Journal);
	FKeyboardTestWindow Host(Viewport);
	// The retry HandleSlatePreTick runs every frame (RetryKeyboardClaimRequest), here in-world with
	// no shell open rather than read from a live world.
	const auto PreTick = [WindowManager]() { return WindowManager->RetryKeyboardClaimRequestInState(true, false); };

	JournalText->SetKeyboardFocus();
	if (!TestTrue(TEXT("the text box has keyboard focus"), JournalText->HasKeyboardFocus()))
	{
		return false;
	}
	TestTrue(TEXT("a prompt while the player types is refused"),
		WindowManager->ClaimKeyboardInState(Magic, Scope, true, false) == EAcUiKeyboardClaimRefusal::TextEntryActive);
	TestTrue(TEXT("and kept pending"), WindowManager->GetKeyboardClaimRequestScope(Magic) == Scope);
	TestFalse(TEXT("the retry waits while the player types"), PreTick());
	TestTrue(TEXT("leaving focus in the text"), JournalText->HasKeyboardFocus() &&
		WindowManager->GetKeyboardClaimOwner() == nullptr);

	// Chat closes: focus leaves the text.
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestTrue(TEXT("once focus leaves the text the retry grants the claim"), PreTick());
	TestTrue(TEXT("to the prompt, which takes keyboard focus"),
		WindowManager->GetKeyboardClaimOwner() == Magic && HasSlateFocus(*Scope));
	TestNull(TEXT("the request is no longer pending"), WindowManager->GetKeyboardClaimRequestScope(Magic));

	MagicButton->SetKeyboardFocus();
	TestNull(TEXT("the player focusing elsewhere ends the claim"), WindowManager->GetKeyboardClaimOwner());
	TestFalse(TEXT("which the retry does not take again"), PreTick());
	TestTrue(TEXT("focus stays where the player put it"),
		MagicButton->HasKeyboardFocus() && WindowManager->GetKeyboardClaimOwner() == nullptr);

	// The prompt ends (answered with the mouse, or dismissed by the server) while pending.
	JournalText->SetKeyboardFocus();
	WindowManager->ClaimKeyboardInState(Magic, Scope, true, false);
	TestTrue(TEXT("the prompt ending drops its pending request"), WindowManager->ReleaseKeyboard(Magic) &&
		WindowManager->GetKeyboardClaimRequestScope(Magic) == nullptr);
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	TestFalse(TEXT("so it is not granted when typing ends"), PreTick());
	TestNull(TEXT("and no claim is held"), WindowManager->GetKeyboardClaimOwner());

	// While it waits, a frame read as out of world (a truncated object walk), another window's
	// outright refusal, or a press in the window being typed in leaves the request waiting.
	JournalText->SetKeyboardFocus();
	WindowManager->ClaimKeyboardInState(Magic, Scope, true, false);
	TestFalse(TEXT("a frame read as out of world is not granted"),
		WindowManager->RetryKeyboardClaimRequestInState(false, false));
	TestTrue(TEXT("and the request keeps waiting"), WindowManager->GetKeyboardClaimRequestScope(Magic) == Scope);
	TestTrue(TEXT("another window's claim is refused outright"),
		WindowManager->ClaimKeyboardInState(Journal, Scope, true, false) == EAcUiKeyboardClaimRefusal::NoScope);
	TestTrue(TEXT("which leaves the request waiting"), WindowManager->GetKeyboardClaimRequestScope(Magic) == Scope);
	WindowManager->NotifyPointerDown(*Journal, FVector2D(-100.0, -100.0));
	TestTrue(TEXT("as does a press in the window being typed in"),
		WindowManager->GetKeyboardClaimRequestScope(Magic) == Scope);

	// A press on another window before the grant is the player's own move, as it is after one.
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	WindowManager->NotifyPointerDown(*Journal, FVector2D(-100.0, -100.0));
	TestNull(TEXT("a press on another window drops the request"), WindowManager->GetKeyboardClaimRequestScope(Magic));
	TestFalse(TEXT("so the prompt is not raised over it later"), PreTick());
	TestNull(TEXT("and no claim is held"), WindowManager->GetKeyboardClaimOwner());
	return true;
}

// ADR 0046 section 6: Space is never Accept inside the game viewport, so it cannot press a
// focused button or confirm a prompt; Enter still is, and outside the game Space keeps the
// engine's meaning.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardSpaceTest,
	"Mattekar.UI.Keyboard.SpaceIsNotAccept",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardSpaceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FNavigationConfig Engine;
	const FKeyEvent Space(EKeys::SpaceBar, FModifierKeysState(), 0u, false, 0u, 0u);
	const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0u, false, 0u, 0u);
	const EUINavigationAction EngineSpace = Engine.GetNavigationActionFromKey(Space);
	TestTrue(TEXT("the engine maps Space to Accept"), EngineSpace == EUINavigationAction::Accept);

	AcUiFocusPolicy::FFocusState InGame;
	InGame.bInWorld = true;
	InGame.bInGameViewport = true;
	TestTrue(TEXT("in-world in the game viewport Space is not Accept"),
		AcUiFocusPolicy::ResolveNavigationAction(InGame, Space, EngineSpace) == EUINavigationAction::Invalid);
	TestTrue(TEXT("Enter still is"), AcUiFocusPolicy::ResolveNavigationAction(InGame, Enter,
		Engine.GetNavigationActionFromKey(Enter)) == EUINavigationAction::Accept);
	AcUiFocusPolicy::FFocusState PreWorld = InGame;
	PreWorld.bInWorld = false;
	TestTrue(TEXT("the pre-world screens keep Space as Accept"),
		AcUiFocusPolicy::ResolveNavigationAction(PreWorld, Space, EngineSpace) == EUINavigationAction::Accept);
	AcUiFocusPolicy::FFocusState EditorChrome;
	EditorChrome.bInWorld = true;
	TestTrue(TEXT("editor chrome around PIE keeps Space as Accept"),
		AcUiFocusPolicy::ResolveNavigationAction(EditorChrome, Space, EngineSpace) == EUINavigationAction::Accept);
	return true;
}

// The ui.window_search action: rebindable, Ctrl+F by default, and it focuses the search field of
// the topmost open window that has one (skipping the window whose prompt holds the keyboard);
// that focus is text entry, which Escape hands back with the text kept (4b).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcUiKeyboardWindowSearchTest,
	"Mattekar.UI.Keyboard.WindowSearch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcUiKeyboardWindowSearchTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(TEXT("ui.window_search"));
	if (!TestNotNull(TEXT("ui.window_search is cataloged"), Definition))
	{
		return false;
	}
	TestTrue(TEXT("it is a rebindable UI action"), Definition->bRebindable &&
		Definition->Context == EAcInputContext::Ui && Definition->bEnhancedInput);
	FAcInputBindingSet Bindings;
	Bindings.ResetToDefaults();
	const FAcInputChord* Primary = Bindings.Find(TEXT("ui.window_search"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary);
	TestTrue(TEXT("its default is Ctrl+F"), Primary && Primary->Key == EKeys::F && Primary->bControl &&
		!Primary->bShift && !Primary->bAlt && !Primary->bCommand);
	FAcInputChord CtrlG;
	CtrlG.Key = EKeys::G;
	CtrlG.bControl = true;
	FName Conflict;
	EAcInputBindingDevice ConflictDevice = EAcInputBindingDevice::KeyboardMouse;
	EAcInputBindingSlot ConflictSlot = EAcInputBindingSlot::Primary;
	FAcInputBindingSet Defaults;
	Defaults.ResetToDefaults();
	TestFalse(TEXT("the defaults have no conflict to repair"), Defaults.ValidateAndRepair());
	const FModifierKeysState CtrlDown(false, false, true, false, false, false, false, false, false);
	const FModifierKeysState NoModifiers;
	const FName SearchId(TEXT("ui.window_search"));
	const FName UseId(TEXT("world.use"));
	const TArray<FName> DefaultCtrlF = FiredActions(Defaults, EKeys::F, CtrlDown);
	TestTrue(TEXT("by default Ctrl+F fires the search and not Use"),
		DefaultCtrlF.Contains(SearchId) && !DefaultCtrlF.Contains(UseId));
	const TArray<FName> DefaultF = FiredActions(Defaults, EKeys::F, NoModifiers);
	TestTrue(TEXT("and plain F is Use, not the search"), DefaultF.Contains(UseId) && !DefaultF.Contains(SearchId));

	TestTrue(TEXT("it can be rebound"), Bindings.TryAssign(TEXT("ui.window_search"),
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingSlot::Primary, CtrlG, Conflict, ConflictDevice, ConflictSlot));
	const FAcInputChord* Rebound = Bindings.Find(TEXT("ui.window_search"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("the rebound chord is stored"), Rebound && Rebound->Equals(CtrlG));
	const FAcInputChord* Use = Bindings.Find(TEXT("world.use"), EAcInputBindingDevice::KeyboardMouse,
		EAcInputBindingSlot::Primary);
	TestTrue(TEXT("Use keeps F"), Use && Use->Key == EKeys::F && !Use->bControl);
	TestTrue(TEXT("after the rebind Ctrl+G fires the search"), FiredActions(Bindings, EKeys::G, CtrlDown).Contains(SearchId));
	const TArray<FName> ReboundCtrlF = FiredActions(Bindings, EKeys::F, CtrlDown);
	TestTrue(TEXT("and Ctrl+F no longer does; it falls back to Use"),
		!ReboundCtrlF.Contains(SearchId) && ReboundCtrlF.Contains(UseId));

	// The pure resolution: top first, only shown windows with a search field.
	const auto Candidate = [](const TCHAR* Id, bool bShown, bool bSearch)
	{
		FAcUiSearchCandidate Result;
		Result.Id = Id;
		Result.bEffectivelyShown = bShown;
		Result.bHasSearchField = bSearch;
		return Result;
	};
	TestEqual(TEXT("the topmost window with a search field"), UAcUiWindowManager::ResolveSearchWindow(
		{Candidate(TEXT("Inventory"), true, true), Candidate(TEXT("Magic"), true, true),
			Candidate(TEXT("Journal"), true, false)}), 1);
	TestEqual(TEXT("a window ShowHUD hides is skipped"), UAcUiWindowManager::ResolveSearchWindow(
		{Candidate(TEXT("Inventory"), true, true), Candidate(TEXT("Magic"), false, true)}), 0);
	TestEqual(TEXT("none without a search field"), UAcUiWindowManager::ResolveSearchWindow(
		{Candidate(TEXT("Journal"), true, false)}), INDEX_NONE);

	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("No Slate application: the live search checks are skipped"));
		return true;
	}
	FHudLayoutTestViewport Viewport;
	UAcUiWindowManager* WindowManager = NewObject<UAcUiWindowManager>();
	UAcMagicWidget* Magic = CreateWidget<UAcMagicWidget>(Viewport.World, UAcMagicWidget::StaticClass());
	UAcJournalWidget* Journal = CreateWidget<UAcJournalWidget>(Viewport.World, UAcJournalWidget::StaticClass());
	if (!TestTrue(TEXT("the windows are created"), Magic && Journal))
	{
		return false;
	}
	ON_SCOPE_EXIT
	{
		Magic->RemoveFromParent();
		Journal->RemoveFromParent();
	};
	WindowManager->Present(Magic);
	WindowManager->Present(Journal);
	// Magic shows its search while the book has spells to search (a state block stands in otherwise).
	UAcMagicDomain* MagicDomain = FAcUiModelTestAccess::MakeMagicDomain();
	FAcMagicSpellValue Learned;
	Learned.SpellId = 1;
	Learned.School = 1;
	Learned.Level = 1;
	Learned.bLearned = true;
	Learned.Name = TEXT("Test spell");
	FAcUiModelTestAccess::SetMagic(*MagicDomain->GetModel(), {Learned});
	Magic->SetMagicDomain(MagicDomain);
	TestTrue(TEXT("with no window open nothing is focused"), WindowManager->FocusTopmostSearchField().IsNone());
	Magic->SetMagicOpen(true);
	Journal->SetJournalOpen(true);
	FKeyboardTestWindow Host(Viewport);
	// Text already typed into Magic's search, which Escape must keep.
	TArray<UEditableTextBox*> MagicText;
	Magic->WidgetTree->ForEachWidget([&MagicText](UWidget* Widget)
	{
		if (UEditableTextBox* Box = Cast<UEditableTextBox>(Widget))
		{
			Box->SetText(FText::FromString(TEXT("fire")));
			MagicText.Add(Box);
		}
	});
	TestTrue(TEXT("Magic has an editable search field"), MagicText.Num() > 0);

	const auto FocusedPanel = []()
	{
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		return Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused)
			? AcUiFocusPolicy::FindOwningHudPanel(Focused) : nullptr;
	};
	TestTrue(TEXT("Journal is on top; its page-list search is focused"),
		WindowManager->FocusTopmostSearchField() == Journal->GetHudPanelId() && FocusedPanel() == Journal);

	// The window holding a claim is skipped: its prompt is being answered.
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	UAcConfirmationFocusScope* Scope = AddScope(*Magic);
	Host.Prepass();
	TestTrue(TEXT("Magic claims and comes to the front"), WindowManager->ClaimKeyboardInState(Magic, Scope, true, false) ==
		EAcUiKeyboardClaimRefusal::None && WindowManager->GetStackIndex(Magic) == 1);
	TestTrue(TEXT("the search skips the claim owner on top and focuses Journal's field"),
		WindowManager->FocusTopmostSearchField() == Journal->GetHudPanelId() && FocusedPanel() == Journal);
	TestNull(TEXT("which ends Magic's claim"), WindowManager->GetKeyboardClaimOwner());
	TestEqual(TEXT("and brings Journal to the front"), WindowManager->GetStackIndex(Journal), 1);

	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	Magic->SetMagicOpen(false);
	Magic->SetMagicOpen(true);
	TestTrue(TEXT("with Magic on top again, its search field is focused"),
		WindowManager->FocusTopmostSearchField() == Magic->GetHudPanelId() && FocusedPanel() == Magic);
	TestEqual(TEXT("and Magic stays at the front"), WindowManager->GetStackIndex(Magic), 1);

	// From Magic's Effects tab the search is still the spellbook's: Magic shows its Spellbook tab
	// first, then focuses MagicSearch (a Search-role kit field).
	FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::SetDirectly);
	Magic->SetActiveTabForVerification(1);
	Host.Prepass();
	const UAcUiTabStrip* MagicTabs = Magic->GetWindowFrame() != nullptr ? Magic->GetWindowFrame()->GetTabStrip() : nullptr;
	TestTrue(TEXT("Magic shows its Effects tab"), MagicTabs != nullptr && MagicTabs->GetSelectedIndex() == 1);
	TestTrue(TEXT("the search from the Effects tab focuses Magic's search field"),
		WindowManager->FocusTopmostSearchField() == Magic->GetHudPanelId() && FocusedPanel() == Magic);
	TestTrue(TEXT("on the Spellbook tab"), MagicTabs != nullptr && MagicTabs->GetSelectedIndex() == 0);
	const UAcUiTextField* MagicSearch = Cast<UAcUiTextField>(Magic->WidgetTree->FindWidget(TEXT("MagicSearch")));
	TestTrue(TEXT("in MagicSearch, a Search-role kit field"), MagicSearch != nullptr &&
		MagicSearch->GetRole() == EAcUiTextFieldRole::Search && MagicSearch->HasKeyboardFocus());

	// Escape 4b: text entry in a window takes Escape before any window closes. In a search with text
	// (#7288) the first Escape empties it and keeps the keyboard there; the next hands the keyboard back.
	// That a field other than a search keeps its text is Mattekar.UI.Kit.TextField's to check.
	const auto RunTextEntryEscape = [this, WindowManager, Magic](const TCHAR* What)
	{
		FAcUiEscapeInputs Inputs;
		WindowManager->DescribeEscapeWindows(Inputs.WindowsBottomFirst);
		WindowManager->DescribeEscapeFocus(Inputs);
		TArray<FAcUiEscapeStep> Steps;
		AcUiEscape::BuildEscapePlan(Inputs, Steps);
		TestTrue(*FString::Printf(TEXT("%s: Escape goes first to Magic's text entry"), What), Steps.Num() > 0 &&
			Steps[0].Kind == EAcUiEscapeStepKind::TextEntry && Steps[0].Id == Magic->GetHudPanelId() &&
			AcUiEscape::DescribeStep(Steps[0]) == TEXT("Magic text entry"));
		UObject* Consumer = nullptr;
		TestTrue(*FString::Printf(TEXT("%s: the text entry step consumes Escape"), What), Steps.Num() > 0 &&
			WindowManager->RunEscapeWindowStep(Steps[0], Consumer) && Consumer == Magic);
	};
	RunTextEntryEscape(TEXT("the first Escape"));
	TestTrue(TEXT("the first Escape empties the search"), MagicSearch != nullptr && MagicSearch->GetText().IsEmpty());
	TestTrue(TEXT("and keeps the keyboard in it"), MagicSearch != nullptr && MagicSearch->HasKeyboardFocus());
	RunTextEntryEscape(TEXT("the second Escape"));
	// Focus goes to Slate's game viewport, which this editor-only fixture does not have, so where
	// it lands is not checked here.
	TestTrue(TEXT("and the window stays open"), Magic->IsMagicOpen());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
