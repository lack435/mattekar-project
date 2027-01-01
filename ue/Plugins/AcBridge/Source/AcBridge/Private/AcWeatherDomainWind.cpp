#include "AcWeatherDomain.h"
#include "AcWeatherDomainInternal.h"
#include "AcSnowWeather.ush"

#include "AcBridgeLog.h"
#include "AcAssetLibrary.h"
#include "AcFrameContext.h"
#include "Engine/World.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Util/AcWeatherMath.h"
#include "HAL/IConsoleManager.h"

static TAutoConsoleVariable<float> CVarWindHeading(TEXT("ac.weather.ForceWindHeading"), -1.0f,
	TEXT("Wind travel heading in UE world XY: 0 = +X, 90 = +Y; -1 = authored 35 degrees. Not a meteorological FROM bearing."));
static TAutoConsoleVariable<float> CVarWindStrength(TEXT("ac.weather.ForceWindStrength"), -1.0f,
	TEXT("Normalized presentation wind strength: -1 = weather profile, 0 = still, 0.35 = light breeze, 0.9 = windy day, 1 = heavy storm. Not metres/sec."));
static TAutoConsoleVariable<float> CVarDungeonWindStrength(TEXT("ac.weather.DungeonWindStrength"), 0.3f,
	TEXT("Normalized breeze strength in enclosed cells, which wanders a sixth either side of this. 0 = still air. The ForceWind overrides still win."));
static TAutoConsoleVariable<int32> CVarDebugWind(TEXT("ac.weather.DebugWind"), 0,
	TEXT("Log resolved wind travel direction and normalized strength once per second."));

namespace AcWeatherDomainInternal
{
	TAutoConsoleVariable<float> CVarCalmCloudSpeed(TEXT("ac.weather.CalmCloudSpeed"), 73.5f,
		TEXT("Cloud and cloud shadow speed in calm weather, in m/s (24.5 to 115). A full storm stays at\n")
		TEXT("200 m/s, with one smooth curve between; ac.weather.ForceWindStrength 0 still stops the clouds."));
}

static FVector2D MakeWindVector(float HeadingDegrees, float Strength)
{
	const float Radians = FMath::DegreesToRadians(HeadingDegrees);
	return FVector2D(FMath::Cos(Radians) * Strength, FMath::Sin(Radians) * Strength);
}

// Exponential interpolation is frame-rate independent; reversal passes through calm.
static void ChaseWind(FVector2D& Wind, const FVector2D& Target, float TransitionSeconds, float Dt)
{
	const float Alpha = FMath::IsFinite(Dt) && Dt > 0.0f
		? 1.0f - FMath::Exp(-Dt / TransitionSeconds) : 0.0f;
	Wind += (Target - Wind) * Alpha;
}

