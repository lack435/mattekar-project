#include "AcNativeSessionWorker.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "IPAddress.h"
#include "Misc/AutomationTest.h"
#include "Misc/Timespan.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

using FAcNativeOldGdlTestAccess = TAcNativeSessionWorkerTestAccess<struct FAcNativeOldGdlTestAccessTag>;
template <>
struct TAcNativeSessionWorkerTestAccess<FAcNativeOldGdlTestAccessTag>
{
	static TUniquePtr<FAcNativeSessionWorker> MakeWorker(uint16 Port, bool bKnownClassicGdl = false)
	{
		FString Password;
		ISocketSubsystem& Sockets = *ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		TUniquePtr<FAcNativeSessionWorker> Worker = MakeUnique<FAcNativeSessionWorker>(
			Sockets, TEXT("127.0.0.1"), Port, TEXT("fixture"), Password, FString(),
			false, FString(), true, bKnownClassicGdl);
		Worker->OldGdlCheck = MakeUnique<FAcNativeOldGdlCheck>(Sockets, AcCore::FTransportEndpoint{{127, 0, 0, 1}, Port});
		Worker->bSentDatEnd = true;
		return Worker;
	}

	/** An empty character list with the expansion flag set, as Classic Dereth 1.17 sends it. */
	static void ReceiveRoster(FAcNativeSessionWorker& Worker)
	{
		const uint32 Words[] = {0xF658, 0, 0, 0, 11, 0x00610001, 1, 1};
		Worker.HandleMessage(reinterpret_cast<const uint8*>(Words), sizeof(Words), 0, 1.0);
	}

	static void Pump(FAcNativeSessionWorker& Worker, double Now) { Worker.PumpOldGdlCheck(Now); }
	static void EnterWorld(FAcNativeSessionWorker& Worker) { Worker.Phase = EAcNativeSessionPhase::InWorld; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcNativeOldGdlCheckTest, "Mattekar.NativeCore.Login.ClassicGdlRules",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcNativeOldGdlCheckTest::RunTest(const FString&)
{
	using Access = FAcNativeOldGdlTestAccess;
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	const FUniqueSocket Server = Sockets->CreateUniqueSocket(NAME_DGram, TEXT("Classic GDL test"), FNetworkProtocolTypes::IPv4);
	const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Address->SetLoopbackAddress();
	Address->SetPort(0);
	if (!TestTrue(TEXT("Bind a loopback server"), Server && Server->Bind(*Address)))
	{
		return false;
	}
	Server->GetAddress(*Address);
	const uint16 Port = static_cast<uint16>(Address->GetPort());

	const auto Login = [&](const TArray<uint8>& Reply, bool bKnownClassicGdl = false)
	{
		TUniquePtr<FAcNativeSessionWorker> Worker = Access::MakeWorker(Port, bKnownClassicGdl);
		const double Start = FPlatformTime::Seconds();
		Access::Pump(*Worker, Start);
		Access::ReceiveRoster(*Worker);
		Access::Pump(*Worker, Start + 0.1);
		FAcNativeSessionUpdate Update;
		Worker->Poll(Update);
		TestTrue(TEXT("The character list waits for the server's answer"), Update.Phase == EAcNativeSessionPhase::Connecting);
		uint8 Buffer[512]{};
		int32 Received = 0;
		const TSharedRef<FInternetAddr> Client = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		if (TestTrue(TEXT("The check reaches the server"),
			Server->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(10)) &&
			Server->RecvFrom(Buffer, sizeof(Buffer), Received, *Client)) && !Reply.IsEmpty())
		{
			int32 Sent = 0;
			Server->SendTo(Reply.GetData(), Reply.Num(), Sent, *Client);
			const double Deadline = FPlatformTime::Seconds() + 10.0;
			while (Update.Phase == EAcNativeSessionPhase::Connecting && FPlatformTime::Seconds() < Deadline)
			{
				Access::Pump(*Worker, Start + 0.2); // Before the hold and the next repeat: only the answer releases it.
				Worker->Poll(Update);
			}
		}
		else
		{
			Access::Pump(*Worker, FPlatformTime::Seconds() + 30.0);
			Worker->Poll(Update);
			// Take the repeat, so the next login's check is the next datagram.
			Server->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(10));
			Server->RecvFrom(Buffer, sizeof(Buffer), Received, *Client);
		}
		TestTrue(TEXT("Then the character list is published"), Update.Phase == EAcNativeSessionPhase::CharacterList);
		TestTrue(TEXT("The expansion flag is kept as sent"), Update.bHasThroneOfDestiny);
		return Worker;
	};

