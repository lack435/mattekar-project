#include "AcLightingController.h"

#include "AcBridgeLog.h"
#include "AcBridgeSubsystem.h"
#include "AcLightingControllerMoonShared.h"
#include "AcLightingControllerRigShared.h"
#include "AcWeatherDomain.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Util/AcLightingMath.h"

// Live day/night (protocol v33+ AcLighting): the bridge publishes the client's sun
// direction/color, flat ambient and game clock every frame; UpdateAcSun drives the
// geometry + atmosphere suns from it. Calibration knobs (live-tunable):
//   ac.SunLux           geometry-sun lux at full client sun intensity (the client's
//                       sunlight vector length scales this: it shrinks toward dawn/dusk)
//   ac.WorldAmbientScale exposure-space conversion on the client's already-composed
//                        flat ambient RGB
// Defaults are the Lumen remaster values (ADR 0041; matched by UAcBridgeSettings, which owns
// these two). Raster diagnostic: 40 / 24 by console.
TAutoConsoleVariable<float> AcLightingRig::CVarSunLux(TEXT("ac.SunLux"), 400.0f,
	TEXT("Geometry sun brightness (lux) at full client sun intensity (day/night scales it)."));

// 0.012 (#1468 night pass): with the sky light now following the visible moon (higher than
// the old 25 deg lift) the 0.02 floor read as a lit sky; 0.012 keeps the sky and clouds
// darker than the lantern pools so night reads as night. 0.017 (#1476): the sky light is
// now normalised by moon elevation to the 25 deg reference, which scales the 35.7 deg
// authored-night moon's sky term by sin(25)/sin(35.7) = 0.72; 0.012 / 0.72 keeps the
// signed-off sky level at that tuning point (and it now holds as the moons move). 0.1 (the
// 2026-09 retune): a brighter moonlit sky sells how powerful Auberean's moons are.
static TAutoConsoleVariable<float> CVarSkyNightFloor(TEXT("ac.SkyNightFloor"), 0.1f,
	TEXT("Minimum day/night sky factor at night (0..1); floors atmosphere dimming."));
static TAutoConsoleVariable<float> CVarNightCloudLuminanceScale(TEXT("ac.NightCloudLuminanceScale"), 1.0f,
	TEXT("Cloud-only scattered light multiplier at the night anchor (0..16, 1 unchanged).\n")
	TEXT("Relative to the legacy (pre-rebase) night cloud light; fades to 1 by day.\n")
	TEXT("Does not raise the clear sky, moon discs, or scene lights."));

// Dereth's moon is deliberately BRIGHT (the ac.MoonLux day-for-night grade, ~500x a
// physical moon), so its analytic specular on calm dedicated water blows out into a
// searchlight shaft at grazing angles (user-flagged at the 0x1DBB lake night pass). Scale
// the directional's specular down in moon mode only; diffuse form/shadows keep the full
// grade and Lumen scene reflections never ride the analytic specular path. Only read
// while ac.MoonLux > 0. 0.15 (user live sweep 0.15 / 0.08 / 0.03 at the 0x1DBB lake
// night pass; verdict "that's how bright the moon is on Dereth") keeps a strong,
// characterful moonglade.
static TAutoConsoleVariable<float> CVarMoonSpecularScale(TEXT("ac.MoonSpecularScale"), 0.15f,
	TEXT("Specular scale on the geometry directional in moon mode (ac.MoonLux > 0),\n")
	TEXT("blended in by the night blend so day is untouched. Tames the moon's specular\n")
	TEXT("glade on water/wet surfaces without dimming its diffuse day-for-night grade.\n")
	TEXT("0.15 default; 1 = full specular (day-identical)."));

// How far the sky moves before a shadow-casting sun or moon light turns to follow it
// (AcLightingRig::ShouldTurnShadowLight). Each turn re-renders the light's whole virtual shadow
// map. The moons cross 0.08-0.12 degrees a second (measured at Shoushi, #4568), so 0.05 turns
// about twice a second instead of every frame; on an RTX 5050 Laptop each turn costs about 10 ms of
// GPU over one or two frames. Shadow Quality sets it (DefaultScalability.ini): Ultra keeps 0.05,
// lower tiers take bigger, rarer steps. The sky-only atmosphere lights still follow every frame.
static TAutoConsoleVariable<float> CVarShadowLightStepDegrees(TEXT("ac.ShadowLightStepDeg"), 0.05f,
	TEXT("Degrees the sun or moon moves before its shadow-casting light turns to follow it (0 = every frame)."),
	ECVF_Scalability);
