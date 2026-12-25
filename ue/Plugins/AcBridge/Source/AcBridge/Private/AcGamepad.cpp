#include "AcGamepad.h"

#include "AcBridgeLog.h"
#include "AcInputActionCatalog.h"
#include "AcInstallRelease.h"
#include "AcLobbyDomain.h"
#include "MattekarGpuCrashDiagnostics.h"

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"

static TAutoConsoleVariable<int32> CVarGamepad(
	TEXT("ac.Gamepad"), 0,
	TEXT("Gamepad play in the world (#9506).\n")
	TEXT(" 0: off, only pad buttons bound by hand act (the default, the editor included)\n")
	TEXT(" 1: the sticks move and look, and unbound pad buttons have default actions (the test channel's default)"),
	ECVF_Default);

FAcGamepadSettings FAcGamepadSettings::Validated() const
{
	const FAcGamepadSettings Defaults;
	FAcGamepadSettings Result;
	Result.LookSensitivity = FMath::IsFinite(LookSensitivity)
		? FMath::Clamp(LookSensitivity, MinLookSensitivity, MaxLookSensitivity) : Defaults.LookSensitivity;
	Result.bInvertVerticalLook = bInvertVerticalLook;
	Result.StickDeadZone = FMath::IsFinite(StickDeadZone)
		? FMath::Clamp(StickDeadZone, MinStickDeadZone, MaxStickDeadZone) : Defaults.StickDeadZone;
	Result.VibrationStrength = FMath::IsFinite(VibrationStrength)
		? FMath::Clamp(VibrationStrength, 0.0f, 1.0f) : Defaults.VibrationStrength;
	Result.bLockOnInCombat = bLockOnInCombat;
	return Result;
}

bool FAcGamepadSettings::Equals(const FAcGamepadSettings& Other) const
{
	return FMath::IsNearlyEqual(LookSensitivity, Other.LookSensitivity) &&
		bInvertVerticalLook == Other.bInvertVerticalLook && FMath::IsNearlyEqual(StickDeadZone, Other.StickDeadZone) &&
		FMath::IsNearlyEqual(VibrationStrength, Other.VibrationStrength) && bLockOnInCombat == Other.bLockOnInCombat;
}

static TOptional<bool> GSessionIsNative;

void AcGamepad::SetSessionBackend(TOptional<bool> bNative)
{
	GSessionIsNative = bNative;
}

bool AcGamepad::IsEnabled()
{
	return CVarGamepad.GetValueOnGameThread() != 0 &&
		(GSessionIsNative ? *GSessionIsNative : UAcLobbyDomain::IsNativeBackendRequested());
}

bool AcGamepad::ApplyChannelDefault(IConsoleVariable& Variable, const FString& Channel)
{
	return MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(Variable, Channel);
}

void AcGamepad::ApplyStartupDefault()
{
	const TOptional<FAcInstallRelease> Release =
		AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor);
	if (Release.IsSet() && ApplyChannelDefault(*CVarGamepad.AsVariable(), Release->Channel))
	{
		UE_LOG(LogAcBridge, Log, TEXT("Gamepad play is on for the test channel (#9506)"));
	}
}

TConstArrayView<AcGamepad::FDefaultButton> AcGamepad::DefaultButtons()
{
	// Start is shell.system_menu's fixed default. With a trigger held (AcGamepadCross.h) or the window cursor on
	// (AcGamepadCursor.h) a button does that instead.
	static const FDefaultButton Buttons[] = {
		{TEXT("gamepad.move"), EKeys::Gamepad_Left2D},
		{TEXT("gamepad.look"), EKeys::Gamepad_Right2D},
		{TEXT("gamepad.use"), EKeys::Gamepad_FaceButton_Bottom},
		{TEXT("gamepad.cancel"), EKeys::Gamepad_FaceButton_Right},
		// One button, by stance: the two actions run in different combat modes.
		{TEXT("combat.attack_medium"), EKeys::Gamepad_FaceButton_Left},
		{TEXT("spell.cast_selected"), EKeys::Gamepad_FaceButton_Left},
		{TEXT("move.jump"), EKeys::Gamepad_FaceButton_Top},
		{TEXT("gamepad.target_previous"), EKeys::Gamepad_LeftShoulder},
		{TEXT("gamepad.target_next"), EKeys::Gamepad_RightShoulder},
		{TEXT("gamepad.cross_left"), EKeys::Gamepad_LeftTrigger},
		{TEXT("gamepad.cross_right"), EKeys::Gamepad_RightTrigger},
		{TEXT("gamepad.target_nearest"), EKeys::Gamepad_DPad_Up},
		{TEXT("combat.toggle"), EKeys::Gamepad_DPad_Down},
		{TEXT("gamepad.cursor"), EKeys::Gamepad_DPad_Left},
		{TEXT("ui.inventory"), EKeys::Gamepad_DPad_Right},
		{TEXT("move.autorun"), EKeys::Gamepad_LeftThumbstick},
		{TEXT("camera.recenter"), EKeys::Gamepad_RightThumbstick},
		// One button: a tap, and a hold (AcGamepadWheel.h).
		{TEXT("ui.map"), EKeys::Gamepad_Special_Left},
		{TEXT("gamepad.windows"), EKeys::Gamepad_Special_Left},
	};
	return Buttons;
}

