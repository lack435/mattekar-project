#include "AcBridgeInput.h"

#include "AcAppFocus.h"
#include "AcBridgeInputWriter.h"
#include "AcClientWindowInput.h"
#include "AcInputActionCatalog.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcOriginalViewKeymap.h"
#include "AcTargetHud.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputCoreTypes.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/InputSettings.h"
#include "Engine/Console.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Slate/SGameLayerManager.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "MattekarCursorSubsystem.h"
#include "AcBridgeSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "AcBridgeInputLog.h"
#include "AcBridgeInputPreprocessor.h"
#if WITH_EDITOR
#include "Editor.h"              // GEditor, GCurrentLevelEditingViewportClient
#include "LevelEditorViewport.h"
#endif

DEFINE_LOG_CATEGORY(LogAcBridgeInput);

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

namespace
{
	// Hand backtick back to gameplay: retail AC uses it to enter combat mode, and Mattekar
	// keeps that (AC_IN_COMBAT_TOGGLE below). UConsole::InputKey_InputLine opens the console
	// for ANY key in InputSettings::ConsoleKeys that arrives with NO modifier held, and there
	// is no config shape that narrows that to a chord -- so the key has to leave the list
	// entirely, and TryHandleShellChord below owns Shift+backtick instead.
	//
	// Done in code, not in DefaultInput.ini: the override is scoped to a bound session (the
	// editor shares this CDO, and Shutdown puts the player's keys back), and it sits next to
	// the chord handler that depends on it.
	//
	// Re-asserted on every bind rather than set once: a config reload (PostReloadConfig)
	// re-reads the array from ini and would otherwise put backtick back.
	//
	// UInputSettings is a global CDO shared with the whole editor, so the original array is
	// snapshotted and put back on Shutdown -- that keeps this a scoped override rather than
	// a permanent edit, and preserves any alternate console key the player configured (a
	// non-US layout gets one added by UInputSettings::AddInternationalConsoleKey).
	TArray<FKey> SavedConsoleKeys;
	bool bSavedConsoleKeys = false;

	void ReleaseConsoleKeyForGameplay()
	{
		UInputSettings* Settings = GetMutableDefault<UInputSettings>();
		if (Settings == nullptr || Settings->ConsoleKeys.Num() == 0)
		{
			return;
		}
		if (!bSavedConsoleKeys)
		{
			SavedConsoleKeys = Settings->ConsoleKeys;
			bSavedConsoleKeys = true;
		}
		Settings->ConsoleKeys.Empty();
	}

	void RestoreConsoleKey()
	{
		if (!bSavedConsoleKeys)
		{
			return;
		}
		if (UInputSettings* Settings = GetMutableDefault<UInputSettings>())
		{
			Settings->ConsoleKeys = SavedConsoleKeys;
		}
		SavedConsoleKeys.Reset();
		bSavedConsoleKeys = false;
	}
}

// Drop held state when Enhanced Input's
// key state is yanked out from under us WITHOUT a matching Completed -- alt-tab, and
// opening the console (UConsole::BeginState_Open calls FlushPlayerInput on a None->Open
// transition). Without this a key held at that moment stays set in ButtonMask forever:
// we keep heartbeating, so the bridge's stale-release never fires and the character walks
// off on its own. AC_IN_RUN makes it worse than it sounds -- Tick inverts that bit, so a
// stuck LeftShift silently flips walk and run.
void UAcBridgeInput::ReleaseHeldInput(uint32 RetainedNativeMovement, bool bRetainNativeAttack)
{
	DeferredStancePresses.Reset();
	OptionsKeyPresses.Reset();
	ClearNativeMovementTaps();
	const bool bCancelJump = (ButtonMask & AC_IN_JUMP) != 0 && (RetainedNativeMovement & AC_IN_JUMP) == 0;
	ButtonMask = RetainedNativeMovement;
	if (UAcLobbyDomain* Lobby = NativeLobby.Get())
	{
		// If the jump key changed, disable the old charge before publishing other
		// retained movement. An ordinary jump-up edge would launch it.
		if (RetainedNativeMovement == 0 || bCancelJump)
		{
			if (bCancelJump && !(PublishedDecalButtonMask & AC_IN_JUMP))
			{
				Lobby->SetNativeMovementInput({});
			}
			Lobby->SetNativeMovementInput(PublishedDecalButtonMask
				? FAcNativeMovementInput{PublishedDecalButtonMask, {}, true, true} : FAcNativeMovementInput{});
		}
		if (!bRetainNativeAttack && !bDecalAttackHeld && (bRequestedAttackHeld || bAttackKeyHeld))
		{
			Lobby->RequestNativeCombat({EAcNativeCombatInputKind::Cancel});
		}
	}
	ActiveRuntimeBindings.Reset();
	OriginalViewCamera.CancelZoom();
	OriginalViewCamera.CancelCameraKeys();
	OriginalViewAlternateArrowMask = 0;
	HeldArrowKeys.Reset();
	HeldNumPadKeys.Reset();
	LegacyViewRestoredMovementKeys.Reset();
	PressedActions.Reset();
	if (!bRetainNativeAttack && !bDecalAttackHeld)
	{
		CombatAttackHeight = AC_ATK_HEIGHT_MEDIUM;
	}
	bRequestedAttackHeld = false;
	bAttackKeyHeld = bRetainNativeAttack;
	bMouseLook = false;
	bMouseLeftWorldHeld = false;
	bMouseRunActive = false;
	bMouseLeftParticipatedInRun = false;
	bLookUsedForMouseRun = false;
	bOriginalViewAlternateLook = false;
#if WITH_EDITOR
	bDiagnosticOriginalViewMouseLook = false;
#endif
	HeldLookButtons.Reset();
	bExamineClickHeld = false;
	CancelCameraOrbitGesture(); // with bMouseLook clear, this also lets go of a button look's capture
	PendingOrbitYawDelta = 0.0f;
	bOrbitRotated = false;
	MoveStick = {};
	LookStick = {};
	GamepadMovement.Reset();
	SetLookCursorHidden(false); // released mid-drag: the RMB-up never reaches the
	                            // preprocessor, so unhide here (idempotent)
}

