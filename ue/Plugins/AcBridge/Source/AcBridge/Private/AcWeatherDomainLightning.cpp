// Storm lightning and thunder scheduling for UAcWeatherDomain: the deterministic strike schedule,
// the scene flash light, and the bounded thunder-trigger queue UAcAudioDomain drains.
// UAcWeatherDomain is declared once in the public header and implemented across several
// translation units (see AcWeatherDomainInternal.h). Pure code motion split out of
// AcWeatherDomain.cpp -- behavior is unchanged.

#include "AcWeatherDomain.h"
#include "AcWeatherDomainInternal.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcFrameContext.h"
#include "AcScreenshot.h"
#include "Util/AcWeatherMath.h"
#include "ac_bridge_protocol.h"

#include "Components/PointLightComponent.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<int32> CVarLightning(TEXT("ac.weather.Lightning"), 1,
	TEXT("Enable deterministic storm lightning and thunder."));
static TAutoConsoleVariable<int32> CVarForceLightning(TEXT("ac.weather.ForceLightning"), 0,
	TEXT("Set 0->1 to trigger one lightning/thunder event; return to 0 to re-arm."));
static TAutoConsoleVariable<int32> CVarCaptureNextLightning(TEXT("ac.weather.CaptureNextLightning"), 0,
	TEXT("Capture the next rendered lightning frame for verification (0 = off, 1 = armed)."));
// The strike's SCENE light (a shadowless point light 250 m above the camera). The original
// 90000 cd yields ~1.4 lux at ground level -- invisible against the remaster's night moon
// (150 lux). 3M cd (~48 lux under the bolt) makes a night strike genuinely lift the scene
// for its 0.24 s pulse; by day it washes out naturally against the 250-lux sun.
// Reduced-flash accessibility keeps its 0.2x scale on top of this value.
static TAutoConsoleVariable<float> CVarLightningSceneIntensity(
	TEXT("ac.weather.LightningSceneIntensity"), 3000000.0f,
	TEXT("Lightning strike scene-light peak intensity (point-light cd; ~250 m overhead).\n")
	TEXT("3000000 (default) = ~48 lux under the bolt so a night flash visibly lights the\n")
	TEXT("scene (90000 was ~1.4 lux, invisible). Reduced flashes scale 0.2x."));

void UAcWeatherDomain::DrainThunderTriggers(TArray<FAcThunderTrigger>& Out)
{
	Out.Append(ThunderTriggers);
	ThunderTriggers.Reset();
}

void UAcWeatherDomain::EnqueueThunder(float StrikeSeconds, float DueSeconds, float DistanceMeters, float Exposure,
	bool bReduced, uint32 Epoch)
{
	// One record per strike. Bounded: because Audio drains the queue EVERY frame and at most two strikes
	// occur per Weather tick (a scheduled flash + a forced one), the queue never approaches kThunderQueueCap
	// in-spec. An overflow is therefore a real anomaly -- count + log it and drop the NEW record (never
	// drop-oldest silently), so the "exactly once, no loss" guarantee holds in-spec and a violation is loud.
	if (ThunderTriggers.Num() >= kThunderQueueCap)
	{
		++ThunderOverflowCount;
		UE_LOG(LogAcWeather, Warning,
			TEXT("[weather] thunder trigger queue overflow (cap=%d, pending=%d) -- dropping a strike (ANOMALY: should never occur in-spec)"),
			kThunderQueueCap, ThunderTriggers.Num());
		return;
	}
	FAcThunderTrigger Rec;
	Rec.StrikeSeconds = StrikeSeconds;
	Rec.DueSeconds = DueSeconds;
	Rec.DistanceMeters = DistanceMeters;
	Rec.Exposure = Exposure;
	Rec.bReduced = bReduced;
	Rec.Seq = ++ThunderTriggerSeq; // monotonic, exactly-once
	Rec.Epoch = Epoch;
	ThunderTriggers.Add(Rec);
}