	// An old GDL server's refusal, and the later GDLE's.
	const TArray<uint8> OldRefusal{0, 0, 0, 0, 0, 0, 0x80, 0, 0xEC, 0x70, 0x76, 0xBB, 11, 0, 0, 0, 4, 0, 1, 0, 0, 0, 0, 0};
	AcCore::FTransportPacket Later;
	Later.Options.push_back({AcCore::ETransportOption::NetError, {1, 0, 0, 0, 1, 0, 0, 0}});
	std::vector<uint8_t> LaterBytes;
	TestTrue(TEXT("Encode the later refusal"), AcCore::EncodeTransportPacket(Later, std::nullopt, LaterBytes));

	const TUniquePtr<FAcNativeSessionWorker> Classic = Login(OldRefusal);
	const AcCore::FCharacterCreationRules ClassicCreation = Classic->GetClientRules().GetCreationRules(true);
	TestTrue(TEXT("A classic server creates the first three heritages only"),
		ClassicCreation.IsHeritageOffered(3) && !ClassicCreation.IsHeritageOffered(4) && !ClassicCreation.IsHeritageOffered(5));

	const TUniquePtr<FAcNativeSessionWorker> Gdle = Login(TArray<uint8>(LaterBytes.data(), static_cast<int32>(LaterBytes.size())));
	TestTrue(TEXT("The later GDLE keeps the retail rules"), Gdle->GetClientRules().GetCreationRules(true).IsHeritageOffered(4));

	TestTrue(TEXT("A request ends a swing on the later GDLE only"), Gdle->GetClientRules().bRequestEndsSwing &&
		!Classic->GetClientRules().bRequestEndsSwing && !AcCore::RetailClientRules.bRequestEndsSwing);

	const TUniquePtr<FAcNativeSessionWorker> Silent = Login({});
	TestTrue(TEXT("A silent server keeps the retail rules"), Silent->GetClientRules().GetCreationRules(true).IsHeritageOffered(4));

	const TUniquePtr<FAcNativeSessionWorker> SilentClassic = Login({}, true);
	TestFalse(TEXT("A silent server seen to be classic before keeps the classic rules"),
		SilentClassic->GetClientRules().GetCreationRules(true).IsHeritageOffered(4));
	const TUniquePtr<FAcNativeSessionWorker> Replaced =
		Login(TArray<uint8>(LaterBytes.data(), static_cast<int32>(LaterBytes.size())), true);
	TestTrue(TEXT("Where a later GDLE answers now, what was there before does not count"),
		Replaced->GetClientRules().GetCreationRules(true).IsHeritageOffered(4));

	// The answer is already waiting when the character enters the world: the rules stay as they are.
	const TUniquePtr<FAcNativeSessionWorker> Late = Access::MakeWorker(Port);
	const double Start = FPlatformTime::Seconds();
	Access::Pump(*Late, Start);
	uint8 Buffer[512]{};
	int32 Received = 0;
	const TSharedRef<FInternetAddr> Client = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	if (TestTrue(TEXT("The last check reaches the server"),
		Server->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromSeconds(10)) &&
		Server->RecvFrom(Buffer, sizeof(Buffer), Received, *Client)))
	{
		int32 Sent = 0;
		Server->SendTo(OldRefusal.GetData(), OldRefusal.Num(), Sent, *Client);
		FPlatformProcess::Sleep(0.1f);
		Access::EnterWorld(*Late);
		Access::Pump(*Late, Start + 0.1);
		Access::Pump(*Late, Start + 0.2);
		TestTrue(TEXT("A late answer changes nothing in the world"),
			Late->GetClientRules().GetCreationRules(true).IsHeritageOffered(4));
		TestTrue(TEXT("It counts as the later GDLE"), Late->GetClientRules().bRequestEndsSwing);
	}
	return true;
}

#endif
