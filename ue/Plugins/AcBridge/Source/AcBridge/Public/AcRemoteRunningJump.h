#pragma once

#include "AcAnimationCursorSampler.h"
#include "Containers/Array.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"

struct FAcNativeRemoteLandingSample;

/** What the running-jump presentation did this frame, for ac.Mirror.CaptureMotion. */
struct FAcRemoteRunningJumpTrace
{
	uint8 Phase = 0;
	bool bRunPose = false;
	bool bGrounded = false;
	uint32 ForwardCommand = 0;
	uint16 MotionStamp = 0;
	uint16 GroundPositionStamp = 0;
	double VerticalSpeed = 0.0;
	double RunSpeed = 0.0;
};

/**
 * Modern remote running-jump presentation (#7283, ADR 0060). Retail's jump message leaves another player in Ready, and
 * nothing re-asserts the run while they hold forward: the client then moves them only by the server's grounded
 * positions, about one a second, so the body stands for half a second and slides the rest with idle legs, every
 * second until their motion changes. From the landing, this draws the body at the newest grounded server position
 * advanced at the speed measured before the jump (for at most PredictionSeconds), eases each new position's
 * correction out, poses the pre-jump run cycle while the body advances, and hands back to the simulation when the
 * motion changes, the server shows a stop or turn, or positions stop arriving. Presentation only: the simulation,
 * picking inputs and everything sent are unchanged.
 */
class FAcRemoteRunningJump final
{
public:
	static inline const FName BehaviourId{TEXT("gameplay.modern.remote_running_jump")};

	/** The terrain height under an absolute X, Y, when the landscape there is loaded. */
	using FGroundHeight = TFunctionRef<TOptional<double>(double X, double Y)>;

	/** Drawn: this frame's drawn location (after the remote smoother); Simulated: the simulation's own location. Both
	 *  absolute (world origin added). Returns where to draw. */
	FVector Apply(const FVector& Drawn, const FVector& Simulated, const AcObject& Object,
		const FAcNativeRemoteLandingSample& Motion, double Now, FGroundHeight GroundHeight);
	/** Returned location minus Drawn after the last Apply. */
	FVector GetOffset() const { return Offset; }
	TOptional<FAcAnimationCursorSampler::FSample> GetRunPose() const;
	FAcRemoteRunningJumpTrace GetTrace() const { return Trace; }

private:
	enum class EPhase : uint8 { Idle, Running, Airborne, Predicting, Converging };

	void StartPredicting(const FVector& Drawn, double Now);
	static bool IsOnTerrain(const FVector& Location, FGroundHeight GroundHeight);
	/** Whether the terrain between From and To changes height steeper than anyone runs. */
	static bool LeavesTerrain(const FVector& From, const FVector& To, FGroundHeight GroundHeight);
	void StartConverging(double Now, bool bAwaitNextServerPosition);
	FVector Predict(const FVector& Drawn, double Now) const;

	EPhase Phase = EPhase::Idle;
	TOptional<double> LastTime;
	double PhaseStart = 0.0;
	double LastApproach = 0.0;
	double RunSince = 0.0;
	double RunSeen = 0.0;
	double AnimationTime = 0.0;
	double ReferenceTime = 0.0;
	double VerticalRate = 0.0;
	double RunMotionSpeed = 0.0;
	uint16 Instance = 0;
	uint16 TeleportStamp = 0;
	uint16 MotionStamp = 0;
	uint16 GroundPositionStamp = 0;
	uint32 RunStyle = 0;
	TArray<TPair<double, FVector>> RunSamples;
	FVector2D Velocity{FVector2D::ZeroVector};
	FVector PreviousDrawn{FVector::ZeroVector};
	FVector Reference{FVector::ZeroVector};
	FVector Correction{FVector::ZeroVector};
	FVector Previous{FVector::ZeroVector};
	FVector Offset{FVector::ZeroVector};
	double AirborneHeightOffset = 0.0;
	FAcAnimationCursorSampler::FObservation RunClip;
	FAcRemoteRunningJumpTrace Trace;
	bool bAirborne = false;
	bool bAwaitServer = false;
	bool bSawAirborneReady = false;
	bool bSawDescent = false;
	bool bPosingRun = false;
	// The newest reference stands on the terrain, so the predicted body follows the terrain's height.
	bool bOnTerrain = false;
};
