// === AcBridgeInput: runtime binding state ===
// Release gates, Enhanced Input catalog callbacks, and runtime-binding matching
// for UAcBridgeInput. Split out of AcBridgeInput.cpp (verbatim code motion).

#include "AcBridgeInput.h"
#include "AcBridgeInputLog.h"
#include "AcBridgeInputWriter.h"
#include "AcInputActionCatalog.h"
#include "AcCore/AcSelectionCycle.h"
#include "AcClientWindowInput.h"
#include "AcLegacyViewUtilities.h"
#include "AcLobbyDomain.h"
#include "AcOriginalViewKeymap.h"
#include "InputActionValue.h"
#include "Input/Events.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "HAL/PlatformTime.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

static constexpr uint32 NativeMovementDirections = AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
	AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT;
static constexpr uint32 NativeMovementButtons = NativeMovementDirections | AC_IN_RUN | AC_IN_JUMP;

// The OS's own state of a keyboard key or mouse button; unset where it has none (another platform, a gamepad or touch
// key, a key with no virtual-key code).
static TOptional<bool> ReadPhysicalKeyDown(const FKey& Key)
{
#if PLATFORM_WINDOWS
	if (Key.IsGamepadKey() || Key.IsTouch())
	{
		return {};
	}
	// A key the layout cannot resolve is unknown here, never its raw character code read as a virtual key.
	uint32 VirtualKey = AcResolveKeyboardVirtualKey(Key);
	// GetAsyncKeyState reads the physical buttons: a swapped mouse puts the logical left button on the right one.
	if ((VirtualKey == VK_LBUTTON || VirtualKey == VK_RBUTTON) && ::GetSystemMetrics(SM_SWAPBUTTON) != 0)
	{
		VirtualKey = VirtualKey == VK_LBUTTON ? VK_RBUTTON : VK_LBUTTON;
	}
	if (VirtualKey != 0u)
	{
		return (::GetAsyncKeyState(static_cast<int32>(VirtualKey)) & 0x8000) != 0;
	}
#endif
	return {};
}

// Use the same physical state when arming and clearing the gate. PlayerInput can cache a press after
// its release went to another window or a focused text field (#7462, #7742). The OS also sees keys
// held through focus changes, after PlayerInput has been flushed.
bool UAcBridgeInput::IsKeyHeldForReleaseGate(const APlayerController& PlayerController, const FKey& Key) const
{
#if WITH_EDITOR
	if (DiagnosticPhysicalKeys.Contains(Key))
	{
		return true;
	}
#endif
	const TOptional<bool> Physical = ReadPhysicalKeyDown(Key);
	return Physical.IsSet() ? Physical.GetValue() : PlayerController.IsInputKeyDown(Key);
}

#if WITH_EDITOR
void UAcBridgeInput::SetDiagnosticPhysicalKeyHeld(const FKey& Key, bool bHeld)
{
	if (bHeld)
	{
		DiagnosticPhysicalKeys.Add(Key);
	}
	else
	{
		DiagnosticPhysicalKeys.Remove(Key);
	}
}
#endif

bool UAcBridgeInput::HasActionPressed(FName ActionId) const
{
	return PressedActions.HasPress(ActionId, GFrameCounter) || DecalPressedActions.HasPress(ActionId, GFrameCounter);
}

bool UAcBridgeInput::IsActionHeld(FName ActionId) const
{
	for (const int32 Index : ActiveRuntimeBindings)
	{
		if (RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].ActionId == ActionId)
		{
			return true;
		}
	}
	return false;
}

bool UAcBridgeInput::ConsumeActionPressed(FName ActionId,
	double* OutSourceSeconds, bool bAllowPlayerInput)
{
	// Coalesce a physical press and a plugin press of the same action in one frame.
	const bool bPluginPressed = DecalPressedActions.Consume(ActionId, GFrameCounter, OutSourceSeconds);
	const bool bPlayerPressed = bAllowPlayerInput && PressedActions.Consume(ActionId, GFrameCounter, OutSourceSeconds);
	if (!bPluginPressed && !bPlayerPressed)
	{
		return false;
	}
	LastConsumedActionId = ActionId;
	++ActionConsumptionSerial;
	return true;
}

bool UAcBridgeInput::HasExactCommittedChord(const FAcInputChord& Chord) const
{
	if (!Chord.IsValid())
	{
		return false;
	}
	const EAcInputBindingDevice Device = Chord.IsGamepad() ? EAcInputBindingDevice::Gamepad
		: EAcInputBindingDevice::KeyboardMouse;
	const bool bFound = CommittedBindings.Entries.ContainsByPredicate([&Chord, Device](const FAcInputBindingEntry& Entry)
	{
		return Entry.Device == Device && Entry.Chord.Equals(Chord);
	});
	if (bFound || !OriginalViewKeymap || Device != EAcInputBindingDevice::KeyboardMouse)
	{
		return bFound;
	}
	bool bFoundThird = false;
	OriginalViewKeymap->ForEachThirdChord([&Chord, &bFoundThird](FName, const FAcInputChord& Third)
	{
		bFoundThird |= Third.Equals(Chord);
	});
	return bFoundThird;
}

