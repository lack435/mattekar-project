#include "AcLobbyDomain.h"

#include "AcBridgeLog.h"
#include "AcInstallRelease.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// The lobby's Check for updates (#8201): the installed Setup checks the channel as the player asked, offering a
// version they chose to skip at the launch-time prompt (ADR 0047), and the lobby says while one is skipped.

/** Setup's exit code once current.json names the newer release it installed (UpdateCheck.UpdatedExitCode). */
static constexpr int32 AcSetupUpdatedExitCode = 10;

/** Release versions (2026.12.13.3) compared part by part as numbers; <0, 0 or >0 like a compare. */
static int32 AcCompareReleaseVersions(const FString& Left, const FString& Right)
{
	TArray<FString> LeftParts;
	TArray<FString> RightParts;
	Left.ParseIntoArray(LeftParts, TEXT("."));
	Right.ParseIntoArray(RightParts, TEXT("."));
	const int32 Count = FMath::Max(LeftParts.Num(), RightParts.Num());
	for (int32 Index = 0; Index < Count; ++Index)
	{
		const int64 LeftPart = LeftParts.IsValidIndex(Index) ? FCString::Atoi64(*LeftParts[Index]) : 0;
		const int64 RightPart = RightParts.IsValidIndex(Index) ? FCString::Atoi64(*RightParts[Index]) : 0;
		if (LeftPart != RightPart)
		{
			return LeftPart < RightPart ? -1 : 1;
		}
	}
	return 0;
}

static bool AcIsReleaseVersion(const FString& Version)
{
	TArray<FString> Parts;
	Version.ParseIntoArray(Parts, TEXT("."), false);
	if (Parts.Num() < 2)
	{
		return false;
	}
	for (const FString& Part : Parts)
	{
		if (Part.IsEmpty() || !Part.IsNumeric() || Part.Contains(TEXT("-")))
		{
			return false;
		}
	}
	return true;
}

FString UAcLobbyDomain::FindSkippedUpdateVersion(const FString& UpdateJson, const FString& InstalledVersion)
{
	TSharedPtr<FJsonObject> Settings;
	FString Skipped;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(UpdateJson), Settings) || !Settings ||
		!Settings->TryGetStringField(TEXT("skipped_version"), Skipped))
	{
		return FString();
	}
	// A skip the player has since passed (they updated beyond it) no longer holds anything back.
	if (!AcIsReleaseVersion(Skipped) || !AcIsReleaseVersion(InstalledVersion) ||
		AcCompareReleaseVersions(Skipped, InstalledVersion) <= 0)
	{
		return FString();
	}
	return Skipped;
}

void UAcLobbyDomain::RefreshSkippedUpdate()
{
	SkippedUpdateVersion.Reset();
	const FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	FString UpdateJson;
	if (InstalledSetup.IsEmpty() || InstallRoot.IsEmpty() ||
		!FFileHelper::LoadFileToString(UpdateJson, *(InstallRoot / TEXT("update.json"))))
	{
		return;
	}
	// <root>/versions/<version>/setup/MattekarSetup.exe
	const FString InstalledVersion = FPaths::GetCleanFilename(FPaths::GetPath(FPaths::GetPath(InstalledSetup)));
	SkippedUpdateVersion = FindSkippedUpdateVersion(UpdateJson, InstalledVersion);
}

bool UAcLobbyDomain::CanCheckForUpdates() const
{
	return !InstalledSetup.IsEmpty() && !UpdateProcess.IsValid();
}

bool UAcLobbyDomain::CheckForUpdates()
{
	if (!CanCheckForUpdates())
	{
		return false;
	}
	if (bUpdateInstalled)
	{
		RestartIntoUpdate();
		return true;
	}
	// Setup's own windows show the check, the offer and the update; the game waits for its exit code.
	UpdateProcess = FPlatformProcess::CreateProc(*InstalledSetup, TEXT("--check-for-updates"), false, false, false,
		nullptr, 0, *FPaths::GetPath(InstalledSetup), nullptr);
	if (!UpdateProcess.IsValid())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: Mattekar Setup did not start to check for updates"));
		SetStatus(NSLOCTEXT("MattekarLobby", "UpdateSetupFailed",
			"Mattekar Setup did not start. Quit and start Mattekar again to check for updates."), EAcUiTone::Negative);
		Broadcast();
		return false;
	}
	UE_LOG(LogAcUi, Log, TEXT("Lobby: Mattekar Setup is checking for updates"));
	SetStatus(NSLOCTEXT("MattekarLobby", "CheckingForUpdates", "Mattekar Setup is checking for updates."),
		EAcUiTone::Normal);
	Broadcast();
	return true;
}

void UAcLobbyDomain::TickUpdateCheck()
{
	if (!UpdateProcess.IsValid() || FPlatformProcess::IsProcRunning(UpdateProcess))
	{
		return;
	}
	int32 ExitCode = 0;
	const bool bExited = FPlatformProcess::GetProcReturnCode(UpdateProcess, &ExitCode);
	FPlatformProcess::CloseProc(UpdateProcess);
	UE_LOG(LogAcUi, Log, TEXT("Lobby: Mattekar Setup's update check exited %d"), ExitCode);
	bUpdateInstalled = bExited && ExitCode == AcSetupUpdatedExitCode;
	if (bUpdateInstalled)
	{
		SetStatus(NSLOCTEXT("MattekarLobby", "UpdateInstalled",
			"The update is installed. Choose Restart to play it."), EAcUiTone::Positive);
	}
	else
	{
		// Setup said what it found (up to date, or why it could not check) in its own window.
		SetStatus(FText::GetEmpty(), EAcUiTone::Normal);
	}
	RefreshSkippedUpdate();
	Broadcast();
}

void UAcLobbyDomain::RestartIntoUpdate()
{
	// The front door plays whatever current.json names, which the update just moved; -noupdate skips a second
	// check. Updating never needs this game closed first (ADR 0047), so the new one may start before it exits.
	const FString InstallRoot = FPlatformMisc::GetEnvironmentVariable(TEXT("MATTEKAR_INSTALL_ROOT"));
	const FString FrontDoor = InstallRoot / TEXT("Mattekar.exe");
	// A run under -flavor stays under it.
	const FString Flavor = AcInstallRelease::ReadFlavor(FCommandLine::Get());
	const FString Arguments = Flavor.IsEmpty() ? FString(TEXT("-noupdate")) : TEXT("-noupdate -flavor ") + Flavor;
	FProcHandle Started = InstallRoot.IsEmpty() ? FProcHandle()
		: FPlatformProcess::CreateProc(*FrontDoor, *Arguments, true, false, false, nullptr, 0, *InstallRoot,
			nullptr);
	if (!Started.IsValid())
	{
		UE_LOG(LogAcUi, Warning, TEXT("Lobby: Mattekar did not restart into the update"));
		SetStatus(NSLOCTEXT("MattekarLobby", "RestartFailed",
			"Mattekar did not restart. Quit and start Mattekar again to play the update."), EAcUiTone::Negative);
		Broadcast();
		return;
	}
	FPlatformProcess::CloseProc(Started);
	UE_LOG(LogAcUi, Log, TEXT("Lobby: restarting into the installed update"));
	RequestQuit();
}
