#include "AcPreWorldScreenInternal.h"

#include "AcInstallRelease.h"
#include "AcTextStyle.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"

static FText ResolveBuildStamp(const FString& ExecutablePath, bool bIsEditor,
	const TCHAR* CommandLine = FCommandLine::Get())
{
	const TOptional<FAcInstallRelease> Release = AcInstallRelease::Find(ExecutablePath, bIsEditor, CommandLine);
	if (!Release.IsSet())
	{
		return NSLOCTEXT("MattekarPreWorld", "DevBuildStamp", "dev");
	}
	if (Release->Channel.IsEmpty())
	{
		return FText::AsCultureInvariant(Release->Version);
	}
	if (Release->InstalledChannel.IsEmpty())
	{
		return FText::Format(NSLOCTEXT("MattekarPreWorld", "FlavorOnlyBuildStamp", "{0} (as {1})"),
			FText::AsCultureInvariant(Release->Version), FText::AsCultureInvariant(Release->Channel));
	}
	if (Release->Channel != Release->InstalledChannel)
	{
		return FText::Format(NSLOCTEXT("MattekarPreWorld", "FlavorBuildStamp", "{0} ({1}, as {2})"),
			FText::AsCultureInvariant(Release->Version), FText::AsCultureInvariant(Release->InstalledChannel),
			FText::AsCultureInvariant(Release->Channel));
	}
	return FText::Format(NSLOCTEXT("MattekarPreWorld", "ReleaseBuildStamp", "{0} ({1})"),
		FText::AsCultureInvariant(Release->Version), FText::AsCultureInvariant(Release->Channel));
}

UTextBlock* AcPreWorldScreenPrivate::AddBuildStamp(UWidgetTree& Tree, UHorizontalBox& Header, FName Name)
{
	static const FText Stamp = ResolveBuildStamp(FPlatformProcess::ExecutablePath(), GIsEditor);
	UTextBlock* Text = AcTextStyle::MakeText(&Tree, Name, Stamp, AcTextStyle::EAcTextRole::Caption,
		AcTextStyle::EAcTextSurface::Shell);
	AcTextStyle::RegisterTextColor(Text, AcTextStyle::EAcPaletteRole::TextMuted);
	// A caption wraps by default, and this one then broke where its row was first laid out narrow (#10097).
	Text->SetAutoWrapText(false);
	Text->SetVisibility(ESlateVisibility::HitTestInvisible);
	UHorizontalBoxSlot* Slot = Header.AddChildToHorizontalBox(Text);
	Slot->SetVerticalAlignment(VAlign_Center);
	Slot->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	return Text;
}

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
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
	TestEqual(TEXT("Test build played as beta"),
		ResolveBuildStamp(TestExecutable, false, TEXT("-MattekarFlavor=beta")).ToString(),
		FString(TEXT("2026.12.09.2 (test, as beta)")));
	TestEqual(TEXT("Test build played as test"),
		ResolveBuildStamp(TestExecutable, false, TEXT("-MattekarFlavor=test")).ToString(),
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
	TestEqual(TEXT("A flavor still shows then"),
		ResolveBuildStamp(TestExecutable, false, TEXT("-MattekarFlavor=beta")).ToString(),
		FString(TEXT("2026.12.09.2 (as beta)")));
	TestTrue(TEXT("Remove the install state"), IFileManager::Get().Delete(*BetaCurrent));
	TestEqual(TEXT("Without install state the version still shows"),
		ResolveBuildStamp(BetaExecutable, false).ToString(), FString(TEXT("2026.12.09.2")));
	return true;
}

#endif
