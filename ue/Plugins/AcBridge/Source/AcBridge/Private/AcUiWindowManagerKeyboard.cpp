#include "AcUiWindowManager.h"

#include "AcBridgeInput.h"
#include "AcBugSnapshot.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcConfirmationFocusScope.h"
#include "AcHudPanel.h"
#include "AcPresentationFrame.h"
#include "AcRetailOptionsDomain.h"
#include "AcRetailUiDomain.h"
#include "AcScreenshot.h"
#include "AcUiFocusPolicy.h"
#include "MattekarSettingsSubsystem.h"

#include "Engine/GameInstance.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"

/**
 * ADR 0046 section 6: window keyboard claims. By default no window holds the keyboard. A
 * pending confirmation claims it for a focusable container around its prompt
 * (UAcConfirmationFocusScope) unless the player is typing, and the claim ends explicitly (the
 * owner confirms, cancels or closes: focus returns to the game) or automatically (the window
 * hides, ShowHUD turns off, a press lands on another panel, or focus leaves the scope for
 * anything but a shell: the record is cleared and focus is left alone). A request refused for
 * a passing reason (the player is typing, a shell is open, ShowHUD is off) stays pending and
 * is granted from the Slate pre-tick once that clears, unless the player presses another
 * window first; a claim that ended is never requested again. Also the ui.window_search action, which focuses a window's search field.
 */

static const TCHAR* DescribeKeyboardClaimRefusal(EAcUiKeyboardClaimRefusal Refusal)
{
	switch (Refusal)
	{
	case EAcUiKeyboardClaimRefusal::None: return TEXT("granted");
	case EAcUiKeyboardClaimRefusal::NoScope: return TEXT("no scope inside the window");
	case EAcUiKeyboardClaimRefusal::NotOpen: return TEXT("window not open");
	case EAcUiKeyboardClaimRefusal::NotShown: return TEXT("window hidden by ShowHUD");
	case EAcUiKeyboardClaimRefusal::NotInWorld: return TEXT("not in world");
	case EAcUiKeyboardClaimRefusal::ShellOpen: return TEXT("a shell is open");
	case EAcUiKeyboardClaimRefusal::TextEntryActive: return TEXT("keyboard focus is in text entry");
	}
	return TEXT("refused");
}

static FString DescribeClaimPanel(const UAcHudPanel* Panel)
{
	return Panel ? Panel->GetHudPanelId().ToString() : FString(TEXT("(gone)"));
}

/** Keyboard focus is Widget's own Slate widget or inside it. */
static bool IsKeyboardFocusInside(const UWidget& Widget)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedPtr<SWidget> Slate = Widget.GetCachedWidget();
	if (!Slate.IsValid())
	{
		return false;
	}
	FSlateApplication& App = FSlateApplication::Get();
	return App.GetKeyboardFocusedWidget() == Slate || App.HasFocusedDescendants(Slate.ToSharedRef());
}

/** Keyboard focus is in editable text anywhere (chat, a search box). */
static bool IsTextEntryFocused()
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	return Focused.IsValid() && AcUiFocusPolicy::IsTextEntryWidget(*Focused);
}

EAcUiKeyboardClaimRefusal UAcUiWindowManager::EvaluateKeyboardClaim(const FAcUiKeyboardClaimFacts& Facts)
{
	if (!Facts.bScopeInWindow)
	{
		return EAcUiKeyboardClaimRefusal::NoScope;
	}
	if (!Facts.bWindowOpen)
	{
		return EAcUiKeyboardClaimRefusal::NotOpen;
	}
	if (!Facts.bEffectivelyShown)
	{
		return EAcUiKeyboardClaimRefusal::NotShown;
	}
	if (!Facts.bInWorld)
	{
		return EAcUiKeyboardClaimRefusal::NotInWorld;
	}
	if (Facts.bShellOpen)
	{
		return EAcUiKeyboardClaimRefusal::ShellOpen;
	}
	if (Facts.bTextEntryFocused)
	{
		return EAcUiKeyboardClaimRefusal::TextEntryActive;
	}
	return EAcUiKeyboardClaimRefusal::None;
}

