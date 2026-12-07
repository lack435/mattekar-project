#pragma once

#include "AcParticles.h"

namespace AcUtil
{
	inline bool IsOutdoorParticleCell(uint32 CellId)
	{
		return (CellId & 0xffffu) < 0x100u;
	}

	inline bool IsAirborneEmitter(const FAcEmitterSpec& Spec)
	{
		if (Spec.bParentLocal)
		{
			return false;
		}
		switch (static_cast<EAcParticleType>(Spec.ParticleType))
		{
		case EAcParticleType::LocalVelocity:
		case EAcParticleType::GlobalVelocity:
		case EAcParticleType::ParabolicLVGA:
		case EAcParticleType::ParabolicLVGAGR:
		case EAcParticleType::ParabolicLVLA:
		case EAcParticleType::ParabolicLVLALR:
		case EAcParticleType::ParabolicGVGA:
		case EAcParticleType::ParabolicGVGAGR:
		case EAcParticleType::Explode:
			return true;
		default:
			return false; // Stationary cards, orbits and converging effects keep their shape.
		}
	}

	// The native census supplies positions, not ages or lifetime IDs. Bend each flight
	// from its unmodified position outside its birth shell. A recycled slot inherits no drift.
	inline FVector ParticleWindOffset(const FVector& AirVelocity, double DistanceCm, const FAcEmitterSpec& Spec)
	{
		const double BirthRadiusCm = 100.0 * FMath::Max(FMath::Abs(Spec.MinOffset), FMath::Abs(Spec.MaxOffset));
		const double Travel = FMath::Max(0.0, DistanceCm - BirthRadiusCm);
		const double Bend = Travel / (Travel + 100.0);
		return AirVelocity * (0.9 * Bend * Bend);
	}
}
