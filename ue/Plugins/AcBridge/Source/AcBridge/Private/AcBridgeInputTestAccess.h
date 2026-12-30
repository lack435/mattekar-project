#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputPreprocessor.h"
#include "AcLobbyDomain.h"
#include "AcNativeSessionTypes.h"
#include "AcTargetedUseDomain.h"
#include "GameFramework/PlayerController.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "HAL/PlatformTime.h"
#include "Slate/SceneViewport.h"
#include "ViewportClient.h"
#include "Widgets/SViewport.h"

/** A stick's place as the pad reports it, taken to the game by the engine's own viewport, which may change it. */
class FAcTestStickRoute final : public FViewportClient
{
public:
	static FVector2D ToGame(const FKey& Stick, const FVector2D& OnPad)
	{
		const bool bRight = Stick == EKeys::Gamepad_Right2D;
		FAcTestStickRoute Route;
		return FVector2D(Route.Send(bRight ? EKeys::Gamepad_RightX : EKeys::Gamepad_LeftX, OnPad.X),
			Route.Send(bRight ? EKeys::Gamepad_RightY : EKeys::Gamepad_LeftY, OnPad.Y));
	}

	bool InputAxis(const FInputKeyEventArgs& Args) override
	{
		Received = Args.AmountDepressed;
		return true;
	}

private:
	double Send(const FKey& Axis, double Value)
	{
		const TSharedRef<SViewport> Widget = SNew(SViewport);
		const TSharedRef<FSceneViewport> Viewport = MakeShared<FSceneViewport>(static_cast<FViewportClient*>(this), Widget);
		Received = 0.0;
		Viewport->OnAnalogValueChanged(FGeometry(), FAnalogInputEvent(Axis, FModifierKeysState(), 0, false, 0, 0,
			static_cast<float>(Value)));
		return Received;
	}

	double Received = 0.0;
};

/** Tests drive UAcBridgeInput's catalog callbacks as Enhanced Input calls them, with no player controller. */
struct FAcBridgeInputTestAccess
{
	static void AddKeyboardRoot(FAcGameInputPreprocessor& Preprocessor, const TSharedRef<SWidget>& Root)
	{
		Preprocessor.AddKeyboardRoot(Root);
	}
	/** Match committed chords without creating a player controller or Enhanced Input component. */
	static void SetBoundForKeyMatching(UAcBridgeInput& Input, bool bBound)
	{
		Input.bBound = bBound;
	}

	/** camera.zoom on the mouse wheel, as RebuildMappings binds it by default: its binding index. */
	static int32 AddZoomBinding(UAcBridgeInput& Input)
	{
		UAcBridgeInput::FRuntimeBinding Runtime;
		Runtime.ActionId = TEXT("camera.zoom");
		Runtime.Chord.Key = EKeys::MouseWheelAxis;
		Runtime.ValueType = EAcInputValueType::Axis1D;
		return Input.RuntimeBindings.Add(Runtime);
	}

	/** A digital catalog action on Key, as RebuildMappings binds it from the catalog: its binding index. */
	static int32 AddBinding(UAcBridgeInput& Input, FName ActionId, const FKey& Key)
	{
		UAcBridgeInput::FRuntimeBinding Runtime;
		Runtime.ActionId = ActionId;
		Runtime.Chord.Key = Key;
		if (const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(ActionId))
		{
			Runtime.Context = Definition->Context;
			Runtime.CombatModes = Definition->CombatModes;
			Runtime.BridgeButtonBit = Definition->BridgeButtonBit;
		}
		return Input.RuntimeBindings.Add(Runtime);
	}

	/** Enhanced Input's Triggered for a binding: the wheel the viewport passed on. */
	static void Trigger(UAcBridgeInput& Input, int32 BindingIndex, float Notches)
	{
		Input.OnCatalogTriggered(FInputActionValue(Notches), BindingIndex);
	}

	/** A stick on one of the gamepad's stick actions, as RebuildMappings binds it: its binding index. */
	static int32 AddStickBinding(UAcBridgeInput& Input, FName ActionId, const FKey& Key)
	{
		const int32 Index = AddBinding(Input, ActionId, Key);
		Input.RuntimeBindings[Index].ValueType = EAcInputValueType::Axis2D;
		return Index;
	}