static TAutoConsoleVariable<int32> CVarCloudShadows(TEXT("ac.weather.CloudShadows"), 1,
	TEXT("1 = simulated rolling cloud shadows on the overworld directional sun light (#8815); 0 = off."),
	ECVF_Scalability);
static TAutoConsoleVariable<float> CVarCloudShadowStrength(TEXT("ac.weather.CloudShadowStrength"), 1.0f,
	TEXT("Overall strength multiplier (0..1) for simulated directional cloud shadows."));
static TAutoConsoleVariable<float> CVarCloudShadowMin(TEXT("ac.weather.CloudShadowMin"), 0.28f,
	TEXT("Minimum direct-sun transmittance inside simulated cloud shade (0.05..1; lower = deeper shade)."));
static TAutoConsoleVariable<float> CVarCloudShadowFadeKm(TEXT("ac.weather.CloudShadowFadeKm"), 8.0f,
	TEXT("Distance in kilometres over which simulated directional cloud shadows fade out."));

static void TurnShadowLight(ADirectionalLight& Light, const FRotator& Target)
{
	if (AcLightingRig::ShouldTurnShadowLight(Light.GetActorForwardVector(), Target.Vector(),
		CVarShadowLightStepDegrees.GetValueOnGameThread()))
	{
		Light.SetActorRotation(Target);
	}
}

void UAcLightingController::ApplyGeometrySunLights(const FLinearColor& WeatherSunColor, float SunScale,
	float MoonLux, float MoonBlend, bool bHasSunDirection, const FAcWeatherLightingOverlay& WeatherOverlay)
{
	for (const TObjectPtr<ADirectionalLight>& Sun : SunLights)
	{
		if (Sun)
		{
			if (MoonLux > 0.0f || bHasSunDirection)
			{
				// A directional light points along the light's travel direction (away from the sun).
				// Moon mode: the client direction while the sun is up, the moon (or the night-elevated
				// azimuth) once it is the stronger, so geometry shadows agree with the visible sky to
				// within ac.ShadowLightStepDeg (exactly at 0; the sky-only atmosphere light below
				// follows every frame). Between two bodies the light is dark while it turns (#10291).
				TurnShadowLight(*Sun, (-GroundLight.Body.Dir).Rotation());
			}
			if (ULightComponent* Light = Sun->GetLightComponent())
			{
				Light->SetLightColor(MoonLux > 0.0f
					? FMath::Lerp(WeatherSunColor, GroundLight.Body.Tint, MoonBlend)
					: WeatherSunColor);
				// Zero-length sunlight is authoritative night, not an invalid direction;
				// the moon term is what keeps night geometry directional when enabled.
				// In moon mode the residual sun term fades out by MoonBlend (the client
				// still publishes ~0.215 sun scale at authored night, ~54 lux otherwise).
				// The moon term carries the moon's elevation normalisation (#1476).
				Light->SetIntensity(
					(FMath::Max(0.0f, AcLightingRig::CVarSunLux.GetValueOnGameThread()) * SunScale *
							(1.0f - MoonBlend) * GroundLight.Body.SunScale +
						MoonLux * MoonBlend * GroundLight.Body.MoonScale) *
					GroundLight.GetStrength() *
					(1.0f - WeatherOverlay.CloudShadow) *
					FMath::Max(0.0f, WeatherOverlay.SunIntensityMultiplier));
				// Moon-glade tame (see CVarMoonSpecularScale): sanitize the cvar (a
				// non-finite value must not enter render state) and blend it in by the
				// same moon blend, so day (MoonBlend 0) always writes 1.
				// Quantized to 1/256 before the write: unlike SetIntensity/SetLightColor
				// (lightweight proxy updates), SetSpecularScale dirties the light's FULL
				// render state on any change, and the moon blend varies continuously
				// through dusk/dawn -- unquantized, the directional would re-register
				// every frame for the whole transition window.
				const float MoonSpecularRaw = CVarMoonSpecularScale.GetValueOnGameThread();
				const float MoonSpecularScale = FMath::IsFinite(MoonSpecularRaw)
					? FMath::Clamp(MoonSpecularRaw, 0.0f, 1.0f)
					: 1.0f;
				const float QuantizedSpecular = FMath::RoundToFloat(
					FMath::Lerp(1.0f, MoonSpecularScale, MoonBlend) * 256.0f) / 256.0f;
				Light->SetSpecularScale(QuantizedSpecular);
			}
		}
	}
}

