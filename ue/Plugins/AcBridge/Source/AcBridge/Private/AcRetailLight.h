#pragma once

#include "Math/Color.h"
#include "Math/UnrealMathUtility.h"

/**
 * Retail's room lighting taken over to UE's lights (re/offsets/d3d-lights.md). Retail colours a room's
 * vertices on the CPU and multiplies the texture by them in display space: a light draws its own colour
 * across most of its reach, then cuts off shortly before 1.3 x falloff. A UE light works in linear
 * space, so the colour and the curve are converted to give the same result on screen.
 */
namespace AcRetailLight
{
	/** Whether retail's room lighting is on (ac.RetailLightShape; Shift+Pause flips it). */
	bool IsRoomLightingOn();

	inline constexpr float DisplayGamma = 2.2f;

	inline float RangeM(float FalloffM) { return FalloffM * 1.3f; }

	/** What calc_point_light gives a surface facing the light, as a fraction of the light's colour. */
	inline float DisplayLevel(float Intensity, float RangeMeters, float DistanceM)
	{
		if (DistanceM >= RangeMeters)
		{
			return 0.f;
		}
		const float Attenuation = DistanceM > 1.f ? 1.f / (DistanceM * DistanceM) : 1.f;
		return FMath::Min(1.f, Intensity * (1.f - DistanceM / RangeMeters) * Attenuation);
	}

	/** UE's non-inverse-square point light attenuation. */
	inline float UeAttenuation(float RangeMeters, float Exponent, float DistanceM)
	{
		const float Normalized = FMath::Min(1.f, FMath::Square(DistanceM / RangeMeters));
		return FMath::Pow(1.f - Normalized, Exponent);
	}

	/**
	 * The UE falloff exponent that meets retail's curve where it has dropped to a tenth of its linear
	 * output. A UE light has no plateau, so this is where the two are made to agree: it decides how far
	 * the colour visibly reaches, and keeps the tail off surfaces retail leaves unlit.
	 */
	inline float FalloffExponent(float Intensity, float RangeMeters)
	{
		const float Linear = .1f;
		const float Display = FMath::Pow(Linear, 1.f / DisplayGamma);
		if (Intensity <= Display || RangeMeters <= 0.f)
		{
			return 2.f;
		}
		// Intensity * (1 - d / R) = Display * d^2.
		const float B = Intensity / RangeMeters;
		const float DistanceM = (FMath::Sqrt(B * B + 4.f * Display * Intensity) - B) / (2.f * Display);
		const float Normalized = FMath::Square(DistanceM / RangeMeters);
		return Normalized < 1.f ? FMath::Clamp(FMath::Loge(Linear) / FMath::Loge(1.f - Normalized), .5f, 4.f) : .5f;
	}

	/** A retail colour is a display-space multiplier; this is the linear colour with the same effect. */
	inline FLinearColor LinearColour(const FLinearColor& Display, float Gamma = DisplayGamma)
	{
		return FLinearColor(FMath::Pow(Display.R, Gamma), FMath::Pow(Display.G, Gamma), FMath::Pow(Display.B, Gamma), Display.A);
	}
}
