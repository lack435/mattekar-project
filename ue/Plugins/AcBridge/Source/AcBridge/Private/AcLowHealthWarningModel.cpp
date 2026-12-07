#include "AcLowHealthWarningModel.h"

#include "Math/UnrealMathUtility.h"

namespace AcLowHealthWarning
{
	float HealthFraction(int32 HealthCurrent, int32 HealthMax)
	{
		if (HealthMax <= 0)
		{
			return 0.0f;
		}
		return FMath::Clamp(static_cast<float>(HealthCurrent) / static_cast<float>(HealthMax), 0.0f, 1.0f);
	}

	float Intensity(float Health, float ThresholdFraction)
	{
		if (!FMath::IsFinite(Health) || !FMath::IsFinite(ThresholdFraction) || Health >= ThresholdFraction)
		{
			return 0.0f;
		}
		const float Span = ThresholdFraction - FullAtHealth;
		if (Span <= UE_SMALL_NUMBER)
		{
			return 1.0f;
		}
		const float Progress = FMath::Clamp((ThresholdFraction - Health) / Span, 0.0f, 1.0f);
		return FMath::SmoothStep(0.0f, 1.0f, Progress);
	}

	EMode Resolve(const FInputs& Inputs)
	{
		if (!Inputs.bInWorld || Inputs.bPresentationSuppressed)
		{
			return EMode::Hidden;
		}
		if (!Inputs.bEnabled || !Inputs.bVitalsValid || Inputs.HealthMax <= 0 || Inputs.HealthCurrent <= 0)
		{
			return EMode::FadeOut;
		}
		return HealthFraction(Inputs.HealthCurrent, Inputs.HealthMax) < Inputs.ThresholdFraction
			? EMode::Active : EMode::FadeOut;
	}

	bool IsPulsing(float Health, bool bReducedMotion)
	{
		return !bReducedMotion && Health < PulseBelowHealth;
	}

	float PulseFactor(float Health, float IntensityValue, double TimeSeconds, bool bReducedMotion)
	{
		if (!IsPulsing(Health, bReducedMotion))
		{
			return 1.0f;
		}
		const float Ramp = FMath::Clamp((PulseBelowHealth - Health) / PulseRampHealth, 0.0f, 1.0f);
		const float Depth = PulseDepth * FMath::Clamp(IntensityValue, 0.0f, 1.0f) * Ramp;
		// A cosine from its crest, so the pulse starts at full strength and dips.
		const double Phase = FMath::Fmod(TimeSeconds, static_cast<double>(PulsePeriodSeconds)) / PulsePeriodSeconds;
		const float Trough = 0.5f - 0.5f * FMath::Cos(static_cast<float>(Phase * 2.0 * UE_DOUBLE_PI));
		return 1.0f - Depth * Trough;
	}

	void Advance(FState& State, bool bActive, float TargetIntensity, float DeltaSeconds)
	{
		const float Dt = FMath::IsFinite(DeltaSeconds) ? FMath::Max(DeltaSeconds, 0.0f) : 0.0f;
		const float Target = bActive ? FMath::Clamp(TargetIntensity, 0.0f, 1.0f) : 0.0f;
		State.Presence = bActive
			? FMath::Min(1.0f, State.Presence + Dt / FadeInSeconds)
			: FMath::Max(0.0f, State.Presence - Dt / FadeOutSeconds);
		// While fading out the intensity holds, so the vignette fades as it was rather than shrinking too.
		if (bActive)
		{
			const float Blend = 1.0f - FMath::Exp(-Dt / IntensitySmoothingSeconds);
			State.Intensity += (Target - State.Intensity) * Blend;
		}
		if (State.Presence <= 0.0f)
		{
			State.Intensity = 0.0f;
		}
	}

	float Opacity(const FState& State, float Health, double TimeSeconds, bool bReducedMotion)
	{
		if (State.Presence <= 0.0f)
		{
			return 0.0f;
		}
		const float Strength = MinimumStrength + (1.0f - MinimumStrength) * FMath::Clamp(State.Intensity, 0.0f, 1.0f);
		return FMath::Clamp(State.Presence * Strength * PulseFactor(Health, State.Intensity, TimeSeconds,
			bReducedMotion), 0.0f, 1.0f);
	}
}
