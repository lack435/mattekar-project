#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "MattekarPlayerSettings.h"
#include "Misc/Optional.h"

// #7753: the player's dungeon lighting mode as a preset over the existing dungeon controls, never
// a new lighting path. Moody is the tuned dungeon: the cvars' own values. Bright sets its values
// at ECVF_SetByGameOverride, above a project setting or a device profile and below the console, so
// a developer tuning a dungeon cvar by console still wins; Moody unsets that layer again. Every
// control in the preset is dungeon-only, so outdoors and town building interiors are unchanged.
//
// Bright's values are tuning cvars of their own, ac.DungeonBright.<control without "ac.">
// (ac.DungeonBright.DungeonAmbientScale, ac.DungeonBright.RemasteredDungeonAmbientScale, ...), so
// Bright is tuned live in either mode without touching Moody's; ac.DungeonMode forces a mode over
// the player setting for side-by-side tuning and captures.
namespace AcDungeonMode
{
	struct FPresetValue
	{
		const TCHAR* Name = nullptr;
		float Bright = 0.0f;
	};

	/** The dungeon controls Bright moves, with Bright's current values from its tuning cvars. */
	TArray<FPresetValue> BrightPreset();

	/** The mode in effect: the ac.DungeonMode override when it names one, else PlayerMode. */
	EAcDungeonMode EffectiveMode(EAcDungeonMode PlayerMode);

	/** Put Mode's values in effect over Values: Bright sets each at the game-override layer, Moody
	 *  unsets that layer. Names the console does not know are skipped. */
	void ApplyPreset(TConstArrayView<FPresetValue> Values, EAcDungeonMode Mode);

	/** The frame pump's apply: put Mode's preset in effect when the mode or, in Bright, one of
	 *  Bright's tuning values differs from what InOutAppliedMode / InOutAppliedBrightValues record
	 *  as last applied, and record it. Returns whether it applied. */
	bool Update(EAcDungeonMode Mode, TOptional<EAcDungeonMode>& InOutAppliedMode,
		TArray<float>& InOutAppliedBrightValues);
}