bool UAcUiWindowManager::IsRetriedKeyboardClaimRefusal(EAcUiKeyboardClaimRefusal Refusal)
{
	return Refusal == EAcUiKeyboardClaimRefusal::TextEntryActive || Refusal == EAcUiKeyboardClaimRefusal::ShellOpen ||
		Refusal == EAcUiKeyboardClaimRefusal::NotShown;
}

void UAcUiWindowManager::ReadKeyboardClaimState(const UAcHudPanel* Panel, bool& bOutInWorld, bool& bOutShellOpen) const
{
	if (bClaimStateOverridden)
	{
		bOutInWorld = bOverrideInWorld;
		bOutShellOpen = bOverrideShellOpen;
		return;
	}
	const UAcBridgeSubsystem* Owner = Bridge.Get();
	bOutInWorld = Owner && Owner->WasLastFrameInWorld();
	const UGameInstance* GameInstance = Panel ? Panel->GetGameInstance() : nullptr;
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	bOutShellOpen = Settings && Settings->IsSystemMenuOpen();
}

FAcUiKeyboardClaimFacts UAcUiWindowManager::GatherKeyboardClaimFacts(const UAcHudPanel* Panel,
	const UAcConfirmationFocusScope* Scope, bool bInWorld, bool bShellOpen) const
{
	FAcUiKeyboardClaimFacts Facts;
	Facts.bScopeInWindow = Panel && Scope && Scope->GetTypedOuter<UAcHudPanel>() == Panel;
	// A window only: it is stacked while it is on the viewport and visible.
	Facts.bWindowOpen = Panel && Panel->IsInViewport() && Panel->IsVisible() && GetStackIndex(Panel) != INDEX_NONE;
	Facts.bEffectivelyShown = Panel && Panel->IsEffectivelyShown();
	Facts.bInWorld = bInWorld;
	Facts.bShellOpen = bShellOpen;
	// A prompt that arrives while the player types (a server confirmation during chat) must
	// not take the keys: the rest of the line would reach gameplay and its Enter would confirm.
	Facts.bTextEntryFocused = IsTextEntryFocused();
	return Facts;
}

EAcUiKeyboardClaimRefusal UAcUiWindowManager::ClaimKeyboard(UAcHudPanel* Panel, UAcConfirmationFocusScope* Scope)
{
	bool bInWorld = false;
	bool bShellOpen = false;
	ReadKeyboardClaimState(Panel, bInWorld, bShellOpen);
	return ClaimKeyboardInState(Panel, Scope, bInWorld, bShellOpen);
}

EAcUiKeyboardClaimRefusal UAcUiWindowManager::ClaimKeyboardInState(UAcHudPanel* Panel,
	UAcConfirmationFocusScope* Scope, bool bInWorld, bool bShellOpen)
{
	const EAcUiKeyboardClaimRefusal Refusal =
		EvaluateKeyboardClaim(GatherKeyboardClaimFacts(Panel, Scope, bInWorld, bShellOpen));
	if (Refusal != EAcUiKeyboardClaimRefusal::None)
	{
		// Only a request that is kept (or granted) replaces a pending one; an outright refusal
		// leaves another window's pending request alone.
		const bool bKept = IsRetriedKeyboardClaimRefusal(Refusal);
		if (bKept)
		{
			// Quietly when the pending request is the same window's.
			DropKeyboardClaimRequest(bClaimRequestPending && RequestPanel.Get() != Panel
				? TEXT("replaced by a newer request") : nullptr);
			RequestPanel = Panel;
			RequestScope = Scope;
			bClaimRequestPending = true;
		}
		UE_LOG(LogAcUi, Log, TEXT("Keyboard claim by %s refused: %s%s"), *DescribeClaimPanel(Panel),
			DescribeKeyboardClaimRefusal(Refusal), bKept ? TEXT(" (pending until that clears)") : TEXT(""));
		return Refusal;
	}
	GrantKeyboardClaim(*Panel, *Scope, TEXT("confirmation"));
	return EAcUiKeyboardClaimRefusal::None;
}