void UAcLightingController::ApplyAtmosphereSunLight(const FVector& ToSkyLight, const FVector* RealToSun,
	const FLinearColor& AmbSourceColor, const FLinearColor& SunColor, float DayBlend, bool bSecondMoonLit)
{
	if (AtmosphereSun)
	{
		// AC renders an authored colored sky box even while its physical sun is at or
		// below the horizon. A physical UE atmosphere has no radiance in that state.
		// The night-elevated SkyToLight keeps the live azimuth; tint toward SmartBox's
		// authored ambient source. This lights the SkyAtmosphere and volumetric clouds,
		// never geometry (all channels are off). It follows the same moon-driven
		// direction as the geometry light (#1468): otherwise the clouds were lit from the
		// old due-east azimuth while the shadows came from the visible moon, a second
		// light source with nothing in the sky to explain it. By day ToSkyLight is the
		// exact client sun direction, so the daytime sky is unchanged.
		AtmosphereSun->SetActorRotation((-ToSkyLight).Rotation());
		if (SecondMoonAtmosphereSun && bSecondMoonLit)
		{
			// The second moon's sky/cloud light: same authored ambient-source tint as the
			// primary at night (intensity is set with the SkyFactor below).
			SecondMoonAtmosphereSun->SetActorRotation((-SecondMoonSlot.Dir).Rotation());
			if (ULightComponent* Light = SecondMoonAtmosphereSun->GetLightComponent())
			{
				Light->SetLightColor(FMath::Lerp(AmbSourceColor, SunColor, DayBlend * DayBlend));
			}
		}
		if (ULightComponent* Light = AtmosphereSun->GetLightComponent())
		{
			Light->SetLightColor(FMath::Lerp(AmbSourceColor, SunColor, DayBlend * DayBlend));
			if (UDirectionalLightComponent* D = Cast<UDirectionalLightComponent>(Light))
			{
				// The visible DISK belongs to the real sun only (#1437). Through dusk and night this
				// light points along the night-lifted sky vector and then the moonlight (#1468), so
				// a disc there is a second sun beside the moon; the disc fades out as the light's
				// direction leaves the client's sun by a few disc widths, and by day the two agree.
				// Sky scatter (color/intensity) is untouched -- only the visible disk fades. Gate on
				// bAcMoonsVisible (set by UpdateAcMoons, earlier in the same tick): if no real moon
				// actually drew -- invalid sky snapshot, missing material/corpus -- keep the disc as
				// the fallback rather than retire it into an empty night sky. The gate is the
				// smoothed MoonsVisibleBlend (#1477), so the disc fades over the crossfade when the
				// moons first draw instead of vanishing in a frame. ac.SunDiscNightScale floors it.
				//
				// Fade the disc's brightness, never its size: the engine draws the disc at the
				// light's illuminance over its solid angle, so a shrinking disc got hotter -- a third
				// of the size was nine times brighter, a hot dot beside the moon -- and at size 0 any
				// pixel past the disc test is infinitely bright.
				// No client sun direction is a zero sunlight vector -- authoritative night -- so the
				// light cannot be pointing at the real sun.
				float RealSun = 0.0f;
				if (RealToSun)
				{
					const float CosDeviation = FVector::DotProduct(ToSkyLight.GetSafeNormal(), RealToSun->GetSafeNormal());
					const float DeviationDeg = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(CosDeviation, -1.0f, 1.0f)));
					RealSun = 1.0f - FMath::SmoothStep(AcLightingMoon::AcSunBaseDiscAngleDeg,
						4.0f * AcLightingMoon::AcSunBaseDiscAngleDeg, DeviationDeg);
				}
				const float NightFloor = FMath::Clamp(AcLightingMoon::CVarSunDiscNightScale.GetValueOnGameThread(), 0.0f, 1.0f);
				const float DiscScale = AcLightingMoon::CVarMoonsEnable.GetValueOnGameThread() != 0
					? FMath::Lerp(1.0f, FMath::Max(NightFloor, RealSun), MoonsVisibleBlend)
					: 1.0f;
				if (!FMath::IsNearlyEqual(D->LightSourceAngle, AcLightingMoon::AcSunBaseDiscAngleDeg))
				{
					D->LightSourceAngle = AcLightingMoon::AcSunBaseDiscAngleDeg;
					D->MarkRenderStateDirty();
				}
				// A lightweight proxy update (no render-state rebuild), and a no-op when unchanged.
				D->SetAtmosphereSunDiskColorScale(FLinearColor(DiscScale, DiscScale, DiscScale, 1.0f));
			}
		}
	}
}

