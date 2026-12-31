#include "Dom/JsonObject.h"
#include "DynamicRHI.h"
#include "GenericPlatform/GenericPlatformCrashContext.h"
#include "HAL/IConsoleManager.h"
#include "Logging/LogMacros.h"
#include "Misc/App.h"
#include "Misc/Char.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/AutomationTest.h"
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "RHI.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarStartup, Log, All);

// Whether ApplyStreamlineStartupPolicy turned Streamline's initialization off.
static bool GStreamlineDisabledByPolicy = false;

static void ApplyStreamlineStartupPolicy()
{
	// The Default-phase game module runs after adapter selection and before the
	// Streamline runtime modules load in PostEngineInit.
	// Null RHI reports a synthetic vendor ID, so it does not inform this policy.
	if (!GDynamicRHI || GUsingNullRHI || GRHIVendorId == 0 || IsRHIDeviceNVIDIA())
	{
		return;
	}
	if (IConsoleVariable* const Initialize =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streamline.InitializePlugin")))
	{
		Initialize->Set(0, ECVF_SetByCode);
		GStreamlineDisabledByPolicy = true;
		UE_LOG(LogMattekarStartup, Log,
			TEXT("Disabling Streamline PostEngineInit initialization for RHI vendor 0x%04x."), GRHIVendorId);
	}
}

// StreamlineRHI starts before the policy above and creates its RHI object, but its ShutdownModule
// frees that object only while the switch is on. Left off, the object lives until the C++ static
// destructors, where it logs after the log is gone: every normal close ended as a crash (#10453).
// Modules shut down last loaded first, so the PostEngineInit modules that never started have
// already seen the switch off, and StreamlineRHI comes after this one.
static void RestoreStreamlineForShutdown()
{
	if (!GStreamlineDisabledByPolicy)
	{
		return;
	}
	GStreamlineDisabledByPolicy = false;
	if (IConsoleVariable* const Initialize =
		IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streamline.InitializePlugin")))
	{
		Initialize->Set(1, ECVF_SetByCode);
	}
}

// Crash reports reach Sentry only through the Crash Reporter dialog (docs/packaging.md
// "Crash reports"). This engine is not a licensee build, so CRC sends a no-dialog report
// (an -unattended or -nullrhi session, an ensure, a hang) without asking. Such a session
// therefore gets an empty DataRouterUrl in its crash config: the report stays in
// Saved/Crashes. Only GConfig's copy is left alone, because changing it would be saved into
// the player's Engine.ini and silence every later session.
static bool CanAskBeforeSendingCrashReports()
{
#if UE_BUILD_SHIPPING
	// GUsingNullRHI is not set yet when the config becomes ready, so read the switch too.
	if (FApp::IsUnattended() || !FApp::CanEverRender() || FParse::Param(FCommandLine::Get(), TEXT("nullrhi")))
	{
		return false;
	}
	const IConsoleVariable* const ForceDialogOff = IConsoleManager::Get().FindConsoleVariable(TEXT("WindowsPlatformCrashContext.ForceCrashReportDialogOff"));
	return !ForceDialogOff || !ForceDialogOff->GetBool();
#else
	// Ensures exist outside Shipping and always report without a dialog.
	return false;
#endif
}

// Points the session crash config at the configured endpoint when a crash can ask the
// player first, and at nothing otherwise.
static void SyncSessionCrashUploadUrl()
{
	// FPlatformMisc::PlatformPreInit initializes the crash context before the config system,
	// so the session path below is already final.
	const FString CrashConfigPath = FGenericCrashContext::GetCrashConfigFilePath();
	if (!FPaths::FileExists(CrashConfigPath))
	{
		return;
	}
	FString UploadUrl;
	if (CanAskBeforeSendingCrashReports())
	{
		GConfig->GetString(TEXT("CrashReportClient"), TEXT("DataRouterUrl"), UploadUrl, GEngineIni);
	}
	FConfigFile CrashConfig;
	CrashConfig.Read(CrashConfigPath);
	FString SessionUrl;
	if (CrashConfig.GetString(TEXT("CrashReportClient"), TEXT("DataRouterUrl"), SessionUrl) && SessionUrl == UploadUrl)
	{
		return;
	}
	CrashConfig.SetString(TEXT("CrashReportClient"), TEXT("DataRouterUrl"), *UploadUrl);
	CrashConfig.Dirty = true;
	if (!CrashConfig.Write(CrashConfigPath))
	{
		UE_LOG(LogMattekarStartup, Warning, TEXT("Could not update the crash report upload setting in %s"), *CrashConfigPath);
	}
}

static void OnForceCrashReportDialogOffChanged(IConsoleVariable* /*ForceDialogOff*/)
{
	SyncSessionCrashUploadUrl();
}

// Whether every character of `Value` passes `IsAllowed`, and there is at least one.
template <typename PredicateType>
static bool IsPlainValue(const FString& Value, const int32 MaximumLength, PredicateType IsAllowed)
{
	if (Value.IsEmpty() || Value.Len() > MaximumLength)
	{
		return false;
	}
	for (const TCHAR Character : Value)
	{
		if (!IsAllowed(Character))
		{
			return false;
		}
	}
	return true;
}

// #7824: the adapter the RHI chose, for the crash event's gpu context.
struct FCrashGpu
{
	FString Name;
	FString DriverVersion;
	FString InternalDriverVersion;
	uint32 VendorId = 0;
	uint32 DeviceId = 0;
	FString Api;
};

static FCrashGpu ReadCrashGpu()
{
	FCrashGpu Gpu;
	if (!GDynamicRHI || GUsingNullRHI)
	{
		return Gpu;
	}
	Gpu.Name = GRHIAdapterName.TrimStartAndEnd();
	Gpu.InternalDriverVersion = GRHIAdapterInternalDriverVersion.TrimStartAndEnd();
	Gpu.DriverVersion = GRHIAdapterUserDriverVersion.TrimStartAndEnd();
	if (Gpu.DriverVersion.IsEmpty())
	{
		Gpu.DriverVersion = Gpu.InternalDriverVersion;
	}
	Gpu.VendorId = GRHIVendorId;
	Gpu.DeviceId = GRHIDeviceId;
	Gpu.Api = GDynamicRHI->GetName();
	return Gpu;
}

// The "__sentry" crash game data, which Sentry merges into the crash event: the release and
// channel when the host named them, and Sentry's gpu context plus a gpu.driver tag once the RHI
// is up (the same fields a feedback report carries, AcFeedback::BuildEnvelope). Empty when there
// is nothing to say.
static FString BuildCrashSentryGameData(const FString& Version, const FString& Channel, const FString& Flavor, const FCrashGpu& Gpu)
{
	const TSharedRef<FJsonObject> Event = MakeShared<FJsonObject>();
	const TSharedRef<FJsonObject> Tags = MakeShared<FJsonObject>();
	if (!Version.IsEmpty() && !Channel.IsEmpty())
	{
		Event->SetStringField(TEXT("release"), FString::Printf(TEXT("mattekar@%s"), *Version));
		Event->SetStringField(TEXT("environment"), Channel);
		Tags->SetStringField(TEXT("process"), TEXT("game"));
		Tags->SetStringField(TEXT("channel"), Channel);
		// Played with another channel's defaults (bridge/tools/flavor.h).
		if (!Flavor.IsEmpty())
		{
			Tags->SetStringField(TEXT("flavor"), Flavor);
		}
	}
	if (!Gpu.Name.IsEmpty() || !Gpu.DriverVersion.IsEmpty())
	{
		const TSharedRef<FJsonObject> Context = MakeShared<FJsonObject>();
		if (!Gpu.Name.IsEmpty())
		{
			Context->SetStringField(TEXT("name"), Gpu.Name);
		}
		if (!Gpu.DriverVersion.IsEmpty())
		{
			Context->SetStringField(TEXT("version"), Gpu.DriverVersion);
			Tags->SetStringField(TEXT("gpu.driver"), Gpu.DriverVersion);
		}
		if (!Gpu.InternalDriverVersion.IsEmpty() && Gpu.InternalDriverVersion != Gpu.DriverVersion)
		{
			Context->SetStringField(TEXT("internal_driver_version"), Gpu.InternalDriverVersion);
		}
		if (Gpu.VendorId != 0)
		{
			Context->SetStringField(TEXT("vendor_id"), FString::Printf(TEXT("0x%04x"), Gpu.VendorId));
		}
		if (Gpu.DeviceId != 0)
		{
			Context->SetStringField(TEXT("id"), FString::Printf(TEXT("0x%04x"), Gpu.DeviceId));
		}
		if (!Gpu.Api.IsEmpty())
		{
			Context->SetStringField(TEXT("api_type"), Gpu.Api);
		}
		const TSharedRef<FJsonObject> Contexts = MakeShared<FJsonObject>();
		Contexts->SetObjectField(TEXT("gpu"), Context);
		Event->SetObjectField(TEXT("contexts"), Contexts);
	}
	if (Event->Values.IsEmpty())
	{
		return FString();
	}
	if (!Tags->Values.IsEmpty())
	{
		Event->SetObjectField(TEXT("tags"), Tags);
	}
	FString Text;
	const TSharedRef<TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>> Writer =
		TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
	FJsonSerializer::Serialize(Event, Writer);
	return Text;
}

// Tags this session's crash reports with the release the host named (bridge/tools/crash_report.h
// GameArguments) and, once the RHI is up, the graphics adapter and driver (#7824): Sentry reads
// the "__sentry" game data as event attributes. A developer's run has no release and carries
// only the adapter. Runs when the config is ready (no RHI yet) and again at module startup.
static void TagCrashReports()
{
	FString Version;
	FString Channel;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MattekarRelease="), Version) ||
		!FParse::Value(FCommandLine::Get(), TEXT("MattekarChannel="), Channel) ||
		!IsPlainValue(Version, 32, [](const TCHAR Character) { return FChar::IsDigit(Character) || Character == TEXT('.'); }) ||
		!IsPlainValue(Channel, 16, [](const TCHAR Character) { return Character >= TEXT('a') && Character <= TEXT('z'); }))
	{
		Version.Reset();
		Channel.Reset();
	}
	FString Flavor;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MattekarFlavor="), Flavor) ||
		!IsPlainValue(Flavor, 16, [](const TCHAR Character) { return Character >= TEXT('a') && Character <= TEXT('z'); }))
	{
		Flavor.Reset();
	}
	const FString GameData = BuildCrashSentryGameData(Version, Channel, Flavor, ReadCrashGpu());
	if (!GameData.IsEmpty())
	{
		FGenericCrashContext::SetGameData(TEXT("__sentry"), GameData);
	}
}

