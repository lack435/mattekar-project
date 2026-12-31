// === AcBridgeInput: input suppression & shell chords ===
// Shell chords, modal/text/activation suppression, and Original-View exclusive
// movement for UAcBridgeInput. Split out of AcBridgeInput.cpp (verbatim).

#include "AcBridgeInput.h"
#include "AcAppFocus.h"
#include "AcBridgeInputWriter.h"
#include "AcBridgeInputLog.h"
#include "AcBridgeInputPreprocessor.h"
#include "AcInputActionCatalog.h"
#include "AcClientWindowInput.h"
#include "AcRetailWindowSurface.h"
#include "AcLegacyViewUtilities.h" // AcLegacyViewPrivate::OriginalViewToggleAction (one shared action name)
#include "MattekarCursorSubsystem.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "Slate/SGameLayerManager.h"
#include "Misc/App.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace
{
	// Holds whose client-side meaning must survive a view ownership transition.
	// Jump remains armed from physical Space-down until physical Space-up; treating
	// a transition as jump-up prematurely fires the charged jump.
	constexpr uint32 LegacyViewContinuousMovementMask =
		AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
		AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT | AC_IN_RUN | AC_IN_JUMP;

	// The console's two states we move between. NAME_Typing (the one-line variant) is
	// deliberately skipped, matching the engine's own backtick handling.
	const FName AcConsoleStateOpen(TEXT("Open"));

	// A focused Slate text editor is typing, not chording: '~' and Esc belong to the box.
	// Same shape as the overlay preprocessor's editable-text test, for the same reason --
	// there is no public "is this widget a text input" query, only the type name.
	bool IsTextEntryFocused()
	{
		if (!FSlateApplication::IsInitialized())
		{
			return false;
		}
		const TSharedPtr<SWidget> Focused = FSlateApplication::Get().GetKeyboardFocusedWidget();
		return Focused.IsValid() && Focused->GetTypeAsString().Contains(TEXT("EditableText"));
	}
}

// Shift+backtick toggles the UE console; Shift+Esc logs the character out. Both are
// handled here rather than through Enhanced Input so the chord can be CONSUMED -- the
// unmodified keys underneath them are live gameplay binds (backtick = combat mode) and
// must not also fire. Escape itself is deliberately untouched: it is reserved for the
// in-game options menu, which is why stop-PIE was moved to Ctrl+F12
// (ue/Config/DefaultEditorSettings.ini -- and NOT to Ctrl+Esc, which Windows reserves).
bool UAcBridgeInput::TryHandleShellChord(const FKeyEvent& Event)
{
	// Not bound == no local PlayerController == this is editor chrome, not our input. Ejected (#2808): the
	// keyboard is the editor camera's, and Shift+Esc there must not log the character out.
	if (!bBound || bEjectedInputBlocked)
	{
		return false;
	}
	const FKey Key = Event.GetKey();
	const FModifierKeysState& Mods = Event.GetModifierKeys();
	const bool bDeveloperConsole = AcInputActionCatalog::MatchesReservedAction(
		TEXT("shell.developer_console"), Key, Mods);
	const bool bCharacterSelect = AcInputActionCatalog::MatchesReservedAction(
		TEXT("shell.character_select"), Key, Mods);
	if (!bDeveloperConsole && !bCharacterSelect)
	{
		return false;
	}
	// A retail box with the keyboard types its keys too (#7045), whether the player's or a plugin's replayed ones.
	const bool bTextFocused = IsTextEntryFocused() || UAcRetailWindowSurface::IsFocusedKeyboardEdit();
	// Verbose because it fires on every backtick/Escape press: the one line that says why
	// a chord did or did not take, without which "nothing happened" is unattributable.
	UE_LOG(LogAcBridgeInput, Verbose,
		TEXT("shell chord: key=%s shift=%d ctrl=%d alt=%d cmd=%d text_focus=%d"),
		*Key.ToString(), Mods.IsShiftDown() ? 1 : 0, Mods.IsControlDown() ? 1 : 0,
		Mods.IsAltDown() ? 1 : 0, Mods.IsCommandDown() ? 1 : 0, bTextFocused ? 1 : 0);
	if (bTextFocused)
	{
		return false;
	}

	UConsole* Console = nullptr;
	if (const APlayerController* PC = BoundPC.Get())
	{
		if (const UWorld* W = PC->GetWorld())
		{
			if (UGameViewportClient* VC = W->GetGameViewport())
			{
				Console = VC->ViewportConsole;
			}
		}
	}
	const bool bConsoleOpen = Console != nullptr && Console->ConsoleActive();

	if (bDeveloperConsole)
	{
		if (Console == nullptr)
		{
			return false; // no console on this viewport -- don't silently eat the key
		}
		if (!bConsoleOpen)
		{
			// Opening the console runs UConsole::BeginState_Open -> FlushPlayerInput, which
			// drops Enhanced Input's key state without delivering Completed to our handlers.
			// Release first, so a W or Shift held at this instant does not stay latched in
			// ButtonMask and walk the character while the player types.
			ReleaseHeldInput();
		}
		Console->FakeGotoState(bConsoleOpen ? NAME_None : AcConsoleStateOpen);
		// The OS still emits a WM_CHAR for '~' after this key-down, and IInputProcessor has
		// no character hook to consume it. bCaptureKeyInput is exactly the engine's own
		// answer: UConsole::InputChar_Typing swallows the next character while it is set.
		Console->bCaptureKeyInput = true;
		return true;
	}

	// Shift+Esc: log out. Suppressed while the console is open -- the player is typing
	// there, and Esc alone already closes it.
	if (bConsoleOpen)
	{
		return false;
	}
	RequestLogoff();
	return true;
}