void UAcUiWindowManager::GrantKeyboardClaim(UAcHudPanel& Panel, UAcConfirmationFocusScope& Scope, const TCHAR* How)
{
	DropKeyboardClaimRequest(nullptr);
	if (bKeyboardClaimed && ClaimOwner.Get() != &Panel)
	{
		ClearKeyboardClaim(TEXT("replaced by a newer claim"));
	}
	ClaimOwner = &Panel;
	ClaimScope = &Scope;
	bKeyboardClaimed = true;
	if (!ClaimFocusChangingHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		ClaimFocusChangingHandle = FSlateApplication::Get().OnFocusChanging().AddUObject(
			this, &UAcUiWindowManager::HandleClaimFocusChanging);
	}
	UE_LOG(LogAcUi, Log, TEXT("Keyboard claimed by %s (%s)"), *DescribeClaimPanel(&Panel), How);
	// The prompt Enter confirms is never hidden under another window.
	MoveToTop(Panel);
	// The focus change this causes lands on the scope, so it keeps the claim.
	Scope.SetKeyboardFocus();
}

void UAcUiWindowManager::DropKeyboardClaimRequest(const TCHAR* Reason)
{
	if (!bClaimRequestPending)
	{
		return;
	}
	UE_CLOG(Reason != nullptr, LogAcUi, Log, TEXT("Pending keyboard claim by %s dropped (%s)"),
		*DescribeClaimPanel(RequestPanel.Get()), Reason);
	RequestPanel.Reset();
	RequestScope.Reset();
	bClaimRequestPending = false;
}

bool UAcUiWindowManager::RetryKeyboardClaimRequestInState(bool bInWorld, bool bShellOpen)
{
	if (!bClaimRequestPending)
	{
		return false;
	}
	UAcHudPanel* Panel = RequestPanel.Get();
	UAcConfirmationFocusScope* Scope = RequestScope.Get();
	if (!Panel || !Scope)
	{
		DropKeyboardClaimRequest(TEXT("owner gone"));
		return false;
	}
	// Quiet while the reason holds: this runs every frame.
	const EAcUiKeyboardClaimRefusal Refusal =
		EvaluateKeyboardClaim(GatherKeyboardClaimFacts(Panel, Scope, bInWorld, bShellOpen));
	if (Refusal == EAcUiKeyboardClaimRefusal::None)
	{
		GrantKeyboardClaim(*Panel, *Scope, TEXT("confirmation, pending request"));
		return true;
	}
	// Only the window closing or the scope leaving it ends the wait. Every other refusal is
	// waited out, NotInWorld included: the per-frame in-world read can drop out for a frame (a
	// truncated object walk in a crowd), and a real logout ends the request through the
	// prompt's release, the window closing or Deinitialize.
	if (Refusal == EAcUiKeyboardClaimRefusal::NotOpen || Refusal == EAcUiKeyboardClaimRefusal::NoScope)
	{
		DropKeyboardClaimRequest(DescribeKeyboardClaimRefusal(Refusal));
	}
	return false;
}

void UAcUiWindowManager::RetryKeyboardClaimRequest()
{
	if (!bClaimRequestPending)
	{
		return;
	}
	bool bInWorld = false;
	bool bShellOpen = false;
	ReadKeyboardClaimState(RequestPanel.Get(), bInWorld, bShellOpen);
	RetryKeyboardClaimRequestInState(bInWorld, bShellOpen);
}

void UAcUiWindowManager::NoteKeyboardClaimPress(const UAcHudPanel& Panel)
{
	if (bKeyboardClaimed && ClaimOwner.Get() != &Panel)
	{
		// Automatic: a press on another panel ends the claim; the press moves focus itself.
		ClearKeyboardClaim(TEXT("press on another panel"));
	}
	// The same deliberate move made before the grant: the request is not granted over the
	// window just pressed. A press inside the window already holding focus (the chat line the
	// player is typing in) moves nothing, so the request keeps waiting for the typing to end.
	if (bClaimRequestPending && RequestPanel.Get() != &Panel && !IsKeyboardFocusInside(Panel))
	{
		DropKeyboardClaimRequest(TEXT("press on another panel"));
	}
}

