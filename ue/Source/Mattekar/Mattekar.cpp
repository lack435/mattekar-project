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
#include "Modules/ModuleManager.h"
#include "RHI.h"

DEFINE_LOG_CATEGORY_STATIC(LogMattekarStartup, Log, All);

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
		UE_LOG(LogMattekarStartup, Log,
			TEXT("Disabling Streamline PostEngineInit initialization for RHI vendor 0x%04x."), GRHIVendorId);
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
	CrashConfig.Write(CrashConfigPath);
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

// Tags this session's crash reports with the release the host named (bridge/tools/crash_report.h
// GameArguments): Sentry reads the "__sentry" game data as event attributes. A developer's run
// has no release and stays untagged. Both values are validated, so they need no JSON escaping.
static void TagCrashReportsWithRelease()
{
	FString Version;
	FString Channel;
	if (!FParse::Value(FCommandLine::Get(), TEXT("MattekarRelease="), Version) ||
		!FParse::Value(FCommandLine::Get(), TEXT("MattekarChannel="), Channel) ||
		!IsPlainValue(Version, 32, [](const TCHAR Character) { return FChar::IsDigit(Character) || Character == TEXT('.'); }) ||
		!IsPlainValue(Channel, 16, [](const TCHAR Character) { return Character >= TEXT('a') && Character <= TEXT('z'); }))
	{
		return;
	}
	FGenericCrashContext::SetGameData(TEXT("__sentry"), FString::Printf(
		TEXT("{\"release\":\"mattekar@%s\",\"environment\":\"%s\",\"tags\":{\"process\":\"game\",\"channel\":\"%s\"}}"),
		*Version, *Channel, *Channel));
}

static void ApplyCrashReportPolicy()
{
	TagCrashReportsWithRelease();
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
};

IMPLEMENT_PRIMARY_GAME_MODULE(FMattekarGameModule, Mattekar, "Mattekar");
