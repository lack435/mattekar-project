// UAcBridgeInput's gamepad play (#9506): the default pad buttons laid over the player's bindings, the two sticks, and
// the pad's own actions. AcGamepad.h holds the switch, the scheme and the stick maths.

#include "AcBridgeInput.h"

#include "AcAppFocus.h"
#include "AcBridgeSubsystem.h"
#include "AcGamepadCrossDomain.h"
#include "AcGamepadLoot.h"
#include "AcGamepadSight.h"
#include "AcGamepadUseHintDomain.h"
#include "AcInventoryDomain.h"
#include "AcLobbyDomain.h"
#include "AcNativeSession.h"
#include "AcNativeSessionTypes.h"
#include "AcObjectMirror.h"
#include "AcShellGamepad.h"
#include "AcUiFocusPolicy.h"
#include "AcUiThemeOverlays.h"
#include "AcUiWindowManager.h"
#include "Algo/AnyOf.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "InputActionValue.h"
#include "Kit/AcOnScreenKeyboard.h"
#include "Kit/AcUiConfirmation.h"
#include "Kit/AcUiContextMenu.h"
#include "Kit/AcUiDropdown.h"
#include "MattekarCursorSubsystem.h"
#include "MattekarSettingsSubsystem.h"

THIRD_PARTY_INCLUDES_START
#include "ac_bridge_protocol.h"
THIRD_PARTY_INCLUDES_END

EAcInputDevice UAcBridgeInput::GetLastInputDevice() const
{
	return AcGamepad::IsEnabled() ? DeviceTracker.Get() : EAcInputDevice::MouseKeyboard;
}

void UAcBridgeInput::SetGamepadSettings(const FAcGamepadSettings& Settings)
{
	GamepadSettings = Settings.Validated();
}

bool UAcBridgeInput::CommitPlayerBindings(FAcInputBindingSet Player, EBindingUpdateReason Reason)
{
	bGamepadApplied = AcGamepad::IsEnabled();
	bModKeysApplied = AcUiThemeOverlays::AreModsEnabled();
	if (!bGamepadApplied)
	{
		UnlayeredBindings.Reset();
		return CommitBindings(Player, Reason);
	}
	Player.ValidateAndRepair();
	FAcInputBindingSet Live = Player;
	AcGamepad::LayDefaultButtons(Live);
	UnlayeredBindings = MoveTemp(Player);
	return CommitBindings(Live, Reason);
}

void UAcBridgeInput::FollowGamepadSwitch()
{
	if (!AcGamepad::IsEnabled())
	{
		// Before this tick's sticks are read; the domain would only end the lock after them.
		GamepadLockOn.Follow({}, 0.0f);
		LookStick = {};
		MoveStick = {};
	}
	// #10577: a mod's hotkeys go and come back with ac.UiMods the same way.
	if (!bOriginalViewBindings && (bGamepadApplied != AcGamepad::IsEnabled() ||
		bModKeysApplied != AcUiThemeOverlays::AreModsEnabled()))
	{
		GamepadMovement.Reset();
		CommitPlayerBindings(UnlayeredBindings.Get(CommittedBindings), EBindingUpdateReason::GamepadSwitch);
	}
}

bool UAcBridgeInput::IsAxisActuated(const APlayerController& PlayerController, const FKey& Key) const
{
	if (AcGamepad::IsWholeStick(Key))
	{
		return PlayerController.PlayerInput &&
			PlayerController.PlayerInput->GetRawVectorKeyValue(Key).Size2D() > GamepadSettings.StickDeadZone;
	}
	return FMath::Abs(PlayerController.GetInputAnalogKeyState(Key)) > 0.2f;
}

bool UAcBridgeInput::HasWorldForGamepad() const
{
#if WITH_DEV_AUTOMATION_TESTS
	if (InWorldOverrideForTest.IsSet())
	{
		return InWorldOverrideForTest.GetValue();
	}
#endif
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	return Lobby ? Lobby->FindNativeInWorldSession() != nullptr : Writer != nullptr;
}

