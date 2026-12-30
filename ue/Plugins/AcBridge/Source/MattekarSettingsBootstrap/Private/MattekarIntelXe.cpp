#include "MattekarIntelXe.h"

#include "AcInstallRelease.h"
#include "CoreGlobals.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "MattekarGpuCrashDiagnostics.h"
#include "MattekarSettingsBootstrap.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/OutputDevice.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "RHI.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarIntelXe, Log, All);

static TAutoConsoleVariable<int32> CVarXessTestFeatures(
	TEXT("ac.XeSS.TestFeatures"),
	0,
	TEXT("Intel XeLL low latency, XeSS frame generation, and Auto choosing XeSS on Intel GPUs (#7892).\n")
	TEXT(" 0: off (the default)\n")
	TEXT(" 1: on (the test channel's default)\n")
	TEXT("Read once at start-up."),
	ECVF_Default);

static MattekarIntelXe::EModuleGate GModuleGate = MattekarIntelXe::EModuleGate::DisabledNoAdapter;
static bool GbFrameGenerationDeferredToRestart = false;

// The player's saved settings branch and the row read (MattekarPlayerSettings).
static const TCHAR* const PlayerSettingsSection = TEXT("/Script/AcBridge.MattekarPlayerSettings");
static const TCHAR* const UpscalerKey = TEXT("Upscaler");

// Bounds of the diagnostics a report carries: start-up lines are kept from the first, later ones roll.
static constexpr int32 MaximumStartupLines = 150;
static constexpr int32 MaximumLateLines = 60;
static constexpr int32 MaximumPolicyLines = 8;

static const TCHAR* GateText(MattekarIntelXe::EModuleGate Gate)
{
	switch (Gate)
	{
	case MattekarIntelXe::EModuleGate::DisabledBySwitch: return TEXT("disabled (ac.XeSS.TestFeatures is 0)");
	case MattekarIntelXe::EModuleGate::DisabledNotIntel: return TEXT("disabled (not an Intel GPU and XeSS is not the saved upscaler)");
	case MattekarIntelXe::EModuleGate::DisabledNoAdapter: return TEXT("disabled (no GPU adapter)");
	case MattekarIntelXe::EModuleGate::EnabledIntel: return TEXT("enabled (Intel GPU)");
	case MattekarIntelXe::EModuleGate::EnabledPickedByPlayer: return TEXT("enabled (XeSS is the saved upscaler)");
	default: return TEXT("unknown");
	}
}

static const TCHAR* VendorName(uint32 VendorId)
{
	switch (VendorId)
	{
	case 0x8086: return TEXT("Intel");
	case 0x10DE: return TEXT("NVIDIA");
	case 0x1002: return TEXT("AMD");
	default: return TEXT("other");
	}
}

/** Records the XeSS plugin's own log lines and ours, for the feedback report's xess-diagnostics.txt. */
class FIntelXeDiagnosticsRecorder final : public FOutputDevice
{
public:
	void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if ((Verbosity & ELogVerbosity::VerbosityMask) > ELogVerbosity::Log || !IsRecordedCategory(Category))
		{
			return;
		}
		Add(FString::Printf(TEXT("[%s] %s: %s"), *Category.ToString(),
			ToString(static_cast<ELogVerbosity::Type>(Verbosity & ELogVerbosity::VerbosityMask)), Text));
	}

	bool CanBeUsedOnAnyThread() const override { return true; }
	bool CanBeUsedOnMultipleThreads() const override { return true; }

	void Add(FString Line)
	{
		FScopeLock Lock(&Guard);
		if (StartupLines.Num() < MaximumStartupLines)
		{
			StartupLines.Add(MoveTemp(Line));
			return;
		}
		if (LateLines.Num() >= MaximumLateLines)
		{
			LateLines.RemoveAt(0);
		}
		LateLines.Add(MoveTemp(Line));
	}

	void AddPolicy(FString Line)
	{
		FScopeLock Lock(&Guard);
		if (PolicyLines.Num() >= MaximumPolicyLines)
		{
			PolicyLines.RemoveAt(0);
		}
		PolicyLines.Add(MoveTemp(Line));
	}

	TArray<FString> Lines() const
	{
		FScopeLock Lock(&Guard);
		TArray<FString> Out = StartupLines;
		if (!LateLines.IsEmpty())
		{
			Out.Add(TEXT("..."));
			Out.Append(LateLines);
		}
		Out.Append(PolicyLines);
		return Out;
	}

