#include "AcBridgeSettings.h"

#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"

UAcBridgeSettings::UAcBridgeSettings()
{
	CategoryName = TEXT("Plugins");
}

// Explicit property->CVar table -- the single mapping between settings properties and the ac.*
// CVars, used by startup apply (all builds) and editor live-sync alike. Deliberately not the
// ConsoleVariable UPROPERTY metadata: see the class comment in the header.
void UAcBridgeSettings::ApplySettingsToCVars()
{
	const auto SetFloat = [](const TCHAR* Name, float Value)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			CVar->Set(Value, ECVF_SetByProjectSetting);
		}
		else
		{
			UE_LOG(LogAcBridge, Warning, TEXT("AcBridgeSettings: console variable %s not found"), Name);
		}
	};
	const auto SetInt = [](const TCHAR* Name, int32 Value)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(Name))
		{
			CVar->Set(Value, ECVF_SetByProjectSetting);
		}
		else
		{
			UE_LOG(LogAcBridge, Warning, TEXT("AcBridgeSettings: console variable %s not found"), Name);
		}
	};

	SetFloat(TEXT("ac.ExposureEV"), ExposureEV);
	SetFloat(TEXT("ac.BloomIntensity"), BloomIntensity);
	SetInt(TEXT("ac.CameraShoulder"), CameraShoulder);
	SetFloat(TEXT("ac.CameraFadeStartCm"), CameraFadeStartCm);
	SetFloat(TEXT("ac.CameraFadeEndCm"), CameraFadeEndCm);
	SetFloat(TEXT("ac.CameraFadeMax"), CameraFadeMax);
	SetFloat(TEXT("ac.SunLux"), SunLux);
	SetFloat(TEXT("ac.WorldAmbientScale"), WorldAmbientScale);
	SetFloat(TEXT("ac.SkyDayScale"), SkyDayScale);
	SetFloat(TEXT("ac.SkyNightFloor"), SkyNightFloor);
	SetFloat(TEXT("ac.SkyNightElevationDeg"), SkyNightElevationDeg);
	SetFloat(TEXT("ac.AerialPerspectiveScale"), AerialPerspectiveScale);
	SetFloat(TEXT("ac.SkyRigAtmosphereLux"), SkyRigAtmosphereLux);
	SetFloat(TEXT("ac.LightIntensityScale"), LightIntensityScale);
	SetFloat(TEXT("ac.LightRadiusScale"), LightRadiusScale);
	SetFloat(TEXT("ac.LightFalloffExponent"), LightFalloffExponent);
	SetInt(TEXT("ac.Clouds"), bClouds ? 1 : 0);
	SetFloat(TEXT("ac.CloudCoverage"), CloudCoverage);
	SetFloat(TEXT("ac.ParticleAdditiveBoost"), ParticleAdditiveBoost);
	SetFloat(TEXT("ac.ParticleCullDistanceM"), ParticleCullDistanceM);
	SetInt(TEXT("ac.DumpParticles"), bDumpParticles ? 1 : 0);
	SetFloat(TEXT("ac.mirror.LocInterpSpeed"), MirrorLocInterpSpeed);
	SetFloat(TEXT("ac.mirror.RotInterpSpeed"), MirrorRotInterpSpeed);
	SetFloat(TEXT("ac.mirror.SnapStepCm"), MirrorSnapStepCm);
	SetFloat(TEXT("ac.mirror.CharacterInterpDelayMs"), MirrorCharacterInterpDelayMs);
	SetFloat(TEXT("ac.ShadowRebaseThresholdM"), ShadowRebaseThresholdM);
	SetFloat(TEXT("ac.MarkerSizeCm"), MarkerSizeCm);
	SetInt(TEXT("ac.Portal.Enable"), bPortalEnable ? 1 : 0);
	SetFloat(TEXT("ac.Portal.Dist"), PortalDist);
	SetFloat(TEXT("ac.Portal.OffsetY"), PortalOffsetY);
	SetFloat(TEXT("ac.Portal.OffsetZ"), PortalOffsetZ);
	SetFloat(TEXT("ac.Portal.Scale"), PortalScale);
	SetFloat(TEXT("ac.Portal.Fov"), PortalFov);
	SetFloat(TEXT("ac.Portal.YawDeg"), PortalYawDeg);
	SetFloat(TEXT("ac.Portal.PitchDeg"), PortalPitchDeg);
	SetFloat(TEXT("ac.Portal.RollDeg"), PortalRollDeg);
	SetFloat(TEXT("ac.Portal.RollRate"), PortalRollRate);
	SetFloat(TEXT("ac.Portal.OrbitRate"), PortalOrbitRate);
	SetFloat(TEXT("ac.Portal.OrbitRadius"), PortalOrbitRadius);
	SetFloat(TEXT("ac.Portal.WobbleA1"), PortalWobbleA1);
	SetFloat(TEXT("ac.Portal.WobbleF1"), PortalWobbleF1);
	SetFloat(TEXT("ac.Portal.WobbleA2"), PortalWobbleA2);
	SetFloat(TEXT("ac.Portal.WobbleF2"), PortalWobbleF2);
	SetFloat(TEXT("ac.Portal.RevealSeconds"), PortalRevealSeconds);
	SetFloat(TEXT("ac.Portal.WarpStrength"), PortalWarpStrength);
	SetFloat(TEXT("ac.Portal.RevealCollapseAt"), PortalRevealCollapseAt);
	SetFloat(TEXT("ac.Portal.ParticleDist"), PortalParticleDist);
	SetFloat(TEXT("ac.Portal.ParticleSpread"), PortalParticleSpread);
	SetFloat(TEXT("ac.Portal.ParticleScale"), PortalParticleScale);
	SetFloat(TEXT("ac.Portal.ParticleBoost"), PortalParticleBoost);
	SetFloat(TEXT("ac.Portal.ParticleSpeed"), PortalParticleSpeed);
}

void UAcBridgeSettings::PostInitProperties()
{
	Super::PostInitProperties();

	// The CDO is constructed (config already loaded onto it) after the module's static
	// TAutoConsoleVariables registered, so this is the earliest safe point to push the
	// baked values onto the CVars -- and it runs in packaged games, not just the editor.
	if (IsTemplate())
	{
		ApplySettingsToCVars();
	}
}

#if WITH_EDITOR
void UAcBridgeSettings::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Live-sync onto the CVars so Project Settings tuning takes effect immediately, like
	// typing it in the console. Re-pushing the whole table is cheap and reuses the one mapping.
	if (PropertyChangedEvent.Property)
	{
		ApplySettingsToCVars();
	}
}
#endif
