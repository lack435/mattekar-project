#include "AcDepthOfField.h"

#include "Engine/Scene.h"
#include "HAL/IConsoleManager.h"
#include "Util/AcFrameMath.h"

static TAutoConsoleVariable<int32> CVarDepthOfField(TEXT("ac.DepthOfField"), 1,
	TEXT("Developer switch for the follow camera's depth of field (0 = off whatever the player setting)."));
// The distance blur reaches half strength past the full-detail ground (#4734): the window's edge ahead,
// (Radius + 0.5) landblocks (AcGroundWindow, the Land Distance setting), times the Post Processing
// quality's reach: 1 on Medium and High, 2 on Ultra (user-tuned live), at most 3 px. So the coarse far
// terrain (#4719) past the edge is always the softer part, and a longer window holds its sharpness
// farther. 0.2 km / 6 px read as a miniature (tilt-shift): blur that builds through the middle
// distance shrinks the world; the nearest edge, 1 km at Low, keeps it well past that. Low needs no
// row: the engine's Post Processing Low sets r.DepthOfFieldQuality 0, which turns depth of field off.
// The cvars override the derived values for tuning; -1 (default) follows them.
static TAutoConsoleVariable<float> CVarDofBlurRadius(TEXT("ac.DofBlurRadius"), -1.0f,
	TEXT("Largest distance blur, in pixels at 1920 wide, reached far beyond the half distance (0 = none).\n")
	TEXT("-1 (default) uses 3."));
static TAutoConsoleVariable<float> CVarDofBlurKm(TEXT("ac.DofBlurKm"), -1.0f,
	TEXT("Distance in km at which the distance blur reaches half of its largest radius.\n")
	TEXT("-1 (default) follows the Post Processing quality."));
static TAutoConsoleVariable<float> CVarDofFstop(TEXT("ac.DofFstop"), 4.0f,
	TEXT("Gameplay lens aperture focused on the player (at the follow FOV its blur is slight)."));
static TAutoConsoleVariable<float> CVarDofCinematicFstop(TEXT("ac.DofCinematicFstop"), 2.8f,
	TEXT("Cinematic-path lens aperture focused on the player (lower = shallower focus)."));

void AcDepthOfField::GetDistanceBlur(int32 PostProcessQuality, int32 GroundRadius, float& OutHalfDistanceKm,
	float& OutRadiusPixels)
{
	const float WindowEdgeKm = (FMath::Max(0, GroundRadius) + 0.5f) * AcUtil::AcLandblockMeters / 1000.0f;
	OutHalfDistanceKm = WindowEdgeKm * (PostProcessQuality >= 3 ? 2.0f : 1.0f);
	OutRadiusPixels = 3.0f;
	const float KmOverride = CVarDofBlurKm.GetValueOnGameThread();
	if (KmOverride >= 0.0f)
	{
		OutHalfDistanceKm = KmOverride;
	}
	const float RadiusOverride = CVarDofBlurRadius.GetValueOnGameThread();
	if (RadiusOverride >= 0.0f)
	{
		OutRadiusPixels = RadiusOverride;
	}
}

void AcDepthOfField::Apply(FPostProcessSettings& Settings, EAcDepthOfFieldShot Shot, float FocusDistanceCm,
	int32 PostProcessQuality, int32 GroundRadius)
{
	Settings.bOverride_DepthOfFieldFocalDistance = true;
	Settings.bOverride_DepthOfFieldDepthBlurRadius = true;
	Settings.bOverride_DepthOfFieldDepthBlurAmount = true;
	Settings.bOverride_DepthOfFieldFstop = true;
	if (Shot == EAcDepthOfFieldShot::Off || CVarDepthOfField.GetValueOnGameThread() == 0)
	{
		// The renderer runs depth of field only while a focal distance or a depth blur is set.
		Settings.DepthOfFieldFocalDistance = 0.0f;
		Settings.DepthOfFieldDepthBlurRadius = 0.0f;
		return;
	}
	Settings.DepthOfFieldFocalDistance = FMath::Max(0.0f, FocusDistanceCm);
	float HalfDistanceKm = 0.0f;
	float RadiusPixels = 0.0f;
	GetDistanceBlur(PostProcessQuality, GroundRadius, HalfDistanceKm, RadiusPixels);
	Settings.DepthOfFieldDepthBlurRadius = FMath::Max(0.0f, RadiusPixels);
	Settings.DepthOfFieldDepthBlurAmount = FMath::Max(0.01f, HalfDistanceKm);
	const float Fstop = Shot == EAcDepthOfFieldShot::Cinematic
		? CVarDofCinematicFstop.GetValueOnGameThread() : CVarDofFstop.GetValueOnGameThread();
	Settings.DepthOfFieldFstop = FMath::Max(0.5f, Fstop);
}

// The owners (one camera per PIE world) currently in the gameplay shot. The cvar is process-wide,
// so the hold lasts until the last of them lets go. Pointers are only compared, never dereferenced.
static TSet<const UObject*> SkyTranslucencyHolders;

void AcDepthOfField::ApplySkyTranslucency(const UObject& Owner, EAcDepthOfFieldShot Shot)
{
	const bool bWasHeld = SkyTranslucencyHolders.Num() > 0;
	if (Shot == EAcDepthOfFieldShot::Gameplay && CVarDepthOfField.GetValueOnGameThread() != 0)
	{
		SkyTranslucencyHolders.Add(&Owner);
	}
	else
	{
		SkyTranslucencyHolders.Remove(&Owner);
	}
	const bool bHeld = SkyTranslucencyHolders.Num() > 0;
	if (bHeld == bWasHeld)
	{
		return;
	}
	IConsoleVariable* AutoBeforeDof = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Translucency.AutoBeforeDOF"));
	if (!AutoBeforeDof)
	{
		return;
	}
	// The hold is its own SetByCode layer: a value typed at the console still wins, and Unset
	// drops only this layer, so the cvar returns to whatever value and priority it had before.
	if (bHeld)
	{
		AutoBeforeDof->Set(TEXT("-1"), ECVF_SetByCode);
	}
	else
	{
		AutoBeforeDof->Unset(ECVF_SetByCode);
	}
}
