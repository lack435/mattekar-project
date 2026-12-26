
#include "AcLightingController.h"
#include "AcSeasonDomain.h"

#include "AcCameraCVars.h"
#include "AcBridgeSubsystem.h"
#include "AcDungeonAmbientChannels.h"
#include "AcWallArtAmbient.h"
#include "AcWeatherDomain.h"
#include "Components/SkyLightComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "MattekarRenditionSubsystem.h"
#include "PerChannelSkyLightAmbient.h"

static_assert(FPerChannelSkyLightAmbient::NumChannelSets == AcDungeonAmbientChannels::NumChannelSets,
	"one dungeon ambient per receiver channel set");

static TAutoConsoleVariable<float> CVarWorldAmbientScale(TEXT("ac.WorldAmbientScale"), 24.0f,
	TEXT("Exposure-space conversion on acclient's composed flat world-ambient RGB."));

static TAutoConsoleVariable<float> CVarWorldAmbientScaleNight(TEXT("ac.WorldAmbientScaleNight"), 32.0f,
	TEXT("ac.WorldAmbientScale at the authored-night anchor; blended by the night blend.\n")
	TEXT("32 default; -1 = follow ac.WorldAmbientScale."));
// Dungeons (overworld suppressed) do not see the sky, so retail lights them identically at
// noon and midnight -- but they rode the world night anchors above, and the night pass's
// ambient re-anchor (32 -> 16) plus the -0.6 EV ramp left them ~1.6 stops darker at night.
// This owns the dungeon flat-ambient scale instead, held on-screen constant through the day
// cycle: it is compensated against the day/night EV ramp the same way interior lights are
// (AcEffectiveLightIntensityScale), but relative to the DAY anchor, so 32 would be exactly
// the old daytime dungeon look at every hour; 30 (default) is the #3951 retune under the
// hue-preserving grade, where the dungeon meter's range lifts rooms with no lights. -1 = follow the world ambient's day/night blend (the old
// behavior, for A/B).
static TAutoConsoleVariable<float> CVarDungeonAmbientScale(TEXT("ac.DungeonAmbientScale"), 30.0f,
	TEXT("Flat-ambient SkyLight scale inside dungeons, day/night-constant on screen (the\n")
	TEXT("night EV ramp is compensated). 30 default (the dungeon meter lifts rooms lit by the fill alone);\n")
	TEXT("-1 = follow ac.WorldAmbientScale / ac.WorldAmbientScaleNight."));

static TAutoConsoleVariable<float> CVarRemasteredDungeonAmbientScale(
	TEXT("ac.RemasteredDungeonAmbientScale"), 16.0f,
	TEXT("Flat SkyLight scale on active Remastered dungeon geometry only. 16 default;\n")
	TEXT("0 removes this fill; -1 follows ac.DungeonAmbientScale. Native geometry retains\n")
	TEXT("ac.DungeonAmbientScale. Local-light GI, exposure and outdoor lighting are independent."));

// The flat fill was sized for retail cell shells; an authored prop is lit by the room (#3873).
static TAutoConsoleVariable<float> CVarRemasteredPropDungeonAmbientScale(
	TEXT("ac.RemasteredPropDungeonAmbientScale"), 4.0f,
	TEXT("Flat SkyLight scale on authored props in a Remastered dungeon. 4 default;\n")
	TEXT("0 removes this fill; -1 follows ac.RemasteredDungeonAmbientScale."));

// Room ambient is tuned for the room; the people in it read by the room's fixtures (#4221). 12, well
// under the room's 30, lets dynamic lights model occupants instead of the flat fill.
static TAutoConsoleVariable<float> CVarCharacterDungeonAmbientScale(
	TEXT("ac.CharacterDungeonAmbientScale"), 12.0f,
	TEXT("Flat SkyLight scale on characters, creatures and corpses (and what they wield or wear)\n")
	TEXT("standing in a Remastered dungeon. 12 default; 0 removes this fill; -1 follows\n")
	TEXT("ac.DungeonAmbientScale. Room geometry and props keep their own scales; Classic keeps\n")
	TEXT("one SkyLight for the room and its occupants, as retail did."));

// Outside dungeons the SkyLight stays traced (its occlusion shapes everything under the sky); these
// only choose how much of that indirect light each kind of Remastered receiver takes, as a ratio of
// what native geometry takes (so they ride ac.WorldAmbientScale, its night blend and the weather).
// The fill sized for retail's textures washed out authored materials, as it did underground (#3873).
static TAutoConsoleVariable<float> CVarRemasteredWorldAmbientScale(
	TEXT("ac.RemasteredWorldAmbientScale"), 0.25f,
	TEXT("Share of the traced ambient (SkyLight and bounce) Remastered structures take outside dungeons.\n")
	TEXT("0.25 default; 1 = as native geometry; 0 removes it. Native geometry, Classic and dungeons are unchanged."));