bool UAcBridgeInput::IsGamepadOutsideWorld() const
{
	if (!HasWorldForGamepad())
	{
		return true;
	}
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<SWidget> Focused = Slate.GetUserFocusedWidget(0);
	if (!Focused)
	{
		return false;
	}
	const UAcUiWindowManager* Windows = UAcUiWindowManager::Get(World.Get());
	return AcUiFocusPolicy::IsInsideShellWidget(Focused) || AcUiFocusPolicy::IsTextEntryWidget(*Focused) ||
		AcUiFocusPolicy::IsInsideKeyboardOwner(Slate, *Focused) ||
		(Windows && Windows->IsInsideKeyboardClaimScope(Focused));
}

bool UAcBridgeInput::IsGamepadBindingHeldByUi(const FRuntimeBinding& Binding) const
{
	// Cancel answers a prompt and the menus open over one, so only the world's own actions wait.
	static const FName Cancel(TEXT("gamepad.cancel"));
	return Binding.Chord.Key.IsGamepadKey() && Binding.Context == EAcInputContext::Gameplay &&
		Binding.ActionId != Cancel && AcGamepad::IsEnabled() && IsGamepadOutsideWorld();
}

void UAcBridgeInput::ReleaseGamepadBindingsHeldByUi()
{
	if (!AcGamepad::IsEnabled() || !IsGamepadOutsideWorld())
	{
		return;
	}
	MoveStick = {};
	LookStick = {};
	GamepadMovement.Reset();
	if (ActiveRuntimeBindings.IsEmpty())
	{
		return;
	}
	TArray<int32> ToRelease;
	for (const int32 Index : ActiveRuntimeBindings)
	{
		if (RuntimeBindings.IsValidIndex(Index) && IsGamepadBindingHeldByUi(RuntimeBindings[Index]))
		{
			ToRelease.Add(Index);
		}
	}
	for (const int32 Index : ToRelease)
	{
		DispatchCatalogReleased(FInputActionValue(), Index);
	}
}

void UAcBridgeInput::RecordStick(FName ActionId, const FVector2D& Value)
{
	FGamepadStick* Stick = ActionId == TEXT("gamepad.move") ? &MoveStick
		: ActionId == TEXT("gamepad.look") ? &LookStick : nullptr;
	if (!Stick)
	{
		return;
	}
	// Two sticks may share an action: the one pushed further speaks.
	if (Stick->Frame != GFrameCounter || Value.SizeSquared() > Stick->Value.SizeSquared())
	{
		*Stick = {Value, GFrameCounter};
	}
}

FVector2D UAcBridgeInput::ReadStick(const FGamepadStick& Stick) const
{
	if (DoGamepadWheelsHoldSticks() || (&Stick == &LookStick && GamepadTabWheel.HoldsSticks()))
	{
		return FVector2D::ZeroVector;
	}
	// Enhanced Input reports a stick every frame it is off center, and says nothing when a flush drops it.
	return Stick.Frame + 1 >= GFrameCounter
		? AcGamepad::ApplyDeadZone(Stick.Value, GamepadSettings.StickDeadZone) : FVector2D::ZeroVector;
}

void UAcBridgeInput::ApplyLookStick(float DeltaSeconds)
{
	const bool bCameraIsOurs = !bUseNativeOriginalViewCamera && !GamepadCursor.IsOn();
	if (GamepadZoom.IsHeld() && (!bCameraIsOurs || !IsGamepadZoomHeld()))
	{
		// The button's binding went, or the camera did: nothing is picked as it is let go.
		GamepadZoom.Release();
	}
	const FVector2D Stick = ReadStick(LookStick);
	if (const float Zoom = GamepadZoom.Follow(Stick, DeltaSeconds))
	{
		ZoomCamera(-Zoom * KeyZoomCmPerSecond * DeltaSeconds);
	}
	const FVector2D Rate = GamepadZoom.HasStick() ? FVector2D::ZeroVector : AcGamepad::LookRate(Stick, GamepadSettings);
	const bool bLockedOn = GamepadLockOn.IsLocked() && CameraHeadingDeg.IsSet();
	if ((Rate.IsZero() && !bLockedOn) || !bCameraIsOurs)
	{
		return;
	}
	// A locked target has the camera's turning; the stick keeps its tilt.
	PendingOrbitYawDelta += bLockedOn ? GamepadLockOn.TurnCamera(CameraHeadingDeg.GetValue() - 90.0f, DeltaSeconds)
		: static_cast<float>(Rate.X) * DeltaSeconds;
	bOrbitRotated = true;
	PitchDeg = ClampCameraPitch(PitchDeg + static_cast<float>(Rate.Y) * DeltaSeconds);
}

