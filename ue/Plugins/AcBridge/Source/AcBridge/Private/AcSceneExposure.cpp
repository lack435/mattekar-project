#include "AcSceneExposure.h"

#include "Containers/Set.h"
#include "Engine/Scene.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<float> CVarAutoExposureRangeEV(
	TEXT("ac.AutoExposureRangeEV"), 1.0f,
	TEXT("Outdoor metering: stops the meter may brighten a dark view above the manual day/night\n")
	TEXT("reference (0..4). A building interior adds ac.BuildingAutoExposureRangeEV's extra headroom.\n")
	TEXT("Darkening is capped by ac.AutoExposureDarkenEV."));
static TAutoConsoleVariable<float> CVarAutoExposureDarkenEV(
	TEXT("ac.AutoExposureDarkenEV"), 0.0f,
	TEXT("Surface metering: stops the meter may darken a bright view below the reference (0..4).\n")
	TEXT("0 (default) keeps bright scenes on the client's authored day/dusk/night brightness curve."));
static TAutoConsoleVariable<float> CVarBuildingAutoExposureRangeEV(
	TEXT("ac.BuildingAutoExposureRangeEV"), 2.5f,
	TEXT("Building interior metering: stops the meter may brighten a dark room above the manual\n")
	TEXT("reference (0..4). The outdoors may already use its whole ac.AutoExposureRangeEV on an overcast\n")
	TEXT("day, so a building needs its own headroom to brighten on entry (#3098). -1 follows the outdoors;\n")
	TEXT("a value below the outdoor range adds nothing. Darkening stays the outdoors'."));
static TAutoConsoleVariable<float> CVarAutoExposureBias(
	TEXT("ac.AutoExposureBias"), -0.5f,
	TEXT("Automatic exposure compensation in stops, before weather and portal arrival (-4..4)."));
static TAutoConsoleVariable<float> CVarAutoExposureDaylightBoostEV(
	TEXT("ac.AutoExposureDaylightBoostEV"), 0.0f,
	TEXT("Outdoor automatic exposure lift toward noon (0..2 stops). Smoothly rises above 30 deg sun elevation; 0 disables."));
static TAutoConsoleVariable<float> CVarAutoExposureNightOffsetEV(
	TEXT("ac.AutoExposureNightOffsetEV"), -0.3f,
	TEXT("Outdoor automatic exposure offset at the night anchor (-4..4 stops). Fades with the lighting night blend; negative darkens, 0 disables."));
static TAutoConsoleVariable<float> CVarDungeonAutoExposureBias(
	TEXT("ac.DungeonAutoExposureBias"), 0.0f,
	TEXT("Automatic exposure compensation inside dungeons (-4..4, 0.0 default). 999 follows ac.AutoExposureBias."));
static TAutoConsoleVariable<float> CVarDungeonAutoExposureRangeEV(
	TEXT("ac.DungeonAutoExposureRangeEV"), 2.5f,
	TEXT("Dungeon metering range around the manual reference (0..4). -1 follows ac.AutoExposureRangeEV."));
static TAutoConsoleVariable<float> CVarAutoExposureSpeedUp(
	TEXT("ac.AutoExposureSpeedUp"), 3.0f,
	TEXT("Eye adaptation speed toward brighter scenes, in stops per second (0.1..10)."));
static TAutoConsoleVariable<float> CVarAutoExposureSpeedDown(
	TEXT("ac.AutoExposureSpeedDown"), 2.0f,
	TEXT("Eye adaptation speed toward darker scenes, in stops per second (0.1..10)."));

// The dungeon range exists to lift rooms too dark to navigate. Darkening is a separate question: a room
// retail lights brightly should stay brighter than one it leaves dim.
static TAutoConsoleVariable<float> CVarDungeonAutoExposureDarkenEV(
	TEXT("ac.DungeonAutoExposureDarkenEV"), 0.5f,
	TEXT("Stops a dungeon's meter may darken a bright view around the manual reference (-4..4, 0.5 default;\n")
	TEXT("negative holds it brighter than the reference). -99 follows ac.DungeonAutoExposureRangeEV."));