float UAcLightingController::UpdateDayNightSkyLevel(float DayBlend, float NightBlend, float PrimarySkyScale,
	bool bIndoors, const FAcWeatherLightingOverlay& WeatherOverlay)
{
	// Day/night visual-sky level: scale only the atmosphere sun by the
	// client's sun intensity so the sky dims toward dusk and goes dark at night. Without this
	// the atmosphere sun stayed at full lux and, following the moon overhead at night, lit a
	// bright daytime sky. The flat world ambient above is already time-scaled by acclient and
	// must not be multiplied by SunScale a second time.
	const float NightFloor = FMath::Clamp(CVarSkyNightFloor.GetValueOnGameThread(), 0.0f, 1.0f);
	// Physical atmosphere response is much brighter than AC's display-referred sky box
	// once the sky-only light is above the horizon. A quadratic fade preserves full day,
	// rolls off gently through dusk, and leaves the night floor faint but navigable.
	// Lightning adds OUTSIDE the SkyFactor product (AcLightingMath::SkyIntensityScale): inside
	// it, the night floor multiplied the whole flash away and a night strike lit nothing in
	// the sky (weather checklist 3a). Identical at full day; the flash now reads at any phase.
	// AC retains a nonzero sun scale at night. Use the same rebased anchors as the
	// moon lighting, or the sky remains at ~25% day instead of reaching NightFloor.
	const float SkyDayBlend = 1.0f - NightBlend;
	const float SkyFactor = AcLightingMath::SkyIntensityScale(SkyDayBlend, NightFloor,
		WeatherOverlay.CloudShadow, WeatherOverlay.LightningEnvelope);
	// The rebase darkened the clouds with the sky: they are lit only by these atmosphere
	// lights. Keep them at the pre-rebase (DayBlend) level, then apply the night dial.
	const float LegacySkyFactor = AcLightingMath::SkyIntensityScale(DayBlend, NightFloor,
		WeatherOverlay.CloudShadow, WeatherOverlay.LightningEnvelope);
	const float RawCloudScale = CVarNightCloudLuminanceScale.GetValueOnGameThread();
	const float NightCloudDial = AcLightingMath::NightCloudScale(NightBlend,
		FMath::IsFinite(RawCloudScale) ? RawCloudScale : 1.0f);
	const bool bSecondMoonActive = !bIndoors && SecondMoonSlot.Scale > KINDA_SMALL_NUMBER;
	ApplyCloudLuminanceScale(AcLightingMath::CloudLightCompensation(LegacySkyFactor, SkyFactor) * NightCloudDial,
		bSecondMoonActive);
	// The weather-free counterpart, restored by OnBridgeLost with the weather-free sky factor.
	LastDayNightCloudScale = AcLightingMath::CloudLightCompensation(
		AcLightingMath::SkyFactor(DayBlend, NightFloor), AcLightingMath::SkyFactor(SkyDayBlend, NightFloor)) *
		NightCloudDial;
	if (!bIndoors && SecondMoonAtmosphereSun)
	{
		// Second-moon sky light (#1468): the same lux x sky factor as the primary, scaled by the
		// smoothed second slot (score x ac.MoonSecondaryScale x elevation normalisation); 0
		// whenever the second moon is not lit.
		if (ULightComponent* L = SecondMoonAtmosphereSun->GetLightComponent())
		{
			L->SetIntensity(FMath::Max(0.0f, AcLightingRig::CVarSkyRigAtmosphereLux.GetValueOnGameThread()) *
				SkyFactor * SecondMoonSlot.Scale);
		}
	}
	// The primary sky light composes the night elevation normalisation (#1476) on top of the
	// weather-composed day/night factor; the change gate compares the composed value.
	const float AtmosphereScale = SkyFactor * PrimarySkyScale;
	if (!bIndoors && !FMath::IsNearlyEqual(AtmosphereScale, LastSkyFactor, 0.001f))
	{
		LastSkyFactor = AtmosphereScale;
		// The weather-free day/night factor, kept separately for OnBridgeLost: the baseline
		// restore must not bake a mid-flash or cloud-dimmed composed scale into the sky.
		LastDayNightSkyFactor = AcLightingMath::SkyFactor(SkyDayBlend, NightFloor) * PrimarySkyScale;
		if (AtmosphereSun)
		{
			if (ULightComponent* L = AtmosphereSun->GetLightComponent())
			{
				L->SetIntensity(FMath::Max(0.0f, AcLightingRig::CVarSkyRigAtmosphereLux.GetValueOnGameThread()) *
					AtmosphereScale);
			}
		}
	}
	return SkyFactor;
}

