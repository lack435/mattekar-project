#pragma once

// Automation-test helpers shared by the theme legibility and kit tests: colours composited as the
// UI pass blends them, and the WCAG and CIELAB measures the tests hold them to.

#if WITH_DEV_AUTOMATION_TESTS

#include "CoreMinimal.h"

namespace AcUiContrastTest
{
	/** A colour as Slate blends it: 8-bit sRGB channels (0-255), composited in that space. */
	struct FSrgb
	{
		double R = 255.0;
		double G = 255.0;
		double B = 255.0;
	};

	/** Top drawn over Under at Top's alpha, as the UI pass blends onto the back buffer. */
	inline FSrgb Over(const FSrgb& Under, const FLinearColor& Top)
	{
		const FColor Packed = Top.ToFColor(true);
		const double Alpha = FMath::Clamp(static_cast<double>(Top.A), 0.0, 1.0);
		return {Packed.R * Alpha + Under.R * (1.0 - Alpha), Packed.G * Alpha + Under.G * (1.0 - Alpha),
			Packed.B * Alpha + Under.B * (1.0 - Alpha)};
	}

	/** An 8-bit sRGB channel (0-255) as linear light (0-1). */
	inline double LinearChannel(double Value)
	{
		Value /= 255.0;
		return Value <= 0.04045 ? Value / 12.92 : FMath::Pow((Value + 0.055) / 1.055, 2.4);
	}

	inline double Luminance(const FSrgb& Color)
	{
		return 0.2126 * LinearChannel(Color.R) + 0.7152 * LinearChannel(Color.G) + 0.0722 * LinearChannel(Color.B);
	}

	/** WCAG contrast ratio, 1 to 21. */
	inline double Contrast(const FSrgb& A, const FSrgb& B)
	{
		const double La = Luminance(A);
		const double Lb = Luminance(B);
		return (FMath::Max(La, Lb) + 0.05) / (FMath::Min(La, Lb) + 0.05);
	}

	/** CIE76 colour difference (CIELAB, D65): about 2 is just noticeable, 15 reads as another colour. */
	inline double DeltaE(const FSrgb& A, const FSrgb& B)
	{
		auto Lab = [](const FSrgb& Color)
		{
			const double R = LinearChannel(Color.R);
			const double G = LinearChannel(Color.G);
			const double B = LinearChannel(Color.B);
			auto F = [](double T) { return T > 0.008856 ? FMath::Pow(T, 1.0 / 3.0) : 7.787 * T + 16.0 / 116.0; };
			const double X = F((0.4124 * R + 0.3576 * G + 0.1805 * B) / 0.95047);
			const double Y = F(0.2126 * R + 0.7152 * G + 0.0722 * B);
			const double Z = F((0.0193 * R + 0.1192 * G + 0.9505 * B) / 1.08883);
			return FVector3d(116.0 * Y - 16.0, 500.0 * (X - Y), 200.0 * (Y - Z));
		};
		return FVector3d::Distance(Lab(A), Lab(B));
	}

	/** Saturated and within 20 degrees of pure red: the hue that means danger. */
	inline bool IsRed(const FLinearColor& Color)
	{
		const FColor Packed = Color.ToFColor(true);
		const double Max = FMath::Max3(Packed.R, Packed.G, Packed.B);
		const double Min = FMath::Min3(Packed.R, Packed.G, Packed.B);
		if (Max < 40.0 || (Max - Min) / Max < 0.3 || Packed.R != Max)
		{
			return false;
		}
		// Red is the largest channel: hue = 60 * (G - B) / (Max - Min), in -60..60 degrees.
		const double Hue = 60.0 * (static_cast<double>(Packed.G) - Packed.B) / (Max - Min);
		return FMath::Abs(Hue) <= 20.0;
	}

	inline const TCHAR* VariantName(bool bHighContrast)
	{
		return bHighContrast ? TEXT("highContrast") : TEXT("normal");
	}
}

#endif // WITH_DEV_AUTOMATION_TESTS