void UAcBridgeInput::PublishLegacyViewMovementInput()
{
	if (Writer == nullptr || (!Writer->IsConnected() && !Writer->EnsureOpen()))
	{
		return;
	}
	Writer->Write(AC_INPUT_ENABLED, LegacyViewMovementButtonMask ^ AC_IN_RUN,
		0.0f, AC_ATK_HEIGHT_MEDIUM);
}

void UAcBridgeInput::ReconcileLegacyViewMovementPhysicalState()
{
#if PLATFORM_WINDOWS
	TArray<FKey> ReleasedKeys;
	for (const TPair<FKey, uint32>& Pair : LegacyViewMovementBitsByKey)
	{
		const uint32 VirtualKey = AcMapKeyboardVirtualKey(Pair.Key);
		if (VirtualKey != 0u && (::GetAsyncKeyState(static_cast<int32>(VirtualKey)) & 0x8000) == 0)
		{
			ReleasedKeys.Add(Pair.Key);
		}
	}
	if (ReleasedKeys.IsEmpty()) return;
	for (const FKey& Key : ReleasedKeys)
	{
		LegacyViewReleasedKeys.Add(Key);
		LegacyViewHeldMovementKeys.Remove(Key);
		LegacyViewMovementBitsByKey.Remove(Key);
		NotifyPhysicalKeyReleased(Key);
	}
	LegacyViewMovementButtonMask = 0u;
	for (const TPair<FKey, uint32>& Pair : LegacyViewMovementBitsByKey)
	{
		LegacyViewMovementButtonMask |= Pair.Value;
	}
	UE_LOG(LogAcBridgeInput, Display,
		TEXT("Original View reconciled physical release buttons=0x%X keys=%d"),
		LegacyViewMovementButtonMask, ReleasedKeys.Num());
#endif
}

void UAcBridgeInput::SetReviewInputBlocked(bool bBlocked)
{
	if (bReviewInputBlocked == bBlocked) { return; }
	bReviewInputBlocked = bBlocked;
	if (!bBlocked) { BeginPhysicalReleaseGate(TEXT("the end of a review"), CommittedBindings); }
	ReleaseHeldInput();
	bUsePressed = bSelectPressed = bExaminePressed = false;
}