bool UAcBridgeInput::MatchesCommittedAction(
	FName ActionId, const FKeyEvent& Event) const
{
	const FAcInputActionDefinition* CandidateDefinition =
		AcInputActionCatalog::Find(ActionId);
	if (!bBound || CandidateDefinition == nullptr)
	{
		return false;
	}
	const FKey Key = Event.GetKey();
	const EAcInputBindingDevice Device = Key.IsGamepadKey()
		? EAcInputBindingDevice::Gamepad
		: EAcInputBindingDevice::KeyboardMouse;
	TArray<AcInputActionCatalog::FAcInputKeyCandidate, TInlineAllocator<8>> SameKey;
	TArray<FAcInputChord, TInlineAllocator<3>> ActionChords;
	const auto RecordChord = [&](FName ExistingAction, const FAcInputChord& Chord)
	{
		if (Chord.Key != Key)
		{
			return;
		}
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(ExistingAction);
		if (Definition &&
			AcInputActionCatalog::ContextsOverlap(
				Definition->Context, CandidateDefinition->Context))
		{
			SameKey.Add({Chord, Definition->CombatModes, ExistingAction});
			if (ExistingAction == ActionId)
			{
				ActionChords.Add(Chord);
			}
		}
	};
	for (const FAcInputBindingEntry& Entry : CommittedBindings.Entries)
	{
		if (Entry.Device == Device)
		{
			RecordChord(Entry.ActionId, Entry.Chord);
		}
	}
	if (OriginalViewKeymap && Device == EAcInputBindingDevice::KeyboardMouse)
	{
		OriginalViewKeymap->ForEachThirdChord(RecordChord);
	}
	return ActionChords.ContainsByPredicate([&](const FAcInputChord& Chord)
	{
		return AcInputActionCatalog::WinsKeyPress({Chord, CandidateDefinition->CombatModes, ActionId}, SameKey,
			Event.GetModifierKeys(), CurrentCombatMode);
	});
}

const FAcInputChord* UAcBridgeInput::FindFirstCommittedChord(FName ActionId) const
{
	for (EAcInputBindingDevice Device : {
		EAcInputBindingDevice::KeyboardMouse, EAcInputBindingDevice::Gamepad})
	{
		for (EAcInputBindingSlot Slot : {
			EAcInputBindingSlot::Primary, EAcInputBindingSlot::Secondary})
		{
			const FAcInputChord* ChordValue = CommittedBindings.Find(ActionId, Device, Slot);
			if (ChordValue != nullptr && ChordValue->IsValid())
			{
				return ChordValue;
			}
		}
		if (Device == EAcInputBindingDevice::KeyboardMouse && OriginalViewKeymap)
		{
			const FAcInputChord* Third = OriginalViewKeymap->Find(ActionId, FAcOriginalViewKeymap::SlotCount - 1);
			if (Third && Third->IsValid())
			{
				return Third;
			}
		}
	}
	return nullptr;
}

FString UAcBridgeInput::GetCommittedActionDisplayString(FName ActionId) const
{
	const FAcInputChord* ChordValue = FindFirstCommittedChord(ActionId);
	return ChordValue != nullptr ? ChordValue->ToDisplayString() : FString();
}

FText UAcBridgeInput::GetSlotKeyLabel(FName ActionId) const
{
	// #3718: a slot's corner has a key cap's room, so its key is in short words ("MMB", not "Middle Mouse Button").
	const FAcInputChord* ChordValue = FindFirstCommittedChord(ActionId);
	return ChordValue != nullptr ? FText::FromString(ChordValue->ToShortDisplayString()) : FText::GetEmpty();
}

FText UAcBridgeInput::GetSlotHotkeyLabel(const TCHAR* ActionPrefix, int32 Number) const
{
	if (Number < 1)
	{
		return FText::GetEmpty();
	}
	return GetSlotKeyLabel(FName(*FString::Printf(TEXT("%s.%d"), ActionPrefix, Number)));
}

static bool IsArrowKey(const FKey& Key)
{
	return Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Up || Key == EKeys::Down;
}

bool UAcBridgeInput::IsNumPadKey(const FKey& Key)
{
	return Key == EKeys::NumPadZero || Key == EKeys::NumPadOne || Key == EKeys::NumPadTwo ||
		Key == EKeys::NumPadThree || Key == EKeys::NumPadFour || Key == EKeys::NumPadFive ||
		Key == EKeys::NumPadSix || Key == EKeys::NumPadSeven || Key == EKeys::NumPadEight ||
		Key == EKeys::NumPadNine || Key == EKeys::Decimal || Key == EKeys::Add ||
		Key == EKeys::Subtract || Key == EKeys::Multiply || Key == EKeys::Divide;
}

bool UAcBridgeInput::HandleNumPadKeyDown(const FKeyEvent& Event)
{
	if (!bBound || !IsNumPadKey(Event.GetKey()) || IsGameplayInputSuppressed() || IsGameTextEntryFocused())
	{
		return false;
	}
	bool bHandled = false;
	for (int32 Index = 0; Index < RuntimeBindings.Num(); ++Index)
	{
		const FRuntimeBinding& Runtime = RuntimeBindings[Index];
		if (Runtime.Chord.Key == Event.GetKey() && Runtime.ValueType == EAcInputValueType::Digital &&
			(RuntimeBindingModifiersMatch(Index) || ShouldDeferStanceBinding(Runtime)))
		{
			bHandled = true;
			HeldNumPadKeys.Add(Event.GetKey());
			if (!Event.IsRepeat() && !ActiveRuntimeBindings.Contains(Index))
			{
				OnCatalogStarted(FInputActionValue(true), Index);
			}
		}
	}
	if (bHandled && !Event.IsRepeat())
	{
		RecordNativeMovementKey(Event.GetKey(), IE_Pressed, true);
	}
	return bHandled;
}

FString UAcBridgeInput::DescribeLastPress() const
{
	return LastPress.Describe(FPlatformTime::Seconds());
}

void UAcBridgeInput::NotifyPhysicalKeyPressed(const FKey& Key, bool bIsRepeat)
{
	static const FName Options(TEXT("ui.options"));
	if (!bIsRepeat && !Key.IsGamepadKey() && RuntimeBindings.ContainsByPredicate(
		[&Key](const FRuntimeBinding& Binding)
		{
			return Binding.Chord.Key == Key && Binding.ActionId == Options;
		}))
	{
		// Key-up and modifier changes can arrive before Enhanced Input handles this press.
		OptionsKeyPresses.Add(Key, {CurrentModifierKeys, GFrameCounter});
	}
	if (IsArrowKey(Key))
	{
		HeldArrowKeys.Add(Key);
		RefreshOriginalViewAlternateArrows();
	}
}

