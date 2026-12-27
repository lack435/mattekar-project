#include "AcLobbyNativeStatus.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatOverlay.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "../../AcClientCoreTests/DatTestFile.h"

// #8013: a server that boots a login because the player's DATs lack its locations (its data files updated) gets a
// sentence that says what to do, with the server's own words kept; any other boot reads as the server sent it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyNativeDatMismatchBootTest,
	"Mattekar.Lobby.Native.DatMismatchBootExplained",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyNativeDatMismatchBootTest::RunTest(const FString& Parameters)
{
	const FString Boot = TEXT("You have been booted from Asheron's Call because The location you are attempting to "
		"enter is not present in your data files.");
	const FString Custom = AcLobbyNativeStatus::DescribeServerEnd(Boot, TEXT("Dark Destiny")).ToString();
	TestTrue(TEXT("a custom folder is named"), Custom.Contains(TEXT("\"Dark Destiny\"")));
	TestTrue(TEXT("with what to do"), Custom.Contains(TEXT("Download the server's current data files")));
	TestTrue(TEXT("and the server's own words"), Custom.EndsWith(Boot));

	const FString Retail = AcLobbyNativeStatus::DescribeServerEnd(Boot, FString()).ToString();
	TestTrue(TEXT("the retail folder says the same without a folder name"),
		Retail.Contains(TEXT("your Asheron's Call data files")) && Retail.EndsWith(Boot));

	const FString Conduct = TEXT("You have been booted from Asheron's Call for Code of Conduct Violations.");
	TestEqual(TEXT("any other boot is the server's text"),
		AcLobbyNativeStatus::DescribeServerEnd(Conduct, TEXT("Dark Destiny")).ToString(), Conduct);
	return true;
}

// #9810: a classic GDL server refuses most characters made from a later version's data files and says nothing useful,
// so the login says it, and only when the files are surely later ones.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyNativeClassicServerDatsTest,
	"Mattekar.Lobby.Native.ClassicServerDatsExplained",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyNativeClassicServerDatsTest::RunTest(const FString& Parameters)
{
	if (AcCore::IsDatOverlayActive())
	{
		// A native DAT opens through the live server's overlay, whose records would replace the fixture's.
		AddWarning(TEXT("A native session's DAT overlay is active: the classic server data check is skipped"));
		return true;
	}
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectIntermediateDir()) /
		TEXT("Automation") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	const auto WriteDats = [&Root](const TCHAR* Folder, uint32 SkillId)
	{
		std::vector<uint8> SkillTable;
		AcCoreTest::AppendWords(SkillTable, {AcCore::CharacterSkillTableDatId, 1, SkillId});
		SkillTable.insert(SkillTable.end(), 8, 0); // Empty description and name (packed, each padded to a word).
		AcCoreTest::AppendWords(SkillTable, {0x06000001, 4, 8, 1, 1, 1, 0, 0, 0, 0, 0, 0});
		SkillTable.insert(SkillTable.end(), 3 * sizeof(double), 0); // Scaling.
		const FString Directory = Root / Folder;
		return IFileManager::Get().MakeDirectory(*Directory, true) &&
			AcCoreTest::WriteMovementDat(*(Directory / TEXT("client_portal.dat")),
				{{AcCore::CharacterSkillTableDatId, SkillTable}});
	};
	constexpr uint32 Sword = 11;
	constexpr uint32 HeavyWeapons = 44;
	if (!TestTrue(TEXT("write the two portal DATs"),
		WriteDats(TEXT("Early"), Sword) && WriteDats(TEXT("Later"), HeavyWeapons)))
	{
		return false;
	}
	TestTrue(TEXT("the server's own version says nothing"),
		AcLobbyNativeStatus::DescribeClassicServerDats(Root / TEXT("Early"), TEXT("Classic")).IsEmpty());
	TestTrue(TEXT("nor do files that cannot be read"),
		AcLobbyNativeStatus::DescribeClassicServerDats(Root / TEXT("Missing"), FString()).IsEmpty());
	TestTrue(TEXT("the retail folder's later files are explained"),
		AcLobbyNativeStatus::DescribeClassicServerDats(Root / TEXT("Later"), FString()).ToString()
			.Contains(TEXT("your Asheron's Call data files")));
	TestTrue(TEXT("and a custom folder's by its name"),
		AcLobbyNativeStatus::DescribeClassicServerDats(Root / TEXT("Later"), TEXT("My files")).ToString()
			.Contains(TEXT("\"My files\"")));
	return true;
}

#endif