void UAcLightingController::ApplyCloudLuminanceScale(float Scale, bool bSecondMoonActive)
{
	const FLinearColor PrimaryLuminance(Scale, Scale, Scale, 1.0f);
	const FLinearColor SecondLuminance = bSecondMoonActive ? PrimaryLuminance : FLinearColor::Black;
	const auto ApplyScale = [](ADirectionalLight* SkyLight, const FLinearColor& TargetLuminance)
	{
		if (SkyLight)
		{
			// GetComponent() is editor-only (WITH_EDITORONLY_DATA); every build has GetLightComponent().
			UDirectionalLightComponent* Light = Cast<UDirectionalLightComponent>(SkyLight->GetLightComponent());
			if (Light && !Light->CloudScatteredLuminanceScale.Equals(TargetLuminance, 0.001f))
			{
				Light->CloudScatteredLuminanceScale = TargetLuminance;
				Light->MarkRenderStateDirty();
			}
		}
	};
	ApplyScale(AtmosphereSun.Get(), PrimaryLuminance);
	ApplyScale(SecondMoonAtmosphereSun.Get(), SecondLuminance);
}

void UAcLightingController::RestoreSunBaseline()
{
	if (LightingIndoors == 0)
	{
		for (const TObjectPtr<ADirectionalLight>& Sun : SunLights)
		{
			if (Sun)
			{
				if (ULightComponent* Light = Sun->GetLightComponent())
				{
					Light->SetLightColor(LastBaseSunColor);
					Light->SetIntensity(FMath::Max(0.0f, AcLightingRig::CVarSunLux.GetValueOnGameThread()) * LastBaseSunScale);
				}
			}
		}
		// Restore from the weather-FREE day/night factor: LastSkyFactor is the composed scale
		// (clouds + lightning), and a bridge loss mid-flash must not freeze the boost in.
		if (AtmosphereSun && LastDayNightSkyFactor >= 0.0f)
		{
			if (ULightComponent* Light = AtmosphereSun->GetLightComponent())
			{
				Light->SetIntensity(FMath::Max(0.0f, AcLightingRig::CVarSkyRigAtmosphereLux.GetValueOnGameThread()) *
					LastDayNightSkyFactor);
			}
		}
		ApplyCloudLuminanceScale(LastDayNightCloudScale, false);
	}
	if (CloudShadowMID)
	{
		CloudShadowMID->SetScalarParameterValue(TEXT("ShadowStrength"), 0.0f);
	}
}

