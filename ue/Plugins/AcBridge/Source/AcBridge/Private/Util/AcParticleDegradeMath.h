#pragma once

#include "AcParticleFacing.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"

namespace AcUtil
{
	constexpr float RemasteredGeyserDistanceM = 120.0f;

	inline float GeyserDistanceOpacity(float DistanceM, float MaximumM)
	{
		// Fade the whole vent together; individual moving cards must not cross
		// separate visibility thresholds. Honor a lower diagnostic distance cap.
		const float T = FMath::Clamp((DistanceM / FMath::Max(MaximumM, 0.01f) - 0.5f) * 2.0f, 0.0f, 1.0f);
		return 1.0f - T * T * (3.0f - 2.0f * T);
	}

	inline float ParticleMaxDegradeDistance(const FAcParticleDrawPolicy& Policy)
	{
		const int32 Count = Policy.DegradeLevels.Num();
		return Count == 0 ? 100.0f : Policy.DegradeLevels[FMath::Max(0, Count - 2)].MaxDistance;
	}

	inline FVector ParticleViewerCenter(const FTransform& Unfaced, const FVector& AcSortCenter,
		const FVector& ChildOrigin, const FVector& Viewer, const FAcParticleViewSettings& Settings)
	{
		// CPhysicsObj::UpdateViewerDistance: the shared-far branch tests horizontal
		// distance, then uses the child's full distance and heading for every part.
		const FVector Offset = Viewer - ChildOrigin;
		if (Settings.bValid && Offset.SizeSquared2D() >= Settings.SharedDistanceSquaredM2 * 10000.0)
		{
			return ChildOrigin;
		}
		return Unfaced.TransformPosition(FVector(AcSortCenter.X, -AcSortCenter.Y, AcSortCenter.Z) * 100.0);
	}

	inline int32 ParticleDegradeLevel(const FAcParticleDrawPolicy& Policy, float DistanceM,
		float ScaleZ, const FAcParticleViewSettings& Settings)
	{
		const int32 Count = Policy.DegradeLevels.Num();
		if (Count == 0) { return INDEX_NONE; }
		if (!Settings.bValid || Settings.bForceHighest) { return 0; }
		if (Settings.FixedLevel >= 0) { return FMath::Min(Settings.FixedLevel, Count - 1); }
		// Verified executable 0x51EFC0, including its writeback to [esp+8]:
		// the reconstructed source loses the subtraction. Part distance is first
		// divided by gfx scale.z. Zero scale reaches the final row (NaN/inf compares false).
		if (ScaleZ == 0) { return Count - 1; }
		const float Distance = FMath::Max(0.0f, FMath::Abs(DistanceM / ScaleZ) - Settings.DistanceOffsetM);
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FAcParticleDegradeLevel& Level = Policy.DegradeLevels[Index];
			const float Span = Settings.Bias >= 0 ? Level.MaxDistance - Level.IdealDistance :
				Level.IdealDistance - Level.MinDistance;
			const float Threshold = Level.IdealDistance + Span * Settings.Bias;
			if (Distance < Threshold) { return Index; } // equality advances, never <=
		}
		return Count - 1;
	}
}