	/** The pad's stick at OnPad, up and right positive: Enhanced Input's Triggered, sent every frame it is off center. */
	static void PushStick(UAcBridgeInput& Input, int32 BindingIndex, const FVector2D& OnPad)
	{
		Input.OnCatalogTriggered(FInputActionValue(
			FAcTestStickRoute::ToGame(Input.RuntimeBindings[BindingIndex].Chord.Key, OnPad)), BindingIndex);
	}

	/** Enhanced Input's Triggered for an analog trigger. */
	static void PushTrigger(UAcBridgeInput& Input, int32 BindingIndex, float Value)
	{
		Input.RuntimeBindings[BindingIndex].ValueType = EAcInputValueType::Axis1D;
		Input.OnCatalogTriggered(FInputActionValue(Value), BindingIndex);
	}

	/** A test runs in one frame, and there the stick pushed further speaks: the next push is a frame of its own. */
	static void NextStickFrame(UAcBridgeInput& Input)
	{
		Input.LookStick = {};
		Input.MoveStick = {};
	}

	/** The move stick held as it is for Seconds, frame by frame: InOutButtons is what is held beside it, and then what is sent. */
	static TOptional<float> TickMoveStick(UAcBridgeInput& Input, uint32& InOutButtons, float Seconds)
	{
		constexpr float StepSeconds = 0.02f;
		const uint32 Held = InOutButtons;
		TOptional<float> Heading;
		for (int32 Frame = FMath::Max(FMath::RoundToInt32(Seconds / StepSeconds), 1); Frame > 0; --Frame)
		{
			InOutButtons = Held;
			Heading = Input.ApplyMoveStick(InOutButtons, StepSeconds);
		}
		return Heading;
	}
	/** A tick's use of the look stick. */
	static void TickLookStick(UAcBridgeInput& Input, float DeltaSeconds)
	{
		Input.ApplyLookStick(DeltaSeconds);
	}
	/** A pad button on its way to the game: whether a held trigger's set took it. */
	static bool PressForCross(UAcBridgeInput& Input, const FKey& Key, bool bRepeat, bool bGameHasPad)
	{
		return Input.HandleGamepadCrossPress(Key, bRepeat, bGameHasPad);
	}
	/** The same for target mode, which is Aim's; Target is the player's selection. */
	static bool PressForAim(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadAimPress(Key, bRepeat);
	}
	static void SetAim(UAcBridgeInput& Input, UAcTargetedUseDomain& Aim, uint32 Target)
	{
		Input.GamepadAimForTest = &Aim;
		Input.GamepadAimTargetForTest = Target;
	}
	/** Who is targeted, with nothing waiting for a target. */
	static void SetAimTarget(UAcBridgeInput& Input, uint32 Target) { Input.GamepadAimTargetForTest = Target; }
	/** The use button on another player (#10119), who is this one, and who takes the button's own action. */
	static void SetPlayer(UAcBridgeInput& Input, uint32 PlayerIid, TFunction<bool(FName)> Action)
	{
		Input.GamepadPlayerForTest = PlayerIid;
		Input.GamepadActionForTest = MoveTemp(Action);
	}
	/** Who takes a button's own action. */
	static void SetGamepadAction(UAcBridgeInput& Input, TFunction<bool(FName)> Action) { Input.GamepadActionForTest = MoveTemp(Action); }
	static bool PressForPlayer(UAcBridgeInput& Input, const FKey& Key)
	{
		const FKeyEvent Event(Key, FModifierKeysState(), 0, false, 0, 0);
		return Input.HandleGamepadWheelPress(Event) || Input.HandleGamepadPlayerPress(Event);
	}
	static bool ReleaseForPlayer(UAcBridgeInput& Input, const FKey& Key) { return Input.ReleaseGamepadPlayer(Key); }
	/** What stands in the world, in place of the native session's answer. */
	static void SetPlaced(UAcBridgeInput& Input, TArray<uint32> Placed)
	{
		Input.PlacedForTest = [Placed = MoveTemp(Placed)](uint32 Id) { return Placed.Contains(Id); };
	}
	/** The same for the height of a held attack, and that height. */
	static bool PressForAttackHeight(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadAttackHeightPress(Key, bRepeat);
	}
	/** Takes combat requests in place of the native session; whether it accepts them. */
	static void SetCombat(UAcBridgeInput& Input, TFunction<bool(const FAcNativeCombatInput&)> Combat)
	{
		Input.CombatForTest = MoveTemp(Combat);
	}
	/** A button tapped or held (#10024): the press, its release, and time passing. */
	static bool PressForCast(UAcBridgeInput& Input, const FKey& Key) { return Input.HandleGamepadCastPress(Key, false); }
	static void ReleaseForCast(UAcBridgeInput& Input, const FKey& Key) { Input.ReleaseGamepadCast(Key); }
	/** The helpful item spell in use, in place of the spell bar's; and the opening attack with an enemy targeted at peace. */
	static void SetCast(UAcBridgeInput& Input, const UAcBridgeInput::FGamepadCast& Cast) { Input.GamepadCastForTest = Cast; }
	static void SetOpening(UAcBridgeInput& Input, TOptional<FAcNativeCombatInput> Attack) 
	{
		Input.GamepadOpeningForTest = [Attack]() { return Attack; };
	}
	/** Takes casts in place of the native session: the spell and its target. */
	static void SetSpellCast(UAcBridgeInput& Input, TFunction<bool(int64, uint32)> Cast)
	{
		Input.SpellCastForTest = MoveTemp(Cast);
	}
	/** The same for its power; letting go of the button that sets it. */
	static bool PressForAttackPower(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadAttackPowerPress(Key, bRepeat);
	}
	static bool ReleaseForAttackPower(UAcBridgeInput& Input, const FKey& Key) { return Input.GamepadPowerWalk.Release(Key); }
	static uint32 AttackHeight(const UAcBridgeInput& Input) { return Input.CombatAttackHeight; }
	static void EndSecondPress(UAcBridgeInput& Input) { Input.GamepadAimedUntil = 0.0; }
	/** The same for the wheel of windows. */
	static bool PressForWheel(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadWheelPress(FKeyEvent(Key, FModifierKeysState(), 0, bRepeat, 0, 0));
	}
	/** The same for the spell bar's buttons. */
	static bool PressForSpells(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadSpellPress(FKeyEvent(Key, FModifierKeysState(), 0, bRepeat, 0, 0));
	}
	/** The same while spells are put on the bar. */
	static bool PressForPlacing(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadPlacePress(FKeyEvent(Key, FModifierKeysState(), 0, bRepeat, 0, 0));
	}
	/** The same for the window cursor. */
	static bool PressForCursor(UAcBridgeInput& Input, const FKey& Key, bool bRepeat = false)
	{
		return Input.HandleGamepadCursorPress(Key, bRepeat);
	}
	static void FollowGamepadSwitch(UAcBridgeInput& Input)
	{
		Input.FollowGamepadSwitch();
	}
	static void ReleaseGamepadBindingsHeldByUi(UAcBridgeInput& Input)
	{
		Input.ReleaseGamepadBindingsHeldByUi();
	}
	static bool IsGamepadMoving(const UAcBridgeInput& Input)
	{
		return Input.GamepadMovement.IsMoving();
	}
	static FAcInputDeviceTracker& DeviceTracker(UAcBridgeInput& Input)
	{
		return Input.DeviceTracker;
	}