void UAcWeatherDomain::UpdateWind(const FAcFrameContextV2& Ctx, const FAcWeatherProfile& Profile, bool bEnabled,
	bool bBreezeAllowed, bool bCloudWindAllowed, float Dt)
{
	// An enclosed cell has its own air: no storm reaches it and no exterior calm stills it.
	const bool bDungeonBreeze = bBreezeAllowed && Ctx.WorldPresentation().bEnclosedInteriorKnown;
	// The resolved precipitation family owns the weather's wind character for the whole
	// scene. Read last frame's family here; precipitation uses this frame's wind.
	const float SnowTarget = bPlayerRegionSnowClimate ||
		CurrentPrecipitation == EAcEnvironmentPrecipitationFamilyV1::Snow ? 1.0f : 0.0f;
	CurrentSnowWindBlend = bEnabled
		? FMath::FInterpTo(CurrentSnowWindBlend, SnowTarget, Dt, 1.0f / 3.0f) : 0.0f;
	// The breeze has no snow character, though the weather outside keeps its own.
	DungeonBreezeBlend = FMath::FInterpTo(DungeonBreezeBlend, bDungeonBreeze ? 1.0f : 0.0f, Dt, 1.0f / 3.0f);
	if (Ctx.World && Assets && Assets->BiomeMotionMPC)
	{
		if (auto* Instance = Ctx.World->GetParameterCollectionInstance(Assets->BiomeMotionMPC))
		{
			Instance->SetScalarParameterValue(TEXT("SnowWindBlend"), CurrentSnowWindBlend * (1.0f - DungeonBreezeBlend));
		}
	}
	if (!bEnabled)
	{
		WeatherWind = FVector2D::ZeroVector;
		if (!bDungeonBreeze)
		{
			SurfaceWind = FVector2D::ZeroVector;
		}
	}
	if (!bCloudWindAllowed)
	{
		CloudWind = FVector2D::ZeroVector;
	}
	if (!bEnabled && !bDungeonBreeze && !bCloudWindAllowed)
	{
		return;
	}
	// Explicit presentation mapping: retail sky UV velocities are not geographic wind.
	// Keep one prevailing direction while the client-selected profile changes its force.
	const float Rain = FMath::IsFinite(Profile.RainIntensity)
		? FMath::Clamp(Profile.RainIntensity, 0.0f, 1.0f) : 0.0f;
	const float ForcedStrength = CVarWindStrength.GetValueOnGameThread();
	const bool bForcedStrength = FMath::IsFinite(ForcedStrength) && ForcedStrength >= 0.0f;
	const float EffectiveForcedStrength = bForcedStrength ? ForcedStrength : -1.0f;
	const AcWeatherMath::FWindStrengths Strengths = AcWeatherMath::ResolveGatedWindStrengths(
		bEnabled, bCloudWindAllowed, Rain, Profile.bStormCapable,
		AcSnowWindStrength(SurfaceSnowIntensity), CurrentSnowWindBlend,
		ClimateWindStrength, EffectiveForcedStrength);
	float Strength = Strengths.Weather;
	const float ForcedHeading = CVarWindHeading.GetValueOnGameThread();
	const bool bForcedHeading = FMath::IsFinite(ForcedHeading) && ForcedHeading >= 0.0f;
	float Heading = bForcedHeading ? FMath::Fmod(ForcedHeading, 360.0f) : 35.0f;
	// Let weather wind subside over several gusts. The old three-second decay left
	// the 0.9..1 storm band in half a second, making clearing look like a motion cut.
	// Keep diagnostic overrides and direction reversals responsive.
	const FVector2D WeatherTarget = MakeWindVector(Heading, Strength);
	const FVector2D CloudTarget = MakeWindVector(Heading, Strengths.Cloud);
	if (bEnabled)
	{
		ChaseWind(WeatherWind, WeatherTarget, AcWeatherMath::WindTransitionSeconds(EffectiveForcedStrength, Strength,
			WeatherWind.Size(), FVector2D::DotProduct(WeatherTarget, WeatherWind)), Dt);
	}
	if (bCloudWindAllowed)
	{
		ChaseWind(CloudWind, CloudTarget, AcWeatherMath::WindTransitionSeconds(EffectiveForcedStrength, Strengths.Cloud,
			CloudWind.Size(), FVector2D::DotProduct(CloudTarget, CloudWind)), Dt);
	}
	if (bDungeonBreeze)
	{
		const float BreezeCentre = CVarDungeonWindStrength.GetValueOnGameThread();
		const AcWeatherMath::FDungeonBreeze Breeze = AcWeatherMath::DungeonBreeze(WeatherClock,
			FMath::IsFinite(BreezeCentre) ? FMath::Clamp(BreezeCentre, 0.0f, 1.0f) : 0.0f);
		if (!bForcedStrength) { Strength = Breeze.Strength; }
		if (!bForcedHeading) { Heading = Breeze.HeadingDegrees; }
		ChaseWind(SurfaceWind, MakeWindVector(Heading, Strength), AcWeatherMath::DungeonBreezeResponseSeconds, Dt);
	}
	else if (bEnabled)
	{
		ChaseWind(SurfaceWind, WeatherTarget, AcWeatherMath::WindTransitionSeconds(EffectiveForcedStrength, Strength,
			SurfaceWind.Size(), FVector2D::DotProduct(WeatherTarget, SurfaceWind)), Dt);
	}
	if (Ctx.World && SurfaceWind.Size() >= 0.0001)
	{
		const FVector2D Direction = SurfaceWind.GetSafeNormal();
		const FVector Anchor = Ctx.PresentationFrame().PlayerUeLocation + FVector(Ctx.World->OriginLocation);
		if (!PreviousWindDirection.IsNearlyZero())
		{
			WindPhaseOffset.X += AcWeatherMath::WindPhaseCorrection(Anchor.X, Anchor.Y,
				PreviousWindDirection.X, PreviousWindDirection.Y, Direction.X, Direction.Y);
			WindPhaseOffset.Y += AcWeatherMath::WindPhaseCorrection(Anchor.X, Anchor.Y,
				-PreviousWindDirection.Y, PreviousWindDirection.X, -Direction.Y, Direction.X);
		}
		PreviousWindDirection = Direction;
		if (Assets && Assets->BiomeMotionMPC)
		{
			if (UMaterialParameterCollectionInstance* Instance = Ctx.World->GetParameterCollectionInstance(Assets->BiomeMotionMPC))
			{
				Instance->SetVectorParameterValue(TEXT("WindPhaseOffset"),
					FLinearColor(WindPhaseOffset.X, WindPhaseOffset.Y, 0, 0));
			}
		}
	}
	if (CVarDebugWind.GetValueOnGameThread() != 0 &&
		FMath::FloorToInt(WeatherClock) != FMath::FloorToInt(WeatherClock - FMath::Max(Dt, 0.0f)))
	{
		UE_LOG(LogAcWeather, Display, TEXT("AC wind: toward XY %.3f %.3f strength %.3f target %.3f heading %.1f dungeon %d weather %.3f cloud %.3f"),
			SurfaceWind.X, SurfaceWind.Y, SurfaceWind.Size(), Strength, Heading, bDungeonBreeze ? 1 : 0, WeatherWind.Size(), CloudWind.Size());
	}
}
