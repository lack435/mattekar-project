#include "AcSeasonDomain.h"

#include "AcAssetLibrary.h"
#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcInstallRelease.h"
#include "AcLegacyViewDomain.h"
#include "AcPresentationFrame.h"
#include "AcRegionCalendarSource.h"
#include "AcSeasonAssets.h"
#include "AcWorldStreamer.h"
#include "AcWorldStreamerHelpers.h"
#include "MattekarGpuCrashDiagnostics.h"
#include "MattekarPlayerSettings.h"
#include "Util/AcClimateWeather.h"
#include "Util/AcSeasonTerrainCover.h"
#include "Util/AcWinterShelter.h"

#include "CoreGlobals.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Misc/DateTime.h"

// ADR 0062 / release-runbook "Risky features behind a switch": seasons are in beta, so they are offered on the test
// and beta channels and in the editor, not on stable. AcSeason::ApplyAvailabilityStartupDefault turns this on there
// at startup; a player's own setting (ini, command line, console) always wins.
static TAutoConsoleVariable<int32> CVarSeasonsAvailable(
	TEXT("ac.Seasons.Available"), 0,
	TEXT("Offer seasons (ADR 0062): 1 shows the Season setting, 0 hides it and presents Default ")
	TEXT("whatever is saved. On by default for the test and beta channels and in the editor."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarSeasonsForceWinter(
	TEXT("ac.Seasons.ForceWinter"), -1,
	TEXT("Lookdev override of the effective season: -1 follows the setting, 0 forces Default, 1 forces Winter ")
	TEXT("(ignores the setting and World Art; ac.Seasons.Available 0 and Original View still present Default)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarSeasonsForceSpring(
	TEXT("ac.Seasons.ForceSpring"), -1,
	TEXT("Lookdev override of the effective season: -1 follows the setting, 0 forces Default, 1 forces Spring ")
	TEXT("(takes precedence over ac.Seasons.ForceWinter; ac.Seasons.Available 0 and Original View still present ")
	TEXT("Default)."),
	ECVF_Default);

static TAutoConsoleVariable<int32> CVarSeasonsForceAutumn(
	TEXT("ac.Seasons.ForceAutumn"), -1,
	TEXT("Lookdev override of the effective season: -1 follows the setting, 0 forces Default, 1 forces Autumn ")
	TEXT("(takes precedence over ac.Seasons.ForceSpring and ac.Seasons.ForceWinter; ac.Seasons.Available 0 and ")
	TEXT("Original View still present Default)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarSeasonsGrade(
	TEXT("ac.Seasons.Grade"), 1.0f,
	TEXT("How much seasonal light applies: winter grade and sky fill, or spring daylight fill. ")
	TEXT("1 is the authored look, 0 leaves the light as in Default (lookdev A/B)."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarSeasonsEaseSeconds(
	TEXT("ac.Seasons.EaseSeconds"), 4.0f,
	TEXT("Seconds to ease into, out of or between seasons after a live toggle (ADR 0062 section 8). 0 snaps."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarSeasonsScheduleEaseSeconds(
	TEXT("ac.Seasons.ScheduleEaseSeconds"), 300.0f,
	TEXT("How long the world takes to ease into the next season when the schedule turns it, a change the player did not ")
	TEXT("ask for (ADR 0062 section 11); 0 snaps."),
	ECVF_Default);

static TAutoConsoleVariable<float> CVarSeasonsScheduleClockOffsetHours(
	TEXT("ac.Seasons.ScheduleClockOffsetHours"), 0.0f,
	TEXT("Development: move the season schedule's real clock by this many hours, to cross a season boundary live. ")
	TEXT("The Dereth pace keeps the server's clock."),
	ECVF_Default);

static const FName SeasonWinterParameter(TEXT("SeasonWinter"));
static const FName SeasonSpringParameter(TEXT("SeasonSpring"));
static const FName SeasonAutumnParameter(TEXT("SeasonAutumn"));

// Winter's light at full grade: the sky ambient turned to the blue of a clear winter sky and lifted for the light
// snow throws back, so snow in a cast shadow reads blue and bright rather than grey. Far less at night, when moonlit
// snow throws back little; the night tint also cancels retail's purple night ambient on the sky light itself so
// M_AcWinterGrade's NightCool can stay neutral (1, 1, 1) without tinting falling snow, moonlight or town lamps green
// (#8395). The tint's largest channel is 1 (the sky light's colour clamps); the lift is the scale.
// Tuned by eye at Holtburg against season-holtburg-winter-v1 (#7939).
static const FLinearColor WinterAmbientTint(0.55f, 0.69f, 1.0f);
static const FLinearColor WinterAmbientTintNight(0.60f, 0.98f, 1.0f);
static constexpr float WinterAmbientScale = 2.2f;
static constexpr float WinterAmbientScaleNight = 1.13f;

// Cool light in the shade of the new canopy. Preserve the warm sun, sky and moon.
static const FLinearColor SpringAmbientTint(0.54f, 0.73f, 1.0f);
static constexpr float SpringAmbientScale = 2.10f;

bool AcSeason::IsAvailable()
{
	return CVarSeasonsAvailable.GetValueOnGameThread() != 0;
}

FDateTime AcSeason::ScheduleNow()
{
	return FDateTime::UtcNow() + FTimespan::FromHours(CVarSeasonsScheduleClockOffsetHours.GetValueOnGameThread());
}

EAcSeason AcSeason::Resolve(const FAcSeasonInputs& Inputs)
{
	if (Inputs.bOriginalView || !Inputs.bAvailable || Inputs.bTropicalIsland)
	{
		return EAcSeason::Default;
	}
	// A lookdev override of the setting and World Art, never of the availability switch or Original View.
	if (Inputs.ForceAutumn > 0)
	{
		return EAcSeason::Autumn;
	}
	if (Inputs.ForceSpring > 0)
	{
		return EAcSeason::Spring;
	}
	if (Inputs.ForceWinter > 0)
	{
		return EAcSeason::Winter;
	}
	if (Inputs.ForceWinter == 0 || Inputs.ForceSpring == 0 || Inputs.ForceAutumn == 0)
	{
		return EAcSeason::Default;
	}
	return Inputs.bRemasteredWorldArt ? Inputs.Setting : EAcSeason::Default;
}

bool AcSeason::ShouldPreloadAssets(const FAcSeasonInputs& Inputs)
{
	// Original View is not gated: leaving it returns the chosen season on the same frame.
	return Inputs.bAvailable && (Inputs.bRemasteredWorldArt || Inputs.ForceWinter > 0 || Inputs.ForceAutumn > 0);
}

bool AcSeason::ApplyAvailabilityDefault(IConsoleVariable& Variable, const FString& Channel, bool bIsEditor)
{
	// The editor is a development surface and beta carries seasons to its testers, so both take the test channel's
	// default. Stable (and an install with no channel) stays off.
	const bool bOffered = bIsEditor || Channel.Equals(TEXT("beta"), ESearchCase::CaseSensitive);
	return MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(Variable, bOffered ? FString(TEXT("test")) : Channel);
}

void AcSeason::ApplyAvailabilityStartupDefault()
{
	const TOptional<FAcInstallRelease> Release =
		AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor);
	const FString Channel = Release.IsSet() ? Release->Channel : FString();
	if (ApplyAvailabilityDefault(*CVarSeasonsAvailable.AsVariable(), Channel, GIsEditor))
	{
		UE_LOG(LogAcBridge, Log, TEXT("Seasons are available (%s; ADR 0062)"),
			GIsEditor ? TEXT("editor") : *FString::Printf(TEXT("%s channel"), *Channel));
	}
}

const TCHAR* AcSeason::LexToString(EAcSeason Season)
{
	switch (Season)
	{
	case EAcSeason::Winter: return TEXT("Winter");
	case EAcSeason::Spring: return TEXT("Spring");
	case EAcSeason::Autumn: return TEXT("Autumn");
	default: return TEXT("Default");
	}
}

void UAcSeasonDomain::Initialize(UAcBridgeSubsystem& Owner)
{
	Subsystem = &Owner;
	AssetLibrary = Owner.GetDomain<UAcAssetLibrary>();
	// Registered later (Original View follows the presentation suffix); only its mode is read here.
	LegacyView = Owner.GetDomain<UAcLegacyViewDomain>();
	SeasonSetting = UMattekarPlayerSettings::Get()->GetSeasonSetting();
	Schedule = EvaluateSchedule();
	Publish(GatherInputs());
	WriteMaterialDriver();
}

void UAcSeasonDomain::Deinitialize()
{
	SeasonChanged.Clear();
	Subsystem = nullptr;
	AssetLibrary = nullptr;
	LegacyView = nullptr;
	SeasonPreload.Reset();
	SpringPreload.Reset();
	WrittenCollection.Reset();
	bDriverWritten = false;
}

void UAcSeasonDomain::UpdatePreloads()
{
	if (!SeasonPreload.IsRequested() && AcSeason::ShouldPreloadAssets(LastInputs))
	{
		SeasonPreload.Request(AcSeasonAssets::PreloadPaths());
	}
	// Stream Spring's meshes while Spring is targeted (including the outgoing half of a Winter or Autumn -> Spring
	// handoff) so the Default -> Spring crossing finds them resident; release once Spring is neither targeted nor active.
	const bool bNeedSpring = TargetSeason == EAcSeason::Spring || EffectiveSeason == EAcSeason::Spring;
	if (bNeedSpring && !SpringPreload.IsRequested())
	{
		SpringPreload.Request(AcSeasonAssets::SpringPreloadPaths());
	}
	else if (!bNeedSpring && SpringPreload.IsRequested())
	{
		SpringPreload.Reset();
	}
}

void UAcSeasonDomain::TickDomain(const FAcFrameContextV2& Ctx, float Dt)
{
	bEaseArmed = Ctx.bInWorld;
	// These islands have no seasonal presentation, including the lighting,
	// spring flowers and town dressing that do not read terrain shelter.
	const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
	bPlayerOnTropicalIsland = Ctx.bInWorld && Frame.bHavePlayerLandblock &&
		AcWinterShelter::IsTropicalIsland(AcWinterShelter::RegionAt(Frame.PlayerLandblock));
	UpdateDerethClock(Ctx);
	RefreshInputs();
	// Out of a world nobody watches the ease, so an unfinished one completes at once.
	AdvanceEase(bEaseArmed ? Dt : 1.0e6f);
	UpdatePreloads();
	WriteMaterialDriver();
	UpdatePlayerWinterShelter(Ctx, Dt);
}

void UAcSeasonDomain::UpdateDerethClock(const FAcFrameContextV2& Ctx)
{
	// A character scene holds a clock of its own, not the server's; the last world's stands until the next one's.
	if (Ctx.bCharacterScene)
	{
		return;
	}
	if (Ctx.bInWorld && DerethClockEpoch != Ctx.BridgeEpoch)
	{
		// Another session, maybe another server's: its own clock or none.
		DerethClockEpoch = Ctx.BridgeEpoch;
		DerethClock.Reset();
	}
	if (const TOptional<double> GameTime = AcRegionCalendarSource::ReadGameTime(Ctx))
	{
		const AcCore::FRegionCalendar* Calendar = AcRegionCalendarSource::FindForSession(Ctx.Reader);
		DerethClock = Calendar ? AcSeasonSchedule::ReadDerethClock(*Calendar, *GameTime)
			: TOptional<AcSeasonSchedule::FDerethClock>();
	}
}

void UAcSeasonDomain::UpdatePlayerWinterShelter(const FAcFrameContextV2& Ctx, float Dt)
{
	const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	const FAcCoherentPresentationFrameV1& Frame = Ctx.PresentationFrame();
	if (!Streamer || !Ctx.bInWorld || !Frame.bHavePlayerLandblock)
	{
		return;
	}
	constexpr double BlockM = 192.0;
	const float Target = Streamer->SampleWinterShelter(
		((Frame.PlayerLandblock >> 8) & 0xff) * BlockM + Frame.PlayerAcLocalOrigin.X,
		(Frame.PlayerLandblock & 0xff) * BlockM + Frame.PlayerAcLocalOrigin.Y);
	// The field is smooth over the sea between regions; the ease only softens a portal's jump.
	// A character scene cuts from place to place under a held frame, and each has its light at once.
	PlayerWinterShelter = Ctx.bCharacterScene ? Target : FMath::FInterpConstantTo(PlayerWinterShelter, Target, Dt, 0.5f);
}

float UAcSeasonDomain::GetTerrainCoverAffinity(uint8 TerrainType) const
{
	return EffectiveSeason == EAcSeason::Winter ? AcSeasonTerrainCover::Winter(TerrainType) : 0.0f;
}

FAcSeasonLightingOverlay UAcSeasonDomain::GetLightingOverlay(float RainIntensity, float VerticalSun) const
{
	FAcSeasonLightingOverlay Overlay;
	const float Strength = FMath::Clamp(CVarSeasonsGrade.GetValueOnGameThread(), 0.0f, 1.0f);
	const float Spring = GetSpringWeight() * Strength;
	if (Spring > 0.0f)
	{
		// The night blend is still zero at dusk. Fade the cool canopy fill
		// with the sun falling on level ground (about 0.13 at dusk, 0.77 at noon).
		const float Daylight = FMath::SmoothStep(0.16f, 0.54f, VerticalSun);
		const float Fill = Spring * Daylight * (1.0f - 0.65f * FMath::Clamp(RainIntensity, 0.0f, 1.0f));
		Overlay.AmbientTint = FMath::Lerp(FLinearColor::White, SpringAmbientTint, Fill);
		Overlay.AmbientScale = FMath::Lerp(1.0f, SpringAmbientScale, Fill);
		return Overlay;
	}
	return GetWinterLighting(GetWinterWeight());
}

FAcSeasonLightingOverlay UAcSeasonDomain::GetCharacterSceneLighting() const
{
	return GetWinterLighting(1.0f);
}

FAcSeasonLightingOverlay UAcSeasonDomain::GetWinterLighting(float Weight) const
{
	FAcSeasonLightingOverlay Overlay;
	const float Strength = FMath::Clamp(CVarSeasonsGrade.GetValueOnGameThread(), 0.0f, 1.0f);
	// A climate-sheltered region (#8155) keeps a gentle cool grade: the full grade's muted greens frost a jungle.
	constexpr float ShelteredGradeShare = 0.1f;
	const float Grade = Weight * Strength * FMath::Lerp(1.0f, ShelteredGradeShare, PlayerWinterShelter);
	if (Grade <= 0.0f)
	{
		return Overlay;
	}
	Overlay.GradeStrength = Grade;
	Overlay.AmbientTint = FMath::Lerp(FLinearColor::White, WinterAmbientTint, Grade);
	Overlay.AmbientTintNight = FMath::Lerp(FLinearColor::White, WinterAmbientTintNight, Grade);
	Overlay.AmbientScale = FMath::Lerp(1.0f, WinterAmbientScale, Grade);
	Overlay.AmbientScaleNight = FMath::Lerp(1.0f, WinterAmbientScaleNight, Grade);
	return Overlay;
}

bool UAcSeasonDomain::IsSeasonalSnowClimate(uint8 TerrainType, uint32 LandblockWord) const
{
	// Winter only: Spring shares Default's climate exactly. The streamer adds the Winter shelter (#8155).
	if (GetSnowClimateSeason() != EAcSeason::Winter)
	{
		return false;
	}
	const UAcWorldStreamer* Streamer = Subsystem ? Subsystem->GetDomain<UAcWorldStreamer>() : nullptr;
	// Without the streamer's field, a snowless named region (#8907) still keeps its Winter bare.
	return AcSeasonTerrainCover::IsSeasonalSnowClimate(false, GetTerrainCoverAffinity(TerrainType),
		Streamer ? Streamer->IsWinterClimateProtected(LandblockWord) : (IsClimateProtectedLandblock(LandblockWord) ||
			AcWinterShelter::IsSnowlessRegion(AcWinterShelter::RegionAt(LandblockWord))));
}

bool UAcSeasonDomain::IsClimateProtectedLandblock(uint32 LandblockWord)
{
	return AcWorldStreamerPrivate::IsVolcanicStudyLandblock(LandblockWord) ||
		AcClimateWeather::IsDesertWeatherArea(LandblockWord) ||
		AcWinterShelter::IsTropicalIsland(AcWinterShelter::RegionAt(LandblockWord));
}

void UAcSeasonDomain::SetSeasonSetting(const FAcSeasonSetting& Setting)
{
	SeasonSetting = Setting;
	bPlayerChangePending = true;
	RefreshInputs();
	bPlayerChangePending = false;
}

AcSeasonSchedule::FResult UAcSeasonDomain::EvaluateSchedule() const
{
	return PreviewSchedule(SeasonSetting, AcSeason::ScheduleNow());
}

AcSeasonSchedule::FResult UAcSeasonDomain::PreviewSchedule(const FAcSeasonSetting& Setting,
	const FDateTime& UtcNow) const
{
	return AcSeasonSchedule::Resolve(Setting, UtcNow, DerethClock);
}

void UAcSeasonDomain::RefreshInputs()
{
	Schedule = EvaluateSchedule();
	ApplyInputs(GatherInputs());
	WriteMaterialDriver();
}

void UAcSeasonDomain::ApplyInputs(const FAcSeasonInputs& Gathered)
{
	if (bPlayerChangePending)
	{
		// The player's own change runs at the quick pace even when the presented season stays put (a scheduled ease
		// already heading where the new setting points): the ease keeps its progress and only its pace changes.
		bSchedulePace = false;
	}
	if (Gathered != LastInputs)
	{
		Publish(Gathered);
	}
}

FString UAcSeasonDomain::DescribeStatus() const
{
	const FAcSeasonInputs Current = GatherInputs();
	const FString Next = Schedule.NextChange.IsSet()
		? FString::Printf(TEXT("%s@%s"), AcSeasonSchedule::LexToString(Schedule.NextSeason),
			*Schedule.NextChange->ToIso8601())
		: FString(TEXT("none"));
	return FString::Printf(
		TEXT("seasons mode=%s pace=%s chosen=%s calendar=%s source=%s next=%s presented=%s available=%d ")
		TEXT("original_view=%d tropical_island=%d remastered_world_art=%d force_winter=%d force_spring=%d force_autumn=%d ")
		TEXT("target=%s effective=%s winter_weight=%.3f spring_weight=%.3f autumn_weight=%.3f revision=%u mpc=%s"),
		AcSeasonSchedule::LexToString(SeasonSetting.Mode), AcSeasonSchedule::LexToString(SeasonSetting.Pace),
		AcSeasonSchedule::LexToString(SeasonSetting.Chosen),
		Schedule.Calendar.IsSet() ? AcSeasonSchedule::LexToString(*Schedule.Calendar) : TEXT("none"),
		Schedule.Source == AcSeasonSchedule::ESource::Chosen ? TEXT("chosen")
			: Schedule.Source == AcSeasonSchedule::ESource::Schedule ? TEXT("schedule") : TEXT("off"),
		*Next,
		AcSeason::LexToString(Current.Setting), Current.bAvailable ? 1 : 0, Current.bOriginalView ? 1 : 0,
		Current.bTropicalIsland ? 1 : 0,
		Current.bRemasteredWorldArt ? 1 : 0, Current.ForceWinter, Current.ForceSpring, Current.ForceAutumn,
		AcSeason::LexToString(TargetSeason), AcSeason::LexToString(EffectiveSeason), GetWinterWeight(),
		GetSpringWeight(), GetAutumnWeight(), SeasonRevision,
		!bDriverWritten ? TEXT("unwritten") : !bDriverParameterFound ? TEXT("missing_parameter")
			: WrittenCollection.IsValid() ? TEXT("written") : TEXT("stale"));
}

FAcSeasonInputs UAcSeasonDomain::GatherInputs() const
{
	FAcSeasonInputs Gathered;
	Gathered.Setting = Schedule.Presented;
	Gathered.bTropicalIsland = bPlayerOnTropicalIsland;
	Gathered.bAvailable = AcSeason::IsAvailable();
	Gathered.bOriginalView = LegacyView && LegacyView->GetNativePresentationMode() != EAcLegacyViewMode::Remastered;
	Gathered.bRemasteredWorldArt = AssetLibrary && AssetLibrary->GetRequestedWorldArtTerrainRendition() == 2;
	Gathered.ForceWinter = FMath::Clamp(CVarSeasonsForceWinter.GetValueOnGameThread(), -1, 1);
	Gathered.ForceSpring = FMath::Clamp(CVarSeasonsForceSpring.GetValueOnGameThread(), -1, 1);
	Gathered.ForceAutumn = FMath::Clamp(CVarSeasonsForceAutumn.GetValueOnGameThread(), -1, 1);
	return Gathered;
}

void UAcSeasonDomain::Publish(const FAcSeasonInputs& Gathered)
{
	// Only the player's own toggle (the setting, or its lookdev stand-ins) eases, and only in a world. Original View,
	// the availability switch and the World Art rendition swap the whole presentation, so the season snaps with them:
	// Original View and Default stay exact from their first frame.
	// A change the player did not ask for (the schedule turning) takes the slow ease (ADR 0062
	// section 11): only the season the setting asks for moved, and the player did not just change the setting.
	const bool bScheduled = !bPlayerChangePending && Gathered.Setting != LastInputs.Setting &&
		Gathered.bOriginalView == LastInputs.bOriginalView && Gathered.bAvailable == LastInputs.bAvailable &&
		Gathered.bRemasteredWorldArt == LastInputs.bRemasteredWorldArt && Gathered.HasSameOverrides(LastInputs);
	const float EaseSeconds = bScheduled ? CVarSeasonsScheduleEaseSeconds.GetValueOnGameThread()
		: CVarSeasonsEaseSeconds.GetValueOnGameThread();
	const bool bSnap = !bEaseArmed || EaseSeconds <= 0.0f ||
		Gathered.bTropicalIsland != LastInputs.bTropicalIsland ||
		Gathered.bOriginalView != LastInputs.bOriginalView || Gathered.bAvailable != LastInputs.bAvailable ||
		Gathered.bRemasteredWorldArt != LastInputs.bRemasteredWorldArt;
	const EAcSeason PreviousTarget = TargetSeason;
	LastInputs = Gathered;
	TargetSeason = AcSeason::Resolve(Gathered);
	if (bSnap)
	{
		bHandoffPace = false;
		// The weight first, so a listener reads the snapped weight.
		EaseProgress = TargetSeason != EAcSeason::Default ? 1.0f : 0.0f;
		EffectiveWeight = EaseProgress;
		if (TargetSeason != EffectiveSeason)
		{
			// Through Default, so no frame has two seasons' content standing.
			SetEffectiveSeason(EAcSeason::Default);
			SetEffectiveSeason(TargetSeason);
		}
		return;
	}
	if (TargetSeason == PreviousTarget)
	{
		return;
	}
	// A quick change during a slow ease continues from the current weight at the quick pace.
	bSchedulePace = bScheduled;
	if (EffectiveSeason != TargetSeason && EaseProgress == 0.0f)
	{
		// Turned before the ease took a step: nothing has faded in, so the content changes at once (through Default).
		SetEffectiveSeason(EAcSeason::Default);
	}
	// A season handing over to the other one (or turned back to it mid-handoff) runs each half at twice the pace, so
	// the whole handoff takes one toggle's time; a change to or from Default runs at the toggle's pace, so turning
	// seasons off mid-handoff simply drains the weight.
	bHandoffPace = TargetSeason != EAcSeason::Default && EffectiveSeason != EAcSeason::Default &&
		(EffectiveSeason != TargetSeason || PreviousTarget != EAcSeason::Default);
	if (EffectiveSeason == EAcSeason::Default && TargetSeason != EAcSeason::Default)
	{
		// The incoming season's content stands up as its ease starts, so the materials have something to fade in.
		EaseProgress = 0.0f;
		EffectiveWeight = 0.0f;
		SetEffectiveSeason(TargetSeason);
	}
}

void UAcSeasonDomain::AdvanceEase(float DeltaSeconds)
{
	float Remaining = FMath::Max(DeltaSeconds, 0.0f);
	const float FullSeconds = FMath::Max(bSchedulePace ? CVarSeasonsScheduleEaseSeconds.GetValueOnGameThread()
		: CVarSeasonsEaseSeconds.GetValueOnGameThread(), UE_KINDA_SMALL_NUMBER);
	// The outgoing season out, Default for an instant, the incoming one in, then the pace resets: four steps at most.
	for (int32 Step = 0; Step < 4; ++Step)
	{
		if (EffectiveSeason == EAcSeason::Default)
		{
			if (TargetSeason == EAcSeason::Default)
			{
				break;
			}
			EaseProgress = 0.0f;
			EffectiveWeight = 0.0f;
			SetEffectiveSeason(TargetSeason);
		}
		const float Goal = EffectiveSeason == TargetSeason ? 1.0f : 0.0f;
		if (EaseProgress == Goal)
		{
			if (Goal == 0.0f)
			{
				// The outgoing season has faded out: only now does its content come down.
				EffectiveWeight = 0.0f;
				SetEffectiveSeason(EAcSeason::Default);
				continue;
			}
			bHandoffPace = false;
			break;
		}
		if (Remaining <= 0.0f)
		{
			break;
		}
		const float Rate = (bHandoffPace ? 2.0f : 1.0f) / FullSeconds;
		const float Needed = FMath::Abs(Goal - EaseProgress) / Rate;
		if (Remaining >= Needed)
		{
			EaseProgress = Goal;
			Remaining -= Needed;
		}
		else
		{
			EaseProgress = FMath::Clamp(EaseProgress + (Goal > EaseProgress ? 1.0f : -1.0f) * Remaining * Rate, 0.0f, 1.0f);
			Remaining = 0.0f;
		}
	}
	// Exactly 0 and 1 at the ends, so Default and a full season are the snapped values.
	EffectiveWeight = EaseProgress * EaseProgress * (3.0f - 2.0f * EaseProgress);
}

void UAcSeasonDomain::SetEffectiveSeason(EAcSeason Season)
{
	if (Season == EffectiveSeason)
	{
		return;
	}
	EffectiveSeason = Season;
	++SeasonRevision;
	UE_LOG(LogAcBridge, Log, TEXT("Season -> %s (revision %u)"), AcSeason::LexToString(EffectiveSeason),
		SeasonRevision);
	SeasonChanged.Broadcast(EffectiveSeason);
}

void UAcSeasonDomain::WriteMaterialDriver()
{
	// MPC_AcWorld rather than MPC_AcWeather or MPC_AcLighting: the terrain and shared masters already read it, and a
	// material may read only two collections. This domain owns the season weights. The subsystem owns WorldOriginCm.
	UWorld* World = Subsystem ? Subsystem->GetWorld() : nullptr;
	UMaterialParameterCollection* Collection = AssetLibrary ? AssetLibrary->WorldOriginMPC.Get() : nullptr;
	if (!World || !Collection)
	{
		return;
	}
	WriteMaterialDriverTo(*World, *Collection);
}

void UAcSeasonDomain::WriteMaterialDriverTo(UWorld& World, UMaterialParameterCollection& Collection)
{
	UMaterialParameterCollectionInstance* Instance = World.GetParameterCollectionInstance(&Collection);
	if (!Instance)
	{
		return;
	}
	const float Winter = GetWinterWeight();
	const float Spring = GetSpringWeight();
	const float Autumn = GetAutumnWeight();
	// The world recreates a collection's instance when the collection is loaded, reloaded or edited, and the new
	// instance holds the asset's default 0. Compare the value the instance holds, not the one last written, so a
	// season survives that (it once left a live Winter world with SeasonWinter 0 in every material).
	const bool bWinterFound = WriteMaterialScalar(*Instance, SeasonWinterParameter, Winter);
	const bool bSpringFound = WriteMaterialScalar(*Instance, SeasonSpringParameter, Spring);
	const bool bAutumnFound = WriteMaterialScalar(*Instance, SeasonAutumnParameter, Autumn);
	bDriverParameterFound = bWinterFound && bSpringFound && bAutumnFound;
	const float Weight = FMath::Max3(Winter, Spring, Autumn);
	const bool bMissing = (!bWinterFound && Winter != 0.0f) || (!bSpringFound && Spring != 0.0f) ||
		(!bAutumnFound && Autumn != 0.0f);
	if (bMissing && (!bDriverWritten || WrittenCollection.Get() != &Collection || WrittenWeight == 0.0f))
	{
		UE_LOG(LogAcBridge, Warning, TEXT("Season: MPC_AcWorld lacks a seasonal weight. Rebuild it "
			"(import_assets_authored.build_world_origin_mpc)"));
	}
	WrittenCollection = &Collection;
	WrittenWeight = Weight;
	bDriverWritten = true;
}

bool UAcSeasonDomain::WriteMaterialScalar(UMaterialParameterCollectionInstance& Instance, FName Parameter, float Weight)
{
	float Held = 0.0f;
	if (!Instance.GetScalarParameterValue(Parameter, Held))
	{
		return false;
	}
	if (Held != Weight)
	{
		Instance.SetScalarParameterValue(Parameter, Weight);
	}
	return true;
}

static FAutoConsoleCommandWithWorldArgsAndOutputDevice GSeasonsStatusCommand(
	TEXT("ac.Seasons.Status"),
	TEXT("Print the season setting and schedule, the inputs (ac.Seasons.Available, Original View, World Art, ")
	TEXT("ForceWinter, ForceSpring, ForceAutumn), the effective season, its weights and its revision (ADR 0062)."),
	FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda(
		[](const TArray<FString>& Args, UWorld* World, FOutputDevice& Output)
		{
			UAcBridgeSubsystem* Bridge = World ? World->GetSubsystem<UAcBridgeSubsystem>() : nullptr;
			const UAcSeasonDomain* Season = Bridge ? Bridge->GetDomain<UAcSeasonDomain>() : nullptr;
			Output.Log(Season ? *Season->DescribeStatus() : TEXT("seasons unavailable (no bridge world)"));
		}));