void UAcWeatherDomain::TriggerLightning(const FVector& CameraLocation, bool bReduced, uint32 WeatherEpoch)
{
	LightningRemaining = bReduced ? 0.10f : 0.24f;
	if (EffectsActor) { EffectsActor->SetActorLocation(CameraLocation + FVector(0.0f, 0.0f, 25000.0f)); }
	LightningDistanceMeters = AcWeatherMath::LightningDistanceMeters(WeatherEpoch, LightningEventIndex++);
	// PR-F: schedule the thunder by ENQUEUEING a record (was: overwrite the single ThunderDelay scalar,
	// which lost the first strike when TriggerLightning fired twice in one UpdateLightning tick). Due time
	// = now + distance delay; exposure sampled at the strike (the exterior exposure the old rig applied).
	const float Delay = AcWeatherMath::ThunderDelaySeconds(LightningDistanceMeters);
	EnqueueThunder(WeatherClock, WeatherClock + Delay, LightningDistanceMeters, FMath::Max(0.18f, 1.0f - ShelterAmount),
		bReduced, WeatherEpoch);
	if (CVarCaptureNextLightning.GetValueOnGameThread() != 0)
	{
		// Match the console priority used to arm the diagnostic; SetByCode is lower
		// priority and would leave a command-line/console value stuck at one.
		CVarCaptureNextLightning.AsVariable()->Set(0, ECVF_SetByConsole);
		if (const AcScreenshot::FMode* Mode = AcScreenshot::FindMode(TEXT("ui")))
		{
			const TCHAR* Stem = bReduced
				? TEXT("adr0015_p7_lightning_reduced") : TEXT("adr0015_p7_lightning_full");
			UE_LOG(LogAcWeather, Display, TEXT("AC weather: lightning verification capture -> %s"),
				*AcScreenshot::Request(*Mode, Stem));
		}
	}
}