FKey AcGamepad::WholeStick(const FKey& Key)
{
	if (Key == EKeys::Gamepad_Left2D || Key == EKeys::Gamepad_LeftX || Key == EKeys::Gamepad_LeftY ||
		Key == EKeys::Gamepad_LeftStick_Up || Key == EKeys::Gamepad_LeftStick_Down ||
		Key == EKeys::Gamepad_LeftStick_Left || Key == EKeys::Gamepad_LeftStick_Right)
	{
		return EKeys::Gamepad_Left2D;
	}
	if (Key == EKeys::Gamepad_Right2D || Key == EKeys::Gamepad_RightX || Key == EKeys::Gamepad_RightY ||
		Key == EKeys::Gamepad_RightStick_Up || Key == EKeys::Gamepad_RightStick_Down ||
		Key == EKeys::Gamepad_RightStick_Left || Key == EKeys::Gamepad_RightStick_Right)
	{
		return EKeys::Gamepad_Right2D;
	}
	return Key;
}

bool AcGamepad::IsWholeStick(const FKey& Key)
{
	return Key == EKeys::Gamepad_Left2D || Key == EKeys::Gamepad_Right2D;
}

FKey AcGamepad::PhysicalControl(const FKey& Key)
{
	return Key == EKeys::Gamepad_LeftTriggerAxis ? EKeys::Gamepad_LeftTrigger
		: Key == EKeys::Gamepad_RightTriggerAxis ? EKeys::Gamepad_RightTrigger : WholeStick(Key);
}

FKey AcGamepad::FindDefaultButton(const FAcInputBindingSet& Bindings, FName ActionId)
{
	const FDefaultButton* Button = DefaultButtons().FindByPredicate(
		[ActionId](const FDefaultButton& Candidate) { return ActionId == Candidate.ActionId; });
	if (!Button)
	{
		return FKey();
	}
	// A button that is another action's default too is not taken by the player having put that action there.
	const auto SharesDefault = [Button](FName Other)
	{
		return DefaultButtons().ContainsByPredicate(
			[Button, Other](const FDefaultButton& Each) { return Other == Each.ActionId && Each.Key == Button->Key; });
	};
	const bool bTaken = Bindings.Entries.ContainsByPredicate([ActionId, Button, &SharesDefault](const FAcInputBindingEntry& Entry)
	{
		const FAcInputActionDefinition* Definition = AcInputActionCatalog::Find(Entry.ActionId);
		return Entry.Device == EAcInputBindingDevice::Gamepad && Entry.Chord.IsValid() && (Entry.ActionId == ActionId ||
			(PhysicalControl(Entry.Chord.Key) == Button->Key && !(Definition && Definition->bSharesButton) &&
				!SharesDefault(Entry.ActionId)));
	});
	return bTaken ? FKey() : Button->Key;
}

void AcGamepad::LayDefaultButtons(FAcInputBindingSet& Bindings)
{
	// All decided against the player's own set before any is laid: two defaults share a button by stance.
	TArray<FDefaultButton, TInlineAllocator<24>> Free;
	for (const FDefaultButton& Button : DefaultButtons())
	{
		if (FindDefaultButton(Bindings, Button.ActionId).IsValid())
		{
			Free.Add(Button);
		}
	}
	for (const FDefaultButton& Button : Free)
	{
		FAcInputChord* Slot = Bindings.FindMutable(Button.ActionId, EAcInputBindingDevice::Gamepad,
			EAcInputBindingSlot::Primary);
		if (ensureMsgf(Slot, TEXT("gamepad default for unknown action %s"), Button.ActionId))
		{
			Slot->Key = Button.Key;
		}
	}
}

FVector2D AcGamepad::ApplyDeadZone(const FVector2D& Raw, float DeadZone)
{
	// A worn stick may never reach its full range; a diagonal can pass it.
	constexpr double FullRange = 0.95;
	const double Size = Raw.Size();
	if (Raw.ContainsNaN() || Size <= DeadZone)
	{
		return FVector2D::ZeroVector;
	}
	return Raw / Size * FMath::Min((Size - DeadZone) / (FullRange - DeadZone), 1.0);
}

