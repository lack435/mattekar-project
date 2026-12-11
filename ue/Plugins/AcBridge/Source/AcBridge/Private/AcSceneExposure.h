#pragma once

#include "CoreTypes.h"
#include "Misc/Optional.h"

struct FPostProcessSettings;
class UObject;

/** Exposure policy: the surface (outdoors and buildings) or an overworld-suppressed dungeon. */
enum class EAcExposureZone : uint8
{
	Surface,
	Dungeon,
};

/** Shared exposure policy for the world volume and the follow camera's arrival pulse. */
namespace AcSceneExposure
{
	/** High-sun lift plus the night offset; authored sun Z precedes any moon elevation. */
	float TimeOfDayBias(float SunHeight, float NightBlend);

	/**
	 * A dungeon room's exposure profile (#3356) as the meter applies it: stops added to the dungeon's
	 * metering range and to its automatic compensation. StepRoomExposure eases it, so a doorway never
	 * steps. Manual exposure and the surface ignore it.
	 */
	struct FRoomOffset
	{
		float RangeEV = 0.0f;
		float BiasEV = 0.0f;
	};
	/**
	 * One step toward the profile of the room the player is in (RangeEV and BiasEV are the room's own
	 * values; unset ones, and the surface, ask for no offset). A wider range opens at once (a widening
	 * bound never cuts the adapted exposure); a narrower one, and the compensation, move no faster
	 * than the eye adapts, so UE's clamp to the meter's bounds never overtakes the adapted exposure,
	 * entering the room or leaving it.
	 */
	FRoomOffset StepRoomExposure(const FRoomOffset& Current, EAcExposureZone Zone, TOptional<float> RangeEV,
		TOptional<float> BiasEV, float DeltaSeconds, float ExtraDungeonBiasEV = 0.0f);

	/** ac.WorldFilmToe's default: the grade's filmic toe everywhere ac.DungeonFilmToe does not apply. */
	inline constexpr float WorldFilmToe = 0.55f;
	/**
	 * The toe one step on: toward ac.DungeonFilmToe in a dungeon under retail's room lighting, else
	 * ac.WorldFilmToe. It eases, so the boundary between the two is not a visible step.
	 */
	float StepFilmToe(float CurrentToe, bool bRetailDungeon, float DeltaSeconds);
	/** The tone curve's hue preservation one step on, as StepFilmToe: toward ac.DungeonFilmHuePreserve or
	 *  ac.WorldFilmHuePreserve, for r.Tonemapper.FilmHuePreserve. */
	float StepFilmHuePreserve(float Current, bool bRetailDungeon, float DeltaSeconds);
	/** Compensation for what a lower toe lifts, in stops, for StepRoomExposure's ExtraDungeonBiasEV. */
	float RetailDungeonBiasEV();

	/**
	 * Keeps spell effects out of a dungeon's meter (#7653). The histogram reads the scene after every
	 * translucent pass, so a creature's bright spells filled it and the meter darkened the room up to
	 * the dungeon's whole range. In a dungeon this holds r.AutoExposure.IgnoreMaterials on: the meter
	 * reads the opaque lighting before translucency draws, so a bright room still meters bright and a
	 * dark one dark, and only the effects drop out. Only the dungeon meter may darken a view (the
	 * surface's darkening is capped at the reference), so the surface keeps the engine's metering.
	 * Owner is the lighting controller calling (one per PIE world): the hold lasts while any owner is
	 * in a dungeon. Writes only on change; a console value wins.
	 */
	void ApplyEffectBlindMeter(const UObject& Owner, EAcExposureZone Zone);

	/** The automatic metering one interior cell settles on, as the slot editor shows it (#3450). */
	struct FCellExposure
	{
		/** Stops the meter may brighten a dark view, and darken a bright one, around the manual reference. */
		float BrightenEV = 0.0f;
		float DarkenEV = 0.0f;
		/** Automatic compensation in stops, before weather, arrival and the player's Brightness. */
		float BiasEV = 0.0f;
		/** Whether the room's profile sets the range or the compensation; else the zone's value. */
		bool bRoomRange = false;
		bool bRoomBias = false;
	};
	/**
	 * What a cell's meter settles on once the room's profile has eased in: Dungeon applies the room's
	 * RangeEV and BiasEV over the dungeon's (an unset one inherits it), with ac.DungeonAutoExposureDarkenEV
	 * and ExtraDungeonBiasEV as StepRoomExposure takes it; Surface is a building interior, which takes
	 * no room profile. Not the player's live exposure, which may still be easing.
	 */
	FCellExposure SettledCellExposure(EAcExposureZone Zone, TOptional<float> RangeEV, TOptional<float> BiasEV,
		float ExtraDungeonBiasEV = 0.0f);