// The toe works per channel, so on its own it pushes dim warm stone toward orange (#3873), and a lower
// toe was once the remedy. The hue preservation below took that job, and a toe under the world's left
// dungeons flat, with no deep blacks (the .40 that shipped lost a quarter of a frame's contrast). The
// dungeon value stays a setting, at the world's.
static TAutoConsoleVariable<float> CVarDungeonFilmToe(
	TEXT("ac.DungeonFilmToe"), AcSceneExposure::WorldFilmToe,
	TEXT("Filmic toe in dungeons under ac.RetailLightShape; ac.WorldFilmToe elsewhere (0.55 default, the\n")
	TEXT("world's). Lower lifts blacks and flattens the room."));
static TAutoConsoleVariable<float> CVarWorldFilmToe(
	TEXT("ac.WorldFilmToe"), AcSceneExposure::WorldFilmToe,
	TEXT("Filmic toe outdoors and in buildings (0.55 default). Lower lifts blacks and lessens saturation in darks."));
static TAutoConsoleVariable<float> CVarRetailDungeonExposureBias(
	TEXT("ac.RetailDungeonExposureBias"), 0.0f,
	TEXT("Stops added to dungeon automatic exposure under ac.RetailLightShape, for what a toe under the\n")
	TEXT("world's lifts (0 default: the dungeon toe is the world's)."));
// A hue-preserving curve applies the toe to each colour's brightest channel and scales all three alike,
// so the toe sets black depth without reddening warm stone (#3951; r.Tonemapper.FilmHuePreserve). Fully
// preserved, a dungeon keeps only the saturation its textures and lights give it, and remastered
// greenery and stone read washed out; at half the curve returns most of that and warm stone stays well
// short of the per-channel orange.
static TAutoConsoleVariable<float> CVarDungeonFilmHuePreserve(
	TEXT("ac.DungeonFilmHuePreserve"), 0.5f,
	TEXT("Hue preservation of the tone curve in dungeons under ac.RetailLightShape (0 = UE's per-channel\n")
	TEXT("curve, 1 = fully hue preserving; 0.5 default; ac.WorldFilmHuePreserve elsewhere)."));
static TAutoConsoleVariable<float> CVarWorldFilmHuePreserve(
	TEXT("ac.WorldFilmHuePreserve"), 0.0f,
	TEXT("Hue preservation of the tone curve outdoors and in buildings (0 default = UE's per-channel curve)."));
// A shift from the world toe to the dungeon's takes about a second and a half, and the hue preservation
// moves with it.
static constexpr float AcFilmToeSpeedPerSecond = 0.1f;
static constexpr float AcFilmHuePreserveSpeedPerSecond = 0.7f;

static float AcFiniteExposureValue(float Value, float Fallback, float Min, float Max)
{
	return FMath::IsFinite(Value) ? FMath::Clamp(Value, Min, Max) : Fallback;
}

float AcSceneExposure::StepFilmToe(float CurrentToe, bool bRetailDungeon, float DeltaSeconds)
{
	const float Target = AcFiniteExposureValue(bRetailDungeon ? CVarDungeonFilmToe.GetValueOnGameThread()
		: CVarWorldFilmToe.GetValueOnGameThread(), WorldFilmToe, 0.0f, 1.0f);
	return FMath::FInterpConstantTo(AcFiniteExposureValue(CurrentToe, WorldFilmToe, 0.0f, 1.0f), Target,
		FMath::Max(0.0f, DeltaSeconds), AcFilmToeSpeedPerSecond);
}

float AcSceneExposure::StepFilmHuePreserve(float Current, bool bRetailDungeon, float DeltaSeconds)
{
	const float Target = AcFiniteExposureValue(bRetailDungeon ? CVarDungeonFilmHuePreserve.GetValueOnGameThread()
		: CVarWorldFilmHuePreserve.GetValueOnGameThread(), 0.0f, 0.0f, 1.0f);
	return FMath::FInterpConstantTo(AcFiniteExposureValue(Current, 0.0f, 0.0f, 1.0f), Target,
		FMath::Max(0.0f, DeltaSeconds), AcFilmHuePreserveSpeedPerSecond);
}