bool UAcBridgeInput::IsAlternateCameraHeld() const
{
	for (const int32 Index : ActiveRuntimeBindings)
	{
		if (RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].ActionId == TEXT("camera.alternate_mode"))
		{
			return true;
		}
	}
	for (const int32 Index : ActiveDecalBindings)
	{
		if (DecalBindings[Index].ActionId == TEXT("camera.alternate_mode"))
		{
			return true;
		}
	}
	return false;
}

bool UAcBridgeInput::IsArrowKeyHeld(const FKey& Key) const
{
	// The key events the input preprocessor saw, or the controller's own key state (keys that reach the game without
	// passing Slate's preprocessors).
	const APlayerController* Controller = BoundPC.Get();
	return DecalKeys.Contains(AcMapKeyboardVirtualKey(Key)) || HeldArrowKeys.Contains(Key) ||
		(Controller && Controller->IsInputKeyDown(Key));
}

void UAcBridgeInput::ReleaseArrowKeyBindings()
{
	TArray<int32> ToRelease;
	for (const int32 Index : ActiveRuntimeBindings)
	{
		const FRuntimeBinding* Runtime = RuntimeBindings.IsValidIndex(Index) ? &RuntimeBindings[Index] : nullptr;
		// An alternate camera key bound to an arrow keeps itself.
		if (Runtime && IsArrowKey(Runtime->Chord.Key) && Runtime->ActionId != TEXT("camera.alternate_mode"))
		{
			ToRelease.Add(Index);
		}
	}
	for (const int32 Index : ToRelease)
	{
		OnCatalogReleased(FInputActionValue(), Index);
	}
}

void UAcBridgeInput::ResumeHeldArrowKeyBindings()
{
	for (int32 Index = 0; Index < RuntimeBindings.Num(); ++Index)
	{
		const FKey& Key = RuntimeBindings[Index].Chord.Key;
		if (IsArrowKey(Key) && IsArrowKeyHeld(Key) && !ActiveRuntimeBindings.Contains(Index))
		{
			// Its own press checks (suppression, modifiers, combat mode) choose whether it fires.
			OnCatalogStarted(FInputActionValue(true), Index);
		}
	}
}

void UAcBridgeInput::NotifyPhysicalKeyReleased(const FKey& Key)
{
	if (HeldArrowKeys.Remove(Key) > 0)
	{
		RefreshOriginalViewAlternateArrows();
	}
	if (HeldNumPadKeys.Remove(Key) > 0)
	{
		RecordNativeMovementKey(Key, IE_Released, true);
	}
	LegacyViewRestoredMovementKeys.Remove(Key);
	KeysRequiringRelease.Remove(Key);
	for (FDeferredStancePress& Press : DeferredStancePresses)
	{
		if (RuntimeBindings.IsValidIndex(Press.BindingIndex) && RuntimeBindings[Press.BindingIndex].Chord.Key == Key)
		{
			Press.bReleased = true;
		}
	}
	TArray<int32> ToRelease;
	for (int32 Index : ActiveRuntimeBindings)
	{
		if (RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].Chord.Key == Key)
		{
			ToRelease.Add(Index);
		}
	}
	for (int32 Index : ToRelease)
	{
		OnCatalogReleased(FInputActionValue(), Index);
	}
	bAwaitingPhysicalRelease = KeysRequiringRelease.Num() > 0 ||
		AnalogAxesRequiringNeutral.Num() > 0;
}

void UAcBridgeInput::RecordNativeMovementKey(const FKey& Key, EInputEvent Event, bool bAcceptGameplay)
{
	if (Event == IE_Released)
	{
		NativeRunModifierKeys.Remove(Key);
		FNativeMovementTap ReleasedTap{};
		if (UnpublishedNativeMovementKeys.RemoveAndCopyValue(Key, ReleasedTap) && bAcceptGameplay &&
			!IsGameplayInputSuppressed() && !IsGameTextEntryFocused() &&
			(!IsArrowKey(Key) || (NativeAlternateCameraKeys.IsEmpty() && !IsAlternateCameraHeld())))
		{
			NativeMovementTaps.Buttons |= ReleasedTap.Buttons;
			NativeMovementTaps.bRunModifier = ReleasedTap.bRunModifier;
		}
		NativeAlternateCameraKeys.Remove(Key);
		return;
	}
	if (Event != IE_Pressed || !bAcceptGameplay || Key.IsGamepadKey() || !UsesNativeGameplayInput() ||
		bAutopilot || IsGameplayInputSuppressed() || IsGameTextEntryFocused())
	{
		return;
	}
	uint32 Directions = 0;
	for (int32 Index = 0; Index < RuntimeBindings.Num(); ++Index)
	{
		const FRuntimeBinding& Binding = RuntimeBindings[Index];
		if (Binding.Chord.Key == Key && ((Binding.BridgeButtonBit & (NativeMovementDirections | AC_IN_RUN)) ||
			Binding.ActionId == TEXT("camera.alternate_mode")) &&
			!IsRuntimeBindingSuppressed(Index) && RuntimeBindingModifiersMatch(Index))
		{
			Directions |= Binding.BridgeButtonBit & NativeMovementDirections;
			if (Binding.BridgeButtonBit == AC_IN_RUN)
			{
				NativeRunModifierKeys.Add(Key);
			}
			if (Binding.ActionId == TEXT("camera.alternate_mode"))
			{
				NativeAlternateCameraKeys.Add(Key);
			}
		}
	}
	if (Directions && (!IsArrowKey(Key) || (NativeAlternateCameraKeys.IsEmpty() && !IsAlternateCameraHeld())))
	{
		UnpublishedNativeMovementKeys.Add(Key, {Directions, !NativeRunModifierKeys.IsEmpty()});
	}
}