	static FAcGamepadPointer& GamepadPointer(UAcBridgeInput& Input)
	{
		return Input.GamepadPointer;
	}
	static void TickGamepadPointer(UAcBridgeInput& Input)
	{
		Input.TickGamepadPointer();
	}

	/** Enhanced Input's Started and Completed for a digital binding. */
	static void Press(UAcBridgeInput& Input, int32 BindingIndex)
	{
		Input.OnCatalogStarted(FInputActionValue(true), BindingIndex);
	}

	static void Release(UAcBridgeInput& Input, int32 BindingIndex)
	{
		Input.OnCatalogReleased(FInputActionValue(false), BindingIndex);
	}

	/** Bind to a test world's controller as EnsureBound does, without building mappings. */
	static void SetBoundPlayerController(UAcBridgeInput& Input, APlayerController* PlayerController)
	{
		Input.BoundPC = PlayerController;
	}

	/** Arm the physical-release gate from the keys the controller holds, as a world entry does. */
	static void BeginReleaseGate(UAcBridgeInput& Input)
	{
		Input.BeginPhysicalReleaseGate(TEXT("a test"), Input.CommittedBindings);
	}

	/** Switch views with the same bindings on both sides, as a rebuild for the other view does. */
	static void SwitchView(UAcBridgeInput& Input)
	{
		const TArray<UAcBridgeInput::FRuntimeBinding> NextBindings = Input.RuntimeBindings;
		Input.BeginPhysicalReleaseGate(TEXT("a test"), Input.CommittedBindings, NextBindings);
	}

