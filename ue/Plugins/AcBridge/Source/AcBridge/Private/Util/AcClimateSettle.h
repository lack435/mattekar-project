#pragma once

#include "Containers/ArrayView.h"
#include "Math/UnrealMathUtility.h"

// #7158: Remastered weather follows the climate of the terrain around the player (snow, dust, ash or none). Read at
// the one terrain vertex under the player, a boundary between a snow and a grass vertex switched a blizzard to rain
// in one step, back and forth as the player walked along it. These settle the climate over an area with hysteresis
// and ease a change of precipitation family over time.
namespace AcClimateSettle
{
	/** The held climate keeps the weather while it still covers at least this share of the area's samples. */
	inline constexpr float HoldShare = 1.0f / 3.0f;
	/** A precipitation family fades out, and the next fades in, at no more than full intensity over this time. */
	inline constexpr float FamilyFadeSeconds = 3.0f;
	/** The exponential ease toward a family's target intensity (per second). */
	inline constexpr float IntensityEaseRate = 3.0f;

	/**
	 * The climate the weather follows, given the climates sampled over the area around the player: the held one
	 * while it keeps HoldShare of the samples, otherwise the most common. With no samples there is no climate.
	 */
	template <typename ClimateType>
	ClimateType Settle(ClimateType Held, TConstArrayView<ClimateType> Samples, ClimateType NoClimate)
	{
		if (Samples.IsEmpty())
		{
			return NoClimate;
		}
		int32 HeldCount = 0;
		ClimateType Majority = Samples[0];
		int32 MajorityCount = 0;
		for (const ClimateType Candidate : Samples)
		{
			int32 Count = 0;
			for (const ClimateType Sample : Samples)
			{
				Count += Sample == Candidate ? 1 : 0;
			}
			if (Count > MajorityCount)
			{
				Majority = Candidate;
				MajorityCount = Count;
			}
			if (Candidate == Held)
			{
				HeldCount = Count;
			}
		}
		return static_cast<float>(HeldCount) >= HoldShare * static_cast<float>(Samples.Num()) ? Held : Majority;
	}

	template <typename FamilyType>
	struct TFamilyBlend
	{
		FamilyType Family{};
		float Intensity = 0.0f;
	};

	/**
	 * Advance the presented precipitation family toward Desired at TargetIntensity. A different family waits until
	 * the presented one has faded out, so a storm never snaps off; intensity rises no faster than FamilyFadeSeconds
	 * allows. Returns true on the frame the family changes.
	 */
	template <typename FamilyType>
	bool Advance(TFamilyBlend<FamilyType>& State, FamilyType Desired, float TargetIntensity, float DeltaSeconds,
		FamilyType NoFamily)
	{
		const float MaxStep = FMath::Max(DeltaSeconds, 0.0f) / FamilyFadeSeconds;
		if (Desired != State.Family)
		{
			if (State.Family != NoFamily && State.Intensity > 0.01f)
			{
				State.Intensity = FMath::Max(State.Intensity - MaxStep, 0.0f);
				return false;
			}
			State.Family = Desired;
			State.Intensity = 0.0f;
			return true;
		}
		const float Eased = FMath::FInterpTo(State.Intensity, TargetIntensity, DeltaSeconds, IntensityEaseRate);
		State.Intensity = Eased > State.Intensity ? FMath::Min(Eased, State.Intensity + MaxStep) : Eased;
		return false;
	}
}