void UAcBridgeInput::ClearNativeMovementTaps()
{
	UnpublishedNativeMovementKeys.Reset();
	NativeRunModifierKeys.Reset();
	NativeAlternateCameraKeys.Reset();
	NativeMovementTaps = {};
}

UAcBridgeInput::FNativeMovementTap UAcBridgeInput::TakeNativeMovementTaps()
{
	// Enhanced Input owns holds. Keep only the physical presses it has not published yet.
	for (const int32 Index : ActiveRuntimeBindings)
	{
		const FRuntimeBinding& Binding = RuntimeBindings[Index];
		if (Binding.BridgeButtonBit & NativeMovementDirections)
		{
			UnpublishedNativeMovementKeys.Remove(Binding.Chord.Key);
		}
	}
	FNativeMovementTap Taps = NativeMovementTaps;
	Taps.Buttons &= ~ButtonMask;
	NativeMovementTaps = {};
	return Taps;
}

void UAcBridgeInput::NotifyAnalogInput(const FKey& Key, float Value)
{
	if (FMath::Abs(Value) <= 0.2f)
	{
		AnalogAxesRequiringNeutral.Remove(Key);
		NotifyPhysicalKeyReleased(Key);
	}
}

void UAcBridgeInput::BeginPhysicalReleaseGate(const TCHAR* Source, const FAcInputBindingSet& NextBindings,
	TConstArrayView<FRuntimeBinding> NativeViewBindings)
{
	KeysRequiringRelease.Reset();
	AnalogAxesRequiringNeutral.Reset();
	APlayerController* PC = BoundPC.Get();
	if (PC != nullptr)
	{
		auto RecordChord = [this, PC](const FAcInputChord& ChordValue)
		{
			if (!ChordValue.IsValid())
			{
				return;
			}
			if (ChordValue.Key.IsAnalog())
			{
				if (IsAxisActuated(*PC, ChordValue.Key))
				{
					AnalogAxesRequiringNeutral.Add(ChordValue.Key);
				}
			}
			else if (HeldNumPadKeys.Contains(ChordValue.Key) || IsKeyHeldForReleaseGate(*PC, ChordValue.Key))
			{
				KeysRequiringRelease.Add(ChordValue.Key);
			}
		};
		auto Record = [&RecordChord](const FAcInputBindingSet& Source)
		{
			for (const FAcInputBindingEntry& Entry : Source.Entries)
			{
				RecordChord(Entry.Chord);
			}
		};
		Record(CommittedBindings);
		Record(NextBindings);
		for (const FRuntimeBinding& Previous : RuntimeBindings)
		{
			RecordChord(Previous.Chord);
		}
		if (OriginalViewKeymap)
		{
			OriginalViewKeymap->ForEachThirdChord([&RecordChord](FName, const FAcInputChord& Chord)
			{
				RecordChord(Chord);
			});
		}
		for (const FAcInputActionDefinition& Definition :
			AcInputActionCatalog::Definitions())
		{
			if (!Definition.bRebindable && Definition.bEnhancedInput)
			{
				for (const FAcInputDefaultBinding& DefaultBinding : Definition.Defaults)
				{
					RecordChord(DefaultBinding.Chord);
				}
			}
		}
	}
	bAwaitingPhysicalRelease = KeysRequiringRelease.Num() > 0 ||
		AnalogAxesRequiringNeutral.Num() > 0;
	bReleaseOnlyHeldControls = !NativeViewBindings.IsEmpty();
	if (bAwaitingPhysicalRelease)
	{
		// Name what armed it and what it waits on: a key that never reads released holds its bindings back.
		UE_LOG(LogAcBridgeInput, Log, TEXT("Release gate armed by %s: %s"), Source,
			*DescribeGameplayInputSuppression());
	}
	if (bReleaseOnlyHeldControls)
	{
		CarryNativeViewHolds(NativeViewBindings);
	}
	else
	{
		ReleaseHeldInput();
	}
}

void UAcBridgeInput::CarryNativeViewHolds(TConstArrayView<FRuntimeBinding> NextRuntimeBindings)
{
	TSet<int32> RetainedBindings;
	uint32 RetainedMovement = 0;
	bool bRetainAttack = false;
	for (const int32 Index : ActiveRuntimeBindings)
	{
		if (!RuntimeBindings.IsValidIndex(Index))
		{
			continue;
		}
		const FRuntimeBinding& Previous = RuntimeBindings[Index];
		const uint32 MovementBit = Previous.BridgeButtonBit & NativeMovementButtons;
		const bool bAttack = bAttackKeyHeld && AcInputActionCatalog::AttackHeightOfAction(Previous.ActionId) != 0;
		if ((!MovementBit && !bAttack) || !KeysRequiringRelease.Contains(Previous.Chord.Key))
		{
			continue;
		}
		for (int32 NextIndex = 0; NextIndex < NextRuntimeBindings.Num(); ++NextIndex)
		{
			const FRuntimeBinding& Next = NextRuntimeBindings[NextIndex];
			if (Next.ActionId == Previous.ActionId && Next.Chord.Equals(Previous.Chord) &&
				RuntimeBindingModifiersMatch(Next, NextRuntimeBindings, CurrentModifierKeys))
			{
				RetainedBindings.Add(NextIndex);
				RetainedMovement |= MovementBit;
				bRetainAttack |= bAttack;
				break;
			}
		}
	}

	// Retain the active lanes without replaying a Started event. Keys already down
	// stay gated until release, including numpad keys tracked only by the preprocessor.
	TSet<FKey> NumPadKeys = MoveTemp(HeldNumPadKeys);
	ReleaseHeldInput(RetainedMovement, bRetainAttack);
	HeldNumPadKeys = MoveTemp(NumPadKeys);
	ActiveRuntimeBindings = MoveTemp(RetainedBindings);
}

