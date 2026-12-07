#pragma once

#include "Math/Vector2D.h"
#include "Math/Vector.h"
#include "UObject/NameTypes.h"

/** Tuning for FAcStickyEase, in UE units (cm, degrees, seconds). */
struct FAcStickyEaseTuning
{
	/**
	 * Time constant of the critically damped spring that pulls the drawn body back onto the path. A 38 deg sticky
	 * turn has settled to within 2 deg after about 5x this; 0 draws the path exactly.
	 */
	double SettleSeconds = 0.03;
	/** The drawn body never trails the path by more than this much ground or turn. */
	double MaxOffset = 60.0;
	double MaxYawOffset = 90.0;
	/** A step in the path longer than this in one frame is a cut, not motion. */
	double SnapDistance = 300.0;
	/** A jump in the clock longer than this restarts on the path; a frozen clock holds the ease still. */
	double GapSeconds = 0.5;

	/** The defaults with SettleSeconds from ac.Crowd.Melee.StickyEaseSeconds, for tuning live. */
	static FAcStickyEaseTuning FromConsole();
};

/** What FAcStickyEase draws for a frame. */
struct FAcStickyEasePose
{
	FVector Location{FVector::ZeroVector};
	double Yaw = 0.0;
};

/**
 * Modern sticky melee ease (#7283, ADR 0060). While the native local player is stuck to its melee target, the sim
 * sets the full heading to the target in one step (up to ~40 deg at the first swing after an approach) and pulls the
 * body to the target's range at five times its run speed (a ~20 cm hop in one frame). Retail does the same. The
 * simulation and everything sent stay faithful; this bends only where the body is drawn: while armed, the path's
 * ground motion and turn go into an offset that a critically damped spring pulls back to zero, so a snap becomes a
 * quick turn or step. Disarmed, the path passes through and any offset left settles on its own; once settled the
 * path is drawn exactly. Height always follows the path.
 */
class ACBRIDGE_API FAcStickyEase
{
public:
	/** The ADR 0060 switch that selects it (Settings > Gameplay > Modern Behaviour). */
	static inline const FName BehaviourId{TEXT("gameplay.modern.sticky_melee_ease")};
	void Reset();
	/**
	 * The pose to draw at display time NowSeconds for this frame's path location and yaw (degrees). The path runs
	 * behind the sim: StickyTargetId is what the sim holds at SimSeconds, so the ease arms once the drawn pose reaches
	 * the sim step that stuck and disarms once it passes the last step still stuck.
	 */
	FAcStickyEasePose Apply(const FVector& Path, double PathYaw, uint32 StickyTargetId, double SimSeconds,
		double NowSeconds, const FAcStickyEaseTuning& Tuning);
	bool IsSettled() const { return !bActive; }

private:
	void RestartOnPath();
	bool IsArmed(uint32 StickyTargetId, double SimSeconds, double NowSeconds);

	double PreviousSimSeconds = 0.0;
	double StuckFromSeconds = 0.0;
	double StuckUntilSeconds = -1.0;
	bool bStuck = false;
	FVector LastPath{FVector::ZeroVector};
	double LastYaw = 0.0;
	double LastSeconds = 0.0;
	FVector2D Offset{FVector2D::ZeroVector};
	FVector2D OffsetVelocity{FVector2D::ZeroVector};
	double YawOffset = 0.0;
	double YawOffsetVelocity = 0.0;
	bool bHasLast = false;
	bool bActive = false;
};
