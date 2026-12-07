#pragma once

#include "AcItemStudio.h"
#include "Math/Box.h"
#include "Math/Quat.h"
#include "Math/Vector.h"

/**
 * The item studio's held poses and scripted motion (AcItemStudio::Render; issue #3277): where the item is in the
 * world, so an element effect's gravity, drag and wake read as they do in game. Pure geometry, no world.
 */
namespace AcItemStudioMotion
{
	/** True when Options hold the item in the world: a world pose, an element or a motion. */
	bool IsHeld(const AcItemStudio::FOptions& Options);

	/** The item's axes in its own frame, from its bounds: OutLength along its longest extent, toward the end farther
	 *  from the grip (the origin); OutFace across its thinnest, the normal of its broad face (a blade's flat). */
	void FindAxes(const FBox& Bounds, FVector& OutLength, FVector& OutFace);

	/** The rotation from the item's frame into the world that holds it as Options pose it: its length PosePitch
	 *  degrees above level along +X, its face toward +Y turned PoseRoll degrees about the length. */
	FQuat FindHoldRotation(const FVector& Length, const FVector& Face, const AcItemStudio::FOptions& Options);

	/** The unit direction from the target to a held shot's camera: Yaw degrees around the vertical from +Y (the held
	 *  item's face; 90 looks down its length from behind the hand), Pitch degrees above level. */
	FVector FindEyeDirection(double YawDeg, double PitchDeg);

	/** Where the motion has the held item: a rotation about the hand (the item's origin) and an offset, both in the
	 *  world and applied after the hold. Follow is the part of the offset the camera keeps pace with. */
	struct FMotionPose
	{
		FQuat Rotation{FQuat::Identity};
		FVector Offset{FVector::ZeroVector};
		FVector Follow{FVector::ZeroVector};
	};

	/** Seconds a swing takes at Options' speed; it holds its last angle afterwards. */
	double GetSwingSeconds(const AcItemStudio::FOptions& Options);

	/** The motion at Seconds (clamped to 0 below), for an item held with its length along WorldLength and its face
	 *  along WorldFace: a swing turns it about its face's normal (the edge leads, from Arc/2 above the hold to Arc/2
	 *  below it), a run carries it along its level heading, an idle sways it a few degrees. */
	FMotionPose Evaluate(const AcItemStudio::FOptions& Options, const FVector& WorldLength, const FVector& WorldFace,
		double Seconds);
}