	static void SetCommittedBindings(UAcBridgeInput& Input, const FAcInputBindingSet& Bindings)
	{
		Input.CommittedBindings = Bindings;
	}

	/** A game text field taking or letting go of the keyboard, as Tick notices it. */
	static void SetTextEntryFocused(UAcBridgeInput& Input, bool bFocused)
	{
		Input.UpdateTextEntryInputBlock(bFocused);
	}

	static void SetInWorld(UAcBridgeInput& Input, bool bInWorld)
	{
		Input.InWorldOverrideForTest = bInWorld;
	}

	static void SetWorldMovementInterrupted(UAcBridgeInput& Input, TOptional<bool> bInterrupted)
	{
		Input.WorldMovementInterruptedForTest = bInterrupted;
	}

	static void SetViewportPointerBlocker(UAcBridgeInput& Input, TOptional<FString> Blocker)
	{
		Input.ViewportPointerBlockerForTest = MoveTemp(Blocker);
	}

	static void ReconcileWorldInterruptions(UAcBridgeInput& Input)
	{
		Input.ReconcileWorldInterruptions();
	}

	static uint32 ComposeMovementButtonMask(const UAcBridgeInput& Input)
	{
		return Input.ComposeMovementButtonMask(Input.ButtonMask);
	}

	static bool IsMouseLeftWorldHeld(const UAcBridgeInput& Input)
	{
		return Input.bMouseLeftWorldHeld;
	}

	static void BeginButtonLookForTest(UAcBridgeInput& Input, const FKey& Button)
	{
		Input.CancelCameraOrbitGesture();
		Input.bMouseLook = true;
		Input.bLookUsedForMouseRun = false;
		Input.HeldLookButtons.AddUnique(Button);
		Input.SyncMouseRunState();
	}

	static void EndButtonLookForTest(UAcBridgeInput& Input, const FKey& Button)
	{
		Input.EndButtonLook(Button);
	}

	static void BeginLeftWorldHoldForTest(UAcBridgeInput& Input, const FVector2D& Screen)
	{
		Input.OrbitRefusal.Clear();
		Input.OrbitGesture.Begin(Screen, FPlatformTime::Seconds());
		Input.bClickPressAccepted = true;
		Input.bMouseLeftWorldHeld = true;
		Input.bMouseLeftParticipatedInRun = false;
	}

	static void RestorePendingGameplayCapture(UAcBridgeInput& Input)
	{
		Input.RestorePendingGameplayCapture();
	}

	/** The per-tick release check. */
	static void ReconcileReleaseGate(UAcBridgeInput& Input)
	{
		Input.ReconcilePhysicalReleaseGate();
	}

	static bool IsAwaitingRelease(const UAcBridgeInput& Input, const FKey& Key)
	{
		return Input.IsKeyAwaitingRelease(Key);
	}

	/** Key was down when a transition armed the release gate. */
	static void HoldThroughTransition(UAcBridgeInput& Input, const FKey& Key)
	{
		Input.KeysRequiringRelease.Add(Key);
		Input.bAwaitingPhysicalRelease = true;
	}