static void ApplyCrashReportPolicy()
{
	TagCrashReports();
	// The config is ready before [ConsoleVariables] is applied, so a later ini or console
	// change to the force-dialog-off cvar re-runs the check.
	static bool bWatchingForceDialogOff = false;
	if (!bWatchingForceDialogOff)
	{
		if (IConsoleVariable* const ForceDialogOff = IConsoleManager::Get().FindConsoleVariable(TEXT("WindowsPlatformCrashContext.ForceCrashReportDialogOff")))
		{
			ForceDialogOff->OnChangedDelegate().AddStatic(&OnForceCrashReportDialogOffChanged);
			bWatchingForceDialogOff = true;
		}
	}
	SyncSessionCrashUploadUrl();
}

// Registered during static initialization, before FGenericCrashContext::Initialize adds the
// handler that writes the session crash config. Broadcast runs handlers in reverse order, so
// in a monolithic build this one runs right after that write. A modular build loads this
// module after the config is ready, so StartupModule applies it there instead.
static const FDelegateHandle GApplyCrashReportPolicy = FCoreDelegates::TSConfigReadyForUse().AddStatic(&ApplyCrashReportPolicy);

class FMattekarGameModule final : public FDefaultGameModuleImpl
{
public:
	void StartupModule() override
	{
		ApplyCrashReportPolicy();
		ApplyStreamlineStartupPolicy();
	}