static TAutoConsoleVariable<float> CVarRemasteredPropWorldAmbientScale(
	TEXT("ac.RemasteredPropWorldAmbientScale"), 0.25f,
	TEXT("Share of the traced ambient authored props take outside dungeons. 0.25 default;\n")
	TEXT("1 = as native geometry; 0 removes it; -1 follows ac.RemasteredWorldAmbientScale."));
// The night fill is flat, so a receiver can need less of it at night than of the day's traced sky.
static TAutoConsoleVariable<float> CVarRemasteredWorldAmbientScaleNight(
	TEXT("ac.RemasteredWorldAmbientScaleNight"), -1.0f,
	TEXT("ac.RemasteredWorldAmbientScale at full night; blended by the night blend. -1 = follow the day value."));
static TAutoConsoleVariable<float> CVarRemasteredPropWorldAmbientScaleNight(
	TEXT("ac.RemasteredPropWorldAmbientScaleNight"), -1.0f,
	TEXT("ac.RemasteredPropWorldAmbientScale (authored props and landscape scenery: trees, bushes, rocks)\n")
	TEXT("at full night; blended\n")
	TEXT("by the night blend. -1 = follow the day value."));
static TAutoConsoleVariable<float> CVarCharacterWorldAmbientScale(
	TEXT("ac.CharacterWorldAmbientScale"), 0.35f,
	TEXT("Share of the traced ambient characters, creatures and corpses (and what they wield or wear)\n")
	TEXT("take outside dungeons under Remastered world art. 0.35 default; 1 = as native geometry; 0 removes it."));

static float AmbientShare(const TAutoConsoleVariable<float>& Variable, float Fallback)
{
	const float Value = Variable.GetValueOnGameThread();
	return FMath::IsFinite(Value) && Value >= 0.0f ? Value : Fallback;
}

float AcDungeonAmbientChannels::GetOutdoorArchitectureShare()
{
	const float Day = AmbientShare(CVarRemasteredWorldAmbientScale, 1.0f);
	return FMath::Lerp(Day, AmbientShare(CVarRemasteredWorldAmbientScaleNight, Day),
		FMath::Clamp(UAcLightingController::GetNightBlend(), 0.0f, 1.0f));
}

// A scale on the dungeon's ambient, held constant on screen across the day/night exposure ramp.
static float ScreenConstantScale(float Setting, float Fallback, float EffectiveExposureEV)
{
	return FMath::IsFinite(Setting) && Setting >= 0.0f
		? Setting * FMath::Exp2(AcCameraCVars::ExposureEV() - EffectiveExposureEV) : Fallback;
}

bool UAcLightingController::IsWorldArtRemastered(const UWorld& World)
{
	const UGameInstance* Game = World.GetGameInstance();
	const UMattekarRenditionSubsystem* Rendition = Game ? Game->GetSubsystem<UMattekarRenditionSubsystem>() : nullptr;
	if (!Rendition) { return false; }
	for (const auto& Family : Rendition->GetStatusSnapshotRef().Families)
	{
		if (Family.Family == EMattekarRenditionFamily::WorldArt)
		{
			return Family.Effective == EMattekarRenditionChoiceV1::Remastered;
		}
	}
	return false;
}