void UAcBridgeInput::SetCinematicInputBlocked(bool bBlocked)
{
	if (bCinematicInputBlocked == bBlocked) { return; }
	bCinematicInputBlocked = bBlocked;
	// Fly keys still held at the hand-back must be released before they walk the character.
	if (!bBlocked) { BeginPhysicalReleaseGate(TEXT("the end of a cinematic"), CommittedBindings); }
	// The retail client's exclusive view holds movement in a lane of its own.
	if (bBlocked) { LegacyViewFlightKeys.Append(LegacyViewHeldMovementKeys); }
	LegacyViewHeldMovementKeys.Reset();
	LegacyViewMovementBitsByKey.Reset();
	LegacyViewMovementButtonMask = 0u;
	ReleaseHeldInput();
	bUsePressed = bSelectPressed = bExaminePressed = false;
}

void UAcBridgeInput::SetAutopilotCommand(uint32 InButtons, bool bInSteer, float InHeadingDeg, uint32 InAttackHeight)
{
	bAutopilot = true;
	AutopilotButtons = InButtons;
	bAutopilotSteer = bInSteer;
	AutopilotHeadingDeg = InHeadingDeg;
	AutopilotAttackHeight = InAttackHeight;
}

void UAcBridgeInput::ClearAutopilotCommand()
{
	if (!bAutopilot) { return; }
	bAutopilot = false;
	AutopilotButtons = 0u;
	// Keys pressed while the autopilot walked must be released before they move the character.
	BeginPhysicalReleaseGate(TEXT("the end of the autopilot"), CommittedBindings);
	ReleaseHeldInput();
}

void UAcBridgeInput::SetEjectedInputBlocked(bool bBlocked)
{
	if (bEjectedInputBlocked == bBlocked) { return; }
	bEjectedInputBlocked = bBlocked;
	UE_LOG(LogAcBridgeInput, Log, TEXT("PIE viewport %s: gameplay input %s"),
		bBlocked ? TEXT("ejected") : TEXT("possessed"), bBlocked ? TEXT("stands aside") : TEXT("restored"));
	// Keys held through the hand-back (the eject key itself, a fly key) must be released before they act in the world.
	if (!bBlocked) { BeginPhysicalReleaseGate(TEXT("the viewport being possessed"), CommittedBindings); }
	ReleaseHeldInput();
	bUsePressed = bSelectPressed = bExaminePressed = false;
	ReconcileEjectedCursorLease();
}

void UAcBridgeInput::ReconcileEjectedCursorLease()
{
	// The ejected viewport's capture still asks the PIE PlayerController whether its cursor shows
	// (FSceneViewport::AcquireFocusAndCapture): only a hidden game cursor gets the editor camera's drag the
	// unbounded high-precision path, instead of a drag that stops at the screen edge. Outranks every lease.
	// Retried until the cursor subsystem is reachable (the world may not be set when the eject lands).
	if (bEjectedCursorLeaseHeld == bEjectedInputBlocked) { return; }
	if (UMattekarCursorSubsystem* Cursor = FindCursorSubsystem())
	{
		if (bEjectedInputBlocked) { Cursor->SetVisibilityLease(TEXT("input.ejected"), false, 2000); }
		else { Cursor->ClearVisibilityLease(TEXT("input.ejected")); }
		bEjectedCursorLeaseHeld = bEjectedInputBlocked;
	}
}

void UAcBridgeInput::SetModalInputBlocked(bool bBlocked)
{
	if (bModalInputBlocked == bBlocked)
	{
		return;
	}
	bModalInputBlocked = bBlocked;
	if (!bBlocked)
	{
		BeginPhysicalReleaseGate(TEXT("a modal closing"), CommittedBindings);
	}
	// Both transitions clear state. Closing never replays a key or axis held while the
	// menu was open; only a fresh post-close input event may reactivate gameplay.
	ReleaseHeldInput();
	bUsePressed = false;
	bSelectPressed = false;
	bExaminePressed = false;
}

