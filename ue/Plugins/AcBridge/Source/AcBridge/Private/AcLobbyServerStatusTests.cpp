#if WITH_DEV_AUTOMATION_TESTS

#include "AcLobbyDomain.h"
#include "AcLobbyScreen.h"
#include "AcLobbyServerStatus.h"

#include "AcCore/AcServerStatusProbe.h"
#include "IPAddress.h"
#include "Containers/ArrayView.h"
#include "Misc/AutomationTest.h"
#include "Misc/Timespan.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SWidget.h"

// Replies observed on the LAN test emulators. The GDLE reply is an 8-byte NetError.
static constexpr uint8 GdleStatusReply[] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x4c, 0x0d, 0xea, 0xbf, 0x0b, 0x00, 0x00, 0x00,
	0x08, 0x00, 0x01, 0x00, 0x54, 0x9c, 0xdf, 0x04, 0x08, 0x00, 0x00, 0x00,
};
// The refusal as an old GDL server's source builds it: bad login (0).
static constexpr uint8 OldGdlStatusReply[] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0xec, 0x70, 0x76, 0xbb, 0x0b, 0x00, 0x00, 0x00,
	0x04, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00,
};
static constexpr uint8 AceStatusReply[] = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x6a, 0x50, 0xd2, 0x7f, 0x0b, 0x00, 0xd0, 0xa8,
	0x20, 0x00, 0x01, 0x00, 0xdb, 0xa1, 0x72, 0xd0, 0xa8, 0x8b, 0xb2, 0x41, 0xb1, 0xf6, 0x64, 0x49,
	0x7d, 0x45, 0x30, 0x7b, 0x00, 0x00, 0x00, 0x00, 0xc6, 0xc9, 0x16, 0xe6, 0xeb, 0xab, 0x1a, 0x5f,
	0x00, 0x00, 0x00, 0x00,
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyServerStatusReplyTest, "Mattekar.Lobby.ServerStatus.Reply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyServerStatusReplyTest::RunTest(const FString&)
{
	TestTrue(TEXT("An ACE challenge shows the server is up"), AcCore::IsServerStatusReply(AceStatusReply, sizeof(AceStatusReply)));
	TestTrue(TEXT("A GDLE refusal also shows the server is up"), AcCore::IsServerStatusReply(GdleStatusReply, sizeof(GdleStatusReply)));
	TestTrue(TEXT("An old GDL refusal shows the server is up too"),
		AcCore::IsServerStatusReply(OldGdlStatusReply, sizeof(OldGdlStatusReply)));
	TestFalse(TEXT("A truncated datagram does not count"), AcCore::IsServerStatusReply(AceStatusReply, sizeof(AceStatusReply) - 1));
	const std::vector<uint8_t> Probe = AcCore::MakeServerStatusProbe();
	TestFalse(TEXT("An echoed request does not count"), AcCore::IsServerStatusReply(Probe.data(), Probe.size()));
	TArray<uint8> Corrupt(GdleStatusReply, UE_ARRAY_COUNT(GdleStatusReply));
	Corrupt.Last() ^= 1;
	TestFalse(TEXT("A datagram with a bad checksum does not count"), AcCore::IsServerStatusReply(Corrupt.GetData(), Corrupt.Num()));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyServerStatusStateTest, "Mattekar.Lobby.ServerStatus.State",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyServerStatusStateTest::RunTest(const FString&)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!TestNotNull(TEXT("Socket subsystem"), Sockets))
	{
		return false;
	}
	const auto BindLoopback = [Sockets](FAcLobbyServerAddress& OutTarget) -> FUniqueSocket
	{
		FUniqueSocket Socket = Sockets->CreateUniqueSocket(NAME_DGram, TEXT("Lobby status test"), FNetworkProtocolTypes::IPv4);
		const TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
		Address->SetLoopbackAddress();
		Address->SetPort(0);
		if (!Socket || !Socket->SetNonBlocking(true) || !Socket->Bind(*Address))
		{
			return {};
		}
		Socket->GetAddress(*Address);
		OutTarget = {TEXT("127.0.0.1"), Address->GetPort()};
		return Socket;
	};
	FAcLobbyServerAddress Target;
	FAcLobbyServerAddress OtherTarget;
	const FUniqueSocket Server = BindLoopback(Target);
	const FUniqueSocket OtherServer = BindLoopback(OtherTarget);
	if (!TestTrue(TEXT("Bind distinct ephemeral loopback ports"), Server && OtherServer && Target.Port != OtherTarget.Port))
	{
		return false;
	}
	const TSharedRef<FInternetAddr> Source = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	const auto ReceiveProbe = [&Server, &Source]()
	{
		uint8 Request[128]{};
		int32 Received = 0;
		return Server->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(250)) &&
			Server->RecvFrom(Request, sizeof(Request), Received, *Source) && Received > 0;
	};
	const auto SendReply = [&Server, &Source](TConstArrayView<uint8> Reply = GdleStatusReply)
	{
		int32 Sent = 0;
		return Server->SendTo(Reply.GetData(), Reply.Num(), Sent, *Source) && Sent == Reply.Num();
	};

	FAcLobbyServerStatus Monitor;
	Monitor.SetTargets({OtherTarget, Target, Target}, Target);
	TestEqual(TEXT("Starts checking"), Monitor.GetStatus(Target), EAcLobbyServerStatus::Checking);
	Monitor.Tick(10.0);
	TestTrue(TEXT("A request is sent immediately"), ReceiveProbe());
	uint32 PendingBytes = 0;
	TestFalse(TEXT("Duplicate rows share a request"), Server->HasPendingData(PendingBytes));
	TestFalse(TEXT("Only the selected server is checked first"), OtherServer->HasPendingData(PendingBytes));
	TestTrue(TEXT("Send the status reply"), SendReply());
	TestTrue(TEXT("A reply changes status"), Monitor.Tick(10.2));
	TestEqual(TEXT("Up"), Monitor.GetStatus(Target), EAcLobbyServerStatus::Up);
	Monitor.Tick(10.4);
	TestTrue(TEXT("Other servers are staggered after the selected server"),
		OtherServer->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(250)));
	Monitor.Tick(39.9);
	TestFalse(TEXT("Waits for the refresh interval"), Server->HasPendingData(PendingBytes));
	Monitor.Tick(42.1);
	TestTrue(TEXT("Checks again at the refresh interval"), ReceiveProbe());
	TestEqual(TEXT("Keeps the last result during refresh"), Monitor.GetStatus(Target), EAcLobbyServerStatus::Up);
	TestTrue(TEXT("A timeout changes status"), Monitor.Tick(45.2));
	TestEqual(TEXT("Down"), Monitor.GetStatus(Target), EAcLobbyServerStatus::Down);
	Monitor.Tick(74.2);
	TestFalse(TEXT("A silent server backs off"), Server->HasPendingData(PendingBytes));
	Monitor.RefreshSoon(Target);
	Monitor.Tick(74.4);
	TestTrue(TEXT("A failed Play can bring forward the next check"), ReceiveProbe());
	TestTrue(TEXT("Send the recovery reply"), SendReply());
	Monitor.Tick(74.6);
	TestEqual(TEXT("Up again"), Monitor.GetStatus(Target), EAcLobbyServerStatus::Up);
	TestFalse(TEXT("A later GDLE's refusal does not name an old GDL server"), Monitor.IsOldGdl(Target));
	Monitor.RefreshSoon(Target);
	Monitor.Tick(76.0);
	TestTrue(TEXT("The next check reaches the server"), ReceiveProbe());
	TestTrue(TEXT("Send the old refusal"), SendReply(OldGdlStatusReply));
	Monitor.Tick(76.2);
	TestTrue(TEXT("The old refusal names an old GDL server"),
		Monitor.GetStatus(Target) == EAcLobbyServerStatus::Up && Monitor.IsOldGdl(Target));
	Monitor.SetTargets({}, {});
	Monitor.Tick(110.0);
	TestFalse(TEXT("Removed targets stop receiving traffic"), Server->HasPendingData(PendingBytes));

	// The test answers the lookup itself: the machine's resolver takes as long as it likes under load (#9609).
	const FAcLobbyServerAddress Hostname{TEXT("status.test"), Target.Port};
	FAcLobbyServerStatus::FResolved AnswerLookup;
	FAcLobbyServerStatus HostnameMonitor([this, &AnswerLookup](const FString& Host, FAcLobbyServerStatus::FResolved Done)
	{
		TestEqual(TEXT("Looks up the target's host"), Host, FString(TEXT("status.test")));
		AnswerLookup = MoveTemp(Done);
	});
	HostnameMonitor.SetTargets({Hostname}, Hostname);
	HostnameMonitor.Tick(10.0);
	if (!TestTrue(TEXT("A hostname is looked up"), static_cast<bool>(AnswerLookup)))
	{
		return false;
	}
	HostnameMonitor.Tick(12.0);
	TestFalse(TEXT("Nothing is sent before the lookup answers"), Server->HasPendingData(PendingBytes));
	const TSharedRef<FInternetAddr> Resolved = Sockets->CreateInternetAddr(FNetworkProtocolTypes::IPv4);
	Resolved->SetLoopbackAddress();
	AnswerLookup(Resolved);
	HostnameMonitor.Tick(12.2);
	TestTrue(TEXT("A resolved hostname receives the same probe"), ReceiveProbe());
	TestTrue(TEXT("Send the hostname's reply"), SendReply());
	HostnameMonitor.Tick(15.1);
	TestEqual(TEXT("The reply wait starts once the lookup answers"), HostnameMonitor.GetStatus(Hostname), EAcLobbyServerStatus::Up);

	FAcLobbyServerStatus UnknownMonitor([](const FString&, FAcLobbyServerStatus::FResolved Done) { Done(nullptr); });
	UnknownMonitor.SetTargets({Hostname}, Hostname);
	UnknownMonitor.Tick(10.0);
	TestEqual(TEXT("An unknown hostname is down"), UnknownMonitor.GetStatus(Hostname), EAcLobbyServerStatus::Down);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAcLobbyServerStatusLifecycleTest, "Mattekar.Lobby.ServerStatus.Lifecycle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FAcLobbyServerStatusLifecycleTest::RunTest(const FString&)
{
	UAcLobbyDomain* Lobby = NewObject<UAcLobbyDomain>();
	Lobby->Screen = NewObject<UAcLobbyScreen>();
	const TSharedRef<SWidget> ScreenWidget = Lobby->Screen->TakeWidget();
	ScreenWidget->SetVisibility(EVisibility::Visible);

	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->TickServerStatus();
	TestTrue(TEXT("A visible live lobby starts checking"), Lobby->ServerStatus.IsValid());

	Lobby->bPreview = true;
	Lobby->Phase = EAcLobbyPhase::Preview;
	Lobby->TickServerStatus();
	TestFalse(TEXT("An ordinary preview releases the live monitor"), Lobby->ServerStatus.IsValid());
	Lobby->TickServerStatus();
	TestFalse(TEXT("A preview cannot restart the live monitor"), Lobby->ServerStatus.IsValid());

	Lobby->bPreview = false;
	Lobby->Phase = EAcLobbyPhase::HostLost;
	Lobby->TickServerStatus();
	TestFalse(TEXT("A visible lobby with a lost host cannot start checking"), Lobby->ServerStatus.IsValid());

	Lobby->Phase = EAcLobbyPhase::ClientEnding;
	Lobby->TickServerStatus();
	TestFalse(TEXT("A visible lobby waiting for game teardown cannot start checking"), Lobby->ServerStatus.IsValid());

	Lobby->Phase = EAcLobbyPhase::Idle;
	Lobby->bReaderConnected = true;
	Lobby->TickServerStatus();
	TestFalse(TEXT("A connected retail reader keeps checking stopped"), Lobby->ServerStatus.IsValid());
	return true;
}

#endif