void UAcBridgeInput::Init(UAcLobbyDomain* InNativeLobby)
{
	NativeLobby = InNativeLobby;
	if (!InNativeLobby)
	{
		Writer = new FAcBridgeInputWriter();
	}
	ReleaseConsoleKeyForGameplay();
	InputDeviceConnectionHandle = IPlatformInputDeviceMapper::Get().
		GetOnInputDeviceConnectionChange().AddUObject(
			this, &UAcBridgeInput::HandleInputDeviceConnectionChanged);
#if WITH_EDITOR
	// A core ticker, not Tick(): the bridge subsystem is a world tickable and stops while PIE is paused, and
	// ejecting a paused session is a common inspection flow (#2808).
	EjectedViewportTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateUObject(this, &UAcBridgeInput::UpdateEjectedViewport));
#endif
}

void UAcBridgeInput::SynchronizeBridgeEpoch(uint32 BridgeEpoch)
{
	if ((!Writer && !UsesNativeGameplayInput()) || BridgeEpoch == WriterBridgeEpoch)
	{
		return;
	}

	// A replaced file-mapping object can leave an existing RW view valid but
	// permanently detached from the new bridge. Drop that view as soon as the
	// read side identifies a different producer. Neutralize local held state and
	// require physical release so reconnect cannot resurrect a held control.
	ReleaseDecalKeys();
	ReleaseHeldInput();
	BeginPhysicalReleaseGate(TEXT("a bridge rebind"), CommittedBindings);
	if (Writer)
	{
		Writer->Close();
	}
	else
	{
		bUsePressed = false;
		bSelectPressed = false;
		bExaminePressed = false;
	}
	WriterBridgeEpoch = BridgeEpoch;
	// The gate this arms holds every world click and key until its keys are released: name them (#7462).
	UE_LOG(LogAcBridgeInput, Log, TEXT("%s epoch %u; input held back by: %s"),
		Writer ? TEXT("input writer rebound for bridge") : TEXT("native input observed session"), BridgeEpoch,
		*DescribeGameplayInputSuppression());
}

void UAcBridgeInput::Shutdown()
{
	if (InputDeviceConnectionHandle.IsValid())
	{
		IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Remove(
			InputDeviceConnectionHandle);
		InputDeviceConnectionHandle.Reset();
	}
#if WITH_EDITOR
	FTSTicker::RemoveTicker(EjectedViewportTicker);
	EjectedViewportTicker.Reset();
#endif
	// The cursor subsystem belongs to the game instance and can outlive us: never leave it hidden.
	bEjectedInputBlocked = false;
	ReconcileEjectedCursorLease();
	ReleaseDecalKeys();
	ResetBindings();
	RestoreConsoleKey(); // the CDO is the editor's, not ours -- give it back untouched
	if (Writer)
	{
		delete Writer; // closes the mapping
		Writer = nullptr;
	}
	WriterBridgeEpoch = 0u;
	NativeLobby.Reset();
}