void UAcBridgeInput::SetRetailKeyboardInputBlocked(bool bBlocked)
{
	if (bRetailKeyboardInputBlocked == bBlocked)
	{
		return;
	}
	bRetailKeyboardInputBlocked = bBlocked;
	if (!bBlocked)
	{
		BeginPhysicalReleaseGate(TEXT("the retail keyboard closing"), CommittedBindings);
	}
	ReleaseHeldInput();
	bUsePressed = bSelectPressed = bExaminePressed = false;
}

void UAcBridgeInput::SetLegacyViewInputBlocked(bool bBlocked)
{
	if (bLegacyViewInputBlocked == bBlocked)
	{
		return;
	}
	if (bBlocked)
	{
		LegacyViewHeldMovementKeys.Reset();
		LegacyViewMovementBitsByKey.Reset();
		LegacyViewMovementButtonMask = 0u;
		for (int32 Index : ActiveRuntimeBindings)
		{
			if (!RuntimeBindings.IsValidIndex(Index)) continue;
			const FRuntimeBinding& Runtime = RuntimeBindings[Index];
			if (Runtime.ActionId != AcLegacyViewPrivate::OriginalViewToggleAction &&
				(Runtime.BridgeButtonBit & LegacyViewContinuousMovementMask) != 0u)
			{
				LegacyViewHeldMovementKeys.Add(Runtime.Chord.Key);
				LegacyViewMovementBitsByKey.FindOrAdd(Runtime.Chord.Key) |=
					Runtime.BridgeButtonBit;
				LegacyViewMovementButtonMask |= Runtime.BridgeButtonBit;
			}
		}
		UE_LOG(LogAcBridgeInput, Display,
			TEXT("Original View retain entry buttons=0x%X keys=%d"),
			LegacyViewMovementButtonMask, LegacyViewHeldMovementKeys.Num());
	}
	bLegacyViewInputBlocked = bBlocked;
	if (!bBlocked)
	{
		BeginPhysicalReleaseGate(TEXT("leaving Original View"), CommittedBindings);
		// Slate consumed these releases while Original View was exclusive, so the
		// PlayerController's cached key state can still report the pre-entry hold.
		for (const FKey& Released : LegacyViewReleasedKeys)
		{
			KeysRequiringRelease.Remove(Released);
		}
		for (const FKey& Held : LegacyViewHeldMovementKeys)
		{
			KeysRequiringRelease.Remove(Held);
		}
		TSet<uint32> RestoredBits;
		for (int32 Index = 0; Index < RuntimeBindings.Num(); ++Index)
		{
			const FRuntimeBinding& Runtime = RuntimeBindings[Index];
			if (Runtime.ActionId != AcLegacyViewPrivate::OriginalViewToggleAction &&
				LegacyViewHeldMovementKeys.Contains(Runtime.Chord.Key) &&
				(Runtime.BridgeButtonBit & LegacyViewContinuousMovementMask) != 0u &&
				RuntimeBindingModifiersMatch(Index))
			{
				ActiveRuntimeBindings.Add(Index);
				LegacyViewRestoredMovementKeys.Add(Runtime.Chord.Key);
				RestoredBits.Add(Runtime.BridgeButtonBit);
			}
		}
		for (uint32 Bit : RestoredBits)
		{
			RecomputeBridgeButton(Bit);
		}
		bAwaitingPhysicalRelease = KeysRequiringRelease.Num() > 0 ||
			AnalogAxesRequiringNeutral.Num() > 0;
		UE_LOG(LogAcBridgeInput, Display,
			TEXT("Original View restore exit buttons=0x%X keys=%d gate_keys=%d gate_axes=%d"),
			ButtonMask, LegacyViewHeldMovementKeys.Num(),
			KeysRequiringRelease.Num(), AnalogAxesRequiringNeutral.Num());
		// Publish the restored semantic hold before Original View releases its
		// native lane. Waiting for the next Tick creates a visible stop/restart.
		if (!IsGameplayInputSuppressed() && Writer != nullptr &&
			(Writer->IsConnected() || Writer->EnsureOpen()))
		{
			Writer->Write(AC_INPUT_ENABLED, ButtonMask ^ AC_IN_RUN, 0.0f,
				CombatAttackHeight);
		}
		// Original View's preprocessor can receive the exit key after the app
		// regains foreground focus even when Slate has not returned keyboard focus
		// to the game viewport. Hand focus and the normal capture policy back now;
		// otherwise Enhanced Input remains silent until the player clicks the viewport again.
		if (AcAppFocus::HasInputFocus() && !bModalInputBlocked && !bTextEntryInputBlocked &&
			FSlateApplication::IsInitialized())
		{
			if (APlayerController* PC = BoundPC.Get())
			{
				ApplyCursorMode(PC);
			}
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}
	else
	{
		ReleaseHeldInput();
		// Keys already down at the ownership cut stay on the semantic lane until
		// their physical release. Native replay cannot recreate DirectInput's held
		// state reliably, while retaining the existing command has no discontinuity.
		PublishLegacyViewMovementInput();
	}
	LegacyViewReleasedKeys.Reset();
	if (!bBlocked)
	{
		LegacyViewHeldMovementKeys.Reset();
		LegacyViewMovementBitsByKey.Reset();
		LegacyViewMovementButtonMask = 0u;
	}
	bUsePressed = false;
	bSelectPressed = false;
	bExaminePressed = false;
}

bool UAcBridgeInput::NotifyLegacyViewPhysicalKey(const FKey& Key, bool bDown,
	const FModifierKeysState& Modifiers, bool bRepeat)
{
	if (!bLegacyViewInputBlocked || !Key.IsValid())
	{
		return false;
	}
	CurrentModifierKeys = Modifiers;
	if (bDown)
	{
		LegacyViewReleasedKeys.Remove(Key);
		// #4014: retail's focus is in one of its text fields, which take every key as typing.
		if (bLegacyViewClientTextMode) return false;
		if (bCinematicInputBlocked)
		{
			// The free camera is flying: only the view key goes to the client.
			const bool bViewKey = RuntimeBindings.ContainsByPredicate([this, &Key](const FRuntimeBinding& Runtime)
			{
				return Runtime.ActionId == AcLegacyViewPrivate::OriginalViewToggleAction && Runtime.Chord.Key == Key &&
					RuntimeBindingModifiersMatch(Runtime, RuntimeBindings, CurrentModifierKeys);
			});
			if (!bViewKey) { LegacyViewFlightKeys.Add(Key); }
			return !bViewKey;
		}
		// A key still down from the flight does nothing here until it is pressed again.
		if (bRepeat && LegacyViewFlightKeys.Contains(Key)) { return true; }
		LegacyViewFlightKeys.Remove(Key);
		uint32 MovementBits = 0u;
		for (int32 Index = 0; Index < RuntimeBindings.Num(); ++Index)
		{
			const FRuntimeBinding& Runtime = RuntimeBindings[Index];
			if (Runtime.ActionId != AcLegacyViewPrivate::OriginalViewToggleAction &&
				Runtime.Chord.Key == Key &&
				(Runtime.BridgeButtonBit & LegacyViewContinuousMovementMask) != 0u &&
				RuntimeBindingModifiersMatch(Index))
			{
				MovementBits |= Runtime.BridgeButtonBit;
			}
		}
		if (MovementBits == 0u) return false;
		LegacyViewHeldMovementKeys.Add(Key);
		LegacyViewMovementBitsByKey.FindOrAdd(Key) |= MovementBits;
		LegacyViewMovementButtonMask |= MovementBits;
		PublishLegacyViewMovementInput();
		return true;
	}
	const bool bWasMovement = LegacyViewMovementBitsByKey.Contains(Key);
	LegacyViewReleasedKeys.Add(Key);
	LegacyViewFlightKeys.Remove(Key);
	if (bWasMovement)
	{
		LegacyViewHeldMovementKeys.Remove(Key);
		LegacyViewMovementBitsByKey.Remove(Key);
		LegacyViewMovementButtonMask = 0u;
		for (const TPair<FKey, uint32>& Pair : LegacyViewMovementBitsByKey)
		{
			LegacyViewMovementButtonMask |= Pair.Value;
		}
		UE_LOG(LogAcBridgeInput, Display,
			TEXT("Original View movement release key=%s buttons=0x%X"),
			*Key.ToString(), LegacyViewMovementButtonMask);
		PublishLegacyViewMovementInput();
	}
	NotifyPhysicalKeyReleased(Key);
	return bWasMovement;
}

void UAcBridgeInput::SetLegacyViewClientTextMode(bool bTextMode)
{
	bLegacyViewClientTextMode = bTextMode;
	if (!bTextMode || !bLegacyViewInputBlocked)
	{
		return;
	}
	// A movement key held as focus entered the field (or held into Original View) stops here,
	// as retail stops reading it; its release then goes to the field like any other key. A
	// charged jump stays armed until Space-up: releasing it now would fire it.
	bool bReleased = false;
	for (TMap<FKey, uint32>::TIterator It = LegacyViewMovementBitsByKey.CreateIterator(); It; ++It)
	{
		const uint32 KeptBits = It->Value & AC_IN_JUMP;
		if (KeptBits == It->Value)
		{
			continue;
		}
		bReleased = true;
		if (KeptBits == 0u)
		{
			LegacyViewHeldMovementKeys.Remove(It->Key);
			It.RemoveCurrent();
		}
		else
		{
			It->Value = KeptBits;
		}
	}
	if (!bReleased)
	{
		return;
	}
	LegacyViewMovementButtonMask = 0u;
	for (const TPair<FKey, uint32>& Pair : LegacyViewMovementBitsByKey)
	{
		LegacyViewMovementButtonMask |= Pair.Value;
	}
	UE_LOG(LogAcBridgeInput, Display,
		TEXT("Original View client text field focused: movement released buttons=0x%X"),
		LegacyViewMovementButtonMask);
	PublishLegacyViewMovementInput();
}

bool UAcBridgeInput::IsGameTextEntryFocused() const
{
	if (!IsTextEntryFocused() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const APlayerController* PC = BoundPC.Get();
	const UWorld* W = PC != nullptr ? PC->GetWorld() : nullptr;
	const UGameViewportClient* Viewport = W != nullptr ? W->GetGameViewport() : nullptr;
	const TSharedPtr<IGameLayerManager> Layers =
		Viewport != nullptr ? Viewport->GetGameLayerManager() : nullptr;
	return Layers.IsValid() &&
		FSlateApplication::Get().HasFocusedDescendants(Layers->AsWidget());
}

void UAcBridgeInput::NotifyApplicationActivationChanged(bool bActive)
{
	bApplicationInactive = !bActive;
	UE_LOG(LogAcBridgeInput, Log, TEXT("Gameplay input %s"),
		bActive ? TEXT("resumed: the game has focus again") : TEXT("paused: the game lost focus"));
	if (!bActive)
	{
		CurrentModifierKeys = FModifierKeysState();
		if (GamePreprocessor)
		{
			GamePreprocessor->ResetForwardedMouseButtons();
		}
		// A key down as the window loses focus (the Alt of an Alt+Tab) is released in another window, which PlayerInput
		// never hears: it would read down from then on, and the release gate armed on focus regain or world entry would
		// hold that key back for good (#7462). Let go of everything PlayerInput holds now.
		if (APlayerController* PC = BoundPC.Get())
		{
			PC->FlushPressedKeys();
		}
	}
	ReleaseHeldInput();
	if (bActive)
	{
		BeginPhysicalReleaseGate(TEXT("focus regained"), CommittedBindings);
	}
}