	/** The application losing or regaining OS focus, as Tick notices it (an Alt+Tab). */
	static void SetApplicationActive(UAcBridgeInput& Input, bool bActive)
	{
		Input.NotifyApplicationActivationChanged(bActive);
	}

	/** Model a mouse-down already delivered to the viewport through the preprocessor. */
	static FAcGameInputPreprocessor& RecordForwardedMousePress(UAcBridgeInput& Input, const FKey& Button)
	{
		if (!Input.GamePreprocessor)
		{
			Input.GamePreprocessor = MakeShared<FAcGameInputPreprocessor>(&Input);
		}
		Input.GamePreprocessor->ForwardedMouseButtons.Add(Button);
		return *Input.GamePreprocessor;
	}

	static FString DescribeSuppression(const UAcBridgeInput& Input)
	{
		return Input.DescribeGameplayInputSuppression();
	}

	static void SetNativeLobby(UAcBridgeInput& Input, UAcLobbyDomain& Lobby)
	{
		Input.NativeLobby = &Lobby;
	}

	static void SetDecalKeymap(UAcBridgeInput& Input, const FAcOriginalViewKeymap& Keymap)
	{
		Input.BuildDecalBindings(Keymap);
	}
	static uint32 HeldButtons(const UAcBridgeInput& Input) { return Input.ButtonMask; }
	static uint32 DecalMovement(const UAcBridgeInput& Input) { return Input.DecalButtonMask; }
	static uint32 PublishDecalMovement(UAcBridgeInput& Input) { return Input.TakeDecalMovementButtons(); }
	static bool DecalAttack(const UAcBridgeInput& Input) { return Input.bDecalAttackHeld; }
	static bool PhysicalAttack(const UAcBridgeInput& Input) { return Input.bAttackKeyHeld; }
	static void ReleasePhysical(UAcBridgeInput& Input) { Input.ReleaseHeldInput(); }
	static void RecordNativeMovementKey(UAcBridgeInput& Input, const FKey& Key, EInputEvent Event, bool bAcceptGameplay = true)
	{
		Input.RecordNativeMovementKey(Key, Event, bAcceptGameplay);
	}
	static uint32 TakeNativeMovementTaps(UAcBridgeInput& Input, bool* bOutRunModifier = nullptr)
	{
		const UAcBridgeInput::FNativeMovementTap Tap = Input.TakeNativeMovementTaps();
		if (bOutRunModifier)
		{
			*bOutRunModifier = Tap.bRunModifier;
		}
		return Tap.Buttons;
	}
	static bool HandleNumPadKeyDown(UAcBridgeInput& Input, const FKeyEvent& Event)
	{
		return Input.HandleNumPadKeyDown(Event);
	}

	static void DispatchStanceBindings(UAcBridgeInput& Input)
	{
		Input.DispatchDeferredStanceBindings();
	}

	/** Whether a press of the binding took effect and is still held. */
	static bool IsBindingActive(const UAcBridgeInput& Input, int32 BindingIndex)
	{
		return Input.ActiveRuntimeBindings.Contains(BindingIndex);
	}

	static bool IsMouseLookButton(const UAcBridgeInput& Input, const FKey& Key)
	{
		return Input.IsMouseLookButton(Key);
	}

	/** The movement Original View holds on the semantic lane (AcInputButtons). */
	static uint32 GetLegacyViewMovementButtons(const UAcBridgeInput& Input)
	{
		return Input.LegacyViewMovementButtonMask;
	}

	/** The held camera keys' part of a tick (UAcBridgeInput::Tick runs it once the bridge is connected). */
	static void TickHeldCameraKeys(UAcBridgeInput& Input, float DeltaSeconds)
	{
		Input.ApplyHeldCameraKeys(DeltaSeconds);
	}