void UAcBridgeInput::ReconcilePhysicalReleaseGate()
{
	APlayerController* PC = BoundPC.Get();
	if (PC == nullptr)
	{
		KeysRequiringRelease.Reset();
		AnalogAxesRequiringNeutral.Reset();
		bAwaitingPhysicalRelease = false;
		return;
	}
	for (auto It = KeysRequiringRelease.CreateIterator(); It; ++It)
	{
		if (!IsKeyHeldForReleaseGate(*PC, *It) && !(bReleaseOnlyHeldControls && HeldNumPadKeys.Contains(*It)))
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = AnalogAxesRequiringNeutral.CreateIterator(); It; ++It)
	{
		if (!IsAxisActuated(*PC, *It))
		{
			It.RemoveCurrent();
		}
	}
	bAwaitingPhysicalRelease = KeysRequiringRelease.Num() > 0 ||
		AnalogAxesRequiringNeutral.Num() > 0;
}

TArray<FAcHeldKeyState> UAcBridgeInput::CollectHeldKeyStates() const
{
	struct FModifier
	{
		FKey Key;
		bool bSlateDown = false;
	};
	const FModifier Modifiers[] = {
		{EKeys::LeftShift, CurrentModifierKeys.IsLeftShiftDown()},
		{EKeys::RightShift, CurrentModifierKeys.IsRightShiftDown()},
		{EKeys::LeftControl, CurrentModifierKeys.IsLeftControlDown()},
		{EKeys::RightControl, CurrentModifierKeys.IsRightControlDown()},
		{EKeys::LeftAlt, CurrentModifierKeys.IsLeftAltDown()},
		{EKeys::RightAlt, CurrentModifierKeys.IsRightAltDown()},
	};
	TArray<FKey> Keys;
	for (const FModifier& Modifier : Modifiers)
	{
		Keys.Add(Modifier.Key);
	}
	for (const FRuntimeBinding& Binding : RuntimeBindings)
	{
		const FKey& Key = Binding.Chord.Key;
		if (Key.IsValid() && !Key.IsAnalog() && !Key.IsGamepadKey() && !Key.IsTouch())
		{
			Keys.AddUnique(Key);
		}
	}
	const APlayerController* PC = BoundPC.Get();
	TArray<FAcHeldKeyState> States;
	for (const FKey& Key : Keys)
	{
		FAcHeldKeyState State;
		State.Key = Key.GetFName().ToString();
		State.bEngineDown = PC && PC->IsInputKeyDown(Key);
		for (const FModifier& Modifier : Modifiers)
		{
			if (Modifier.Key == Key)
			{
				State.SlateModifierDown = Modifier.bSlateDown;
			}
		}
		State.OsDown = ReadPhysicalKeyDown(Key);
		State.bAwaitingRelease = KeysRequiringRelease.Contains(Key);
		for (const int32 Index : ActiveRuntimeBindings)
		{
			if (RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].Chord.Key == Key)
			{
				State.bBindingActive = true;
				break;
			}
		}
		if (State.bEngineDown || State.SlateModifierDown.Get(false) || State.OsDown.Get(false) || State.bAwaitingRelease ||
			State.bBindingActive)
		{
			States.Add(MoveTemp(State));
		}
	}
	return States;
}

bool UAcBridgeInput::IsRunKeyHeld() const
{
	return (ButtonMask & AC_IN_RUN) != 0;
}

FString UAcBridgeInput::DescribeGameplayInputSuppression() const
{
	TArray<FString> Reasons;
	const auto Add = [&Reasons](bool bSet, const TCHAR* Reason)
	{
		if (bSet)
		{
			Reasons.Add(Reason);
		}
	};
	Add(bModalInputBlocked, TEXT("modal"));
	Add(bReviewInputBlocked, TEXT("review"));
	Add(bCinematicInputBlocked, TEXT("cinematic"));
	Add(bLegacyViewInputBlocked, TEXT("original_view"));
	Add(bEjectedInputBlocked, TEXT("ejected"));
	Add(bApplicationInactive, TEXT("application_inactive"));
	Add(bTextEntryInputBlocked, TEXT("text_entry"));
	Add(bRetailKeyboardInputBlocked, TEXT("retail_keyboard"));
	if (bAwaitingPhysicalRelease)
	{
		TArray<FString> Keys;
		for (const FKey& Key : KeysRequiringRelease)
		{
			Keys.Add(Key.ToString());
		}
		for (const FKey& Axis : AnalogAxesRequiringNeutral)
		{
			Keys.Add(Axis.ToString());
		}
		Reasons.Add(FString::Printf(TEXT("release_gate%s[%s]"),
			bReleaseOnlyHeldControls ? TEXT("(held_only)") : TEXT(""), *FString::Join(Keys, TEXT(","))));
	}
	return Reasons.IsEmpty() ? FString(TEXT("none")) : FString::Join(Reasons, TEXT(" "));
}

void UAcBridgeInput::ReconcileActivePhysicalState()
{
	APlayerController* PC = BoundPC.Get();
	if (PC == nullptr)
	{
		ReleaseHeldInput();
		return;
	}
	TArray<int32> ToRelease;
	for (int32 Index : ActiveRuntimeBindings)
	{
		if (!RuntimeBindings.IsValidIndex(Index))
		{
			ToRelease.Add(Index);
			continue;
		}
		const FKey Key = RuntimeBindings[Index].Chord.Key;
		bool bActuated = false;
		if (LegacyViewRestoredMovementKeys.Contains(Key))
		{
#if PLATFORM_WINDOWS
			const uint32 VirtualKey = AcMapKeyboardVirtualKey(Key);
			bActuated = VirtualKey != 0u
				? (::GetAsyncKeyState(static_cast<int32>(VirtualKey)) & 0x8000) != 0
				: PC->IsInputKeyDown(Key);
#else
			bActuated = PC->IsInputKeyDown(Key);
#endif
			if (!bActuated) LegacyViewRestoredMovementKeys.Remove(Key);
		}
		else
		{
			bActuated = HeldNumPadKeys.Contains(Key) || (Key.IsAnalog()
				? IsAxisActuated(*PC, Key)
				: PC->IsInputKeyDown(Key));
		}
		if (!bActuated)
		{
			ToRelease.Add(Index);
		}
	}
	for (int32 Index : ToRelease)
	{
		OnCatalogReleased(FInputActionValue(), Index);
	}
}

