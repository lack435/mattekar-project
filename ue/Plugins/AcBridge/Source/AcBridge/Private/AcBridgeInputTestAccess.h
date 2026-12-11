#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "AcBridgeInput.h"
#include "AcBridgeInputPreprocessor.h"
#include "AcLobbyDomain.h"
#include "GameFramework/PlayerController.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "HAL/PlatformTime.h"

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
		Input.BeginPhysicalReleaseGate(Input.CommittedBindings);
	}

	/** The per-tick release check. */
	static void ReconcileReleaseGate(UAcBridgeInput& Input)
	{
		Input.ReconcilePhysicalReleaseGate();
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

	static void TickOriginalViewZoom(UAcBridgeInput& Input, double Now)
	{
		Input.OriginalViewCamera.UpdateZoom(Now, 1.0 / 60.0, Input.OriginalViewAdjustmentSpeed);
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

	static void SetOriginalViewMouseInversion(UAcBridgeInput& Input, bool bEnabled)
	{
		Input.bOriginalViewInvertMouseLook = bEnabled;
	}

	static uint32 ReadOriginalViewMouseTurn(const UAcBridgeInput& Input, float& OutTurnSpeed)
	{
		return Input.GetOriginalViewMouseTurnButtons(OutTurnSpeed);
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
