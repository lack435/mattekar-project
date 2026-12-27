#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

using FAcNativeCreationTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeCreationTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeCreationTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker()
	{
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			*ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM), TEXT("127.0.0.1"), 9000,
			TEXT("fixture"), Password, FString());
		Worker->Phase = EAcNativeSessionPhase::CharacterList;
		Worker->Update.Phase = Worker->Phase;
		Worker->Update.AllowedCharacters = 1;
		return Worker;
	}
	static FAcNativeSessionUpdate Read(const FAcNativeSessionWorker& Worker) { return Worker.Update; }
	static void MarkSent(FAcNativeSessionWorker& Worker)
	{
		Worker.QueuedCharacterCreation.reset();
		Worker.CharacterCreationDeadline = 100.0;
	}
	static void Refuse(FAcNativeSessionWorker& Worker, uint32 Result = 3)
	{
		const uint32 Words[] = {0xF643, Result};
		Worker.ObserveCharacterCreation(reinterpret_cast<const uint8*>(Words), sizeof(Words));
	}
	static void Accept(FAcNativeSessionWorker& Worker)
	{
		const uint8 Bytes[] = {0x43, 0xF6, 0, 0, 1, 0, 0, 0, 0x56, 4, 0, 0x50,
			3, 0, 'B', 'e', 'a', 0, 0, 0, 0, 0, 0, 0};
		Worker.ObserveCharacterCreation(Bytes, sizeof(Bytes));
	}
	static void Expire(FAcNativeSessionWorker& Worker) { Worker.PumpCharacterCreation(101.0); }
	static void DeleteEntry(FAcNativeSessionWorker& Worker) { Worker.Update.Characters[0].bDeleted = true; }
	static void SetLoginAccount(FAcNativeSessionWorker& Worker, const std::string& Account)
	{
		Worker.AccountBytes = Account;
	}
	static void ReceiveRoster(FAcNativeSessionWorker& Worker, const std::string& Account, bool bAfterDatEnd)
	{
		std::vector<uint8> Bytes = {0x58, 0xF6, 0, 0, 0, 0, 0, 0,
			0, 0, 0, 0, 0, 0, 0, 0, 20, 0, 0, 0};
		Bytes.push_back(static_cast<uint8>(Account.size()));
		Bytes.push_back(0);
		Bytes.insert(Bytes.end(), Account.begin(), Account.end());
		Bytes.resize((Bytes.size() + 3) & ~size_t{3});
		Bytes.insert(Bytes.end(), {1, 0, 0, 0, 1, 0, 0, 0});
		Worker.bSentDatEnd = bAfterDatEnd;
		Worker.HandleMessage(Bytes.data(), Bytes.size(), 0, 1.0);
	}
	static void PublishPendingRoster(FAcNativeSessionWorker& Worker)
	{
		Worker.PublishRoster(*Worker.PendingRoster);
		Worker.PendingRoster.reset();
	}
	static FString CreateAccount(const FAcNativeSessionWorker& Worker)
	{
		const std::vector<uint8> Bytes = AcCore::EncodeCharacterCreate(Worker.AccountBytes, AcCore::FCharacterCreation{});
		const uint16 Length = Bytes[4] | (static_cast<uint16>(Bytes[5]) << 8);
		const FUTF8ToTCHAR Account(reinterpret_cast<const ANSICHAR*>(Bytes.data() + 6), Length);
		return FString(Account.Length(), Account.Get());
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterCreationAccountTest,
	"Mattekar.NativeCore.Session.CharacterCreationAccount",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterCreationAccountTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeCreationTestAccess;
	TUniquePtr<FAcNativeSessionWorker> First = Access::MakeWorker();
	Access::SetLoginAccount(*First, "FirstLogin");
	Access::ReceiveRoster(*First, "firstlogin", true);
	TestEqual(TEXT("create uses the server account rather than the login spelling"),
		Access::CreateAccount(*First), FString(TEXT("firstlogin")));

	// A server switch creates a new connection. Its roster may wait for DAT negotiation.
	TUniquePtr<FAcNativeSessionWorker> Second = Access::MakeWorker();
	Access::SetLoginAccount(*Second, "MixedLogin");
	Access::ReceiveRoster(*Second, "server-account", false);
	Access::PublishPendingRoster(*Second);
	TestEqual(TEXT("the new connection uses its own deferred server identity"),
		Access::CreateAccount(*Second), FString(TEXT("server-account")));
	TestEqual(TEXT("another connection cannot change the first identity"),
		Access::CreateAccount(*First), FString(TEXT("firstlogin")));
	Access::ReceiveRoster(*Second, "refreshed-account", true);
	TestEqual(TEXT("returning to the roster refreshes the account for later creation"),
		Access::CreateAccount(*Second), FString(TEXT("refreshed-account")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterCreationLifecycleTest,
	"Mattekar.NativeCore.Session.CharacterCreation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterCreationLifecycleTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeCreationTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	AcCore::FCharacterCreation Choice;
	uint32 First = 0;
	uint32 Second = 0;
	TestTrue(TEXT("empty roster admits one request"), Worker->RequestCreateCharacter(Choice, First));
	TestTrue(TEXT("request has a nonzero identity"), First != 0);
	TestFalse(TEXT("a second click cannot send another creation"), Worker->RequestCreateCharacter(Choice, Second));
	Access::MarkSent(*Worker);
	Access::Refuse(*Worker);
	FAcNativeSessionUpdate Update = Access::Read(*Worker);
	TestTrue(TEXT("server refusal is retained"), Update.Creation.State == EState::Rejected && Update.Creation.ServerResult == 3);
	TestTrue(TEXT("name refusal explains what to change"), Update.Creation.Message.Contains(TEXT("name is unavailable")));
	TestEqual(TEXT("refusal does not invent a character"), Update.Characters.Num(), 0);
	TestTrue(TEXT("refusal permits a new request"), Worker->RequestCreateCharacter(Choice, Second));
	TestTrue(TEXT("retry has a fresh request identity"), Second != First);
	Access::MarkSent(*Worker);
	Access::Accept(*Worker);
	Update = Access::Read(*Worker);
	TestTrue(TEXT("server success completes creation"), Update.Creation.State == EState::Succeeded);
	TestEqual(TEXT("accepted server identity is published"), Update.Creation.CharacterId, 0x50000456u);
	TestEqual(TEXT("accepted server name is published"), Update.Characters[0].Name, FString(TEXT("Bea")));
	Access::Accept(*Worker);
	TestEqual(TEXT("a repeated response does not duplicate the roster"), Access::Read(*Worker).Characters.Num(), 1);
	TestFalse(TEXT("full roster refuses creation"), Worker->RequestCreateCharacter(Choice, First));
	Access::DeleteEntry(*Worker);
	TestTrue(TEXT("deleted entry does not consume an active slot"), Worker->RequestCreateCharacter(Choice, First));
	Access::MarkSent(*Worker);
	Access::Expire(*Worker);
	TestTrue(TEXT("unanswered creation becomes indeterminate"), Access::Read(*Worker).Creation.State == EState::Indeterminate);
	TestFalse(TEXT("unknown server outcome cannot be retried automatically"), Worker->RequestCreateCharacter(Choice, Second));
	Access::Accept(*Worker);
	TestTrue(TEXT("late success still settles an unanswered request"), Access::Read(*Worker).Creation.State == EState::Succeeded);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeCharacterCreationRefusalsTest,
	"Mattekar.NativeCore.Session.CharacterCreationRefusals",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeCharacterCreationRefusalsTest::RunTest(const FString& Parameters)
{
	using Access = FAcNativeCreationTestAccess;
	using EState = FAcNativeSessionUpdate::FCharacterMutationResult::EState;
	TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker();
	AcCore::FCharacterCreation Choice;
	for (const uint32 Result : {0u, 2u, 3u, 4u, 5u, 6u, 7u, 99u})
	{
		uint32 Request = 0;
		TestTrue(TEXT("each refusal allows an explicit retry"), Worker->RequestCreateCharacter(Choice, Request));
		Access::MarkSent(*Worker);
		Access::Refuse(*Worker, Result);
		const FAcNativeSessionUpdate Update = Access::Read(*Worker);
		TestTrue(TEXT("all failure codes settle without timing out"), Update.Creation.State == EState::Rejected);
		TestEqual(TEXT("raw failure code is preserved"), Update.Creation.ServerResult, Result);
		TestEqual(TEXT("refusal leaves roster unchanged"), Update.Characters.Num(), 0);
		const FString Expected = Result == 3 ? TEXT("unavailable") : Result == 4 ? TEXT("not permitted") :
			Result == 5 ? TEXT("may not match the server's") : Result == 7 ? TEXT("administrator permission") : FString::Printf(TEXT("result %u"), Result);
		TestTrue(TEXT("missing language DAT still gives a specific fallback"), Update.Creation.Message.Contains(Expected));
	}
	return true;
}

#endif
