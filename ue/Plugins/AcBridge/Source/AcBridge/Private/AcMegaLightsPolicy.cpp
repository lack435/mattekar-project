#include "AcMegaLightsPolicy.h"

#include "AcBridgeLog.h"
#include "HAL/IConsoleManager.h"
#include "RHIGlobals.h"
#include "RenderUtils.h"
#include "Util/AcRendererPipelines.h"

static bool GAcMegaLightsActive = false;
static bool GAcHardDungeonLocalShadowsApplied = false;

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

bool AcMegaLightsPolicy::ShouldPreparePipelines(bool bInDungeon, bool bPlaceOnTheWay)
{
	return bInDungeon || !bPlaceOnTheWay;
}

void AcMegaLightsPolicy::PreparePipelines(bool bInDungeon, bool bPlaceOnTheWay)
{
	static bool bAsked = false;
	if (!bAsked && ShouldPreparePipelines(bInDungeon, bPlaceOnTheWay) && IsActive())
	{
		bAsked = true;
		AcRendererPipelines::PutMegaLightsFirst();
	}
}

bool AcMegaLightsPolicy::ShouldUseHardDungeonLocalShadows(int32 ShadowQuality, bool bInDungeon, bool bMegaLightsActive)
{
	return bInDungeon && !bMegaLightsActive && ShadowQuality >= 1 && ShadowQuality <= 2;
}

void AcMegaLightsPolicy::ApplyDungeonLocalShadows(bool bUseHardLocalShadows)
{
	IConsoleVariable* RayCountLocal = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.SMRT.RayCountLocal"));
	if (!RayCountLocal)
	{
		return;
	}
	if (bUseHardLocalShadows)
	{
		if (!GAcHardDungeonLocalShadowsApplied)
		{
			RayCountLocal->Set(0, ECVF_SetByGameOverride);
			GAcHardDungeonLocalShadowsApplied = true;
		}
	}
	else if (GAcHardDungeonLocalShadowsApplied)
	{
		RayCountLocal->Unset(ECVF_SetByGameOverride);
		GAcHardDungeonLocalShadowsApplied = false;
	}
}

void AcMegaLightsPolicy::SyncDungeonLocalShadows(bool bInDungeon)
{
	static const TConsoleVariableData<int32>* ShadowQuality =
		IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("sg.ShadowQuality"));
	const int32 Tier = ShadowQuality ? ShadowQuality->GetValueOnGameThread() : 0;
	ApplyDungeonLocalShadows(ShouldUseHardDungeonLocalShadows(Tier, bInDungeon, IsActive()));
}
