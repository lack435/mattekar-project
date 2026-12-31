// ============================================================================
// World lighting: god rays (split out of AcLightingController.cpp for the source-hygiene ceiling).
// UpdateLightShafts runs per tick after UpdateAcSun has placed the suns. Two effects:
//   - Volumetric: the volumetric fog's in-scatter comes from the SHADOWED geometry sun, so the
//     shadows of trees and roofs cut shafts through it; the atmosphere sun casts no shadow, so
//     its unshadowed in-scatter would fill every shaft back in, and it is turned down. The fog
//     medium itself (density, forward scattering) belongs to the weather domain.
//   - Sun rays: M_AcSunRays, a post-process blendable on the scene-wide grade volume, marches
//     each pixel toward the visible sun disc gathering bright sky, so rays stream past clouds,
//     trees and roofs. It runs after TSR, on the stable image.
//
// The engine's screen-space light-shaft bloom is deliberately NOT used. At its default half
// resolution its sun position and its blur disagree about texture coordinates and it draws a
// blocky, offset rectangle; at full resolution it works but runs on the jittered pre-TSR image
// and shimmers every frame.
// ============================================================================

#include "AcLightingController.h"

#include "Engine/DirectionalLight.h"
#include "Engine/PostProcessVolume.h"
#include "Components/LightComponent.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

#include "AcBridgeLog.h"

static TAutoConsoleVariable<float> CVarGodRayScatter(TEXT("ac.GodRayScatter"), 1.0f,
	TEXT("Volumetric fog in-scatter from the shadowed geometry sun (the volumetric god rays; 1 = engine default)."));
static TAutoConsoleVariable<float> CVarGodRayAtmosphereScatter(TEXT("ac.GodRayAtmosphereScatter"), 0.0f,
	TEXT("Volumetric fog in-scatter from the unshadowed atmosphere sun. It fills shadow shafts back in,\n")
	TEXT("so 0 (default) leaves the fog lit by the shadowed sun only; 1 = the engine default."));
static TAutoConsoleVariable<float> CVarSunRays(TEXT("ac.SunRays"), 0.4f,
	TEXT("Strength of the sun rays streaming past clouds, trees and roofs (M_AcSunRays), as a fraction\n")
	TEXT("of the open sky's brightness around the sun; fades out toward night and indoors. 0 = off\n")
	TEXT("(the pass is skipped)."));
static TAutoConsoleVariable<float> CVarSunRayThreshold(TEXT("ac.SunRayThreshold"), 0.5f,
	TEXT("Fraction (0..1) of the open sky's brightness around the sun below which a sky pixel feeds\n")
	TEXT("no rays; higher = only the brightest sky (bright cloud edges, the sky by the disc)."));
static TAutoConsoleVariable<float> CVarSunRayLength(TEXT("ac.SunRayLength"), 1.0f,
	TEXT("Fraction (0..1) of the way to the sun each pixel gathers rays from; shorter = shorter rays."));
static TAutoConsoleVariable<float> CVarSunRaySource(TEXT("ac.SunRaySource"), 0.3f,
	TEXT("Radius (fraction of screen height) of the bright sky around the sun that feeds the rays;\n")
	TEXT("smaller = only gaps right in front of the sun cast rays, larger = more of the sky does."));
static TAutoConsoleVariable<float> CVarSunRayContrast(TEXT("ac.SunRayContrast"), 1.0f,
	TEXT("Exponent on the gathered rays; above 1 darkens the gaps between shafts, below 1 softens them."));

static const TCHAR* const SunRaysMaterialPath = TEXT("/Game/Mattekar/Rendition/Sky/M_AcSunRays.M_AcSunRays");

