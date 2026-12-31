#include "AcInstallMove.h"

#include "AcTestScratch.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcInstallMovePlayedTest, "Mattekar.Lobby.InstallMove.Played",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcInstallMovePlayedTest::RunTest(const FString&)
{
	const FString Root = AcTestScratch::Dir() / TEXT("install-move");
	const FString Note = Root / TEXT("move.played");
	IFileManager::Get().DeleteDirectory(*Root, false, true);
	IFileManager::Get().MakeDirectory(*Root, true);
	TestFalse(TEXT("a game outside an install notes nothing"), AcInstallMove::RecordPlayed(FString()));
	TestFalse(TEXT("nor does one in an install that was not moved"), AcInstallMove::RecordPlayed(Root));
	TestFalse(TEXT("no note then"), FPaths::FileExists(Note));
	TestTrue(TEXT("the move's record is there"), FFileHelper::SaveStringToFile(TEXT("{}"), *(Root / TEXT("move.json"))));
	TestTrue(TEXT("a moved install is noted"), AcInstallMove::RecordPlayed(Root));
	TestTrue(TEXT("where the front door looks"), FPaths::FileExists(Note));
	IFileManager::Get().DeleteDirectory(*Root, false, true);
	return true;
}

#endif
