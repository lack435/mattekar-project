#include "AcPreWorldScreenInternal.h"

#include "AcTextStyle.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "CoreGlobals.h"
#include "Dom/JsonObject.h"
#include "HAL/PlatformProcess.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

static FText ResolveBuildStamp(const FString& ExecutablePath, bool bIsEditor)
{
	const FText Dev = NSLOCTEXT("MattekarPreWorld", "DevBuildStamp", "dev");
	if (bIsEditor)
	{
		return Dev;
	}

	// Setup verifies a signed release before installing its files under versions/<version>.
	// Derive the version from the running payload's location, even if an update moved current.json.
	FString VersionDirectory = FPaths::GetPath(ExecutablePath);
	for (const TCHAR* Directory : {TEXT("Win64"), TEXT("Binaries"), TEXT("Mattekar"), TEXT("game")})
	{
		if (!FPaths::GetCleanFilename(VersionDirectory).Equals(Directory, ESearchCase::IgnoreCase))
		{
			return Dev;
		}
		VersionDirectory = FPaths::GetPath(VersionDirectory);
	}
	const FString VersionsDirectory = FPaths::GetPath(VersionDirectory);
	const FString Version = FPaths::GetCleanFilename(VersionDirectory);
	static const FRegexPattern VersionPattern(TEXT("^[0-9]{4}\\.[0-9]{2}\\.[0-9]{2}\\.[1-9][0-9]{0,5}\\z"));
	FRegexMatcher VersionMatcher(VersionPattern, Version);
	if (!FPaths::GetCleanFilename(VersionsDirectory).Equals(TEXT("versions"), ESearchCase::IgnoreCase)
		|| !VersionMatcher.FindNext())
	{
		return Dev;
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
		&& CurrentVersion == Version && Current->TryGetStringField(TEXT("channel"), Channel)
		&& (Channel.Equals(TEXT("test"), ESearchCase::CaseSensitive)
			|| Channel.Equals(TEXT("beta"), ESearchCase::CaseSensitive)
			|| Channel.Equals(TEXT("stable"), ESearchCase::CaseSensitive)))
	{
		return FText::Format(NSLOCTEXT("MattekarPreWorld", "ReleaseBuildStamp", "{0} ({1})"),
			FText::AsCultureInvariant(Version), FText::AsCultureInvariant(Channel));
	}
	return FText::AsCultureInvariant(Version);
}

UTextBlock* AcPreWorldScreenPrivate::AddBuildStamp(UWidgetTree& Tree, UHorizontalBox& Header, FName Name)
{
	static const FText Stamp = ResolveBuildStamp(FPlatformProcess::ExecutablePath(), GIsEditor);
	UTextBlock* Text = AcTextStyle::MakeText(&Tree, Name, Stamp, AcTextStyle::EAcTextRole::Caption,
		AcTextStyle::EAcTextSurface::Shell);
	AcTextStyle::RegisterTextColor(Text, AcTextStyle::EAcPaletteRole::TextMuted);
	Text->SetVisibility(ESlateVisibility::HitTestInvisible);
	UHorizontalBoxSlot* Slot = Header.AddChildToHorizontalBox(Text);
	Slot->SetVerticalAlignment(VAlign_Center);
	Slot->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	return Text;
}

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcPreWorldBuildStampTest, "Mattekar.UI.PreWorld.BuildStamp",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcPreWorldBuildStampTest::RunTest(const FString&)
{
	const FString Root = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Automation"), FGuid::NewGuid().ToString());
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const FString TestRoot = FPaths::Combine(Root, TEXT("TestInstall"));
	const FString BetaRoot = FPaths::Combine(Root, TEXT("BetaInstall"));
	const TCHAR* PayloadPath = TEXT("versions/2026.12.09.2/game/Mattekar/Binaries/Win64/Mattekar-Win64-Shipping.exe");
	const FString TestExecutable = FPaths::Combine(TestRoot, PayloadPath);
	const FString BetaExecutable = FPaths::Combine(BetaRoot, PayloadPath);
	const FString TestCurrent = FPaths::Combine(TestRoot, TEXT("current.json"));
	const FString BetaCurrent = FPaths::Combine(BetaRoot, TEXT("current.json"));
	if (!TestTrue(TEXT("Install test and beta state"),
		IFileManager::Get().MakeDirectory(*TestRoot, true)
		&& IFileManager::Get().MakeDirectory(*BetaRoot, true)
		&& FFileHelper::SaveStringToFile(TEXT("{\"version\":\"2026.12.09.2\",\"channel\":\"test\"}"), *TestCurrent)
		&& FFileHelper::SaveStringToFile(TEXT("{\"version\":\"2026.12.09.2\",\"channel\":\"beta\"}"), *BetaCurrent)))
	{
		return false;
	}

	TestEqual(TEXT("Installed test build"), ResolveBuildStamp(TestExecutable, false).ToString(),
		FString(TEXT("2026.12.09.2 (test)")));
	TestEqual(TEXT("Same payload promoted to beta"), ResolveBuildStamp(BetaExecutable, false).ToString(),
		FString(TEXT("2026.12.09.2 (beta)")));
	TestEqual(TEXT("Editor uses dev even in a release directory"), ResolveBuildStamp(BetaExecutable, true).ToString(),
		FString(TEXT("dev")));
	TestEqual(TEXT("Unreleased package uses dev"), ResolveBuildStamp(FPaths::Combine(Root,
		TEXT("Local/game/Mattekar/Binaries/Win64/Mattekar-Win64-Shipping.exe")), false).ToString(), FString(TEXT("dev")));
	TestTrue(TEXT("Move the test install to a newer version"),
		FFileHelper::SaveStringToFile(TEXT("{\"version\":\"2026.12.10.1\",\"channel\":\"test\"}"), *TestCurrent));
	TestEqual(TEXT("The stamp keeps the running version when the install advances"),
		ResolveBuildStamp(TestExecutable, false).ToString(), FString(TEXT("2026.12.09.2")));
	TestTrue(TEXT("Remove the install state"), IFileManager::Get().Delete(*BetaCurrent));
	TestEqual(TEXT("Without install state the version still shows"),
		ResolveBuildStamp(BetaExecutable, false).ToString(), FString(TEXT("2026.12.09.2")));
	return true;
}

#endif
