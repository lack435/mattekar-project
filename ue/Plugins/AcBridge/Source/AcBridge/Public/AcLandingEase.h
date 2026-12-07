#pragma once

#include "Math/Vector2D.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "UObject/NameTypes.h"

/** Tuning for FAcLandingEase, in UE units (cm, seconds). */
struct FAcLandingEaseTuning
{
	/** An impact: the drawn path was falling faster than this and its vertical speed rose by more than this. */
	double ImpactVerticalChange = 500.0;
	/** How long after an impact the ease runs (it then lets go once settled). */
	double WindowSeconds = 0.25;
	/** While easing, the drawn body never moves sideways faster than this, nor than SpeedScale x its recent speed. */
	double FloorSpeed = 1100.0;
	double SpeedScale = 1.25;
	/** Time constant of the recent drawn speed the limit scales with. */
	double CruiseSeconds = 0.2;
	/** The drawn-to-path gap shrinks by e each DecaySeconds while the speed limit allows. */
	double DecaySeconds = 0.08;
	/** The drawn body never trails the path by more than this. */
	double MaxOffset = 80.0;
	/** A step in the path longer than this in one frame is a cut, not motion. */
	double SnapDistance = 300.0;
	/**
	 * A jump in the clock longer than this (a hitch, the ease not applied for a while) restarts on the path. A frozen
	 * clock (a stalled sim) holds the path and the gap still, so the ease resumes where it was when the sim does.
	 */
	double GapSeconds = 0.5;
};

/**
 * Modern landing ease (#7283, ADR 0060). A hard landing, and the bounce that can follow it, can throw the native
 * local player's simulated position forward in a single ~30 Hz sim step: at the 9AB2 cliff bottom it jumps 1.5 m in
 * one step at three times its running speed, then carries on. The simulation stays faithful; this bends only where
 * the body is drawn. For a short window after an impact (a fall stopped or turned), the drawn ground position
 * follows the path with the gap decaying and its speed limited to its recent speed, so the kick becomes a short
 * glide; height follows the path exactly, so the body never sinks into the ground. It runs on Smooth Own Movement's
 * already-delayed path and adds no delay of its own; outside the window it draws that path exactly.
 */
class ACBRIDGE_API FAcLandingEase
{
public:
	/** The ADR 0060 switch that selects it (Settings > Gameplay > Modern Behaviour). */
	static inline const FName BehaviourId{TEXT("gameplay.modern.landing_ease")};
	void Reset();
	/** The location to draw at NowSeconds for this frame's Path location (the smoothed simulated path). */
	FVector Apply(const FVector& Path, double NowSeconds, const FAcLandingEaseTuning& Tuning);
	/** Drawn minus path after the last Apply; zero outside an ease. */
	FVector GetOffset() const { return FVector(Offset.X, Offset.Y, 0.0); }

private:
	TOptional<FVector> LastPath;
	TOptional<double> LastVerticalSpeed;
	FVector2D Drawn{FVector2D::ZeroVector};
	FVector2D Offset{FVector2D::ZeroVector};
	double LastSeconds = 0.0;
	double EaseUntilSeconds = 0.0;
	double CruiseSpeed = 0.0;
	bool bEasing = false;
};
