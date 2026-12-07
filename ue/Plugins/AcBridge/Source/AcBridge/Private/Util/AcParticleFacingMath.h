#pragma once

#include "AcParticleFacing.h"
#include "Math/Matrix.h"
#include "Math/Quat.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

namespace AcUtil
{
	// The runtime mesh keeps the AC axes under C=(x,-y,z), not a bounds-derived
	// sprite normal. ToViewerWorld is viewer minus the transformed sort center,
	// in UE centimeters. ParticleWorldRotation is the simulated, unscaled frame.
	inline FQuat ParticleFacingRotation(EAcParticleFacingMode Mode,
		const FQuat& ParticleWorldRotation, const FVector& ToViewerWorld)
	{
		const int32 ModeValue = static_cast<int32>(Mode);
		if (ModeValue < 2 || ModeValue > 5 || ToViewerWorld.ContainsNaN())
		{
			return ParticleWorldRotation;
		}

		// The draw heading points FROM the viewer TO the part. At coincident
		// points the source uses +Z, with a 0.0002-meter distance threshold.
		constexpr double CoincidentDistanceCm = 0.02;
		const double DistanceSquared = ToViewerWorld.SizeSquared();
		if (!FMath::IsFinite(DistanceSquared))
		{
			return ParticleWorldRotation;
		}
		const FVector Heading = DistanceSquared <= FMath::Square(CoincidentDistanceCm)
			? FVector::UpVector : -ToViewerWorld / FMath::Sqrt(DistanceSquared);
		FVector Axes[3] = {
			ParticleWorldRotation.GetAxisX(),
			ParticleWorldRotation.GetAxisY(),
			ParticleWorldRotation.GetAxisZ(),
		};

		if (Mode == EAcParticleFacingMode::Full)
		{
			// Full heading replaces the frame: AC +Y points along Heading and
			// AC +Z has zero roll against world up. After reflection this is UE
			// -Y along Heading. The exact vertical case uses heading azimuth 0.
			const double HorizontalSize = FMath::Sqrt(
				Heading.X * Heading.X + Heading.Y * Heading.Y);
			Axes[0] = HorizontalSize > 0.0
				? FVector(-Heading.Y / HorizontalSize, Heading.X / HorizontalSize, 0.0)
				: FVector::YAxisVector;
			Axes[1] = -Heading;
			Axes[2] = FVector::CrossProduct(Axes[0], Axes[1]);
		}
		else
		{
			// Preserve the selected LOCAL frame axis. Its preceding cyclic axis
			// (X->Z, Y->X, Z->Y) takes the heading projected onto the rotation
			// plane. Reflecting local AC Y changes that target's sign only.
			const int32 FixedAxis = ModeValue - 3;
			const int32 FacingAxis = (FixedAxis + 2) % 3;
			const int32 RemainingAxis = (FacingAxis + 2) % 3;
			FVector Projected = Heading - Axes[FixedAxis] *
				FVector::DotProduct(Heading, Axes[FixedAxis]);
			// Retail projects the already normalized heading, then compares its
			// dimensionless length with 0.0002. No meter-to-cm conversion here.
			constexpr double MinimumProjectedLength = 0.0002;
			const double ProjectedSquared = Projected.SizeSquared();
			if (ProjectedSquared < FMath::Square(MinimumProjectedLength))
			{
				// Looking along the preserved axis leaves its original basis intact.
				return ParticleWorldRotation;
			}
			Projected /= FMath::Sqrt(ProjectedSquared);
			Axes[FacingAxis] = FacingAxis == 1 ? -Projected : Projected;
			Axes[RemainingAxis] = FVector::CrossProduct(Axes[FacingAxis], Axes[FixedAxis]);
		}

		FMatrix Basis = FMatrix::Identity;
		Basis.SetAxes(&Axes[0], &Axes[1], &Axes[2]);
		return FQuat(Basis).GetNormalized();
	}
}