static const FName PreviousTargetAction(TEXT("gamepad.target_previous"));

bool UAcBridgeInput::IsGamepadZoomButton(const FRuntimeBinding& Binding) const
{
	// Over a held trigger's set of shortcuts, or with the free cursor on, the button only targets, at the press.
	return Binding.ActionId == PreviousTargetAction && Binding.Chord.Key.IsGamepadKey() &&
		!AcGamepad::IsWholeStick(AcGamepad::WholeStick(Binding.Chord.Key)) && !bUseNativeOriginalViewCamera &&
		GamepadCrosses.GetSet() == EAcGamepadCrossSet::None && !GamepadCursor.IsOn();
}

bool UAcBridgeInput::IsGamepadZoomHeld() const
{
	return Algo::AnyOf(ActiveRuntimeBindings, [this](int32 Index)
	{
		return RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].ActionId == PreviousTargetAction;
	});
}

void UAcBridgeInput::ReleaseGamepadZoom(const FRuntimeBinding& Binding, int32 BindingIndex)
{
	// With two buttons on it, the last one let go speaks for both.
	if (IsGamepadZoomHeld())
	{
		return;
	}
	const bool bTap = GamepadZoom.Release();
	if (bTap && !GamepadCursor.IsOn() && !IsRuntimeBindingSuppressed(BindingIndex) && !IsGameTextEntryFocused() &&
		!IsGamepadBindingHeldByUi(Binding))
	{
		DispatchGamepadBinding(Binding.ActionId);
	}
}

TOptional<float> UAcBridgeInput::ApplyMoveStick(uint32& InOutButtons, float DeltaSeconds)
{
	constexpr uint32 Directions = AC_IN_FORWARD | AC_IN_BACKWARD | AC_IN_TURN_LEFT | AC_IN_TURN_RIGHT |
		AC_IN_STRAFE_LEFT | AC_IN_STRAFE_RIGHT;
	// Held keys and a mouse that turns the character win; the native session alone takes a heading with a gait.
	if (!UsesNativeGameplayInput() || !bHaveCharHeading || !CameraHeadingDeg.IsSet() || bUseNativeOriginalViewCamera ||
		(InOutButtons & Directions) || IsMouseLookTurning() || GamepadCursor.IsOn())
	{
		if (GamepadCursor.IsOn())
		{
			GamepadLockOn.Pause();
		}
		GamepadMovement.Reset();
		return {};
	}
	FAcGamepadMovement::FFacts Facts;
	Facts.FacingDeg = GamepadLockOn.IsLocked() ? GamepadLockOn.GetTargetHeading() : CameraHeadingDeg;
	Facts.CharacterHeadingDeg = CharHeadingDeg;
	// The gait modifier, held, walks as it does for a keyboard player who runs by default.
	Facts.Gait = (InOutButtons & AC_IN_RUN) ? EAcGamepadGait::Walk
		: GamepadSettings.bLightPushWalks ? EAcGamepadGait::ByPush : EAcGamepadGait::Run;
	Facts.bAutorun = IsGamepadSteeringAutorun();
	const TOptional<FAcGamepadMovement::FCommand> Command = GamepadMovement.Update(ReadStick(MoveStick), Facts, DeltaSeconds);
	if (!Command)
	{
		return {};
	}
	InOutButtons = (InOutButtons & ~AC_IN_RUN) | Command->Buttons;
	return Command->HeadingDeg;
}

bool UAcBridgeInput::IsGamepadSteeringAutorun() const
{
	if (!AcGamepad::IsEnabled() || DeviceTracker.Get() != EAcInputDevice::Gamepad)
	{
		return false;
	}
	const UAcLobbyDomain* Lobby = NativeLobby.Get();
	const FAcNativeSession* Session = Lobby ? Lobby->FindNativeInWorldSession() : nullptr;
	return Session && Session->IsAutorunning();
}

bool UAcBridgeInput::HoldsCameraForGamepad() const
{
	// The character follows the camera, so a camera swinging behind the character would chase its own tail.
	return UsesNativeGameplayInput() && !bUseNativeOriginalViewCamera && AcGamepad::IsEnabled() &&
		(DeviceTracker.Get() == EAcInputDevice::Gamepad || GamepadMovement.IsMoving());
}