UAcConfirmationFocusScope* UAcUiWindowManager::GetKeyboardClaimRequestScope(const UAcHudPanel* Panel) const
{
	return bClaimRequestPending && Panel && RequestPanel.Get() == Panel ? RequestScope.Get() : nullptr;
}

bool UAcUiWindowManager::ReleaseKeyboard(UAcHudPanel* Panel)
{
	if (!Panel)
	{
		return false;
	}
	// The prompt ended before its request was granted: it must not be granted later.
	const bool bDroppedRequest = bClaimRequestPending && RequestPanel.Get() == Panel;
	if (bDroppedRequest)
	{
		DropKeyboardClaimRequest(TEXT("released"));
	}
	if (!bKeyboardClaimed || ClaimOwner.Get() != Panel)
	{
		return bDroppedRequest;
	}
	EndHeldKeyboardClaim(*Panel);
	return true;
}

void UAcUiWindowManager::EndHeldKeyboardClaim(UAcHudPanel& Panel)
{
	ClaimOwner.Reset();
	ClaimScope.Reset();
	bKeyboardClaimed = false;
	UE_LOG(LogAcUi, Log, TEXT("Keyboard claim by %s released"), *DescribeClaimPanel(&Panel));
	if (IsKeyboardFocusInside(Panel))
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport(EFocusCause::SetDirectly);
	}
}

bool UAcUiWindowManager::ReleaseKeyboardScope(UAcHudPanel* Panel, const UAcConfirmationFocusScope* Scope)
{
	if (Panel == nullptr || Scope == nullptr)
	{
		return false;
	}
	// Only what is this scope's: another prompt in the same window keeps its claim or its
	// request (one kept waiting while a shell is open, say).
	bool bReleased = false;
	if (bClaimRequestPending && RequestPanel.Get() == Panel && RequestScope.Get() == Scope)
	{
		DropKeyboardClaimRequest(TEXT("released"));
		bReleased = true;
	}
	if (bKeyboardClaimed && ClaimOwner.Get() == Panel && ClaimScope.Get() == Scope)
	{
		EndHeldKeyboardClaim(*Panel);
		bReleased = true;
	}
	return bReleased;
}

void UAcUiWindowManager::SetKeyboardClaimStateOverride(bool bInWorld, bool bShellOpen)
{
	bClaimStateOverridden = true;
	bOverrideInWorld = bInWorld;
	bOverrideShellOpen = bShellOpen;
}

void UAcUiWindowManager::ClearKeyboardClaimStateOverride()
{
	bClaimStateOverridden = false;
}

void UAcUiWindowManager::ClearKeyboardClaim(const TCHAR* Reason)
{
	if (!bKeyboardClaimed)
	{
		return;
	}
	const FString Id = DescribeClaimPanel(ClaimOwner.Get());
	ClaimOwner.Reset();
	ClaimScope.Reset();
	bKeyboardClaimed = false;
	UE_LOG(LogAcUi, Log, TEXT("Keyboard claim by %s cleared (%s)"), *Id, Reason);
}

void UAcUiWindowManager::ValidateKeyboardClaim()
{
	if (!bKeyboardClaimed)
	{
		return;
	}
	const UAcHudPanel* Owner = ClaimOwner.Get();
	if (!Owner || !ClaimScope.IsValid())
	{
		ClearKeyboardClaim(TEXT("owner gone"));
	}
	else if (!Owner->IsInViewport() || !Owner->IsVisible())
	{
		ClearKeyboardClaim(TEXT("window hidden"));
	}
	else if (!Owner->IsEffectivelyShown())
	{
		ClearKeyboardClaim(TEXT("ShowHUD off"));
	}
}

UAcHudPanel* UAcUiWindowManager::GetKeyboardClaimOwner() const
{
	UAcHudPanel* Owner = bKeyboardClaimed ? ClaimOwner.Get() : nullptr;
	return Owner && ClaimScope.IsValid() && Owner->IsInViewport() && Owner->IsVisible() &&
		Owner->IsEffectivelyShown() ? Owner : nullptr;
}

