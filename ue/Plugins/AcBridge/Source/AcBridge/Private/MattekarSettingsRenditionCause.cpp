#include "MattekarSettingsRenditionCause.h"

namespace
{
	bool GraphicsQualityChanged(
		const FMattekarEngineSettingsValues& Previous,
		const FMattekarEngineSettingsValues& Desired)
	{
		return Previous.ViewDistanceQuality != Desired.ViewDistanceQuality ||
			Previous.AntiAliasingQuality != Desired.AntiAliasingQuality ||
			Previous.ShadowQuality != Desired.ShadowQuality ||
			Previous.GlobalIlluminationQuality != Desired.GlobalIlluminationQuality ||
			Previous.ReflectionQuality != Desired.ReflectionQuality ||
			Previous.PostProcessQuality != Desired.PostProcessQuality ||
			Previous.TextureQuality != Desired.TextureQuality ||
			Previous.EffectsQuality != Desired.EffectsQuality ||
			Previous.FoliageQuality != Desired.FoliageQuality ||
			Previous.ShadingQuality != Desired.ShadingQuality ||
			Previous.LandscapeQuality != Desired.LandscapeQuality;
	}
}

EMattekarRenditionCause AcClassifyRenditionCause(
	const FMattekarLocalSettingsValues& PreviousLocal,
	const FMattekarLocalSettingsValues& DesiredLocal,
	const FMattekarEngineSettingsValues& PreviousEngine,
	const FMattekarEngineSettingsValues& DesiredEngine)
{
	EMattekarRenditionCause Cause = EMattekarRenditionCause::None;
	if (!(PreviousLocal.Renditions == DesiredLocal.Renditions))
	{
		Cause |= EMattekarRenditionCause::Rendition;
	}
	if (PreviousLocal.WeatherQuality != DesiredLocal.WeatherQuality ||
		PreviousLocal.bSurfaceDetailEnabled != DesiredLocal.bSurfaceDetailEnabled ||
		PreviousLocal.BiomeDressingQuality != DesiredLocal.BiomeDressingQuality ||
		PreviousLocal.WaterQuality != DesiredLocal.WaterQuality ||
		GraphicsQualityChanged(PreviousEngine, DesiredEngine))
	{
		Cause |= EMattekarRenditionCause::Quality;
	}
	// Existing typed owners still apply these values, while the rendition
	// coordinator receives their combined accessibility cause in the one
	// post-save presentation generation required by ADR 0028.
	if (PreviousLocal.bReduceEnvironmentalMotion != DesiredLocal.bReduceEnvironmentalMotion ||
		PreviousLocal.bReduceLightningFlashes != DesiredLocal.bReduceLightningFlashes ||
		PreviousLocal.bHighContrastUi != DesiredLocal.bHighContrastUi ||
		PreviousLocal.TextScale != DesiredLocal.TextScale ||
		PreviousLocal.CursorSizePercent != DesiredLocal.CursorSizePercent ||
		PreviousLocal.bMonoDownmix != DesiredLocal.bMonoDownmix ||
		PreviousLocal.bReducedDynamics != DesiredLocal.bReducedDynamics)
	{
		Cause |= EMattekarRenditionCause::Accessibility;
	}
	return Cause;
}
