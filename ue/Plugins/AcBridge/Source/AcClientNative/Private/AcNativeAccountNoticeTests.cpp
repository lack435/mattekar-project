#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcUiStrings.h"
#include "AcTestScratch.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "SocketSubsystem.h"
#include "../../AcClientCoreTests/DatTestFile.h"

#include <initializer_list>

using FAcNativeAccountNoticeTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeAccountNoticeTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeAccountNoticeTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(EAcNativeSessionPhase Phase, const FString& DatDirectory = FString(),
		bool bGdleServer = false)
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, DatDirectory, false, FString(), bGdleServer);
		Worker->PlayerId = 0x50001234;
		Worker->Publish(Phase);
		return Worker;
	}

	/** The server has not answered the login request, and it was sent again. */
	static void RepeatLogin(FAcNativeSessionWorker& Worker)
	{
		AcCore::FTransportLogon Auth;
		Auth.Version = "1802";
		Auth.Account = "fixture";
		Worker.Connection.BeginLogin({{127, 0, 0, 1}, 9000}, Auth, 1.0);
		Worker.Connection.Advance(4.0);
	}

	static void Inbound(FAcNativeSessionWorker& Worker, std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0, 5.0);
	}

	static void Finish(FAcNativeSessionWorker& Worker)
	{
		Worker.Finish(Worker.Error);
	}

	static FString LastLine(const FAcNativeSessionWorker& Worker)
	{
		return Worker.UiEvents.IsEmpty() ? FString() : std::get<FAcNativeGameplayText>(Worker.UiEvents.Last().Payload).Text;
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeAccountNoticeTest,
	"Mattekar.NativeCore.Gameplay.AccountNotices",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeAccountNoticeTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeAccountNoticeTestAccess;
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::Connecting,
		EAcNativeSessionPhase::CharacterList, EAcNativeSessionPhase::InWorld})
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(Phase);
		Access::Inbound(*Worker, {0xF7DC, 0x21250002});
		FAcNativeSessionUpdate Update;
		TestTrue(TEXT("boot reason is published before world teardown"), Worker->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Closing && Update.Error == EAcNativeSessionError::AccountBooted &&
			Update.ErrorText == TEXT("You have been booted from Asheron's Call%!.") );
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, AcCore::CharacterErrorServerCrash});
		Access::Inbound(*Worker, {0xF7C1, 0, 0});
		Access::Finish(*Worker);
		TestTrue(TEXT("later session-end and account notices preserve the original reason"), Worker->Poll(Update) &&
			Update.Phase == EAcNativeSessionPhase::Failed && Update.Error == EAcNativeSessionError::AccountBooted &&
			Update.ErrorText == TEXT("You have been booted from Asheron's Call%!.") );
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(EAcNativeSessionPhase::CharacterList);
	FAcNativeSessionUpdate Update;
	for (const EAcNativeSessionPhase Phase : {EAcNativeSessionPhase::CharacterList, EAcNativeSessionPhase::InWorld})
	{
		Worker = Access::MakeWorker(Phase);
		Update = {};
		Worker->Poll(Update);
		Access::Inbound(*Worker, {0xF651, 60});
		TestFalse(TEXT("subscription notice does not change lobby state"), Worker->Poll(Update));
		TestTrue(TEXT("subscription leaves the session open with no player-visible line"),
			Update.Phase == Phase && Update.Error == EAcNativeSessionError::None &&
			Update.ErrorText.IsEmpty() && Access::LastLine(*Worker).IsEmpty());
	}
	for (const uint32 Error : {1u, 4u, 8u, 9u, 14u, 24u, 5u, 11u, 13u})
	{
		Worker = Access::MakeWorker(EAcNativeSessionPhase::InWorld);
		Update = {};
		Worker->Poll(Update);
		Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, Error});
		Worker->Poll(Update);
		const bool bEnds = Error != 5u && Error != 11u && Error != 13u;
		TestEqual(FString::Printf(TEXT("character error %u ends a session in the world as retail does"), Error),
			Update.Phase == EAcNativeSessionPhase::Closing && Update.Error == EAcNativeSessionError::ConnectionLost, bEnds);
		TestEqual(TEXT("the lobby is told why a session in the world ended"), !Update.ErrorText.IsEmpty(), bEnds);
		TestFalse(TEXT("a player thrown out of the world is not told to wait and press Play"),
			Update.ErrorText.Contains(TEXT("If you just quit")));
	}
	for (const int32 Seconds : {0, -1, 120})
	{
		Worker = Access::MakeWorker(EAcNativeSessionPhase::InWorld);
		Update = {};
		Access::Inbound(*Worker, {0xF7C1, static_cast<uint32>(Seconds), 0});
		TestTrue(TEXT("ban closes with a retained status"), Worker->Poll(Update) &&
			Update.Error == EAcNativeSessionError::AccountBanned && !Update.ErrorText.IsEmpty());
		TestTrue(TEXT("positive ban duration is temporary"), Seconds > 0
			? Update.ErrorText.StartsWith(TEXT("You have been banned until "))
			: Update.ErrorText == TEXT("You have been banned from Asheron's Call."));
	}
	Worker = Access::MakeWorker(EAcNativeSessionPhase::InWorld);
	Update = {};
	Access::Inbound(*Worker, {0xF7DC, 0});
	TestTrue(TEXT("empty boot reason uses the retail fallback"), Worker->Poll(Update) &&
		Update.ErrorText == TEXT("You have been booted from Asheron's Call for Code of Conduct Violations."));
	for (const TPair<bool, bool>& Case : {TPair<bool, bool>{false, true}, TPair<bool, bool>{true, false}, TPair<bool, bool>{true, true}})
	{
		const bool bGdleServer = Case.Key;
		const bool bRepeated = Case.Value;
		Worker = Access::MakeWorker(EAcNativeSessionPhase::Connecting, FString(), bGdleServer);
		if (bRepeated)
		{
			Access::RepeatLogin(*Worker);
		}
		Update = {};
		Access::Inbound(*Worker, {0xF7DC, 0});
		TestTrue(TEXT("only a GDL server's boot after a repeated login request also says that trying again helps"),
			Worker->Poll(Update) &&
			Update.ErrorText.StartsWith(TEXT("You have been booted from Asheron's Call for Code of Conduct Violations.")) &&
			Update.ErrorText.Contains(TEXT("Trying again")) == (bGdleServer && bRepeated));
	}
	return true;
}

