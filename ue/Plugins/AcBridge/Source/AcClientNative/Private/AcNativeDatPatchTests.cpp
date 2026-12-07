#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AcCore/AcDatDownloadMessages.h"
#include "Misc/AutomationTest.h"
#include "Sockets.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeDatPatchSessionTest,
	"Mattekar.NativeCore.Session.DatPatchContinues",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeDatPatchSessionTest>
{
	static bool Run(FAcNativeDatPatchSessionTest& Test, const FString& Parameters);
};

bool FAcNativeDatPatchSessionTest::RunTest(const FString& Parameters)
{
	return TAcNativeSessionWorkerTestAccess<FAcNativeDatPatchSessionTest>::Run(*this, Parameters);
}

bool TAcNativeSessionWorkerTestAccess<FAcNativeDatPatchSessionTest>::Run(FAcNativeDatPatchSessionTest& Test, const FString& Parameters)
{
	(void)Parameters;
	ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FUniqueSocket Peer = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native DAT patch peer"),
		FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetIp(0x7F000001u);
	Address->SetPort(0);
	if (!Test.TestTrue(TEXT("isolated loopback peer binds"), Peer && Peer->Bind(*Address)))
	{
		return false;
	}
	Peer->GetAddress(*Address);
	const uint16 Port = static_cast<uint16>(Address->GetPort());
	constexpr uint32 Player = 0x50001234;
	for (const bool bRosterFirst : {false, true})
	{
		const TSharedRef<FInternetAddr> Destination = Sockets.CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		FString Password;
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			Sockets, TEXT("127.0.0.1"), Port, TEXT("fixture"), Password, FString());
		Worker->Socket = Sockets.CreateUniqueSocket(NAME_DGram, TEXT("Native DAT patch client"),
			FNetworkProtocolTypes::IPv4);
		Worker->SendAddress = &Destination.Get();
		// The same synthetic transport challenge and sequenced confirmation as the logoff fixture.
		constexpr uint8 Challenge[] = {
			0, 0, 0, 0, 0, 0, 4, 0, 0x80, 0x96, 0xEC, 0x22, 11, 0, 5, 0, 32, 0, 7, 0,
			0, 0, 0, 0, 0, 0, 0x50, 0x40, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11,
			0x33, 0x22, 0xBB, 0xAA, 0x78, 0x56, 0x34, 0x12, 0, 0, 0, 0, 1, 2, 3, 4
		};
		constexpr uint8 Confirm[] = {1, 0, 0, 0, 0, 0, 0, 0, 0xE9, 0x70, 0xFD, 0xBA, 11, 0, 5, 0, 0, 0, 7, 0};
		const AcCore::FTransportEndpoint Endpoint{{127, 0, 0, 1}, Port};
		const double Now = FPlatformTime::Seconds();
		if (!Test.TestTrue(TEXT("native transport connects"), Worker->Socket &&
			Worker->Connection.BeginLogin(Endpoint, {}, Now).State == AcCore::ETransportState::AwaitingConnect &&
			Worker->Connection.Receive(Endpoint, Challenge, sizeof(Challenge), Now).State ==
				AcCore::ETransportState::AwaitingConfirmation &&
			Worker->Connection.Receive(Endpoint, Confirm, sizeof(Confirm), Now).State == AcCore::ETransportState::Connected))
		{
			return false;
		}
		Worker->State = AcCore::ETransportState::Connected;
		Worker->Publish(EAcNativeSessionPhase::Connecting);
		const auto Receive = [&Worker](std::initializer_list<uint32> Values)
		{
			const std::vector<uint8> Bytes = FAcNativeSessionWorker::Words(Values);
			Worker->HandleMessage(Bytes.data(), Bytes.size(), 0, FPlatformTime::Seconds());
		};
		const auto Roster = [&Receive]()
		{
			// One active character named A, no deleted characters and an empty packed account.
			Receive({AcCore::CharacterListMessageType, 0, 1, Player, 0x00410001, 0, 0, 20, 0, 1, 1});
		};
		Receive({AcCore::DddBeginMessageType, 1024, 1});
		Test.TestFalse(TEXT("truncated negotiation cannot complete login"), Worker->bSentDatEnd);
		if (bRosterFirst)
		{
			Roster();
			Test.TestTrue(TEXT("early roster waits for negotiation"), Worker->PendingRoster.has_value() &&
				Worker->Phase == EAcNativeSessionPhase::Connecting);
		}
		// Offered bytes, one missing iteration, one record to download and one to purge.
		Receive({AcCore::DddBeginMessageType, 1024, 1, 0, 1, 5, 1, 0x01001234, 1, 0x01005678});
		Test.TestTrue(TEXT("patch offer acknowledges negotiation without closing"), Worker->bSentDatEnd &&
			Worker->State == AcCore::ETransportState::Connected && Worker->Error == EAcNativeSessionError::None);
		// Opaque stored records, including a missing payload, cannot reach a DAT writer or the world reducer.
		Receive({AcCore::DddDataMessageType});
		Receive({AcCore::DddDataMessageType, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF});
		Receive({AcCore::DddEndMessageType});
		if (!bRosterFirst)
		{
			Roster();
		}
		FAcNativeSessionUpdate Update;
		Worker->Poll(Update);
		Test.TestTrue(TEXT("either roster order reaches normal character selection without a patch notice"),
			Update.Phase == EAcNativeSessionPhase::CharacterList && Update.Error == EAcNativeSessionError::None &&
			Update.ErrorText.IsEmpty() && Update.Characters.Num() == 1 && Update.Characters[0].Id == Player &&
			!Worker->PendingRoster);
		Test.TestTrue(TEXT("world entry remains available"), Worker->RequestEnter(Player));
		Worker->PumpRequests(FPlatformTime::Seconds());
		Receive({AcCore::DddDataMessageType, 0xFFFFFFFF});
		Receive({AcCore::WorldInfoMessageType, 1, 0, 0x00580001});
		Test.TestTrue(TEXT("later session traffic is consumed after ignored patch records"),
			Worker->Phase == EAcNativeSessionPhase::Entering && Worker->State == AcCore::ETransportState::Connected &&
			Worker->Error == EAcNativeSessionError::None && Worker->WorldState.GetWorldName() == "X");
	}
	return true;
}

#endif
