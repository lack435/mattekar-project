#pragma once

#include "AcRemoteRunningJump.h"
#include "HAL/Platform.h"
#include "Math/Vector.h"
#include "AcServerPathFollower.h"
#include "AcRemoteErrorSmoother.h"
#include "Misc/Optional.h"

/**
 * #7283 motion capture, the drawn half: ac.Mirror.CaptureMotion Start [radius_m] / Stop. While recording, the object
 * mirror reports each character it moves: where the simulation has it this frame, the pose the character buffer
 * samples, and where it is drawn after the Modern remote-motion smoother and running-jump presentation (with what the
 * latter did, for a remote player while it is on). Stop writes these beside the native rows (AcNativeMotionCapture)
 * under Saved/MotionCaptures/<timestamp>/.
 */
class UAcObjectMirror;
class UWorld;

namespace AcMotionCapture
{
	/** #7283: how a character's drawn pose was chosen this frame, to name the cause of each drawn snap. */
	struct FDrawnCause
	{
		double SimulatedYaw = 0.0;
		double SampledYaw = 0.0;
		double DrawnYaw = 0.0;
		EAcServerPathState Path = EAcServerPathState::None;
		const TCHAR* Smoother = TEXT("off");
		/** What the running-jump prediction did, for a remote player while it is on. */
		TOptional<FAcRemoteRunningJumpTrace> Jump;
	};
	const TCHAR* SmootherName(EAcRemoteSmootherResult Result);

	bool IsRecording();
	/**
	 * ac.Mirror.DebugMotion 1 [radius_m] (AcMotionDebug.cpp): draw, in the world, each nearby creature's simulated,
	 * server and drawn positions, velocity, move-to and sticky targets and collision push. The mirror calls this
	 * once per frame after moving its actors.
	 */
	bool IsDebugDrawing();
	void DrawMotionDebug(UWorld& World, const UAcObjectMirror& Mirror);
	/** Locations in UE units; the yaws are each pose's facing in degrees (the drawn one after the Modern eases). */
	void RecordCharacter(uint32 ObjectId, bool bPlayer, const FVector& Simulated, const FVector& Sampled,
		const FVector& Drawn, const FDrawnCause& Cause = {});
	/** The weight a creature's legs were last posed with from the locomotion under an action (0 when not split). */
	void RecordLowerBody(uint32 ObjectId, float Weight);
}