float AcSceneExposure::RetailDungeonBiasEV()
{
	return AcFiniteExposureValue(CVarRetailDungeonExposureBias.GetValueOnGameThread(), 0.0f, -4.0f, 4.0f);
}

float AcSceneExposure::TimeOfDayBias(float SunHeight, float NightBlend)
{
	// Only the upper half of the authored sun arc gets the daylight lift. Night uses its
	// own offset, fading with the same anchor blend as ambient and moonlight.
	const float Height = AcFiniteExposureValue(SunHeight, 0.0f, 0.0f, 1.0f);
	const float Blend = FMath::SmoothStep(0.5f, 1.0f, Height);
	const float Daylight = Blend * AcFiniteExposureValue(CVarAutoExposureDaylightBoostEV.GetValueOnGameThread(),
		0.0f, 0.0f, 2.0f);
	const float Night = AcFiniteExposureValue(NightBlend, 0.0f, 0.0f, 1.0f) *
		AcFiniteExposureValue(CVarAutoExposureNightOffsetEV.GetValueOnGameThread(), -0.3f, -4.0f, 4.0f);
	return Daylight + Night;
}

// Dungeon override: the inherit sentinel follows the surface value, a non-finite value falls
// back to the dungeon default (bias 0 / range 2.5 stops).
static float AcZoneExposureValue(EAcExposureZone Zone, const TAutoConsoleVariable<float>& Dungeon,
	float Surface, float DungeonDefault, bool (*InheritsSurface)(float), float Min, float Max)
{
	if (Zone == EAcExposureZone::Surface)
	{
		return Surface;
	}
	const float Value = Dungeon.GetValueOnGameThread();
	if (!FMath::IsFinite(Value))
	{
		return DungeonDefault;
	}
	return InheritsSurface(Value) ? Surface : FMath::Clamp(Value, Min, Max);
}

static bool AcInheritsBias(float Value)
{
	return Value == 999.0f;
}

static bool AcInheritsRange(float Value)
{
	return Value < 0.0f;
}

static float AcZoneBias(EAcExposureZone Zone)
{
	return AcZoneExposureValue(Zone, CVarDungeonAutoExposureBias,
		AcFiniteExposureValue(CVarAutoExposureBias.GetValueOnGameThread(), -0.5f, -4.0f, 4.0f), 0.0f,
		AcInheritsBias, -4.0f, 4.0f);
}

static float AcZoneRange(EAcExposureZone Zone)
{
	return AcZoneExposureValue(Zone, CVarDungeonAutoExposureRangeEV,
		AcFiniteExposureValue(CVarAutoExposureRangeEV.GetValueOnGameThread(), 1.0f, 0.0f, 4.0f), 2.5f,
		AcInheritsRange, 0.0f, 4.0f);
}

// A building interior's brightening range; -1 follows the outdoors'.
static float AcBuildingRange(float SurfaceRange)
{
	const float Building = CVarBuildingAutoExposureRangeEV.GetValueOnGameThread();
	return !FMath::IsFinite(Building) ? 2.5f : AcInheritsRange(Building) ? SurfaceRange : FMath::Clamp(Building, 0.0f, 4.0f);
}

static float AcSceneExposureBias(bool bAutomatic, EAcExposureZone Zone, float ManualBias, float WeatherBias,
	float TimeOfDayBias, float BrightnessEV, const AcSceneExposure::FRoomOffset& Room)
{
	// A dungeon room's compensation (#3356) moves the automatic meter only: manual exposure is the
	// player's choice.
	const float RoomBias = Zone == EAcExposureZone::Dungeon ? AcFiniteExposureValue(Room.BiasEV, 0.0f, -8.0f, 8.0f) : 0.0f;
	const float Bias = AcZoneBias(Zone) + RoomBias;
	// The daylight lift and night offset follow the clock, so they never step at a doorway.
	const float TimeOfDay = bAutomatic && Zone == EAcExposureZone::Surface ? TimeOfDayBias : 0.0f;
	// The player's Brightness is the last term, so outdoors, buildings and dungeons move alike.
	return (bAutomatic ? Bias : ManualBias) + WeatherBias + TimeOfDay + AcFiniteExposureValue(BrightnessEV, 0.0f, -2.0f, 2.0f);
}