UAcConfirmationFocusScope* UAcUiWindowManager::GetKeyboardClaimScope() const
{
	return GetKeyboardClaimOwner() ? ClaimScope.Get() : nullptr;
}

bool UAcUiWindowManager::IsInsideKeyboardClaimScope(const TSharedPtr<SWidget>& Focused) const
{
	const UAcConfirmationFocusScope* Scope = GetKeyboardClaimScope();
	const TSharedPtr<SWidget> ScopeWidget = Scope ? Scope->GetCachedWidget() : nullptr;
	if (!Focused.IsValid() || !ScopeWidget.IsValid())
	{
		return false;
	}
	for (TSharedPtr<SWidget> Widget = Focused; Widget.IsValid(); Widget = Widget->GetParentWidget())
	{
		if (Widget == ScopeWidget)
		{
			return true;
		}
	}
	return false;
}

bool UAcUiWindowManager::KeepsKeyboardClaimOnFocus(const FWidgetPath& NewFocusedWidgetPath,
	const TSharedPtr<SWidget>& NewFocusedWidget) const
{
	const UAcConfirmationFocusScope* Scope = ClaimScope.Get();
	const TSharedPtr<SWidget> ScopeWidget = Scope ? Scope->GetCachedWidget() : nullptr;
	if (NewFocusedWidget.IsValid() && ScopeWidget.IsValid() && NewFocusedWidgetPath.ContainsWidget(ScopeWidget.Get()))
	{
		return true;
	}
	// Opening a shell does not release: the System Menu takes focus, and closing it puts focus
	// back on the scope.
	if (NewFocusedWidget.IsValid() && AcUiFocusPolicy::IsInsideShellWidget(NewFocusedWidget))
	{
		return true;
	}
	const UAcHudPanel* Owner = ClaimOwner.Get();
	const UGameInstance* GameInstance = Owner ? Owner->GetGameInstance() : nullptr;
	const UMattekarSettingsSubsystem* Settings =
		GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	return Settings && Settings->IsSystemMenuOpen();
}

void UAcUiWindowManager::HandleClaimFocusChanging(const FFocusEvent& FocusEvent,
	const FWeakWidgetPath& OldFocusedWidgetPath, const TSharedPtr<SWidget>& OldFocusedWidget,
	const FWidgetPath& NewFocusedWidgetPath, const TSharedPtr<SWidget>& NewFocusedWidget)
{
	(void)OldFocusedWidgetPath;
	(void)OldFocusedWidget;
	if (!bKeyboardClaimed || !FSlateApplication::IsInitialized() ||
		FocusEvent.GetUser() != FSlateApplication::Get().GetUserIndexForKeyboard())
	{
		return;
	}
	if (KeepsKeyboardClaimOnFocus(NewFocusedWidgetPath, NewFocusedWidget))
	{
		return;
	}
	// Record only: setting focus here would abort the user's own focus change.
	ClearKeyboardClaim(TEXT("focus moved off the prompt"));
}

UAcHudPanel* UAcUiWindowManager::FindTextEntryWindow() const
{
	if (!FSlateApplication::IsInitialized())
	{
		return nullptr;
	}
	const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
	if (!Focused.IsValid() || !AcUiFocusPolicy::IsTextEntryWidget(*Focused))
	{
		return nullptr;
	}
	UAcHudPanel* Panel = AcUiFocusPolicy::FindOwningHudPanel(Focused);
	return Panel && GetStackIndex(Panel) != INDEX_NONE && Panel->IsInViewport() && Panel->IsVisible() &&
		Panel->IsEffectivelyShown() ? Panel : nullptr;
}

//~ The ui.window_search action

