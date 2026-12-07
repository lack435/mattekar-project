#pragma once

#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/** Tuning for FAcRemoteErrorSmoother, in UE units (cm, seconds). */
struct FAcRemoteErrorSmootherTuning
{
	/** The drawn body never moves sideways faster than this, nor than SpeedScale x its recent drawn speed. */
	double FloorSpeed = 1100.0;
	double SpeedScale = 1.5;
	/** The drawn-to-simulated gap shrinks by e each DecaySeconds while the speed limit allows. */
	double DecaySeconds = 0.08;
	/** A gap wider than this is a cut, not a glide. */
	double SnapDistance = 300.0;
	/** A pause in presentation longer than this (portal space, a hitch) restarts from the simulated pose. */
	double GapSeconds = 0.5;
	/** Time constant of the recent drawn speed the limit scales with. */
	double CruiseSeconds = 0.4;
};

/** What the last Apply did: #7283 motion captures name the cause of each drawn snap. */
enum class EAcRemoteSmootherResult : uint8
{
	Restarted, // first frame, or after a pause: drawn on the simulation
	Glided,    // followed the simulation within the speed limit
	Cut,       // the gap passed SnapDistance: drawn on the simulation
};

/**
 * Modern remote-motion presentation (#7283, ADR 0060): retail moves a remote creature by sudden corrections -- the
 * sticky pull toward its target at 5x its speed, the catch-up slide toward a late server position, the occasional
 * blip. The simulation stays faithful; this smooths only where the body is drawn. Each frame the drawn ground
 * position follows the simulated one, with the gap decaying and the drawn speed limited, and snaps outright for a
 * gap past SnapDistance or after a pause. Height follows the simulation exactly so jumps and falls are untouched.
 */
class ACBRIDGE_API FAcRemoteErrorSmoother
{
public:
	/** The ADR 0060 switch that selects it (Settings > Gameplay > Modern Behaviour). */
	static inline const FName BehaviourId{TEXT("gameplay.modern.remote_motion")};
	void Reset();
	/** The location to draw at NowSeconds for this frame's Simulated location. */
	FVector Apply(const FVector& Simulated, double NowSeconds, const FAcRemoteErrorSmootherTuning& Tuning);
	/** Drawn minus simulated after the last Apply; zero when reset. */
	FVector GetOffset() const { return Offset; }
	EAcRemoteSmootherResult GetLastResult() const { return LastResult; }

private:
	TOptional<FVector> Drawn;
	FVector Offset{FVector::ZeroVector};
	double LastSeconds = 0.0;
	double CruiseSpeed = 0.0;
	EAcRemoteSmootherResult LastResult = EAcRemoteSmootherResult::Restarted;
};
