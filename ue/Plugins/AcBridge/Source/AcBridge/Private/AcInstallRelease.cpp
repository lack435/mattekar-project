#include "AcInstallRelease.h"

#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AcInstallRelease
{
	TOptional<FAcInstallRelease> Find(const FString& ExecutablePath, bool bIsEditor)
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
		static const FRegexPattern VersionPattern(TEXT("^[0-9]{4}\\.[0-9]{2}\\.[0-9]{2}\\.[1-9][0-9]{0,5}\\z"));
		FRegexMatcher VersionMatcher(VersionPattern, Release.Version);
		if (!FPaths::GetCleanFilename(VersionsDirectory).Equals(TEXT("versions"), ESearchCase::IgnoreCase)
			|| !VersionMatcher.FindNext())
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
			&& (Channel.Equals(TEXT("test"), ESearchCase::CaseSensitive)
				|| Channel.Equals(TEXT("beta"), ESearchCase::CaseSensitive)
				|| Channel.Equals(TEXT("stable"), ESearchCase::CaseSensitive)))
		{
			Release.Channel = Channel;
		}
		return Release;
	}

	const TOptional<FAcInstallRelease>& Current()
	{
		static const TOptional<FAcInstallRelease> Release = Find(FPlatformProcess::ExecutablePath(), GIsEditor);
		return Release;
	}
}
