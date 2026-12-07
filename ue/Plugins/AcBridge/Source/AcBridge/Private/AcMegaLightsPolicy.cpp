#include "AcMegaLightsPolicy.h"

#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"

static bool GAcMegaLightsActive = false;

AcMegaLightsPolicy::FAvailability AcMegaLightsPolicy::Query()
{
	FAvailability Availability;
	Availability.bHardwareRayTracing = IsRayTracingAllowed();
	Availability.DedicatedVideoMemoryBytes = GRHIGlobals.GpuInfo.DedicatedVideoMemory;
	return Availability;
}

bool AcMegaLightsPolicy::ShouldUse(int32 ShadowQuality, const FAvailability& Availability)
{
	return ShadowQuality >= MinShadowQuality
		&& Availability.bHardwareRayTracing
		&& Availability.DedicatedVideoMemoryBytes >= MinDedicatedVideoMemoryBytes;
}

void AcMegaLightsPolicy::Apply(bool bUse)
{
	GAcMegaLightsActive = bUse;
	if (!IsRayTracingAllowed())
	{
		return;
	}
	IConsoleVariable* RayTracingEnable = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.Enable"));
	if (!RayTracingEnable)
	{
		return;
	}
	const int32 Desired = bUse ? 1 : 0;
	if (RayTracingEnable->GetInt() != Desired)
	{
		// Recreates every component's render state; only when the decision changes.
		RayTracingEnable->Set(Desired, ECVF_SetByGameOverride);
		UE_LOG(LogAcBridge, Log, TEXT("[megalights] ray tracing %s; dungeons %s MegaLights"),
			bUse ? TEXT("on") : TEXT("off"), bUse ? TEXT("use") : TEXT("do not use"));
	}
}

bool AcMegaLightsPolicy::IsActive()
{
	// A higher-priority r.RayTracing.Enable (console, command line) can reject Apply's write;
	// MegaLights is only active while ray tracing actually is.
	return GAcMegaLightsActive && GIsRHIInitialized && IsRayTracingEnabled();
}