// #9655: the character list's own refusals come from the player's DATs too, from the same string table as the others.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterErrorTextTest,
	"Mattekar.NativeCore.Gameplay.CharacterErrorText",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterErrorTextTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeAccountNoticeTestAccess;
	constexpr uint32 MasterMapId = 0x25000000;
	constexpr uint32 TableMapId = 0x25000001;
	constexpr uint32 TableId = 0x23000001;
	const FString Directory = FPaths::Combine(AcTestScratch::Dir(), FGuid::NewGuid().ToString(EGuidFormats::Digits).Left(8));
	IFileManager::Get().MakeDirectory(*Directory, true);
	const auto MakeMap = [](uint32 Id, uint32 Key, uint32 Value)
	{
		std::vector<uint8> Bytes;
		AcCoreTest::AppendWords(Bytes, {Id});
		Bytes.insert(Bytes.end(), {0, 1}); // One client ID mapping.
		AcCoreTest::AppendWords(Bytes, {Key, Value});
		Bytes.insert(Bytes.end(), {0, 0, 0, 0, 0, 0}); // Empty client names and internal tables.
		return Bytes;
	};
	std::vector<uint8> Strings;
	AcCoreTest::AppendWords(Strings, {TableId, 1});
	Strings.insert(Strings.end(), {0, 1}); // One row of one piece, "Old".
	AcCoreTest::AppendWords(Strings, {AcCore::HashUiStringToken("ID_CHAR_ERROR_ENTER_GAME_OLD_CHARACTER"), 0, 1});
	Strings.insert(Strings.end(), {3, 'O', 0, 'l', 0, 'd', 0});
	AcCoreTest::AppendWords(Strings, {0});
	Strings.push_back(0);
	const std::filesystem::path Folder(*Directory);
	if (!TestTrue(TEXT("authored DAT fixture"), AcCoreTest::WriteMovementDat(Folder / "client_portal.dat",
			{{MasterMapId, MakeMap(MasterMapId, 4, TableMapId)}, {TableMapId, MakeMap(TableMapId, 0x10000002, TableId)}}) &&
		AcCoreTest::WriteMovementDat(Folder / "client_local_English.dat", {{TableId, Strings}})))
	{
		return false;
	}
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(EAcNativeSessionPhase::Entering, Directory);
	Access::Inbound(*Worker, {AcCore::CharacterErrorMessageType, 17});
	FAcNativeSessionUpdate Update;
	Worker->Poll(Update);
	TestEqual(TEXT("a refused entry shows the player's own text"), Update.ErrorText, FString(TEXT("Old")));
	return true;
}

#endif