bool UAcBridgeInput::CanUseGamepadCrosses() const
{
	return AcGamepad::IsEnabled() && UsesNativeGameplayInput() && !bOriginalViewBindings &&
		!IsGameplayInputSuppressed() && !IsGamepadOutsideWorld() && !GamepadFocus.IsOn();
}

bool UAcBridgeInput::CanUseGamepadLockOn() const
{
	const EAcCameraView View = GetCameraView();
	return AcGamepad::IsEnabled() && UsesNativeGameplayInput() && !bOriginalViewBindings && !bUseNativeOriginalViewCamera &&
		(View == EAcCameraView::Follow || View == EAcCameraView::FirstPerson) && HasWorldForGamepad();
}

FKey UAcBridgeInput::FindGamepadKey(FName ActionId) const
{
	const FAcInputBindingEntry* Entry = CommittedBindings.Entries.FindByPredicate(
		[ActionId](const FAcInputBindingEntry& Candidate)
		{
			return Candidate.ActionId == ActionId && Candidate.Device == EAcInputBindingDevice::Gamepad &&
				Candidate.Chord.IsValid();
		});
	return Entry ? Entry->Chord.Key : FKey();
}

bool UAcBridgeInput::IsGamepadWheelShared() const
{
	const FName Wheel(TEXT("gamepad.windows"));
	const FKey Key = FindGamepadKey(Wheel);
	// A window has a use of its own for every button.
	return GamepadCursor.IsOn() || CommittedBindings.Entries.ContainsByPredicate([&Key, Wheel](const FAcInputBindingEntry& Entry)
	{
		return Entry.ActionId != Wheel && Entry.Chord.IsValid() && AcGamepad::PhysicalControl(Entry.Chord.Key) == Key;
	});
}

bool UAcBridgeInput::HandleGamepadWheelPress(const FKeyEvent& Event)
{
	const FKey Key = Event.GetKey();
	if (GamepadWheel.IsSending())
	{
		// The button may be down again by now, and that press is the wheel's.
		return false;
	}
	if (!AcGamepad::IsEnabled())
	{
		if (!Event.IsRepeat())
		{
			GamepadWheel.Forget(Key);
			GamepadTabWheel.Forget(Key);
			GamepadPlayerWheel.Forget(Key);
		}
		return false;
	}
	if (GamepadTabWheel.Press(Key, Event.IsRepeat()) || GamepadWheel.Press(Key, Event.IsRepeat()) ||
		GamepadPlayerWheel.Press(Key, Event.IsRepeat()))
	{
		return true;
	}
	if (Event.IsRepeat() || !Key.IsGamepadKey() || Key != FindGamepadKey(TEXT("gamepad.windows")) ||
		!CanUseGamepadCursor() || AcOnScreenKeyboard::IsOpen())
	{
		return false;
	}
	GamepadWheel.Hold(Event, !IsGamepadWheelShared());
	return true;
}

bool UAcBridgeInput::HandleGamepadCrossPress(const FKey& Key, bool bRepeat, bool bGameHasPad)
{
	if (!AcGamepad::IsEnabled())
	{
		return false;
	}
	const auto HoldTrigger = [this, &Key]()
	{
		for (const EAcGamepadCrossTrigger Trigger : {EAcGamepadCrossTrigger::Left, EAcGamepadCrossTrigger::Right})
		{
			const FName ActionId(Trigger == EAcGamepadCrossTrigger::Left ? TEXT("gamepad.cross_left") : TEXT("gamepad.cross_right"));
			if (CommittedBindings.Entries.ContainsByPredicate([ActionId, &Key](const FAcInputBindingEntry& Entry)
				{
					return Entry.ActionId == ActionId && Entry.Chord.IsValid() && Entry.Chord.Key == Key;
				}))
			{
				GamepadCrosses.HoldTrigger(Trigger, Key);
				return true;
			}
		}
		return false;
	};
	if (GamepadCrosses.IsAsking())
	{
		// Back to the game, the free cursor and the System Menu end it and do what they do.
		if (!GamepadFocus.IsOn() || Key == EKeys::Gamepad_Special_Left || Key == EKeys::Gamepad_Special_Right ||
			Key == EKeys::Gamepad_LeftThumbstick)
		{
			GamepadCrosses.StopAsking();
		}
		else if (!bRepeat && Key.IsGamepadKey() && GamepadCrosses.IsAnswerOver())
		{
			if (GamepadCrosses.EndAnswerWith(Key))
			{
				return true;
			}
		}
		else
		{
			const bool bTaken = Key.IsGamepadKey() && GamepadCrosses.Press(Key, bRepeat);
			if (bTaken && !bRepeat)
			{
				HoldTrigger();
			}
			return bTaken;
		}
	}
	if (GamepadFocus.IsOn())
	{
		// The windows have the triggers.
		GamepadCrosses.LetGo();
		return bRepeat && GamepadCrosses.IsTaken(Key);
	}
	if (!bGameHasPad || !CanUseGamepadCrosses())
	{
		GamepadCrosses.LetGo();
	}
	else if (!bRepeat && HoldTrigger())
	{
		return false;
	}
	return GamepadCrosses.Press(Key, bRepeat);
}