void UAcLightingController::UpdateDungeonAmbient(const FLinearColor& Color, bool bDungeon,
	float DefaultScale, float WeatherScale)
{
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	if (!World || !World->Scene) { return; }
	FPerChannelSkyLightAmbient Ambient;
	const bool bRemastered = IsWorldArtRemastered(*World);
	UpdateWorldIndirectScale(*World->Scene, !bDungeon && bRemastered);
	if (const float BannerShare = AcWallArtAmbient::OutdoorBannerShare(); BannerShare != OutdoorBannerShare)
	{
		OutdoorBannerShare = BannerShare;
		AcWallArtAmbient::RefreshOutdoorBanners(*World);
	}
	// Classic keeps the ordinary SkyLight: one fill for the room and everyone in it (ADR 0041).
	if (bDungeon && bRemastered)
	{
		const float EffectiveEV = GetEffectiveExposureEV();
		const float ArchitectureScale =
			ScreenConstantScale(CVarRemasteredDungeonAmbientScale.GetValueOnGameThread(), DefaultScale, EffectiveEV);
		const float PropScale =
			ScreenConstantScale(CVarRemasteredPropDungeonAmbientScale.GetValueOnGameThread(), ArchitectureScale, EffectiveEV);
		const float OccupantScale =
			ScreenConstantScale(CVarCharacterDungeonAmbientScale.GetValueOnGameThread(), DefaultScale, EffectiveEV);
		const FVector3f Radiance(Color.R * WeatherScale, Color.G * WeatherScale, Color.B * WeatherScale);
		for (uint32 Channels = 0; Channels < AcDungeonAmbientChannels::NumChannelSets; ++Channels)
		{
			switch (AcDungeonAmbientChannels::ReceiverFor(Channels))
			{
			case AcDungeonAmbientChannels::EReceiver::Occupant: Ambient.Radiance[Channels] = Radiance * OccupantScale; break;
			case AcDungeonAmbientChannels::EReceiver::Prop: Ambient.Radiance[Channels] = Radiance * PropScale; break;
			case AcDungeonAmbientChannels::EReceiver::Architecture: Ambient.Radiance[Channels] = Radiance * ArchitectureScale; break;
			case AcDungeonAmbientChannels::EReceiver::Native: Ambient.Radiance[Channels] = Radiance * DefaultScale; break;
			}
		}
		Ambient.bEnabled = true;
	}
	bool bChanged = Ambient.bEnabled != bDungeonAmbientEnabled;
	for (uint32 Channels = 0; Channels < AcDungeonAmbientChannels::NumChannelSets && !bChanged; ++Channels)
	{
		bChanged = !DungeonAmbientRadiance[Channels].Equals(Ambient.Radiance[Channels]);
	}
	if (bChanged)
	{
		SetPerChannelSkyLightAmbient(*World->Scene, Ambient);
		bDungeonAmbientEnabled = Ambient.bEnabled;
		for (uint32 Channels = 0; Channels < AcDungeonAmbientChannels::NumChannelSets; ++Channels)
		{
			DungeonAmbientRadiance[Channels] = Ambient.Radiance[Channels];
		}
	}
}

void UAcLightingController::UpdateWorldIndirectScale(FSceneInterface& Scene, bool bWorld)
{
	FPerChannelIndirectScale Scale;
	if (bWorld)
	{
		const float Night = FMath::Clamp(GetNightBlend(), 0.0f, 1.0f);
		const float PropDay = AmbientShare(CVarRemasteredPropWorldAmbientScale,
			AmbientShare(CVarRemasteredWorldAmbientScale, 1.0f));
		const float ArchitectureScale = AcDungeonAmbientChannels::GetOutdoorArchitectureShare();
		const float PropScale = FMath::Lerp(PropDay,
			AmbientShare(CVarRemasteredPropWorldAmbientScaleNight, PropDay), Night);
		const float OccupantScale = AmbientShare(CVarCharacterWorldAmbientScale, 1.0f);
		for (uint32 Channels = 0; Channels < AcDungeonAmbientChannels::NumChannelSets; ++Channels)
		{
			switch (AcDungeonAmbientChannels::ReceiverFor(Channels))
			{
			case AcDungeonAmbientChannels::EReceiver::Occupant: Scale.Scale[Channels] = OccupantScale; break;
			case AcDungeonAmbientChannels::EReceiver::Prop: Scale.Scale[Channels] = PropScale; break;
			case AcDungeonAmbientChannels::EReceiver::Architecture: Scale.Scale[Channels] = ArchitectureScale; break;
			case AcDungeonAmbientChannels::EReceiver::Native: break;
			}
			Scale.bEnabled |= Scale.Scale[Channels] != 1.0f;
		}
	}
	if (!Scale.bEnabled)
	{
		for (float& Value : Scale.Scale) { Value = 1.0f; }
	}
	bool bChanged = Scale.bEnabled != bWorldIndirectScaleEnabled;
	for (uint32 Channels = 0; Channels < AcDungeonAmbientChannels::NumChannelSets && !bChanged; ++Channels)
	{
		bChanged = WorldIndirectScale[Channels] != Scale.Scale[Channels];
	}
	if (bChanged)
	{
		SetPerChannelIndirectScale(Scene, Scale);
		bWorldIndirectScaleEnabled = Scale.bEnabled;
		for (uint32 Channels = 0; Channels < AcDungeonAmbientChannels::NumChannelSets; ++Channels)
		{
			WorldIndirectScale[Channels] = Scale.Scale[Channels];
		}
	}
}

void UAcLightingController::ResetDungeonAmbient()
{
	if (bDungeonAmbientEnabled || bWorldIndirectScaleEnabled)
	{
		if (const UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr; World && World->Scene)
		{
			SetPerChannelSkyLightAmbient(*World->Scene, FPerChannelSkyLightAmbient());
			SetPerChannelIndirectScale(*World->Scene, FPerChannelIndirectScale());
		}
	}
	bWorldIndirectScaleEnabled = false;
	for (float& Value : WorldIndirectScale) { Value = 1.0f; }
	bDungeonAmbientEnabled = false;
	for (FVector3f& Radiance : DungeonAmbientRadiance)
	{
		Radiance = FVector3f::ZeroVector;
	}
}