AcSceneExposure::FRoomOffset AcSceneExposure::StepRoomExposure(const FRoomOffset& Current, EAcExposureZone Zone,
	TOptional<float> RangeEV, TOptional<float> BiasEV, float DeltaSeconds, float ExtraDungeonBiasEV)
{
	const bool bDungeon = Zone == EAcExposureZone::Dungeon;
	const float TargetRange = bDungeon && RangeEV.IsSet() && FMath::IsFinite(*RangeEV)
		? FMath::Clamp(*RangeEV, 0.0f, 4.0f) - AcZoneRange(EAcExposureZone::Dungeon) : 0.0f;
	const float TargetBias = (bDungeon && BiasEV.IsSet() && FMath::IsFinite(*BiasEV)
		? FMath::Clamp(*BiasEV, -4.0f, 4.0f) - AcZoneBias(EAcExposureZone::Dungeon) : 0.0f) +
		(bDungeon ? ExtraDungeonBiasEV : 0.0f);
	const float Up = AcFiniteExposureValue(CVarAutoExposureSpeedUp.GetValueOnGameThread(), 3.0f, 0.1f, 10.0f);
	const float Down = AcFiniteExposureValue(CVarAutoExposureSpeedDown.GetValueOnGameThread(), 2.0f, 0.1f, 10.0f);
	const float Seconds = FMath::Max(0.0f, DeltaSeconds);
	FRoomOffset Next;
	const float Range = AcFiniteExposureValue(Current.RangeEV, 0.0f, -4.0f, 4.0f);
	// Narrowing pulls both bounds in: no faster than the slower adaptation, either way.
	Next.RangeEV = TargetRange >= Range ? TargetRange : FMath::Max(TargetRange, Range - FMath::Min(Up, Down) * Seconds);
	const float Bias = AcFiniteExposureValue(Current.BiasEV, 0.0f, -8.0f, 8.0f);
	Next.BiasEV = TargetBias >= Bias ? FMath::Min(TargetBias, Bias + Up * Seconds) : FMath::Max(TargetBias, Bias - Down * Seconds);
	return Next;
}

// The lighting controllers (one per PIE world) whose view is in a dungeon. The cvar is process-wide, so
// the hold lasts until the last of them lets go. Pointers are only compared, never dereferenced.
static TSet<const UObject*> EffectBlindMeterHolders;

void AcSceneExposure::ApplyEffectBlindMeter(const UObject& Owner, EAcExposureZone Zone)
{
	const bool bWasHeld = EffectBlindMeterHolders.Num() > 0;
	if (Zone == EAcExposureZone::Dungeon)
	{
		EffectBlindMeterHolders.Add(&Owner);
	}
	else
	{
		EffectBlindMeterHolders.Remove(&Owner);
	}
	const bool bHeld = EffectBlindMeterHolders.Num() > 0;
	if (bHeld == bWasHeld)
	{
		return;
	}
	IConsoleVariable* IgnoreMaterials = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AutoExposure.IgnoreMaterials"));
	if (!IgnoreMaterials)
	{
		return;
	}
	// The hold is its own SetByCode layer: a value typed at the console still wins, and Unset drops only
	// this layer, so the cvar returns to whatever value and priority it had before.
	if (bHeld)
	{
		IgnoreMaterials->Set(TEXT("1"), ECVF_SetByCode);
	}
	else
	{
		IgnoreMaterials->Unset(ECVF_SetByCode);
	}
}

