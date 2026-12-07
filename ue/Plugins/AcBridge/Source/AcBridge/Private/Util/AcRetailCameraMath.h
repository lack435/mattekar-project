#pragma once

#include "Engine/EngineTypes.h"
#include "Math/IntPoint.h"
#include "Math/Matrix.h"
#include "Math/Quat.h"
#include "Math/Rotator.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Util/AcFrameMath.h"

/** A camera pose in the retail client's terms, for the v142 retail camera override (#2892 P3). */
struct FAcRetailCameraPose
{
	/** An outdoor landcell: landblock x and y in the top bytes, the 1-based 24 m cell below. */
	uint32 CellId = 0;
	/** Metres, local to that landblock. */
	FVector Origin{FVector::ZeroVector};
	/** The frame quaternion in AC's (w, x, y, z), stored in FQuat's W, X, Y, Z. */
	FQuat Rotation{FQuat::Identity};
	/** Radians; 0 keeps the client's own FOV. */
	float VerticalFovRadians = 0.0f;
};

/**
 * The character's smoothed velocity (cm/s) from successive presentation frames, for the retail follow
 * lead (ac.Cine.RetailLeadMs): the retail client draws the character where its simulation has it now,
 * about a round trip ahead of the pose the Mattekar camera followed, so a follow camera's retail pose
 * is moved on by velocity x lead. A repeated source frame is ignored; a jump faster than any run (a
 * teleport, an origin rebase) resets it.
 */
class FAcRetailLeadVelocity
{
public:
	void Add(uint64 SourceFrameIndex, double ObservedSeconds, const FVector& LocationCm);
	void Reset();
	const FVector& GetVelocity() const { return Velocity; }

private:
	FVector Velocity{FVector::ZeroVector};
	FVector LastLocationCm{FVector::ZeroVector};
	uint64 LastFrameIndex = 0;
	double LastObservedSeconds = 0.0;
	bool bHaveSample = false;
};

class UCameraComponent;

namespace AcUtil
{
	/**
	 * The vertical FOV (radians) UE renders this camera at on a viewport of this size, read off the
	 * engine's own projection (FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle), so it
	 * honours the player's aspect-ratio axis constraint (the engine default MaintainYFOV holds the
	 * vertical FOV the camera's FOV gives at the camera's own AspectRatio, whatever the viewport),
	 * a per-camera override and a constrained aspect alike (#2965). 0 for an empty viewport.
	 */
	float UeRenderedVerticalFovRadians(const UCameraComponent& Camera, EAspectRatioAxisConstraint PlayerConstraint,
		const FIntPoint& ViewportSize);

	inline FQuat UeCameraRotationToRetail(const FRotator& Rotation)
	{
		const FQuat UeRotation = Rotation.Quaternion();
		const FVector UeForward = UeRotation.GetForwardVector();
		const FVector UeUp = UeRotation.GetUpVector();
		const FVector AcForward(UeForward.X, -UeForward.Y, UeForward.Z);
		const FVector AcUp(UeUp.X, -UeUp.Y, UeUp.Z);
		const FVector AcRight = FVector::CrossProduct(AcForward, AcUp);
		// FMatrix rows are the frame's local axes in the world.
		return FMatrix(AcRight, AcForward, AcUp, FVector::ZeroVector).ToQuat();
	}

	/**
	 * A UE camera -- its absolute location (cm: actor location plus the world origin), rotation and
	 * the vertical FOV it renders at (UeRenderedVerticalFovRadians; 0 keeps the client's) -- as the
	 * retail pose. The inverse of the camera domain's decode of the retail viewer (UAcCameraDomain,
	 * under AcWorldToUe's C = (x, -y, z) * 100): a retail frame looks along its local +Y with +Z up,
	 * so the frame's axes are UE's forward and up mirrored in Y, and right = forward x up. False
	 * outside the landblock grid. The cell is always the outdoor landcell under the point; indoors
	 * the bridge resolves the EnvCell from the player's (protocol v143).
	 */
	inline bool UeCameraToRetail(const FVector& AbsoluteCm, const FRotator& Rotation, float VerticalFovRadians,
		FAcRetailCameraPose& OutPose)
	{
		const double AcX = AbsoluteCm.X / AcToUe;
		const double AcY = -AbsoluteCm.Y / AcToUe;
		const double Extent = static_cast<double>(AcExteriorLandblockCount) * AcLandblockMeters;
		if (!(AcX >= 0.0 && AcX < Extent && AcY >= 0.0 && AcY < Extent))
		{
			return false;
		}
		const int32 BlockX = FMath::FloorToInt32(AcX / AcLandblockMeters);
		const int32 BlockY = FMath::FloorToInt32(AcY / AcLandblockMeters);
		// Rounding can land a hair past the landblock; keep it inside the cell it belongs to.
		const double LastInside = AcLandblockMeters - 1.0e-3;
		const double LocalX = FMath::Clamp(AcX - BlockX * AcLandblockMeters, 0.0, LastInside);
		const double LocalY = FMath::Clamp(AcY - BlockY * AcLandblockMeters, 0.0, LastInside);
		constexpr double LandcellMeters = 24.0;
		const uint32 Index = static_cast<uint32>(FMath::FloorToInt32(LocalX / LandcellMeters)) * 8u +
			static_cast<uint32>(FMath::FloorToInt32(LocalY / LandcellMeters)) + 1u;
		OutPose.CellId = (static_cast<uint32>(BlockX) << 24) | (static_cast<uint32>(BlockY) << 16) | Index;
		OutPose.Origin = FVector(LocalX, LocalY, AbsoluteCm.Z / AcToUe);

		OutPose.Rotation = UeCameraRotationToRetail(Rotation);

		OutPose.VerticalFovRadians = VerticalFovRadians > 0.0f && VerticalFovRadians < UE_PI ? VerticalFovRadians : 0.0f;
		return true;
	}
}
