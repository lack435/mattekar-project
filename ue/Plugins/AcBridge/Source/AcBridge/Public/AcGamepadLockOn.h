#pragma once

#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/**
 * The gamepad's lock on a target (#9506): while it holds, the camera is kept toward the target and the movement stick
 * circles it, facing it, with the sidestep, backstep, walk and run every player has. The player turns it on and off, or
 * has it come by itself in combat. The input source owns it; UAcGamepadLockOnDomain gives it each frame's facts.
 */
class ACBRIDGE_API FAcGamepadLockOn final
{
public:
	/** A frame's facts about the selected target. */
	struct FFacts
	{
		/** The world is up for it: the switch, the native session, a view behind the character, no portal, alive. */
		bool bCanLock = false;
		/** The pad was used last. */
		bool bPadInUse = false;
		bool bInCombat = false;
		/** The player's setting: lock by itself in combat. */
		bool bAutomatic = false;
		/** The selection, when it may be locked on now; 0 for none. */
		uint32 TargetId = 0;
		/** Whatever is selected, 0 for nothing. */
		uint32 SelectedId = 0;
		/** The selection is there and is nobody to lock on to now, as a hostile player is not in peace. */
		bool bRefused = false;
		/** From the character to the target, in UE centimeters. */
		FVector Offset{FVector::ZeroVector};
		bool bInSight = false;
	};

	/** What a push of the movement stick asks for: AC_IN_* directions with AC_IN_RUN, and where to face (AC degrees). */
	struct FMove
	{
		uint32 Buttons = 0;
		float HeadingDeg = 0.0f;
	};

	/** The lock button: whether it was the lock's. False with nothing to lock on, when it is the camera's. */
	bool Toggle();
	void Release();
	/** The sticks are somebody else's for now: the next use starts from rest. */
	void Pause();
	/** A frame, before the input source reads the lock. */
	void Follow(const FFacts& Facts, float DeltaSeconds);

	bool IsLocked() const { return LockedId != 0; }
	uint32 GetTargetId() const { return LockedId; }

	/** Degrees to turn the camera by this frame, from the UE yaw it has: toward the target, eased. */
	float TurnCamera(float CameraYawDeg, float DeltaSeconds);

	/**
	 * Stick is dead-zoned (X right, Y up). Unset while it rests or no target is locked. A sideways push circles, and
	 * keeps circling until it has clearly turned toward or away from the target.
	 */
	TOptional<FMove> Move(const FVector2D& Stick, float CharacterHeadingDeg, float DeltaSeconds);

private:
	bool MayLock() const;
	/** Where the target is, as a UE yaw. Unset with it on top of the character, where any direction would do. */
	TOptional<float> GetTargetYaw() const;
	void ReadStick(const FVector2D& Stick);
	void LockOn(uint32 TargetId);

	FFacts Latest;
	uint32 LockedId = 0;
	/** Let go by the player: the setting does not take it back until the next fight. */
	bool bLetGo = false;
	float UnseenSeconds = 0.0f;
	/** Since the locked target was lost, waiting for the game's own next one. */
	float LostSeconds = 0.0f;

	/** The yaw the camera eases to: the target's, with a little slack so its shuffling does not sway the view. */
	TOptional<float> CameraGoal;
	float CameraSpeed = 0.0f;

	int32 Forward = 0;
	int32 Side = 0;
	bool bMoving = false;
	bool bRun = false;
	float PushSeconds = 0.0f;
	float WalkSeconds = 0.0f;
	float HeadingDeg = 0.0f;
};