// Stops a dungeon's meter may darken a bright view at a given range (ac.DungeonAutoExposureDarkenEV).
static float AcDungeonDarkenRange(float Range)
{
	const float Darken = CVarDungeonAutoExposureDarkenEV.GetValueOnGameThread();
	return Darken >= -4.0f ? FMath::Clamp(Darken, -Range, Range) : Range;
}

AcSceneExposure::FCellExposure AcSceneExposure::SettledCellExposure(EAcExposureZone Zone, TOptional<float> RangeEV,
	TOptional<float> BiasEV, float ExtraDungeonBiasEV)
{
	// The bounds ApplyWorld reaches once StepRoomExposure (or StepBuildingLift) has settled.
	FCellExposure Exposure;
	if (Zone == EAcExposureZone::Surface)
	{
		const float Range = AcZoneRange(Zone);
		Exposure.BrightenEV = FMath::Max(Range, AcBuildingRange(Range));
		Exposure.DarkenEV = FMath::Min(Range,
			AcFiniteExposureValue(CVarAutoExposureDarkenEV.GetValueOnGameThread(), 0.0f, 0.0f, 4.0f));
		Exposure.BiasEV = AcZoneBias(Zone);
		return Exposure;
	}
	Exposure.bRoomRange = RangeEV.IsSet() && FMath::IsFinite(*RangeEV);
	Exposure.bRoomBias = BiasEV.IsSet() && FMath::IsFinite(*BiasEV);
	Exposure.BrightenEV = Exposure.bRoomRange ? FMath::Clamp(*RangeEV, 0.0f, 4.0f) : AcZoneRange(Zone);
	Exposure.DarkenEV = AcDungeonDarkenRange(Exposure.BrightenEV);
	Exposure.BiasEV = (Exposure.bRoomBias ? FMath::Clamp(*BiasEV, -4.0f, 4.0f) : AcZoneBias(Zone)) + ExtraDungeonBiasEV;
	return Exposure;
}

