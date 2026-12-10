#pragma once

#include "HAL/Platform.h"

#include "AcCore/AcRynthLink.h"

#include <optional>

/**
 * The movement keys Rynth holds for the player (RynthLink's KEY, AUTORUN, STOP and JUMP; re/wire/native-rynthlink.md
 * "Movement"), as AcInputButtons the session's movement adds to the player's own. Rynth's model is the one its own
 * driver keeps: one forward or backward motion (walk and run forward are the one key, as there: a plugin may stop
 * with WalkForward what it started with RunForward), one turn, one sidestep and its own autorun. A jump holds the
 * motions it moves with and the jump key until the charge reaches the extent Rynth asked for, then lets the jump go
 * and drops those motions once the release has been applied. Called only by the transport thread.
 */
class FAcNativeRynthDrive final
{
public:
	// KEY. False for a motion Rynth does not send (it holds nothing).
	bool ApplyKey(uint32 Motion, bool bDown, bool bRun);
	void SetAutorun(bool bOn) { bAutorun = bOn; }
	bool IsAutorunActive() const { return bAutorun; }
	// Releases every key and the autorun, and drops a jump being charged (STOP, a lost connection, a teleport).
	void Release();
	// The player's Stop (retail's StopCompletely): the keys Rynth holds now stop moving the player until Rynth presses
	// them again, its autorun ends (until it turns it on again) and a jump being charged is dropped.
	void LatchStop();
	// JUMP: Velocity in the character's frame says which motions the jump moves with (and whether it walks).
	void StartJump(float Extent, const AcCore::FVector3& Velocity, double Now);

	// The buttons Rynth holds now. Charge is the player's jump charge (absent while none is being charged): a jump
	// lets go once it reaches Rynth's extent, or when no charge started after the press was applied.
	uint32 GetButtons(std::optional<float> Charge, double Now);
	// The buttons the movement applied: moves a jump from its press to its release and its end.
	void ObserveApplied(uint32 AppliedButtons);

	// A jump that never charges (the player cannot jump) lets go after this long.
	static constexpr double JumpTimeoutSeconds = 1.5;

private:
	enum class EJumpPhase : uint8
	{
		None,
		Pressing,
		Charging,
		Releasing,
	};

	uint32 Forward = 0;
	uint32 Turn = 0;
	uint32 Sidestep = 0;
	bool bRun = true;
	bool bAutorun = false;
	// The held keys the player's Stop ended; a press of the same axis lifts it.
	uint32 StopLatch = 0;

	EJumpPhase JumpPhase = EJumpPhase::None;
	uint32 JumpButtons = 0;
	float JumpExtent = 0.0f;
	double JumpDeadline = 0.0;
};
