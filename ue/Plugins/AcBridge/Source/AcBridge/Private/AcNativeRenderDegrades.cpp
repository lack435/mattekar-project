#include "AcNativeRenderDegrades.h"

#include "AcNativeOriginalViewFrame.h"
#include "AcRetailOptionsConfig.h"

AcParticleRenderPolicy AcNativeRenderDegrades::Resolve(TFunctionRef<FString(const TCHAR*)> Read)
{
	const bool bAutomatic = FAcRetailOptionsConfig::ParsePreferenceValue(Automatic, Read(Automatic)) != 0.0f;
	// Keep the rendering-client equilibrium used by Original View. Retail keeps its cached
	// nearby threshold when the effective bias switches to the manual preference.
	constexpr float SettledAdaptiveBias = 1.0f;
	constexpr float SettledParticleDistanceSquared = 625.0f;
	const float Bias = bAutomatic ? SettledAdaptiveBias :
		FAcRetailOptionsConfig::ParsePreferenceValue(Performance, Read(Performance));
	const float Offset = FAcRetailOptionsConfig::ParsePreferenceValue(Distance, Read(Distance));
	return {AC_PARTICLE_RENDER_POLICY_VALID, -1, Offset, Bias, SettledParticleDistanceSquared};
}

AcParticleRenderPolicy AcNativeRenderDegrades::ApplyOriginalViewMode(AcParticleRenderPolicy Policy,
	const FAcNativeOriginalViewFrame* OriginalView)
{
	if (OriginalView && OriginalView->bIncludeOriginalView && OriginalView->Viewer &&
		OriginalView->Viewer->View == EAcCameraView::Map)
	{
		Policy.flags |= AC_PARTICLE_RENDER_FORCE_HIGHEST;
	}
	return Policy;
}

AcParticleRenderPolicy FAcNativeRenderDegrades::GetPolicy(const UAcBridgeSubsystem* Subsystem)
{
	if (Preferences.Poll(Subsystem))
	{
		Policy = AcNativeRenderDegrades::Resolve([this](const TCHAR* Name)
		{
			return Preferences.Read(Name);
		});
	}
	return Policy;
}
