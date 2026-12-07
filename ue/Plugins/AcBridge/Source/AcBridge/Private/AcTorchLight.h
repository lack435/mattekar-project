#pragma once

#include "HAL/Platform.h"
#include "Math/Color.h"

/** Shared by authored torch slots and retail torches with warm fire intent. */
inline const FLinearColor AcWallTorchFlameColor(1.f, .36f, .075f);

namespace AcTorchLight
{
	struct FLook
	{
		FLinearColor Colour = FLinearColor::White;
		float IntensityScale = 1.f;
		bool bApplied = false;
	};

	/** Classify the original retail RGB, before gamma conversion or dungeon hue deepening. */
	inline bool HasWarmIntent(uint32 SetupId, const FLinearColor& NativeColour)
	{
		// Fort torch and wall-torch family only, and the lever candle on its wall bracket (#4586), its dungeons'
		// equivalent of a wall torch. Magical sconces/braziers retain their own policy.
		switch (SetupId)
		{
		case 0x02000BE9:
		case 0x020001E5:
		case 0x020001E8:
		case 0x020001EA:
		case 0x020001EB:
		case 0x0200026D:
		case 0x0200026E:
		case 0x0200111F:
			break;
		default:
			return false;
		}
		const FLinearColor HueSaturationValue = NativeColour.LinearRGBToHSV();
		// Yellow through amber/orange. Near-white, red and magical hues are deliberately ambiguous.
		return HueSaturationValue.B > 0.f && HueSaturationValue.G >= .18f &&
			HueSaturationValue.R >= 15.f && HueSaturationValue.R <= 60.f;
	}

	/**
	 * A torch whose flame is magical (the gilded wall sconce 0x02001238, #4586): while the kit's flame burns it lights as
	 * the wall torches do -- flickering with the flame -- in its own retail colour and brightness, which are its baseline.
	 */
	inline bool IsMagicTorch(uint32 SetupId)
	{
		return SetupId == 0x02001238;
	}

	inline float Luminance(const FLinearColor& Colour)
	{
		return .2126f * Colour.R + .7152f * Colour.G + .0722f * Colour.B;
	}

	/** Preserve the existing pool's luminance, including the light component's sRGB8 storage. */
	inline FLook Resolve(uint32 SetupId, bool bRemasteredOpenFire, const FLinearColor& NativeColour,
		const FLinearColor& CurrentColour)
	{
		if (bRemasteredOpenFire && IsMagicTorch(SetupId))
		{
			// Retail's own colour, undeepened, at retail's brightness.
			return {NativeColour, 1.f, true};
		}
		if (!bRemasteredOpenFire || !HasWarmIntent(SetupId, NativeColour))
		{
			return {CurrentColour, 1.f, false};
		}
		const FLinearColor StoredCurrent = FLinearColor::FromSRGBColor(CurrentColour.ToFColorSRGB());
		const FLinearColor StoredTarget = FLinearColor::FromSRGBColor(AcWallTorchFlameColor.ToFColorSRGB());
		return {AcWallTorchFlameColor, Luminance(StoredCurrent) / Luminance(StoredTarget), true};
	}
}
