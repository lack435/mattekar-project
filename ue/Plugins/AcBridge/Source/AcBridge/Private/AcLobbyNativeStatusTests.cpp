#include "AcLobbyNativeStatus.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcCharacterGenerationDat.h"
#include "AcCore/AcDatOverlay.h"
#include "AcNativeSessionTypes.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "../../AcClientCoreTests/DatTestFile.h"

// #8013, #9910: structured status for server ends and login errors: short headline, one calm line, optional action
// button, verbatim server text behind "What the Server Said" (omitted when redundant) and shown whole when unknown.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyNativeDatMismatchBootTest,
	"Mattekar.Lobby.Native.DatMismatchBootExplained",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyNativeDatMismatchBootTest::RunTest(const FString& Parameters)
{
	const FString Boot = TEXT("You have been booted from Asheron's Call because The location you are attempting to "
		"enter is not present in your data files.");
	const FAcLobbyStatusMessage Custom = AcLobbyNativeStatus::DescribeServerEnd(Boot, TEXT("Dark Destiny"));
	TestEqual(TEXT("custom mismatch headline"), Custom.Headline.ToString(),
		FString(TEXT("Your data files don't match this server")));
	TestTrue(TEXT("custom mismatch explains update without cluttering sentence with folder name"),
		Custom.Detail.ToString().Contains(TEXT("updated")) && !Custom.Detail.ToString().Contains(TEXT("Dark Destiny")));
	TestEqual(TEXT("custom mismatch offers Choose Data Folder"), Custom.Action, EAcLobbyStatusAction::ChooseDataFolder);
	TestEqual(TEXT("custom mismatch preserves full server words for toggle"), Custom.ServerSaid.ToString(), Boot);

	const FAcLobbyStatusMessage Retail = AcLobbyNativeStatus::DescribeServerEnd(Boot, FString());
	TestEqual(TEXT("retail mismatch headline"), Retail.Headline.ToString(),
		FString(TEXT("Your data files don't match this server")));
	TestTrue(TEXT("retail mismatch tells player to download and choose folder"),
		Retail.Detail.ToString().Contains(TEXT("Download")));
	TestEqual(TEXT("retail mismatch offers Choose Data Folder"), Retail.Action, EAcLobbyStatusAction::ChooseDataFolder);
	TestEqual(TEXT("retail mismatch preserves full server words"), Retail.ServerSaid.ToString(), Boot);

	const FString Conduct = TEXT("You have been booted from Asheron's Call for Code of Conduct Violations. "
		"Scheduled maintenance starts at 04:00 UTC and every character will be saved before disconnect.");
	const FAcLobbyStatusMessage Unknown = AcLobbyNativeStatus::DescribeServerEnd(Conduct, TEXT("Dark Destiny"));
	TestEqual(TEXT("unknown server end uses calm headline"), Unknown.Headline.ToString(),
		FString(TEXT("The server ended the session")));
	TestEqual(TEXT("unknown server text is shown whole without truncation"), Unknown.Detail.ToString(), Conduct);
	TestTrue(TEXT("unknown server text is not duplicated behind the toggle"), Unknown.ServerSaid.IsEmpty());
	TestEqual(TEXT("unknown server end offers no button"), Unknown.Action, EAcLobbyStatusAction::None);

	const FAcLobbyStatusMessage GdleHint = AcLobbyNativeStatus::DescribeError(EAcNativeSessionError::NoServerResponse, true);
	TestEqual(TEXT("GDLE hint headline"), GdleHint.Headline.ToString(), FString(TEXT("The server didn't respond")));
	TestTrue(TEXT("GDLE hint detail names GDLE"), GdleHint.Detail.ToString().Contains(TEXT("GDLE")));
	TestEqual(TEXT("GDLE hint offers Server Settings"), GdleHint.Action, EAcLobbyStatusAction::ServerSettings);

	const FAcLobbyStatusMessage DatRefused = AcLobbyNativeStatus::DescribeError(EAcNativeSessionError::DatNegotiation, false);
	TestEqual(TEXT("DAT negotiation refusal offers Choose Data Folder"),
		DatRefused.Action, EAcLobbyStatusAction::ChooseDataFolder);

	const FAcLobbyStatusMessage Unavailable = AcLobbyNativeStatus::DescribeDatProblem(FString());
	TestFalse(TEXT("unavailable folder has headline"), Unavailable.Headline.IsEmpty());
	TestEqual(TEXT("unavailable folder offers Choose Data Folder"),
		Unavailable.Action, EAcLobbyStatusAction::ChooseDataFolder);
	return true;
}

// #9810, #9910: a classic GDL server refuses most characters made from a later version's data files and says nothing useful,
// so the login says it concisely with Choose Data Folder, and only when the files are surely later ones.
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
	const FAcLobbyStatusMessage Retail = AcLobbyNativeStatus::DescribeClassicServerDats(Root / TEXT("Later"), FString());
	TestFalse(TEXT("the retail folder's later files have a short headline"), Retail.Headline.IsEmpty());
	TestTrue(TEXT("and say Play works a second time"), Retail.Detail.ToString().Contains(TEXT("Play again")));
	TestEqual(TEXT("and offer Choose Data Folder"), Retail.Action, EAcLobbyStatusAction::ChooseDataFolder);
	const FAcLobbyStatusMessage Custom = AcLobbyNativeStatus::DescribeClassicServerDats(Root / TEXT("Later"), TEXT("My files"));
	TestEqual(TEXT("custom folder warning uses the same short structured message"), Custom, Retail);
	return true;
}

#endif
