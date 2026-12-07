#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

/**
 * Cinematic camera paths for marketing capture (docs/marketing-capture-plan.md piece 2,
 * docs/camera.md "Cinematic camera"). A path is a JSON file; this header is the parsed model and
 * the pure evaluation the cinematic domain runs each frame. Everything here works in ABSOLUTE
 * world centimetres (UE axes, independent of origin rebasing); the domain converts to the rebased
 * world at the end.
 */

enum class EAcCinematicMove : uint8
{
	Keyframes,
	Orbit,
	Follow,
};

enum class EAcCinematicEase : uint8
{
	Linear,
	In,
	Out,
	InOut,
};

/**
 * What a path's local frame is attached to. World: identity, so keyframes are absolute world cm.
 * Player: the mirrored character, x forward (the character's front), y right, z up, origin at the
 * actor root. Point: a fixed absolute point with world axes.
 */
enum class EAcCinematicAnchorKind : uint8
{
	World,
	Player,
	Point,
};

enum class EAcCinematicPlayState : uint8
{
	Idle,
	Playing,
	Done,
};

/** One keyframe in the anchor's local frame (absolute world cm and rotation for a world anchor). */
struct FAcCinematicKeyframe
{
	double TimeSeconds = 0.0;
	FVector Location{FVector::ZeroVector};
	FRotator Rotation{FRotator::ZeroRotator};
	float FovDeg = 60.0f;
};

/** Orbit around the anchor: yaw 0 puts the camera in front of the character (ac_object_shot's convention). */
struct FAcCinematicOrbit
{
	double RadiusCm = 400.0;
	double HeightCm = 160.0;
	double StartYawDeg = 0.0;
	double SweepDeg = 90.0;
	FVector LookAtOffsetCm{0.0, 0.0, 150.0};
};

/** Follow the player at a character-local offset, with exponential position lag. */
struct FAcCinematicFollow
{
	FVector OffsetCm{-400.0, 0.0, 200.0};
	double LagSeconds = 0.6;
	FVector LookAtOffsetCm{0.0, 0.0, 150.0};
};

/** One evaluated camera pose. LookTarget is set when the rotation aims at a point. */
struct FAcCinematicPose
{
	FVector Location{FVector::ZeroVector};
	FRotator Rotation{FRotator::ZeroRotator};
	float FovDeg = 60.0f;
	bool bHasLookTarget = false;
	FVector LookTarget{FVector::ZeroVector};
};

/** A parsed version-1 path file. Fields are valid only after Parse succeeds. */
struct ACBRIDGE_API FAcCinematicPath
{
	EAcCinematicMove Move = EAcCinematicMove::Keyframes;
	/** Eased playback length. 0 means: a static framing (keyframes) or follow until Stop. */
	double DurationSeconds = 0.0;
	EAcCinematicEase Ease = EAcCinematicEase::Linear;
	float FovDeg = 60.0f;
	EAcCinematicAnchorKind AnchorKind = EAcCinematicAnchorKind::World;
	FVector AnchorPointAbsoluteCm{FVector::ZeroVector};
	/** Optional look-at that overrides keyframe rotations and the orbit/follow look offset. */
	bool bHasLookAt = false;
	EAcCinematicAnchorKind LookAtKind = EAcCinematicAnchorKind::Player;
	/** Player look-at: offset in the character frame from the actor root. */
	FVector LookAtOffsetCm{FVector::ZeroVector};
	/** Point look-at: absolute world cm. */
	FVector LookAtPointAbsoluteCm{FVector::ZeroVector};
	TArray<FAcCinematicKeyframe> Keyframes;
	FAcCinematicOrbit Orbit;
	FAcCinematicFollow Follow;

	/** Parse a version-1 path. On failure OutPath is untouched and OutError says why. */
	static bool Parse(const FString& Json, FAcCinematicPath& OutPath, FString& OutError);

	/** Whether the path has reached its end (it then holds the last pose until Stop). */
	bool IsFinishedAt(double ElapsedSeconds) const;
	/** Linear playback progress 0..1 (0 for a follow that runs until Stop). */
	double GetProgress(double ElapsedSeconds) const;
	/** Whether the anchor (or a player look-at) needs the mirrored player. */
	bool NeedsPlayer() const;
};

ACBRIDGE_API double AcCinematicEase(EAcCinematicEase Ease, double Alpha);

/** Aim from From at To (zero rotation when they coincide). */
ACBRIDGE_API FRotator AcCinematicLookRotation(const FVector& From, const FVector& To);

/** One frame of follow lag: frame-rate independent exponential approach, never overshoots. */
ACBRIDGE_API FVector AcCinematicFollowSmooth(const FVector& Current, const FVector& Target,
	double LagSeconds, double DeltaSeconds);

/**
 * One frame of free-camera flight (ac.Cine.Free), the creature review's flight: Axes X forward and Y right
 * follow the view, Z is always world up. The direction clamps to unit length and DeltaSeconds to 0.1 s, so
 * a hitch never throws the camera.
 */
ACBRIDGE_API FVector AcCinematicFreeFlyStep(const FVector& Location, const FRotator& Rotation, const FVector& Axes,
	double SpeedCmPerSecond, double DeltaSeconds);

/** Turn the free camera by a mouse delta (x right, y up) at DegreesPerUnit; pitch clamps to +-89, roll is 0. */
ACBRIDGE_API FRotator AcCinematicFreeLook(const FRotator& Rotation, const FVector2D& MouseDelta, double DegreesPerUnit);

/** The free camera's speed scale after WheelSteps mouse-wheel notches (up is faster): x1.5 a notch, within [1/16, 16]. */
ACBRIDGE_API double AcCinematicFreeSpeedScale(double Scale, int32 WheelSteps);

/**
 * Evaluate the path at ElapsedSeconds (clamped to its duration). AnchorAbsolute is the anchor's
 * absolute frame (identity for a world anchor); LookAtAbsolute is the resolved path look-at, or null
 * when the path has none. A follow move returns the unlagged target pose; the caller applies the lag.
 */
ACBRIDGE_API FAcCinematicPose AcEvaluateCinematicPath(const FAcCinematicPath& Path, double ElapsedSeconds,
	const FTransform& AnchorAbsolute, const FVector* LookAtAbsolute);