bool UAcBridgeInput::IsRuntimeBindingSuppressed(int32 BindingIndex) const
{
	if (!RuntimeBindings.IsValidIndex(BindingIndex))
	{
		return true;
	}
	const FRuntimeBinding& Binding = RuntimeBindings[BindingIndex];
	const bool bViewSwitch = Binding.ActionId == AcLegacyViewPrivate::OriginalViewToggleAction;
	if (bViewSwitch ? IsViewSwitchSuppressed() : IsGameplayInputSuppressedOutsideRetailKeyboard())
	{
		return true;
	}
	// These also close the keyboard dialog if the player has clicked back into the viewport.
	if (bRetailKeyboardInputBlocked && !bViewSwitch && Binding.ActionId != TEXT("ui.options"))
	{
		return true;
	}
	const FKey Key = Binding.Chord.Key;
	return KeysRequiringRelease.Contains(Key) || AnalogAxesRequiringNeutral.Contains(Key);
}

void UAcBridgeInput::RecordSuppressedRuntimeControl(int32 BindingIndex)
{
	if (!bAwaitingPhysicalRelease || bReleaseOnlyHeldControls || !RuntimeBindings.IsValidIndex(BindingIndex))
	{
		return;
	}
	const FKey Key = RuntimeBindings[BindingIndex].Chord.Key;
	if (Key.IsAnalog())
	{
		AnalogAxesRequiringNeutral.Add(Key);
	}
	else if (const APlayerController* Controller = BoundPC.Get();
		Controller && (HeldNumPadKeys.Contains(Key) || IsKeyHeldForReleaseGate(*Controller, Key)))
	{
		KeysRequiringRelease.Add(Key);
	}
}

bool UAcBridgeInput::RuntimeBindingModifiersMatch(int32 BindingIndex) const
{
	return RuntimeBindings.IsValidIndex(BindingIndex) &&
		RuntimeBindingModifiersMatch(RuntimeBindings[BindingIndex], RuntimeBindings, CurrentModifierKeys);
}

bool UAcBridgeInput::RuntimeBindingModifiersMatch(const FRuntimeBinding& Candidate,
	TConstArrayView<FRuntimeBinding> Candidates, const FModifierKeysState& Modifiers,
	TOptional<EAcInputCombatModes> ResolvedAttackMode) const
{
	TArray<AcInputActionCatalog::FAcInputKeyCandidate, TInlineAllocator<8>> SameKey;
	bool bHasAttackBinding = false;
	for (const FRuntimeBinding& Runtime : Candidates)
	{
		if (Runtime.Chord.Key == Candidate.Chord.Key &&
			AcInputActionCatalog::ContextsOverlap(Runtime.Context, Candidate.Context))
		{
			SameKey.Add({Runtime.Chord, Runtime.CombatModes, Runtime.ActionId});
			bHasAttackBinding |= AcInputActionCatalog::AttackHeightOfAction(Runtime.ActionId) != 0;
		}
	}
	EAcInputCombatModes BindingMode = CurrentCombatMode;
	if (bHasAttackBinding && BindingMode == EAcInputCombatModes::Peace &&
		!(StanceToggleFrame == GFrameCounter && StanceToggleKey == Candidate.Chord.Key))
	{
		BindingMode = ResolvedAttackMode.IsSet() ? ResolvedAttackMode.GetValue() : ReadPhysicalAttackBindingMode();
	}
	// #3698: also the combat-mode rule: a binding outside its modes, or under a mode-specific one, does not fire.
	return AcInputActionCatalog::WinsKeyPress({Candidate.Chord, Candidate.CombatModes, Candidate.ActionId}, SameKey,
		Modifiers, BindingMode);
}

EAcInputCombatModes UAcBridgeInput::ReadPhysicalAttackBindingMode() const
{
	if (const UAcLobbyDomain* Lobby = NativeLobby.Get(); Lobby && CurrentCombatMode == EAcInputCombatModes::Peace)
	{
		return AcInputActionCatalog::CombatModeFromRetail(Lobby->ReadNativePhysicalAttackBindingMode());
	}
	return CurrentCombatMode;
}

bool UAcBridgeInput::ShouldDeferStanceBinding(const FRuntimeBinding& Binding) const
{
	if (CurrentCombatMode != EAcInputCombatModes::Peace || !UsesNativeGameplayInput() ||
		Binding.ValueType != EAcInputValueType::Digital || Binding.ActionId == TEXT("combat.toggle") ||
		!Binding.Chord.MatchesModifiers(CurrentModifierKeys, /*bAllowAdditionalModifiers=*/true))
	{
		return false;
	}
	return RuntimeBindings.ContainsByPredicate([&](const FRuntimeBinding& Other)
	{
		return Other.Chord.Key == Binding.Chord.Key && AcInputActionCatalog::ContextsOverlap(Other.Context, Binding.Context) &&
			AcInputActionCatalog::AttackHeightOfAction(Other.ActionId) != 0 &&
			Other.Chord.MatchesModifiers(CurrentModifierKeys, /*bAllowAdditionalModifiers=*/true);
	});
}

