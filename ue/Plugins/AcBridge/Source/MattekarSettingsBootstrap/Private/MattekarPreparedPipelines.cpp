#include "MattekarPreparedPipelines.h"

#include "AcInstallRelease.h"
#include "CoreGlobals.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/DelayedAutoRegister.h"
#include "RHI.h"
#include "RHIStats.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarPreparedPipelines, Log, All);

namespace MattekarPreparedPipelines
{
	const TCHAR* Decide(bool bSetByPlayer, uint32 VendorId, int64 DedicatedVideoMemory, const FString& Channel, bool& bOutTurnOn)
	{
		bOutTurnOn = false;
		if (bSetByPlayer)
		{
			return TEXT("the player's own setting");
		}
		if (VendorId != static_cast<uint32>(EGpuVendorId::Amd))
		{
			return TEXT("not an AMD card");
		}
		if (!Channel.Equals(TEXT("test"), ESearchCase::CaseSensitive))
		{
			return TEXT("AMD card, but not a test build");
		}
		if (DedicatedVideoMemory <= int64{8} * 1024 * 1024 * 1024)
		{
			return TEXT("AMD card in a test build, but with 8 GB of video memory or less");
		}
		bOutTurnOn = true;
		return TEXT("AMD card with more than 8 GB of video memory in a test build");
	}
}

// The RHI has chosen its card and registered the switch, and no material has asked for a pipeline yet. The engine reads
// the switch each time it lets go of a prepared pipeline, so nothing prepared from here on is dropped. The editor keeps
// the pipelines of loaded materials by itself (r.PSOPrecaching.Editor).
static void KeepPreparedPipelines()
{
	if (GIsEditor || GUsingNullRHI)
	{
		return;
	}
	IConsoleVariable* KeepLowLevel = IConsoleManager::Get().FindConsoleVariable(TEXT("D3D12.PSOPrecache.KeepLowLevel"));
	if (!KeepLowLevel)
	{
		return;
	}
	FTextureMemoryStats Memory;
	RHIGetTextureMemoryStats(Memory);
	const TOptional<FAcInstallRelease> Release = AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor);
	const FString Channel = Release.IsSet() ? Release->Channel : FString();
	const bool bSetByPlayer = (KeepLowLevel->GetFlags() & ECVF_SetByMask) != ECVF_SetByConstructor;
	bool bTurnOn = false;
	const TCHAR* Reason = MattekarPreparedPipelines::Decide(
		bSetByPlayer, GRHIVendorId, Memory.DedicatedVideoMemory, Channel, bTurnOn);
	if (bTurnOn)
	{
		KeepLowLevel->Set(TEXT("1"), ECVF_SetByProjectSetting);
	}
	UE_LOG(LogMattekarPreparedPipelines, Log, TEXT("Keeping prepared pipelines in memory: %s (%s; %lld MB of video memory) (#10366)"),
		KeepLowLevel->GetBool() ? TEXT("on") : TEXT("off"), Reason, Memory.DedicatedVideoMemory / (1024 * 1024));
}

static FDelayedAutoRegisterHelper GKeepPreparedPipelines(EDelayedRegisterRunPhase::ShaderTypesReady, &KeepPreparedPipelines);

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarPreparedPipelinesDecideTest,
	"Mattekar.Settings.PreparedPipelines.KeptOnLargeAmdCardsInTestBuilds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarPreparedPipelinesDecideTest::RunTest(const FString&)
{
	const auto TurnsOn = [](uint32 VendorId, int64 Megabytes, const TCHAR* Channel, bool bSetByPlayer = false)
	{
		bool bTurnOn = false;
		MattekarPreparedPipelines::Decide(bSetByPlayer, VendorId, Megabytes * 1024 * 1024, Channel, bTurnOn);
		return bTurnOn;
	};
	const uint32 Amd = 0x1002;
	TestTrue(TEXT("16 GB AMD card, test"), TurnsOn(Amd, 16304, TEXT("test")));
	TestTrue(TEXT("10 GB AMD card, test"), TurnsOn(Amd, 10240, TEXT("test")));
	TestFalse(TEXT("8 GB AMD card, test"), TurnsOn(Amd, 8192, TEXT("test")));
	TestFalse(TEXT("the player's own setting is left alone"), TurnsOn(Amd, 16304, TEXT("test"), true));
	bool bTurnOn = false;
	TestEqual(TEXT("and named as the reason outside test builds too"),
		FString(MattekarPreparedPipelines::Decide(true, Amd, int64{16304} * 1024 * 1024, TEXT("beta"), bTurnOn)), FString(TEXT("the player's own setting")));
	TestFalse(TEXT("size not known"), TurnsOn(Amd, -1, TEXT("test")));
	for (const TCHAR* Channel : {TEXT("beta"), TEXT("stable"), TEXT("")})
	{
		TestFalse(FString::Printf(TEXT("AMD card on '%s'"), Channel), TurnsOn(Amd, 16304, Channel));
	}
	for (const uint32 VendorId : {0x10DEu, 0x8086u})
	{
		TestFalse(FString::Printf(TEXT("vendor 0x%04X, test"), VendorId), TurnsOn(VendorId, 16304, TEXT("test")));
	}
	return true;
}

#endif
