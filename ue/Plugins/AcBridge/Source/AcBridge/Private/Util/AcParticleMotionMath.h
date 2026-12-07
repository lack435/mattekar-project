#pragma once

#include "AcParticles.h"
#include "Math/Quat.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"

namespace AcUtil
{
	// Raw inputs and the stored outputs use AC axes/units. Rotate only the local
	// parameters at birth; subsequent displacement is already in world axes.
	inline void InitializeParticleMotion(EAcParticleType Type, const FQuat& ParentRotationUe,
		const FVector& HookOffsetAc, FVector& Offset, FVector& A, FVector& B, FVector& C)
	{
		const auto RotateAc = [&ParentRotationUe](const FVector& Value)
		{
			const FVector Rotated = ParentRotationUe.RotateVector(FVector(Value.X, -Value.Y, Value.Z));
			return FVector(Rotated.X, -Rotated.Y, Rotated.Z);
		};
		// Particle::Init (0x51D4C8) adds the hook origin before rotating. The
		// hook quaternion and parent scale do not participate in this operation.
		Offset = RotateAc(HookOffsetAc + Offset);
		switch (Type)
		{
			case EAcParticleType::Still:
				A = B = C = FVector::ZeroVector;
				break;
			case EAcParticleType::LocalVelocity:
				A = RotateAc(A);
				B = C = FVector::ZeroVector;
				break;
			case EAcParticleType::ParabolicLVGA:
				A = RotateAc(A);
				C = FVector::ZeroVector;
				break;
			case EAcParticleType::ParabolicLVGAGR:
			case EAcParticleType::Swarm:
				A = RotateAc(A);
				break;
			case EAcParticleType::ParabolicLVLA:
				A = RotateAc(A);
				B = RotateAc(B);
				C = FVector::ZeroVector;
				break;
			case EAcParticleType::ParabolicLVLALR:
				A = RotateAc(A);
				B = RotateAc(B);
				C = RotateAc(C);
				break;
			case EAcParticleType::ParabolicGVGA:
				C = FVector::ZeroVector;
				break;
			case EAcParticleType::GlobalVelocity:
				B = C = FVector::ZeroVector;
				break;
			case EAcParticleType::Implode:
				// Component-wise scaling is AFTER rotation, including hook origin.
				Offset *= C;
				C = Offset;
				break;
			case EAcParticleType::Explode:
			case EAcParticleType::ParabolicGVGAGR:
			default:
				break;
		}
	}

	inline bool NormalizeParticleDirection(FVector& Direction)
	{
		// Retail normalize_check_small (0x4524A0) compares length, including
		// equality on the successful path. FVector::Normalize takes a squared
		// tolerance and uses strict >, so express this shared boundary directly.
		constexpr double MinimumLength = 0.0002;
		const double SizeSquared = Direction.SizeSquared();
		if (SizeSquared >= FMath::Square(MinimumLength))
		{
			Direction /= FMath::Sqrt(SizeSquared);
			return true;
		}
		Direction = FVector::ZeroVector;
		return false;
	}

	inline FVector ParticleExplodeDirection(const FVector& Shape, float Azimuth, float Elevation)
	{
		// Retail 0x51D746-0x51D76B: only X/Y contain cos(elevation).
		const double ElevationCosine = FMath::Cos(Elevation);
		FVector Direction(
			FMath::Cos(Azimuth) * ElevationCosine * Shape.X,
			FMath::Sin(Azimuth) * ElevationCosine * Shape.Y,
			FMath::Sin(Elevation) * Shape.Z);
		NormalizeParticleDirection(Direction);
		return Direction;
	}

	inline FVector ParticleDisplacementAc(EAcParticleType Type, float Age,
		const FVector& Offset, const FVector& A, const FVector& B, const FVector& C)
	{
		switch (Type)
		{
			case EAcParticleType::LocalVelocity:
			case EAcParticleType::GlobalVelocity:
				return Offset + A * Age;
			case EAcParticleType::ParabolicLVGA:
			case EAcParticleType::ParabolicLVGAGR:
			case EAcParticleType::ParabolicLVLA:
			case EAcParticleType::ParabolicLVLALR:
			case EAcParticleType::ParabolicGVGA:
			case EAcParticleType::ParabolicGVGAGR:
				return Offset + A * Age + B * (0.5f * Age * Age);
			case EAcParticleType::Swarm:
				return Offset + A * Age + FVector(
					FMath::Cos(B.X * Age) * C.X,
					FMath::Sin(B.Y * Age) * C.Y,
					FMath::Cos(B.Z * Age) * C.Z);
			case EAcParticleType::Explode:
				// A.X drives both X and Y; only Z has the extra A.Z term.
				return Offset + FVector(
					(B.X * Age + C.X * A.X) * Age,
					(B.Y * Age + C.Y * A.X) * Age,
					(B.Z * Age + C.Z * A.X + A.Z) * Age);
			case EAcParticleType::Implode:
				// Actual instructions 0x51D18F/0x51D194 use cos*C + t*t*B.
				return Offset + C * FMath::Cos(A.X * Age) + B * (Age * Age);
			case EAcParticleType::Still:
			default:
				return Offset;
		}
	}

	inline FQuat ParticleSimulationRotationUe(EAcParticleType Type, float Age,
		const FQuat& SelectedParentRotationUe, const FVector& StoredCAc)
	{
		if (Type != EAcParticleType::ParabolicLVGAGR &&
			Type != EAcParticleType::ParabolicLVLALR &&
			Type != EAcParticleType::ParabolicGVGAGR)
		{
			// Other types write only the origin of the identity-initialized part.
			return FQuat::Identity;
		}
		const FVector RotationVector = StoredCAc * Age;
		const double Angle = RotationVector.Size();
		if (Angle < 0.0002)
		{
			return SelectedParentRotationUe;
		}
		// Frame::rotate first turns this vector into the selected frame and then
		// globally applies its axis-angle quaternion: equivalently parent * local.
		// Reflecting C=(x,-y,z) conjugates the quaternion, not just its vector part.
		const FQuat SpinAc(RotationVector / Angle, Angle);
		const FQuat SpinUe(-SpinAc.X, SpinAc.Y, -SpinAc.Z, SpinAc.W);
		return (SelectedParentRotationUe * SpinUe).GetNormalized();
	}

	inline FTransform ParticleSetupPartFrameUe(const FAcEmitterSpec& Spec)
	{
		if (!Spec.bHasPartOffset)
		{
			return FTransform::Identity;
		}
		// Exported baked = part * raw hook. Undo the hook to recover the
		// parent frame; do not mistake the hook orientation for particle heading.
		const FQuat PartRotationAc = (Spec.AcRot * Spec.AcPartRot.Inverse()).GetNormalized();
		const FVector PartOriginAc = Spec.AcOffset - PartRotationAc.RotateVector(Spec.AcPartOffset);
		return FTransform(
			FQuat(-PartRotationAc.X, PartRotationAc.Y, -PartRotationAc.Z, PartRotationAc.W),
			FVector(PartOriginAc.X, -PartOriginAc.Y, PartOriginAc.Z) * 100.0,
			FVector::OneVector);
	}

	inline FVector ParticleHookOffsetAc(const FAcEmitterSpec& Spec)
	{
		return Spec.bHasPartOffset ? Spec.AcPartOffset : Spec.AcOffset;
	}
}