void UAcWeatherDomain::UpdateLightning(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, float Dt)
{
	const bool bForcedState = AcWeatherDomainInternal::CVarForceState.GetValueOnGameThread() >= 0 &&
		AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() != 0 && EffectiveQuality() > 0;
	const bool bEffectsEnabled = AcWeatherDomainInternal::CVarWeatherEnabled.GetValueOnGameThread() != 0 &&
		((Ctx.Frame->weather.flags & AC_WEATHER_ENABLED) != 0 || bForcedState) && EffectiveQuality() > 0 &&
		CVarLightning.GetValueOnGameThread() != 0;
	// Snowstorms do not flash, including views through snow-region shelters.
	// Use the resolved family too so forced snow in a warm biome behaves the same.
	const bool bLightningEnabled = bEffectsEnabled && !bPlayerRegionSnowClimate &&
		CurrentPrecipitation != EAcEnvironmentPrecipitationFamilyV1::Snow;
	bLightningActive = bLightningEnabled; // PR-F: audio owner cancels in-flight thunder when this drops
	if (!bLightningEnabled)
	{
		LightningRemaining = 0.0f;
		LightningEnvelope = 0.0f;
		if (LightningLight) { LightningLight->SetIntensity(0.0f); }
	}
	const bool bStorm = Profile.bStormCapable && Profile.RainIntensity > 0.01f &&
		bLightningEnabled;
	const bool bEpochChanged = Ctx.Frame->weather.weather_epoch != LastWeatherEpoch;
	if (bEpochChanged)
	{
		LightningEventIndex = 0;
		LightningScheduleIndex = 0;
		NextLightningSeconds = 0.0f;
		bStormActiveLastFrame = false;
		// PR-F: drop any thunder triggers scheduled under the old epoch (a reload changed the soundscape).
		// The consumer also epoch-guards, but clearing here keeps the producer queue coherent. Seq resets
		// with the queue (monotonic within an epoch); the forced-strike floor re-allows immediately.
		ThunderTriggers.Reset();
		ThunderTriggerSeq = 0;
		LastForcedLightningSeconds = -1000.0f;
	}
	if (!bStorm)
	{
		NextLightningSeconds = 0.0f;
		bStormActiveLastFrame = false;
	}
	else if (!bStormActiveLastFrame || NextLightningSeconds <= 0.0f)
	{
		NextLightningSeconds = WeatherClock + AcWeatherMath::LightningIntervalSeconds(
			Ctx.Frame->weather.weather_epoch, LightningScheduleIndex++);
		bStormActiveLastFrame = true;
	}
	else if (WeatherClock >= NextLightningSeconds)
	{
		if (AActor* Camera = Subsystem ? Subsystem->GetFollowCameraActor() : nullptr)
		{
			TriggerLightning(Camera->GetActorLocation(), EffectiveReducedFlashes(),
				Ctx.Frame->weather.weather_epoch);
		}
		// Schedule from the actual flash rather than adding a stale deadline. A storm
		// that starts after a long clear spell can never emit a catch-up burst.
		NextLightningSeconds = WeatherClock + AcWeatherMath::LightningIntervalSeconds(
			Ctx.Frame->weather.weather_epoch, LightningScheduleIndex++);
	}
	const bool bForceLightning = CVarForceLightning.GetValueOnGameThread() != 0;
	// A capture armed on the process command line must survive initial world
	// realization; otherwise it records the first mostly-empty mirror frame.
	const bool bCaptureReady = CVarCaptureNextLightning.GetValueOnGameThread() == 0 ||
		WeatherClock >= 8.0f;
	// PR-F: rate-limit forced strikes. ForceLightning is a re-armable test toggle (0->1 fires once, back to
	// 0 re-arms); without a floor a per-frame re-arm would enqueue a strike every frame and overflow the
	// in-flight thunder cap. The floor keeps the forced rising-edge rate bounded so the cap proof holds.
	const bool bForcedIntervalOk = (WeatherClock - LastForcedLightningSeconds) >= kMinForcedLightningInterval;
	if (bForceLightning && !bForceLightningConsumed && bLightningEnabled && bCaptureReady && bForcedIntervalOk)
	{
		if (AActor* Camera = Subsystem ? Subsystem->GetFollowCameraActor() : nullptr)
		{
			TriggerLightning(Camera->GetActorLocation(), EffectiveReducedFlashes(),
				Ctx.Frame->weather.weather_epoch);
		}
		LastForcedLightningSeconds = WeatherClock;
		bForceLightningConsumed = true;
	}
	else if (!bForceLightning) { bForceLightningConsumed = false; }

	if (LightningRemaining > 0.0f)
	{
		LightningRemaining = FMath::Max(0.0f, LightningRemaining - Dt);
		const bool bReduced = EffectiveReducedFlashes();
		const float Duration = bReduced ? 0.10f : 0.24f;
		const float Phase = 1.0f - LightningRemaining / Duration;
		const float Pulse = bReduced ? FMath::Sin(Phase * PI) : FMath::Max(FMath::Sin(Phase * PI), 0.55f * FMath::Sin(Phase * 3.0f * PI));
		LightningEnvelope = FMath::Max(0.0f, Pulse);
		if (LightningLight)
		{
			const float LocalExposure = 1.0f - ShelterAmount;
			const float SceneIntensity = FMath::Max(0.0f,
				CVarLightningSceneIntensity.GetValueOnGameThread());
			LightningLight->SetIntensity(FMath::Max(0.0f, Pulse) * LocalExposure *
				SceneIntensity * (bReduced ? 0.2f : 1.0f));
		}
	}
	else if (LightningLight)
	{
		LightningEnvelope = 0.0f;
		LightningLight->SetIntensity(0.0f);
	}
	// PR-F: thunder is no longer rendered here. TriggerLightning enqueues a trigger record (with its due
	// time = strike + distance delay); UAcAudioDomain drains the queue and renders each thunder at its due
	// time on the Weather bus. The scheduling (which strike, when) stays here; only the rendering moved.
}