void UAcBridgeInput::DispatchDeferredStanceBindings()
{
	if (DeferredStancePresses.IsEmpty())
	{
		return;
	}
	const EAcInputCombatModes AttackMode = ReadPhysicalAttackBindingMode();
	while (!DeferredStancePresses.IsEmpty())
	{
		const FDeferredStancePress Press = DeferredStancePresses[0];
		DeferredStancePresses.RemoveAt(0, EAllowShrinking::No);
		if (Press.Frame == GFrameCounter)
		{
			const uint64 BindingGeneration = CommittedBindingsGeneration;
			DispatchCatalogStarted(FInputActionValue(true), Press.BindingIndex, Press.Modifiers, AttackMode);
			if (Press.bReleased && BindingGeneration == CommittedBindingsGeneration &&
				ActiveRuntimeBindings.Contains(Press.BindingIndex))
			{
				DispatchCatalogReleased(FInputActionValue(), Press.BindingIndex);
			}
		}
	}
}

void UAcBridgeInput::OnCatalogStarted(const FInputActionValue& Value, int32 BindingIndex)
{
	if (!RuntimeBindings.IsValidIndex(BindingIndex))
	{
		return;
	}
	const FRuntimeBinding& Binding = RuntimeBindings[BindingIndex];
	const FOptionsKeyPress* Press = OptionsKeyPresses.Find(Binding.Chord.Key);
	// The viewport may process input on the next frame. An older press cannot match a new action.
	const FModifierKeysState Modifiers = Press && GFrameCounter - Press->Frame <= 1
		? Press->Modifiers : CurrentModifierKeys;
	if (!IsRuntimeBindingSuppressed(BindingIndex) && !IsGameTextEntryFocused() &&
		ShouldDeferStanceBinding(Binding))
	{
		// The attack and any peace action on its key must see the same stance regardless of callback order.
		DeferredStancePresses.Add({GFrameCounter, BindingIndex, Modifiers});
		return;
	}
	DispatchCatalogStarted(Value, BindingIndex, Modifiers);
}

void UAcBridgeInput::DispatchCatalogStarted(const FInputActionValue& Value, int32 BindingIndex,
	const FModifierKeysState& Modifiers, TOptional<EAcInputCombatModes> ResolvedAttackMode)
{
	if (IsRuntimeBindingSuppressed(BindingIndex) || IsGameTextEntryFocused() ||
		IsGamepadBindingHeldByUi(RuntimeBindings[BindingIndex]) ||
		!RuntimeBindingModifiersMatch(RuntimeBindings[BindingIndex], RuntimeBindings, Modifiers, ResolvedAttackMode))
	{
		RecordSuppressedRuntimeControl(BindingIndex);
		return;
	}
	const FRuntimeBinding& Runtime = RuntimeBindings[BindingIndex];
	// #5943: while the alternate camera key is held the arrows turn the camera (ApplyHeldCameraKeys), as retail's
	// CameraAlternateControls map takes them over the movement map; their own bindings do not fire.
	if (IsArrowKey(Runtime.Chord.Key) && IsAlternateCameraHeld())
	{
		return;
	}
	LastActivatedActionId = Runtime.ActionId;
	++ActionActivationSerial;
	if (UsesNativeGameplayInput() && Runtime.ActionId == TEXT("combat.toggle"))
	{
		if (RequestCombatToggle(1))
		{
			StanceToggleKey = Runtime.Chord.Key;
			StanceToggleFrame = GFrameCounter;
		}
		return;
	}
	if (UsesNativeGameplayInput() && AcInputActionCatalog::AttackHeightOfAction(Runtime.ActionId) != 0)
	{
		ActiveRuntimeBindings.Add(BindingIndex);
	}
	if (IsGamepadZoomButton(Runtime))
	{
		if (!IsGamepadZoomHeld())
		{
			GamepadZoom.Press();
		}
		ActiveRuntimeBindings.Add(BindingIndex);
		return;
	}
	if (DispatchGamepadBinding(Runtime.ActionId) || DispatchNativeBinding(Runtime, false))
	{
		return;
	}
	bool bWasActionActive = false;
	for (int32 Existing : ActiveRuntimeBindings)
	{
		bWasActionActive = bWasActionActive ||
			(RuntimeBindings.IsValidIndex(Existing) &&
			 RuntimeBindings[Existing].ActionId == Runtime.ActionId);
	}
	ActiveRuntimeBindings.Add(BindingIndex);
	if (Runtime.BridgeButtonBit != 0)
	{
		RecomputeBridgeButton(Runtime.BridgeButtonBit);
	}
	else if (Runtime.ActionId == TEXT("camera.look") && !bWasActionActive)
	{
		if (!bUseNativeOriginalViewCamera || Runtime.Chord.Key != EKeys::RightMouseButton || bOriginalViewMouseTurning)
		{
			OnLookPressed(Value);
		}
	}
	else if (Runtime.ActionId == TEXT("world.use"))
	{
		OnUsePressed(Value);
	}
	else if (DispatchCameraBinding(Runtime.ActionId) || (!bWasActionActive && DispatchOriginalViewCameraAdjustment(Runtime.ActionId, true)))
	{
	}
	else if (Runtime.ActionId.ToString().StartsWith(TEXT("camera.rotate_")) ||
		Runtime.ActionId == TEXT("camera.move_toward") || Runtime.ActionId == TEXT("camera.move_away"))
	{
		// Held: ApplyHeldCameraKeys reads them from ActiveRuntimeBindings each tick.
	}
	else if (Runtime.ActionId == TEXT("camera.alternate_mode"))
	{
		// Held, read through IsAlternateCameraHeld; it takes the arrows from whatever they held.
		if (!bWasActionActive)
		{
			BeginOriginalViewAlternateLook();
		}
		ReleaseArrowKeyBindings();
		RefreshOriginalViewAlternateArrows();
		RecomputeDecalButtons();
	}
	else if (Runtime.RetailAction != 0u)
	{
		// #3698: retail's own handler runs it, as on a key press (the release sends nothing: retail's binds a
		// press, and a second event would run the action again).
		if (Writer != nullptr)
		{
			Writer->QueueRetailAction(Runtime.RetailAction, Runtime.RetailInputMap, true);
		}
	}
	else if (const int32 AttackHeight = AcInputActionCatalog::AttackHeightOfAction(Runtime.ActionId))
	{
		// #3698: retail's attack keys hold the attack (press builds power, release attacks), as the bar's buttons do.
		SetAttackSourceHeld(bAttackKeyHeld, AttackHeight, true);
	}
	else
	{
		PressedActions.Record(Runtime.ActionId, GFrameCounter,
			FPlatformTime::Seconds());
	}
}