private:
	static bool IsRecordedCategory(const FName& Category)
	{
		const FString Name = Category.ToString();
		return Name.StartsWith(TEXT("LogXeSS")) || Name.StartsWith(TEXT("LogXeLL")) || Name.StartsWith(TEXT("LogXeFG")) ||
			Name == TEXT("LogMattekarIntelXe") || Name == TEXT("LogMattekarSwapchainArbiter");
	}

	mutable FCriticalSection Guard;
	TArray<FString> StartupLines;
	TArray<FString> LateLines;
	TArray<FString> PolicyLines;
};

static FIntelXeDiagnosticsRecorder* GRecorder = nullptr;

namespace MattekarIntelXe
{
	EModuleGate DecideModuleGate(bool bTestFeatures, uint32 VendorId, const FString& SavedUpscaler)
	{
		// With the switch on, an Intel adapter initialises both; another vendor only when the player saved
		// XeSS, so the SDK is asked (and its answer logged) only where someone chose it.
		if (!bTestFeatures)
		{
			return EModuleGate::DisabledBySwitch;
		}
		if (VendorId == 0)
		{
			return EModuleGate::DisabledNoAdapter;
		}
		if (VendorId == IntelVendorId)
		{
			return EModuleGate::EnabledIntel;
		}
		if (SavedUpscaler.Equals(TEXT("XeSS"), ESearchCase::IgnoreCase))
		{
			return EModuleGate::EnabledPickedByPlayer;
		}
		return EModuleGate::DisabledNotIntel;
	}

	bool IsModuleGateEnabled(EModuleGate Gate)
	{
		return Gate == EModuleGate::EnabledIntel || Gate == EModuleGate::EnabledPickedByPlayer;
	}

	bool IsFrameGenerationAllowed(EModuleGate Gate, uint32 VendorId, const FString& SavedUpscaler)
	{
		if (!IsModuleGateEnabled(Gate))
		{
			return false;
		}
		return SavedUpscaler.Equals(TEXT("XeSS"), ESearchCase::IgnoreCase) ||
			(VendorId == IntelVendorId && SavedUpscaler.Equals(TEXT("Auto"), ESearchCase::IgnoreCase));
	}

	bool DoesRestartEnableFrameGeneration(EModuleGate Gate, bool bFrameGenerationAllowed)
	{
		// EnabledIntel with FSR, DLSS or TSR saved, or another vendor without XeSS saved: the saved choice
		// alone kept XeFG out. EnabledPickedByPlayer always allows it; the switch and the adapter do not
		// change on a restart.
		return !bFrameGenerationAllowed &&
			(Gate == EModuleGate::EnabledIntel || Gate == EModuleGate::DisabledNotIntel);
	}

	bool IsFrameGenerationDeferredToRestart()
	{
		return GbFrameGenerationDeferredToRestart;
	}

	bool AreTestFeaturesEnabled()
	{
		return CVarXessTestFeatures.GetValueOnAnyThread() != 0;
	}

	EModuleGate GetModuleGate()
	{
		return GModuleGate;
	}

	FString ReadSavedUpscaler()
	{
		// Read straight from MattekarUser.ini: the start-up decisions run during engine pre-init, before
		// the player-settings object exists; the settings bootstrap has already recovered the file. A
		// missing file or row means the class default, Auto.
		FString Root;
		FString Error;
		if (!FMattekarSettingsBootstrap::ResolveGeneratedConfigRoot(Root, Error))
		{
			return TEXT("Auto");
		}
		const FString Path = FPaths::Combine(Root, TEXT("MattekarUser.ini"));
		if (!IFileManager::Get().FileExists(*Path))
		{
			return TEXT("Auto");
		}
		FConfigFile File;
		File.Read(Path);
		FString Value;
		if (!File.GetString(PlayerSettingsSection, UpscalerKey, Value) || Value.IsEmpty())
		{
			return TEXT("Auto");
		}
		return Value;
	}