	/**
	 * How much a 20 ms step of the held zoom keys scales the camera's distance: exactly 1 when none is held. A press
	 * reads the real clock, so the first update takes up whatever the process has stalled since; the measured one runs
	 * on this clock from a known offset.
	 */
	static double MeasureHeldZoomStep(UAcBridgeInput& Input)
	{
		const FVector Start(-300.0, 0.0, 100.0);
		const double Now = FPlatformTime::Seconds();
		FAcOriginalViewCameraControls& Camera = Input.OriginalViewCamera;
		Camera.UpdateZoom(Now, 1.0 / 60.0, Input.OriginalViewAdjustmentSpeed);
		Camera.SetFollowOffset(Start);
		Camera.UpdateZoom(Now + 0.02, 1.0 / 60.0, Input.OriginalViewAdjustmentSpeed);
		return Camera.GetOffset().Size() / Start.Size();
	}

	static void SetCameraPreferences(UAcBridgeInput& Input, float Stiffness, float AdjustmentSpeed = 40.0f)
	{
		Input.OriginalViewCamera.SetStiffnessPreference(Stiffness);
		Input.OriginalViewAdjustmentSpeed = AdjustmentSpeed;
	}

	static void SetOriginalViewKeymap(UAcBridgeInput& Input, const TSharedRef<FAcOriginalViewKeymap>& Keymap)
	{
		Input.OriginalViewKeymap = Keymap;
	}

	static void SetSavedOriginalViewKeymap(UAcBridgeInput& Input, const TSharedRef<FAcOriginalViewKeymap>& Keymap)
	{
		Input.SavedOriginalViewKeymap = Keymap;
		Input.bOriginalViewProjectionValid = false;
	}

	static void SetOriginalViewMouseTurning(UAcBridgeInput& Input, bool bEnabled)
	{
		Input.bOriginalViewMouseTurning = bEnabled;
	}

	static void SetMouseLookActive(UAcBridgeInput& Input, bool bActive)
	{
		Input.bMouseLook = bActive;
	}

	/** Stand in for the system cursor a look holds and puts back (#9172). */
	static void SetLookCursorCalls(UAcBridgeInput& Input, const FAcLookCursorHold::FCalls& Calls)
	{
		Input.LookCursorCallsForTest = Calls;
	}

	/** End a left drag's orbit whose captured viewport has been destroyed (bCaptured), or that never captured one. */
	static void CancelOrbitWithoutViewport(UAcBridgeInput& Input, bool bCaptured)
	{
		Input.OrbitCapturedViewport.Reset();
		Input.bOrbitCaptureTaken = bCaptured;
		Input.CancelCameraOrbitGesture();
	}

	static void ReleaseLook(UAcBridgeInput& Input)
	{
		Input.OnLookReleased(FInputActionValue());
	}

	static void SetOriginalViewMouseInversion(UAcBridgeInput& Input, bool bEnabled)
	{
		Input.bOriginalViewInvertMouseLook = bEnabled;
	}

	static uint32 ReadOriginalViewMouseTurn(const UAcBridgeInput& Input, float& OutTurnSpeed)
	{
		return Input.GetOriginalViewMouseTurnButtons(OutTurnSpeed);
	}

	static bool HasWorldDrag(const UAcBridgeInput& Input)
	{
		return Input.OrbitGesture.IsHeld();
	}

	static void StartWorldDrag(UAcBridgeInput& Input, const FVector2D& Screen)
	{
		Input.OrbitGesture.Begin(Screen, 0.0);
	}

	static void MoveMouseLook(UAcBridgeInput& Input, const FVector2D& MouseAxis)
	{
		Input.OnMouseMove(FInputActionValue(MouseAxis));
	}

	static void MoveOriginalViewMouse(UAcBridgeInput& Input, const FVector2D& Delta)
	{
		TSet<FKey> Buttons;
		Buttons.Add(EKeys::RightMouseButton);
		const FPointerEvent Event(0, Delta, FVector2D::ZeroVector, Buttons, EKeys::Invalid, 0.0f, FModifierKeysState());
		Input.NotifyViewportPointerMove(Event);
		PollOriginalViewMouse(Input);
	}

	static void PollOriginalViewMouse(UAcBridgeInput& Input)
	{
		Input.PollOriginalViewMouse(FPlatformTime::Seconds(), 1.0 / 30.0);
	}
};

#endif