FVector2D AcGamepad::LookRate(const FVector2D& Stick, const FAcGamepadSettings& Settings)
{
	constexpr double YawDegPerSecond = 180.0;
	constexpr double PitchDegPerSecond = 110.0;
	constexpr double CurvePower = 1.8;
	const double Size = Stick.Size();
	if (Size <= 0.0)
	{
		return FVector2D::ZeroVector;
	}
	// The curve is on the push, not on each axis, so a diagonal stays a diagonal.
	const FVector2D Curved = Stick / Size * FMath::Pow(FMath::Min(Size, 1.0), CurvePower) * Settings.LookSensitivity;
	return FVector2D(Curved.X * YawDegPerSecond,
		Curved.Y * PitchDegPerSecond * (Settings.bInvertVerticalLook ? -1.0 : 1.0));
}

TOptional<FAcGamepadMovement::FCommand> FAcGamepadMovement::Update(const FVector2D& Stick, float CameraHeadingDeg,
	float CharacterHeadingDeg, float DeltaSeconds)
{
	constexpr float TurnDegPerSecond = 720.0f;
	constexpr double RunAbove = 0.6;
	constexpr double WalkBelow = 0.5;
	// A released stick springs back through the walking range; that is a stop, not a walk.
	constexpr float WalkAfterSeconds = 0.12f;
	const double Push = Stick.Size();
	if (Push <= 0.0)
	{
		Reset();
		return {};
	}
	if (!bMoving)
	{
		bMoving = true;
		HeadingDeg = CharacterHeadingDeg;
	}
	if (Push >= RunAbove)
	{
		bRun = true;
	}
	WalkSeconds = Push < WalkBelow ? WalkSeconds + DeltaSeconds : 0.0f;
	if (WalkSeconds >= WalkAfterSeconds)
	{
		bRun = false;
	}
	const float Wanted = CameraHeadingDeg + static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Stick.X, Stick.Y)));
	const float MostTurn = TurnDegPerSecond * FMath::Max(DeltaSeconds, 0.0f);
	HeadingDeg = FRotator3f::ClampAxis(HeadingDeg +
		FMath::Clamp(FMath::FindDeltaAngleDegrees(HeadingDeg, Wanted), -MostTurn, MostTurn));
	return FCommand{HeadingDeg, bRun};
}

void FAcInputDeviceTracker::NoteKey(const FKey& Key)
{
	// A stick past its dead zone also sends direction presses; NoteAnalog judges the sticks.
	if (!Key.IsValid() || Key.IsTouch() || (Key.IsGamepadKey() && AcGamepad::IsWholeStick(AcGamepad::WholeStick(Key))))
	{
		return;
	}
	Device = Key.IsGamepadKey() ? EAcInputDevice::Gamepad : EAcInputDevice::MouseKeyboard;
	MouseTravel = 0.0;
}

void FAcInputDeviceTracker::NoteAnalog(const FKey& Key, float Value, float StickDeadZone)
{
	// A stick counts once it acts; the margin keeps one resting at the edge of its dead zone from counting.
	constexpr double StickMargin = 0.05;
	constexpr double DeliberateTrigger = 0.5;
	double Push = FMath::Abs(Value);
	double Deliberate = DeliberateTrigger;
	const FKey Stick = AcGamepad::WholeStick(Key);
	if (AcGamepad::IsWholeStick(Stick))
	{
		FVector2D& Position = Stick == EKeys::Gamepad_Left2D ? LeftStick : RightStick;
		(Key == EKeys::Gamepad_LeftY || Key == EKeys::Gamepad_RightY ? Position.Y : Position.X) = Value;
		Push = Position.Size();
		Deliberate = StickDeadZone + StickMargin;
	}
	if (Key.IsGamepadKey() && Push >= Deliberate)
	{
		Device = EAcInputDevice::Gamepad;
		MouseTravel = 0.0;
	}
}

void FAcInputDeviceTracker::NoteMouseMove(const FVector2D& DeltaPixels, double Now)
{
	constexpr double WindowSeconds = 0.25;
	constexpr double DeliberatePixels = 12.0;
	if (Device == EAcInputDevice::MouseKeyboard)
	{
		return;
	}
	if (Now - MouseMoveStarted > WindowSeconds)
	{
		MouseMoveStarted = Now;
		MouseTravel = 0.0;
	}
	MouseTravel += DeltaPixels.Size();
	if (MouseTravel >= DeliberatePixels)
	{
		Device = EAcInputDevice::MouseKeyboard;
		MouseTravel = 0.0;
	}
}