	TArray<FString> GetDiagnosticLines()
	{
		return GRecorder ? GRecorder->Lines() : TArray<FString>();
	}

	void RecordPolicyLine(const FString& Line)
	{
		if (GRecorder)
		{
			GRecorder->AddPolicy(Line);
		}
	}

	void Install()
	{
		if (!GRecorder && GLog)
		{
			GRecorder = new FIntelXeDiagnosticsRecorder();
			GLog->AddOutputDevice(GRecorder);
		}
		const TOptional<FAcInstallRelease> Release =
			AcInstallRelease::Find(FPlatformProcess::ExecutablePath(), GIsEditor);
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(TEXT("ac.XeSS.TestFeatures")))
		{
			if (Release.IsSet() && MattekarGpuCrashDiagnostics::ApplyTestChannelDefault(*Variable, Release->Channel))
			{
				UE_LOG(LogMattekarIntelXe, Log, TEXT("XeSS test features are on for the test channel (#7892)"));
			}
		}
	}

	void Shutdown()
	{
		if (GRecorder && GLog)
		{
			GLog->RemoveOutputDevice(GRecorder);
		}
		// Left allocated: a log line on another thread may still be reaching it during shutdown.
	}
}

// After the RHI has chosen its adapter and every ini and the command line have been applied, and before
// the XeSS plugin's PostSplashScreen modules start: XeLL and XeFG read their -XeLLDisabled / -XeFGDisabled
// switches when they start, so the gate is a command-line addition (the plugin has no other way to stop
// them initialising).
static void DecideIntelXeModules()
{
	const uint32 VendorId = GUsingNullRHI ? 0 : GRHIVendorId;
	const FString SavedUpscaler = MattekarIntelXe::ReadSavedUpscaler();
	const bool bTestFeatures = MattekarIntelXe::AreTestFeaturesEnabled();
	GModuleGate = MattekarIntelXe::DecideModuleGate(bTestFeatures, VendorId, SavedUpscaler);
	const bool bXeLLAllowed = MattekarIntelXe::IsModuleGateEnabled(GModuleGate);
	const bool bXeFGAllowed = MattekarIntelXe::IsFrameGenerationAllowed(GModuleGate, VendorId, SavedUpscaler);
	GbFrameGenerationDeferredToRestart = MattekarIntelXe::DoesRestartEnableFrameGeneration(GModuleGate, bXeFGAllowed);
	if (!bXeLLAllowed)
	{
		FCommandLine::Append(TEXT(" -XeLLDisabled"));
	}
	if (!bXeFGAllowed)
	{
		FCommandLine::Append(TEXT(" -XeFGDisabled"));
	}
	UE_LOG(LogMattekarIntelXe, Log,
		TEXT("Adapter: vendor 0x%04x (%s), device 0x%04x, \"%s\", driver %s; XeSS test features %s; saved Upscaler=%s; XeLL %s; XeFG %s"),
		VendorId, VendorName(VendorId), GRHIDeviceId, *GRHIAdapterName.TrimStartAndEnd(),
		*GRHIAdapterUserDriverVersion.TrimStartAndEnd(), bTestFeatures ? TEXT("on") : TEXT("off"), *SavedUpscaler,
		GateText(GModuleGate),
		bXeFGAllowed ? TEXT("enabled (XeSS will run)")
			: bXeLLAllowed ? TEXT("disabled (the saved upscaler is not XeSS, or Auto on another GPU)") : GateText(GModuleGate));
}

