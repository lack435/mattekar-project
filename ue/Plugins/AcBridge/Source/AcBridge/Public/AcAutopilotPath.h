#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Transform.h"
#include "Math/Vector.h"

/**
 * Character autopilot paths for marketing capture (docs/marketing-capture-plan.md piece 3,
 * docs/camera.md "Character autopilot"). A path is a JSON file of waypoints the character walks
 * through; this header is the parsed model and the pure steering the autopilot domain runs each
 * frame. Positions are ABSOLUTE world centimetres (UE axes, independent of origin rebasing).
 *
 *   {"version": 1, "gait": "run", "arrive_cm": 100, "anchor": {"kind": "world"},
 *    "waypoints": [{"absolute_cm": [x, y, z]}, ...]}
 *
 * A player anchor takes `offset_cm` waypoints in the character's frame at Play (x its front,
 * y right, z up), so the same walk works anywhere.
 */

enum class EAcAutopilotGait : uint8
{
	Run,
	Walk,
};

enum class EAcAutopilotAnchorKind : uint8
{
	World,
	Player,
};

enum class EAcAutopilotState : uint8
{
	Idle,
	Playing,
	Done,
	Failed,
};

struct ACBRIDGE_API FAcAutopilotPath
{
	static constexpr int32 Version = 1;
	static constexpr double DefaultArriveCm = 100.0;

	EAcAutopilotGait Gait = EAcAutopilotGait::Run;
	EAcAutopilotAnchorKind AnchorKind = EAcAutopilotAnchorKind::World;
	double ArriveCm = DefaultArriveCm;
	/** World anchor: absolute cm. Player anchor: offsets in the character frame. */
	TArray<FVector> Waypoints;

	/** Parse a path file's JSON. False with OutError on anything the autopilot cannot walk. */
	static bool Parse(const FString& Json, FAcAutopilotPath& OutPath, FString& OutError);
	/** A world-anchored path through these absolute points, as the recorder writes it. */
	static FString ToJson(const TArray<FVector>& AbsoluteWaypointsCm, EAcAutopilotGait Gait);
	/** The waypoints in absolute cm, resolving a player anchor against the character frame at Play. */
	TArray<FVector> Resolve(const FTransform& PlayerFrameAbsolute) const;
};

/** One frame's steering: where to head and how far along the path the character is. */
struct FAcAutopilotStep
{
	/** The waypoint being walked to; Points.Num() once the last one is reached. */
	int32 WaypointIndex = 0;
	bool bArrived = false;
	/** The bridge's desired heading (AC degrees, [0, 360)): the UE yaw of travel plus 90. */
	float HeadingDeg = 0.0f;
	/** Distance walked along the polyline Start -> Points over its length, in [0, 1]. */
	double Progress = 0.0;
	/** Straight-line distance to the current waypoint, cm (0 once arrived). */
	double RemainingCm = 0.0;
};

/**
 * Steer from PlayerAbsoluteCm along Start -> Points[0] -> ... (heights are ignored: the client walks
 * on the ground). The current waypoint counts as reached within ArriveCm, or once the character is
 * past it along its segment, so a near miss never makes the character circle back.
 */
ACBRIDGE_API FAcAutopilotStep AcAutopilotSteer(const FVector& Start, const TArray<FVector>& Points,
	int32 WaypointIndex, const FVector& PlayerAbsoluteCm, double ArriveCm);

/** The bridge heading (AC degrees, [0, 360)) that faces the given UE world direction. */
ACBRIDGE_API float AcAutopilotHeadingForDirection(const FVector& Direction);

/** The recorder's decimation: a new point once the character is SpacingCm from the last one. */
ACBRIDGE_API bool AcAutopilotShouldRecord(const TArray<FVector>& Recorded, const FVector& PlayerAbsoluteCm,
	double SpacingCm);
