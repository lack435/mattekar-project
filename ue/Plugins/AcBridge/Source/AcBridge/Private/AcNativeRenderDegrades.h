#pragma once

#include "AcRetailUserPreferences.h"
#include "Containers/UnrealString.h"
#include "Templates/Function.h"
#include "ac_bridge_protocol.h"

class UAcBridgeSubsystem;
struct FAcNativeOriginalViewFrame;

namespace AcNativeRenderDegrades
{
	inline constexpr const TCHAR* Automatic = TEXT("Render.AutomaticDegrades");
	inline constexpr const TCHAR* Performance = TEXT("Render.GraphicsPerformance");
	inline constexpr const TCHAR* Distance = TEXT("Render.DegradeDistance");

	AcParticleRenderPolicy Resolve(TFunctionRef<FString(const TCHAR*)> Read);
	AcParticleRenderPolicy ApplyOriginalViewMode(AcParticleRenderPolicy Policy,
		const FAcNativeOriginalViewFrame* OriginalView);
}

/** Client-local Config preferences for the native in-world frame, including the active draft. */
class FAcNativeRenderDegrades final
{
public:
	AcParticleRenderPolicy GetPolicy(const UAcBridgeSubsystem* Subsystem);

private:
	FAcRetailPreferenceReader Preferences;
	AcParticleRenderPolicy Policy{};
};