static FDelayedAutoRegisterHelper GDecideIntelXeModules(EDelayedRegisterRunPhase::ShaderTypesReady, &DecideIntelXeModules);

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarIntelXeModuleGateTest,
	"Mattekar.Settings.Upscaler.IntelXeModuleGate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarIntelXeModuleGateTest::RunTest(const FString&)
{
	using MattekarIntelXe::DecideModuleGate;
	using EGate = MattekarIntelXe::EModuleGate;
	const uint32 Intel = 0x8086;
	const uint32 Nvidia = 0x10DE;
	const uint32 Amd = 0x1002;
	// Switch off: nothing initialises, whatever the adapter or the saved choice.
	TestEqual(TEXT("off on Intel"), DecideModuleGate(false, Intel, TEXT("Auto")), EGate::DisabledBySwitch);
	TestEqual(TEXT("off with XeSS saved"), DecideModuleGate(false, Nvidia, TEXT("XeSS")), EGate::DisabledBySwitch);
	// Switch on: an Intel adapter initialises whatever is saved.
	TestEqual(TEXT("Intel, Auto"), DecideModuleGate(true, Intel, TEXT("Auto")), EGate::EnabledIntel);
	TestEqual(TEXT("Intel, FSR"), DecideModuleGate(true, Intel, TEXT("FSR")), EGate::EnabledIntel);
	// Other vendors only when the player picked XeSS.
	TestEqual(TEXT("NVIDIA, Auto"), DecideModuleGate(true, Nvidia, TEXT("Auto")), EGate::DisabledNotIntel);
	TestEqual(TEXT("AMD, DLSS"), DecideModuleGate(true, Amd, TEXT("DLSS")), EGate::DisabledNotIntel);
	TestEqual(TEXT("NVIDIA, XeSS"), DecideModuleGate(true, Nvidia, TEXT("XeSS")), EGate::EnabledPickedByPlayer);
	TestEqual(TEXT("NVIDIA, xess"), DecideModuleGate(true, Nvidia, TEXT("xess")), EGate::EnabledPickedByPlayer);
	TestEqual(TEXT("null RHI"), DecideModuleGate(true, 0, TEXT("XeSS")), EGate::DisabledNoAdapter);
	// XeFG only where XeSS will run: never beside a saved FSR, DLSS or TSR, even on Intel.
	using MattekarIntelXe::IsFrameGenerationAllowed;
	TestTrue(TEXT("XeFG: Intel, Auto"), IsFrameGenerationAllowed(EGate::EnabledIntel, Intel, TEXT("Auto")));
	TestTrue(TEXT("XeFG: Intel, XeSS"), IsFrameGenerationAllowed(EGate::EnabledIntel, Intel, TEXT("XeSS")));
	TestFalse(TEXT("XeFG: Intel, FSR"), IsFrameGenerationAllowed(EGate::EnabledIntel, Intel, TEXT("FSR")));
	TestFalse(TEXT("XeFG: Intel, DLSS"), IsFrameGenerationAllowed(EGate::EnabledIntel, Intel, TEXT("DLSS")));
	TestFalse(TEXT("XeFG: Intel, TSR"), IsFrameGenerationAllowed(EGate::EnabledIntel, Intel, TEXT("TSR")));
	TestTrue(TEXT("XeFG: NVIDIA, XeSS"), IsFrameGenerationAllowed(EGate::EnabledPickedByPlayer, Nvidia, TEXT("XeSS")));
	TestFalse(TEXT("XeFG: switch off"), IsFrameGenerationAllowed(EGate::DisabledBySwitch, Intel, TEXT("Auto")));
	TestFalse(TEXT("XeFG: NVIDIA, Auto"), IsFrameGenerationAllowed(EGate::DisabledNotIntel, Nvidia, TEXT("Auto")));
	// Gated off only by the saved upscaler: a restart with XeSS saved loads XeFG, so the menu says so
	// rather than "not supported" (an Arc player who switched TSR -> XeSS in the menu saw that).
	using MattekarIntelXe::DoesRestartEnableFrameGeneration;
	TestTrue(TEXT("restart: Intel, TSR saved"), DoesRestartEnableFrameGeneration(EGate::EnabledIntel, false));
	TestTrue(TEXT("restart: NVIDIA, Auto saved"), DoesRestartEnableFrameGeneration(EGate::DisabledNotIntel, false));
	TestFalse(TEXT("no restart: XeFG was allowed"), DoesRestartEnableFrameGeneration(EGate::EnabledIntel, true));
	TestFalse(TEXT("no restart: switch off"), DoesRestartEnableFrameGeneration(EGate::DisabledBySwitch, false));
	TestFalse(TEXT("no restart: no adapter"), DoesRestartEnableFrameGeneration(EGate::DisabledNoAdapter, false));
	return true;
}

#endif
