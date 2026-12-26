#pragma once

#include "Math/Vector2D.h"
#include "Misc/Optional.h"

/** How fast a push of the movement stick goes. */
enum class EAcGamepadGait : uint8
{
	Run,
	Walk,
	/** Settings > Gamepad > Light Push Walks. */
	ByPush
};

/**
 * Turns the movement stick into what a keyboard player has: the character faces where the camera looks, or the target it
 * is locked on to, and runs, sidesteps, backsteps or does two of them. It writes no speed of its own.
 */
class ACBRIDGE_API FAcGamepadMovement final
{
public:
	struct FCommand
	{
		/** AC_IN_* directions with AC_IN_RUN: none of the first while the character still turns to the facing. */
		uint32 Buttons = 0;
		/** AC degrees, [0, 360). */
		float HeadingDeg = 0.0f;
	};

	struct FFacts
	{
		/** AC degrees to face; unset with the target on top of the character, where any direction would do. */
		TOptional<float> FacingDeg;
		float CharacterHeadingDeg = 0.0f;
		EAcGamepadGait Gait = EAcGamepadGait::Run;
		/** The character runs by itself: it is steered by the facing with the stick at rest too. */
		bool bAutorun = false;
	};

	/** Stick is dead-zoned (X right, Y up). Unset while it rests or has not clearly left its middle. */
	TOptional<FCommand> Update(const FVector2D& Stick, const FFacts& Facts, float FrameSeconds);
	void Reset() { *this = FAcGamepadMovement(); }
	/** The stick moves the character. */
	bool IsMoving() const { return bMoving; }

private:
	bool MayStart(double Push, EAcGamepadGait Gait) const;
	void ReadDirections(const FVector2D& Stick);
	void ReadGait(double Push, EAcGamepadGait Gait, float DeltaSeconds);
	/** Turns the heading toward the facing; whether it is near enough to it to move. */
	bool Face(const FFacts& Facts, float DeltaSeconds);

	bool bMoving = false;
	/** Moving, and has turned to the facing since the push began. */
	bool bFaced = false;
	bool bRun = false;
	int32 Forward = 0;
	int32 Side = 0;
	/** Since the stick left its middle. */
	float PushSeconds = 0.0f;
	/** The furthest the push has gone, and how long it has gone no further. */
	double FurthestPush = 0.0;
	float SettledSeconds = 0.0f;
	/** How long the push has been too light to tell a direction by at once. */
	float LightSeconds = 0.0f;
	float WalkSeconds = 0.0f;
	/** The heading last asked for, while there is one. */
	TOptional<float> HeadingDeg;
};