int32 UAcUiWindowManager::ResolveSearchWindow(TConstArrayView<FAcUiSearchCandidate> WindowsBottomFirst)
{
	for (int32 Index = WindowsBottomFirst.Num() - 1; Index >= 0; --Index)
	{
		const FAcUiSearchCandidate& Candidate = WindowsBottomFirst[Index];
		if (Candidate.bEffectivelyShown && Candidate.bHasSearchField)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

FName UAcUiWindowManager::FocusTopmostSearchField()
{
	const TArray<UAcHudPanel*> Stack = GetStack();
	TArray<FAcUiSearchCandidate> Candidates;
	for (const UAcHudPanel* Panel : Stack)
	{
		FAcUiSearchCandidate Candidate;
		Candidate.Id = Panel->GetHudPanelId();
		Candidate.bEffectivelyShown = Panel->IsEffectivelyShown();
		// The window holding the claim is answering its prompt; its search waits.
		Candidate.bHasSearchField = Panel->HasSearchField() && Panel != GetKeyboardClaimOwner();
		Candidates.Add(Candidate);
	}
	const int32 Index = ResolveSearchWindow(Candidates);
	if (Index == INDEX_NONE)
	{
		UE_LOG(LogAcUi, Log, TEXT("ui.window_search: no open window has a search field"));
		return NAME_None;
	}
	UAcHudPanel* Panel = Stack[Index];
	if (!Panel->FocusSearchField())
	{
		UE_LOG(LogAcUi, Log, TEXT("ui.window_search: %s could not focus its search field"),
			*Panel->GetHudPanelId().ToString());
		return NAME_None;
	}
	// The window being typed into comes to the front.
	MoveToTop(*Panel);
	UE_LOG(LogAcUi, Log, TEXT("ui.window_search focused the %s search field"), *Panel->GetHudPanelId().ToString());
	return Panel->GetHudPanelId();
}

void UAcUiWindowManager::TickDomain(const FAcFrameContextV2& Ctx, float DeltaSeconds)
{
	(void)DeltaSeconds;
	TickLayoutProfile(Ctx);
	UAcBridgeSubsystem* Owner = Bridge.Get();
	UAcBridgeInput* Input = Owner ? Owner->GetInputSource() : nullptr;
	if (!Ctx.bInWorld || Input == nullptr)
	{
		return;
	}
	if (Input->ConsumeActionPressed(TEXT("ui.window_search")))
	{
		FocusTopmostSearchField();
	}
	// #3698: retail's F11 Options key opens Settings, and its screenshot key saves one. While Original View hosts retail's
	// UI it is retail's own Options window instead (#5954).
	const UAcRetailUiDomain* RetailHost = Owner->GetDomain<UAcRetailUiDomain>();
	UAcRetailOptionsDomain* RetailOptions = Owner->GetDomain<UAcRetailOptionsDomain>();
	if (RetailHost && RetailHost->IsHosting() && RetailOptions && Input->ConsumeActionPressed(TEXT("ui.options")))
	{
		RetailOptions->Toggle();
	}
	else if (Input->ConsumeActionPressed(TEXT("ui.options")))
	{
		UWorld* World = Owner->GetWorld();
		UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
		if (UMattekarSettingsSubsystem* Settings =
			GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr)
		{
			Settings->OpenSettings(NAME_None, NAME_None);
		}
	}
	if (Input->ConsumeActionPressed(TEXT("ui.screenshot")))
	{
		TakePlayerScreenshot();
	}
	if (Input->ConsumeActionPressed(TEXT("ui.bug_snapshot")))
	{
		FString Error;
		if (AcBugSnapshot::Take(*Owner, Error).IsEmpty())
		{
			UE_LOG(LogAcUi, Warning, TEXT("ui.bug_snapshot failed: %s"), *Error);
		}
	}
}

void UAcUiWindowManager::TakePlayerScreenshot()
{
	UAcBridgeSubsystem* Owner = Bridge.Get();
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(TEXT("ui"));
	if (World == nullptr || Mode == nullptr)
	{
		return;
	}
	const FString Stem = FString::Printf(TEXT("Mattekar_%s"), *FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S")));
	FString Path;
	FString Error;
	if (AcScreenshot::CaptureGameViewport(World->GetGameViewport(), *Mode, Stem, Path, Error))
	{
		UE_LOG(LogAcUi, Log, TEXT("ui.screenshot saved %s"), *Path);
	}
	else
	{
		UE_LOG(LogAcUi, Warning, TEXT("ui.screenshot failed: %s"), *Error);
	}
}