bool UAcBridgeInput::IsGamepadAttackHeld() const
{
	static const FName Attack(TEXT("combat.attack_medium"));
	return AcGamepad::IsEnabled() && UsesNativeGameplayInput() && bAttackKeyHeld &&
		Algo::AnyOf(ActiveRuntimeBindings, [this](int32 Index)
		{
			return RuntimeBindings.IsValidIndex(Index) && RuntimeBindings[Index].ActionId == Attack &&
				RuntimeBindings[Index].Chord.Key.IsGamepadKey();
		});
}

uint32 UAcBridgeInput::FindGamepadAttackHeight() const
{
	// A quick attack shows no hint.
	constexpr double HintSeconds = 0.25;
	return IsGamepadAttackHeld() && FPlatformTime::Seconds() - GamepadAttackHeldFrom >= HintSeconds ? GamepadAttackHeight : 0u;
}

bool UAcBridgeInput::HandleGamepadAttackHeightPress(const FKey& Key, bool bRepeat)
{
	const bool bUp = Key == EKeys::Gamepad_DPad_Up;
	// A repeat belongs to whatever took the press.
	if (bRepeat || (!bUp && Key != EKeys::Gamepad_DPad_Down) || GamepadCursor.IsOn() || !IsGamepadAttackHeld())
	{
		return false;
	}
	// High is 1 and low is 3.
	const uint32 Height = bUp ? FMath::Max<uint32>(GamepadAttackHeight - 1u, AC_ATK_HEIGHT_HIGH)
		: FMath::Min<uint32>(GamepadAttackHeight + 1u, AC_ATK_HEIGHT_LOW);
	if (Height != GamepadAttackHeight)
	{
		GamepadAttackHeight = Height;
		CombatAttackHeight = Height;
		RequestNativeCombat({EAcNativeCombatInputKind::Height, Height});
	}
	// At the end too: the button's own action would put the weapon away in the middle of an attack.
	GamepadCursor.Take(Key);
	return true;
}

bool UAcBridgeInput::HandleGamepadAttackPowerPress(const FKey& Key, bool bRepeat)
{
	if (bRepeat)
	{
		return GamepadPowerWalk.IsTaken(Key);
	}
	// A release it never heard is no longer awaited.
	GamepadPowerWalk.Release(Key);
	const bool bMore = Key == EKeys::Gamepad_DPad_Right;
	if ((!bMore && Key != EKeys::Gamepad_DPad_Left) || GamepadCursor.IsOn() || !IsGamepadAttackHeld())
	{
		return false;
	}
	// At the slider's ends too: the button's own action would open a window in the middle of an attack.
	GamepadPowerWalk.Press(Key, bMore);
	return true;
}