	/** BrightnessEV is the player's Brightness (#1961): stops added after every zone, weather and
	 *  time-of-day term, in automatic and manual exposure alike. It never moves the manual reference
	 *  the meter centres on, so light and fixture compensation are unaffected. */
	/** BuildingLiftEV (from StepBuildingLift) widens the surface meter's dark bound: stops a dark
	 *  building interior may brighten beyond the outdoors' range. Dungeons ignore it. Room (from
	 *  StepRoomExposure) offsets a dungeon's range and compensation. */
	void ApplyWorld(FPostProcessSettings& Settings, bool bAutomatic, EAcExposureZone Zone,
		float ManualBias, float WeatherBias, float TimeOfDayBias, float BrightnessEV = 0.0f,
		float BuildingLiftEV = 0.0f, const FRoomOffset& Room = FRoomOffset());
	/**
	 * The building lift one step on (#3098): an overcast day can use the outdoors' whole range, so
	 * a building interior needs headroom of its own to brighten on entry. It opens at once on
	 * entry (a widening bound never cuts the adapted exposure) and on exit closes no faster than
	 * the eye adapts to a brighter scene: UE clamps the adapted exposure to the meter's bounds, so
	 * a bound that jumped back would pop the view darker in one frame. The compensation is not
	 * lifted, so nothing steps at the door.
	 */
	float StepBuildingLift(float CurrentLiftEV, bool bInBuilding, float DeltaSeconds);
	void ApplyArrival(FPostProcessSettings& Settings, bool bAutomatic, EAcExposureZone Zone, float ManualBias,
		float WeatherBias, float TimeOfDayBias, float ArrivalBias, float BrightnessEV = 0.0f,
		const FRoomOffset& Room = FRoomOffset());

	/** The world grade's bloom for one night blend. Threshold < 0 is the engine's physically
	 *  based bloom. */
	struct FBloom
	{
		float Intensity = 0.0f;
		float Threshold = -1.0f;
	};
	/** Day bloom is physically based. A night threshold >= 0 makes night bloom thresholded (#2970):
	 *  only pixels above it bloom, so the gained night lights halo without a veil over the frame.
	 *  The engine cannot blend a threshold on and off, so the day bloom fades out over the first
	 *  quarter of the night blend and the thresholded bloom then rises to NightIntensity at full
	 *  night: continuous at the handover, no step. A negative NightThreshold keeps the plain
	 *  day-to-night intensity blend; a negative NightIntensity follows the day value. */
	FBloom NightBloom(float DayIntensity, float NightIntensity, float NightThreshold, float NightBlend);

	/** Step the outdoor-only weight (1 outdoors, 0 in a building cell) for the night shadow grade:
	 *  ramps over BlendSeconds across building doorways and snaps on negative CurrentWeight (first
	 *  frame or leaving a dungeon) or non-positive BlendSeconds. In a dungeon returns -1 so exiting
	 *  at the portal snaps straight to the surface target (ApplyNightShadowGrade treats < 0 as 0). */
	float StepOutdoorShadowGradeWeight(float CurrentWeight, EAcExposureZone Zone, bool bInBuildingCell,
		float DeltaSeconds, float BlendSeconds);
	/** Night-only shadow readability grade on the world volume (outdoors only; building interiors,
	 *  dungeons and daytime stay neutral at 1.0): bends crushed shadows below ShadowMax upward via
	 *  ColorGammaShadows (0 stays pure black) and eases LocalExposureShadowContrastScale toward
	 *  LocalShadowScale. */
	void ApplyNightShadowGrade(FPostProcessSettings& Settings, EAcExposureZone Zone, float NightBlend,
		float OutdoorWeight, float ShadowGamma, float ShadowMax, float LocalShadowScale);
	/** Dungeon shadow readability grade (#7753): lifts crushed shadows in dark lit dungeons via
	 *  ColorGammaShadows (below ShadowMax) and LocalExposureShadowContrastScale without washing out
	 *  midtones, highlights, or uniform ambient-only rooms. Neutral defaults (1.0 / 0.09 / 1.0) in Moody. */
	void ApplyDungeonShadowGrade(FPostProcessSettings& Settings, float ShadowGamma, float ShadowMax,
		float LocalShadowScale);
}
