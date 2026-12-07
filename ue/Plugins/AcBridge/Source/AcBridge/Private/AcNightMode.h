#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MattekarPlayerSettings.h"
#include "Misc/Optional.h"

// #1961: the player's night mode as a preset over the existing night controls, never a new
// lighting path. Moody is the tuned night: the cvars' own values. Bright sets its values at
// ECVF_SetByGameOverride, above a project setting or a device profile and below the console, so a
// developer tuning a night cvar by console still wins; Moody unsets that layer again. Each control
// is a night anchor its consumer already blends by the lighting night blend, so dusk and dawn stay
// continuous in either mode.
//
// Bright's values are tuning cvars of their own, ac.NightBright.<control without "ac.">
// (ac.NightBright.MoonLux, ac.NightBright.weather.NightFogDensity, ...), so Bright is tuned live
// in either mode without touching Moody's; ac.NightMode forces a mode over the player setting for
// side-by-side tuning and captures.
namespace AcNightMode
{
	struct FPresetValue
	{
		const TCHAR* Name = nullptr;
		float Bright = 0.0f;
	};

	/** The night controls Bright moves, with Bright's current values from its tuning cvars. */
	TArray<FPresetValue> BrightPreset();

	/** The mode in effect: the ac.NightMode override when it names one, else PlayerMode. */
	EAcNightMode EffectiveMode(EAcNightMode PlayerMode);

	/** Put Mode's values in effect over Values: Bright sets each at the game-override layer, Moody
	 *  unsets that layer. Names the console does not know are skipped. */
	void ApplyPreset(TConstArrayView<FPresetValue> Values, EAcNightMode Mode);

	/** The frame pump's apply: put Mode's preset in effect when the mode or, in Bright, one of
	 *  Bright's tuning values differs from what InOutAppliedMode / InOutAppliedBrightValues record
	 *  as last applied, and record it. Returns whether it applied. */
	bool Update(EAcNightMode Mode, TOptional<EAcNightMode>& InOutAppliedMode, TArray<float>& InOutAppliedBrightValues);
}