void UAcBridgeInput::StepGamepadAttackPower(float SliderPower, float DeltaSeconds)
{
	if (!IsGamepadAttackHeld() || GamepadCursor.IsOn() || IsAnyGamepadWheelOpen())
	{
		GamepadPowerWalk.LetGo();
		bGamepadSetPower = false;
	}
	if (!bGamepadSetPower)
	{
		GamepadAttackPower = SliderPower;
	}
	if (const TOptional<FAcGamepadSpellWalk::FStep> Step = GamepadPowerWalk.TakeStep(DeltaSeconds))
	{
		const float Change = Step->bNext ? AcInputActionCatalog::CombatPowerKeyStep : -AcInputActionCatalog::CombatPowerKeyStep;
		const float Power = FMath::Clamp(GamepadAttackPower + Change, 0.0f, 1.0f);
		// A press at the end counts as well: it holds the attack to the slider when its charge is past it.
		if (Step->bPressed || Power != GamepadAttackPower)
		{
			FAcNativeCombatInput Input{EAcNativeCombatInputKind::Power, 0, Power};
			Input.bSetsHeldAttack = true;
			if (RequestNativeCombat(Input))
			{
				GamepadAttackPower = Power;
				bGamepadSetPower = true;
			}
		}
	}
}

bool UAcBridgeInput::CanUseGamepadCursor() const
{
	if (!AcGamepad::IsEnabled() || !UsesNativeGameplayInput() || bOriginalViewBindings || bApplicationInactive ||
		!HasWorldForGamepad())
	{
		return false;
	}
	// The System Menu and Settings are stepped through by the pad itself. A prompt or a text field in a window is not.
	const TSharedPtr<SWidget> Focused = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetUserFocusedWidget(0) : nullptr;
	return !Focused || !AcUiFocusPolicy::IsInsideShellWidget(Focused);
}

bool UAcBridgeInput::HandGamepadOver(const FKey& Key, bool bRepeat)
{
	// The cursor and the mark follow the device a frame later, so until then the press would still be the game's.
	if (bRepeat || !Key.IsGamepadKey() || GetLastInputDevice() != EAcInputDevice::Gamepad || GamepadCursor.IsOn() ||
		!GamepadCursor.IsWanted() || GamepadWheel.IsSending() || AcOnScreenKeyboard::IsOpen() || !CanUseGamepadCursor())
	{
		return false;
	}
	GamepadCursor.Take(Key);
	return true;
}

bool UAcBridgeInput::HandleGamepadCursorPress(const FKey& Key, bool bRepeat)
{
	if (!AcGamepad::IsEnabled())
	{
		return false;
	}
	// The shells' layer types with it.
	if (AcOnScreenKeyboard::IsOpen())
	{
		return false;
	}
	if (bRepeat)
	{
		return GamepadFocus.Press(Key, true) || GamepadCursor.Press(Key, true);
	}
	if (!GamepadCursor.IsOn())
	{
		if (LeaveTextFieldForGamepad(Key))
		{
			GamepadCursor.Take(Key);
			return true;
		}
		return GamepadCursor.Press(Key, false);
	}
	// Here and not through their bindings, which a text field or a prompt in the window would hold back.
	const bool bStepping = GamepadFocus.IsOn();
	if (Key == EKeys::Gamepad_Special_Left ||
		(!GamepadFocus.HasWindows() && !bStepping && Key == FindGamepadKey(TEXT("gamepad.cursor"))))
	{
		GamepadCursor.Take(Key);
		LeaveMenusForGamepad();
		GamepadCursor.Dismiss();
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSharedPtr<SWidget> Focused = Slate.GetUserFocusedWidget(0);
		if (Focused && AcUiFocusPolicy::IsTextEntryWidget(*Focused))
		{
			Slate.SetAllUserFocusToGameViewport();
		}
		return true;
	}
	if (GamepadFocus.HasWindows() && (Key == EKeys::Gamepad_LeftThumbstick ||
		(!bStepping && !GamepadCursor.IsPressed() && AcShellGamepad::FindDirection(Key) != FIntPoint::ZeroValue)))
	{
		GamepadCursor.Take(Key);
		GamepadFocus.ToggleCursor();
		return true;
	}
	if (Key == (bStepping ? EKeys::Gamepad_FaceButton_Right : FindGamepadKey(TEXT("gamepad.cancel"))))
	{
		GamepadCursor.Take(Key);
		if (GamepadFocus.IsCarrying())
		{
			GamepadFocus.PutBack(GamepadCursor);
		}
		else if (FSlateApplication::Get().IsDragDropping())
		{
			FSlateApplication::Get().CancelDragDrop();
		}
		else if (UAcUiDropdown::IsAnyListOpen())
		{
			FSlateApplication::Get().DismissAllMenus();
		}
		else if (!GamepadFocus.DeclineQuestion() && !GamepadFocus.LeaveActions() && !CloseTopForGamepad())
		{
			GamepadCursor.Dismiss();
		}
		return true;
	}
	return bStepping ? GamepadFocus.Press(Key, false) : GamepadCursor.Press(Key, false);
}

