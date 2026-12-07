#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcByteReader.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeLoginLobbyScenarioTest,
	"Mattekar.Lobby.Scenario.RecordedSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeLoginLobbyScenarioTest>
{
	static bool Run(FAcNativeLoginLobbyScenarioTest& Test, const FString& Parameters);
};

bool FAcNativeLoginLobbyScenarioTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeLoginLobbyScenarioTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeLoginLobbyScenarioTest>::Run(FAcNativeLoginLobbyScenarioTest& Test, const FString&)
{
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Lobby scenario peer"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!Test.TestTrue(TEXT("private loopback peer binds"), Peer && Peer->Bind(*Address)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const uint16 Port = static_cast<uint16>(Address->GetPort());
	FString Password;
	FAcNativeSessionWorker Worker(Sockets, TEXT("127.0.0.1"), Port, TEXT("MiXeDLogin"), Password, FString());
	Worker.Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Lobby scenario client"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Worker.SendAddress = &Destination.Get();
	// Synthetic transport negotiation; production credential-to-login setup is the live leg.
	// All subsequent messages go through the real session reducer.
	constexpr uint8 Challenge[] = {
		0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
		0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
		0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
	};
	constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
	const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, Port};
	const double Now = FPlatformTime::Seconds();
	if (!Test.TestTrue(TEXT("recorded challenge and confirmation connect"), Worker.Socket &&
		Worker.Connection.BeginLogin(Endpoint, {}, Now).State == AcCore::ETransportState::AwaitingConnect &&
		Worker.Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now).State == AcCore::ETransportState::AwaitingConfirmation &&
		Worker.Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected))
	{
		return false;
	}
	Worker.State = AcCore::ETransportState::Connected;
	Worker.bSentDatEnd = true;
	const auto Receive = [&Worker](std::initializer_list<uint32> Words)
	{
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words.begin()), Words.size() * sizeof(uint32), 0,
			FPlatformTime::Seconds());
	};
	constexpr uint32 Character = 0x50000456;
	const auto Roster = [&Worker](bool bCreated)
	{
		std::vector<uint8> Bytes = FAcNativeSessionWorker::Words({0xF658, 0, bCreated ? 1u : 0u});
		if (bCreated)
		{
			const std::vector<uint8> Identity = FAcNativeSessionWorker::Words({Character, 0x65420003, 0x61, 0});
			Bytes.insert(Bytes.end(), Identity.begin(), Identity.end());
		}
		const std::vector<uint8> Capacity = FAcNativeSessionWorker::Words({0, 20});
		Bytes.insert(Bytes.end(), Capacity.begin(), Capacity.end());
		const std::string CanonicalAccount = "mixedlogin";
		Bytes.push_back(static_cast<uint8>(CanonicalAccount.size()));
		Bytes.push_back(0);
		Bytes.insert(Bytes.end(), CanonicalAccount.begin(), CanonicalAccount.end());
		Bytes.resize((Bytes.size() + 3) & ~size_t{3});
		const std::vector<uint8> Trailer = FAcNativeSessionWorker::Words({1, 1});
		Bytes.insert(Bytes.end(), Trailer.begin(), Trailer.end());
		Worker.HandleMessage(Bytes.data(), Bytes.size(), 0, FPlatformTime::Seconds());
	};
	Roster(false);
	FAcNativeSessionUpdate Update;
	Worker.Poll(Update);
	Test.TestTrue(TEXT("the recorded handshake reaches an empty creatable roster"),
		Update.Phase == EAcNativeSessionPhase::CharacterList && Update.Characters.IsEmpty() && Update.AllowedCharacters == 20);
	AcCore::FCharacterCreation Choice;
	Choice.Name = "Bea";
	uint32 Request = 0;
	if (!Test.TestTrue(TEXT("creation is admitted after that login"), Worker.RequestCreateCharacter(Choice, Request)))
	{
		return false;
	}
	Test.TestFalse(TEXT("pending creation prevents entry"), Worker.RequestEnter(Character));
	// DAT validation/transmission is the live leg. Inspect the queued choice with the production codec,
	// then deliver the recorded response at the point where that outbound request has been sent.
	const std::vector<uint8> Creation = AcCore::EncodeCharacterCreate(Worker.AccountBytes, *Worker.QueuedCharacterCreation);
	AcCore::FByteReader CreationReader(Creation.data(), Creation.size());
	uint32 Type = 0;
	uint16 Length = 0;
	const uint8* AccountBytes = nullptr;
	if (!Test.TestTrue(TEXT("queued create encodes"), CreationReader.ReadU32(Type) && CreationReader.ReadU16(Length) &&
		CreationReader.ReadBytes(Length, AccountBytes)))
	{
		return false;
	}
	const FUTF8ToTCHAR Account(reinterpret_cast<const ANSICHAR*>(AccountBytes), Length);
	Test.TestEqual(TEXT("create opcode"), Type, uint32{0xF656});
	Test.TestEqual(TEXT("create uses server account spelling"), FString(Account.Length(), Account.Get()), FString(TEXT("mixedlogin")));
	Worker.QueuedCharacterCreation.reset();
	Worker.CharacterCreationDeadline = FPlatformTime::Seconds() + 30.0;
	Receive({0xF643, 1, Character, 0x65420003, 0x61, 0});
	Worker.Poll(Update);
	Test.TestTrue(TEXT("the response completes this creation on the same session"),
		Update.Creation.RequestId == Request && Update.Creation.State == FAcNativeSessionUpdate::FCharacterMutationResult::EState::Succeeded &&
		Update.Characters.Num() == 1 && Update.Characters[0].Id == Character);
	uint64 PreviousEntry = 0;
	for (int32 Entry = 0; Entry < 2; ++Entry)
	{
		Test.TestTrue(TEXT("created/returned character can enter"), Worker.RequestEnter(Character));
		Worker.PumpRequests(FPlatformTime::Seconds());
		Worker.Poll(Update);
		Test.TestTrue(TEXT("entry remains pending before LoginComplete"), Update.Phase == EAcNativeSessionPhase::Entering);
		Receive({0xF7DF});
		Receive({0xF7B0, Character, 1, 0x13, 0, 1, 0, Character, 0, 0, 0, 0, 0});
		Receive({0xF745, Character, 0x11, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x10, 0});
		Worker.Poll(Update);
		Test.TestTrue(TEXT("each LoginComplete publishes a fresh world entry"),
			Update.Phase == EAcNativeSessionPhase::InWorld && Update.ActiveCharacterId == Character && Update.WorldEntrySequence > PreviousEntry);
		PreviousEntry = Update.WorldEntrySequence;
		Test.TestTrue(TEXT("normal return to roster is admitted"), Worker.RequestCharacterLogoff());
		Worker.PumpRequests(FPlatformTime::Seconds());
		Worker.LogoffVisualStart = FPlatformTime::Seconds() - 1.0;
		Test.TestTrue(TEXT("presenter covers the current world before teardown"), Worker.RequestLogoffCovered(PreviousEntry));
		Receive({0xF653});
		Roster(true);
		Worker.PumpRequests(FPlatformTime::Seconds());
		Worker.Poll(Update);
		Test.TestTrue(TEXT("logoff returns the same connection to a usable roster"), Update.bLogoffConfirmed &&
			Update.Phase == EAcNativeSessionPhase::CharacterList && !Update.ActiveCharacterId && Update.Characters.Num() == 1);
		Test.TestFalse(TEXT("the preceding world cannot leak into re-entry"), Worker.IsCurrentWorldEntry(PreviousEntry));
	}
	// A separate attempt receives the server's account-in-use refusal, never a local substitute.
	FString RefusalPassword;
	FAcNativeSessionWorker Refused(Sockets, TEXT("127.0.0.1"), Port, TEXT("MiXeDLogin"), RefusalPassword, FString());
	const std::vector<uint8> Refusal = FAcNativeSessionWorker::Words({AcCore::CharacterErrorMessageType, 1});
	Refused.HandleMessage(Refusal.data(), Refusal.size(), 0, FPlatformTime::Seconds());
	Refused.Poll(Update);
	Test.TestTrue(TEXT("account-in-use reason reaches the lobby update"), Update.Phase == EAcNativeSessionPhase::Closing &&
		Update.ErrorText.Contains(TEXT("account is already logged in")));
	const FString RefusalText = Update.ErrorText;
	Refused.Finish(Refused.Error);
	Refused.Poll(Update);
	Test.TestTrue(TEXT("refusal survives final cleanup"), Update.Phase == EAcNativeSessionPhase::Failed && Update.ErrorText == RefusalText);
	return true;
}

#endif
