#include "AcAdminFog.h"

#include "Math/UnrealMathUtility.h"

static constexpr float EaseSeconds = 4.0f;

void FAcAdminFog::Advance(uint32 Fog, bool bWorldHidden, float DeltaSeconds)
{
	const float Target = Fog ? 1.0f : 0.0f;
	const float Step = bWorldHidden ? 1.0f : FMath::Max(0.0f, DeltaSeconds) / EaseSeconds;
	if (Fog)
	{
		const FLinearColor Wanted{FColor(Fog)};
		// From no fog there is no old colour to leave.
		Color = Blend <= 0.0f ? Wanted : FMath::Lerp(Color, Wanted, FMath::Min(1.0f, Step * 3.0f));
	}
	Blend = FMath::FInterpConstantTo(Blend, Target, 1.0f, Step);
}

float FAcAdminFog::GetStrength() const
{
	return FMath::SmoothStep(0.0f, 1.0f, Blend);
}

FLinearColor FAcAdminFog::GetFogColor() const
{
	constexpr float Softness = 0.12f;
	return FMath::Lerp(Color, FLinearColor(0.5f, 0.5f, 0.5f), Softness);
}

FLinearColor FAcAdminFog::GetLightTint() const
{
	constexpr float TintShare = 0.8f;
	const float Strength = GetStrength();
	if (Strength <= 0.0f)
	{
		return FLinearColor::White;
	}
	FLinearColor Hue = FMath::Lerp(FLinearColor::White, Color, TintShare);
	// Back to about the brightness it had; the darkest modes keep a little of their gloom.
	Hue /= FMath::Max(0.25f, Hue.GetLuminance());
	Hue.A = 1.0f;
	return FMath::Lerp(FLinearColor::White, Hue, Strength);
}