	void ShutdownModule() override
	{
		RestoreStreamlineForShutdown();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FMattekarGameModule, Mattekar, "Mattekar");

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMattekarCrashSentryGameDataTest,
	"Mattekar.CrashReports.SentryGameData",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMattekarCrashSentryGameDataTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	FCrashGpu Gpu;
	Gpu.Name = TEXT("NVIDIA GeForce \"RTX\" 5070");
	Gpu.DriverVersion = TEXT("591.44");
	Gpu.InternalDriverVersion = TEXT("32.0.15.9144");
	Gpu.VendorId = 0x10DE;
	Gpu.DeviceId = 0x2F04;
	Gpu.Api = TEXT("D3D12");
	TSharedPtr<FJsonObject> Event;
	if (!TestTrue(TEXT("the game data is JSON"), FJsonSerializer::Deserialize(
		TJsonReaderFactory<>::Create(BuildCrashSentryGameData(TEXT("1.4.2"), TEXT("test"), TEXT("beta"), Gpu)), Event) && Event.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("the release"), Event->GetStringField(TEXT("release")), FString(TEXT("mattekar@1.4.2")));
	TestEqual(TEXT("the channel tag"), Event->GetObjectField(TEXT("tags"))->GetStringField(TEXT("channel")), FString(TEXT("test")));
	TestEqual(TEXT("the environment stays the install's channel"), Event->GetStringField(TEXT("environment")), FString(TEXT("test")));
	TestEqual(TEXT("the flavor tag"), Event->GetObjectField(TEXT("tags"))->GetStringField(TEXT("flavor")), FString(TEXT("beta")));
	TestEqual(TEXT("the driver tag"), Event->GetObjectField(TEXT("tags"))->GetStringField(TEXT("gpu.driver")), FString(TEXT("591.44")));
	const TSharedPtr<FJsonObject> Context = Event->GetObjectField(TEXT("contexts"))->GetObjectField(TEXT("gpu"));
	TestEqual(TEXT("the adapter, quotes escaped"), Context->GetStringField(TEXT("name")), Gpu.Name);
	TestEqual(TEXT("the driver as the gpu version"), Context->GetStringField(TEXT("version")), FString(TEXT("591.44")));
	TestEqual(TEXT("the internal driver"), Context->GetStringField(TEXT("internal_driver_version")), FString(TEXT("32.0.15.9144")));
	TestEqual(TEXT("the vendor id"), Context->GetStringField(TEXT("vendor_id")), FString(TEXT("0x10de")));
	TestEqual(TEXT("the device id"), Context->GetStringField(TEXT("id")), FString(TEXT("0x2f04")));

	// A developer's run: the adapter alone, no release.
	if (TestTrue(TEXT("a developer run's data is JSON"), FJsonSerializer::Deserialize(
		TJsonReaderFactory<>::Create(BuildCrashSentryGameData(FString(), FString(), FString(), Gpu)), Event) && Event.IsValid()))
	{
		TestFalse(TEXT("no release"), Event->HasField(TEXT("release")));
		TestTrue(TEXT("still the gpu"), Event->GetObjectField(TEXT("contexts"))->HasField(TEXT("gpu")));
	}
	TestEqual(TEXT("before the RHI, with no release: nothing"), BuildCrashSentryGameData(FString(), FString(), FString(), FCrashGpu{}), FString());
	return true;
}

#endif
