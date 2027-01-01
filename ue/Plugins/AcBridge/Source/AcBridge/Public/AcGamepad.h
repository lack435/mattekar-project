#pragma once

#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

struct FAcInputBindingSet;
struct FAcInputActionDefinition;
struct FAcInputChord;

/** The device the player touched last; the UI's button pictures follow it. */
enum class EAcInputDevice : uint8
{
	MouseKeyboard,
	Gamepad,
};

/** Settings > Controls' gamepad rows. */
struct FAcGamepadSettings
{
	static constexpr float MinLookSensitivity = 0.10f;
	static constexpr float MaxLookSensitivity = 3.00f;
	static constexpr float MinStickDeadZone = 0.05f;
	static constexpr float MaxStickDeadZone = 0.50f;
	/** XInput's own recommendation for the left stick (7849 / 32767): a worn stick rests inside it. */
	static constexpr float DefaultStickDeadZone = 0.24f;
	static constexpr float DefaultVibrationStrength = 0.6f;

	float LookSensitivity = 1.0f;
	bool bInvertVerticalLook = false;
	float StickDeadZone = DefaultStickDeadZone;
	/** 0 (off) to 1. */
	float VibrationStrength = DefaultVibrationStrength;
	/** Lock on to the target by itself in combat (AcGamepadLockOn.h). */
	bool bLockOnInCombat = false;
	/** A light push of the movement stick walks; off, it only runs. */
	bool bLightPushWalks = false;
	/** Mark and name what the use button would use (AcGamepadUseHint.h). */
	bool bShowUse = true;

	/** In range, with a broken number back at its default. */
	ACBRIDGE_API FAcGamepadSettings Validated() const;
	ACBRIDGE_API bool Equals(const FAcGamepadSettings& Other) const;
};

/**
 * Gamepad play in the world (#9506). ac.Gamepad switches it: on by default, and off on the retail backend whatever it
 * says. Off, nothing differs: the pad actions map nothing and the default buttons below are not laid over the player's
 * bindings. A button the player bound by hand works in both.
 */
namespace AcGamepad
{
	ACBRIDGE_API bool IsEnabled();
	/** The running session's backend, fixed as it starts: ac.NativeBackend names the next one's. Unset: none has started. */
	ACBRIDGE_API void SetSessionBackend(TOptional<bool> bNative);

	/** A pad button's default action. The one table to edit to change the control scheme. */
	struct FDefaultButton
	{
		const TCHAR* ActionId = nullptr;
		FKey Key;
	};
	ACBRIDGE_API TConstArrayView<FDefaultButton> DefaultButtons();

	/** Whether a pad button can do Definition: not what is the mouse's, its wheel's or the arrow keys' own. */
	ACBRIDGE_API bool TakesButton(const FAcInputActionDefinition& Definition);

	/**
	 * The default button ActionId has over Bindings, the player's own set. None while the player bound another first
	 * button to that action, or that button to anything, by hand: a hand binding always wins.
	 */
	ACBRIDGE_API FKey FindDefaultButton(const FAcInputBindingSet& Bindings, FName ActionId);
	/** Lays every default button over the player's own set. For the live set only: the result is never saved. */
	ACBRIDGE_API void LayDefaultButtons(FAcInputBindingSet& Bindings);

	/** The whole stick a stick direction or axis key belongs to; Key itself for any other. */
	ACBRIDGE_API FKey WholeStick(const FKey& Key);
	ACBRIDGE_API bool IsWholeStick(const FKey& Key);
	/** The control Key is part of: its whole stick, a trigger's press for the same trigger's axis, else Key itself. */
	ACBRIDGE_API FKey PhysicalControl(const FKey& Key);

	/**
	 * Raw with a round dead zone cut out of its middle and the rest stretched to the full range, so the stick's
	 * direction is kept and its first movement past the dead zone is slow.
	 */
	ACBRIDGE_API FVector2D ApplyDeadZone(const FVector2D& Raw, float DeadZone);
	/** A dead-zoned stick's camera turn (X right, Y up) in degrees a second: fine near the middle, fast at the edge. */
	ACBRIDGE_API FVector2D LookRate(const FVector2D& Stick, const FAcGamepadSettings& Settings);
}

/**
 * Which device was used last. A resting stick's drift, a stick that stands still off its middle, a nudged mouse and the
 * synthetic moves Slate sends itself do not change it, so what follows it never flickers.
 */
class ACBRIDGE_API FAcInputDeviceTracker final
{
public:
	EAcInputDevice Get() const { return Device; }
	void NoteKey(const FKey& Key);
	/** One axis of a stick, judged with its other axis against StickDeadZone, or a trigger. */
	void NoteAnalog(const FKey& Key, float Value, float StickDeadZone);
	void NoteMouseMove(const FVector2D& DeltaPixels, double Now);
	void Reset() { *this = FAcInputDeviceTracker(); }

private:
	struct FStick
	{
		FVector2D Position{FVector2D::ZeroVector};
		/** Where it last counted as used; the middle once it is let go, and at first wherever the pad had it. */
		FVector2D UsedAt{FVector2D::ZeroVector};
		/** Each axis has reported once. */
		bool bKnown[2] = {};
	};

	EAcInputDevice Device = EAcInputDevice::MouseKeyboard;
	double MouseMoveStarted = 0.0;
	double MouseTravel = 0.0;
	FStick LeftStick;
	FStick RightStick;
};