void UAcLightingController::UpdateLightShafts()
{
	// Scatter intensity is a lightweight color/brightness update (no render-state dirty), and the
	// setter already skips an unchanged value, so writing it every tick is free.
	if (AtmosphereSun)
	{
		if (ULightComponent* Light = AtmosphereSun->GetLightComponent())
		{
			Light->SetVolumetricScatteringIntensity(
				FMath::Max(0.0f, CVarGodRayAtmosphereScatter.GetValueOnGameThread()));
		}
	}
	const float GodRayScatter = FMath::Max(0.0f, CVarGodRayScatter.GetValueOnGameThread());
	for (const TObjectPtr<ADirectionalLight>& Sun : SunLights)
	{
		if (Sun)
		{
			if (ULightComponent* Light = Sun->GetLightComponent())
			{
				Light->SetVolumetricScatteringIntensity(GodRayScatter);
			}
		}
	}
	UpdateSunRays();
}

void UAcLightingController::UpdateSunRays()
{
	if (!ExposureGradeVolume || !AtmosphereSun)
	{
		return;
	}
	if (!SunRaysMaterial && !bSunRaysMaterialMissing)
	{
		UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, SunRaysMaterialPath);
		if (!Parent)
		{
			bSunRaysMaterialMissing = true;
			UE_LOG(LogAcLighting, Warning, TEXT("AC lighting: %s is missing; no sun rays"), SunRaysMaterialPath);
			return;
		}
		SunRaysMaterial = UMaterialInstanceDynamic::Create(Parent, this);
		ExposureGradeVolume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(0.0f, SunRaysMaterial));
	}
	if (!SunRaysMaterial)
	{
		return;
	}
	// The rays come from where the eye sees the sun's disc, and at dusk they fade with it.
	// Indoors (a dungeon shows no sky) the pass is skipped.
	// A zero ray length gathers nothing, so it switches the pass off like a zero strength.
	const float Day = FMath::Clamp(1.0f - GetNightBlend(), 0.0f, 1.0f);
	const float Length = FMath::Clamp(CVarSunRayLength.GetValueOnGameThread(), 0.0f, 1.0f);
	const float Strength = LightingIndoors == 1 || Length <= 0.0f ? 0.0f
		: FMath::Max(0.0f, CVarSunRays.GetValueOnGameThread()) * Day * Day *
			FMath::Min(1.0f, SkyBodyLights.Primary.Level) * // a light at a new place fades in (#10458)
			VisibleSunDisc;
	SetSunRaysEnabled(Strength > 0.0f);
	if (Strength <= 0.0f)
	{
		return;
	}
	const FVector ToSun = SkyBodyLights.bDiscApart ? SkyBodyLights.DiscDir : -AtmosphereSun->GetActorForwardVector();
	SunRaysMaterial->SetVectorParameterValue(TEXT("SunDirection"), FLinearColor(ToSun.X, ToSun.Y, ToSun.Z, 0.0f));
	if (const ULightComponent* Light = AtmosphereSun->GetLightComponent())
	{
		SunRaysMaterial->SetVectorParameterValue(TEXT("Tint"), Light->GetLightColor());
	}
	SunRaysMaterial->SetScalarParameterValue(TEXT("Strength"), Strength);
	SunRaysMaterial->SetScalarParameterValue(TEXT("Threshold"),
		FMath::Clamp(CVarSunRayThreshold.GetValueOnGameThread(), 0.0f, 1.0f));
	SunRaysMaterial->SetScalarParameterValue(TEXT("Length"), Length);
	SunRaysMaterial->SetScalarParameterValue(TEXT("SourceRadius"),
		FMath::Max(0.01f, CVarSunRaySource.GetValueOnGameThread()));
	SunRaysMaterial->SetScalarParameterValue(TEXT("Contrast"),
		FMath::Clamp(CVarSunRayContrast.GetValueOnGameThread(), 0.25f, 8.0f));
}

void UAcLightingController::SetSunRaysEnabled(bool bEnabled)
{
	if (!ExposureGradeVolume || !SunRaysMaterial)
	{
		return;
	}
	for (FWeightedBlendable& Blendable : ExposureGradeVolume->Settings.WeightedBlendables.Array)
	{
		if (Blendable.Object == SunRaysMaterial)
		{
			// Weight 0 drops the material from the view entirely: no pass, no cost.
			Blendable.Weight = bEnabled ? 1.0f : 0.0f;
		}
	}
}