void UAcBridgeInput::LeaveMenusForGamepad()
{
	if (UAcUiDropdown::IsAnyListOpen())
	{
		FSlateApplication::Get().DismissAllMenus();
	}
	UAcUiContextMenu::CloseOpenMenu();
	// Unanswered, a window's question would hold the game's own buttons back.
	for (UAcUiConfirmation* Asking : FindPendingQuestions())
	{
		Asking->Dismiss();
	}
}

TArray<UAcUiConfirmation*> UAcBridgeInput::FindPendingQuestions() const
{
	TArray<UAcUiConfirmation*> Asking = UAcUiConfirmation::FindPending();
	Asking.RemoveAll([CurrentWorld = World.Get()](const UAcUiConfirmation* Each) { return Each->GetWorld() != CurrentWorld; });
	return Asking;
}

bool UAcBridgeInput::LeaveTextFieldForGamepad(const FKey& Key)
{
	const bool bCancel = Key == FindGamepadKey(TEXT("gamepad.cancel"));
	if ((!bCancel && Key != EKeys::Gamepad_Special_Left) || !CanUseGamepadCursor() || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	FSlateApplication& Slate = FSlateApplication::Get();
	const TSharedPtr<SWidget> Focused = Slate.GetUserFocusedWidget(0);
	if (!Focused || !AcUiFocusPolicy::IsTextEntryWidget(*Focused))
	{
		return false;
	}
	// A prompt's field goes with the prompt, answered no.
	if (!bCancel || !CloseTopForGamepad())
	{
		Slate.SetAllUserFocusToGameViewport();
	}
	return true;
}

bool UAcBridgeInput::CloseTopForGamepad()
{
	const UWorld* CurrentWorld = World.Get();
	// A window's question first, whichever window is on top.
	const TArray<UAcUiConfirmation*> Asking = FindPendingQuestions();
	if (!Asking.IsEmpty() && !UAcUiContextMenu::GetOpenMenu())
	{
		return Asking.Last()->Dismiss();
	}
	const UGameInstance* GameInstance = CurrentWorld ? CurrentWorld->GetGameInstance() : nullptr;
	UMattekarSettingsSubsystem* Settings = GameInstance ? GameInstance->GetSubsystem<UMattekarSettingsSubsystem>() : nullptr;
	UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
	UAcInventoryDomain* Inventory = Bridge ? Bridge->GetInventoryDomain() : nullptr;
	const UAcUiWindowManager* Windows = Bridge ? Bridge->GetDomain<UAcUiWindowManager>() : nullptr;
	return Settings && Settings->HandleEscape(/*bMayOpenSystemMenu=*/false, /*bFromStart=*/false,
		[Inventory, Windows](const FAcUiEscapeStep& Step)
		{
			return Inventory && Windows && AcGamepadLoot::IsLootStep(*Windows, Step) && Inventory->GetGamepadLoot().Close(*Inventory);
		});
}

void UAcBridgeInput::TickGamepadPointer()
{
	// Original View's client and an ejected editor camera take the mouse before the device is noted here.
	GamepadPointer.Follow(GetLastInputDevice() == EAcInputDevice::Gamepad && AcAppFocus::HasInputFocus() &&
		!bLegacyViewInputBlocked && !bEjectedInputBlocked, GamepadCursor.IsOn(), FindCursorSubsystem());
}

bool UAcBridgeInput::ConsumeGamepadInspect()
{
	const bool bInspects = bGamepadInspects;
	bGamepadInspects = false;
	return bInspects;
}

bool UAcBridgeInput::DispatchGamepadBinding(FName ActionId)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GamepadActionForTest)
	{
		return GamepadActionForTest(ActionId);
	}