void AcSceneExposure::ApplyWorld(
	FPostProcessSettings& Settings, bool bAutomatic, EAcExposureZone Zone, float ManualBias, float WeatherBias,
	float TimeOfDayBias, float BrightnessEV, float BuildingLiftEV, const FRoomOffset& Room)
{
	Settings.bOverride_AutoExposureMethod = true;
	Settings.AutoExposureMethod = bAutomatic ? AEM_Histogram : AEM_Manual;
	Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Settings.AutoExposureApplyPhysicalCameraExposure = false;
	Settings.bOverride_AutoExposureBias = true;
	Settings.AutoExposureBias = AcSceneExposureBias(bAutomatic, Zone, ManualBias, WeatherBias, TimeOfDayBias,
		BrightnessEV, Room);
	Settings.bOverride_AutoExposureBiasCurve = true;
	Settings.AutoExposureBiasCurve = nullptr;
	Settings.bOverride_AutoExposureMeterMask = true;
	Settings.AutoExposureMeterMask = nullptr;
	Settings.bOverride_AutoExposureMinBrightness = true;
	Settings.bOverride_AutoExposureMaxBrightness = true;
	Settings.bOverride_AutoExposureSpeedUp = true;
	Settings.bOverride_AutoExposureSpeedDown = true;
	Settings.bOverride_AutoExposureLowPercent = true;
	Settings.bOverride_AutoExposureHighPercent = true;
	Settings.bOverride_HistogramLogMin = true;
	Settings.bOverride_HistogramLogMax = true;
	Settings.AutoExposureLowPercent = 70.0f;
	Settings.AutoExposureHighPercent = 90.0f;
	Settings.HistogramLogMin = -8.0f;
	Settings.HistogramLogMax = 16.0f;
	Settings.AutoExposureSpeedUp = AcFiniteExposureValue(
		CVarAutoExposureSpeedUp.GetValueOnGameThread(), 3.0f, 0.1f, 10.0f);
	Settings.AutoExposureSpeedDown = AcFiniteExposureValue(
		CVarAutoExposureSpeedDown.GetValueOnGameThread(), 2.0f, 0.1f, 10.0f);
	// The meter follows what the camera sees, so a doorway adapts gradually either way. On the
	// surface it may brighten a dark view (deep shade, night) but not darken a bright one: the
	// 70th-90th percentile meter would pull noon sand down and flatten the authored curve. A
	// building interior's lift widens only the dark bound (#3098); darkening stays the surface's.
	// A dungeon room's profile (#3356) offsets the dungeon's range, eased by StepRoomExposure.
	const float Range = Zone == EAcExposureZone::Dungeon
		? FMath::Clamp(AcZoneRange(Zone) + AcFiniteExposureValue(Room.RangeEV, 0.0f, -4.0f, 4.0f), 0.0f, 4.0f)
		: AcZoneRange(Zone);
	const float DarkenRange = Zone == EAcExposureZone::Surface ? FMath::Min(Range,
		AcFiniteExposureValue(CVarAutoExposureDarkenEV.GetValueOnGameThread(), 0.0f, 0.0f, 4.0f))
		: AcDungeonDarkenRange(Range);
	const float BrightenRange = Zone == EAcExposureZone::Surface
		? Range + AcFiniteExposureValue(BuildingLiftEV, 0.0f, 0.0f, 4.0f) : Range;
	// Manual bias -5.6 is equivalent to a histogram reference of +5.6 EV100 with
	// zero compensation. Keep light/emissive compensation on the manual reference;
	// feeding the adapted result back into lights would fight the meter.
	const float Center = -AcFiniteExposureValue(ManualBias, -5.6f, -20.0f, 20.0f);
	static const IConsoleVariable* Extended = IConsoleManager::Get().FindConsoleVariable(
		TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
	const bool bExtended = Extended && Extended->GetInt() != 0;
	// UE fixes LuminanceMax at 1 in legacy luminance mode, regardless of lens attenuation.
	Settings.AutoExposureMinBrightness = bExtended ? Center - BrightenRange : FMath::Exp2(Center - BrightenRange);
	Settings.AutoExposureMaxBrightness = bExtended ? Center + DarkenRange : FMath::Exp2(Center + DarkenRange);
}

float AcSceneExposure::StepBuildingLift(float CurrentLiftEV, bool bInBuilding, float DeltaSeconds)
{
	const float SurfaceRange = AcZoneRange(EAcExposureZone::Surface);
	const float Target = bInBuilding ? FMath::Max(0.0f, AcBuildingRange(SurfaceRange) - SurfaceRange) : 0.0f;
	const float Current = AcFiniteExposureValue(CurrentLiftEV, 0.0f, 0.0f, 4.0f);
	if (Target >= Current)
	{
		return Target;
	}
	// Leaving, the eye adapts to the brighter street at SpeedUp stops per second; the bound
	// closes at that pace so the engine's clamp never overtakes the adapted exposure.
	const float Speed = AcFiniteExposureValue(CVarAutoExposureSpeedUp.GetValueOnGameThread(), 3.0f, 0.1f, 10.0f);
	return FMath::Max(Target, Current - Speed * FMath::Max(0.0f, DeltaSeconds));
}

void AcSceneExposure::ApplyArrival(FPostProcessSettings& Settings, bool bAutomatic, EAcExposureZone Zone,
	float ManualBias, float WeatherBias, float TimeOfDayBias, float ArrivalBias, float BrightnessEV, const FRoomOffset& Room)
{
	// Keep the world's method and its adaptation history. Forcing Manual during an
	// automatic arrival would replace the current metered exposure for the pulse.
	Settings.bOverride_AutoExposureMethod = false;
	Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = false;
	Settings.bOverride_AutoExposureBias = ArrivalBias != 0.0f;
	if (Settings.bOverride_AutoExposureBias)
	{
		Settings.AutoExposureBias = AcSceneExposureBias(bAutomatic, Zone, ManualBias, WeatherBias,
			TimeOfDayBias, BrightnessEV, Room) + ArrivalBias;
	}
}

AcSceneExposure::FBloom AcSceneExposure::NightBloom(float DayIntensity, float NightIntensity, float NightThreshold,
	float NightBlend)
{
	// Night blend where the physically based day bloom has faded to nothing and the thresholded
	// night bloom starts to rise.
	constexpr float Handover = 0.25f;
	const float Blend = FMath::IsFinite(NightBlend) ? FMath::Clamp(NightBlend, 0.0f, 1.0f) : 0.0f;
	const float Day = FMath::Max(0.0f, DayIntensity);
	if (!(NightIntensity >= 0.0f))
	{
		return { Day, -1.0f };
	}
	if (!(NightThreshold >= 0.0f))
	{
		return { FMath::Lerp(Day, NightIntensity, Blend), -1.0f };
	}
	if (Blend <= Handover)
	{
		return { Day * (1.0f - Blend / Handover), -1.0f };
	}
	return { NightIntensity * (Blend - Handover) / (1.0f - Handover), NightThreshold };
}

float AcSceneExposure::StepOutdoorShadowGradeWeight(float CurrentWeight, EAcExposureZone Zone,
	bool bInBuildingCell, float DeltaSeconds, float BlendSeconds)
{
	if (Zone == EAcExposureZone::Dungeon)
	{
		return -1.0f;
	}
	const float Target = bInBuildingCell ? 0.0f : 1.0f;
	if (!FMath::IsFinite(CurrentWeight) || CurrentWeight < 0.0f || !(BlendSeconds > 0.0f) || !FMath::IsFinite(BlendSeconds))
	{
		return Target;
	}
	return FMath::FInterpConstantTo(FMath::Clamp(CurrentWeight, 0.0f, 1.0f), Target,
		FMath::Max(0.0f, DeltaSeconds), 1.0f / BlendSeconds);
}

void AcSceneExposure::ApplyNightShadowGrade(FPostProcessSettings& Settings, EAcExposureZone Zone, float NightBlend,
	float OutdoorWeight, float ShadowGamma, float ShadowMax, float LocalShadowScale)
{
	const float OutdoorNight = Zone == EAcExposureZone::Dungeon
		? 0.0f : AcFiniteExposureValue(NightBlend, 0.0f, 0.0f, 1.0f)
			* AcFiniteExposureValue(OutdoorWeight, 0.0f, 0.0f, 1.0f);
	const float Gamma = FMath::Lerp(1.0f, AcFiniteExposureValue(ShadowGamma, 1.0f, 0.25f, 4.0f), OutdoorNight);
	const float Max = AcFiniteExposureValue(ShadowMax, 0.09f, 0.005f, 1.0f);
	const float LocalScale = FMath::Lerp(1.0f, AcFiniteExposureValue(LocalShadowScale, 1.0f, 0.1f, 1.0f), OutdoorNight);
	Settings.bOverride_ColorGammaShadows = true;
	Settings.ColorGammaShadows = FVector4(Gamma, Gamma, Gamma, 1.0);
	Settings.bOverride_ColorCorrectionShadowsMax = true;
	Settings.ColorCorrectionShadowsMax = Max;
	Settings.bOverride_LocalExposureShadowContrastScale = true;
	Settings.LocalExposureShadowContrastScale = LocalScale;
}

void AcSceneExposure::ApplyDungeonShadowGrade(FPostProcessSettings& Settings, float ShadowGamma, float ShadowMax,
	float LocalShadowScale)
{
	const float Gamma = AcFiniteExposureValue(ShadowGamma, 1.0f, 0.25f, 4.0f);
	const float Max = AcFiniteExposureValue(ShadowMax, 0.09f, 0.005f, 1.0f);
	const float LocalScale = AcFiniteExposureValue(LocalShadowScale, 1.0f, 0.1f, 1.0f);
	Settings.bOverride_ColorGammaShadows = true;
	Settings.ColorGammaShadows = FVector4(Gamma, Gamma, Gamma, 1.0);
	Settings.bOverride_ColorCorrectionShadowsMax = true;
	Settings.ColorCorrectionShadowsMax = Max;
	Settings.bOverride_LocalExposureShadowContrastScale = true;
	Settings.LocalExposureShadowContrastScale = LocalScale;
}
