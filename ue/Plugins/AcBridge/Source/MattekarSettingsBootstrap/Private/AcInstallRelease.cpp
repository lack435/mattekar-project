#include "AcInstallRelease.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// A release version, YYYY.MM.DD.N with N from 1 and at most six digits.
static bool IsReleaseVersion(const FString& Version)
{
	TArray<FString> Parts;
	Version.ParseIntoArray(Parts, TEXT("."), false);
	if (Parts.Num() != 4 || Parts[0].Len() != 4 || Parts[1].Len() != 2 || Parts[2].Len() != 2 || Parts[3].IsEmpty()
		|| Parts[3].Len() > 6 || Parts[3][0] == TEXT('0'))
	{
		return false;
	}
	for (const FString& Part : Parts)
	{
		for (const TCHAR Character : Part)
		{
			if (Character < TEXT('0') || Character > TEXT('9'))
			{
				return false;
			}
		}
	}
	return true;
}

static bool IsChannel(const FString& Channel)
{
	return Channel.Equals(TEXT("test"), ESearchCase::CaseSensitive)
		|| Channel.Equals(TEXT("beta"), ESearchCase::CaseSensitive)
		|| Channel.Equals(TEXT("stable"), ESearchCase::CaseSensitive);
}

namespace AcInstallRelease
{
	FString ReadFlavor(const TCHAR* CommandLine)
	{
		FString Flavor;
		return FParse::Value(CommandLine, TEXT("-MattekarFlavor="), Flavor) && IsChannel(Flavor) ? Flavor : FString();
	}

	TOptional<FAcInstallRelease> Find(const FString& ExecutablePath, bool bIsEditor, const TCHAR* CommandLine)
	{
		if (bIsEditor)
		{
			return {};
		}

		// Setup verifies a signed release before installing its files under versions/<version>.
		// Derive the version from the running payload's location, even if an update moved current.json.
		FString VersionDirectory = FPaths::GetPath(ExecutablePath);
		for (const TCHAR* Directory : {TEXT("Win64"), TEXT("Binaries"), TEXT("Mattekar"), TEXT("game")})
		{
			if (!FPaths::GetCleanFilename(VersionDirectory).Equals(Directory, ESearchCase::IgnoreCase))
			{
				return {};
			}
			VersionDirectory = FPaths::GetPath(VersionDirectory);
		}
		const FString VersionsDirectory = FPaths::GetPath(VersionDirectory);
		FAcInstallRelease Release;
		Release.Version = FPaths::GetCleanFilename(VersionDirectory);
		if (!FPaths::GetCleanFilename(VersionsDirectory).Equals(TEXT("versions"), ESearchCase::IgnoreCase)
			|| !IsReleaseVersion(Release.Version))
		{
			return {};
		}

		// Promotion keeps the payload intact. Setup writes the channel of its verified pointer to this install's root.
		const FString CurrentPath = FPaths::Combine(FPaths::GetPath(VersionsDirectory), TEXT("current.json"));
		FString Contents;
		FString CurrentVersion;
		FString Channel;
		TSharedPtr<FJsonObject> Current;
		if (FFileHelper::LoadFileToString(Contents, *CurrentPath, FFileHelper::EHashOptions::None, FILEREAD_Silent)
			&& FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Contents), Current)
			&& Current.IsValid() && Current->TryGetStringField(TEXT("version"), CurrentVersion)
			&& CurrentVersion == Release.Version && Current->TryGetStringField(TEXT("channel"), Channel)
			&& IsChannel(Channel))
		{
			Release.InstalledChannel = Channel;
		}
		const FString Flavor = ReadFlavor(CommandLine);
		Release.Channel = Flavor.IsEmpty() ? Release.InstalledChannel : Flavor;
		return Release;
	}
}

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInstallReleaseFindTest,
	"Mattekar.Settings.InstallRelease.ReadsTheVersionAndChannel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInstallReleaseFindTest::RunTest(const FString&)
{
	const FString Root = FPaths::Combine(FPaths::ProjectIntermediateDir(), TEXT("InstallReleaseTest"),
		FGuid::NewGuid().ToString(EGuidFormats::Digits));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Root, false, true);
	};
	auto Executable = [&Root](const TCHAR* Version)
	{
		return FPaths::Combine(Root, TEXT("versions"), Version, TEXT("game/Mattekar/Binaries/Win64/Mattekar.exe"));
	};
	if (!TestTrue(TEXT("the install root made"), IFileManager::Get().MakeDirectory(*Root, true)))
	{
		return false;
	}
	TestTrue(TEXT("current.json written"), FFileHelper::SaveStringToFile(
		TEXT("{\"version\": \"2026.12.12.1\", \"channel\": \"test\"}"), *FPaths::Combine(Root, TEXT("current.json"))));

	const TOptional<FAcInstallRelease> Current = AcInstallRelease::Find(Executable(TEXT("2026.12.12.1")), false);
	if (TestTrue(TEXT("the current release"), Current.IsSet()))
	{
		TestEqual(TEXT("its version"), Current->Version, FString(TEXT("2026.12.12.1")));
		TestEqual(TEXT("its channel"), Current->Channel, FString(TEXT("test")));
	}
	const TOptional<FAcInstallRelease> AsBeta = AcInstallRelease::Find(Executable(TEXT("2026.12.12.1")), false,
		TEXT("-MattekarRelease=2026.12.12.1 -MattekarChannel=test -MattekarFlavor=beta -MattekarBackend=native"));
	if (TestTrue(TEXT("the current release under -flavor beta"), AsBeta.IsSet()))
	{
		TestEqual(TEXT("takes beta's defaults"), AsBeta->Channel, FString(TEXT("beta")));
		TestEqual(TEXT("and stays a test install"), AsBeta->InstalledChannel, FString(TEXT("test")));
	}
	for (const TCHAR* Unknown : {TEXT("-MattekarFlavor=nightly"), TEXT("-MattekarFlavor="), TEXT("-flavor beta")})
	{
		const TOptional<FAcInstallRelease> Ignored =
			AcInstallRelease::Find(Executable(TEXT("2026.12.12.1")), false, Unknown);
		TestTrue(FString::Printf(TEXT("the install's channel under '%s'"), Unknown),
			Ignored.IsSet() && Ignored->Channel == TEXT("test") && Ignored->InstalledChannel == TEXT("test"));
	}
	const TOptional<FAcInstallRelease> Older = AcInstallRelease::Find(Executable(TEXT("2026.12.11.123456")), false);
	TestTrue(TEXT("another release, with no channel of its own"), Older.IsSet() && Older->Channel.IsEmpty());
	TestFalse(TEXT("the editor"), AcInstallRelease::Find(Executable(TEXT("2026.12.12.1")), true).IsSet());
	for (const TCHAR* Bad : {TEXT("2026.12.12.0"), TEXT("2026.12.12.01"), TEXT("2026.1.12.1"), TEXT("2026.12.12.1234567"),
		TEXT("2026.12.12"), TEXT("2026.12.12.1.1"), TEXT("2026.12.x2.1"), TEXT("dev")})
	{
		TestFalse(FString::Printf(TEXT("not a release version: '%s'"), Bad),
			AcInstallRelease::Find(Executable(Bad), false).IsSet());
	}
	return true;
}

#endif