#endif
	if (ActionId == TEXT("gamepad.cursor"))
	{
		GamepadCursor.Toggle();
		return true;
	}
	static const TPair<FName, EAcNativeFocusAction> FocusActions[] = {
		{TEXT("gamepad.use"), EAcNativeFocusAction::Use},
		{TEXT("gamepad.target_nearest"), EAcNativeFocusAction::NearestTarget},
		{TEXT("gamepad.target_previous"), EAcNativeFocusAction::PreviousTarget},
		{TEXT("gamepad.target_next"), EAcNativeFocusAction::NextTarget},
	};
	for (const TPair<FName, EAcNativeFocusAction>& Focus : FocusActions)
	{
		if (Focus.Key == ActionId)
		{
			if (UAcLobbyDomain* Lobby = NativeLobby.Get())
			{
				const bool bLockedOn = GamepadLockOn.IsLocked();
				TArray<uint32> BehindWall;
				const UWorld* CurrentWorld = World.Get();
				const UAcBridgeSubsystem* Bridge = CurrentWorld ? CurrentWorld->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
				const UAcGamepadCrossDomain* Spells = Bridge ? Bridge->GetDomain<UAcGamepadCrossDomain>() : nullptr;
				const UAcObjectMirror* Mirror = Bridge ? Bridge->GetDomain<UAcObjectMirror>() : nullptr;
				TOptional<TArray<uint32>> InSight;
				UAcGamepadUseHintDomain* UseHint = Bridge && Focus.Value == EAcNativeFocusAction::Use
					? Bridge->GetDomain<UAcGamepadUseHintDomain>() : nullptr;
				if (const AActor* Player = Mirror ? Mirror->FindMirroredActor(Bridge->GetLastPublishedPlayerId()) : nullptr)
				{
					const APlayerController* Controller = CurrentWorld->GetFirstPlayerController();
					if (Focus.Value == EAcNativeFocusAction::Use)
					{
						BehindWall = AcGamepadSight::FindBehindWalls(*CurrentWorld, *Player, Mirror->GetMirroredActors());
					}
					else if (Controller && !bLockedOn)
					{
						int32 Width = 0;
						int32 Height = 0;
						Controller->GetViewportSize(Width, Height);
						InSight = AcGamepadSight::FindInSight(*CurrentWorld, *Player, Mirror->GetMirroredActors(),
							[Controller, Width, Height](const FVector& Point)
							{
								FVector2D Pixels;
								return Controller->ProjectWorldLocationToScreen(Point, Pixels) && Pixels.X >= 0.0 &&
									Pixels.Y >= 0.0 && Pixels.X < Width && Pixels.Y < Height;
							});
					}
				}
				Lobby->RequestNativeFocusAction(bLockedOn && Focus.Value == EAcNativeFocusAction::NextTarget
					? EAcNativeFocusAction::NextLockTarget
					: bLockedOn && Focus.Value == EAcNativeFocusAction::PreviousTarget
					? EAcNativeFocusAction::PreviousLockTarget : Focus.Value, 0u,
					Spells && Spells->IsHelpingOthers(), /*bToGive=*/false, MoveTemp(BehindWall), MoveTemp(InSight),
					FindGamepadCast().Target != 0u, UseHint ? UseHint->TakePress() : 0u);
			}
			return true;
		}
	}
	if (ActionId == TEXT("gamepad.cross_left") || ActionId == TEXT("gamepad.cross_right") ||
		ActionId == TEXT("gamepad.windows") || ActionId == TEXT("gamepad.spell_previous") ||
		ActionId == TEXT("gamepad.spell_next") || ActionId == TEXT("gamepad.spell_tabs"))
	{
		// Held: HandleGamepadCrossPress, HandleGamepadWheelPress and HandleGamepadSpellPress follow them, in the order the
		// pad sent its buttons.
		return true;
	}
	if (ActionId != TEXT("gamepad.cancel"))
	{
		return false;
	}
	// In a fight a press may just have been on its way as a question came up: it is no answer.
	if (!GamepadFocus.IsQuestionFresh() && CloseTopForGamepad())
	{
		return true;
	}
	if (UsesNativeGameplayInput() && !IsGamepadOutsideWorld())
	{
		GamepadLockOn.LetGo();
		RequestNativeCombat({EAcNativeCombatInputKind::Cancel});
		SendObjectCommand(AC_USE_VERB_SELECT, 0);
	}
	return true;
}