// Tear down the current bindings: best-effort remove the mapping context from the LP
// we bound to, drop our actions/context (GC reclaims them) and clear held state, so a
// subsequent EnsureBound rebuilds cleanly for the new PlayerController.
void UAcBridgeInput::ResetBindings()
{
	if (APlayerController* PC = BoundPC.Get())
	{
		if (Mapping)
		{
			if (ULocalPlayer* LP = PC->GetLocalPlayer())
			{
				if (UEnhancedInputLocalPlayerSubsystem* EIS = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
				{
					EIS->RemoveMappingContext(Mapping);
				}
			}
		}
		if (UGameInstance* GameInstance = PC->GetGameInstance())
		{
			if (UMattekarCursorSubsystem* Cursor =
				GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
			{
				Cursor->ClearVisibilityLease(TEXT("input.mouselook"));
				Cursor->ClearVisibilityLease(TEXT("input.game"));
			}
		}
	}
	if (GamePreprocessor.IsValid())
	{
		FAcNumPadEnterTranslator::Release();
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(GamePreprocessor);
			GamepadPointer.Return();
		}
		GamePreprocessor.Reset();
	}
	Mapping = nullptr;
	Actions.Reset();
	RuntimeBindings.Reset();
	ActiveRuntimeBindings.Reset();
	PressedActions.Reset();
	ReleaseHeldInput();
	BoundPC = nullptr;
	bUsePressed = false;
	bSelectPressed = false;
	bExaminePressed = false;
	LookDragAccum = 0.0f;
	bAwaitingPhysicalRelease = false;
	bReleaseOnlyHeldControls = false;
	KeysRequiringRelease.Reset();
	AnalogAxesRequiringNeutral.Reset();
	bBound = false;
}

// Mouse capture policy, set ONCE at bind: the cursor is free (visible, GameAndUI,
// no viewport lock) and the viewport captures only while the right mouse button is
// held (Slate's native CaptureDuringRightMouseDown) when that button is mouse-look
// (ApplyLookCaptureMode, #3699). The preprocessor above hides
// the cursor just before that capture is acquired, so the capture uses high-
// precision raw input: cursor hidden and held in place, clean deltas to Mouse2D,
// cursor visible again on release. HideCursorDuringCapture stays OFF -- its
// cursor-pin implementation (SetCursorPos back to the press point every move)
// injects reverse deltas that cancel the look motion.
void UAcBridgeInput::ApplyCursorMode(APlayerController* PC)
{
	if (UGameInstance* GameInstance = PC->GetGameInstance())
	{
		if (UMattekarCursorSubsystem* Cursor =
			GameInstance->GetSubsystem<UMattekarCursorSubsystem>())
		{
			Cursor->SetVisibilityLease(TEXT("input.game"), true, 1);
		}
	}
	FInputModeGameAndUI Mode;
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	Mode.SetHideCursorDuringCapture(false);
	PC->SetInputMode(Mode); // sets viewport capture to CaptureDuringMouseDown...
	if (UWorld* W = PC->GetWorld())
	{
		if (UGameViewportClient* VC = W->GetGameViewport())
		{
			// LMB acquires explicit raw capture only after crossing the orbit threshold.
			VC->SetHideCursorDuringCapture(false);
		}
	}
	ApplyLookCaptureMode(*PC);
}

bool UAcBridgeInput::EnsureBound()
{
	UWorld* W = World.Get();
	if (W == nullptr)
	{
		return false;
	}
	APlayerController* PC = W->GetFirstPlayerController();
	if (PC == nullptr)
	{
		return false;
	}
	// Before the same-controller early return, not after it: this is the only per-frame
	// point where the console key can be re-taken. UInputSettings::PostReloadConfig re-reads
	// ConsoleKeys from ini at any time, and a rebind is not required for that to happen, so
	// re-asserting only on rebind would let a mid-session config reload hand backtick back to
	// the console. The call early-outs on an already-empty array, so this costs one Num().
	ReleaseConsoleKeyForGameplay();
	if (bBound)
	{
		if (BoundPC.Get() == PC)
		{
			return true; // same controller, bindings still live
		}
		ResetBindings(); // PlayerController changed (repossess / travel) -> rebuild
	}

	ULocalPlayer* LP = PC->GetLocalPlayer();
	UEnhancedInputComponent* EIC = Cast<UEnhancedInputComponent>(PC->InputComponent);
	if (LP == nullptr || EIC == nullptr)
	{
		if (LP != nullptr && EIC == nullptr && !bWarnedNoEIC)
		{
			bWarnedNoEIC = true;
			UE_LOG(LogAcBridgeInput, Warning,
				TEXT("PlayerController has no EnhancedInputComponent (project DefaultInputComponentClass "
				     "is not EnhancedInputComponent?) -- input write-back disabled"));
		}
		return false;
	}
	UEnhancedInputLocalPlayerSubsystem* EIS = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (EIS == nullptr)
	{
		return false;
	}

	BoundPC = PC; // set before rebuild/cursor/preprocessor -- all act on BoundPC
	if (CommittedBindings.Entries.Num() == 0)
	{
		CommittedBindings.ResetToDefaults();
		++CommittedBindingsGeneration;
	}
	CommittedBindings.ValidateAndRepair();
	if (AcGamepad::IsEnabled() && !bOriginalViewBindings && !UnlayeredBindings)
	{
		UnlayeredBindings = CommittedBindings;
		AcGamepad::LayDefaultButtons(CommittedBindings);
		bGamepadApplied = true;
	}
	if (!RebuildMappings(CommittedBindings))
	{
		BoundPC = nullptr;
		return false;
	}
	ApplyCursorMode(PC);
	if (FSlateApplication::IsInitialized() && !GamePreprocessor.IsValid())
	{
		GamePreprocessor = MakeShared<FAcGameInputPreprocessor>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(GamePreprocessor, 1);
		FAcNumPadEnterTranslator::Acquire();
	}
	bBound = true;
	UE_LOG(LogAcBridgeInput, Log,
		TEXT("Enhanced Input bound from action catalog (%d mapped controls) -> %s"),
		RuntimeBindings.Num(), UsesNativeGameplayInput() ? TEXT("native session") : TEXT("bridge AcInput"));
	return true;
}

bool UAcBridgeInput::RebuildMappings(const FAcInputBindingSet& Validated, bool bNativeViewSwitch)
{
	APlayerController* PC = BoundPC.Get();
	ULocalPlayer* LP = PC != nullptr ? PC->GetLocalPlayer() : nullptr;
	UEnhancedInputComponent* EIC = PC != nullptr
		? Cast<UEnhancedInputComponent>(PC->InputComponent) : nullptr;
	UEnhancedInputLocalPlayerSubsystem* EIS = LP != nullptr
		? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr;
	if (PC == nullptr || EIC == nullptr || EIS == nullptr)
	{
		return false;
	}

	UInputMappingContext* NewMapping = NewObject<UInputMappingContext>(this);
	TArray<TObjectPtr<UInputAction>> NewActions;
	TArray<FRuntimeBinding> NewRuntimeBindings;
	for (const FAcInputActionDefinition& Definition : AcInputActionCatalog::Definitions())
	{
		if (!AcInputActionCatalog::IsMapped(Definition, OriginalViewKeymap.IsValid()))
		{
			continue;
		}
		TArray<FAcInputChord, TInlineAllocator<5>> ResolvedChords;
		if (Definition.bRebindable)
		{
			for (EAcInputBindingDevice Device : {
				EAcInputBindingDevice::KeyboardMouse, EAcInputBindingDevice::Gamepad})
			{
				for (EAcInputBindingSlot Slot : {
					EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
				{
					const FAcInputChord* ChordValue =
						Validated.Find(Definition.Id, Device, Slot);
					if (ChordValue != nullptr && ChordValue->IsValid())
					{
						ResolvedChords.Add(*ChordValue);
					}
				}
			}
			if (OriginalViewKeymap)
			{
				const FAcInputChord* Third = OriginalViewKeymap->Find(Definition.Id, FAcOriginalViewKeymap::SlotCount - 1);
				if (Third && Third->IsValid())
				{
					ResolvedChords.Add(*Third);
				}
			}
		}
		else
		{
			for (const FAcInputDefaultBinding& Default : Definition.Defaults)
			{
				ResolvedChords.Add(Default.Chord);
			}
		}
		for (const FAcInputChord& Chord : ResolvedChords)
		{
			// The analogue wheel event carries notch count and passes through the viewport's HUD guard.
			if (OriginalViewKeymap && (Chord.Key == EKeys::MouseScrollUp || Chord.Key == EKeys::MouseScrollDown))
			{
				continue;
			}
			// #3699: mouse-look on a button other than the right one is the preprocessor's (only the right button
			// reaches Enhanced Input: the viewport captures on it), so it maps nothing here.
			if (Definition.Id == TEXT("camera.look") && Chord.Key != EKeys::RightMouseButton)
			{
				continue;
			}
			UInputAction* Action = NewObject<UInputAction>(this);
			Action->ValueType = Definition.ValueType == EAcInputValueType::Axis1D
				? EInputActionValueType::Axis1D
				: Definition.ValueType == EAcInputValueType::Axis2D
					? EInputActionValueType::Axis2D : EInputActionValueType::Boolean;
			NewActions.Add(Action);
			// Numpad digital keys are dispatched by the input preprocessor, before viewport routing.
			if (Definition.ValueType != EAcInputValueType::Digital || !IsNumPadKey(Chord.Key))
			{
				NewMapping->MapKey(Action, Chord.Key);
			}

			FRuntimeBinding Runtime;
			Runtime.ActionId = Definition.Id;
			Runtime.Chord = Chord;
			Runtime.Context = Definition.Context;
			Runtime.CombatModes = Definition.CombatModes;
			Runtime.ValueType = Definition.ValueType;
			Runtime.BridgeButtonBit = Definition.BridgeButtonBit;
			Runtime.RetailAction = Definition.RetailAction;
			Runtime.RetailInputMap = Definition.RetailInputMap;
			NewRuntimeBindings.Add(MoveTemp(Runtime));
		}
	}

	// Mouse deltas are the fixed half of the ordering-sensitive mouse-look gesture.
	UInputAction* Mouse = NewObject<UInputAction>(this);
	Mouse->ValueType = EInputActionValueType::Axis2D;
	NewActions.Add(Mouse);
	NewMapping->MapKey(Mouse, EKeys::Mouse2D);

	if (bNativeViewSwitch && !IsGameplayInputSuppressed() && !IsGameTextEntryFocused())
	{
		BeginPhysicalReleaseGate(TEXT("a view switch"), Validated, NewRuntimeBindings);
	}
	else
	{
		BeginPhysicalReleaseGate(TEXT("a bindings change"), Validated);
	}
	if (Writer != nullptr && Writer->IsConnected())
	{
		Writer->Write(AC_INPUT_ENABLED, AC_IN_RUN, 0.0f, AC_ATK_HEIGHT_MEDIUM);
	}
	if (Mapping != nullptr)
	{
		EIS->RemoveMappingContext(Mapping);
	}
	EIC->ClearBindingsForObject(this);
	// Author the new bindings only after the old context and callbacks are gone, so this
	// object never owns two live action generations.
	RuntimeBindings = MoveTemp(NewRuntimeBindings);
	OptionsKeyPresses.Reset();
	StanceToggleKey = FKey();
	Actions = MoveTemp(NewActions);
	Mapping = NewMapping;
	for (int32 Index = 0; Index < RuntimeBindings.Num(); ++Index)
	{
		UInputAction* Action = Actions[Index];
		const FRuntimeBinding& Runtime = RuntimeBindings[Index];
		if (Runtime.ValueType == EAcInputValueType::Digital)
		{
			EIC->BindAction(Action, ETriggerEvent::Started, this,
				&UAcBridgeInput::OnCatalogStarted, Index);
		}
		else
		{
			EIC->BindAction(Action, ETriggerEvent::Triggered, this,
				&UAcBridgeInput::OnCatalogTriggered, Index);
		}
		EIC->BindAction(Action, ETriggerEvent::Completed, this,
			&UAcBridgeInput::OnCatalogReleased, Index);
		EIC->BindAction(Action, ETriggerEvent::Canceled, this,
			&UAcBridgeInput::OnCatalogReleased, Index);
	}
	UInputAction* ReboundMouse = Actions.Last();
	EIC->BindAction(ReboundMouse, ETriggerEvent::Triggered, this, &UAcBridgeInput::OnMouseMove);
	EIS->AddMappingContext(Mapping, 0);
	CommittedBindings = Validated;
	++CommittedBindingsGeneration;
	ApplyLookCaptureMode(*PC);
	UE_LOG(LogAcBridgeInput, Log,
		TEXT("Atomic input mapping rebuild complete: actions=%d digital_gate=%d analog_gate=%d"),
		RuntimeBindings.Num(), KeysRequiringRelease.Num(), AnalogAxesRequiringNeutral.Num());
	return true;
}

bool UAcBridgeInput::IsMouseLookButton(const FKey& Key) const
{
	if (!AcInputActionCatalog::IsMouseLookButton(Key) ||
		(bUseNativeOriginalViewCamera && Key == EKeys::RightMouseButton && !bOriginalViewMouseTurning))
	{
		return false;
	}
	for (EAcInputBindingSlot Slot : {EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
	{
		const FAcInputChord* ChordValue =
			CommittedBindings.Find(TEXT("camera.look"), EAcInputBindingDevice::KeyboardMouse, Slot);
		if (ChordValue != nullptr && ChordValue->Key == Key)
		{
			return true;
		}
	}
	return false;
}

void UAcBridgeInput::ApplyLookCaptureMode(APlayerController& PC)
{
	// #3699: the viewport captures while the right button is held only when that button is mouse-look (the
	// Enhanced Input gesture). Mouse-look on another button takes its own capture (BeginButtonLook), and a right
	// click that only examines needs none.
	UWorld* PlayerWorld = PC.GetWorld();
	if (UGameViewportClient* Viewport = PlayerWorld ? PlayerWorld->GetGameViewport() : nullptr)
	{
		Viewport->SetMouseCaptureMode(GetGameplayMouseCaptureMode());
	}
}

void UAcBridgeInput::UpdateTextEntryInputBlock(bool bTextEntryFocused)
{
	if (bTextEntryFocused && !bTextEntryInputBlocked)
	{
		bTextEntryInputBlocked = true;
		// The edge that says why world clicks and keys go nowhere (#7462): a text field holds the keyboard.
		UE_LOG(LogAcBridgeInput, Log, TEXT("Gameplay input paused: a text field has the keyboard"));
		ReleaseHeldInput();
	}
	else if (!bTextEntryFocused && bTextEntryInputBlocked)
	{
		bTextEntryInputBlocked = false;
		UE_LOG(LogAcBridgeInput, Log, TEXT("Gameplay input resumed: no text field has the keyboard"));
		BeginPhysicalReleaseGate(TEXT("a text field letting go"), CommittedBindings);
		// #8412: focusing a text field (the chat entry) sets a Game and UI input mode, which leaves the viewport
		// capturing on every button press. However the field lets go (Escape, a world click, a selection key), the
		// mouse gestures need their own capture mode back, or a right drag no longer looks.
		bGameplayCaptureRestorePending = true;
	}
	RestorePendingGameplayCapture();
}

void UAcBridgeInput::RestorePendingGameplayCapture()
{
	// A modal, review, cinematic, Original View or ejected viewport owns the capture mode while it runs; the field may
	// let go under one of them (chat closed in free camera), and not every one puts ours back when it ends, so the
	// restore waits until none is left.
	if (!bGameplayCaptureRestorePending || bTextEntryInputBlocked || bModalInputBlocked || bReviewInputBlocked ||
		bCinematicInputBlocked || bLegacyViewInputBlocked || bEjectedInputBlocked)
	{
		return;
	}
	// Out of the world the pre-world screens own the viewport's capture (a UI-only mode): a field there letting go
	// must not hand them the gameplay gestures, so the restore waits for the world, where it is due on entry.
	APlayerController* PC = BoundPC.Get();
	if (!PC || !IsCaptureRestoreInWorld(*PC))
	{
		return;
	}
	bGameplayCaptureRestorePending = false;
	ApplyLookCaptureMode(*PC);
}

bool UAcBridgeInput::IsCaptureRestoreInWorld(const APlayerController& PC) const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (InWorldOverrideForTest.IsSet())
	{
		return InWorldOverrideForTest.GetValue();
	}
#endif
	const UWorld* PCWorld = PC.GetWorld();
	const UAcBridgeSubsystem* Bridge = PCWorld ? PCWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	return Bridge && Bridge->WasLastFrameInWorld();
}

EMouseCaptureMode UAcBridgeInput::GetGameplayMouseCaptureMode() const
{
	return IsMouseLookButton(EKeys::RightMouseButton)
		? EMouseCaptureMode::CaptureDuringRightMouseDown : EMouseCaptureMode::NoCapture;
}

void UAcBridgeInput::RestoreGameplayMouseCapture(UGameViewportClient& Viewport)
{
	// No input source yet: the default bindings, which look on the right button.
	UWorld* ViewportWorld = Viewport.GetWorld();
	UAcBridgeSubsystem* Bridge = ViewportWorld ? ViewportWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	const UAcBridgeInput* Input = Bridge ? Bridge->GetInputSource() : nullptr;
	Viewport.SetMouseCaptureMode(Input
		? Input->GetGameplayMouseCaptureMode() : EMouseCaptureMode::CaptureDuringRightMouseDown);
}

bool UAcBridgeInput::ApplyCommittedBindings(const FAcInputBindingSet& Bindings)
{
	if (bOriginalViewBindings)
	{
		// #5940: a Settings apply (or a new world's first set) in Original View waits for its end.
		PlayerBindings = Bindings;
		PlayerBindings.ValidateAndRepair();
		return true;
	}
	return CommitPlayerBindings(Bindings, EBindingUpdateReason::SettingsCommit);
}

void UAcBridgeInput::SetOriginalViewBindingsActive(bool bActive, bool bUseNativeCamera)
{
	const bool bUseOriginalCamera = bActive && bUseNativeCamera;
	if (bUseNativeOriginalViewCamera != bUseOriginalCamera)
	{
		bUseNativeOriginalViewCamera = bUseOriginalCamera;
		OriginalViewMouseInput.ClearGesture();
		OriginalViewCamera.LeaveTemporaryView();
		OriginalViewCamera.CancelZoom();
		OriginalViewCamera.CancelCameraKeys();
		OriginalViewAlternateArrowMask = 0;
	}
	if (bOriginalViewBindings == bActive)
	{
		return;
	}
	const EBindingUpdateReason ViewSwitch = UsesNativeGameplayInput()
		? EBindingUpdateReason::NativeViewSwitch : EBindingUpdateReason::OriginalViewKeymap;
	if (bActive)
	{
		PlayerBindings = UnlayeredBindings.Get(CommittedBindings);
		UnlayeredBindings.Reset();
		if (!SavedOriginalViewKeymap)
		{
			const TSharedRef<FAcOriginalViewKeymap> Keymap = MakeShared<FAcOriginalViewKeymap>();
			Keymap->Load();
			SavedOriginalViewKeymap = Keymap;
			bOriginalViewProjectionValid = false;
		}
		OriginalViewKeymap = SavedOriginalViewKeymap;
		if (!bOriginalViewProjectionValid || !OriginalViewProjectionSource.Equals(PlayerBindings))
		{
			OriginalViewProjection.ResetToOriginalView(PlayerBindings, SavedOriginalViewKeymap.Get());
			OriginalViewProjectionSource = PlayerBindings;
			bOriginalViewProjectionValid = true;
		}
		CommitBindings(OriginalViewProjection, ViewSwitch);
		bOriginalViewBindings = true;
		UE_LOG(LogAcBridgeInput, Log, TEXT("Original View's keys are live"));
		return;
	}
	bOriginalViewBindings = false;
	OriginalViewKeymap.Reset();
	CommitPlayerBindings(PlayerBindings, ViewSwitch);
	PlayerBindings = FAcInputBindingSet();
	UE_LOG(LogAcBridgeInput, Log, TEXT("The player's keys are live again"));
}

bool UAcBridgeInput::CopyOriginalViewKeymap(FAcOriginalViewKeymap& OutKeymap) const
{
	if (!OriginalViewKeymap)
	{
		return false;
	}
	OutKeymap = *OriginalViewKeymap;
	return true;
}

bool UAcBridgeInput::ApplyOriginalViewKeymap(const FAcOriginalViewKeymap& Keymap, FString& OutError)
{
	if (!OriginalViewKeymap)
	{
		OutError = TEXT("Original View's keymap is unavailable.");
		return false;
	}
	if (OriginalViewKeymap->Equals(Keymap))
	{
		return true;
	}
	if (!Keymap.Save(OutError))
	{
		return false;
	}
	OriginalViewKeymap = MakeShared<FAcOriginalViewKeymap>(Keymap);
	SavedOriginalViewKeymap = OriginalViewKeymap;
	bOriginalViewProjectionValid = false;
	ReleaseDecalKeys();
	DecalBindings.Reset();
	FAcInputBindingSet Updated;
	Updated.ResetToOriginalView(OriginalViewProjectionSource, &Keymap);
	return CommitBindings(Updated, EBindingUpdateReason::OriginalViewKeymap);
}

bool UAcBridgeInput::CommitBindings(const FAcInputBindingSet& Bindings, EBindingUpdateReason Reason)
{
	FAcInputBindingSet Validated = Bindings;
	Validated.ValidateAndRepair();
	if (Reason == EBindingUpdateReason::SettingsCommit && CommittedBindings.Equals(Validated))
	{
		return true;
	}
	if (!bBound)
	{
		CommittedBindings = MoveTemp(Validated);
		++CommittedBindingsGeneration;
		return true;
	}
	if (RebuildMappings(Validated, Reason == EBindingUpdateReason::NativeViewSwitch))
	{
		return true;
	}
	// Controller travel can invalidate the bound owner between the settings commit and
	// this call. Preserve the newly committed set, but never leave the outgoing writer
	// heartbeating its old held state while waiting for the next controller.
	if (Writer != nullptr && Writer->IsConnected())
	{
		Writer->Write(AC_INPUT_ENABLED, AC_IN_RUN, 0.0f, AC_ATK_HEIGHT_MEDIUM);
	}
	ResetBindings();
	CommittedBindings = MoveTemp(Validated);
	++CommittedBindingsGeneration;
	UE_LOG(LogAcBridgeInput, Warning,
		TEXT("Input mapping rebuild deferred until a valid local controller is available"));
	return true;
}

void UAcBridgeInput::SetLookSettings(float HorizontalSensitivity,
	float VerticalSensitivity, bool bInvertVertical)
{
	LookHorizontalSensitivity = FMath::Clamp(HorizontalSensitivity, 0.10f, 3.00f);
	LookVerticalSensitivity = FMath::Clamp(VerticalSensitivity, 0.10f, 3.00f);
	bInvertVerticalLook = bInvertVertical;
}

void UAcBridgeInput::HandleInputDeviceConnectionChanged(
	EInputDeviceConnectionState NewState, FPlatformUserId, FInputDeviceId)
{
	if (NewState == EInputDeviceConnectionState::Disconnected)
	{
		// A disconnect is allowed to omit every pending button-up/axis-neutral event.
		// Gate active controls before dropping published state so a stale Enhanced Input
		// Triggered event cannot reactivate them while platform device state catches up.
		TSet<FKey> ActiveGamepadKeys;
		for (int32 Index : ActiveRuntimeBindings)
		{
			if (RuntimeBindings.IsValidIndex(Index) &&
				RuntimeBindings[Index].Chord.Key.IsGamepadKey())
			{
				ActiveGamepadKeys.Add(RuntimeBindings[Index].Chord.Key);
			}
		}
		BeginPhysicalReleaseGate(TEXT("a controller disconnecting"), CommittedBindings);
		for (const FKey& Key : ActiveGamepadKeys)
		{
			if (Key.IsAnalog()) { AnalogAxesRequiringNeutral.Add(Key); }
			else { KeysRequiringRelease.Add(Key); }
		}
		bAwaitingPhysicalRelease = KeysRequiringRelease.Num() > 0 ||
			AnalogAxesRequiringNeutral.Num() > 0;
		UE_LOG(LogAcBridgeInput, Log,
			TEXT("Controller disconnected: published input neutralized"));
	}
	else if (NewState == EInputDeviceConnectionState::Connected)
	{
		// A reconnecting stick may already be off-center. Require a neutral sample first.
		BeginPhysicalReleaseGate(TEXT("an input device connecting"), CommittedBindings);
	}
}

#if WITH_EDITOR
bool UAcBridgeInput::UpdateEjectedViewport(float /*DeltaTime*/)
{
	// GEditor is null when the editor binary runs -game; there is no eject there.
	const bool bEjected = GEditor != nullptr && GEditor->bIsSimulatingInEditor;
	SetEjectedInputBlocked(bEjected);
	ReconcileEjectedCursorLease();
	const FLevelEditorViewportClient* ViewClient = bEjected ? GCurrentLevelEditingViewportClient : nullptr;
	if (!ViewClient)
	{
		LastEjectedViewClient = nullptr;
		return true;
	}
	// While ejected only the user moves this camera. A yaw snap past 90 degrees in one frame is the #2808
	// symptom; name the frame and whether a mouse button was down, so a recurrence is attributable.
	const float YawDeg = static_cast<float>(ViewClient->GetViewRotation().Yaw);
	if (ViewClient == LastEjectedViewClient)
	{
		const float JumpDeg = FMath::Abs(FMath::FindDeltaAngleDegrees(LastEjectedViewYawDeg, YawDeg));
		if (JumpDeg > 90.0f)
		{
			const int32 HeldMouseButtons = FSlateApplication::IsInitialized()
				? FSlateApplication::Get().GetPressedMouseButtons().Num() : 0;
			UE_LOG(LogAcBridgeInput, Warning,
				TEXT("ejected editor camera yaw jumped %.1f deg in one frame (%.1f -> %.1f, pitch %.1f, "
					"mouse buttons held %d, frame %llu) -- #2808"),
				JumpDeg, LastEjectedViewYawDeg, YawDeg, ViewClient->GetViewRotation().Pitch, HeldMouseButtons,
				static_cast<unsigned long long>(GFrameCounter));
		}
	}
	LastEjectedViewYawDeg = YawDeg;
	LastEjectedViewClient = ViewClient;
	return true;
}
#endif

void UAcBridgeInput::Tick()
{
	PressedActions.DiscardBefore(GFrameCounter);
	DecalPressedActions.DiscardBefore(GFrameCounter);
	if (UsesNativeGameplayInput())
	{
		OriginalViewCamera.ObserveFrame(static_cast<float>(FApp::GetDeltaTime()));
	}
	if (!Writer && !UsesNativeGameplayInput())
	{
		return;
	}
	// Don't claim input until we're actually bound to a PlayerController -- before that,
	// stay silent so the original client keeps keyboard control.
	if (!EnsureBound())
	{
		return;
	}
	FollowGamepadSwitch();
	if (Writer && !Writer->IsConnected() && !Writer->EnsureOpen())
	{
		return; // bridge not present yet
	}

	// Safety clamp: if our app loses focus (alt-tab), Enhanced Input flushes key state
	// WITHOUT delivering Completed, so a held key's bit would stay set -- and since we
	// keep heartbeating in the background, the bridge's stale-release never fires and
	// the character would walk forever. Force held state + mouse-look off while unfocused.
	bool bPlatformFocused = AcAppFocus::HasInputFocus();
#if WITH_EDITOR
	bPlatformFocused = bPlatformFocused || bDiagnosticPlatformFocusOverride;
#endif
	if (!bPlatformFocused && !bApplicationInactive)
	{
		NotifyApplicationActivationChanged(false);
	}
	else if (bPlatformFocused && bApplicationInactive)
	{
		NotifyApplicationActivationChanged(true);
	}
	UpdateTextEntryInputBlock(IsGameTextEntryFocused());
	ReconcilePhysicalReleaseGate();
	// Player-controller input callbacks for this tick have run. Resolve shared chords before the domains consume presses.
	DispatchDeferredStanceBindings();
	ReconcileActivePhysicalState();
	ReconcileWorldInterruptions();
	ReleaseGamepadBindingsHeldByUi();
	// The character autopilot (#2892 P2) drives through every suppression below: it is scripted
	// capture, usually under the free camera (which blocks the player's input) and without focus.
	if (bAutopilot)
	{
		ClearNativeMovementTaps();
		DecalMovementTransitions.Reset();
		PublishedDecalButtonMask = DecalButtonMask;
		if (Writer)
		{
			Writer->Write(AC_INPUT_ENABLED | (bAutopilotSteer ? AC_INPUT_MOUSELOOK : 0u), AutopilotButtons,
				AutopilotHeadingDeg, AutopilotAttackHeight);
		}
		else if (UAcLobbyDomain* Lobby = NativeLobby.Get())
		{
			const TOptional<float> Heading = bAutopilotSteer ? TOptional<float>(AutopilotHeadingDeg) : TOptional<float>();
			Lobby->SetNativeMovementInput({AutopilotButtons & ~AC_IN_ATTACK, Heading, true});
			// The native session takes the attack as a combat press, not a movement button (#7283).
			const bool bAutopilotAttack = (AutopilotButtons & AC_IN_ATTACK) != 0u;
			if (bAutopilotAttack != bRequestedAttackHeld)
			{
				SetAttackSourceHeld(bRequestedAttackHeld, static_cast<int32>(AutopilotAttackHeight), bAutopilotAttack);
			}
		}
		return;
	}
	if (Writer && bLegacyViewInputBlocked)
	{
		const bool bCanPublishLegacyMovement = !bModalInputBlocked &&
			!bApplicationInactive && !bTextEntryInputBlocked;
		if (bCanPublishLegacyMovement)
		{
			ReconcileLegacyViewMovementPhysicalState();
		}
		else
		{
			LegacyViewHeldMovementKeys.Reset();
			LegacyViewMovementBitsByKey.Reset();
			LegacyViewMovementButtonMask = 0u;
		}
		ReleaseHeldInput();
		PublishLegacyViewMovementInput();
		return;
	}
	// The G key that exits Original View is still physically down for at least
	// this frame, so the release gate remains active after movement is restored.
	// Preserve only that explicitly retained movement while the gate suppresses
	// every other held control. Clearing all held state here loses W permanently
	// because Enhanced Input does not emit a second Started event for the hold.
	const bool bRetainLegacyMovementThroughReleaseGate =
		bAwaitingPhysicalRelease && !LegacyViewRestoredMovementKeys.IsEmpty() &&
		!bModalInputBlocked && !bApplicationInactive && !bTextEntryInputBlocked;
	if (Writer && bRetainLegacyMovementThroughReleaseGate)
	{
		Writer->Write(AC_INPUT_ENABLED, ButtonMask ^ AC_IN_RUN, 0.0f,
			CombatAttackHeight);
		return;
	}
	if (IsGameplayInputSuppressed())
	{
		GamepadLockOn.Pause();
		GamepadMovement.Reset();
		// The retail keyboard and the free camera cleared holds when they began. Preserve the queued
		// view switch and Options close actions until their domains can consume them.
		if (IsViewSwitchSuppressed())
		{
			ReleaseHeldInput();
		}
		// Suppression releases movement while publishing retail's default-on run state.
		// The wire format cannot express "leave run mode unchanged"; publishing zero
		// continuously forced CMotionInterp into walk mode while Mattekar was backgrounded.
		// AC_IN_RUN is an idle modifier, not movement.
		if (Writer)
		{
			Writer->Write(AC_INPUT_ENABLED, AC_IN_RUN, 0.0f, AC_ATK_HEIGHT_MEDIUM);
		}
		else if (UAcLobbyDomain* Lobby = NativeLobby.Get())
		{
			Lobby->SetNativeMovementInput({TakeDecalMovementButtons(), {}, true, true});
		}
		return;
	}
	const float DeltaSeconds = static_cast<float>(FApp::GetDeltaTime());
	PollOriginalViewCameraPreferences();
	PollOriginalViewMouse(FPlatformTime::Seconds(), DeltaSeconds);
	ApplyHeldCameraKeys(DeltaSeconds);
	ApplyLookStick(DeltaSeconds);

	UAcLobbyDomain* Lobby = Writer ? nullptr : NativeLobby.Get();
	SyncMouseRunState();
	uint32 Mask = ComposeMovementButtonMask(ButtonMask | (Lobby ? TakeDecalMovementButtons() : 0u));
	FNativeMovementTap Tap = Lobby ? TakeNativeMovementTaps() : FNativeMovementTap{};
	uint32 Flags = AC_INPUT_ENABLED;
	float Heading = 0.0f;
	float TurnSpeed = 1.0f;
	const bool bMouseTurnsCharacter = IsMouseLookTurning();
	if (bMouseTurnsCharacter)
	{
		// Turn keys strafe while the mouse owns turning.
		const auto StrafeInsteadOfTurn = [](uint32& Buttons)
		{
			if (Buttons & AC_IN_TURN_LEFT)  { Buttons &= ~AC_IN_TURN_LEFT;  Buttons |= AC_IN_STRAFE_LEFT; }
			if (Buttons & AC_IN_TURN_RIGHT) { Buttons &= ~AC_IN_TURN_RIGHT; Buttons |= AC_IN_STRAFE_RIGHT; }
		};
		StrafeInsteadOfTurn(Mask);
		StrafeInsteadOfTurn(Tap.Buttons);
		if (UsesOriginalViewMouseSamples())
		{
			Mask |= GetOriginalViewMouseTurnButtons(TurnSpeed);
		}
		else
		{
			Flags |= AC_INPUT_MOUSELOOK;
			Heading = HeadingDeg;
		}
	}
	const TOptional<float> StickHeading = ApplyMoveStick(Mask, DeltaSeconds);
	if (Writer)
	{
		// The bridge mailbox consumes the effective gait.
		Writer->Write(Flags, Mask ^ AC_IN_RUN, Heading, CombatAttackHeight);
	}
	else if (StickHeading)
	{
		// The stick's push already chose the gait.
		FAcNativeMovementInput Push{Mask, StickHeading, true, false};
		// A target that moves, or a run left to itself, never takes the character back from the server.
		Push.bHeadingYields = GamepadLockOn.IsLocked() || !GamepadMovement.IsMoving();
		Lobby->SetNativeMovementInput(Push);
	}
	else if (Lobby)
	{
		// The native session resolves the modifier against this character's saved option.
		Lobby->SetNativeMovementInput({Mask, (Flags & AC_INPUT_MOUSELOOK) ? TOptional<float>(Heading) : TOptional<float>(),
			true, true, TurnSpeed, Tap.Buttons, Tap.bRunModifier});
	}
}

uint32 UAcBridgeInput::GetOriginalViewMouseTurnButtons(float& OutTurnSpeed) const
{
	const float Rate = OriginalViewMouseInput.GetTurnRate();
	OutTurnSpeed = Rate != 0.0f ? FMath::Abs(Rate) : 1.0f;
	if (Rate == 0.0f)
	{
		return AC_IN_NONE;
	}
	const bool bTurnsRight = (Rate > 0.0f) != (GetCameraView() == EAcCameraView::FirstPerson);
	return bTurnsRight ? AC_IN_TURN_RIGHT : AC_IN_TURN_LEFT;
}