void UAcBridgeInput::OnCatalogTriggered(const FInputActionValue& Value, int32 BindingIndex)
{
	if (!RuntimeBindings.IsValidIndex(BindingIndex))
	{
		return;
	}
	const FRuntimeBinding& Runtime = RuntimeBindings[BindingIndex];
	if (Runtime.ValueType == EAcInputValueType::Axis2D)
	{
		if (IsRuntimeBindingSuppressed(BindingIndex) || !RuntimeBindingModifiersMatch(BindingIndex))
		{
			RecordSuppressedRuntimeControl(BindingIndex);
		}
		else if (!IsGameTextEntryFocused() && !IsGamepadBindingHeldByUi(Runtime))
		{
			FVector2D Stick = Value.Get<FVector2D>();
			if (Runtime.Chord.Key == EKeys::Gamepad_Right2D)
			{
				// FSceneViewport::OnAnalogValueChanged turns the right stick's Y over on its way to the game, and only its.
				Stick.Y = -Stick.Y;
			}
			RecordStick(Runtime.ActionId, Stick);
		}
		return;
	}
	if (Runtime.ValueType == EAcInputValueType::Axis1D)
	{
		if (!IsRuntimeBindingSuppressed(BindingIndex) &&
			RuntimeBindingModifiersMatch(BindingIndex))
		{
			if (!bUseNativeOriginalViewCamera && Runtime.ActionId == TEXT("camera.zoom") &&
				!IsGamepadBindingHeldByUi(Runtime) &&
				(!OriginalViewKeymap || Runtime.Chord.Key != EKeys::MouseWheelAxis ||
					OriginalViewKeymap->HasWheelZoomBinding(Value.Get<float>() > 0.0f)))
			{
				OnZoom(Value);
			}
		}
		else
		{
			RecordSuppressedRuntimeControl(BindingIndex);
		}
	}
}

void UAcBridgeInput::OnCatalogReleased(const FInputActionValue& Value, int32 BindingIndex)
{
	if (!RuntimeBindings.IsValidIndex(BindingIndex))
	{
		return;
	}
	bool bDeferred = false;
	for (FDeferredStancePress& Press : DeferredStancePresses)
	{
		if (Press.BindingIndex == BindingIndex)
		{
			Press.bReleased = true;
			bDeferred = true;
		}
	}
	if (!bDeferred || ActiveRuntimeBindings.Contains(BindingIndex))
	{
		DispatchCatalogReleased(Value, BindingIndex);
	}
}

void UAcBridgeInput::DispatchCatalogReleased(const FInputActionValue& Value, int32 BindingIndex)
{
	const FRuntimeBinding Runtime = RuntimeBindings[BindingIndex];
	const bool bWasActive = ActiveRuntimeBindings.Remove(BindingIndex) > 0;
	if (bWasActive && DispatchOriginalViewCameraAdjustment(Runtime.ActionId, false))
	{
		return;
	}
	if (bWasActive && Runtime.ActionId == TEXT("gamepad.target_previous"))
	{
		ReleaseGamepadZoom(Runtime, BindingIndex);
		return;
	}
	if (Runtime.BridgeButtonBit != 0)
	{
		RecomputeBridgeButton(Runtime.BridgeButtonBit);
	}
	else if (bWasActive && Runtime.ActionId == TEXT("camera.alternate_mode"))
	{
		for (const int32 Existing : ActiveRuntimeBindings)
		{
			if (RuntimeBindings.IsValidIndex(Existing) && RuntimeBindings[Existing].ActionId == Runtime.ActionId)
			{
				return;
			}
		}
		EndOriginalViewAlternateLook();
		RefreshOriginalViewAlternateArrows();
		// #5943: let go, an arrow still held is its own binding's again, as if pressed now.
		if (!IsAlternateCameraHeld())
		{
			ResumeHeldArrowKeyBindings();
			RecomputeDecalButtons();
		}
	}
	else if (Runtime.ActionId == TEXT("camera.look"))
	{
		bool bStillActive = false;
		for (int32 Existing : ActiveRuntimeBindings)
		{
			bStillActive = bStillActive ||
				(RuntimeBindings.IsValidIndex(Existing) &&
				 RuntimeBindings[Existing].ActionId == TEXT("camera.look"));
		}
		if (!bStillActive)
		{
			OnLookReleased(Value);
		}
	}
	else if (bWasActive && AcInputActionCatalog::AttackHeightOfAction(Runtime.ActionId) != 0)
	{
		// The attack goes when the last attack key held lets go (release ignores the height); a press that did not
		// fire (another mode's key) lets go of nothing.
		bool bStillHeld = false;
		for (int32 Existing : ActiveRuntimeBindings)
		{
			bStillHeld = bStillHeld || (RuntimeBindings.IsValidIndex(Existing) &&
				AcInputActionCatalog::AttackHeightOfAction(RuntimeBindings[Existing].ActionId) != 0);
		}
		if (!bStillHeld)
		{
			SetAttackSourceHeld(bAttackKeyHeld, AC_ATK_HEIGHT_MEDIUM, false);
		}
	}
}

void UAcBridgeInput::RecomputeBridgeButton(uint32 Bit)
{
	bool bHeld = false;
	for (int32 Index : ActiveRuntimeBindings)
	{
		if (RuntimeBindings.IsValidIndex(Index) &&
			RuntimeBindings[Index].BridgeButtonBit == Bit)
		{
			bHeld = true;
			break;
		}
	}
	if (bHeld) { ButtonMask |= Bit; }
	else { ButtonMask &= ~Bit; }
}