void UAcLightingController::UpdateCloudShadows(const FVector& ToGroundLight, float MoonBlend, bool bIndoors)
{
	if (SunLights.IsEmpty())
	{
		return;
	}
	if (!CloudShadowMID && !bCloudShadowMaterialMissing)
	{
		UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr,
			TEXT("/Game/Mattekar/Rendition/Sky/M_AcCloudShadows.M_AcCloudShadows"));
		if (Base)
		{
			CloudShadowMID = UMaterialInstanceDynamic::Create(Base, this);
		}
		else
		{
			bCloudShadowMaterialMissing = true;
			UE_LOG(LogAcLighting, Warning,
				TEXT("AC lighting: M_AcCloudShadows missing, simulated cloud shadows disabled"));
		}
	}
	if (!CloudShadowMID)
	{
		return;
	}

	const UAcWeatherDomain* Weather = Subsystem ? Subsystem->GetDomain<UAcWeatherDomain>() : nullptr;
	const bool bEnabled = !bIndoors && Weather && CVarCloudShadows.GetValueOnGameThread() != 0;
	const FAcCloudFieldState* FieldPtr = bEnabled ? &Weather->GetCloudFieldState() : nullptr;
	const FVector SunDir = ToGroundLight.GetSafeNormal();
	const float UserScale = FMath::Clamp(CVarCloudShadowStrength.GetValueOnGameThread(), 0.0f, 1.0f);
	const float Strength = FieldPtr
		? AcLightingMath::CloudShadowStrength(
			static_cast<float>(SunDir.Z), MoonBlend, FieldPtr->AppliedCoverage, FieldPtr->bVisible, UserScale)
		: 0.0f;

	// Detach the light function completely whenever shadows are inactive (indoors, night, clear sky,
	// or Low EffectsQuality) so UE skips both the deferred and volumetric-fog light function passes (0 ms).
	if (Strength <= 0.001f)
	{
		if (bCloudShadowAttached)
		{
			for (const TObjectPtr<ADirectionalLight>& Sun : SunLights)
			{
				if (Sun)
				{
					if (ULightComponent* Light = Sun->GetLightComponent())
					{
						Light->SetLightFunctionMaterial(nullptr);
					}
				}
			}
			bCloudShadowAttached = false;
			LastAppliedCloudShadowFadeCm = -1.0f;
		}
		CloudShadowMID->SetScalarParameterValue(TEXT("ShadowStrength"), 0.0f);
		return;
	}

	const float FadeKm = FMath::Clamp(CVarCloudShadowFadeKm.GetValueOnGameThread(), 0.5f, 40.0f);
	const float FadeCm = FadeKm * 100000.0f;
	if (!bCloudShadowAttached || !FMath::IsNearlyEqual(FadeCm, LastAppliedCloudShadowFadeCm, 100.0f))
	{
		for (const TObjectPtr<ADirectionalLight>& Sun : SunLights)
		{
			if (Sun)
			{
				if (ULightComponent* Light = Sun->GetLightComponent())
				{
					if (!bCloudShadowAttached)
					{
						Light->SetLightFunctionMaterial(CloudShadowMID);
						Light->SetLightFunctionDisabledBrightness(1.0f);
					}
					Light->SetLightFunctionFadeDistance(FadeCm);
				}
			}
		}
		bCloudShadowAttached = true;
		LastAppliedCloudShadowFadeCm = FadeCm;
	}

	const FAcCloudFieldState& Field = *FieldPtr;
	const float MinTransmittance = FMath::Clamp(CVarCloudShadowMin.GetValueOnGameThread(), 0.05f, 1.0f);
	// Project shadows through the exact lower cloud deck base and thickness so every 3D sculpted
	// cloud lobe and sky gap casts a crisp, 1:1 matched shadow across all weather phases.
	const float ShadowBaseHeightCm = Field.LayerBottomKm * 100000.0f;
	const float ShadowThicknessCm = Field.LayerHeightKm * FMath::Clamp(Field.LowerTopFrac, 0.18f, 0.98f) * 100000.0f;

	CloudShadowMID->SetVectorParameterValue(TEXT("CloudTravel"),
		FLinearColor(Field.MacroTravelUV.X, Field.MacroTravelUV.Y, Field.MacroScaleCm, 0.0f));
	CloudShadowMID->SetVectorParameterValue(TEXT("SunDirection"),
		FLinearColor(SunDir.X, SunDir.Y, SunDir.Z, 0.0f));
	CloudShadowMID->SetVectorParameterValue(TEXT("WindDirection"),
		FLinearColor(Field.WindDir.X, Field.WindDir.Y, Field.DetailPhase, 0.0f));
	CloudShadowMID->SetScalarParameterValue(TEXT("Coverage"), Field.AppliedCoverage);
	CloudShadowMID->SetScalarParameterValue(TEXT("CloudType"), Field.CloudType);
	CloudShadowMID->SetScalarParameterValue(TEXT("AnvilStrength"), Field.AnvilStrength);
	CloudShadowMID->SetScalarParameterValue(TEXT("CloudShadowHeightCm"), ShadowBaseHeightCm);
	CloudShadowMID->SetScalarParameterValue(TEXT("CloudShadowThicknessCm"), ShadowThicknessCm);
	CloudShadowMID->SetScalarParameterValue(TEXT("ShadowStrength"), Strength);
	CloudShadowMID->SetScalarParameterValue(TEXT("ShadowMinTransmittance"), MinTransmittance);
	CloudShadowMID->SetScalarParameterValue(TEXT("CloudShadowFadeCm"), FadeCm);
	CloudShadowMID->SetScalarParameterValue(TEXT("CloudFastPath"),
		UAcWeatherDomain::IsCloudFastPathEnabled() ? 1.0f : 0.0f);
}
