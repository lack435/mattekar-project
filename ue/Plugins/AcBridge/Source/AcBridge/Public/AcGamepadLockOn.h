#pragma once

#include "Math/Vector.h"
#include "Misc/Optional.h"

/**
 * The gamepad's lock on a target (#9506): while it holds, the camera is kept toward the target and the movement stick's
 * character faces it (FAcGamepadMovement). The player turns it on and off, or has it come by itself in combat. The input
 * source owns it; UAcGamepadLockOnDomain gives it each frame's facts.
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
		/** A friend is being chosen: an enemy passed on the way is not the one the lock comes back to. */
		bool bHelping = false;
		/** From the character to the target, in UE centimeters. */
		FVector Offset{FVector::ZeroVector};
		bool bInSight = false;
	};

	/** The lock button: whether it was the lock's. False with nothing to lock on, when it is the camera's. */
	bool Toggle();
	/** The player chose to drop the lock (toggle or cancel): auto lock-on stays off until the next fight. */
	void LetGo();
	void Release();
	/** The sticks are somebody else's for now: the next use starts from rest. */
	void Pause();
	/** A frame, before the input source reads the lock. */
	void Follow(const FFacts& Facts, float DeltaSeconds);

	bool IsLocked() const { return LockedId != 0; }
	uint32 GetTargetId() const { return LockedId; }

	/** Degrees to turn the camera by this frame, from the UE yaw it has: toward the target, eased. */
	float TurnCamera(float CameraYawDeg, float DeltaSeconds);

	/** Where the target is, in AC degrees. Unset with it on top of the character. */
	TOptional<float> GetTargetHeading() const;

private:
	bool MayLock() const;
	/** Where the target is, as a UE yaw. Unset with it on top of the character, where any direction would do. */
	TOptional<float> GetTargetYaw() const;
	void LockOn(uint32 TargetId);

	FFacts Latest;
	uint32 LockedId = 0;
	/** The target it was on when the player turned to a friend in a fight (#10029): selected again, it is locked on to again. */
	uint32 LeftId = 0;
	/** The enemy selected when the player last helped, for as long as it stays selected. */
	uint32 PassedId = 0;
	/** Let go by the player: the setting does not take it back until the next fight. */
	bool bLetGo = false;
	float UnseenSeconds = 0.0f;
	/** Since the locked target was lost, waiting for the game's own next one. */
	float LostSeconds = 0.0f;

	/** The yaw the camera eases to: the target's, with a little slack so its shuffling does not sway the view. */
	TOptional<float> CameraGoal;
	float CameraSpeed = 0.0f;
};