void UAcLightingController::UpdateWorldAmbientSkyLight(const FLinearColor& AmbColor, float NightBlend, bool bIndoors,
	const FAcWeatherLightingOverlay& WeatherOverlay, const FAcSeasonLightingOverlay& SeasonOverlay)
{
	// LightParms.ambient_color is acclient's final flat world-ambient term, already
	// composed from the authored SmartBox color and level. Tint a uniform cubemap with it
	// so all surface orientations receive the same AC-authored RGB through the SkyLight.
	// NOTE (s5 basement finding): retail does NOT ride interiors on this day/night term --
	// a windowless basement renders identically at noon and midnight. That constancy is
	// restored per-cell (ac.InteriorCellAmbient custom-primitive-data glow on interior
	// geometry), NOT here: a global-SkyLight floor was tried first and made the night
	// overworld read as daytime through every interior doorway.
	const float DayAmbientScale = FMath::Max(0.0f, CVarWorldAmbientScale.GetValueOnGameThread());
	// Night-anchor blend on the SCALE only: the client's ambient COLOR is already time-scaled,
	// this rides the remaster grade between the two signed-off anchors (sentinel -1 = day only).
	const float NightAmbientScale = CVarWorldAmbientScaleNight.GetValueOnGameThread();
	float WorldAmbientScale = NightAmbientScale >= 0.0f
		? FMath::Lerp(DayAmbientScale, NightAmbientScale, NightBlend)
		: DayAmbientScale;
	// Dungeons own their scale, off the night anchors (see CVarDungeonAmbientScale).
	const float DungeonAmbientScale = CVarDungeonAmbientScale.GetValueOnGameThread();
	if (bIndoors && DungeonAmbientScale >= 0.0f)
	{
		const float DayEV = AcCameraCVars::ExposureEV();
		WorldAmbientScale = DungeonAmbientScale * FMath::Exp2(DayEV - GetEffectiveExposureEV());
	}
	UpdateDungeonAmbient(AmbColor, bIndoors, WorldAmbientScale, WeatherOverlay.SkylightMultiplier);
	// Compose the cool bounce over the client baseline. Default and dungeons pass the identity overlay.
	const FLinearColor SeasonTint = FMath::Lerp(SeasonOverlay.AmbientTint, SeasonOverlay.AmbientTintNight, NightBlend) *
		(bIndoors ? FLinearColor::White : WeatherOverlay.SkylightTint);
	const float SeasonScale = FMath::Lerp(SeasonOverlay.AmbientScale, SeasonOverlay.AmbientScaleNight, NightBlend);
	if (!WorldAmbientBaseline || !AmbColor.Equals(WorldAmbientBaseline->Color) ||
		!FMath::IsNearlyEqual(WorldAmbientScale, WorldAmbientBaseline->Scale) ||
		!FMath::IsNearlyEqual(WeatherOverlay.SkylightMultiplier, LastWeatherSkylightMultiplier, 0.001f) ||
		SeasonTint != LastSeasonAmbientTint || !FMath::IsNearlyEqual(SeasonScale, LastSeasonAmbientScale, 0.001f))
	{
		WorldAmbientBaseline = FWorldAmbientBaseline{AmbColor, WorldAmbientScale};
		LastWeatherSkylightMultiplier = WeatherOverlay.SkylightMultiplier;
		LastSeasonAmbientTint = SeasonTint;
		LastSeasonAmbientScale = SeasonScale;
		ApplyWorldAmbientSkyLight(AmbColor * SeasonTint, WorldAmbientScale * WeatherOverlay.SkylightMultiplier * SeasonScale);
	}
}

void UAcLightingController::ApplyWorldAmbientSkyLight(const FLinearColor& Color, float Scale)
{
	for (const TObjectPtr<ASkyLight>& Sky : SkyLights)
	{
		if (Sky)
		{
			if (USkyLightComponent* Light = Sky->GetLightComponent())
			{
				Light->SetLightColor(Color);
				Light->SetIntensity(Scale);
			}
		}
	}
}

void UAcLightingController::RestoreWorldAmbient()
{
	if (!WorldAmbientBaseline)
	{
		// Sessions without a lighting snapshot keep the rig's setup ambient.
		ResetDungeonAmbient();
		return;
	}
	const FWorldAmbientBaseline& Baseline = *WorldAmbientBaseline;
	ApplyWorldAmbientSkyLight(Baseline.Color, FMath::Max(0.0f, Baseline.Scale));
	LastWeatherSkylightMultiplier = 1.0f;
	LastSeasonAmbientScale = -1.0f; // the season's tint re-applies with the next live ambient
	UpdateDungeonAmbient(Baseline.Color, IsPlayerInDungeon(), Baseline.Scale, 1.0f);
}
